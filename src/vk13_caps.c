#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <vulkan/vulkan.h>

#include "m13_common.h"
#include "vk13_caps.h"
#include "wa/wa_bda_table.h"

/* =========================================================================
 * Vulkan 1.3 capability unlocking, extension gating, feature validation,
 * device creation, and HUAWEI super_cache enablement.
 * ========================================================================= */

enum {
    M13_EXT_PUSH_DESCRIPTOR          = (1ULL << 0),
    M13_EXT_DESC_UPDATE_TEMPLATE     = (1ULL << 1),
    M13_EXT_DYNAMIC_RENDERING        = (1ULL << 2),
    M13_EXT_COPY_COMMANDS2           = (1ULL << 3),
    M13_EXT_MAINTENANCE4             = (1ULL << 4),
    M13_EXT_SYNCHRONIZATION2         = (1ULL << 5),
    M13_EXT_EXTENDED_DYNAMIC_STATE   = (1ULL << 6),
    M13_EXT_EXTENDED_DYNAMIC_STATE2  = (1ULL << 7),
    M13_EXT_PRIVATE_DATA             = (1ULL << 8),
    M13_EXT_BIND_MEMORY2             = (1ULL << 9),
    M13_EXT_CREATE_RENDERPASS2       = (1ULL << 10),
    M13_EXT_MAINTENANCE3             = (1ULL << 11),
    M13_EXT_DRAW_INDIRECT_COUNT      = (1ULL << 12),
    M13_EXT_BUFFER_DEVICE_ADDR_KHR   = (1ULL << 13),
    M13_EXT_BUFFER_DEVICE_ADDR_EXT   = (1ULL << 14),
};

typedef struct DevExtNode {
    VkDevice dev;
    uint64_t enabledExtMask;
    struct DevExtNode *next;
} DevExtNode;

static pthread_mutex_t g_capsLock = PTHREAD_MUTEX_INITIALIZER;
static DevExtNode *g_devExts = NULL;

static uint64_t m13_ext_name_bit(const char *n) {
    if (!n) return 0;
    if (!strcmp(n, "VK_KHR_push_descriptor")) return M13_EXT_PUSH_DESCRIPTOR;
    if (!strcmp(n, "VK_KHR_descriptor_update_template")) return M13_EXT_DESC_UPDATE_TEMPLATE;
    if (!strcmp(n, "VK_KHR_dynamic_rendering")) return M13_EXT_DYNAMIC_RENDERING;
    if (!strcmp(n, "VK_KHR_copy_commands2")) return M13_EXT_COPY_COMMANDS2;
    if (!strcmp(n, "VK_KHR_maintenance4")) return M13_EXT_MAINTENANCE4;
    if (!strcmp(n, "VK_KHR_synchronization2")) return M13_EXT_SYNCHRONIZATION2;
    if (!strcmp(n, "VK_EXT_extended_dynamic_state")) return M13_EXT_EXTENDED_DYNAMIC_STATE;
    if (!strcmp(n, "VK_EXT_extended_dynamic_state2")) return M13_EXT_EXTENDED_DYNAMIC_STATE2;
    if (!strcmp(n, "VK_EXT_private_data")) return M13_EXT_PRIVATE_DATA;
    if (!strcmp(n, "VK_KHR_bind_memory2")) return M13_EXT_BIND_MEMORY2;
    if (!strcmp(n, "VK_KHR_create_renderpass2")) return M13_EXT_CREATE_RENDERPASS2;
    if (!strcmp(n, "VK_KHR_maintenance3")) return M13_EXT_MAINTENANCE3;
    if (!strcmp(n, "VK_KHR_draw_indirect_count")) return M13_EXT_DRAW_INDIRECT_COUNT;
    if (!strcmp(n, "VK_KHR_buffer_device_address")) return M13_EXT_BUFFER_DEVICE_ADDR_KHR;
    if (!strcmp(n, "VK_EXT_buffer_device_address")) return M13_EXT_BUFFER_DEVICE_ADDR_EXT;
    return 0;
}

