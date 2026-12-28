#pragma once

#include "characters.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <random>
#include <vector>

namespace hair {

constexpr int kPoints = 7;
constexpr float kStep = 1.0f / 60.0f;

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a) {
    const float l = length(a);
    return l > 1e-5f ? a * (1.0f / l) : V3{0, -1, 0};
}

struct Vertex {
    float position[3];
    float along;
    float tangent[3];
    float side;
    float shade;
    float home[3];
    float normal[4];
};
static_assert(sizeof(Vertex) == 64);

struct Strand {
    characters::Vertex corner[3];
    float bary[3];
    V3 rest[kPoints];
    V3 home[kPoints];
    V3 normal;
    V3 offset[kPoints];
    V3 velocity[kPoints];
    V3 point[kPoints];
    float shade;
    V3 lastTarget[kPoints];  // fur only: where the styled shape was at the last step
    bool moved = false;
    float freedom;
};

struct Settings {
    float stiffness = 0.2f;
    V3 wind;
};

struct Hair {
    std::vector<Strand> strands;
    J3DModel* model = nullptr;
    bool fur = false;
    float time = 0;
    size_t builtCount = 0;
    size_t builtLocks = 0;
    float builtLength = 0;
    float builtMane = 0;
    float accumulator = 0;
};

inline V3 rotate(const MtxP m, V3 v) {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
        m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
        m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
}
inline V3 rotate_inverse(const MtxP m, V3 v) {
    return {m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z,
        m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z,
        m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z};
}

inline V3 root_of(J3DModel* model, const Strand& s) {
    V3 root;
    for (int i = 0; i < 3; ++i) {
        Mtx m;
        float world[3];
        characters::draw_matrix(model, s.corner[i].matrix, m);
        characters::transform(m, s.corner[i].local, world);
        root = root + V3{world[0], world[1], world[2]} * s.bary[i];
    }
    return root;
}

inline V3 head_center(J3DModel* model) {
    Mtx m;
    characters::presented(model->getAnmMtx(0), m);
    return V3{m[0][3], m[1][3], m[2][3]} - normalize(V3{m[0][1], m[1][1], m[2][1]}) * 7.0f;
}

// Closest point of a triangle (Ericson, Real-Time Collision Detection 5.1.5).
inline V3 closest_point(V3 p, V3 a, V3 b, V3 c) {
    const V3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const V3 bp = p - b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const V3 cp = p - c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    }
    const float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

