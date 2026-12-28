#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void *lh;
static VkPhysicalDeviceMemoryProperties mp;
static int pick_mem(uint32_t bits, uint32_t flags) {
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & flags) == flags) return (int)i;
    }
    return -1;
}
static uint32_t *read_spv(const char *p, size_t *sz) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint32_t *b = malloc((size_t)n); fread(b, 1, (size_t)n, f); fclose(f); *sz = (size_t)n; return b;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!lh) { printf("VK13_EXT_DLOPEN_FAILED\n"); return 1; }
    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)dlsym(lh, "vkCreateInstance");
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lh, "vkGetInstanceProcAddr");
    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)dlsym(lh, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties2 vkGP2 = (PFN_vkGetPhysicalDeviceProperties2)dlsym(lh, "vkGetPhysicalDeviceProperties2");
    PFN_vkGetPhysicalDeviceFeatures2 vkGF2 = (PFN_vkGetPhysicalDeviceFeatures2)dlsym(lh, "vkGetPhysicalDeviceFeatures2");
    PFN_vkEnumerateDeviceExtensionProperties vkEDE = (PFN_vkEnumerateDeviceExtensionProperties)dlsym(lh, "vkEnumerateDeviceExtensionProperties");
    PFN_vkGetPhysicalDeviceMemoryProperties vkGMP = (PFN_vkGetPhysicalDeviceMemoryProperties)dlsym(lh, "vkGetPhysicalDeviceMemoryProperties");
    PFN_vkCreateDevice vkCD = (PFN_vkCreateDevice)dlsym(lh, "vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)dlsym(lh, "vkGetDeviceProcAddr");

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "vk13ext", 1, "t", 1, VK_API_VERSION_1_3 };
    VkInstance inst = NULL;
    if (vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL}, NULL, &inst) != VK_SUCCESS) {
        printf("VK13_EXT_INST_FAILED\n"); return 1;
    }
    uint32_t n = 1; VkPhysicalDevice pd = NULL; vkEPD(inst, &n, &pd);
    vkGMP(pd, &mp);

    // 1. Check Vulkan13Properties maxBufferSize fix & subgroup props
    VkPhysicalDeviceVulkan13Properties p13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &p13 };
    vkGP2(pd, &p2);
    printf("Vulkan13Properties: maxBufferSize=%llu minSG=%u maxSG=%u sgStages=0x%x\n",
        (unsigned long long)p13.maxBufferSize, p13.minSubgroupSize, p13.maxSubgroupSize, p13.requiredSubgroupSizeStages);
    if (p13.maxBufferSize < (1ULL << 30) || p13.minSubgroupSize != 32 || p13.maxSubgroupSize != 64) {
        printf("VK13_EXT_PROPS_FAILED\n"); return 2;
    }

    // 2. Check ALL 15/15 Vulkan13Features, standalone features, EDS features, and variableMultisampleRate
    VkPhysicalDeviceImageRobustnessFeatures fir = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES };
    VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures fzw = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES, &fir };
    VkPhysicalDeviceExtendedDynamicState2FeaturesEXT feds2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT, &fzw };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT feds1 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT, &feds2 };
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &feds1 };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f13 };
    vkGF2(pd, &f2);
    if (!f2.features.variableMultisampleRate ||
        !f13.robustImageAccess || !f13.inlineUniformBlock ||
        !f13.descriptorBindingInlineUniformBlockUpdateAfterBind ||
        !f13.pipelineCreationCacheControl || !f13.privateData ||
        !f13.shaderDemoteToHelperInvocation || !f13.shaderTerminateInvocation ||
        !f13.subgroupSizeControl || !f13.computeFullSubgroups ||
        !f13.synchronization2 || !f13.textureCompressionASTC_HDR ||
        !f13.shaderZeroInitializeWorkgroupMemory || !f13.dynamicRendering ||
        !f13.shaderIntegerDotProduct || !f13.maintenance4 ||
        !fir.robustImageAccess || !fzw.shaderZeroInitializeWorkgroupMemory ||
        !feds1.extendedDynamicState || !feds2.extendedDynamicState2) {
        printf("VK13_EXT_FEATURES_FAILED\n"); return 3;
    }

    // 3. Check extensions enumerated + tool properties
    uint32_t ec = 0; vkEDE(pd, NULL, &ec, NULL);
    VkExtensionProperties *exts = calloc(ec, sizeof(VkExtensionProperties));
    vkEDE(pd, NULL, &ec, exts);
    const char *reqExts[] = {
        "VK_KHR_dynamic_rendering", "VK_EXT_extended_dynamic_state", "VK_EXT_extended_dynamic_state2",
        "VK_EXT_private_data", "VK_EXT_pipeline_creation_cache_control", "VK_EXT_subgroup_size_control",
        "VK_EXT_shader_demote_to_helper_invocation", "VK_KHR_shader_terminate_invocation",
        "VK_KHR_shader_integer_dot_product", "VK_KHR_zero_initialize_workgroup_memory",
        "VK_EXT_image_robustness", "VK_EXT_tooling_info"
    };
    for (size_t i = 0; i < sizeof(reqExts)/sizeof(reqExts[0]); i++) {
        int found = 0;
        for (uint32_t j = 0; j < ec; j++) if (!strcmp(exts[j].extensionName, reqExts[i])) { found = 1; break; }
        if (!found) { printf("VK13_EXT_ENUM_MISSING_%s_FAILED\n", reqExts[i]); return 4; }
    }
    free(exts);

    PFN_vkGetPhysicalDeviceToolPropertiesEXT fnTool = (PFN_vkGetPhysicalDeviceToolPropertiesEXT)gipa(inst, "vkGetPhysicalDeviceToolPropertiesEXT");
    uint32_t tc = 0;
    if (!fnTool || fnTool(pd, &tc, NULL) != VK_SUCCESS) {
        printf("VK13_EXT_TOOLING_FAILED\n"); return 5;
    }

    // 4. Create device enabling ALL 12 unlocked extensions + variableMultisampleRate + full Vulkan 1.3 features!
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkPhysicalDeviceFeatures reqCore = {0};
    reqCore.variableMultisampleRate = VK_TRUE;
    VkDevice dev = NULL;
    VkResult r = vkCD(pd, &(VkDeviceCreateInfo){
        VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f13, 0, 1, &qci, 0, NULL,
        (uint32_t)(sizeof(reqExts)/sizeof(reqExts[0])), reqExts, &reqCore
    }, NULL, &dev);
    printf("vkCreateDevice(12 unlocked exts + variableMultisampleRate) r=%d dev=%p\n", r, (void*)dev);
    if (r != VK_SUCCESS || !dev) { printf("VK13_EXT_CREATEDEV_FAILED\n"); return 6; }

    // 5. PrivateData via EXT alias
    PFN_vkCreatePrivateDataSlotEXT cSlot = (PFN_vkCreatePrivateDataSlotEXT)gdpa(dev, "vkCreatePrivateDataSlotEXT");
    PFN_vkDestroyPrivateDataSlotEXT dSlot = (PFN_vkDestroyPrivateDataSlotEXT)gdpa(dev, "vkDestroyPrivateDataSlotEXT");
    PFN_vkSetPrivateDataEXT sData = (PFN_vkSetPrivateDataEXT)gdpa(dev, "vkSetPrivateDataEXT");
    PFN_vkGetPrivateDataEXT gData = (PFN_vkGetPrivateDataEXT)gdpa(dev, "vkGetPrivateDataEXT");
    VkPrivateDataSlot slot = VK_NULL_HANDLE;
    uint64_t val = 0;
    if (!cSlot || !sData || !gData || !dSlot ||
        cSlot(dev, &(VkPrivateDataSlotCreateInfo){VK_STRUCTURE_TYPE_PRIVATE_DATA_SLOT_CREATE_INFO}, NULL, &slot) != VK_SUCCESS ||
        sData(dev, VK_OBJECT_TYPE_DEVICE, (uint64_t)(uintptr_t)dev, slot, 0xCAFEBABE12345678ULL) != VK_SUCCESS) {
        printf("VK13_EXT_PRIVATEDATA_FAILED\n"); return 7;
    }
    gData(dev, VK_OBJECT_TYPE_DEVICE, (uint64_t)(uintptr_t)dev, slot, &val);
    dSlot(dev, slot, NULL);
    printf("PrivateDataEXT got=0x%llx\n", (unsigned long long)val);
    if (val != 0xCAFEBABE12345678ULL) { printf("VK13_EXT_PRIVATEDATA_MISMATCH_FAILED\n"); return 7; }

    // 6. Pipeline Creation Cache Control + EDS1/EDS2 EXT aliases check
    #define G(t, nm) t nm = (t)gdpa(dev, #nm); if (!nm) { printf("VK13_EXT_MISSING_%s_FAILED\n", #nm); return 8; }
    G(PFN_vkCreatePipelineCache, vkCreatePipelineCache);
    G(PFN_vkDestroyPipelineCache, vkDestroyPipelineCache);
    G(PFN_vkCreateShaderModule, vkCreateShaderModule);
    G(PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    G(PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    G(PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    G(PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    G(PFN_vkDestroyPipeline, vkDestroyPipeline);
    G(PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    G(PFN_vkCmdSetCullModeEXT, vkCmdSetCullModeEXT);
    G(PFN_vkCmdSetFrontFaceEXT, vkCmdSetFrontFaceEXT);
    G(PFN_vkCmdSetViewportWithCountEXT, vkCmdSetViewportWithCountEXT);
    G(PFN_vkCmdSetScissorWithCountEXT, vkCmdSetScissorWithCountEXT);
    G(PFN_vkCmdSetPrimitiveTopologyEXT, vkCmdSetPrimitiveTopologyEXT);
    G(PFN_vkCmdSetRasterizerDiscardEnableEXT, vkCmdSetRasterizerDiscardEnableEXT);
    G(PFN_vkCmdBindVertexBuffers2EXT, vkCmdBindVertexBuffers2EXT);
    G(PFN_vkCreateImage, vkCreateImage);
    G(PFN_vkGetImageMemoryRequirements, vkGetImageMemoryRequirements);
    G(PFN_vkAllocateMemory, vkAllocateMemory);
    G(PFN_vkBindImageMemory, vkBindImageMemory);
    G(PFN_vkCreateImageView, vkCreateImageView);
    G(PFN_vkCreateBuffer, vkCreateBuffer);
    G(PFN_vkGetBufferMemoryRequirements, vkGetBufferMemoryRequirements);
    G(PFN_vkBindBufferMemory, vkBindBufferMemory);
    G(PFN_vkMapMemory, vkMapMemory);
    G(PFN_vkCreateCommandPool, vkCreateCommandPool);
    G(PFN_vkAllocateCommandBuffers, vkAllocateCommandBuffers);
    G(PFN_vkBeginCommandBuffer, vkBeginCommandBuffer);
    G(PFN_vkEndCommandBuffer, vkEndCommandBuffer);
    G(PFN_vkResetCommandBuffer, vkResetCommandBuffer);
    G(PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    G(PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    G(PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    G(PFN_vkCmdDraw, vkCmdDraw);
    G(PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    G(PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    G(PFN_vkGetDeviceQueue, vkGetDeviceQueue);
    G(PFN_vkCreateFence, vkCreateFence);
    G(PFN_vkWaitForFences, vkWaitForFences);
    G(PFN_vkResetFences, vkResetFences);
    G(PFN_vkQueueSubmit, vkQueueSubmit);
    G(PFN_vkDestroyDevice, vkDestroyDevice);
    (void)vkCmdBindVertexBuffers2EXT;

    VkPipelineCache pc = VK_NULL_HANDLE;
    vkCreatePipelineCache(dev, &(VkPipelineCacheCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}, NULL, &pc);
    size_t csz = 0; uint32_t *ccode = read_spv("read_img.spv", &csz);
    VkShaderModule csm = VK_NULL_HANDLE;
    vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, csz, ccode}, NULL, &csm);
    free(ccode);
    VkDescriptorSetLayoutBinding cb0[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayout cdsl = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, cb0}, NULL, &cdsl);
    VkPipelineLayout cpl = VK_NULL_HANDLE;
    vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &cdsl, 0, NULL}, NULL, &cpl);
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = csm; cci.stage.pName = "main"; cci.layout = cpl;
    VkPipeline cp1 = VK_NULL_HANDLE, cp2 = VK_NULL_HANDLE, cp3 = VK_NULL_HANDLE;
    VkResult rMiss = vkCreateComputePipelines(dev, pc, 1, &cci, NULL, &cp1);
    cci.flags = 0;
    VkResult rBuild = vkCreateComputePipelines(dev, pc, 1, &cci, NULL, &cp2);
    cci.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    VkResult rHit = vkCreateComputePipelines(dev, pc, 1, &cci, NULL, &cp3);
    printf("CacheControl: miss=%d build=%d hit=%d\n", rMiss, rBuild, rHit);
    if (rMiss != VK_PIPELINE_COMPILE_REQUIRED || rBuild != VK_SUCCESS || rHit != VK_SUCCESS) {
        printf("VK13_EXT_CACHECTRL_FAILED\n"); return 9;
    }

    // 7. Real GPU EDS1 + EDS2 rendering check using tri.spv + snorm_frag.spv
    size_t vsz = 0, fsz = 0;
    uint32_t *vcode = read_spv("tri.spv", &vsz), *fcode = read_spv("snorm_frag.spv", &fsz);
    VkShaderModule vsm = VK_NULL_HANDLE, fsm = VK_NULL_HANDLE;
    vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, vsz, vcode}, NULL, &vsm);
    vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, fsz, fcode}, NULL, &fsm);
    free(vcode); free(fcode);
    VkPipelineLayout gpl = VK_NULL_HANDLE;
    vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &gpl);
    VkPipelineShaderStageCreateInfo stages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vsm, "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm, "main", NULL },
    };
    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 0, NULL, 0, NULL };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = {0}; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, 0, 1, &cba };
    VkDynamicState ds[6] = {
        VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT,
        VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE
    };
    VkPipelineDynamicStateCreateInfo dsi = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 6, ds };
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo pri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf, 0, 0 };
    VkGraphicsPipelineCreateInfo gci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pri, 0, 2, stages, &vis, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, &dsi, gpl, 0, 0, 0, -1 };
    VkPipeline gp = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gci, NULL, &gp) != VK_SUCCESS || !gp) {
        printf("VK13_EXT_EDS_PIPE_FAILED\n"); return 10;
    }

    VkImage img; vkCreateImage(dev, &(VkImageCreateInfo){VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, cf, {16,16,1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED}, NULL, &img);
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, img, &mr);
    VkDeviceMemory im; vkAllocateMemory(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, pick_mem(mr.memoryTypeBits, 1)}, NULL, &im); vkBindImageMemory(dev, img, im, 0);
    VkImageView iv; vkCreateImageView(dev, &(VkImageViewCreateInfo){VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, img, VK_IMAGE_VIEW_TYPE_2D, cf, {0,0,0,0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}}, NULL, &iv);
    VkBuffer rb; vkCreateBuffer(dev, &(VkBufferCreateInfo){VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 16*16*4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL}, NULL, &rb);
    vkGetBufferMemoryRequirements(dev, rb, &mr);
    VkDeviceMemory rm; vkAllocateMemory(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, pick_mem(mr.memoryTypeBits, 6)}, NULL, &rm); vkBindBufferMemory(dev, rb, rm, 0);
    volatile uint8_t *px = NULL; vkMapMemory(dev, rm, 0, 16*16*4, 0, (void**)&px);

    VkCommandPool pool; vkCreateCommandPool(dev, &(VkCommandPoolCreateInfo){VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0}, NULL, &pool);
    VkCommandBuffer cb; vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}, &cb);
    VkQueue q; vkGetDeviceQueue(dev, 0, 0, &q);
    VkFence fn; vkCreateFence(dev, &(VkFenceCreateInfo){VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}, NULL, &fn);

    uint8_t r0 = 0, r1 = 0, r2 = 0;
    for (int rd = 0; rd < 3; rd++) {
        vkResetFences(dev, 1, &fn); vkResetCommandBuffer(cb, 0);
        vkBeginCommandBuffer(cb, &(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
        VkImageMemoryBarrier b1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, img, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b1);
        VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, iv, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0,0,0,1}}} };
        vkCmdBeginRenderingKHR(cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{16,16}}, 1, 0, 1, &att, NULL, NULL});
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
        VkViewport vpp = {0,0,16,16,0,1}; VkRect2D scc = {{0,0},{16,16}};
        vkCmdSetViewportWithCountEXT(cb, 1, &vpp);
        vkCmdSetScissorWithCountEXT(cb, 1, &scc);
        vkCmdSetPrimitiveTopologyEXT(cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        vkCmdSetFrontFaceEXT(cb, VK_FRONT_FACE_CLOCKWISE);
        vkCmdSetCullModeEXT(cb, rd == 1 ? VK_CULL_MODE_FRONT_AND_BACK : VK_CULL_MODE_NONE);
        vkCmdSetRasterizerDiscardEnableEXT(cb, rd == 2 ? VK_TRUE : VK_FALSE);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderingKHR(cb);
        VkImageMemoryBarrier b2 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ~0u, ~0u, img, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b2);
        VkBufferImageCopy bic = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {16,16,1}};
        vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
        vkEndCommandBuffer(cb);
        vkQueueSubmit(q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL}, fn);
        vkWaitForFences(dev, 1, &fn, VK_TRUE, 3000000000ULL);
        uint8_t valR = px[(8*16 + 8)*4 + 0];
        if (rd == 0) r0 = valR; else if (rd == 1) r1 = valR; else r2 = valR;
    }
    printf("EDS1+2 pixel R: cullNONE=%u (>100) cullALL=%u (0) rastDiscard=%u (0)\n", r0, r1, r2);

    // 7b. Hardware L5 verification: VK_KHR_zero_initialize_workgroup_memory (poison -> OpConstantNull readback == 0)
    G(PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    G(PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    G(PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    G(PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    G(PFN_vkCmdDispatch, vkCmdDispatch);
    G(PFN_vkCreateSampler, vkCreateSampler);
    G(PFN_vkCmdClearColorImage, vkCmdClearColorImage);
    G(PFN_vkCreateRenderPass, vkCreateRenderPass);
    G(PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    G(PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    G(PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    {
        size_t pSz = 0, zSz = 0;
        uint32_t *pCode = read_spv("wg_poison.spv", &pSz);
        uint32_t *zCode = read_spv("wg_zero.spv", &zSz);
        VkShaderModule pSm = VK_NULL_HANDLE, zSm = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, pSz, pCode}, NULL, &pSm);
        vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, zSz, zCode}, NULL, &zSm);
        free(pCode); free(zCode);
        VkDescriptorSetLayoutBinding wb = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        VkDescriptorSetLayout wdsl = VK_NULL_HANDLE;
        vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &wb}, NULL, &wdsl);
        VkPipelineLayout wpl = VK_NULL_HANDLE;
        vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &wdsl, 0, NULL}, NULL, &wpl);
        VkComputePipelineCreateInfo wci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        wci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        wci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; wci.stage.pName = "main"; wci.layout = wpl;
        VkPipeline pPipe = VK_NULL_HANDLE, zPipe = VK_NULL_HANDLE;
        wci.stage.module = pSm;
        if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &wci, NULL, &pPipe) != VK_SUCCESS) { printf("VK13_EXT_WG_POISON_PIPE_FAILED\n"); return 15; }
        wci.stage.module = zSm;
        if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &wci, NULL, &zPipe) != VK_SUCCESS) { printf("VK13_EXT_WG_ZERO_PIPE_FAILED\n"); return 15; }

        VkBuffer wbuf = VK_NULL_HANDLE; VkDeviceMemory wmem = VK_NULL_HANDLE; uint32_t *wout = NULL;
        vkCreateBuffer(dev, &(VkBufferCreateInfo){VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 512, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}, NULL, &wbuf);
        vkGetBufferMemoryRequirements(dev, wbuf, &mr);
        vkAllocateMemory(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, pick_mem(mr.memoryTypeBits, 6)}, NULL, &wmem);
        vkBindBufferMemory(dev, wbuf, wmem, 0);
        vkMapMemory(dev, wmem, 0, 512, 0, (void**)&wout);
        memset(wout, 0x55, 512);

        VkDescriptorPoolSize wps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
        VkDescriptorPool wdp = VK_NULL_HANDLE;
        vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &wps}, NULL, &wdp);
        VkDescriptorSet wds = VK_NULL_HANDLE;
        vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, wdp, 1, &wdsl}, &wds);
        VkDescriptorBufferInfo wbi = { wbuf, 0, 512 };
        vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, wds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &wbi, NULL}, 0, NULL);

        vkResetFences(dev, 1, &fn); vkResetCommandBuffer(cb, 0);
        vkBeginCommandBuffer(cb, &(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, wpl, 0, 1, &wds, 0, NULL);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pPipe);
        vkCmdDispatch(cb, 16, 1, 1);
        VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT };
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, zPipe);
        vkCmdDispatch(cb, 1, 1, 1);
        vkEndCommandBuffer(cb);
        vkQueueSubmit(q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL}, fn);
        vkWaitForFences(dev, 1, &fn, VK_TRUE, 3000000000ULL);
        int nz = 0; for (int i = 0; i < 64; i++) if (wout[i] != 0) nz++;
        printf("zeroInitWorkgroupMemory: nonzero=%d/64 (expect 0)\n", nz);
        vkDestroyPipeline(dev, pPipe, NULL); vkDestroyPipeline(dev, zPipe, NULL);
        vkDestroyShaderModule(dev, pSm, NULL); vkDestroyShaderModule(dev, zSm, NULL);
        if (nz != 0) { printf("VK13_EXT_ZERO_INIT_WG_FAILED\n"); return 15; }
    }

    // 7c. Hardware L5 verification: VK_EXT_image_robustness (R8G8_UNORM OOB texelFetch == (0,0,0,1))
    {
        VkImage rgImg = VK_NULL_HANDLE; VkDeviceMemory rgMem = VK_NULL_HANDLE; VkImageView rgIv = VK_NULL_HANDLE;
        vkCreateImage(dev, &(VkImageCreateInfo){VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8_UNORM, {4,4,1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED}, NULL, &rgImg);
        vkGetImageMemoryRequirements(dev, rgImg, &mr);
        vkAllocateMemory(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, pick_mem(mr.memoryTypeBits, 1)}, NULL, &rgMem);
        vkBindImageMemory(dev, rgImg, rgMem, 0);
        vkCreateImageView(dev, &(VkImageViewCreateInfo){VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, rgImg, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8_UNORM, {0,0,0,0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}}, NULL, &rgIv);
        VkSampler rgSmp = VK_NULL_HANDLE;
        vkCreateSampler(dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &rgSmp);

        VkBuffer rgBuf = VK_NULL_HANDLE; VkDeviceMemory rgBMem = VK_NULL_HANDLE; float *rgOut = NULL;
        vkCreateBuffer(dev, &(VkBufferCreateInfo){VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}, NULL, &rgBuf);
        vkGetBufferMemoryRequirements(dev, rgBuf, &mr);
        vkAllocateMemory(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, pick_mem(mr.memoryTypeBits, 6)}, NULL, &rgBMem);
        vkBindBufferMemory(dev, rgBuf, rgBMem, 0);
        vkMapMemory(dev, rgBMem, 0, 64, 0, (void**)&rgOut);
        for (int i = 0; i < 8; i++) rgOut[i] = 9.0f;

        size_t oSz = 0; uint32_t *oCode = read_spv("oob_rg.spv", &oSz);
        VkShaderModule oSm = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, oSz, oCode}, NULL, &oSm);
        free(oCode);
        VkComputePipelineCreateInfo oci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        oci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        oci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; oci.stage.module = oSm; oci.stage.pName = "main"; oci.layout = cpl;
        VkPipeline oPipe = VK_NULL_HANDLE;
        if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &oci, NULL, &oPipe) != VK_SUCCESS) { printf("VK13_EXT_OOB_PIPE_FAILED\n"); return 16; }

        VkDescriptorPoolSize ops[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
        VkDescriptorPool odp = VK_NULL_HANDLE;
        vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, ops}, NULL, &odp);
        VkDescriptorSet ods = VK_NULL_HANDLE;
        vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, odp, 1, &cdsl}, &ods);
        VkDescriptorImageInfo odii = { rgSmp, rgIv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorBufferInfo odbi = { rgBuf, 0, 64 };
        VkWriteDescriptorSet ow[2] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ods, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &odii, NULL, NULL},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ods, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &odbi, NULL},
        };
        vkUpdateDescriptorSets(dev, 2, ow, 0, NULL);

        vkResetFences(dev, 1, &fn); vkResetCommandBuffer(cb, 0);
        vkBeginCommandBuffer(cb, &(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
        VkImageMemoryBarrier ob1 = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ~0u, ~0u, rgImg, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ob1);
        VkClearColorValue cc = {{0.25f, 0.75f, 0.0f, 1.0f}};
        vkCmdClearColorImage(cb, rgImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &ob1.subresourceRange);
        ob1.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ob1.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ob1.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ob1.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &ob1);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, oPipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cpl, 0, 1, &ods, 0, NULL);
        vkCmdDispatch(cb, 1, 1, 1);
        vkEndCommandBuffer(cb);
        vkQueueSubmit(q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL}, fn);
        vkWaitForFences(dev, 1, &fn, VK_TRUE, 3000000000ULL);
        printf("imageRobustness(R8G8): in=(%.2f,%.2f,%.2f,%.2f) oob=(%.2f,%.2f,%.2f,%.2f)\n",
               rgOut[0], rgOut[1], rgOut[2], rgOut[3], rgOut[4], rgOut[5], rgOut[6], rgOut[7]);
        vkDestroyPipeline(dev, oPipe, NULL); vkDestroyShaderModule(dev, oSm, NULL);
        if (!(rgOut[0] > 0.2f && rgOut[1] > 0.7f && rgOut[4] == 0.0f && rgOut[5] == 0.0f && rgOut[6] == 0.0f && rgOut[7] == 1.0f)) {
            printf("VK13_EXT_IMAGE_ROBUSTNESS_FAILED\n"); return 16;
        }
    }

    // 7d. Hardware L5 verification: variableMultisampleRate (1x + 4x pipelines in 0-attachment RenderPass)
    {
        VkSubpassDescription vsp = {0}; vsp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        VkRenderPass vrp = VK_NULL_HANDLE;
        vkCreateRenderPass(dev, &(VkRenderPassCreateInfo){VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 0, NULL, 1, &vsp, 0, NULL}, NULL, &vrp);
        VkFramebuffer vfb = VK_NULL_HANDLE;
        vkCreateFramebuffer(dev, &(VkFramebufferCreateInfo){VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, vrp, 0, NULL, 4, 4, 1}, NULL, &vfb);
        VkViewport vvp0 = {0,0,4,4,0,1}; VkRect2D vsc0 = {{0,0},{4,4}};
        VkPipelineViewportStateCreateInfo vvp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vvp0, 1, &vsc0};
        VkPipelineColorBlendStateCreateInfo vcbs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        VkPipelineMultisampleStateCreateInfo vms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT};
        VkGraphicsPipelineCreateInfo vgci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, stages, &vis, &ia, NULL, &vvp, &rs, &vms, NULL, &vcbs, NULL, gpl, vrp, 0, 0, -1};
        VkPipeline vp1 = VK_NULL_HANDLE, vp4 = VK_NULL_HANDLE;
        VkResult vr1 = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &vgci, NULL, &vp1);
        vms.rasterizationSamples = VK_SAMPLE_COUNT_4_BIT;
        VkResult vr4 = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &vgci, NULL, &vp4);
        if (vr1 != VK_SUCCESS || vr4 != VK_SUCCESS) { printf("VK13_EXT_VAR_MS_PIPE_FAILED\n"); return 17; }
        vkResetFences(dev, 1, &fn); vkResetCommandBuffer(cb, 0);
        vkBeginCommandBuffer(cb, &(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
        vkCmdBeginRenderPass(cb, &(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, vrp, vfb, {{0,0},{4,4}}, 0, NULL}, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vp1); vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vp4); vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(cb);
        vkEndCommandBuffer(cb);
        vkQueueSubmit(q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL}, fn);
        VkResult vwr = vkWaitForFences(dev, 1, &fn, VK_TRUE, 3000000000ULL);
        printf("variableMultisampleRate(1x+4x 0-att RP): wait=%d\n", vwr);
        vkDestroyPipeline(dev, vp1, NULL); vkDestroyPipeline(dev, vp4, NULL);
        if (vwr != VK_SUCCESS) { printf("VK13_EXT_VAR_MS_WAIT_FAILED\n"); return 17; }
    }
    vkDestroyPipeline(dev, gp, NULL);
    vkDestroyPipeline(dev, cp2, NULL);
    vkDestroyPipeline(dev, cp3, NULL);
    vkDestroyPipelineCache(dev, pc, NULL);
    vkDestroyShaderModule(dev, csm, NULL);
    vkDestroyShaderModule(dev, vsm, NULL);
    vkDestroyShaderModule(dev, fsm, NULL);
    vkDestroyDevice(dev, NULL);

    if (!(r0 > 100 && r1 == 0 && r2 == 0)) {
        printf("VK13_EXT_EDS_PIXEL_FAILED\n");
        return 11;
    }

    // 8. Verify HUAWEI super_cache automatic disk pipeline caching across two separate VkDevices
    char cacheRoot[256];
    snprintf(cacheRoot, sizeof(cacheRoot), "./m13_test_cache_%d", (int)getpid());
    setenv("M13_SHADER_CACHE_DIR", cacheRoot, 1);
    double tCold = 0.0, tWarm = 0.0;
    for (int run = 0; run < 2; run++) {
        VkDevice d2 = NULL;
        if (vkCD(pd, &(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 0, NULL, NULL}, NULL, &d2) != VK_SUCCESS || !d2) {
            printf("VK13_EXT_CACHE_DEV_FAILED\n"); return 12;
        }
        PFN_vkCreateShaderModule csm2 = (PFN_vkCreateShaderModule)gdpa(d2, "vkCreateShaderModule");
        PFN_vkDestroyShaderModule dsm2 = (PFN_vkDestroyShaderModule)gdpa(d2, "vkDestroyShaderModule");
        PFN_vkCreateDescriptorSetLayout cdsl2 = (PFN_vkCreateDescriptorSetLayout)gdpa(d2, "vkCreateDescriptorSetLayout");
        PFN_vkCreatePipelineLayout cpl2 = (PFN_vkCreatePipelineLayout)gdpa(d2, "vkCreatePipelineLayout");
        PFN_vkCreateComputePipelines ccp2 = (PFN_vkCreateComputePipelines)gdpa(d2, "vkCreateComputePipelines");
        PFN_vkDestroyPipeline dp2 = (PFN_vkDestroyPipeline)gdpa(d2, "vkDestroyPipeline");
        PFN_vkDestroyDevice dd2 = (PFN_vkDestroyDevice)gdpa(d2, "vkDestroyDevice");

        VkDescriptorSetLayout dl2 = VK_NULL_HANDLE;
        cdsl2(d2, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, cb0}, NULL, &dl2);
        VkPipelineLayout pl2 = VK_NULL_HANDLE;
        cpl2(d2, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dl2, 0, NULL}, NULL, &pl2);
        size_t sz2 = 0; uint32_t *c2 = read_spv("read_img.spv", &sz2);
        VkShaderModule sm2 = VK_NULL_HANDLE;
        csm2(d2, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sz2, c2}, NULL, &sm2);
        free(c2);
        VkComputePipelineCreateInfo ci2 = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        ci2.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci2.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci2.stage.module = sm2; ci2.stage.pName = "main"; ci2.layout = pl2;
        VkPipeline p2h = VK_NULL_HANDLE;
        double t0 = now_ms();
        VkResult rc2 = ccp2(d2, VK_NULL_HANDLE, 1, &ci2, NULL, &p2h);
        double t1 = now_ms();
        if (run == 0) tCold = t1 - t0; else tWarm = t1 - t0;
        if (rc2 != VK_SUCCESS || !p2h) { printf("VK13_EXT_CACHE_PIPE_FAILED\n"); return 13; }
        dp2(d2, p2h, NULL); dsm2(d2, sm2, NULL); dd2(d2, NULL);
    }
    char superDir[300];
    snprintf(superDir, sizeof(superDir), "%s/super_cache", cacheRoot);
    struct stat st;
    int hasSuperCache = (stat(superDir, &st) == 0 && S_ISDIR(st.st_mode));
    printf("HUAWEI super_cache: dirExists=%d cold=%.2fms warm=%.2fms\n", hasSuperCache, tCold, tWarm);
    if (!hasSuperCache) { printf("VK13_EXT_SUPERCACHE_DIR_FAILED\n"); return 14; }

    printf("VK13_EXT_GPU_TEST_PASSED\n");
    return 0;
}
