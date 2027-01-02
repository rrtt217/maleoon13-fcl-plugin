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
#include "push_desc_emul.h"
#include "hvgr_workarounds.h"
#include "wa/wa_bda_table.h"

/* =========================================================================
 * VK_KHR_push_descriptor + DescriptorUpdateTemplate incremental emulation
 * ========================================================================= */

#define MAX_PUSH_SLOTS 16

static PFN_vkCreateDescriptorSetLayout real_CreateDescriptorSetLayout;
static PFN_vkDestroyDescriptorSetLayout real_DestroyDescriptorSetLayout;
static PFN_vkGetDescriptorSetLayoutSupport real_GetDescriptorSetLayoutSupport;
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

void push_init_dev_funcs(VkDevice dev) {
    if (!dev || real_CreateDescriptorSetLayout) return;
    real_CreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)m13_real_dev_proc(dev, "vkCreateDescriptorSetLayout");
    real_DestroyDescriptorSetLayout = (PFN_vkDestroyDescriptorSetLayout)m13_real_dev_proc(dev, "vkDestroyDescriptorSetLayout");
    real_GetDescriptorSetLayoutSupport = (PFN_vkGetDescriptorSetLayoutSupport)m13_real_dev_proc(dev, "vkGetDescriptorSetLayoutSupport");
    real_CreateDescriptorUpdateTemplate = (PFN_vkCreateDescriptorUpdateTemplate)m13_real_dev_proc(dev, "vkCreateDescriptorUpdateTemplate");
    if (!real_CreateDescriptorUpdateTemplate)
        real_CreateDescriptorUpdateTemplate = (PFN_vkCreateDescriptorUpdateTemplate)m13_real_dev_proc(dev, "vkCreateDescriptorUpdateTemplateKHR");
    real_DestroyDescriptorUpdateTemplate = (PFN_vkDestroyDescriptorUpdateTemplate)m13_real_dev_proc(dev, "vkDestroyDescriptorUpdateTemplate");
    if (!real_DestroyDescriptorUpdateTemplate)
        real_DestroyDescriptorUpdateTemplate = (PFN_vkDestroyDescriptorUpdateTemplate)m13_real_dev_proc(dev, "vkDestroyDescriptorUpdateTemplateKHR");
    real_CreatePipelineLayout = (PFN_vkCreatePipelineLayout)m13_real_dev_proc(dev, "vkCreatePipelineLayout");
    real_DestroyPipelineLayout = (PFN_vkDestroyPipelineLayout)m13_real_dev_proc(dev, "vkDestroyPipelineLayout");
    real_CreateDescriptorPool = (PFN_vkCreateDescriptorPool)m13_real_dev_proc(dev, "vkCreateDescriptorPool");
    real_DestroyDescriptorPool = (PFN_vkDestroyDescriptorPool)m13_real_dev_proc(dev, "vkDestroyDescriptorPool");
    real_AllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)m13_real_dev_proc(dev, "vkAllocateDescriptorSets");
    real_FreeDescriptorSets = (PFN_vkFreeDescriptorSets)m13_real_dev_proc(dev, "vkFreeDescriptorSets");
    real_UpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)m13_real_dev_proc(dev, "vkUpdateDescriptorSets");
    real_CmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)m13_real_dev_proc(dev, "vkCmdBindDescriptorSets");
}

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

typedef struct PushCbState {
    VkCommandBuffer cb;
    VkDevice dev;
    VkCommandPool pool;
    AllocSetNode *sets;
    PushSlotCache pc[2][MAX_PUSH_SLOTS]; /* [bindPointIdx: 0 graphics, 1 compute][set] */
    VkPipelineLayout slotPl[2][MAX_PUSH_SLOTS];
    struct PushCbState *next;
} PushCbState;

typedef struct PushPoolNode {
    VkDescriptorPool pool;
    struct PushPoolNode *next;
} PushPoolNode;

typedef struct PushDevState {
    VkDevice dev;
    PushPoolNode *pools;
    struct PushDevState *next;
} PushDevState;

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

