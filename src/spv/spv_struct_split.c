#include "spv_struct_split.h"

#include <stdlib.h>
#include <string.h>

/* SPIR-V constants */
#define SPV_MAGIC 0x07230203u

#define OP_NAME                     5u
#define OP_MEMBER_NAME              6u
#define OP_TYPE_INT                 21u
#define OP_TYPE_ARRAY               28u
#define OP_TYPE_RUNTIME_ARRAY       29u
#define OP_TYPE_STRUCT              30u
#define OP_TYPE_POINTER             32u
#define OP_CONSTANT                 43u
#define OP_FUNCTION                 54u
#define OP_FUNCTION_PARAMETER       55u
#define OP_FUNCTION_CALL            57u
#define OP_VARIABLE                 59u
#define OP_LOAD                     61u
#define OP_STORE                    62u
#define OP_COPY_MEMORY              63u
#define OP_COPY_MEMORY_SIZED        64u
#define OP_ACCESS_CHAIN             65u
#define OP_IN_BOUNDS_ACCESS_CHAIN   66u
#define OP_PTR_ACCESS_CHAIN         67u
#define OP_IN_BOUNDS_PTR_ACCESS     70u
#define OP_DECORATE                 71u
#define OP_MEMBER_DECORATE          72u
#define OP_COMPOSITE_EXTRACT        81u
#define OP_COMPOSITE_INSERT         82u
#define OP_COPY_OBJECT              83u
#define OP_BITCAST                  124u
#define OP_SELECT                   169u
#define OP_PHI                      245u
#define OP_MEMBER_DECORATE_STRING   5633u

#define DEC_BLOCK                   2u
#define DEC_BUFFER_BLOCK            3u
#define DEC_OFFSET                  35u

#define BISHENG_MAX_MEMBERS         256u

typedef struct {
    uint32_t start;      /* first original member index in this chunk */
    uint32_t count;      /* number of members in this chunk (<= 256) */
    uint32_t base_off;   /* byte offset of chunk start in outer struct */
    uint32_t type_id;    /* newly allocated OpTypeStruct id for this chunk */
    uint32_t outer_slot; /* member index of this chunk in outer struct */
} SubChunk;

typedef struct {
    uint32_t struct_id;
    uint32_t member_count;
    uint32_t *member_types;   /* [member_count] */
    uint32_t *member_offs;    /* [member_count] */
    uint8_t  *has_off;        /* [member_count] */
    uint32_t split_prefix;    /* members [0 .. split_prefix-1] stay in outer struct */
    uint32_t num_chunks;
    SubChunk *chunks;         /* [num_chunks] */
    bool      valid;
} SplitPlan;

typedef struct {
    uint32_t *data;
    size_t    len;
    size_t    cap;
    bool      oom;
} WordBuf;

static void wb_reserve(WordBuf *wb, size_t extra) {
    if (wb->oom) return;
    if (wb->len + extra <= wb->cap) return;
    size_t ncap = wb->cap ? wb->cap : 1024;
    while (ncap < wb->len + extra) ncap *= 2;
    uint32_t *nd = (uint32_t *)realloc(wb->data, ncap * sizeof(uint32_t));
    if (!nd) { wb->oom = true; return; }
    wb->data = nd;
    wb->cap = ncap;
}

static void wb_push(WordBuf *wb, uint32_t w) {
    wb_reserve(wb, 1);
    if (!wb->oom) wb->data[wb->len++] = w;
}

static void wb_push_n(WordBuf *wb, const uint32_t *src, size_t n) {
    wb_reserve(wb, n);
    if (!wb->oom) {
        memcpy(wb->data + wb->len, src, n * sizeof(uint32_t));
        wb->len += n;
    }
}

/* Simple dynamic array for mapping integer value -> OpConstant result ID */
typedef struct {
    uint32_t val;
    uint32_t id;
    bool     is_new;
} ConstEntry;

