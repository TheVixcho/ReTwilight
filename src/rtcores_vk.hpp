// A small Vulkan device of our own with VK_KHR_ray_query: the game renders through WebGPU, which
// has no access to the ray tracing cores. Data goes in and out through host memory.
#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <dlfcn.h>

#include <cstring>
#include <string>
#include <vector>

namespace rtvk {

#define RTVK_INSTANCE(X) \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkEnumerateDeviceExtensionProperties) \
    X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceFeatures2) \
    X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define RTVK_DEVICE(X) \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateBuffer) \
    X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) \
    X(vkBindBufferMemory) X(vkMapMemory) X(vkGetBufferDeviceAddress) \
    X(vkCreateAccelerationStructureKHR) X(vkDestroyAccelerationStructureKHR) \
    X(vkGetAccelerationStructureBuildSizesKHR) X(vkGetAccelerationStructureDeviceAddressKHR) \
    X(vkCmdBuildAccelerationStructuresKHR) X(vkCreateShaderModule) X(vkDestroyShaderModule) \
    X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreatePipelineLayout) \
    X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkDestroyPipeline) \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) \
    X(vkUpdateDescriptorSets) X(vkCreateCommandPool) X(vkDestroyCommandPool) \
    X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) \
    X(vkCmdPipelineBarrier) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdDispatch) \
    X(vkCreateFence) X(vkDestroyFence) X(vkResetFences) X(vkGetFenceStatus) X(vkQueueSubmit) \
    X(vkResetCommandBuffer)

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceAddress address = 0;
    VkDeviceSize size = 0;
};

struct Accel {
    VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
    Buffer storage;
};

// Matches the Params block of rtcores.comp.
struct Params {
    float world_from_proj[16];
    float world_from_view[16];
    float light[4];
    float eye[4];
    uint32_t size[4];
    float extra[4];
};

class Tracer {
public:
    std::string error;
    std::string deviceName;

