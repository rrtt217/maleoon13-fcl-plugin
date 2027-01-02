#pragma once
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
#define WA_MAX_STRIDE_VARIANTS 64u

static inline uint32_t wa_bucket(uint64_t h) {
    h ^= h >> 17;
    h *= 0xed5ad4bbULL;
    return (uint32_t)((h ^ (h >> 11)) & (WA_BUCKETS - 1u));
}

/* =========================================================================
 * Cached real vendor device procedures
 * ========================================================================= */

typedef struct WaProcs {
    PFN_vkDestroyRenderPass DestroyRenderPass;
    PFN_vkDestroyImageView DestroyImageView;
    PFN_vkDestroyBuffer DestroyBuffer;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkMapMemory MapMemory;
    PFN_vkUnmapMemory UnmapMemory;
    PFN_vkFlushMappedMemoryRanges FlushMappedMemoryRanges;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkBindBufferMemory2 BindBufferMemory2;
    PFN_vkCmdCopyBuffer CmdCopyBuffer;
    PFN_vkCmdCopyBuffer2 CmdCopyBuffer2;
    PFN_vkCmdUpdateBuffer CmdUpdateBuffer;
    PFN_vkCmdFillBuffer CmdFillBuffer;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    PFN_vkGetBufferDeviceAddress GetBufferDeviceAddress;
    PFN_vkCreateShaderModule CreateShaderModule;
    PFN_vkDestroyShaderModule DestroyShaderModule;
    PFN_vkCreatePipelineLayout CreatePipelineLayout;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines;
    PFN_vkDestroyPipeline DestroyPipeline;
    PFN_vkCmdBindPipeline CmdBindPipeline;
    PFN_vkCmdBindVertexBuffers CmdBindVertexBuffers;
    PFN_vkCmdBindVertexBuffers2 CmdBindVertexBuffers2;
    PFN_vkCmdSetViewport CmdSetViewport;
    PFN_vkCmdSetScissor CmdSetScissor;
    PFN_vkCmdSetViewportWithCount CmdSetViewportWithCount;
    PFN_vkCmdSetScissorWithCount CmdSetScissorWithCount;
    PFN_vkCmdSetRasterizerDiscardEnable CmdSetRasterizerDiscardEnable;
    PFN_vkCmdBeginRenderPass CmdBeginRenderPass;
    PFN_vkCmdBeginRenderPass2 CmdBeginRenderPass2;
    PFN_vkCmdNextSubpass CmdNextSubpass;
    PFN_vkCmdNextSubpass2 CmdNextSubpass2;
    PFN_vkCmdEndRenderPass CmdEndRenderPass;
    PFN_vkCmdEndRenderPass2 CmdEndRenderPass2;
    PFN_vkCmdBeginRendering CmdBeginRendering;
    PFN_vkCmdEndRendering CmdEndRendering;
    PFN_vkCmdDraw CmdDraw;
    PFN_vkCmdDrawIndexed CmdDrawIndexed;
    PFN_vkCmdDrawIndirect CmdDrawIndirect;
    PFN_vkCmdDrawIndexedIndirect CmdDrawIndexedIndirect;
    PFN_vkCmdDrawIndirectCount CmdDrawIndirectCount;
    PFN_vkCmdDrawIndexedIndirectCount CmdDrawIndexedIndirectCount;
    PFN_vkCmdClearAttachments CmdClearAttachments;
    PFN_vkCmdExecuteCommands CmdExecuteCommands;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdPipelineBarrier2 CmdPipelineBarrier2;
    PFN_vkCmdSetEvent CmdSetEvent;
    PFN_vkCmdResetEvent CmdResetEvent;
    PFN_vkCmdWaitEvents CmdWaitEvents;
    PFN_vkCmdWaitEvents2 CmdWaitEvents2;
} WaProcs;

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

typedef struct WaPendingRelease {
    uint64_t handle;
    WaHoldType type;
} WaPendingRelease;

