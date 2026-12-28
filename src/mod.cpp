#include "global.h"

#include "d/d_com_inf_game.h"
#include "d/d_kankyo_wether.h"

#include "d/actor/d_a_alink.h"
#include "JSystem/JUtility/JUTNameTab.h"
#include "JSystem/J3DGraphBase/J3DMaterial.h"

#include "d/actor/d_a_alink.h"
#include "JSystem/JUtility/JUTNameTab.h"
#include "JSystem/J3DGraphBase/J3DMaterial.h"

#include "d/actor/d_a_e_hzelda.h"
#include "f_op/f_op_actor_mng.h"

#include "SSystem/SComponent/c_bg_s_poly_info.h"
#include "d/d_bg_s.h"
#include "d/d_bg_w.h"
#include "d/d_bg_w_kcol.h"
#include "d/d_kankyo.h"
#include "mods/service.hpp"
#include "mods/svc/camera.h"
#include "mods/svc/config.h"
#include "mods/svc/gfx.h"
#include "mods/svc/hook.h"
#include "mods/svc/hook.hpp"
#include "mods/svc/log.h"
#include "mods/svc/resource.h"
#include "mods/svc/ui.h"

#include "bvh.hpp"
#include "characters.hpp"
#include "hair.hpp"
#include "hair_joints.hpp"
#include "room.hpp"
#include "sun.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <typeinfo>
#include <webgpu/webgpu.h>

DEFINE_MOD();
IMPORT_SERVICE(ConfigService, svc_config);
IMPORT_SERVICE(ResourceService, svc_resource);
IMPORT_SERVICE(UiService, svc_ui);
IMPORT_SERVICE(GfxService, svc_gfx);
IMPORT_SERVICE(CameraService, svc_camera);
IMPORT_SERVICE(LogService, svc_log);
IMPORT_SERVICE(HookService, svc_hook);

