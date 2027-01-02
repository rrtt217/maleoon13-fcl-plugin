#include "wa_internal.h"

/* =========================================================================
 * Deferred handle hold table & lazy static-stride pipeline specialization
 * (Bug 4d: TBDR split VS/PS attribute stride mismatch + Bug 4a-c: VB2)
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

bool wa_defer_destroy_handle(VkDevice dev, uint64_t handle, WaHoldType type) {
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

void wa_execute_pending_releases(VkDevice dev, const WaPendingRelease *list, uint32_t count) {
    if (!list || count == 0) return;
    wa_load_procs(dev);
    for (uint32_t i = 0; i < count; i++) {
        switch (list[i].type) {
            case WA_HOLD_MOD:
                if (g_waProcs.DestroyShaderModule)
                    g_waProcs.DestroyShaderModule(dev, (VkShaderModule)(uintptr_t)list[i].handle, NULL);
                break;
            case WA_HOLD_PL:
                if (g_waProcs.DestroyPipelineLayout)
                    g_waProcs.DestroyPipelineLayout(dev, (VkPipelineLayout)(uintptr_t)list[i].handle, NULL);
                break;
            case WA_HOLD_RP:
                if (g_waProcs.DestroyRenderPass)
                    g_waProcs.DestroyRenderPass(dev, (VkRenderPass)(uintptr_t)list[i].handle, NULL);
                break;
        }
    }
}

void wa_free_dyn_stride_tmpl(WaDynStrideTmpl *t, bool destroyVkObjects, bool releaseHolds) {
    if (!t) return;
    VkDevice dev = t->dev;
    if (destroyVkObjects) {
        wa_load_procs(dev);
        for (WaStrideVariant *v = t->variants; v; ) {
            WaStrideVariant *nx = v->next;
            if (v->pipe && g_waProcs.DestroyPipeline) g_waProcs.DestroyPipeline(dev, v->pipe, NULL);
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
    if (!t || !g_waProcs.CreateGraphicsPipelines) return VK_NULL_HANDLE;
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
    VkResult r = g_waProcs.CreateGraphicsPipelines(t->dev, VK_NULL_HANDLE, 1, &localGpci, NULL, &variant);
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
        } else if (g_waProcs.DestroyPipeline) {
            g_waProcs.DestroyPipeline(t->dev, variant, NULL);
            variant = VK_NULL_HANDLE;
        }
    }
    pthread_mutex_unlock(&t->lock);
    return variant;
}

/* =========================================================================
 * Graphics pipeline tracking, bind, and pre-draw specialization hooks
 * ========================================================================= */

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
        if (!g_waProcs.CmdSetScissor) { VkDevice d = c->dev ? c->dev : wa_any_dev(); if (d) wa_load_procs(d); }
        if (g_waProcs.CmdSetScissor) g_waProcs.CmdSetScissor(cb, 0, staticScissorCount, staticScissors);
    }
    if (hasStaticViewport) {
        if (!g_waProcs.CmdSetViewport) { VkDevice d = c->dev ? c->dev : wa_any_dev(); if (d) wa_load_procs(d); }
        if (g_waProcs.CmdSetViewport) g_waProcs.CmdSetViewport(cb, 0, staticViewportCount, staticViewports);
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
    if (!g_waProcs.CmdBindPipeline) return;

    if (allEqual && effMask == bindingMask) {
        if (c->curBoundHwPipe != c->curGfxPipe) {
            g_waProcs.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, c->curGfxPipe);
            c->curBoundHwPipe = c->curGfxPipe;
        }
        return;
    }

    VkPipeline variant = wa_get_or_create_stride_variant(tmpl, effMask, strides32);
    if (variant != VK_NULL_HANDLE && c->curBoundHwPipe != variant) {
        g_waProcs.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, variant);
        c->curBoundHwPipe = variant;
    }
}

/* =========================================================================
 * Viewport / Scissor dirty tracking & BindVertexBuffers2[EXT] shadow layer
 * ========================================================================= */

VKAPI_ATTR void VKAPI_CALL wa_CmdSetViewport(VkCommandBuffer cb, uint32_t first,
                                             uint32_t count, const VkViewport *vps) {
    if (!g_waProcs.CmdSetViewport) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasViewport = true; c->dirtyStaticViewport = true; }
    }
    if (g_waProcs.CmdSetViewport) g_waProcs.CmdSetViewport(cb, first, count, vps);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdSetScissor(VkCommandBuffer cb, uint32_t first,
                                            uint32_t count, const VkRect2D *scs) {
    if (!g_waProcs.CmdSetScissor) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasScissor = true; c->dirtyStaticScissor = true; }
    }
    if (g_waProcs.CmdSetScissor) g_waProcs.CmdSetScissor(cb, first, count, scs);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdSetViewportWithCount(VkCommandBuffer cb, uint32_t count,
                                                      const VkViewport *vps) {
    if (!g_waProcs.CmdSetViewportWithCount) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasViewport = true; c->dirtyStaticViewport = true; }
    }
    if (g_waProcs.CmdSetViewportWithCount) g_waProcs.CmdSetViewportWithCount(cb, count, vps);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdSetScissorWithCount(VkCommandBuffer cb, uint32_t count,
                                                     const VkRect2D *scs) {
    if (!g_waProcs.CmdSetScissorWithCount) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (count > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) { c->hasScissor = true; c->dirtyStaticScissor = true; }
    }
    if (g_waProcs.CmdSetScissorWithCount) g_waProcs.CmdSetScissorWithCount(cb, count, scs);
}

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

void wa_reapply_vb2_state(WaCb *c) {
    if (!c || !g_waProcs.CmdBindVertexBuffers2) return;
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

    g_waProcs.CmdBindVertexBuffers2(c->cb, 0, total, outBufs, outOffs,
                                    useSizes ? outSizes : NULL, outStrides);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdBindVertexBuffers2(VkCommandBuffer cb,
                                                    uint32_t firstBinding,
                                                    uint32_t bindingCount,
                                                    const VkBuffer *pBuffers,
                                                    const VkDeviceSize *pOffsets,
                                                    const VkDeviceSize *pSizes,
                                                    const VkDeviceSize *pStrides) {
    if (!g_waProcs.CmdBindVertexBuffers2 || !g_waProcs.CmdBindVertexBuffers) {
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
        if (g_waProcs.CmdBindVertexBuffers) {
            g_waProcs.CmdBindVertexBuffers(cb, firstBinding, bindingCount, pBuffers, pOffsets);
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
    if (g_waProcs.CmdBindVertexBuffers2) {
        g_waProcs.CmdBindVertexBuffers2(cb, firstBinding, n, pBuffers, pOffsets,
                                        pSizes ? stackSizes : NULL, stackStrides);
    }
}