    bool init(const void* spirv, size_t spirvBytes) {
        library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) return fail("libvulkan.so.1 not found");
        getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            dlsym(library, "vkGetInstanceProcAddr"));
        auto createInstance =
            reinterpret_cast<PFN_vkCreateInstance>(getProc(nullptr, "vkCreateInstance"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instanceInfo.pApplicationInfo = &app;
        if (createInstance(&instanceInfo, nullptr, &instance) != VK_SUCCESS) {
            return fail("cannot create a Vulkan instance");
        }
#define X(name) name = reinterpret_cast<PFN_##name>(getProc(instance, #name));
        RTVK_INSTANCE(X)
#undef X
        return create_device() && create_pipeline(spirv, spirvBytes);
    }

    // Triangles as 9 floats each. Level and characters are separate so they can use their own gap.
    // Submits and returns; collect() picks the result up later so the game never waits.
    bool trace(const std::vector<float>& world, const std::vector<float>& characters,
        const void* pixels, Params params) {
        const uint32_t count = params.size[0] * params.size[1];
        if (count == 0 || (world.empty() && characters.empty())) return false;
        const VkBufferUsageFlags storageUse = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (!reserve(input, count * 8ull, storageUse) || !reserve(output, count * 8ull, storageUse, true, true) ||
            !reserve(paramBuffer, sizeof(Params), storageUse))
        {
            return fail("out of GPU memory");
        }
        std::memcpy(input.mapped, pixels, count * 8ull);
        std::memcpy(paramBuffer.mapped, &params, sizeof(params));

        vkResetCommandBuffer(command, 0);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(command, &begin);

        std::vector<VkAccelerationStructureInstanceKHR> instances;
        const std::vector<float>* sets[2] = {&world, &characters};
        for (int i = 0; i < 2; ++i) {
            if (sets[i]->empty()) continue;
            const bool unchanged = i == 0 && bottom[0].handle != VK_NULL_HANDLE &&
                                   *sets[0] == builtWorld;
            if (!unchanged) {
            if (!reserve(vertices[i], sets[i]->size() * sizeof(float),
                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR))
            {
                return fail("out of GPU memory");
            }
            std::memcpy(vertices[i].mapped, sets[i]->data(), sets[i]->size() * sizeof(float));
            VkAccelerationStructureGeometryKHR geometry{
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
            geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& triangles = geometry.geometry.triangles;
            triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles.vertexData.deviceAddress = vertices[i].address;
            triangles.vertexStride = 3 * sizeof(float);
            triangles.maxVertex = static_cast<uint32_t>(sets[i]->size() / 3) - 1;
            triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
            if (!build(bottom[i], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, geometry,
                    static_cast<uint32_t>(sets[i]->size() / 9), scratch[i]))
            {
                return false;
            }
            if (i == 0) builtWorld = *sets[0];
            }
            VkAccelerationStructureDeviceAddressInfoKHR addressInfo{
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
            addressInfo.accelerationStructure = bottom[i].handle;
            VkAccelerationStructureInstanceKHR instanceData{};
            instanceData.transform.matrix[0][0] = 1.0f;
            instanceData.transform.matrix[1][1] = 1.0f;
            instanceData.transform.matrix[2][2] = 1.0f;
            instanceData.mask = i == 0 ? 1 : 2;
            instanceData.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            instanceData.accelerationStructureReference =
                vkGetAccelerationStructureDeviceAddressKHR(device, &addressInfo);
            instances.push_back(instanceData);
        }
        barrier(VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
        if (!reserve(instanceBuffer, instances.size() * sizeof(instances[0]),
                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR))
        {
            return fail("out of GPU memory");
        }
        std::memcpy(
            instanceBuffer.mapped, instances.data(), instances.size() * sizeof(instances[0]));
        VkAccelerationStructureGeometryKHR geometry{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        geometry.geometry.instances.sType =
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        geometry.geometry.instances.data.deviceAddress = instanceBuffer.address;
        if (!build(top, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, geometry,
                static_cast<uint32_t>(instances.size()), scratch[2]))
        {
            return false;
        }
        barrier(VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

        write_descriptors();
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(
            command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
        vkCmdDispatch(command, (params.size[0] + 7) / 8, (params.size[1] + 7) / 8, 1);
        vkEndCommandBuffer(command);

        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        vkResetFences(device, 1, &fence);
        if (vkQueueSubmit(queue, 1, &submit, fence) != VK_SUCCESS) {
            return fail("cannot submit the trace");
        }
        pending = count;
        return true;
    }

    bool busy() const { return pending != 0; }

    // True once, when the submitted trace has finished.
    bool collect(std::vector<float>& out) {
        if (pending == 0) return false;
        const VkResult status = vkGetFenceStatus(device, fence);
        if (status == VK_NOT_READY) return false;
        if (status != VK_SUCCESS) {
            pending = 0;
            return fail("the ray tracing device was lost");
        }
        out.resize(pending * 2);
        std::memcpy(out.data(), output.mapped, pending * 8ull);
        pending = 0;
        return true;
    }

    void shutdown() {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
            for (Accel* a : {&bottom[0], &bottom[1], &top}) destroy(*a);
            for (Buffer* b : {&input, &output, &paramBuffer, &vertices[0], &vertices[1],
                     &instanceBuffer, &scratch[0], &scratch[1], &scratch[2]})
            {
                destroy(*b);
            }
            if (fence) vkDestroyFence(device, fence, nullptr);
            if (commandPool) vkDestroyCommandPool(device, commandPool, nullptr);
            if (descriptorPool) vkDestroyDescriptorPool(device, descriptorPool, nullptr);
            if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
            if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
            if (setLayout) vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance != VK_NULL_HANDLE) vkDestroyInstance(instance, nullptr);
        if (library != nullptr) dlclose(library);
        *this = Tracer{};
    }

private:
    bool fail(const char* what) {
        error = what;
        return false;
    }

    bool create_device() {
        uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance, &count, devices.data());
        const char* wanted[] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
            VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
        for (VkPhysicalDevice candidate : devices) {
            uint32_t extensionCount = 0;
            vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extensionCount, nullptr);
            std::vector<VkExtensionProperties> extensions(extensionCount);
            vkEnumerateDeviceExtensionProperties(
                candidate, nullptr, &extensionCount, extensions.data());
            int found = 0;
            for (const char* name : wanted) {
                for (const auto& e : extensions) {
                    if (std::strcmp(e.extensionName, name) == 0) {
                        ++found;
                        break;
                    }
                }
            }
            if (found != 3) continue;
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(candidate, &properties);
            // Prefer a discrete GPU over an integrated one.
            if (physical == VK_NULL_HANDLE ||
                properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
            {
                physical = candidate;
                deviceName = properties.deviceName;
            }
        }
        if (physical == VK_NULL_HANDLE) return fail("no GPU with ray query support");

        uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &familyCount, families.data());
        uint32_t family = 0;
        while (family < familyCount && !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
            ++family;
        }
        if (family == familyCount) return fail("no compute queue");

        VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        rayQuery.rayQuery = VK_TRUE;
        VkPhysicalDeviceAccelerationStructureFeaturesKHR accel{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
        accel.accelerationStructure = VK_TRUE;
        accel.pNext = &rayQuery;
        VkPhysicalDeviceVulkan12Features features{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        features.bufferDeviceAddress = VK_TRUE;
        features.pNext = &accel;
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.pNext = &features;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queueInfo;
        info.enabledExtensionCount = 3;
        info.ppEnabledExtensionNames = wanted;
        if (vkCreateDevice(physical, &info, nullptr, &device) != VK_SUCCESS) {
            return fail("cannot create a ray tracing device");
        }
#define X(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
        RTVK_DEVICE(X)
#undef X
        vkGetDeviceQueue(device, family, 0, &queue);
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = family;
        vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool);
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = commandPool;
        allocate.commandBufferCount = 1;
        vkAllocateCommandBuffers(device, &allocate, &command);
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        vkCreateFence(device, &fenceInfo, nullptr, &fence);
        return true;
    }

    bool create_pipeline(const void* spirv, size_t spirvBytes) {
        std::vector<uint32_t> code(spirvBytes / 4);
        std::memcpy(code.data(), spirv, code.size() * 4);
        VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        moduleInfo.codeSize = code.size() * 4;
        moduleInfo.pCode = code.data();
        VkShaderModule module = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device, &moduleInfo, nullptr, &module) != VK_SUCCESS) {
            return fail("cannot load rtcores.spv");
        }
        VkDescriptorSetLayoutBinding bindings[4]{};
        for (uint32_t i = 0; i < 4; ++i) {
            bindings[i].binding = i;
            bindings[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR :
                                                  VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[i].descriptorCount = 1;
            bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo setInfo{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        setInfo.bindingCount = 4;
        setInfo.pBindings = bindings;
        vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout);
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &setLayout;
        vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout);
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipelineInfo.stage.module = module;
        pipelineInfo.stage.pName = "main";
        pipelineInfo.layout = layout;
        const VkResult result = vkCreateComputePipelines(
            device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline);
        vkDestroyShaderModule(device, module, nullptr);
        if (result != VK_SUCCESS) return fail("cannot create the ray query pipeline");

        VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3}};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 2;
        poolInfo.pPoolSizes = sizes;
        vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool);
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool = descriptorPool;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &setLayout;
        return vkAllocateDescriptorSets(device, &allocate, &set) == VK_SUCCESS ||
               fail("cannot allocate descriptors");
    }

    // Host visible buffer that only ever grows.
    bool reserve(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host = true, bool cached = false) {
        if (b.handle != VK_NULL_HANDLE && b.size >= size) return true;
        destroy(b);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size + size / 4;
        info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        if (vkCreateBuffer(device, &info, nullptr, &b.handle) != VK_SUCCESS) return false;
        VkMemoryRequirements need;
        vkGetBufferMemoryRequirements(device, b.handle, &need);
        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(physical, &memory);
        VkMemoryPropertyFlags flags =
            host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT :
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        const auto find = [&](VkMemoryPropertyFlags wanted) {
            uint32_t i = 0;
            while (i < memory.memoryTypeCount && !((need.memoryTypeBits & (1u << i)) &&
                                                      (memory.memoryTypes[i].propertyFlags &
                                                          wanted) == wanted))
            {
                ++i;
            }
            return i;
        };
        uint32_t type =
            cached ? find(flags | VK_MEMORY_PROPERTY_HOST_CACHED_BIT) : memory.memoryTypeCount;
        if (type == memory.memoryTypeCount) type = find(flags);
        if (type == memory.memoryTypeCount) return false;
        VkMemoryAllocateFlagsInfo addressFlag{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        addressFlag.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.pNext = &addressFlag;
        allocate.allocationSize = need.size;
        allocate.memoryTypeIndex = type;
        if (vkAllocateMemory(device, &allocate, nullptr, &b.memory) != VK_SUCCESS) return false;
        vkBindBufferMemory(device, b.handle, b.memory, 0);
        if (host) vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped);
        VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        addressInfo.buffer = b.handle;
        b.address = vkGetBufferDeviceAddress(device, &addressInfo);
        b.size = info.size;
        return true;
    }

    bool build(Accel& accel, VkAccelerationStructureTypeKHR type,
        const VkAccelerationStructureGeometryKHR& geometry, uint32_t primitives, Buffer& work) {
        VkAccelerationStructureBuildGeometryInfoKHR info{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = type;
        info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        info.geometryCount = 1;
        info.pGeometries = &geometry;
        VkAccelerationStructureBuildSizesInfoKHR sizes{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(device,
            VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &primitives, &sizes);
        if (accel.handle == VK_NULL_HANDLE || accel.storage.size < sizes.accelerationStructureSize) {
            destroy(accel);
            if (!reserve(accel.storage, sizes.accelerationStructureSize,
                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false))
            {
                return fail("out of GPU memory");
            }
            VkAccelerationStructureCreateInfoKHR create{
                VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
            create.buffer = accel.storage.handle;
            create.size = accel.storage.size;
            create.type = type;
            if (vkCreateAccelerationStructureKHR(device, &create, nullptr, &accel.handle) !=
                VK_SUCCESS)
            {
                return fail("cannot create an acceleration structure");
            }
        }
        // 256 covers every driver's scratch alignment.
        if (!reserve(work, sizes.buildScratchSize + 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false))
        {
            return fail("out of GPU memory");
        }
        info.dstAccelerationStructure = accel.handle;
        info.scratchData.deviceAddress = (work.address + 255) & ~VkDeviceAddress(255);
        VkAccelerationStructureBuildRangeInfoKHR range{primitives, 0, 0, 0};
        const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
        vkCmdBuildAccelerationStructuresKHR(command, 1, &info, &ranges);
        return true;
    }

    void barrier(VkPipelineStageFlags from, VkPipelineStageFlags to) {
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        memory.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkCmdPipelineBarrier(command, from, to, 0, 1, &memory, 0, nullptr, 0, nullptr);
    }

    void write_descriptors() {
        VkWriteDescriptorSetAccelerationStructureKHR accel{
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
        accel.accelerationStructureCount = 1;
        accel.pAccelerationStructures = &top.handle;
        const VkDescriptorBufferInfo buffers[3] = {{input.handle, 0, VK_WHOLE_SIZE},
            {output.handle, 0, VK_WHOLE_SIZE}, {paramBuffer.handle, 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet writes[4]{};
        for (uint32_t i = 0; i < 4; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR :
                                                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            if (i == 0) {
                writes[i].pNext = &accel;
            } else {
                writes[i].pBufferInfo = &buffers[i - 1];
            }
        }
        vkUpdateDescriptorSets(device, 4, writes, 0, nullptr);
    }

    void destroy(Buffer& b) {
        if (b.handle) vkDestroyBuffer(device, b.handle, nullptr);
        if (b.memory) vkFreeMemory(device, b.memory, nullptr);
        b = {};
    }
    void destroy(Accel& a) {
        if (a.handle) vkDestroyAccelerationStructureKHR(device, a.handle, nullptr);
        a.handle = VK_NULL_HANDLE;
        destroy(a.storage);
    }

    void* library = nullptr;
    PFN_vkGetInstanceProcAddr getProc = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    Buffer input, output, paramBuffer, vertices[2], instanceBuffer, scratch[3];
    Accel bottom[2], top;
    std::vector<float> builtWorld;
    uint32_t pending = 0;  // pixels of the trace in flight
#define X(name) PFN_##name name = nullptr;
    RTVK_INSTANCE(X)
    RTVK_DEVICE(X)
#undef X
};

}  // namespace rtvk