namespace {

struct PointLight {
    float position[3];
    float radius;
    float color[3];
    float padding;
};
constexpr uint32_t kMaxLights = 8;

struct Uniforms {
    float world_from_proj[16];
    float world_from_view[16];
    float dir_to_light[3];
    float strength;
    float bias;
    float softness;
    uint32_t samples;
    uint32_t debug_mode;
    float min_distance;
    uint32_t light_count;
    float reflection_strength;
    float bounce_strength;
    uint32_t bounce_rays;
    float ao_strength;
    float ao_radius;
    uint32_t ao_rays;
    float proj_from_world[16];
    PointLight lights[kMaxLights];
    float window_color[3];
    uint32_t window_count;
    room::Beam windows[room::kMaxBeams];
    uint32_t soft_rays;
    float padding[3];
};
static_assert(sizeof(Uniforms) % 16 == 0);

enum Pass { kShadows, kReflections, kLights, kBounce, kOcclusion, kDebug, kPassCount };

struct DrawPayload {
    WGPUTextureView color;
    uint32_t pass;
    WGPUTextureView depth;
    WGPUTextureView normal;
    uint32_t uniform_offset;
    uint32_t debug_mode;
};
static_assert(sizeof(DrawPayload) <= GFX_INLINE_DRAW_PAYLOAD_SIZE);

ConfigVarHandle g_cvarEnabled = 0;
ConfigVarHandle g_cvarStrength = 0;
ConfigVarHandle g_cvarSamples = 0;
ConfigVarHandle g_cvarSoftness = 0;
ConfigVarHandle g_cvarBias = 0;
ConfigVarHandle g_cvarDebug = 0;
ConfigVarHandle g_cvarMinDistance = 0;
ConfigVarHandle g_cvarCharacters = 0;
ConfigVarHandle g_cvarLights = 0;
ConfigVarHandle g_cvarReflections = 0;
ConfigVarHandle g_cvarBounce = 0;
ConfigVarHandle g_cvarBounceRays = 0;
ConfigVarHandle g_cvarHairQuality = 0;
ConfigVarHandle g_cvarHairLength = 0;
ConfigVarHandle g_cvarHairStiffness = 0;
ConfigVarHandle g_cvarHairWind = 0;
ConfigVarHandle g_cvarLanguage = 0;
ConfigVarHandle g_cvarTracer = 0;
ConfigVarHandle g_cvarHairBounce = 0;
ConfigVarHandle g_cvarOcclusion = 0;
ConfigVarHandle g_cvarOcclusionRadius = 0;
ConfigVarHandle g_cvarOcclusionRays = 0;
ConfigVarHandle g_cvarWindows = 0;
ConfigVarHandle g_cvarSoftShadows = 0;
ConfigVarHandle g_cvarManeHeight = 0;

hair::Hair g_hair;

struct HairQuality {
    size_t locks;
    size_t coat;
    float width;
    bool shadows;
    bool physics;
};
constexpr HairQuality kHairQuality[] = {{0, 0, 0.0f, false, false}, {0, 0, 0.0f, false, true},
    {4, 2500, 0.15f, false, true}, {6, 5000, 0.14f, false, true}, {10, 10000, 0.12f, true, true}};

int hair_quality();
bool is_outdoors();

DEFINE_HOOK(&mDoExt_modelUpdateDL, ModelUpdate);
DEFINE_HOOK(&mDoExt_modelEntryDL, ModelEntry);
DEFINE_HOOK(&dDlst_shadowControl_c::imageDraw, GameShadowImageDraw);
DEFINE_HOOK(&dDlst_shadowControl_c::draw, GameShadowDraw);

std::vector<J3DModel*> g_models;
Bvh g_world;
Bvh g_characters;
std::chrono::steady_clock::time_point g_modelsSeen;
bool g_tracing = false;
bool g_sunTraced = false;  // the sun cast traced shadows last frame

GfxDrawTypeHandle g_drawType = 0;
GfxStageHookHandle g_stageHook = 0;
ResourceBuffer g_shaderSource = RESOURCE_BUFFER_INIT;
GfxDeviceInfo g_deviceInfo = GFX_DEVICE_INFO_INIT;

std::mutex g_geometryMutex;
std::shared_ptr<const Bvh> g_pendingGeometry;
uint64_t g_geometryHash = 0;
bool g_hasGeometry = false;

struct GpuState {
    WGPURenderPipeline pipeline[kPassCount] = {};
    WGPUBindGroupLayout layout[kPassCount] = {};
    uint64_t layoutKey = 0;
    WGPUBuffer nodes = nullptr;
    WGPUBuffer tris = nullptr;
    uint64_t nodeBytes = 0;
    uint64_t triBytes = 0;
    std::shared_ptr<const Bvh> uploaded;
} g_gpu;

// Drops models drawn after the scene (HUD, menus): they may be freed before the next trace.
void on_frame_end(ModContext*, const GfxStageContext*, void*) {
    g_models.clear();
}

int64_t get_int(ConfigVarHandle handle, int64_t fallback) {
    int64_t value = fallback;
    return svc_config->get_int(mod_ctx, handle, &value) == MOD_OK ? value : fallback;
}

bool get_bool(ConfigVarHandle handle, bool fallback) {
    bool value = fallback;
    return svc_config->get_bool(mod_ctx, handle, &value) == MOD_OK ? value : fallback;
}

// Collects the triangles of the game's collision geometry (DZB and KCL formats).
void gather_triangles(std::vector<Tri>& out) {
    dBgS& bgs = dComIfG_Bgsp();
    for (const cBgS_ChkElm& element : bgs.m_chk_element) {
        dBgW_Base* bg = element.m_bgw_base_ptr;
        if (!element.m_used || bg == nullptr || bg->ChkNotReady()) {
            continue;
        }

        const char* type = typeid(*bg).name();
        int first = 0;
        int end = 0;
        dBgW* dzb = nullptr;
        if (std::strstr(type, "dBgWKCol") != nullptr) {
            auto* kcl = static_cast<dBgWKCol*>(bg);
            const KC_PrismData* prisms = kcl->m_pkc_head->m_prism_data;
            const auto* blocks = reinterpret_cast<const KC_PrismData*>(
                static_cast<BE(u32)*>(kcl->m_pkc_head->m_block_data));
            first = 1;
            end = static_cast<int>(blocks - prisms);
        } else if (std::strstr(type, "dBgW") != nullptr) {
            dzb = static_cast<dBgW*>(bg);
            if (dzb->pm_bgd == nullptr || dzb->pm_vtx_tbl == nullptr) {
                continue;
            }
            end = dzb->pm_bgd->m_t_num;
        }

        end = std::min(end, 0x10000);
        cBgS_PolyInfo poly;
        for (int i = first; i < end; ++i) {
            if (bg->GetShdwThrough(i)) {
                continue;
            }
            poly.SetPolyIndex(i);
            cXyz a, b, c;
            if (!bg->GetTriPnt(poly, &a, &b, &c)) {
                continue;
            }
            out.push_back(Tri{{{a.x, a.y, a.z}, {b.x, b.y, b.z}, {c.x, c.y, c.z}},
                static_cast<float>(bg->GetPolyAtt0(poly) + 1)});
        }
    }
}

uint64_t hash_triangles(const std::vector<Tri>& tris) {
    uint64_t hash = 1469598103934665603ull;
    const auto* words = reinterpret_cast<const uint32_t*>(tris.data());
    for (size_t i = 0; i < tris.size() * sizeof(Tri) / sizeof(uint32_t); ++i) {
        hash = (hash ^ words[i]) * 1099511628211ull;
    }
    return hash;
}

// The wolf's chain is made of rigid models, which the joint count below would not catch.
bool is_wolf_chain(const J3DModel* model) {
    daAlink_c* link = daAlink_getAlinkActorClass();
    return link != nullptr && link->checkWolf() &&
           std::find(std::begin(link->mpWlChainModels), std::end(link->mpWlChainModels), model) !=
               std::end(link->mpWlChainModels);
}

// Records every skinned model the game submits, to trace characters.
HookAction on_model(ModContext*, void* args, void*, void*) {
    J3DModel* model = mods::arg<J3DModel*>(args, 0);
    // Indoors the rooms and props are traced as drawn, not as the collision system sees them.
    if (model != nullptr && model->getModelData()->getJointNum() == 1 && !is_outdoors() &&
        !is_wolf_chain(model) && get_bool(g_cvarEnabled, false))
    {
        room::on_model(model);
    }
    if (model != nullptr && (model->getModelData()->getJointNum() > 1 || is_wolf_chain(model)) &&
        g_models.size() < 128) {
        g_models.push_back(model);
    }
    return HOOK_CONTINUE;
}

// Skips the game's blob shadows while characters are traced.
HookAction on_game_shadow(ModContext*, void*, void*, void*) {
    return g_tracing && g_sunTraced && get_bool(g_cvarCharacters, false) ? HOOK_SKIP_ORIGINAL : HOOK_CONTINUE;
}

// Rebuilds the character BVH; returns true when it changed.
bool update_characters() {
    std::sort(g_models.begin(), g_models.end());
    g_models.erase(std::unique(g_models.begin(), g_models.end()), g_models.end());
    if (!get_bool(g_cvarCharacters, false)) {
        g_models.clear();
    }
    // By time, not frames: at high frame rates many painted frames pass between game ticks.
    const auto now = std::chrono::steady_clock::now();
    if (g_models.empty() &&
        (now - g_modelsSeen < std::chrono::milliseconds(250) || g_characters.tris.empty()))
    {
        return false;
    }
    g_modelsSeen = now;
    static std::vector<Tri> tris;
    tris.clear();
    for (J3DModel* model : g_models) {
        characters::append_model(model, tris);
    }
    g_models.clear();
    if (kHairQuality[hair_quality()].shadows) {
        hair::append_shadow_triangles(g_hair, tris);
    }
    g_characters = build_bvh(tris);
    return true;
}

// Rebuilds the BVH when something changed and hands it to the render thread.
void update_geometry() {
    static std::vector<Tri> tris;
    tris.clear();
    if (!is_outdoors()) {
        room::gather(tris);
    }
    if (tris.empty()) {
        gather_triangles(tris);
    }
    const uint64_t hash = hash_triangles(tris);
    const bool worldChanged = hash != g_geometryHash;
    if (worldChanged) {
        g_geometryHash = hash;
        g_world = build_bvh(tris);
    }
    const auto start = std::chrono::steady_clock::now();
    const bool charactersChanged = update_characters();
    if (!worldChanged && !charactersChanged) {
        return;
    }
    auto bvh = std::make_shared<const Bvh>(merge_bvh(g_world, g_characters, 1.0f));
    const std::chrono::duration<double, std::milli> ms = std::chrono::steady_clock::now() - start;
    g_hasGeometry = !bvh->tris.empty();

    static int updates = 0;
    if (updates++ % 300 == 0) {
        char message[160];
        std::snprintf(message, sizeof(message),
            "BVH: %zu world + %zu character triangles, update %.2f ms", g_world.tris.size(),
            g_characters.tris.size(), ms.count());
        svc_log->info(mod_ctx, message);
    }

    std::lock_guard lock(g_geometryMutex);
    g_pendingGeometry = std::move(bvh);
}

void release_pipelines() {
    for (int i = 0; i < kPassCount; ++i) {
        if (g_gpu.layout[i] != nullptr) {
            wgpuBindGroupLayoutRelease(g_gpu.layout[i]);
            g_gpu.layout[i] = nullptr;
        }
        if (g_gpu.pipeline[i] != nullptr) {
            wgpuRenderPipelineRelease(g_gpu.pipeline[i]);
            g_gpu.pipeline[i] = nullptr;
        }
    }
}

// Creates one pipeline per pass for the current render target.
bool ensure_pipelines(const GfxRenderTargetLayout& target) {
    if (g_gpu.pipeline[kDebug] != nullptr && g_gpu.layoutKey == target.key)
    {
        return true;
    }
    release_pipelines();

    WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
    wgsl.code = {static_cast<const char*>(g_shaderSource.data), g_shaderSource.size};
    WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    moduleDesc.nextInChain = &wgsl.chain;
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(g_deviceInfo.device, &moduleDesc);
    if (module == nullptr) {
        return false;
    }

    const WGPUBlendState multiply{
        .color = {.operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_Dst,
            .dstFactor = WGPUBlendFactor_Zero},
        .alpha = {.operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_Zero,
            .dstFactor = WGPUBlendFactor_One},
    };
    const WGPUBlendState addScaled{
        .color = {.operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_Dst,
            .dstFactor = WGPUBlendFactor_One},
        .alpha = multiply.alpha,
    };
    const WGPUBlendState mix{
        .color = {.operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_SrcAlpha,
            .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha},
        .alpha = multiply.alpha,
    };
    const WGPUBlendState* blends[kPassCount] = {&multiply, &mix, &addScaled, &addScaled, &multiply, nullptr};
    const char* entryPoints[kPassCount] = {
        "fs_main", "fs_reflect", "fs_lights", "fs_bounce", "fs_occlusion", "fs_main"};
    bool complete = true;
    for (int i = 0; i < kPassCount; ++i) {
        WGPUColorTargetState targets[GFX_MAX_COLOR_ATTACHMENTS];
        WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
        fragment.module = module;
        fragment.entryPoint = {entryPoints[i], WGPU_STRLEN};
        fragment.targetCount = gfx_init_color_target_states(
            &target, targets, blends[i], WGPUColorWriteMask_All);
        fragment.targets = targets;
        WGPUDepthStencilState depthStencil = WGPU_DEPTH_STENCIL_STATE_INIT;
        depthStencil.format = target.depth_stencil_format;
        depthStencil.depthWriteEnabled = WGPUOptionalBool_False;
        depthStencil.depthCompare = WGPUCompareFunction_Always;

        WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
        desc.label = {"ray traced shadows", WGPU_STRLEN};
        desc.vertex.module = module;
        desc.vertex.entryPoint = {"vs_main", WGPU_STRLEN};
        desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        desc.depthStencil = &depthStencil;
        desc.multisample.count = target.sample_count;
        desc.fragment = &fragment;
        g_gpu.pipeline[i] = wgpuDeviceCreateRenderPipeline(g_deviceInfo.device, &desc);
        if (g_gpu.pipeline[i] != nullptr) {
            g_gpu.layout[i] = wgpuRenderPipelineGetBindGroupLayout(g_gpu.pipeline[i], 0);
        }
        complete = complete && g_gpu.layout[i] != nullptr;
    }
    wgpuShaderModuleRelease(module);
    g_gpu.layoutKey = target.key;
    return complete;
}

void upload(WGPUDevice device, WGPUQueue queue, WGPUBuffer& buffer, uint64_t& capacity,
    const void* data, uint64_t bytes) {
    if (buffer == nullptr || capacity < bytes) {
        if (buffer != nullptr) {
            wgpuBufferRelease(buffer);
        }
        capacity = bytes + bytes / 2;
        capacity = (capacity + 255) & ~uint64_t{255};
        WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
        desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst;
        desc.size = capacity;
        buffer = wgpuDeviceCreateBuffer(device, &desc);
    }
    wgpuQueueWriteBuffer(queue, buffer, 0, data, bytes);
}

// Render thread: uploads the BVH and draws one fullscreen ray tracing pass.
void on_draw(
    ModContext*, const GfxDrawContext* ctx, const void* payload, size_t payloadSize, void*) {
    if (payloadSize != sizeof(DrawPayload) || !ensure_pipelines(ctx->layout)) {
        return;
    }
    DrawPayload data;
    std::memcpy(&data, payload, sizeof(data));

    std::shared_ptr<const Bvh> geometry;
    {
        std::lock_guard lock(g_geometryMutex);
        geometry = g_pendingGeometry;
    }
    if (geometry == nullptr || geometry->tris.empty()) {
        return;
    }
    if (geometry != g_gpu.uploaded) {
        upload(ctx->device, ctx->queue, g_gpu.nodes, g_gpu.nodeBytes, geometry->nodes.data(),
            geometry->nodes.size() * sizeof(Node));
        upload(ctx->device, ctx->queue, g_gpu.tris, g_gpu.triBytes, geometry->tris.data(),
            geometry->tris.size() * sizeof(PackedTri));
        g_gpu.uploaded = geometry;
    }

    static const uint32_t kBindings[kPassCount][6] = {
        {0, 1, 2, 3, 4, 5}, {0, 1, 2, 3, 4, 5}, {0, 1, 2, 3, 4}, {0, 1, 2, 3, 4, 5},
        {0, 1, 2, 3, 4}, {0, 1, 2, 3, 4, 5}};
    WGPUBindGroupEntry all[6];
    for (uint32_t i = 0; i < 6; ++i) {
        all[i] = WGPU_BIND_GROUP_ENTRY_INIT;
        all[i].binding = i;
    }
    all[0].textureView = data.depth;
    all[1].textureView = data.normal;
    all[2].buffer = ctx->uniform_buffer;
    all[2].offset = data.uniform_offset;
    all[2].size = sizeof(Uniforms);
    all[3].buffer = g_gpu.nodes;
    all[3].size = geometry->nodes.size() * sizeof(Node);
    all[4].buffer = g_gpu.tris;
    all[4].size = geometry->tris.size() * sizeof(PackedTri);
    all[5].textureView = data.color;
    const uint32_t count = data.pass == kLights || data.pass == kOcclusion ? 5 : 6;
    WGPUBindGroupEntry entries[6];
    for (uint32_t i = 0; i < count; ++i) {
        entries[i] = all[kBindings[data.pass][i]];
    }
    WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    desc.layout = g_gpu.layout[data.pass];
    desc.entryCount = count;
    desc.entries = entries;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(ctx->device, &desc);
    if (group == nullptr) {
        return;
    }
    wgpuRenderPassEncoderSetPipeline(ctx->pass, g_gpu.pipeline[data.pass]);
    wgpuRenderPassEncoderSetBindGroup(ctx->pass, 0, group, 0, nullptr);
    wgpuRenderPassEncoderDraw(ctx->pass, 3, 1, 0, 0);
    wgpuBindGroupRelease(group);
}

// World-space direction to the sun (moon at night), fading out near the horizon.
bool compute_light(float out[3], float& fade) {
    const float daytime = wrap_daytime(dComIfGs_getTime());
    cXyz offset = sun_moon_offset(daytime);
    if (offset.y <= 0.0f) {
        offset = sun_moon_offset(daytime + 180.0f);
    }
    const float length = std::sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
    if (length < 1.0f) {
        return false;
    }
    out[0] = offset.x / length;
    out[1] = offset.y / length;
    out[2] = offset.z / length;
    fade = std::clamp((out[1] - 0.05f) / 0.15f, 0.0f, 1.0f);
    return fade > 0.0f;
}

// Picks the nearest point lights of the game, plus Puppet Zelda's energy ball.
uint32_t gather_lights(const float eye[3], PointLight out[kMaxLights]) {
    const dScnKy_env_light_c* env = dKy_getEnvlight();
    std::vector<std::pair<float, PointLight>> found;
    const auto consider = [&](const LIGHT_INFLUENCE* light) {
        if (light == nullptr || !(light->mPow > 1.0f)) {
            return;
        }
        PointLight p{{light->mPosition.x, light->mPosition.y, light->mPosition.z},
            std::max(light->mPow * 4.0f, 600.0f),
            {std::max(0, int(light->mColor.r)) / 255.0f, std::max(0, int(light->mColor.g)) / 255.0f,
                std::max(0, int(light->mColor.b)) / 255.0f},
            0.0f};
        if (p.color[0] + p.color[1] + p.color[2] <= 0.02f) {
            return;
        }
        const float distance = std::hypot(
            p.position[0] - eye[0], p.position[1] - eye[1], p.position[2] - eye[2]);
        found.emplace_back(distance - p.radius, p);
    };
    for (const LIGHT_INFLUENCE* light : env->pointlight) {
        consider(light);
    }
    for (const LIGHT_INFLUENCE* light : env->efplight) {
        consider(light);
    }
    if (auto* boss = static_cast<e_hzelda_class*>(fopAcM_SearchByName(fpcNm_E_HZELDA_e));
        boss != nullptr && boss->field_0x6e4 > 0)
    {
        const cXyz& ball = boss->mBallPos;
        found.emplace_back(-1.0e9f,
            PointLight{{ball.x, ball.y, ball.z}, 2200.0f, {2.4f, 2.1f, 1.2f}, 0.0f});
        static bool reported = false;
        if (!reported) {
            reported = true;
            svc_log->info(mod_ctx, "boss ball light active");
        }
    }

    std::sort(found.begin(), found.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    const uint32_t count = std::min<size_t>(found.size(), kMaxLights);
    for (uint32_t i = 0; i < count; ++i) {
        out[i] = found[i].second;
    }
    return count;
}

bool is_outdoors() {
    return std::strncmp(dComIfGp_getStartStageName(), "F_", 2) == 0;
}

struct HairUniforms {
    float proj_from_world[16];
    float view_from_world[16];
    float eye[3];
    float width;
    float color[3];
    float pad0;
    float dir_to_light[3];
    float pad1;
};
static_assert(sizeof(HairUniforms) % 16 == 0);

struct HairPayload {
    WGPUTextureView color;
    WGPUTextureView depth;
    uint32_t uniform_offset;
};
std::atomic<int> g_hairNormals{-1};

std::mutex g_hairMutex;
std::shared_ptr<const std::vector<hair::Vertex>> g_hairVertices;
GfxDrawTypeHandle g_hairDrawType = 0;
ResourceBuffer g_hairShader = RESOURCE_BUFFER_INIT;

struct HairGpu {
    WGPURenderPipeline pipeline = nullptr;
    WGPUBindGroupLayout layout = nullptr;
    uint64_t layoutKey = 0;
    WGPUBuffer vertices = nullptr;
    WGPUBuffer indices = nullptr;
    uint64_t vertexBytes = 0;
    uint32_t indexedStrands = 0;
} g_hairGpu;

void release_hair_gpu() {
    if (g_hairGpu.layout != nullptr) wgpuBindGroupLayoutRelease(g_hairGpu.layout);
    if (g_hairGpu.pipeline != nullptr) wgpuRenderPipelineRelease(g_hairGpu.pipeline);
    if (g_hairGpu.vertices != nullptr) wgpuBufferRelease(g_hairGpu.vertices);
    if (g_hairGpu.indices != nullptr) wgpuBufferRelease(g_hairGpu.indices);
    g_hairGpu = {};
}

// Creates the strand pipeline; writes normals too when the target has them.
bool ensure_hair_pipeline(const GfxRenderTargetLayout& target) {
    if (g_hairGpu.pipeline != nullptr && g_hairGpu.layoutKey == target.key) {
        return true;
    }
    if (g_hairGpu.layout != nullptr) wgpuBindGroupLayoutRelease(g_hairGpu.layout);
    if (g_hairGpu.pipeline != nullptr) wgpuRenderPipelineRelease(g_hairGpu.pipeline);
    g_hairGpu.layout = nullptr;
    g_hairGpu.pipeline = nullptr;

    WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
    wgsl.code = {static_cast<const char*>(g_hairShader.data), g_hairShader.size};
    WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    moduleDesc.nextInChain = &wgsl.chain;
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(g_deviceInfo.device, &moduleDesc);

    WGPUColorTargetState targets[GFX_MAX_COLOR_ATTACHMENTS];
    const uint32_t targetCount =
        gfx_init_color_target_states(&target, targets, nullptr, WGPUColorWriteMask_All);
    bool normals = false;
    if (targetCount > 1 && target.color_attachments[1].semantic == GFX_ATTACHMENT_NORMAL) {
        targets[1].writeMask = WGPUColorWriteMask_All;
        normals = true;
    }

    WGPUVertexAttribute attributes[4];
    for (int i = 0; i < 4; ++i) {
        attributes[i] = WGPU_VERTEX_ATTRIBUTE_INIT;
        attributes[i].format = WGPUVertexFormat_Float32x4;
        attributes[i].offset = i * 16;
        attributes[i].shaderLocation = i;
    }
    WGPUVertexBufferLayout buffer = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    buffer.arrayStride = sizeof(hair::Vertex);
    buffer.stepMode = WGPUVertexStepMode_Vertex;
    buffer.attributeCount = 4;
    buffer.attributes = attributes;

    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = module;
    fragment.entryPoint = {normals ? "fs_with_normal" : "fs_color", WGPU_STRLEN};
    fragment.targetCount = targetCount;
    fragment.targets = targets;
    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    depth.format = target.depth_stencil_format;
    depth.depthWriteEnabled = WGPUOptionalBool_True;
    depth.depthCompare = g_deviceInfo.uses_reversed_z ? WGPUCompareFunction_GreaterEqual :
                                                        WGPUCompareFunction_LessEqual;
    WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    desc.label = {"strand hair", WGPU_STRLEN};
    desc.vertex.module = module;
    desc.vertex.entryPoint = {"vs_main", WGPU_STRLEN};
    desc.vertex.bufferCount = 1;
    desc.vertex.buffers = &buffer;
    desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    desc.depthStencil = &depth;
    desc.multisample.count = target.sample_count;
    desc.fragment = &fragment;
    g_hairGpu.pipeline = wgpuDeviceCreateRenderPipeline(g_deviceInfo.device, &desc);
    wgpuShaderModuleRelease(module);
    g_hairNormals = normals ? 1 : 0;
    if (g_hairGpu.pipeline == nullptr) {
        return false;
    }
    g_hairGpu.layout = wgpuRenderPipelineGetBindGroupLayout(g_hairGpu.pipeline, 0);
    g_hairGpu.layoutKey = target.key;
    return g_hairGpu.layout != nullptr;
}

// Render thread: uploads the strand vertices and draws the hair.
void on_draw_hair(
    ModContext*, const GfxDrawContext* ctx, const void* payload, size_t payloadSize, void*) {
    std::shared_ptr<const std::vector<hair::Vertex>> vertices;
    {
        std::lock_guard lock(g_hairMutex);
        vertices = g_hairVertices;
    }
    if (payloadSize != sizeof(HairPayload) || vertices == nullptr || vertices->empty() ||
        !ensure_hair_pipeline(ctx->layout))
    {
        return;
    }
    HairPayload data;
    std::memcpy(&data, payload, sizeof(data));

    const uint64_t bytes = vertices->size() * sizeof(hair::Vertex);
    const auto create = [&](uint64_t size, WGPUBufferUsage usage) {
        WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
        desc.usage = usage | WGPUBufferUsage_CopyDst;
        desc.size = size;
        return wgpuDeviceCreateBuffer(ctx->device, &desc);
    };
    if (g_hairGpu.vertices == nullptr || g_hairGpu.vertexBytes < bytes) {
        if (g_hairGpu.vertices != nullptr) wgpuBufferRelease(g_hairGpu.vertices);
        g_hairGpu.vertices = create(bytes, WGPUBufferUsage_Vertex);
        g_hairGpu.vertexBytes = bytes;
    }
    wgpuQueueWriteBuffer(ctx->queue, g_hairGpu.vertices, 0, vertices->data(), bytes);

    const uint32_t strands = static_cast<uint32_t>(vertices->size() / (hair::kPoints * 2));
    const uint32_t indexCount = strands * (hair::kPoints - 1) * 6;
    if (g_hairGpu.indexedStrands != strands) {
        std::vector<uint32_t> indices;
        indices.reserve(indexCount);
        for (uint32_t s = 0; s < strands; ++s) {
            for (uint32_t k = 0; k + 1 < hair::kPoints; ++k) {
                const uint32_t a = (s * hair::kPoints + k) * 2;
                indices.insert(indices.end(), {a, a + 1, a + 2, a + 2, a + 1, a + 3});
            }
        }
        if (g_hairGpu.indices != nullptr) wgpuBufferRelease(g_hairGpu.indices);
        g_hairGpu.indices = create(indices.size() * sizeof(uint32_t), WGPUBufferUsage_Index);
        wgpuQueueWriteBuffer(ctx->queue, g_hairGpu.indices, 0, indices.data(),
            indices.size() * sizeof(uint32_t));
        g_hairGpu.indexedStrands = strands;
    }

    WGPUBindGroupEntry entries[3] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT,
        WGPU_BIND_GROUP_ENTRY_INIT};
    entries[0].binding = 0;
    entries[0].buffer = ctx->uniform_buffer;
    entries[0].offset = data.uniform_offset;
    entries[0].size = sizeof(HairUniforms);
    entries[1].binding = 1;
    entries[1].textureView = data.color;
    entries[2].binding = 2;
    entries[2].textureView = data.depth;
    WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    desc.layout = g_hairGpu.layout;
    desc.entryCount = 3;
    desc.entries = entries;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(ctx->device, &desc);
    wgpuRenderPassEncoderSetPipeline(ctx->pass, g_hairGpu.pipeline);
    wgpuRenderPassEncoderSetBindGroup(ctx->pass, 0, group, 0, nullptr);
    wgpuRenderPassEncoderSetVertexBuffer(ctx->pass, 0, g_hairGpu.vertices, 0, bytes);
    wgpuRenderPassEncoderSetIndexBuffer(ctx->pass, g_hairGpu.indices, WGPUIndexFormat_Uint32, 0,
        indexCount * sizeof(uint32_t));
    wgpuRenderPassEncoderDrawIndexed(ctx->pass, indexCount, 1, 0, 0, 0);
    wgpuBindGroupRelease(group);
}

struct HairTarget {
    J3DModel* model = nullptr;
    bool fur = false;
    std::vector<J3DShape*> shapes;
};

// Where strands grow: Link's hair material, or the wolf's whole coat.
HairTarget link_hair_target() {
    HairTarget target;
    daAlink_c* link = daAlink_getAlinkActorClass();
    if (link == nullptr) {
        return target;
    }
    target.fur = link->checkWolf() != 0;
    J3DModel* model = target.fur ? link->mpLinkModel : link->mpLinkHatModel;
    if (model == nullptr) {
        return target;
    }
    J3DModelData* data = model->getModelData();
    for (u16 i = 0; i < data->getMaterialNum(); ++i) {
        const char* name = data->getMaterialName()->getName(i);
        bool wanted = std::strstr(name, "hair") != nullptr;
        if (target.fur) {
            wanted = true;
            for (const char* skip : {"eye", "mouth", "tooth", "teeth", "tongue", "nose", "chain",
                     "kusari", "nail"})
            {
                wanted = wanted && std::strstr(name, skip) == nullptr;
            }
        }
        if (wanted) {
            target.shapes.push_back(data->getMaterialNodePointer(i)->getShape());
        }
    }
    if (!target.shapes.empty()) {
        target.model = model;
    }
    return target;
}

int hair_quality() {
    return static_cast<int>(std::clamp<int64_t>(get_int(g_cvarHairQuality, 0), 0, 4));
}

// Game thread: joint physics, strand build and simulation, and the hair draw.
void update_hair(const CameraInfo& camera) {
    const HairQuality& quality = kHairQuality[hair_quality()];
    HairTarget target = link_hair_target();
    daAlink_c* wearer = daAlink_getAlinkActorClass();
    if (quality.physics && target.model != nullptr && !target.fur &&
        get_int(g_cvarHairBounce, 100) > 0)
    {
        hair_joints::g_state.strength =
            static_cast<float>(std::clamp<int64_t>(get_int(g_cvarHairBounce, 100), 0, 300)) / 100.0f;
        hair_joints::attach(target.model);
    } else {
        hair_joints::detach(wearer != nullptr ? wearer->mpLinkHatModel : nullptr);
    }
    J3DModel* model = (target.fur ? quality.coat : quality.locks) != 0 ? target.model : nullptr;
    if (model == nullptr) {
        g_hair = {};
        return;
    }
    const size_t strands = target.fur ? quality.coat : 9000;
    const float strandLength =
        static_cast<float>(get_int(g_cvarHairLength, 66)) / 10.0f;
    const float maneHeight =
        static_cast<float>(std::clamp<int64_t>(get_int(g_cvarManeHeight, 115), 0, 300)) / 10.0f;
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float elapsed = std::chrono::duration<float>(now - last).count();
    last = now;
    if (g_hair.model != model || g_hair.fur != target.fur || g_hair.builtCount != strands ||
        g_hair.builtLength != strandLength || g_hair.builtLocks != quality.locks ||
        g_hair.builtMane != maneHeight)
    {
        const float angle = static_cast<float>(daAlink_getAlinkActorClass()->shape_angle.y) *
            (3.14159265f / 32768.0f);
        const hair::V3 forward{std::sin(angle), 0.0f, std::cos(angle)};
        hair::build(
            g_hair, model, target.shapes, target.fur, forward, strands, quality.locks,
            strandLength, maneHeight);
        char message[96];
        std::snprintf(message, sizeof(message), "hair: %zu strands", g_hair.strands.size());
        svc_log->info(mod_ctx, message);
    }

    hair::Settings settings;
    settings.stiffness = static_cast<float>(get_int(g_cvarHairStiffness, 20)) / 100.0f *
        (target.fur ? 0.8f : 1.0f);
    {
        cXyz position = daAlink_getAlinkActorClass()->current.pos;
        cXyz direction(0.0f, 0.0f, 0.0f);
        f32 power = 0.0f;
        dKyw_get_AllWind_vec(&position, &direction, &power);
        const bool outdoors = is_outdoors();
        hair::V3 breeze{0.8f, 0.0f, 0.6f};
        if (power > 0.01f) {
            const hair::V3 game = hair::normalize({direction.x, direction.y, direction.z});
            breeze = game;
        }
        const float strength = outdoors ? 90.0f + 200.0f * std::min(power, 1.0f) :
                                          18.0f + 100.0f * std::min(power, 1.0f);
        settings.wind = breeze * (strength *
            static_cast<float>(std::clamp<int64_t>(get_int(g_cvarHairWind, 100), 0, 400)) / 100.0f);
    }
    hair_joints::g_state.wind = settings.wind * (1.0f / 1800.0f);
    hair_joints::g_state.time = g_hair.time;
    static int jointReports = 0;
    if (++jointReports == 200) {
        char message[96];
        std::snprintf(message, sizeof(message), "hair joints: %u, moved %d times",
            static_cast<unsigned>(model->getModelData()->getJointNum()),
            hair_joints::g_state.calls);
        svc_log->info(mod_ctx, message);
    }
    const auto start = std::chrono::steady_clock::now();
    hair::simulate(g_hair, settings, elapsed);
    auto vertices = std::make_shared<std::vector<hair::Vertex>>();
    hair::write_vertices(g_hair, *vertices);
    static int reports = 0;
    if (reports++ % 300 == 0) {
        char message[96];
        std::snprintf(message, sizeof(message), "hair update %.2f ms",
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count());
        svc_log->info(mod_ctx, message);
    }
    {
        std::lock_guard lock(g_hairMutex);
        g_hairVertices = std::move(vertices);
    }

    HairUniforms uniforms{};
    std::memcpy(uniforms.proj_from_world, camera.proj_from_world, sizeof(uniforms.proj_from_world));
    std::memcpy(uniforms.view_from_world, camera.view_from_world, sizeof(uniforms.view_from_world));
    std::memcpy(uniforms.eye, camera.eye, sizeof(uniforms.eye));
    // Coat strands are wider than head locks, to read as fur and not as whiskers.
    uniforms.width = quality.width * (target.fur ? 1.8f : 1.0f);
    uniforms.color[0] = target.fur ? 0.13f : 0.26f;
    uniforms.color[1] = target.fur ? 0.13f : 0.16f;
    uniforms.color[2] = target.fur ? 0.15f : 0.07f;
    float fade = 0.0f;
    if (!compute_light(uniforms.dir_to_light, fade)) {
        uniforms.dir_to_light[0] = 0.3f;
        uniforms.dir_to_light[1] = 0.9f;
        uniforms.dir_to_light[2] = 0.3f;
    }
    GfxResolveDesc resolveDesc = GFX_RESOLVE_DESC_INIT;
    resolveDesc.color = true;
    resolveDesc.depth = true;
    resolveDesc.normal = true;
    GfxResolvedTargets targets = GFX_RESOLVED_TARGETS_INIT;
    if (svc_gfx->resolve_pass(mod_ctx, &resolveDesc, &targets) != MOD_OK ||
        targets.color == nullptr || targets.depth == nullptr)
    {
        return;
    }
    static int reportedNormals = -1;
    if (reportedNormals != g_hairNormals) {
        reportedNormals = g_hairNormals;
        svc_log->info(mod_ctx, g_hairNormals == 1 ? "hair writes normals: ray tracing applies" :
                                                    "hair has no normal target");
    }
    GfxRange range{0, 0};
    if (svc_gfx->push_uniform(mod_ctx, &uniforms, sizeof(uniforms), &range) == MOD_OK) {
        const HairPayload payload{targets.color, targets.depth, range.offset};
        svc_gfx->push_draw(mod_ctx, g_hairDrawType, &payload, sizeof(payload));
    }
}

#include "rtcores.hpp"

// Per-frame entry point: fills the uniforms and queues the enabled passes.
void on_scene_after_opaque(ModContext*, const GfxStageContext* stage, void*) {
    g_tracing = false;
    if (stage->game_view == nullptr) {
        return;
    }
    CameraInfo camera = CAMERA_INFO_INIT;
    if (svc_camera->get_camera(mod_ctx, stage->game_view, &camera) != MOD_OK) {
        return;
    }
    update_hair(camera);
    if (!get_bool(g_cvarEnabled, false)) {
        return;
    }
    Uniforms uniforms{};
    float fade = 0.0f;
    const bool outdoors = is_outdoors();
    const bool sun = outdoors && compute_light(uniforms.dir_to_light, fade);
    update_geometry();
    if (!g_hasGeometry) {
        return;
    }

    GfxResolveDesc resolveDesc = GFX_RESOLVE_DESC_INIT;
    resolveDesc.color = true;
    resolveDesc.depth = true;
    resolveDesc.normal = true;
    GfxResolvedTargets targets = GFX_RESOLVED_TARGETS_INIT;
    if (svc_gfx->resolve_pass(mod_ctx, &resolveDesc, &targets) != MOD_OK ||
        targets.depth == nullptr || targets.normal == nullptr || targets.color == nullptr)
    {
        return;
    }

    std::memcpy(uniforms.world_from_proj, camera.world_from_proj, sizeof(camera.world_from_proj));
    std::memcpy(uniforms.world_from_view, camera.world_from_view, sizeof(camera.world_from_view));
    uniforms.strength = fade * static_cast<float>(get_int(g_cvarStrength, 45)) / 100.0f;
    uniforms.bias = static_cast<float>(get_int(g_cvarBias, 8));
    uniforms.softness = static_cast<float>(get_int(g_cvarSoftness, 2)) / 100.0f;
    uniforms.samples = static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_cvarSamples, 4), 1, 16));
    uniforms.debug_mode = static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_cvarDebug, 0), 0, 6));

    uniforms.min_distance = static_cast<float>(get_int(g_cvarMinDistance, 40));

    const float strength = static_cast<float>(get_int(g_cvarLights, 0)) / 100.0f;
    uniforms.light_count = strength > 0.0f ? gather_lights(camera.eye, uniforms.lights) : 0;
    for (uint32_t i = 0; i < uniforms.light_count; ++i) {
        for (float& channel : uniforms.lights[i].color) {
            channel *= strength;
        }
    }
    uniforms.reflection_strength =
        outdoors ? 0.0f : static_cast<float>(get_int(g_cvarReflections, 0)) / 100.0f;
    std::memcpy(uniforms.proj_from_world, camera.proj_from_world, sizeof(camera.proj_from_world));

    uniforms.bounce_strength = static_cast<float>(get_int(g_cvarBounce, 0)) / 100.0f;
    uniforms.bounce_rays =
        static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_cvarBounceRays, 6), 1, 24));

    static uint32_t lastLights = ~0u;
    if (uniforms.light_count != lastLights) {
        lastLights = uniforms.light_count;
        char message[160];
        std::snprintf(message, sizeof(message), "dynamic lights: %u", lastLights);
        svc_log->info(mod_ctx, message);
        for (uint32_t i = 0; i < uniforms.light_count; ++i) {
            const PointLight& l = uniforms.lights[i];
            std::snprintf(message, sizeof(message),
                "  light radius %.0f color %.2f %.2f %.2f offset %.0f %.0f %.0f", l.radius,
                l.color[0], l.color[1], l.color[2], l.position[0] - camera.eye[0],
                l.position[1] - camera.eye[1], l.position[2] - camera.eye[2]);
            svc_log->info(mod_ctx, message);
        }
    }

    // Soft shadows: several rays toward an area instead of one toward a point.
    uniforms.soft_rays = 1;
    if (get_bool(g_cvarSoftShadows, false)) {
        uniforms.soft_rays = 8;
        uniforms.samples = std::max(uniforms.samples, 8u);
        uniforms.softness = std::max(uniforms.softness, 0.04f);
    }

    uniforms.ao_strength = static_cast<float>(get_int(g_cvarOcclusion, 0)) / 100.0f;
    uniforms.ao_radius = static_cast<float>(get_int(g_cvarOcclusionRadius, 80));
    uniforms.ao_rays =
        static_cast<uint32_t>(std::clamp<int64_t>(get_int(g_cvarOcclusionRays, 6), 1, 24));

    const float windows = static_cast<float>(get_int(g_cvarWindows, 0)) / 100.0f;
    if (!outdoors && windows > 0.0f) {
        uniforms.window_count = room::beams(uniforms.windows);
        // Warm sun by day, a faint blue by night.
        const float daytime = wrap_daytime(dComIfGs_getTime());
        const bool day = daytime > 90.0f && daytime < 270.0f;
        uniforms.window_color[0] = windows * (day ? 1.0f : 0.15f);
        uniforms.window_color[1] = windows * (day ? 0.85f : 0.2f);
        uniforms.window_color[2] = windows * (day ? 0.6f : 0.35f);
    }
    static uint32_t lastWindows = 0;
    if (uniforms.window_count != lastWindows) {
        lastWindows = uniforms.window_count;
        char message[200];
        for (uint32_t i = 0; i < uniforms.window_count; ++i) {
            const room::Beam& b = uniforms.windows[i];
            std::snprintf(message, sizeof(message),
                "window %u: at %.0f %.0f %.0f dir %.2f %.2f %.2f radius %.0f length %.0f", i,
                b.source[0], b.source[1], b.source[2], b.dir[0], b.dir[1], b.dir[2], b.radius,
                b.length);
            svc_log->info(mod_ctx, message);
        }
    }

    GfxRange range{0, 0};
    if (svc_gfx->push_uniform(mod_ctx, &uniforms, sizeof(uniforms), &range) != MOD_OK) {
        return;
    }
    const auto draw = [&](Pass pass) {
        const DrawPayload payload{
            targets.color, pass, targets.depth, targets.normal, range.offset, uniforms.debug_mode};
        svc_gfx->push_draw(mod_ctx, g_drawType, &payload, sizeof(payload));
    };
    if (uniforms.debug_mode != 0) {
        draw(kDebug);
    } else {
        if (sun) {
            bool traced = false;
            if (get_int(g_cvarTracer, 0) == 1) {
                rtcores::Frame frame{};
                std::memcpy(frame.world_from_proj, uniforms.world_from_proj, 64);
                std::memcpy(frame.world_from_view, uniforms.world_from_view, 64);
                std::memcpy(frame.proj_from_world, uniforms.proj_from_world, 64);
                std::memcpy(frame.eye, camera.eye, sizeof(frame.eye));
                std::memcpy(frame.light, uniforms.dir_to_light, sizeof(frame.light));
                frame.strength = uniforms.strength;
                frame.bias = uniforms.bias;
                frame.softness = uniforms.softness;
                frame.min_distance = uniforms.min_distance;
                frame.samples = uniforms.samples;
                {
                    std::lock_guard lock(g_geometryMutex);
                    frame.geometry = g_pendingGeometry;
                }
                traced = frame.geometry != nullptr &&
                         rtcores::submit(frame, targets);
            }
            if (!traced) {
                draw(kShadows);
            }
        }
        if (uniforms.reflection_strength > 0.0f && targets.color != nullptr) {
            draw(kReflections);
        }
        if (uniforms.ao_strength > 0.0f) {
            draw(kOcclusion);
        }
        if (uniforms.light_count > 0 || uniforms.window_count > 0) {
            draw(kLights);
        }
        if (uniforms.bounce_strength > 0.0f && targets.color != nullptr) {
            draw(kBounce);
        }
    }
    g_tracing = true;
    g_sunTraced = sun;
}

