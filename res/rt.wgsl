// Ray-traced sun/moon shadows: one world-space ray (or a small cone of rays) per pixel against a
// BVH of the game's collision geometry. Composited with multiply blending before translucents.

struct Uniforms {
    world_from_proj: mat4x4f,
    world_from_view: mat4x4f,
    dir_to_light: vec3f,
    strength: f32,
    bias: f32,
    softness: f32,  // tangent of the light cone half angle
    samples: u32,
    debug_mode: u32,  // 0 = shadows, 1 = factor, 2 = geometry, 3 = occluders
    min_distance: f32,  // shadow rays ignore closer hits (collision vs. visible mesh mismatch)
    light_count: u32,
    reflection_strength: f32,
    bounce_strength: f32,
    bounce_rays: u32,
    proj_from_world: mat4x4f,
    lights: array<Light, 8>,
}

struct Light {
    position: vec3f,
    radius: f32,
    color: vec3f,
    pad: f32,
}

struct Node {
    bmin: vec3f,
    first: u32,
    bmax: vec3f,
    count: u32,
}

struct Triangle {
    v0: vec4f,
    e1: vec4f,
    e2: vec4f,
}

@group(0) @binding(0) var scene_depth: texture_2d<f32>;
@group(0) @binding(1) var scene_normals: texture_2d<f32>;
@group(0) @binding(2) var<uniform> uniforms: Uniforms;
@group(0) @binding(3) var<storage, read> nodes: array<Node>;
@group(0) @binding(4) var<storage, read> triangles: array<Triangle>;
@group(0) @binding(5) var scene_color: texture_2d<f32>;

@vertex
fn vs_main(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0), 0.0, 1.0);
}

struct Hit {
    t: f32,
    triangle: u32,
    found: bool,
}

fn hit_box(node: u32, origin: vec3f, inv_dir: vec3f, t_max: f32) -> bool {
    let a = (nodes[node].bmin - origin) * inv_dir;
    let b = (nodes[node].bmax - origin) * inv_dir;
    let lo = min(a, b);
    let hi = max(a, b);
    let near = max(max(lo.x, lo.y), max(lo.z, 0.0));
    let far = min(min(hi.x, hi.y), min(hi.z, t_max));
    return near <= far;
}

// Moller-Trumbore, double sided. Returns the distance, or -1 on a miss.
fn hit_triangle(index: u32, origin: vec3f, dir: vec3f) -> f32 {
    let tri = triangles[index];
    let p = cross(dir, tri.e2.xyz);
    let det = dot(tri.e1.xyz, p);
    if abs(det) < 1e-6 {
        return -1.0;
    }
    let inv_det = 1.0 / det;
    let s = origin - tri.v0.xyz;
    let u = dot(s, p) * inv_det;
    if u < 0.0 || u > 1.0 {
        return -1.0;
    }
    let q = cross(s, tri.e1.xyz);
    let v = dot(dir, q) * inv_det;
    if v < 0.0 || u + v > 1.0 {
        return -1.0;
    }
    return dot(tri.e2.xyz, q) * inv_det;
}

fn trace(origin: vec3f, dir: vec3f, t_min: f32, t_max: f32, any_hit: bool) -> Hit {
    let inv_dir = 1.0 / select(dir, vec3f(1e-8), abs(dir) < vec3f(1e-8));
    var hit = Hit(t_max, 0u, false);
    var stack: array<u32, 32>;
    var top = 1u;
    stack[0] = 0u;
    while top > 0u {
        top -= 1u;
        let index = stack[top];
        if !hit_box(index, origin, inv_dir, hit.t) {
            continue;
        }
        let first = nodes[index].first;
        let count = nodes[index].count;
        if count == 0u {
            if top < 31u {
                stack[top] = first;
                stack[top + 1u] = index + 1u;
                top += 2u;
            }
            continue;
        }
        for (var i = first; i < first + count; i += 1u) {
            let t = hit_triangle(i, origin, dir);
            // Character triangles are the visible mesh itself, so they need almost no offset.
            let near = select(t_min, min(t_min, 3.0), triangles[i].v0.w > 0.5);
            if t > near && t < hit.t {
                hit = Hit(t, i, true);
                if any_hit {
                    return hit;
                }
            }
        }
    }
    return hit;
}

