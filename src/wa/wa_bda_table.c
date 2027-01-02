#include "wa_internal.h"
#include "wa_bda_table.h"

/* =========================================================================
 * Shadow BDA address tables for SSBO descriptor arrays (BiSheng OpAtomic bug)
 * ========================================================================= */

#define BDA_INITIAL_CAP 4096u
#define BDA_MAX_CAP     524288u

typedef struct BdaArrDesc {
    uint32_t binding;
    uint32_t addrBinding;
    uint32_t descriptorCount;
    bool     updateAfterBind;
} BdaArrDesc;

typedef struct BdaDslRec {
    VkDevice   dev;
    VkDescriptorSetLayout dsl;
    uint32_t   arrCount;
    BdaArrDesc *arrs;
    struct BdaDslRec *next;
} BdaDslRec;

typedef struct BdaPlRec {
    VkDevice dev;
    VkPipelineLayout pl;
    uint32_t mapCount;
    M13BdaBindingMap *maps;
    struct BdaPlRec *next;
} BdaPlRec;

typedef struct BdaTblSlot {
    uint32_t       binding;
    uint32_t       addrBinding;
    uint32_t       maxCount;
    uint32_t       cap;         /* allocated uvec2 entries */
    VkBuffer       buf;
    VkDeviceMemory mem;
    uint64_t      *mapped;
} BdaTblSlot;

typedef struct BdaDsRec {
    VkDevice         dev;
    VkDescriptorPool pool;
    VkDescriptorSet  ds;
    uint32_t         slotCount;
    BdaTblSlot      *slots;
    struct BdaDsRec *next;
} BdaDsRec;

typedef struct BdaDevProcs {
    VkDevice dev;
    PFN_vkCreateBuffer CreateBuffer;
    PFN_vkDestroyBuffer DestroyBuffer;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysMemProps;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkMapMemory MapMemory;
    PFN_vkUnmapMemory UnmapMemory;
    PFN_vkGetBufferDeviceAddress GetBufferDeviceAddress;
    PFN_vkCreateDescriptorPool CreateDescriptorPool;
    PFN_vkResetDescriptorPool ResetDescriptorPool;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
    PFN_vkFreeDescriptorSets FreeDescriptorSets;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    VkPhysicalDeviceMemoryProperties memProps;
    bool hasMemProps;
    struct BdaDevProcs *next;
} BdaDevProcs;

static pthread_mutex_t g_bdaLock = PTHREAD_MUTEX_INITIALIZER;
static BdaDslRec *g_bdaDsls[WA_BUCKETS] = {0};
static BdaPlRec  *g_bdaPls[WA_BUCKETS]  = {0};
static BdaDsRec  *g_bdaDs[WA_BUCKETS]   = {0};
static BdaDevProcs *g_bdaDevs = NULL;
static volatile uint32_t g_bdaDslCount = 0;
static volatile uint32_t g_bdaPlMapCount = 0;
static volatile uint32_t g_bdaDsCount = 0;
static int g_bdaEnabled = -1;

bool wa_bda_enabled(void) {
    int v = __atomic_load_n(&g_bdaEnabled, __ATOMIC_RELAXED);
    if (v < 0) {
        const char *e = getenv("M13_NO_SSBO_ARR_ATOMIC_FIX");
        v = (e && e[0] == '1') ? 0 : 1;
        __atomic_store_n(&g_bdaEnabled, v, __ATOMIC_RELAXED);
    }
    return v != 0;
}

static BdaDevProcs *bda_get_procs_locked(VkDevice dev) {
    for (BdaDevProcs *d = g_bdaDevs; d; d = d->next) {
        if (d->dev == dev) return d;
    }
    BdaDevProcs *d = (BdaDevProcs *)calloc(1, sizeof(BdaDevProcs));
    if (!d) return NULL;
    d->dev = dev;
    d->CreateBuffer = (PFN_vkCreateBuffer)m13_real_dev_proc(dev, "vkCreateBuffer");
    d->DestroyBuffer = (PFN_vkDestroyBuffer)m13_real_dev_proc(dev, "vkDestroyBuffer");
    d->GetBufferMemoryRequirements = (PFN_vkGetBufferMemoryRequirements)m13_real_dev_proc(dev, "vkGetBufferMemoryRequirements");
    d->AllocateMemory = (PFN_vkAllocateMemory)m13_real_dev_proc(dev, "vkAllocateMemory");
    d->FreeMemory = (PFN_vkFreeMemory)m13_real_dev_proc(dev, "vkFreeMemory");
    d->BindBufferMemory = (PFN_vkBindBufferMemory)m13_real_dev_proc(dev, "vkBindBufferMemory");
    d->MapMemory = (PFN_vkMapMemory)m13_real_dev_proc(dev, "vkMapMemory");
    d->UnmapMemory = (PFN_vkUnmapMemory)m13_real_dev_proc(dev, "vkUnmapMemory");
    d->GetBufferDeviceAddress = (PFN_vkGetBufferDeviceAddress)wa_proc3(
        dev, "vkGetBufferDeviceAddress", "vkGetBufferDeviceAddressKHR", "vkGetBufferDeviceAddressEXT");
    d->CreateDescriptorPool = (PFN_vkCreateDescriptorPool)m13_real_dev_proc(dev, "vkCreateDescriptorPool");
    d->ResetDescriptorPool = (PFN_vkResetDescriptorPool)m13_real_dev_proc(dev, "vkResetDescriptorPool");
    d->DestroyDescriptorPool = (PFN_vkDestroyDescriptorPool)m13_real_dev_proc(dev, "vkDestroyDescriptorPool");
    d->AllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)m13_real_dev_proc(dev, "vkAllocateDescriptorSets");
    d->FreeDescriptorSets = (PFN_vkFreeDescriptorSets)m13_real_dev_proc(dev, "vkFreeDescriptorSets");
    d->UpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)m13_real_dev_proc(dev, "vkUpdateDescriptorSets");
    d->next = g_bdaDevs;
    g_bdaDevs = d;
    return d;
}

