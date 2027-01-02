#include "spv_sudot_fix.h"

#include <stdlib.h>
#include <string.h>

#define SPV_MAGIC               0x07230203u
#define SPV_OP_TYPE_BOOL        20u
#define SPV_OP_TYPE_INT         21u
#define SPV_OP_TYPE_VECTOR      23u
#define SPV_OP_CONSTANT         43u
#define SPV_OP_FUNCTION         54u
#define SPV_OP_COMPOSITE_EXT    81u
#define SPV_OP_SCONVERT         114u
#define SPV_OP_IADD             128u
#define SPV_OP_IMUL             132u
#define SPV_OP_SELECT           169u
#define SPV_OP_IEQUAL           170u
#define SPV_OP_ULESS_THAN       176u
#define SPV_OP_SGE              175u
#define SPV_OP_SHR_ARITH        195u
#define SPV_OP_SHL              196u
#define SPV_OP_BITWISE_AND      199u
#define SPV_OP_SUDOT            4452u
#define SPV_OP_SUDOT_ACCSAT     4455u

static inline uint32_t spv_hdr(uint32_t wc, uint32_t op) {
    return (wc << 16) | (op & 0xffffu);
}

typedef struct {
    uint8_t kind;      /* 0=other, 1=bool, 2=int, 3=vec */
    uint8_t width;     /* for int */
    uint8_t compCount; /* for vec */
    uint32_t compType; /* for vec */
} SpvTypeInfo;

typedef struct {
    uint32_t *data;
    size_t len;
    size_t cap;
    bool oom;
} SpvBuf;

static void sb_push(SpvBuf *b, uint32_t w) {
    if (b->oom) return;
    if (b->len >= b->cap) {
        size_t ncap = b->cap ? b->cap * 2u : 256u;
        uint32_t *nd = (uint32_t *)realloc(b->data, ncap * sizeof(uint32_t));
        if (!nd) { b->oom = true; return; }
        b->data = nd;
        b->cap = ncap;
    }
    b->data[b->len++] = w;
}

static void sb_append(SpvBuf *b, const uint32_t *src, size_t n) {
    if (b->oom || n == 0) return;
    if (b->len + n > b->cap) {
        size_t ncap = b->cap ? b->cap * 2u : 256u;
        while (ncap < b->len + n) ncap *= 2u;
        uint32_t *nd = (uint32_t *)realloc(b->data, ncap * sizeof(uint32_t));
        if (!nd) { b->oom = true; return; }
        b->data = nd;
        b->cap = ncap;
    }
    memcpy(b->data + b->len, src, n * sizeof(uint32_t));
    b->len += n;
}

static bool spv_op_cannot_be_typed_value(uint32_t op) {
    /* Non-value opcodes whose word[1] may coincidentally be a type ID (e.g. OpDecorate) */
    switch (op) {
        case 0u:   /* OpNop */
        case 1u:   /* OpSourceContinued */
        case 2u:   /* OpSource */
        case 3u:   /* OpSourceExtension */
        case 4u:   /* OpName */
        case 5u:   /* OpMemberName */
        case 6u:   /* OpString */
        case 7u:   /* OpLine */
        case 10u:  /* OpExtension */
        case 11u:  /* OpExtInstImport */
        case 14u:  /* OpMemoryModel */
        case 15u:  /* OpEntryPoint */
        case 16u:  /* OpExecutionMode */
        case 17u:  /* OpCapability */
        case 19u:  /* OpTypeVoid */
        case 20u:  /* OpTypeBool */
        case 21u:  /* OpTypeInt */
        case 22u:  /* OpTypeFloat */
        case 23u:  /* OpTypeVector */
        case 24u:  /* OpTypeMatrix */
        case 25u:  /* OpTypeImage */
        case 26u:  /* OpTypeSampler */
        case 27u:  /* OpTypeSampledImage */
        case 28u:  /* OpTypeArray */
        case 29u:  /* OpTypeRuntimeArray */
        case 30u:  /* OpTypeStruct */
        case 31u:  /* OpTypeOpaque */
        case 32u:  /* OpTypePointer */
        case 33u:  /* OpTypeFunction */
        case 39u:  /* OpTypeForwardPointer */
        case 54u:  /* OpFunction */
        case 56u:  /* OpFunctionEnd */
        case 62u:  /* OpStore */
        case 63u:  /* OpCopyMemory */
        case 64u:  /* OpCopyMemorySized */
        case 71u:  /* OpDecorate */
        case 72u:  /* OpMemberDecorate */
        case 73u:  /* OpDecorationGroup */
        case 74u:  /* OpGroupDecorate */
        case 75u:  /* OpGroupMemberDecorate */
        case 99u:  /* OpImageWrite */
        case 224u: /* OpControlBarrier */
        case 225u: /* OpMemoryBarrier */
        case 228u: /* OpAtomicStore */
        case 246u: /* OpLoopMerge */
        case 247u: /* OpSelectionMerge */
        case 248u: /* OpLabel */
        case 249u: /* OpBranch */
        case 250u: /* OpBranchConditional */
        case 251u: /* OpSwitch */
        case 252u: /* OpKill */
        case 253u: /* OpReturn */
        case 254u: /* OpReturnValue */
        case 255u: /* OpUnreachable */
        case 317u: /* OpNoLine */
        case 331u: /* OpExecutionModeId */
        case 332u: /* OpDecorateId */
        case 5347u: /* OpDemoteToHelperInvocation */
        case 4416u: /* OpTerminateInvocation */
            return true;
        default:
            return false;
    }
}

