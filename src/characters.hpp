// World-space triangles of animated J3D models, skinned on the CPU for the ray tracing BVH.
#pragma once

#include "JSystem/J3DGraphAnimator/J3DModel.h"
#include "JSystem/J3DGraphAnimator/J3DModelData.h"
#include "JSystem/J3DGraphBase/J3DShape.h"
#include "JSystem/J3DGraphBase/J3DShapeDraw.h"
#include "JSystem/J3DGraphBase/J3DShapeMtx.h"
#include "JSystem/J3DGraphBase/J3DVertex.h"
#include <aurora/dl.hpp>
#include "dusk/interp/frame_interpolation.h"

#include "bvh.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace characters {

// Decodes one model-space position. Vertex arrays are already native endian on PC.
inline bool read_position(const J3DVertexData& data, const void* array, u32 index, Vec& out) {
    const u32 stride = data.getVtxArrStride(GX_VA_POS);
    if (index >= data.getVtxArrNum(GX_VA_POS)) {
        return false;
    }
    const u8* source = static_cast<const u8*>(array) + index * stride;
    if (data.getVtxPosType() == GX_F32) {
        std::memcpy(&out, source, sizeof(out));
        return true;
    }
    if (data.getVtxPosType() == GX_S16) {
        s16 raw[3];
        std::memcpy(raw, source, sizeof(raw));
        const float scale = 1.0f / static_cast<float>(1 << data.getVtxPosFrac());
        out = Vec{raw[0] * scale, raw[1] * scale, raw[2] * scale};
        return true;
    }
    return false;
}

struct Vertex {
    Vec local;     // model space
    u16 matrix;    // draw matrix index
    float world[3];
    float uv[2];  // first texture coordinate, zero when the model has none
};

// Texture coordinates show which way the painted hair runs.
inline void read_uv(const J3DVertexData& data, u32 index, float out[2]) {
    const void* array = data.getVtxTexCoordArray(0);
    if (array == nullptr || index >= data.getVtxArrNum(GX_VA_TEX0)) {
        return;
    }
    const u8* source =
        static_cast<const u8*>(array) + index * data.getVtxArrStride(GX_VA_TEX0);
    for (const GXVtxAttrFmtList* f = data.getVtxAttrFmtList(); f->attr != GX_VA_NULL; ++f) {
        if (f->attr != GX_VA_TEX0) {
            continue;
        }
        if (f->type == GX_F32) {
            std::memcpy(out, source, 2 * sizeof(float));
        } else if (f->type == GX_S16) {
            s16 raw[2];
            std::memcpy(raw, source, sizeof(raw));
            const float scale = 1.0f / static_cast<float>(1 << f->frac);
            out[0] = raw[0] * scale;
            out[1] = raw[1] * scale;
        }
        return;
    }
}

// Between game ticks Dusklight draws a smoothed pose. Return that one, so whatever is built from
// the matrices stays glued to the animation on screen.
inline void presented(MtxP source, Mtx out) {
    if (!dusk::interp::is_presentation_active() || !dusk::interp::lookup_replacement(source, out)) {
        std::memcpy(out, source, sizeof(Mtx));
    }
}

inline void draw_matrix(J3DModel* model, u16 drawIndex, Mtx out) {
    J3DModelData* data = model->getModelData();
    const u16 index = data->getDrawMtxIndex(drawIndex);
    // Joint and weight envelope matrices are both model-to-world.
    presented(data->getDrawMtxFlag(drawIndex) == 0 ? model->getAnmMtx(index) :
                                                     model->getWeightAnmMtx(index),
        out);
}

inline void transform(const MtxP m, const Vec& p, float out[3]) {
    for (int r = 0; r < 3; ++r) {
        out[r] = m[r][0] * p.x + m[r][1] * p.y + m[r][2] * p.z + m[r][3];
    }
}