static pthread_mutex_t g_pushLock = PTHREAD_MUTEX_INITIALIZER;
static PushCbState *g_cbs[M13_BUCKETS] = {0};
static LayoutRec *g_layouts = NULL;
static PipeLayoutRec *g_pls[M13_BUCKETS] = {0};
static PushTemplateRec *g_pushTemplates = NULL;
static PushDevState *g_pushDevs = NULL;
static volatile uint32_t g_pushLayoutCount = 0;
static volatile uint32_t g_pushTemplateCount = 0;

static int bp_index(VkPipelineBindPoint bp) {
    return (bp == VK_PIPELINE_BIND_POINT_COMPUTE) ? 1 : 0;
}

static void cw_free_list(CachedWrite *w) {
    while (w) {
        CachedWrite *nx = w->next;
        free(w->bi); free(w->ii); free(w->bv); free(w);
        w = nx;
    }
}

static void clear_push_cache_slot(PushCbState *cs, int bpi, int slot, bool countStat) {
    PushSlotCache *pc = &cs->pc[bpi][slot];
    if (pc->valid || pc->writes) {
        cw_free_list(pc->writes);
        pc->writes = NULL;
        pc->valid = false;
        pc->layout = VK_NULL_HANDLE;
        if (countStat) m13_inc_stat(M13_STAT_PUSH_RESET);
    }
}

static void reset_cb_push_all(PushCbState *cs) {
    AllocSetNode *s = cs->sets;
    while (s) {
        AllocSetNode *nx = s->next;
        if (real_FreeDescriptorSets && cs->dev && s->pool) {
            real_FreeDescriptorSets(cs->dev, s->pool, 1, &s->set);
        }
        free(s);
        s = nx;
    }
    cs->sets = NULL;
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < MAX_PUSH_SLOTS; i++) {
            clear_push_cache_slot(cs, b, i, false);
            cs->slotPl[b][i] = VK_NULL_HANDLE;
        }
    }
}

static PushCbState *find_cb(VkCommandBuffer cb) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)cb);
    for (PushCbState *p = g_cbs[b]; p; p = p->next) if (p->cb == cb) return p;
    return NULL;
}

static PushCbState *ensure_cb(VkCommandBuffer cb, VkDevice dev) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)cb);
    for (PushCbState *p = g_cbs[b]; p; p = p->next) if (p->cb == cb) return p;
    PushCbState *p = (PushCbState *)calloc(1, sizeof(PushCbState));
    p->cb = cb;
    p->dev = dev;
    p->next = g_cbs[b];
    g_cbs[b] = p;
    return p;
}

static PipeLayoutRec *find_pl(VkPipelineLayout pl) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)pl);
    for (PipeLayoutRec *p = g_pls[b]; p; p = p->next) if (p->pl == pl) return p;
    return NULL;
}

static PushDevState *get_push_dev(VkDevice dev, bool create) {
    for (PushDevState *d = g_pushDevs; d; d = d->next) if (d->dev == dev) return d;
    if (!create) return NULL;
    PushDevState *d = (PushDevState *)calloc(1, sizeof(PushDevState));
    d->dev = dev;
    d->next = g_pushDevs;
    g_pushDevs = d;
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
    pci.poolSizeCount = sizeof(sizes) / sizeof(sizes[0]);
    pci.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    if (real_CreateDescriptorPool(dev, &pci, NULL, &pool) != VK_SUCCESS) return VK_NULL_HANDLE;
    PushDevState *ds = get_push_dev(dev, true);
    PushPoolNode *pn = (PushPoolNode *)calloc(1, sizeof(PushPoolNode));
    pn->pool = pool;
    pn->next = ds->pools;
    ds->pools = pn;
    return pool;
}

static VkDescriptorPool alloc_push_set(VkDevice dev, VkDescriptorSetLayout dsl, VkDescriptorSet *outSet) {
    PushDevState *ds = get_push_dev(dev, true);
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &dsl;
    for (PushPoolNode *pn = ds->pools; pn; pn = pn->next) {
        ai.descriptorPool = pn->pool;
        if (real_AllocateDescriptorSets(dev, &ai, outSet) == VK_SUCCESS) return pn->pool;
    }
    VkDescriptorPool pool = create_push_pool(dev);
    if (!pool) return VK_NULL_HANDLE;
    ai.descriptorPool = pool;
    if (real_AllocateDescriptorSets(dev, &ai, outSet) != VK_SUCCESS) return VK_NULL_HANDLE;
    return pool;
}

