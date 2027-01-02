#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include "m13_common.h"
#include "divisor_spv.h"
#include "divisor_emul.h"
#include "fmt_sub.h"
#include "hvgr_workarounds.h"
#include "spv/shader_mod.h"
#include "wa/wa_bda_table.h"

#define MAX_DIV_BIND 16
#define MAX_DIV_RULES 16

static PFN_vkGetDeviceProcAddr g_gdpa = NULL;
static pthread_mutex_t g_dlock = PTHREAD_MUTEX_INITIALIZER;


typedef struct DivRule { uint32_t binding; uint32_t divisor; uint32_t stride; } DivRule;
typedef struct PipeDiv {
    VkDevice dev;
    VkPipeline pipe;          /* primary: native HW divisor when hwDivSupported, else divisor=1 */
    VkPipeline fallbackPipe;  /* fallback divisor=1 pipeline (only when hwDivSupported) */
    int ruleCount;
    bool hwDivSupported;      /* true if all instance divisors >= 1 (HW handles firstInstance==0 natively) */
    DivRule rules[MAX_DIV_RULES];
    struct PipeDiv *next;
} PipeDiv;

typedef struct ScratchBlock {
    VkBuffer buf;
    VkDeviceMemory mem;
    VkDeviceSize size;
    VkDeviceSize used;
    struct ScratchBlock *next;
} ScratchBlock;

typedef struct CbBlock {
    ScratchBlock *b;
    VkDeviceSize used;
    struct CbBlock *next;
} CbBlock;

typedef struct AllocExpSet { VkDescriptorSet set; struct AllocExpSet *next; } AllocExpSet;

typedef struct DivCb {
    VkCommandBuffer cb;
    VkDevice dev;
    VkCommandPool pool;
    VkCommandBuffer expCb;
    bool expBegun, expEnded;
    int expTaskCount;
    CbBlock *blocks;
    VkBuffer boundBufs[32];
    VkDeviceSize boundOffs[32];
    VkPipeline curPipe;
    AllocExpSet *expSets;
    VkCommandBuffer *execExpCbs;
    uint32_t execExpCount;
    uint32_t execExpCap;
    struct DivCb *next;
} DivCb;

typedef struct DivPoolRec {
    VkDevice dev;
    VkCommandPool pool;
    uint32_t queueFamilyIndex;
    struct DivPoolRec *next;
} DivPoolRec;

typedef struct DevDiv {
    VkDevice dev;
    pthread_mutex_t poolLock;
    bool initDone;
    uint32_t queueFamilyIndex;
    VkShaderModule mod;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkPipeline pipe;
    VkCommandPool cmdPool;
    VkDescriptorPool descPool;
    ScratchBlock *allBlocks; // all blocks allocated on this device (freed at destroy)
    struct DevDiv *next;
} DevDiv;

#define DIV_BUCKETS M13_BUCKETS
static inline uint32_t div_bucket(uint64_t h) {
    return m13_bucket(h);
}

static PipeDiv *g_pipes[DIV_BUCKETS] = {0};
static DivCb *g_dcbs[DIV_BUCKETS] = {0};
static DevDiv *g_ddevs = NULL;
static DivPoolRec *g_dpools = NULL;
static volatile uint32_t g_divPipeCount = 0;
static volatile uint32_t g_divExpPending = 0;

static PFN_vkCreateGraphicsPipelines r_cgp;
static PFN_vkDestroyPipeline r_dp;
static PFN_vkCmdBindPipeline r_cbp;
static PFN_vkCmdBindVertexBuffers r_cbvb;
static PFN_vkCmdDraw r_cd;
static PFN_vkCmdDrawIndirect r_cd_ind;
static PFN_vkCmdDrawIndexedIndirect r_cdi_ind;
static PFN_vkCmdDrawIndexed r_cdi;
static PFN_vkCreateShaderModule r_csm;
static PFN_vkCreateDescriptorSetLayout r_cdsl;
static PFN_vkCreatePipelineLayout r_cpl;
static PFN_vkCreateComputePipelines r_ccp;
static PFN_vkCreateCommandPool r_ccmdp;
static PFN_vkAllocateCommandBuffers r_acb;
static PFN_vkFreeCommandBuffers r_fcb;
static PFN_vkBeginCommandBuffer r_bcb;
static PFN_vkEndCommandBuffer r_ecb;
static PFN_vkResetCommandBuffer r_rcb;
static PFN_vkCreateBuffer r_cb;
static PFN_vkGetBufferMemoryRequirements r_gbmr;
static PFN_vkAllocateMemory r_am;
static PFN_vkBindBufferMemory r_bbm;
static PFN_vkCreateDescriptorPool r_cdp;
static PFN_vkAllocateDescriptorSets r_ads;
static PFN_vkFreeDescriptorSets r_fds;
static PFN_vkUpdateDescriptorSets r_uds;
static PFN_vkCmdBindPipeline r_dcbp;
static PFN_vkCmdBindDescriptorSets r_dcbds;
static PFN_vkCmdPushConstants r_dcpc;
static PFN_vkCmdDispatch r_dcd;
static PFN_vkCmdPipelineBarrier r_cpbar;
static PFN_vkQueueSubmit r_qs;
static PFN_vkQueueSubmit2 r_qs2;
static PFN_vkGetPhysicalDeviceMemoryProperties r_gmp;
static PFN_vkDestroyBuffer r_dbuf;
static PFN_vkFreeMemory r_fm;
static PFN_vkDestroyCommandPool r_dcmdp;
static PFN_vkDestroyDescriptorPool r_ddp;
static PFN_vkDestroyPipelineLayout r_dpl;
static PFN_vkDestroyDescriptorSetLayout r_ddsl;
static PFN_vkDestroyShaderModule r_dsm;
static PFN_vkDestroyPipeline r_dp2;

static void load_dev_procs(VkDevice dev) {
    if (!g_gdpa) return;
    #define L(field, name) if (!r_##name) r_##name = (t_##name)g_gdpa(dev, #name)
    // use direct assignments to avoid macro type issues
    r_cgp = (PFN_vkCreateGraphicsPipelines)g_gdpa(dev, "vkCreateGraphicsPipelines");
    r_dp = (PFN_vkDestroyPipeline)g_gdpa(dev, "vkDestroyPipeline");
    r_cbp = (PFN_vkCmdBindPipeline)g_gdpa(dev, "vkCmdBindPipeline");
    r_cbvb = (PFN_vkCmdBindVertexBuffers)g_gdpa(dev, "vkCmdBindVertexBuffers");
    r_cd = (PFN_vkCmdDraw)g_gdpa(dev, "vkCmdDraw");
    r_cd_ind = (PFN_vkCmdDrawIndirect)g_gdpa(dev, "vkCmdDrawIndirect");
    r_cdi_ind = (PFN_vkCmdDrawIndexedIndirect)g_gdpa(dev, "vkCmdDrawIndexedIndirect");
    r_cdi = (PFN_vkCmdDrawIndexed)g_gdpa(dev, "vkCmdDrawIndexed");
    r_csm = (PFN_vkCreateShaderModule)g_gdpa(dev, "vkCreateShaderModule");
    r_cdsl = (PFN_vkCreateDescriptorSetLayout)g_gdpa(dev, "vkCreateDescriptorSetLayout");
    r_cpl = (PFN_vkCreatePipelineLayout)g_gdpa(dev, "vkCreatePipelineLayout");
    r_ccp = (PFN_vkCreateComputePipelines)g_gdpa(dev, "vkCreateComputePipelines");
    r_ccmdp = (PFN_vkCreateCommandPool)g_gdpa(dev, "vkCreateCommandPool");
    r_acb = (PFN_vkAllocateCommandBuffers)g_gdpa(dev, "vkAllocateCommandBuffers");
    r_fcb = (PFN_vkFreeCommandBuffers)g_gdpa(dev, "vkFreeCommandBuffers");
    r_bcb = (PFN_vkBeginCommandBuffer)g_gdpa(dev, "vkBeginCommandBuffer");
    r_ecb = (PFN_vkEndCommandBuffer)g_gdpa(dev, "vkEndCommandBuffer");
    r_rcb = (PFN_vkResetCommandBuffer)g_gdpa(dev, "vkResetCommandBuffer");
    r_cb = (PFN_vkCreateBuffer)g_gdpa(dev, "vkCreateBuffer");
    r_gbmr = (PFN_vkGetBufferMemoryRequirements)g_gdpa(dev, "vkGetBufferMemoryRequirements");
    r_am = (PFN_vkAllocateMemory)g_gdpa(dev, "vkAllocateMemory");
    r_bbm = (PFN_vkBindBufferMemory)g_gdpa(dev, "vkBindBufferMemory");
    r_cdp = (PFN_vkCreateDescriptorPool)g_gdpa(dev, "vkCreateDescriptorPool");
    r_ads = (PFN_vkAllocateDescriptorSets)g_gdpa(dev, "vkAllocateDescriptorSets");
    r_fds = (PFN_vkFreeDescriptorSets)g_gdpa(dev, "vkFreeDescriptorSets");
    r_uds = (PFN_vkUpdateDescriptorSets)g_gdpa(dev, "vkUpdateDescriptorSets");
    r_dcbp = (PFN_vkCmdBindPipeline)g_gdpa(dev, "vkCmdBindPipeline");
    r_dcbds = (PFN_vkCmdBindDescriptorSets)g_gdpa(dev, "vkCmdBindDescriptorSets");
    r_dcpc = (PFN_vkCmdPushConstants)g_gdpa(dev, "vkCmdPushConstants");
    r_dcd = (PFN_vkCmdDispatch)g_gdpa(dev, "vkCmdDispatch");
    r_cpbar = (PFN_vkCmdPipelineBarrier)g_gdpa(dev, "vkCmdPipelineBarrier");
    r_qs = (PFN_vkQueueSubmit)g_gdpa(dev, "vkQueueSubmit");
    r_qs2 = (PFN_vkQueueSubmit2)g_gdpa(dev, "vkQueueSubmit2");
    r_gmp = (PFN_vkGetPhysicalDeviceMemoryProperties)g_gdpa(dev, "vkGetPhysicalDeviceMemoryProperties");
    r_dbuf = (PFN_vkDestroyBuffer)g_gdpa(dev, "vkDestroyBuffer");
    r_fm = (PFN_vkFreeMemory)g_gdpa(dev, "vkFreeMemory");
    r_dcmdp = (PFN_vkDestroyCommandPool)g_gdpa(dev, "vkDestroyCommandPool");
    r_ddp = (PFN_vkDestroyDescriptorPool)g_gdpa(dev, "vkDestroyDescriptorPool");
    r_dpl = (PFN_vkDestroyPipelineLayout)g_gdpa(dev, "vkDestroyPipelineLayout");
    r_ddsl = (PFN_vkDestroyDescriptorSetLayout)g_gdpa(dev, "vkDestroyDescriptorSetLayout");
    r_dsm = (PFN_vkDestroyShaderModule)g_gdpa(dev, "vkDestroyShaderModule");
    r_dp2 = r_dp;
}

