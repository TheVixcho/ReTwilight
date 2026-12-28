struct Uniforms {
    world_from_proj: mat4x4f,
    world_from_view: mat4x4f,
    dir_to_light: vec3f,
    strength: f32,
    bias: f32,
    softness: f32,
    samples: u32,
    debug_mode: u32,
    min_distance: f32,
    light_count: u32,
    reflection_strength: f32,
    bounce_strength: f32,
    bounce_rays: u32,
    ao_strength: f32,
    ao_radius: f32,
    ao_rays: u32,
    proj_from_world: mat4x4f,
    lights: array<Light, 8>,
    window_color: vec3f,
    window_count: u32,
    windows: array<Beam, 8>,
    soft_rays: u32,
}

struct Light {
    position: vec3f,
    radius: f32,
    color: vec3f,
    pad: f32,
}

struct Beam {
    source: vec3f,
    radius: f32,
    dir: vec3f,
    length: f32,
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

// Stack-based BVH traversal; any_hit stops at the first occluder.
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

// World position and normal of a screen pixel.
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

// Share of the rays that reach a disc of the given radius around the target.
fn visibility(origin: vec3f, target_point: vec3f, radius: f32, gap: f32, pixel: vec2f) -> f32 {
    let dir = normalize(target_point - origin);
    let helper = select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(dir.y) > 0.9);
    let tangent = normalize(cross(helper, dir));
    let bitangent = cross(dir, tangent);
    let rotation = hash(pixel) * 6.2831853;
    var open = 0.0;
    for (var i = 0u; i < uniforms.soft_rays; i += 1u) {
        var aim = target_point;
        if uniforms.soft_rays > 1u {
            let r = sqrt((f32(i) + 0.5) / f32(uniforms.soft_rays)) * radius;
            let phi = f32(i) * 2.3999632 + rotation;
            aim += (tangent * cos(phi) + bitangent * sin(phi)) * r;
        }
        let ray = aim - origin;
        let reach = length(ray);
        if !trace(origin, ray / reach, gap, reach, true).found {
            open += 1.0;
        }
    }
    return open / f32(uniforms.soft_rays);
}

// Point lights with traced shadows. Blended as scene * (1 + output).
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
            let facing = (dot(surface.normal, dir) + 0.25) / 1.25;
            if facing <= 0.0 {
                continue;
            }
            let falloff = 1.0 - distance / light.radius;
            // The aim stops short of the source, which often sits inside a model.
            let open = visibility(origin, light.position - dir * 60.0, 20.0, uniforms.min_distance,
                position.xy);
            sum += light.color * falloff * falloff * facing * open;
        }
        // Window light: inside the beam, facing the window and with a clear way to it.
        for (var i = 0u; i < uniforms.window_count; i += 1u) {
            let beam = uniforms.windows[i];
            let offset = origin - beam.source;
            let along = dot(offset, beam.dir);
            if along <= 0.0 || along > beam.length * 1.3 {
                continue;
            }
            let across = length(offset - beam.dir * along);
            if across >= beam.radius * 1.2 {
                continue;
            }
            let facing = dot(surface.normal, -beam.dir);
            if facing <= 0.0 {
                continue;
            }
            // Stop short of the window itself, whose frame and panes are part of the room.
            let open = visibility(origin, origin - beam.dir * (along - 30.0), along * 0.05, 1.0,
                position.xy);
            let edge = 1.0 - smoothstep(beam.radius * 0.8, beam.radius * 1.2, across);
            sum += uniforms.window_color * edge * (0.3 + 0.7 * facing) * open;
        }
    }
    return vec4f(sum, 0.0);
}

@fragment
fn fs_lights(@builtin(position) position: vec4f) -> @location(0) vec4f {
    return lights_at_pixel(position);
}

// Collision material of the floor under a point, or 0.
fn floor_material(world: vec3f) -> u32 {
    let hit = trace(world + vec3f(0.0, 30.0, 0.0), vec3f(0.0, -1.0, 0.0), 0.0, 60.0, false);
    if !hit.found {
        return 0u;
    }
    return u32(triangles[hit.triangle].e1.w);
}

// Mirror reflections: traced hit, color taken from the screen.
@fragment
fn fs_reflect(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let surface = surface_at(position.xy);
    if !surface.valid {
        return vec4f(0.0);
    }
    // Only mirror materials reflect.
    let probe = trace(surface.world + surface.normal * 4.0, -surface.normal, 0.0, 8.0, false);
    if !probe.found || triangles[probe.triangle].e1.w < 100.5 {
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
    if distance(seen, point) > 60.0 + hit.t * 0.08 {
        return vec4f(0.0);
    }
    let fresnel = 0.35 + 0.65 * pow(1.0 - clamp(dot(-view, surface.normal), 0.0, 1.0), 3.0);
    let edge = smoothstep(0.0, 0.08, min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y)));
    return vec4f(textureLoad(scene_color, texel, 0).rgb, fresnel * edge * uniforms.reflection_strength);
}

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

// One bounce of indirect light. Blended as scene * (1 + output).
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
            radiance += seen.color * (0.5 + 1.5 * seen.color);
        }
        sum += radiance * (1.0 - hit.t / 900.0);
    }
    return vec4f(sum / f32(uniforms.bounce_rays) * uniforms.bounce_strength, 0.0);
}

// Ray traced ambient occlusion: how much of the surroundings each point sees in the 3D scene.
@fragment
fn fs_occlusion(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let surface = surface_at(position.xy);
    if !surface.valid {
        return vec4f(1.0);
    }
    let origin = surface.world + surface.normal * min(uniforms.bias, 3.0);
    let helper = select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(surface.normal.y) > 0.9);
    let tangent = normalize(cross(helper, surface.normal));
    let bitangent = cross(surface.normal, tangent);
    let rotation = hash(position.xy) * 6.2831853;
    var blocked = 0.0;
    for (var i = 0u; i < uniforms.ao_rays; i += 1u) {
        let u = (f32(i) + 0.5) / f32(uniforms.ao_rays);
        let r = sqrt(u);
        let phi = f32(i) * 2.3999632 + rotation;
        let dir = tangent * (r * cos(phi)) + bitangent * (r * sin(phi)) +
            surface.normal * sqrt(1.0 - u);
        let hit = trace(origin, dir, 0.5, uniforms.ao_radius, false);
        if hit.found {
            blocked += 1.0 - hit.t / uniforms.ao_radius;
        }
    }
    let open = 1.0 - blocked / f32(uniforms.ao_rays) * min(uniforms.ao_strength, 1.0);
    return vec4f(vec3f(open), 1.0);
}

@fragment
fn fs_bounce(@builtin(position) position: vec4f) -> @location(0) vec4f {
    return bounce_at_pixel(position);
}

// Sun/moon shadows and debug views. Composited with multiply blending.
@fragment
fn fs_main(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let size = vec2f(textureDimensions(scene_depth));
    let texel = vec2i(position.xy);
    let uv = position.xy / size;
    let depth = textureLoad(scene_depth, texel, 0).r;

    if uniforms.debug_mode == 2u {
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
