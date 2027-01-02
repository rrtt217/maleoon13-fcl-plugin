#include "wa_internal.h"
#include "wa_bda_table.h"

/* =========================================================================
 * Shared state, locks, atomic fast-path counters, and proc table
 * ========================================================================= */

PFN_vkGetDeviceProcAddr g_wa_gdpa = NULL;
pthread_mutex_t g_waResLock = PTHREAD_MUTEX_INITIALIZER;
pthread_rwlock_t g_waCbMapLock = PTHREAD_RWLOCK_INITIALIZER;
WaProcs g_waProcs = {0};

volatile uint32_t g_waRiskRpCount = 0;          /* RenderPasses with >= 1 subpass having >= 9 LOAD surfaces */
volatile uint32_t g_waActiveRiskRpCount = 0;    /* CBs currently inside a >= 9 LOAD inline subpass/rendering */
volatile uint32_t g_waActiveSuspendRpCount = 0; /* CBs currently inside a split-emulated SUSPENDING rendering */
volatile uint32_t g_waGsPipeCount = 0;          /* Live GS graphics pipelines */
volatile uint32_t g_waIndirectBufCount = 0;     /* Live VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT buffers */
volatile uint32_t g_waDynStridePipeCount = 0;   /* Live >=2-binding dynamic-stride graphics pipelines */
volatile uint32_t g_waHoldCount = 0;            /* Live deferred-destroy handle references */

WaDevState *g_waDevs = NULL;
WaRpRec *g_waRps[WA_BUCKETS] = {0};
WaImgRec *g_waImgs[WA_BUCKETS] = {0};
WaViewRec *g_waViews[WA_BUCKETS] = {0};
WaMemRec *g_waMems[WA_BUCKETS] = {0};
WaBufRec *g_waBufs[WA_BUCKETS] = {0};
WaPipeRec *g_waPipes[WA_BUCKETS] = {0};
WaHoldRec *g_waHolds[WA_BUCKETS] = {0};
WaCb *g_waCbs[WA_BUCKETS] = {0};

/* =========================================================================
 * Env escape hatches for diagnostics / A-B verification
 * ========================================================================= */

static int g_waNoEmptyRpFix = -1;
static int g_waNoGsIndFix = -1;
static int g_waNoGsIndDirect = -1;
static int g_waNoDslFix = -1;
static int g_waNoDynStrideFix = -1;
static int g_waNoSuspendSplit = -1;

