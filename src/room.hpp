// Visible geometry of an indoor scene (room and props) and the light beams of its windows.
#pragma once

#include "hair.hpp"

#include <array>
#include <map>
#include <string>

namespace room {

using hair::V3;

constexpr float kMirror = 101.0f;  // material tag read by rt.wgsl
constexpr int kMaxBeams = 8;

// A window light: from the window (source) along dir, as wide as the beam mesh.
struct Beam {
    float source[3];
    float radius;
    float dir[3];
    float length;
};

struct Cached {
    std::vector<Tri> tris;
    std::vector<characters::Vertex> beam;  // three per triangle
    uint32_t built = 0;
    uint32_t seen = 0;
};

inline std::map<J3DModel*, Cached> g_models;
inline uint32_t g_frame = 0;

inline bool contains(const char* name, const char* part) { return std::strstr(name, part) != nullptr; }

// Decodes a rigid model while the game is drawing it, so no pointer is used after it dies.
inline void on_model(J3DModel* model) {
    Cached& entry = g_models[model];
    entry.seen = g_frame;
    if (entry.built != 0 && g_frame - entry.built < 15) {
        return;
    }
    entry.built = g_frame;
    entry.tris.clear();
    entry.beam.clear();
    J3DModelData* data = model->getModelData();
    for (u16 i = 0; i < data->getMaterialNum(); ++i) {
        const char* name = data->getMaterialName()->getName(i);
        J3DMaterial* material = data->getMaterialNodePointer(i);
        const std::vector<J3DShape*> only{material->getShape()};
        if (contains(name, "Sunbeam")) {
            characters::for_each_triangle(model,
                [&entry](const characters::Vertex& a, const characters::Vertex& b,
                    const characters::Vertex& c) {
                    entry.beam.insert(entry.beam.end(), {a, b, c});
                },
                &only, true);
            continue;
        }
        // Sky, painted shadows and see-through materials block no light.
        if (std::strncmp(name, "vr", 2) == 0 || contains(name, "Kage") ||
            (material->getMaterialMode() & 4) != 0)
        {
            continue;
        }
        const float tag = contains(name, "mirror") ? kMirror : 0.0f;
        characters::for_each_triangle(model,
            [&entry, tag](const characters::Vertex& a, const characters::Vertex& b,
                const characters::Vertex& c) {
                Tri tri;
                for (int r = 0; r < 3; ++r) {
                    tri.v[0][r] = a.world[r];
                    tri.v[1][r] = b.world[r];
                    tri.v[2][r] = c.world[r];
                }
                tri.material = tag;
                entry.tris.push_back(tri);
            },
            &only, true);
    }
}

// Once per frame: forgets models the game stopped drawing and returns the rest.
inline void gather(std::vector<Tri>& out) {
    ++g_frame;
    for (auto it = g_models.begin(); it != g_models.end();) {
        if (g_frame - it->second.seen > 90) {
            it = g_models.erase(it);
            continue;
        }
        out.insert(out.end(), it->second.tris.begin(), it->second.tris.end());
        ++it;
    }
}

// One beam per connected piece of the beam meshes; texture v runs from the window outwards.
inline uint32_t beams(Beam out[kMaxBeams]) {
    uint32_t count = 0;
    for (const auto& [model, entry] : g_models) {
        const auto& v = entry.beam;
        std::vector<size_t> parent(v.size());
        for (size_t i = 0; i < v.size(); ++i) parent[i] = i;
        const auto find = [&parent](size_t i) {
            while (parent[i] != i) i = parent[i] = parent[parent[i]];
            return i;
        };
        std::map<std::array<int, 3>, size_t> corners;
        for (size_t i = 0; i < v.size(); ++i) {
            parent[find(i)] = find(i - i % 3);
            const std::array<int, 3> key{int(std::lround(v[i].world[0])),
                int(std::lround(v[i].world[1])), int(std::lround(v[i].world[2]))};
            const auto [at, added] = corners.emplace(key, i);
            if (!added) parent[find(i)] = find(at->second);
        }
        std::map<size_t, std::vector<size_t>> pieces;
        for (size_t i = 0; i < v.size(); ++i) pieces[find(i)].push_back(i);

        for (const auto& [id, piece] : pieces) {
            V3 ends[2];
            int n[2] = {};
            for (const size_t i : piece) {
                const int side = v[i].uv[1] < 0.5f ? 0 : 1;
                ends[side] = ends[side] + V3{v[i].world[0], v[i].world[1], v[i].world[2]};
                ++n[side];
            }
            if (n[0] == 0 || n[1] == 0) continue;
            const V3 source = ends[0] * (1.0f / n[0]);
            const V3 axis = ends[1] * (1.0f / n[1]) - source;
            const float length = hair::length(axis);
            if (length < 50.0f || axis.y >= 0.0f) continue;
            const V3 dir = axis * (1.0f / length);
            float radius = 0.0f;
            for (const size_t i : piece) {
                if (v[i].uv[1] >= 0.5f) continue;
                const V3 d = V3{v[i].world[0], v[i].world[1], v[i].world[2]} - source;
                radius = std::max(radius, hair::length(d - dir * hair::dot(d, dir)));
            }
            if (radius < 5.0f) continue;
            // Crossed sheets of one shaft count once.
            bool known = false;
            for (uint32_t k = 0; k < count && !known; ++k) {
                const V3 d = source - V3{out[k].source[0], out[k].source[1], out[k].source[2]};
                known = hair::length(d) < out[k].radius;
            }
            if (!known && count < kMaxBeams) {
                out[count++] = {{source.x, source.y, source.z}, radius, {dir.x, dir.y, dir.z}, length};
            }
        }
    }
    return count;
}

}  // namespace room
