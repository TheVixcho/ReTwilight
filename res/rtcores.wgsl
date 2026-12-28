// The WebGPU side of the RT cores mode: hands depth and normals to the Vulkan tracer, then lays
// its result (a frame or two old) back over the current image.

// ---- extract -----------------------------------------------------------------
@group(0) @binding(0) var source_depth: texture_2d<f32>;
@group(0) @binding(1) var source_normals: texture_2d<f32>;
@group(0) @binding(2) var<storage, read_write> pixels: array<vec2u>;

struct Size {
    width: u32,
    height: u32,
}
@group(0) @binding(3) var<uniform> size: Size;

@compute @workgroup_size(8, 8)
fn cs_extract(@builtin(global_invocation_id) id: vec3u) {
    if id.x >= size.width || id.y >= size.height {
        return;
    }
    let full = textureDimensions(source_depth);
    let texel = vec2i((vec2f(id.xy) + 0.5) / vec2f(f32(size.width), f32(size.height)) * vec2f(full));
    let depth = textureLoad(source_depth, texel, 0).r;
    let normal = textureLoad(source_normals, texel, 0);
    pixels[id.y * size.width + id.x] = vec2u(bitcast<u32>(depth), pack4x8unorm(normal));
}

// ---- composite ---------------------------------------------------------------
struct Mask {
    proj_from_world: mat4x4f,  // camera the mask was traced with
    eye: vec3f,
    strength: f32,
}
struct Current {
    world_from_proj: mat4x4f,
}

@group(0) @binding(4) var current_depth: texture_2d<f32>;
@group(0) @binding(5) var traced: texture_2d<f32>;  // r: lit, g: distance from the traced eye
@group(0) @binding(6) var<uniform> mask: Mask;
@group(0) @binding(7) var<uniform> current: Current;

@vertex
fn vs_main(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0), 0.0, 1.0);
}

@fragment
fn fs_composite(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let depth = textureLoad(current_depth, vec2i(position.xy), 0).r;
    if depth <= 0.0 {
        return vec4f(1.0);
    }
    let uv = position.xy / vec2f(textureDimensions(current_depth));
    let h = current.world_from_proj * vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    let world = h.xyz / h.w;

    // Where was this point when the mask was traced?
    let clip = mask.proj_from_world * vec4f(world, 1.0);
    if clip.w <= 0.0 {
        return vec4f(1.0);
    }
    let then_uv = vec2f(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
    if any(then_uv < vec2f(0.0)) || any(then_uv >= vec2f(1.0)) {
        return vec4f(1.0);
    }
    let size = vec2i(textureDimensions(traced));
    let at = then_uv * vec2f(size) - 0.5;
    let base = vec2i(floor(at));
    let f = fract(at);
    let expected = distance(world, mask.eye);
    var lit = 0.0;
    var total = 0.0;
    for (var i = 0; i < 4; i += 1) {
        let corner = vec2i(i & 1, i >> 1);
        let value = textureLoad(traced, clamp(base + corner, vec2i(0), size - 1), 0);
        // Skip neighbours that belong to another surface.
        if abs(value.g - expected) > expected * 0.02 + 8.0 {
            continue;
        }
        let w = select(1.0 - f.x, f.x, corner.x == 1) * select(1.0 - f.y, f.y, corner.y == 1) + 0.001;
        lit += value.r * w;
        total += w;
    }
    if total <= 0.0 {
        return vec4f(1.0);
    }
    return vec4f(vec3f(1.0 - (1.0 - lit / total) * mask.strength), 1.0);
}