void div_init(PFN_vkGetDeviceProcAddr realGdpa) { g_gdpa = realGdpa; }

static DevDiv *get_ddev(VkDevice dev, bool create) {
    pthread_mutex_lock(&g_dlock);
    for (DevDiv *d = g_ddevs; d; d = d->next) {
        if (d->dev == dev) { pthread_mutex_unlock(&g_dlock); return d; }
    }
    if (!create) { pthread_mutex_unlock(&g_dlock); return NULL; }
    DevDiv *d = (DevDiv*)calloc(1, sizeof(DevDiv));
    d->dev = dev;
    pthread_mutex_init(&d->poolLock, NULL);
    d->next = g_ddevs; g_ddevs = d;
    pthread_mutex_unlock(&g_dlock);
    return d;
}

static VkDevice get_any_ddev(void) {
    pthread_mutex_lock(&g_dlock);
    VkDevice dev = g_ddevs ? g_ddevs->dev : VK_NULL_HANDLE;
    pthread_mutex_unlock(&g_dlock);
    return dev;
}

static uint32_t lookup_pool_qf(VkDevice dev, VkCommandPool pool) {
    uint32_t qf = 0;
    pthread_mutex_lock(&g_dlock);
    for (DivPoolRec *p = g_dpools; p; p = p->next) {
        if (p->dev == dev && p->pool == pool) { qf = p->queueFamilyIndex; break; }
    }
    pthread_mutex_unlock(&g_dlock);
    return qf;
}

static bool ensure_div_pipeline(VkDevice dev, DevDiv *dd, uint32_t qf) {
    pthread_mutex_lock(&dd->poolLock);
    if (dd->initDone) {
        bool ok = (dd->pipe != NULL);
        pthread_mutex_unlock(&dd->poolLock);
        return ok;
    }
    load_dev_procs(dev);
    dd->initDone = true;
    dd->queueFamilyIndex = qf;

    VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smci.codeSize = K_DIVISOR_SPV_BYTES; smci.pCode = kDivisorExpandSpv;
    if (r_csm(dev, &smci, NULL, &dd->mod) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }

    VkDescriptorSetLayoutBinding lbs[4] = {
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayoutCreateInfo slci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    slci.bindingCount = 4; slci.pBindings = lbs;
    if (r_cdsl(dev, &slci, NULL, &dd->dsl) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }

    VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 48 };
    VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    plci.setLayoutCount = 1; plci.pSetLayouts = &dd->dsl;
    plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &pcr;
    if (r_cpl(dev, &plci, NULL, &dd->pl) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }

    VkPipelineShaderStageCreateInfo stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; stage.module = dd->mod; stage.pName = "main";
    VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage = stage; cpi.layout = dd->pl;
    if (r_ccp(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &dd->pipe) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }

    VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; cpci.queueFamilyIndex = qf;
    if (r_ccmdp(dev, &cpci, NULL, &dd->cmdPool) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }

    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 65536 };
    VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT; dpci.maxSets = 16384;
    dpci.poolSizeCount = 1; dpci.pPoolSizes = &ps;
    if (r_cdp(dev, &dpci, NULL, &dd->descPool) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }

    pthread_mutex_unlock(&dd->poolLock);
    write(2, "[div] expansion compute pipeline ready\n", 38);
    return true;
}

typedef struct SliceRes { VkBuffer buf; VkDeviceSize off; } SliceRes;

static void free_div_cb_blocks(VkDevice dev, DivCb *dc) {
    load_dev_procs(dev);
    CbBlock *cb = dc->blocks;
    dc->blocks = NULL;
    while (cb) {
        CbBlock *nx = cb->next;
        if (cb->b) {
            if (cb->b->buf && r_dbuf) r_dbuf(dev, cb->b->buf, NULL);
            if (cb->b->mem && r_fm) r_fm(dev, cb->b->mem, NULL);
            free(cb->b);
        }
        free(cb);
        cb = nx;
    }
}

static SliceRes slice_for_draw(VkDevice dev, DivCb *dc, DevDiv *dd, VkDeviceSize bytes) {
    SliceRes res = { VK_NULL_HANDLE, 0 };
    load_dev_procs(dev);
    VkDeviceSize need = (bytes + 255) & ~(VkDeviceSize)255;
    for (CbBlock *cb = dc->blocks; cb; cb = cb->next) {
        if (cb->b->size - cb->used >= need) {
            res.buf = cb->b->buf; res.off = cb->used; cb->used += need; return res;
        }
    }
    // allocate new block
    VkDeviceSize sz = 4 * 1024 * 1024; while (sz < need) sz *= 2;
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = sz; bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ScratchBlock *b = (ScratchBlock*)calloc(1, sizeof(ScratchBlock));
    if (r_cb(dev, &bi, NULL, &b->buf) != VK_SUCCESS) { free(b); return res; }
    VkMemoryRequirements mr; r_gbmr(dev, b->buf, &mr);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, 0 };
    bool ok = false;
    for (uint32_t i = 0; i < 32; i++) if (mr.memoryTypeBits & (1u << i)) {
        mai.memoryTypeIndex = i;
        if (r_am(dev, &mai, NULL, &b->mem) == VK_SUCCESS) { ok = true; break; }
    }
    if (!ok) { r_dbuf(dev, b->buf, NULL); free(b); return res; }
    r_bbm(dev, b->buf, b->mem, 0);
    b->size = sz;
    CbBlock *cb = (CbBlock*)calloc(1, sizeof(CbBlock));
    cb->b = b; cb->used = need;
    cb->next = dc->blocks; dc->blocks = cb;
    res.buf = b->buf; res.off = 0;
    return res;
}

static int copy_pipe_div_info(VkPipeline p, DivRule *outRules, VkPipeline *outFallback, bool *outHwDiv) {
    if (outFallback) *outFallback = VK_NULL_HANDLE;
    if (outHwDiv) *outHwDiv = false;
    if (__atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) == 0) return 0;
    uint32_t b = div_bucket((uint64_t)(uintptr_t)p);
    int cnt = 0;
    pthread_mutex_lock(&g_dlock);
    for (PipeDiv *pd = g_pipes[b]; pd; pd = pd->next) {
        if (pd->pipe == p) {
            cnt = pd->ruleCount;
            if (cnt > MAX_DIV_RULES) cnt = MAX_DIV_RULES;
            if (cnt > 0) memcpy(outRules, pd->rules, sizeof(DivRule) * (size_t)cnt);
            if (outFallback) *outFallback = pd->fallbackPipe;
            if (outHwDiv) *outHwDiv = pd->hwDivSupported;
            break;
        }
    }
    pthread_mutex_unlock(&g_dlock);
    return cnt;
}

static DivCb *find_dcb(VkCommandBuffer cb) {
    uint32_t b = div_bucket((uint64_t)(uintptr_t)cb);
    pthread_mutex_lock(&g_dlock);
    DivCb *found = NULL;
    for (DivCb *d = g_dcbs[b]; d; d = d->next) {
        if (d->cb == cb) { found = d; break; }
    }
    pthread_mutex_unlock(&g_dlock);
    return found;
}

static DivCb *ensure_dcb(VkCommandBuffer cb, VkDevice dev) {
    uint32_t b = div_bucket((uint64_t)(uintptr_t)cb);
    pthread_mutex_lock(&g_dlock);
    for (DivCb *d = g_dcbs[b]; d; d = d->next) {
        if (d->cb == cb) {
            if (!d->dev && dev) d->dev = dev;
            pthread_mutex_unlock(&g_dlock);
            return d;
        }
    }
    DivCb *d = (DivCb*)calloc(1, sizeof(DivCb));
    d->cb = cb; d->dev = dev;
    d->next = g_dcbs[b]; g_dcbs[b] = d;
    pthread_mutex_unlock(&g_dlock);
    return d;
}

