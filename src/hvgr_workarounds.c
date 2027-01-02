#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include "hvgr_workarounds.h"
#include "divisor_emul.h"
#include "fmt_sub.h"

#define WA_BUCKETS 256u
#define WA_MAX_VB_SLOTS 16u
#define WA_MAX_DYN_COLORS 16u
#define WA_MAX_DYN_PIPE_CACHE 64u
#define WA_MAX_IND_SHADOW_BYTES (16u * 1024u * 1024u)
#define WA_MAX_IND_DIRECT_DRAWS 65536u

static inline uint32_t wa_bucket(uint64_t h) {
    h ^= h >> 17;
    h *= 0xed5ad4bbULL;
    return (uint32_t)((h ^ (h >> 11)) & (WA_BUCKETS - 1u));
}

/* Minimal Vulkan 1.0 SPIR-V vertex shader:
 *   #version 450
 *   void main() { gl_Position = vec4(2.0, 2.0, 0.0, 1.0); }
 * Degenerate triangle outside clip space -> 0 fragments, increments vendor drawCount.
 */
static const uint32_t kWaDummyVsSpv[] = {
    0x07230203u, 0x00010000u, 0x0008000bu, 0x00000016u, 0x00000000u, 0x00020011u,
    0x00000001u, 0x0006000bu, 0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu,
    0x00000000u, 0x0003000eu, 0x00000000u, 0x00000001u, 0x0006000fu, 0x00000000u,
    0x00000004u, 0x6e69616du, 0x00000000u, 0x0000000du, 0x00030003u, 0x00000002u,
    0x000001c2u, 0x00040005u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x00060005u,
    0x0000000bu, 0x505f6c67u, 0x65567265u, 0x78657472u, 0x00000000u, 0x00060006u,
    0x0000000bu, 0x00000000u, 0x505f6c67u, 0x7469736fu, 0x006e6f69u, 0x00070006u,
    0x0000000bu, 0x00000001u, 0x505f6c67u, 0x746e696fu, 0x657a6953u, 0x00000000u,
    0x00070006u, 0x0000000bu, 0x00000002u, 0x435f6c67u, 0x4470696cu, 0x61747369u,
    0x0065636eu, 0x00070006u, 0x0000000bu, 0x00000003u, 0x435f6c67u, 0x446c6c75u,
    0x61747369u, 0x0065636eu, 0x00030005u, 0x0000000du, 0x00000000u, 0x00030047u,
    0x0000000bu, 0x00000002u, 0x00050048u, 0x0000000bu, 0x00000000u, 0x0000000bu,
    0x00000000u, 0x00050048u, 0x0000000bu, 0x00000001u, 0x0000000bu, 0x00000001u,
    0x00050048u, 0x0000000bu, 0x00000002u, 0x0000000bu, 0x00000003u, 0x00050048u,
    0x0000000bu, 0x00000003u, 0x0000000bu, 0x00000004u, 0x00020013u, 0x00000002u,
    0x00030021u, 0x00000003u, 0x00000002u, 0x00030016u, 0x00000006u, 0x00000020u,
    0x00040017u, 0x00000007u, 0x00000006u, 0x00000004u, 0x00040015u, 0x00000008u,
    0x00000020u, 0x00000000u, 0x0004002bu, 0x00000008u, 0x00000009u, 0x00000001u,
    0x0004001cu, 0x0000000au, 0x00000006u, 0x00000009u, 0x0006001eu, 0x0000000bu,
    0x00000007u, 0x00000006u, 0x0000000au, 0x0000000au, 0x00040020u, 0x0000000cu,
    0x00000003u, 0x0000000bu, 0x0004003bu, 0x0000000cu, 0x0000000du, 0x00000003u,
    0x00040015u, 0x0000000eu, 0x00000020u, 0x00000001u, 0x0004002bu, 0x0000000eu,
    0x0000000fu, 0x00000000u, 0x0004002bu, 0x00000006u, 0x00000010u, 0x40000000u,
    0x0004002bu, 0x00000006u, 0x00000011u, 0x00000000u, 0x0004002bu, 0x00000006u,
    0x00000012u, 0x3f800000u, 0x0007002cu, 0x00000007u, 0x00000013u, 0x00000010u,
    0x00000010u, 0x00000011u, 0x00000012u, 0x00040020u, 0x00000014u, 0x00000003u,
    0x00000007u, 0x00050036u, 0x00000002u, 0x00000004u, 0x00000000u, 0x00000003u,
    0x000200f8u, 0x00000005u, 0x00050041u, 0x00000014u, 0x00000015u, 0x0000000du,
    0x0000000fu, 0x0003003eu, 0x00000015u, 0x00000013u, 0x000100fdu, 0x00010038u,
};

static PFN_vkGetDeviceProcAddr g_wa_gdpa = NULL;
static pthread_mutex_t g_waResLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_rwlock_t g_waCbMapLock = PTHREAD_RWLOCK_INITIALIZER;

/* Lock-free atomic fast-path counters */
static volatile uint32_t g_waRiskRpCount = 0;          /* RenderPasses with >= 1 subpass having >= 9 LOAD surfaces */
static volatile uint32_t g_waActiveRiskRpCount = 0;    /* CBs currently inside a >= 9 LOAD inline subpass/rendering */
static volatile uint32_t g_waActiveSuspendRpCount = 0; /* CBs currently inside a split-emulated SUSPENDING rendering */
static volatile uint32_t g_waGsPipeCount = 0;          /* Live GS graphics pipelines */
static volatile uint32_t g_waIndirectBufCount = 0;     /* Live VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT buffers */
static volatile uint32_t g_waDynStridePipeCount = 0;   /* Live >=2-binding dynamic-stride graphics pipelines */
static volatile uint32_t g_waHoldCount = 0;            /* Live deferred-destroy handle references */

/* Env escape hatches for diagnostics / A-B verification */
static int g_waNoEmptyRpFix = -1;
static int g_waNoGsIndFix = -1;
static int g_waNoGsIndDirect = -1;
static int g_waNoDslFix = -1;
static int g_waNoDynStrideFix = -1;
static int g_waNoSuspendSplit = -1;

static bool wa_suspend_split_enabled(void) {
    int v = __atomic_load_n(&g_waNoSuspendSplit, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_SUSPEND_SPLIT");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoSuspendSplit, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

bool wa_sanitize_begin_cb_info(const VkCommandBufferBeginInfo *orig,
                               VkCommandBufferBeginInfo *outBi,
                               VkCommandBufferInheritanceInfo *outInh,
                               VkCommandBufferInheritanceRenderingInfo *outInhRend) {
    if (!orig || !outBi || !outInh || !outInhRend) return false;
    if (!orig->pInheritanceInfo || !orig->pInheritanceInfo->pNext) return false;
    if (!wa_suspend_split_enabled()) return false;

    const VkBaseInStructure *head = (const VkBaseInStructure *)orig->pInheritanceInfo->pNext;
    const VkBaseInStructure *cur = head;
    uint32_t steps = 0;
    while (cur && steps < 64u) {
        steps++;
        if (cur->sType == VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO) {
            const VkCommandBufferInheritanceRenderingInfo *ir =
                (const VkCommandBufferInheritanceRenderingInfo *)cur;
            VkRenderingFlags masked = ir->flags & (VK_RENDERING_SUSPENDING_BIT | VK_RENDERING_RESUMING_BIT);
            if (masked == 0) return false;
            *outBi = *orig;
            *outInh = *orig->pInheritanceInfo;
            *outInhRend = *ir;
            outInhRend->flags &= ~(VkRenderingFlags)(VK_RENDERING_SUSPENDING_BIT | VK_RENDERING_RESUMING_BIT);
            outInhRend->pNext = (cur == head) ? ir->pNext : (const void *)head;
            outInh->pNext = outInhRend;
            outBi->pInheritanceInfo = outInh;
            return true;
        }
        cur = cur->pNext;
    }
    return false;
}

static bool wa_dyn_stride_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoDynStrideFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_DYN_STRIDE_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoDynStrideFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

static bool wa_dsl_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoDslFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_DSL_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoDslFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

static inline bool wa_bfci_is_invalid(const VkDescriptorSetLayoutBindingFlagsCreateInfo *bf,
                                      uint32_t layoutBindingCount) {
    return layoutBindingCount == 0 || bf->bindingCount == 0 || bf->pBindingFlags == NULL;
}

bool wa_sanitize_dsl_create_info(VkDescriptorSetLayoutCreateInfo *local) {
    if (!local || !wa_dsl_fix_enabled()) return false;
    bool modified = false;

    /* Clear non-NULL dangling pBindings (e.g. Rust NonNull::dangling() = 0x8) when bindingCount == 0 */
    if (local->bindingCount == 0 && local->pBindings != NULL) {
        local->pBindings = NULL;
        modified = true;
    }

    /*
     * Vendor vkCreateDescriptorSetLayout (0x13e590) only inspects the first
     * VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO node in pNext:
     *   - Bug 8A: when bfci->bindingCount == 0 && pBindingFlags != NULL, copy_binding_flags
     *     (0x2ccf9c) returns without zeroing out->pBindingFlags -> free(uninit garbage) at 0x13e3e0.
     *   - Bug 8B: when layout bindingCount > 0 && (bfci->bindingCount == 0 || pBindingFlags == NULL),
     *     add_binding (0x13ea24) unconditionally reads pBindingFlags[i] -> SIGSEGV.
     * Strip any such BindingFlags node without mutating caller's const pNext structs.
     */
    const VkBaseInStructure *pn = (const VkBaseInStructure *)local->pNext;
    uint32_t steps = 0;
    while (pn && steps < 64u) {
        steps++;
        if (pn->sType == VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO) {
            const VkDescriptorSetLayoutBindingFlagsCreateInfo *bf =
                (const VkDescriptorSetLayoutBindingFlagsCreateInfo *)pn;
            if (wa_bfci_is_invalid(bf, local->bindingCount)) {
                local->pNext = pn->pNext;
                pn = pn->pNext;
                modified = true;
                continue;
            }
            /* First BindingFlags node is valid and non-empty; vendor stops at the first match. */
            break;
        }
        /* Deeper walk without mutating earlier caller structs (vendor reads no other sType here). */
        const VkBaseInStructure *cur = pn->pNext;
        while (cur && steps < 64u) {
            steps++;
            if (cur->sType == VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO) {
                const VkDescriptorSetLayoutBindingFlagsCreateInfo *bf =
                    (const VkDescriptorSetLayoutBindingFlagsCreateInfo *)cur;
                if (wa_bfci_is_invalid(bf, local->bindingCount)) {
                    local->pNext = cur->pNext;
                    pn = cur->pNext;
                    modified = true;
                    goto recheck_head;
                }
                break;
            }
            cur = cur->pNext;
        }
        break;
recheck_head:
        ;
    }

    if (modified) {
        __sync_fetch_and_add(&g_m13_stats[23], 1);
    }
    return modified;
}

static bool wa_empty_rp_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoEmptyRpFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_EMPTY_RP_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoEmptyRpFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

static bool wa_gs_ind_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoGsIndFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_GS_INDIRECT_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoGsIndFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

static bool wa_gs_ind_direct_enabled(void) {
    int v = __atomic_load_n(&g_waNoGsIndDirect, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_GS_INDIRECT_DIRECT");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoGsIndDirect, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

/* Real vendor device procedures */
static PFN_vkDestroyRenderPass r_DestroyRenderPass;
static PFN_vkDestroyImageView r_DestroyImageView;
static PFN_vkDestroyBuffer r_DestroyBuffer;
static PFN_vkAllocateMemory r_AllocateMemory;
static PFN_vkFreeMemory r_FreeMemory;
static PFN_vkMapMemory r_MapMemory;
static PFN_vkUnmapMemory r_UnmapMemory;
static PFN_vkFlushMappedMemoryRanges r_FlushMappedMemoryRanges;
static PFN_vkBindBufferMemory r_BindBufferMemory;
static PFN_vkBindBufferMemory2 r_BindBufferMemory2;
static PFN_vkCmdCopyBuffer r_CmdCopyBuffer;
static PFN_vkCmdCopyBuffer2 r_CmdCopyBuffer2;
static PFN_vkCmdUpdateBuffer r_CmdUpdateBuffer;
static PFN_vkCmdFillBuffer r_CmdFillBuffer;
static PFN_vkUpdateDescriptorSets r_UpdateDescriptorSets;
static PFN_vkGetBufferDeviceAddress r_GetBufferDeviceAddress;
static PFN_vkCreateShaderModule r_CreateShaderModule;
static PFN_vkDestroyShaderModule r_DestroyShaderModule;
static PFN_vkCreatePipelineLayout r_CreatePipelineLayout;
static PFN_vkDestroyPipelineLayout r_DestroyPipelineLayout;
static PFN_vkCreateGraphicsPipelines r_CreateGraphicsPipelines;
static PFN_vkDestroyPipeline r_DestroyPipeline;
static PFN_vkCmdBindPipeline r_CmdBindPipeline;
static PFN_vkCmdBindVertexBuffers r_CmdBindVertexBuffers;
static PFN_vkCmdBindVertexBuffers2 r_CmdBindVertexBuffers2;
static PFN_vkCmdSetViewport r_CmdSetViewport;
static PFN_vkCmdSetScissor r_CmdSetScissor;
static PFN_vkCmdSetViewportWithCount r_CmdSetViewportWithCount;
static PFN_vkCmdSetScissorWithCount r_CmdSetScissorWithCount;
static PFN_vkCmdSetRasterizerDiscardEnable r_CmdSetRasterizerDiscardEnable;
static PFN_vkCmdBeginRenderPass r_CmdBeginRenderPass;
static PFN_vkCmdBeginRenderPass2 r_CmdBeginRenderPass2;
static PFN_vkCmdNextSubpass r_CmdNextSubpass;
static PFN_vkCmdNextSubpass2 r_CmdNextSubpass2;
static PFN_vkCmdEndRenderPass r_CmdEndRenderPass;
static PFN_vkCmdEndRenderPass2 r_CmdEndRenderPass2;
static PFN_vkCmdBeginRendering r_CmdBeginRendering;
static PFN_vkCmdEndRendering r_CmdEndRendering;
static PFN_vkCmdDraw r_CmdDraw;
static PFN_vkCmdDrawIndexed r_CmdDrawIndexed;
static PFN_vkCmdDrawIndirect r_CmdDrawIndirect;
static PFN_vkCmdDrawIndexedIndirect r_CmdDrawIndexedIndirect;
static PFN_vkCmdDrawIndirectCount r_CmdDrawIndirectCount;
static PFN_vkCmdDrawIndexedIndirectCount r_CmdDrawIndexedIndirectCount;
static PFN_vkCmdClearAttachments r_CmdClearAttachments;
static PFN_vkCmdExecuteCommands r_CmdExecuteCommands;
static PFN_vkCmdPipelineBarrier r_CmdPipelineBarrier;
static PFN_vkCmdPipelineBarrier2 r_CmdPipelineBarrier2;
static PFN_vkCmdSetEvent r_CmdSetEvent;
static PFN_vkCmdResetEvent r_CmdResetEvent;
static PFN_vkCmdWaitEvents r_CmdWaitEvents;
static PFN_vkCmdWaitEvents2 r_CmdWaitEvents2;

static PFN_vkVoidFunction wa_proc2(VkDevice dev, const char *core, const char *ext) {
    if (!g_wa_gdpa || !dev) return NULL;
    PFN_vkVoidFunction p = g_wa_gdpa(dev, core);
    if (!p && ext) p = g_wa_gdpa(dev, ext);
    return p;
}

static PFN_vkVoidFunction wa_proc3(VkDevice dev, const char *a, const char *b, const char *c) {
    if (!g_wa_gdpa || !dev) return NULL;
    PFN_vkVoidFunction p = g_wa_gdpa(dev, a);
    if (!p && b) p = g_wa_gdpa(dev, b);
    if (!p && c) p = g_wa_gdpa(dev, c);
    return p;
}

static void wa_load_procs(VkDevice dev) {
    if (!g_wa_gdpa || !dev) return;
    if (!r_DestroyRenderPass) r_DestroyRenderPass = (PFN_vkDestroyRenderPass)g_wa_gdpa(dev, "vkDestroyRenderPass");
    if (!r_DestroyImageView) r_DestroyImageView = (PFN_vkDestroyImageView)g_wa_gdpa(dev, "vkDestroyImageView");
    if (!r_DestroyBuffer) r_DestroyBuffer = (PFN_vkDestroyBuffer)g_wa_gdpa(dev, "vkDestroyBuffer");
    if (!r_AllocateMemory) r_AllocateMemory = (PFN_vkAllocateMemory)g_wa_gdpa(dev, "vkAllocateMemory");
    if (!r_FreeMemory) r_FreeMemory = (PFN_vkFreeMemory)g_wa_gdpa(dev, "vkFreeMemory");
    if (!r_MapMemory) r_MapMemory = (PFN_vkMapMemory)g_wa_gdpa(dev, "vkMapMemory");
    if (!r_UnmapMemory) r_UnmapMemory = (PFN_vkUnmapMemory)g_wa_gdpa(dev, "vkUnmapMemory");
    if (!r_FlushMappedMemoryRanges) r_FlushMappedMemoryRanges = (PFN_vkFlushMappedMemoryRanges)g_wa_gdpa(dev, "vkFlushMappedMemoryRanges");
    if (!r_BindBufferMemory) r_BindBufferMemory = (PFN_vkBindBufferMemory)g_wa_gdpa(dev, "vkBindBufferMemory");
    if (!r_BindBufferMemory2) r_BindBufferMemory2 = (PFN_vkBindBufferMemory2)wa_proc2(dev, "vkBindBufferMemory2", "vkBindBufferMemory2KHR");
    if (!r_CmdCopyBuffer) r_CmdCopyBuffer = (PFN_vkCmdCopyBuffer)g_wa_gdpa(dev, "vkCmdCopyBuffer");
    if (!r_CmdCopyBuffer2) r_CmdCopyBuffer2 = (PFN_vkCmdCopyBuffer2)wa_proc2(dev, "vkCmdCopyBuffer2", "vkCmdCopyBuffer2KHR");
    if (!r_CmdUpdateBuffer) r_CmdUpdateBuffer = (PFN_vkCmdUpdateBuffer)g_wa_gdpa(dev, "vkCmdUpdateBuffer");
    if (!r_CmdFillBuffer) r_CmdFillBuffer = (PFN_vkCmdFillBuffer)g_wa_gdpa(dev, "vkCmdFillBuffer");
    if (!r_UpdateDescriptorSets) r_UpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)g_wa_gdpa(dev, "vkUpdateDescriptorSets");
    if (!r_GetBufferDeviceAddress) r_GetBufferDeviceAddress = (PFN_vkGetBufferDeviceAddress)wa_proc3(dev, "vkGetBufferDeviceAddress", "vkGetBufferDeviceAddressKHR", "vkGetBufferDeviceAddressEXT");
    if (!r_CreateShaderModule) r_CreateShaderModule = (PFN_vkCreateShaderModule)g_wa_gdpa(dev, "vkCreateShaderModule");
    if (!r_DestroyShaderModule) r_DestroyShaderModule = (PFN_vkDestroyShaderModule)g_wa_gdpa(dev, "vkDestroyShaderModule");
    if (!r_CreatePipelineLayout) r_CreatePipelineLayout = (PFN_vkCreatePipelineLayout)g_wa_gdpa(dev, "vkCreatePipelineLayout");
    if (!r_DestroyPipelineLayout) r_DestroyPipelineLayout = (PFN_vkDestroyPipelineLayout)g_wa_gdpa(dev, "vkDestroyPipelineLayout");
    if (!r_CreateGraphicsPipelines) r_CreateGraphicsPipelines = (PFN_vkCreateGraphicsPipelines)g_wa_gdpa(dev, "vkCreateGraphicsPipelines");
    if (!r_DestroyPipeline) r_DestroyPipeline = (PFN_vkDestroyPipeline)g_wa_gdpa(dev, "vkDestroyPipeline");
    if (!r_CmdBindPipeline) r_CmdBindPipeline = (PFN_vkCmdBindPipeline)g_wa_gdpa(dev, "vkCmdBindPipeline");
    if (!r_CmdBindVertexBuffers) r_CmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)g_wa_gdpa(dev, "vkCmdBindVertexBuffers");
    if (!r_CmdBindVertexBuffers2) r_CmdBindVertexBuffers2 = (PFN_vkCmdBindVertexBuffers2)wa_proc2(dev, "vkCmdBindVertexBuffers2", "vkCmdBindVertexBuffers2EXT");
    if (!r_CmdSetViewport) r_CmdSetViewport = (PFN_vkCmdSetViewport)g_wa_gdpa(dev, "vkCmdSetViewport");
    if (!r_CmdSetScissor) r_CmdSetScissor = (PFN_vkCmdSetScissor)g_wa_gdpa(dev, "vkCmdSetScissor");
    if (!r_CmdSetViewportWithCount) r_CmdSetViewportWithCount = (PFN_vkCmdSetViewportWithCount)wa_proc2(dev, "vkCmdSetViewportWithCount", "vkCmdSetViewportWithCountEXT");
    if (!r_CmdSetScissorWithCount) r_CmdSetScissorWithCount = (PFN_vkCmdSetScissorWithCount)wa_proc2(dev, "vkCmdSetScissorWithCount", "vkCmdSetScissorWithCountEXT");
    if (!r_CmdSetRasterizerDiscardEnable) r_CmdSetRasterizerDiscardEnable = (PFN_vkCmdSetRasterizerDiscardEnable)wa_proc2(dev, "vkCmdSetRasterizerDiscardEnable", "vkCmdSetRasterizerDiscardEnableEXT");
    if (!r_CmdBeginRenderPass) r_CmdBeginRenderPass = (PFN_vkCmdBeginRenderPass)g_wa_gdpa(dev, "vkCmdBeginRenderPass");
    if (!r_CmdBeginRenderPass2) r_CmdBeginRenderPass2 = (PFN_vkCmdBeginRenderPass2)wa_proc2(dev, "vkCmdBeginRenderPass2", "vkCmdBeginRenderPass2KHR");
    if (!r_CmdNextSubpass) r_CmdNextSubpass = (PFN_vkCmdNextSubpass)g_wa_gdpa(dev, "vkCmdNextSubpass");
    if (!r_CmdNextSubpass2) r_CmdNextSubpass2 = (PFN_vkCmdNextSubpass2)wa_proc2(dev, "vkCmdNextSubpass2", "vkCmdNextSubpass2KHR");
    if (!r_CmdEndRenderPass) r_CmdEndRenderPass = (PFN_vkCmdEndRenderPass)g_wa_gdpa(dev, "vkCmdEndRenderPass");
    if (!r_CmdEndRenderPass2) r_CmdEndRenderPass2 = (PFN_vkCmdEndRenderPass2)wa_proc2(dev, "vkCmdEndRenderPass2", "vkCmdEndRenderPass2KHR");
    if (!r_CmdBeginRendering) r_CmdBeginRendering = (PFN_vkCmdBeginRendering)wa_proc2(dev, "vkCmdBeginRendering", "vkCmdBeginRenderingKHR");
    if (!r_CmdEndRendering) r_CmdEndRendering = (PFN_vkCmdEndRendering)wa_proc2(dev, "vkCmdEndRendering", "vkCmdEndRenderingKHR");
    if (!r_CmdDraw) r_CmdDraw = (PFN_vkCmdDraw)g_wa_gdpa(dev, "vkCmdDraw");
    if (!r_CmdDrawIndexed) r_CmdDrawIndexed = (PFN_vkCmdDrawIndexed)g_wa_gdpa(dev, "vkCmdDrawIndexed");
    if (!r_CmdDrawIndirect) r_CmdDrawIndirect = (PFN_vkCmdDrawIndirect)g_wa_gdpa(dev, "vkCmdDrawIndirect");
    if (!r_CmdDrawIndexedIndirect) r_CmdDrawIndexedIndirect = (PFN_vkCmdDrawIndexedIndirect)g_wa_gdpa(dev, "vkCmdDrawIndexedIndirect");
    if (!r_CmdDrawIndirectCount) r_CmdDrawIndirectCount = (PFN_vkCmdDrawIndirectCount)wa_proc2(dev, "vkCmdDrawIndirectCount", "vkCmdDrawIndirectCountKHR");
    if (!r_CmdDrawIndexedIndirectCount) r_CmdDrawIndexedIndirectCount = (PFN_vkCmdDrawIndexedIndirectCount)wa_proc2(dev, "vkCmdDrawIndexedIndirectCount", "vkCmdDrawIndexedIndirectCountKHR");
    if (!r_CmdClearAttachments) r_CmdClearAttachments = (PFN_vkCmdClearAttachments)g_wa_gdpa(dev, "vkCmdClearAttachments");
    if (!r_CmdExecuteCommands) r_CmdExecuteCommands = (PFN_vkCmdExecuteCommands)g_wa_gdpa(dev, "vkCmdExecuteCommands");
    if (!r_CmdPipelineBarrier) r_CmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)g_wa_gdpa(dev, "vkCmdPipelineBarrier");
    if (!r_CmdPipelineBarrier2) r_CmdPipelineBarrier2 = (PFN_vkCmdPipelineBarrier2)wa_proc2(dev, "vkCmdPipelineBarrier2", "vkCmdPipelineBarrier2KHR");
    if (!r_CmdSetEvent) r_CmdSetEvent = (PFN_vkCmdSetEvent)g_wa_gdpa(dev, "vkCmdSetEvent");
    if (!r_CmdResetEvent) r_CmdResetEvent = (PFN_vkCmdResetEvent)g_wa_gdpa(dev, "vkCmdResetEvent");
    if (!r_CmdWaitEvents) r_CmdWaitEvents = (PFN_vkCmdWaitEvents)g_wa_gdpa(dev, "vkCmdWaitEvents");
    if (!r_CmdWaitEvents2) r_CmdWaitEvents2 = (PFN_vkCmdWaitEvents2)wa_proc2(dev, "vkCmdWaitEvents2", "vkCmdWaitEvents2KHR");
}

/* =========================================================================
 * Tracked device / resource / command-buffer records
 * ========================================================================= */

typedef struct WaDynKey {
    uint32_t viewMask;
    uint32_t colorCount;
    VkSampleCountFlagBits samples;
    VkFormat depthFmt;
    VkFormat stencilFmt;
    VkFormat colorFmts[WA_MAX_DYN_COLORS];
} WaDynKey;

typedef struct WaDynPipeEntry {
    WaDynKey key;
    VkPipeline pipe;
    struct WaDynPipeEntry *next;
} WaDynPipeEntry;

typedef struct WaDevState {
    VkDevice dev;
    pthread_mutex_t pipeLock;
    VkShaderModule dummyVsMod;
    VkPipelineLayout dummyPl;
    WaDynPipeEntry *dynPipes;
    uint32_t dynPipeCount;
    struct WaDevState *next;
} WaDevState;

typedef struct WaSubpassInfo {
    bool needDummy;
    uint32_t colorAttachmentCount;
    VkSampleCountFlagBits samples;
    VkPipeline dummyPipe;
} WaSubpassInfo;

typedef struct WaRpRec {
    VkDevice dev;
    VkRenderPass rp;
    uint32_t subpassCount;
    WaSubpassInfo *subpasses;
    struct WaRpRec *next;
} WaRpRec;

typedef struct WaImgRec {
    VkDevice dev;
    VkImage img;
    VkSampleCountFlagBits samples;
    struct WaImgRec *next;
} WaImgRec;

typedef struct WaViewRec {
    VkDevice dev;
    VkImageView view;
    VkFormat format;
    VkSampleCountFlagBits samples;
    struct WaViewRec *next;
} WaViewRec;

typedef struct WaMemRec {
    VkDevice dev;
    VkDeviceMemory mem;
    VkDeviceSize size;
    void *mappedPtr;
    VkDeviceSize mapOffset;
    VkDeviceSize mapSize;
    uint32_t indirectBindCount;
    struct WaMemRec *next;
} WaMemRec;

typedef struct WaBufRec {
    VkDevice dev;
    VkBuffer buf;
    VkDeviceSize size;
    VkBufferUsageFlags usage;
    bool isIndirect;
    VkDeviceMemory mem;
    VkDeviceSize memOffset;
    bool boundAsStorage;
    bool gpuWritten;
    bool preferShadow;
    bool hasShadowValid;
    uint8_t *shadow;
    VkDeviceSize shadowSize;
    struct WaBufRec *next;
} WaBufRec;

typedef enum WaHoldType {
    WA_HOLD_MOD = 0,
    WA_HOLD_PL  = 1,
    WA_HOLD_RP  = 2,
} WaHoldType;

typedef struct WaHoldRec {
    VkDevice dev;
    uint64_t handle;
    WaHoldType type;
    uint32_t refCount;
    bool destroyPending;
    struct WaHoldRec *next;
} WaHoldRec;

typedef struct WaStrideVariant {
    uint16_t validMask;
    uint32_t strides[WA_MAX_VB_SLOTS];
    VkPipeline pipe;
    struct WaStrideVariant *next;
} WaStrideVariant;

#define WA_MAX_STRIDE_VARIANTS 64u

typedef struct WaDynStrideTmpl {
    VkDevice dev;
    pthread_mutex_t lock;
    VkGraphicsPipelineCreateInfo gpci;
    uint16_t bindingMask;

    VkPipelineShaderStageCreateInfo *stages;
    char **stageNames;
    VkSpecializationInfo **specInfos;
    VkSpecializationMapEntry **specEntries;
    void **specData;

    VkPipelineVertexInputStateCreateInfo *vi;
    VkVertexInputBindingDescription *viBindings;
    VkVertexInputAttributeDescription *viAttrs;
    VkPipelineVertexInputDivisorStateCreateInfoEXT *viDivCi;
    VkVertexInputBindingDivisorDescriptionEXT *viDivs;

    VkPipelineInputAssemblyStateCreateInfo *ia;
    VkPipelineTessellationStateCreateInfo *tess;
    VkPipelineViewportStateCreateInfo *vp;
    VkViewport *vpViewports;
    VkRect2D *vpScissors;
    VkPipelineRasterizationStateCreateInfo *rs;
    VkPipelineMultisampleStateCreateInfo *ms;
    VkSampleMask *msSampleMask;
    VkPipelineDepthStencilStateCreateInfo *ds;
    VkPipelineColorBlendStateCreateInfo *cb;
    VkPipelineColorBlendAttachmentState *cbAttachments;
    VkPipelineDynamicStateCreateInfo *dyn;
    VkDynamicState *dynStates;

    bool hasRenderingInfo;
    VkPipelineRenderingCreateInfo renderingInfo;
    VkFormat *renderingColorFmts;

    WaStrideVariant *variants;
    uint32_t variantCount;
} WaDynStrideTmpl;

typedef struct WaPipeRec {
    VkDevice dev;
    VkPipeline pipe;
    bool hasGs;
    bool hasGsNoTs;
    bool rasterDiscardStatic;
    bool dynRasterDiscard;
    bool dynStride;
    uint32_t staticStrides[WA_MAX_VB_SLOTS];
    bool hasStaticScissor;
    uint32_t staticScissorCount;
    VkRect2D staticScissors[16];
    bool hasStaticViewport;
    uint32_t staticViewportCount;
    VkViewport staticViewports[16];
    WaDynStrideTmpl *dynStrideTmpl;
    struct WaPipeRec *next;
} WaPipeRec;

typedef struct WaCb {
    VkCommandBuffer cb;
    VkDevice dev;
    VkCommandPool pool;
    VkCommandBufferUsageFlags beginFlags;

    /* Bug 1: >= 9 LOAD surfaces + 0 draws tracking */
    bool inRp;
    bool rpIsDynamic;
    bool rpNeedDummy;
    bool rpHasDraw;
    bool rpWasSuspending;
    VkRenderPass curRp;
    uint32_t curSubpass;
    WaDynKey dynKey;

    /* Active graphics pipeline state (Bug 1 restore + Bug 2 GS + Bug 4 static strides/scissor) */
    VkPipeline curGfxPipe;
    VkPipeline curBoundHwPipe;
    bool curGfxPipeBoundInSubpass;
    bool curPipeHasGs;
    bool curPipeIsGsNoTs;
    bool curPipeRasterDiscardStatic;
    bool curPipeDynRasterDiscard;
    bool curPipeDynStride;
    bool curPipeHasDynStrideTmpl;
    uint32_t curPipeStaticStrides[WA_MAX_VB_SLOTS];
    bool dynRasterDiscardSet;
    bool dynRasterDiscardVal;
    bool hasViewport;
    bool hasScissor;
    bool dirtyStaticViewport;
    bool dirtyStaticScissor;

    /* Bug 4: BindVertexBuffers2 shadow state (16 hardware slots) */
    uint16_t vbBoundMask;
    uint16_t vbHasSizeMask;
    uint16_t vbHasStrideMask;
    VkBuffer vbBufs[WA_MAX_VB_SLOTS];
    VkDeviceSize vbOffs[WA_MAX_VB_SLOTS];
    VkDeviceSize vbSizes[WA_MAX_VB_SLOTS];
    VkDeviceSize vbStrides[WA_MAX_VB_SLOTS];

    struct WaCb *next;
} WaCb;

static WaDevState *g_waDevs = NULL;
static WaRpRec *g_waRps[WA_BUCKETS] = {0};
static WaImgRec *g_waImgs[WA_BUCKETS] = {0};
static WaViewRec *g_waViews[WA_BUCKETS] = {0};
static WaMemRec *g_waMems[WA_BUCKETS] = {0};
static WaBufRec *g_waBufs[WA_BUCKETS] = {0};
static WaPipeRec *g_waPipes[WA_BUCKETS] = {0};
static WaHoldRec *g_waHolds[WA_BUCKETS] = {0};
static WaCb *g_waCbs[WA_BUCKETS] = {0};

static WaDevState *wa_get_dev_locked(VkDevice dev, bool create) {
    for (WaDevState *d = g_waDevs; d; d = d->next) {
        if (d->dev == dev) return d;
    }
    if (!create || !dev) return NULL;
    WaDevState *d = (WaDevState *)calloc(1, sizeof(WaDevState));
    if (!d) return NULL;
    d->dev = dev;
    pthread_mutex_init(&d->pipeLock, NULL);
    d->next = g_waDevs;
    g_waDevs = d;
    return d;
}

static VkDevice wa_any_dev(void) {
    pthread_mutex_lock(&g_waResLock);
    VkDevice dev = g_waDevs ? g_waDevs->dev : VK_NULL_HANDLE;
    pthread_mutex_unlock(&g_waResLock);
    return dev;
}

static WaCb *wa_find_cb(VkCommandBuffer cb) {
    if (!cb) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)cb);
    pthread_rwlock_rdlock(&g_waCbMapLock);
    WaCb *found = NULL;
    for (WaCb *p = g_waCbs[b]; p; p = p->next) {
        if (p->cb == cb) { found = p; break; }
    }
    pthread_rwlock_unlock(&g_waCbMapLock);
    return found;
}