typedef struct {
    uint32_t resType;
    bool needSat;
    uint32_t c16;
    uint32_t c31;
    uint32_t cZero;
    uint32_t cOne;
    uint32_t cMax;
    uint32_t cMin;
} ResTypeConsts;

static ResTypeConsts *find_or_add_rtc(ResTypeConsts *arr, uint32_t *cnt, uint32_t maxCnt, uint32_t resType) {
    for (uint32_t i = 0; i < *cnt; i++) {
        if (arr[i].resType == resType) return &arr[i];
    }
    if (*cnt >= maxCnt) return NULL;
    ResTypeConsts *r = &arr[(*cnt)++];
    memset(r, 0, sizeof(*r));
    r->resType = resType;
    return r;
}

static bool is_sudot_i16_match(const uint32_t *ins, uint32_t wc, uint32_t op,
                               uint32_t bound, const SpvTypeInfo *types, const uint32_t *idType,
                               uint32_t *outCompCount, uint32_t *outE1Type, uint32_t *outE2Type) {
    bool isSat = (op == SPV_OP_SUDOT_ACCSAT);
    if (!isSat && op != SPV_OP_SUDOT) return false;
    /* Packed 4x8Bit forms carry an extra PackedVectorFormat operand (wc==6 for SUDot, wc==7 for AccSat).
     * Vector forms have wc==5 for OpSUDot and wc==6 for OpSUDotAccSat. */
    if ((!isSat && wc != 5u) || (isSat && wc != 6u)) return false;
    uint32_t resType = ins[1], v1 = ins[3], v2 = ins[4];
    if (resType >= bound || v1 >= bound || v2 >= bound) return false;
    if (types[resType].kind != 2u || types[resType].width != 32u) return false;
    uint32_t t1 = idType[v1], t2 = idType[v2];
    if (t1 >= bound || t2 >= bound) return false;
    if (types[t1].kind != 3u || types[t2].kind != 3u) return false;
    uint32_t n = types[t1].compCount;
    if (n != types[t2].compCount || n < 2u || n > 4u) return false;
    uint32_t e1 = types[t1].compType, e2 = types[t2].compType;
    if (e1 >= bound || e2 >= bound) return false;
    if (types[e1].kind != 2u || types[e1].width != 16u) return false;
    if (types[e2].kind != 2u || types[e2].width != 16u) return false;
    if (outCompCount) *outCompCount = n;
    if (outE1Type) *outE1Type = e1;
    if (outE2Type) *outE2Type = e2;
    return true;
}

