#include "wa_internal.h"

/* =========================================================================
 * Bug 1: Offscreen VS-only dummy draw for >= 9 LOAD surfaces + 0 draws
 * ========================================================================= */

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

/* =========================================================================
 * RenderPass LOAD surface counting & lifecycle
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

VKAPI_ATTR void VKAPI_CALL wa_DestroyRenderPass(VkDevice dev, VkRenderPass rp, const VkAllocationCallbacks *a) {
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
                if (removed->subpasses[s].dummyPipe && g_waProcs.DestroyPipeline) {
                    g_waProcs.DestroyPipeline(dev, removed->subpasses[s].dummyPipe, NULL);
                }
            }
            free(removed->subpasses);
            free(removed);
        }
    }
    if (rp && wa_defer_destroy_handle(dev, (uint64_t)(uintptr_t)rp, WA_HOLD_RP)) {
        return;
    }
    if (g_waProcs.DestroyRenderPass) g_waProcs.DestroyRenderPass(dev, rp, a);
}

/* =========================================================================
 * Dummy pipeline builder & cache
 * ========================================================================= */

static bool wa_ensure_dummy_base(WaDevState *ds) {
    if (ds->dummyVsMod && ds->dummyPl) return true;
    wa_load_procs(ds->dev);
    if (!g_waProcs.CreateShaderModule || !g_waProcs.CreatePipelineLayout || !g_waProcs.CreateGraphicsPipelines) return false;
    if (!ds->dummyVsMod) {
        VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        smci.codeSize = sizeof(kWaDummyVsSpv);
        smci.pCode = kWaDummyVsSpv;
        if (g_waProcs.CreateShaderModule(ds->dev, &smci, NULL, &ds->dummyVsMod) != VK_SUCCESS) return false;
    }
    if (!ds->dummyPl) {
        VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        if (g_waProcs.CreatePipelineLayout(ds->dev, &plci, NULL, &ds->dummyPl) != VK_SUCCESS) return false;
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
    VkResult r = g_waProcs.CreateGraphicsPipelines(ds->dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe);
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
    if ((destroyDup || !stored) && g_waProcs.DestroyPipeline) {
        g_waProcs.DestroyPipeline(dev, created, NULL);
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

bool wa_emit_empty_rp_dummy_draw(WaCb *c) {
    if (!c || !c->rpNeedDummy || c->rpHasDraw || !wa_empty_rp_fix_enabled()) return false;
    VkDevice dev = c->dev ? c->dev : wa_any_dev();
    if (!dev) return false;
    wa_load_procs(dev);
    if (!g_waProcs.CmdBindPipeline || !g_waProcs.CmdDraw) return false;

    VkPipeline dummyPipe = c->rpIsDynamic
        ? wa_get_dyn_dummy_pipe(dev, &c->dynKey)
        : wa_get_rp_dummy_pipe(dev, c->curRp, c->curSubpass);
    if (!dummyPipe) return false;

    g_waProcs.CmdBindPipeline(c->cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dummyPipe);
    if (!c->hasViewport && g_waProcs.CmdSetViewport) {
        VkViewport vp = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
        g_waProcs.CmdSetViewport(c->cb, 0, 1, &vp);
    }
    if (!c->hasScissor && g_waProcs.CmdSetScissor) {
        VkRect2D sc = { { 0, 0 }, { 1, 1 } };
        g_waProcs.CmdSetScissor(c->cb, 0, 1, &sc);
    }
    g_waProcs.CmdDraw(c->cb, 3, 1, 0, 0);
    __sync_fetch_and_add(&g_m13_stats[19], 1);
    return true;
}

void wa_restore_state_after_dummy(WaCb *c, bool insideRenderPass) {
    if (!c) return;
    if (c->curGfxPipe && g_waProcs.CmdBindPipeline) {
        /* Outside RP: always safe to restore prior pipeline.
         * Inside RP (before NextSubpass): only restore if bound in this subpass. */
        if (!insideRenderPass || c->curGfxPipeBoundInSubpass) {
            g_waProcs.CmdBindPipeline(c->cb, VK_PIPELINE_BIND_POINT_GRAPHICS, c->curGfxPipe);
            c->curBoundHwPipe = c->curGfxPipe;
        }
    }
    if (c->vbHasStrideMask != 0 || c->vbHasSizeMask != 0) {
        wa_reapply_vb2_state(c);
    }
    if (c->dynRasterDiscardSet && c->dynRasterDiscardVal && g_waProcs.CmdSetRasterizerDiscardEnable) {
        g_waProcs.CmdSetRasterizerDiscardEnable(c->cb, VK_TRUE);
    }
}

/* =========================================================================
 * RenderPass / Subpass / Clear / ExecuteCommands / Draw tracking hooks
 * ========================================================================= */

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

VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRenderPass(VkCommandBuffer cb,
                                                 const VkRenderPassBeginInfo *bi,
                                                 VkSubpassContents contents) {
    if (!g_waProcs.CmdBeginRenderPass) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (g_waProcs.CmdBeginRenderPass) g_waProcs.CmdBeginRenderPass(cb, bi, contents);
    if (bi && __atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) wa_enter_rp_subpass(c, bi->renderPass, 0, contents);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRenderPass2(VkCommandBuffer cb,
                                                  const VkRenderPassBeginInfo *bi,
                                                  const VkSubpassBeginInfo *sbi) {
    if (!g_waProcs.CmdBeginRenderPass2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (g_waProcs.CmdBeginRenderPass2) g_waProcs.CmdBeginRenderPass2(cb, bi, sbi);
    if (bi && __atomic_load_n(&g_waRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c) wa_enter_rp_subpass(c, bi->renderPass, 0, sbi ? sbi->contents : VK_SUBPASS_CONTENTS_INLINE);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdNextSubpass(VkCommandBuffer cb, VkSubpassContents contents) {
    if (!g_waProcs.CmdNextSubpass) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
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
    if (g_waProcs.CmdNextSubpass) g_waProcs.CmdNextSubpass(cb, contents);
    if (c && c->inRp && !c->rpIsDynamic) {
        wa_enter_rp_subpass(c, c->curRp, c->curSubpass + 1u, contents);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdNextSubpass2(VkCommandBuffer cb,
                                              const VkSubpassBeginInfo *sbi,
                                              const VkSubpassEndInfo *sei) {
    if (!g_waProcs.CmdNextSubpass2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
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
    if (g_waProcs.CmdNextSubpass2) g_waProcs.CmdNextSubpass2(cb, sbi, sei);
    if (c && c->inRp && !c->rpIsDynamic) {
        wa_enter_rp_subpass(c, c->curRp, c->curSubpass + 1u,
                            sbi ? sbi->contents : VK_SUBPASS_CONTENTS_INLINE);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdEndRenderPass(VkCommandBuffer cb) {
    if (!g_waProcs.CmdEndRenderPass) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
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
    if (g_waProcs.CmdEndRenderPass) g_waProcs.CmdEndRenderPass(cb);
    if (c) {
        c->inRp = false;
        c->curRp = VK_NULL_HANDLE;
        if (didDummy) wa_restore_state_after_dummy(c, false);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdEndRenderPass2(VkCommandBuffer cb, const VkSubpassEndInfo *sei) {
    if (!g_waProcs.CmdEndRenderPass2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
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
    if (g_waProcs.CmdEndRenderPass2) g_waProcs.CmdEndRenderPass2(cb, sei);
    if (c) {
        c->inRp = false;
        c->curRp = VK_NULL_HANDLE;
        if (didDummy) wa_restore_state_after_dummy(c, false);
    }
}

static bool wa_cb_is_raster_discarded(const WaCb *c) {
    if (!c) return false;
    if (c->curPipeDynRasterDiscard) return c->dynRasterDiscardSet && c->dynRasterDiscardVal;
    return c->curPipeRasterDiscardStatic;
}

void wa_on_draw(VkCommandBuffer cb, bool nonEmpty) {
    if (!nonEmpty || __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) == 0) return;
    WaCb *c = wa_find_cb(cb);
    if (c && c->rpNeedDummy && !c->rpHasDraw && !wa_cb_is_raster_discarded(c)) {
        c->rpHasDraw = true;
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdClearAttachments(VkCommandBuffer cb, uint32_t attachmentCount,
                                                  const VkClearAttachment *pAttachments,
                                                  uint32_t rectCount, const VkClearRect *pRects) {
    if (!g_waProcs.CmdClearAttachments) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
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
    if (g_waProcs.CmdClearAttachments) g_waProcs.CmdClearAttachments(cb, attachmentCount, pAttachments, rectCount, pRects);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdExecuteCommands(VkCommandBuffer cb, uint32_t count,
                                                 const VkCommandBuffer *pSecondary) {
    if (!g_waProcs.CmdExecuteCommands) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    div_on_execute_commands(cb, count, pSecondary);
    if (count > 0 && __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c && c->rpNeedDummy) c->rpHasDraw = true;
    }
    if (g_waProcs.CmdExecuteCommands) g_waProcs.CmdExecuteCommands(cb, count, pSecondary);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdSetRasterizerDiscardEnable(VkCommandBuffer cb, VkBool32 enable) {
    if (!g_waProcs.CmdSetRasterizerDiscardEnable) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    WaCb *c = wa_find_cb(cb);
    if (c) {
        c->dynRasterDiscardSet = true;
        c->dynRasterDiscardVal = (enable != VK_FALSE);
    }
    if (g_waProcs.CmdSetRasterizerDiscardEnable) g_waProcs.CmdSetRasterizerDiscardEnable(cb, enable);
}