static void wa_clear_cb_rp_risk(WaCb *c) {
    if (c && c->rpNeedDummy) {
        c->rpNeedDummy = false;
        __atomic_sub_fetch(&g_waActiveRiskRpCount, 1, __ATOMIC_RELEASE);
    }
}

static void wa_clear_cb_rp_suspend(WaCb *c) {
    if (c && c->rpWasSuspending) {
        c->rpWasSuspending = false;
        __atomic_sub_fetch(&g_waActiveSuspendRpCount, 1, __ATOMIC_RELEASE);
    }
}

static void wa_reset_cb_state(WaCb *c) {
    if (!c) return;
    wa_clear_cb_rp_risk(c);
    wa_clear_cb_rp_suspend(c);
    c->beginFlags = 0;
    c->inRp = false;
    c->rpIsDynamic = false;
    c->rpHasDraw = false;
    c->curRp = VK_NULL_HANDLE;
    c->curSubpass = 0;
    c->curGfxPipe = VK_NULL_HANDLE;
    c->curBoundHwPipe = VK_NULL_HANDLE;
    c->curGfxPipeBoundInSubpass = false;
    c->curPipeHasGs = false;
    c->curPipeIsGsNoTs = false;
    c->curPipeRasterDiscardStatic = false;
    c->curPipeDynRasterDiscard = false;
    c->curPipeDynStride = false;
    c->curPipeHasDynStrideTmpl = false;
    memset(c->curPipeStaticStrides, 0, sizeof(c->curPipeStaticStrides));
    c->dynRasterDiscardSet = false;
    c->dynRasterDiscardVal = false;
    c->hasViewport = false;
    c->hasScissor = false;
    c->dirtyStaticViewport = false;
    c->dirtyStaticScissor = false;
    c->vbBoundMask = 0;
    c->vbHasSizeMask = 0;
    c->vbHasStrideMask = 0;
}

void wa_init(PFN_vkGetDeviceProcAddr realGdpa, VkDevice dev) {
    if (realGdpa) g_wa_gdpa = realGdpa;
    if (dev) {
        wa_load_procs(dev);
        pthread_mutex_lock(&g_waResLock);
        wa_get_dev_locked(dev, true);
        pthread_mutex_unlock(&g_waResLock);
    }
}

/* =========================================================================
 * Format helpers (Bug 1: depth/stencil plane counting)
 * ========================================================================= */

static bool wa_fmt_has_depth(VkFormat f) {
    switch (f) {
        case VK_FORMAT_D16_UNORM:
        case VK_FORMAT_X8_D24_UNORM_PACK32:
        case VK_FORMAT_D32_SFLOAT:
        case VK_FORMAT_D16_UNORM_S8_UINT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return true;
        default:
            return false;
    }
}

static bool wa_fmt_has_stencil(VkFormat f) {
    switch (f) {
        case VK_FORMAT_S8_UINT:
        case VK_FORMAT_D16_UNORM_S8_UINT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return true;
        default:
            return false;
    }
}

static uint32_t wa_ds_load_planes(VkFormat fmt, bool depthLoad, bool stencilLoad) {
    if (fmt == VK_FORMAT_D32_SFLOAT_S8_UINT && depthLoad && stencilLoad) return 2u;
    if (depthLoad || stencilLoad) return 1u;
    return 0u;
}

/* =========================================================================
 * Resource tracking hooks
 * ========================================================================= */

static void wa_record_rp(VkDevice dev, VkRenderPass rp, uint32_t attCount,
                         const VkFormat *attFmts, const VkSampleCountFlagBits *attSamples,
                         const VkAttachmentLoadOp *attLoadOps,
                         const VkAttachmentLoadOp *attStencilLoadOps,
                         uint32_t subpassCount,
                         const uint32_t *subColorCounts,
                         const uint32_t *const *subColorAtts,
                         const uint32_t *subDsAtts) {
    if (!rp || subpassCount == 0) return;

    WaSubpassInfo *subs = (WaSubpassInfo *)calloc(subpassCount, sizeof(WaSubpassInfo));
    bool *attUsedPrior = (attCount > 0) ? (bool *)calloc(attCount, sizeof(bool)) : NULL;
    if (!subs) { free(attUsedPrior); return; }

    bool anyRisk = false;
    for (uint32_t s = 0; s < subpassCount; s++) {
        uint32_t colorLoads = 0;
        uint32_t cCount = subColorCounts[s];
        VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
        bool samplesSet = false;

        for (uint32_t c = 0; c < cCount; c++) {
            uint32_t idx = subColorAtts[s][c];
            if (idx == VK_ATTACHMENT_UNUSED || idx >= attCount) continue;
            if (!samplesSet) { samples = attSamples[idx]; samplesSet = true; }
            bool loaded = (attLoadOps[idx] == VK_ATTACHMENT_LOAD_OP_LOAD) ||
                          (attUsedPrior && attUsedPrior[idx]);
            if (loaded) colorLoads++;
        }

        uint32_t dsPlanes = 0;
        uint32_t dsIdx = subDsAtts[s];
        if (dsIdx != VK_ATTACHMENT_UNUSED && dsIdx < attCount) {
            if (!samplesSet) { samples = attSamples[dsIdx]; samplesSet = true; }
            VkFormat f = attFmts[dsIdx];
            bool prior = (attUsedPrior && attUsedPrior[dsIdx]);
            bool dLoad = wa_fmt_has_depth(f) &&
                         (attLoadOps[dsIdx] == VK_ATTACHMENT_LOAD_OP_LOAD || prior);
            bool sLoad = wa_fmt_has_stencil(f) &&
                         (attStencilLoadOps[dsIdx] == VK_ATTACHMENT_LOAD_OP_LOAD || prior);
            dsPlanes = wa_ds_load_planes(f, dLoad, sLoad);
        }

        subs[s].colorAttachmentCount = cCount;
        subs[s].samples = samples ? samples : VK_SAMPLE_COUNT_1_BIT;
        subs[s].needDummy = (colorLoads + dsPlanes) >= 9u;
        if (subs[s].needDummy) anyRisk = true;

        if (attUsedPrior) {
            for (uint32_t c = 0; c < cCount; c++) {
                uint32_t idx = subColorAtts[s][c];
                if (idx != VK_ATTACHMENT_UNUSED && idx < attCount) attUsedPrior[idx] = true;
            }
            if (dsIdx != VK_ATTACHMENT_UNUSED && dsIdx < attCount) attUsedPrior[dsIdx] = true;
        }
    }

    free(attUsedPrior);
    if (!anyRisk) {
        free(subs);
        return;
    }

    WaRpRec *rec = (WaRpRec *)calloc(1, sizeof(WaRpRec));
    if (!rec) { free(subs); return; }
    rec->dev = dev;
    rec->rp = rp;
    rec->subpassCount = subpassCount;
    rec->subpasses = subs;

    uint32_t b = wa_bucket((uint64_t)(uintptr_t)rp);
    pthread_mutex_lock(&g_waResLock);
    rec->next = g_waRps[b];
    g_waRps[b] = rec;
    __atomic_add_fetch(&g_waRiskRpCount, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_waResLock);
}

void wa_on_create_render_pass(VkDevice dev, const VkRenderPassCreateInfo *ci, VkRenderPass rp) {
    if (!ci || !rp || ci->subpassCount == 0) return;
    uint32_t ac = ci->attachmentCount;
    uint32_t sc = ci->subpassCount;
    VkFormat *fmts = ac ? (VkFormat *)malloc(sizeof(VkFormat) * ac) : NULL;
    VkSampleCountFlagBits *samps = ac ? (VkSampleCountFlagBits *)malloc(sizeof(VkSampleCountFlagBits) * ac) : NULL;
    VkAttachmentLoadOp *lops = ac ? (VkAttachmentLoadOp *)malloc(sizeof(VkAttachmentLoadOp) * ac) : NULL;
    VkAttachmentLoadOp *slops = ac ? (VkAttachmentLoadOp *)malloc(sizeof(VkAttachmentLoadOp) * ac) : NULL;
    uint32_t *cCounts = (uint32_t *)calloc(sc, sizeof(uint32_t));
    uint32_t **cAtts = (uint32_t **)calloc(sc, sizeof(uint32_t *));
    uint32_t *dsAtts = (uint32_t *)malloc(sizeof(uint32_t) * sc);

    if ((!ac || (fmts && samps && lops && slops)) && cCounts && cAtts && dsAtts) {
        for (uint32_t i = 0; i < ac; i++) {
            fmts[i] = ci->pAttachments[i].format;
            samps[i] = ci->pAttachments[i].samples;
            lops[i] = ci->pAttachments[i].loadOp;
            slops[i] = ci->pAttachments[i].stencilLoadOp;
        }
        bool ok = true;
        for (uint32_t s = 0; s < sc; s++) {
            const VkSubpassDescription *sp = &ci->pSubpasses[s];
            cCounts[s] = sp->colorAttachmentCount;
            if (sp->colorAttachmentCount > 0 && sp->pColorAttachments) {
                cAtts[s] = (uint32_t *)malloc(sizeof(uint32_t) * sp->colorAttachmentCount);
                if (!cAtts[s]) { ok = false; break; }
                for (uint32_t c = 0; c < sp->colorAttachmentCount; c++) {
                    cAtts[s][c] = sp->pColorAttachments[c].attachment;
                }
            }
            dsAtts[s] = sp->pDepthStencilAttachment ? sp->pDepthStencilAttachment->attachment : VK_ATTACHMENT_UNUSED;
        }
        if (ok) {
            wa_record_rp(dev, rp, ac, fmts, samps, lops, slops, sc, cCounts,
                         (const uint32_t *const *)cAtts, dsAtts);
        }
    }

    if (cAtts) {
        for (uint32_t s = 0; s < sc; s++) free(cAtts[s]);
    }
    free(fmts); free(samps); free(lops); free(slops);
    free(cCounts); free(cAtts); free(dsAtts);
}