typedef struct {
    ConstEntry *entries;
    size_t      len;
    size_t      cap;
} ConstMap;

static uint32_t cm_get_or_add(ConstMap *cm, uint32_t val, uint32_t *next_bound) {
    for (size_t i = 0; i < cm->len; i++) {
        if (cm->entries[i].val == val) return cm->entries[i].id;
    }
    if (cm->len == cm->cap) {
        size_t ncap = cm->cap ? cm->cap * 2 : 64;
        ConstEntry *ne = (ConstEntry *)realloc(cm->entries, ncap * sizeof(ConstEntry));
        if (!ne) return 0;
        cm->entries = ne;
        cm->cap = ncap;
    }
    uint32_t id = (*next_bound)++;
    cm->entries[cm->len++] = (ConstEntry){ val, id, true };
    return id;
}

static void cm_record_existing(ConstMap *cm, uint32_t val, uint32_t id) {
    for (size_t i = 0; i < cm->len; i++) {
        if (cm->entries[i].val == val) return;
    }
    if (cm->len == cm->cap) {
        size_t ncap = cm->cap ? cm->cap * 2 : 64;
        ConstEntry *ne = (ConstEntry *)realloc(cm->entries, ncap * sizeof(ConstEntry));
        if (!ne) return;
        cm->entries = ne;
        cm->cap = ncap;
    }
    cm->entries[cm->len++] = (ConstEntry){ val, id, false };
}

static bool plan_chunks(SplitPlan *p, uint32_t *next_bound) {
    uint32_t M = p->member_count;
    for (uint32_t k = 0; k < M; k++) {
        if (!p->has_off[k]) return false;
        if (k > 0 && p->member_offs[k] < p->member_offs[k - 1]) return false;
    }

    /* Try prefix upper bound, shrinking if tail chunk count pushes outer size > 256. */
    uint32_t max_prefix = BISHENG_MAX_MEMBERS - 1; /* 255 */
    for (int attempt = 0; attempt < 8; attempt++) {
        /* Prefer a 16-byte aligned split boundary for Vulkan std140 UBO compliance. */
        uint32_t split = 0;
        bool found16 = false;
        for (uint32_t k = max_prefix; k > 0; k--) {
            if ((p->member_offs[k] & 15u) == 0) {
                split = k;
                found16 = true;
                break;
            }
        }
        if (!found16) {
            /* Fallback: 4-byte aligned boundary (e.g., scalar block layout) */
            split = max_prefix;
            if ((p->member_offs[split] & 3u) != 0) return false;
        }

        /* Partition [split .. M-1] into chunks of size <= 256, preferring 16B aligned starts. */
        uint32_t max_c = (M - split) / 1 + 1;
        SubChunk *chunks = (SubChunk *)calloc(max_c, sizeof(SubChunk));
        if (!chunks) return false;
        uint32_t nc = 0;
        uint32_t cur = split;
        while (cur < M) {
            uint32_t rem = M - cur;
            uint32_t end;
            if (rem <= BISHENG_MAX_MEMBERS) {
                end = M;
            } else {
                end = 0;
                for (uint32_t k = cur + BISHENG_MAX_MEMBERS; k > cur; k--) {
                    if ((p->member_offs[k] & 15u) == 0) {
                        end = k;
                        break;
                    }
                }
                if (end == 0) end = cur + BISHENG_MAX_MEMBERS;
            }
            chunks[nc].start = cur;
            chunks[nc].count = end - cur;
            chunks[nc].base_off = p->member_offs[cur];
            nc++;
            cur = end;
        }

        if (split + nc <= BISHENG_MAX_MEMBERS) {
            p->split_prefix = split;
            p->num_chunks = nc;
            p->chunks = chunks;
            for (uint32_t c = 0; c < nc; c++) {
                p->chunks[c].type_id = (*next_bound)++;
                p->chunks[c].outer_slot = split + c;
            }
            return true;
        }

        free(chunks);
        if (nc >= BISHENG_MAX_MEMBERS) return false;
        uint32_t next_max = BISHENG_MAX_MEMBERS - nc;
        if (next_max >= max_prefix) {
            if (max_prefix == 0) return false;
            max_prefix--;
        } else {
            max_prefix = next_max;
        }
    }
    return false;
}