bool m13_spv_lower_sudot_i16(const uint32_t *words, size_t size_bytes,
                             uint32_t **out_words, size_t *out_size_bytes) {
    if (!words || !out_words || !out_size_bytes) return false;
    if (size_bytes < 20u || (size_bytes & 3u) != 0) return false;
    if (words[0] != SPV_MAGIC) return false;

    uint32_t nW = (uint32_t)(size_bytes / 4u);
    uint32_t bound = words[3];
    if (bound == 0 || bound > (1u << 24)) return false;

    /* Fast path: scan for OpSUDot / OpSUDotAccSat with zero allocations */
    bool hasAnySudot = false;
    for (uint32_t i = 5u; i < nW; ) {
        uint32_t h = words[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (wc == 0 || i + wc > nW) return false;
        if (op == SPV_OP_SUDOT || op == SPV_OP_SUDOT_ACCSAT) {
            hasAnySudot = true;
            break;
        }
        i += wc;
    }
    if (!hasAnySudot) return false;

    SpvTypeInfo *types = (SpvTypeInfo *)calloc(bound, sizeof(SpvTypeInfo));
    uint32_t *idType = (uint32_t *)calloc(bound, sizeof(uint32_t));
    if (!types || !idType) {
        free(types);
        free(idType);
        return false;
    }

    uint32_t boolTypeId = 0;
    for (uint32_t i = 5u; i < nW; ) {
        uint32_t h = words[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (wc == 0 || i + wc > nW) { free(types); free(idType); return false; }
        if (op == SPV_OP_TYPE_BOOL && wc == 2u) {
            uint32_t id = words[i + 1];
            if (id < bound) { types[id].kind = 1u; if (!boolTypeId) boolTypeId = id; }
        } else if (op == SPV_OP_TYPE_INT && wc >= 4u) {
            uint32_t id = words[i + 1];
            if (id < bound) { types[id].kind = 2u; types[id].width = (uint8_t)words[i + 2]; }
        } else if (op == SPV_OP_TYPE_VECTOR && wc == 4u) {
            uint32_t id = words[i + 1];
            if (id < bound) {
                types[id].kind = 3u;
                types[id].compType = words[i + 2];
                types[id].compCount = (uint8_t)words[i + 3];
            }
        } else if (!spv_op_cannot_be_typed_value(op) && wc >= 3u) {
            uint32_t rt = words[i + 1], rid = words[i + 2];
            if (rt < bound && rid < bound && types[rt].kind != 0u) {
                idType[rid] = rt;
            }
        }
        i += wc;
    }

    ResTypeConsts rtcs[8];
    uint32_t rtcCount = 0;
    bool needAnyBool = false;
    uint32_t matchCount = 0;
    for (uint32_t i = 5u; i < nW; ) {
        uint32_t h = words[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;
        if (is_sudot_i16_match(words + i, wc, op, bound, types, idType, NULL, NULL, NULL)) {
            ResTypeConsts *rc = find_or_add_rtc(rtcs, &rtcCount, 8u, words[i + 1]);
            if (!rc) { free(types); free(idType); return false; }
            if (op == SPV_OP_SUDOT_ACCSAT) {
                rc->needSat = true;
                needAnyBool = true;
            }
            matchCount++;
        }
        i += wc;
    }
    if (matchCount == 0) {
        free(types);
        free(idType);
        return false;
    }

    uint32_t nextId = bound;
    bool emitBoolType = false;
    if (needAnyBool && boolTypeId == 0) {
        boolTypeId = nextId++;
        emitBoolType = true;
    }
    for (uint32_t r = 0; r < rtcCount; r++) {
        rtcs[r].c16 = nextId++;
        rtcs[r].c31 = nextId++;
        if (rtcs[r].needSat) {
            rtcs[r].cZero = nextId++;
            rtcs[r].cOne  = nextId++;
            rtcs[r].cMax  = nextId++;
            rtcs[r].cMin  = nextId++;
        }
    }

    SpvBuf out = { NULL, 0, 0, false };
    sb_append(&out, words, 5u);

    bool insertedDecls = false;
    for (uint32_t i = 5u; i < nW && !out.oom; ) {
        uint32_t h = words[i];
        uint32_t wc = h >> 16, op = h & 0xffffu;

        if (!insertedDecls && op == SPV_OP_FUNCTION) {
            insertedDecls = true;
            if (emitBoolType) {
                sb_push(&out, spv_hdr(2u, SPV_OP_TYPE_BOOL));
                sb_push(&out, boolTypeId);
            }
            for (uint32_t r = 0; r < rtcCount; r++) {
                uint32_t rt = rtcs[r].resType;
                sb_push(&out, spv_hdr(4u, SPV_OP_CONSTANT)); sb_push(&out, rt); sb_push(&out, rtcs[r].c16); sb_push(&out, 16u);
                sb_push(&out, spv_hdr(4u, SPV_OP_CONSTANT)); sb_push(&out, rt); sb_push(&out, rtcs[r].c31); sb_push(&out, 31u);
                if (rtcs[r].needSat) {
                    sb_push(&out, spv_hdr(4u, SPV_OP_CONSTANT)); sb_push(&out, rt); sb_push(&out, rtcs[r].cZero); sb_push(&out, 0u);
                    sb_push(&out, spv_hdr(4u, SPV_OP_CONSTANT)); sb_push(&out, rt); sb_push(&out, rtcs[r].cOne);  sb_push(&out, 1u);
                    sb_push(&out, spv_hdr(4u, SPV_OP_CONSTANT)); sb_push(&out, rt); sb_push(&out, rtcs[r].cMax);  sb_push(&out, 0x7fffffffu);
                    sb_push(&out, spv_hdr(4u, SPV_OP_CONSTANT)); sb_push(&out, rt); sb_push(&out, rtcs[r].cMin);  sb_push(&out, 0x80000000u);
                }
            }
        }

        uint32_t compCount = 0, e1Type = 0, e2Type = 0;
        if (is_sudot_i16_match(words + i, wc, op, bound, types, idType, &compCount, &e1Type, &e2Type)) {
            uint32_t resType = words[i + 1];
            uint32_t resId   = words[i + 2];
            uint32_t v1      = words[i + 3];
            uint32_t v2      = words[i + 4];
            ResTypeConsts *rc = find_or_add_rtc(rtcs, &rtcCount, 8u, resType);

            uint32_t prods[4] = {0};
            for (uint32_t k = 0; k < compCount; k++) {
                /*
                 * BiSheng LLVM ISel miscompiles mul(sext(i16), zext(i16)) into signed*signed SMUL16.
                 * Compute exact sext(v1[k]) * zext(v2[k]) using only signed*signed multiply + shift:
                 *   zext(b) = sext(b) + ((sext(b) < 0) ? 65536 : 0)
                 *   sext(a) * zext(b) = sext(a) * sext(b) + ((sext(a) & (sext(b) >>a 31)) << 16)
                 * Since sext(a)*zext(b) in [-2147450880, +2147385345] fits strictly in signed i32,
                 * the 32-bit two's-complement sum is bit-exact for all (a, b).
                 */
                uint32_t e1    = nextId++;
                uint32_t e2    = nextId++;
                uint32_t raw1  = nextId++;
                uint32_t raw2  = nextId++;
                uint32_t sh1   = nextId++;
                uint32_t s1    = nextId++;
                uint32_t sh2   = nextId++;
                uint32_t s2    = nextId++;
                uint32_t pss   = nextId++;
                uint32_t sign2 = nextId++;
                uint32_t ms1   = nextId++;
                uint32_t corr  = nextId++;
                uint32_t pk    = nextId++;

                sb_push(&out, spv_hdr(5u, SPV_OP_COMPOSITE_EXT)); sb_push(&out, e1Type);  sb_push(&out, e1);    sb_push(&out, v1);    sb_push(&out, k);
                sb_push(&out, spv_hdr(5u, SPV_OP_COMPOSITE_EXT)); sb_push(&out, e2Type);  sb_push(&out, e2);    sb_push(&out, v2);    sb_push(&out, k);
                sb_push(&out, spv_hdr(4u, SPV_OP_SCONVERT));      sb_push(&out, resType); sb_push(&out, raw1);  sb_push(&out, e1);
                sb_push(&out, spv_hdr(4u, SPV_OP_SCONVERT));      sb_push(&out, resType); sb_push(&out, raw2);  sb_push(&out, e2);
                sb_push(&out, spv_hdr(5u, SPV_OP_SHL));           sb_push(&out, resType); sb_push(&out, sh1);   sb_push(&out, raw1);  sb_push(&out, rc->c16);
                sb_push(&out, spv_hdr(5u, SPV_OP_SHR_ARITH));     sb_push(&out, resType); sb_push(&out, s1);    sb_push(&out, sh1);   sb_push(&out, rc->c16);
                sb_push(&out, spv_hdr(5u, SPV_OP_SHL));           sb_push(&out, resType); sb_push(&out, sh2);   sb_push(&out, raw2);  sb_push(&out, rc->c16);
                sb_push(&out, spv_hdr(5u, SPV_OP_SHR_ARITH));     sb_push(&out, resType); sb_push(&out, s2);    sb_push(&out, sh2);   sb_push(&out, rc->c16);
                sb_push(&out, spv_hdr(5u, SPV_OP_IMUL));          sb_push(&out, resType); sb_push(&out, pss);   sb_push(&out, s1);    sb_push(&out, s2);
                sb_push(&out, spv_hdr(5u, SPV_OP_SHR_ARITH));     sb_push(&out, resType); sb_push(&out, sign2); sb_push(&out, s2);    sb_push(&out, rc->c31);
                sb_push(&out, spv_hdr(5u, SPV_OP_BITWISE_AND));   sb_push(&out, resType); sb_push(&out, ms1);   sb_push(&out, s1);    sb_push(&out, sign2);
                sb_push(&out, spv_hdr(5u, SPV_OP_SHL));           sb_push(&out, resType); sb_push(&out, corr);  sb_push(&out, ms1);   sb_push(&out, rc->c16);
                sb_push(&out, spv_hdr(5u, SPV_OP_IADD));          sb_push(&out, resType); sb_push(&out, pk);    sb_push(&out, pss);   sb_push(&out, corr);
                prods[k] = pk;
            }

            if (op == SPV_OP_SUDOT) {
                uint32_t cur = prods[0];
                for (uint32_t k = 1u; k < compCount; k++) {
                    uint32_t dst = (k == compCount - 1u) ? resId : nextId++;
                    sb_push(&out, spv_hdr(5u, SPV_OP_IADD)); sb_push(&out, resType); sb_push(&out, dst); sb_push(&out, cur); sb_push(&out, prods[k]);
                    cur = dst;
                }
            } else {
                uint32_t acc = words[i + 5];
                uint32_t lo = acc;
                uint32_t hi = nextId++;
                sb_push(&out, spv_hdr(5u, SPV_OP_SHR_ARITH)); sb_push(&out, resType); sb_push(&out, hi); sb_push(&out, acc); sb_push(&out, rc->c31);

                for (uint32_t k = 0; k < compCount; k++) {
                    uint32_t phi = nextId++;
                    uint32_t nlo = nextId++;
                    uint32_t ovf = nextId++;
                    uint32_t cry = nextId++;
                    uint32_t hi1 = nextId++;
                    uint32_t nhi = nextId++;

                    sb_push(&out, spv_hdr(5u, SPV_OP_SHR_ARITH));  sb_push(&out, resType);    sb_push(&out, phi); sb_push(&out, prods[k]); sb_push(&out, rc->c31);
                    sb_push(&out, spv_hdr(5u, SPV_OP_IADD));       sb_push(&out, resType);    sb_push(&out, nlo); sb_push(&out, lo);       sb_push(&out, prods[k]);
                    sb_push(&out, spv_hdr(5u, SPV_OP_ULESS_THAN)); sb_push(&out, boolTypeId); sb_push(&out, ovf); sb_push(&out, nlo);      sb_push(&out, lo);
                    sb_push(&out, spv_hdr(6u, SPV_OP_SELECT));     sb_push(&out, resType);    sb_push(&out, cry); sb_push(&out, ovf);      sb_push(&out, rc->cOne); sb_push(&out, rc->cZero);
                    sb_push(&out, spv_hdr(5u, SPV_OP_IADD));       sb_push(&out, resType);    sb_push(&out, hi1); sb_push(&out, hi);       sb_push(&out, phi);
                    sb_push(&out, spv_hdr(5u, SPV_OP_IADD));       sb_push(&out, resType);    sb_push(&out, nhi); sb_push(&out, hi1);      sb_push(&out, cry);
                    lo = nlo;
                    hi = nhi;
                }

                uint32_t slo = nextId++;
                uint32_t ok  = nextId++;
                uint32_t pos = nextId++;
                uint32_t sat = nextId++;

                sb_push(&out, spv_hdr(5u, SPV_OP_SHR_ARITH)); sb_push(&out, resType);    sb_push(&out, slo);   sb_push(&out, lo);  sb_push(&out, rc->c31);
                sb_push(&out, spv_hdr(5u, SPV_OP_IEQUAL));    sb_push(&out, boolTypeId); sb_push(&out, ok);    sb_push(&out, hi);  sb_push(&out, slo);
                sb_push(&out, spv_hdr(5u, SPV_OP_SGE));       sb_push(&out, boolTypeId); sb_push(&out, pos);   sb_push(&out, hi);  sb_push(&out, rc->cZero);
                sb_push(&out, spv_hdr(6u, SPV_OP_SELECT));    sb_push(&out, resType);    sb_push(&out, sat);   sb_push(&out, pos); sb_push(&out, rc->cMax); sb_push(&out, rc->cMin);
                sb_push(&out, spv_hdr(6u, SPV_OP_SELECT));    sb_push(&out, resType);    sb_push(&out, resId); sb_push(&out, ok);  sb_push(&out, lo);       sb_push(&out, sat);
            }
            i += wc;
            continue;
        }

        sb_append(&out, words + i, wc);
        i += wc;
    }

    free(types);
    free(idType);

    if (out.oom || !insertedDecls) {
        free(out.data);
        return false;
    }

    out.data[3] = nextId;
    *out_words = out.data;
    *out_size_bytes = out.len * sizeof(uint32_t);
    return true;
}