static void reset_div_cb_expansion(DivCb *dc) {
    load_dev_procs(dc->dev);
    DevDiv *dd = get_ddev(dc->dev, false);
    AllocExpSet *s = dc->expSets; dc->expSets = NULL;
    if (dd) {
        pthread_mutex_lock(&dd->poolLock);
        while (s) {
            AllocExpSet *nx = s->next;
            if (dd->descPool && r_fds) r_fds(dc->dev, dd->descPool, 1, &s->set);
            free(s); s = nx;
        }
        if (dc->expCb && r_rcb) r_rcb(dc->expCb, 0);
        pthread_mutex_unlock(&dd->poolLock);
    } else {
        while (s) { AllocExpSet *nx = s->next; free(s); s = nx; }
    }
    if (dc->expBegun) {
        dc->expBegun = false;
        __atomic_sub_fetch(&g_divExpPending, 1, __ATOMIC_RELEASE);
    }
    dc->expEnded = false; dc->expTaskCount = 0;
    dc->execExpCount = 0;
    for (CbBlock *cb = dc->blocks; cb; cb = cb->next) cb->used = 0;
}

struct ChainSlotG {
    VkPipelineRenderingCreateInfo rc;
    VkFormat fmtArr[16];
    VkFormat *dynFmtArr;
};

static size_t known_gp_pnext_size(VkStructureType st) {
    switch (st) {
        case VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO: return sizeof(VkPipelineRenderingCreateInfo);
        case VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO: return sizeof(VkPipelineCreationFeedbackCreateInfo);
        default: return 0;
    }
}

struct HwDivSlot {
    VkPipelineVertexInputStateCreateInfo hwVis;
    VkPipelineVertexInputDivisorStateCreateInfoEXT hwDivCi;
    VkVertexInputBindingDivisorDescriptionEXT hwDivs[32];
    bool hwDivSupported;
};