// Scatters strands over the game's hair mesh and keeps a few locks (all strands for fur).
inline void build(Hair& hair, J3DModel* model, const std::vector<J3DShape*>& shapes, bool fur,
    V3 forward, size_t count, size_t locks, float strandLength, float maneHeight = 0.0f) {
    hair = {};
    hair.model = model;
    hair.fur = fur;
    hair.builtCount = count;
    hair.builtLocks = locks;
    hair.builtLength = strandLength;
    hair.builtMane = maneHeight;

    struct Source {
        characters::Vertex v[3];
    };
    std::vector<Source> sources;
    std::vector<float> area;
    float total = 0;
    characters::for_each_triangle(model,
        [&](const characters::Vertex& a, const characters::Vertex& b,
            const characters::Vertex& c) {
            const V3 p{a.world[0], a.world[1], a.world[2]};
            const V3 e1 = V3{b.world[0], b.world[1], b.world[2]} - p;
            const V3 e2 = V3{c.world[0], c.world[1], c.world[2]} - p;
            const V3 n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z,
                e1.x * e2.y - e1.y * e2.x};
            total += length(n) * 0.5f;
            sources.push_back({{a, b, c}});
            area.push_back(total);
        },
        &shapes);
    if (sources.empty() || total <= 0) {
        return;
    }

    const V3 center = head_center(model);
    struct Face {
        V3 a, b, c, out;
        V3 along_u, along_v;
    };
    std::vector<Face> faces;
    faces.reserve(sources.size());
    float outward = 0;
    for (const Source& source : sources) {
        const auto at = [](const characters::Vertex& v) {
            return V3{v.world[0], v.world[1], v.world[2]};
        };
        Face f{at(source.v[0]), at(source.v[1]), at(source.v[2]), {}, {}, {}};
        const V3 e1 = f.b - f.a, e2 = f.c - f.a;
        const float du1 = source.v[1].uv[0] - source.v[0].uv[0];
        const float dv1 = source.v[1].uv[1] - source.v[0].uv[1];
        const float du2 = source.v[2].uv[0] - source.v[0].uv[0];
        const float dv2 = source.v[2].uv[1] - source.v[0].uv[1];
        const float det = du1 * dv2 - du2 * dv1;
        if (std::fabs(det) > 1e-8f) {
            f.along_u = normalize((e1 * dv2 - e2 * dv1) * (1.0f / det));
            f.along_v = normalize((e2 * du1 - e1 * du2) * (1.0f / det));
        }
        f.out = normalize(V3{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z,
            e1.x * e2.y - e1.y * e2.x});
        outward += dot(f.out, (f.a + f.b + f.c) * (1.0f / 3.0f) - center) < 0 ? -1.0f : 1.0f;
        faces.push_back(f);
    }
    for (Face& f : faces) {
        const bool inward = fur ? outward < 0 :
                                  dot(f.out, (f.a + f.b + f.c) * (1.0f / 3.0f) - center) < 0;
        if (inward) {
            f.out = f.out * -1.0f;
        }
    }

    // The coat shows on top: back, neck and flanks. No strands on the muzzle, belly or legs.
    float low = 1e30f, high = -1e30f, rear = 1e30f, front = -1e30f;
    // The mane: top of the neck, with longer and looser tufts than the rest of the coat.
    const V3 aside{forward.z, 0.0f, -forward.x};
    float left = 1e30f, right = -1e30f;
    const auto mane = [&](V3 p) {
        const float along = (dot(p, forward) - rear) / std::max(front - rear, 1.0f);
        // Only the ridge along the middle: the sides of the neck are ordinary short coat.
        const float off = std::fabs(dot(p, aside) - (left + right) * 0.5f);
        return p.y > low + 0.72f * (high - low) && along > 0.58f && along < 0.82f &&
               off < (right - left) * 0.255f;
    };
    // The tail: the rearmost part above the paws, bushy all around.
    const auto tail = [&](V3 p) {
        const float along = (dot(p, forward) - rear) / std::max(front - rear, 1.0f);
        return p.y > low + 0.25f * (high - low) && along < 0.2f;
    };
    if (fur) {
        for (const Face& f : faces) {
            for (const V3 p : {f.a, f.b, f.c}) {
                low = std::min(low, p.y);
                high = std::max(high, p.y);
                rear = std::min(rear, dot(p, forward));
                front = std::max(front, dot(p, forward));
                left = std::min(left, dot(p, aside));
                right = std::max(right, dot(p, aside));
            }
        }
        // Faces near the top must point up; flip everything if the winding says otherwise.
        float upward = 0;
        for (const Face& f : faces) {
            if ((f.a.y + f.b.y + f.c.y) / 3.0f > low + 0.7f * (high - low)) {
                upward += f.out.y;
            }
        }
        total = 0;
        for (size_t i = 0; i < faces.size(); ++i) {
            Face& f = faces[i];
            if (upward < 0) {
                f.out = f.out * -1.0f;
            }
            const V3 middle = (f.a + f.b + f.c) * (1.0f / 3.0f);
            const bool wanted = tail(middle) ||
                (middle.y > low + 0.42f * (high - low) && f.out.y > -0.25f &&
                    dot(middle, forward) < front - 0.2f * (front - rear));
            const float size = length(V3{(f.b - f.a).y * (f.c - f.a).z - (f.b - f.a).z * (f.c - f.a).y,
                (f.b - f.a).z * (f.c - f.a).x - (f.b - f.a).x * (f.c - f.a).z,
                (f.b - f.a).x * (f.c - f.a).y - (f.b - f.a).y * (f.c - f.a).x}) * 0.5f;
            const float density = tail(middle) ? 2.0f :
                (mane(middle) ? 2.5f : 1.0f) * (0.3f + 0.7f * std::max(f.out.y, 0.0f));
            total += wanted ? size * density : 0.0f;
            area[i] = total;
        }
        if (total <= 0) {
            return;
        }
    }

    float upright_u = 0, upright_v = 0;
    for (const Face& f : faces) {
        upright_u += std::fabs(f.along_u.y);
        upright_v += std::fabs(f.along_v.y);
    }
    std::vector<V3> flow;
    flow.reserve(faces.size());
    for (const Face& f : faces) {
        V3 d = upright_u > upright_v ? f.along_u : f.along_v;
        if (dot(d, V3{forward.x * 0.6f, -1.0f, forward.z * 0.6f}) < 0) {
            d = d * -1.0f;
        }
        flow.push_back(d);
    }

    float bottom = 1e30f;
    for (const Face& f : faces) {
        bottom = std::min({bottom, f.a.y, f.b.y, f.c.y});
    }

    std::mt19937 rng(7);
    std::uniform_real_distribution<float> random(0.0f, 1.0f);
    hair.strands.resize(count);
    for (Strand& s : hair.strands) {
        const size_t index = std::min<size_t>(
            std::lower_bound(area.begin(), area.end(), random(rng) * total) - area.begin(),
            sources.size() - 1);
        std::copy(sources[index].v, sources[index].v + 3, s.corner);
        float u = random(rng), v = random(rng);
        if (u + v > 1.0f) {
            u = 1.0f - u;
            v = 1.0f - v;
        }
        s.bary[0] = 1.0f - u - v;
        s.bary[1] = u;
        s.bary[2] = v;
        s.shade = 0.93f + 0.14f * random(rng);

        const V3 root = root_of(model, s);
        const V3 down{0, -1, 0};
        const V3 jitter{random(rng) - 0.5f, random(rng) - 0.5f, random(rng) - 0.5f};
        const V3 offset = root - center;
        const float ahead = dot(offset, forward);
        const auto ramp = [](float x) { return std::clamp(x, 0.0f, 1.0f); };
        s.freedom = fur ? 0.6f :
                          ramp((ahead - 4.0f) / 3.0f) * ramp((10.0f - offset.y) / 4.0f);
        const bool inMane = fur && mane(root);
        if (inMane) {
            s.freedom = 0.9f;
        }
        const bool inTail = fur && tail(root);
        const float segment = strandLength * (inMane ? 2.0f : inTail ? 1.6f : fur ? 0.3f : 1.0f) * (0.7f + 0.6f * random(rng)) /
            static_cast<float>(kPoints - 1);
        Mtx m;
        characters::draw_matrix(model, s.corner[0].matrix, m);
        V3 point = root;
        V3 surface = root;
        V3 normal = faces[index].out;
        V3 painted = flow[index];
        s.point[0] = root;
        s.rest[0] = s.home[0] = {};
        s.normal = rotate_inverse(m, normal);
        for (int k = 1; k < kPoints; ++k) {
            const float t = static_cast<float>(k) / (kPoints - 1);
            const V3 wish = painted + down * 0.15f;
            const V3 comb = normalize(wish - normal * dot(wish, normal) + jitter * 0.08f);
            const V3 wanted = surface + comb * segment;
            if (fur) {
                const V3 back = forward * -1.0f;
                // Run along the direction the fur is painted (the blades of the mane), not across
                // it: whichever texture axis points most toward the tail.
                const Face& skin = faces[index];
                V3 axis = std::fabs(dot(skin.along_u, back)) > std::fabs(dot(skin.along_v, back)) ?
                              skin.along_u :
                              skin.along_v;
                if (dot(axis, back) < 0) {
                    axis = axis * -1.0f;
                }
                if (std::fabs(dot(axis, back)) < 0.3f) {
                    axis = back;
                }
                const V3 along = normalize(axis - normal * dot(axis, normal) + down * 0.2f);
                const float lift = inTail ? 0.4f : 0.18f;
                point = point + normalize(along + normal * (lift * (1.0f - t)) + down * (0.15f * t) +
                                          jitter * 0.08f) * segment;
                surface = root;
            } else {
                float best = 1e30f;
                V3 on = wanted;
                for (const Face& f : faces) {
                    const V3 q = closest_point(wanted, f.a, f.b, f.c);
                    const float d = dot(q - wanted, q - wanted);
                    if (d < best) {
                        best = d;
                        on = q;
                        normal = f.out;
                        painted = flow[&f - faces.data()];
                    }
                }
                surface = on;
                point = on + normal * (0.05f + 0.12f * t);
                point.y = std::max(point.y, bottom - 0.2f);
            }
            s.point[k] = point;
            if (inMane) {
                // Raised so it covers the model's own tufts. Their normals face either way, so
                // the lift also leans upwards.
                const V3 up = normalize(faces[index].out * 0.5f + V3{0.0f, 1.0f, 0.0f});
                s.point[k] = point + up * (maneHeight * std::sqrt(t));
            }
            s.rest[k] = rotate_inverse(m, s.point[k] - root);
            s.home[k] = rotate_inverse(m, surface - root);
        }
    }

    if (fur) {
        // Neighbouring strands meet at their tips, forming pointed locks of fur.
        std::map<std::array<int, 3>, size_t> locksByCell;
        for (size_t i = 0; i < hair.strands.size(); ++i) {
            Strand& s = hair.strands[i];
            const V3 root = s.point[0];
            const std::array<int, 3> cell{static_cast<int>(std::floor(root.x / 5.0f)),
                static_cast<int>(std::floor(root.y / 5.0f)),
                static_cast<int>(std::floor(root.z / 5.0f))};
            const auto [at, leads] = locksByCell.emplace(cell, i);
            if (leads) {
                continue;
            }
            const Strand& lead = hair.strands[at->second];
            Mtx m;
            characters::draw_matrix(model, s.corner[0].matrix, m);
            for (int k = 1; k < kPoints; ++k) {
                const float t = static_cast<float>(k) / (kPoints - 1);
                s.point[k] = s.point[k] + (lead.point[k] - s.point[k]) * (0.75f * t);
                s.rest[k] = rotate_inverse(m, s.point[k] - root);
            }
        }
        return;
    }
    constexpr float kReach = 2.6f;
    constexpr size_t kPerLock = 60;
    std::vector<size_t> leaders;
    const auto add_leaders = [&](size_t wanted, auto&& in_zone) {
        while (leaders.size() < wanted) {
            size_t pick = count;
            float farthest = kReach * kReach;
            for (size_t i = 0; i < count; ++i) {
                const V3 offset = hair.strands[i].point[0] - center;
                if (!in_zone(hair.strands[i], offset)) {
                    continue;
                }
                float nearest = 1e30f;
                for (const size_t l : leaders) {
                    const V3 d = hair.strands[l].point[0] - hair.strands[i].point[0];
                    nearest = std::min(nearest, dot(d, d));
                }
                if (leaders.empty()) {
                    nearest = dot(offset, forward) + 1000.0f;
                }
                if (nearest > farthest) {
                    farthest = nearest;
                    pick = i;
                }
            }
            if (pick == count) {
                break;
            }
            leaders.push_back(pick);
        }
    };
    add_leaders(locks <= 4 ? locks : (locks * 3 + 2) / 5,
        [](const Strand& s, V3) { return s.freedom > 0.5f; });
    add_leaders(locks <= 4 ? 0 : locks, [&](const Strand&, V3 offset) {
        return dot(offset, forward) < -6.0f && offset.y < 0.0f;
    });

    std::vector<size_t> members(leaders.size(), 0);
    std::vector<float> tone(leaders.size());
    for (float& t : tone) {
        t = 0.94f + 0.16f * random(rng);
    }
    std::vector<Strand> kept;
    for (Strand& s : hair.strands) {
        const V3 root = s.point[0];
        size_t lead = leaders.size();
        float best = kReach * kReach;
        for (size_t j = 0; j < leaders.size(); ++j) {
            const V3 d = hair.strands[leaders[j]].point[0] - root;
            if (dot(d, d) < best) {
                best = dot(d, d);
                lead = j;
            }
        }
        if (lead == leaders.size() || members[lead] >= kPerLock) {
            continue;
        }
        ++members[lead];
        const Strand& g = hair.strands[leaders[lead]];
        Strand strand = s;
        Mtx m;
        characters::draw_matrix(model, s.corner[0].matrix, m);
        for (int k = 1; k < kPoints; ++k) {
            const float t = static_cast<float>(k) / (kPoints - 1);
            strand.point[k] = s.point[k] + (g.point[k] - s.point[k]) * (0.45f * t);
            strand.rest[k] = rotate_inverse(m, strand.point[k] - root);
        }
        strand.shade = tone[lead] * (0.96f + 0.08f * random(rng));
        kept.push_back(strand);
    }
    hair.strands = std::move(kept);
}