// Calls visit(a, b, c) for every visible triangle of the model in its current pose.
template <typename F>
void for_each_triangle(J3DModel* model, F&& visit, const std::vector<J3DShape*>* only = nullptr) {
    J3DModelData* modelData = model->getModelData();
    J3DVertexData& vertices = modelData->getVertexData();
    const void* positions = model->getVertexBuffer()->getCurrentVtxPos();
    if (positions == nullptr) {
        positions = vertices.getVtxPosArray();
    }
    // CPU-skinned buffers hold already transformed data in another layout; not handled.
    if (positions == nullptr || model->isCpuSkinningOn()) {
        return;
    }

    std::vector<Vertex> decoded;
    std::vector<bool> valid;
    for (u16 s = 0; s < modelData->getShapeNum(); ++s) {
        J3DShape* shape = modelData->getShapeNodePointer(s);
        if (shape->checkFlag(J3DShpFlag_Visible) || shape->checkFlag(J3DShpFlag_Hidden)) {
            continue;  // "Visible" is the flag hide() sets
        }
        if (only != nullptr && std::find(only->begin(), only->end(), shape) == only->end()) {
            continue;
        }

        u16 slots[10] = {};
        for (u16 g = 0; g < shape->getMtxGroupNum(); ++g) {
            const J3DShapeMtx* shapeMtx = shape->getShapeMtx(g);
            for (u16 i = 0; i < shapeMtx->getUseMtxNum() && i < 10; ++i) {
                const u16 index = shapeMtx->getUseMtxIndex(i);
                if (index != 0xffff) {
                    slots[i] = index;
                }
            }

            const J3DShapeDraw* draw = shape->getShapeDraw(g);
            aurora::gx::dl::Reader reader(
                draw->getDisplayList(), draw->getDisplayListSize(), shape->getVtxDesc());
            while (const auto command = reader.next()) {
                if (command->kind == aurora::gx::dl::Command::Kind::Passthrough) {
                    continue;
                }
                const aurora::gx::dl::DrawCmd& cmd = command->draw;
                decoded.assign(cmd.vtxCount, Vertex{});
                valid.assign(cmd.vtxCount, false);
                for (u16 v = 0; v < cmd.vtxCount; ++v) {
                    const u32 slot = cmd.layout->attrs[GX_VA_PNMTXIDX].type != GX_NONE ?
                                         cmd.attr_idx(v, GX_VA_PNMTXIDX) / 3 :
                                         0;
                    if (slot >= 10 || slots[slot] >= modelData->getDrawMtxNum()) {
                        continue;
                    }
                    Vertex& vertex = decoded[v];
                    vertex.matrix = slots[slot];
                    if (!read_position(
                            vertices, positions, cmd.attr_idx(v, GX_VA_POS), vertex.local))
                    {
                        continue;
                    }
                    if (cmd.layout->attrs[GX_VA_TEX0].type != GX_NONE) {
                        read_uv(vertices, cmd.attr_idx(v, GX_VA_TEX0), vertex.uv);
                    }
                    Mtx matrix;
                    draw_matrix(model, vertex.matrix, matrix);
                    transform(matrix, vertex.local, vertex.world);
                    valid[v] = true;
                }

                const auto emit = [&](u16 a, u16 b, u16 c) {
                    if (a >= cmd.vtxCount || b >= cmd.vtxCount || c >= cmd.vtxCount ||
                        !valid[a] || !valid[b] || !valid[c])
                    {
                        return;
                    }
                    visit(decoded[a], decoded[b], decoded[c]);
                };
                if (command->kind == aurora::gx::dl::Command::Kind::DrawIndexed) {
                    for (u32 i = 0; i + 2 < cmd.indexCount; i += 3) {
                        emit(cmd.index(i), cmd.index(i + 1), cmd.index(i + 2));
                    }
                } else {
                    aurora::gx::dl::expand_triangles(cmd.prim, cmd.vtxCount, emit);
                }
            }
        }
    }
}

inline void append_model(J3DModel* model, std::vector<Tri>& out) {
    for_each_triangle(model, [&out](const Vertex& a, const Vertex& b, const Vertex& c) {
        Tri tri;
        for (int r = 0; r < 3; ++r) {
            tri.v[0][r] = a.world[r];
            tri.v[1][r] = b.world[r];
            tri.v[2][r] = c.world[r];
        }
        out.push_back(tri);
    });
}

}  // namespace characters