void wa_on_create_render_pass2(VkDevice dev, const VkRenderPassCreateInfo2 *ci, VkRenderPass rp) {
    if (!ci || !rp || ci->subpassCount == 0) return;
    uint32_t ac = ci->attachmentCount;
    uint32_t sc = ci->subpassCount;
    VkFormat *fmts = ac ? (VkFormat *)malloc(sizeof(VkFormat) * ac) : NULL;
    VkSampleCountFlagBits *samps = ac ? (VkSampleCountFlagBits *)malloc(sizeof(VkSampleCountFlagBits) * ac) : NULL;
    VkAttachmentLoadOp *lops = ac ? (VkAttachmentLoadOp *)malloc(sizeof(VkAttachmentLoadOp) * ac) : NULL;
    VkAttachmentLoadOp *slops = ac ? (VkAttachmentLoadOp *)malloc(sizeof(VkAttachmentLoadOp) * ac) : NULL;
    uint32_t *cCounts = (uint32_t *)calloc(sc, sizeof(uint32_t));
    uint32_t **cAtts = (uint32_t **)calloc(sc, sizeof(uint32_t *));
    uint32_t *dsAtts = (uint32_t *)malloc(sizeof(uint32_t) * sc);

    if ((!ac || (fmts && samps && lops && slops)) && cCounts && cAtts && dsAtts) {
        for (uint32_t i = 0; i < ac; i++) {
            fmts[i] = ci->pAttachments[i].format;
            samps[i] = ci->pAttachments[i].samples;
            lops[i] = ci->pAttachments[i].loadOp;
            slops[i] = ci->pAttachments[i].stencilLoadOp;
        }
        bool ok = true;
        for (uint32_t s = 0; s < sc; s++) {
            const VkSubpassDescription2 *sp = &ci->pSubpasses[s];
            cCounts[s] = sp->colorAttachmentCount;
            if (sp->colorAttachmentCount > 0 && sp->pColorAttachments) {
                cAtts[s] = (uint32_t *)malloc(sizeof(uint32_t) * sp->colorAttachmentCount);
                if (!cAtts[s]) { ok = false; break; }
                for (uint32_t c = 0; c < sp->colorAttachmentCount; c++) {
                    cAtts[s][c] = sp->pColorAttachments[c].attachment;
                }
            }
            dsAtts[s] = sp->pDepthStencilAttachment ? sp->pDepthStencilAttachment->attachment : VK_ATTACHMENT_UNUSED;
        }
        if (ok) {
            wa_record_rp(dev, rp, ac, fmts, samps, lops, slops, sc, cCounts,
                         (const uint32_t *const *)cAtts, dsAtts);
        }
    }

    if (cAtts) {
        for (uint32_t s = 0; s < sc; s++) free(cAtts[s]);
    }
    free(fmts); free(samps); free(lops); free(slops);
    free(cCounts); free(cAtts); free(dsAtts);
}

static bool wa_defer_destroy_handle(VkDevice dev, uint64_t handle, WaHoldType type);

static VKAPI_ATTR void VKAPI_CALL wa_DestroyRenderPass(VkDevice dev, VkRenderPass rp, const VkAllocationCallbacks *a) {
    wa_load_procs(dev);
    if (rp && __atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaRpRec *removed = NULL;
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)rp);
        pthread_mutex_lock(&g_waResLock);
        WaRpRec **pp = &g_waRps[b];
        while (*pp) {
            if ((*pp)->rp == rp) {
                removed = *pp;
                *pp = removed->next;
                __atomic_sub_fetch(&g_waRiskRpCount, 1, __ATOMIC_RELEASE);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_waResLock);
        if (removed) {
            for (uint32_t s = 0; s < removed->subpassCount; s++) {
                if (removed->subpasses[s].dummyPipe && r_DestroyPipeline) {
                    r_DestroyPipeline(dev, removed->subpasses[s].dummyPipe, NULL);
                }
            }
            free(removed->subpasses);
            free(removed);
        }
    }
    if (rp && wa_defer_destroy_handle(dev, (uint64_t)(uintptr_t)rp, WA_HOLD_RP)) {
        return;
    }
    if (r_DestroyRenderPass) r_DestroyRenderPass(dev, rp, a);
}

void wa_on_create_image(VkDevice dev, VkSampleCountFlagBits samples, VkImage img) {
    if (!img) return;
    WaImgRec *n = (WaImgRec *)malloc(sizeof(WaImgRec));
    if (!n) return;
    n->dev = dev;
    n->img = img;
    n->samples = samples ? samples : VK_SAMPLE_COUNT_1_BIT;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_waResLock);
    n->next = g_waImgs[b];
    g_waImgs[b] = n;
    pthread_mutex_unlock(&g_waResLock);
}

void wa_on_destroy_image(VkImage img) {
    if (!img) return;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_waResLock);
    WaImgRec **pp = &g_waImgs[b];
    while (*pp) {
        if ((*pp)->img == img) {
            WaImgRec *t = *pp; *pp = t->next; free(t); break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_waResLock);
}

void wa_on_create_image_view(VkDevice dev, VkImage img, VkFormat realFormat, VkImageView view) {
    if (!view) return;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    uint32_t ib = wa_bucket((uint64_t)(uintptr_t)img);
    uint32_t vb = wa_bucket((uint64_t)(uintptr_t)view);
    WaViewRec *n = (WaViewRec *)malloc(sizeof(WaViewRec));
    if (!n) return;
    pthread_mutex_lock(&g_waResLock);
    for (WaImgRec *ir = g_waImgs[ib]; ir; ir = ir->next) {
        if (ir->img == img) { samples = ir->samples; break; }
    }
    n->dev = dev;
    n->view = view;
    n->format = realFormat;
    n->samples = samples;
    n->next = g_waViews[vb];
    g_waViews[vb] = n;
    pthread_mutex_unlock(&g_waResLock);
}

static VKAPI_ATTR void VKAPI_CALL wa_DestroyImageView(VkDevice dev, VkImageView view, const VkAllocationCallbacks *a) {
    wa_load_procs(dev);
    if (view) {
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)view);
        pthread_mutex_lock(&g_waResLock);
        WaViewRec **pp = &g_waViews[b];
        while (*pp) {
            if ((*pp)->view == view) {
                WaViewRec *t = *pp; *pp = t->next; free(t); break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    if (r_DestroyImageView) r_DestroyImageView(dev, view, a);
}

static bool wa_lookup_view(VkImageView view, VkFormat *outFmt, VkSampleCountFlagBits *outSamples) {
    if (!view) return false;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)view);
    bool found = false;
    pthread_mutex_lock(&g_waResLock);
    for (WaViewRec *v = g_waViews[b]; v; v = v->next) {
        if (v->view == view) {
            if (outFmt) *outFmt = v->format;
            if (outSamples) *outSamples = v->samples;
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);
    return found;
}

static WaMemRec *wa_find_mem_locked(VkDeviceMemory mem) {
    if (!mem) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)mem);
    for (WaMemRec *m = g_waMems[b]; m; m = m->next) {
        if (m->mem == mem) return m;
    }
    return NULL;
}

static WaBufRec *wa_find_buf_locked(VkBuffer buf) {
    if (!buf) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) return r;
    }
    return NULL;
}

static const uint8_t *wa_resolve_direct_map_locked(const WaBufRec *b, VkDeviceSize off, VkDeviceSize len) {
    if (!b || !b->mem || len == 0) return NULL;
    if (off > b->size || len > b->size - off) return NULL;
    WaMemRec *m = wa_find_mem_locked(b->mem);
    if (!m || !m->mappedPtr) return NULL;
    if (b->memOffset > UINT64_MAX - off) return NULL;
    VkDeviceSize reqStart = b->memOffset + off;
    if (reqStart > UINT64_MAX - len) return NULL;
    VkDeviceSize reqEnd = reqStart + len;
    if (m->mapOffset > UINT64_MAX - m->mapSize) return NULL;
    VkDeviceSize mapEnd = m->mapOffset + m->mapSize;
    if (reqStart < m->mapOffset || reqEnd > mapEnd) return NULL;
    return (const uint8_t *)m->mappedPtr + (reqStart - m->mapOffset);
}

static const uint8_t *wa_resolve_buf_cpu_locked(const WaBufRec *b, VkDeviceSize off, VkDeviceSize len) {
    if (!b || b->gpuWritten || len == 0) return NULL;
    if (off > b->size || len > b->size - off) return NULL;
    if (b->preferShadow && b->hasShadowValid && b->shadow && off + len <= b->shadowSize) {
        return b->shadow + off;
    }
    const uint8_t *direct = wa_resolve_direct_map_locked(b, off, len);
    if (direct) return direct;
    if (b->hasShadowValid && b->shadow && off + len <= b->shadowSize) {
        return b->shadow + off;
    }
    return NULL;
}

static bool wa_ensure_buf_shadow_locked(WaBufRec *b) {
    if (!b || b->size == 0 || b->size > WA_MAX_IND_SHADOW_BYTES) return false;
    if (b->shadow && b->shadowSize == b->size) return true;
    uint8_t *buf = (uint8_t *)calloc(1, (size_t)b->size);
    if (!buf) return false;
    /* Pre-seed from currently mapped memory if available so partial copies preserve other bytes */
    const uint8_t *direct = wa_resolve_direct_map_locked(b, 0, b->size);
    if (direct) memcpy(buf, direct, (size_t)b->size);
    free(b->shadow);
    b->shadow = buf;
    b->shadowSize = b->size;
    return true;
}

void wa_on_create_buffer(VkDevice dev, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer buf) {
    if (!buf) return;
    WaBufRec *n = (WaBufRec *)calloc(1, sizeof(WaBufRec));
    if (!n) return;
    n->dev = dev;
    n->buf = buf;
    n->size = size;
    n->usage = usage;
    n->isIndirect = (usage & VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) != 0;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    pthread_mutex_lock(&g_waResLock);
    n->next = g_waBufs[b];
    g_waBufs[b] = n;
    if (n->isIndirect) __atomic_add_fetch(&g_waIndirectBufCount, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_waResLock);
}