uint64_t m13_cmd_required_ext_bit(const char *name) {
    if (!name) return 0;
    if (!strcmp(name, "vkCmdPushDescriptorSetKHR") ||
        !strcmp(name, "vkCmdPushDescriptorSetWithTemplateKHR") ||
        !strcmp(name, "vkCmdPushDescriptorSetWithTemplate"))
        return M13_EXT_PUSH_DESCRIPTOR;
    if (!strcmp(name, "vkCreateDescriptorUpdateTemplateKHR") ||
        !strcmp(name, "vkDestroyDescriptorUpdateTemplateKHR") ||
        !strcmp(name, "vkUpdateDescriptorSetWithTemplateKHR"))
        return M13_EXT_DESC_UPDATE_TEMPLATE;
    if (!strcmp(name, "vkCmdBeginRenderingKHR") || !strcmp(name, "vkCmdEndRenderingKHR"))
        return M13_EXT_DYNAMIC_RENDERING;
    if (!strcmp(name, "vkCmdCopyBuffer2KHR") || !strcmp(name, "vkCmdCopyImage2KHR") ||
        !strcmp(name, "vkCmdCopyBufferToImage2KHR") || !strcmp(name, "vkCmdCopyImageToBuffer2KHR") ||
        !strcmp(name, "vkCmdBlitImage2KHR") || !strcmp(name, "vkCmdResolveImage2KHR"))
        return M13_EXT_COPY_COMMANDS2;
    if (!strcmp(name, "vkGetDeviceBufferMemoryRequirementsKHR") ||
        !strcmp(name, "vkGetDeviceImageMemoryRequirementsKHR") ||
        !strcmp(name, "vkGetDeviceImageSparseMemoryRequirementsKHR"))
        return M13_EXT_MAINTENANCE4;
    if (!strcmp(name, "vkCmdPipelineBarrier2KHR") || !strcmp(name, "vkCmdSetEvent2KHR") ||
        !strcmp(name, "vkCmdResetEvent2KHR") || !strcmp(name, "vkCmdWaitEvents2KHR") ||
        !strcmp(name, "vkCmdWriteTimestamp2KHR") || !strcmp(name, "vkQueueSubmit2KHR"))
        return M13_EXT_SYNCHRONIZATION2;
    if (!strcmp(name, "vkCmdSetCullModeEXT") || !strcmp(name, "vkCmdSetFrontFaceEXT") ||
        !strcmp(name, "vkCmdSetPrimitiveTopologyEXT") || !strcmp(name, "vkCmdSetViewportWithCountEXT") ||
        !strcmp(name, "vkCmdSetScissorWithCountEXT") || !strcmp(name, "vkCmdBindVertexBuffers2EXT") ||
        !strcmp(name, "vkCmdSetDepthTestEnableEXT") || !strcmp(name, "vkCmdSetDepthWriteEnableEXT") ||
        !strcmp(name, "vkCmdSetDepthCompareOpEXT") || !strcmp(name, "vkCmdSetDepthBoundsTestEnableEXT") ||
        !strcmp(name, "vkCmdSetStencilTestEnableEXT") || !strcmp(name, "vkCmdSetStencilOpEXT"))
        return M13_EXT_EXTENDED_DYNAMIC_STATE;
    if (!strcmp(name, "vkCmdSetRasterizerDiscardEnableEXT") ||
        !strcmp(name, "vkCmdSetDepthBiasEnableEXT") ||
        !strcmp(name, "vkCmdSetPrimitiveRestartEnableEXT") ||
        !strcmp(name, "vkCmdSetLogicOpEXT") ||
        !strcmp(name, "vkCmdSetPatchControlPointsEXT"))
        return M13_EXT_EXTENDED_DYNAMIC_STATE2;
    if (!strcmp(name, "vkCreatePrivateDataSlotEXT") || !strcmp(name, "vkDestroyPrivateDataSlotEXT") ||
        !strcmp(name, "vkSetPrivateDataEXT") || !strcmp(name, "vkGetPrivateDataEXT"))
        return M13_EXT_PRIVATE_DATA;
    if (!strcmp(name, "vkBindBufferMemory2KHR") || !strcmp(name, "vkBindImageMemory2KHR"))
        return M13_EXT_BIND_MEMORY2;
    if (!strcmp(name, "vkCreateRenderPass2KHR") || !strcmp(name, "vkCmdBeginRenderPass2KHR") ||
        !strcmp(name, "vkCmdNextSubpass2KHR") || !strcmp(name, "vkCmdEndRenderPass2KHR"))
        return M13_EXT_CREATE_RENDERPASS2;
    if (!strcmp(name, "vkGetDescriptorSetLayoutSupportKHR"))
        return M13_EXT_MAINTENANCE3;
    if (!strcmp(name, "vkCmdDrawIndirectCountKHR") || !strcmp(name, "vkCmdDrawIndexedIndirectCountKHR"))
        return M13_EXT_DRAW_INDIRECT_COUNT;
    if (!strcmp(name, "vkGetBufferDeviceAddressKHR") ||
        !strcmp(name, "vkGetBufferOpaqueCaptureAddressKHR") ||
        !strcmp(name, "vkGetDeviceMemoryOpaqueCaptureAddressKHR"))
        return M13_EXT_BUFFER_DEVICE_ADDR_KHR;
    if (!strcmp(name, "vkGetBufferDeviceAddressEXT"))
        return M13_EXT_BUFFER_DEVICE_ADDR_EXT;
    return 0;
}

static void caps_register_dev(VkDevice dev, uint64_t mask) {
    if (!dev) return;
    pthread_mutex_lock(&g_capsLock);
    for (DevExtNode *d = g_devExts; d; d = d->next) {
        if (d->dev == dev) {
            d->enabledExtMask = mask;
            pthread_mutex_unlock(&g_capsLock);
            return;
        }
    }
    DevExtNode *n = (DevExtNode *)calloc(1, sizeof(DevExtNode));
    if (n) {
        n->dev = dev;
        n->enabledExtMask = mask;
        n->next = g_devExts;
        g_devExts = n;
    }
    pthread_mutex_unlock(&g_capsLock);
}