VkResult div_CreateGraphicsPipelines(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo *cis, const VkAllocationCallbacks *a, VkPipeline *out) {
    load_dev_procs(dev);
    if (!cis || !r_cgp) return VK_ERROR_INITIALIZATION_FAILED;
    VkGraphicsPipelineCreateInfo *localCis = NULL;
    VkPipelineVertexInputStateCreateInfo *localVis = NULL;
    struct HwDivSlot *hwSlots = NULL;
    int *hasDiv = NULL;
    int *hasPipeFmt = NULL;
    VkPipelineVertexInputDivisorStateCreateInfoEXT *divInfos = NULL;
    struct ChainSlotG *rcCopies = NULL;
    void **extraAlloc = NULL;
    uint32_t extraAllocCount = 0;
    bool anyDiv = false, anyPipeFmt = false;

    for (uint32_t i = 0; i < n; i++) {
        const VkPipelineVertexInputStateCreateInfo *vis = cis[i].pVertexInputState;
        if (vis) {
            for (const VkBaseInStructure *b = (const VkBaseInStructure*)vis->pNext; b; b = (const VkBaseInStructure*)b->pNext) {
                if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT) { anyDiv = true; break; }
            }
        }
        for (const VkBaseInStructure *b = (const VkBaseInStructure*)cis[i].pNext; b; b = (const VkBaseInStructure*)b->pNext) {
            if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) {
                const VkPipelineRenderingCreateInfo *rc = (const VkPipelineRenderingCreateInfo*)b;
                for (uint32_t f = 0; f < rc->colorAttachmentCount; f++) {
                    if (rc->pColorAttachmentFormats && m13_subst_vk_format(rc->pColorAttachmentFormats[f]) != rc->pColorAttachmentFormats[f]) anyPipeFmt = true;
                }
                if (m13_subst_vk_format(rc->depthAttachmentFormat) != rc->depthAttachmentFormat ||
                    m13_subst_vk_format(rc->stencilAttachmentFormat) != rc->stencilAttachmentFormat) {
                    anyPipeFmt = true;
                }
            }
        }
    }

    if (anyDiv || anyPipeFmt) {
        localCis = (VkGraphicsPipelineCreateInfo*)malloc(sizeof(VkGraphicsPipelineCreateInfo) * n);
        localVis = (VkPipelineVertexInputStateCreateInfo*)calloc(n, sizeof(VkPipelineVertexInputStateCreateInfo));
        hwSlots = (struct HwDivSlot*)calloc(n, sizeof(struct HwDivSlot));
        hasDiv = (int*)calloc(n, sizeof(int));
        hasPipeFmt = (int*)calloc(n, sizeof(int));
        divInfos = (VkPipelineVertexInputDivisorStateCreateInfoEXT*)calloc(n, sizeof(VkPipelineVertexInputDivisorStateCreateInfoEXT));
        rcCopies = (struct ChainSlotG*)calloc(n, sizeof(struct ChainSlotG));
        extraAlloc = (void**)calloc((size_t)n * 8 + 1, sizeof(void*));
        memcpy(localCis, cis, sizeof(VkGraphicsPipelineCreateInfo) * n);

        for (uint32_t i = 0; i < n; i++) {
            // Only rewrite cis[i].pNext when it actually contains a VkPipelineRenderingCreateInfo needing format substitution
            const VkPipelineRenderingCreateInfo *targetRc = NULL;
            for (const VkBaseInStructure *b = (const VkBaseInStructure*)cis[i].pNext; b; b = (const VkBaseInStructure*)b->pNext) {
                if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) {
                    const VkPipelineRenderingCreateInfo *rc = (const VkPipelineRenderingCreateInfo*)b;
                    bool need = (m13_subst_vk_format(rc->depthAttachmentFormat) != rc->depthAttachmentFormat) ||
                                (m13_subst_vk_format(rc->stencilAttachmentFormat) != rc->stencilAttachmentFormat);
                    for (uint32_t f = 0; !need && f < rc->colorAttachmentCount; f++) {
                        if (rc->pColorAttachmentFormats && m13_subst_vk_format(rc->pColorAttachmentFormats[f]) != rc->pColorAttachmentFormats[f]) need = true;
                    }
                    if (need) { targetRc = rc; hasPipeFmt[i] = 1; break; }
                }
            }
            if (targetRc) {
                struct ChainSlotG *cs = &rcCopies[i];
                cs->rc = *targetRc;
                if (cs->rc.pColorAttachmentFormats && cs->rc.colorAttachmentCount > 0) {
                    VkFormat *dstFmts = cs->fmtArr;
                    if (cs->rc.colorAttachmentCount > 16) {
                        cs->dynFmtArr = (VkFormat*)malloc(sizeof(VkFormat) * cs->rc.colorAttachmentCount);
                        dstFmts = cs->dynFmtArr;
                    }
                    for (uint32_t f = 0; f < cs->rc.colorAttachmentCount; f++) {
                        dstFmts[f] = m13_subst_vk_format(targetRc->pColorAttachmentFormats[f]);
                    }
                    cs->rc.pColorAttachmentFormats = dstFmts;
                }
                cs->rc.depthAttachmentFormat = m13_subst_vk_format(cs->rc.depthAttachmentFormat);
                cs->rc.stencilAttachmentFormat = m13_subst_vk_format(cs->rc.stencilAttachmentFormat);

                // Fast path: VkPipelineRenderingCreateInfo is the head of pNext (preserve tail zero-copy)
                if (cis[i].pNext == (const void*)targetRc) {
                    cs->rc.pNext = targetRc->pNext;
                    localCis[i].pNext = &cs->rc;
                } else {
                    // Rebuild only prefix nodes up to targetRc if all prefix sizes are known; never truncate unknown structs
                    bool allPrefixKnown = true;
                    for (const VkBaseInStructure *b = (const VkBaseInStructure*)cis[i].pNext; b && b != (const VkBaseInStructure*)targetRc; b = (const VkBaseInStructure*)b->pNext) {
                        if (known_gp_pnext_size(b->sType) == 0) { allPrefixKnown = false; break; }
                    }
                    if (allPrefixKnown) {
                        VkBaseOutStructure *prev = NULL;
                        for (const VkBaseInStructure *b = (const VkBaseInStructure*)cis[i].pNext; b && b != (const VkBaseInStructure*)targetRc; b = (const VkBaseInStructure*)b->pNext) {
                            size_t sz = known_gp_pnext_size(b->sType);
                            VkBaseOutStructure *cp = (VkBaseOutStructure*)malloc(sz);
                            memcpy(cp, b, sz);
                            cp->pNext = NULL;
                            if (extraAllocCount < n * 8) extraAlloc[extraAllocCount++] = cp;
                            if (prev) prev->pNext = cp; else localCis[i].pNext = cp;
                            prev = cp;
                        }
                        cs->rc.pNext = targetRc->pNext;
                        if (prev) prev->pNext = (VkBaseOutStructure*)&cs->rc;
                        else localCis[i].pNext = &cs->rc;
                    } else {
                        // Fallback: prepend substituted rendering info without modifying caller memory
                        cs->rc.pNext = cis[i].pNext;
                        localCis[i].pNext = &cs->rc;
                    }
                }
            }

            const VkPipelineVertexInputStateCreateInfo *vis = cis[i].pVertexInputState;
            if (vis) {
                for (const VkBaseInStructure *b = (const VkBaseInStructure*)vis->pNext; b; b = (const VkBaseInStructure*)b->pNext) {
                    if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT) {
                        divInfos[i] = *(const VkPipelineVertexInputDivisorStateCreateInfoEXT*)b;
                        hasDiv[i] = 1;
                        /* Stripped state (divisor=1) for fallbackPipe or divisor==0 pipelines */
                        localVis[i] = *vis;
                        localVis[i].pNext = divInfos[i].pNext;

                        /* Check whether HW native divisor can be used:
                         * Vendor driver (0x136d60) uses GLES divisor semantics:
                         *   divisor == 0 -> VK_VERTEX_INPUT_RATE_VERTEX (per-vertex)
                         *   divisor >= 1 -> VK_VERTEX_INPUT_RATE_INSTANCE (per-instance)
                         * and mistakenly initializes ALL bindings (including VERTEX_RATE) to 1!
                         * Injecting {binding, 0} for every VERTEX_RATE binding makes HW divisor
                         * 100% exact for firstInstance==0 when all instance divisors >= 1.
                         * If any instance binding requests Vulkan divisor==0, fall back to compute. */
                        bool hasZeroInstDiv = false;
                        bool anyNonOne = false;
                        const VkVertexInputBindingDescription *bds = vis->pVertexBindingDescriptions;
                        uint32_t bdCount = vis->vertexBindingDescriptionCount;
                        const VkVertexInputBindingDivisorDescriptionEXT *dd = divInfos[i].pVertexBindingDivisors;
                        uint32_t divCount = divInfos[i].vertexBindingDivisorCount;
                        for (uint32_t k = 0; k < divCount; k++) {
                            if (dd[k].divisor == 0) hasZeroInstDiv = true;
                            if (dd[k].divisor != 1) anyNonOne = true;
                        }
                        if (anyNonOne && !hasZeroInstDiv && bdCount <= 32) {
                            struct HwDivSlot *hs = &hwSlots[i];
                            uint32_t hc = 0;
                            for (uint32_t j = 0; j < bdCount && hc < 32; j++) {
                                uint32_t dval = 0;
                                if (bds[j].inputRate == VK_VERTEX_INPUT_RATE_INSTANCE) {
                                    dval = 1;
                                    for (uint32_t k = 0; k < divCount; k++) {
                                        if (dd[k].binding == bds[j].binding) { dval = dd[k].divisor; break; }
                                    }
                                }
                                hs->hwDivs[hc].binding = bds[j].binding;
                                hs->hwDivs[hc].divisor = dval;
                                hc++;
                            }
                            hs->hwDivCi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT;
                            hs->hwDivCi.pNext = divInfos[i].pNext;
                            hs->hwDivCi.vertexBindingDivisorCount = hc;
                            hs->hwDivCi.pVertexBindingDivisors = hs->hwDivs;
                            hs->hwVis = *vis;
                            hs->hwVis.pNext = &hs->hwDivCi;
                            hs->hwDivSupported = true;
                            localCis[i].pVertexInputState = &hs->hwVis;
                        } else {
                            /* divisor==0 or >32 bindings or all divisor==1: strip divisor node */
                            localCis[i].pVertexInputState = &localVis[i];
                        }
                        break;
                    }
                }
            }
        }
    }

    /* Apply lazy pipeline-time BDA rewrite to graphics stages containing SSBO array OpAtomic* */
    const VkGraphicsPipelineCreateInfo *baseCis = (anyDiv || anyPipeFmt) ? localCis : cis;
    VkGraphicsPipelineCreateInfo *bdaCis = NULL;
    VkPipelineShaderStageCreateInfo **bdaStageArrs = NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (!baseCis[i].pStages || baseCis[i].stageCount == 0) continue;
        VkPipelineShaderStageCreateInfo *rwStages = NULL;
        for (uint32_t s = 0; s < baseCis[i].stageCount; s++) {
            VkPipelineShaderStageCreateInfo st = baseCis[i].pStages[s];
            if (smod_maybe_rewrite_stage_bda(dev, baseCis[i].layout, &st)) {
                if (!rwStages) {
                    rwStages = (VkPipelineShaderStageCreateInfo*)malloc(sizeof(*rwStages) * baseCis[i].stageCount);
                    if (!rwStages) break;
                    memcpy(rwStages, baseCis[i].pStages, sizeof(*rwStages) * baseCis[i].stageCount);
                }
                rwStages[s] = st;
            }
        }
        if (rwStages) {
            if (!bdaCis) {
                bdaCis = (VkGraphicsPipelineCreateInfo*)malloc(sizeof(*bdaCis) * n);
                bdaStageArrs = (VkPipelineShaderStageCreateInfo**)calloc(n, sizeof(*bdaStageArrs));
                if (!bdaCis || !bdaStageArrs) {
                    free(rwStages); free(bdaCis); free(bdaStageArrs);
                    bdaCis = NULL; bdaStageArrs = NULL;
                    break;
                }
                memcpy(bdaCis, baseCis, sizeof(*bdaCis) * n);
            }
            bdaStageArrs[i] = rwStages;
            bdaCis[i].pStages = rwStages;
        }
    }
    const VkGraphicsPipelineCreateInfo *useCis = bdaCis ? bdaCis : baseCis;

    VkResult r = r_cgp(dev, cache, n, useCis, a, out);
    if (r < 0) m13_inc_stat(M13_STAT_PIPE_ERR);
    if (r >= VK_SUCCESS && out) {
        wa_on_create_graphics_pipelines(dev, n, bdaCis ? bdaCis : cis, out);
    }
    if (bdaCis) {
        for (uint32_t i = 0; i < n; i++) free(bdaStageArrs[i]);
        free(bdaStageArrs);
        free(bdaCis);
    }
    if (anyDiv || anyPipeFmt) {
        if (r == VK_SUCCESS && out) {
            for (uint32_t i = 0; i < n; i++) {
                if (!hasDiv[i] || !out[i]) continue;
                PipeDiv *pd = (PipeDiv*)calloc(1, sizeof(PipeDiv));
                pd->dev = dev;
                pd->pipe = out[i];
                pd->hwDivSupported = hwSlots[i].hwDivSupported;
                const VkVertexInputBindingDescription *bds = cis[i].pVertexInputState ? cis[i].pVertexInputState->pVertexBindingDescriptions : NULL;
                uint32_t bdCount = cis[i].pVertexInputState ? cis[i].pVertexInputState->vertexBindingDescriptionCount : 0;
                uint32_t divCount = divInfos[i].vertexBindingDivisorCount;
                const VkVertexInputBindingDivisorDescriptionEXT *dd = divInfos[i].pVertexBindingDivisors;
                for (uint32_t k = 0; k < divCount && pd->ruleCount < MAX_DIV_RULES; k++) {
                    if (dd[k].divisor == 1 || dd[k].binding >= 32) continue;
                    uint32_t stride = 0;
                    for (uint32_t j = 0; j < bdCount; j++) if (bds[j].binding == dd[k].binding) { stride = bds[j].stride; break; }
                    if (stride == 0) continue;
                    if (!pd->hwDivSupported && (stride % 4) != 0) continue;
                    DivRule *rl = &pd->rules[pd->ruleCount++];
                    rl->binding = dd[k].binding; rl->divisor = dd[k].divisor; rl->stride = stride;
                }
                if (pd->ruleCount > 0) {
                    if (pd->hwDivSupported) {
                        /* Build fallback divisor=1 pipeline while caller's ShaderModule/RenderPass are alive.
                         * Strip any VkPipelineCreationFeedbackCreateInfo from fbCi.pNext so the internal
                         * fallback build never clobbers the caller's feedback for the primary pipeline. */
                        VkGraphicsPipelineCreateInfo fbCi = localCis[i];
                        fbCi.flags &= ~(VkPipelineCreateFlags)VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
                        fbCi.pVertexInputState = &localVis[i];
                        void *fbPrefixAllocs[8];
                        int fbPrefixCount = 0;
                        const VkBaseInStructure *fbNode = NULL;
                        for (const VkBaseInStructure *b = (const VkBaseInStructure*)fbCi.pNext; b; b = (const VkBaseInStructure*)b->pNext) {
                            if (b->sType == VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO) { fbNode = b; break; }
                        }
                        if (fbNode) {
                            if (fbCi.pNext == (const void*)fbNode) {
                                fbCi.pNext = fbNode->pNext;
                            } else {
                                bool allKnown = true;
                                for (const VkBaseInStructure *b = (const VkBaseInStructure*)fbCi.pNext; b && b != fbNode; b = (const VkBaseInStructure*)b->pNext) {
                                    if (known_gp_pnext_size(b->sType) == 0 || fbPrefixCount >= 8) { allKnown = false; break; }
                                }
                                if (allKnown) {
                                    VkBaseOutStructure *prev = NULL;
                                    fbCi.pNext = NULL;
                                    for (const VkBaseInStructure *b = (const VkBaseInStructure*)localCis[i].pNext; b && b != fbNode; b = (const VkBaseInStructure*)b->pNext) {
                                        size_t sz = known_gp_pnext_size(b->sType);
                                        VkBaseOutStructure *cp = (VkBaseOutStructure*)malloc(sz);
                                        memcpy(cp, b, sz);
                                        cp->pNext = NULL;
                                        fbPrefixAllocs[fbPrefixCount++] = cp;
                                        if (prev) prev->pNext = cp; else fbCi.pNext = cp;
                                        prev = cp;
                                    }
                                    if (prev) prev->pNext = (VkBaseOutStructure*)(uintptr_t)fbNode->pNext;
                                    else fbCi.pNext = fbNode->pNext;
                                }
                            }
                        }
                        VkPipeline fbPipe = VK_NULL_HANDLE;
                        if (r_cgp(dev, cache, 1, &fbCi, a, &fbPipe) == VK_SUCCESS) {
                            pd->fallbackPipe = fbPipe;
                        }
                        for (int k = 0; k < fbPrefixCount; k++) free(fbPrefixAllocs[k]);
                    }
                    uint32_t b = div_bucket((uint64_t)(uintptr_t)pd->pipe);
                    pthread_mutex_lock(&g_dlock);
                    pd->next = g_pipes[b]; g_pipes[b] = pd;
                    __atomic_add_fetch(&g_divPipeCount, 1, __ATOMIC_RELEASE);
                    pthread_mutex_unlock(&g_dlock);
                } else free(pd);
            }
        }
        for (uint32_t i = 0; i < n; i++) free(rcCopies[i].dynFmtArr);
        for (uint32_t i = 0; i < extraAllocCount; i++) free(extraAlloc[i]);
        free(localCis); free(localVis); free(hwSlots); free(hasDiv); free(hasPipeFmt); free(divInfos); free(rcCopies); free(extraAlloc);
    }
    return r;
}