fn unproject(uv: vec2f, depth: f32) -> vec3f {
    let ndc = vec3f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth);
    let world = uniforms.world_from_proj * vec4f(ndc, 1.0);
    return world.xyz / world.w;
}

fn hash(p: vec2f) -> f32 {
    return fract(52.9829189 * fract(dot(p, vec2f(0.06711056, 0.00583715))));
}

struct Surface {
    world: vec3f,
    normal: vec3f,
    valid: bool,
}

fn surface_at(position: vec2f) -> Surface {
    let size = vec2f(textureDimensions(scene_depth));
    let texel = vec2i(position);
    let depth = textureLoad(scene_depth, texel, 0).r;
    let encoded = textureLoad(scene_normals, texel, 0);
    if depth <= 0.0 || encoded.a < 0.5 {
        return Surface(vec3f(0.0), vec3f(0.0), false);
    }
    let view_normal = normalize(encoded.xyz * 2.0 - 1.0);
    let normal = normalize((uniforms.world_from_view * vec4f(view_normal, 0.0)).xyz);
    return Surface(unproject(position / size, depth), normal, true);
}

// Dynamic point lights with traced shadows. Blended as scene * (1 + output).
fn lights_at_pixel(position: vec4f) -> vec4f {
    let surface = surface_at(position.xy);
    var sum = vec3f(0.0);
    if surface.valid {
        let origin = surface.world + surface.normal * uniforms.bias;
        for (var i = 0u; i < uniforms.light_count; i += 1u) {
            let light = uniforms.lights[i];
            let to_light = light.position - origin;
            let distance = length(to_light);
            if distance >= light.radius || distance < 1.0 {
                continue;
            }
            let dir = to_light / distance;
            // Slight wrap so cloth and skin catch some light at grazing angles.
            let facing = (dot(surface.normal, dir) + 0.25) / 1.25;
            if facing <= 0.0 {
                continue;
            }
            let falloff = 1.0 - distance / light.radius;
            // Stop short of the source: lights often sit inside the model that emits them.
            if trace(origin, dir, uniforms.min_distance, distance - 60.0, true).found {
                continue;
            }
            sum += light.color * falloff * falloff * facing;
        }
    }
    return vec4f(sum, 0.0);
}

@fragment
fn fs_lights(@builtin(position) position: vec4f) -> @location(0) vec4f {
    return lights_at_pixel(position);
}

// Material code of the collision floor under a surface point, or 0 when there is none there.
fn floor_material(world: vec3f) -> u32 {
    let hit = trace(world + vec3f(0.0, 30.0, 0.0), vec3f(0.0, -1.0, 0.0), 0.0, 60.0, false);
    if !hit.found {
        return 0u;
    }
    return u32(triangles[hit.triangle].e1.w);
}

// Reflections on floors. The hit is found in the BVH; its color is read back from the screen, so
// anything off screen or hidden is left alone.
@fragment
fn fs_reflect(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let surface = surface_at(position.xy);
    if !surface.valid || surface.normal.y < 0.97 {
        return vec4f(0.0);
    }
    let size = vec2f(textureDimensions(scene_depth));
    let eye = unproject(position.xy / size, 1.0);
    let view = normalize(surface.world - eye);
    let dir = reflect(view, surface.normal);
    let hit = trace(surface.world + surface.normal * uniforms.bias, dir, 3.0, 8000.0, false);
    if !hit.found {
        return vec4f(0.0);
    }
    let point = surface.world + surface.normal * uniforms.bias + dir * hit.t;
    let clip = uniforms.proj_from_world * vec4f(point, 1.0);
    if clip.w <= 0.0 {
        return vec4f(0.0);
    }
    let ndc = clip.xyz / clip.w;
    let uv = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if any(uv < vec2f(0.0)) || any(uv >= vec2f(1.0)) {
        return vec4f(0.0);
    }
    let texel = vec2i(uv * size);
    let seen = unproject(uv, textureLoad(scene_depth, texel, 0).r);
    // The visible pixel must be about where the ray hit, or something else is in front.
    if distance(seen, point) > 60.0 + hit.t * 0.08 {
        return vec4f(0.0);
    }
    let fresnel = 0.35 + 0.65 * pow(1.0 - clamp(dot(-view, surface.normal), 0.0, 1.0), 3.0);
    let edge = smoothstep(0.0, 0.08, min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y)));
    return vec4f(textureLoad(scene_color, texel, 0).rgb, fresnel * edge * uniforms.reflection_strength);
}

