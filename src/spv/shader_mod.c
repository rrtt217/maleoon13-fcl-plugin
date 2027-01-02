#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <vulkan/vulkan.h>

#include "m13_common.h"
#include "shader_mod.h"
#include "spv_ac_merge.h"
#include "spv_struct_split.h"
#include "spv_sudot_fix.h"
#include "spv_ssbo_atomic_bda.h"
#include "wa/wa_bda_table.h"
#include "push_desc_emul.h"
#include "hvgr_workarounds.h"

/* =========================================================================
 * Shader module SPIR-V rewrite pipeline (Pass 0..3) & compute failure dump
 * ========================================================================= */

static PFN_vkCreateShaderModule real_CreateShaderModule;
static PFN_vkDestroyShaderModule real_DestroyShaderModule;
static PFN_vkCreateComputePipelines real_CreateComputePipelines;

void smod_init_dev_funcs(VkDevice dev) {
    if (!dev || real_CreateShaderModule) return;
    real_CreateShaderModule = (PFN_vkCreateShaderModule)m13_real_dev_proc(dev, "vkCreateShaderModule");
    real_DestroyShaderModule = (PFN_vkDestroyShaderModule)m13_real_dev_proc(dev, "vkDestroyShaderModule");
    real_CreateComputePipelines = (PFN_vkCreateComputePipelines)m13_real_dev_proc(dev, "vkCreateComputePipelines");
}

#define SMOD_MAX_BDA_MAPS 16u

typedef struct BdaModVariant {
    uint32_t mapCount;
    M13BdaBindingMap maps[SMOD_MAX_BDA_MAPS];
    VkShaderModule mod;
    struct BdaModVariant *next;
} BdaModVariant;

typedef struct ModRec {
    VkDevice dev;
    VkShaderModule mod;
    uint32_t *code;
    size_t bytes;
    bool hasSsboArrAtomic;
    BdaModVariant *bdaVars;
    struct ModRec *next;
} ModRec;

static ModRec *g_mods = NULL;
static pthread_mutex_t g_modLock = PTHREAD_MUTEX_INITIALIZER;
static volatile uint32_t g_bdaModCount = 0;

static bool spv_has_compute_entry(const uint32_t *code, size_t bytes) {
    if (!code || bytes < 20 || (bytes & 3) != 0) return false;
    if (code[0] != 0x07230203u) return false;
    uint32_t nW = (uint32_t)(bytes / 4);
    for (uint32_t i = 5; i < nW; ) {
        uint32_t h = code[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (wc == 0 || i + wc > nW) break;
        if (op == 15 && wc >= 2) { /* OpEntryPoint: word+1 is ExecutionModel (5 == GLCompute) */
            if (code[i + 1] == 5u) return true;
        } else if (op == 54) { /* OpFunction: entry points always precede function bodies */
            break;
        }
        i += wc;
    }
    return false;
}

static void free_bda_vars(VkDevice dev, BdaModVariant *v, bool defer) {
    while (v) {
        BdaModVariant *nx = v->next;
        if (v->mod) {
            if (!defer || !wa_defer_destroy_shader_module(dev, v->mod)) {
                if (real_DestroyShaderModule) real_DestroyShaderModule(dev, v->mod, NULL);
            }
        }
        free(v);
        v = nx;
    }
}

void smod_on_destroy_device(VkDevice dev) {
    pthread_mutex_lock(&g_modLock);
    ModRec **pp = &g_mods;
    while (*pp) {
        if ((*pp)->dev == dev) {
            ModRec *t = *pp; *pp = t->next;
            if (t->hasSsboArrAtomic) __atomic_sub_fetch(&g_bdaModCount, 1, __ATOMIC_RELEASE);
            free_bda_vars(dev, t->bdaVars, false);
            free(t->code); free(t);
        } else pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_modLock);
}

/* Pass 0: Per SPIR-V / Vulkan 1.3 spec, BuiltIn WorkgroupSize takes precedence over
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

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateShaderModule(
    VkDevice dev, const VkShaderModuleCreateInfo *ci,
    const VkAllocationCallbacks *a, VkShaderModule *out) {
    m13_init_all_dev_funcs(dev);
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

        /* Pass 0: strip LocalSizeId overridden by BuiltIn WorkgroupSize */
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

        /* Pass 1: flatten chained OpAccessChain / OpInBoundsAccessChain */
        if (!g_spvAcMergeDisable) {
            uint32_t *mergedCode = NULL;
            size_t mergedSize = 0;
            if (m13_spv_combine_access_chains(curCode, curSize, &mergedCode, &mergedSize)) {
                free(patchedCode);
                patchedCode = mergedCode;
                patchedSize = mergedSize;
                curCode = mergedCode;
                curSize = mergedSize;
                m13_inc_stat(M13_STAT_SPV_AC);
            }
        }

        /* Pass 2: split >256-member Block/BufferBlock structs */
        if (!g_spvSplitDisable) {
            uint32_t *splitCode = NULL;
            size_t splitSize = 0;
            if (m13_spv_split_large_structs(curCode, curSize, &splitCode, &splitSize)) {
                free(patchedCode);
                patchedCode = splitCode;
                patchedSize = splitSize;
                curCode = splitCode;
                curSize = splitSize;
                m13_inc_stat(M13_STAT_SPV_SPLIT);
            }
        }

        /* Pass 3: lower v{2,3,4}i16 -> i32 OpSUDot / OpSUDotAccSat */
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
    /* Cache SPIR-V for compute shaders (failure dump) and any shader stage containing
     * OpAtomic* on a StorageBuffer/Uniform descriptor array (lazy pipeline-time BDA rewrite). */
    if (r == VK_SUCCESS && out && *out && useCi && useCi->pCode && useCi->codeSize > 0) {
        bool isComp = spv_has_compute_entry(useCi->pCode, useCi->codeSize);
        bool hasBda = wa_bda_enabled() && m13_spv_has_ssbo_array_atomic(useCi->pCode, useCi->codeSize);
        if (isComp || hasBda) {
            ModRec *m = (ModRec *)calloc(1, sizeof(ModRec));
            if (m) {
                m->dev = dev;
                m->mod = *out;
                m->bytes = useCi->codeSize;
                m->hasSsboArrAtomic = hasBda;
                m->code = (uint32_t *)malloc(useCi->codeSize);
                if (m->code) {
                    memcpy(m->code, useCi->pCode, useCi->codeSize);
                    pthread_mutex_lock(&g_modLock);
                    m->next = g_mods;
                    g_mods = m;
                    if (hasBda) __atomic_add_fetch(&g_bdaModCount, 1, __ATOMIC_RELEASE);
                    pthread_mutex_unlock(&g_modLock);
                } else {
                    free(m);
                }
            }
        }
    }
    free(patchedCode);
    return r;
}