static VkPhysicalDevice g_bda_pd = VK_NULL_HANDLE;

void wa_bda_set_physical_device(VkPhysicalDevice pd) {
    __atomic_store_n(&g_bda_pd, pd, __ATOMIC_RELEASE);
}

static int bda_pick_host_mem(BdaDevProcs *dp, uint32_t bits) {
    if (!dp->hasMemProps) {
        VkPhysicalDevice pd = __atomic_load_n(&g_bda_pd, __ATOMIC_ACQUIRE);
        PFN_vkGetPhysicalDeviceMemoryProperties fn =
            (PFN_vkGetPhysicalDeviceMemoryProperties)m13_real_inst_proc("vkGetPhysicalDeviceMemoryProperties");
        if (pd && fn) {
            fn(pd, &dp->memProps);
            dp->hasMemProps = true;
        }
    }
    if (!dp->hasMemProps) return -1;
    const uint32_t want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < dp->memProps.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && ((dp->memProps.memoryTypes[i].propertyFlags & want) == want)) {
            return (int)i;
        }
    }
    for (uint32_t i = 0; i < dp->memProps.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (dp->memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
            return (int)i;
        }
    }
    return -1;
}

/* =========================================================================
 * Buffer / Memory BDA tracking (reuses WaBufRec in wa_internal.h)
 * ========================================================================= */

VkBufferUsageFlags wa_bda_augment_buffer_usage(VkBufferUsageFlags usage) {
    if (!wa_bda_enabled()) return usage;
    if (usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
        return usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    return usage;
}

VkResult wa_bda_allocate_memory(VkDevice dev, PFN_vkAllocateMemory realAlloc,
                                const VkMemoryAllocateInfo *ai,
                                const VkAllocationCallbacks *a, VkDeviceMemory *out) {
    if (!realAlloc) return VK_ERROR_INITIALIZATION_FAILED;
    if (!wa_bda_enabled() || !ai || ai->allocationSize == 0) {
        return realAlloc(dev, ai, a, out);
    }
    bool hasFlags = false, hasExtImport = false;
    for (const VkBaseInStructure *p = (const VkBaseInStructure *)ai->pNext; p; p = (const VkBaseInStructure *)p->pNext) {
        if (p->sType == VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO) {
            const VkMemoryAllocateFlagsInfo *fi = (const VkMemoryAllocateFlagsInfo *)p;
            if (fi->flags & VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT) return realAlloc(dev, ai, a, out);
            hasFlags = true;
        } else if (p->sType == VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR ||
                   p->sType == VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID) {
            hasExtImport = true;
        }
    }
    if (hasExtImport || hasFlags) {
        return realAlloc(dev, ai, a, out);
    }
    /* Read-only pNext: prepend a local VkMemoryAllocateFlagsInfo without mutating caller memory */
    VkMemoryAllocateFlagsInfo afi = {
        VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        (void *)(uintptr_t)ai->pNext,
        VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
        0
    };
    VkMemoryAllocateInfo local = *ai;
    local.pNext = &afi;
    VkResult r = realAlloc(dev, &local, a, out);
    if (r != VK_SUCCESS) {
        /* Graceful fallback if this memory type rejects BDA */
        return realAlloc(dev, ai, a, out);
    }
    return r;
}

void wa_bda_on_bind_buffer_memory(VkDevice dev, VkBuffer buf) {
    if (!wa_bda_enabled() || !dev || !buf) return;
    if (!g_waProcs.GetBufferDeviceAddress) return;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *br = NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) { br = r; break; }
    }
    bool needAddr = (br != NULL && (br->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) != 0);
    pthread_mutex_unlock(&g_waResLock);
    if (!needAddr) return;

    VkBufferDeviceAddressInfo bdai = { VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, NULL, buf };
    VkDeviceAddress addr = g_waProcs.GetBufferDeviceAddress(dev, &bdai);
    if (!addr) return;
    pthread_mutex_lock(&g_waResLock);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) { r->bdaAddr = addr; break; }
    }
    pthread_mutex_unlock(&g_waResLock);
}

void wa_bda_on_destroy_buffer(VkBuffer buf) {
    (void)buf; /* WaBufRec is freed in wa_DestroyBuffer */
}

static VkDeviceAddress bda_lookup_buf_addr(VkDevice dev, VkBuffer buf) {
    if (!buf) return 0;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    VkDeviceAddress addr = 0;
    bool found = false;
    pthread_mutex_lock(&g_waResLock);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) { addr = r->bdaAddr; found = true; break; }
    }
    pthread_mutex_unlock(&g_waResLock);
    if (!addr && dev && g_waProcs.GetBufferDeviceAddress) {
        VkBufferDeviceAddressInfo bdai = { VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, NULL, buf };
        addr = g_waProcs.GetBufferDeviceAddress(dev, &bdai);
        if (addr && found) {
            pthread_mutex_lock(&g_waResLock);
            for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
                if (r->buf == buf) { r->bdaAddr = addr; break; }
            }
            pthread_mutex_unlock(&g_waResLock);
        }
    }
    return addr;
}