VkDevice caps_unregister_dev(VkDevice dev, bool *outNoDevsLeft) {
    pthread_mutex_lock(&g_capsLock);
    DevExtNode **pp = &g_devExts;
    while (*pp) {
        if ((*pp)->dev == dev) {
            DevExtNode *t = *pp; *pp = t->next; free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    VkDevice rem = g_devExts ? g_devExts->dev : VK_NULL_HANDLE;
    if (outNoDevsLeft) *outNoDevsLeft = (g_devExts == NULL);
    pthread_mutex_unlock(&g_capsLock);
    return rem;
}

bool caps_dev_has_ext(VkDevice dev, uint64_t bit) {
    if (!dev || !bit) return false;
    pthread_mutex_lock(&g_capsLock);
    bool ok = false;
    for (DevExtNode *d = g_devExts; d; d = d->next) {
        if (d->dev == dev) { ok = ((d->enabledExtMask & bit) != 0); break; }
    }
    pthread_mutex_unlock(&g_capsLock);
    return ok;
}

VKAPI_ATTR void VKAPI_CALL m13_CmdSetLogicOpEXT(VkCommandBuffer cb, VkLogicOp logicOp) {
    (void)cb; (void)logicOp;
}

VKAPI_ATTR void VKAPI_CALL m13_CmdSetPatchControlPointsEXT(VkCommandBuffer cb, uint32_t patchControlPoints) {
    (void)cb; (void)patchControlPoints;
}

/* =========================================================================
 * Extension enumeration, properties, and features
 * ========================================================================= */

typedef struct UnlockedExt { const char *name; uint32_t specVersion; } UnlockedExt;
static const UnlockedExt kUnlockedExts[] = {
    { "VK_KHR_dynamic_rendering", 1 },
    { "VK_KHR_copy_commands2", 1 },
    { "VK_KHR_maintenance4", 2 },
    { "VK_KHR_push_descriptor", 2 },
    { "VK_EXT_vertex_attribute_divisor", 3 },
    { "VK_KHR_vertex_attribute_divisor", 1 },
    { "VK_EXT_extended_dynamic_state", 1 },
    { "VK_EXT_extended_dynamic_state2", 1 },
    { "VK_EXT_private_data", 1 },
    { "VK_EXT_pipeline_creation_cache_control", 3 },
    { "VK_EXT_subgroup_size_control", 2 },
    { "VK_KHR_shader_integer_dot_product", 1 },
    { "VK_KHR_zero_initialize_workgroup_memory", 1 },
    { "VK_EXT_image_robustness", 1 },
    { "VK_EXT_tooling_info", 1 },
    { "VK_KHR_format_feature_flags2", 2 },
    { "VK_EXT_pipeline_creation_feedback", 1 },
    { "VK_EXT_texel_buffer_alignment", 1 },
};

static bool is_unlocked_ext(const char *n) {
    for (size_t i = 0; i < sizeof(kUnlockedExts) / sizeof(kUnlockedExts[0]); i++) {
        if (strcmp(n, kUnlockedExts[i].name) == 0) return true;
    }
    return false;
}

VKAPI_ATTR VkResult VKAPI_CALL m13_EnumerateDeviceExtensionProperties(
    VkPhysicalDevice pd, const char *layer, uint32_t *pCount, VkExtensionProperties *pProps) {
    PFN_vkEnumerateDeviceExtensionProperties fn =
        (PFN_vkEnumerateDeviceExtensionProperties)m13_real_inst_proc("vkEnumerateDeviceExtensionProperties");
    if (layer) return fn(pd, layer, pCount, pProps);
    uint32_t realCount = 0;
    fn(pd, NULL, &realCount, NULL);
    const size_t extraCap = sizeof(kUnlockedExts) / sizeof(kUnlockedExts[0]);
    VkExtensionProperties *buf = (VkExtensionProperties *)calloc(realCount + extraCap + 4, sizeof(VkExtensionProperties));
    fn(pd, NULL, &realCount, buf);
    uint32_t total = realCount;
    for (size_t e = 0; e < extraCap; e++) {
        bool found = false;
        for (uint32_t i = 0; i < realCount; i++) {
            if (!strcmp(buf[i].extensionName, kUnlockedExts[e].name)) { found = true; break; }
        }
        if (!found) {
            strncpy(buf[total].extensionName, kUnlockedExts[e].name, VK_MAX_EXTENSION_NAME_SIZE - 1);
            buf[total].specVersion = kUnlockedExts[e].specVersion;
            total++;
        }
    }
    VkResult r = VK_SUCCESS;
    if (!pProps) {
        *pCount = total;
    } else {
        uint32_t n = *pCount < total ? *pCount : total;
        memcpy(pProps, buf, n * sizeof(VkExtensionProperties));
        *pCount = n;
        if (n < total) r = VK_INCOMPLETE;
    }
    free(buf);
    return r;
}

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceProperties(
    VkPhysicalDevice pd, VkPhysicalDeviceProperties *p) {
    PFN_vkGetPhysicalDeviceProperties fn =
        (PFN_vkGetPhysicalDeviceProperties)m13_real_inst_proc("vkGetPhysicalDeviceProperties");
    fn(pd, p);
    p->apiVersion = VK_MAKE_API_VERSION(0, 1, 3, 0);
}

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceProperties2(
    VkPhysicalDevice pd, VkPhysicalDeviceProperties2 *p) {
    PFN_vkGetPhysicalDeviceProperties2 fn =
        (PFN_vkGetPhysicalDeviceProperties2)m13_real_inst_proc("vkGetPhysicalDeviceProperties2");
    if (fn) fn(pd, p);
    else m13_GetPhysicalDeviceProperties(pd, &p->properties);
    if (p->properties.apiVersion < VK_MAKE_API_VERSION(0, 1, 3, 0)) {
        p->properties.apiVersion = VK_MAKE_API_VERSION(0, 1, 3, 0);
    }
    for (VkBaseOutStructure *b = (VkBaseOutStructure *)p->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR) {
            ((VkPhysicalDevicePushDescriptorPropertiesKHR *)b)->maxPushDescriptors = 64;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_PROPERTIES_EXT) {
            ((VkPhysicalDeviceVertexAttributeDivisorPropertiesEXT *)b)->maxVertexAttribDivisor = 128;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_PROPERTIES_KHR) {
            VkPhysicalDeviceVertexAttributeDivisorPropertiesKHR *dpk =
                (VkPhysicalDeviceVertexAttributeDivisorPropertiesKHR *)b;
            dpk->maxVertexAttribDivisor = 128;
            dpk->supportsNonZeroFirstInstance = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES) {
            VkPhysicalDeviceVulkan13Properties *p13 = (VkPhysicalDeviceVulkan13Properties *)b;
            /* Vendor leaves Vulkan13Properties::maxBufferSize untouched (fails when caller pre-fills with 0xFF) */
            if (fn) {
                VkPhysicalDeviceMaintenance4Properties pm4 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES };
                VkPhysicalDeviceProperties2 tmp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &pm4 };
                fn(pd, &tmp);
                p13->maxBufferSize = pm4.maxBufferSize ? pm4.maxBufferSize : 4294901760ULL;

                VkPhysicalDeviceSubgroupSizeControlProperties pssc = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES };
                VkPhysicalDeviceProperties2 tmp2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &pssc };
                fn(pd, &tmp2);
                if (pssc.minSubgroupSize) p13->minSubgroupSize = pssc.minSubgroupSize;
                if (pssc.maxSubgroupSize) p13->maxSubgroupSize = pssc.maxSubgroupSize;
                if (pssc.maxComputeWorkgroupSubgroups) p13->maxComputeWorkgroupSubgroups = pssc.maxComputeWorkgroupSubgroups;
                if (pssc.requiredSubgroupSizeStages) p13->requiredSubgroupSizeStages = pssc.requiredSubgroupSizeStages;
            }
        }
    }
}

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFeatures(
    VkPhysicalDevice pd, VkPhysicalDeviceFeatures *pF) {
    PFN_vkGetPhysicalDeviceFeatures fn =
        (PFN_vkGetPhysicalDeviceFeatures)m13_real_inst_proc("vkGetPhysicalDeviceFeatures");
    fn(pd, pF);
    pF->vertexPipelineStoresAndAtomics = VK_TRUE;
    /* Do NOT forge variableMultisampleRate: Maleoon TBDR hangs (RecoverCqError / DeviceLost)
     * when mixing sample counts within a 0-attachment subpass (both decreasing 4x->1x and
     * multi-tile increasing 2x->4x). Leave vendor's honest VK_FALSE intact. */
}

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFeatures2(
    VkPhysicalDevice pd, VkPhysicalDeviceFeatures2 *pF) {
    PFN_vkGetPhysicalDeviceFeatures2 fn =
        (PFN_vkGetPhysicalDeviceFeatures2)m13_real_inst_proc("vkGetPhysicalDeviceFeatures2");
    fn(pd, pF);
    pF->features.vertexPipelineStoresAndAtomics = VK_TRUE;
    for (VkBaseOutStructure *b = (VkBaseOutStructure *)pF->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
            VkPhysicalDeviceVulkan13Features *f = (VkPhysicalDeviceVulkan13Features *)b;
            f->robustImageAccess = VK_TRUE;
            f->dynamicRendering = VK_TRUE;
            f->maintenance4 = VK_TRUE;
            f->privateData = VK_TRUE;
            f->pipelineCreationCacheControl = VK_TRUE;
            f->subgroupSizeControl = VK_TRUE;
            f->computeFullSubgroups = VK_TRUE;
            f->shaderDemoteToHelperInvocation = VK_FALSE; /* BiSheng crashes: llvm.hivoyager.helper.mask */
            f->shaderTerminateInvocation = VK_FALSE;      /* BiSheng crashes: llvm.hivoyager.terminate */
            f->shaderIntegerDotProduct = VK_TRUE;
            f->shaderZeroInitializeWorkgroupMemory = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES) {
            ((VkPhysicalDeviceImageRobustnessFeatures *)b)->robustImageAccess = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES) {
            ((VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures *)b)->shaderZeroInitializeWorkgroupMemory = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR) {
            ((VkPhysicalDeviceDynamicRenderingFeaturesKHR *)b)->dynamicRendering = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR) {
            ((VkPhysicalDeviceMaintenance4FeaturesKHR *)b)->maintenance4 = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES) {
            ((VkPhysicalDevicePrivateDataFeatures *)b)->privateData = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES) {
            ((VkPhysicalDevicePipelineCreationCacheControlFeatures *)b)->pipelineCreationCacheControl = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES) {
            VkPhysicalDeviceSubgroupSizeControlFeatures *sf = (VkPhysicalDeviceSubgroupSizeControlFeatures *)b;
            sf->subgroupSizeControl = VK_TRUE;
            sf->computeFullSubgroups = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES) {
            ((VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures *)b)->shaderDemoteToHelperInvocation = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES) {
            ((VkPhysicalDeviceShaderTerminateInvocationFeatures *)b)->shaderTerminateInvocation = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES) {
            ((VkPhysicalDeviceShaderIntegerDotProductFeatures *)b)->shaderIntegerDotProduct = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT) {
            ((VkPhysicalDeviceExtendedDynamicStateFeaturesEXT *)b)->extendedDynamicState = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT) {
            VkPhysicalDeviceExtendedDynamicState2FeaturesEXT *ef2 = (VkPhysicalDeviceExtendedDynamicState2FeaturesEXT *)b;
            ef2->extendedDynamicState2 = VK_TRUE;
            ef2->extendedDynamicState2LogicOp = VK_FALSE; /* HW lacks logicOp */
            ef2->extendedDynamicState2PatchControlPoints = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT) {
            VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT *df = (VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT *)b;
            df->vertexAttributeInstanceRateDivisor = VK_TRUE;
            df->vertexAttributeInstanceRateZeroDivisor = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT) {
            ((VkPhysicalDeviceTexelBufferAlignmentFeaturesEXT *)b)->texelBufferAlignment = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES) {
            ((VkPhysicalDeviceVulkan11Features *)b)->protectedMemory = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES) {
            ((VkPhysicalDeviceProtectedMemoryFeatures *)b)->protectedMemory = VK_FALSE;
        }
    }
}

