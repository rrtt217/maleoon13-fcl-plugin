#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <poll.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

#include "m13_common.h"
#include "vendor_loader.h"
#include "async_present.h"
#include "vk13_caps.h"
#include "push_desc_emul.h"
#include "divisor_emul.h"
#include "fmt_sub.h"
#include "shader_mod.h"
#include "hvgr_workarounds.h"

void m13_log_msg(const char *s) {
    if (s) (void)write(2, s, strlen(s));
}

typedef PFN_vkGetInstanceProcAddr GipaFn;
typedef PFN_vkGetDeviceProcAddr GdpaFn;

static GipaFn real_gipa = NULL;
static GdpaFn real_gdpa = NULL;
static void *real_lib = NULL;
static void *real_hmi = NULL;
static uint64_t g_real_inst = 0;
static VkDevice g_first_dev = VK_NULL_HANDLE;
static pthread_mutex_t g_coreLock = PTHREAD_MUTEX_INITIALIZER;

/* Cached core device functions owned by maleoon_fcl.c */
static PFN_vkAllocateCommandBuffers real_AllocateCommandBuffers;
static PFN_vkFreeCommandBuffers real_FreeCommandBuffers;
static PFN_vkBeginCommandBuffer real_BeginCommandBuffer;
static PFN_vkResetCommandBuffer real_ResetCommandBuffer;
static PFN_vkEndCommandBuffer g_real_ecb = NULL;
static PFN_vkCreateCommandPool real_CreateCommandPool;
static PFN_vkResetCommandPool real_ResetCommandPool;
static PFN_vkDestroyCommandPool real_DestroyCommandPool;
static PFN_vkGetQueryPoolResults real_GetQueryPoolResults;

typedef VkResult (VKAPI_PTR *PFN_vkQueueSignalReleaseImageANDROID)(
    VkQueue queue, uint32_t waitSemaphoreCount, const VkSemaphore *pWaitSemaphores,
    VkImage image, int *pNativeFenceFd);
static PFN_vkQueueSignalReleaseImageANDROID real_QueueSignalReleaseImageANDROID = NULL;

/* =========================================================================
 * Shared vendor dispatch & device bootstrap accessors (m13_common.h)
 * ========================================================================= */

PFN_vkVoidFunction m13_real_inst_proc(const char *name) {
    return real_gipa ? real_gipa((VkInstance)g_real_inst, name) : NULL;
}

PFN_vkVoidFunction m13_real_dev_proc(VkDevice dev, const char *name) {
    if (!real_gdpa && real_lib) real_gdpa = (GdpaFn)dlsym(real_lib, "vkGetDeviceProcAddr");
    return real_gdpa ? real_gdpa(dev, name) : NULL;
}

VkDevice m13_get_first_dev(void) {
    return __atomic_load_n(&g_first_dev, __ATOMIC_ACQUIRE);
}

void m13_init_all_dev_funcs(VkDevice dev) {
    if (real_gdpa) div_init(real_gdpa);
    if (!dev) return;
    if (real_gdpa) wa_init(real_gdpa, dev);
    push_init_dev_funcs(dev);
    fmt_init_dev_funcs(dev);
    smod_init_dev_funcs(dev);
    if (real_AllocateCommandBuffers) return;
    real_AllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)m13_real_dev_proc(dev, "vkAllocateCommandBuffers");
    real_FreeCommandBuffers = (PFN_vkFreeCommandBuffers)m13_real_dev_proc(dev, "vkFreeCommandBuffers");
    real_BeginCommandBuffer = (PFN_vkBeginCommandBuffer)m13_real_dev_proc(dev, "vkBeginCommandBuffer");
    real_ResetCommandBuffer = (PFN_vkResetCommandBuffer)m13_real_dev_proc(dev, "vkResetCommandBuffer");
    g_real_ecb = (PFN_vkEndCommandBuffer)m13_real_dev_proc(dev, "vkEndCommandBuffer");
    real_CreateCommandPool = (PFN_vkCreateCommandPool)m13_real_dev_proc(dev, "vkCreateCommandPool");
    real_ResetCommandPool = (PFN_vkResetCommandPool)m13_real_dev_proc(dev, "vkResetCommandPool");
    real_DestroyCommandPool = (PFN_vkDestroyCommandPool)m13_real_dev_proc(dev, "vkDestroyCommandPool");
    real_GetQueryPoolResults = (PFN_vkGetQueryPoolResults)m13_real_dev_proc(dev, "vkGetQueryPoolResults");
}