static int find_chunk(const SplitPlan *p, uint32_t member_idx) {
    for (uint32_t c = 0; c < p->num_chunks; c++) {
        if (member_idx >= p->chunks[c].start &&
            member_idx < p->chunks[c].start + p->chunks[c].count) {
            return (int)c;
        }
    }
    return -1;
}

bool m13_spv_split_large_structs(const uint32_t *words, size_t size_bytes,
                                 uint32_t **out_words, size_t *out_size_bytes) {
    if (!words || !out_words || !out_size_bytes) return false;
    if (size_bytes < 20 || (size_bytes & 3u) != 0) return false;
    if (words[0] != SPV_MAGIC) return false;

    size_t nwords = size_bytes >> 2;
    uint32_t bound = words[3];
    if (bound == 0 || bound > (1u << 24)) return false;

    /* Fast path: scan global section up to first OpFunction for any OpTypeStruct with >256 members. */
    uint32_t candidate_count = 0;
    size_t first_func_pos = nwords;
    for (size_t i = 5; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if (wc == 0 || i + wc > nwords) return false;
        if (op == OP_FUNCTION) {
            first_func_pos = i;
            break;
        }
        if (op == OP_TYPE_STRUCT && wc > 2 + BISHENG_MAX_MEMBERS) {
            candidate_count++;
        }
        i += wc;
    }
    if (candidate_count == 0) return false;

    /* Allocate lookup tables indexed by SPIR-V ID (0 .. bound-1). */
    uint8_t  *is_block     = (uint8_t *)calloc(bound, 1);
    int32_t  *plan_idx     = (int32_t *)malloc(bound * sizeof(int32_t));
    uint32_t *id_type      = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint32_t *ptr_pointee  = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint32_t *arr_elem     = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint8_t  *is_int_type  = (uint8_t *)calloc(bound, 1); /* 1=u32, 2=s32, 3=other int */
    uint8_t  *is_int_const = (uint8_t *)calloc(bound, 1);
    uint32_t *const_val    = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint32_t *struct_pos   = (uint32_t *)calloc(bound, sizeof(uint32_t)); /* word offset of OpTypeStruct */
    SplitPlan *plans       = (SplitPlan *)calloc(candidate_count, sizeof(SplitPlan));

    bool ok = is_block && plan_idx && id_type && ptr_pointee && arr_elem &&
              is_int_type && is_int_const && const_val && struct_pos && plans;
    if (ok) {
        for (uint32_t k = 0; k < bound; k++) plan_idx[k] = -1;
    }

    uint32_t num_plans = 0;
    uint32_t s32_type_id = 0, u32_type_id = 0;
    size_t last_decor_end = 5;
    size_t first_decor_pos = 0;
    ConstMap s32_consts = {0}, u32_consts = {0};

    /* Pass 1: gather decorations (Block/BufferBlock), types, constants, and candidate structs. */
    if (ok) {
        for (size_t i = 5; i < first_func_pos; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;
            if (wc == 0 || i + wc > nwords) { ok = false; break; }

            if (op == OP_DECORATE && wc >= 3) {
                if (first_decor_pos == 0) first_decor_pos = i;
                last_decor_end = i + wc;
                uint32_t tid = words[i + 1];
                uint32_t dec = words[i + 2];
                if (tid < bound && (dec == DEC_BLOCK || dec == DEC_BUFFER_BLOCK)) {
                    is_block[tid] = 1;
                }
            } else if (op == OP_MEMBER_DECORATE || op == OP_MEMBER_DECORATE_STRING) {
                if (first_decor_pos == 0) first_decor_pos = i;
                last_decor_end = i + wc;
            } else if (op == OP_TYPE_INT && wc >= 4) {
                uint32_t tid = words[i + 1];
                uint32_t width = words[i + 2];
                uint32_t sign = words[i + 3];
                if (tid < bound) {
                    if (width == 32 && sign == 1) {
                        is_int_type[tid] = 2;
                        if (!s32_type_id) s32_type_id = tid;
                    } else if (width == 32 && sign == 0) {
                        is_int_type[tid] = 1;
                        if (!u32_type_id) u32_type_id = tid;
                    } else {
                        is_int_type[tid] = 3;
                    }
                }
            } else if (op == OP_TYPE_ARRAY && wc >= 4) {
                uint32_t tid = words[i + 1];
                if (tid < bound) arr_elem[tid] = words[i + 2];
            } else if (op == OP_TYPE_RUNTIME_ARRAY && wc >= 3) {
                uint32_t tid = words[i + 1];
                if (tid < bound) arr_elem[tid] = words[i + 2];
            } else if (op == OP_TYPE_POINTER && wc >= 4) {
                uint32_t tid = words[i + 1];
                if (tid < bound) ptr_pointee[tid] = words[i + 3];
            } else if (op == OP_TYPE_STRUCT && wc >= 2) {
                uint32_t tid = words[i + 1];
                if (tid < bound) {
                    struct_pos[tid] = (uint32_t)i;
                    if (wc > 2 + BISHENG_MAX_MEMBERS && is_block[tid] && num_plans < candidate_count) {
                        SplitPlan *p = &plans[num_plans];
                        p->struct_id = tid;
                        p->member_count = wc - 2;
                        p->member_types = (uint32_t *)malloc(p->member_count * sizeof(uint32_t));
                        p->member_offs  = (uint32_t *)calloc(p->member_count, sizeof(uint32_t));
                        p->has_off      = (uint8_t *)calloc(p->member_count, 1);
                        if (!p->member_types || !p->member_offs || !p->has_off) {
                            ok = false; break;
                        }
                        memcpy(p->member_types, &words[i + 2], p->member_count * sizeof(uint32_t));
                        p->valid = true;
                        plan_idx[tid] = (int32_t)num_plans;
                        num_plans++;
                    }
                }
            } else if (op == OP_CONSTANT && wc >= 4) {
                uint32_t rty = words[i + 1];
                uint32_t rid = words[i + 2];
                if (rty < bound && rid < bound && is_int_type[rty]) {
                    is_int_const[rid] = 1;
                    const_val[rid] = words[i + 3];
                    if (rty == s32_type_id) cm_record_existing(&s32_consts, words[i + 3], rid);
                    else if (rty == u32_type_id) cm_record_existing(&u32_consts, words[i + 3], rid);
                }
            } else if (op == OP_VARIABLE && wc >= 4) {
                uint32_t rty = words[i + 1];
                uint32_t rid = words[i + 2];
                if (rid < bound) id_type[rid] = rty;
            }
            i += wc;
        }
    }

    if (!ok || num_plans == 0) {
        ok = false;
    }

    /* Pass 2: collect OpMemberDecorate Offset values for every candidate struct. */
    if (ok) {
        for (size_t i = 5; i < first_func_pos; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;
            if (op == OP_MEMBER_DECORATE && wc >= 5) {
                uint32_t tid = words[i + 1];
                uint32_t mem = words[i + 2];
                uint32_t dec = words[i + 3];
                if (tid < bound && plan_idx[tid] >= 0 && dec == DEC_OFFSET) {
                    SplitPlan *p = &plans[plan_idx[tid]];
                    if (mem < p->member_count) {
                        p->member_offs[mem] = words[i + 4];
                        p->has_off[mem] = 1;
                    }
                }
            }
            i += wc;
        }
    }

    /* Pass 3: scan functions to record pointer types and verify safety (no by-value whole-struct ops). */
    if (ok) {
        for (size_t i = first_func_pos; i < nwords; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;
            if (wc == 0 || i + wc > nwords) { ok = false; break; }

            switch (op) {
                case OP_VARIABLE:
                case OP_FUNCTION_PARAMETER:
                case OP_FUNCTION_CALL:
                case OP_LOAD:
                case OP_ACCESS_CHAIN:
                case OP_IN_BOUNDS_ACCESS_CHAIN:
                case OP_PTR_ACCESS_CHAIN:
                case OP_IN_BOUNDS_PTR_ACCESS:
                case OP_COPY_OBJECT:
                case OP_BITCAST:
                case OP_SELECT:
                case OP_PHI:
                case OP_COMPOSITE_EXTRACT:
                case OP_COMPOSITE_INSERT:
                    if (wc >= 3 && words[i + 2] < bound) {
                        id_type[words[i + 2]] = words[i + 1];
                    }
                    break;
                default:
                    break;
            }

            /* Reject whole-struct by-value load/store/copy/composite on a split struct. */
            if (op == OP_LOAD && wc >= 4 && words[i + 1] < bound && plan_idx[words[i + 1]] >= 0) {
                plans[plan_idx[words[i + 1]]].valid = false;
            } else if (op == OP_STORE && wc >= 3 && words[i + 2] < bound) {
                uint32_t vty = id_type[words[i + 2]];
                if (vty < bound && plan_idx[vty] >= 0) plans[plan_idx[vty]].valid = false;
            } else if ((op == OP_COPY_MEMORY || op == OP_COPY_MEMORY_SIZED) && wc >= 3) {
                uint32_t dst_ty = words[i + 1] < bound ? id_type[words[i + 1]] : 0;
                uint32_t pt = dst_ty < bound ? ptr_pointee[dst_ty] : 0;
                if (pt < bound && plan_idx[pt] >= 0) plans[plan_idx[pt]].valid = false;
            } else if ((op == OP_COMPOSITE_EXTRACT || op == OP_COMPOSITE_INSERT) && wc >= 4) {
                uint32_t cid = (op == OP_COMPOSITE_EXTRACT) ? words[i + 3] : words[i + 4];
                uint32_t cty = cid < bound ? id_type[cid] : 0;
                if (cty < bound && plan_idx[cty] >= 0) plans[plan_idx[cty]].valid = false;
            }
            i += wc;
        }
    }

    /* Compute split plans and allocate chunk type IDs. */
    uint32_t next_bound = bound;
    uint32_t active_plans = 0;
    if (ok) {
        for (uint32_t pi = 0; pi < num_plans; pi++) {
            if (!plans[pi].valid) continue;
            if (!plan_chunks(&plans[pi], &next_bound)) {
                plans[pi].valid = false;
            } else {
                active_plans++;
            }
        }
    }
    if (!ok || active_plans == 0) {
        ok = false;
    }

    /* Choose index constant type (prefer existing s32, then u32, else create s32). */
    uint32_t idx_int_type = s32_type_id ? s32_type_id : u32_type_id;
    ConstMap *idx_cmap = s32_type_id ? &s32_consts : &u32_consts;
    bool need_emit_int_type = false;
    if (ok && idx_int_type == 0) {
        idx_int_type = next_bound++;
        need_emit_int_type = true;
    }

    /* Pre-scan all AccessChain instructions to allocate needed new OpConstant IDs before emitting Types/Consts! */
    if (ok) {
        for (size_t i = first_func_pos; i < nwords; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;
            if (op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN ||
                op == OP_PTR_ACCESS_CHAIN || op == OP_IN_BOUNDS_PTR_ACCESS) {
                if (wc >= 4) {
                    uint32_t base = words[i + 3];
                    uint32_t bty = (base < bound) ? id_type[base] : 0;
                    uint32_t cur_ty = (bty < bound) ? ptr_pointee[bty] : 0;
                    size_t idx_start = (op == OP_PTR_ACCESS_CHAIN || op == OP_IN_BOUNDS_PTR_ACCESS) ? 5 : 4;
                    for (size_t a = idx_start; a < wc && cur_ty != 0 && cur_ty < bound; a++) {
                        uint32_t idx_id = words[i + a];
                        if (plan_idx[cur_ty] >= 0 && plans[plan_idx[cur_ty]].valid) {
                            SplitPlan *p = &plans[plan_idx[cur_ty]];
                            if (idx_id >= bound || !is_int_const[idx_id]) {
                                p->valid = false;
                                break;
                            }
                            uint32_t k = const_val[idx_id];
                            if (k >= p->member_count) {
                                p->valid = false;
                                break;
                            }
                            if (k >= p->split_prefix) {
                                int c = find_chunk(p, k);
                                if (c < 0) { p->valid = false; break; }
                                uint32_t slot_c = cm_get_or_add(idx_cmap, p->chunks[c].outer_slot, &next_bound);
                                uint32_t local_c = cm_get_or_add(idx_cmap, k - p->chunks[c].start, &next_bound);
                                if (!slot_c || !local_c) { ok = false; break; }
                            }
                            cur_ty = p->member_types[k];
                        } else if (arr_elem[cur_ty]) {
                            cur_ty = arr_elem[cur_ty];
                        } else if (struct_pos[cur_ty]) {
                            if (idx_id < bound && is_int_const[idx_id]) {
                                uint32_t spos = struct_pos[cur_ty];
                                uint32_t swc = words[spos] >> 16;
                                uint32_t k = const_val[idx_id];
                                cur_ty = (2 + k < swc) ? words[spos + 2 + k] : 0;
                            } else {
                                cur_ty = 0;
                            }
                        } else {
                            cur_ty = 0;
                        }
                    }
                }
            }
            if (!ok) break;
            i += wc;
        }
    }

    /* Re-verify at least one active plan remains. */
    if (ok) {
        active_plans = 0;
        for (uint32_t pi = 0; pi < num_plans; pi++) {
            if (plans[pi].valid) active_plans++;
        }
        if (active_plans == 0) ok = false;
    }

    /* Pass 4: emit rewritten SPIR-V binary! */
    WordBuf out = {0};
    if (ok) {
        wb_reserve(&out, nwords + 256);
        /* Header */
        wb_push(&out, words[0]);
        wb_push(&out, words[1]);
        wb_push(&out, words[2]);
        wb_push(&out, next_bound);
        wb_push(&out, words[4]);

        bool emitted_outer_offsets = false;
        for (size_t i = 5; i < first_func_pos; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;

            if (op == OP_MEMBER_NAME && wc >= 3) {
                uint32_t tid = words[i + 1];
                uint32_t mem = words[i + 2];
                if (tid < bound && plan_idx[tid] >= 0 && plans[plan_idx[tid]].valid) {
                    SplitPlan *p = &plans[plan_idx[tid]];
                    if (mem >= p->split_prefix) {
                        int c = find_chunk(p, mem);
                        if (c >= 0) {
                            wb_push(&out, words[i]);
                            wb_push(&out, p->chunks[c].type_id);
                            wb_push(&out, mem - p->chunks[c].start);
                            wb_push_n(&out, &words[i + 3], wc - 3);
                            i += wc;
                            continue;
                        }
                    }
                }
            } else if ((op == OP_MEMBER_DECORATE || op == OP_MEMBER_DECORATE_STRING) && wc >= 4) {
                uint32_t tid = words[i + 1];
                uint32_t mem = words[i + 2];
                uint32_t dec = words[i + 3];
                if (tid < bound && plan_idx[tid] >= 0 && plans[plan_idx[tid]].valid) {
                    SplitPlan *p = &plans[plan_idx[tid]];
                    if (mem >= p->split_prefix) {
                        int c = find_chunk(p, mem);
                        if (c >= 0) {
                            wb_push(&out, words[i]);
                            wb_push(&out, p->chunks[c].type_id);
                            wb_push(&out, mem - p->chunks[c].start);
                            wb_push(&out, dec);
                            if (op == OP_MEMBER_DECORATE && dec == DEC_OFFSET && wc >= 5) {
                                wb_push(&out, words[i + 4] - p->chunks[c].base_off);
                                if (wc > 5) wb_push_n(&out, &words[i + 5], wc - 5);
                            } else if (wc > 4) {
                                wb_push_n(&out, &words[i + 4], wc - 4);
                            }
                            goto check_after_decor;
                        }
                    }
                }
            } else if (op == OP_TYPE_STRUCT && wc >= 2) {
                uint32_t tid = words[i + 1];
                if (tid < bound && plan_idx[tid] >= 0 && plans[plan_idx[tid]].valid) {
                    SplitPlan *p = &plans[plan_idx[tid]];
                    /* Emit child OpTypeStruct definitions BEFORE enclosing struct */
                    for (uint32_t c = 0; c < p->num_chunks; c++) {
                        uint32_t cwc = 2u + p->chunks[c].count;
                        wb_push(&out, (cwc << 16) | OP_TYPE_STRUCT);
                        wb_push(&out, p->chunks[c].type_id);
                        wb_push_n(&out, &p->member_types[p->chunks[c].start], p->chunks[c].count);
                    }
                    /* Emit rewritten outer OpTypeStruct with prefix + chunk fields */
                    uint32_t owc = 2u + p->split_prefix + p->num_chunks;
                    wb_push(&out, (owc << 16) | OP_TYPE_STRUCT);
                    wb_push(&out, tid);
                    wb_push_n(&out, p->member_types, p->split_prefix);
                    for (uint32_t c = 0; c < p->num_chunks; c++) {
                        wb_push(&out, p->chunks[c].type_id);
                    }
                    i += wc;
                    continue;
                }
            }

            wb_push_n(&out, &words[i], wc);

check_after_decor:
            i += wc;
            if (!emitted_outer_offsets && i == last_decor_end) {
                emitted_outer_offsets = true;
                for (uint32_t pi = 0; pi < num_plans; pi++) {
                    if (!plans[pi].valid) continue;
                    SplitPlan *p = &plans[pi];
                    for (uint32_t c = 0; c < p->num_chunks; c++) {
                        wb_push(&out, (5u << 16) | OP_MEMBER_DECORATE);
                        wb_push(&out, p->struct_id);
                        wb_push(&out, p->chunks[c].outer_slot);
                        wb_push(&out, DEC_OFFSET);
                        wb_push(&out, p->chunks[c].base_off);
                    }
                }
            }
        }

        /* Emit any newly required 32-bit int type and OpConstant indices at end of global section. */
        if (need_emit_int_type) {
            wb_push(&out, (4u << 16) | OP_TYPE_INT);
            wb_push(&out, idx_int_type);
            wb_push(&out, 32u);
            wb_push(&out, 1u);
        }
        for (size_t ci = 0; ci < idx_cmap->len; ci++) {
            if (idx_cmap->entries[ci].is_new) {
                wb_push(&out, (4u << 16) | OP_CONSTANT);
                wb_push(&out, idx_int_type);
                wb_push(&out, idx_cmap->entries[ci].id);
                wb_push(&out, idx_cmap->entries[ci].val);
            }
        }

        /* Functions section: rewrite OpAccessChain / OpInBoundsAccessChain / OpPtrAccessChain */
        for (size_t i = first_func_pos; i < nwords; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;
            if ((op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN ||
                 op == OP_PTR_ACCESS_CHAIN || op == OP_IN_BOUNDS_PTR_ACCESS) && wc >= 4) {
                uint32_t base = words[i + 3];
                uint32_t bty = (base < bound) ? id_type[base] : 0;
                uint32_t cur_ty = (bty < bound) ? ptr_pointee[bty] : 0;
                size_t idx_start = (op == OP_PTR_ACCESS_CHAIN || op == OP_IN_BOUNDS_PTR_ACCESS) ? 5 : 4;

                /* Build rewritten operand list on stack/heap */
                uint32_t stack_ops[64];
                uint32_t *new_ops = stack_ops;
                size_t cap_ops = 64;
                if (wc * 2 > cap_ops) {
                    cap_ops = wc * 2;
                    new_ops = (uint32_t *)malloc(cap_ops * sizeof(uint32_t));
                    if (!new_ops) { out.oom = true; break; }
                }
                size_t n_ops = 0;
                for (size_t h = 1; h < idx_start; h++) new_ops[n_ops++] = words[i + h];

                bool modified = false;
                for (size_t a = idx_start; a < wc; a++) {
                    uint32_t idx_id = words[i + a];
                    if (cur_ty != 0 && cur_ty < bound) {
                        if (plan_idx[cur_ty] >= 0 && plans[plan_idx[cur_ty]].valid) {
                            SplitPlan *p = &plans[plan_idx[cur_ty]];
                            uint32_t k = const_val[idx_id];
                            if (k >= p->split_prefix) {
                                int c = find_chunk(p, k);
                                uint32_t slot_c = cm_get_or_add(idx_cmap, p->chunks[c].outer_slot, &next_bound);
                                uint32_t local_c = cm_get_or_add(idx_cmap, k - p->chunks[c].start, &next_bound);
                                new_ops[n_ops++] = slot_c;
                                new_ops[n_ops++] = local_c;
                                modified = true;
                            } else {
                                new_ops[n_ops++] = idx_id;
                            }
                            cur_ty = p->member_types[k];
                            continue;
                        } else if (arr_elem[cur_ty]) {
                            cur_ty = arr_elem[cur_ty];
                        } else if (struct_pos[cur_ty]) {
                            if (idx_id < bound && is_int_const[idx_id]) {
                                uint32_t spos = struct_pos[cur_ty];
                                uint32_t swc = words[spos] >> 16;
                                uint32_t k = const_val[idx_id];
                                cur_ty = (2 + k < swc) ? words[spos + 2 + k] : 0;
                            } else {
                                cur_ty = 0;
                            }
                        } else {
                            cur_ty = 0;
                        }
                    }
                    new_ops[n_ops++] = idx_id;
                }

                if (modified) {
                    uint32_t new_wc = (uint32_t)(n_ops + 1);
                    wb_push(&out, (new_wc << 16) | op);
                    wb_push_n(&out, new_ops, n_ops);
                } else {
                    wb_push_n(&out, &words[i], wc);
                }
                if (new_ops != stack_ops) free(new_ops);
            } else {
                wb_push_n(&out, &words[i], wc);
            }
            i += wc;
        }
    }

    /* Cleanup temporary allocations */
    if (plans) {
        for (uint32_t pi = 0; pi < num_plans; pi++) {
            free(plans[pi].member_types);
            free(plans[pi].member_offs);
            free(plans[pi].has_off);
            free(plans[pi].chunks);
        }
        free(plans);
    }
    free(is_block);
    free(plan_idx);
    free(id_type);
    free(ptr_pointee);
    free(arr_elem);
    free(is_int_type);
    free(is_int_const);
    free(const_val);
    free(struct_pos);
    free(s32_consts.entries);
    free(u32_consts.entries);

    if (!ok || out.oom || out.len == 0) {
        free(out.data);
        return false;
    }

    *out_words = out.data;
    *out_size_bytes = out.len * sizeof(uint32_t);
    return true;
}
