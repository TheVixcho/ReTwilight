// Camera-facing hair ribbons. Written into scene color, depth and normals before the ray traced
// passes, so shadows, lights and bounce apply to the strands like to any other surface.

struct Uniforms {
    proj_from_world: mat4x4f,
    view_from_world: mat4x4f,
    eye: vec3f,
    width: f32,
    color: vec3f,
    pad0: f32,
    dir_to_light: vec3f,
    pad1: f32,
}

@group(0) @binding(0) var<uniform> uniforms: Uniforms;
@group(0) @binding(1) var scene_color: texture_2d<f32>;
@group(0) @binding(2) var scene_depth: texture_2d<f32>;

struct VertexIn {
    @location(0) position: vec4f,  // xyz, along
    @location(1) tangent: vec4f,   // xyz, side
    @location(2) shade: vec4f,  // brightness, home xyz
    @location(3) scalp: vec4f,  // surface normal under the strand
}

struct VertexOut {
    @builtin(position) clip: vec4f,
    @location(0) color: vec3f,
    @location(1) normal: vec3f,  // view space
    @location(2) solid: f32,
}

@vertex
fn vs_main(input: VertexIn) -> VertexOut {
    let position = input.position.xyz;
    let along = input.position.w;
    let tangent = normalize(input.tangent.xyz);
    let view = normalize(uniforms.eye - position);
    let across = normalize(cross(tangent, view));
    let width = uniforms.width * (1.0 - 0.75 * along);
    let world = position + across * input.tangent.w * width;

    var out: VertexOut;
    out.clip = uniforms.proj_from_world * vec4f(world, 1.0);

    // Exactly the game's hair: the color it shows where this point rests (texture and lighting
    // included). Points hidden from the camera fall back to a flat brown.
    var base = uniforms.color;
    out.solid = 1.0;
    let home = uniforms.proj_from_world * vec4f(input.shade.yzw, 1.0);
    if home.w > 0.0 {
        let ndc = home.xyz / home.w;
        let uv = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
        if all(uv >= vec2f(0.0)) && all(uv < vec2f(1.0)) {
            let texel = vec2i(uv * vec2f(textureDimensions(scene_depth)));
            let depth = textureLoad(scene_depth, texel, 0).r;
            // Reversed Z: 1 / depth grows with distance. Positive means something further away.
            let behind = (1.0 / max(depth, 1e-7) - 1.0 / ndc.z) * ndc.z;
            if abs(behind) < 0.003 {
                base = textureLoad(scene_color, texel, 0).rgb;
            } else if behind > 0.0 {
                // Nothing drawn where the surface should be: a see-through part of the texture.
                out.solid = 0.0;
            }
        }
    }
    out.color = base * input.shade.x;
    let normal = input.scalp.xyz;
    out.normal = (uniforms.view_from_world * vec4f(normal, 0.0)).xyz;
    return out;
}

struct FragmentOut {
    @location(0) color: vec4f,
    @location(1) normal: vec4f,
}

@fragment
fn fs_with_normal(input: VertexOut) -> FragmentOut {
    if input.solid < 0.5 {
        discard;
    }
    return FragmentOut(vec4f(input.color, 1.0), vec4f(normalize(input.normal) * 0.5 + 0.5, 1.0));
}

@fragment
fn fs_color(input: VertexOut) -> @location(0) vec4f {
    if input.solid < 0.5 {
        discard;
    }
    return vec4f(input.color, 1.0);
}
