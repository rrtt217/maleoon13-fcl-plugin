#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include "divisor_emul.h"
#include "fmt_sub.h"
#include "async_present.h"
#include "vendor_loader.h"
#include "spv_ac_merge.h"
#include "spv_struct_split.h"
#include "spv_sudot_fix.h"
#include "hvgr_workarounds.h"

static void log_msg(const char *s) { write(2, s, strlen(s)); }

typedef PFN_vkGetInstanceProcAddr GipaFn;
typedef PFN_vkGetDeviceProcAddr GdpaFn;
static GipaFn real_gipa = NULL;
static GdpaFn real_gdpa = NULL;
static void *real_lib = NULL;
static void *real_hmi = NULL;
static uint64_t g_real_inst = 0;
static VkDevice g_first_dev = NULL;
static PFN_vkEndCommandBuffer g_real_ecb = NULL;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

// Cached real device functions
static PFN_vkCreateDescriptorSetLayout real_CreateDescriptorSetLayout;
static PFN_vkDestroyDescriptorSetLayout real_DestroyDescriptorSetLayout;
static PFN_vkCreateDescriptorUpdateTemplate real_CreateDescriptorUpdateTemplate;
static PFN_vkDestroyDescriptorUpdateTemplate real_DestroyDescriptorUpdateTemplate;
static PFN_vkCreatePipelineLayout real_CreatePipelineLayout;
static PFN_vkDestroyPipelineLayout real_DestroyPipelineLayout;
static PFN_vkCreateDescriptorPool real_CreateDescriptorPool;
static PFN_vkDestroyDescriptorPool real_DestroyDescriptorPool;
static PFN_vkAllocateDescriptorSets real_AllocateDescriptorSets;
static PFN_vkFreeDescriptorSets real_FreeDescriptorSets;
static PFN_vkUpdateDescriptorSets real_UpdateDescriptorSets;
static PFN_vkCmdBindDescriptorSets real_CmdBindDescriptorSets;
static PFN_vkAllocateCommandBuffers real_AllocateCommandBuffers;
static PFN_vkFreeCommandBuffers real_FreeCommandBuffers;
static PFN_vkBeginCommandBuffer real_BeginCommandBuffer;
static PFN_vkResetCommandBuffer real_ResetCommandBuffer;
static PFN_vkCreateCommandPool real_CreateCommandPool;
static PFN_vkResetCommandPool real_ResetCommandPool;
static PFN_vkDestroyCommandPool real_DestroyCommandPool;
static PFN_vkGetDescriptorSetLayoutSupport real_GetDescriptorSetLayoutSupport;
static PFN_vkCreateImage real_CreateImage;
static PFN_vkDestroyImage real_DestroyImage;
static PFN_vkCreateImageView real_CreateImageView;
static PFN_vkCreateRenderPass real_CreateRenderPass;
static PFN_vkCreateRenderPass2 real_CreateRenderPass2;
static PFN_vkCreateShaderModule real_CreateShaderModule;
static PFN_vkDestroyShaderModule real_DestroyShaderModule;
static PFN_vkCreateComputePipelines real_CreateComputePipelines;
static PFN_vkGetQueryPoolResults real_GetQueryPoolResults;
static PFN_vkGetDeviceBufferMemoryRequirements real_GetDeviceBufferMemoryRequirements;
static PFN_vkGetDeviceImageMemoryRequirements real_GetDeviceImageMemoryRequirements;
static PFN_vkGetDeviceImageSparseMemoryRequirements real_GetDeviceImageSparseMemoryRequirements;

typedef VkResult (VKAPI_PTR *PFN_vkQueueSignalReleaseImageANDROID)(
    VkQueue queue, uint32_t waitSemaphoreCount, const VkSemaphore *pWaitSemaphores,
    VkImage image, int *pNativeFenceFd);
static PFN_vkQueueSignalReleaseImageANDROID real_QueueSignalReleaseImageANDROID = NULL;

static PFN_vkVoidFunction dev_proc(VkDevice dev, const char *name) {
    if (!real_gdpa) real_gdpa = (GdpaFn)dlsym(real_lib, "vkGetDeviceProcAddr");
    return real_gdpa ? real_gdpa(dev, name) : NULL;
}

static void init_dev_funcs(VkDevice dev) {
    if (real_gdpa) div_init(real_gdpa);
    if (real_CreateDescriptorSetLayout || !dev) return;
    if (real_gdpa) wa_init(real_gdpa, dev);
    real_CreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)dev_proc(dev, "vkCreateDescriptorSetLayout");
    real_DestroyDescriptorSetLayout = (PFN_vkDestroyDescriptorSetLayout)dev_proc(dev, "vkDestroyDescriptorSetLayout");
    real_CreateDescriptorUpdateTemplate = (PFN_vkCreateDescriptorUpdateTemplate)dev_proc(dev, "vkCreateDescriptorUpdateTemplate");
    if (!real_CreateDescriptorUpdateTemplate) real_CreateDescriptorUpdateTemplate = (PFN_vkCreateDescriptorUpdateTemplate)dev_proc(dev, "vkCreateDescriptorUpdateTemplateKHR");
    real_DestroyDescriptorUpdateTemplate = (PFN_vkDestroyDescriptorUpdateTemplate)dev_proc(dev, "vkDestroyDescriptorUpdateTemplate");
    if (!real_DestroyDescriptorUpdateTemplate) real_DestroyDescriptorUpdateTemplate = (PFN_vkDestroyDescriptorUpdateTemplate)dev_proc(dev, "vkDestroyDescriptorUpdateTemplateKHR");
    real_CreatePipelineLayout = (PFN_vkCreatePipelineLayout)dev_proc(dev, "vkCreatePipelineLayout");
    real_DestroyPipelineLayout = (PFN_vkDestroyPipelineLayout)dev_proc(dev, "vkDestroyPipelineLayout");
    real_CreateDescriptorPool = (PFN_vkCreateDescriptorPool)dev_proc(dev, "vkCreateDescriptorPool");
    real_DestroyDescriptorPool = (PFN_vkDestroyDescriptorPool)dev_proc(dev, "vkDestroyDescriptorPool");
    real_AllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)dev_proc(dev, "vkAllocateDescriptorSets");
    real_FreeDescriptorSets = (PFN_vkFreeDescriptorSets)dev_proc(dev, "vkFreeDescriptorSets");
    real_UpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)dev_proc(dev, "vkUpdateDescriptorSets");
    real_CmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)dev_proc(dev, "vkCmdBindDescriptorSets");
    real_AllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)dev_proc(dev, "vkAllocateCommandBuffers");
    real_FreeCommandBuffers = (PFN_vkFreeCommandBuffers)dev_proc(dev, "vkFreeCommandBuffers");
    real_BeginCommandBuffer = (PFN_vkBeginCommandBuffer)dev_proc(dev, "vkBeginCommandBuffer");
    real_ResetCommandBuffer = (PFN_vkResetCommandBuffer)dev_proc(dev, "vkResetCommandBuffer");
    real_CreateCommandPool = (PFN_vkCreateCommandPool)dev_proc(dev, "vkCreateCommandPool");
    real_ResetCommandPool = (PFN_vkResetCommandPool)dev_proc(dev, "vkResetCommandPool");
    real_DestroyCommandPool = (PFN_vkDestroyCommandPool)dev_proc(dev, "vkDestroyCommandPool");
    real_GetDescriptorSetLayoutSupport = (PFN_vkGetDescriptorSetLayoutSupport)dev_proc(dev, "vkGetDescriptorSetLayoutSupport");
    real_CreateImage = (PFN_vkCreateImage)dev_proc(dev, "vkCreateImage");
    real_DestroyImage = (PFN_vkDestroyImage)dev_proc(dev, "vkDestroyImage");
    real_CreateImageView = (PFN_vkCreateImageView)dev_proc(dev, "vkCreateImageView");
    real_CreateRenderPass = (PFN_vkCreateRenderPass)dev_proc(dev, "vkCreateRenderPass");
    real_CreateRenderPass2 = (PFN_vkCreateRenderPass2)dev_proc(dev, "vkCreateRenderPass2");
    real_CreateShaderModule = (PFN_vkCreateShaderModule)dev_proc(dev, "vkCreateShaderModule");
    real_DestroyShaderModule = (PFN_vkDestroyShaderModule)dev_proc(dev, "vkDestroyShaderModule");
    real_CreateComputePipelines = (PFN_vkCreateComputePipelines)dev_proc(dev, "vkCreateComputePipelines");
    real_GetQueryPoolResults = (PFN_vkGetQueryPoolResults)dev_proc(dev, "vkGetQueryPoolResults");
    real_GetDeviceBufferMemoryRequirements = (PFN_vkGetDeviceBufferMemoryRequirements)dev_proc(dev, "vkGetDeviceBufferMemoryRequirements");
    if (!real_GetDeviceBufferMemoryRequirements) real_GetDeviceBufferMemoryRequirements = (PFN_vkGetDeviceBufferMemoryRequirements)dev_proc(dev, "vkGetDeviceBufferMemoryRequirementsKHR");
    real_GetDeviceImageMemoryRequirements = (PFN_vkGetDeviceImageMemoryRequirements)dev_proc(dev, "vkGetDeviceImageMemoryRequirements");
    if (!real_GetDeviceImageMemoryRequirements) real_GetDeviceImageMemoryRequirements = (PFN_vkGetDeviceImageMemoryRequirements)dev_proc(dev, "vkGetDeviceImageMemoryRequirementsKHR");
    real_GetDeviceImageSparseMemoryRequirements = (PFN_vkGetDeviceImageSparseMemoryRequirements)dev_proc(dev, "vkGetDeviceImageSparseMemoryRequirements");
    if (!real_GetDeviceImageSparseMemoryRequirements) real_GetDeviceImageSparseMemoryRequirements = (PFN_vkGetDeviceImageSparseMemoryRequirements)dev_proc(dev, "vkGetDeviceImageSparseMemoryRequirementsKHR");
}

// --- Statistics (lock-free counters, 3s delta reporting) ---
uint32_t g_m13_stats[24] = {0};
static void inc_stat(int idx) { __sync_fetch_and_add(&g_m13_stats[idx], 1); }

void m13_stat_tick(void) {
    static pthread_mutex_t statLock = PTHREAD_MUTEX_INITIALIZER;
    static struct timespec last = {0, 0};
    if (pthread_mutex_trylock(&statLock) != 0) return;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (last.tv_sec == 0) { last = now; pthread_mutex_unlock(&statLock); return; }
    long dt = now.tv_sec - last.tv_sec;
    if (dt < 3) { pthread_mutex_unlock(&statLock); return; }
    last = now;
    uint32_t v[16];
    for (int i = 0; i < 16; i++) v[i] = __sync_lock_test_and_set(&g_m13_stats[i], 0);
    uint32_t syncPres = __sync_lock_test_and_set(&g_m13_stats[17], 0);
    uint32_t spvSplit = __sync_lock_test_and_set(&g_m13_stats[18], 0);
    uint32_t emptyRpFix = __sync_lock_test_and_set(&g_m13_stats[19], 0);
    uint32_t gsIndSplit = __sync_lock_test_and_set(&g_m13_stats[20], 0);
    uint32_t gsIndDir = __sync_lock_test_and_set(&g_m13_stats[21], 0);
    uint32_t spvAcMerge = __sync_lock_test_and_set(&g_m13_stats[22], 0);
    uint32_t dslFix = __sync_lock_test_and_set(&g_m13_stats[23], 0);
    pthread_mutex_unlock(&statLock);
    time_t wt = time(NULL);
    struct tm tmv;
    localtime_r(&wt, &tmv);
    char ts[16]; strftime(ts, sizeof(ts), "%H:%M:%S", &tmv);
    char b[512];
    int n = snprintf(b, sizeof(b),
        "[m13-stat %s +%lds] push(calls=%u w=%u reemit=%u reset=%u err=%u) bindDS=%u draws(d=%u idx=%u ind=%u iind=%u) divExp(d=%u i=%u miss=%u) pipeErr=%u submit=%u fmtSubst=%u spvAc=%u spvSplit=%u dslFix=%u emptyRp=%u gsDir=%u gsInd=%u syncPres=%u\n",
        ts, dt, v[0], v[1], v[2], v[3], v[5], v[4], v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13], v[14], v[15], spvAcMerge, spvSplit, dslFix, emptyRpFix, gsIndDir, gsIndSplit, syncPres);
    write(2, b, n);
}

// --- Push descriptor incremental emulation state ---
#define MAX_PUSH_SLOTS 16

typedef struct CachedWrite {
    VkWriteDescriptorSet w;
    VkDescriptorBufferInfo *bi;
    VkDescriptorImageInfo *ii;
    VkBufferView *bv;
    struct CachedWrite *next;
} CachedWrite;

typedef struct PushSlotCache {
    bool valid;
    VkDescriptorSetLayout layout;
    CachedWrite *writes;
} PushSlotCache;

typedef struct AllocSetNode {
    VkDescriptorPool pool;
    VkDescriptorSet set;
    struct AllocSetNode *next;
} AllocSetNode;

typedef struct CbState {
    VkCommandBuffer cb;
    VkDevice dev;
    VkCommandPool pool;
    AllocSetNode *sets;
    PushSlotCache pc[2][MAX_PUSH_SLOTS]; // [bindPointIdx: 0 graphics/0, 1 compute/other][set]
    VkPipelineLayout slotPl[2][MAX_PUSH_SLOTS];
    struct CbState *next;
} CbState;

typedef struct PushPoolNode {
    VkDescriptorPool pool;
    struct PushPoolNode *next;
} PushPoolNode;

typedef struct LayoutRec {
    VkDevice dev;
    VkDescriptorSetLayout layout;
    bool isPush;
    uint32_t bindingCount;
    VkDescriptorSetLayoutBinding *binds;
    struct LayoutRec *next;
} LayoutRec;

typedef struct PipeLayoutRec {
    VkDevice dev;
    VkPipelineLayout pl;
    uint32_t setCount;
    VkDescriptorSetLayout *layouts;
    uint32_t pcCount;
    VkPushConstantRange pc[8];
    struct PipeLayoutRec *next;
} PipeLayoutRec;

typedef struct PushTemplateRec {
    VkDevice dev;
    VkPipelineBindPoint bindPoint;
    VkPipelineLayout pipelineLayout;
    uint32_t set;
    uint32_t entryCount;
    VkDescriptorUpdateTemplateEntry *entries;
    struct PushTemplateRec *next;
} PushTemplateRec;

typedef struct DevState {
    VkDevice dev;
    PushPoolNode *pools;
    uint64_t enabledExtMask;
    struct DevState *next;
} DevState;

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