void div_DestroyPipeline(VkDevice dev, VkPipeline p, const VkAllocationCallbacks *a) {
    wa_on_destroy_pipeline(p);
    VkPipeline fbPipe = VK_NULL_HANDLE;
    if (__atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) > 0) {
        uint32_t b = div_bucket((uint64_t)(uintptr_t)p);
        pthread_mutex_lock(&g_dlock);
        PipeDiv **pp = &g_pipes[b];
        while (*pp) {
            if ((*pp)->pipe == p) {
                PipeDiv *t = *pp; *pp = t->next;
                fbPipe = t->fallbackPipe;
                free(t);
                __atomic_sub_fetch(&g_divPipeCount, 1, __ATOMIC_RELEASE);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_dlock);
    }
    load_dev_procs(dev);
    if (fbPipe && r_dp) r_dp(dev, fbPipe, a);
    if (r_dp) r_dp(dev, p, a);
}

void div_CmdBindPipeline(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline p) {
    if (bp == VK_PIPELINE_BIND_POINT_GRAPHICS && __atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) > 0) {
        DivCb *dc = find_dcb(cb);
        if (dc) dc->curPipe = p;
        else { dc = ensure_dcb(cb, VK_NULL_HANDLE); dc->curPipe = p; }
    }
    if (!r_cbp) {
        VkDevice dev = get_any_ddev();
        if (dev) load_dev_procs(dev);
    }
    if (r_cbp) r_cbp(cb, bp, p);
    wa_on_bind_pipeline(cb, bp, p);
}

void div_on_bind_vertex_buffers(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkBuffer *bufs, const VkDeviceSize *offs) {
    if (__atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) > 0) {
        DivCb *dc = find_dcb(cb);
        if (dc) {
            for (uint32_t i = 0; i < count; i++) {
                if (first + i < 32) { dc->boundBufs[first+i] = bufs[i]; dc->boundOffs[first+i] = offs[i]; }
            }
        }
    }
}

void div_on_execute_commands(VkCommandBuffer primaryCb, uint32_t count, const VkCommandBuffer *pSecondary) {
    if (!primaryCb || count == 0 || !pSecondary) return;
    if (__atomic_load_n(&g_divExpPending, __ATOMIC_ACQUIRE) == 0) return;
    DivCb *pdc = NULL;
    for (uint32_t i = 0; i < count; i++) {
        DivCb *sdc = find_dcb(pSecondary[i]);
        if (!sdc || !sdc->expBegun || !sdc->expEnded || sdc->expTaskCount <= 0 || !sdc->expCb) continue;
        if (!pdc) {
            pdc = find_dcb(primaryCb);
            if (!pdc) pdc = ensure_dcb(primaryCb, sdc->dev);
            if (!pdc) return;
        }
        bool dup = false;
        for (uint32_t j = 0; j < pdc->execExpCount; j++) {
            if (pdc->execExpCbs[j] == sdc->expCb) { dup = true; break; }
        }
        if (dup) continue;
        if (pdc->execExpCount >= pdc->execExpCap) {
            uint32_t newCap = pdc->execExpCap ? pdc->execExpCap * 2u : 8u;
            VkCommandBuffer *arr = (VkCommandBuffer *)realloc(pdc->execExpCbs, sizeof(VkCommandBuffer) * newCap);
            if (!arr) return;
            pdc->execExpCbs = arr;
            pdc->execExpCap = newCap;
        }
        pdc->execExpCbs[pdc->execExpCount++] = sdc->expCb;
    }
}

void div_CmdBindVertexBuffers(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkBuffer *bufs, const VkDeviceSize *offs) {
    div_on_bind_vertex_buffers(cb, first, count, bufs, offs);
    wa_on_bind_vertex_buffers(cb, first, count, bufs, offs);
    if (!r_cbvb) {
        VkDevice dev = get_any_ddev();
        if (dev) load_dev_procs(dev);
    }
    if (r_cbvb) r_cbvb(cb, first, count, bufs, offs);
}

static VKAPI_ATTR VkResult VKAPI_CALL div_CreateBuffer(VkDevice dev, const VkBufferCreateInfo *ci, const VkAllocationCallbacks *a, VkBuffer *out) {
    load_dev_procs(dev);
    if (!r_cb) return VK_ERROR_INITIALIZATION_FAILED;
    if (ci) {
        VkBufferUsageFlags wantUsage = wa_bda_augment_buffer_usage(ci->usage);
        if (wantUsage & (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)) {
            wantUsage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        }
        if (wantUsage != ci->usage) {
            VkBufferCreateInfo local = *ci;
            local.usage = wantUsage;
            VkResult r = r_cb(dev, &local, a, out);
            if (r == VK_SUCCESS) {
                if (out && *out) wa_on_create_buffer(dev, ci->size, ci->usage, *out);
                return r;
            }
        }
    }
    VkResult r = r_cb(dev, ci, a, out);
    if (r == VK_SUCCESS && ci && out && *out) wa_on_create_buffer(dev, ci->size, ci->usage, *out);
    return r;
}

static VkDevice find_cb_device(VkCommandBuffer cb) {
    DivCb *dc = find_dcb(cb);
    return dc ? dc->dev : VK_NULL_HANDLE;
}