/* =========================================================================
 * Feature validation, HUAWEI super_cache, and vkCreateDevice
 * ========================================================================= */

struct ChainSlot { VkStructureType sType; void *pNext; uint64_t body[64]; };

/* Exact VkBool32 field count & offset table for Vulkan feature structs.
 * Uses offsetof(T, firstField)..offsetof(T, lastField) so trailing struct
 * padding on odd-field-count structs (64-bit LP64 ABI) is never read. */
#define M13_FEAT_ENTRY(st, T, firstField, lastField) \
    case st: \
        if (outSize) *outSize = sizeof(T); \
        if (outOff)  *outOff  = offsetof(T, firstField); \
        return (uint32_t)((offsetof(T, lastField) - offsetof(T, firstField)) / sizeof(VkBool32) + 1u);

static uint32_t m13_feature_struct_info(VkStructureType st, size_t *outSize, size_t *outOff) {
    switch (st) {
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, VkPhysicalDeviceVulkan11Features, storageBuffer16BitAccess, shaderDrawParameters)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, VkPhysicalDeviceVulkan12Features, samplerMirrorClampToEdge, subgroupBroadcastDynamicId)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, VkPhysicalDeviceVulkan13Features, robustImageAccess, maintenance4)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, VkPhysicalDeviceDynamicRenderingFeatures, dynamicRendering, dynamicRendering)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR, VkPhysicalDeviceMaintenance4Features, maintenance4, maintenance4)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, VkPhysicalDeviceSynchronization2Features, synchronization2, synchronization2)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR, VkPhysicalDeviceShaderFloat16Int8Features, shaderFloat16, shaderInt8)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES_KHR, VkPhysicalDevice16BitStorageFeatures, storageBuffer16BitAccess, storageInputOutput16)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES_KHR, VkPhysicalDevice8BitStorageFeatures, storageBuffer8BitAccess, storagePushConstant8)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES, VkPhysicalDeviceDescriptorIndexingFeatures, shaderInputAttachmentArrayDynamicIndexing, runtimeDescriptorArray)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, VkPhysicalDeviceTimelineSemaphoreFeatures, timelineSemaphore, timelineSemaphore)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, VkPhysicalDeviceBufferDeviceAddressFeatures, bufferDeviceAddress, bufferDeviceAddressMultiDevice)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_EXT, VkPhysicalDeviceBufferDeviceAddressFeaturesEXT, bufferDeviceAddress, bufferDeviceAddressMultiDevice)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT, vertexAttributeInstanceRateDivisor, vertexAttributeInstanceRateZeroDivisor)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES, VkPhysicalDeviceSamplerYcbcrConversionFeatures, samplerYcbcrConversion, samplerYcbcrConversion)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, VkPhysicalDeviceMultiviewFeatures, multiview, multiviewTessellationShader)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_UNIFORM_BUFFER_STANDARD_LAYOUT_FEATURES, VkPhysicalDeviceUniformBufferStandardLayoutFeatures, uniformBufferStandardLayout, uniformBufferStandardLayout)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES, VkPhysicalDeviceScalarBlockLayoutFeatures, scalarBlockLayout, scalarBlockLayout)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGELESS_FRAMEBUFFER_FEATURES, VkPhysicalDeviceImagelessFramebufferFeatures, imagelessFramebuffer, imagelessFramebuffer)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES, VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures, separateDepthStencilLayouts, separateDepthStencilLayouts)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES, VkPhysicalDeviceHostQueryResetFeatures, hostQueryReset, hostQueryReset)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SUBGROUP_EXTENDED_TYPES_FEATURES, VkPhysicalDeviceShaderSubgroupExtendedTypesFeatures, shaderSubgroupExtendedTypes, shaderSubgroupExtendedTypes)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES, VkPhysicalDeviceProtectedMemoryFeatures, protectedMemory, protectedMemory)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES, VkPhysicalDeviceShaderAtomicInt64Features, shaderBufferInt64Atomics, shaderSharedInt64Atomics)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INLINE_UNIFORM_BLOCK_FEATURES, VkPhysicalDeviceInlineUniformBlockFeatures, inlineUniformBlock, descriptorBindingInlineUniformBlockUpdateAfterBind)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES, VkPhysicalDevicePrivateDataFeatures, privateData, privateData)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES, VkPhysicalDevicePipelineCreationCacheControlFeatures, pipelineCreationCacheControl, pipelineCreationCacheControl)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES, VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures, shaderDemoteToHelperInvocation, shaderDemoteToHelperInvocation)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES, VkPhysicalDeviceShaderTerminateInvocationFeatures, shaderTerminateInvocation, shaderTerminateInvocation)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES, VkPhysicalDeviceShaderIntegerDotProductFeatures, shaderIntegerDotProduct, shaderIntegerDotProduct)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES, VkPhysicalDeviceSubgroupSizeControlFeatures, subgroupSizeControl, computeFullSubgroups)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES, VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures, shaderZeroInitializeWorkgroupMemory, shaderZeroInitializeWorkgroupMemory)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES, VkPhysicalDeviceImageRobustnessFeatures, robustImageAccess, robustImageAccess)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, VkPhysicalDeviceRobustness2FeaturesEXT, robustBufferAccess2, nullDescriptor)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT, VkPhysicalDeviceExtendedDynamicStateFeaturesEXT, extendedDynamicState, extendedDynamicState)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT, VkPhysicalDeviceExtendedDynamicState2FeaturesEXT, extendedDynamicState2, extendedDynamicState2PatchControlPoints)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT, VkPhysicalDeviceTexelBufferAlignmentFeaturesEXT, texelBufferAlignment, texelBufferAlignment)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT, VkPhysicalDeviceConditionalRenderingFeaturesEXT, conditionalRendering, inheritedConditionalRendering)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR, VkPhysicalDeviceFragmentShadingRateFeaturesKHR, pipelineFragmentShadingRate, attachmentFragmentShadingRate)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VARIABLE_POINTERS_FEATURES, VkPhysicalDeviceVariablePointersFeatures, variablePointersStorageBuffer, variablePointers)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES, VkPhysicalDeviceVulkanMemoryModelFeatures, vulkanMemoryModel, vulkanMemoryModelAvailabilityVisibilityChains)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES, VkPhysicalDeviceShaderDrawParametersFeatures, shaderDrawParameters, shaderDrawParameters)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT, VkPhysicalDeviceTransformFeedbackFeaturesEXT, transformFeedback, geometryStreams)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT, VkPhysicalDeviceDepthClipEnableFeaturesEXT, depthClipEnable, depthClipEnable)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT, VkPhysicalDeviceLineRasterizationFeaturesEXT, rectangularLines, stippledSmoothLines)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT, VkPhysicalDeviceCustomBorderColorFeaturesEXT, customBorderColors, customBorderColorWithoutFormat)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT, VkPhysicalDeviceIndexTypeUint8FeaturesEXT, indexTypeUint8, indexTypeUint8)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COLOR_WRITE_ENABLE_FEATURES_EXT, VkPhysicalDeviceColorWriteEnableFeaturesEXT, colorWriteEnable, colorWriteEnable)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_4444_FORMATS_FEATURES_EXT, VkPhysicalDevice4444FormatsFeaturesEXT, formatA4R4G4B4, formatA4B4G4R4)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BORDER_COLOR_SWIZZLE_FEATURES_EXT, VkPhysicalDeviceBorderColorSwizzleFeaturesEXT, borderColorSwizzle, borderColorSwizzleFromImage)
        M13_FEAT_ENTRY(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES, VkPhysicalDeviceTextureCompressionASTCHDRFeatures, textureCompressionASTC_HDR, textureCompressionASTC_HDR)
        default: return 0;
    }
}
#undef M13_FEAT_ENTRY