// Where a world position lands on screen, if that is what the camera actually sees there.
struct Seen {
    color: vec3f,
    valid: bool,
}

fn seen_color(point: vec3f, tolerance: f32) -> Seen {
    let clip = uniforms.proj_from_world * vec4f(point, 1.0);
    if clip.w <= 0.0 {
        return Seen(vec3f(0.0), false);
    }
    let ndc = clip.xyz / clip.w;
    let uv = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if any(uv < vec2f(0.0)) || any(uv >= vec2f(1.0)) {
        return Seen(vec3f(0.0), false);
    }
    let texel = vec2i(uv * vec2f(textureDimensions(scene_depth)));
    if distance(unproject(uv, textureLoad(scene_depth, texel, 0).r), point) > tolerance {
        return Seen(vec3f(0.0), false);
    }
    return Seen(textureLoad(scene_color, texel, 0).rgb, true);
}

// Unshadowed point light arriving at a ray hit, for hits that are off screen.
fn light_at(point: vec3f, normal: vec3f) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = 0u; i < uniforms.light_count; i += 1u) {
        let light = uniforms.lights[i];
        let to_light = light.position - point;
        let distance = length(to_light);
        if distance < light.radius && distance > 1.0 {
            let falloff = 1.0 - distance / light.radius;
            sum += light.color * falloff * falloff * max(dot(normal, to_light / distance), 0.0);
        }
    }
    return sum;
}

// One bounce of indirect light: what the surroundings throw back onto walls, floors and clothes.
// Blended as scene * (1 + output).
fn bounce_at_pixel(position: vec4f) -> vec4f {
    let surface = surface_at(position.xy);
    if !surface.valid {
        return vec4f(0.0);
    }
    let origin = surface.world + surface.normal * uniforms.bias;
    let helper = select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(surface.normal.y) > 0.9);
    let tangent = normalize(cross(helper, surface.normal));
    let bitangent = cross(surface.normal, tangent);
    let rotation = hash(position.xy) * 6.2831853;
    var sum = vec3f(0.0);
    for (var i = 0u; i < uniforms.bounce_rays; i += 1u) {
        // Cosine-weighted golden spiral over the hemisphere.
        let u = (f32(i) + 0.5) / f32(uniforms.bounce_rays);
        let r = sqrt(u);
        let phi = f32(i) * 2.3999632 + rotation;
        let dir = tangent * (r * cos(phi)) + bitangent * (r * sin(phi)) +
            surface.normal * sqrt(1.0 - u);
        let hit = trace(origin, dir, uniforms.min_distance, 900.0, false);
        if !hit.found {
            continue;
        }
        let point = origin + dir * hit.t;
        let tri = triangles[hit.triangle];
        var n = normalize(cross(tri.e1.xyz, tri.e2.xyz));
        if dot(n, dir) > 0.0 {
            n = -n;
        }
        var radiance = light_at(point + n * uniforms.bias, n) * 0.5;
        let seen = seen_color(point, 60.0 + hit.t * 0.1);
        if seen.valid {
            // Bright surfaces (lamps, flames, attacks) throw back far more than dim ones.
            radiance += seen.color * (0.5 + 1.5 * seen.color);
        }
        sum += radiance * (1.0 - hit.t / 900.0);
    }
    return vec4f(sum / f32(uniforms.bounce_rays) * uniforms.bounce_strength, 0.0);
}

@fragment
fn fs_bounce(@builtin(position) position: vec4f) -> @location(0) vec4f {
    return bounce_at_pixel(position);
}

