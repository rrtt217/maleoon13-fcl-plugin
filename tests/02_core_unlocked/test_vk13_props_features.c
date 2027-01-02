#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "props_features", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    uint32_t instVer = 0;
    ctx.vkEnumerateInstanceVersion(&instVer);
    VkPhysicalDeviceMaintenance4Properties pm4 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES };
    VkPhysicalDeviceSubgroupSizeControlProperties pssc = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES, &pm4 };
    VkPhysicalDeviceVulkan13Properties p13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES, &pssc };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &p13 };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &p2);

    printf("[props] inst=%u.%u.%u dev=%s api=%u.%u.%u maxBuf=%llu(m4=%llu) sg=[%u,%u] maxCW=%u sgStages=0x%x\n",
           VK_API_VERSION_MAJOR(instVer), VK_API_VERSION_MINOR(instVer), VK_API_VERSION_PATCH(instVer),
           p2.properties.deviceName,
           VK_API_VERSION_MAJOR(p2.properties.apiVersion), VK_API_VERSION_MINOR(p2.properties.apiVersion), VK_API_VERSION_PATCH(p2.properties.apiVersion),
           (unsigned long long)p13.maxBufferSize, (unsigned long long)pm4.maxBufferSize,
           p13.minSubgroupSize, p13.maxSubgroupSize, p13.maxComputeWorkgroupSubgroups, p13.requiredSubgroupSizeStages);
    if (p2.properties.apiVersion < VK_MAKE_API_VERSION(0, 1, 3, 0) ||
        p13.maxBufferSize < (1ULL << 30) ||
        (pm4.maxBufferSize != 0 && p13.maxBufferSize != pm4.maxBufferSize) ||
        p13.minSubgroupSize != 32 || p13.maxSubgroupSize != 64 ||
        p13.minSubgroupSize != pssc.minSubgroupSize || p13.maxSubgroupSize != pssc.maxSubgroupSize ||
        p13.requiredSubgroupSizeStages == 0 || p13.maxComputeWorkgroupSubgroups == 0) {
        m13_fail(&ctx, "Vulkan13Properties mismatch");
    }

    /* CTS pre-fills VkPhysicalDeviceVulkan13Properties with 0xFF and compares against 0x00 fill */
    VkPhysicalDeviceVulkan13Properties p13FF;
    memset(&p13FF, 0xFF, sizeof(p13FF));
    p13FF.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES;
    p13FF.pNext = NULL;
    VkPhysicalDeviceProperties2 p2FF = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &p13FF };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &p2FF);
    if (p13FF.maxBufferSize != p13.maxBufferSize ||
        p13FF.minSubgroupSize != p13.minSubgroupSize ||
        p13FF.maxSubgroupSize != p13.maxSubgroupSize ||
        p13FF.requiredSubgroupSizeStages != p13.requiredSubgroupSizeStages) {
        m13_fail(&ctx, "Vulkan13Properties 0xFF pre-fill mismatch");
    }

    /* Query Vulkan11/13 + ProtectedMemory + all standalone unlocked/disabled feature structs */
    VkPhysicalDeviceProtectedMemoryFeatures fpm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES };
    VkPhysicalDeviceVulkan11Features f11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &fpm };
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &f11 };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &f13 };
    VkPhysicalDeviceMaintenance4FeaturesKHR fM4 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR, &fDyn };
    VkPhysicalDeviceSynchronization2FeaturesKHR fSync2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, &fM4 };
    VkPhysicalDevicePrivateDataFeatures fPD = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES, &fSync2 };
    VkPhysicalDevicePipelineCreationCacheControlFeatures fCC = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES, &fPD };
    VkPhysicalDeviceSubgroupSizeControlFeatures fSG = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES, &fCC };
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures fDem = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES, &fSG };
    VkPhysicalDeviceShaderTerminateInvocationFeatures fTerm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES, &fDem };
    VkPhysicalDeviceShaderIntegerDotProductFeatures fDot = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES, &fTerm };
    VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures fZW = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES, &fDot };
    VkPhysicalDeviceImageRobustnessFeatures fIR = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES, &fZW };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT fEds1 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT, &fIR };
    VkPhysicalDeviceExtendedDynamicState2FeaturesEXT fEds2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT, &fEds1 };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fEds2 };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);

    if (f11.protectedMemory != VK_FALSE || fpm.protectedMemory != VK_FALSE) m13_fail(&ctx, "protectedMemory must be VK_FALSE");
    if (f2.features.variableMultisampleRate != VK_FALSE || !f2.features.vertexPipelineStoresAndAtomics) m13_fail(&ctx, "core unlocked features");
    if (!f13.robustImageAccess || !f13.inlineUniformBlock ||
        !f13.descriptorBindingInlineUniformBlockUpdateAfterBind ||
        !f13.pipelineCreationCacheControl || !f13.privateData ||
        f13.shaderDemoteToHelperInvocation || f13.shaderTerminateInvocation ||
        !f13.subgroupSizeControl || !f13.computeFullSubgroups ||
        !f13.synchronization2 || !f13.textureCompressionASTC_HDR ||
        !f13.shaderZeroInitializeWorkgroupMemory || !f13.dynamicRendering ||
        !f13.shaderIntegerDotProduct || !f13.maintenance4) {
        m13_fail(&ctx, "Vulkan13Features (expect 13/15, demote=0, terminate=0)");
    }
    if (!fDyn.dynamicRendering || !fM4.maintenance4 || !fSync2.synchronization2 ||
        !fPD.privateData || !fCC.pipelineCreationCacheControl ||
        !fSG.subgroupSizeControl || !fSG.computeFullSubgroups ||
        fDem.shaderDemoteToHelperInvocation || fTerm.shaderTerminateInvocation ||
        !fDot.shaderIntegerDotProduct || !fZW.shaderZeroInitializeWorkgroupMemory ||
        !fIR.robustImageAccess || !fEds1.extendedDynamicState ||
        !fEds2.extendedDynamicState2 ||
        fEds2.extendedDynamicState2LogicOp || fEds2.extendedDynamicState2PatchControlPoints) {
        m13_fail(&ctx, "standalone Features2 structs");
    }

    if (m13_has_ext(&ctx, "VK_EXT_shader_demote_to_helper_invocation") ||
        m13_has_ext(&ctx, "VK_KHR_shader_terminate_invocation")) {
        m13_fail(&ctx, "demote/terminate must not be enumerated");
    }

    /* Verify vkCreateDevice returns VK_ERROR_FEATURE_NOT_PRESENT for unsupported features */
    {
        float prio0 = 1.0f;
        VkDeviceQueueCreateInfo qci0 = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio0 };
        VkDevice badDev = VK_NULL_HANDLE;

        VkPhysicalDeviceFeatures badCore = { 0 };
        badCore.dualSrcBlend = VK_TRUE;
        if (ctx.vkCreateDevice(ctx.pd, &(VkDeviceCreateInfo){
                VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci0, 0, NULL, 0, NULL, &badCore
            }, NULL, &badDev) != VK_ERROR_FEATURE_NOT_PRESENT) {
            m13_fail(&ctx, "core dualSrcBlend=TRUE must return VK_ERROR_FEATURE_NOT_PRESENT");
            if (badDev) { ((PFN_vkDestroyDevice)ctx.gdpa(badDev, "vkDestroyDevice"))(badDev, NULL); badDev = VK_NULL_HANDLE; }
        }

        VkPhysicalDeviceVulkan11Features bad11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
        bad11.protectedMemory = VK_TRUE;
        if (ctx.vkCreateDevice(ctx.pd, &(VkDeviceCreateInfo){
                VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &bad11, 0, 1, &qci0, 0, NULL, 0, NULL, NULL
            }, NULL, &badDev) != VK_ERROR_FEATURE_NOT_PRESENT) {
            m13_fail(&ctx, "Vulkan11 protectedMemory=TRUE must return VK_ERROR_FEATURE_NOT_PRESENT");
            if (badDev) { ((PFN_vkDestroyDevice)ctx.gdpa(badDev, "vkDestroyDevice"))(badDev, NULL); badDev = VK_NULL_HANDLE; }
        }

        VkPhysicalDeviceVulkan13Features bad13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
        bad13.shaderDemoteToHelperInvocation = VK_TRUE;
        if (ctx.vkCreateDevice(ctx.pd, &(VkDeviceCreateInfo){
                VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &bad13, 0, 1, &qci0, 0, NULL, 0, NULL, NULL
            }, NULL, &badDev) != VK_ERROR_FEATURE_NOT_PRESENT) {
            m13_fail(&ctx, "Vulkan13 demote=TRUE must return VK_ERROR_FEATURE_NOT_PRESENT");
            if (badDev) { ((PFN_vkDestroyDevice)ctx.gdpa(badDev, "vkDestroyDevice"))(badDev, NULL); badDev = VK_NULL_HANDLE; }
        }
    }

    /* Supported Vulkan11Features (protectedMemory=VK_FALSE) creates cleanly */
    f11.pNext = NULL;
    if (m13_init_dev(&ctx, &f11, 0, NULL, NULL) != 0) return 2;

    /* Per-device vkGetDeviceProcAddr extension gating: non-enabled KHR/EXT commands must return NULL,
     * while unsuffixed core 1.3 commands remain available. */
    if (ctx.gdpa(ctx.dev, "vkCmdPushDescriptorSetKHR") != NULL ||
        ctx.gdpa(ctx.dev, "vkBindBufferMemory2KHR") != NULL ||
        ctx.gdpa(ctx.dev, "vkCmdBeginRenderingKHR") != NULL ||
        ctx.gdpa(ctx.dev, "vkCmdSetLogicOpEXT") != NULL ||
        ctx.gdpa(ctx.dev, "vkCmdSetPatchControlPointsEXT") != NULL) {
        m13_fail(&ctx, "GDPA returned non-NULL for disabled extension command");
    }
    if (ctx.gdpa(ctx.dev, "vkCmdBeginRendering") == NULL ||
        ctx.gdpa(ctx.dev, "vkBindBufferMemory2") == NULL) {
        m13_fail(&ctx, "GDPA missing core 1.3 command");
    }

    /* Verify EDS2 entry points return valid pointers when VK_EXT_extended_dynamic_state2 is enabled */
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    const char *eds2Exts[] = { "VK_EXT_extended_dynamic_state2" };
    VkDevice devEds2 = VK_NULL_HANDLE;
    if (ctx.vkCreateDevice(ctx.pd, &(VkDeviceCreateInfo){
            VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 1, eds2Exts, NULL
        }, NULL, &devEds2) != VK_SUCCESS || !devEds2) {
        m13_fail(&ctx, "create EDS2 device");
    } else {
        if (ctx.gdpa(devEds2, "vkCmdSetLogicOpEXT") == NULL ||
            ctx.gdpa(devEds2, "vkCmdSetPatchControlPointsEXT") == NULL) {
            m13_fail(&ctx, "GDPA missing EDS2 commands when enabled");
        }
        if (ctx.gdpa(devEds2, "vkCmdPushDescriptorSetKHR") != NULL) {
            m13_fail(&ctx, "GDPA leaked push_descriptor on EDS2-only device");
        }
        ((PFN_vkDestroyDevice)ctx.gdpa(devEds2, "vkDestroyDevice"))(devEds2, NULL);
    }

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] vk13_props_features (13/15 VK1.3, prot=0, demote/term disabled)\n");
    return 0;
}