static uint64_t m13_cmd_required_ext_bit(const char *name) {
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

static DevState *get_dev_state(VkDevice dev, bool create);

static bool m13_dev_has_ext(VkDevice dev, uint64_t bit) {
    if (!dev || !bit) return false;
    pthread_mutex_lock(&g_lock);
    DevState *ds = get_dev_state(dev, false);
    bool ok = (ds != NULL) && ((ds->enabledExtMask & bit) != 0);
    pthread_mutex_unlock(&g_lock);
    return ok;
}

static VKAPI_ATTR void VKAPI_CALL m13_CmdSetLogicOpEXT(VkCommandBuffer cb, VkLogicOp logicOp) {
    (void)cb; (void)logicOp;
}

static VKAPI_ATTR void VKAPI_CALL m13_CmdSetPatchControlPointsEXT(VkCommandBuffer cb, uint32_t patchControlPoints) {
    (void)cb; (void)patchControlPoints;
}

#define M13_BUCKETS 256u
static inline uint32_t m13_bucket(uint64_t h) {
    h ^= h >> 17;
    h *= 0xed5ad4bbULL;
    return (uint32_t)((h ^ (h >> 11)) & (M13_BUCKETS - 1u));
}

static CbState *g_cbs[M13_BUCKETS] = {0};
static LayoutRec *g_layouts = NULL;
static PipeLayoutRec *g_pls[M13_BUCKETS] = {0};
static PushTemplateRec *g_pushTemplates = NULL;
static DevState *g_devs = NULL;
static volatile uint32_t g_pushLayoutCount = 0;
static volatile uint32_t g_pushTemplateCount = 0;

static int bp_index(VkPipelineBindPoint bp) { return (bp == VK_PIPELINE_BIND_POINT_COMPUTE) ? 1 : 0; }

static void cw_free_list(CachedWrite *w) {
    while (w) {
        CachedWrite *nx = w->next;
        free(w->bi); free(w->ii); free(w->bv); free(w);
        w = nx;
    }
}

static void clear_push_cache_slot(CbState *cs, int bpi, int slot, bool countStat) {
    PushSlotCache *pc = &cs->pc[bpi][slot];
    if (pc->valid || pc->writes) {
        cw_free_list(pc->writes);
        pc->writes = NULL; pc->valid = false; pc->layout = NULL;
        if (countStat) inc_stat(3);
    }
}

static void reset_cb_push_all(CbState *cs) {
    AllocSetNode *s = cs->sets;
    while (s) {
        AllocSetNode *nx = s->next;
        if (real_FreeDescriptorSets && cs->dev && s->pool) real_FreeDescriptorSets(cs->dev, s->pool, 1, &s->set);
        free(s); s = nx;
    }
    cs->sets = NULL;
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < MAX_PUSH_SLOTS; i++) {
            clear_push_cache_slot(cs, b, i, false);
            cs->slotPl[b][i] = VK_NULL_HANDLE;
        }
    }
}

static CbState *find_cb(VkCommandBuffer cb) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)cb);
    for (CbState *p = g_cbs[b]; p; p = p->next) if (p->cb == cb) return p;
    return NULL;
}

static CbState *ensure_cb(VkCommandBuffer cb, VkDevice dev) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)cb);
    for (CbState *p = g_cbs[b]; p; p = p->next) if (p->cb == cb) return p;
    CbState *p = (CbState*)calloc(1, sizeof(CbState));
    p->cb = cb; p->dev = dev;
    p->next = g_cbs[b]; g_cbs[b] = p;
    return p;
}

static PipeLayoutRec *find_pl(VkPipelineLayout pl) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)pl);
    for (PipeLayoutRec *p = g_pls[b]; p; p = p->next) if (p->pl == pl) return p;
    return NULL;
}

static DevState *get_dev_state(VkDevice dev, bool create) {
    for (DevState *d = g_devs; d; d = d->next) if (d->dev == dev) return d;
    if (!create) return NULL;
    DevState *d = (DevState*)calloc(1, sizeof(DevState));
    d->dev = dev;
    d->next = g_devs; g_devs = d;
    return d;
}

static VkDescriptorPool create_push_pool(VkDevice dev) {
    VkDescriptorPoolSize sizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 2048 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8192 },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4096 },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4096 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 2048 },
        { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 2048 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 8192 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8192 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1024 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1024 },
        { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 512 },
    };
    VkDescriptorPoolCreateInfo pci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = 2048;
    pci.poolSizeCount = sizeof(sizes)/sizeof(sizes[0]);
    pci.pPoolSizes = sizes;
    VkDescriptorPool pool = NULL;
    if (real_CreateDescriptorPool(dev, &pci, NULL, &pool) != VK_SUCCESS) return NULL;
    DevState *ds = get_dev_state(dev, true);
    PushPoolNode *pn = (PushPoolNode*)calloc(1, sizeof(PushPoolNode));
    pn->pool = pool; pn->next = ds->pools; ds->pools = pn;
    return pool;
}

static VkDescriptorPool alloc_push_set(VkDevice dev, VkDescriptorSetLayout dsl, VkDescriptorSet *outSet) {
    DevState *ds = get_dev_state(dev, true);
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorSetCount = 1; ai.pSetLayouts = &dsl;
    for (PushPoolNode *pn = ds->pools; pn; pn = pn->next) {
        ai.descriptorPool = pn->pool;
        if (real_AllocateDescriptorSets(dev, &ai, outSet) == VK_SUCCESS) return pn->pool;
    }
    VkDescriptorPool pool = create_push_pool(dev);
    if (!pool) return NULL;
    ai.descriptorPool = pool;
    if (real_AllocateDescriptorSets(dev, &ai, outSet) != VK_SUCCESS) return NULL;
    return pool;
}

static CachedWrite *cw_make_copy(const VkWriteDescriptorSet *src) {
    CachedWrite *c = (CachedWrite*)calloc(1, sizeof(CachedWrite));
    c->w = *src;
    c->w.dstSet = VK_NULL_HANDLE;
    c->w.pNext = NULL; // MC push writes have NULL pNext
    c->w.pBufferInfo = NULL; c->w.pImageInfo = NULL; c->w.pTexelBufferView = NULL;
    uint32_t n = src->descriptorCount ? src->descriptorCount : 1;
    if (src->pBufferInfo) {
        c->bi = (VkDescriptorBufferInfo*)malloc(sizeof(VkDescriptorBufferInfo) * n);
        memcpy(c->bi, src->pBufferInfo, sizeof(VkDescriptorBufferInfo) * n);
        c->w.pBufferInfo = c->bi;
    }
    if (src->pImageInfo) {
        c->ii = (VkDescriptorImageInfo*)malloc(sizeof(VkDescriptorImageInfo) * n);
        memcpy(c->ii, src->pImageInfo, sizeof(VkDescriptorImageInfo) * n);
        c->w.pImageInfo = c->ii;
    }
    if (src->pTexelBufferView) {
        c->bv = (VkBufferView*)malloc(sizeof(VkBufferView) * n);
        memcpy(c->bv, src->pTexelBufferView, sizeof(VkBufferView) * n);
        c->w.pTexelBufferView = c->bv;
    }
    return c;
}

// --- Forward decls ---
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL m13_GetInstanceProcAddr(VkInstance inst, const char *name);
static void ensure_loaded(void);
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL m13_GetDeviceProcAddr(VkDevice dev, const char *name);

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDescriptorSetLayout(VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci, const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    init_dev_funcs(dev);
    if (!ci) return real_CreateDescriptorSetLayout(dev, ci, a, out);
    VkDescriptorSetLayoutCreateInfo local = *ci;
    bool isPush = (ci->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR) != 0;
    local.flags = ci->flags & ~(VkDescriptorSetLayoutCreateFlags)VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    wa_sanitize_dsl_create_info(&local);
    VkResult r = real_CreateDescriptorSetLayout(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out && isPush) {
        pthread_mutex_lock(&g_lock);
        LayoutRec *rec = (LayoutRec*)calloc(1, sizeof(LayoutRec));
        rec->dev = dev; rec->layout = *out; rec->isPush = true;
        rec->bindingCount = ci->bindingCount;
        if (ci->bindingCount && ci->pBindings) {
            rec->binds = (VkDescriptorSetLayoutBinding*)calloc(ci->bindingCount, sizeof(VkDescriptorSetLayoutBinding));
            memcpy(rec->binds, ci->pBindings, sizeof(VkDescriptorSetLayoutBinding) * ci->bindingCount);
        }
        rec->next = g_layouts; g_layouts = rec;
        __atomic_add_fetch(&g_pushLayoutCount, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_lock);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyDescriptorSetLayout(VkDevice dev, VkDescriptorSetLayout layout, const VkAllocationCallbacks *a) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_lock);
        LayoutRec **pp = &g_layouts;
        while (*pp) {
            if ((*pp)->layout == layout) {
                LayoutRec *tmp = *pp; *pp = tmp->next;
                free(tmp->binds); free(tmp);
                __atomic_sub_fetch(&g_pushLayoutCount, 1, __ATOMIC_RELEASE);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_lock);
    }
    if (real_DestroyDescriptorSetLayout) real_DestroyDescriptorSetLayout(dev, layout, a);
}

static void VKAPI_CALL m13_GetDescriptorSetLayoutSupport(VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci, VkDescriptorSetLayoutSupport *sup) {
    init_dev_funcs(dev);
    if (!real_GetDescriptorSetLayoutSupport) return;
    if (!ci) { real_GetDescriptorSetLayoutSupport(dev, ci, sup); return; }
    VkDescriptorSetLayoutCreateInfo local = *ci;
    bool isPush = (ci->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR) != 0;
    local.flags = ci->flags & ~(VkDescriptorSetLayoutCreateFlags)VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    wa_sanitize_dsl_create_info(&local);
    real_GetDescriptorSetLayoutSupport(dev, &local, sup);
    if (isPush) sup->supported = VK_TRUE;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreatePipelineLayout(VkDevice dev, const VkPipelineLayoutCreateInfo *ci, const VkAllocationCallbacks *a, VkPipelineLayout *out) {
    init_dev_funcs(dev);
    VkResult r = real_CreatePipelineLayout(dev, ci, a, out);
    if (r == VK_SUCCESS && out && *out) {
        pthread_mutex_lock(&g_lock);
        PipeLayoutRec *pr = (PipeLayoutRec*)calloc(1, sizeof(PipeLayoutRec));
        pr->dev = dev; pr->pl = *out; pr->setCount = ci->setLayoutCount;
        pr->layouts = (VkDescriptorSetLayout*)calloc(pr->setCount + 1, sizeof(VkDescriptorSetLayout));
        for (uint32_t i = 0; i < pr->setCount; i++) pr->layouts[i] = ci->pSetLayouts[i];
        pr->pcCount = ci->pushConstantRangeCount < 8 ? ci->pushConstantRangeCount : 8;
        if (pr->pcCount && ci->pPushConstantRanges) memcpy(pr->pc, ci->pPushConstantRanges, sizeof(VkPushConstantRange) * pr->pcCount);
        uint32_t b = m13_bucket((uint64_t)(uintptr_t)pr->pl);
        pr->next = g_pls[b]; g_pls[b] = pr;
        pthread_mutex_unlock(&g_lock);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyPipelineLayout(VkDevice dev, VkPipelineLayout pl, const VkAllocationCallbacks *a) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)pl);
    pthread_mutex_lock(&g_lock);
    PipeLayoutRec **pp = &g_pls[b];
    while (*pp) {
        if ((*pp)->pl == pl) { PipeLayoutRec *tmp = *pp; *pp = tmp->next; free(tmp->layouts); free(tmp); break; }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_lock);
    if (pl && wa_defer_destroy_pipeline_layout(dev, pl)) return;
    if (real_DestroyPipelineLayout) real_DestroyPipelineLayout(dev, pl, a);
}