/* =========================================================================
 * DSL shadow-binding injection (zero extra descriptor set!)
 * ========================================================================= */

static bool binding_is_used(const VkDescriptorSetLayoutBinding *binds, uint32_t n,
                            const BdaArrDesc *added, uint32_t addedCnt, uint32_t cand) {
    for (uint32_t i = 0; i < n; i++) {
        if (binds[i].binding == cand) return true;
    }
    for (uint32_t i = 0; i < addedCnt; i++) {
        if (added[i].addrBinding == cand) return true;
    }
    return false;
}

static BdaDslRec *bda_find_dsl_locked(VkDescriptorSetLayout dsl) {
    if (!dsl) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)dsl);
    for (BdaDslRec *r = g_bdaDsls[b]; r; r = r->next) {
        if (r->dsl == dsl) return r;
    }
    return NULL;
}

static BdaPlRec *bda_find_pl_locked(VkPipelineLayout pl) {
    if (!pl) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)pl);
    for (BdaPlRec *r = g_bdaPls[b]; r; r = r->next) {
        if (r->pl == pl) return r;
    }
    return NULL;
}

static BdaDsRec *bda_find_ds_locked(VkDescriptorSet ds) {
    if (!ds) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)ds);
    for (BdaDsRec *r = g_bdaDs[b]; r; r = r->next) {
        if (r->ds == ds) return r;
    }
    return NULL;
}