void m13_on_device_created(VkDevice dev) {
    m13_init_all_dev_funcs(dev);
    pthread_mutex_lock(&g_coreLock);
    if (!g_first_dev) __atomic_store_n(&g_first_dev, dev, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_coreLock);
    m13_async_present_ensure_window();
}

/* =========================================================================
 * Statistics (lock-free counters, 3s delta reporting)
 * ========================================================================= */

uint32_t g_m13_stats[M13_STAT_COUNT] = {0};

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
    uint32_t syncPres   = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_SYNC_PRES], 0);
    uint32_t spvSplit   = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_SPV_SPLIT], 0);
    uint32_t emptyRpFix = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_EMPTY_RP], 0);
    uint32_t gsIndSplit = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_GS_IND_SPLIT], 0);
    uint32_t gsIndDir   = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_GS_IND_DIR], 0);
    uint32_t spvAcMerge = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_SPV_AC], 0);
    uint32_t dslFix     = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_DSL_FIX], 0);
    uint32_t bdaFix     = __sync_lock_test_and_set(&g_m13_stats[M13_STAT_BDA_FIX], 0);
    pthread_mutex_unlock(&statLock);
    time_t wt = time(NULL);
    struct tm tmv;
    localtime_r(&wt, &tmv);
    char ts[16];
    strftime(ts, sizeof(ts), "%H:%M:%S", &tmv);
    char b[512];
    int n = snprintf(b, sizeof(b),
        "[m13-stat %s +%lds] push(calls=%u w=%u reemit=%u reset=%u err=%u) bindDS=%u draws(d=%u idx=%u ind=%u iind=%u) divExp(d=%u i=%u miss=%u) pipeErr=%u submit=%u fmtSubst=%u spvAc=%u spvSplit=%u dslFix=%u bdaFix=%u emptyRp=%u gsDir=%u gsInd=%u syncPres=%u\n",
        ts, dt, v[0], v[1], v[2], v[3], v[5], v[4], v[6], v[7], v[8], v[9],
        v[10], v[11], v[12], v[13], v[14], v[15],
        spvAcMerge, spvSplit, dslFix, bdaFix, emptyRpFix, gsIndDir, gsIndSplit, syncPres);
    if (n > 0) (void)write(2, b, (size_t)n);
}

/* =========================================================================
 * Command buffer, command pool, device lifecycle fan-out & query/present
 * ========================================================================= */