bool wa_suspend_split_enabled(void) {
    int v = __atomic_load_n(&g_waNoSuspendSplit, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_SUSPEND_SPLIT");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoSuspendSplit, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

bool wa_dyn_stride_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoDynStrideFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_DYN_STRIDE_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoDynStrideFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

bool wa_dsl_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoDslFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_DSL_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoDslFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

bool wa_empty_rp_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoEmptyRpFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_EMPTY_RP_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoEmptyRpFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

bool wa_gs_ind_fix_enabled(void) {
    int v = __atomic_load_n(&g_waNoGsIndFix, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_GS_INDIRECT_FIX");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoGsIndFix, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

bool wa_gs_ind_direct_enabled(void) {
    int v = __atomic_load_n(&g_waNoGsIndDirect, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_GS_INDIRECT_DIRECT");
        v = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_waNoGsIndDirect, v, __ATOMIC_RELAXED);
    }
    return v == 0;
}

/* =========================================================================
 * Vendor procedure lookup & initialization
 * ========================================================================= */

PFN_vkVoidFunction wa_proc2(VkDevice dev, const char *core, const char *ext) {
    if (!g_wa_gdpa || !dev) return NULL;
    PFN_vkVoidFunction p = g_wa_gdpa(dev, core);
    if (!p && ext) p = g_wa_gdpa(dev, ext);
    return p;
}

PFN_vkVoidFunction wa_proc3(VkDevice dev, const char *a, const char *b, const char *c) {
    if (!g_wa_gdpa || !dev) return NULL;
    PFN_vkVoidFunction p = g_wa_gdpa(dev, a);
    if (!p && b) p = g_wa_gdpa(dev, b);
    if (!p && c) p = g_wa_gdpa(dev, c);
    return p;
}

void wa_load_procs(VkDevice dev) {
    if (!g_wa_gdpa || !dev) return;
    if (!g_waProcs.DestroyRenderPass) g_waProcs.DestroyRenderPass = (PFN_vkDestroyRenderPass)g_wa_gdpa(dev, "vkDestroyRenderPass");
    if (!g_waProcs.DestroyImageView) g_waProcs.DestroyImageView = (PFN_vkDestroyImageView)g_wa_gdpa(dev, "vkDestroyImageView");
    if (!g_waProcs.DestroyBuffer) g_waProcs.DestroyBuffer = (PFN_vkDestroyBuffer)g_wa_gdpa(dev, "vkDestroyBuffer");
    if (!g_waProcs.AllocateMemory) g_waProcs.AllocateMemory = (PFN_vkAllocateMemory)g_wa_gdpa(dev, "vkAllocateMemory");
    if (!g_waProcs.FreeMemory) g_waProcs.FreeMemory = (PFN_vkFreeMemory)g_wa_gdpa(dev, "vkFreeMemory");
    if (!g_waProcs.MapMemory) g_waProcs.MapMemory = (PFN_vkMapMemory)g_wa_gdpa(dev, "vkMapMemory");
    if (!g_waProcs.UnmapMemory) g_waProcs.UnmapMemory = (PFN_vkUnmapMemory)g_wa_gdpa(dev, "vkUnmapMemory");
    if (!g_waProcs.FlushMappedMemoryRanges) g_waProcs.FlushMappedMemoryRanges = (PFN_vkFlushMappedMemoryRanges)g_wa_gdpa(dev, "vkFlushMappedMemoryRanges");
    if (!g_waProcs.BindBufferMemory) g_waProcs.BindBufferMemory = (PFN_vkBindBufferMemory)g_wa_gdpa(dev, "vkBindBufferMemory");
    if (!g_waProcs.BindBufferMemory2) g_waProcs.BindBufferMemory2 = (PFN_vkBindBufferMemory2)wa_proc2(dev, "vkBindBufferMemory2", "vkBindBufferMemory2KHR");
    if (!g_waProcs.CmdCopyBuffer) g_waProcs.CmdCopyBuffer = (PFN_vkCmdCopyBuffer)g_wa_gdpa(dev, "vkCmdCopyBuffer");
    if (!g_waProcs.CmdCopyBuffer2) g_waProcs.CmdCopyBuffer2 = (PFN_vkCmdCopyBuffer2)wa_proc2(dev, "vkCmdCopyBuffer2", "vkCmdCopyBuffer2KHR");
    if (!g_waProcs.CmdUpdateBuffer) g_waProcs.CmdUpdateBuffer = (PFN_vkCmdUpdateBuffer)g_wa_gdpa(dev, "vkCmdUpdateBuffer");
    if (!g_waProcs.CmdFillBuffer) g_waProcs.CmdFillBuffer = (PFN_vkCmdFillBuffer)g_wa_gdpa(dev, "vkCmdFillBuffer");
    if (!g_waProcs.UpdateDescriptorSets) g_waProcs.UpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)g_wa_gdpa(dev, "vkUpdateDescriptorSets");
    if (!g_waProcs.GetBufferDeviceAddress) g_waProcs.GetBufferDeviceAddress = (PFN_vkGetBufferDeviceAddress)wa_proc3(dev, "vkGetBufferDeviceAddress", "vkGetBufferDeviceAddressKHR", "vkGetBufferDeviceAddressEXT");
    if (!g_waProcs.CreateShaderModule) g_waProcs.CreateShaderModule = (PFN_vkCreateShaderModule)g_wa_gdpa(dev, "vkCreateShaderModule");
    if (!g_waProcs.DestroyShaderModule) g_waProcs.DestroyShaderModule = (PFN_vkDestroyShaderModule)g_wa_gdpa(dev, "vkDestroyShaderModule");
    if (!g_waProcs.CreatePipelineLayout) g_waProcs.CreatePipelineLayout = (PFN_vkCreatePipelineLayout)g_wa_gdpa(dev, "vkCreatePipelineLayout");
    if (!g_waProcs.DestroyPipelineLayout) g_waProcs.DestroyPipelineLayout = (PFN_vkDestroyPipelineLayout)g_wa_gdpa(dev, "vkDestroyPipelineLayout");
    if (!g_waProcs.CreateGraphicsPipelines) g_waProcs.CreateGraphicsPipelines = (PFN_vkCreateGraphicsPipelines)g_wa_gdpa(dev, "vkCreateGraphicsPipelines");
    if (!g_waProcs.DestroyPipeline) g_waProcs.DestroyPipeline = (PFN_vkDestroyPipeline)g_wa_gdpa(dev, "vkDestroyPipeline");
    if (!g_waProcs.CmdBindPipeline) g_waProcs.CmdBindPipeline = (PFN_vkCmdBindPipeline)g_wa_gdpa(dev, "vkCmdBindPipeline");
    if (!g_waProcs.CmdBindVertexBuffers) g_waProcs.CmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)g_wa_gdpa(dev, "vkCmdBindVertexBuffers");
    if (!g_waProcs.CmdBindVertexBuffers2) g_waProcs.CmdBindVertexBuffers2 = (PFN_vkCmdBindVertexBuffers2)wa_proc2(dev, "vkCmdBindVertexBuffers2", "vkCmdBindVertexBuffers2EXT");
    if (!g_waProcs.CmdSetViewport) g_waProcs.CmdSetViewport = (PFN_vkCmdSetViewport)g_wa_gdpa(dev, "vkCmdSetViewport");
    if (!g_waProcs.CmdSetScissor) g_waProcs.CmdSetScissor = (PFN_vkCmdSetScissor)g_wa_gdpa(dev, "vkCmdSetScissor");
    if (!g_waProcs.CmdSetViewportWithCount) g_waProcs.CmdSetViewportWithCount = (PFN_vkCmdSetViewportWithCount)wa_proc2(dev, "vkCmdSetViewportWithCount", "vkCmdSetViewportWithCountEXT");
    if (!g_waProcs.CmdSetScissorWithCount) g_waProcs.CmdSetScissorWithCount = (PFN_vkCmdSetScissorWithCount)wa_proc2(dev, "vkCmdSetScissorWithCount", "vkCmdSetScissorWithCountEXT");
    if (!g_waProcs.CmdSetRasterizerDiscardEnable) g_waProcs.CmdSetRasterizerDiscardEnable = (PFN_vkCmdSetRasterizerDiscardEnable)wa_proc2(dev, "vkCmdSetRasterizerDiscardEnable", "vkCmdSetRasterizerDiscardEnableEXT");
    if (!g_waProcs.CmdBeginRenderPass) g_waProcs.CmdBeginRenderPass = (PFN_vkCmdBeginRenderPass)g_wa_gdpa(dev, "vkCmdBeginRenderPass");
    if (!g_waProcs.CmdBeginRenderPass2) g_waProcs.CmdBeginRenderPass2 = (PFN_vkCmdBeginRenderPass2)wa_proc2(dev, "vkCmdBeginRenderPass2", "vkCmdBeginRenderPass2KHR");
    if (!g_waProcs.CmdNextSubpass) g_waProcs.CmdNextSubpass = (PFN_vkCmdNextSubpass)g_wa_gdpa(dev, "vkCmdNextSubpass");
    if (!g_waProcs.CmdNextSubpass2) g_waProcs.CmdNextSubpass2 = (PFN_vkCmdNextSubpass2)wa_proc2(dev, "vkCmdNextSubpass2", "vkCmdNextSubpass2KHR");
    if (!g_waProcs.CmdEndRenderPass) g_waProcs.CmdEndRenderPass = (PFN_vkCmdEndRenderPass)g_wa_gdpa(dev, "vkCmdEndRenderPass");
    if (!g_waProcs.CmdEndRenderPass2) g_waProcs.CmdEndRenderPass2 = (PFN_vkCmdEndRenderPass2)wa_proc2(dev, "vkCmdEndRenderPass2", "vkCmdEndRenderPass2KHR");
    if (!g_waProcs.CmdBeginRendering) g_waProcs.CmdBeginRendering = (PFN_vkCmdBeginRendering)wa_proc2(dev, "vkCmdBeginRendering", "vkCmdBeginRenderingKHR");
    if (!g_waProcs.CmdEndRendering) g_waProcs.CmdEndRendering = (PFN_vkCmdEndRendering)wa_proc2(dev, "vkCmdEndRendering", "vkCmdEndRenderingKHR");
    if (!g_waProcs.CmdDraw) g_waProcs.CmdDraw = (PFN_vkCmdDraw)g_wa_gdpa(dev, "vkCmdDraw");
    if (!g_waProcs.CmdDrawIndexed) g_waProcs.CmdDrawIndexed = (PFN_vkCmdDrawIndexed)g_wa_gdpa(dev, "vkCmdDrawIndexed");
    if (!g_waProcs.CmdDrawIndirect) g_waProcs.CmdDrawIndirect = (PFN_vkCmdDrawIndirect)g_wa_gdpa(dev, "vkCmdDrawIndirect");
    if (!g_waProcs.CmdDrawIndexedIndirect) g_waProcs.CmdDrawIndexedIndirect = (PFN_vkCmdDrawIndexedIndirect)g_wa_gdpa(dev, "vkCmdDrawIndexedIndirect");
    if (!g_waProcs.CmdDrawIndirectCount) g_waProcs.CmdDrawIndirectCount = (PFN_vkCmdDrawIndirectCount)wa_proc2(dev, "vkCmdDrawIndirectCount", "vkCmdDrawIndirectCountKHR");
    if (!g_waProcs.CmdDrawIndexedIndirectCount) g_waProcs.CmdDrawIndexedIndirectCount = (PFN_vkCmdDrawIndexedIndirectCount)wa_proc2(dev, "vkCmdDrawIndexedIndirectCount", "vkCmdDrawIndexedIndirectCountKHR");
    if (!g_waProcs.CmdClearAttachments) g_waProcs.CmdClearAttachments = (PFN_vkCmdClearAttachments)g_wa_gdpa(dev, "vkCmdClearAttachments");
    if (!g_waProcs.CmdExecuteCommands) g_waProcs.CmdExecuteCommands = (PFN_vkCmdExecuteCommands)g_wa_gdpa(dev, "vkCmdExecuteCommands");
    if (!g_waProcs.CmdPipelineBarrier) g_waProcs.CmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)g_wa_gdpa(dev, "vkCmdPipelineBarrier");
    if (!g_waProcs.CmdPipelineBarrier2) g_waProcs.CmdPipelineBarrier2 = (PFN_vkCmdPipelineBarrier2)wa_proc2(dev, "vkCmdPipelineBarrier2", "vkCmdPipelineBarrier2KHR");
    if (!g_waProcs.CmdSetEvent) g_waProcs.CmdSetEvent = (PFN_vkCmdSetEvent)g_wa_gdpa(dev, "vkCmdSetEvent");
    if (!g_waProcs.CmdResetEvent) g_waProcs.CmdResetEvent = (PFN_vkCmdResetEvent)g_wa_gdpa(dev, "vkCmdResetEvent");
    if (!g_waProcs.CmdWaitEvents) g_waProcs.CmdWaitEvents = (PFN_vkCmdWaitEvents)g_wa_gdpa(dev, "vkCmdWaitEvents");
    if (!g_waProcs.CmdWaitEvents2) g_waProcs.CmdWaitEvents2 = (PFN_vkCmdWaitEvents2)wa_proc2(dev, "vkCmdWaitEvents2", "vkCmdWaitEvents2KHR");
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
 * Device / CB state helpers
 * ========================================================================= */

WaDevState *wa_get_dev_locked(VkDevice dev, bool create) {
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

VkDevice wa_any_dev(void) {
    pthread_mutex_lock(&g_waResLock);
    VkDevice dev = g_waDevs ? g_waDevs->dev : VK_NULL_HANDLE;
    pthread_mutex_unlock(&g_waResLock);
    return dev;
}

WaCb *wa_find_cb(VkCommandBuffer cb) {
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

void wa_clear_cb_rp_risk(WaCb *c) {
    if (c && c->rpNeedDummy) {
        c->rpNeedDummy = false;
        __atomic_sub_fetch(&g_waActiveRiskRpCount, 1, __ATOMIC_RELEASE);
    }
}

void wa_clear_cb_rp_suspend(WaCb *c) {
    if (c && c->rpWasSuspending) {
        c->rpWasSuspending = false;
        __atomic_sub_fetch(&g_waActiveSuspendRpCount, 1, __ATOMIC_RELEASE);
    }
}

void wa_reset_cb_state(WaCb *c) {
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

/* =========================================================================
 * Format helpers & Image / ImageView tracking
 * ========================================================================= */

bool wa_fmt_has_depth(VkFormat f) {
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

bool wa_fmt_has_stencil(VkFormat f) {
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

uint32_t wa_ds_load_planes(VkFormat fmt, bool depthLoad, bool stencilLoad) {
    if (fmt == VK_FORMAT_D32_SFLOAT_S8_UINT && depthLoad && stencilLoad) return 2u;
    if (depthLoad || stencilLoad) return 1u;
    return 0u;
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
    if (g_waProcs.DestroyImageView) g_waProcs.DestroyImageView(dev, view, a);
}

bool wa_lookup_view(VkImageView view, VkFormat *outFmt, VkSampleCountFlagBits *outSamples) {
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

/* =========================================================================
 * Bug 8: VkDescriptorSetLayoutCreateInfo BindingFlags & dangling pBindings
 * ========================================================================= */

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
        m13_inc_stat(M13_STAT_DSL_FIX);
    }
    return modified;
}

/* =========================================================================
 * Command buffer & device lifecycle hooks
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

    wa_bda_on_destroy_device(dev);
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
            if (deadRps->subpasses[s].dummyPipe && g_waProcs.DestroyPipeline) {
                g_waProcs.DestroyPipeline(dev, deadRps->subpasses[s].dummyPipe, NULL);
            }
        }
        free(deadRps->subpasses);
        free(deadRps);
        deadRps = nx;
    }

    if (deadDev) {
        for (WaDynPipeEntry *e = deadDev->dynPipes; e; ) {
            WaDynPipeEntry *nx = e->next;
            if (e->pipe && g_waProcs.DestroyPipeline) g_waProcs.DestroyPipeline(dev, e->pipe, NULL);
            free(e);
            e = nx;
        }
        if (deadDev->dummyPl && g_waProcs.DestroyPipelineLayout) g_waProcs.DestroyPipelineLayout(dev, deadDev->dummyPl, NULL);
        if (deadDev->dummyVsMod && g_waProcs.DestroyShaderModule) g_waProcs.DestroyShaderModule(dev, deadDev->dummyVsMod, NULL);
        pthread_mutex_destroy(&deadDev->pipeLock);
        free(deadDev);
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
    if (!strcmp(name, "vkCreateDescriptorPool")) return (PFN_vkVoidFunction)wa_bda_CreateDescriptorPool;
    if (!strcmp(name, "vkResetDescriptorPool")) return (PFN_vkVoidFunction)wa_bda_ResetDescriptorPool;
    if (!strcmp(name, "vkDestroyDescriptorPool")) return (PFN_vkVoidFunction)wa_bda_DestroyDescriptorPool;
    if (!strcmp(name, "vkAllocateDescriptorSets")) return (PFN_vkVoidFunction)wa_bda_AllocateDescriptorSets;
    if (!strcmp(name, "vkFreeDescriptorSets")) return (PFN_vkVoidFunction)wa_bda_FreeDescriptorSets;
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