VkResult wa_bda_create_dsl(VkDevice dev, PFN_vkCreateDescriptorSetLayout realCreateDsl,
                           const VkDescriptorSetLayoutCreateInfo *sanitizedCi,
                           const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    if (!realCreateDsl) return VK_ERROR_INITIALIZATION_FAILED;
    if (!wa_bda_enabled() || !sanitizedCi || sanitizedCi->bindingCount == 0 || !sanitizedCi->pBindings) {
        return realCreateDsl(dev, sanitizedCi, a, out);
    }

    /* Count STORAGE_BUFFER descriptor arrays (descriptorCount > 1) */
    uint32_t nArr = 0;
    uint32_t maxBind = 0;
    for (uint32_t i = 0; i < sanitizedCi->bindingCount; i++) {
        const VkDescriptorSetLayoutBinding *lb = &sanitizedCi->pBindings[i];
        if (lb->binding > maxBind) maxBind = lb->binding;
        if (lb->descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && lb->descriptorCount > 1u) {
            nArr++;
        }
    }
    if (nArr == 0) return realCreateDsl(dev, sanitizedCi, a, out);

    /* Locate BindingFlagsCreateInfo (if present) without mutating caller's chain */
    const VkDescriptorSetLayoutBindingFlagsCreateInfo *origBf = NULL;
    for (const VkBaseInStructure *p = (const VkBaseInStructure *)sanitizedCi->pNext; p; p = (const VkBaseInStructure *)p->pNext) {
        if (p->sType == VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO) {
            origBf = (const VkDescriptorSetLayoutBindingFlagsCreateInfo *)p;
            break;
        }
    }
    bool maxIsVarCount = false;
    if (origBf && origBf->pBindingFlags && origBf->bindingCount == sanitizedCi->bindingCount) {
        for (uint32_t i = 0; i < sanitizedCi->bindingCount; i++) {
            if (sanitizedCi->pBindings[i].binding == maxBind &&
                (origBf->pBindingFlags[i] & VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT)) {
                maxIsVarCount = true;
            }
        }
    }

    uint32_t nOrig = sanitizedCi->bindingCount;
    BdaArrDesc *arrs = (BdaArrDesc *)calloc(nArr, sizeof(BdaArrDesc));
    VkDescriptorSetLayoutBinding *newBinds = (VkDescriptorSetLayoutBinding *)calloc(
        nOrig + nArr, sizeof(VkDescriptorSetLayoutBinding));
    VkDescriptorBindingFlags *newFlags = origBf ? (VkDescriptorBindingFlags *)calloc(
        nOrig + nArr, sizeof(VkDescriptorBindingFlags)) : NULL;
    if (!arrs || !newBinds || (origBf && !newFlags)) {
        free(arrs); free(newBinds); free(newFlags);
        return realCreateDsl(dev, sanitizedCi, a, out);
    }

    memcpy(newBinds, sanitizedCi->pBindings, nOrig * sizeof(VkDescriptorSetLayoutBinding));
    if (origBf && newFlags && origBf->pBindingFlags) {
        memcpy(newFlags, origBf->pBindingFlags, nOrig * sizeof(VkDescriptorBindingFlags));
    }

    uint32_t added = 0;
    uint32_t nextUp = maxBind + 1u;
    int64_t nextDown = (int64_t)maxBind - 1;
    bool allocFailed = false;
    for (uint32_t i = 0; i < nOrig; i++) {
        const VkDescriptorSetLayoutBinding *lb = &sanitizedCi->pBindings[i];
        if (lb->descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || lb->descriptorCount <= 1u) continue;
        uint32_t ab = 0;
        if (maxIsVarCount) {
            while (nextDown >= 0 && binding_is_used(sanitizedCi->pBindings, nOrig, arrs, added, (uint32_t)nextDown)) {
                nextDown--;
            }
            if (nextDown < 0) { allocFailed = true; break; }
            ab = (uint32_t)nextDown--;
        } else {
            while (binding_is_used(sanitizedCi->pBindings, nOrig, arrs, added, nextUp)) nextUp++;
            ab = nextUp++;
        }
        bool uab = (origBf && origBf->pBindingFlags && i < origBf->bindingCount &&
                    (origBf->pBindingFlags[i] & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT) != 0);
        arrs[added].binding = lb->binding;
        arrs[added].addrBinding = ab;
        arrs[added].descriptorCount = lb->descriptorCount;
        arrs[added].updateAfterBind = uab;

        VkDescriptorSetLayoutBinding *nb = &newBinds[nOrig + added];
        nb->binding = ab;
        nb->descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        nb->descriptorCount = 1u;
        nb->stageFlags = lb->stageFlags;
        nb->pImmutableSamplers = NULL;
        if (newFlags) {
            newFlags[nOrig + added] = uab ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0u;
        }
        added++;
    }

    if (allocFailed || added == 0) {
        free(arrs); free(newBinds); free(newFlags);
        return realCreateDsl(dev, sanitizedCi, a, out);
    }

    VkDescriptorSetLayoutCreateInfo localCi = *sanitizedCi;
    localCi.bindingCount = nOrig + added;
    localCi.pBindings = newBinds;

    VkDescriptorSetLayoutBindingFlagsCreateInfo localBf;
    const VkBaseInStructure *tailAfterBf = NULL;
    struct { VkStructureType sType; void *pNext; uint64_t body[16]; } chainSlots[8];
    if (origBf && newFlags) {
        memset(&localBf, 0, sizeof(localBf));
        localBf.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
        localBf.bindingCount = nOrig + added;
        localBf.pBindingFlags = newFlags;
        int ns = 0;
        VkBaseOutStructure *prev = NULL;
        localCi.pNext = NULL;
        for (const VkBaseInStructure *p = (const VkBaseInStructure *)sanitizedCi->pNext; p; p = (const VkBaseInStructure *)p->pNext) {
            if (p == (const VkBaseInStructure *)origBf) {
                localBf.pNext = (void *)(uintptr_t)p->pNext;
                if (prev) prev->pNext = (VkBaseOutStructure *)&localBf;
                else localCi.pNext = &localBf;
                tailAfterBf = (const VkBaseInStructure *)p->pNext;
                break;
            }
            if (ns >= 8) { allocFailed = true; break; }
            /* Copy small prefix node only if needed; fallback avoids mutating caller pNext */
            size_t copySz = 0;
            if (p->sType == VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT) copySz = sizeof(VkDescriptorSetLayoutSupport);
            if (copySz == 0 || copySz > sizeof(chainSlots[0])) {
                /* Unknown node before BindingFlags: place localBf at head without origBf? skip injection safely */
                allocFailed = true;
                break;
            }
            memcpy(&chainSlots[ns], p, copySz);
            chainSlots[ns].pNext = NULL;
            if (prev) prev->pNext = (VkBaseOutStructure *)&chainSlots[ns];
            else localCi.pNext = &chainSlots[ns];
            prev = (VkBaseOutStructure *)&chainSlots[ns];
            ns++;
        }
        (void)tailAfterBf;
        if (allocFailed) {
            free(arrs); free(newBinds); free(newFlags);
            return realCreateDsl(dev, sanitizedCi, a, out);
        }
    }

    VkResult r = realCreateDsl(dev, &localCi, a, out);
    free(newBinds);
    free(newFlags);
    if (r == VK_SUCCESS && out && *out) {
        BdaDslRec *rec = (BdaDslRec *)calloc(1, sizeof(BdaDslRec));
        if (rec) {
            rec->dev = dev;
            rec->dsl = *out;
            rec->arrCount = added;
            rec->arrs = arrs;
            uint32_t b = wa_bucket((uint64_t)(uintptr_t)(*out));
            pthread_mutex_lock(&g_bdaLock);
            rec->next = g_bdaDsls[b];
            g_bdaDsls[b] = rec;
            __atomic_add_fetch(&g_bdaDslCount, 1, __ATOMIC_RELEASE);
            pthread_mutex_unlock(&g_bdaLock);
            return r;
        }
    }
    free(arrs);
    if (r != VK_SUCCESS) {
        /* Fallback to unmodified DSL if adding hidden binding failed (e.g. tight limit) */
        return realCreateDsl(dev, sanitizedCi, a, out);
    }
    return r;
}

void wa_bda_on_destroy_dsl(VkDescriptorSetLayout dsl) {
    if (__atomic_load_n(&g_bdaDslCount, __ATOMIC_ACQUIRE) == 0 || !dsl) return;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)dsl);
    pthread_mutex_lock(&g_bdaLock);
    BdaDslRec **pp = &g_bdaDsls[b];
    while (*pp) {
        if ((*pp)->dsl == dsl) {
            BdaDslRec *t = *pp; *pp = t->next;
            __atomic_sub_fetch(&g_bdaDslCount, 1, __ATOMIC_RELEASE);
            free(t->arrs); free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_bdaLock);
}