static bool do_expansion_for_binding(VkDevice dev, DivCb *dc, DevDiv *dd, DivRule *rl, uint32_t srcWord0, uint32_t srcOffBytes, uint32_t expMode, VkBuffer indBuf, uint32_t indOffBytes, uint32_t indStrideWords, uint32_t drawCount, VkBuffer cntBuf, uint32_t cntOffBytes, uint32_t firstInstance, uint32_t instanceCount, VkDeviceSize *outBindOff, VkBuffer *outBindBuf) {
    uint32_t strideWords = rl->stride / 4;
    bool isIndirect = (expMode != 0u);
    VkDeviceSize bytesNeeded;
    if (!isIndirect) {
        bytesNeeded = (VkDeviceSize)(firstInstance + instanceCount) * rl->stride;
        if (bytesNeeded < 4096) bytesNeeded = 4096;
    } else {
        bytesNeeded = 128 * 1024; // per-slice budget; shader bounds-guards via maxDstElem
    }
    SliceRes sr = slice_for_draw(dev, dc, dd, bytesNeeded);
    if (!sr.buf) return false;

    VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dsai.descriptorPool = dd->descPool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &dd->dsl;
    VkDescriptorSet eset = VK_NULL_HANDLE;
    pthread_mutex_lock(&dd->poolLock);
    VkResult ar = r_ads(dev, &dsai, &eset);
    pthread_mutex_unlock(&dd->poolLock);
    if (ar != VK_SUCCESS || !eset) return false;

    AllocExpSet *node = (AllocExpSet*)calloc(1, sizeof(AllocExpSet));
    node->set = eset;
    node->next = dc->expSets; dc->expSets = node;

    VkDescriptorBufferInfo sbi = { dc->boundBufs[rl->binding], 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo dbi = { sr.buf, 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo ibi = { isIndirect ? indBuf : dc->boundBufs[rl->binding], 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo cbi = { (expMode >= 3u && cntBuf) ? cntBuf : dc->boundBufs[rl->binding], 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet wr[4] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, eset, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &sbi, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, eset, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &dbi, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, eset, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &ibi, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, eset, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &cbi, NULL },
    };
    r_uds(dev, 4, wr, 0, NULL);

    uint32_t maxDstElem = (uint32_t)(bytesNeeded / rl->stride);
    uint32_t pc[12] = {
        srcOffBytes, (uint32_t)(sr.off & 0xffffffffu), strideWords, rl->divisor,
        firstInstance, instanceCount, indOffBytes, indStrideWords, drawCount, maxDstElem,
        expMode, cntOffBytes
    };
    r_dcbds(dc->expCb, VK_PIPELINE_BIND_POINT_COMPUTE, dd->pl, 0, 1, &eset, 0, NULL);
    r_dcpc(dc->expCb, dd->pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 48, pc);
    // Dynamic workgroup count for direct draws (avoid spawning idle workgroups for small instance counts)
    uint32_t groups = 16u;
    if (!isIndirect) {
        groups = (instanceCount + 63u) / 64u;
        if (groups == 0u) groups = 1u;
        if (groups > 16u) groups = 16u;
    }
    r_dcd(dc->expCb, groups, 1, 1);

    *outBindBuf = sr.buf;
    *outBindOff = sr.off;
    return true;
}

static bool begin_exp_cb(VkDevice dev, DivCb *dc, DevDiv *dd) {
    pthread_mutex_lock(&dd->poolLock);
    if (!dc->expCb) {
        VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        ai.commandPool = dd->cmdPool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        if (r_acb(dev, &ai, &dc->expCb) != VK_SUCCESS) { dc->expCb = NULL; pthread_mutex_unlock(&dd->poolLock); return false; }
    }
    if (!dc->expBegun) {
        VkCommandBufferBeginInfo ebi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        if (r_bcb(dc->expCb, &ebi) != VK_SUCCESS) { pthread_mutex_unlock(&dd->poolLock); return false; }
        // Bind expansion compute pipeline once per companion CB
        r_dcbp(dc->expCb, VK_PIPELINE_BIND_POINT_COMPUTE, dd->pipe);
        dc->expBegun = true; dc->expEnded = false;
        __atomic_add_fetch(&g_divExpPending, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&dd->poolLock);
    return true;
}

static void record_direct_draw(VkCommandBuffer cb, uint32_t instanceCount, uint32_t firstInstance, bool indexed, uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t vertexCount, uint32_t firstVertex) {
    wa_prepare_draw(cb);
    wa_on_draw(cb, (indexed ? indexCount : vertexCount) > 0 && instanceCount > 0);
    if (__atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) == 0 && r_cd && r_cdi) {
        m13_inc_stat(indexed ? M13_STAT_DRAW_IDX : M13_STAT_DRAW);
        if (indexed) r_cdi(cb, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
        else r_cd(cb, vertexCount, instanceCount, firstVertex, firstInstance);
        return;
    }
    DivCb *dc = find_dcb(cb);
    VkDevice dev = dc ? dc->dev : get_any_ddev();
    if (dev) load_dev_procs(dev);

    DivRule rules[MAX_DIV_RULES];
    VkPipeline fallbackPipe = VK_NULL_HANDLE;
    bool hwDiv = false;
    int ruleCount = (dc && dc->curPipe) ? copy_pipe_div_info(dc->curPipe, rules, &fallbackPipe, &hwDiv) : 0;
    if (dc) m13_inc_stat(indexed ? M13_STAT_DRAW_IDX : M13_STAT_DRAW);

    /* Fast path: no divisor rules, or HW-supported divisor with firstInstance == 0 (0 compute, 0 barrier!) */
    if (ruleCount == 0 || !dc || (hwDiv && firstInstance == 0)) {
        if (indexed) { if (r_cdi) r_cdi(cb, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance); }
        else { if (r_cd) r_cd(cb, vertexCount, instanceCount, firstVertex, firstInstance); }
        return;
    }

    DevDiv *dd = get_ddev(dev, true);
    uint32_t qf = lookup_pool_qf(dev, dc->pool);
    bool expandedAny = false;
    bool swappedPipe = false;
    uint32_t origBindCount = 0;
    uint32_t origBindings[MAX_DIV_RULES];
    VkBuffer origBufs[MAX_DIV_RULES];
    VkDeviceSize origOffs[MAX_DIV_RULES];

    if ((!hwDiv || fallbackPipe) && dd && ensure_div_pipeline(dev, dd, qf) && dd->pipe && instanceCount > 0 && begin_exp_cb(dev, dc, dd)) {
        for (int k = 0; k < ruleCount; k++) {
            DivRule *rl = &rules[k];
            uint32_t b = rl->binding;
            if (b >= 32 || !dc->boundBufs[b] || (rl->stride % 4) != 0) { m13_inc_stat(M13_STAT_DIV_MISS); continue; }
            VkBuffer bOut = VK_NULL_HANDLE; VkDeviceSize oOut = 0;
            if (do_expansion_for_binding(dev, dc, dd, rl, 0, (uint32_t)(dc->boundOffs[b] & 0xffffffffu), 0, VK_NULL_HANDLE, 0, 0, 1, VK_NULL_HANDLE, 0, firstInstance, instanceCount, &oOut, &bOut)) {
                r_cbvb(cb, b, 1, &bOut, &oOut);
                expandedAny = true;
                origBindings[origBindCount] = b;
                origBufs[origBindCount] = dc->boundBufs[b];
                origOffs[origBindCount] = dc->boundOffs[b];
                origBindCount++;
                dc->expTaskCount++;
            }
        }
        if (expandedAny) {
            if (hwDiv && fallbackPipe) {
                r_cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, fallbackPipe);
                swappedPipe = true;
            }
            m13_inc_stat(M13_STAT_DIV_EXP_D);
        }
    }

    if (indexed) { if (r_cdi) r_cdi(cb, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance); }
    else { if (r_cd) r_cd(cb, vertexCount, instanceCount, firstVertex, firstInstance); }

    // Restore original app vertex bindings & HW divisor pipeline so subsequent draws are not polluted
    for (uint32_t j = 0; j < origBindCount; j++) {
        r_cbvb(cb, origBindings[j], 1, &origBufs[j], &origOffs[j]);
    }
    if (swappedPipe) {
        r_cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dc->curPipe);
    }
}

static void record_indirect_draw_ex(VkCommandBuffer cb, VkBuffer indBuf, VkDeviceSize indOffset,
                                    VkBuffer cntBuf, VkDeviceSize cntOffset,
                                    uint32_t drawCount, uint32_t stride, bool indexed, bool hasCount) {
    wa_prepare_draw(cb);
    if (__atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) == 0) {
        m13_inc_stat(indexed ? M13_STAT_DRAW_IIND : M13_STAT_DRAW_IND);
        if (hasCount) wa_emit_draw_indirect_count(cb, indBuf, indOffset, cntBuf, cntOffset, drawCount, stride, indexed);
        else wa_emit_draw_indirect(cb, indBuf, indOffset, drawCount, stride, indexed);
        return;
    }
    DivCb *dc = find_dcb(cb);
    VkDevice dev = dc ? dc->dev : get_any_ddev();
    if (dev) load_dev_procs(dev);
    m13_inc_stat(indexed ? M13_STAT_DRAW_IIND : M13_STAT_DRAW_IND);
    if (!dc) {
        if (hasCount) wa_emit_draw_indirect_count(cb, indBuf, indOffset, cntBuf, cntOffset, drawCount, stride, indexed);
        else wa_emit_draw_indirect(cb, indBuf, indOffset, drawCount, stride, indexed);
        return;
    }
    DivRule rules[MAX_DIV_RULES];
    VkPipeline fallbackPipe = VK_NULL_HANDLE;
    bool hwDiv = false;
    int ruleCount = dc->curPipe ? copy_pipe_div_info(dc->curPipe, rules, &fallbackPipe, &hwDiv) : 0;
    if (ruleCount == 0 || (hwDiv && !fallbackPipe) || drawCount == 0 || (stride % 4 != 0)) {
        if (hasCount) wa_emit_draw_indirect_count(cb, indBuf, indOffset, cntBuf, cntOffset, drawCount, stride, indexed);
        else wa_emit_draw_indirect(cb, indBuf, indOffset, drawCount, stride, indexed);
        return;
    }
    DevDiv *dd = get_ddev(dev, true);
    uint32_t qf = lookup_pool_qf(dev, dc->pool);
    if (!dd || !ensure_div_pipeline(dev, dd, qf) || !dd->pipe || !begin_exp_cb(dev, dc, dd)) {
        if (hasCount) wa_emit_draw_indirect_count(cb, indBuf, indOffset, cntBuf, cntOffset, drawCount, stride, indexed);
        else wa_emit_draw_indirect(cb, indBuf, indOffset, drawCount, stride, indexed);
        return;
    }

    uint32_t expMode = hasCount ? (indexed ? 4u : 3u) : (indexed ? 2u : 1u);
    uint32_t origBindings[MAX_DIV_RULES], origCount = 0;
    VkBuffer origBufs[MAX_DIV_RULES]; VkDeviceSize origOffs[MAX_DIV_RULES];
    bool expandedAny = false;
    bool swappedPipe = false;
    for (int k = 0; k < ruleCount; k++) {
        DivRule *rl = &rules[k];
        uint32_t b = rl->binding;
        if (b >= 32 || !dc->boundBufs[b] || (rl->stride % 4) != 0) { m13_inc_stat(M13_STAT_DIV_MISS); continue; }
        VkBuffer bOut = VK_NULL_HANDLE; VkDeviceSize oOut = 0;
        if (do_expansion_for_binding(dev, dc, dd, rl, 0, (uint32_t)(dc->boundOffs[b] & 0xffffffffu),
                                     expMode, indBuf, (uint32_t)(indOffset & 0xffffffffu), stride / 4, drawCount,
                                     hasCount ? cntBuf : VK_NULL_HANDLE,
                                     hasCount ? (uint32_t)(cntOffset & 0xffffffffu) : 0u,
                                     0, 0, &oOut, &bOut)) {
            r_cbvb(cb, b, 1, &bOut, &oOut);
            expandedAny = true;
            origBindings[origCount] = b;
            origBufs[origCount] = dc->boundBufs[b];
            origOffs[origCount] = dc->boundOffs[b];
            origCount++;
            dc->expTaskCount++;
        }
    }
    if (expandedAny) {
        if (hwDiv && fallbackPipe) {
            r_cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, fallbackPipe);
            swappedPipe = true;
        }
        m13_inc_stat(M13_STAT_DIV_EXP_I);
    }

    if (hasCount) wa_emit_draw_indirect_count(cb, indBuf, indOffset, cntBuf, cntOffset, drawCount, stride, indexed);
    else wa_emit_draw_indirect(cb, indBuf, indOffset, drawCount, stride, indexed);

    for (uint32_t j = 0; j < origCount; j++) {
        r_cbvb(cb, origBindings[j], 1, &origBufs[j], &origOffs[j]);
    }
    if (swappedPipe) {
        r_cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, dc->curPipe);
    }
}