static size_t known_struct_size(VkStructureType st) {
    if (st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) return sizeof(VkPhysicalDeviceFeatures2);
    if (st == VK_STRUCTURE_TYPE_DEVICE_GROUP_DEVICE_CREATE_INFO) return sizeof(VkDeviceGroupDeviceCreateInfo);
    size_t sz = 0;
    if (m13_feature_struct_info(st, &sz, NULL) > 0) return sz;
    return 0;
}

static VkResult m13_validate_requested_features(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci) {
    if (!ci) return VK_SUCCESS;
    bool needCore = (ci->pEnabledFeatures != NULL);
    for (const VkBaseInStructure *cur = (const VkBaseInStructure *)ci->pNext; !needCore && cur; cur = (const VkBaseInStructure *)cur->pNext) {
        if (cur->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) needCore = true;
    }

    VkPhysicalDeviceFeatures2 coreAvail = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    if (needCore) {
        m13_GetPhysicalDeviceFeatures2(pd, &coreAvail);
        const size_t nCore = sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32);
        const VkBool32 *sup = (const VkBool32 *)&coreAvail.features;
        if (ci->pEnabledFeatures) {
            const VkBool32 *req = (const VkBool32 *)ci->pEnabledFeatures;
            for (size_t i = 0; i < nCore; i++) {
                if (req[i] && !sup[i]) return VK_ERROR_FEATURE_NOT_PRESENT;
            }
        }
    }

    for (const VkBaseInStructure *cur = (const VkBaseInStructure *)ci->pNext; cur; cur = (const VkBaseInStructure *)cur->pNext) {
        if (cur->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
            const size_t nCore = sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32);
            const VkBool32 *req = (const VkBool32 *)&((const VkPhysicalDeviceFeatures2 *)cur)->features;
            const VkBool32 *sup = (const VkBool32 *)&coreAvail.features;
            for (size_t i = 0; i < nCore; i++) {
                if (req[i] && !sup[i]) return VK_ERROR_FEATURE_NOT_PRESENT;
            }
            continue;
        }
        size_t sz = 0, off = 0;
        uint32_t nBools = m13_feature_struct_info(cur->sType, &sz, &off);
        if (nBools == 0 || sz > sizeof(struct ChainSlot)) continue;

        struct ChainSlot qSlot;
        memset(&qSlot, 0, sz);
        qSlot.sType = cur->sType;
        qSlot.pNext = NULL;
        VkPhysicalDeviceFeatures2 avail = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &qSlot };
        m13_GetPhysicalDeviceFeatures2(pd, &avail);

        const VkBool32 *req = (const VkBool32 *)((const uint8_t *)cur + off);
        const VkBool32 *sup = (const VkBool32 *)((const uint8_t *)&qSlot + off);
        for (uint32_t i = 0; i < nBools; i++) {
            if (req[i] && !sup[i]) return VK_ERROR_FEATURE_NOT_PRESENT;
        }
    }
    return VK_SUCCESS;
}