void wa_bda_on_create_pl(VkDevice dev, const VkPipelineLayoutCreateInfo *ci, VkPipelineLayout pl) {
    if (__atomic_load_n(&g_bdaDslCount, __ATOMIC_ACQUIRE) == 0 || !ci || !pl || ci->setLayoutCount == 0) return;
    pthread_mutex_lock(&g_bdaLock);
    uint32_t total = 0;
    for (uint32_t s = 0; s < ci->setLayoutCount; s++) {
        BdaDslRec *dr = bda_find_dsl_locked(ci->pSetLayouts[s]);
        if (dr) total += dr->arrCount;
    }
    if (total == 0) { pthread_mutex_unlock(&g_bdaLock); return; }
    M13BdaBindingMap *maps = (M13BdaBindingMap *)calloc(total, sizeof(M13BdaBindingMap));
    BdaPlRec *pr = (BdaPlRec *)calloc(1, sizeof(BdaPlRec));
    if (!maps || !pr) {
        free(maps); free(pr);
        pthread_mutex_unlock(&g_bdaLock);
        return;
    }
    uint32_t k = 0;
    for (uint32_t s = 0; s < ci->setLayoutCount; s++) {
        BdaDslRec *dr = bda_find_dsl_locked(ci->pSetLayouts[s]);
        if (!dr) continue;
        for (uint32_t j = 0; j < dr->arrCount; j++) {
            maps[k++] = (M13BdaBindingMap){ s, dr->arrs[j].binding, dr->arrs[j].addrBinding };
        }
    }
    pr->dev = dev;
    pr->pl = pl;
    pr->mapCount = k;
    pr->maps = maps;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)pl);
    pr->next = g_bdaPls[b];
    g_bdaPls[b] = pr;
    __atomic_add_fetch(&g_bdaPlMapCount, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_bdaLock);
}

void wa_bda_on_destroy_pl(VkPipelineLayout pl) {
    if (__atomic_load_n(&g_bdaPlMapCount, __ATOMIC_ACQUIRE) == 0 || !pl) return;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)pl);
    pthread_mutex_lock(&g_bdaLock);
    BdaPlRec **pp = &g_bdaPls[b];
    while (*pp) {
        if ((*pp)->pl == pl) {
            BdaPlRec *t = *pp; *pp = t->next;
            __atomic_sub_fetch(&g_bdaPlMapCount, 1, __ATOMIC_RELEASE);
            free(t->maps); free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_bdaLock);
}

bool wa_bda_pl_has_maps(VkPipelineLayout pl) {
    if (__atomic_load_n(&g_bdaPlMapCount, __ATOMIC_ACQUIRE) == 0 || !pl) return false;
    pthread_mutex_lock(&g_bdaLock);
    bool yes = (bda_find_pl_locked(pl) != NULL);
    pthread_mutex_unlock(&g_bdaLock);
    return yes;
}

uint32_t wa_bda_get_pl_maps(VkPipelineLayout pl, M13BdaBindingMap *outMaps, uint32_t cap) {
    if (__atomic_load_n(&g_bdaPlMapCount, __ATOMIC_ACQUIRE) == 0 || !pl || !outMaps || cap == 0) return 0;
    uint32_t n = 0;
    pthread_mutex_lock(&g_bdaLock);
    BdaPlRec *pr = bda_find_pl_locked(pl);
    if (pr) {
        n = pr->mapCount < cap ? pr->mapCount : cap;
        memcpy(outMaps, pr->maps, n * sizeof(M13BdaBindingMap));
    }
    pthread_mutex_unlock(&g_bdaLock);
    return n;
}

/* =========================================================================
 * Shadow buffer allocation / growth & DescriptorPool / Set interception
 * ========================================================================= */

static bool bda_alloc_slot_buf_locked(BdaDevProcs *dp, BdaTblSlot *sl, uint32_t needEntries) {
    if (!dp->CreateBuffer || !dp->GetBufferMemoryRequirements || !dp->AllocateMemory ||
        !dp->BindBufferMemory || !dp->MapMemory) return false;
    if (needEntries > BDA_MAX_CAP) return false;
    uint32_t cap = sl->cap ? sl->cap : BDA_INITIAL_CAP;
    if (cap > sl->maxCount && sl->maxCount > 0) cap = sl->maxCount;
    while (cap < needEntries) {
        if (cap >= BDA_MAX_CAP) break;
        cap = (cap * 2u > BDA_MAX_CAP) ? BDA_MAX_CAP : (cap * 2u);
    }
    if (cap < needEntries) return false;
    VkDeviceSize sz = (VkDeviceSize)cap * 8u;
    if (sz < 64u) sz = 64u;

    VkBuffer nb = VK_NULL_HANDLE;
    VkBufferCreateInfo bci = {
        VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, sz,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL
    };
    if (dp->CreateBuffer(dp->dev, &bci, NULL, &nb) != VK_SUCCESS || !nb) return false;
    VkMemoryRequirements mr;
    dp->GetBufferMemoryRequirements(dp->dev, nb, &mr);
    int mt = bda_pick_host_mem(dp, mr.memoryTypeBits);
    if (mt < 0) { dp->DestroyBuffer(dp->dev, nb, NULL); return false; }
    VkDeviceMemory nm = VK_NULL_HANDLE;
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)mt };
    if (dp->AllocateMemory(dp->dev, &mai, NULL, &nm) != VK_SUCCESS || !nm) {
        dp->DestroyBuffer(dp->dev, nb, NULL);
        return false;
    }
    if (dp->BindBufferMemory(dp->dev, nb, nm, 0) != VK_SUCCESS) {
        dp->FreeMemory(dp->dev, nm, NULL);
        dp->DestroyBuffer(dp->dev, nb, NULL);
        return false;
    }
    void *mp = NULL;
    if (dp->MapMemory(dp->dev, nm, 0, sz, 0, &mp) != VK_SUCCESS || !mp) {
        dp->FreeMemory(dp->dev, nm, NULL);
        dp->DestroyBuffer(dp->dev, nb, NULL);
        return false;
    }
    memset(mp, 0, (size_t)sz);
    if (sl->mapped && sl->cap > 0) {
        memcpy(mp, sl->mapped, (size_t)sl->cap * 8u);
    }
    /* Keep old buffer alive only until device destroy? No, swap immediately (safe for CPU-side updates before submit). */
    VkBuffer oldB = sl->buf;
    VkDeviceMemory oldM = sl->mem;
    uint64_t *oldMp = sl->mapped;
    sl->buf = nb;
    sl->mem = nm;
    sl->mapped = (uint64_t *)mp;
    sl->cap = cap;
    if (oldMp && oldM && dp->UnmapMemory) dp->UnmapMemory(dp->dev, oldM);
    if (oldB && dp->DestroyBuffer) dp->DestroyBuffer(dp->dev, oldB, NULL);
    if (oldM && dp->FreeMemory) dp->FreeMemory(dp->dev, oldM, NULL);
    return true;
}

