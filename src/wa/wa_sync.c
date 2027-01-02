#include "wa_internal.h"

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
        if (g_waProcs.CmdWaitEvents) {
            g_waProcs.CmdWaitEvents(cb, 1, &event, srcStages, dstStages,
                                    outMc, outMc ? mems : NULL,
                                    outBc, outBc ? bufs : NULL,
                                    outIc, outIc ? imgs : NULL);
        }
    } else {
        if (g_waProcs.CmdPipelineBarrier) {
            g_waProcs.CmdPipelineBarrier(cb, srcStages, dstStages, dep->dependencyFlags,
                                         outMc, outMc ? mems : NULL,
                                         outBc, outBc ? bufs : NULL,
                                         outIc, outIc ? imgs : NULL);
        }
    }

    if (mems != memStack) free(mems);
    if (bufs != bufStack) free(bufs);
    if (imgs != imgStack) free(imgs);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdPipelineBarrier(VkCommandBuffer cb,
                                                 VkPipelineStageFlags srcStageMask,
                                                 VkPipelineStageFlags dstStageMask,
                                                 VkDependencyFlags dependencyFlags,
                                                 uint32_t memoryBarrierCount,
                                                 const VkMemoryBarrier *pMemoryBarriers,
                                                 uint32_t bufferMemoryBarrierCount,
                                                 const VkBufferMemoryBarrier *pBufferMemoryBarriers,
                                                 uint32_t imageMemoryBarrierCount,
                                                 const VkImageMemoryBarrier *pImageMemoryBarriers) {
    if (!g_waProcs.CmdPipelineBarrier) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    /* Bug 7c: vendor 0x1397e4..0x1397e8 early-returns on VK_PIPELINE_STAGE_NONE (0) */
    if (srcStageMask == 0) srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (dstStageMask == 0) dstStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (g_waProcs.CmdPipelineBarrier) {
        g_waProcs.CmdPipelineBarrier(cb, srcStageMask, dstStageMask, dependencyFlags,
                                     memoryBarrierCount, pMemoryBarriers,
                                     bufferMemoryBarrierCount, pBufferMemoryBarriers,
                                     imageMemoryBarrierCount, pImageMemoryBarriers);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdPipelineBarrier2(VkCommandBuffer cb,
                                                  const VkDependencyInfo *pDependencyInfo) {
    if (!g_waProcs.CmdPipelineBarrier) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    wa_translate_dep_info_and_emit(cb, pDependencyInfo, false, VK_NULL_HANDLE);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdWaitEvents(VkCommandBuffer cb,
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
    if (!g_waProcs.CmdWaitEvents) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    /* Vendor 0x2cfc48..0x2cfc4c early-returns on VK_PIPELINE_STAGE_NONE (0) */
    if (srcStageMask == 0) srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (dstStageMask == 0) dstStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (g_waProcs.CmdWaitEvents) {
        g_waProcs.CmdWaitEvents(cb, eventCount, pEvents, srcStageMask, dstStageMask,
                                memoryBarrierCount, pMemoryBarriers,
                                bufferMemoryBarrierCount, pBufferMemoryBarriers,
                                imageMemoryBarrierCount, pImageMemoryBarriers);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdSetEvent2(VkCommandBuffer cb,
                                           VkEvent event,
                                           const VkDependencyInfo *pDependencyInfo) {
    if (!g_waProcs.CmdSetEvent) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!g_waProcs.CmdSetEvent) return;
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
    g_waProcs.CmdSetEvent(cb, event, srcStages);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdResetEvent2(VkCommandBuffer cb,
                                             VkEvent event,
                                             VkPipelineStageFlags2 stageMask) {
    if (!g_waProcs.CmdResetEvent) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!g_waProcs.CmdResetEvent) return;
    VkPipelineStageFlags stage1 = wa_stage2_to_stage1(stageMask);
    if (stage1 == 0) stage1 = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    g_waProcs.CmdResetEvent(cb, event, stage1);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdWaitEvents2(VkCommandBuffer cb,
                                             uint32_t eventCount,
                                             const VkEvent *pEvents,
                                             const VkDependencyInfo *pDependencyInfos) {
    if (!g_waProcs.CmdWaitEvents) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!pEvents || !pDependencyInfos || eventCount == 0) return;
    for (uint32_t e = 0; e < eventCount; e++) {
        wa_translate_dep_info_and_emit(cb, &pDependencyInfos[e], true, pEvents[e]);
    }
}
