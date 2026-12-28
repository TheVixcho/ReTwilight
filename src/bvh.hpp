// Minimal BVH (median split) over a triangle soup, laid out for the WGSL traversal in rt.wgsl.
#pragma once

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <vector>

struct Tri {
    float v[3][3];
    float material = 0.0f;  // collision attribute + 1, or 0 when unknown
};

// Mirror of the WGSL Node struct. Leaves: count > 0, first = first triangle.
// Inner nodes: count == 0, the left child is the next node and first = right child.
struct Node {
    float min[3];
    uint32_t first;
    float max[3];
    uint32_t count;
};
static_assert(sizeof(Node) == 32);

// Mirror of the WGSL Triangle struct: origin plus two edges.
struct PackedTri {
    float v0[4];
    float e1[4];
    float e2[4];
};
static_assert(sizeof(PackedTri) == 48);

struct Bvh {
    std::vector<Node> nodes;
    std::vector<PackedTri> tris;
};

namespace bvh_detail {

constexpr size_t kLeafSize = 4;

inline void build_node(Bvh& out, std::vector<Tri>& tris, size_t begin, size_t end) {
    Node node{{FLT_MAX, FLT_MAX, FLT_MAX}, 0, {-FLT_MAX, -FLT_MAX, -FLT_MAX}, 0};
    float cmin[3] = {FLT_MAX, FLT_MAX, FLT_MAX};
    float cmax[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (size_t i = begin; i < end; ++i) {
        for (int a = 0; a < 3; ++a) {
            const Tri& t = tris[i];
            node.min[a] = std::min({node.min[a], t.v[0][a], t.v[1][a], t.v[2][a]});
            node.max[a] = std::max({node.max[a], t.v[0][a], t.v[1][a], t.v[2][a]});
            const float c = t.v[0][a] + t.v[1][a] + t.v[2][a];
            cmin[a] = std::min(cmin[a], c);
            cmax[a] = std::max(cmax[a], c);
        }
    }

    const size_t index = out.nodes.size();
    out.nodes.push_back(node);
    if (end - begin <= kLeafSize) {
        out.nodes[index].first = static_cast<uint32_t>(out.tris.size());
        out.nodes[index].count = static_cast<uint32_t>(end - begin);
        for (size_t i = begin; i < end; ++i) {
            const Tri& t = tris[i];
            PackedTri p{};
            for (int a = 0; a < 3; ++a) {
                p.v0[a] = t.v[0][a];
                p.e1[a] = t.v[1][a] - t.v[0][a];
                p.e2[a] = t.v[2][a] - t.v[0][a];
            }
            p.e1[3] = t.material;
            out.tris.push_back(p);
        }
        return;
    }

    int axis = 0;
    for (int a = 1; a < 3; ++a) {
        if (cmax[a] - cmin[a] > cmax[axis] - cmin[axis]) {
            axis = a;
        }
    }
    const size_t mid = (begin + end) / 2;
    std::nth_element(tris.begin() + begin, tris.begin() + mid, tris.begin() + end,
        [axis](const Tri& a, const Tri& b) {
            return a.v[0][axis] + a.v[1][axis] + a.v[2][axis] <
                   b.v[0][axis] + b.v[1][axis] + b.v[2][axis];
        });
    build_node(out, tris, begin, mid);
    out.nodes[index].first = static_cast<uint32_t>(out.nodes.size());
    build_node(out, tris, mid, end);
}

}  // namespace bvh_detail

// Joins two trees under a new root. tag marks the second tree's triangles for the shader.
inline Bvh merge_bvh(const Bvh& a, Bvh b, float tag) {
    for (PackedTri& tri : b.tris) {
        tri.v0[3] = tag;
    }
    if (b.nodes.empty()) {
        return a;
    }
    if (a.nodes.empty()) {
        return b;
    }
    Bvh out;
    Node root{};
    for (int i = 0; i < 3; ++i) {
        root.min[i] = std::min(a.nodes[0].min[i], b.nodes[0].min[i]);
        root.max[i] = std::max(a.nodes[0].max[i], b.nodes[0].max[i]);
    }
    root.first = static_cast<uint32_t>(1 + a.nodes.size());
    out.nodes.reserve(1 + a.nodes.size() + b.nodes.size());
    out.nodes.push_back(root);
    const auto append = [&out](const Bvh& part) {
        const auto nodeBase = static_cast<uint32_t>(out.nodes.size());
        const auto triBase = static_cast<uint32_t>(out.tris.size());
        for (Node node : part.nodes) {
            node.first += node.count == 0 ? nodeBase : triBase;
            out.nodes.push_back(node);
        }
        out.tris.insert(out.tris.end(), part.tris.begin(), part.tris.end());
    };
    append(a);
    append(b);
    return out;
}

// Median split keeps the depth at about log2(n / 4), well inside the shader's 32-entry stack.
inline Bvh build_bvh(std::vector<Tri> tris) {
    Bvh out;
    if (!tris.empty()) {
        out.nodes.reserve(tris.size());
        out.tris.reserve(tris.size());
        bvh_detail::build_node(out, tris, 0, tris.size());
    }
    return out;
}