static bool dev_pnext_needs_rewrite(VkStructureType st) {
    return st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_EXT ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT;
}

static void m13_enable_huawei_shader_cache(VkDevice dev) {
    const char *en = getenv("M13_SHADER_CACHE");
    if (en && (strcmp(en, "0") == 0 || strcmp(en, "off") == 0 || strcmp(en, "false") == 0)) return;
    typedef void (VKAPI_PTR *PFN_vkSetDeviceCacheDirHUAWEI)(VkDevice, const char *);
    PFN_vkSetDeviceCacheDirHUAWEI setCacheDir =
        (PFN_vkSetDeviceCacheDirHUAWEI)m13_real_dev_proc(dev, "vkSetDeviceCacheDirHUAWEI");
    if (!setCacheDir) return;

    char cacheDir[512] = {0};
    const char *overrideDir = getenv("M13_SHADER_CACHE_DIR");
    if (overrideDir && overrideDir[0]) {
        strncpy(cacheDir, overrideDir, sizeof(cacheDir) - 1);
    } else {
        char pkg[256] = {0};
        int fd = open("/proc/self/cmdline", O_RDONLY);
        if (fd >= 0) {
            ssize_t nr = read(fd, pkg, sizeof(pkg) - 1);
            close(fd);
            if (nr > 0) {
                pkg[nr] = 0;
                char *colon = strchr(pkg, ':');
                if (colon) *colon = 0;
            }
        }
        bool looksLikePkg = (pkg[0] != 0 && strchr(pkg, '.') != NULL && strchr(pkg, '/') == NULL);
        if (looksLikePkg) {
            char base[384];
            snprintf(base, sizeof(base), "/data/user/0/%s/cache", pkg);
            if (access(base, W_OK) == 0) {
                snprintf(cacheDir, sizeof(cacheDir), "%s/m13_vk_cache", base);
            } else {
                snprintf(base, sizeof(base), "/data/data/%s/cache", pkg);
                if (access(base, W_OK) == 0) {
                    snprintf(cacheDir, sizeof(cacheDir), "%s/m13_vk_cache", base);
                } else if (access("/sdcard/FCL", W_OK) == 0) {
                    snprintf(cacheDir, sizeof(cacheDir), "/sdcard/FCL/m13_vk_cache");
                }
            }
        }
    }
    if (!cacheDir[0]) return;
    mkdir(cacheDir, 0775);
    if (access(cacheDir, W_OK) != 0) return;

    setCacheDir(dev, cacheDir);
    char msg[600];
    int n = snprintf(msg, sizeof(msg), "[m13] HUAWEI super_cache enabled: %s\n", cacheDir);
    if (n > 0) (void)write(2, msg, (size_t)n);
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDevice(
    VkPhysicalDevice pd, const VkDeviceCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDevice *out) {
    if (!ci) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult vr = m13_validate_requested_features(pd, ci);
    if (vr != VK_SUCCESS) return vr;

    VkDeviceCreateInfo local = *ci;
    const char **exts = (const char **)malloc(sizeof(const char *) * (ci->enabledExtensionCount + 1));
    uint32_t ec = 0;
    uint64_t enabledExtMask = 0;
    bool wantDyn = false, wantM4 = false;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) {
        const char *n = ci->ppEnabledExtensionNames[i];
        if (!n) continue;
        enabledExtMask |= m13_ext_name_bit(n);
        if (is_unlocked_ext(n)) {
            if (!strcmp(n, "VK_KHR_dynamic_rendering")) wantDyn = true;
            if (!strcmp(n, "VK_KHR_maintenance4")) wantM4 = true;
            continue;
        }
        exts[ec++] = n;
    }
    local.enabledExtensionCount = ec;
    local.ppEnabledExtensionNames = exts;

    VkPhysicalDeviceFeatures localPf;
    if (ci->pEnabledFeatures) {
        localPf = *ci->pEnabledFeatures;
        localPf.vertexPipelineStoresAndAtomics = VK_TRUE;
        local.pEnabledFeatures = &localPf;
    }

    const VkBaseInStructure *lastMut = NULL;
    for (const VkBaseInStructure *cur = (const VkBaseInStructure *)ci->pNext; cur; cur = (const VkBaseInStructure *)cur->pNext) {
        if (dev_pnext_needs_rewrite(cur->sType)) lastMut = cur;
    }

    struct ChainSlot slots[64];
    int ns = 0;
    VkBaseOutStructure *prev = NULL;
    bool hasDynStruct = false, hasM4Struct = false, hasV13Struct = false;
    bool hasBdaStruct = false, hasV12Struct = false;
    bool wantBda = wa_bda_enabled();
    if (lastMut) {
        const VkBaseInStructure *tailAfter = NULL;
        local.pNext = NULL;
        for (const VkBaseInStructure *cur = (const VkBaseInStructure *)ci->pNext; cur && ns < 64; cur = (const VkBaseInStructure *)cur->pNext) {
            if (cur->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT ||
                cur->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT) {
                if (cur == lastMut) { tailAfter = (const VkBaseInStructure *)cur->pNext; break; }
                continue;
            }
            size_t sz = known_struct_size(cur->sType);
            if (sz == 0) {
                if (prev) prev->pNext = (VkBaseOutStructure *)(uintptr_t)cur;
                else local.pNext = cur;
                tailAfter = NULL;
                break;
            }
            if (sz > sizeof(slots[0])) sz = sizeof(slots[0]);
            memcpy(&slots[ns], cur, sz);
            slots[ns].sType = cur->sType;
            slots[ns].pNext = NULL;

            if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
                ((VkPhysicalDeviceFeatures2 *)&slots[ns])->features.vertexPipelineStoresAndAtomics = VK_TRUE;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES) {
                ((VkPhysicalDeviceVulkan11Features *)&slots[ns])->protectedMemory = VK_FALSE;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) {
                if (wantBda) ((VkPhysicalDeviceVulkan12Features *)&slots[ns])->bufferDeviceAddress = VK_TRUE;
                hasV12Struct = true;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES ||
                       slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_EXT) {
                if (wantBda) ((VkPhysicalDeviceBufferDeviceAddressFeatures *)&slots[ns])->bufferDeviceAddress = VK_TRUE;
                hasBdaStruct = true;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES) {
                ((VkPhysicalDeviceProtectedMemoryFeatures *)&slots[ns])->protectedMemory = VK_FALSE;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
                VkPhysicalDeviceVulkan13Features *f = (VkPhysicalDeviceVulkan13Features *)&slots[ns];
                if (wantDyn) f->dynamicRendering = VK_TRUE;
                if (wantM4) f->maintenance4 = VK_TRUE;
                hasV13Struct = true;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR) {
                ((VkPhysicalDeviceDynamicRenderingFeaturesKHR *)&slots[ns])->dynamicRendering = VK_TRUE;
                hasDynStruct = true;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR) {
                ((VkPhysicalDeviceMaintenance4FeaturesKHR *)&slots[ns])->maintenance4 = VK_TRUE;
                hasM4Struct = true;
            }

            if (prev) prev->pNext = (VkBaseOutStructure *)&slots[ns];
            else local.pNext = &slots[ns];
            prev = (VkBaseOutStructure *)&slots[ns];
            ns++;
            if (cur == lastMut) { tailAfter = (const VkBaseInStructure *)cur->pNext; break; }
        }
        if (tailAfter) {
            if (prev) prev->pNext = (VkBaseOutStructure *)(uintptr_t)tailAfter;
            else local.pNext = tailAfter;
        }
    }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR dynExtra = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    if (wantDyn && !hasDynStruct && !hasV13Struct) {
        dynExtra.pNext = (void *)(uintptr_t)local.pNext;
        local.pNext = &dynExtra;
    }
    VkPhysicalDeviceMaintenance4FeaturesKHR m4Extra = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR, NULL, VK_TRUE };
    if (wantM4 && !hasM4Struct && !hasV13Struct) {
        m4Extra.pNext = (void *)(uintptr_t)local.pNext;
        local.pNext = &m4Extra;
    }
    VkPhysicalDeviceBufferDeviceAddressFeatures bdaExtra = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, NULL, VK_TRUE, VK_FALSE, VK_FALSE
    };
    if (wantBda && !hasBdaStruct && !hasV12Struct) {
        bdaExtra.pNext = (void *)(uintptr_t)local.pNext;
        local.pNext = &bdaExtra;
    }

    wa_bda_set_physical_device(pd);
    PFN_vkCreateDevice fn = (PFN_vkCreateDevice)m13_real_inst_proc("vkCreateDevice");
    VkResult r = fn(pd, &local, a, out);
    free(exts);
    if (r == VK_SUCCESS && out && *out) {
        caps_register_dev(*out, enabledExtMask);
        m13_on_device_created(*out);
        m13_enable_huawei_shader_cache(*out);
    }
    return r;
}