typedef struct WaStrideVariant {
    uint16_t validMask;
    uint32_t strides[WA_MAX_VB_SLOTS];
    VkPipeline pipe;
    struct WaStrideVariant *next;
} WaStrideVariant;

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

/* =========================================================================
 * Shared globals (defined in wa_core.c)
 * ========================================================================= */

extern PFN_vkGetDeviceProcAddr g_wa_gdpa;
extern pthread_mutex_t g_waResLock;
extern pthread_rwlock_t g_waCbMapLock;
extern WaProcs g_waProcs;

extern volatile uint32_t g_waRiskRpCount;
extern volatile uint32_t g_waActiveRiskRpCount;
extern volatile uint32_t g_waActiveSuspendRpCount;
extern volatile uint32_t g_waGsPipeCount;
extern volatile uint32_t g_waIndirectBufCount;
extern volatile uint32_t g_waDynStridePipeCount;
extern volatile uint32_t g_waHoldCount;

extern WaDevState *g_waDevs;
extern WaRpRec *g_waRps[WA_BUCKETS];
extern WaImgRec *g_waImgs[WA_BUCKETS];
extern WaViewRec *g_waViews[WA_BUCKETS];
extern WaMemRec *g_waMems[WA_BUCKETS];
extern WaBufRec *g_waBufs[WA_BUCKETS];
extern WaPipeRec *g_waPipes[WA_BUCKETS];
extern WaHoldRec *g_waHolds[WA_BUCKETS];
extern WaCb *g_waCbs[WA_BUCKETS];

/* =========================================================================
 * Shared helpers in wa_core.c
 * ========================================================================= */

bool wa_suspend_split_enabled(void);
bool wa_dyn_stride_fix_enabled(void);
bool wa_dsl_fix_enabled(void);
bool wa_empty_rp_fix_enabled(void);
bool wa_gs_ind_fix_enabled(void);
bool wa_gs_ind_direct_enabled(void);

PFN_vkVoidFunction wa_proc2(VkDevice dev, const char *core, const char *ext);
PFN_vkVoidFunction wa_proc3(VkDevice dev, const char *a, const char *b, const char *c);
void wa_load_procs(VkDevice dev);

WaDevState *wa_get_dev_locked(VkDevice dev, bool create);
VkDevice wa_any_dev(void);
WaCb *wa_find_cb(VkCommandBuffer cb);
void wa_clear_cb_rp_risk(WaCb *c);
void wa_clear_cb_rp_suspend(WaCb *c);
void wa_reset_cb_state(WaCb *c);

bool wa_fmt_has_depth(VkFormat f);
bool wa_fmt_has_stencil(VkFormat f);
uint32_t wa_ds_load_planes(VkFormat fmt, bool depthLoad, bool stencilLoad);
bool wa_lookup_view(VkImageView view, VkFormat *outFmt, VkSampleCountFlagBits *outSamples);

/* =========================================================================
 * Module-internal entry points (wa_empty_rp.c)
 * ========================================================================= */

bool wa_emit_empty_rp_dummy_draw(WaCb *c);
void wa_restore_state_after_dummy(WaCb *c, bool insideRenderPass);