bool smod_maybe_rewrite_stage_bda(VkDevice dev, VkPipelineLayout layout,
                                  VkPipelineShaderStageCreateInfo *ioStage) {
    if (!ioStage || !ioStage->module || !layout) return false;
    if (!wa_bda_enabled()) return false;
    if (__atomic_load_n(&g_bdaModCount, __ATOMIC_ACQUIRE) == 0) return false;
    if (!wa_bda_pl_has_maps(layout)) return false;

    smod_init_dev_funcs(dev);
    M13BdaBindingMap maps[SMOD_MAX_BDA_MAPS];
    uint32_t mapCount = wa_bda_get_pl_maps(layout, maps, SMOD_MAX_BDA_MAPS);
    if (mapCount == 0) return false;

    uint32_t *srcCode = NULL;
    size_t srcBytes = 0;
    pthread_mutex_lock(&g_modLock);
    ModRec *found = NULL;
    for (ModRec *m = g_mods; m; m = m->next) {
        if (m->mod == ioStage->module) { found = m; break; }
    }
    if (!found || !found->hasSsboArrAtomic || !found->code || !found->bytes) {
        pthread_mutex_unlock(&g_modLock);
        return false;
    }
    for (BdaModVariant *v = found->bdaVars; v; v = v->next) {
        if (v->mapCount == mapCount && memcmp(v->maps, maps, mapCount * sizeof(maps[0])) == 0) {
            ioStage->module = v->mod;
            pthread_mutex_unlock(&g_modLock);
            return true;
        }
    }
    srcBytes = found->bytes;
    srcCode = (uint32_t *)malloc(srcBytes);
    if (srcCode) memcpy(srcCode, found->code, srcBytes);
    pthread_mutex_unlock(&g_modLock);

    if (!srcCode) return false;
    uint32_t *newCode = NULL;
    size_t newBytes = 0;
    bool didRewrite = m13_spv_rewrite_ssbo_array_atomic_bda(srcCode, srcBytes, maps, mapCount, &newCode, &newBytes);
    free(srcCode);
    if (!didRewrite || !newCode) return false;

    VkShaderModuleCreateInfo smci = {
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, newBytes, newCode
    };
    VkShaderModule newMod = VK_NULL_HANDLE;
    VkResult r = real_CreateShaderModule ? real_CreateShaderModule(dev, &smci, NULL, &newMod) : VK_ERROR_INITIALIZATION_FAILED;
    free(newCode);
    if (r != VK_SUCCESS || !newMod) return false;

    BdaModVariant *nv = (BdaModVariant *)calloc(1, sizeof(BdaModVariant));
    bool stored = false;
    pthread_mutex_lock(&g_modLock);
    for (ModRec *m = g_mods; m; m = m->next) {
        if (m->mod == ioStage->module) {
            if (nv) {
                nv->mapCount = mapCount;
                memcpy(nv->maps, maps, mapCount * sizeof(maps[0]));
                nv->mod = newMod;
                nv->next = m->bdaVars;
                m->bdaVars = nv;
                stored = true;
            }
            break;
        }
    }
    pthread_mutex_unlock(&g_modLock);
    if (!stored) {
        free(nv);
        if (real_DestroyShaderModule) real_DestroyShaderModule(dev, newMod, NULL);
        return false;
    }
    ioStage->module = newMod;
    m13_inc_stat(M13_STAT_BDA_FIX);
    return true;
}