static void bda_destroy_ds_rec_locked(BdaDevProcs *dp, BdaDsRec *r) {
    for (uint32_t i = 0; i < r->slotCount; i++) {
        BdaTblSlot *sl = &r->slots[i];
        if (sl->mapped && sl->mem && dp && dp->UnmapMemory) dp->UnmapMemory(dp->dev, sl->mem);
        if (sl->buf && dp && dp->DestroyBuffer) dp->DestroyBuffer(dp->dev, sl->buf, NULL);
        if (sl->mem && dp && dp->FreeMemory) dp->FreeMemory(dp->dev, sl->mem, NULL);
    }
    free(r->slots);
    free(r);
}

VKAPI_ATTR VkResult VKAPI_CALL wa_bda_CreateDescriptorPool(
    VkDevice dev, const VkDescriptorPoolCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorPool *out) {
    wa_load_procs(dev);
    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = bda_get_procs_locked(dev);
    PFN_vkCreateDescriptorPool fn = dp ? dp->CreateDescriptorPool : NULL;
    pthread_mutex_unlock(&g_bdaLock);
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    if (!wa_bda_enabled() || !ci || ci->maxSets == 0 || ci->poolSizeCount == 0 || !ci->pPoolSizes) {
        return fn(dev, ci, a, out);
    }

    /* Cushion STORAGE_BUFFER pool count when pools may hold DSLs with hidden addrBinding(s) */
    bool hasSsbo = false;
    for (uint32_t i = 0; i < ci->poolSizeCount; i++) {
        if (ci->pPoolSizes[i].type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) { hasSsbo = true; break; }
    }
    if (!hasSsbo) return fn(dev, ci, a, out);

    uint32_t extra = ci->maxSets * 4u;
    if (extra < 16u) extra = 16u;
    VkDescriptorPoolSize *ps = (VkDescriptorPoolSize *)malloc(ci->poolSizeCount * sizeof(*ps));
    if (!ps) return fn(dev, ci, a, out);
    memcpy(ps, ci->pPoolSizes, ci->poolSizeCount * sizeof(*ps));
    for (uint32_t i = 0; i < ci->poolSizeCount; i++) {
        if (ps[i].type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
            if (ps[i].descriptorCount <= UINT32_MAX - extra) ps[i].descriptorCount += extra;
            break;
        }
    }
    VkDescriptorPoolCreateInfo local = *ci;
    local.pPoolSizes = ps;
    VkResult r = fn(dev, &local, a, out);
    free(ps);
    if (r != VK_SUCCESS) {
        return fn(dev, ci, a, out);
    }
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL wa_bda_ResetDescriptorPool(
    VkDevice dev, VkDescriptorPool pool, VkDescriptorPoolResetFlags flags) {
    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = bda_get_procs_locked(dev);
    PFN_vkResetDescriptorPool fn = dp ? dp->ResetDescriptorPool : NULL;
    if (__atomic_load_n(&g_bdaDsCount, __ATOMIC_ACQUIRE) > 0 && pool) {
        for (uint32_t b = 0; b < WA_BUCKETS; b++) {
            BdaDsRec **pp = &g_bdaDs[b];
            while (*pp) {
                if ((*pp)->dev == dev && (*pp)->pool == pool) {
                    BdaDsRec *t = *pp; *pp = t->next;
                    __atomic_sub_fetch(&g_bdaDsCount, 1, __ATOMIC_RELEASE);
                    bda_destroy_ds_rec_locked(dp, t);
                } else {
                    pp = &(*pp)->next;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_bdaLock);
    return fn ? fn(dev, pool, flags) : VK_ERROR_INITIALIZATION_FAILED;
}

VKAPI_ATTR void VKAPI_CALL wa_bda_DestroyDescriptorPool(
    VkDevice dev, VkDescriptorPool pool, const VkAllocationCallbacks *a) {
    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = bda_get_procs_locked(dev);
    PFN_vkDestroyDescriptorPool fn = dp ? dp->DestroyDescriptorPool : NULL;
    if (__atomic_load_n(&g_bdaDsCount, __ATOMIC_ACQUIRE) > 0 && pool) {
        for (uint32_t b = 0; b < WA_BUCKETS; b++) {
            BdaDsRec **pp = &g_bdaDs[b];
            while (*pp) {
                if ((*pp)->dev == dev && (*pp)->pool == pool) {
                    BdaDsRec *t = *pp; *pp = t->next;
                    __atomic_sub_fetch(&g_bdaDsCount, 1, __ATOMIC_RELEASE);
                    bda_destroy_ds_rec_locked(dp, t);
                } else {
                    pp = &(*pp)->next;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_bdaLock);
    if (fn) fn(dev, pool, a);
}

VKAPI_ATTR VkResult VKAPI_CALL wa_bda_AllocateDescriptorSets(
    VkDevice dev, const VkDescriptorSetAllocateInfo *ai, VkDescriptorSet *outSets) {
    wa_load_procs(dev);
    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = bda_get_procs_locked(dev);
    PFN_vkAllocateDescriptorSets fn = dp ? dp->AllocateDescriptorSets : NULL;
    pthread_mutex_unlock(&g_bdaLock);
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(dev, ai, outSets);
    if (r != VK_SUCCESS || !ai || !outSets || __atomic_load_n(&g_bdaDslCount, __ATOMIC_ACQUIRE) == 0) {
        return r;
    }

    pthread_mutex_lock(&g_bdaLock);
    dp = bda_get_procs_locked(dev);
    for (uint32_t i = 0; i < ai->descriptorSetCount; i++) {
        BdaDslRec *dr = bda_find_dsl_locked(ai->pSetLayouts[i]);
        if (!dr || !outSets[i]) continue;
        BdaTblSlot *slots = (BdaTblSlot *)calloc(dr->arrCount, sizeof(BdaTblSlot));
        BdaDsRec *dsr = (BdaDsRec *)calloc(1, sizeof(BdaDsRec));
        if (!slots || !dsr) { free(slots); free(dsr); continue; }
        dsr->dev = dev;
        dsr->pool = ai->descriptorPool;
        dsr->ds = outSets[i];
        dsr->slotCount = dr->arrCount;
        dsr->slots = slots;

        uint32_t wCnt = 0;
        VkDescriptorBufferInfo bisStack[8];
        VkWriteDescriptorSet wsStack[8];
        VkDescriptorBufferInfo *bis = (dr->arrCount <= 8) ? bisStack : calloc(dr->arrCount, sizeof(*bis));
        VkWriteDescriptorSet *ws = (dr->arrCount <= 8) ? wsStack : calloc(dr->arrCount, sizeof(*ws));

        for (uint32_t j = 0; j < dr->arrCount; j++) {
            slots[j].binding = dr->arrs[j].binding;
            slots[j].addrBinding = dr->arrs[j].addrBinding;
            slots[j].maxCount = dr->arrs[j].descriptorCount;
            uint32_t initN = slots[j].maxCount < BDA_INITIAL_CAP ? slots[j].maxCount : BDA_INITIAL_CAP;
            if (initN == 0) initN = 1;
            if (bis && ws && bda_alloc_slot_buf_locked(dp, &slots[j], initN)) {
                bis[wCnt] = (VkDescriptorBufferInfo){ slots[j].buf, 0, VK_WHOLE_SIZE };
                ws[wCnt] = (VkWriteDescriptorSet){
                    VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL,
                    outSets[i], slots[j].addrBinding, 0, 1,
                    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bis[wCnt], NULL
                };
                wCnt++;
            }
        }
        if (wCnt > 0 && dp->UpdateDescriptorSets) {
            dp->UpdateDescriptorSets(dev, wCnt, ws, 0, NULL);
        }
        if (bis != bisStack) free(bis);
        if (ws != wsStack) free(ws);

        uint32_t b = wa_bucket((uint64_t)(uintptr_t)outSets[i]);
        dsr->next = g_bdaDs[b];
        g_bdaDs[b] = dsr;
        __atomic_add_fetch(&g_bdaDsCount, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_bdaLock);
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL wa_bda_FreeDescriptorSets(
    VkDevice dev, VkDescriptorPool pool, uint32_t count, const VkDescriptorSet *sets) {
    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = bda_get_procs_locked(dev);
    PFN_vkFreeDescriptorSets fn = dp ? dp->FreeDescriptorSets : NULL;
    if (__atomic_load_n(&g_bdaDsCount, __ATOMIC_ACQUIRE) > 0 && sets) {
        for (uint32_t i = 0; i < count; i++) {
            if (!sets[i]) continue;
            uint32_t b = wa_bucket((uint64_t)(uintptr_t)sets[i]);
            BdaDsRec **pp = &g_bdaDs[b];
            while (*pp) {
                if ((*pp)->ds == sets[i]) {
                    BdaDsRec *t = *pp; *pp = t->next;
                    __atomic_sub_fetch(&g_bdaDsCount, 1, __ATOMIC_RELEASE);
                    bda_destroy_ds_rec_locked(dp, t);
                    break;
                }
                pp = &(*pp)->next;
            }
        }
    }
    pthread_mutex_unlock(&g_bdaLock);
    return fn ? fn(dev, pool, count, sets) : VK_ERROR_INITIALIZATION_FAILED;
}

void wa_bda_on_update_descriptors(VkDevice dev, uint32_t writeCount,
                                  const VkWriteDescriptorSet *pWrites,
                                  uint32_t copyCount, const VkCopyDescriptorSet *pCopies) {
    if (__atomic_load_n(&g_bdaDsCount, __ATOMIC_ACQUIRE) == 0) return;
    bool any = false;
    for (uint32_t i = 0; i < writeCount && !any; i++) {
        if (pWrites[i].descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER &&
            pWrites[i].pBufferInfo && pWrites[i].descriptorCount > 0) any = true;
    }
    if (!any && copyCount == 0) return;

    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = bda_get_procs_locked(dev);
    for (uint32_t i = 0; i < writeCount; i++) {
        const VkWriteDescriptorSet *w = &pWrites[i];
        if (w->descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
            !w->pBufferInfo || w->descriptorCount == 0) continue;
        BdaDsRec *dsr = bda_find_ds_locked(w->dstSet);
        if (!dsr) continue;
        BdaTblSlot *sl = NULL;
        for (uint32_t s = 0; s < dsr->slotCount; s++) {
            if (dsr->slots[s].binding == w->dstBinding) { sl = &dsr->slots[s]; break; }
        }
        if (!sl) continue;
        uint32_t need = w->dstArrayElement + w->descriptorCount;
        if (need > sl->cap) {
            if (bda_alloc_slot_buf_locked(dp, sl, need) && dp->UpdateDescriptorSets) {
                VkDescriptorBufferInfo bi = { sl->buf, 0, VK_WHOLE_SIZE };
                VkWriteDescriptorSet uw = {
                    VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL,
                    dsr->ds, sl->addrBinding, 0, 1,
                    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL
                };
                dp->UpdateDescriptorSets(dev, 1, &uw, 0, NULL);
            }
        }
        if (!sl->mapped) continue;
        for (uint32_t j = 0; j < w->descriptorCount; j++) {
            uint32_t elem = w->dstArrayElement + j;
            if (elem >= sl->cap) break;
            VkBuffer buf = w->pBufferInfo[j].buffer;
            VkDeviceAddress addr = buf ? (bda_lookup_buf_addr(dev, buf) + w->pBufferInfo[j].offset) : 0ULL;
            sl->mapped[elem] = (uint64_t)addr;
        }
    }
    for (uint32_t i = 0; i < copyCount; i++) {
        const VkCopyDescriptorSet *c = &pCopies[i];
        if (c->descriptorCount == 0) continue;
        BdaDsRec *srcD = bda_find_ds_locked(c->srcSet);
        BdaDsRec *dstD = bda_find_ds_locked(c->dstSet);
        if (!srcD || !dstD) continue;
        BdaTblSlot *srcS = NULL, *dstS = NULL;
        for (uint32_t s = 0; s < srcD->slotCount; s++)
            if (srcD->slots[s].binding == c->srcBinding) { srcS = &srcD->slots[s]; break; }
        for (uint32_t s = 0; s < dstD->slotCount; s++)
            if (dstD->slots[s].binding == c->dstBinding) { dstS = &dstD->slots[s]; break; }
        if (!srcS || !dstS || !srcS->mapped) continue;
        uint32_t need = c->dstArrayElement + c->descriptorCount;
        if (need > dstS->cap && bda_alloc_slot_buf_locked(dp, dstS, need) && dp->UpdateDescriptorSets) {
            VkDescriptorBufferInfo bi = { dstS->buf, 0, VK_WHOLE_SIZE };
            VkWriteDescriptorSet uw = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL,
                dstD->ds, dstS->addrBinding, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL
            };
            dp->UpdateDescriptorSets(dev, 1, &uw, 0, NULL);
        }
        if (!dstS->mapped) continue;
        for (uint32_t j = 0; j < c->descriptorCount; j++) {
            uint32_t se = c->srcArrayElement + j, de = c->dstArrayElement + j;
            if (se >= srcS->cap || de >= dstS->cap) break;
            dstS->mapped[de] = srcS->mapped[se];
        }
    }
    pthread_mutex_unlock(&g_bdaLock);
}

void wa_bda_on_destroy_device(VkDevice dev) {
    pthread_mutex_lock(&g_bdaLock);
    BdaDevProcs *dp = NULL;
    for (BdaDevProcs *d = g_bdaDevs; d; d = d->next) {
        if (d->dev == dev) { dp = d; break; }
    }
    for (uint32_t b = 0; b < WA_BUCKETS; b++) {
        BdaDsRec **dsp = &g_bdaDs[b];
        while (*dsp) {
            if ((*dsp)->dev == dev) {
                BdaDsRec *t = *dsp; *dsp = t->next;
                __atomic_sub_fetch(&g_bdaDsCount, 1, __ATOMIC_RELEASE);
                bda_destroy_ds_rec_locked(dp, t);
            } else dsp = &(*dsp)->next;
        }
        BdaPlRec **plp = &g_bdaPls[b];
        while (*plp) {
            if ((*plp)->dev == dev) {
                BdaPlRec *t = *plp; *plp = t->next;
                __atomic_sub_fetch(&g_bdaPlMapCount, 1, __ATOMIC_RELEASE);
                free(t->maps); free(t);
            } else plp = &(*plp)->next;
        }
        BdaDslRec **dlp = &g_bdaDsls[b];
        while (*dlp) {
            if ((*dlp)->dev == dev) {
                BdaDslRec *t = *dlp; *dlp = t->next;
                __atomic_sub_fetch(&g_bdaDslCount, 1, __ATOMIC_RELEASE);
                free(t->arrs); free(t);
            } else dlp = &(*dlp)->next;
        }
    }
    BdaDevProcs **dpp = &g_bdaDevs;
    while (*dpp) {
        if ((*dpp)->dev == dev) { BdaDevProcs *t = *dpp; *dpp = t->next; free(t); break; }
        dpp = &(*dpp)->next;
    }
    pthread_mutex_unlock(&g_bdaLock);
}