VKAPI_ATTR void VKAPI_CALL wa_DestroyRenderPass(VkDevice dev, VkRenderPass rp, const VkAllocationCallbacks *a);
VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRenderPass(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, VkSubpassContents contents);
VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRenderPass2(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, const VkSubpassBeginInfo *sbi);
VKAPI_ATTR void VKAPI_CALL wa_CmdNextSubpass(VkCommandBuffer cb, VkSubpassContents contents);
VKAPI_ATTR void VKAPI_CALL wa_CmdNextSubpass2(VkCommandBuffer cb, const VkSubpassBeginInfo *sbi, const VkSubpassEndInfo *sei);
VKAPI_ATTR void VKAPI_CALL wa_CmdEndRenderPass(VkCommandBuffer cb);
VKAPI_ATTR void VKAPI_CALL wa_CmdEndRenderPass2(VkCommandBuffer cb, const VkSubpassEndInfo *sei);
VKAPI_ATTR void VKAPI_CALL wa_CmdClearAttachments(VkCommandBuffer cb, uint32_t attachmentCount, const VkClearAttachment *pAttachments, uint32_t rectCount, const VkClearRect *pRects);
VKAPI_ATTR void VKAPI_CALL wa_CmdExecuteCommands(VkCommandBuffer cb, uint32_t count, const VkCommandBuffer *pSecondary);
VKAPI_ATTR void VKAPI_CALL wa_CmdSetRasterizerDiscardEnable(VkCommandBuffer cb, VkBool32 enable);

/* =========================================================================
 * Module-internal entry points (wa_gs_indirect.c)
 * ========================================================================= */

VkDeviceSize wa_lookup_buf_size(VkBuffer buf);

VKAPI_ATTR void VKAPI_CALL wa_DestroyBuffer(VkDevice dev, VkBuffer buf, const VkAllocationCallbacks *a);
VKAPI_ATTR VkResult VKAPI_CALL wa_AllocateMemory(VkDevice dev, const VkMemoryAllocateInfo *ai, const VkAllocationCallbacks *a, VkDeviceMemory *out);
VKAPI_ATTR void VKAPI_CALL wa_FreeMemory(VkDevice dev, VkDeviceMemory mem, const VkAllocationCallbacks *a);
VKAPI_ATTR VkResult VKAPI_CALL wa_MapMemory(VkDevice dev, VkDeviceMemory mem, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void **ppData);
VKAPI_ATTR void VKAPI_CALL wa_UnmapMemory(VkDevice dev, VkDeviceMemory mem);
VKAPI_ATTR VkResult VKAPI_CALL wa_FlushMappedMemoryRanges(VkDevice dev, uint32_t rangeCount, const VkMappedMemoryRange *pRanges);
VKAPI_ATTR VkResult VKAPI_CALL wa_BindBufferMemory(VkDevice dev, VkBuffer buf, VkDeviceMemory mem, VkDeviceSize memOffset);
VKAPI_ATTR VkResult VKAPI_CALL wa_BindBufferMemory2(VkDevice dev, uint32_t bindInfoCount, const VkBindBufferMemoryInfo *pBindInfos);
VKAPI_ATTR void VKAPI_CALL wa_CmdCopyBuffer(VkCommandBuffer cb, VkBuffer srcBuf, VkBuffer dstBuf, uint32_t regionCount, const VkBufferCopy *pRegions);
VKAPI_ATTR void VKAPI_CALL wa_CmdCopyBuffer2(VkCommandBuffer cb, const VkCopyBufferInfo2 *pInfo);
VKAPI_ATTR void VKAPI_CALL wa_CmdUpdateBuffer(VkCommandBuffer cb, VkBuffer dstBuf, VkDeviceSize dstOffset, VkDeviceSize dataSize, const void *pData);
VKAPI_ATTR void VKAPI_CALL wa_CmdFillBuffer(VkCommandBuffer cb, VkBuffer dstBuf, VkDeviceSize dstOffset, VkDeviceSize size, uint32_t data);
VKAPI_ATTR void VKAPI_CALL wa_UpdateDescriptorSets(VkDevice dev, uint32_t writeCount, const VkWriteDescriptorSet *pWrites, uint32_t copyCount, const VkCopyDescriptorSet *pCopies);
VKAPI_ATTR VkDeviceAddress VKAPI_CALL wa_GetBufferDeviceAddress(VkDevice dev, const VkBufferDeviceAddressInfo *pInfo);
VKAPI_ATTR void VKAPI_CALL wa_CmdDrawIndirectCount(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride);
VKAPI_ATTR void VKAPI_CALL wa_CmdDrawIndexedIndirectCount(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride);