VKAPI_ATTR void VKAPI_CALL m13_DestroyShaderModule(
    VkDevice dev, VkShaderModule mod, const VkAllocationCallbacks *a) {
    BdaModVariant *deadVars = NULL;
    pthread_mutex_lock(&g_modLock);
    ModRec **pp = &g_mods;
    while (*pp) {
        if ((*pp)->mod == mod) {
            ModRec *t = *pp; *pp = t->next;
            if (t->hasSsboArrAtomic) __atomic_sub_fetch(&g_bdaModCount, 1, __ATOMIC_RELEASE);
            deadVars = t->bdaVars;
            free(t->code); free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_modLock);
    bool deferred = (mod && wa_defer_destroy_shader_module(dev, mod));
    if (deadVars) free_bda_vars(dev, deadVars, deferred);
    if (deferred) return;
    if (real_DestroyShaderModule) real_DestroyShaderModule(dev, mod, a);
}

static void dump_failed_compute(VkDevice dev, const VkComputePipelineCreateInfo *ci, VkResult r) {
    (void)dev;
    int seq = (int)__sync_add_and_fetch(&g_m13_stats[M13_STAT_DUMP_SEQ], 1);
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

    uint32_t *code = NULL;
    size_t bytes = 0;
    pthread_mutex_lock(&g_modLock);
    for (ModRec *m = g_mods; m; m = m->next) {
        if (m->mod == ci->stage.module && m->code && m->bytes > 0) {
            bytes = m->bytes;
            code = (uint32_t *)malloc(bytes);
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
        uint32_t nW = (uint32_t)(bytes / 4);
        for (uint32_t i = 5; i < nW; ) {
            uint32_t h = code[i];
            uint32_t wc = h >> 16, op = h & 0xffffu;
            if (wc == 0 || i + wc > nW) break;
            if (op == 15 && wc >= 4) { /* OpEntryPoint */
                const char *s = (const char *)&code[i + 3];
                strncpy(entry, s, sizeof(entry) - 1);
                entry[sizeof(entry) - 1] = 0;
            } else if (op == 17 && wc >= 2) { /* OpCapability */
                uint32_t v = code[i + 1]; bool dup = false;
                for (int k = 0; k < nCap; k++) if (caps[k] == v) dup = true;
                if (!dup && nCap < 128) caps[nCap++] = v;
            } else if (op == 25 && wc >= 9) { /* OpTypeImage */
                uint32_t fmt = code[i + 8]; bool dup = false;
                for (int k = 0; k < nIF; k++) if (imgFmts[k] == fmt) dup = true;
                if (!dup && nIF < 64) imgFmts[nIF++] = fmt;
                uint32_t dm = code[i + 3]; bool d2 = false;
                for (int k = 0; k < nID; k++) if (imgDims[k] == dm) d2 = true;
                if (!d2 && nID < 16) imgDims[nID++] = dm;
            } else if (op == 21 && wc >= 3) { /* OpTypeInt */
                uint32_t bw = code[i + 2]; bool dup = false;
                for (int k = 0; k < nIW; k++) if (intWidths[k] == bw) dup = true;
                if (!dup && nIW < 16) intWidths[nIW++] = bw;
            } else if (op == 22 && wc >= 3) { /* OpTypeFloat */
                uint32_t bw = code[i + 2]; bool dup = false;
                for (int k = 0; k < nFW; k++) if (fltWidths[k] == bw) dup = true;
                if (!dup && nFW < 16) fltWidths[nFW++] = bw;
            }
            i += wc;
        }
    }
    free(code);

    if (tf >= 0) {
        char buf[2048];
        #define APPEND(...) do { int n = snprintf(buf, sizeof(buf), __VA_ARGS__); if (n > 0) (void)write(tf, buf, (size_t)n); } while (0)
        APPEND("result=%d\nflags=0x%x\nstage=0x%x\nrequestedEntry=%s\nspvEntry=%s\nbytes=%zu\n",
               r, ci->flags, ci->stage.stage, ci->stage.pName ? ci->stage.pName : "?", entry, bytes);
        APPEND("capabilities(%d):", nCap);
        for (int k = 0; k < nCap; k++) APPEND(" %u", caps[k]);
        APPEND("\nimageFormats(%d):", nIF);
        for (int k = 0; k < nIF; k++) APPEND(" %u", imgFmts[k]);
        APPEND("\nimageDims:"); for (int k = 0; k < nID; k++) APPEND(" %u", imgDims[k]);
        APPEND("\nintBitWidths:"); for (int k = 0; k < nIW; k++) APPEND(" %u", intWidths[k]);
        APPEND("\nfloatBitWidths:"); for (int k = 0; k < nFW; k++) APPEND(" %u", fltWidths[k]);
        APPEND("\n");
        push_dump_layout_info(tf, ci->layout);
        if (ci->stage.pSpecializationInfo) {
            const VkSpecializationInfo *si = ci->stage.pSpecializationInfo;
            APPEND("\nspecDataSize=%zu mapEntryCount=%u\n", (size_t)si->dataSize, si->mapEntryCount);
            for (uint32_t m = 0; m < si->mapEntryCount && m < 256; m++) {
                APPEND("  spec id=%u offset=%u size=%zu\n",
                       si->pMapEntries[m].constantID, si->pMapEntries[m].offset, (size_t)si->pMapEntries[m].size);
            }
            if (si->pData && si->dataSize > 0) {
                int sf = open(specPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (sf >= 0) { ssize_t w = write(sf, si->pData, si->dataSize); (void)w; close(sf); }
            }
        } else {
            APPEND("\nspecDataSize=0 mapEntryCount=0\n");
        }
        #undef APPEND
        close(tf);
    }
    char msg[400];
    int n = snprintf(msg, sizeof(msg), "[m13-dump] compute pipeline failed r=%d dumped %s (bytes=%zu entry=%s)\n",
                     r, spvPath, bytes, entry);
    if (n > 0) (void)write(2, msg, (size_t)n);
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateComputePipelines(
    VkDevice dev, VkPipelineCache cache, uint32_t n,
    const VkComputePipelineCreateInfo *cis, const VkAllocationCallbacks *a, VkPipeline *out) {
    m13_init_all_dev_funcs(dev);
    if (!cis || !n || !out) return real_CreateComputePipelines(dev, cache, n, cis, a, out);

    /* Apply lazy pipeline-time BDA rewrite for SSBO descriptor-array OpAtomic* */
    VkComputePipelineCreateInfo *rwCis = NULL;
    const VkComputePipelineCreateInfo *useCis = cis;
    if (__atomic_load_n(&g_bdaModCount, __ATOMIC_ACQUIRE) > 0) {
        for (uint32_t i = 0; i < n; i++) {
            VkPipelineShaderStageCreateInfo st = cis[i].stage;
            if (smod_maybe_rewrite_stage_bda(dev, cis[i].layout, &st)) {
                if (!rwCis) {
                    rwCis = (VkComputePipelineCreateInfo *)malloc(sizeof(*rwCis) * n);
                    if (!rwCis) break;
                    memcpy(rwCis, cis, sizeof(*rwCis) * n);
                }
                rwCis[i].stage = st;
            }
        }
        if (rwCis) useCis = rwCis;
    }

    /* Fast path: let vendor driver compile the entire batch in parallel.
     * Positive VkResult (e.g. VK_PIPELINE_COMPILE_REQUIRED) is not an error. */
    VkResult br = real_CreateComputePipelines(dev, cache, n, useCis, a, out);
    if (br >= VK_SUCCESS) { free(rwCis); return br; }

    if (n == 1) {
        out[0] = VK_NULL_HANDLE;
        dump_failed_compute(dev, &cis[0], br);
        free(rwCis);
        return br;
    }

    VkResult firstErr = br;
    for (uint32_t i = 0; i < n; i++) {
        if (out[i] != VK_NULL_HANDLE) continue;
        VkPipeline one = VK_NULL_HANDLE;
        VkResult r = real_CreateComputePipelines(dev, cache, 1, &useCis[i], a, &one);
        if (r == VK_SUCCESS) {
            out[i] = one;
        } else {
            out[i] = VK_NULL_HANDLE;
            if (firstErr == VK_SUCCESS) firstErr = r;
            dump_failed_compute(dev, &cis[i], r);
        }
    }
    free(rwCis);
    return firstErr;
}