static VKAPI_ATTR void VKAPI_CALL m13_CmdPushDescriptorSetKHR(VkCommandBuffer cb, VkPipelineBindPoint bindPoint,
                                                              VkPipelineLayout pl, uint32_t set,
                                                              uint32_t writeCount, const VkWriteDescriptorSet *pWrites) {
    init_dev_funcs(g_first_dev);
    int bpi = bp_index(bindPoint);

    wa_on_write_descriptors(writeCount, pWrites);
    pthread_mutex_lock(&g_lock);
    CbState *cs = find_cb(cb);
    PipeLayoutRec *pr = find_pl(pl);
    if (!cs || !pr || set >= pr->setCount || set >= MAX_PUSH_SLOTS || !cs->dev || !cs->dev) {
        // try fallback device
        if (cs && !cs->dev && g_first_dev) cs->dev = g_first_dev;
    }
    if (!cs || !pr || set >= pr->setCount || set >= MAX_PUSH_SLOTS || !cs->dev) {
        pthread_mutex_unlock(&g_lock);
        inc_stat(5); m13_stat_tick();
        log_msg("[m13] push missing tracking info\n");
        return;
    }
    VkDevice dev = cs->dev;
    VkDescriptorSetLayout dsl = pr->layouts[set];
    if (!dsl) { pthread_mutex_unlock(&g_lock); inc_stat(5); m13_stat_tick(); return; }

    // Layout change at this set -> poison previous push contents at this set
    PushSlotCache *pc = &cs->pc[bpi][set];
    if (pc->valid && pc->layout != dsl) {
        clear_push_cache_slot(cs, bpi, set, true);
    }

    // Merge incoming writes into incremental cache (keyed by dstBinding & dstArrayElement)
    for (uint32_t i = 0; i < writeCount; i++) {
        const VkWriteDescriptorSet *src = &pWrites[i];
        if (src->pNext != NULL) continue; // rare extension write: don't cache stale pNext
        CachedWrite **pp = &pc->writes;
        CachedWrite *found = NULL;
        while (*pp) {
            if ((*pp)->w.dstBinding == src->dstBinding && (*pp)->w.dstArrayElement == src->dstArrayElement) {
                found = *pp; *pp = found->next; found->next = NULL; cw_free_list(found); break;
            }
            pp = &(*pp)->next;
        }
        CachedWrite *nc = cw_make_copy(src);
        // append at end
        CachedWrite **tail = &pc->writes;
        while (*tail) tail = &(*tail)->next;
        *tail = nc;
    }
    pc->valid = true;
    pc->layout = dsl;
    cs->slotPl[bpi][set] = pl;

    // Count total writes to emit from merged cache
    uint32_t totalW = 0;
    for (CachedWrite *w = pc->writes; w; w = w->next) totalW++;

    VkDescriptorSet realSet = NULL;
    VkDescriptorPool pool = alloc_push_set(dev, dsl, &realSet);
    if (!pool || !realSet || totalW == 0) {
        pthread_mutex_unlock(&g_lock);
        inc_stat(5); m13_stat_tick();
        log_msg("[m13] push pool alloc failed or 0 writes\n");
        return;
    }
    AllocSetNode *an = (AllocSetNode*)malloc(sizeof(AllocSetNode));
    an->pool = pool; an->set = realSet; an->next = cs->sets; cs->sets = an;

    // Build emit array using stack fast-path when small; update descriptor set while holding pool/cb consistency
    uint32_t capW = totalW + writeCount;
    VkWriteDescriptorSet emitStack[32];
    VkWriteDescriptorSet *emit = (capW <= 32) ? emitStack : (VkWriteDescriptorSet*)malloc(sizeof(VkWriteDescriptorSet) * capW);
    uint32_t k = 0;
    for (CachedWrite *w = pc->writes; w && k < totalW; w = w->next) {
        emit[k] = w->w;
        emit[k].dstSet = realSet;
        k++;
    }
    for (uint32_t i = 0; i < writeCount; i++) {
        if (pWrites[i].pNext != NULL) {
            emit[k] = pWrites[i]; emit[k].dstSet = realSet; k++;
        }
    }
    if (k > 0) real_UpdateDescriptorSets(dev, k, emit, 0, NULL);
    pthread_mutex_unlock(&g_lock);

    inc_stat(0);
    __sync_fetch_and_add(&g_m13_stats[1], writeCount);
    if (totalW > writeCount) __sync_fetch_and_add(&g_m13_stats[2], totalW - writeCount);
    m13_stat_tick();

    if (emit != emitStack) free(emit);
    real_CmdBindDescriptorSets(cb, bindPoint, pl, set, 1, &realSet, 0, NULL);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDescriptorUpdateTemplate(
    VkDevice dev, const VkDescriptorUpdateTemplateCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorUpdateTemplate *out) {
    init_dev_funcs(dev);
    if (!ci || !out) return VK_ERROR_INITIALIZATION_FAILED;
    if (ci->templateType == VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR) {
        PushTemplateRec *tr = (PushTemplateRec*)calloc(1, sizeof(PushTemplateRec));
        if (!tr) return VK_ERROR_OUT_OF_HOST_MEMORY;
        tr->dev = dev;
        tr->bindPoint = ci->pipelineBindPoint;
        tr->pipelineLayout = ci->pipelineLayout;
        tr->set = ci->set;
        tr->entryCount = ci->descriptorUpdateEntryCount;
        if (tr->entryCount > 0 && ci->pDescriptorUpdateEntries) {
            tr->entries = (VkDescriptorUpdateTemplateEntry*)malloc(
                sizeof(VkDescriptorUpdateTemplateEntry) * tr->entryCount);
            if (!tr->entries) { free(tr); return VK_ERROR_OUT_OF_HOST_MEMORY; }
            memcpy(tr->entries, ci->pDescriptorUpdateEntries,
                   sizeof(VkDescriptorUpdateTemplateEntry) * tr->entryCount);
        }
        pthread_mutex_lock(&g_lock);
        tr->next = g_pushTemplates;
        g_pushTemplates = tr;
        __atomic_add_fetch(&g_pushTemplateCount, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_lock);
        *out = (VkDescriptorUpdateTemplate)(uintptr_t)tr;
        return VK_SUCCESS;
    }
    if (!real_CreateDescriptorUpdateTemplate) return VK_ERROR_INITIALIZATION_FAILED;
    return real_CreateDescriptorUpdateTemplate(dev, ci, a, out);
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyDescriptorUpdateTemplate(
    VkDevice dev, VkDescriptorUpdateTemplate tmpl, const VkAllocationCallbacks *a) {
    if (!tmpl) return;
    if (__atomic_load_n(&g_pushTemplateCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_lock);
        PushTemplateRec **pp = &g_pushTemplates;
        while (*pp) {
            if ((VkDescriptorUpdateTemplate)(uintptr_t)(*pp) == tmpl) {
                PushTemplateRec *tmp = *pp;
                *pp = tmp->next;
                __atomic_sub_fetch(&g_pushTemplateCount, 1, __ATOMIC_RELEASE);
                pthread_mutex_unlock(&g_lock);
                free(tmp->entries);
                free(tmp);
                return;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_lock);
    }
    if (real_DestroyDescriptorUpdateTemplate) real_DestroyDescriptorUpdateTemplate(dev, tmpl, a);
}

static bool desc_type_is_image(VkDescriptorType dt) {
    return dt == VK_DESCRIPTOR_TYPE_SAMPLER ||
           dt == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
           dt == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
           dt == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ||
           dt == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
}

static bool desc_type_is_buffer(VkDescriptorType dt) {
    return dt == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
           dt == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
           dt == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC ||
           dt == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
}

static bool desc_type_is_texel(VkDescriptorType dt) {
    return dt == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER ||
           dt == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
}

static VKAPI_ATTR void VKAPI_CALL m13_CmdPushDescriptorSetWithTemplateKHR(
    VkCommandBuffer cb, VkDescriptorUpdateTemplate tmpl,
    VkPipelineLayout pl, uint32_t set, const void *pData) {
    if (!tmpl || !pData) return;
    if (__atomic_load_n(&g_pushTemplateCount, __ATOMIC_ACQUIRE) == 0) return;

    VkPipelineBindPoint bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    uint32_t entryCount = 0;
    VkDescriptorUpdateTemplateEntry entriesStack[32];
    VkDescriptorUpdateTemplateEntry *entries = entriesStack;

    pthread_mutex_lock(&g_lock);
    PushTemplateRec *found = NULL;
    for (PushTemplateRec *p = g_pushTemplates; p; p = p->next) {
        if ((VkDescriptorUpdateTemplate)(uintptr_t)p == tmpl) { found = p; break; }
    }
    if (found) {
        bindPoint = found->bindPoint;
        entryCount = found->entryCount;
        if (entryCount > 32) {
            entries = (VkDescriptorUpdateTemplateEntry*)malloc(
                sizeof(VkDescriptorUpdateTemplateEntry) * entryCount);
        }
        if (entries && entryCount > 0 && found->entries) {
            memcpy(entries, found->entries, sizeof(VkDescriptorUpdateTemplateEntry) * entryCount);
        } else if (!entries) {
            entryCount = 0;
        }
    }
    pthread_mutex_unlock(&g_lock);

    if (!found || entryCount == 0) {
        if (entries && entries != entriesStack) free(entries);
        return;
    }

    VkWriteDescriptorSet writesStack[32];
    VkWriteDescriptorSet *writes = (entryCount <= 32)
        ? writesStack
        : (VkWriteDescriptorSet*)malloc(sizeof(VkWriteDescriptorSet) * entryCount);
    if (!writes) {
        if (entries != entriesStack) free(entries);
        return;
    }

    // Track any temporary unpacked arrays (when descriptorCount > 1 with non-contiguous stride)
    // and inline uniform block pNext nodes.
    void *tmpAllocsStack[32];
    void **tmpAllocs = (entryCount <= 32) ? tmpAllocsStack : (void**)malloc(sizeof(void*) * entryCount);
    uint32_t tmpAllocCount = 0;

    VkWriteDescriptorSetInlineUniformBlock inlineStack[8];
    VkWriteDescriptorSetInlineUniformBlock *inlineNodes = inlineStack;
    uint32_t inlineCap = 8, inlineCount = 0;
    for (uint32_t i = 0; i < entryCount; i++) {
        if (entries[i].descriptorType == VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK) inlineCount++;
    }
    if (inlineCount > inlineCap) {
        inlineNodes = (VkWriteDescriptorSetInlineUniformBlock*)malloc(
            sizeof(VkWriteDescriptorSetInlineUniformBlock) * inlineCount);
    }
    uint32_t inlineIdx = 0;

    uint32_t writeCount = 0;
    const uint8_t *baseData = (const uint8_t*)pData;

    for (uint32_t i = 0; i < entryCount; i++) {
        const VkDescriptorUpdateTemplateEntry *e = &entries[i];
        if (e->descriptorCount == 0) continue;
        const uint8_t *src = baseData + e->offset;

        VkWriteDescriptorSet *w = &writes[writeCount];
        memset(w, 0, sizeof(*w));
        w->sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w->dstBinding = e->dstBinding;
        w->dstArrayElement = e->dstArrayElement;
        w->descriptorCount = e->descriptorCount;
        w->descriptorType = e->descriptorType;

        if (desc_type_is_image(e->descriptorType)) {
            if (e->descriptorCount == 1 || e->stride == sizeof(VkDescriptorImageInfo)) {
                w->pImageInfo = (const VkDescriptorImageInfo*)src;
            } else {
                VkDescriptorImageInfo *arr = (VkDescriptorImageInfo*)malloc(
                    sizeof(VkDescriptorImageInfo) * e->descriptorCount);
                if (!arr) continue;
                for (uint32_t j = 0; j < e->descriptorCount; j++) {
                    memcpy(&arr[j], src + (size_t)j * e->stride, sizeof(VkDescriptorImageInfo));
                }
                w->pImageInfo = arr;
                if (tmpAllocs) tmpAllocs[tmpAllocCount++] = arr;
            }
            writeCount++;
        } else if (desc_type_is_buffer(e->descriptorType)) {
            if (e->descriptorCount == 1 || e->stride == sizeof(VkDescriptorBufferInfo)) {
                w->pBufferInfo = (const VkDescriptorBufferInfo*)src;
            } else {
                VkDescriptorBufferInfo *arr = (VkDescriptorBufferInfo*)malloc(
                    sizeof(VkDescriptorBufferInfo) * e->descriptorCount);
                if (!arr) continue;
                for (uint32_t j = 0; j < e->descriptorCount; j++) {
                    memcpy(&arr[j], src + (size_t)j * e->stride, sizeof(VkDescriptorBufferInfo));
                }
                w->pBufferInfo = arr;
                if (tmpAllocs) tmpAllocs[tmpAllocCount++] = arr;
            }
            writeCount++;
        } else if (desc_type_is_texel(e->descriptorType)) {
            if (e->descriptorCount == 1 || e->stride == sizeof(VkBufferView)) {
                w->pTexelBufferView = (const VkBufferView*)src;
            } else {
                VkBufferView *arr = (VkBufferView*)malloc(sizeof(VkBufferView) * e->descriptorCount);
                if (!arr) continue;
                for (uint32_t j = 0; j < e->descriptorCount; j++) {
                    memcpy(&arr[j], src + (size_t)j * e->stride, sizeof(VkBufferView));
                }
                w->pTexelBufferView = arr;
                if (tmpAllocs) tmpAllocs[tmpAllocCount++] = arr;
            }
            writeCount++;
        } else if (e->descriptorType == VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK && inlineNodes) {
            VkWriteDescriptorSetInlineUniformBlock *inb = &inlineNodes[inlineIdx++];
            inb->sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_INLINE_UNIFORM_BLOCK;
            inb->pNext = NULL;
            inb->dataSize = e->descriptorCount;
            inb->pData = src;
            w->pNext = inb;
            writeCount++;
        }
    }

    if (writeCount > 0) {
        m13_CmdPushDescriptorSetKHR(cb, bindPoint, pl, set, writeCount, writes);
    }

    for (uint32_t i = 0; i < tmpAllocCount; i++) free(tmpAllocs[i]);
    if (tmpAllocs && tmpAllocs != tmpAllocsStack) free(tmpAllocs);
    if (inlineNodes && inlineNodes != inlineStack) free(inlineNodes);
    if (writes != writesStack) free(writes);
    if (entries != entriesStack) free(entries);
}

static VKAPI_ATTR void VKAPI_CALL m13_CmdBindDescriptorSets(VkCommandBuffer cb, VkPipelineBindPoint bindPoint,
                                                            VkPipelineLayout pl, uint32_t firstSet, uint32_t count,
                                                            const VkDescriptorSet *pSets, uint32_t dynCount, const uint32_t *pDyn) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) == 0 && real_CmdBindDescriptorSets) {
        inc_stat(4);
        real_CmdBindDescriptorSets(cb, bindPoint, pl, firstSet, count, pSets, dynCount, pDyn);
        return;
    }
    init_dev_funcs(g_first_dev);
    int bpi = bp_index(bindPoint);
    inc_stat(4);
    pthread_mutex_lock(&g_lock);
    CbState *cs = find_cb(cb);
    PipeLayoutRec *pr = find_pl(pl);
    if (cs) {
        for (uint32_t i = 0; i < count && (firstSet + i) < MAX_PUSH_SLOTS; i++) {
            cs->slotPl[bpi][firstSet + i] = pl;
        }
        // Disturbance rule approximation: any cached push slot whose layout in this pipeline layout differs
        // from the layout it was pushed with is disturbed (incompatible layout); slots directly bound also replaced.
        for (uint32_t s = 0; s < MAX_PUSH_SLOTS; s++) {
            PushSlotCache *pc = &cs->pc[bpi][s];
            if (!pc->valid) continue;
            VkDescriptorSetLayout newL = (pr && s < pr->setCount) ? pr->layouts[s] : NULL;
            bool directlyBound = (s >= firstSet && s < firstSet + count);
            if (directlyBound || newL != pc->layout) {
                clear_push_cache_slot(cs, bpi, s, true);
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (real_CmdBindDescriptorSets) real_CmdBindDescriptorSets(cb, bindPoint, pl, firstSet, count, pSets, dynCount, pDyn);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_AllocateCommandBuffers(VkDevice dev, const VkCommandBufferAllocateInfo *ai, VkCommandBuffer *cbs) {
    init_dev_funcs(dev);
    if (!g_first_dev) g_first_dev = dev;
    VkResult r = real_AllocateCommandBuffers(dev, ai, cbs);
    if (r == VK_SUCCESS) {
        pthread_mutex_lock(&g_lock);
        for (uint32_t i = 0; i < ai->commandBufferCount; i++) {
            CbState *cs = ensure_cb(cbs[i], dev);
            cs->pool = ai->commandPool;
        }
        pthread_mutex_unlock(&g_lock);
        div_on_allocate_cbs(dev, ai->commandPool, cbs, ai->commandBufferCount);
        wa_on_allocate_cbs(dev, ai->commandPool, cbs, ai->commandBufferCount);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_FreeCommandBuffers(VkDevice dev, VkCommandPool pool, uint32_t count, const VkCommandBuffer *cbs) {
    div_on_free_cbs(dev, cbs, count);
    wa_on_free_cbs(dev, cbs, count);
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = m13_bucket((uint64_t)(uintptr_t)cbs[i]);
        CbState **pp = &g_cbs[b];
        while (*pp) {
            if ((*pp)->cb == cbs[i]) { CbState *tmp = *pp; *pp = tmp->next; reset_cb_push_all(tmp); free(tmp); break; }
            pp = &(*pp)->next;
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (real_FreeCommandBuffers) real_FreeCommandBuffers(dev, pool, count, cbs);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_BeginCommandBuffer(VkCommandBuffer cb, const VkCommandBufferBeginInfo *bi) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_lock);
        CbState *cs = find_cb(cb);
        if (cs) reset_cb_push_all(cs);
        pthread_mutex_unlock(&g_lock);
    }
    div_on_begin_cb(cb);
    wa_on_begin_cb(cb, bi ? bi->flags : 0);
    VkCommandBufferBeginInfo localBi;
    VkCommandBufferInheritanceInfo localInh;
    VkCommandBufferInheritanceRenderingInfo localInhRend;
    const VkCommandBufferBeginInfo *useBi =
        wa_sanitize_begin_cb_info(bi, &localBi, &localInh, &localInhRend) ? &localBi : bi;
    return real_BeginCommandBuffer ? real_BeginCommandBuffer(cb, useBi) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_ResetCommandBuffer(VkCommandBuffer cb, VkCommandBufferResetFlags flags) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_lock);
        CbState *cs = find_cb(cb);
        if (cs) reset_cb_push_all(cs);
        pthread_mutex_unlock(&g_lock);
    }
    div_on_begin_cb(cb);
    wa_on_begin_cb(cb, 0);
    return real_ResetCommandBuffer ? real_ResetCommandBuffer(cb, flags) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_EndCommandBuffer(VkCommandBuffer cb) {
    div_on_end_cb(cb);
    if (!g_real_ecb && g_first_dev) g_real_ecb = (PFN_vkEndCommandBuffer)dev_proc(g_first_dev, "vkEndCommandBuffer");
    return g_real_ecb ? g_real_ecb(cb) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateCommandPool(VkDevice dev, const VkCommandPoolCreateInfo *ci, const VkAllocationCallbacks *a, VkCommandPool *out) {
    init_dev_funcs(dev);
    if (!real_CreateCommandPool) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = real_CreateCommandPool(dev, ci, a, out);
    if (r == VK_SUCCESS && out && *out && ci) {
        div_on_create_command_pool(dev, *out, ci->queueFamilyIndex);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_ResetCommandPool(VkDevice dev, VkCommandPool pool, VkCommandPoolResetFlags flags) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_lock);
        for (uint32_t b = 0; b < M13_BUCKETS; b++) {
            for (CbState *p = g_cbs[b]; p; p = p->next) if (p->dev == dev && p->pool == pool) reset_cb_push_all(p);
        }
        pthread_mutex_unlock(&g_lock);
    }
    div_on_reset_command_pool(dev, pool);
    wa_on_reset_command_pool(dev, pool);
    return real_ResetCommandPool ? real_ResetCommandPool(dev, pool, flags) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyCommandPool(VkDevice dev, VkCommandPool pool, const VkAllocationCallbacks *a) {
    div_on_destroy_command_pool(dev, pool);
    wa_on_destroy_command_pool(dev, pool);
    pthread_mutex_lock(&g_lock);
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        CbState **pp = &g_cbs[b];
        while (*pp) {
            if ((*pp)->dev == dev && (*pp)->pool == pool) {
                CbState *tmp = *pp; *pp = tmp->next;
                reset_cb_push_all(tmp);
                free(tmp);
            } else pp = &(*pp)->next;
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (real_DestroyCommandPool) real_DestroyCommandPool(dev, pool, a);
}

static void cleanup_sub_images_for_device(VkDevice dev);
static void cleanup_mods_for_device(VkDevice dev);

static VKAPI_ATTR void VKAPI_CALL m13_DestroyDevice(VkDevice dev, const VkAllocationCallbacks *a) {
    div_on_destroy_device(dev);
    wa_on_destroy_device(dev);
    pthread_mutex_lock(&g_lock);
    DevState **dp = &g_devs; DevState *ds = NULL;
    while (*dp) { if ((*dp)->dev == dev) { ds = *dp; *dp = (*dp)->next; break; } else dp = &(*dp)->next; }
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        CbState **cp = &g_cbs[b];
        while (*cp) { if ((*cp)->dev == dev) { CbState *t = *cp; *cp = t->next; reset_cb_push_all(t); free(t); } else cp = &(*cp)->next; }
        PipeLayoutRec **plp = &g_pls[b];
        while (*plp) { if ((*plp)->dev == dev) { PipeLayoutRec *t = *plp; *plp = t->next; free(t->layouts); free(t); } else plp = &(*plp)->next; }
    }
    LayoutRec **lp = &g_layouts;
    while (*lp) {
        if ((*lp)->dev == dev) {
            LayoutRec *t = *lp; *lp = t->next; free(t->binds); free(t);
            __atomic_sub_fetch(&g_pushLayoutCount, 1, __ATOMIC_RELEASE);
        } else lp = &(*lp)->next;
    }
    PushTemplateRec **tp = &g_pushTemplates;
    while (*tp) {
        if ((*tp)->dev == dev) {
            PushTemplateRec *t = *tp; *tp = t->next; free(t->entries); free(t);
            __atomic_sub_fetch(&g_pushTemplateCount, 1, __ATOMIC_RELEASE);
        } else tp = &(*tp)->next;
    }
    bool noDevsLeft = false;
    if (g_first_dev == dev) g_first_dev = g_devs ? g_devs->dev : NULL;
    noDevsLeft = (g_devs == NULL);
    pthread_mutex_unlock(&g_lock);

    if (noDevsLeft) m13_async_present_detach_all();
    cleanup_sub_images_for_device(dev);
    cleanup_mods_for_device(dev);

    if (ds) {
        for (PushPoolNode *pn = ds->pools; pn;) { PushPoolNode *nx = pn->next; if (real_DestroyDescriptorPool) real_DestroyDescriptorPool(dev, pn->pool, NULL); free(pn); pn = nx; }
        free(ds);
    }
    PFN_vkDestroyDevice rd = (PFN_vkDestroyDevice)dev_proc(dev, "vkDestroyDevice");
    if (rd) rd(dev, a);
}

// --- Transparent SNORM render-target -> FP16 substitution (Maleoon lacks SNORM COLOR_ATTACHMENT) ---
static int g_noSnormSub = -1;
VkFormat m13_subst_vk_format(VkFormat f) {
    int off = __atomic_load_n(&g_noSnormSub, __ATOMIC_RELAXED);
    if (off < 0) {
        const char *e = getenv("M13_NO_SNORM_SUB");
        off = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_noSnormSub, off, __ATOMIC_RELAXED);
    }
    if (off) return f;
    switch (f) {
        case VK_FORMAT_R8_SNORM:
        case VK_FORMAT_R16_SNORM: return VK_FORMAT_R16_SFLOAT;
        case VK_FORMAT_R8G8_SNORM:
        case VK_FORMAT_R16G16_SNORM: return VK_FORMAT_R16G16_SFLOAT;
        case VK_FORMAT_R8G8B8_SNORM: return VK_FORMAT_R16G16B16_SFLOAT;
        case VK_FORMAT_R8G8B8A8_SNORM:
        case VK_FORMAT_R16G16B16A16_SNORM: return VK_FORMAT_R16G16B16A16_SFLOAT;
        default: return f;
    }
}

typedef struct SubImageNode { VkDevice dev; VkImage img; struct SubImageNode *next; } SubImageNode;
static SubImageNode *g_subImages[M13_BUCKETS] = {0};
static volatile uint32_t g_subImageCount = 0;
static pthread_mutex_t g_fmtLock = PTHREAD_MUTEX_INITIALIZER;

static void add_sub_image(VkDevice dev, VkImage img) {
    SubImageNode *n = (SubImageNode*)malloc(sizeof(SubImageNode));
    n->dev = dev; n->img = img;
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_fmtLock);
    n->next = g_subImages[b]; g_subImages[b] = n;
    __atomic_add_fetch(&g_subImageCount, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_fmtLock);
}
static bool is_sub_image(VkImage img) {
    if (__atomic_load_n(&g_subImageCount, __ATOMIC_ACQUIRE) == 0) return false;
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_fmtLock);
    bool found = false;
    for (SubImageNode *n = g_subImages[b]; n; n = n->next) if (n->img == img) { found = true; break; }
    pthread_mutex_unlock(&g_fmtLock);
    return found;
}
static void del_sub_image(VkImage img) {
    if (__atomic_load_n(&g_subImageCount, __ATOMIC_ACQUIRE) == 0) return;
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_fmtLock);
    SubImageNode **pp = &g_subImages[b];
    while (*pp) {
        if ((*pp)->img == img) {
            SubImageNode *t = *pp; *pp = t->next; free(t);
            __atomic_sub_fetch(&g_subImageCount, 1, __ATOMIC_RELEASE);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_fmtLock);
}
static void cleanup_sub_images_for_device(VkDevice dev) {
    if (__atomic_load_n(&g_subImageCount, __ATOMIC_ACQUIRE) == 0) return;
    pthread_mutex_lock(&g_fmtLock);
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        SubImageNode **pp = &g_subImages[b];
        while (*pp) {
            if ((*pp)->dev == dev) {
                SubImageNode *t = *pp; *pp = t->next; free(t);
                __atomic_sub_fetch(&g_subImageCount, 1, __ATOMIC_RELEASE);
            } else pp = &(*pp)->next;
        }
    }
    pthread_mutex_unlock(&g_fmtLock);
}

static bool m13_is_extended_storage_format(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SNORM:
        case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R8G8B8A8_SINT:
        case VK_FORMAT_R32_UINT:
        case VK_FORMAT_R32_SINT:
        case VK_FORMAT_R32_SFLOAT:
        case VK_FORMAT_R32G32_UINT:
        case VK_FORMAT_R32G32_SINT:
        case VK_FORMAT_R32G32_SFLOAT:
        case VK_FORMAT_R32G32B32A32_UINT:
        case VK_FORMAT_R32G32B32A32_SINT:
        case VK_FORMAT_R32G32B32A32_SFLOAT:
        case VK_FORMAT_R16G16B16A16_UINT:
        case VK_FORMAT_R16G16B16A16_SINT:
        case VK_FORMAT_R16G16B16A16_SFLOAT:
        case VK_FORMAT_R16G16_SFLOAT:
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
        case VK_FORMAT_R16_SFLOAT:
        case VK_FORMAT_R16G16B16A16_UNORM:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R16G16B16A16_SNORM:
        case VK_FORMAT_R16G16_SNORM:
        case VK_FORMAT_R8G8_SNORM:
        case VK_FORMAT_R16_SNORM:
        case VK_FORMAT_R8_SNORM:
        case VK_FORMAT_R16G16_SINT:
        case VK_FORMAT_R8G8_SINT:
        case VK_FORMAT_R16_SINT:
        case VK_FORMAT_R8_SINT:
        case VK_FORMAT_A2B10G10R10_UINT_PACK32:
        case VK_FORMAT_R16G16_UINT:
        case VK_FORMAT_R8G8_UINT:
        case VK_FORMAT_R16_UINT:
        case VK_FORMAT_R8_UINT:
            return true;
        default:
            return false;
    }
}

