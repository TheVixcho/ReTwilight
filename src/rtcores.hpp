// "RT cores" mode for the sun and moon shadows (experimental, Linux). Each frame:
//   1. a compute pass copies scene depth and normals to a buffer the CPU can read,
//   2. a few frames later our own Vulkan device traces them with VK_KHR_ray_query,
//   3. the result is uploaded and reprojected onto the current image.
// Included by mod.cpp after the shared globals.
#pragma once

#ifdef __linux__
#include "rtcores_vk.hpp"
#endif

#include <atomic>

namespace rtcores {

// Camera and light of one game frame.
struct Frame {
    float world_from_proj[16];
    float world_from_view[16];
    float proj_from_world[16];
    float eye[3];
    float light[3];
    float strength, bias, softness, min_distance;
    uint32_t samples;
    std::shared_ptr<const Bvh> geometry;
};

enum class Status { Untried, Working, Unavailable };
inline std::atomic<Status> g_status{Status::Untried};
inline std::atomic<bool> g_maskReady{false};
inline std::atomic<bool> g_wanted{false};

#ifdef __linux__

enum SlotState { kFree, kCopied, kMapping, kMapped };

struct Slot {
    WGPUBuffer storage = nullptr;
    WGPUBuffer readback = nullptr;
    uint64_t bytes = 0;
    uint32_t width = 0, height = 0;
    std::atomic<int> state{kFree};
    uint64_t order = 0;
    Frame frame;
};

struct Payload {
    WGPUTextureView depth;
    WGPUTextureView normal;
    uint32_t frame;
    uint32_t uniform_offset;  // composite only: current world_from_proj
    uint32_t width, height;   // of the scene targets
};

struct MaskUniforms {
    float proj_from_world[16];
    float eye[3];
    float strength;
};

struct State {
    std::mutex mutex;
    Frame frames[8];
    uint32_t next = 0;
    Slot slots[3];
    uint64_t order = 0;
    rtvk::Tracer tracer;
    std::vector<float> world, characters, output;
    std::shared_ptr<const Bvh> split;
    ResourceBuffer spirv = RESOURCE_BUFFER_INIT;
    ResourceBuffer wgsl = RESOURCE_BUFFER_INIT;
    WGPUComputePipeline extract = nullptr;
    WGPURenderPipeline composite = nullptr;
    uint64_t compositeKey = 0;
    WGPUBuffer sizeUniform = nullptr;
    WGPUBuffer maskUniform = nullptr;
    WGPUTexture mask = nullptr;
    WGPUTextureView maskView = nullptr;
    uint32_t maskWidth = 0, maskHeight = 0;
    GfxComputeTypeHandle computeType = 0;
    GfxDrawTypeHandle drawType = 0;
    int traces = 0;
    uint64_t latency = 0;
};
inline State g;

inline void give_up(const std::string& why) {
    g_status = Status::Unavailable;
    g_maskReady = false;
    const std::string message = "RT cores unavailable, using shaders: " + why;
    svc_log->info(mod_ctx, message.c_str());
}

inline WGPUShaderModule shader(WGPUDevice device) {
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = {static_cast<const char*>(g.wgsl.data), g.wgsl.size};
    WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    desc.nextInChain = &source.chain;
    return wgpuDeviceCreateShaderModule(device, &desc);
}

inline WGPUBuffer make_buffer(WGPUDevice device, uint64_t size, WGPUBufferUsage usage) {
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.usage = usage;
    desc.size = size;
    return wgpuDeviceCreateBuffer(device, &desc);
}

inline void on_mapped(WGPUMapAsyncStatus status, WGPUStringView, void* slot, void*) {
    static_cast<Slot*>(slot)->state = status == WGPUMapAsyncStatus_Success ? kMapped : kFree;
}

// The frame whose trace is in flight.
struct InFlight {
    Frame frame;
    uint32_t width = 0, height = 0;
    uint64_t order = 0;
};
inline InFlight g_flight;

// Step 2: trace the newest finished copy.
inline void trace_slot(Slot& slot) {
    const Frame& frame = slot.frame;
    if (frame.geometry != g.split) {
        g.split = frame.geometry;
        g.world.clear();
        g.characters.clear();
        for (const PackedTri& t : g.split->tris) {
            std::vector<float>& out = t.v0[3] > 0.5f ? g.characters : g.world;
            for (int corner = 0; corner < 3; ++corner) {
                for (int a = 0; a < 3; ++a) {
                    out.push_back(t.v0[a] + (corner == 1 ? t.e1[a] : 0.0f) +
                                  (corner == 2 ? t.e2[a] : 0.0f));
                }
            }
        }
    }
    rtvk::Params params{};
    std::memcpy(params.world_from_proj, frame.world_from_proj, sizeof(params.world_from_proj));
    std::memcpy(params.world_from_view, frame.world_from_view, sizeof(params.world_from_view));
    std::memcpy(params.light, frame.light, sizeof(frame.light));
    params.light[3] = frame.softness;
    std::memcpy(params.eye, frame.eye, sizeof(frame.eye));
    params.eye[3] = frame.bias;
    params.size[0] = slot.width;
    params.size[1] = slot.height;
    params.size[2] = frame.samples;
    params.extra[0] = frame.min_distance;

    const void* pixels = wgpuBufferGetConstMappedRange(slot.readback, 0, slot.bytes);
    if (pixels == nullptr || !g.tracer.trace(g.world, g.characters, pixels, params)) {
        give_up(g.tracer.error);
        return;
    }
    g_flight = {frame, slot.width, slot.height, slot.order};
}

// Upload a finished trace as the mask the composite reads.
inline void publish(const GfxComputeContext* ctx) {
    const Frame& frame = g_flight.frame;
    const InFlight& slot = g_flight;
    g.latency += g.order - slot.order;

    if (g.mask == nullptr || g.maskWidth != slot.width || g.maskHeight != slot.height) {
        if (g.maskView) wgpuTextureViewRelease(g.maskView);
        if (g.mask) wgpuTextureRelease(g.mask);
        WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
        desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
        desc.size = {slot.width, slot.height, 1};
        desc.format = WGPUTextureFormat_RG32Float;
        g.mask = wgpuDeviceCreateTexture(ctx->device, &desc);
        g.maskView = wgpuTextureCreateView(g.mask, nullptr);
        g.maskWidth = slot.width;
        g.maskHeight = slot.height;
    }
    WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    destination.texture = g.mask;
    WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    layout.bytesPerRow = slot.width * 8;
    layout.rowsPerImage = slot.height;
    const WGPUExtent3D extent{slot.width, slot.height, 1};
    wgpuQueueWriteTexture(ctx->queue, &destination, g.output.data(),
        g.output.size() * sizeof(float), &layout, &extent);

    if (g.maskUniform == nullptr) {
        g.maskUniform = make_buffer(ctx->device, sizeof(MaskUniforms),
            WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    }
    MaskUniforms uniforms{};
    std::memcpy(uniforms.proj_from_world, frame.proj_from_world, sizeof(uniforms.proj_from_world));
    std::memcpy(uniforms.eye, frame.eye, sizeof(uniforms.eye));
    uniforms.strength = frame.strength;
    wgpuQueueWriteBuffer(ctx->queue, g.maskUniform, 0, &uniforms, sizeof(uniforms));
    g_maskReady = true;

    if (++g.traces % 300 == 1) {
        char message[200];
        std::snprintf(message, sizeof(message),
            "RT cores: %ux%u, %zu triangles, %.1f frames behind", slot.width, slot.height,
            (g.world.size() + g.characters.size()) / 9,
            static_cast<double>(g.latency) / g.traces);
        svc_log->info(mod_ctx, message);
    }
}

inline void on_compute(
    ModContext*, const GfxComputeContext* ctx, const void* data, size_t size, void*) {
    std::lock_guard lock(g.mutex);
    if (size != sizeof(Payload) || g_status == Status::Unavailable) {
        return;
    }
    Payload payload;
    std::memcpy(&payload, data, sizeof(payload));
    ++g.order;

    if (g_status == Status::Untried) {
        if (!g.tracer.init(g.spirv.data, g.spirv.size)) {
            give_up(g.tracer.error);
            return;
        }
        g_status = Status::Working;
        const std::string message = "RT cores: tracing on " + g.tracer.deviceName;
        svc_log->info(mod_ctx, message.c_str());
    }

    // Last frame's copy has been submitted by now: ask to read it back.
    for (Slot& slot : g.slots) {
        if (slot.state == kCopied) {
            slot.state = kMapping;
            WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
            info.mode = WGPUCallbackMode_AllowSpontaneous;
            info.callback = on_mapped;
            info.userdata1 = &slot;
            wgpuBufferMapAsync(slot.readback, WGPUMapMode_Read, 0, slot.bytes, info);
        }
    }
    if (g.tracer.collect(g.output)) {
        publish(ctx);
    } else if (!g.tracer.error.empty()) {
        give_up(g.tracer.error);
        return;
    }
    Slot* newest = nullptr;
    for (Slot& slot : g.slots) {
        if (slot.state == kMapped && (newest == nullptr || slot.order > newest->order)) {
            newest = &slot;
        }
    }
    if (newest != nullptr) {
        const bool idle = !g.tracer.busy();
        if (idle) {
            trace_slot(*newest);
        }
        // Keep only the newest copy while waiting.
        for (Slot& slot : g.slots) {
            if (slot.state == kMapped && (slot.order < newest->order || idle)) {
                wgpuBufferUnmap(slot.readback);
                slot.state = kFree;
            }
        }
    }

    // Step 1: copy this frame, at half resolution.
    Slot* slot = nullptr;
    for (Slot& s : g.slots) {
        if (s.state == kFree) {
            slot = &s;
            break;
        }
    }
    if (slot == nullptr) {
        return;
    }
    if (g.extract == nullptr) {
        WGPUShaderModule module = shader(ctx->device);
        WGPUComputePipelineDescriptor desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        desc.compute.module = module;
        desc.compute.entryPoint = {"cs_extract", WGPU_STRLEN};
        g.extract = wgpuDeviceCreateComputePipeline(ctx->device, &desc);
        wgpuShaderModuleRelease(module);
        g.sizeUniform = make_buffer(
            ctx->device, 16, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    }
    const uint32_t width = (payload.width + 1) / 2;
    const uint32_t height = (payload.height + 1) / 2;
    const uint64_t bytes = uint64_t(width) * height * 8;
    if (slot->bytes != bytes) {
        if (slot->storage) wgpuBufferRelease(slot->storage);
        if (slot->readback) wgpuBufferRelease(slot->readback);
        slot->storage = make_buffer(
            ctx->device, bytes, WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
        slot->readback = make_buffer(
            ctx->device, bytes, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst);
        slot->bytes = bytes;
    }
    slot->width = width;
    slot->height = height;
    slot->order = g.order;
    slot->frame = g.frames[payload.frame % 8];
    const uint32_t dimensions[4] = {width, height, 0, 0};
    wgpuQueueWriteBuffer(ctx->queue, g.sizeUniform, 0, dimensions, sizeof(dimensions));

    WGPUBindGroupEntry entries[4] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT,
        WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    for (uint32_t i = 0; i < 4; ++i) entries[i].binding = i;
    entries[0].textureView = payload.depth;
    entries[1].textureView = payload.normal;
    entries[2].buffer = slot->storage;
    entries[2].size = bytes;
    entries[3].buffer = g.sizeUniform;
    entries[3].size = 16;
    WGPUBindGroupDescriptor groupDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    groupDesc.layout = wgpuComputePipelineGetBindGroupLayout(g.extract, 0);
    groupDesc.entryCount = 4;
    groupDesc.entries = entries;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(ctx->device, &groupDesc);
    wgpuBindGroupLayoutRelease(groupDesc.layout);
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(ctx->encoder, nullptr);
    wgpuComputePassEncoderSetPipeline(pass, g.extract);
    wgpuComputePassEncoderSetBindGroup(pass, 0, group, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (width + 7) / 8, (height + 7) / 8, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    wgpuCommandEncoderCopyBufferToBuffer(ctx->encoder, slot->storage, 0, slot->readback, 0, bytes);
    wgpuBindGroupRelease(group);
    slot->state = kCopied;
}

// Step 3: lay the traced mask over the current image.
inline void on_composite(
    ModContext*, const GfxDrawContext* ctx, const void* data, size_t size, void*) {
    std::lock_guard lock(g.mutex);
    if (size != sizeof(Payload) || !g_maskReady || g.maskView == nullptr) {
        return;
    }
    Payload payload;
    std::memcpy(&payload, data, sizeof(payload));
    if (g.composite == nullptr || g.compositeKey != ctx->layout.key) {
        if (g.composite) wgpuRenderPipelineRelease(g.composite);
        WGPUShaderModule module = shader(ctx->device);
        const WGPUBlendState multiply{
            .color = {.operation = WGPUBlendOperation_Add,
                .srcFactor = WGPUBlendFactor_Dst,
                .dstFactor = WGPUBlendFactor_Zero},
            .alpha = {.operation = WGPUBlendOperation_Add,
                .srcFactor = WGPUBlendFactor_Zero,
                .dstFactor = WGPUBlendFactor_One},
        };
        WGPUColorTargetState targets[GFX_MAX_COLOR_ATTACHMENTS];
        WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
        fragment.module = module;
        fragment.entryPoint = {"fs_composite", WGPU_STRLEN};
        fragment.targetCount = gfx_init_color_target_states(
            &ctx->layout, targets, &multiply, WGPUColorWriteMask_All);
        fragment.targets = targets;
        WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
        depth.format = ctx->layout.depth_stencil_format;
        depth.depthWriteEnabled = WGPUOptionalBool_False;
        depth.depthCompare = WGPUCompareFunction_Always;
        WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
        desc.vertex.module = module;
        desc.vertex.entryPoint = {"vs_main", WGPU_STRLEN};
        desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        desc.depthStencil = &depth;
        desc.multisample.count = ctx->layout.sample_count;
        desc.fragment = &fragment;
        g.composite = wgpuDeviceCreateRenderPipeline(ctx->device, &desc);
        wgpuShaderModuleRelease(module);
        g.compositeKey = ctx->layout.key;
    }
    WGPUBindGroupEntry entries[4] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT,
        WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    for (uint32_t i = 0; i < 4; ++i) entries[i].binding = 4 + i;
    entries[0].textureView = payload.depth;
    entries[1].textureView = g.maskView;
    entries[2].buffer = g.maskUniform;
    entries[2].size = sizeof(MaskUniforms);
    entries[3].buffer = ctx->uniform_buffer;
    entries[3].offset = payload.uniform_offset;
    entries[3].size = 64;
    WGPUBindGroupDescriptor groupDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    groupDesc.layout = wgpuRenderPipelineGetBindGroupLayout(g.composite, 0);
    groupDesc.entryCount = 4;
    groupDesc.entries = entries;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(ctx->device, &groupDesc);
    wgpuBindGroupLayoutRelease(groupDesc.layout);
    wgpuRenderPassEncoderSetPipeline(ctx->pass, g.composite);
    wgpuRenderPassEncoderSetBindGroup(ctx->pass, 0, group, 0, nullptr);
    wgpuRenderPassEncoderDraw(ctx->pass, 3, 1, 0, 0);
    wgpuBindGroupRelease(group);
}

inline bool initialize() {
    if (svc_resource->load(mod_ctx, "rtcores.spv", &g.spirv) != MOD_OK ||
        svc_resource->load(mod_ctx, "rtcores.wgsl", &g.wgsl) != MOD_OK)
    {
        return false;
    }
    GfxComputeTypeDesc compute = GFX_COMPUTE_TYPE_DESC_INIT;
    compute.label = "rt cores trace";
    compute.callback = on_compute;
    GfxDrawTypeDesc draw = GFX_DRAW_TYPE_DESC_INIT;
    draw.label = "rt cores composite";
    draw.draw = on_composite;
    return svc_gfx->register_compute_type(mod_ctx, &compute, &g.computeType) == MOD_OK &&
           svc_gfx->register_draw_type(mod_ctx, &draw, &g.drawType) == MOD_OK;
}

// Game thread. Returns false while there is no traced mask yet, so the caller draws with shaders.
inline bool submit(const Frame& frame, const GfxResolvedTargets& targets) {
    if (g_status == Status::Unavailable) {
        return false;
    }
    Payload payload{targets.depth, targets.normal, 0, 0, targets.width, targets.height};
    {
        std::lock_guard lock(g.mutex);
        payload.frame = g.next++ % 8;
        g.frames[payload.frame] = frame;
    }
    GfxRange range{0, 0};
    if (svc_gfx->push_uniform(mod_ctx, frame.world_from_proj, 64, &range) != MOD_OK) {
        return false;
    }
    payload.uniform_offset = range.offset;
    svc_gfx->push_compute(mod_ctx, g.computeType, &payload, sizeof(payload));
    if (!g_maskReady) {
        return false;
    }
    svc_gfx->push_draw(mod_ctx, g.drawType, &payload, sizeof(payload));
    return true;
}

inline void shutdown() {
    std::lock_guard lock(g.mutex);
    g_maskReady = false;
    for (Slot& slot : g.slots) {
        // Destroying first finishes any pending map while our callback still exists.
        if (slot.readback) wgpuBufferDestroy(slot.readback);
        if (slot.readback) wgpuBufferRelease(slot.readback);
        if (slot.storage) wgpuBufferRelease(slot.storage);
        slot.readback = slot.storage = nullptr;
        slot.bytes = 0;
        slot.state = kFree;
    }
    if (g.extract) wgpuComputePipelineRelease(g.extract);
    if (g.composite) wgpuRenderPipelineRelease(g.composite);
    if (g.sizeUniform) wgpuBufferRelease(g.sizeUniform);
    if (g.maskUniform) wgpuBufferRelease(g.maskUniform);
    if (g.maskView) wgpuTextureViewRelease(g.maskView);
    if (g.mask) wgpuTextureRelease(g.mask);
    g.extract = nullptr;
    g.composite = nullptr;
    g.sizeUniform = g.maskUniform = nullptr;
    g.maskView = nullptr;
    g.mask = nullptr;
    g.split.reset();
    g_flight = {};
    for (Frame& frame : g.frames) frame.geometry.reset();
    g.tracer.shutdown();
    svc_resource->free(mod_ctx, &g.spirv);
    svc_resource->free(mod_ctx, &g.wgsl);
    g_status = Status::Untried;
}

#else  // no Vulkan path yet on other systems

inline bool initialize() {
    g_status = Status::Unavailable;
    return true;
}
inline bool submit(const Frame&, const GfxResolvedTargets&) { return false; }
inline void shutdown() {}

#endif

}  // namespace rtcores