// Strands follow the animated head exactly, with a small springy offset on top.
inline void simulate(Hair& hair, const Settings& settings, float elapsed) {
    hair.accumulator = std::min(hair.accumulator + elapsed, 4 * kStep);
    const int steps = static_cast<int>(hair.accumulator / kStep);
    hair.accumulator -= steps * kStep;
    hair.time += elapsed;

    for (Strand& s : hair.strands) {
        const V3 root = root_of(hair.model, s);
        Mtx m;
        characters::draw_matrix(hair.model, s.corner[0].matrix, m);
        const float phase = s.shade * 23.0f + (root.x + root.z) * 0.02f;
        const float gust = 0.65f + 0.35f * std::sin(hair.time * 1.3f + phase * 0.2f) *
                                       std::sin(hair.time * 0.47f) +
            0.2f * std::sin(hair.time * 6.1f + phase);
        const V3 wind = settings.wind * (gust * kStep * kStep);
        const float spring = settings.stiffness * (0.7f - 0.42f * s.freedom);
        const float damping = 0.86f;
        s.point[0] = root;
        if (hair.fur) {
            // One pendulum per strand: the tip is simulated and the whole lock turns about its
            // root, so there is no joint or crease along it.
            constexpr int tip = kPoints - 1;
            const V3 rest = rotate(m, s.rest[tip]);
            const float reach = length(rest) * 0.8f;
            const V3 target = root + rest;
            V3 velocity = s.velocity[tip];
            V3 offset = s.offset[tip];
            if (steps > 0) {
                const V3 travel = target - s.lastTarget[tip];
                if (s.moved && length(travel) < 80.0f) {
                    offset = offset - travel * 0.55f;
                }
                s.lastTarget[tip] = target;
                s.moved = true;
            }
            const V3 pull = wind * 2.5f + V3{0.0f, -0.1f, 0.0f};
            for (int step = 0; step < steps; ++step) {
                velocity = (velocity - offset * (spring * 0.9f) + pull) * 0.9f;
                offset = offset + velocity;
            }
            const float distance = length(offset);
            if (distance > reach) {
                offset = offset * (reach / distance);
                velocity = velocity * 0.6f;
            }
            s.velocity[tip] = velocity;
            s.offset[tip] = offset;
            for (int k = 1; k < kPoints; ++k) {
                const float t = static_cast<float>(k) / tip;
                const V3 styled = rotate(m, s.rest[k]);
                s.point[k] = root + normalize(styled + offset * t) * length(styled);
            }
            continue;
        }
        for (int k = 1; k < kPoints; ++k) {
            const float t = static_cast<float>(k) / (kPoints - 1);
            V3 velocity = s.velocity[k];
            V3 offset = s.offset[k];
            for (int step = 0; step < steps; ++step) {
                velocity = (velocity - offset * spring + wind * t) * damping;
                offset = offset + velocity;
            }
            const float limit = t * (0.4f + 0.6f * s.freedom);
            const float distance = length(offset);
            if (distance > limit) {
                offset = offset * (limit / distance);
                velocity = velocity * 0.6f;
            }
            s.velocity[k] = velocity;
            s.offset[k] = offset;
            s.point[k] = root + rotate(m, s.rest[k]) + offset;
        }
    }
}

