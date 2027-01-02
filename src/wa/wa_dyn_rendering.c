#include "wa_internal.h"

/* =========================================================================
 * Bug 5 + Bug 1 (Dynamic Rendering): vkCmdBeginRendering / vkCmdEndRendering
 * ========================================================================= */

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

VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRendering(VkCommandBuffer cb,
                                                const VkRenderingInfo *pRenderingInfo) {
    if (!g_waProcs.CmdBeginRendering) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (!pRenderingInfo) {
        if (g_waProcs.CmdBeginRendering) g_waProcs.CmdBeginRendering(cb, pRenderingInfo);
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

    if (g_waProcs.CmdBeginRendering) g_waProcs.CmdBeginRendering(cb, &localRi);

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

VKAPI_ATTR void VKAPI_CALL wa_CmdEndRendering(VkCommandBuffer cb) {
    if (!g_waProcs.CmdEndRendering) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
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
    if (g_waProcs.CmdEndRendering) g_waProcs.CmdEndRendering(cb);
    if (wasSuspending) {
        if (!g_waProcs.CmdPipelineBarrier) { VkDevice d = (c && c->dev) ? c->dev : wa_any_dev(); if (d) wa_load_procs(d); }
        if (g_waProcs.CmdPipelineBarrier) {
            VkMemoryBarrier mb = {
                VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
            };
            g_waProcs.CmdPipelineBarrier(cb,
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