static bool m13_is_depth_format(VkFormat format) {
    switch (format) {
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

static VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFormatProperties(VkPhysicalDevice pd, VkFormat format, VkFormatProperties *pProps) {
    PFN_vkGetPhysicalDeviceFormatProperties fn = (PFN_vkGetPhysicalDeviceFormatProperties)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceFormatProperties");
    fn(pd, m13_subst_vk_format(format), pProps);
}
static VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFormatProperties2(VkPhysicalDevice pd, VkFormat format, VkFormatProperties2 *p) {
    PFN_vkGetPhysicalDeviceFormatProperties2 fn = (PFN_vkGetPhysicalDeviceFormatProperties2)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceFormatProperties2");
    VkFormat qf = m13_subst_vk_format(format);
    if (fn) fn(pd, qf, p);
    else m13_GetPhysicalDeviceFormatProperties(pd, format, &p->formatProperties);
    if (!p) return;
    /* Vendor sets STORAGE_READ/WRITE_WITHOUT_FORMAT on optimal/buffer but omits them on linearTilingFeatures
     * (even though shaderStorageImageRead/WriteWithoutFormat are both VK_TRUE), and omits
     * SAMPLED_IMAGE_DEPTH_COMPARISON_BIT on several sampled depth formats. */
    for (VkBaseOutStructure *b = (VkBaseOutStructure *)p->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3) {
            VkFormatProperties3 *fp3 = (VkFormatProperties3 *)b;
            if (m13_is_extended_storage_format(format)) {
                const VkFormatFeatureFlags2 rwBits =
                    VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT |
                    VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
                if (fp3->linearTilingFeatures & VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT)
                    fp3->linearTilingFeatures |= rwBits;
                if (fp3->optimalTilingFeatures & VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT)
                    fp3->optimalTilingFeatures |= rwBits;
            }
            if (m13_is_depth_format(format)) {
                if (fp3->linearTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT)
                    fp3->linearTilingFeatures |= VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
                if (fp3->optimalTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT)
                    fp3->optimalTilingFeatures |= VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
            }
        }
    }
}
static VKAPI_ATTR VkResult VKAPI_CALL m13_GetPhysicalDeviceImageFormatProperties(VkPhysicalDevice pd, VkFormat format, VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties *pOut) {
    PFN_vkGetPhysicalDeviceImageFormatProperties fn = (PFN_vkGetPhysicalDeviceImageFormatProperties)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceImageFormatProperties");
    VkFormat qf = (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ? m13_subst_vk_format(format) : format;
    return fn(pd, qf, type, tiling, usage, flags, pOut);
}
static VKAPI_ATTR VkResult VKAPI_CALL m13_GetPhysicalDeviceImageFormatProperties2(VkPhysicalDevice pd, const VkPhysicalDeviceImageFormatInfo2 *pIn, VkImageFormatProperties2 *pOut) {
    PFN_vkGetPhysicalDeviceImageFormatProperties2 fn = (PFN_vkGetPhysicalDeviceImageFormatProperties2)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceImageFormatProperties2");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkPhysicalDeviceImageFormatInfo2 localIn = *pIn;
    if (pIn->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) {
        localIn.format = m13_subst_vk_format(pIn->format);
    }
    VkImageFormatProperties2 localOut = *pOut;
    void *savedNext = pOut->pNext;
    localOut.pNext = savedNext;
    VkResult r = fn(pd, &localIn, &localOut);
    *pOut = localOut;
    pOut->pNext = savedNext;
    return r;
}

static size_t known_img_pnext_size(VkStructureType st) {
    switch (st) {
        case VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO: return sizeof(VkImageFormatListCreateInfo);
        case VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO: return sizeof(VkExternalMemoryImageCreateInfo);
        case VK_STRUCTURE_TYPE_IMAGE_STENCIL_USAGE_CREATE_INFO: return sizeof(VkImageStencilUsageCreateInfo);
        case VK_STRUCTURE_TYPE_IMAGE_SWAPCHAIN_CREATE_INFO_KHR: return sizeof(VkImageSwapchainCreateInfoKHR);
        case VK_STRUCTURE_TYPE_DEDICATED_ALLOCATION_IMAGE_CREATE_INFO_NV: return sizeof(VkDedicatedAllocationImageCreateInfoNV);
        default: return 0;
    }
}

static VKAPI_ATTR void VKAPI_CALL m13_GetDeviceBufferMemoryRequirements(VkDevice dev, const VkDeviceBufferMemoryRequirements *pInfo, VkMemoryRequirements2 *pOut) {
    init_dev_funcs(dev);
    if (!real_GetDeviceBufferMemoryRequirements) return;
    /* Keep requirements consistent with div_CreateBuffer(), which adds STORAGE_BUFFER_BIT
     * to VERTEX_BUFFER_BIT / INDIRECT_BUFFER_BIT buffers for divisor compute pre-expansion. */
    if (pInfo && pInfo->pCreateInfo &&
        (pInfo->pCreateInfo->usage & (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)) &&
        !(pInfo->pCreateInfo->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        VkBufferCreateInfo localBci = *pInfo->pCreateInfo;
        localBci.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VkDeviceBufferMemoryRequirements localInfo = *pInfo;
        localInfo.pCreateInfo = &localBci;
        real_GetDeviceBufferMemoryRequirements(dev, &localInfo, pOut);
        return;
    }
    real_GetDeviceBufferMemoryRequirements(dev, pInfo, pOut);
}

static VKAPI_ATTR void VKAPI_CALL m13_GetDeviceImageMemoryRequirements(VkDevice dev, const VkDeviceImageMemoryRequirements *pInfo, VkMemoryRequirements2 *pOut) {
    init_dev_funcs(dev);
    if (!real_GetDeviceImageMemoryRequirements) return;
    /* Keep requirements consistent with m13_CreateImage() SNORM->FP16 substitution. */
    if (pInfo && pInfo->pCreateInfo && (pInfo->pCreateInfo->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        const VkImageCreateInfo *ci = pInfo->pCreateInfo;
        VkFormat sf = m13_subst_vk_format(ci->format);
        if (sf != ci->format) {
            VkImageCreateInfo localIci = *ci;
            localIci.format = sf;
            VkImageFormatListCreateInfo fliCopy;
            VkFormat fmtsStack[32];
            VkFormat *fmtsDyn = NULL;
            const VkImageFormatListCreateInfo *targetFli = NULL;
            for (const VkBaseInStructure *b = (const VkBaseInStructure*)ci->pNext; b; b = (const VkBaseInStructure*)b->pNext) {
                if (b->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) {
                    targetFli = (const VkImageFormatListCreateInfo*)b;
                    break;
                }
            }
            if (targetFli) {
                fliCopy = *targetFli;
                if (targetFli->pViewFormats && targetFli->viewFormatCount > 0) {
                    VkFormat *dstFmts = fmtsStack;
                    if (targetFli->viewFormatCount > 32) {
                        fmtsDyn = (VkFormat*)malloc(sizeof(VkFormat) * targetFli->viewFormatCount);
                        dstFmts = fmtsDyn;
                    }
                    if (dstFmts) {
                        for (uint32_t f = 0; f < targetFli->viewFormatCount; f++) {
                            dstFmts[f] = m13_subst_vk_format(targetFli->pViewFormats[f]);
                        }
                        fliCopy.pViewFormats = dstFmts;
                    }
                }
                fliCopy.pNext = (ci->pNext == (const void*)targetFli) ? targetFli->pNext : ci->pNext;
                localIci.pNext = &fliCopy;
            }
            VkDeviceImageMemoryRequirements localInfo = *pInfo;
            localInfo.pCreateInfo = &localIci;
            real_GetDeviceImageMemoryRequirements(dev, &localInfo, pOut);
            free(fmtsDyn);
            return;
        }
    }
    real_GetDeviceImageMemoryRequirements(dev, pInfo, pOut);
}

static VKAPI_ATTR void VKAPI_CALL m13_GetDeviceImageSparseMemoryRequirements(VkDevice dev, const VkDeviceImageMemoryRequirements *pInfo, uint32_t *pCount, VkSparseImageMemoryRequirements2 *pOut) {
    init_dev_funcs(dev);
    if (!real_GetDeviceImageSparseMemoryRequirements) return;
    if (pInfo && pInfo->pCreateInfo && (pInfo->pCreateInfo->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        const VkImageCreateInfo *ci = pInfo->pCreateInfo;
        VkFormat sf = m13_subst_vk_format(ci->format);
        if (sf != ci->format) {
            VkImageCreateInfo localIci = *ci;
            localIci.format = sf;
            VkDeviceImageMemoryRequirements localInfo = *pInfo;
            localInfo.pCreateInfo = &localIci;
            real_GetDeviceImageSparseMemoryRequirements(dev, &localInfo, pCount, pOut);
            return;
        }
    }
    real_GetDeviceImageSparseMemoryRequirements(dev, pInfo, pCount, pOut);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateImage(VkDevice dev, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *out) {
    init_dev_funcs(dev);
    VkFormat sf = m13_subst_vk_format(ci->format);
    bool sub = (sf != ci->format) && (ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0;
    // Never touch non-substituted images (keeps native SNORM textures and caller pNext intact)
    if (!sub) {
        VkResult r0 = real_CreateImage(dev, ci, a, out);
        if (r0 == VK_SUCCESS && out && *out) wa_on_create_image(dev, ci->samples, *out);
        return r0;
    }

    VkImageCreateInfo local = *ci;
    local.format = sf;

    // Locate VkImageFormatListCreateInfo if present; never mutate caller const pNext chain
    const VkImageFormatListCreateInfo *targetFli = NULL;
    for (const VkBaseInStructure *b = (const VkBaseInStructure*)ci->pNext; b; b = (const VkBaseInStructure*)b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) {
            targetFli = (const VkImageFormatListCreateInfo*)b;
            break;
        }
    }

    VkImageFormatListCreateInfo fliCopy;
    VkFormat fmtsStack[32];
    VkFormat *fmtsDyn = NULL;
    void *prefixCopies[16];
    int prefixCount = 0;

    if (targetFli) {
        fliCopy = *targetFli;
        if (targetFli->pViewFormats && targetFli->viewFormatCount > 0) {
            VkFormat *dstFmts = fmtsStack;
            if (targetFli->viewFormatCount > 32) {
                fmtsDyn = (VkFormat*)malloc(sizeof(VkFormat) * targetFli->viewFormatCount);
                dstFmts = fmtsDyn;
            }
            for (uint32_t f = 0; f < targetFli->viewFormatCount; f++) {
                dstFmts[f] = m13_subst_vk_format(targetFli->pViewFormats[f]);
            }
            fliCopy.pViewFormats = dstFmts;
        }
        if (ci->pNext == (const void*)targetFli) {
            fliCopy.pNext = targetFli->pNext;
            local.pNext = &fliCopy;
        } else {
            bool allKnown = true;
            for (const VkBaseInStructure *b = (const VkBaseInStructure*)ci->pNext; b && b != (const VkBaseInStructure*)targetFli; b = (const VkBaseInStructure*)b->pNext) {
                if (known_img_pnext_size(b->sType) == 0 || prefixCount >= 16) { allKnown = false; break; }
            }
            if (allKnown) {
                VkBaseOutStructure *prev = NULL;
                for (const VkBaseInStructure *b = (const VkBaseInStructure*)ci->pNext; b && b != (const VkBaseInStructure*)targetFli; b = (const VkBaseInStructure*)b->pNext) {
                    size_t sz = known_img_pnext_size(b->sType);
                    VkBaseOutStructure *cp = (VkBaseOutStructure*)malloc(sz);
                    memcpy(cp, b, sz);
                    cp->pNext = NULL;
                    prefixCopies[prefixCount++] = cp;
                    if (prev) prev->pNext = cp; else local.pNext = cp;
                    prev = cp;
                }
                fliCopy.pNext = targetFli->pNext;
                if (prev) prev->pNext = (VkBaseOutStructure*)&fliCopy;
                else local.pNext = &fliCopy;
            } else {
                fliCopy.pNext = ci->pNext;
                local.pNext = &fliCopy;
            }
        }
    }

    VkResult r = real_CreateImage(dev, &local, a, out);
    free(fmtsDyn);
    for (int i = 0; i < prefixCount; i++) free(prefixCopies[i]);
    if (r == VK_SUCCESS && out && *out) {
        add_sub_image(dev, *out);
        wa_on_create_image(dev, ci->samples, *out);
        __sync_fetch_and_add(&g_m13_stats[15], 1);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyImage(VkDevice dev, VkImage image, const VkAllocationCallbacks *a) {
    if (image) {
        del_sub_image(image);
        wa_on_destroy_image(image);
    }
    if (real_DestroyImage) real_DestroyImage(dev, image, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateImageView(VkDevice dev, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *a, VkImageView *out) {
    init_dev_funcs(dev);
    VkImageViewCreateInfo local = *ci;
    if (is_sub_image(ci->image)) local.format = m13_subst_vk_format(ci->format);
    VkResult r = real_CreateImageView(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out) {
        wa_on_create_image_view(dev, ci->image, local.format, *out);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateRenderPass(VkDevice dev, const VkRenderPassCreateInfo *ci, const VkAllocationCallbacks *a, VkRenderPass *out) {
    init_dev_funcs(dev);
    bool need = false;
    for (uint32_t i = 0; i < ci->attachmentCount; i++) if (m13_subst_vk_format(ci->pAttachments[i].format) != ci->pAttachments[i].format) { need = true; break; }
    if (!need) {
        VkResult r0 = real_CreateRenderPass(dev, ci, a, out);
        if (r0 == VK_SUCCESS && out && *out) wa_on_create_render_pass(dev, ci, *out);
        return r0;
    }
    VkRenderPassCreateInfo local = *ci;
    VkAttachmentDescription *att = (VkAttachmentDescription*)malloc(sizeof(VkAttachmentDescription) * (ci->attachmentCount + 1));
    memcpy(att, ci->pAttachments, sizeof(VkAttachmentDescription) * ci->attachmentCount);
    for (uint32_t i = 0; i < ci->attachmentCount; i++) att[i].format = m13_subst_vk_format(att[i].format);
    local.pAttachments = att;
    VkResult r = real_CreateRenderPass(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out) wa_on_create_render_pass(dev, &local, *out);
    free(att);
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateRenderPass2(VkDevice dev, const VkRenderPassCreateInfo2 *ci, const VkAllocationCallbacks *a, VkRenderPass *out) {
    init_dev_funcs(dev);
    bool need = false;
    for (uint32_t i = 0; i < ci->attachmentCount; i++) if (m13_subst_vk_format(ci->pAttachments[i].format) != ci->pAttachments[i].format) { need = true; break; }
    if (!need) {
        PFN_vkCreateRenderPass2 f2 = real_CreateRenderPass2 ? real_CreateRenderPass2 : (PFN_vkCreateRenderPass2)dev_proc(dev, "vkCreateRenderPass2KHR");
        VkResult r0 = f2(dev, ci, a, out);
        if (r0 == VK_SUCCESS && out && *out) wa_on_create_render_pass2(dev, ci, *out);
        return r0;
    }
    VkRenderPassCreateInfo2 local = *ci;
    VkAttachmentDescription2 *att = (VkAttachmentDescription2*)malloc(sizeof(VkAttachmentDescription2) * (ci->attachmentCount + 1));
    memcpy(att, ci->pAttachments, sizeof(VkAttachmentDescription2) * ci->attachmentCount);
    for (uint32_t i = 0; i < ci->attachmentCount; i++) att[i].format = m13_subst_vk_format(att[i].format);
    local.pAttachments = att;
    PFN_vkCreateRenderPass2 f2 = real_CreateRenderPass2 ? real_CreateRenderPass2 : (PFN_vkCreateRenderPass2)dev_proc(dev, "vkCreateRenderPass2KHR");
    VkResult r = f2(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out) wa_on_create_render_pass2(dev, &local, *out);
    free(att);
    return r;
}

// --- Properties / features / extensions ---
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
    for (size_t i = 0; i < sizeof(kUnlockedExts)/sizeof(kUnlockedExts[0]); i++) {
        if (strcmp(n, kUnlockedExts[i].name) == 0) return true;
    }
    return false;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_EnumerateDeviceExtensionProperties(VkPhysicalDevice pd, const char *layer, uint32_t *pCount, VkExtensionProperties *pProps) {
    PFN_vkEnumerateDeviceExtensionProperties fn = (PFN_vkEnumerateDeviceExtensionProperties)real_gipa((VkInstance)g_real_inst, "vkEnumerateDeviceExtensionProperties");
    if (layer) return fn(pd, layer, pCount, pProps);
    uint32_t realCount = 0;
    fn(pd, NULL, &realCount, NULL);
    const size_t extraCap = sizeof(kUnlockedExts)/sizeof(kUnlockedExts[0]);
    VkExtensionProperties *buf = (VkExtensionProperties*)calloc(realCount + extraCap + 4, sizeof(VkExtensionProperties));
    fn(pd, NULL, &realCount, buf);
    uint32_t total = realCount;
    for (size_t e = 0; e < extraCap; e++) {
        bool found = false;
        for (uint32_t i = 0; i < realCount; i++) if (!strcmp(buf[i].extensionName, kUnlockedExts[e].name)) { found = true; break; }
        if (!found) {
            strncpy(buf[total].extensionName, kUnlockedExts[e].name, VK_MAX_EXTENSION_NAME_SIZE - 1);
            buf[total].specVersion = kUnlockedExts[e].specVersion;
            total++;
        }
    }
    VkResult r = VK_SUCCESS;
    if (!pProps) *pCount = total;
    else {
        uint32_t n = *pCount < total ? *pCount : total;
        memcpy(pProps, buf, n * sizeof(VkExtensionProperties));
        *pCount = n;
        if (n < total) r = VK_INCOMPLETE;
    }
    free(buf);
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceProperties(VkPhysicalDevice pd, VkPhysicalDeviceProperties *p) {
    PFN_vkGetPhysicalDeviceProperties fn = (PFN_vkGetPhysicalDeviceProperties)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceProperties");
    fn(pd, p);
    p->apiVersion = VK_MAKE_API_VERSION(0, 1, 3, 0);
}

static VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceProperties2(VkPhysicalDevice pd, VkPhysicalDeviceProperties2 *p) {
    PFN_vkGetPhysicalDeviceProperties2 fn = (PFN_vkGetPhysicalDeviceProperties2)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceProperties2");
    if (fn) fn(pd, p);
    else m13_GetPhysicalDeviceProperties(pd, &p->properties);
    if (p->properties.apiVersion < VK_MAKE_API_VERSION(0, 1, 3, 0)) p->properties.apiVersion = VK_MAKE_API_VERSION(0, 1, 3, 0);
    for (VkBaseOutStructure *b = (VkBaseOutStructure*)p->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR) {
            ((VkPhysicalDevicePushDescriptorPropertiesKHR*)b)->maxPushDescriptors = 64;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_PROPERTIES_EXT) {
            ((VkPhysicalDeviceVertexAttributeDivisorPropertiesEXT*)b)->maxVertexAttribDivisor = 128;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_PROPERTIES_KHR) {
            VkPhysicalDeviceVertexAttributeDivisorPropertiesKHR *dpk = (VkPhysicalDeviceVertexAttributeDivisorPropertiesKHR*)b;
            dpk->maxVertexAttribDivisor = 128;
            dpk->supportsNonZeroFirstInstance = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES) {
            VkPhysicalDeviceVulkan13Properties *p13 = (VkPhysicalDeviceVulkan13Properties*)b;
            // Vendor leaves Vulkan13Properties::maxBufferSize untouched (fails when caller pre-fills with 0xFF)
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

static VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFeatures(VkPhysicalDevice pd, VkPhysicalDeviceFeatures *pF) {
    PFN_vkGetPhysicalDeviceFeatures fn = (PFN_vkGetPhysicalDeviceFeatures)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceFeatures");
    fn(pd, pF);
    pF->vertexPipelineStoresAndAtomics = VK_TRUE;
    /* Do NOT forge variableMultisampleRate: Maleoon TBDR hangs (RecoverCqError / DeviceLost)
     * when mixing sample counts within a 0-attachment subpass (both decreasing 4x->1x and
     * multi-tile increasing 2x->4x). Leave vendor's honest VK_FALSE intact. */
}

static VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFeatures2(VkPhysicalDevice pd, VkPhysicalDeviceFeatures2 *pF) {
    PFN_vkGetPhysicalDeviceFeatures2 fn = (PFN_vkGetPhysicalDeviceFeatures2)real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceFeatures2");
    fn(pd, pF);
    pF->features.vertexPipelineStoresAndAtomics = VK_TRUE;
    for (VkBaseOutStructure *b = (VkBaseOutStructure*)pF->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
            VkPhysicalDeviceVulkan13Features *f = (VkPhysicalDeviceVulkan13Features*)b;
            f->robustImageAccess = VK_TRUE;
            f->dynamicRendering = VK_TRUE;
            f->maintenance4 = VK_TRUE;
            f->privateData = VK_TRUE;
            f->pipelineCreationCacheControl = VK_TRUE;
            f->subgroupSizeControl = VK_TRUE;
            f->computeFullSubgroups = VK_TRUE;
            f->shaderDemoteToHelperInvocation = VK_FALSE; // BiSheng crashes: llvm.hivoyager.helper.mask
            f->shaderTerminateInvocation = VK_FALSE;      // BiSheng crashes: llvm.hivoyager.terminate
            f->shaderIntegerDotProduct = VK_TRUE;
            f->shaderZeroInitializeWorkgroupMemory = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES) {
            ((VkPhysicalDeviceImageRobustnessFeatures*)b)->robustImageAccess = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES) {
            ((VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures*)b)->shaderZeroInitializeWorkgroupMemory = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR) {
            ((VkPhysicalDeviceDynamicRenderingFeaturesKHR*)b)->dynamicRendering = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR) {
            ((VkPhysicalDeviceMaintenance4FeaturesKHR*)b)->maintenance4 = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES) {
            ((VkPhysicalDevicePrivateDataFeatures*)b)->privateData = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES) {
            ((VkPhysicalDevicePipelineCreationCacheControlFeatures*)b)->pipelineCreationCacheControl = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES) {
            VkPhysicalDeviceSubgroupSizeControlFeatures *sf = (VkPhysicalDeviceSubgroupSizeControlFeatures*)b;
            sf->subgroupSizeControl = VK_TRUE;
            sf->computeFullSubgroups = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES) {
            ((VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures*)b)->shaderDemoteToHelperInvocation = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TERMINATE_INVOCATION_FEATURES) {
            ((VkPhysicalDeviceShaderTerminateInvocationFeatures*)b)->shaderTerminateInvocation = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES) {
            ((VkPhysicalDeviceShaderIntegerDotProductFeatures*)b)->shaderIntegerDotProduct = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT) {
            ((VkPhysicalDeviceExtendedDynamicStateFeaturesEXT*)b)->extendedDynamicState = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT) {
            VkPhysicalDeviceExtendedDynamicState2FeaturesEXT *ef2 = (VkPhysicalDeviceExtendedDynamicState2FeaturesEXT*)b;
            ef2->extendedDynamicState2 = VK_TRUE;
            ef2->extendedDynamicState2LogicOp = VK_FALSE; // HW lacks logicOp
            ef2->extendedDynamicState2PatchControlPoints = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT) {
            VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT *df = (VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT*)b;
            df->vertexAttributeInstanceRateDivisor = VK_TRUE; df->vertexAttributeInstanceRateZeroDivisor = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT) {
            ((VkPhysicalDeviceTexelBufferAlignmentFeaturesEXT*)b)->texelBufferAlignment = VK_TRUE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES) {
            ((VkPhysicalDeviceVulkan11Features*)b)->protectedMemory = VK_FALSE;
        } else if (b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES) {
            ((VkPhysicalDeviceProtectedMemoryFeatures*)b)->protectedMemory = VK_FALSE;
        }
    }
}

// --- Shader module SPIR-V tracking & compute pipeline failure capture ---
typedef struct ModRec {
    VkDevice dev;
    VkShaderModule mod;
    uint32_t *code;
    size_t bytes;
    struct ModRec *next;
} ModRec;
static ModRec *g_mods = NULL;
static pthread_mutex_t g_modLock = PTHREAD_MUTEX_INITIALIZER;

static bool spv_has_compute_entry(const uint32_t *code, size_t bytes) {
    if (!code || bytes < 20 || (bytes & 3) != 0) return false;
    if (code[0] != 0x07230203u) return false;
    uint32_t nW = (uint32_t)(bytes / 4);
    for (uint32_t i = 5; i < nW; ) {
        uint32_t h = code[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (wc == 0 || i + wc > nW) break;
        if (op == 15 && wc >= 2) { // OpEntryPoint: word+1 is ExecutionModel (5 == GLCompute)
            if (code[i + 1] == 5u) return true;
        } else if (op == 54) { // OpFunction: entry points always precede function bodies
            break;
        }
        i += wc;
    }
    return false;
}

static void cleanup_mods_for_device(VkDevice dev) {
    pthread_mutex_lock(&g_modLock);
    ModRec **pp = &g_mods;
    while (*pp) {
        if ((*pp)->dev == dev) { ModRec *t = *pp; *pp = t->next; free(t->code); free(t); }
        else pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_modLock);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_GetQueryPoolResults(
    VkDevice dev, VkQueryPool queryPool, uint32_t firstQuery, uint32_t queryCount,
    size_t dataSize, void *pData, VkDeviceSize stride, VkQueryResultFlags flags) {
    init_dev_funcs(dev);
    if (!real_GetQueryPoolResults) return VK_ERROR_INITIALIZATION_FAILED;
    /*
     * Vendor ICD (vulkan.hvgr_v200.so) checks:
     *   1) dataSize / queryCount >= stride
     *   2) stride >= minStride, where minStride = (64_BIT ? 8 : 4) * (WITH_AVAILABILITY ? 2 : 1)
     * and aborts with "Stride is too small" / "Data Size is too small" (-1), ignoring that:
     *   - For queryCount == 1, stride is unused by Vulkan spec (stride == 0 or > dataSize is valid).
     *   - For queryCount > 1, dataSize only needs to cover (queryCount - 1) * stride + lastResultSize.
     */
    if (queryCount > 0 && pData) {
        VkDeviceSize elemSize = (flags & VK_QUERY_RESULT_64_BIT) ? 8u : 4u;
        VkDeviceSize minStride = (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) ? (elemSize * 2u) : elemSize;
        if (queryCount == 1) {
            if (dataSize >= (size_t)minStride && (stride < minStride || stride > (VkDeviceSize)dataSize)) {
                stride = minStride;
            }
        } else if (stride >= minStride && dataSize >= (size_t)minStride) {
            if ((uint64_t)(queryCount - 1u) <= (uint64_t)(dataSize - (size_t)minStride) / (uint64_t)stride &&
                (dataSize / queryCount) < stride) {
                if ((uint64_t)queryCount <= (uint64_t)SIZE_MAX / (uint64_t)stride) {
                    dataSize = (size_t)((uint64_t)queryCount * (uint64_t)stride);
                }
            }
        }
    }
    VkResult r = real_GetQueryPoolResults(dev, queryPool, firstQuery, queryCount, dataSize, pData, stride, flags);
    if (r != VK_SUCCESS && r != VK_NOT_READY) {
        static int g_qErrLogged = 0;
        if (__sync_bool_compare_and_swap(&g_qErrLogged, 0, 1)) {
            char b[160];
            int n = snprintf(b, sizeof(b),
                             "[m13] vkGetQueryPoolResults err=%d first=%u cnt=%u dataSize=%zu stride=%llu flags=0x%x\n",
                             (int)r, firstQuery, queryCount, dataSize, (unsigned long long)stride, (unsigned)flags);
            if (n > 0) write(2, b, (size_t)n);
        }
    }
    return r;
}

/* Per SPIR-V / Vulkan 1.3 spec, BuiltIn WorkgroupSize takes precedence over
 * OpExecutionModeId LocalSizeId. BiSheng erroneously evaluates LocalSizeId first
 * (failing with "Alloc_memory_context error: size is invalid!" when LocalSizeId
 * holds overridden values). Strip overridden LocalSizeId instructions cleanly. */
static bool m13_spv_strip_overridden_localsize_id(const uint32_t *code, size_t bytes,
                                                  uint32_t **outCode, size_t *outBytes) {
    if (!code || bytes < 20 || (bytes & 3) != 0 || code[0] != 0x07230203u) return false;
    uint32_t nW = (uint32_t)(bytes / 4);
    bool hasLocalSizeId = false;
    bool hasWgSizeBuiltIn = false;
    uint32_t stripWords = 0;
    for (uint32_t i = 5; i < nW; ) {
        uint32_t h = code[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (wc == 0 || i + wc > nW) return false;
        if (op == 54u) break; /* OpFunction */
        if (op == 331u && wc >= 3u && code[i + 2] == 38u) { /* OpExecutionModeId LocalSizeId */
            hasLocalSizeId = true;
            stripWords += wc;
        } else if (op == 71u && wc >= 4u && code[i + 2] == 11u && code[i + 3] == 25u) {
            /* OpDecorate %id BuiltIn WorkgroupSize */
            hasWgSizeBuiltIn = true;
        }
        i += wc;
    }
    if (!hasLocalSizeId || !hasWgSizeBuiltIn || stripWords == 0 || stripWords >= nW) return false;

    uint32_t newW = nW - stripWords;
    uint32_t *dst = (uint32_t *)malloc((size_t)newW * 4u);
    if (!dst) return false;
    memcpy(dst, code, 20u);
    uint32_t o = 5;
    for (uint32_t i = 5; i < nW; ) {
        uint32_t h = code[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (wc == 0 || i + wc > nW) { free(dst); return false; }
        if (op == 331u && wc >= 3u && code[i + 2] == 38u) {
            i += wc;
            continue;
        }
        memcpy(dst + o, code + i, (size_t)wc * 4u);
        o += wc;
        i += wc;
    }
    *outCode = dst;
    *outBytes = (size_t)o * 4u;
    return true;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateShaderModule(VkDevice dev, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *out) {
    init_dev_funcs(dev);
    static int g_spvEnvInit = 0;
    static int g_spvAcMergeDisable = 0;
    static int g_spvSplitDisable = 0;
    static int g_spvSudotDisable = 0;
    if (!__atomic_load_n(&g_spvEnvInit, __ATOMIC_ACQUIRE)) {
        const char *envAc = getenv("M13_NO_SPV_AC_MERGE");
        g_spvAcMergeDisable = (envAc && envAc[0] == '1') ? 1 : 0;
        const char *envSp = getenv("M13_NO_SPV_STRUCT_SPLIT");
        g_spvSplitDisable = (envSp && envSp[0] == '1') ? 1 : 0;
        const char *envSd = getenv("M13_NO_SPV_SUDOT_FIX");
        g_spvSudotDisable = (envSd && envSd[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_spvEnvInit, 1, __ATOMIC_RELEASE);
    }

    VkShaderModuleCreateInfo local;
    const VkShaderModuleCreateInfo *useCi = ci;
    uint32_t *patchedCode = NULL;
    size_t patchedSize = 0;
    if (ci && ci->pCode && ci->codeSize >= 20) {
        const uint32_t *curCode = ci->pCode;
        size_t curSize = ci->codeSize;

        /* Pass 0: strip LocalSizeId overridden by BuiltIn WorkgroupSize (fixes BiSheng precedence bug) */
        {
            uint32_t *lsCode = NULL;
            size_t lsSize = 0;
            if (m13_spv_strip_overridden_localsize_id(curCode, curSize, &lsCode, &lsSize)) {
                patchedCode = lsCode;
                patchedSize = lsSize;
                curCode = lsCode;
                curSize = lsSize;
            }
        }

        /* Pass 1: flatten chained OpAccessChain / OpInBoundsAccessChain (fixes Bisheng OpAtomic* crash) */
        if (!g_spvAcMergeDisable) {
            uint32_t *mergedCode = NULL;
            size_t mergedSize = 0;
            if (m13_spv_combine_access_chains(curCode, curSize, &mergedCode, &mergedSize)) {
                free(patchedCode);
                patchedCode = mergedCode;
                patchedSize = mergedSize;
                curCode = mergedCode;
                curSize = mergedSize;
                __sync_fetch_and_add(&g_m13_stats[22], 1);
            }
        }

        /* Pass 2: split >256-member Block/BufferBlock structs (fixes Bisheng Offset drop) */
        if (!g_spvSplitDisable) {
            uint32_t *splitCode = NULL;
            size_t splitSize = 0;
            if (m13_spv_split_large_structs(curCode, curSize, &splitCode, &splitSize)) {
                free(patchedCode);
                patchedCode = splitCode;
                patchedSize = splitSize;
                curCode = splitCode;
                curSize = splitSize;
                __sync_fetch_and_add(&g_m13_stats[18], 1);
            }
        }

        /* Pass 3: lower v{2,3,4}i16 -> i32 OpSUDot / OpSUDotAccSat (fixes Bisheng 16->32 sign-ext bug) */
        if (!g_spvSudotDisable) {
            uint32_t *sudotCode = NULL;
            size_t sudotSize = 0;
            if (m13_spv_lower_sudot_i16(curCode, curSize, &sudotCode, &sudotSize)) {
                free(patchedCode);
                patchedCode = sudotCode;
                patchedSize = sudotSize;
                curCode = sudotCode;
                curSize = sudotSize;
            }
        }

        if (patchedCode) {
            local = *ci;
            local.pCode = patchedCode;
            local.codeSize = patchedSize;
            useCi = &local;
        }
    }

    VkResult r = real_CreateShaderModule(dev, useCi, a, out);
    // Only cache SPIR-V for compute shaders (reduces unified-memory footprint for large graphics shader packs)
    if (r == VK_SUCCESS && out && *out && useCi && useCi->pCode && useCi->codeSize > 0 && spv_has_compute_entry(useCi->pCode, useCi->codeSize)) {
        ModRec *m = (ModRec*)calloc(1, sizeof(ModRec));
        m->dev = dev; m->mod = *out; m->bytes = useCi->codeSize;
        m->code = (uint32_t*)malloc(useCi->codeSize);
        if (m->code) {
            memcpy(m->code, useCi->pCode, useCi->codeSize);
            pthread_mutex_lock(&g_modLock);
            m->next = g_mods; g_mods = m;
            pthread_mutex_unlock(&g_modLock);
        } else {
            free(m);
        }
    }
    free(patchedCode);
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyShaderModule(VkDevice dev, VkShaderModule mod, const VkAllocationCallbacks *a) {
    pthread_mutex_lock(&g_modLock);
    ModRec **pp = &g_mods;
    while (*pp) {
        if ((*pp)->mod == mod) { ModRec *t = *pp; *pp = t->next; free(t->code); free(t); break; }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_modLock);
    if (mod && wa_defer_destroy_shader_module(dev, mod)) return;
    if (real_DestroyShaderModule) real_DestroyShaderModule(dev, mod, a);
}

static void dump_failed_compute(VkDevice dev, const VkComputePipelineCreateInfo *ci, VkResult r) {
    int seq = __sync_add_and_fetch(&g_m13_stats[16], 1);
    char base[256];
    snprintf(base, sizeof(base), "/sdcard/FCL/m13_dump_%d", seq);
    char spvPath[300], txtPath[300], specPath[300];
    snprintf(spvPath, sizeof(spvPath), "%s.spv", base);
    int fd = open(spvPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        snprintf(base, sizeof(base), "/sdcard/m13_dump_%d", seq);
        snprintf(spvPath, sizeof(spvPath), "%s.spv", base);
        fd = open(spvPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    }

    uint32_t *code = NULL; size_t bytes = 0;
    pthread_mutex_lock(&g_modLock);
    for (ModRec *m = g_mods; m; m = m->next) {
        if (m->mod == ci->stage.module && m->code && m->bytes > 0) {
            bytes = m->bytes;
            code = (uint32_t*)malloc(bytes);
            if (code) memcpy(code, m->code, bytes);
            break;
        }
    }
    pthread_mutex_unlock(&g_modLock);

    if (fd >= 0 && code) { ssize_t w = write(fd, code, bytes); (void)w; }
    if (fd >= 0) close(fd);

    snprintf(txtPath, sizeof(txtPath), "%s.txt", base);
    snprintf(specPath, sizeof(specPath), "%s.spec", base);
    int tf = open(txtPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (tf < 0 && strstr(base, "/sdcard/FCL/") != NULL) {
        // txt alongside wherever spv went (base already updated if fallback used)
        snprintf(txtPath, sizeof(txtPath), "%s.txt", base);
        tf = open(txtPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    }

    char entry[128] = "unknown";
    uint32_t caps[128]; int nCap = 0;
    uint32_t imgFmts[64]; int nIF = 0;
    uint32_t imgDims[16]; int nID = 0;
    uint32_t intWidths[16]; int nIW = 0;
    uint32_t fltWidths[16]; int nFW = 0;

    if (code && bytes >= 20) {
        uint32_t nW = bytes / 4;
        for (uint32_t i = 5; i < nW;) {
            uint32_t h = code[i];
            uint32_t wc = h >> 16, op = h & 0xffffu;
            if (wc == 0 || i + wc > nW) break;
            if (op == 15 && wc >= 4) { // OpEntryPoint
                const char *s = (const char*)&code[i + 3];
                strncpy(entry, s, sizeof(entry) - 1); entry[sizeof(entry) - 1] = 0;
            } else if (op == 17 && wc >= 2) { // OpCapability
                uint32_t v = code[i + 1]; bool dup = false;
                for (int k=0;k<nCap;k++) if (caps[k]==v) dup=true;
                if (!dup && nCap < 128) caps[nCap++] = v;
            } else if (op == 25 && wc >= 9) { // OpTypeImage
                uint32_t fmt = code[i + 8];
                bool dup = false;
                for (int k=0;k<nIF;k++) if (imgFmts[k]==fmt) dup=true;
                if (!dup && nIF < 64) imgFmts[nIF++] = fmt;
                uint32_t dm = code[i + 3]; bool d2 = false;
                for (int k=0;k<nID;k++) if (imgDims[k]==dm) d2=true;
                if (!d2 && nID < 16) imgDims[nID++] = dm;
            } else if (op == 21 && wc >= 3) { // OpTypeInt
                uint32_t bw = code[i + 2]; bool dup = false;
                for (int k=0;k<nIW;k++) if (intWidths[k]==bw) dup=true;
                if (!dup && nIW < 16) intWidths[nIW++] = bw;
            } else if (op == 22 && wc >= 3) { // OpTypeFloat
                uint32_t bw = code[i + 2]; bool dup = false;
                for (int k=0;k<nFW;k++) if (fltWidths[k]==bw) dup=true;
                if (!dup && nFW < 16) fltWidths[nFW++] = bw;
            }
            i += wc;
        }
    }
    free(code);

    if (tf >= 0) {
        char buf[2048];
        #define APPEND(...) do { int n = snprintf(buf, sizeof(buf), __VA_ARGS__); write(tf, buf, n); } while (0)
        APPEND("result=%d\nflags=0x%x\nstage=0x%x\nrequestedEntry=%s\nspvEntry=%s\nbytes=%zu\n", r, ci->flags, ci->stage.stage, ci->stage.pName ? ci->stage.pName : "?", entry, bytes);
        APPEND("capabilities(%d):", nCap);
        for (int k=0;k<nCap;k++) APPEND(" %u", caps[k]);
        APPEND("\nimageFormats(%d):", nIF);
        for (int k=0;k<nIF;k++) APPEND(" %u", imgFmts[k]);
        APPEND("\nimageDims:"); for (int k=0;k<nID;k++) APPEND(" %u", imgDims[k]);
        APPEND("\nintBitWidths:"); for (int k=0;k<nIW;k++) APPEND(" %u", intWidths[k]);
        APPEND("\nfloatBitWidths:"); for (int k=0;k<nFW;k++) APPEND(" %u", fltWidths[k]);
        APPEND("\n");
        pthread_mutex_lock(&g_lock);
        PipeLayoutRec *pr = find_pl(ci->layout);
        if (pr) {
            APPEND("pushConstants(%u):", pr->pcCount);
            for (uint32_t p = 0; p < pr->pcCount; p++) APPEND(" [stage=0x%x off=%u size=%u]", pr->pc[p].stageFlags, pr->pc[p].offset, pr->pc[p].size);
            APPEND("\nsets(%u):", pr->setCount);
            for (uint32_t s = 0; s < pr->setCount; s++) {
                LayoutRec *lr = NULL;
                for (LayoutRec *L = g_layouts; L; L = L->next) if (L->layout == pr->layouts[s]) { lr = L; break; }
                if (lr) {
                    for (uint32_t b = 0; b < lr->bindingCount; b++) {
                        APPEND("\n  set=%u binding=%u type=%d count=%u stageFlags=0x%x", s, lr->binds[b].binding, (int)lr->binds[b].descriptorType, lr->binds[b].descriptorCount, lr->binds[b].stageFlags);
                    }
                }
            }
        } else APPEND("\nlayout tracking not found\n");
        pthread_mutex_unlock(&g_lock);
        if (ci->stage.pSpecializationInfo) {
            const VkSpecializationInfo *si = ci->stage.pSpecializationInfo;
            APPEND("\nspecDataSize=%zu mapEntryCount=%u\n", (size_t)si->dataSize, si->mapEntryCount);
            for (uint32_t m = 0; m < si->mapEntryCount && m < 256; m++) {
                APPEND("  spec id=%u offset=%u size=%zu\n", si->pMapEntries[m].constantID, si->pMapEntries[m].offset, (size_t)si->pMapEntries[m].size);
            }
            if (si->pData && si->dataSize > 0) {
                int sf = open(specPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (sf >= 0) { write(sf, si->pData, si->dataSize); close(sf); }
            }
        } else APPEND("\nspecDataSize=0 mapEntryCount=0\n");
        close(tf);
    }
    char msg[400];
    int n = snprintf(msg, sizeof(msg), "[m13-dump] compute pipeline failed r=%d dumped %s (bytes=%zu entry=%s)\n", r, spvPath, bytes, entry);
    write(2, msg, n);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateComputePipelines(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo *cis, const VkAllocationCallbacks *a, VkPipeline *out) {
    init_dev_funcs(dev);
    if (!cis || !n || !out) return real_CreateComputePipelines(dev, cache, n, cis, a, out);
    // Fast path: let vendor driver compile the entire batch in parallel
    // Positive VkResult (e.g. VK_PIPELINE_COMPILE_REQUIRED) is not an error and must not trigger failure dump
    VkResult br = real_CreateComputePipelines(dev, cache, n, cis, a, out);
    if (br >= VK_SUCCESS) return br;

    if (n == 1) {
        out[0] = VK_NULL_HANDLE;
        dump_failed_compute(dev, &cis[0], br);
        return br;
    }

    // Fallback on batch failure: preserve any pipelines that succeeded and isolate/dump failing entries
    VkResult firstErr = br;
    for (uint32_t i = 0; i < n; i++) {
        if (out[i] != VK_NULL_HANDLE) continue;
        VkPipeline one = VK_NULL_HANDLE;
        VkResult r = real_CreateComputePipelines(dev, cache, 1, &cis[i], a, &one);
        if (r == VK_SUCCESS) {
            out[i] = one;
        } else {
            out[i] = VK_NULL_HANDLE;
            if (firstErr == VK_SUCCESS) firstErr = r;
            dump_failed_compute(dev, &cis[i], r);
        }
    }
    return firstErr;
}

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

/* Vendor vkCreateDevice fails to reject unsupported features in core, Vulkan11/12/13,
 * ConditionalRenderingEXT, and FragmentShadingRateKHR. Validate all requested VkBool32
 * fields against m13_GetPhysicalDeviceFeatures2 and return VK_ERROR_FEATURE_NOT_PRESENT
 * on any requested feature reported VK_FALSE. */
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
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT ||
           st == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT;
}

static void m13_enable_huawei_shader_cache(VkDevice dev) {
    const char *en = getenv("M13_SHADER_CACHE");
    if (en && (strcmp(en, "0") == 0 || strcmp(en, "off") == 0 || strcmp(en, "false") == 0)) return;
    typedef void (VKAPI_PTR *PFN_vkSetDeviceCacheDirHUAWEI)(VkDevice, const char*);
    PFN_vkSetDeviceCacheDirHUAWEI setCacheDir = (PFN_vkSetDeviceCacheDirHUAWEI)dev_proc(dev, "vkSetDeviceCacheDirHUAWEI");
    if (!setCacheDir) return;

    char cacheDir[512] = {0};
    const char *overrideDir = getenv("M13_SHADER_CACHE_DIR");
    if (overrideDir && overrideDir[0]) {
        strncpy(cacheDir, overrideDir, sizeof(cacheDir) - 1);
    } else {
        // Detect Android app package name from /proc/self/cmdline (e.g. "com.tungsten.fcl:game")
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
    write(2, msg, n);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    if (!ci) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult vr = m13_validate_requested_features(pd, ci);
    if (vr != VK_SUCCESS) return vr;

    VkDeviceCreateInfo local = *ci;
    const char **exts = (const char**)malloc(sizeof(const char*) * (ci->enabledExtensionCount + 1));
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

    // Find the last node in ci->pNext that requires modification or stripping; tail after it is linked zero-copy.
    const VkBaseInStructure *lastMut = NULL;
    for (const VkBaseInStructure *cur = (const VkBaseInStructure*)ci->pNext; cur; cur = (const VkBaseInStructure*)cur->pNext) {
        if (dev_pnext_needs_rewrite(cur->sType)) lastMut = cur;
    }

    struct ChainSlot slots[64];
    int ns = 0;
    VkBaseOutStructure *prev = NULL;
    bool hasDynStruct = false, hasM4Struct = false, hasV13Struct = false;
    if (lastMut) {
        const VkBaseInStructure *tailAfter = NULL;
        local.pNext = NULL;
        for (const VkBaseInStructure *cur = (const VkBaseInStructure*)ci->pNext; cur && ns < 64; cur = (const VkBaseInStructure*)cur->pNext) {
            if (cur->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT ||
                cur->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT) {
                // Strip feature structs whose vendor stubs return VK_FALSE so vkCreateDevice does not reject them
                if (cur == lastMut) { tailAfter = (const VkBaseInStructure*)cur->pNext; break; }
                continue;
            }
            size_t sz = known_struct_size(cur->sType);
            if (sz == 0) {
                // Unknown struct before a mutable node: avoid out-of-bounds read by stopping rewrite here
                if (prev) prev->pNext = (VkBaseOutStructure*)(uintptr_t)cur;
                else local.pNext = cur;
                tailAfter = NULL;
                break;
            }
            if (sz > sizeof(slots[0])) sz = sizeof(slots[0]);
            memcpy(&slots[ns], cur, sz);
            slots[ns].sType = cur->sType;
            slots[ns].pNext = NULL;

            if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
                ((VkPhysicalDeviceFeatures2*)&slots[ns])->features.vertexPipelineStoresAndAtomics = VK_TRUE;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES) {
                ((VkPhysicalDeviceVulkan11Features*)&slots[ns])->protectedMemory = VK_FALSE;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES) {
                ((VkPhysicalDeviceProtectedMemoryFeatures*)&slots[ns])->protectedMemory = VK_FALSE;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
                VkPhysicalDeviceVulkan13Features *f = (VkPhysicalDeviceVulkan13Features*)&slots[ns];
                if (wantDyn) f->dynamicRendering = VK_TRUE;
                if (wantM4) f->maintenance4 = VK_TRUE;
                hasV13Struct = true;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR) {
                ((VkPhysicalDeviceDynamicRenderingFeaturesKHR*)&slots[ns])->dynamicRendering = VK_TRUE;
                hasDynStruct = true;
            } else if (slots[ns].sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR) {
                ((VkPhysicalDeviceMaintenance4FeaturesKHR*)&slots[ns])->maintenance4 = VK_TRUE;
                hasM4Struct = true;
            }

            if (prev) prev->pNext = (VkBaseOutStructure*)&slots[ns];
            else local.pNext = &slots[ns];
            prev = (VkBaseOutStructure*)&slots[ns];
            ns++;
            if (cur == lastMut) { tailAfter = (const VkBaseInStructure*)cur->pNext; break; }
        }
        if (tailAfter) {
            if (prev) prev->pNext = (VkBaseOutStructure*)(uintptr_t)tailAfter;
            else local.pNext = tailAfter;
        }
    }

    // Prepend extra feature structs if needed (zero-copy with respect to existing tail)
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dynExtra = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    if (wantDyn && !hasDynStruct && !hasV13Struct) {
        dynExtra.pNext = (void*)(uintptr_t)local.pNext;
        local.pNext = &dynExtra;
    }
    VkPhysicalDeviceMaintenance4FeaturesKHR m4Extra = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR, NULL, VK_TRUE };
    if (wantM4 && !hasM4Struct && !hasV13Struct) {
        m4Extra.pNext = (void*)(uintptr_t)local.pNext;
        local.pNext = &m4Extra;
    }

    PFN_vkCreateDevice fn = (PFN_vkCreateDevice)real_gipa((VkInstance)g_real_inst, "vkCreateDevice");
    VkResult r = fn(pd, &local, a, out);
    free(exts);
    if (r == VK_SUCCESS && out && *out) {
        init_dev_funcs(*out);
        if (real_gdpa) wa_init(real_gdpa, *out);
        if (!g_first_dev) g_first_dev = *out;
        pthread_mutex_lock(&g_lock);
        DevState *ds = get_dev_state(*out, true);
        if (ds) ds->enabledExtMask = enabledExtMask;
        pthread_mutex_unlock(&g_lock);
        m13_enable_huawei_shader_cache(*out);
        m13_async_present_ensure_window();
    }
    return r;
}

struct Alias { const char *from; const char *to; };
static const struct Alias kAliases[] = {
    { "vkCmdBeginRenderingKHR", "vkCmdBeginRendering" },
    { "vkCmdEndRenderingKHR", "vkCmdEndRendering" },
    { "vkCmdCopyBuffer2KHR", "vkCmdCopyBuffer2" },
    { "vkCmdCopyImage2KHR", "vkCmdCopyImage2" },
    { "vkCmdCopyBufferToImage2KHR", "vkCmdCopyBufferToImage2" },
    { "vkCmdCopyImageToBuffer2KHR", "vkCmdCopyImageToBuffer2" },
    { "vkCmdBlitImage2KHR", "vkCmdBlitImage2" },
    { "vkCmdResolveImage2KHR", "vkCmdResolveImage2" },
    { "vkGetDeviceBufferMemoryRequirementsKHR", "vkGetDeviceBufferMemoryRequirements" },
    { "vkGetDeviceImageMemoryRequirementsKHR", "vkGetDeviceImageMemoryRequirements" },
    { "vkGetDeviceImageSparseMemoryRequirementsKHR", "vkGetDeviceImageSparseMemoryRequirements" },
    // Synchronization2 KHR aliases
    { "vkCmdPipelineBarrier2KHR", "vkCmdPipelineBarrier2" },
    { "vkCmdSetEvent2KHR", "vkCmdSetEvent2" },
    { "vkCmdResetEvent2KHR", "vkCmdResetEvent2" },
    { "vkCmdWaitEvents2KHR", "vkCmdWaitEvents2" },
    { "vkCmdWriteTimestamp2KHR", "vkCmdWriteTimestamp2" },
    { "vkQueueSubmit2KHR", "vkQueueSubmit2" },
    // Extended Dynamic State 1 & 2 EXT aliases
    { "vkCmdSetCullModeEXT", "vkCmdSetCullMode" },
    { "vkCmdSetFrontFaceEXT", "vkCmdSetFrontFace" },
    { "vkCmdSetPrimitiveTopologyEXT", "vkCmdSetPrimitiveTopology" },
    { "vkCmdSetViewportWithCountEXT", "vkCmdSetViewportWithCount" },
    { "vkCmdSetScissorWithCountEXT", "vkCmdSetScissorWithCount" },
    { "vkCmdBindVertexBuffers2EXT", "vkCmdBindVertexBuffers2" },
    { "vkCmdSetDepthTestEnableEXT", "vkCmdSetDepthTestEnable" },
    { "vkCmdSetDepthWriteEnableEXT", "vkCmdSetDepthWriteEnable" },
    { "vkCmdSetDepthCompareOpEXT", "vkCmdSetDepthCompareOp" },
    { "vkCmdSetDepthBoundsTestEnableEXT", "vkCmdSetDepthBoundsTestEnable" },
    { "vkCmdSetStencilTestEnableEXT", "vkCmdSetStencilTestEnable" },
    { "vkCmdSetStencilOpEXT", "vkCmdSetStencilOp" },
    { "vkCmdSetRasterizerDiscardEnableEXT", "vkCmdSetRasterizerDiscardEnable" },
    { "vkCmdSetDepthBiasEnableEXT", "vkCmdSetDepthBiasEnable" },
    { "vkCmdSetPrimitiveRestartEnableEXT", "vkCmdSetPrimitiveRestartEnable" },
    // Private Data EXT aliases
    { "vkCreatePrivateDataSlotEXT", "vkCreatePrivateDataSlot" },
    { "vkDestroyPrivateDataSlotEXT", "vkDestroyPrivateDataSlot" },
    { "vkSetPrivateDataEXT", "vkSetPrivateData" },
    { "vkGetPrivateDataEXT", "vkGetPrivateData" },
    // Descriptor Update Template KHR alias
    { "vkUpdateDescriptorSetWithTemplateKHR", "vkUpdateDescriptorSetWithTemplate" },
    { NULL, NULL }
};

static bool m13_sync_present_enabled(void) {
    const char *v = getenv("M13_SYNC_PRESENT");
    if (!v || !v[0]) return false;
    return (strcmp(v, "1") == 0 || strcmp(v, "on") == 0 || strcmp(v, "true") == 0);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_QueueSignalReleaseImageANDROID(
    VkQueue queue, uint32_t waitSemaphoreCount, const VkSemaphore *pWaitSemaphores,
    VkImage image, int *pNativeFenceFd) {
    PFN_vkQueueSignalReleaseImageANDROID fn = __atomic_load_n(&real_QueueSignalReleaseImageANDROID, __ATOMIC_ACQUIRE);
    if (!fn && g_first_dev) fn = (PFN_vkQueueSignalReleaseImageANDROID)dev_proc(g_first_dev, "vkQueueSignalReleaseImageANDROID");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;

    m13_async_present_ensure_window();
    VkResult r = fn(queue, waitSemaphoreCount, pWaitSemaphores, image, pNativeFenceFd);
    if (r == VK_SUCCESS && pNativeFenceFd && *pNativeFenceFd >= 0 && m13_sync_present_enabled()) {
        static int loggedOnce = 0;
        if (!__atomic_exchange_n(&loggedOnce, 1, __ATOMIC_RELAXED)) {
            log_msg("[m13] present sync active (M13_SYNC_PRESENT=1, waiting on releaseFenceFd before queueBuffer)\n");
        }
        struct pollfd pfd;
        pfd.fd = *pNativeFenceFd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr;
        do {
            pr = poll(&pfd, 1, 2000);
        } while (pr < 0 && errno == EINTR);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            // GPU work for this swapchain image is complete; hand NO_FENCE (-1) to SurfaceTexture/HWUI
            // so HWUI/SurfaceFlinger (latch_unsignaled=1) never samples an in-flight buffer or stalls GLES.
            close(*pNativeFenceFd);
            *pNativeFenceFd = -1;
            inc_stat(17);
            m13_stat_tick();
        } else if (pr == 0) {
            log_msg("[m13] WARNING: present sync fence poll timed out (2000ms)\n");
        }
    }
    return r;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL m13_GetDeviceProcAddr(VkDevice dev, const char *name) {
    if (!name) return NULL;
    ensure_loaded();
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)m13_GetDeviceProcAddr;

    /* Per Vulkan spec, device commands belonging to an extension must return NULL unless that extension
     * was explicitly enabled on this VkDevice (unsuffixed core 1.0-1.3 commands remain available). */
    uint64_t reqExt = m13_cmd_required_ext_bit(name);
    if (reqExt != 0) {
        if (!m13_dev_has_ext(dev, reqExt)) return NULL;
        if (!strcmp(name, "vkCmdSetLogicOpEXT")) return (PFN_vkVoidFunction)m13_CmdSetLogicOpEXT;
        if (!strcmp(name, "vkCmdSetPatchControlPointsEXT")) return (PFN_vkVoidFunction)m13_CmdSetPatchControlPointsEXT;
    }
    if (!strcmp(name, "vkCreateDescriptorSetLayout")) return (PFN_vkVoidFunction)m13_CreateDescriptorSetLayout;
    if (!strcmp(name, "vkDestroyDescriptorSetLayout")) return (PFN_vkVoidFunction)m13_DestroyDescriptorSetLayout;
    if (!strcmp(name, "vkCreateDescriptorUpdateTemplate") || !strcmp(name, "vkCreateDescriptorUpdateTemplateKHR")) return (PFN_vkVoidFunction)m13_CreateDescriptorUpdateTemplate;
    if (!strcmp(name, "vkDestroyDescriptorUpdateTemplate") || !strcmp(name, "vkDestroyDescriptorUpdateTemplateKHR")) return (PFN_vkVoidFunction)m13_DestroyDescriptorUpdateTemplate;
    if (!strcmp(name, "vkGetDescriptorSetLayoutSupport") || !strcmp(name, "vkGetDescriptorSetLayoutSupportKHR")) return (PFN_vkVoidFunction)m13_GetDescriptorSetLayoutSupport;
    if (!strcmp(name, "vkCreatePipelineLayout")) return (PFN_vkVoidFunction)m13_CreatePipelineLayout;
    if (!strcmp(name, "vkDestroyPipelineLayout")) return (PFN_vkVoidFunction)m13_DestroyPipelineLayout;
    if (!strcmp(name, "vkCmdPushDescriptorSetKHR")) return (PFN_vkVoidFunction)m13_CmdPushDescriptorSetKHR;
    if (!strcmp(name, "vkCmdPushDescriptorSetWithTemplateKHR") || !strcmp(name, "vkCmdPushDescriptorSetWithTemplate")) return (PFN_vkVoidFunction)m13_CmdPushDescriptorSetWithTemplateKHR;
    if (!strcmp(name, "vkCmdBindDescriptorSets")) return (PFN_vkVoidFunction)m13_CmdBindDescriptorSets;
    if (!strcmp(name, "vkAllocateCommandBuffers")) return (PFN_vkVoidFunction)m13_AllocateCommandBuffers;
    if (!strcmp(name, "vkFreeCommandBuffers")) return (PFN_vkVoidFunction)m13_FreeCommandBuffers;
    if (!strcmp(name, "vkBeginCommandBuffer")) return (PFN_vkVoidFunction)m13_BeginCommandBuffer;
    if (!strcmp(name, "vkResetCommandBuffer")) return (PFN_vkVoidFunction)m13_ResetCommandBuffer;
    if (!strcmp(name, "vkCreateCommandPool")) return (PFN_vkVoidFunction)m13_CreateCommandPool;
    if (!strcmp(name, "vkResetCommandPool")) return (PFN_vkVoidFunction)m13_ResetCommandPool;
    if (!strcmp(name, "vkEndCommandBuffer")) return (PFN_vkVoidFunction)m13_EndCommandBuffer;
    if (!strcmp(name, "vkDestroyCommandPool")) return (PFN_vkVoidFunction)m13_DestroyCommandPool;
    if (!strcmp(name, "vkDestroyDevice")) return (PFN_vkVoidFunction)m13_DestroyDevice;
    if (!strcmp(name, "vkCreateImage")) return (PFN_vkVoidFunction)m13_CreateImage;
    if (!strcmp(name, "vkDestroyImage")) return (PFN_vkVoidFunction)m13_DestroyImage;
    if (!strcmp(name, "vkCreateImageView")) return (PFN_vkVoidFunction)m13_CreateImageView;
    if (!strcmp(name, "vkGetDeviceBufferMemoryRequirements") || !strcmp(name, "vkGetDeviceBufferMemoryRequirementsKHR")) return (PFN_vkVoidFunction)m13_GetDeviceBufferMemoryRequirements;
    if (!strcmp(name, "vkGetDeviceImageMemoryRequirements") || !strcmp(name, "vkGetDeviceImageMemoryRequirementsKHR")) return (PFN_vkVoidFunction)m13_GetDeviceImageMemoryRequirements;
    if (!strcmp(name, "vkGetDeviceImageSparseMemoryRequirements") || !strcmp(name, "vkGetDeviceImageSparseMemoryRequirementsKHR")) return (PFN_vkVoidFunction)m13_GetDeviceImageSparseMemoryRequirements;
    if (!strcmp(name, "vkCreateRenderPass")) return (PFN_vkVoidFunction)m13_CreateRenderPass;
    if (!strcmp(name, "vkCreateRenderPass2") || !strcmp(name, "vkCreateRenderPass2KHR")) return (PFN_vkVoidFunction)m13_CreateRenderPass2;
    if (!strcmp(name, "vkCreateShaderModule")) return (PFN_vkVoidFunction)m13_CreateShaderModule;
    if (!strcmp(name, "vkDestroyShaderModule")) return (PFN_vkVoidFunction)m13_DestroyShaderModule;
    if (!strcmp(name, "vkCreateComputePipelines")) return (PFN_vkVoidFunction)m13_CreateComputePipelines;
    if (!strcmp(name, "vkGetQueryPoolResults")) return (PFN_vkVoidFunction)m13_GetQueryPoolResults;
    if (!strcmp(name, "vkQueueSignalReleaseImageANDROID")) {
        PFN_vkQueueSignalReleaseImageANDROID realFn = (PFN_vkQueueSignalReleaseImageANDROID)dev_proc(dev, name);
        if (!realFn) return NULL;
        __atomic_store_n(&real_QueueSignalReleaseImageANDROID, realFn, __ATOMIC_RELEASE);
        return (PFN_vkVoidFunction)m13_QueueSignalReleaseImageANDROID;
    }
    PFN_vkVoidFunction dp = div_GetDeviceProcAddr(dev, name);
    if (dp) return dp;
    PFN_vkVoidFunction wp = wa_GetDeviceProcAddr(dev, name);
    if (wp) return wp;

    PFN_vkGetDeviceProcAddr gd = real_gdpa ? real_gdpa : (real_lib ? (real_gdpa = (GdpaFn)dlsym(real_lib, "vkGetDeviceProcAddr")) : NULL);
    PFN_vkVoidFunction p = gd ? gd(dev, name) : NULL;
    if (p) return p;
    for (int i = 0; kAliases[i].from; i++) if (!strcmp(name, kAliases[i].from)) return gd ? gd(dev, kAliases[i].to) : NULL;
    return NULL;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL m13_GetInstanceProcAddr(VkInstance inst, const char *name) {
    if (!name) return NULL;
    ensure_loaded();
    if (inst && !g_real_inst) __sync_val_compare_and_swap(&g_real_inst, 0, (uint64_t)inst);
    if (!strcmp(name, "vkGetInstanceProcAddr") || !strcmp(name, "vk_icdGetInstanceProcAddr")) return (PFN_vkVoidFunction)m13_GetInstanceProcAddr;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)m13_GetDeviceProcAddr;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)m13_CreateDevice;
    if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return (PFN_vkVoidFunction)m13_EnumerateDeviceExtensionProperties;
    if (!strcmp(name, "vkGetPhysicalDeviceProperties")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceProperties;
    if (!strcmp(name, "vkGetPhysicalDeviceProperties2") || !strcmp(name, "vkGetPhysicalDeviceProperties2KHR")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceProperties2;
    if (!strcmp(name, "vkGetPhysicalDeviceFeatures")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceFeatures;
    if (!strcmp(name, "vkGetPhysicalDeviceFormatProperties")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceFormatProperties;
    if (!strcmp(name, "vkGetPhysicalDeviceFormatProperties2") || !strcmp(name, "vkGetPhysicalDeviceFormatProperties2KHR")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceFormatProperties2;
    if (!strcmp(name, "vkGetPhysicalDeviceImageFormatProperties")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceImageFormatProperties;
    if (!strcmp(name, "vkGetPhysicalDeviceImageFormatProperties2") || !strcmp(name, "vkGetPhysicalDeviceImageFormatProperties2KHR")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceImageFormatProperties2;
    if (!strcmp(name, "vkGetPhysicalDeviceFeatures2") || !strcmp(name, "vkGetPhysicalDeviceFeatures2KHR")) return (PFN_vkVoidFunction)m13_GetPhysicalDeviceFeatures2;
    if (!real_gipa) return NULL;
    PFN_vkVoidFunction p = real_gipa((VkInstance)inst, name);
    if (!p && !strcmp(name, "vkGetPhysicalDeviceToolPropertiesEXT")) p = real_gipa((VkInstance)inst, "vkGetPhysicalDeviceToolProperties");
    if (!p && g_real_inst && inst != (VkInstance)g_real_inst) {
        p = real_gipa((VkInstance)g_real_inst, name);
        if (!p && !strcmp(name, "vkGetPhysicalDeviceToolPropertiesEXT")) p = real_gipa((VkInstance)g_real_inst, "vkGetPhysicalDeviceToolProperties");
    }
    return p;
}

static uint64_t g_vendor_dev_struct[32];

__attribute__((visibility("default")))
struct HwModule {
    uint32_t tag; uint16_t mapi, hapi;
    const char *id, *name, *author;
    void *methods, *dso;
    uint64_t reserved[16];
} HMI;

#include <pthread.h>

static int my_hal_open(void *mod, const char *id, void **out_dev);
static void *g_my_hal_methods[8] = { (void*)my_hal_open, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void load_vendor_once(void) {
    char src_desc[320] = {0};
    void *lib = m13_load_vendor_icd((const void *)&m13_GetInstanceProcAddr, src_desc, sizeof(src_desc));
    if (!lib) {
        log_msg("[m13] WARNING: vendor ICD lazy load failed\n");
        return;
    }
    GipaFn gipa = (GipaFn)dlsym(lib, "vkGetInstanceProcAddr");
    GdpaFn gdpa = (GdpaFn)dlsym(lib, "vkGetDeviceProcAddr");
    void *hmi = dlsym(lib, "HMI");
    if (!gipa) {
        log_msg("[m13] WARNING: vendor GIPA missing, keeping ICD unloaded\n");
        dlclose(lib);
        return;
    }

    if (hmi) {
        memcpy(&HMI, hmi, 64);
        /* Keep our own methods table so vendor loader calls route through my_hal_open */
        HMI.methods = g_my_hal_methods;
    }
    if (gdpa) __atomic_store_n(&real_gdpa, gdpa, __ATOMIC_RELEASE);
    __atomic_store_n(&real_gipa, gipa, __ATOMIC_RELEASE);
    __atomic_store_n(&real_hmi, hmi, __ATOMIC_RELEASE);

    /* Unlock vendor feature validator once per vendor mapping (before publishing real_lib) */
    Dl_info vdi;
    if (dladdr((void *)gipa, &vdi) && vdi.dli_fbase) {
        m13_unlock_vendor_validator(vdi.dli_fbase);
    }

    __atomic_store_n(&real_lib, lib, __ATOMIC_RELEASE);
    log_msg("[m13] vendor ICD lazy-loaded and HMI ready\n");
}

static void ensure_loaded(void) {
    if (__atomic_load_n(&real_lib, __ATOMIC_ACQUIRE)) return;
    static pthread_once_t s_vendor_once = PTHREAD_ONCE_INIT;
    pthread_once(&s_vendor_once, load_vendor_once);
}

static int my_hal_open(void *mod, const char *id, void **out_dev) {
    (void)mod;
    ensure_loaded();
    void *hmi = __atomic_load_n(&real_hmi, __ATOMIC_ACQUIRE);
    if (!hmi) return -1;
    void **methods = *(void***)((char*)hmi + 32);
    typedef int (*OpenFn)(void*, const char*, void**);
    int r = ((OpenFn)methods[0])(hmi, id, out_dev);
    if (r == 0 && out_dev && *out_dev) {
        memcpy(g_vendor_dev_struct, *out_dev, sizeof(g_vendor_dev_struct));
        g_vendor_dev_struct[17] = (uint64_t)m13_GetInstanceProcAddr;
        *out_dev = g_vendor_dev_struct;
        log_msg("[m13] HAL open ok, wrapper GIPA installed\n");
    } else {
        char b[128]; int n = snprintf(b, sizeof(b), "[m13] HAL open failed r=%d\n", r); write(2, b, n);
    }
    return r;
}

/* Constructor MUST NOT load vendor ICD or call android_dlopen_ext/dlopen:
 * Zalith's loadCustomVulkan loads liblinkerhook.so into a private namespace before
 * dlopen'ing the driver plugin, and only calls set_handles() AFTER dlopen() returns.
 * Doing dlopen in our constructor re-enters liblinkerhook before set_handles() and
 * jumps to a NULL real_android_dlopen_ext pointer. Populate static HMI metadata only. */
__attribute__((constructor))
static void m13_init(void) {
    memset(&HMI, 0, sizeof(HMI));
    HMI.tag = 0x48574d54u; /* HARDWARE_MODULE_TAG */
    HMI.mapi = 1;
    HMI.hapi = 0x100;
    HMI.id = "vulkan";
    HMI.name = "HVGR Vulkan Driver";
    HMI.author = "Huawei Limited";
    HMI.methods = g_my_hal_methods;
    log_msg("[m13] libmaleoon_wrap loaded (deferred vendor init)\n");
}

#include <pthread.h>
__attribute__((visibility("default")))
int wrap_noop_pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
__asm__(".globl pthread_mutex_destroy\n.set pthread_mutex_destroy, wrap_noop_pthread_mutex_destroy");

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance inst, const char *name) { return m13_GetInstanceProcAddr(inst, name); }
__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst, const char *name) { return m13_GetInstanceProcAddr(inst, name); }
__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice dev, const char *name) { return m13_GetDeviceProcAddr(dev, name); }
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t *v) { if (v && *v > 3) *v = 3; return VK_SUCCESS; }