#include "menu.hpp"

bool register_var(const char* name, ConfigVarType type, int64_t fallback, ConfigVarHandle& handle) {
    ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
    desc.name = name;
    desc.type = type;
    desc.default_bool = fallback != 0;
    desc.default_int = fallback;
    return svc_config->register_var(mod_ctx, &desc, &handle) == MOD_OK;
}

}

extern "C" {

// Loads shaders, registers options, draw types, hooks and the menu.
MOD_EXPORT ModResult mod_initialize(ModError* error) {
    if (svc_resource->load(mod_ctx, "rt.wgsl", &g_shaderSource) != MOD_OK) {
        return mods::set_error(error, MOD_ERROR, "failed to load rt.wgsl");
    }
    if (!register_var("effectEnabled", CONFIG_VAR_BOOL, 0, g_cvarEnabled) ||
        !register_var("characters", CONFIG_VAR_BOOL, 0, g_cvarCharacters) ||
        !register_var("lights", CONFIG_VAR_INT, 0, g_cvarLights) ||
        !register_var("reflections", CONFIG_VAR_INT, 0, g_cvarReflections) ||
        !register_var("bounce", CONFIG_VAR_INT, 0, g_cvarBounce) ||
        !register_var("bounceRays", CONFIG_VAR_INT, 6, g_cvarBounceRays) ||
        !register_var("occlusion", CONFIG_VAR_INT, 0, g_cvarOcclusion) ||
        !register_var("occlusionRadius", CONFIG_VAR_INT, 80, g_cvarOcclusionRadius) ||
        !register_var("occlusionRays", CONFIG_VAR_INT, 6, g_cvarOcclusionRays) ||
        !register_var("maneHeight", CONFIG_VAR_INT, 115, g_cvarManeHeight) ||
        !register_var("softShadows", CONFIG_VAR_BOOL, 0, g_cvarSoftShadows) ||
        !register_var("windows", CONFIG_VAR_INT, 0, g_cvarWindows) ||
        !register_var("hairQuality", CONFIG_VAR_INT, 0, g_cvarHairQuality) ||
        !register_var("hairLength", CONFIG_VAR_INT, 66, g_cvarHairLength) ||
        !register_var("hairStiffness", CONFIG_VAR_INT, 20, g_cvarHairStiffness) ||
        !register_var("hairPhysics", CONFIG_VAR_INT, 100, g_cvarHairBounce) ||
        !register_var("hairWind", CONFIG_VAR_INT, 100, g_cvarHairWind) ||
        !register_var("language", CONFIG_VAR_INT, 0, g_cvarLanguage) ||
        !register_var("tracer", CONFIG_VAR_INT, 0, g_cvarTracer) ||
        !register_var("strength", CONFIG_VAR_INT, 45, g_cvarStrength) ||
        !register_var("samples", CONFIG_VAR_INT, 4, g_cvarSamples) ||
        !register_var("softness", CONFIG_VAR_INT, 2, g_cvarSoftness) ||
        !register_var("bias", CONFIG_VAR_INT, 8, g_cvarBias) ||
        !register_var("minDistance", CONFIG_VAR_INT, 40, g_cvarMinDistance) ||
        !register_var("debugView", CONFIG_VAR_INT, 0, g_cvarDebug))
    {
        return mods::set_error(error, MOD_ERROR, "failed to register options");
    }
    if (svc_gfx->get_device_info(mod_ctx, &g_deviceInfo) != MOD_OK) {
        return mods::set_error(error, MOD_ERROR, "failed to query device info");
    }
    GfxDrawTypeDesc drawDesc = GFX_DRAW_TYPE_DESC_INIT;
    drawDesc.label = "ray traced shadows";
    drawDesc.draw = on_draw;
    if (svc_gfx->register_draw_type(mod_ctx, &drawDesc, &g_drawType) != MOD_OK) {
        return mods::set_error(error, MOD_ERROR, "failed to register draw type");
    }
    if (svc_resource->load(mod_ctx, "hair.wgsl", &g_hairShader) != MOD_OK) {
        return mods::set_error(error, MOD_ERROR, "failed to load hair.wgsl");
    }
    GfxDrawTypeDesc hairDesc = GFX_DRAW_TYPE_DESC_INIT;
    hairDesc.label = "strand hair";
    hairDesc.draw = on_draw_hair;
    if (svc_gfx->register_draw_type(mod_ctx, &hairDesc, &g_hairDrawType) != MOD_OK) {
        return mods::set_error(error, MOD_ERROR, "failed to register hair draw type");
    }
    if (!rtcores::initialize()) {
        return mods::set_error(error, MOD_ERROR, "failed to set up the RT cores mode");
    }
    GfxStageHookDesc stageDesc = GFX_STAGE_HOOK_DESC_INIT;
    stageDesc.callback = on_scene_after_opaque;
    if (svc_gfx->register_stage_hook(
            mod_ctx, GFX_STAGE_SCENE_AFTER_OPAQUE, &stageDesc, &g_stageHook) != MOD_OK)
    {
        return mods::set_error(error, MOD_ERROR, "failed to register stage hook");
    }
    GfxStageHookDesc endDesc = GFX_STAGE_HOOK_DESC_INIT;
    endDesc.callback = on_frame_end;
    GfxStageHookHandle endHook = 0;
    if (svc_gfx->register_stage_hook(mod_ctx, GFX_STAGE_FRAME_AFTER_HUD, &endDesc, &endHook) != MOD_OK) {
        return mods::set_error(error, MOD_ERROR, "failed to register frame end hook");
    }
    if (mods::hook::add_pre<ModelUpdate>(on_model) != MOD_OK ||
        mods::hook::add_pre<ModelEntry>(on_model) != MOD_OK ||
        mods::hook::add_pre<GameShadowImageDraw>(on_game_shadow) != MOD_OK ||
        mods::hook::add_pre<GameShadowDraw>(on_game_shadow) != MOD_OK)
    {
        return mods::set_error(error, MOD_ERROR, "failed to hook the game");
    }
    void* active = nullptr;
    void* lookup = nullptr;
    if (svc_hook->resolve(mod_ctx, "dusk::interp::is_presentation_active", &active, nullptr) == MOD_OK &&
        svc_hook->resolve(mod_ctx, "dusk::interp::lookup_replacement", &lookup, nullptr) == MOD_OK)
    {
        characters::presentation_active = reinterpret_cast<bool (*)()>(active);
        characters::lookup_replacement = reinterpret_cast<bool (*)(const void*, Mtx)>(lookup);
    } else {
        svc_log->info(mod_ctx, "frame interpolation not found: hair may lag behind the animation");
    }
    UiModsPanelDesc panelDesc = UI_MODS_PANEL_DESC_INIT;
    panelDesc.build = menu::panel;
    svc_ui->register_mods_panel(mod_ctx, &panelDesc);
    return MOD_OK;
}

MOD_EXPORT ModResult mod_update(ModError*) {
    return MOD_OK;
}

// Releases GPU resources and detaches from the game.
MOD_EXPORT ModResult mod_shutdown(ModError*) {
    rtcores::shutdown();
    release_pipelines();
    release_hair_gpu();
    if (daAlink_c* link = daAlink_getAlinkActorClass()) {
        hair_joints::detach(link->mpLinkHatModel);
    }
    svc_resource->free(mod_ctx, &g_hairShader);
    g_hairVertices.reset();
    g_hair = {};
    if (g_gpu.nodes != nullptr) {
        wgpuBufferRelease(g_gpu.nodes);
    }
    if (g_gpu.tris != nullptr) {
        wgpuBufferRelease(g_gpu.tris);
    }
    g_gpu = {};
    g_pendingGeometry.reset();
    g_geometryHash = 0;
    g_hasGeometry = false;
    g_models.clear();
    room::g_models.clear();
    g_world = {};
    g_characters = {};
    g_tracing = false;
    svc_resource->free(mod_ctx, &g_shaderSource);
    return MOD_OK;
}
}