void div_CmdDraw(VkCommandBuffer cb, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) {
    record_direct_draw(cb, instanceCount, firstInstance, false, 0, 0, 0, vertexCount, firstVertex);
}
void div_CmdDrawIndexed(VkCommandBuffer cb, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) {
    record_direct_draw(cb, instanceCount, firstInstance, true, indexCount, firstIndex, vertexOffset, 0, vertexOffset);
}
void div_CmdDrawIndirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, uint32_t drawCount, uint32_t stride) {
    record_indirect_draw_ex(cb, buffer, offset, VK_NULL_HANDLE, 0, drawCount, stride, false, false);
}
void div_CmdDrawIndexedIndirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, uint32_t drawCount, uint32_t stride) {
    record_indirect_draw_ex(cb, buffer, offset, VK_NULL_HANDLE, 0, drawCount, stride, true, false);
}
void div_CmdDrawIndirectCount(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride) {
    record_indirect_draw_ex(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride, false, true);
}
void div_CmdDrawIndexedIndirectCount(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride) {
    record_indirect_draw_ex(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride, true, true);
}

void div_on_create_command_pool(VkDevice dev, VkCommandPool pool, uint32_t queueFamilyIndex) {
    DivPoolRec *rec = (DivPoolRec*)calloc(1, sizeof(DivPoolRec));
    rec->dev = dev; rec->pool = pool; rec->queueFamilyIndex = queueFamilyIndex;
    pthread_mutex_lock(&g_dlock);
    rec->next = g_dpools; g_dpools = rec;
    pthread_mutex_unlock(&g_dlock);
}

void div_on_allocate_cbs(VkDevice dev, VkCommandPool pool, const VkCommandBuffer *cbs, uint32_t count) {
    load_dev_procs(dev);
    for (uint32_t i = 0; i < count; i++) {
        DivCb *dc = ensure_dcb(cbs[i], dev);
        dc->dev = dev;
        dc->pool = pool;
    }
}