/* =========================================================================
 * Module-internal entry points (wa_vertex_stride.c)
 * ========================================================================= */

bool wa_defer_destroy_handle(VkDevice dev, uint64_t handle, WaHoldType type);
void wa_execute_pending_releases(VkDevice dev, const WaPendingRelease *list, uint32_t count);
void wa_free_dyn_stride_tmpl(WaDynStrideTmpl *t, bool destroyVkObjects, bool releaseHolds);
void wa_reapply_vb2_state(WaCb *c);

VKAPI_ATTR void VKAPI_CALL wa_CmdBindVertexBuffers2(VkCommandBuffer cb, uint32_t firstBinding, uint32_t bindingCount, const VkBuffer *pBuffers, const VkDeviceSize *pOffsets, const VkDeviceSize *pSizes, const VkDeviceSize *pStrides);
VKAPI_ATTR void VKAPI_CALL wa_CmdSetViewport(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkViewport *vps);
VKAPI_ATTR void VKAPI_CALL wa_CmdSetScissor(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkRect2D *scs);
VKAPI_ATTR void VKAPI_CALL wa_CmdSetViewportWithCount(VkCommandBuffer cb, uint32_t count, const VkViewport *vps);
VKAPI_ATTR void VKAPI_CALL wa_CmdSetScissorWithCount(VkCommandBuffer cb, uint32_t count, const VkRect2D *scs);

/* =========================================================================
 * Module-internal entry points (wa_dyn_rendering.c)
 * ========================================================================= */

VKAPI_ATTR void VKAPI_CALL wa_CmdBeginRendering(VkCommandBuffer cb, const VkRenderingInfo *pRenderingInfo);
VKAPI_ATTR void VKAPI_CALL wa_CmdEndRendering(VkCommandBuffer cb);

/* =========================================================================
 * Module-internal entry points (wa_sync.c)
 * ========================================================================= */

VKAPI_ATTR void VKAPI_CALL wa_CmdPipelineBarrier(VkCommandBuffer cb, VkPipelineStageFlags srcStageMask, VkPipelineStageFlags dstStageMask, VkDependencyFlags dependencyFlags, uint32_t memoryBarrierCount, const VkMemoryBarrier *pMemoryBarriers, uint32_t bufferMemoryBarrierCount, const VkBufferMemoryBarrier *pBufferMemoryBarriers, uint32_t imageMemoryBarrierCount, const VkImageMemoryBarrier *pImageMemoryBarriers);
VKAPI_ATTR void VKAPI_CALL wa_CmdPipelineBarrier2(VkCommandBuffer cb, const VkDependencyInfo *pDependencyInfo);
VKAPI_ATTR void VKAPI_CALL wa_CmdWaitEvents(VkCommandBuffer cb, uint32_t eventCount, const VkEvent *pEvents, VkPipelineStageFlags srcStageMask, VkPipelineStageFlags dstStageMask, uint32_t memoryBarrierCount, const VkMemoryBarrier *pMemoryBarriers, uint32_t bufferMemoryBarrierCount, const VkBufferMemoryBarrier *pBufferMemoryBarriers, uint32_t imageMemoryBarrierCount, const VkImageMemoryBarrier *pImageMemoryBarriers);
VKAPI_ATTR void VKAPI_CALL wa_CmdSetEvent2(VkCommandBuffer cb, VkEvent event, const VkDependencyInfo *pDependencyInfo);
VKAPI_ATTR void VKAPI_CALL wa_CmdResetEvent2(VkCommandBuffer cb, VkEvent event, VkPipelineStageFlags2 stageMask);
VKAPI_ATTR void VKAPI_CALL wa_CmdWaitEvents2(VkCommandBuffer cb, uint32_t eventCount, const VkEvent *pEvents, const VkDependencyInfo *pDependencyInfos);