static VKAPI_ATTR VkResult VKAPI_CALL m13_AllocateCommandBuffers(
    VkDevice dev, const VkCommandBufferAllocateInfo *ai, VkCommandBuffer *cbs) {
    m13_init_all_dev_funcs(dev);
    if (!m13_get_first_dev()) {
        pthread_mutex_lock(&g_coreLock);
        if (!g_first_dev) __atomic_store_n(&g_first_dev, dev, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_coreLock);
    }
    VkResult r = real_AllocateCommandBuffers(dev, ai, cbs);
    if (r == VK_SUCCESS) {
        push_on_allocate_cbs(dev, ai->commandPool, cbs, ai->commandBufferCount);
        div_on_allocate_cbs(dev, ai->commandPool, cbs, ai->commandBufferCount);
        wa_on_allocate_cbs(dev, ai->commandPool, cbs, ai->commandBufferCount);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL m13_FreeCommandBuffers(
    VkDevice dev, VkCommandPool pool, uint32_t count, const VkCommandBuffer *cbs) {
    div_on_free_cbs(dev, cbs, count);
    wa_on_free_cbs(dev, cbs, count);
    push_on_free_cbs(dev, cbs, count);
    if (real_FreeCommandBuffers) real_FreeCommandBuffers(dev, pool, count, cbs);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_BeginCommandBuffer(
    VkCommandBuffer cb, const VkCommandBufferBeginInfo *bi) {
    push_on_reset_cb(cb);
    div_on_begin_cb(cb);
    wa_on_begin_cb(cb, bi ? bi->flags : 0);
    VkCommandBufferBeginInfo localBi;
    VkCommandBufferInheritanceInfo localInh;
    VkCommandBufferInheritanceRenderingInfo localInhRend;
    const VkCommandBufferBeginInfo *useBi =
        wa_sanitize_begin_cb_info(bi, &localBi, &localInh, &localInhRend) ? &localBi : bi;
    return real_BeginCommandBuffer ? real_BeginCommandBuffer(cb, useBi) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_ResetCommandBuffer(
    VkCommandBuffer cb, VkCommandBufferResetFlags flags) {
    push_on_reset_cb(cb);
    div_on_begin_cb(cb);
    wa_on_begin_cb(cb, 0);
    return real_ResetCommandBuffer ? real_ResetCommandBuffer(cb, flags) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_EndCommandBuffer(VkCommandBuffer cb) {
    div_on_end_cb(cb);
    if (!g_real_ecb && m13_get_first_dev()) {
        g_real_ecb = (PFN_vkEndCommandBuffer)m13_real_dev_proc(m13_get_first_dev(), "vkEndCommandBuffer");
    }
    return g_real_ecb ? g_real_ecb(cb) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_CreateCommandPool(
    VkDevice dev, const VkCommandPoolCreateInfo *ci,
    const VkAllocationCallbacks *a, VkCommandPool *out) {
    m13_init_all_dev_funcs(dev);
    if (!real_CreateCommandPool) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = real_CreateCommandPool(dev, ci, a, out);
    if (r == VK_SUCCESS && out && *out && ci) {
        div_on_create_command_pool(dev, *out, ci->queueFamilyIndex);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_ResetCommandPool(
    VkDevice dev, VkCommandPool pool, VkCommandPoolResetFlags flags) {
    push_on_reset_command_pool(dev, pool);
    div_on_reset_command_pool(dev, pool);
    wa_on_reset_command_pool(dev, pool);
    return real_ResetCommandPool ? real_ResetCommandPool(dev, pool, flags) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyCommandPool(
    VkDevice dev, VkCommandPool pool, const VkAllocationCallbacks *a) {
    div_on_destroy_command_pool(dev, pool);
    wa_on_destroy_command_pool(dev, pool);
    push_on_destroy_command_pool(dev, pool);
    if (real_DestroyCommandPool) real_DestroyCommandPool(dev, pool, a);
}

static VKAPI_ATTR void VKAPI_CALL m13_DestroyDevice(VkDevice dev, const VkAllocationCallbacks *a) {
    div_on_destroy_device(dev);
    wa_on_destroy_device(dev);
    push_on_destroy_device(dev);
    fmt_on_destroy_device(dev);
    smod_on_destroy_device(dev);

    bool noDevsLeft = false;
    VkDevice rem = caps_unregister_dev(dev, &noDevsLeft);
    pthread_mutex_lock(&g_coreLock);
    if (g_first_dev == dev) __atomic_store_n(&g_first_dev, rem, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_coreLock);

    if (noDevsLeft) m13_async_present_detach_all();

    PFN_vkDestroyDevice rd = (PFN_vkDestroyDevice)m13_real_dev_proc(dev, "vkDestroyDevice");
    if (rd) rd(dev, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_GetQueryPoolResults(
    VkDevice dev, VkQueryPool queryPool, uint32_t firstQuery, uint32_t queryCount,
    size_t dataSize, void *pData, VkDeviceSize stride, VkQueryResultFlags flags) {
    m13_init_all_dev_funcs(dev);
    if (!real_GetQueryPoolResults) return VK_ERROR_INITIALIZATION_FAILED;
    /* Vendor ICD over-validates stride >= minStride and dataSize/queryCount >= stride even for
     * queryCount == 1 (where stride is unused) and tight tail dataSize for queryCount > 1. */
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
            if (n > 0) (void)write(2, b, (size_t)n);
        }
    }
    return r;
}

static bool m13_sync_present_enabled(void) {
    const char *v = getenv("M13_SYNC_PRESENT");
    if (!v || !v[0]) return false;
    return (strcmp(v, "1") == 0 || strcmp(v, "on") == 0 || strcmp(v, "true") == 0);
}

static VKAPI_ATTR VkResult VKAPI_CALL m13_QueueSignalReleaseImageANDROID(
    VkQueue queue, uint32_t waitSemaphoreCount, const VkSemaphore *pWaitSemaphores,
    VkImage image, int *pNativeFenceFd) {
    PFN_vkQueueSignalReleaseImageANDROID fn = __atomic_load_n(&real_QueueSignalReleaseImageANDROID, __ATOMIC_ACQUIRE);
    if (!fn && m13_get_first_dev()) {
        fn = (PFN_vkQueueSignalReleaseImageANDROID)m13_real_dev_proc(m13_get_first_dev(), "vkQueueSignalReleaseImageANDROID");
    }
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;

    m13_async_present_ensure_window();
    VkResult r = fn(queue, waitSemaphoreCount, pWaitSemaphores, image, pNativeFenceFd);
    if (r == VK_SUCCESS && pNativeFenceFd && *pNativeFenceFd >= 0 && m13_sync_present_enabled()) {
        static int loggedOnce = 0;
        if (!__atomic_exchange_n(&loggedOnce, 1, __ATOMIC_RELAXED)) {
            m13_log_msg("[m13] present sync active (M13_SYNC_PRESENT=1, waiting on releaseFenceFd before queueBuffer)\n");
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
            close(*pNativeFenceFd);
            *pNativeFenceFd = -1;
            m13_inc_stat(M13_STAT_SYNC_PRES);
            m13_stat_tick();
        } else if (pr == 0) {
            m13_log_msg("[m13] WARNING: present sync fence poll timed out (2000ms)\n");
        }
    }
    return r;
}

/* =========================================================================
 * GIPA / GDPA dispatch & core 1.3 alias table
 * ========================================================================= */

static void ensure_loaded(void);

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
    /* Synchronization2 KHR aliases */
    { "vkCmdPipelineBarrier2KHR", "vkCmdPipelineBarrier2" },
    { "vkCmdSetEvent2KHR", "vkCmdSetEvent2" },
    { "vkCmdResetEvent2KHR", "vkCmdResetEvent2" },
    { "vkCmdWaitEvents2KHR", "vkCmdWaitEvents2" },
    { "vkCmdWriteTimestamp2KHR", "vkCmdWriteTimestamp2" },
    { "vkQueueSubmit2KHR", "vkQueueSubmit2" },
    /* Extended Dynamic State 1 & 2 EXT aliases */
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
    /* Private Data EXT aliases */
    { "vkCreatePrivateDataSlotEXT", "vkCreatePrivateDataSlot" },
    { "vkDestroyPrivateDataSlotEXT", "vkDestroyPrivateDataSlot" },
    { "vkSetPrivateDataEXT", "vkSetPrivateData" },
    { "vkGetPrivateDataEXT", "vkGetPrivateData" },
    /* Descriptor Update Template KHR alias */
    { "vkUpdateDescriptorSetWithTemplateKHR", "vkUpdateDescriptorSetWithTemplate" },
    { NULL, NULL }
};

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL m13_GetDeviceProcAddr(VkDevice dev, const char *name) {
    if (!name) return NULL;
    ensure_loaded();
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)m13_GetDeviceProcAddr;

    /* Per Vulkan spec, device commands belonging to an extension must return NULL unless that extension
     * was explicitly enabled on this VkDevice (unsuffixed core 1.0-1.3 commands remain available). */
    uint64_t reqExt = m13_cmd_required_ext_bit(name);
    if (reqExt != 0) {
        if (!caps_dev_has_ext(dev, reqExt)) return NULL;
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
        PFN_vkQueueSignalReleaseImageANDROID realFn =
            (PFN_vkQueueSignalReleaseImageANDROID)m13_real_dev_proc(dev, name);
        if (!realFn) return NULL;
        __atomic_store_n(&real_QueueSignalReleaseImageANDROID, realFn, __ATOMIC_RELEASE);
        return (PFN_vkVoidFunction)m13_QueueSignalReleaseImageANDROID;
    }
    PFN_vkVoidFunction dp = div_GetDeviceProcAddr(dev, name);
    if (dp) return dp;
    PFN_vkVoidFunction wp = wa_GetDeviceProcAddr(dev, name);
    if (wp) return wp;

    PFN_vkGetDeviceProcAddr gd = real_gdpa
        ? real_gdpa
        : (real_lib ? (real_gdpa = (GdpaFn)dlsym(real_lib, "vkGetDeviceProcAddr")) : NULL);
    PFN_vkVoidFunction p = gd ? gd(dev, name) : NULL;
    if (p) return p;
    for (int i = 0; kAliases[i].from; i++) {
        if (!strcmp(name, kAliases[i].from)) return gd ? gd(dev, kAliases[i].to) : NULL;
    }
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

/* =========================================================================
 * Android HAL / HMI hook & exported ICD entry points
 * ========================================================================= */

static uint64_t g_vendor_dev_struct[32];

__attribute__((visibility("default")))
struct HwModule {
    uint32_t tag; uint16_t mapi, hapi;
    const char *id, *name, *author;
    void *methods, *dso;
    uint64_t reserved[16];
} HMI;

static int my_hal_open(void *mod, const char *id, void **out_dev);
static void *g_my_hal_methods[8] = { (void *)my_hal_open, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void load_vendor_once(void) {
    char src_desc[320] = {0};
    void *lib = m13_load_vendor_icd((const void *)&m13_GetInstanceProcAddr, src_desc, sizeof(src_desc));
    if (!lib) {
        m13_log_msg("[m13] WARNING: vendor ICD lazy load failed\n");
        return;
    }
    GipaFn gipa = (GipaFn)dlsym(lib, "vkGetInstanceProcAddr");
    GdpaFn gdpa = (GdpaFn)dlsym(lib, "vkGetDeviceProcAddr");
    void *hmi = dlsym(lib, "HMI");
    if (!gipa) {
        m13_log_msg("[m13] WARNING: vendor GIPA missing, keeping ICD unloaded\n");
        dlclose(lib);
        return;
    }

    if (hmi) {
        memcpy(&HMI, hmi, 64);
        HMI.methods = g_my_hal_methods;
    }
    if (gdpa) __atomic_store_n(&real_gdpa, gdpa, __ATOMIC_RELEASE);
    __atomic_store_n(&real_gipa, gipa, __ATOMIC_RELEASE);
    __atomic_store_n(&real_hmi, hmi, __ATOMIC_RELEASE);

    Dl_info vdi;
    if (dladdr((void *)gipa, &vdi) && vdi.dli_fbase) {
        m13_unlock_vendor_validator(vdi.dli_fbase);
    }

    __atomic_store_n(&real_lib, lib, __ATOMIC_RELEASE);
    m13_log_msg("[m13] vendor ICD lazy-loaded and HMI ready\n");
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
    void **methods = *(void ***)((char *)hmi + 32);
    typedef int (*OpenFn)(void *, const char *, void **);
    int r = ((OpenFn)methods[0])(hmi, id, out_dev);
    if (r == 0 && out_dev && *out_dev) {
        memcpy(g_vendor_dev_struct, *out_dev, sizeof(g_vendor_dev_struct));
        g_vendor_dev_struct[17] = (uint64_t)m13_GetInstanceProcAddr;
        *out_dev = g_vendor_dev_struct;
        m13_log_msg("[m13] HAL open ok, wrapper GIPA installed\n");
    } else {
        char b[128];
        int n = snprintf(b, sizeof(b), "[m13] HAL open failed r=%d\n", r);
        if (n > 0) (void)write(2, b, (size_t)n);
    }
    return r;
}

/* Constructor MUST NOT load vendor ICD or call android_dlopen_ext/dlopen:
 * Zalith's loadCustomVulkan loads liblinkerhook.so into a private namespace before
 * dlopen'ing the driver plugin, and only calls set_handles() AFTER dlopen() returns.
 * Populate static HMI metadata only. */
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
    m13_log_msg("[m13] libmaleoon_wrap loaded (deferred vendor init)\n");
}

__attribute__((visibility("default")))
int wrap_noop_pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
__asm__(".globl pthread_mutex_destroy\n.set pthread_mutex_destroy, wrap_noop_pthread_mutex_destroy");

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vk_icdGetInstanceProcAddr(VkInstance inst, const char *name) { return m13_GetInstanceProcAddr(inst, name); }

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vkGetInstanceProcAddr(VkInstance inst, const char *name) { return m13_GetInstanceProcAddr(inst, name); }

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vkGetDeviceProcAddr(VkDevice dev, const char *name) { return m13_GetDeviceProcAddr(dev, name); }

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL
vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t *v) { if (v && *v > 3) *v = 3; return VK_SUCCESS; }