static CachedWrite *cw_make_copy(const VkWriteDescriptorSet *src) {
    CachedWrite *c = (CachedWrite *)calloc(1, sizeof(CachedWrite));
    c->w = *src;
    c->w.dstSet = VK_NULL_HANDLE;
    c->w.pNext = NULL;
    c->w.pBufferInfo = NULL;
    c->w.pImageInfo = NULL;
    c->w.pTexelBufferView = NULL;
    uint32_t n = src->descriptorCount ? src->descriptorCount : 1;
    if (src->pBufferInfo) {
        c->bi = (VkDescriptorBufferInfo *)malloc(sizeof(VkDescriptorBufferInfo) * n);
        memcpy(c->bi, src->pBufferInfo, sizeof(VkDescriptorBufferInfo) * n);
        c->w.pBufferInfo = c->bi;
    }
    if (src->pImageInfo) {
        c->ii = (VkDescriptorImageInfo *)malloc(sizeof(VkDescriptorImageInfo) * n);
        memcpy(c->ii, src->pImageInfo, sizeof(VkDescriptorImageInfo) * n);
        c->w.pImageInfo = c->ii;
    }
    if (src->pTexelBufferView) {
        c->bv = (VkBufferView *)malloc(sizeof(VkBufferView) * n);
        memcpy(c->bv, src->pTexelBufferView, sizeof(VkBufferView) * n);
        c->w.pTexelBufferView = c->bv;
    }
    return c;
}

/* =========================================================================
 * Lifecycle hooks called from maleoon_fcl.c
 * ========================================================================= */

void push_on_allocate_cbs(VkDevice dev, VkCommandPool pool, const VkCommandBuffer *cbs, uint32_t count) {
    pthread_mutex_lock(&g_pushLock);
    for (uint32_t i = 0; i < count; i++) {
        PushCbState *cs = ensure_cb(cbs[i], dev);
        cs->pool = pool;
    }
    pthread_mutex_unlock(&g_pushLock);
}

void push_on_free_cbs(VkDevice dev, const VkCommandBuffer *cbs, uint32_t count) {
    (void)dev;
    pthread_mutex_lock(&g_pushLock);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t b = m13_bucket((uint64_t)(uintptr_t)cbs[i]);
        PushCbState **pp = &g_cbs[b];
        while (*pp) {
            if ((*pp)->cb == cbs[i]) {
                PushCbState *tmp = *pp;
                *pp = tmp->next;
                reset_cb_push_all(tmp);
                free(tmp);
                break;
            }
            pp = &(*pp)->next;
        }
    }
    pthread_mutex_unlock(&g_pushLock);
}

void push_on_reset_cb(VkCommandBuffer cb) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) == 0) return;
    pthread_mutex_lock(&g_pushLock);
    PushCbState *cs = find_cb(cb);
    if (cs) reset_cb_push_all(cs);
    pthread_mutex_unlock(&g_pushLock);
}

void push_on_reset_command_pool(VkDevice dev, VkCommandPool pool) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) == 0) return;
    pthread_mutex_lock(&g_pushLock);
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        for (PushCbState *p = g_cbs[b]; p; p = p->next) {
            if (p->dev == dev && p->pool == pool) reset_cb_push_all(p);
        }
    }
    pthread_mutex_unlock(&g_pushLock);
}