static VKAPI_ATTR void VKAPI_CALL wa_DestroyBuffer(VkDevice dev, VkBuffer buf, const VkAllocationCallbacks *a) {
    wa_load_procs(dev);
    if (buf) {
        uint8_t *oldShadow = NULL;
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
        pthread_mutex_lock(&g_waResLock);
        WaBufRec **pp = &g_waBufs[b];
        while (*pp) {
            if ((*pp)->buf == buf) {
                WaBufRec *t = *pp;
                *pp = t->next;
                if (t->isIndirect) {
                    if (t->mem) {
                        WaMemRec *m = wa_find_mem_locked(t->mem);
                        if (m && m->indirectBindCount > 0) m->indirectBindCount--;
                    }
                    __atomic_sub_fetch(&g_waIndirectBufCount, 1, __ATOMIC_RELEASE);
                }
                oldShadow = t->shadow;
                free(t);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_waResLock);
        free(oldShadow);
    }
    if (r_DestroyBuffer) r_DestroyBuffer(dev, buf, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL wa_AllocateMemory(VkDevice dev, const VkMemoryAllocateInfo *ai,
                                                        const VkAllocationCallbacks *a, VkDeviceMemory *out) {
    wa_load_procs(dev);
    if (!r_AllocateMemory) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = r_AllocateMemory(dev, ai, a, out);
    if (r == VK_SUCCESS && ai && out && *out) {
        WaMemRec *m = (WaMemRec *)calloc(1, sizeof(WaMemRec));
        if (m) {
            m->dev = dev;
            m->mem = *out;
            m->size = ai->allocationSize;
            uint32_t b = wa_bucket((uint64_t)(uintptr_t)(*out));
            pthread_mutex_lock(&g_waResLock);
            m->next = g_waMems[b];
            g_waMems[b] = m;
            pthread_mutex_unlock(&g_waResLock);
        }
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL wa_FreeMemory(VkDevice dev, VkDeviceMemory mem, const VkAllocationCallbacks *a) {
    wa_load_procs(dev);
    if (mem) {
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)mem);
        pthread_mutex_lock(&g_waResLock);
        WaMemRec **pp = &g_waMems[b];
        while (*pp) {
            if ((*pp)->mem == mem) {
                WaMemRec *t = *pp;
                *pp = t->next;
                free(t);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    if (r_FreeMemory) r_FreeMemory(dev, mem, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL wa_MapMemory(VkDevice dev, VkDeviceMemory mem, VkDeviceSize offset,
                                                   VkDeviceSize size, VkMemoryMapFlags flags, void **ppData) {
    wa_load_procs(dev);
    if (!r_MapMemory) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = r_MapMemory(dev, mem, offset, size, flags, ppData);
    if (r == VK_SUCCESS && mem && ppData && *ppData) {
        pthread_mutex_lock(&g_waResLock);
        WaMemRec *m = wa_find_mem_locked(mem);
        if (m) {
            m->mappedPtr = *ppData;
            m->mapOffset = offset;
            m->mapSize = (size == VK_WHOLE_SIZE) ? ((m->size >= offset) ? (m->size - offset) : 0) : size;
            if (m->indirectBindCount > 0) {
                for (uint32_t b = 0; b < WA_BUCKETS; b++) {
                    for (WaBufRec *br = g_waBufs[b]; br; br = br->next) {
                        if (br->isIndirect && br->mem == mem) {
                            br->preferShadow = false;
                        }
                    }
                }
            }
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL wa_UnmapMemory(VkDevice dev, VkDeviceMemory mem) {
    wa_load_procs(dev);
    if (mem) {
        pthread_mutex_lock(&g_waResLock);
        WaMemRec *m = wa_find_mem_locked(mem);
        if (m) {
            /* Snapshot any small host-written indirect buffer before unmapping so
             * map->write->unmap->vkCmdDrawIndirect still converts cleanly. */
            if (m->mappedPtr && m->indirectBindCount > 0 &&
                __atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) > 0 &&
                m->mapOffset <= UINT64_MAX - m->mapSize) {
                VkDeviceSize mStart = m->mapOffset;
                VkDeviceSize mEnd = mStart + m->mapSize;
                for (uint32_t b = 0; b < WA_BUCKETS; b++) {
                    for (WaBufRec *br = g_waBufs[b]; br; br = br->next) {
                        if (!br->isIndirect || br->mem != mem || br->gpuWritten || br->preferShadow) continue;
                        if (br->size == 0 || br->size > WA_MAX_IND_SHADOW_BYTES) continue;
                        if (br->memOffset > UINT64_MAX - br->size) continue;
                        VkDeviceSize bStart = br->memOffset;
                        VkDeviceSize bEnd = bStart + br->size;
                        VkDeviceSize ovStart = (bStart > mStart) ? bStart : mStart;
                        VkDeviceSize ovEnd = (bEnd < mEnd) ? bEnd : mEnd;
                        if (ovEnd > ovStart && wa_ensure_buf_shadow_locked(br)) {
                            memcpy(br->shadow + (ovStart - bStart),
                                   (const uint8_t *)m->mappedPtr + (ovStart - mStart),
                                   (size_t)(ovEnd - ovStart));
                            br->hasShadowValid = true;
                        }
                    }
                }
            }
            m->mappedPtr = NULL;
            m->mapOffset = 0;
            m->mapSize = 0;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    if (r_UnmapMemory) r_UnmapMemory(dev, mem);
}

static VKAPI_ATTR VkResult VKAPI_CALL wa_FlushMappedMemoryRanges(VkDevice dev, uint32_t rangeCount,
                                                                  const VkMappedMemoryRange *pRanges) {
    wa_load_procs(dev);
    if (!r_FlushMappedMemoryRanges) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = r_FlushMappedMemoryRanges(dev, rangeCount, pRanges);
    if (r == VK_SUCCESS && rangeCount > 0 && pRanges &&
        __atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_waResLock);
        for (uint32_t i = 0; i < rangeCount; i++) {
            WaMemRec *m = wa_find_mem_locked(pRanges[i].memory);
            if (!m || m->indirectBindCount == 0) continue;
            for (uint32_t b = 0; b < WA_BUCKETS; b++) {
                for (WaBufRec *br = g_waBufs[b]; br; br = br->next) {
                    if (br->isIndirect && br->mem == pRanges[i].memory) {
                        br->preferShadow = false;
                    }
                }
            }
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return r;
}

static void wa_record_bind_buf_mem_locked(VkBuffer buf, VkDeviceMemory mem, VkDeviceSize memOffset) {
    WaBufRec *br = wa_find_buf_locked(buf);
    if (!br) return;
    if (br->isIndirect && br->mem && br->mem != mem) {
        WaMemRec *oldM = wa_find_mem_locked(br->mem);
        if (oldM && oldM->indirectBindCount > 0) oldM->indirectBindCount--;
    }
    if (br->isIndirect && mem && br->mem != mem) {
        WaMemRec *newM = wa_find_mem_locked(mem);
        if (newM) newM->indirectBindCount++;
    }
    br->mem = mem;
    br->memOffset = memOffset;
}

static VKAPI_ATTR VkResult VKAPI_CALL wa_BindBufferMemory(VkDevice dev, VkBuffer buf,
                                                          VkDeviceMemory mem, VkDeviceSize memOffset) {
    wa_load_procs(dev);
    if (!r_BindBufferMemory) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = r_BindBufferMemory(dev, buf, mem, memOffset);
    if (r == VK_SUCCESS && buf && mem) {
        pthread_mutex_lock(&g_waResLock);
        wa_record_bind_buf_mem_locked(buf, mem, memOffset);
        pthread_mutex_unlock(&g_waResLock);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL wa_BindBufferMemory2(VkDevice dev, uint32_t bindInfoCount,
                                                           const VkBindBufferMemoryInfo *pBindInfos) {
    wa_load_procs(dev);
    if (!r_BindBufferMemory2) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = r_BindBufferMemory2(dev, bindInfoCount, pBindInfos);
    if (r == VK_SUCCESS && bindInfoCount > 0 && pBindInfos) {
        pthread_mutex_lock(&g_waResLock);
        for (uint32_t i = 0; i < bindInfoCount; i++) {
            if (pBindInfos[i].buffer && pBindInfos[i].memory) {
                wa_record_bind_buf_mem_locked(pBindInfos[i].buffer, pBindInfos[i].memory,
                                              pBindInfos[i].memoryOffset);
            }
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return r;
}

static void wa_record_ind_copy(VkBuffer srcBuf, VkBuffer dstBuf, uint32_t regionCount,
                               const VkBufferCopy *r1, const VkBufferCopy2 *r2) {
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0) return;
    if (!dstBuf || regionCount == 0 || (!r1 && !r2)) return;

    pthread_mutex_lock(&g_waResLock);
    WaBufRec *dst = wa_find_buf_locked(dstBuf);
    if (!dst || !dst->isIndirect) {
        pthread_mutex_unlock(&g_waResLock);
        return;
    }
    WaBufRec *src = wa_find_buf_locked(srcBuf);
    bool canShadow = (!dst->boundAsStorage && src != NULL &&
                      dst->size > 0 && dst->size <= WA_MAX_IND_SHADOW_BYTES);
    if (canShadow) {
        for (uint32_t i = 0; i < regionCount; i++) {
            VkDeviceSize sOff = r1 ? r1[i].srcOffset : r2[i].srcOffset;
            VkDeviceSize dOff = r1 ? r1[i].dstOffset : r2[i].dstOffset;
            VkDeviceSize sz   = r1 ? r1[i].size      : r2[i].size;
            if (sz == 0) continue;
            if (dOff > dst->size || sz > dst->size - dOff ||
                !wa_resolve_buf_cpu_locked(src, sOff, sz)) {
                canShadow = false;
                break;
            }
        }
    }
    if (canShadow && wa_ensure_buf_shadow_locked(dst)) {
        for (uint32_t i = 0; i < regionCount; i++) {
            VkDeviceSize sOff = r1 ? r1[i].srcOffset : r2[i].srcOffset;
            VkDeviceSize dOff = r1 ? r1[i].dstOffset : r2[i].dstOffset;
            VkDeviceSize sz   = r1 ? r1[i].size      : r2[i].size;
            if (sz == 0) continue;
            const uint8_t *sp = wa_resolve_buf_cpu_locked(src, sOff, sz);
            if (sp) {
                if (src == dst) memmove(dst->shadow + dOff, sp, (size_t)sz);
                else memcpy(dst->shadow + dOff, sp, (size_t)sz);
            }
        }
        dst->preferShadow = true;
        dst->hasShadowValid = true;
        dst->gpuWritten = false;
    } else {
        dst->gpuWritten = true;
        dst->hasShadowValid = false;
    }
    pthread_mutex_unlock(&g_waResLock);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdCopyBuffer(VkCommandBuffer cb, VkBuffer srcBuf, VkBuffer dstBuf,
                                                   uint32_t regionCount, const VkBufferCopy *pRegions) {
    if (!r_CmdCopyBuffer) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (r_CmdCopyBuffer) r_CmdCopyBuffer(cb, srcBuf, dstBuf, regionCount, pRegions);
    wa_record_ind_copy(srcBuf, dstBuf, regionCount, pRegions, NULL);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdCopyBuffer2(VkCommandBuffer cb, const VkCopyBufferInfo2 *pInfo) {
    if (!r_CmdCopyBuffer2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (r_CmdCopyBuffer2) r_CmdCopyBuffer2(cb, pInfo);
    if (pInfo) {
        wa_record_ind_copy(pInfo->srcBuffer, pInfo->dstBuffer, pInfo->regionCount, NULL, pInfo->pRegions);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdUpdateBuffer(VkCommandBuffer cb, VkBuffer dstBuf,
                                                     VkDeviceSize dstOffset, VkDeviceSize dataSize,
                                                     const void *pData) {
    if (!r_CmdUpdateBuffer) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (r_CmdUpdateBuffer) r_CmdUpdateBuffer(cb, dstBuf, dstOffset, dataSize, pData);
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0 || !dstBuf) return;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *dst = wa_find_buf_locked(dstBuf);
    if (dst && dst->isIndirect) {
        if (!dst->boundAsStorage && pData && dataSize > 0 &&
            dst->size <= WA_MAX_IND_SHADOW_BYTES &&
            dstOffset <= dst->size && dataSize <= dst->size - dstOffset &&
            wa_ensure_buf_shadow_locked(dst)) {
            memcpy(dst->shadow + dstOffset, pData, (size_t)dataSize);
            dst->preferShadow = true;
            dst->hasShadowValid = true;
            dst->gpuWritten = false;
        } else {
            dst->gpuWritten = true;
            dst->hasShadowValid = false;
        }
    }
    pthread_mutex_unlock(&g_waResLock);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdFillBuffer(VkCommandBuffer cb, VkBuffer dstBuf,
                                                   VkDeviceSize dstOffset, VkDeviceSize size, uint32_t data) {
    if (!r_CmdFillBuffer) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (r_CmdFillBuffer) r_CmdFillBuffer(cb, dstBuf, dstOffset, size, data);
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0 || !dstBuf) return;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *dst = wa_find_buf_locked(dstBuf);
    if (dst && dst->isIndirect) {
        dst->gpuWritten = true;
        dst->hasShadowValid = false;
    }
    pthread_mutex_unlock(&g_waResLock);
}

void wa_on_write_descriptors(uint32_t writeCount, const VkWriteDescriptorSet *pWrites) {
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0) return;
    if (writeCount == 0 || !pWrites) return;
    bool anyStorage = false;
    for (uint32_t i = 0; i < writeCount; i++) {
        VkDescriptorType dt = pWrites[i].descriptorType;
        if ((dt == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
             dt == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) &&
            pWrites[i].pBufferInfo && pWrites[i].descriptorCount > 0) {
            anyStorage = true;
            break;
        }
    }
    if (!anyStorage) return;
    pthread_mutex_lock(&g_waResLock);
    for (uint32_t i = 0; i < writeCount; i++) {
        VkDescriptorType dt = pWrites[i].descriptorType;
        if ((dt != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER &&
             dt != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) ||
            !pWrites[i].pBufferInfo) continue;
        for (uint32_t j = 0; j < pWrites[i].descriptorCount; j++) {
            VkBuffer buf = pWrites[i].pBufferInfo[j].buffer;
            if (!buf) continue;
            WaBufRec *br = wa_find_buf_locked(buf);
            if (br && br->isIndirect) {
                br->boundAsStorage = true;
                br->gpuWritten = true;
                br->hasShadowValid = false;
            }
        }
    }
    pthread_mutex_unlock(&g_waResLock);
}

static VKAPI_ATTR void VKAPI_CALL wa_UpdateDescriptorSets(VkDevice dev, uint32_t writeCount,
                                                          const VkWriteDescriptorSet *pWrites,
                                                          uint32_t copyCount, const VkCopyDescriptorSet *pCopies) {
    wa_load_procs(dev);
    wa_on_write_descriptors(writeCount, pWrites);
    if (r_UpdateDescriptorSets) r_UpdateDescriptorSets(dev, writeCount, pWrites, copyCount, pCopies);
}

static VKAPI_ATTR VkDeviceAddress VKAPI_CALL wa_GetBufferDeviceAddress(VkDevice dev,
                                                                       const VkBufferDeviceAddressInfo *pInfo) {
    wa_load_procs(dev);
    if (pInfo && pInfo->buffer && __atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_waResLock);
        WaBufRec *br = wa_find_buf_locked(pInfo->buffer);
        if (br && br->isIndirect) {
            br->boundAsStorage = true;
            br->gpuWritten = true;
            br->hasShadowValid = false;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return r_GetBufferDeviceAddress ? r_GetBufferDeviceAddress(dev, pInfo) : 0;
}

static VkDeviceSize wa_lookup_buf_size(VkBuffer buf) {
    if (!buf) return 0;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    VkDeviceSize sz = 0;
    pthread_mutex_lock(&g_waResLock);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) { sz = r->size; break; }
    }
    pthread_mutex_unlock(&g_waResLock);
    return sz;
}

/* =========================================================================
 * Deferred handle hold table & lazy static-stride pipeline specialization
 * ========================================================================= */

static void wa_hold_add_locked(VkDevice dev, uint64_t handle, WaHoldType type) {
    if (!handle) return;
    uint32_t b = wa_bucket(handle ^ ((uint64_t)type * 0x9e3779b97f4a7c15ULL));
    for (WaHoldRec *h = g_waHolds[b]; h; h = h->next) {
        if (h->dev == dev && h->handle == handle && h->type == type) {
            h->refCount++;
            return;
        }
    }
    WaHoldRec *h = (WaHoldRec *)calloc(1, sizeof(WaHoldRec));
    if (!h) return;
    h->dev = dev;
    h->handle = handle;
    h->type = type;
    h->refCount = 1;
    h->next = g_waHolds[b];
    g_waHolds[b] = h;
    __atomic_add_fetch(&g_waHoldCount, 1, __ATOMIC_RELEASE);
}

static bool wa_defer_destroy_handle(VkDevice dev, uint64_t handle, WaHoldType type) {
    if (!handle) return false;
    if (__atomic_load_n(&g_waHoldCount, __ATOMIC_ACQUIRE) == 0) return false;
    uint32_t b = wa_bucket(handle ^ ((uint64_t)type * 0x9e3779b97f4a7c15ULL));
    bool deferred = false;
    pthread_mutex_lock(&g_waResLock);
    for (WaHoldRec *h = g_waHolds[b]; h; h = h->next) {
        if (h->dev == dev && h->handle == handle && h->type == type) {
            if (h->refCount > 0) {
                h->destroyPending = true;
                deferred = true;
            }
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);
    return deferred;
}

bool wa_defer_destroy_shader_module(VkDevice dev, VkShaderModule mod) {
    return wa_defer_destroy_handle(dev, (uint64_t)(uintptr_t)mod, WA_HOLD_MOD);
}

bool wa_defer_destroy_pipeline_layout(VkDevice dev, VkPipelineLayout pl) {
    return wa_defer_destroy_handle(dev, (uint64_t)(uintptr_t)pl, WA_HOLD_PL);
}

typedef struct WaPendingRelease {
    uint64_t handle;
    WaHoldType type;
} WaPendingRelease;

static void wa_hold_release_locked(VkDevice dev, uint64_t handle, WaHoldType type,
                                   WaPendingRelease *outList, uint32_t *outCount, uint32_t maxOut) {
    if (!handle) return;
    uint32_t b = wa_bucket(handle ^ ((uint64_t)type * 0x9e3779b97f4a7c15ULL));
    WaHoldRec **pp = &g_waHolds[b];
    while (*pp) {
        WaHoldRec *h = *pp;
        if (h->dev == dev && h->handle == handle && h->type == type) {
            if (h->refCount > 0) h->refCount--;
            if (h->refCount == 0) {
                bool pend = h->destroyPending;
                *pp = h->next;
                free(h);
                __atomic_sub_fetch(&g_waHoldCount, 1, __ATOMIC_RELEASE);
                if (pend && outList && outCount && *outCount < maxOut) {
                    outList[*outCount].handle = handle;
                    outList[*outCount].type = type;
                    (*outCount)++;
                }
            }
            return;
        }
        pp = &(*pp)->next;
    }
}

static void wa_execute_pending_releases(VkDevice dev, const WaPendingRelease *list, uint32_t count) {
    if (!list || count == 0) return;
    wa_load_procs(dev);
    for (uint32_t i = 0; i < count; i++) {
        switch (list[i].type) {
            case WA_HOLD_MOD:
                if (r_DestroyShaderModule)
                    r_DestroyShaderModule(dev, (VkShaderModule)(uintptr_t)list[i].handle, NULL);
                break;
            case WA_HOLD_PL:
                if (r_DestroyPipelineLayout)
                    r_DestroyPipelineLayout(dev, (VkPipelineLayout)(uintptr_t)list[i].handle, NULL);
                break;
            case WA_HOLD_RP:
                if (r_DestroyRenderPass)
                    r_DestroyRenderPass(dev, (VkRenderPass)(uintptr_t)list[i].handle, NULL);
                break;
        }
    }
}

static void wa_free_dyn_stride_tmpl(WaDynStrideTmpl *t, bool destroyVkObjects, bool releaseHolds) {
    if (!t) return;
    VkDevice dev = t->dev;
    if (destroyVkObjects) {
        wa_load_procs(dev);
        for (WaStrideVariant *v = t->variants; v; ) {
            WaStrideVariant *nx = v->next;
            if (v->pipe && r_DestroyPipeline) r_DestroyPipeline(dev, v->pipe, NULL);
            free(v);
            v = nx;
        }
    } else {
        for (WaStrideVariant *v = t->variants; v; ) {
            WaStrideVariant *nx = v->next;
            free(v);
            v = nx;
        }
    }
    t->variants = NULL;

    if (releaseHolds) {
        WaPendingRelease rels[32];
        uint32_t relCount = 0;
        pthread_mutex_lock(&g_waResLock);
        if (t->stages) {
            for (uint32_t i = 0; i < t->gpci.stageCount; i++) {
                wa_hold_release_locked(dev, (uint64_t)(uintptr_t)t->stages[i].module,
                                       WA_HOLD_MOD, rels, &relCount, 32u);
            }
        }
        wa_hold_release_locked(dev, (uint64_t)(uintptr_t)t->gpci.layout, WA_HOLD_PL, rels, &relCount, 32u);
        wa_hold_release_locked(dev, (uint64_t)(uintptr_t)t->gpci.renderPass, WA_HOLD_RP, rels, &relCount, 32u);
        pthread_mutex_unlock(&g_waResLock);
        wa_execute_pending_releases(dev, rels, relCount);
    }

    if (t->stages) {
        for (uint32_t i = 0; i < t->gpci.stageCount; i++) {
            if (t->stageNames) free(t->stageNames[i]);
            if (t->specEntries) free(t->specEntries[i]);
            if (t->specData) free(t->specData[i]);
            if (t->specInfos) free(t->specInfos[i]);
        }
        free(t->stages);
    }
    free(t->stageNames);
    free(t->specInfos);
    free(t->specEntries);
    free(t->specData);
    free(t->vi);
    free(t->viBindings);
    free(t->viAttrs);
    free(t->viDivCi);
    free(t->viDivs);
    free(t->ia);
    free(t->tess);
    free(t->vp);
    free(t->vpViewports);
    free(t->vpScissors);
    free(t->rs);
    free(t->ms);
    free(t->msSampleMask);
    free(t->ds);
    free(t->cb);
    free(t->cbAttachments);
    free(t->dyn);
    free(t->dynStates);
    free(t->renderingColorFmts);
    pthread_mutex_destroy(&t->lock);
    free(t);
}

static WaDynStrideTmpl *wa_clone_dyn_stride_tmpl(VkDevice dev, const VkGraphicsPipelineCreateInfo *ci) {
    if (!ci || !ci->pStages || ci->stageCount == 0 || !ci->pVertexInputState) return NULL;
    WaDynStrideTmpl *t = (WaDynStrideTmpl *)calloc(1, sizeof(WaDynStrideTmpl));
    if (!t) return NULL;
    t->dev = dev;
    pthread_mutex_init(&t->lock, NULL);

    t->gpci = *ci;
    t->gpci.pNext = NULL;
    t->gpci.flags &= ~(VkPipelineCreateFlags)(VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT |
                                              VK_PIPELINE_CREATE_DERIVATIVE_BIT);
    t->gpci.basePipelineHandle = VK_NULL_HANDLE;
    t->gpci.basePipelineIndex = -1;

    /* Stages */
    uint32_t sc = ci->stageCount;
    t->stages = (VkPipelineShaderStageCreateInfo *)calloc(sc, sizeof(*t->stages));
    t->stageNames = (char **)calloc(sc, sizeof(char *));
    t->specInfos = (VkSpecializationInfo **)calloc(sc, sizeof(VkSpecializationInfo *));
    t->specEntries = (VkSpecializationMapEntry **)calloc(sc, sizeof(VkSpecializationMapEntry *));
    t->specData = (void **)calloc(sc, sizeof(void *));
    if (!t->stages || !t->stageNames || !t->specInfos || !t->specEntries || !t->specData) goto fail;

    for (uint32_t i = 0; i < sc; i++) {
        t->stages[i] = ci->pStages[i];
        t->stages[i].pNext = NULL;
        t->stageNames[i] = strdup(ci->pStages[i].pName ? ci->pStages[i].pName : "main");
        if (!t->stageNames[i]) goto fail;
        t->stages[i].pName = t->stageNames[i];
        const VkSpecializationInfo *si = ci->pStages[i].pSpecializationInfo;
        if (si) {
            t->specInfos[i] = (VkSpecializationInfo *)calloc(1, sizeof(VkSpecializationInfo));
            if (!t->specInfos[i]) goto fail;
            *t->specInfos[i] = *si;
            if (si->mapEntryCount > 0 && si->pMapEntries) {
                size_t esz = sizeof(VkSpecializationMapEntry) * si->mapEntryCount;
                t->specEntries[i] = (VkSpecializationMapEntry *)malloc(esz);
                if (!t->specEntries[i]) goto fail;
                memcpy(t->specEntries[i], si->pMapEntries, esz);
                t->specInfos[i]->pMapEntries = t->specEntries[i];
            } else {
                t->specInfos[i]->pMapEntries = NULL;
            }
            if (si->dataSize > 0 && si->pData) {
                t->specData[i] = malloc(si->dataSize);
                if (!t->specData[i]) goto fail;
                memcpy(t->specData[i], si->pData, si->dataSize);
                t->specInfos[i]->pData = t->specData[i];
            } else {
                t->specInfos[i]->pData = NULL;
            }
            t->stages[i].pSpecializationInfo = t->specInfos[i];
        } else {
            t->stages[i].pSpecializationInfo = NULL;
        }
    }
    t->gpci.pStages = t->stages;

    /* Vertex input */
    t->vi = (VkPipelineVertexInputStateCreateInfo *)calloc(1, sizeof(*t->vi));
    if (!t->vi) goto fail;
    *t->vi = *ci->pVertexInputState;
    t->vi->pNext = NULL;
    if (t->vi->vertexBindingDescriptionCount > 0 && ci->pVertexInputState->pVertexBindingDescriptions) {
        size_t bsz = sizeof(VkVertexInputBindingDescription) * t->vi->vertexBindingDescriptionCount;
        t->viBindings = (VkVertexInputBindingDescription *)malloc(bsz);
        if (!t->viBindings) goto fail;
        memcpy(t->viBindings, ci->pVertexInputState->pVertexBindingDescriptions, bsz);
        t->vi->pVertexBindingDescriptions = t->viBindings;
        for (uint32_t k = 0; k < t->vi->vertexBindingDescriptionCount; k++) {
            if (t->viBindings[k].binding < WA_MAX_VB_SLOTS) {
                t->bindingMask |= (uint16_t)(1u << t->viBindings[k].binding);
            }
        }
    } else {
        t->vi->pVertexBindingDescriptions = NULL;
    }
    if (t->vi->vertexAttributeDescriptionCount > 0 && ci->pVertexInputState->pVertexAttributeDescriptions) {
        size_t asz = sizeof(VkVertexInputAttributeDescription) * t->vi->vertexAttributeDescriptionCount;
        t->viAttrs = (VkVertexInputAttributeDescription *)malloc(asz);
        if (!t->viAttrs) goto fail;
        memcpy(t->viAttrs, ci->pVertexInputState->pVertexAttributeDescriptions, asz);
        t->vi->pVertexAttributeDescriptions = t->viAttrs;
    } else {
        t->vi->pVertexAttributeDescriptions = NULL;
    }
    for (const VkBaseInStructure *b = (const VkBaseInStructure *)ci->pVertexInputState->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT) {
            const VkPipelineVertexInputDivisorStateCreateInfoEXT *dc =
                (const VkPipelineVertexInputDivisorStateCreateInfoEXT *)b;
            t->viDivCi = (VkPipelineVertexInputDivisorStateCreateInfoEXT *)calloc(1, sizeof(*t->viDivCi));
            if (!t->viDivCi) goto fail;
            *t->viDivCi = *dc;
            t->viDivCi->pNext = NULL;
            if (dc->vertexBindingDivisorCount > 0 && dc->pVertexBindingDivisors) {
                size_t dsz = sizeof(VkVertexInputBindingDivisorDescriptionEXT) * dc->vertexBindingDivisorCount;
                t->viDivs = (VkVertexInputBindingDivisorDescriptionEXT *)malloc(dsz);
                if (!t->viDivs) goto fail;
                memcpy(t->viDivs, dc->pVertexBindingDivisors, dsz);
                t->viDivCi->pVertexBindingDivisors = t->viDivs;
            } else {
                t->viDivCi->pVertexBindingDivisors = NULL;
            }
            t->vi->pNext = t->viDivCi;
            break;
        }
    }
    t->gpci.pVertexInputState = t->vi;

    if (ci->pInputAssemblyState) {
        t->ia = (VkPipelineInputAssemblyStateCreateInfo *)malloc(sizeof(*t->ia));
        if (!t->ia) goto fail;
        *t->ia = *ci->pInputAssemblyState;
        t->ia->pNext = NULL;
        t->gpci.pInputAssemblyState = t->ia;
    }
    if (ci->pTessellationState) {
        t->tess = (VkPipelineTessellationStateCreateInfo *)malloc(sizeof(*t->tess));
        if (!t->tess) goto fail;
        *t->tess = *ci->pTessellationState;
        t->tess->pNext = NULL;
        t->gpci.pTessellationState = t->tess;
    }
    if (ci->pViewportState) {
        t->vp = (VkPipelineViewportStateCreateInfo *)malloc(sizeof(*t->vp));
        if (!t->vp) goto fail;
        *t->vp = *ci->pViewportState;
        t->vp->pNext = NULL;
        if (t->vp->viewportCount > 0 && ci->pViewportState->pViewports) {
            size_t sz = sizeof(VkViewport) * t->vp->viewportCount;
            t->vpViewports = (VkViewport *)malloc(sz);
            if (!t->vpViewports) goto fail;
            memcpy(t->vpViewports, ci->pViewportState->pViewports, sz);
            t->vp->pViewports = t->vpViewports;
        } else {
            t->vp->pViewports = NULL;
        }
        if (t->vp->scissorCount > 0 && ci->pViewportState->pScissors) {
            size_t sz = sizeof(VkRect2D) * t->vp->scissorCount;
            t->vpScissors = (VkRect2D *)malloc(sz);
            if (!t->vpScissors) goto fail;
            memcpy(t->vpScissors, ci->pViewportState->pScissors, sz);
            t->vp->pScissors = t->vpScissors;
        } else {
            t->vp->pScissors = NULL;
        }
        t->gpci.pViewportState = t->vp;
    }
    if (ci->pRasterizationState) {
        t->rs = (VkPipelineRasterizationStateCreateInfo *)malloc(sizeof(*t->rs));
        if (!t->rs) goto fail;
        *t->rs = *ci->pRasterizationState;
        t->rs->pNext = NULL;
        t->gpci.pRasterizationState = t->rs;
    }
    if (ci->pMultisampleState) {
        t->ms = (VkPipelineMultisampleStateCreateInfo *)malloc(sizeof(*t->ms));
        if (!t->ms) goto fail;
        *t->ms = *ci->pMultisampleState;
        t->ms->pNext = NULL;
        if (ci->pMultisampleState->pSampleMask) {
            uint32_t words = ((uint32_t)t->ms->rasterizationSamples + 31u) / 32u;
            if (words == 0) words = 1u;
            t->msSampleMask = (VkSampleMask *)malloc(sizeof(VkSampleMask) * words);
            if (!t->msSampleMask) goto fail;
            memcpy(t->msSampleMask, ci->pMultisampleState->pSampleMask, sizeof(VkSampleMask) * words);
            t->ms->pSampleMask = t->msSampleMask;
        }
        t->gpci.pMultisampleState = t->ms;
    }
    if (ci->pDepthStencilState) {
        t->ds = (VkPipelineDepthStencilStateCreateInfo *)malloc(sizeof(*t->ds));
        if (!t->ds) goto fail;
        *t->ds = *ci->pDepthStencilState;
        t->ds->pNext = NULL;
        t->gpci.pDepthStencilState = t->ds;
    }
    if (ci->pColorBlendState) {
        t->cb = (VkPipelineColorBlendStateCreateInfo *)malloc(sizeof(*t->cb));
        if (!t->cb) goto fail;
        *t->cb = *ci->pColorBlendState;
        t->cb->pNext = NULL;
        if (t->cb->attachmentCount > 0 && ci->pColorBlendState->pAttachments) {
            size_t sz = sizeof(VkPipelineColorBlendAttachmentState) * t->cb->attachmentCount;
            t->cbAttachments = (VkPipelineColorBlendAttachmentState *)malloc(sz);
            if (!t->cbAttachments) goto fail;
            memcpy(t->cbAttachments, ci->pColorBlendState->pAttachments, sz);
            t->cb->pAttachments = t->cbAttachments;
        } else {
            t->cb->pAttachments = NULL;
        }
        t->gpci.pColorBlendState = t->cb;
    }
    if (ci->pDynamicState && ci->pDynamicState->pDynamicStates && ci->pDynamicState->dynamicStateCount > 0) {
        uint32_t dc = ci->pDynamicState->dynamicStateCount;
        t->dynStates = (VkDynamicState *)malloc(sizeof(VkDynamicState) * dc);
        if (!t->dynStates) goto fail;
        uint32_t keep = 0;
        for (uint32_t d = 0; d < dc; d++) {
            VkDynamicState ds = ci->pDynamicState->pDynamicStates[d];
            if (ds == VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) continue;
            t->dynStates[keep++] = ds;
        }
        if (keep > 0) {
            t->dyn = (VkPipelineDynamicStateCreateInfo *)malloc(sizeof(*t->dyn));
            if (!t->dyn) goto fail;
            *t->dyn = *ci->pDynamicState;
            t->dyn->pNext = NULL;
            t->dyn->dynamicStateCount = keep;
            t->dyn->pDynamicStates = t->dynStates;
            t->gpci.pDynamicState = t->dyn;
        } else {
            t->gpci.pDynamicState = NULL;
        }
    } else {
        t->gpci.pDynamicState = NULL;
    }

    for (const VkBaseInStructure *b = (const VkBaseInStructure *)ci->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) {
            const VkPipelineRenderingCreateInfo *rc = (const VkPipelineRenderingCreateInfo *)b;
            t->hasRenderingInfo = true;
            t->renderingInfo = *rc;
            t->renderingInfo.pNext = NULL;
            t->renderingInfo.depthAttachmentFormat = m13_subst_vk_format(rc->depthAttachmentFormat);
            t->renderingInfo.stencilAttachmentFormat = m13_subst_vk_format(rc->stencilAttachmentFormat);
            if (rc->colorAttachmentCount > 0 && rc->pColorAttachmentFormats) {
                t->renderingColorFmts = (VkFormat *)malloc(sizeof(VkFormat) * rc->colorAttachmentCount);
                if (!t->renderingColorFmts) goto fail;
                for (uint32_t f = 0; f < rc->colorAttachmentCount; f++) {
                    t->renderingColorFmts[f] = m13_subst_vk_format(rc->pColorAttachmentFormats[f]);
                }
                t->renderingInfo.pColorAttachmentFormats = t->renderingColorFmts;
            } else {
                t->renderingInfo.pColorAttachmentFormats = NULL;
            }
            t->gpci.pNext = &t->renderingInfo;
            break;
        }
    }

    return t;
fail:
    wa_free_dyn_stride_tmpl(t, false, false);
    return NULL;
}

static VkPipeline wa_get_or_create_stride_variant(WaDynStrideTmpl *t, uint16_t mask,
                                                  const uint32_t strides[WA_MAX_VB_SLOTS]) {
    if (!t || !r_CreateGraphicsPipelines) return VK_NULL_HANDLE;
    uint16_t effMask = (uint16_t)(mask & t->bindingMask);
    if (effMask == 0) return VK_NULL_HANDLE;

    pthread_mutex_lock(&t->lock);
    for (WaStrideVariant *v = t->variants; v; v = v->next) {
        if (v->validMask != effMask) continue;
        bool eq = true;
        for (uint32_t s = 0; s < WA_MAX_VB_SLOTS; s++) {
            if ((effMask & (1u << s)) && v->strides[s] != strides[s]) { eq = false; break; }
        }
        if (eq) {
            VkPipeline p = v->pipe;
            pthread_mutex_unlock(&t->lock);
            return p;
        }
    }

    if (t->variantCount >= WA_MAX_STRIDE_VARIANTS) {
        pthread_mutex_unlock(&t->lock);
        return VK_NULL_HANDLE;
    }

    uint32_t bdCount = t->vi->vertexBindingDescriptionCount;
    VkVertexInputBindingDescription bdsStack[WA_MAX_VB_SLOTS];
    VkVertexInputBindingDescription *bds = (bdCount <= WA_MAX_VB_SLOTS)
        ? bdsStack : (VkVertexInputBindingDescription *)malloc(sizeof(*bds) * bdCount);
    if (!bds) {
        pthread_mutex_unlock(&t->lock);
        return VK_NULL_HANDLE;
    }
    memcpy(bds, t->viBindings, sizeof(*bds) * bdCount);
    for (uint32_t k = 0; k < bdCount; k++) {
        uint32_t slot = bds[k].binding;
        if (slot < WA_MAX_VB_SLOTS && (effMask & (1u << slot))) {
            bds[k].stride = strides[slot];
        }
    }

    VkPipelineVertexInputStateCreateInfo localVi = *t->vi;
    localVi.pVertexBindingDescriptions = bds;
    VkGraphicsPipelineCreateInfo localGpci = t->gpci;
    localGpci.pVertexInputState = &localVi;

    VkPipeline variant = VK_NULL_HANDLE;
    VkResult r = r_CreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &localGpci, NULL, &variant);
    if (bds != bdsStack) free(bds);

    if (r == VK_SUCCESS && variant != VK_NULL_HANDLE) {
        WaStrideVariant *node = (WaStrideVariant *)calloc(1, sizeof(*node));
        if (node) {
            node->validMask = effMask;
            for (uint32_t s = 0; s < WA_MAX_VB_SLOTS; s++) {
                node->strides[s] = (effMask & (1u << s)) ? strides[s] : 0u;
            }
            node->pipe = variant;
            node->next = t->variants;
            t->variants = node;
            t->variantCount++;
        } else if (r_DestroyPipeline) {
            r_DestroyPipeline(t->dev, variant, NULL);
            variant = VK_NULL_HANDLE;
        }
    }
    pthread_mutex_unlock(&t->lock);
    return variant;
}

void wa_on_create_graphics_pipelines(VkDevice dev, uint32_t count,
                                     const VkGraphicsPipelineCreateInfo *cis,
                                     const VkPipeline *pipes) {
    if (!cis || !pipes || count == 0) return;
    for (uint32_t i = 0; i < count; i++) {
        if (!pipes[i]) continue;
        bool hasGs = false, hasTs = false;
        if (cis[i].pStages) {
            for (uint32_t s = 0; s < cis[i].stageCount; s++) {
                VkShaderStageFlagBits st = cis[i].pStages[s].stage;
                if (st == VK_SHADER_STAGE_GEOMETRY_BIT) hasGs = true;
                if (st == VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT ||
                    st == VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT) hasTs = true;
            }
        }
        bool hasGsNoTs = hasGs && !hasTs;
        bool rasterDiscardStatic = (cis[i].pRasterizationState &&
                                    cis[i].pRasterizationState->rasterizerDiscardEnable == VK_TRUE);
        bool dynRasterDiscard = false;
        bool dynStride = false;
        bool dynScissor = false;
        bool dynViewport = false;
        if (cis[i].pDynamicState && cis[i].pDynamicState->pDynamicStates) {
            for (uint32_t d = 0; d < cis[i].pDynamicState->dynamicStateCount; d++) {
                VkDynamicState ds = cis[i].pDynamicState->pDynamicStates[d];
                if (ds == VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE) dynRasterDiscard = true;
                if (ds == VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) dynStride = true;
                if (ds == VK_DYNAMIC_STATE_SCISSOR || ds == VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT) dynScissor = true;
                if (ds == VK_DYNAMIC_STATE_VIEWPORT || ds == VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT) dynViewport = true;
            }
        }

        WaPipeRec *rec = (WaPipeRec *)calloc(1, sizeof(WaPipeRec));
        if (!rec) continue;
        rec->dev = dev;
        rec->pipe = pipes[i];
        rec->hasGs = hasGs;
        rec->hasGsNoTs = hasGsNoTs;
        rec->rasterDiscardStatic = rasterDiscardStatic;
        rec->dynRasterDiscard = dynRasterDiscard;
        rec->dynStride = dynStride;
        if (cis[i].pVertexInputState && cis[i].pVertexInputState->pVertexBindingDescriptions) {
            for (uint32_t k = 0; k < cis[i].pVertexInputState->vertexBindingDescriptionCount; k++) {
                const VkVertexInputBindingDescription *bd = &cis[i].pVertexInputState->pVertexBindingDescriptions[k];
                if (bd->binding < WA_MAX_VB_SLOTS) {
                    rec->staticStrides[bd->binding] = bd->stride;
                }
            }
        }
        if (cis[i].pViewportState) {
            if (!dynScissor && cis[i].pViewportState->scissorCount > 0 &&
                cis[i].pViewportState->scissorCount <= 16u && cis[i].pViewportState->pScissors) {
                rec->hasStaticScissor = true;
                rec->staticScissorCount = cis[i].pViewportState->scissorCount;
                memcpy(rec->staticScissors, cis[i].pViewportState->pScissors,
                       sizeof(VkRect2D) * rec->staticScissorCount);
            }
            if (!dynViewport && cis[i].pViewportState->viewportCount > 0 &&
                cis[i].pViewportState->viewportCount <= 16u && cis[i].pViewportState->pViewports) {
                rec->hasStaticViewport = true;
                rec->staticViewportCount = cis[i].pViewportState->viewportCount;
                memcpy(rec->staticViewports, cis[i].pViewportState->pViewports,
                       sizeof(VkViewport) * rec->staticViewportCount);
            }
        }

        /* Bug 4d: vendor dynamic stride emitter (0x3065a8) writes strides[attr2bind[i]] to both
         * Position Shader (0x5280+i*0x40) and Varying Shader (0x6280+i*0x40) HW attribute slots,
         * corrupting vertex fetch whenever TBDR split assigns different bindings to slot i. */
        if (dynStride && wa_dyn_stride_fix_enabled() &&
            cis[i].pVertexInputState && cis[i].pVertexInputState->vertexBindingDescriptionCount >= 2u) {
            rec->dynStrideTmpl = wa_clone_dyn_stride_tmpl(dev, &cis[i]);
        }

        uint32_t b = wa_bucket((uint64_t)(uintptr_t)pipes[i]);
        pthread_mutex_lock(&g_waResLock);
        if (rec->dynStrideTmpl) {
            WaDynStrideTmpl *t = rec->dynStrideTmpl;
            for (uint32_t s = 0; s < t->gpci.stageCount; s++) {
                wa_hold_add_locked(dev, (uint64_t)(uintptr_t)t->stages[s].module, WA_HOLD_MOD);
            }
            wa_hold_add_locked(dev, (uint64_t)(uintptr_t)t->gpci.layout, WA_HOLD_PL);
            wa_hold_add_locked(dev, (uint64_t)(uintptr_t)t->gpci.renderPass, WA_HOLD_RP);
            __atomic_add_fetch(&g_waDynStridePipeCount, 1, __ATOMIC_RELEASE);
        }
        rec->next = g_waPipes[b];
        g_waPipes[b] = rec;
        if (hasGs) __atomic_add_fetch(&g_waGsPipeCount, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_waResLock);
    }
}

void wa_on_destroy_pipeline(VkPipeline pipe) {
    if (!pipe) return;
    WaDynStrideTmpl *deadTmpl = NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)pipe);
    pthread_mutex_lock(&g_waResLock);
    WaPipeRec **pp = &g_waPipes[b];
    while (*pp) {
        if ((*pp)->pipe == pipe) {
            WaPipeRec *t = *pp;
            *pp = t->next;
            if (t->hasGs) __atomic_sub_fetch(&g_waGsPipeCount, 1, __ATOMIC_RELEASE);
            if (t->dynStrideTmpl) {
                deadTmpl = t->dynStrideTmpl;
                __atomic_sub_fetch(&g_waDynStridePipeCount, 1, __ATOMIC_RELEASE);
            }
            free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_waResLock);
    if (deadTmpl) {
        wa_free_dyn_stride_tmpl(deadTmpl, true, true);
    }
}

/* =========================================================================
 * Command buffer lifecycle hooks
 * ========================================================================= */

void wa_on_allocate_cbs(VkDevice dev, VkCommandPool pool, const VkCommandBuffer *cbs, uint32_t count) {
    wa_load_procs(dev);
    if (!cbs || count == 0) return;
    pthread_rwlock_wrlock(&g_waCbMapLock);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)cbs[i]);
        WaCb *found = NULL;
        for (WaCb *p = g_waCbs[b]; p; p = p->next) {
            if (p->cb == cbs[i]) { found = p; break; }
        }
        if (found) {
            wa_reset_cb_state(found);
            found->dev = dev;
            found->pool = pool;
        } else {
            WaCb *c = (WaCb *)calloc(1, sizeof(WaCb));
            if (c) {
                c->cb = cbs[i];
                c->dev = dev;
                c->pool = pool;
                c->next = g_waCbs[b];
                g_waCbs[b] = c;
            }
        }
    }
    pthread_rwlock_unlock(&g_waCbMapLock);
}

void wa_on_free_cbs(VkDevice dev, const VkCommandBuffer *cbs, uint32_t count) {
    (void)dev;
    if (!cbs || count == 0) return;
    pthread_rwlock_wrlock(&g_waCbMapLock);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)cbs[i]);
        WaCb **pp = &g_waCbs[b];
        while (*pp) {
            if ((*pp)->cb == cbs[i]) {
                WaCb *t = *pp;
                *pp = t->next;
                wa_clear_cb_rp_risk(t);
                wa_clear_cb_rp_suspend(t);
                free(t);
                break;
            }
            pp = &(*pp)->next;
        }
    }
    pthread_rwlock_unlock(&g_waCbMapLock);
}

void wa_on_begin_cb(VkCommandBuffer cb, VkCommandBufferUsageFlags flags) {
    WaCb *c = wa_find_cb(cb);
    if (c) {
        wa_reset_cb_state(c);
        c->beginFlags = flags;
    }
}

void wa_on_reset_command_pool(VkDevice dev, VkCommandPool pool) {
    pthread_rwlock_rdlock(&g_waCbMapLock);
    for (uint32_t b = 0; b < WA_BUCKETS; b++) {
        for (WaCb *p = g_waCbs[b]; p; p = p->next) {
            if (p->dev == dev && p->pool == pool) wa_reset_cb_state(p);
        }
    }
    pthread_rwlock_unlock(&g_waCbMapLock);
}

void wa_on_destroy_command_pool(VkDevice dev, VkCommandPool pool) {
    pthread_rwlock_wrlock(&g_waCbMapLock);
    for (uint32_t b = 0; b < WA_BUCKETS; b++) {
        WaCb **pp = &g_waCbs[b];
        while (*pp) {
            if ((*pp)->dev == dev && (*pp)->pool == pool) {
                WaCb *t = *pp;
                *pp = t->next;
                wa_clear_cb_rp_risk(t);
                wa_clear_cb_rp_suspend(t);
                free(t);
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    pthread_rwlock_unlock(&g_waCbMapLock);
}

void wa_on_destroy_device(VkDevice dev) {
    wa_load_procs(dev);

    pthread_rwlock_wrlock(&g_waCbMapLock);
    for (uint32_t b = 0; b < WA_BUCKETS; b++) {
        WaCb **pp = &g_waCbs[b];
        while (*pp) {
            if ((*pp)->dev == dev) {
                WaCb *t = *pp;
                *pp = t->next;
                wa_clear_cb_rp_risk(t);
                wa_clear_cb_rp_suspend(t);
                free(t);
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    pthread_rwlock_unlock(&g_waCbMapLock);

    WaRpRec *deadRps = NULL;
    WaDevState *deadDev = NULL;
    WaPipeRec *deadDynPipes = NULL;
    WaHoldRec *deadHolds = NULL;
    pthread_mutex_lock(&g_waResLock);
    for (uint32_t b = 0; b < WA_BUCKETS; b++) {
        WaRpRec **rpp = &g_waRps[b];
        while (*rpp) {
            if ((*rpp)->dev == dev) {
                WaRpRec *t = *rpp; *rpp = t->next;
                t->next = deadRps; deadRps = t;
                __atomic_sub_fetch(&g_waRiskRpCount, 1, __ATOMIC_RELEASE);
            } else rpp = &(*rpp)->next;
        }
        WaImgRec **ipp = &g_waImgs[b];
        while (*ipp) {
            if ((*ipp)->dev == dev) { WaImgRec *t = *ipp; *ipp = t->next; free(t); }
            else ipp = &(*ipp)->next;
        }
        WaViewRec **vpp = &g_waViews[b];
        while (*vpp) {
            if ((*vpp)->dev == dev) { WaViewRec *t = *vpp; *vpp = t->next; free(t); }
            else vpp = &(*vpp)->next;
        }
        WaBufRec **bpp = &g_waBufs[b];
        while (*bpp) {
            if ((*bpp)->dev == dev) {
                WaBufRec *t = *bpp; *bpp = t->next;
                if (t->isIndirect) __atomic_sub_fetch(&g_waIndirectBufCount, 1, __ATOMIC_RELEASE);
                free(t->shadow);
                free(t);
            } else bpp = &(*bpp)->next;
        }
        WaMemRec **mpp = &g_waMems[b];
        while (*mpp) {
            if ((*mpp)->dev == dev) { WaMemRec *t = *mpp; *mpp = t->next; free(t); }
            else mpp = &(*mpp)->next;
        }
        WaPipeRec **ppp = &g_waPipes[b];
        while (*ppp) {
            if ((*ppp)->dev == dev) {
                WaPipeRec *t = *ppp; *ppp = t->next;
                if (t->hasGs) __atomic_sub_fetch(&g_waGsPipeCount, 1, __ATOMIC_RELEASE);
                if (t->dynStrideTmpl) {
                    __atomic_sub_fetch(&g_waDynStridePipeCount, 1, __ATOMIC_RELEASE);
                    t->next = deadDynPipes;
                    deadDynPipes = t;
                } else {
                    free(t);
                }
            } else ppp = &(*ppp)->next;
        }
        WaHoldRec **hpp = &g_waHolds[b];
        while (*hpp) {
            if ((*hpp)->dev == dev) {
                WaHoldRec *t = *hpp; *hpp = t->next;
                __atomic_sub_fetch(&g_waHoldCount, 1, __ATOMIC_RELEASE);
                t->next = deadHolds;
                deadHolds = t;
            } else hpp = &(*hpp)->next;
        }
    }
    WaDevState **dp = &g_waDevs;
    while (*dp) {
        if ((*dp)->dev == dev) { deadDev = *dp; *dp = deadDev->next; break; }
        dp = &(*dp)->next;
    }
    pthread_mutex_unlock(&g_waResLock);

    while (deadDynPipes) {
        WaPipeRec *nx = deadDynPipes->next;
        wa_free_dyn_stride_tmpl(deadDynPipes->dynStrideTmpl, true, false);
        free(deadDynPipes);
        deadDynPipes = nx;
    }
    while (deadHolds) {
        WaHoldRec *nx = deadHolds->next;
        if (deadHolds->destroyPending) {
            WaPendingRelease pr = { deadHolds->handle, deadHolds->type };
            wa_execute_pending_releases(dev, &pr, 1u);
        }
        free(deadHolds);
        deadHolds = nx;
    }

    while (deadRps) {
        WaRpRec *nx = deadRps->next;
        for (uint32_t s = 0; s < deadRps->subpassCount; s++) {
            if (deadRps->subpasses[s].dummyPipe && r_DestroyPipeline) {
                r_DestroyPipeline(dev, deadRps->subpasses[s].dummyPipe, NULL);
            }
        }
        free(deadRps->subpasses);
        free(deadRps);
        deadRps = nx;
    }

    if (deadDev) {
        for (WaDynPipeEntry *e = deadDev->dynPipes; e; ) {
            WaDynPipeEntry *nx = e->next;
            if (e->pipe && r_DestroyPipeline) r_DestroyPipeline(dev, e->pipe, NULL);
            free(e);
            e = nx;
        }
        if (deadDev->dummyPl && r_DestroyPipelineLayout) r_DestroyPipelineLayout(dev, deadDev->dummyPl, NULL);
        if (deadDev->dummyVsMod && r_DestroyShaderModule) r_DestroyShaderModule(dev, deadDev->dummyVsMod, NULL);
        pthread_mutex_destroy(&deadDev->pipeLock);
        free(deadDev);
    }
}

/* =========================================================================
 * Bug 1: Offscreen VS-only dummy draw for >= 9 LOAD surfaces + 0 draws
 * ========================================================================= */

static bool wa_ensure_dummy_base(WaDevState *ds) {
    if (ds->dummyVsMod && ds->dummyPl) return true;
    wa_load_procs(ds->dev);
    if (!r_CreateShaderModule || !r_CreatePipelineLayout || !r_CreateGraphicsPipelines) return false;
    if (!ds->dummyVsMod) {
        VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        smci.codeSize = sizeof(kWaDummyVsSpv);
        smci.pCode = kWaDummyVsSpv;
        if (r_CreateShaderModule(ds->dev, &smci, NULL, &ds->dummyVsMod) != VK_SUCCESS) return false;
    }
    if (!ds->dummyPl) {
        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        if (r_CreatePipelineLayout(ds->dev, &plci, NULL, &ds->dummyPl) != VK_SUCCESS) return false;
    }
    return true;
}

static VkPipeline wa_build_dummy_pipe(WaDevState *ds, VkRenderPass rp, uint32_t subpass,
                                      uint32_t colorAttachmentCount,
                                      VkSampleCountFlagBits samples,
                                      const WaDynKey *dynKey) {
    if (!wa_ensure_dummy_base(ds)) return VK_NULL_HANDLE;

    VkPipelineShaderStageCreateInfo stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    stage.module = ds->dummyVsMod;
    stage.pName = "main";

    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    rs.rasterizerDiscardEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = samples ? samples : VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo dsCi = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };

    VkPipelineColorBlendAttachmentState blendsStack[WA_MAX_DYN_COLORS];
    VkPipelineColorBlendAttachmentState *blends = blendsStack;
    if (colorAttachmentCount > WA_MAX_DYN_COLORS) {
        blends = (VkPipelineColorBlendAttachmentState *)calloc(colorAttachmentCount, sizeof(*blends));
        if (!blends) return VK_NULL_HANDLE;
    } else {
        memset(blendsStack, 0, sizeof(blendsStack));
    }

    VkPipelineColorBlendStateCreateInfo cbCi = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cbCi.attachmentCount = colorAttachmentCount;
    cbCi.pAttachments = colorAttachmentCount ? blends : NULL;

    /* Core Vulkan 1.0 dynamic states only -> never disturbs app's core dynamic states */
    static const VkDynamicState kDynStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_LINE_WIDTH,
        VK_DYNAMIC_STATE_DEPTH_BIAS,
        VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_DEPTH_BOUNDS,
        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
        VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
        VK_DYNAMIC_STATE_STENCIL_REFERENCE,
    };
    VkPipelineDynamicStateCreateInfo dyn = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dyn.dynamicStateCount = (uint32_t)(sizeof(kDynStates) / sizeof(kDynStates[0]));
    dyn.pDynamicStates = kDynStates;

    VkPipelineRenderingCreateInfo prci = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    VkGraphicsPipelineCreateInfo gpci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gpci.stageCount = 1;
    gpci.pStages = &stage;
    gpci.pVertexInputState = &vi;
    gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vp;
    gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms;
    gpci.pDepthStencilState = &dsCi;
    gpci.pColorBlendState = &cbCi;
    gpci.pDynamicState = &dyn;
    gpci.layout = ds->dummyPl;
    gpci.renderPass = rp;
    gpci.subpass = subpass;

    if (dynKey) {
        prci.viewMask = dynKey->viewMask;
        prci.colorAttachmentCount = dynKey->colorCount;
        prci.pColorAttachmentFormats = dynKey->colorCount ? dynKey->colorFmts : NULL;
        prci.depthAttachmentFormat = dynKey->depthFmt;
        prci.stencilAttachmentFormat = dynKey->stencilFmt;
        gpci.pNext = &prci;
        gpci.renderPass = VK_NULL_HANDLE;
        gpci.subpass = 0;
    }

    VkPipeline pipe = VK_NULL_HANDLE;
    VkResult r = r_CreateGraphicsPipelines(ds->dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe);
    if (blends != blendsStack) free(blends);
    return (r == VK_SUCCESS) ? pipe : VK_NULL_HANDLE;
}

static VkPipeline wa_get_rp_dummy_pipe(VkDevice dev, VkRenderPass rp, uint32_t subpass) {
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)rp);
    VkPipeline cached = VK_NULL_HANDLE;
    uint32_t colorCount = 0;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    bool valid = false;
    WaDevState *ds = NULL;

    pthread_mutex_lock(&g_waResLock);
    ds = wa_get_dev_locked(dev, true);
    for (WaRpRec *r = g_waRps[b]; r; r = r->next) {
        if (r->rp == rp && subpass < r->subpassCount) {
            cached = r->subpasses[subpass].dummyPipe;
            colorCount = r->subpasses[subpass].colorAttachmentCount;
            samples = r->subpasses[subpass].samples;
            valid = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);

    if (!valid || !ds) return VK_NULL_HANDLE;
    if (cached) return cached;

    pthread_mutex_lock(&ds->pipeLock);
    VkPipeline created = wa_build_dummy_pipe(ds, rp, subpass, colorCount, samples, NULL);
    pthread_mutex_unlock(&ds->pipeLock);
    if (!created) return VK_NULL_HANDLE;

    VkPipeline ret = created;
    bool destroyDup = false;
    pthread_mutex_lock(&g_waResLock);
    bool stored = false;
    for (WaRpRec *r = g_waRps[b]; r; r = r->next) {
        if (r->rp == rp && subpass < r->subpassCount) {
            if (r->subpasses[subpass].dummyPipe) {
                ret = r->subpasses[subpass].dummyPipe;
                destroyDup = true;
            } else {
                r->subpasses[subpass].dummyPipe = created;
            }
            stored = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);
    if ((destroyDup || !stored) && r_DestroyPipeline) {
        r_DestroyPipeline(dev, created, NULL);
        if (!stored) ret = VK_NULL_HANDLE;
    }
    return ret;
}

static bool wa_dyn_key_eq(const WaDynKey *a, const WaDynKey *b) {
    if (a->viewMask != b->viewMask || a->colorCount != b->colorCount ||
        a->samples != b->samples || a->depthFmt != b->depthFmt ||
        a->stencilFmt != b->stencilFmt) return false;
    if (a->colorCount > 0 &&
        memcmp(a->colorFmts, b->colorFmts, sizeof(VkFormat) * a->colorCount) != 0) return false;
    return true;
}

static VkPipeline wa_get_dyn_dummy_pipe(VkDevice dev, const WaDynKey *key) {
    pthread_mutex_lock(&g_waResLock);
    WaDevState *ds = wa_get_dev_locked(dev, true);
    pthread_mutex_unlock(&g_waResLock);
    if (!ds) return VK_NULL_HANDLE;

    pthread_mutex_lock(&ds->pipeLock);
    for (WaDynPipeEntry *e = ds->dynPipes; e; e = e->next) {
        if (wa_dyn_key_eq(&e->key, key)) {
            VkPipeline p = e->pipe;
            pthread_mutex_unlock(&ds->pipeLock);
            return p;
        }
    }
    VkPipeline p = wa_build_dummy_pipe(ds, VK_NULL_HANDLE, 0, key->colorCount, key->samples, key);
    if (p) {
        WaDynPipeEntry *e = (WaDynPipeEntry *)calloc(1, sizeof(WaDynPipeEntry));
        if (e) {
            e->key = *key;
            e->pipe = p;
            e->next = ds->dynPipes;
            ds->dynPipes = e;
            ds->dynPipeCount++;
        }
    }
    pthread_mutex_unlock(&ds->pipeLock);
    return p;
}

/* Forward decl for restoring VB2 dynamic strides after dummy pipeline bind */
static void wa_reapply_vb2_state(WaCb *c);

static bool wa_emit_empty_rp_dummy_draw(WaCb *c) {
    if (!c || !c->rpNeedDummy || c->rpHasDraw || !wa_empty_rp_fix_enabled()) return false;
    VkDevice dev = c->dev ? c->dev : wa_any_dev();
    if (!dev) return false;
    wa_load_procs(dev);
    if (!r_CmdBindPipeline || !r_CmdDraw) return false;

    VkPipeline dummyPipe = c->rpIsDynamic
        ? wa_get_dyn_dummy_pipe(dev, &c->dynKey)
        : wa_get_rp_dummy_pipe(dev, c->curRp, c->curSubpass);
    if (!dummyPipe) return false;

    r_CmdBindPipeline(c->cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dummyPipe);
    if (!c->hasViewport && r_CmdSetViewport) {
        VkViewport vp = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
        r_CmdSetViewport(c->cb, 0, 1, &vp);
    }
    if (!c->hasScissor && r_CmdSetScissor) {
        VkRect2D sc = { { 0, 0 }, { 1, 1 } };
        r_CmdSetScissor(c->cb, 0, 1, &sc);
    }
    r_CmdDraw(c->cb, 3, 1, 0, 0);
    __sync_fetch_and_add(&g_m13_stats[19], 1);
    return true;
}

static void wa_restore_state_after_dummy(WaCb *c, bool insideRenderPass) {
    if (!c) return;
    if (c->curGfxPipe && r_CmdBindPipeline) {
        /* Outside RP: always safe to restore prior pipeline.
         * Inside RP (before NextSubpass): only restore if bound in this subpass. */
        if (!insideRenderPass || c->curGfxPipeBoundInSubpass) {
            r_CmdBindPipeline(c->cb, VK_PIPELINE_BIND_POINT_GRAPHICS, c->curGfxPipe);
            c->curBoundHwPipe = c->curGfxPipe;
        }
    }
    if (c->vbHasStrideMask != 0 || c->vbHasSizeMask != 0) {
        wa_reapply_vb2_state(c);
    }
    if (c->dynRasterDiscardSet && c->dynRasterDiscardVal && r_CmdSetRasterizerDiscardEnable) {
        r_CmdSetRasterizerDiscardEnable(c->cb, VK_TRUE);
    }
}

static void wa_enter_rp_subpass(WaCb *c, VkRenderPass rp, uint32_t subpass, VkSubpassContents contents) {
    if (!c) return;
    wa_clear_cb_rp_risk(c);
    c->inRp = true;
    c->rpIsDynamic = false;
    c->curRp = rp;
    c->curSubpass = subpass;
    c->rpHasDraw = false;
    c->curGfxPipeBoundInSubpass = false;

    if (contents != VK_SUBPASS_CONTENTS_INLINE) return;
    if (__atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) == 0) return;

    bool needDummy = false;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)rp);
    pthread_mutex_lock(&g_waResLock);
    for (WaRpRec *r = g_waRps[b]; r; r = r->next) {
        if (r->rp == rp && subpass < r->subpassCount) {
            needDummy = r->subpasses[subpass].needDummy;
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);

    if (needDummy) {
        c->rpNeedDummy = true;
        __atomic_add_fetch(&g_waActiveRiskRpCount, 1, __ATOMIC_RELEASE);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRenderPass(VkCommandBuffer cb,
                                                        const VkRenderPassBeginInfo *bi,
                                                        VkSubpassContents contents) {
    if (!r_CmdBeginRenderPass) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (r_CmdBeginRenderPass) r_CmdBeginRenderPass(cb, bi, contents);
    if (bi && __atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) wa_enter_rp_subpass(c, bi->renderPass, 0, contents);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRenderPass2(VkCommandBuffer cb,
                                                         const VkRenderPassBeginInfo *bi,
                                                         const VkSubpassBeginInfo *sbi) {
    if (!r_CmdBeginRenderPass2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (r_CmdBeginRenderPass2) r_CmdBeginRenderPass2(cb, bi, sbi);
    if (bi && __atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) wa_enter_rp_subpass(c, bi->renderPass, 0, sbi ? sbi->contents : VK_SUBPASS_CONTENTS_INLINE);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdNextSubpass(VkCommandBuffer cb, VkSubpassContents contents) {
    if (!r_CmdNextSubpass) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = NULL;
    bool didDummy = false;
    if (__atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0 ||
        __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) {
            didDummy = wa_emit_empty_rp_dummy_draw(c);
            wa_clear_cb_rp_risk(c);
        }
        if (didDummy) wa_restore_state_after_dummy(c, true);
    }
    if (r_CmdNextSubpass) r_CmdNextSubpass(cb, contents);
    if (c && c->inRp && !c->rpIsDynamic) {
        wa_enter_rp_subpass(c, c->curRp, c->curSubpass + 1u, contents);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdNextSubpass2(VkCommandBuffer cb,
                                                     const VkSubpassBeginInfo *sbi,
                                                     const VkSubpassEndInfo *sei) {
    if (!r_CmdNextSubpass2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = NULL;
    bool didDummy = false;
    if (__atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0 ||
        __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) {
            didDummy = wa_emit_empty_rp_dummy_draw(c);
            wa_clear_cb_rp_risk(c);
        }
        if (didDummy) wa_restore_state_after_dummy(c, true);
    }
    if (r_CmdNextSubpass2) r_CmdNextSubpass2(cb, sbi, sei);
    if (c && c->inRp && !c->rpIsDynamic) {
        wa_enter_rp_subpass(c, c->curRp, c->curSubpass + 1u,
                            sbi ? sbi->contents : VK_SUBPASS_CONTENTS_INLINE);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdEndRenderPass(VkCommandBuffer cb) {
    if (!r_CmdEndRenderPass) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = NULL;
    bool didDummy = false;
    if (__atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0 ||
        __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) {
            didDummy = wa_emit_empty_rp_dummy_draw(c);
            wa_clear_cb_rp_risk(c);
        }
    }
    if (r_CmdEndRenderPass) r_CmdEndRenderPass(cb);
    if (c) {
        c->inRp = false;
        c->curRp = VK_NULL_HANDLE;
        if (didDummy) wa_restore_state_after_dummy(c, false);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdEndRenderPass2(VkCommandBuffer cb, const VkSubpassEndInfo *sei) {
    if (!r_CmdEndRenderPass2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = NULL;
    bool didDummy = false;
    if (__atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0 ||
        __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) {
            didDummy = wa_emit_empty_rp_dummy_draw(c);
            wa_clear_cb_rp_risk(c);
        }
    }
    if (r_CmdEndRenderPass2) r_CmdEndRenderPass2(cb, sei);
    if (c) {
        c->inRp = false;
        c->curRp = VK_NULL_HANDLE;
        if (didDummy) wa_restore_state_after_dummy(c, false);
    }
}

/* =========================================================================
 * Bug 5 + Bug 1 (Dynamic Rendering): vkCmdBeginRendering / vkCmdEndRendering
 * ========================================================================= */

static bool wa_layout_is_color_ro(VkImageLayout l) {
    return l == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL;
}

static bool wa_layout_is_depth_ro(VkImageLayout l) {
    return l == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_STENCIL_ATTACHMENT_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL;
}

static bool wa_layout_is_stencil_ro(VkImageLayout l) {
    return l == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_STENCIL_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_STENCIL_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
           l == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL;
}

static void wa_adjust_suspend_att(VkRenderingAttachmentInfo *a,
                                  bool isSuspending, bool isResuming, bool isRo) {
    if (!a || a->imageView == VK_NULL_HANDLE) return;
    if (isResuming) {
        a->loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    }
    if (isSuspending) {
        a->resolveMode = VK_RESOLVE_MODE_NONE;
        a->resolveImageView = VK_NULL_HANDLE;
        a->resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (!isRo && a->storeOp != VK_ATTACHMENT_STORE_OP_NONE) {
            a->storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRendering(VkCommandBuffer cb,
                                                       const VkRenderingInfo *pRenderingInfo) {
    if (!r_CmdBeginRendering) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!pRenderingInfo) {
        if (r_CmdBeginRendering) r_CmdBeginRendering(cb, pRenderingInfo);
        return;
    }

    /* Bug 5: stack-local copies without mutating caller const memory */
    VkRenderingInfo localRi = *pRenderingInfo;
    VkRenderingAttachmentInfo localColorsStack[16];
    VkRenderingAttachmentInfo *localColorsHeap = NULL;
    VkRenderingAttachmentInfo localDepth;
    VkRenderingAttachmentInfo localStencil;
    const VkRenderingAttachmentInfo *d = localRi.pDepthAttachment;
    const VkRenderingAttachmentInfo *s = localRi.pStencilAttachment;

    /* Bug 5b: NULL imageView in pDepthAttachment causes vendor to mark the entire
     * D/S attachment as UNUSED and silently drop a valid pStencilAttachment. */
    if (d && d->imageView == VK_NULL_HANDLE) {
        localRi.pDepthAttachment = NULL;
        d = NULL;
    }
    if (s && s->imageView == VK_NULL_HANDLE) {
        localRi.pStencilAttachment = NULL;
        s = NULL;
    }

    /* Bug 5d: Partial depth/stencil binding on a combined D/S view causes vendor
     * to wipe the unbound aspect to 0 on store. Synthesize LOAD+STORE on the
     * unbound aspect so its contents are preserved across the pass. */
    if (d && !s) {
        VkFormat dFmt = VK_FORMAT_UNDEFINED;
        if (wa_lookup_view(d->imageView, &dFmt, NULL) && wa_fmt_has_stencil(dFmt)) {
            localStencil = *d;
            localStencil.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            localStencil.storeOp = wa_layout_is_stencil_ro(d->imageLayout)
                ? VK_ATTACHMENT_STORE_OP_NONE : VK_ATTACHMENT_STORE_OP_STORE;
            localStencil.resolveMode = VK_RESOLVE_MODE_NONE;
            localStencil.resolveImageView = VK_NULL_HANDLE;
            localStencil.resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            localRi.pStencilAttachment = &localStencil;
            s = &localStencil;
        }
    } else if (s && !d) {
        VkFormat sFmt = VK_FORMAT_UNDEFINED;
        if (wa_lookup_view(s->imageView, &sFmt, NULL) && wa_fmt_has_depth(sFmt)) {
            localDepth = *s;
            localDepth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            localDepth.storeOp = wa_layout_is_depth_ro(s->imageLayout)
                ? VK_ATTACHMENT_STORE_OP_NONE : VK_ATTACHMENT_STORE_OP_STORE;
            localDepth.resolveMode = VK_RESOLVE_MODE_NONE;
            localDepth.resolveImageView = VK_NULL_HANDLE;
            localDepth.resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            localRi.pDepthAttachment = &localDepth;
            d = &localDepth;
        }
    }

    /* Bug 5e: Vendor SUSPENDING/RESUMING with LOAD_OP_LOAD corrupts partial
     * hardware tiles outside an unaligned renderArea to (0,0,0,0) (0x395760
     * skips preload/clear setup on RESUMING and corrupts partial-tile state).
     * Split suspended/resumed dynamic rendering into independent normal passes
     * (STORE on suspend + barrier at EndRendering, LOAD on resume). */
    bool splitSuspending = false;
    if (wa_suspend_split_enabled() &&
        (localRi.flags & (VK_RENDERING_SUSPENDING_BIT | VK_RENDERING_RESUMING_BIT))) {
        bool isSuspending = (localRi.flags & VK_RENDERING_SUSPENDING_BIT) != 0;
        bool isResuming   = (localRi.flags & VK_RENDERING_RESUMING_BIT) != 0;
        localRi.flags &= ~(VkRenderingFlags)(VK_RENDERING_SUSPENDING_BIT | VK_RENDERING_RESUMING_BIT);
        splitSuspending = isSuspending;

        if (localRi.colorAttachmentCount > 0 && localRi.pColorAttachments) {
            VkRenderingAttachmentInfo *cols = localColorsStack;
            if (localRi.colorAttachmentCount > 16u) {
                localColorsHeap = (VkRenderingAttachmentInfo *)malloc(
                    sizeof(VkRenderingAttachmentInfo) * localRi.colorAttachmentCount);
                cols = localColorsHeap;
            }
            if (cols) {
                memcpy(cols, localRi.pColorAttachments,
                       sizeof(VkRenderingAttachmentInfo) * localRi.colorAttachmentCount);
                for (uint32_t i = 0; i < localRi.colorAttachmentCount; i++) {
                    wa_adjust_suspend_att(&cols[i], isSuspending, isResuming,
                                          wa_layout_is_color_ro(cols[i].imageLayout));
                }
                localRi.pColorAttachments = cols;
            }
        }
        if (d) {
            if (d != &localDepth) localDepth = *d;
            wa_adjust_suspend_att(&localDepth, isSuspending, isResuming,
                                  wa_layout_is_depth_ro(localDepth.imageLayout));
            localRi.pDepthAttachment = &localDepth;
            d = &localDepth;
        }
        if (s) {
            if (s != &localStencil) localStencil = *s;
            wa_adjust_suspend_att(&localStencil, isSuspending, isResuming,
                                  wa_layout_is_stencil_ro(localStencil.imageLayout));
            localRi.pStencilAttachment = &localStencil;
            s = &localStencil;
        }
    }

    /* Bug 5a & 5c: when both depth & stencil attachments are active, vendor reads
     * all 16 bytes of clearValue and resolveMode/resolveImageView solely from pDepth. */
    if (d && s) {
        if (d != &localDepth) localDepth = *d;
        localDepth.clearValue.depthStencil.stencil = s->clearValue.depthStencil.stencil;
        if (localDepth.resolveMode == VK_RESOLVE_MODE_NONE && s->resolveMode != VK_RESOLVE_MODE_NONE) {
            localDepth.resolveMode = s->resolveMode;
            localDepth.resolveImageView = s->resolveImageView;
            localDepth.resolveImageLayout = s->resolveImageLayout;
        }
        localRi.pDepthAttachment = &localDepth;
        d = &localDepth;
    }

    if (r_CmdBeginRendering) r_CmdBeginRendering(cb, &localRi);

    if (splitSuspending) {
        WaCb *sc = wa_find_cb(cb);
        if (sc) {
            wa_clear_cb_rp_suspend(sc);
            sc->rpWasSuspending = true;
            __atomic_add_fetch(&g_waActiveSuspendRpCount, 1, __ATOMIC_RELEASE);
        }
    }

    /* Bug 1 check for Dynamic Rendering (zero-lock fast exit when max possible LOADs < 9) */
    if (localRi.flags & VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT) {
        free(localColorsHeap);
        return;
    }

    uint32_t colorLoads = 0;
    for (uint32_t i = 0; i < localRi.colorAttachmentCount; i++) {
        if (localRi.pColorAttachments &&
            localRi.pColorAttachments[i].imageView != VK_NULL_HANDLE &&
            localRi.pColorAttachments[i].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) {
            colorLoads++;
        }
    }
    bool dLoad = (d != NULL && d->loadOp == VK_ATTACHMENT_LOAD_OP_LOAD);
    bool sLoad = (s != NULL && s->loadOp == VK_ATTACHMENT_LOAD_OP_LOAD);
    if (colorLoads + (dLoad ? 1u : 0u) + (sLoad ? 1u : 0u) < 9u) {
        free(localColorsHeap);
        return;
    }

    WaCb *c = wa_find_cb(cb);
    if (!c) {
        free(localColorsHeap);
        return;
    }
    wa_clear_cb_rp_risk(c);
    c->inRp = true;
    c->rpIsDynamic = true;
    c->rpHasDraw = false;
    c->curGfxPipeBoundInSubpass = false;

    VkFormat dFmt = VK_FORMAT_UNDEFINED, sFmt = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    bool samplesSet = false;
    if (d) {
        VkSampleCountFlagBits dsSamp = VK_SAMPLE_COUNT_1_BIT;
        if (wa_lookup_view(d->imageView, &dFmt, &dsSamp) && !samplesSet) {
            samples = dsSamp; samplesSet = true;
        }
    }
    if (s) {
        VkSampleCountFlagBits ssSamp = VK_SAMPLE_COUNT_1_BIT;
        if (wa_lookup_view(s->imageView, &sFmt, &ssSamp) && !samplesSet) {
            samples = ssSamp; samplesSet = true;
        }
    }
    VkFormat dsFmt = (dFmt != VK_FORMAT_UNDEFINED) ? dFmt : sFmt;
    uint32_t dsPlanes = wa_ds_load_planes(dsFmt, dLoad, sLoad);

    if (colorLoads + dsPlanes >= 9u && localRi.colorAttachmentCount <= WA_MAX_DYN_COLORS) {
        memset(&c->dynKey, 0, sizeof(c->dynKey));
        c->dynKey.viewMask = localRi.viewMask;
        c->dynKey.colorCount = localRi.colorAttachmentCount;
        c->dynKey.depthFmt = dFmt;
        c->dynKey.stencilFmt = sFmt;
        for (uint32_t i = 0; i < localRi.colorAttachmentCount; i++) {
            VkImageView iv = localRi.pColorAttachments ? localRi.pColorAttachments[i].imageView : VK_NULL_HANDLE;
            VkFormat cf = VK_FORMAT_UNDEFINED;
            VkSampleCountFlagBits cs = VK_SAMPLE_COUNT_1_BIT;
            if (iv != VK_NULL_HANDLE && wa_lookup_view(iv, &cf, &cs)) {
                c->dynKey.colorFmts[i] = cf;
                if (!samplesSet) { samples = cs; samplesSet = true; }
            } else {
                c->dynKey.colorFmts[i] = VK_FORMAT_UNDEFINED;
            }
        }
        c->dynKey.samples = samples ? samples : VK_SAMPLE_COUNT_1_BIT;
        c->rpNeedDummy = true;
        __atomic_add_fetch(&g_waActiveRiskRpCount, 1, __ATOMIC_RELEASE);
    }
    free(localColorsHeap);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdEndRendering(VkCommandBuffer cb) {
    if (!r_CmdEndRendering) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = NULL;
    bool didDummy = false;
    bool wasSuspending = false;
    if (__atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0 ||
        __atomic_load_n(&g_waActiveSuspendRpCount, __ATOMIC_ACQUIRE) > 0) {
        c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) {
            didDummy = wa_emit_empty_rp_dummy_draw(c);
            wa_clear_cb_rp_risk(c);
        }
        if (c && c->rpWasSuspending) {
            wasSuspending = true;
            wa_clear_cb_rp_suspend(c);
        }
    }
    if (r_CmdEndRendering) r_CmdEndRendering(cb);
    if (wasSuspending) {
        if (!r_CmdPipelineBarrier) { VkDevice d = (c && c->dev) ? c->dev : wa_any_dev(); if (d) wa_load_procs(d); }
        if (r_CmdPipelineBarrier) {
            VkMemoryBarrier mb = {
                VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
            };
            r_CmdPipelineBarrier(cb,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0, 1, &mb, 0, NULL, 0, NULL);
        }
    }
    if (c) {
        c->inRp = false;
        c->rpIsDynamic = false;
        if (didDummy) wa_restore_state_after_dummy(c, false);
    }
}

/* =========================================================================
 * Draw / Clear / Pipeline / Dynamic State hooks (Bug 1 + Bug 2 + Bug 4)
 * ========================================================================= */

static bool wa_cb_is_raster_discarded(const WaCb *c) {
    if (!c) return false;
    if (c->curPipeDynRasterDiscard) return c->dynRasterDiscardSet && c->dynRasterDiscardVal;
    return c->curPipeRasterDiscardStatic;
}

void wa_on_bind_pipeline(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline pipe) {
    if (bp != VK_PIPELINE_BIND_POINT_GRAPHICS) return;
    WaCb *c = wa_find_cb(cb);
    if (!c) return;
    bool sameHwPipe = (pipe != VK_NULL_HANDLE && c->curGfxPipe == pipe && c->curBoundHwPipe == pipe);
    bool wasDirtyScissor = c->dirtyStaticScissor;
    bool wasDirtyViewport = c->dirtyStaticViewport;
    c->curGfxPipe = pipe;
    c->curBoundHwPipe = pipe;
    c->dirtyStaticScissor = false;
    c->dirtyStaticViewport = false;
    if (c->inRp) c->curGfxPipeBoundInSubpass = true;
    c->curPipeHasGs = false;
    c->curPipeIsGsNoTs = false;
    c->curPipeRasterDiscardStatic = false;
    c->curPipeDynRasterDiscard = false;
    c->curPipeDynStride = false;
    c->curPipeHasDynStrideTmpl = false;
    memset(c->curPipeStaticStrides, 0, sizeof(c->curPipeStaticStrides));

    if (!pipe) return;
    bool hasStaticScissor = false;
    uint32_t staticScissorCount = 0;
    VkRect2D staticScissors[16];
    bool hasStaticViewport = false;
    uint32_t staticViewportCount = 0;
    VkViewport staticViewports[16];

    uint32_t b = wa_bucket((uint64_t)(uintptr_t)pipe);
    pthread_mutex_lock(&g_waResLock);
    for (WaPipeRec *r = g_waPipes[b]; r; r = r->next) {
        if (r->pipe == pipe) {
            c->curPipeHasGs = r->hasGs;
            c->curPipeIsGsNoTs = r->hasGsNoTs;
            c->curPipeRasterDiscardStatic = r->rasterDiscardStatic;
            c->curPipeDynRasterDiscard = r->dynRasterDiscard;
            c->curPipeDynStride = r->dynStride;
            c->curPipeHasDynStrideTmpl = (r->dynStrideTmpl != NULL);
            memcpy(c->curPipeStaticStrides, r->staticStrides, sizeof(c->curPipeStaticStrides));
            if (sameHwPipe) {
                if (wasDirtyScissor && r->hasStaticScissor && r->staticScissorCount <= 16u) {
                    hasStaticScissor = true;
                    staticScissorCount = r->staticScissorCount;
                    memcpy(staticScissors, r->staticScissors, sizeof(VkRect2D) * staticScissorCount);
                }
                if (wasDirtyViewport && r->hasStaticViewport && r->staticViewportCount <= 16u) {
                    hasStaticViewport = true;
                    staticViewportCount = r->staticViewportCount;
                    memcpy(staticViewports, r->staticViewports, sizeof(VkViewport) * staticViewportCount);
                }
            }
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);

    /* Vendor vkCmdBindPipeline (0xe86c4) early-returns when binding the same pipeline twice,
     * leaving static scissor/viewport overwritten by an intervening vkCmdSetScissor/Viewport. */
    if (hasStaticScissor) {
        if (!r_CmdSetScissor) { VkDevice d = c->dev ? c->dev : wa_any_dev(); if (d) wa_load_procs(d); }
        if (r_CmdSetScissor) r_CmdSetScissor(cb, 0, staticScissorCount, staticScissors);
    }
    if (hasStaticViewport) {
        if (!r_CmdSetViewport) { VkDevice d = c->dev ? c->dev : wa_any_dev(); if (d) wa_load_procs(d); }
        if (r_CmdSetViewport) r_CmdSetViewport(cb, 0, staticViewportCount, staticViewports);
    }

    /* Binding a pipeline without dynamic vertex stride disturbs dynamic stride state
     * (and vendor 0x3056a8 overwrites cmdBuf+0x1954 with the pipeline's static strides). */
    if (!c->curPipeDynStride) {
        c->vbHasStrideMask = 0;
    }
}

void wa_prepare_draw(VkCommandBuffer cb) {
    if (__atomic_load_n(&g_waDynStridePipeCount, __ATOMIC_ACQUIRE) == 0) return;
    WaCb *c = wa_find_cb(cb);
    if (!c || !c->curPipeHasDynStrideTmpl || !c->curGfxPipe || c->vbHasStrideMask == 0) return;

    WaDynStrideTmpl *tmpl = NULL;
    uint16_t bindingMask = 0;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)c->curGfxPipe);
    pthread_mutex_lock(&g_waResLock);
    for (WaPipeRec *r = g_waPipes[b]; r; r = r->next) {
        if (r->pipe == c->curGfxPipe) {
            tmpl = r->dynStrideTmpl;
            if (tmpl) bindingMask = tmpl->bindingMask;
            break;
        }
    }
    pthread_mutex_unlock(&g_waResLock);
    if (!tmpl || !bindingMask) return;

    uint16_t effMask = (uint16_t)(c->vbHasStrideMask & bindingMask);
    if (effMask == 0) return;

    /* Check whether all active bindings share the exact same stride (native path is safe then) */
    uint32_t strides32[WA_MAX_VB_SLOTS] = {0};
    bool firstSet = false;
    uint32_t firstStride = 0;
    bool allEqual = true;
    for (uint32_t s = 0; s < WA_MAX_VB_SLOTS; s++) {
        if (effMask & (1u << s)) {
            strides32[s] = (uint32_t)c->vbStrides[s];
            if (!firstSet) { firstStride = strides32[s]; firstSet = true; }
            else if (strides32[s] != firstStride) allEqual = false;
        }
    }

    VkDevice dev = c->dev ? c->dev : wa_any_dev();
    if (dev) wa_load_procs(dev);
    if (!r_CmdBindPipeline) return;

    if (allEqual && effMask == bindingMask) {
        if (c->curBoundHwPipe != c->curGfxPipe) {
            r_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, c->curGfxPipe);
            c->curBoundHwPipe = c->curGfxPipe;
        }
        return;
    }

    VkPipeline variant = wa_get_or_create_stride_variant(tmpl, effMask, strides32);
    if (variant != VK_NULL_HANDLE && c->curBoundHwPipe != variant) {
        r_CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, variant);
        c->curBoundHwPipe = variant;
    }
}

void wa_on_draw(VkCommandBuffer cb, bool nonEmpty) {
    if (!nonEmpty || __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) == 0) return;
    WaCb *c = wa_find_cb(cb);
    if (c && c->rpNeedDummy && !c->rpHasDraw && !wa_cb_is_raster_discarded(c)) {
        c->rpHasDraw = true;
    }
}

static bool wa_try_emit_gs_indirect_as_direct(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                                              uint32_t drawCount, uint32_t stride, bool indexed) {
    if (drawCount == 0 || drawCount > WA_MAX_IND_DIRECT_DRAWS) return false;
    const VkDeviceSize cmdSize = indexed ? sizeof(VkDrawIndexedIndirectCommand) : sizeof(VkDrawIndirectCommand);
    if (drawCount > 1 && stride < cmdSize) return false;
    if (indexed ? !r_CmdDrawIndexed : !r_CmdDraw) return false;

    VkDeviceSize totalBytes = cmdSize;
    if (drawCount > 1) {
        uint64_t span = (uint64_t)(drawCount - 1u) * (uint64_t)stride;
        if (span > UINT64_MAX - cmdSize) return false;
        totalBytes = (VkDeviceSize)(span + cmdSize);
    }
    if (offset > UINT64_MAX - totalBytes) return false;

    VkDrawIndexedIndirectCommand stackIdx[256];
    VkDrawIndirectCommand stackDir[256];
    VkDrawIndexedIndirectCommand *idxCmds = stackIdx;
    VkDrawIndirectCommand *dirCmds = stackDir;
    void *heapCmds = NULL;

    if (drawCount > 256u) {
        heapCmds = malloc((size_t)drawCount * (size_t)cmdSize);
        if (!heapCmds) return false;
        idxCmds = (VkDrawIndexedIndirectCommand *)heapCmds;
        dirCmds = (VkDrawIndirectCommand *)heapCmds;
    }

    bool copied = false;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *br = wa_find_buf_locked(buffer);
    const uint8_t *src = wa_resolve_buf_cpu_locked(br, offset, totalBytes);
    if (src) {
        if (drawCount == 1u || stride == cmdSize) {
            memcpy(indexed ? (void *)idxCmds : (void *)dirCmds, src, (size_t)drawCount * (size_t)cmdSize);
        } else if (indexed) {
            for (uint32_t i = 0; i < drawCount; i++) {
                memcpy(&idxCmds[i], src + (size_t)i * (size_t)stride, sizeof(VkDrawIndexedIndirectCommand));
            }
        } else {
            for (uint32_t i = 0; i < drawCount; i++) {
                memcpy(&dirCmds[i], src + (size_t)i * (size_t)stride, sizeof(VkDrawIndirectCommand));
            }
        }
        copied = true;
    } else {
        static int g_loggedFallback = 0;
        if (!__atomic_exchange_n(&g_loggedFallback, 1, __ATOMIC_RELAXED)) {
            WaMemRec *m = (br && br->mem) ? wa_find_mem_locked(br->mem) : NULL;
            char msg[256];
            int n = snprintf(msg, sizeof(msg),
                "[m13-wa] GS indirect->direct fallback: buf=%p found=%d usage=0x%x mapped=%d shadow=%d/%d gpuW=%d ssbo=%d off=%llu bytes=%llu bsz=%llu\n",
                (void *)buffer, br != NULL, br ? br->usage : 0u,
                (m && m->mappedPtr) ? 1 : 0,
                br ? (int)br->preferShadow : 0, br ? (int)br->hasShadowValid : 0,
                br ? (int)br->gpuWritten : 0, br ? (int)br->boundAsStorage : 0,
                (unsigned long long)offset, (unsigned long long)totalBytes,
                (unsigned long long)(br ? br->size : 0));
            if (n > 0) (void)write(2, msg, (size_t)n);
        }
    }
    pthread_mutex_unlock(&g_waResLock);

    if (!copied) {
        free(heapCmds);
        return false;
    }

    static int g_loggedActive = 0;
    if (!__atomic_exchange_n(&g_loggedActive, 1, __ATOMIC_RELAXED)) {
        const char msg[] = "[m13-wa] GS indirect->direct conversion active (host-written indirect buffer)\n";
        (void)write(2, msg, sizeof(msg) - 1);
    }

    bool emittedAny = false;
    if (indexed) {
        for (uint32_t i = 0; i < drawCount; i++) {
            const VkDrawIndexedIndirectCommand *cmd = &idxCmds[i];
            if (cmd->indexCount == 0 || cmd->instanceCount == 0) continue;
            r_CmdDrawIndexed(cb, cmd->indexCount, cmd->instanceCount,
                             cmd->firstIndex, cmd->vertexOffset, cmd->firstInstance);
            emittedAny = true;
        }
    } else {
        for (uint32_t i = 0; i < drawCount; i++) {
            const VkDrawIndirectCommand *cmd = &dirCmds[i];
            if (cmd->vertexCount == 0 || cmd->instanceCount == 0) continue;
            r_CmdDraw(cb, cmd->vertexCount, cmd->instanceCount,
                      cmd->firstVertex, cmd->firstInstance);
            emittedAny = true;
        }
    }
    free(heapCmds);

    if (emittedAny && __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        wa_on_draw(cb, true);
    }
    __sync_fetch_and_add(&g_m13_stats[21], 1);
    return true;
}

/* Bug 2: GS indirect draw quadratic offset + 128 MB/draw VA/RAM exhaustion workaround + Bug 1 draw mark */
void wa_emit_draw_indirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                           uint32_t drawCount, uint32_t stride, bool indexed) {
    if (!r_CmdDrawIndirect || !r_CmdDrawIndexedIndirect || !r_CmdDraw || !r_CmdDrawIndexed) {
        VkDevice d = wa_any_dev();
        if (d) wa_load_procs(d);
    }

    if (drawCount > 0 && __atomic_load_n(&g_waGsPipeCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c && c->curPipeHasGs) {
            if (wa_gs_ind_direct_enabled() &&
                !(c->beginFlags & VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT) &&
                wa_try_emit_gs_indirect_as_direct(cb, buffer, offset, drawCount, stride, indexed)) {
                return;
            }
            if (__atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
                wa_on_draw(cb, true);
            }
            if (drawCount > 1 && c->curPipeIsGsNoTs && wa_gs_ind_fix_enabled()) {
                __sync_fetch_and_add(&g_m13_stats[20], 1);
                for (uint32_t i = 0; i < drawCount; i++) {
                    VkDeviceSize off = offset + (VkDeviceSize)i * (VkDeviceSize)stride;
                    if (indexed) {
                        if (r_CmdDrawIndexedIndirect) r_CmdDrawIndexedIndirect(cb, buffer, off, 1, stride);
                    } else {
                        if (r_CmdDrawIndirect) r_CmdDrawIndirect(cb, buffer, off, 1, stride);
                    }
                }
                return;
            }
            goto emit_raw;
        }
    }

    if (drawCount > 0 && __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        wa_on_draw(cb, true);
    }

emit_raw:
    if (indexed) {
        if (r_CmdDrawIndexedIndirect) r_CmdDrawIndexedIndirect(cb, buffer, offset, drawCount, stride);
    } else {
        if (r_CmdDrawIndirect) r_CmdDrawIndirect(cb, buffer, offset, drawCount, stride);
    }
}

void wa_emit_draw_indirect_count(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                                 VkBuffer countBuffer, VkDeviceSize countBufferOffset,
                                 uint32_t maxDrawCount, uint32_t stride, bool indexed) {
    if (indexed ? !r_CmdDrawIndexedIndirectCount : !r_CmdDrawIndirectCount) {
        VkDevice d = wa_any_dev();
        if (d) wa_load_procs(d);
    }
    wa_on_draw(cb, maxDrawCount > 0);
    if (indexed) {
        if (r_CmdDrawIndexedIndirectCount) {
            r_CmdDrawIndexedIndirectCount(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride);
        }
    } else {
        if (r_CmdDrawIndirectCount) {
            r_CmdDrawIndirectCount(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride);
        }
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdDrawIndirectCount(VkCommandBuffer cb, VkBuffer buffer,
                                                          VkDeviceSize offset, VkBuffer countBuffer,
                                                          VkDeviceSize countBufferOffset,
                                                          uint32_t maxDrawCount, uint32_t stride) {
    wa_prepare_draw(cb);
    wa_emit_draw_indirect_count(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride, false);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdDrawIndexedIndirectCount(VkCommandBuffer cb, VkBuffer buffer,
                                                                 VkDeviceSize offset, VkBuffer countBuffer,
                                                                 VkDeviceSize countBufferOffset,
                                                                 uint32_t maxDrawCount, uint32_t stride) {
    wa_prepare_draw(cb);
    wa_emit_draw_indirect_count(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride, true);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdClearAttachments(VkCommandBuffer cb, uint32_t attachmentCount,
                                                         const VkClearAttachment *pAttachments,
                                                         uint32_t rectCount, const VkClearRect *pRects) {
    if (!r_CmdClearAttachments) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (attachmentCount > 0 && rectCount > 0 && pRects &&
        __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        bool nonZeroRect = false;
        for (uint32_t i = 0; i < rectCount; i++) {
            if (pRects[i].rect.extent.width > 0 &&
                pRects[i].rect.extent.height > 0 &&
                pRects[i].layerCount > 0) {
                nonZeroRect = true;
                break;
            }
        }
        if (nonZeroRect) {
            WaCb *c = wa_find_cb(cb);
            if (c && c->rpNeedDummy) c->rpHasDraw = true;
        }
    }
    if (r_CmdClearAttachments) r_CmdClearAttachments(cb, attachmentCount, pAttachments, rectCount, pRects);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdExecuteCommands(VkCommandBuffer cb, uint32_t count,
                                                        const VkCommandBuffer *pSecondary) {
    if (!r_CmdExecuteCommands) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    div_on_execute_commands(cb, count, pSecondary);
    if (count > 0 && __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) c->rpHasDraw = true;
    }
    if (r_CmdExecuteCommands) r_CmdExecuteCommands(cb, count, pSecondary);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdSetViewport(VkCommandBuffer cb, uint32_t first,
                                                    uint32_t count, const VkViewport *vps) {
    if (!r_CmdSetViewport) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasViewport = true; c->dirtyStaticViewport = true; }
    }
    if (r_CmdSetViewport) r_CmdSetViewport(cb, first, count, vps);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdSetScissor(VkCommandBuffer cb, uint32_t first,
                                                   uint32_t count, const VkRect2D *scs) {
    if (!r_CmdSetScissor) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasScissor = true; c->dirtyStaticScissor = true; }
    }
    if (r_CmdSetScissor) r_CmdSetScissor(cb, first, count, scs);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdSetViewportWithCount(VkCommandBuffer cb, uint32_t count,
                                                             const VkViewport *vps) {
    if (!r_CmdSetViewportWithCount) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasViewport = true; c->dirtyStaticViewport = true; }
    }
    if (r_CmdSetViewportWithCount) r_CmdSetViewportWithCount(cb, count, vps);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdSetScissorWithCount(VkCommandBuffer cb, uint32_t count,
                                                            const VkRect2D *scs) {
    if (!r_CmdSetScissorWithCount) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasScissor = true; c->dirtyStaticScissor = true; }
    }
    if (r_CmdSetScissorWithCount) r_CmdSetScissorWithCount(cb, count, scs);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdSetRasterizerDiscardEnable(VkCommandBuffer cb, VkBool32 enable) {
    if (!r_CmdSetRasterizerDiscardEnable) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = wa_find_cb(cb);
    if (c) {
        c->dynRasterDiscardSet = true;
        c->dynRasterDiscardVal = (enable != VK_FALSE);
    }
    if (r_CmdSetRasterizerDiscardEnable) r_CmdSetRasterizerDiscardEnable(cb, enable);
}

/* =========================================================================
 * Bug 4: vkCmdBindVertexBuffers2[EXT]
 *   4a: pStrides == NULL SIGSEGV
 *   4b: partial bind wipes all 16 dynamic stride slots outside [first..first+count-1]
 *   4c: pSizes[i] == VK_WHOLE_SIZE not recognized
 * ========================================================================= */

void wa_on_bind_vertex_buffers(VkCommandBuffer cb, uint32_t first, uint32_t count,
                               const VkBuffer *bufs, const VkDeviceSize *offs) {
    if (!bufs || !offs || count == 0 || first >= WA_MAX_VB_SLOTS) return;
    WaCb *c = wa_find_cb(cb);
    if (!c) return;
    for (uint32_t k = 0; k < count && (first + k) < WA_MAX_VB_SLOTS; k++) {
        uint32_t s = first + k;
        c->vbBoundMask |= (uint16_t)(1u << s);
        c->vbBufs[s] = bufs[k];
        c->vbOffs[s] = offs[k];
        c->vbHasSizeMask &= (uint16_t)~(1u << s);
    }
}

static void wa_reapply_vb2_state(WaCb *c) {
    if (!c || !r_CmdBindVertexBuffers2) return;
    uint16_t activeMask = (uint16_t)(c->vbBoundMask | c->vbHasStrideMask);
    if (activeMask == 0) return;

    uint32_t maxSlot = 0;
    for (uint32_t s = 0; s < WA_MAX_VB_SLOTS; s++) {
        if (activeMask & (1u << s)) maxSlot = s;
    }
    uint32_t total = maxSlot + 1u;

    VkBuffer outBufs[WA_MAX_VB_SLOTS];
    VkDeviceSize outOffs[WA_MAX_VB_SLOTS];
    VkDeviceSize outSizes[WA_MAX_VB_SLOTS];
    VkDeviceSize outStrides[WA_MAX_VB_SLOTS];
    bool useSizes = (c->vbHasSizeMask != 0);

    for (uint32_t s = 0; s < total; s++) {
        if (c->vbBoundMask & (1u << s)) {
            outBufs[s] = c->vbBufs[s];
            outOffs[s] = c->vbOffs[s];
        } else {
            outBufs[s] = VK_NULL_HANDLE;
            outOffs[s] = 0;
        }
        if (c->vbHasStrideMask & (1u << s)) {
            outStrides[s] = c->vbStrides[s];
        } else if (c->curGfxPipe && !c->curPipeDynStride) {
            outStrides[s] = c->curPipeStaticStrides[s];
        } else {
            outStrides[s] = 0;
        }
        if (useSizes) {
            if (c->vbHasSizeMask & (1u << s)) {
                outSizes[s] = c->vbSizes[s];
            } else if (outBufs[s] != VK_NULL_HANDLE) {
                VkDeviceSize bsz = wa_lookup_buf_size(outBufs[s]);
                outSizes[s] = (bsz > outOffs[s]) ? (bsz - outOffs[s]) : 0;
            } else {
                outSizes[s] = 0;
            }
        }
    }

    r_CmdBindVertexBuffers2(c->cb, 0, total, outBufs, outOffs,
                            useSizes ? outSizes : NULL, outStrides);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdBindVertexBuffers2(VkCommandBuffer cb,
                                                           uint32_t firstBinding,
                                                           uint32_t bindingCount,
                                                           const VkBuffer *pBuffers,
                                                           const VkDeviceSize *pOffsets,
                                                           const VkDeviceSize *pSizes,
                                                           const VkDeviceSize *pStrides) {
    if (!r_CmdBindVertexBuffers2 || !r_CmdBindVertexBuffers) {
        VkDevice d = wa_any_dev();
        if (d) wa_load_procs(d);
    }
    if (bindingCount == 0 || !pBuffers || !pOffsets) return;

    /* Keep divisor_emul vertex buffer tracking in sync */
    div_on_bind_vertex_buffers(cb, firstBinding, bindingCount, pBuffers, pOffsets);

    WaCb *c = wa_find_cb(cb);
    if (c && firstBinding < WA_MAX_VB_SLOTS) {
        for (uint32_t k = 0; k < bindingCount && (firstBinding + k) < WA_MAX_VB_SLOTS; k++) {
            uint32_t s = firstBinding + k;
            c->vbBoundMask |= (uint16_t)(1u << s);
            c->vbBufs[s] = pBuffers[k];
            c->vbOffs[s] = pOffsets[k];
            if (pSizes) {
                VkDeviceSize sz = pSizes[k];
                if (sz == VK_WHOLE_SIZE) {
                    VkDeviceSize bsz = wa_lookup_buf_size(pBuffers[k]);
                    sz = (bsz > pOffsets[k]) ? (bsz - pOffsets[k]) : 0;
                }
                c->vbHasSizeMask |= (uint16_t)(1u << s);
                c->vbSizes[s] = sz;
            } else {
                c->vbHasSizeMask &= (uint16_t)~(1u << s);
            }
            if (pStrides) {
                c->vbHasStrideMask |= (uint16_t)(1u << s);
                c->vbStrides[s] = pStrides[k];
            }
        }
    }

    /* Fast/safe path: pSizes==NULL && pStrides==NULL is spec-identical to v1
     * and avoids touching vendor's cmdBuf+0x194c..0x1993 stride block at all. */
    if (!pSizes && !pStrides) {
        if (r_CmdBindVertexBuffers) {
            r_CmdBindVertexBuffers(cb, firstBinding, bindingCount, pBuffers, pOffsets);
        }
        return;
    }

    if (c && firstBinding < WA_MAX_VB_SLOTS) {
        wa_reapply_vb2_state(c);
        return;
    }

    /* Fallback if CB wasn't tracked: never pass NULL pStrides or VK_WHOLE_SIZE */
    VkDeviceSize stackSizes[WA_MAX_VB_SLOTS];
    VkDeviceSize stackStrides[WA_MAX_VB_SLOTS];
    uint32_t n = bindingCount < WA_MAX_VB_SLOTS ? bindingCount : WA_MAX_VB_SLOTS;
    for (uint32_t k = 0; k < n; k++) {
        stackStrides[k] = pStrides ? pStrides[k] : 0;
        if (pSizes) {
            VkDeviceSize sz = pSizes[k];
            if (sz == VK_WHOLE_SIZE) {
                VkDeviceSize bsz = wa_lookup_buf_size(pBuffers[k]);
                sz = (bsz > pOffsets[k]) ? (bsz - pOffsets[k]) : 0;
            }
            stackSizes[k] = sz;
        }
    }
    if (r_CmdBindVertexBuffers2) {
        r_CmdBindVertexBuffers2(cb, firstBinding, n, pBuffers, pOffsets,
                                pSizes ? stackSizes : NULL, stackStrides);
    }
}

/* =========================================================================
 * Bug 6 & Bug 7: Synchronization & Synchronization2 fixes
 * ========================================================================= */

static VkPipelineStageFlags wa_stage2_to_stage1(VkPipelineStageFlags2 s) {
    VkPipelineStageFlags out = (VkPipelineStageFlags)(s & 0x0001FFFFULL);
    if (s & (VK_PIPELINE_STAGE_2_COPY_BIT |
             VK_PIPELINE_STAGE_2_RESOLVE_BIT |
             VK_PIPELINE_STAGE_2_BLIT_BIT |
             VK_PIPELINE_STAGE_2_CLEAR_BIT |
             VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT)) {
        out |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    }
    if (s & (VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT |
             VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT)) {
        out |= VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    }
    if (s & VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT) {
        out |= VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
               VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
               VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT |
               VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT;
    }
    return out;
}

static VkAccessFlags wa_access2_to_access1(VkAccessFlags2 a) {
    VkAccessFlags out = (VkAccessFlags)(a & 0x0001FFFFULL);
    if (a & (VK_ACCESS_2_SHADER_SAMPLED_READ_BIT |
             VK_ACCESS_2_SHADER_STORAGE_READ_BIT)) {
        out |= VK_ACCESS_SHADER_READ_BIT;
    }
    if (a & VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT) {
        out |= VK_ACCESS_SHADER_WRITE_BIT;
    }
    return out;
}

static void wa_translate_dep_info_and_emit(VkCommandBuffer cb,
                                           const VkDependencyInfo *dep,
                                           bool isWaitEvent,
                                           VkEvent event) {
    if (!dep) return;
    uint32_t mc = dep->memoryBarrierCount;
    uint32_t bc = dep->bufferMemoryBarrierCount;
    uint32_t ic = dep->imageMemoryBarrierCount;
    if (!isWaitEvent && mc == 0 && bc == 0 && ic == 0) return;

    /* Reserve +1 memory barrier slot to carry merged image barrier access masks
     * into vendor 0x13a45c / 0x2d2e3c (which only inspects mem & buf access masks). */
    VkMemoryBarrier memStack[17];
    VkBufferMemoryBarrier bufStack[16];
    VkImageMemoryBarrier imgStack[16];

    VkMemoryBarrier *mems = (mc + 1u <= 17u)
        ? memStack : (VkMemoryBarrier *)malloc(sizeof(VkMemoryBarrier) * (mc + 1u));
    VkBufferMemoryBarrier *bufs = (bc <= 16u)
        ? bufStack : (VkBufferMemoryBarrier *)malloc(sizeof(VkBufferMemoryBarrier) * bc);
    VkImageMemoryBarrier *imgs = (ic <= 16u)
        ? imgStack : (VkImageMemoryBarrier *)malloc(sizeof(VkImageMemoryBarrier) * ic);

    if (!mems || (bc && !bufs) || (ic && !imgs)) {
        if (mems != memStack) free(mems);
        if (bufs != bufStack) free(bufs);
        if (imgs != imgStack) free(imgs);
        return;
    }

    VkPipelineStageFlags srcStages = 0;
    VkPipelineStageFlags dstStages = 0;
    VkAccessFlags imgSrcAcc = 0;
    VkAccessFlags imgDstAcc = 0;

    uint32_t outMc = 0;
    for (uint32_t i = 0; i < mc && dep->pMemoryBarriers; i++) {
        const VkMemoryBarrier2 *b = &dep->pMemoryBarriers[i];
        srcStages |= wa_stage2_to_stage1(b->srcStageMask);
        dstStages |= wa_stage2_to_stage1(b->dstStageMask);
        mems[outMc].sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mems[outMc].pNext = NULL;
        mems[outMc].srcAccessMask = wa_access2_to_access1(b->srcAccessMask);
        mems[outMc].dstAccessMask = wa_access2_to_access1(b->dstAccessMask);
        outMc++;
    }

    uint32_t outBc = 0;
    for (uint32_t i = 0; i < bc && dep->pBufferMemoryBarriers; i++) {
        const VkBufferMemoryBarrier2 *b = &dep->pBufferMemoryBarriers[i];
        srcStages |= wa_stage2_to_stage1(b->srcStageMask);
        dstStages |= wa_stage2_to_stage1(b->dstStageMask);
        bufs[outBc].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        bufs[outBc].pNext = NULL;
        bufs[outBc].srcAccessMask = wa_access2_to_access1(b->srcAccessMask);
        bufs[outBc].dstAccessMask = wa_access2_to_access1(b->dstAccessMask);
        bufs[outBc].srcQueueFamilyIndex = b->srcQueueFamilyIndex;
        bufs[outBc].dstQueueFamilyIndex = b->dstQueueFamilyIndex;
        bufs[outBc].buffer = b->buffer;
        bufs[outBc].offset = b->offset;
        bufs[outBc].size = b->size;
        outBc++;
    }

    uint32_t outIc = 0;
    for (uint32_t i = 0; i < ic && dep->pImageMemoryBarriers; i++) {
        const VkImageMemoryBarrier2 *b = &dep->pImageMemoryBarriers[i];
        srcStages |= wa_stage2_to_stage1(b->srcStageMask);
        dstStages |= wa_stage2_to_stage1(b->dstStageMask);
        VkAccessFlags sa = wa_access2_to_access1(b->srcAccessMask);
        VkAccessFlags da = wa_access2_to_access1(b->dstAccessMask);
        imgSrcAcc |= sa;
        imgDstAcc |= da;
        imgs[outIc].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        imgs[outIc].pNext = NULL;
        imgs[outIc].srcAccessMask = sa;
        imgs[outIc].dstAccessMask = da;
        imgs[outIc].oldLayout = b->oldLayout;
        imgs[outIc].newLayout = b->newLayout;
        imgs[outIc].srcQueueFamilyIndex = b->srcQueueFamilyIndex;
        imgs[outIc].dstQueueFamilyIndex = b->dstQueueFamilyIndex;
        imgs[outIc].image = b->image;
        imgs[outIc].subresourceRange = b->subresourceRange;
        outIc++;
    }

    if (imgSrcAcc != 0 || imgDstAcc != 0) {
        mems[outMc].sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mems[outMc].pNext = NULL;
        mems[outMc].srcAccessMask = imgSrcAcc;
        mems[outMc].dstAccessMask = imgDstAcc;
        outMc++;
    }

    if (srcStages == 0) srcStages = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (dstStages == 0) dstStages = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;

    if (isWaitEvent) {
        if (r_CmdWaitEvents) {
            r_CmdWaitEvents(cb, 1, &event, srcStages, dstStages,
                            outMc, outMc ? mems : NULL,
                            outBc, outBc ? bufs : NULL,
                            outIc, outIc ? imgs : NULL);
        }
    } else {
        if (r_CmdPipelineBarrier) {
            r_CmdPipelineBarrier(cb, srcStages, dstStages, dep->dependencyFlags,
                                 outMc, outMc ? mems : NULL,
                                 outBc, outBc ? bufs : NULL,
                                 outIc, outIc ? imgs : NULL);
        }
    }

    if (mems != memStack) free(mems);
    if (bufs != bufStack) free(bufs);
    if (imgs != imgStack) free(imgs);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdPipelineBarrier(VkCommandBuffer cb,
                                                        VkPipelineStageFlags srcStageMask,
                                                        VkPipelineStageFlags dstStageMask,
                                                        VkDependencyFlags dependencyFlags,
                                                        uint32_t memoryBarrierCount,
                                                        const VkMemoryBarrier *pMemoryBarriers,
                                                        uint32_t bufferMemoryBarrierCount,
                                                        const VkBufferMemoryBarrier *pBufferMemoryBarriers,
                                                        uint32_t imageMemoryBarrierCount,
                                                        const VkImageMemoryBarrier *pImageMemoryBarriers) {
    if (!r_CmdPipelineBarrier) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    /* Bug 7c: vendor 0x1397e4..0x1397e8 early-returns on VK_PIPELINE_STAGE_NONE (0) */
    if (srcStageMask == 0) srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (dstStageMask == 0) dstStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (r_CmdPipelineBarrier) {
        r_CmdPipelineBarrier(cb, srcStageMask, dstStageMask, dependencyFlags,
                             memoryBarrierCount, pMemoryBarriers,
                             bufferMemoryBarrierCount, pBufferMemoryBarriers,
                             imageMemoryBarrierCount, pImageMemoryBarriers);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdPipelineBarrier2(VkCommandBuffer cb,
                                                         const VkDependencyInfo *pDependencyInfo) {
    if (!r_CmdPipelineBarrier) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    wa_translate_dep_info_and_emit(cb, pDependencyInfo, false, VK_NULL_HANDLE);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdWaitEvents(VkCommandBuffer cb,
                                                   uint32_t eventCount,
                                                   const VkEvent *pEvents,
                                                   VkPipelineStageFlags srcStageMask,
                                                   VkPipelineStageFlags dstStageMask,
                                                   uint32_t memoryBarrierCount,
                                                   const VkMemoryBarrier *pMemoryBarriers,
                                                   uint32_t bufferMemoryBarrierCount,
                                                   const VkBufferMemoryBarrier *pBufferMemoryBarriers,
                                                   uint32_t imageMemoryBarrierCount,
                                                   const VkImageMemoryBarrier *pImageMemoryBarriers) {
    if (!r_CmdWaitEvents) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    /* Vendor 0x2cfc48..0x2cfc4c early-returns on VK_PIPELINE_STAGE_NONE (0) */
    if (srcStageMask == 0) srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (dstStageMask == 0) dstStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (r_CmdWaitEvents) {
        r_CmdWaitEvents(cb, eventCount, pEvents, srcStageMask, dstStageMask,
                        memoryBarrierCount, pMemoryBarriers,
                        bufferMemoryBarrierCount, pBufferMemoryBarriers,
                        imageMemoryBarrierCount, pImageMemoryBarriers);
    }
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdSetEvent2(VkCommandBuffer cb,
                                                  VkEvent event,
                                                  const VkDependencyInfo *pDependencyInfo) {
    if (!r_CmdSetEvent) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!r_CmdSetEvent) return;
    /* Vendor 0x388e9c checks event->version tag (SetEvent=1 vs SetEvent2=2) and silently skips
     * the hardware wait when SetEvent2(2) is paired with wa_CmdWaitEvents2 -> v1 WaitEvents(1).
     * Translate SetEvent2 to v1 SetEvent so event tags stay consistent with WaitEvents2. */
    VkPipelineStageFlags srcStages = 0;
    if (pDependencyInfo) {
        for (uint32_t i = 0; i < pDependencyInfo->memoryBarrierCount && pDependencyInfo->pMemoryBarriers; i++) {
            srcStages |= wa_stage2_to_stage1(pDependencyInfo->pMemoryBarriers[i].srcStageMask);
        }
        for (uint32_t i = 0; i < pDependencyInfo->bufferMemoryBarrierCount && pDependencyInfo->pBufferMemoryBarriers; i++) {
            srcStages |= wa_stage2_to_stage1(pDependencyInfo->pBufferMemoryBarriers[i].srcStageMask);
        }
        for (uint32_t i = 0; i < pDependencyInfo->imageMemoryBarrierCount && pDependencyInfo->pImageMemoryBarriers; i++) {
            srcStages |= wa_stage2_to_stage1(pDependencyInfo->pImageMemoryBarriers[i].srcStageMask);
        }
    }
    if (srcStages == 0) srcStages = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    r_CmdSetEvent(cb, event, srcStages);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdResetEvent2(VkCommandBuffer cb,
                                                    VkEvent event,
                                                    VkPipelineStageFlags2 stageMask) {
    if (!r_CmdResetEvent) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!r_CmdResetEvent) return;
    VkPipelineStageFlags stage1 = wa_stage2_to_stage1(stageMask);
    if (stage1 == 0) stage1 = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    r_CmdResetEvent(cb, event, stage1);
}

static VKAPI_ATTR void VKAPI_CALL wa_CmdWaitEvents2(VkCommandBuffer cb,
                                                    uint32_t eventCount,
                                                    const VkEvent *pEvents,
                                                    const VkDependencyInfo *pDependencyInfos) {
    if (!r_CmdWaitEvents) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!pEvents || !pDependencyInfos || eventCount == 0) return;
    for (uint32_t e = 0; e < eventCount; e++) {
        wa_translate_dep_info_and_emit(cb, &pDependencyInfos[e], true, pEvents[e]);
    }
}

/* =========================================================================
 * Device proc dispatch
 * ========================================================================= */

PFN_vkVoidFunction wa_GetDeviceProcAddr(VkDevice dev, const char *name) {
    if (!name) return NULL;
    if (!strcmp(name, "vkDestroyRenderPass")) return (PFN_vkVoidFunction)wa_DestroyRenderPass;
    if (!strcmp(name, "vkDestroyImageView")) return (PFN_vkVoidFunction)wa_DestroyImageView;
    if (!strcmp(name, "vkDestroyBuffer")) return (PFN_vkVoidFunction)wa_DestroyBuffer;
    if (!strcmp(name, "vkAllocateMemory")) return (PFN_vkVoidFunction)wa_AllocateMemory;
    if (!strcmp(name, "vkFreeMemory")) return (PFN_vkVoidFunction)wa_FreeMemory;
    if (!strcmp(name, "vkMapMemory")) return (PFN_vkVoidFunction)wa_MapMemory;
    if (!strcmp(name, "vkUnmapMemory")) return (PFN_vkVoidFunction)wa_UnmapMemory;
    if (!strcmp(name, "vkFlushMappedMemoryRanges")) return (PFN_vkVoidFunction)wa_FlushMappedMemoryRanges;
    if (!strcmp(name, "vkBindBufferMemory")) return (PFN_vkVoidFunction)wa_BindBufferMemory;
    if (!strcmp(name, "vkBindBufferMemory2") || !strcmp(name, "vkBindBufferMemory2KHR")) {
        if (wa_proc2(dev, "vkBindBufferMemory2", "vkBindBufferMemory2KHR"))
            return (PFN_vkVoidFunction)wa_BindBufferMemory2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdCopyBuffer")) return (PFN_vkVoidFunction)wa_CmdCopyBuffer;
    if (!strcmp(name, "vkCmdCopyBuffer2") || !strcmp(name, "vkCmdCopyBuffer2KHR")) {
        if (wa_proc2(dev, "vkCmdCopyBuffer2", "vkCmdCopyBuffer2KHR"))
            return (PFN_vkVoidFunction)wa_CmdCopyBuffer2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdUpdateBuffer")) return (PFN_vkVoidFunction)wa_CmdUpdateBuffer;
    if (!strcmp(name, "vkCmdFillBuffer")) return (PFN_vkVoidFunction)wa_CmdFillBuffer;
    if (!strcmp(name, "vkUpdateDescriptorSets")) return (PFN_vkVoidFunction)wa_UpdateDescriptorSets;
    if (!strcmp(name, "vkGetBufferDeviceAddress") || !strcmp(name, "vkGetBufferDeviceAddressKHR") ||
        !strcmp(name, "vkGetBufferDeviceAddressEXT")) {
        if (wa_proc3(dev, "vkGetBufferDeviceAddress", "vkGetBufferDeviceAddressKHR", "vkGetBufferDeviceAddressEXT"))
            return (PFN_vkVoidFunction)wa_GetBufferDeviceAddress;
        return NULL;
    }

    if (!strcmp(name, "vkCmdBeginRenderPass")) return (PFN_vkVoidFunction)wa_CmdBeginRenderPass;
    if (!strcmp(name, "vkCmdBeginRenderPass2") || !strcmp(name, "vkCmdBeginRenderPass2KHR")) {
        if (wa_proc2(dev, "vkCmdBeginRenderPass2", "vkCmdBeginRenderPass2KHR"))
            return (PFN_vkVoidFunction)wa_CmdBeginRenderPass2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdNextSubpass")) return (PFN_vkVoidFunction)wa_CmdNextSubpass;
    if (!strcmp(name, "vkCmdNextSubpass2") || !strcmp(name, "vkCmdNextSubpass2KHR")) {
        if (wa_proc2(dev, "vkCmdNextSubpass2", "vkCmdNextSubpass2KHR"))
            return (PFN_vkVoidFunction)wa_CmdNextSubpass2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdEndRenderPass")) return (PFN_vkVoidFunction)wa_CmdEndRenderPass;
    if (!strcmp(name, "vkCmdEndRenderPass2") || !strcmp(name, "vkCmdEndRenderPass2KHR")) {
        if (wa_proc2(dev, "vkCmdEndRenderPass2", "vkCmdEndRenderPass2KHR"))
            return (PFN_vkVoidFunction)wa_CmdEndRenderPass2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdBeginRendering") || !strcmp(name, "vkCmdBeginRenderingKHR")) {
        if (wa_proc2(dev, "vkCmdBeginRendering", "vkCmdBeginRenderingKHR"))
            return (PFN_vkVoidFunction)wa_CmdBeginRendering;
        return NULL;
    }
    if (!strcmp(name, "vkCmdEndRendering") || !strcmp(name, "vkCmdEndRenderingKHR")) {
        if (wa_proc2(dev, "vkCmdEndRendering", "vkCmdEndRenderingKHR"))
            return (PFN_vkVoidFunction)wa_CmdEndRendering;
        return NULL;
    }
    if (!strcmp(name, "vkCmdBindVertexBuffers2") || !strcmp(name, "vkCmdBindVertexBuffers2EXT")) {
        if (wa_proc2(dev, "vkCmdBindVertexBuffers2", "vkCmdBindVertexBuffers2EXT"))
            return (PFN_vkVoidFunction)wa_CmdBindVertexBuffers2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdSetViewport")) return (PFN_vkVoidFunction)wa_CmdSetViewport;
    if (!strcmp(name, "vkCmdSetScissor")) return (PFN_vkVoidFunction)wa_CmdSetScissor;
    if (!strcmp(name, "vkCmdSetViewportWithCount") || !strcmp(name, "vkCmdSetViewportWithCountEXT")) {
        if (wa_proc2(dev, "vkCmdSetViewportWithCount", "vkCmdSetViewportWithCountEXT"))
            return (PFN_vkVoidFunction)wa_CmdSetViewportWithCount;
        return NULL;
    }
    if (!strcmp(name, "vkCmdSetScissorWithCount") || !strcmp(name, "vkCmdSetScissorWithCountEXT")) {
        if (wa_proc2(dev, "vkCmdSetScissorWithCount", "vkCmdSetScissorWithCountEXT"))
            return (PFN_vkVoidFunction)wa_CmdSetScissorWithCount;
        return NULL;
    }
    if (!strcmp(name, "vkCmdSetRasterizerDiscardEnable") || !strcmp(name, "vkCmdSetRasterizerDiscardEnableEXT")) {
        if (wa_proc2(dev, "vkCmdSetRasterizerDiscardEnable", "vkCmdSetRasterizerDiscardEnableEXT"))
            return (PFN_vkVoidFunction)wa_CmdSetRasterizerDiscardEnable;
        return NULL;
    }
    if (!strcmp(name, "vkCmdDrawIndirectCount") || !strcmp(name, "vkCmdDrawIndirectCountKHR")) {
        if (wa_proc2(dev, "vkCmdDrawIndirectCount", "vkCmdDrawIndirectCountKHR"))
            return (PFN_vkVoidFunction)wa_CmdDrawIndirectCount;
        return NULL;
    }
    if (!strcmp(name, "vkCmdDrawIndexedIndirectCount") || !strcmp(name, "vkCmdDrawIndexedIndirectCountKHR")) {
        if (wa_proc2(dev, "vkCmdDrawIndexedIndirectCount", "vkCmdDrawIndexedIndirectCountKHR"))
            return (PFN_vkVoidFunction)wa_CmdDrawIndexedIndirectCount;
        return NULL;
    }
    if (!strcmp(name, "vkCmdClearAttachments")) return (PFN_vkVoidFunction)wa_CmdClearAttachments;
    if (!strcmp(name, "vkCmdExecuteCommands")) return (PFN_vkVoidFunction)wa_CmdExecuteCommands;
    if (!strcmp(name, "vkCmdPipelineBarrier")) return (PFN_vkVoidFunction)wa_CmdPipelineBarrier;
    if (!strcmp(name, "vkCmdPipelineBarrier2") || !strcmp(name, "vkCmdPipelineBarrier2KHR")) {
        if (wa_proc2(dev, "vkCmdPipelineBarrier2", "vkCmdPipelineBarrier2KHR"))
            return (PFN_vkVoidFunction)wa_CmdPipelineBarrier2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdSetEvent2") || !strcmp(name, "vkCmdSetEvent2KHR")) {
        if (wa_proc2(dev, "vkCmdSetEvent2", "vkCmdSetEvent2KHR") || wa_proc2(dev, "vkCmdSetEvent", NULL))
            return (PFN_vkVoidFunction)wa_CmdSetEvent2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdResetEvent2") || !strcmp(name, "vkCmdResetEvent2KHR")) {
        if (wa_proc2(dev, "vkCmdResetEvent2", "vkCmdResetEvent2KHR") || wa_proc2(dev, "vkCmdResetEvent", NULL))
            return (PFN_vkVoidFunction)wa_CmdResetEvent2;
        return NULL;
    }
    if (!strcmp(name, "vkCmdWaitEvents")) return (PFN_vkVoidFunction)wa_CmdWaitEvents;
    if (!strcmp(name, "vkCmdWaitEvents2") || !strcmp(name, "vkCmdWaitEvents2KHR")) {
        if (wa_proc2(dev, "vkCmdWaitEvents2", "vkCmdWaitEvents2KHR"))
            return (PFN_vkVoidFunction)wa_CmdWaitEvents2;
        return NULL;
    }
    return NULL;
}