// Turns every strand into ribbon vertices (layout matches hair.wgsl).
inline void write_vertices(const Hair& hair, std::vector<Vertex>& out) {
    out.resize(hair.strands.size() * kPoints * 2);
    size_t at = 0;
    for (const Strand& s : hair.strands) {
        Mtx m;
        characters::draw_matrix(hair.model, s.corner[0].matrix, m);
        const V3 normal = normalize(rotate(m, s.normal));
        for (int k = 0; k < kPoints; ++k) {
            const V3 home = s.point[0] + rotate(m, s.home[k]);
            const V3 tangent =
                normalize(s.point[std::min(k + 1, kPoints - 1)] - s.point[std::max(k - 1, 0)]);
            for (const float side : {-1.0f, 1.0f}) {
                out[at++] = Vertex{{s.point[k].x, s.point[k].y, s.point[k].z},
                    static_cast<float>(k) / (kPoints - 1), {tangent.x, tangent.y, tangent.z}, side,
                    s.shade, {home.x, home.y, home.z}, {normal.x, normal.y, normal.z, 0.0f}};
            }
        }
    }
}

// Thin ribbons of some loose strands so the hair casts traced shadows.
inline void append_shadow_triangles(const Hair& hair, std::vector<Tri>& out) {
    for (size_t i = 0; !hair.fur && i < hair.strands.size(); i += 8) {
        const Strand& s = hair.strands[i];
        for (int k = kPoints - 2; s.freedom > 0.5f && k < kPoints; ++k) {
            const V3 a = s.point[k - 1];
            const V3 b = s.point[k];
            const V3 dir = normalize(b - a);
            const V3 side = normalize(V3{dir.z, 0.0f, -dir.x}) * 0.7f;
            const V3 c = a + side;
            out.push_back(Tri{{{a.x, a.y, a.z}, {b.x, b.y, b.z}, {c.x, c.y, c.z}}});
        }
    }
}

}
