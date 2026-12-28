// Display list reader copied from Aurora: the game does not export it to mods on every platform.
//
// The MIT License
//
// Copyright (c) 2022 Luke Street
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "global.h"

#include <aurora/dl.hpp>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/gx/GXCommandList.h>

#include <cstring>

namespace aurora::gx::dl {
namespace {

// Reads a big-endian unsigned value.
template <typename T>
T read_bits(const u8* p) {
    u32 value = 0;
    for (size_t i = 0; i < sizeof(T); ++i) {
        value = (value << 8) | p[i];
    }
    return static_cast<T>(value);
}

u8 comp_type_size(GXAttr attr, GXCompType type) noexcept {
  switch (attr) {
  case GX_VA_PNMTXIDX:
  case GX_VA_TEX0MTXIDX:
  case GX_VA_TEX1MTXIDX:
  case GX_VA_TEX2MTXIDX:
  case GX_VA_TEX3MTXIDX:
  case GX_VA_TEX4MTXIDX:
  case GX_VA_TEX5MTXIDX:
  case GX_VA_TEX6MTXIDX:
  case GX_VA_TEX7MTXIDX:
    return 1;
  case GX_VA_CLR0:
  case GX_VA_CLR1:
    switch (type) {
    case GX_RGB565:
    case GX_RGBA4:
      return 2;
    case GX_RGB8:
    case GX_RGBA6:
      return 3;
    case GX_RGBX8:
    case GX_RGBA8:
      return 4;
    }
  default:
    switch (type) {
    case GX_U8:
    case GX_S8:
      return 1;
    case GX_U16:
    case GX_S16:
      return 2;
    case GX_F32:
      return 4;
    default:
      return 0;
    }
  }
}

u8 comp_cnt_count(GXAttr attr, GXCompCnt cnt) noexcept {
  switch (attr) {
  case GX_VA_PNMTXIDX:
  case GX_VA_TEX0MTXIDX:
  case GX_VA_TEX1MTXIDX:
  case GX_VA_TEX2MTXIDX:
  case GX_VA_TEX3MTXIDX:
  case GX_VA_TEX4MTXIDX:
  case GX_VA_TEX5MTXIDX:
  case GX_VA_TEX6MTXIDX:
  case GX_VA_TEX7MTXIDX:
    return 1;
  case GX_VA_POS:
    switch (cnt) {
    case GX_POS_XY:
      return 2;
    case GX_POS_XYZ:
      return 3;
    default:
      break;
    }
    break;
  case GX_VA_NRM:
    switch (cnt) {
    case GX_NRM_XYZ:
      return 3;
    case GX_NRM_NBT:
    case GX_NRM_NBT3:
      return 9;
    default:
      break;
    }
    break;
  case GX_VA_CLR0:
  case GX_VA_CLR1:
    return 1;
  case GX_VA_TEX0:
  case GX_VA_TEX1:
  case GX_VA_TEX2:
  case GX_VA_TEX3:
  case GX_VA_TEX4:
  case GX_VA_TEX5:
  case GX_VA_TEX6:
  case GX_VA_TEX7:
    switch (cnt) {
    case GX_TEX_S:
      return 1;
    case GX_TEX_ST:
      return 2;
    default:
      break;
    }
    break;
  default:
    break;
  }
  return 0;
}

bool is_draw_opcode(u8 opcode) {
  return opcode == GX_QUADS || opcode == GX_TRIANGLES || opcode == GX_TRIANGLESTRIP || opcode == GX_TRIANGLEFAN ||
         opcode == GX_LINES || opcode == GX_LINESTRIP || opcode == GX_POINTS;
}

std::optional<VtxLayout> compute_layout(const GXVtxDescList* desc, const GXVtxAttrFmtList* fmt) {
  GXAttrType attrTypes[GX_VA_TEX7 + 1]{};
  for (; desc->attr != GX_VA_NULL; ++desc) {
    if (desc->attr < GX_VA_PNMTXIDX || desc->attr > GX_VA_TEX7) {
      return std::nullopt;
    }
    switch (desc->type) {
    case GX_NONE:
    case GX_DIRECT:
    case GX_INDEX8:
    case GX_INDEX16:
      break;
    default:
      return std::nullopt;
    }
    attrTypes[desc->attr] = desc->type;
  }

  const GXVtxAttrFmtList* attrFmts[GX_VA_TEX7 + 1]{};
  for (; fmt != nullptr && fmt->attr != GX_VA_NULL; ++fmt) {
    if (fmt->attr < GX_VA_POS || fmt->attr > GX_VA_TEX7) {
      return std::nullopt;
    }
    attrFmts[fmt->attr] = fmt;
  }

  VtxLayout out{};
  u32 stride = 0;
  for (u32 i = GX_VA_PNMTXIDX; i <= GX_VA_TEX7; ++i) {
    const auto attr = static_cast<GXAttr>(i);
    const auto attrType = attrTypes[i];
    u32 size = 0;
    switch (attrType) {
    case GX_NONE:
      continue;
    case GX_DIRECT: {
      if (attr >= GX_VA_PNMTXIDX && attr <= GX_VA_TEX7MTXIDX) {
        size = 1;
        break;
      }
      const auto* attrFmt = attrFmts[attr];
      if (attrFmt == nullptr) {
        return std::nullopt;
      }
      size = comp_type_size(attr, attrFmt->type) * comp_cnt_count(attr, attrFmt->cnt);
      break;
    }
    case GX_INDEX8:
      size = 1;
      break;
    case GX_INDEX16:
      size = 2;
      break;
    default:
      return std::nullopt;
    }
    if (attr == GX_VA_NRM && (attrType == GX_INDEX8 || attrType == GX_INDEX16)) {
      // GX_NRM_NBT3 normals are three separate indices
      const auto* attrFmt = attrFmts[GX_VA_NRM];
      if (attrFmt != nullptr && attrFmt->cnt == GX_NRM_NBT3) {
        size *= 3;
      }
    }
    auto& outAttr = out.attrs[attr];
    outAttr.offset = static_cast<u8>(stride);
    outAttr.size = static_cast<u8>(size);
    outAttr.type = attrType;
    stride += size;
    if (stride > 0xFF) {
      return std::nullopt;
    }
  }
  if (stride == 0) {
    return std::nullopt;
  }
  out.stride = static_cast<u8>(stride);
  return out;
}
}  // namespace

u16 DrawCmd::attr_idx(u32 vtxIdx, GXAttr attr) const {
  const auto& a = layout->attrs[attr];
  const u8* ptr = vertices + vtxIdx * layout->stride + a.offset;
  switch (a.type) {
  case GX_INDEX8:
  case GX_DIRECT: // *MTXIDX only
    return read_bits<u8>(ptr);
  case GX_INDEX16:
    return read_bits<u16>(ptr);
  default:
    return 0;
  }
}

u16 DrawCmd::index(u32 i) const {
  u16 value;
  std::memcpy(&value, &indices[i * sizeof(u16)], sizeof(value));
  return value;
}

Reader::Reader(const u8* dl, u32 size, const GXVtxDescList* desc, const VtxFmtLists* fmts)
: mData(dl), mSize(size), mDesc(desc), mFmts(fmts) {}

const VtxLayout* Reader::layout(GXVtxFmt fmt) {
  if (!mLayoutComputed[fmt]) {
    mLayoutComputed[fmt] = true;
    if (mDesc != nullptr) {
      mLayouts[fmt] = compute_layout(mDesc, mFmts != nullptr ? (*mFmts)[fmt] : nullptr);
    }
  }
  return mLayouts[fmt].has_value() ? &*mLayouts[fmt] : nullptr;
}

std::optional<Command> Reader::next() {
  if (mFailed || mPos >= mSize) {
    return std::nullopt;
  }

  const u32 start = mPos;
  const u8 cmd = mData[start];
  const u8 opcode = cmd & GX_OPCODE_MASK;

  const auto fail = [&](const char*) -> std::optional<Command> {
    mFailed = true;
    return std::nullopt;
  };
  const auto passthrough = [&](const u32 cmdSize) -> std::optional<Command> {
    if (start + cmdSize > mSize) {
      return fail("command overrun");
    }
    mPos = start + cmdSize;
    return Command{Command::Kind::Passthrough, mData + start, cmdSize, {}};
  };

  switch (opcode) {
  case GX_NOP:
  case GX_CMD_INVL_VC:
    return passthrough(1);
  case GX_LOAD_BP_REG & GX_OPCODE_MASK:
    return passthrough(5);
  case GX_LOAD_CP_REG:
    return passthrough(6);
  case GX_LOAD_XF_REG: {
    if (start + 5 > mSize) {
      return fail("XF load overrun");
    }
    const u32 count = read_bits<u16>(mData + start + 1) + 1;
    return passthrough(5 + count * 4);
  }
  case GX_LOAD_INDX_A:
  case GX_LOAD_INDX_B:
  case GX_LOAD_INDX_C:
  case GX_LOAD_INDX_D:
    return passthrough(5);
  case GX_CMD_CALL_DL:
    return passthrough(9);
  case GX_AURORA: {
    if (start + 3 > mSize) {
      return fail("Aurora subcommand overrun");
    }
    if (read_bits<u16>(mData + start + 1) != GX_AURORA_DRAW_INDEXED) {
      return fail("unsupported Aurora subcommand");
    }
    if (start + 10 > mSize) {
      return fail("DRAW_INDEXED header overrun");
    }
    const u8 drawCmd = mData[start + 3];
    const auto fmt = static_cast<GXVtxFmt>(drawCmd & GX_VAT_MASK);
    const u16 vtxCount = read_bits<u16>(mData + start + 4);
    const u32 indexCount = read_bits<u32>(mData + start + 6);
    const VtxLayout* lo = layout(fmt);
    if (lo == nullptr) {
      return fail("no layout for DRAW_INDEXED vertex format");
    }
    const u32 idxBytes = indexCount * sizeof(u16);
    const u32 cmdSize = 10 + idxBytes + vtxCount * lo->stride;
    if (start + cmdSize > mSize) {
      return fail("DRAW_INDEXED data overrun");
    }
    mPos = start + cmdSize;
    return Command{
        Command::Kind::DrawIndexed,
        mData + start,
        cmdSize,
        DrawCmd{
            static_cast<GXPrimitive>(drawCmd & GX_OPCODE_MASK),
            fmt,
            vtxCount,
            mData + start + 10 + idxBytes,
            lo,
            mData + start + 10,
            indexCount,
        },
    };
  }
  default: {
    if (!is_draw_opcode(opcode)) {
      return fail("unknown opcode");
    }
    if (start + 3 > mSize) {
      return fail("draw header overrun");
    }
    const auto fmt = static_cast<GXVtxFmt>(cmd & GX_VAT_MASK);
    const u16 vtxCount = read_bits<u16>(mData + start + 1);
    const VtxLayout* lo = layout(fmt);
    if (lo == nullptr) {
      return fail("no layout for draw vertex format");
    }
    const u32 cmdSize = 3 + vtxCount * lo->stride;
    if (start + cmdSize > mSize) {
      return fail("draw data overrun");
    }
    mPos = start + cmdSize;
    return Command{
        Command::Kind::Draw,
        mData + start,
        cmdSize,
        DrawCmd{
            static_cast<GXPrimitive>(opcode),
            fmt,
            vtxCount,
            mData + start + 3,
            lo,
            nullptr,
            0,
        },
    };
  }
  }
}

}  // namespace aurora::gx::dl