void push_on_destroy_command_pool(VkDevice dev, VkCommandPool pool) {
    pthread_mutex_lock(&g_pushLock);
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        PushCbState **pp = &g_cbs[b];
        while (*pp) {
            if ((*pp)->dev == dev && (*pp)->pool == pool) {
                PushCbState *tmp = *pp;
                *pp = tmp->next;
                reset_cb_push_all(tmp);
                free(tmp);
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    pthread_mutex_unlock(&g_pushLock);
}

void push_on_destroy_device(VkDevice dev) {
    pthread_mutex_lock(&g_pushLock);
    PushDevState **dp = &g_pushDevs;
    PushDevState *ds = NULL;
    while (*dp) {
        if ((*dp)->dev == dev) { ds = *dp; *dp = (*dp)->next; break; }
        else dp = &(*dp)->next;
    }
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        PushCbState **cp = &g_cbs[b];
        while (*cp) {
            if ((*cp)->dev == dev) {
                PushCbState *t = *cp; *cp = t->next; reset_cb_push_all(t); free(t);
            } else cp = &(*cp)->next;
        }
        PipeLayoutRec **plp = &g_pls[b];
        while (*plp) {
            if ((*plp)->dev == dev) {
                PipeLayoutRec *t = *plp; *plp = t->next; free(t->layouts); free(t);
            } else plp = &(*plp)->next;
        }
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
    pthread_mutex_unlock(&g_pushLock);

    if (ds) {
        for (PushPoolNode *pn = ds->pools; pn;) {
            PushPoolNode *nx = pn->next;
            if (real_DestroyDescriptorPool) real_DestroyDescriptorPool(dev, pn->pool, NULL);
            free(pn);
            pn = nx;
        }
        free(ds);
    }
}

void push_dump_layout_info(int fd, VkPipelineLayout pl) {
    char buf[512];
    pthread_mutex_lock(&g_pushLock);
    PipeLayoutRec *pr = find_pl(pl);
    if (pr) {
        int n = snprintf(buf, sizeof(buf), "pushConstants(%u):", pr->pcCount);
        if (n > 0) (void)write(fd, buf, (size_t)n);
        for (uint32_t p = 0; p < pr->pcCount; p++) {
            n = snprintf(buf, sizeof(buf), " [stage=0x%x off=%u size=%u]",
                         pr->pc[p].stageFlags, pr->pc[p].offset, pr->pc[p].size);
            if (n > 0) (void)write(fd, buf, (size_t)n);
        }
        n = snprintf(buf, sizeof(buf), "\nsets(%u):", pr->setCount);
        if (n > 0) (void)write(fd, buf, (size_t)n);
        for (uint32_t s = 0; s < pr->setCount; s++) {
            LayoutRec *lr = NULL;
            for (LayoutRec *L = g_layouts; L; L = L->next) {
                if (L->layout == pr->layouts[s]) { lr = L; break; }
            }
            if (lr) {
                for (uint32_t b = 0; b < lr->bindingCount; b++) {
                    n = snprintf(buf, sizeof(buf),
                                 "\n  set=%u binding=%u type=%d count=%u stageFlags=0x%x",
                                 s, lr->binds[b].binding, (int)lr->binds[b].descriptorType,
                                 lr->binds[b].descriptorCount, lr->binds[b].stageFlags);
                    if (n > 0) (void)write(fd, buf, (size_t)n);
                }
            }
        }
    } else {
        const char msg[] = "\nlayout tracking not found\n";
        (void)write(fd, msg, sizeof(msg) - 1);
    }
    pthread_mutex_unlock(&g_pushLock);
}

/* =========================================================================
 * Vulkan entry points
 * ========================================================================= */

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDescriptorSetLayout(
    VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    m13_init_all_dev_funcs(dev);
    if (!ci) return real_CreateDescriptorSetLayout(dev, ci, a, out);
    VkDescriptorSetLayoutCreateInfo local = *ci;
    bool isPush = (ci->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR) != 0;
    local.flags = ci->flags & ~(VkDescriptorSetLayoutCreateFlags)VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    wa_sanitize_dsl_create_info(&local);
    VkResult r = isPush
        ? real_CreateDescriptorSetLayout(dev, &local, a, out)
        : wa_bda_create_dsl(dev, real_CreateDescriptorSetLayout, &local, a, out);
    if (r == VK_SUCCESS && out && *out && isPush) {
        pthread_mutex_lock(&g_pushLock);
        LayoutRec *rec = (LayoutRec *)calloc(1, sizeof(LayoutRec));
        rec->dev = dev;
        rec->layout = *out;
        rec->isPush = true;
        rec->bindingCount = ci->bindingCount;
        if (ci->bindingCount && ci->pBindings) {
            rec->binds = (VkDescriptorSetLayoutBinding *)calloc(ci->bindingCount, sizeof(VkDescriptorSetLayoutBinding));
            memcpy(rec->binds, ci->pBindings, sizeof(VkDescriptorSetLayoutBinding) * ci->bindingCount);
        }
        rec->next = g_layouts;
        g_layouts = rec;
        __atomic_add_fetch(&g_pushLayoutCount, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_pushLock);
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL m13_DestroyDescriptorSetLayout(
    VkDevice dev, VkDescriptorSetLayout layout, const VkAllocationCallbacks *a) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_pushLock);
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
        pthread_mutex_unlock(&g_pushLock);
    }
    wa_bda_on_destroy_dsl(layout);
    if (real_DestroyDescriptorSetLayout) real_DestroyDescriptorSetLayout(dev, layout, a);
}

VKAPI_ATTR void VKAPI_CALL m13_GetDescriptorSetLayoutSupport(
    VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci, VkDescriptorSetLayoutSupport *sup) {
    m13_init_all_dev_funcs(dev);
    if (!real_GetDescriptorSetLayoutSupport) return;
    if (!ci) { real_GetDescriptorSetLayoutSupport(dev, ci, sup); return; }
    VkDescriptorSetLayoutCreateInfo local = *ci;
    bool isPush = (ci->flags & VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR) != 0;
    local.flags = ci->flags & ~(VkDescriptorSetLayoutCreateFlags)VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    wa_sanitize_dsl_create_info(&local);
    real_GetDescriptorSetLayoutSupport(dev, &local, sup);
    if (isPush) sup->supported = VK_TRUE;
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreatePipelineLayout(
    VkDevice dev, const VkPipelineLayoutCreateInfo *ci,
    const VkAllocationCallbacks *a, VkPipelineLayout *out) {
    m13_init_all_dev_funcs(dev);
    VkResult r = real_CreatePipelineLayout(dev, ci, a, out);
    if (r == VK_SUCCESS && out && *out) {
        wa_bda_on_create_pl(dev, ci, *out);
        pthread_mutex_lock(&g_pushLock);
        PipeLayoutRec *pr = (PipeLayoutRec *)calloc(1, sizeof(PipeLayoutRec));
        pr->dev = dev;
        pr->pl = *out;
        pr->setCount = ci->setLayoutCount;
        pr->layouts = (VkDescriptorSetLayout *)calloc(pr->setCount + 1, sizeof(VkDescriptorSetLayout));
        for (uint32_t i = 0; i < pr->setCount; i++) pr->layouts[i] = ci->pSetLayouts[i];
        pr->pcCount = ci->pushConstantRangeCount < 8 ? ci->pushConstantRangeCount : 8;
        if (pr->pcCount && ci->pPushConstantRanges) {
            memcpy(pr->pc, ci->pPushConstantRanges, sizeof(VkPushConstantRange) * pr->pcCount);
        }
        uint32_t b = m13_bucket((uint64_t)(uintptr_t)pr->pl);
        pr->next = g_pls[b];
        g_pls[b] = pr;
        pthread_mutex_unlock(&g_pushLock);
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL m13_DestroyPipelineLayout(
    VkDevice dev, VkPipelineLayout pl, const VkAllocationCallbacks *a) {
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)pl);
    pthread_mutex_lock(&g_pushLock);
    PipeLayoutRec **pp = &g_pls[b];
    while (*pp) {
        if ((*pp)->pl == pl) {
            PipeLayoutRec *tmp = *pp; *pp = tmp->next;
            free(tmp->layouts); free(tmp);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_pushLock);
    wa_bda_on_destroy_pl(pl);
    if (pl && wa_defer_destroy_pipeline_layout(dev, pl)) return;
    if (real_DestroyPipelineLayout) real_DestroyPipelineLayout(dev, pl, a);
}

VKAPI_ATTR void VKAPI_CALL m13_CmdPushDescriptorSetKHR(
    VkCommandBuffer cb, VkPipelineBindPoint bindPoint, VkPipelineLayout pl, uint32_t set,
    uint32_t writeCount, const VkWriteDescriptorSet *pWrites) {
    m13_init_all_dev_funcs(m13_get_first_dev());
    int bpi = bp_index(bindPoint);

    wa_on_write_descriptors(writeCount, pWrites);
    pthread_mutex_lock(&g_pushLock);
    PushCbState *cs = find_cb(cb);
    PipeLayoutRec *pr = find_pl(pl);
    if (cs && !cs->dev && m13_get_first_dev()) cs->dev = m13_get_first_dev();
    if (!cs || !pr || set >= pr->setCount || set >= MAX_PUSH_SLOTS || !cs->dev) {
        pthread_mutex_unlock(&g_pushLock);
        m13_inc_stat(M13_STAT_PUSH_ERR);
        m13_stat_tick();
        m13_log_msg("[m13] push missing tracking info\n");
        return;
    }
    VkDevice dev = cs->dev;
    VkDescriptorSetLayout dsl = pr->layouts[set];
    if (!dsl) {
        pthread_mutex_unlock(&g_pushLock);
        m13_inc_stat(M13_STAT_PUSH_ERR);
        m13_stat_tick();
        return;
    }

    PushSlotCache *pc = &cs->pc[bpi][set];
    if (pc->valid && pc->layout != dsl) {
        clear_push_cache_slot(cs, bpi, set, true);
    }

    for (uint32_t i = 0; i < writeCount; i++) {
        const VkWriteDescriptorSet *src = &pWrites[i];
        if (src->pNext != NULL) continue;
        CachedWrite **pp = &pc->writes;
        while (*pp) {
            if ((*pp)->w.dstBinding == src->dstBinding && (*pp)->w.dstArrayElement == src->dstArrayElement) {
                CachedWrite *found = *pp; *pp = found->next; found->next = NULL; cw_free_list(found); break;
            }
            pp = &(*pp)->next;
        }
        CachedWrite *nc = cw_make_copy(src);
        CachedWrite **tail = &pc->writes;
        while (*tail) tail = &(*tail)->next;
        *tail = nc;
    }
    pc->valid = true;
    pc->layout = dsl;
    cs->slotPl[bpi][set] = pl;

    uint32_t totalW = 0;
    for (CachedWrite *w = pc->writes; w; w = w->next) totalW++;

    VkDescriptorSet realSet = VK_NULL_HANDLE;
    VkDescriptorPool pool = alloc_push_set(dev, dsl, &realSet);
    if (!pool || !realSet || totalW == 0) {
        pthread_mutex_unlock(&g_pushLock);
        m13_inc_stat(M13_STAT_PUSH_ERR);
        m13_stat_tick();
        m13_log_msg("[m13] push pool alloc failed or 0 writes\n");
        return;
    }
    AllocSetNode *an = (AllocSetNode *)malloc(sizeof(AllocSetNode));
    an->pool = pool;
    an->set = realSet;
    an->next = cs->sets;
    cs->sets = an;

    uint32_t capW = totalW + writeCount;
    VkWriteDescriptorSet emitStack[32];
    VkWriteDescriptorSet *emit = (capW <= 32)
        ? emitStack : (VkWriteDescriptorSet *)malloc(sizeof(VkWriteDescriptorSet) * capW);
    uint32_t k = 0;
    for (CachedWrite *w = pc->writes; w && k < totalW; w = w->next) {
        emit[k] = w->w;
        emit[k].dstSet = realSet;
        k++;
    }
    for (uint32_t i = 0; i < writeCount; i++) {
        if (pWrites[i].pNext != NULL) {
            emit[k] = pWrites[i];
            emit[k].dstSet = realSet;
            k++;
        }
    }
    if (k > 0) real_UpdateDescriptorSets(dev, k, emit, 0, NULL);
    pthread_mutex_unlock(&g_pushLock);

    m13_inc_stat(M13_STAT_PUSH_CALLS);
    m13_add_stat(M13_STAT_PUSH_WRITES, writeCount);
    if (totalW > writeCount) m13_add_stat(M13_STAT_PUSH_REEMIT, totalW - writeCount);
    m13_stat_tick();

    if (emit != emitStack) free(emit);
    real_CmdBindDescriptorSets(cb, bindPoint, pl, set, 1, &realSet, 0, NULL);
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDescriptorUpdateTemplate(
    VkDevice dev, const VkDescriptorUpdateTemplateCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorUpdateTemplate *out) {
    m13_init_all_dev_funcs(dev);
    if (!ci || !out) return VK_ERROR_INITIALIZATION_FAILED;
    if (ci->templateType == VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR) {
        PushTemplateRec *tr = (PushTemplateRec *)calloc(1, sizeof(PushTemplateRec));
        if (!tr) return VK_ERROR_OUT_OF_HOST_MEMORY;
        tr->dev = dev;
        tr->bindPoint = ci->pipelineBindPoint;
        tr->pipelineLayout = ci->pipelineLayout;
        tr->set = ci->set;
        tr->entryCount = ci->descriptorUpdateEntryCount;
        if (tr->entryCount > 0 && ci->pDescriptorUpdateEntries) {
            tr->entries = (VkDescriptorUpdateTemplateEntry *)malloc(
                sizeof(VkDescriptorUpdateTemplateEntry) * tr->entryCount);
            if (!tr->entries) { free(tr); return VK_ERROR_OUT_OF_HOST_MEMORY; }
            memcpy(tr->entries, ci->pDescriptorUpdateEntries,
                   sizeof(VkDescriptorUpdateTemplateEntry) * tr->entryCount);
        }
        pthread_mutex_lock(&g_pushLock);
        tr->next = g_pushTemplates;
        g_pushTemplates = tr;
        __atomic_add_fetch(&g_pushTemplateCount, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_pushLock);
        *out = (VkDescriptorUpdateTemplate)(uintptr_t)tr;
        return VK_SUCCESS;
    }
    if (!real_CreateDescriptorUpdateTemplate) return VK_ERROR_INITIALIZATION_FAILED;
    return real_CreateDescriptorUpdateTemplate(dev, ci, a, out);
}

VKAPI_ATTR void VKAPI_CALL m13_DestroyDescriptorUpdateTemplate(
    VkDevice dev, VkDescriptorUpdateTemplate tmpl, const VkAllocationCallbacks *a) {
    if (!tmpl) return;
    if (__atomic_load_n(&g_pushTemplateCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_pushLock);
        PushTemplateRec **pp = &g_pushTemplates;
        while (*pp) {
            if ((VkDescriptorUpdateTemplate)(uintptr_t)(*pp) == tmpl) {
                PushTemplateRec *tmp = *pp;
                *pp = tmp->next;
                __atomic_sub_fetch(&g_pushTemplateCount, 1, __ATOMIC_RELEASE);
                pthread_mutex_unlock(&g_pushLock);
                free(tmp->entries);
                free(tmp);
                return;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_pushLock);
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

VKAPI_ATTR void VKAPI_CALL m13_CmdPushDescriptorSetWithTemplateKHR(
    VkCommandBuffer cb, VkDescriptorUpdateTemplate tmpl,
    VkPipelineLayout pl, uint32_t set, const void *pData) {
    if (!tmpl || !pData) return;
    if (__atomic_load_n(&g_pushTemplateCount, __ATOMIC_ACQUIRE) == 0) return;

    VkPipelineBindPoint bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    uint32_t entryCount = 0;
    VkDescriptorUpdateTemplateEntry entriesStack[32];
    VkDescriptorUpdateTemplateEntry *entries = entriesStack;

    pthread_mutex_lock(&g_pushLock);
    PushTemplateRec *found = NULL;
    for (PushTemplateRec *p = g_pushTemplates; p; p = p->next) {
        if ((VkDescriptorUpdateTemplate)(uintptr_t)p == tmpl) { found = p; break; }
    }
    if (found) {
        bindPoint = found->bindPoint;
        entryCount = found->entryCount;
        if (entryCount > 32) {
            entries = (VkDescriptorUpdateTemplateEntry *)malloc(
                sizeof(VkDescriptorUpdateTemplateEntry) * entryCount);
        }
        if (entries && entryCount > 0 && found->entries) {
            memcpy(entries, found->entries, sizeof(VkDescriptorUpdateTemplateEntry) * entryCount);
        } else if (!entries) {
            entryCount = 0;
        }
    }
    pthread_mutex_unlock(&g_pushLock);

    if (!found || entryCount == 0) {
        if (entries && entries != entriesStack) free(entries);
        return;
    }

    VkWriteDescriptorSet writesStack[32];
    VkWriteDescriptorSet *writes = (entryCount <= 32)
        ? writesStack : (VkWriteDescriptorSet *)malloc(sizeof(VkWriteDescriptorSet) * entryCount);
    if (!writes) {
        if (entries != entriesStack) free(entries);
        return;
    }

    void *tmpAllocsStack[32];
    void **tmpAllocs = (entryCount <= 32) ? tmpAllocsStack : (void **)malloc(sizeof(void *) * entryCount);
    uint32_t tmpAllocCount = 0;

    VkWriteDescriptorSetInlineUniformBlock inlineStack[8];
    VkWriteDescriptorSetInlineUniformBlock *inlineNodes = inlineStack;
    uint32_t inlineCap = 8, inlineCount = 0;
    for (uint32_t i = 0; i < entryCount; i++) {
        if (entries[i].descriptorType == VK_DESCRIPTOR_TYPE_INLINE_UNIFORM_BLOCK) inlineCount++;
    }
    if (inlineCount > inlineCap) {
        inlineNodes = (VkWriteDescriptorSetInlineUniformBlock *)malloc(
            sizeof(VkWriteDescriptorSetInlineUniformBlock) * inlineCount);
    }
    uint32_t inlineIdx = 0;

    uint32_t writeCount = 0;
    const uint8_t *baseData = (const uint8_t *)pData;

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
                w->pImageInfo = (const VkDescriptorImageInfo *)src;
            } else {
                VkDescriptorImageInfo *arr = (VkDescriptorImageInfo *)malloc(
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
                w->pBufferInfo = (const VkDescriptorBufferInfo *)src;
            } else {
                VkDescriptorBufferInfo *arr = (VkDescriptorBufferInfo *)malloc(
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
                w->pTexelBufferView = (const VkBufferView *)src;
            } else {
                VkBufferView *arr = (VkBufferView *)malloc(sizeof(VkBufferView) * e->descriptorCount);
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

VKAPI_ATTR void VKAPI_CALL m13_CmdBindDescriptorSets(
    VkCommandBuffer cb, VkPipelineBindPoint bindPoint, VkPipelineLayout pl,
    uint32_t firstSet, uint32_t count, const VkDescriptorSet *pSets,
    uint32_t dynCount, const uint32_t *pDyn) {
    if (__atomic_load_n(&g_pushLayoutCount, __ATOMIC_ACQUIRE) == 0 && real_CmdBindDescriptorSets) {
        m13_inc_stat(M13_STAT_BIND_DS);
        real_CmdBindDescriptorSets(cb, bindPoint, pl, firstSet, count, pSets, dynCount, pDyn);
        return;
    }
    m13_init_all_dev_funcs(m13_get_first_dev());
    int bpi = bp_index(bindPoint);
    m13_inc_stat(M13_STAT_BIND_DS);
    pthread_mutex_lock(&g_pushLock);
    PushCbState *cs = find_cb(cb);
    PipeLayoutRec *pr = find_pl(pl);
    if (cs) {
        for (uint32_t i = 0; i < count && (firstSet + i) < MAX_PUSH_SLOTS; i++) {
            cs->slotPl[bpi][firstSet + i] = pl;
        }
        for (uint32_t s = 0; s < MAX_PUSH_SLOTS; s++) {
            PushSlotCache *pc = &cs->pc[bpi][s];
            if (!pc->valid) continue;
            VkDescriptorSetLayout newL = (pr && s < pr->setCount) ? pr->layouts[s] : VK_NULL_HANDLE;
            bool directlyBound = (s >= firstSet && s < firstSet + count);
            if (directlyBound || newL != pc->layout) {
                clear_push_cache_slot(cs, bpi, s, true);
            }
        }
    }
    pthread_mutex_unlock(&g_pushLock);
    if (real_CmdBindDescriptorSets) {
        real_CmdBindDescriptorSets(cb, bindPoint, pl, firstSet, count, pSets, dynCount, pDyn);
    }
}