@fragment
fn fs_main(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let size = vec2f(textureDimensions(scene_depth));
    let texel = vec2i(position.xy);
    let uv = position.xy / size;
    let depth = textureLoad(scene_depth, texel, 0).r;

    if uniforms.debug_mode == 2u {
        // Primary rays through the collision BVH: shows what the shadow rays can actually see.
        let origin = unproject(uv, 1.0);
        let dir = normalize(unproject(uv, 0.5) - origin);
        let hit = trace(origin, dir, 0.0, 1e6, false);
        if !hit.found {
            return vec4f(0.0, 0.0, 0.0, 1.0);
        }
        let tri = triangles[hit.triangle];
        let n = normalize(cross(tri.e1.xyz, tri.e2.xyz));
        return vec4f(abs(n) * (0.35 + 0.65 * abs(dot(n, dir))), 1.0);
    }

    if uniforms.debug_mode == 4u {
        return vec4f(lights_at_pixel(position).rgb, 1.0);
    }
    if uniforms.debug_mode == 5u {
        return vec4f(bounce_at_pixel(position).rgb, 1.0);
    }

    if uniforms.debug_mode == 6u {
        let surface = surface_at(position.xy);
        if !surface.valid || surface.normal.y < 0.97 {
            return vec4f(0.0, 0.0, 0.0, 1.0);
        }
        // 1 red, 2 green, 3 blue, 4 yellow, 5 magenta, 6 cyan, 7 white, then dimmer.
        let code = floor_material(surface.world);
        if code == 0u {
            return vec4f(0.15, 0.15, 0.15, 1.0);
        }
        var palette = array<vec3f, 7>(vec3f(1.0, 0.0, 0.0), vec3f(0.0, 1.0, 0.0),
            vec3f(0.0, 0.0, 1.0), vec3f(1.0, 1.0, 0.0), vec3f(1.0, 0.0, 1.0),
            vec3f(0.0, 1.0, 1.0), vec3f(1.0, 1.0, 1.0));
        let scale = select(0.45, 1.0, code <= 7u);
        return vec4f(palette[(code - 1u) % 7u] * scale, 1.0);
    }

    // Reversed Z: 0 is the far plane (sky).
    if depth <= 0.0 {
        return vec4f(1.0);
    }
    let world = unproject(uv, depth);

    let encoded = textureLoad(scene_normals, texel, 0);
    var normal = uniforms.dir_to_light;
    if encoded.a >= 0.5 {
        let view_normal = normalize(encoded.xyz * 2.0 - 1.0);
        normal = normalize((uniforms.world_from_view * vec4f(view_normal, 0.0)).xyz);
    }

    if uniforms.debug_mode == 3u {
        // Occluder diagnosis: red = hit under 50 units, green = a wall far away, blue = other.
        let hit = trace(world + normal * uniforms.bias, uniforms.dir_to_light,
            uniforms.min_distance, 1e5, false);
        if !hit.found {
            return vec4f(1.0);
        }
        if hit.t < 50.0 {
            return vec4f(1.0, 0.0, 0.0, 1.0);
        }
        let tri = triangles[hit.triangle];
        let n = normalize(cross(tri.e1.xyz, tri.e2.xyz));
        if abs(n.y) < 0.3 {
            return vec4f(0.0, 1.0, 0.0, 1.0);
        }
        return vec4f(0.0, 0.0, 1.0, 1.0);
    }

    var lit = 1.0;
    // Surfaces facing away from the light are already dark in the game's own shading.
    let facing = dot(normal, uniforms.dir_to_light);
    if facing > 0.0 {
        let origin = world + normal * uniforms.bias;
        let helper = select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0),
            abs(uniforms.dir_to_light.y) > 0.9);
        let tangent = normalize(cross(helper, uniforms.dir_to_light));
        let bitangent = cross(uniforms.dir_to_light, tangent);
        let rotation = hash(position.xy) * 6.2831853;
        var blocked = 0u;
        for (var i = 0u; i < uniforms.samples; i += 1u) {
            // Golden-angle spiral over the light disc.
            let r = sqrt((f32(i) + 0.5) / f32(uniforms.samples)) * uniforms.softness;
            let phi = f32(i) * 2.3999632 + rotation;
            var dir = uniforms.dir_to_light;
            if uniforms.samples > 1u {
                dir = normalize(dir + (tangent * cos(phi) + bitangent * sin(phi)) * r);
            }
            if trace(origin, dir, uniforms.min_distance, 1e5, true).found {
                blocked += 1u;
            }
        }
        lit = 1.0 - f32(blocked) / f32(uniforms.samples) * smoothstep(0.0, 0.15, facing);
    }

    if uniforms.debug_mode == 1u {
        return vec4f(vec3f(lit), 1.0);
    }
    return vec4f(vec3f(1.0 - (1.0 - lit) * uniforms.strength), 1.0);
}