void div_on_begin_cb(VkCommandBuffer cb) {
    if (__atomic_load_n(&g_divExpPending, __ATOMIC_ACQUIRE) == 0 && __atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) == 0) return;
    DivCb *dc = find_dcb(cb);
    if (dc && (dc->expCb || dc->expSets || dc->blocks || dc->execExpCount > 0)) reset_div_cb_expansion(dc);
}
void div_on_end_cb(VkCommandBuffer cb) {
    if (__atomic_load_n(&g_divExpPending, __ATOMIC_ACQUIRE) == 0) return;
    DivCb *dc = find_dcb(cb);
    if (dc && dc->expBegun && !dc->expEnded) {
        load_dev_procs(dc->dev);
        DevDiv *dd = get_ddev(dc->dev, false);
        if (dd) pthread_mutex_lock(&dd->poolLock);
        // Single batched COMPUTE -> VERTEX_INPUT barrier covering all disjoint scratch slices
        if (dc->expTaskCount > 0 && r_cpbar) {
            VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
            mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
            r_cpbar(dc->expCb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        }
        r_ecb(dc->expCb);
        dc->expEnded = true;
        if (dd) pthread_mutex_unlock(&dd->poolLock);
    }
}

static void destroy_div_cb_node(DivCb *t) {
    if (!t) return;
    reset_div_cb_expansion(t);
    free_div_cb_blocks(t->dev, t);
    DevDiv *dd = get_ddev(t->dev, false);
    if (dd && t->expCb && dd->cmdPool && r_fcb) {
        pthread_mutex_lock(&dd->poolLock);
        r_fcb(t->dev, dd->cmdPool, 1, &t->expCb);
        pthread_mutex_unlock(&dd->poolLock);
    }
    free(t->execExpCbs);
    free(t);
}

void div_on_free_cbs(VkDevice dev, const VkCommandBuffer *cbs, uint32_t count) {
    load_dev_procs(dev);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = div_bucket((uint64_t)(uintptr_t)cbs[i]);
        DivCb *removed = NULL;
        pthread_mutex_lock(&g_dlock);
        DivCb **pp = &g_dcbs[b];
        while (*pp) {
            if ((*pp)->cb == cbs[i]) {
                removed = *pp; *pp = removed->next;
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_dlock);
        destroy_div_cb_node(removed);
    }
}

void div_on_reset_command_pool(VkDevice dev, VkCommandPool pool) {
    if (__atomic_load_n(&g_divExpPending, __ATOMIC_ACQUIRE) == 0 && __atomic_load_n(&g_divPipeCount, __ATOMIC_ACQUIRE) == 0) return;
    load_dev_procs(dev);
    DivCb *matches[256];
    int nm = 0;
    pthread_mutex_lock(&g_dlock);
    for (uint32_t b = 0; b < DIV_BUCKETS; b++) {
        for (DivCb *d = g_dcbs[b]; d; d = d->next) {
            if (d->dev == dev && d->pool == pool && nm < 256) matches[nm++] = d;
        }
    }
    pthread_mutex_unlock(&g_dlock);
    for (int i = 0; i < nm; i++) {
        if (matches[i]->expCb || matches[i]->expSets || matches[i]->blocks || matches[i]->execExpCount > 0) {
            reset_div_cb_expansion(matches[i]);
        }
    }
}

void div_on_destroy_command_pool(VkDevice dev, VkCommandPool pool) {
    load_dev_procs(dev);
    DivCb *deadList = NULL;
    pthread_mutex_lock(&g_dlock);
    DivPoolRec **prp = &g_dpools;
    while (*prp) {
        if ((*prp)->dev == dev && (*prp)->pool == pool) {
            DivPoolRec *t = *prp; *prp = t->next; free(t); break;
        } else prp = &(*prp)->next;
    }
    for (uint32_t b = 0; b < DIV_BUCKETS; b++) {
        DivCb **pp = &g_dcbs[b];
        while (*pp) {
            if ((*pp)->dev == dev && (*pp)->pool == pool) {
                DivCb *t = *pp; *pp = t->next;
                t->next = deadList; deadList = t;
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    pthread_mutex_unlock(&g_dlock);
    while (deadList) {
        DivCb *nx = deadList->next;
        destroy_div_cb_node(deadList);
        deadList = nx;
    }
}

void div_on_destroy_device(VkDevice dev) {
    load_dev_procs(dev);
    DivCb *deadCbs = NULL;
    PipeDiv *deadPipes = NULL;
    DevDiv *deadDev = NULL;

    pthread_mutex_lock(&g_dlock);
    DivPoolRec **prp = &g_dpools;
    while (*prp) {
        if ((*prp)->dev == dev) {
            DivPoolRec *t = *prp; *prp = t->next; free(t);
        } else prp = &(*prp)->next;
    }
    for (uint32_t b = 0; b < DIV_BUCKETS; b++) {
        DivCb **cp = &g_dcbs[b];
        while (*cp) {
            if ((*cp)->dev == dev) {
                DivCb *t = *cp; *cp = t->next;
                t->next = deadCbs; deadCbs = t;
            } else {
                cp = &(*cp)->next;
            }
        }
        PipeDiv **pp = &g_pipes[b];
        while (*pp) {
            if ((*pp)->dev == dev) {
                PipeDiv *t = *pp; *pp = t->next;
                t->next = deadPipes; deadPipes = t;
                __atomic_sub_fetch(&g_divPipeCount, 1, __ATOMIC_RELEASE);
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    DevDiv **dp = &g_ddevs;
    while (*dp) {
        if ((*dp)->dev == dev) {
            deadDev = *dp; *dp = deadDev->next;
            break;
        } else {
            dp = &(*dp)->next;
        }
    }
    pthread_mutex_unlock(&g_dlock);

    while (deadCbs) {
        DivCb *nx = deadCbs->next;
        if (deadCbs->expBegun) __atomic_sub_fetch(&g_divExpPending, 1, __ATOMIC_RELEASE);
        AllocExpSet *s = deadCbs->expSets;
        while (s) { AllocExpSet *snx = s->next; free(s); s = snx; }
        free_div_cb_blocks(dev, deadCbs);
        free(deadCbs->execExpCbs);
        free(deadCbs);
        deadCbs = nx;
    }
    while (deadPipes) {
        PipeDiv *nx = deadPipes->next;
        if (deadPipes->fallbackPipe && r_dp) r_dp(dev, deadPipes->fallbackPipe, NULL);
        free(deadPipes);
        deadPipes = nx;
    }
    if (deadDev) {
        if (deadDev->pipe && r_dp2) r_dp2(dev, deadDev->pipe, NULL);
        if (deadDev->pl && r_dpl) r_dpl(dev, deadDev->pl, NULL);
        if (deadDev->dsl && r_ddsl) r_ddsl(dev, deadDev->dsl, NULL);
        if (deadDev->mod && r_dsm) r_dsm(dev, deadDev->mod, NULL);
        if (deadDev->cmdPool && r_dcmdp) r_dcmdp(dev, deadDev->cmdPool, NULL);
        if (deadDev->descPool && r_ddp) r_ddp(dev, deadDev->descPool, NULL);
        pthread_mutex_destroy(&deadDev->poolLock);
        free(deadDev);
    }
}

VkResult div_QueueSubmit(VkQueue q, uint32_t count, const VkSubmitInfo *sis, VkFence f) {
    m13_inc_stat(M13_STAT_SUBMIT); m13_stat_tick();
    if (!r_qs) {
        VkDevice dev = get_any_ddev();
        if (dev) load_dev_procs(dev);
    }
    if (!r_qs) return VK_ERROR_INITIALIZATION_FAILED;
    if (!sis || count == 0 || __atomic_load_n(&g_divExpPending, __ATOMIC_ACQUIRE) == 0) return r_qs(q, count, sis, f);
    // check if any cb has recorded expCb or executed secondary CBs with expCb
    bool any = false;
    uint32_t extraTotal = 0;
    for (uint32_t s = 0; s < count; s++) {
        for (uint32_t j = 0; j < sis[s].commandBufferCount; j++) {
            DivCb *dc = find_dcb(sis[s].pCommandBuffers[j]);
            if (!dc) continue;
            if (dc->expBegun && dc->expEnded && dc->expTaskCount > 0) { any = true; extraTotal++; }
            if (dc->execExpCount > 0) { any = true; extraTotal += dc->execExpCount; }
        }
    }
    if (!any) return r_qs(q, count, sis, f);

    VkSubmitInfo *localSis = (VkSubmitInfo*)calloc(count, sizeof(VkSubmitInfo));
    VkCommandBuffer **localCbs = (VkCommandBuffer**)calloc(count, sizeof(VkCommandBuffer*));
    for (uint32_t s = 0; s < count; s++) {
        localSis[s] = sis[s];
        uint32_t nc = 0;
        uint32_t maxC = sis[s].commandBufferCount + extraTotal + 4;
        localCbs[s] = (VkCommandBuffer*)calloc(maxC, sizeof(VkCommandBuffer));
        for (uint32_t j = 0; j < sis[s].commandBufferCount; j++) {
            VkCommandBuffer appCb = sis[s].pCommandBuffers[j];
            DivCb *dc = find_dcb(appCb);
            if (dc) {
                for (uint32_t k = 0; k < dc->execExpCount; k++) localCbs[s][nc++] = dc->execExpCbs[k];
                if (dc->expBegun && dc->expEnded && dc->expTaskCount > 0) localCbs[s][nc++] = dc->expCb;
            }
            localCbs[s][nc++] = appCb;
        }
        localSis[s].commandBufferCount = nc;
        localSis[s].pCommandBuffers = localCbs[s];
    }
    VkResult r = r_qs(q, count, localSis, f);
    for (uint32_t s = 0; s < count; s++) free(localCbs[s]);
    free(localCbs); free(localSis);
    return r;
}

VkResult div_QueueSubmit2(VkQueue q, uint32_t count, const VkSubmitInfo2 *sis, VkFence f) {
    m13_inc_stat(M13_STAT_SUBMIT); m13_stat_tick();
    if (!r_qs2) {
        VkDevice dev = get_any_ddev();
        if (dev) load_dev_procs(dev);
    }
    if (!r_qs2) return VK_ERROR_INITIALIZATION_FAILED;
    if (!sis || count == 0 || __atomic_load_n(&g_divExpPending, __ATOMIC_ACQUIRE) == 0) return r_qs2(q, count, sis, f);
    bool any = false;
    uint32_t extraTotal = 0;
    for (uint32_t s = 0; s < count; s++) {
        for (uint32_t j = 0; j < sis[s].commandBufferInfoCount; j++) {
            DivCb *dc = find_dcb(sis[s].pCommandBufferInfos[j].commandBuffer);
            if (!dc) continue;
            if (dc->expBegun && dc->expEnded && dc->expTaskCount > 0) { any = true; extraTotal++; }
            if (dc->execExpCount > 0) { any = true; extraTotal += dc->execExpCount; }
        }
    }
    if (!any) return r_qs2(q, count, sis, f);

    VkSubmitInfo2 *localSis = (VkSubmitInfo2*)calloc(count, sizeof(VkSubmitInfo2));
    VkCommandBufferSubmitInfo **localCbi = (VkCommandBufferSubmitInfo**)calloc(count, sizeof(VkCommandBufferSubmitInfo*));
    for (uint32_t s = 0; s < count; s++) {
        localSis[s] = sis[s];
        uint32_t nc = 0;
        uint32_t maxC = sis[s].commandBufferInfoCount + extraTotal + 4;
        localCbi[s] = (VkCommandBufferSubmitInfo*)calloc(maxC, sizeof(VkCommandBufferSubmitInfo));
        for (uint32_t j = 0; j < sis[s].commandBufferInfoCount; j++) {
            VkCommandBufferSubmitInfo cbi = sis[s].pCommandBufferInfos[j];
            DivCb *dc = find_dcb(cbi.commandBuffer);
            if (dc) {
                for (uint32_t k = 0; k < dc->execExpCount; k++) {
                    VkCommandBufferSubmitInfo eci = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, NULL, dc->execExpCbs[k], 0 };
                    localCbi[s][nc++] = eci;
                }
                if (dc->expBegun && dc->expEnded && dc->expTaskCount > 0) {
                    VkCommandBufferSubmitInfo eci = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, NULL, dc->expCb, 0 };
                    localCbi[s][nc++] = eci;
                }
            }
            localCbi[s][nc++] = cbi;
        }
        localSis[s].commandBufferInfoCount = nc;
        localSis[s].pCommandBufferInfos = localCbi[s];
    }
    VkResult r = r_qs2(q, count, localSis, f);
    for (uint32_t s = 0; s < count; s++) free(localCbi[s]);
    free(localCbi); free(localSis);
    return r;
}

PFN_vkVoidFunction div_GetDeviceProcAddr(VkDevice dev, const char *name) {
    if (!name) return NULL;
    if (!strcmp(name, "vkCreateBuffer")) return (PFN_vkVoidFunction)div_CreateBuffer;
    if (!strcmp(name, "vkCreateGraphicsPipelines")) return (PFN_vkVoidFunction)div_CreateGraphicsPipelines;
    if (!strcmp(name, "vkDestroyPipeline")) return (PFN_vkVoidFunction)div_DestroyPipeline;
    if (!strcmp(name, "vkCmdBindPipeline")) return (PFN_vkVoidFunction)div_CmdBindPipeline;
    if (!strcmp(name, "vkCmdBindVertexBuffers")) return (PFN_vkVoidFunction)div_CmdBindVertexBuffers;
    if (!strcmp(name, "vkCmdDraw")) return (PFN_vkVoidFunction)div_CmdDraw;
    if (!strcmp(name, "vkCmdDrawIndexed")) return (PFN_vkVoidFunction)div_CmdDrawIndexed;
    if (!strcmp(name, "vkCmdDrawIndirect")) return (PFN_vkVoidFunction)div_CmdDrawIndirect;
    if (!strcmp(name, "vkCmdDrawIndexedIndirect")) return (PFN_vkVoidFunction)div_CmdDrawIndexedIndirect;
    if (!strcmp(name, "vkCmdDrawIndirectCount") || !strcmp(name, "vkCmdDrawIndirectCountKHR")) {
        if (g_gdpa && dev && (g_gdpa(dev, "vkCmdDrawIndirectCount") || g_gdpa(dev, "vkCmdDrawIndirectCountKHR")))
            return (PFN_vkVoidFunction)div_CmdDrawIndirectCount;
        return NULL;
    }
    if (!strcmp(name, "vkCmdDrawIndexedIndirectCount") || !strcmp(name, "vkCmdDrawIndexedIndirectCountKHR")) {
        if (g_gdpa && dev && (g_gdpa(dev, "vkCmdDrawIndexedIndirectCount") || g_gdpa(dev, "vkCmdDrawIndexedIndirectCountKHR")))
            return (PFN_vkVoidFunction)div_CmdDrawIndexedIndirectCount;
        return NULL;
    }
    if (!strcmp(name, "vkQueueSubmit")) return (PFN_vkVoidFunction)div_QueueSubmit;
    if (!strcmp(name, "vkQueueSubmit2") || !strcmp(name, "vkQueueSubmit2KHR")) return (PFN_vkVoidFunction)div_QueueSubmit2;
    return NULL;
}
