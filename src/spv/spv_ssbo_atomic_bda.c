#include "spv_ssbo_atomic_bda.h"

#include <stdlib.h>
#include <string.h>

#define SPV_MAGIC                        0x07230203u
#define SPV_VERSION_1_4                  0x00010400u
#define SPV_VERSION_1_5                  0x00010500u

#define OP_EXTENSION                     10u
#define OP_EXT_INST_IMPORT               11u
#define OP_MEMORY_MODEL                  14u
#define OP_ENTRY_POINT                   15u
#define OP_CAPABILITY                    17u
#define OP_TYPE_INT                      21u
#define OP_TYPE_VECTOR                   23u
#define OP_TYPE_ARRAY                    28u
#define OP_TYPE_RUNTIME_ARRAY            29u
#define OP_TYPE_STRUCT                   30u
#define OP_TYPE_POINTER                  32u
#define OP_CONSTANT                      43u
#define OP_FUNCTION                      54u
#define OP_VARIABLE                      59u
#define OP_LOAD                          61u
#define OP_ACCESS_CHAIN                  65u
#define OP_IN_BOUNDS_ACCESS_CHAIN        66u
#define OP_DECORATE                      71u
#define OP_MEMBER_DECORATE               72u
#define OP_COPY_OBJECT                   83u
#define OP_BITCAST                       124u
#define OP_ATOMIC_LOAD                   227u
#define OP_ATOMIC_STORE                  228u
#define OP_ATOMIC_FLAG_TEST_AND_SET      243u
#define OP_ATOMIC_FLAG_CLEAR             244u

#define CAP_PSB_ADDRESSES                5347u
#define ADDR_MODEL_PSB64                 5348u

#define SC_UNIFORM                       2u
#define SC_STORAGE_BUFFER                12u
#define SC_PSB                           5349u

#define DEC_BLOCK                        2u
#define DEC_BUFFER_BLOCK                 3u
#define DEC_ARRAY_STRIDE                 6u
#define DEC_NON_WRITABLE                 24u
#define DEC_BINDING                      33u
#define DEC_DESCRIPTOR_SET               34u
#define DEC_OFFSET                       35u

typedef struct {
    uint32_t *data;
    size_t    len;
    size_t    cap;
    bool      oom;
} BdaWb;

static void wb_reserve(BdaWb *wb, size_t extra) {
    if (wb->oom || wb->len + extra <= wb->cap) return;
    size_t ncap = wb->cap ? wb->cap : 1024;
    while (ncap < wb->len + extra) ncap *= 2;
    uint32_t *nd = (uint32_t *)realloc(wb->data, ncap * sizeof(uint32_t));
    if (!nd) { wb->oom = true; return; }
    wb->data = nd;
    wb->cap = ncap;
}

static void wb_push(BdaWb *wb, uint32_t w) {
    wb_reserve(wb, 1);
    if (!wb->oom) wb->data[wb->len++] = w;
}

static void wb_push_n(BdaWb *wb, const uint32_t *src, size_t n) {
    if (!n) return;
    wb_reserve(wb, n);
    if (!wb->oom) {
        memcpy(wb->data + wb->len, src, n * sizeof(uint32_t));
        wb->len += n;
    }
}

static bool is_atomic_op(uint32_t op, uint32_t wc, uint32_t *out_ptr_word_idx) {
    if (op == OP_ATOMIC_STORE && wc == 5u) {
        if (out_ptr_word_idx) *out_ptr_word_idx = 1u;
        return true;
    }
    if (op == OP_ATOMIC_FLAG_CLEAR && wc == 4u) {
        if (out_ptr_word_idx) *out_ptr_word_idx = 1u;
        return true;
    }
    if (op >= OP_ATOMIC_LOAD && op <= OP_ATOMIC_FLAG_TEST_AND_SET && op != OP_ATOMIC_STORE && wc >= 6u) {
        if (out_ptr_word_idx) *out_ptr_word_idx = 3u;
        return true;
    }
    return false;
}

static bool has_result_id(uint32_t op) {
    switch (op) {
        case OP_TYPE_INT:
        case OP_TYPE_VECTOR:
        case OP_TYPE_ARRAY:
        case OP_TYPE_RUNTIME_ARRAY:
        case OP_TYPE_STRUCT:
        case OP_TYPE_POINTER:
        case OP_CONSTANT:
        case OP_VARIABLE:
        case OP_LOAD:
        case OP_ACCESS_CHAIN:
        case OP_IN_BOUNDS_ACCESS_CHAIN:
        case OP_COPY_OBJECT:
        case OP_BITCAST:
            return true;
        default:
            return false;
    }
}

static uint32_t inst_result_id(const uint32_t *inst, uint32_t op, uint32_t wc) {
    if (op == OP_VARIABLE || op == OP_LOAD || op == OP_ACCESS_CHAIN ||
        op == OP_IN_BOUNDS_ACCESS_CHAIN || op == OP_COPY_OBJECT ||
        op == OP_BITCAST || op == OP_CONSTANT) {
        return (wc >= 3u) ? inst[2] : 0u;
    }
    return (wc >= 2u) ? inst[1] : 0u;
}

static uint32_t inst_result_type(const uint32_t *inst, uint32_t op, uint32_t wc) {
    if (op == OP_VARIABLE || op == OP_LOAD || op == OP_ACCESS_CHAIN ||
        op == OP_IN_BOUNDS_ACCESS_CHAIN || op == OP_COPY_OBJECT ||
        op == OP_BITCAST || op == OP_CONSTANT) {
        return (wc >= 2u) ? inst[1] : 0u;
    }
    return 0u;
}

/* Resolve an atomic pointer operand through optional OpCopyObject to a single
 * OpAccessChain / OpInBoundsAccessChain rooted at an OpVariable of descriptor-array
 * StorageBuffer or Uniform(BufferBlock). */
static bool resolve_arr_ac(const uint32_t *words, uint32_t bound, const uint32_t *def_off,
                           uint32_t ptr_id, uint32_t *out_ac_off, uint32_t *out_var_id,
                           uint32_t *out_struct_ty, uint32_t *out_sc) {
    uint32_t cur = ptr_id;
    for (uint32_t step = 0; step < 16u; step++) {
        if (cur == 0u || cur >= bound) return false;
        uint32_t off = def_off[cur];
        if (!off) return false;
        uint32_t wc = words[off] >> 16;
        uint32_t op = words[off] & 0xffffu;
        if (op == OP_COPY_OBJECT && wc == 4u) {
            cur = words[off + 3];
            continue;
        }
        if ((op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN) && wc >= 5u) {
            uint32_t base = words[off + 3];
            for (uint32_t bs = 0; bs < 16u; bs++) {
                if (base == 0u || base >= bound) return false;
                uint32_t boff = def_off[base];
                if (!boff) return false;
                uint32_t bwc = words[boff] >> 16;
                uint32_t bop = words[boff] & 0xffffu;
                if (bop == OP_COPY_OBJECT && bwc == 4u) {
                    base = words[boff + 3];
                    continue;
                }
                if (bop != OP_VARIABLE || bwc < 4u) return false;
                uint32_t sc = words[boff + 3];
                if (sc != SC_STORAGE_BUFFER && sc != SC_UNIFORM) return false;
                uint32_t vptr_ty = words[boff + 1];
                if (vptr_ty == 0u || vptr_ty >= bound || !def_off[vptr_ty]) return false;
                uint32_t pto = def_off[vptr_ty];
                if ((words[pto] & 0xffffu) != OP_TYPE_POINTER || (words[pto] >> 16) < 4u) return false;
                uint32_t arr_ty = words[pto + 3];
                if (arr_ty == 0u || arr_ty >= bound || !def_off[arr_ty]) return false;
                uint32_t ao = def_off[arr_ty];
                uint32_t aop = words[ao] & 0xffffu;
                if (aop != OP_TYPE_ARRAY && aop != OP_TYPE_RUNTIME_ARRAY) return false;
                if ((words[ao] >> 16) < 3u) return false;
                uint32_t st_ty = words[ao + 2];
                if (st_ty == 0u || st_ty >= bound || !def_off[st_ty]) return false;
                uint32_t so = def_off[st_ty];
                if ((words[so] & 0xffffu) != OP_TYPE_STRUCT) return false;

                if (out_ac_off) *out_ac_off = off;
                if (out_var_id) *out_var_id = base;
                if (out_struct_ty) *out_struct_ty = st_ty;
                if (out_sc) *out_sc = sc;
                return true;
            }
            return false;
        }
        return false;
    }
    return false;
}

static bool has_spv_extension(const uint32_t *words, size_t nwords, const char *name) {
    size_t nlen = strlen(name) + 1u;
    for (size_t i = 5; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if (!wc || i + wc > nwords) break;
        if (op == OP_MEMORY_MODEL || op == OP_ENTRY_POINT || op == OP_FUNCTION) break;
        if (op == OP_EXTENSION && wc >= 2u) {
            size_t avail = (size_t)(wc - 1u) * 4u;
            if (avail >= nlen && memcmp(&words[i + 1], name, nlen) == 0) return true;
        }
        i += wc;
    }
    return false;
}

bool m13_spv_has_ssbo_array_atomic(const uint32_t *words, size_t size_bytes) {
    if (!words || size_bytes < 20 || (size_bytes & 3u) != 0) return false;
    if (words[0] != SPV_MAGIC) return false;
    size_t nwords = size_bytes >> 2;
    uint32_t bound = words[3];
    if (bound == 0 || bound > (1u << 24)) return false;

    /* Zero-alloc pre-check: require at least one OpAtomic* AND one OpTypeArray/RuntimeArray AND one SB/Uniform var */
    bool has_atomic = false, has_arr = false, has_buf_var = false;
    for (size_t i = 5; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if (!wc || i + wc > nwords) return false;
        if (op == OP_TYPE_ARRAY || op == OP_TYPE_RUNTIME_ARRAY) has_arr = true;
        else if (op == OP_VARIABLE && wc >= 4u && (words[i + 3] == SC_STORAGE_BUFFER || words[i + 3] == SC_UNIFORM))
            has_buf_var = true;
        else if (is_atomic_op(op, wc, NULL)) has_atomic = true;
        i += wc;
    }
    if (!has_atomic || !has_arr || !has_buf_var) return false;

    uint32_t *def_off = (uint32_t *)calloc(bound, sizeof(uint32_t));
    if (!def_off) return false;
    for (size_t i = 5; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if (has_result_id(op)) {
            uint32_t rid = inst_result_id(&words[i], op, wc);
            if (rid > 0u && rid < bound) def_off[rid] = (uint32_t)i;
        }
        i += wc;
    }

    bool found = false;
    for (size_t i = 5; i < nwords && !found; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        uint32_t pwi = 0;
        if (is_atomic_op(op, wc, &pwi)) {
            uint32_t ptr_id = words[i + pwi];
            found = resolve_arr_ac(words, bound, def_off, ptr_id, NULL, NULL, NULL, NULL);
        }
        i += wc;
    }
    free(def_off);
    return found;
}

typedef struct {
    uint32_t orig_struct_ty;
    uint32_t psb_struct_ty;   /* equals orig_struct_ty if already Block, else cloned Block struct */
    uint32_t psb_struct_ptr;
} StructMapEntry;

typedef struct {
    uint32_t elem_ty;
    uint32_t psb_elem_ptr;
} ElemPtrEntry;

typedef struct {
    uint32_t set;
    uint32_t addr_binding;
    uint32_t tbl_var_id;
} TblVarEntry;

typedef struct {
    uint32_t atomic_off;
    uint32_t ptr_word_idx;
    uint32_t ac_off;
    uint32_t var_id;
    uint32_t struct_ty;
    uint32_t elem_ty;
    uint32_t set;
    uint32_t addr_binding;
    uint32_t tbl_var_id;
    uint32_t psb_struct_ptr;
    uint32_t psb_elem_ptr;
} RewriteSite;

static bool lookup_map(const M13BdaBindingMap *maps, uint32_t mapCount,
                       uint32_t set, uint32_t binding, uint32_t *out_addr_binding) {
    for (uint32_t i = 0; i < mapCount; i++) {
        if (maps[i].set == set && maps[i].binding == binding) {
            *out_addr_binding = maps[i].addrBinding;
            return true;
        }
    }
    return false;
}

bool m13_spv_rewrite_ssbo_array_atomic_bda(const uint32_t *words, size_t size_bytes,
                                           const M13BdaBindingMap *maps, uint32_t mapCount,
                                           uint32_t **out_words, size_t *out_size_bytes) {
    if (!words || !maps || mapCount == 0 || !out_words || !out_size_bytes) return false;
    if (size_bytes < 20 || (size_bytes & 3u) != 0 || words[0] != SPV_MAGIC) return false;

    size_t nwords = size_bytes >> 2;
    uint32_t bound = words[3];
    if (bound == 0 || bound > (1u << 24)) return false;

    uint32_t *def_off = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint32_t *var_set = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint32_t *var_bind = (uint32_t *)calloc(bound, sizeof(uint32_t));
    uint8_t *var_has_set = (uint8_t *)calloc(bound, sizeof(uint8_t));
    uint8_t *var_has_bind = (uint8_t *)calloc(bound, sizeof(uint8_t));
    uint8_t *ty_is_block = (uint8_t *)calloc(bound, sizeof(uint8_t));
    if (!def_off || !var_set || !var_bind || !var_has_set || !var_has_bind || !ty_is_block) {
        free(def_off); free(var_set); free(var_bind);
        free(var_has_set); free(var_has_bind); free(ty_is_block);
        return false;
    }

    size_t cap_end = 5, ext_end = 5, mm_pos = 0, ep_end = 5, dec_end = 5, first_func = nwords;
    bool has_psb_cap = false;
    uint32_t existing_u32 = 0, existing_v2u32 = 0;

    for (size_t i = 5; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if (!wc || i + wc > nwords) {
            free(def_off); free(var_set); free(var_bind);
            free(var_has_set); free(var_has_bind); free(ty_is_block);
            return false;
        }
        if (first_func == nwords) {
            if (op == OP_CAPABILITY) {
                if (wc >= 2u && words[i + 1] == CAP_PSB_ADDRESSES) has_psb_cap = true;
                cap_end = i + wc;
                if (ext_end < cap_end) ext_end = cap_end;
            } else if (op == OP_EXTENSION) {
                ext_end = i + wc;
            } else if (op == OP_MEMORY_MODEL && wc >= 3u) {
                mm_pos = i;
                if (ext_end < i) ext_end = i;
                if (cap_end < 5) cap_end = 5;
                if (ep_end < i + wc) ep_end = i + wc;
            } else if (op == OP_ENTRY_POINT) {
                ep_end = i + wc;
            } else if (op == OP_DECORATE && wc >= 3u) {
                dec_end = i + wc;
                uint32_t tid = words[i + 1];
                uint32_t dec = words[i + 2];
                if (tid < bound) {
                    if (dec == DEC_DESCRIPTOR_SET && wc >= 4u) {
                        var_set[tid] = words[i + 3]; var_has_set[tid] = 1;
                    } else if (dec == DEC_BINDING && wc >= 4u) {
                        var_bind[tid] = words[i + 3]; var_has_bind[tid] = 1;
                    } else if (dec == DEC_BLOCK) {
                        ty_is_block[tid] = 1;
                    }
                }
            } else if (op == OP_MEMBER_DECORATE) {
                dec_end = i + wc;
            } else if (op == OP_FUNCTION) {
                first_func = i;
            } else if (op == OP_TYPE_INT && wc >= 4u && words[i + 2] == 32u && words[i + 3] == 0u) {
                existing_u32 = words[i + 1];
            } else if (op == OP_TYPE_VECTOR && wc >= 4u && existing_u32 &&
                       words[i + 2] == existing_u32 && words[i + 3] == 2u) {
                existing_v2u32 = words[i + 1];
            }
        }
        if (has_result_id(op)) {
            uint32_t rid = inst_result_id(&words[i], op, wc);
            if (rid > 0u && rid < bound) def_off[rid] = (uint32_t)i;
        }
        i += wc;
    }

    if (mm_pos == 0 || first_func == nwords) {
        free(def_off); free(var_set); free(var_bind);
        free(var_has_set); free(var_has_bind); free(ty_is_block);
        return false;
    }

    /* Collect matching OpAtomic* rewrite sites */
    RewriteSite *sites = NULL;
    uint32_t site_cnt = 0, site_cap = 0;
    StructMapEntry *smaps = NULL;
    uint32_t smap_cnt = 0, smap_cap = 0;
    ElemPtrEntry *emaps = NULL;
    uint32_t emap_cnt = 0, emap_cap = 0;
    TblVarEntry *tvars = NULL;
    uint32_t tvar_cnt = 0, tvar_cap = 0;

    uint32_t next_id = bound;
    bool ok = true;

    for (size_t i = first_func; i < nwords && ok; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        uint32_t pwi = 0;
        if (is_atomic_op(op, wc, &pwi)) {
            uint32_t ac_off = 0, var_id = 0, st_ty = 0, sc = 0;
            if (resolve_arr_ac(words, bound, def_off, words[i + pwi],
                               &ac_off, &var_id, &st_ty, &sc)) {
                uint32_t set = var_has_set[var_id] ? var_set[var_id] : 0u;
                uint32_t bind = var_bind[var_id];
                uint32_t addr_bind = 0;
                if (var_has_bind[var_id] && lookup_map(maps, mapCount, set, bind, &addr_bind)) {
                    uint32_t orig_ptr_ty = inst_result_type(&words[ac_off], words[ac_off] & 0xffffu, words[ac_off] >> 16);
                    uint32_t pto = (orig_ptr_ty < bound) ? def_off[orig_ptr_ty] : 0u;
                    if (!pto || (words[pto] & 0xffffu) != OP_TYPE_POINTER || (words[pto] >> 16) < 4u) {
                        i += wc;
                        continue;
                    }
                    uint32_t elem_ty = words[pto + 3];

                    /* Ensure TblVarEntry */
                    uint32_t tbl_var_id = 0;
                    for (uint32_t k = 0; k < tvar_cnt; k++) {
                        if (tvars[k].set == set && tvars[k].addr_binding == addr_bind) {
                            tbl_var_id = tvars[k].tbl_var_id;
                            break;
                        }
                    }
                    if (!tbl_var_id) {
                        if (tvar_cnt == tvar_cap) {
                            uint32_t nc = tvar_cap ? tvar_cap * 2 : 8;
                            TblVarEntry *nt = (TblVarEntry *)realloc(tvars, nc * sizeof(*nt));
                            if (!nt) { ok = false; break; }
                            tvars = nt; tvar_cap = nc;
                        }
                        tbl_var_id = next_id++;
                        tvars[tvar_cnt++] = (TblVarEntry){ set, addr_bind, tbl_var_id };
                    }

                    /* Ensure StructMapEntry */
                    uint32_t psb_struct_ptr = 0;
                    for (uint32_t k = 0; k < smap_cnt; k++) {
                        if (smaps[k].orig_struct_ty == st_ty) {
                            psb_struct_ptr = smaps[k].psb_struct_ptr;
                            break;
                        }
                    }
                    if (!psb_struct_ptr) {
                        if (smap_cnt == smap_cap) {
                            uint32_t nc = smap_cap ? smap_cap * 2 : 8;
                            StructMapEntry *ns = (StructMapEntry *)realloc(smaps, nc * sizeof(*ns));
                            if (!ns) { ok = false; break; }
                            smaps = ns; smap_cap = nc;
                        }
                        uint32_t psb_st = (ty_is_block[st_ty] && sc == SC_STORAGE_BUFFER) ? st_ty : next_id++;
                        psb_struct_ptr = next_id++;
                        smaps[smap_cnt++] = (StructMapEntry){ st_ty, psb_st, psb_struct_ptr };
                    }

                    /* Ensure ElemPtrEntry */
                    uint32_t psb_elem_ptr = 0;
                    for (uint32_t k = 0; k < emap_cnt; k++) {
                        if (emaps[k].elem_ty == elem_ty) {
                            psb_elem_ptr = emaps[k].psb_elem_ptr;
                            break;
                        }
                    }
                    if (!psb_elem_ptr) {
                        if (emap_cnt == emap_cap) {
                            uint32_t nc = emap_cap ? emap_cap * 2 : 8;
                            ElemPtrEntry *ne = (ElemPtrEntry *)realloc(emaps, nc * sizeof(*ne));
                            if (!ne) { ok = false; break; }
                            emaps = ne; emap_cap = nc;
                        }
                        psb_elem_ptr = next_id++;
                        emaps[emap_cnt++] = (ElemPtrEntry){ elem_ty, psb_elem_ptr };
                    }

                    if (site_cnt == site_cap) {
                        uint32_t nc = site_cap ? site_cap * 2 : 16;
                        RewriteSite *nr = (RewriteSite *)realloc(sites, nc * sizeof(*nr));
                        if (!nr) { ok = false; break; }
                        sites = nr; site_cap = nc;
                    }
                    sites[site_cnt++] = (RewriteSite){
                        (uint32_t)i, pwi, ac_off, var_id, st_ty, elem_ty,
                        set, addr_bind, tbl_var_id, psb_struct_ptr, psb_elem_ptr
                    };
                }
            }
        }
        i += wc;
    }

    if (!ok || site_cnt == 0) {
        free(def_off); free(var_set); free(var_bind);
        free(var_has_set); free(var_has_bind); free(ty_is_block);
        free(sites); free(smaps); free(emaps); free(tvars);
        return false;
    }

    /* Allocate fresh helper IDs for address-table types & constants */
    uint32_t id_u32 = existing_u32 ? existing_u32 : next_id++;
    uint32_t id_v2u32 = existing_v2u32 ? existing_v2u32 : next_id++;
    uint32_t id_rt_v2u32 = next_id++;
    uint32_t id_tbl_struct = next_id++;
    uint32_t id_ptr_sb_tbl = next_id++;
    uint32_t id_ptr_sb_v2u32 = next_id++;
    uint32_t id_u32_zero = next_id++;

    bool need_psb_ext = (words[1] < SPV_VERSION_1_5) &&
                        !has_spv_extension(words, nwords, "SPV_KHR_physical_storage_buffer");
    /* If any struct clone is needed, place types right before first_func so all member types exist */
    BdaWb wb = {0};
    wb_reserve(&wb, nwords + 128u + (size_t)site_cnt * 24u);
    wb_push_n(&wb, words, 5u);

    uint32_t next_site = 0;
    for (size_t i = 5; i < nwords && !wb.oom; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;

        /* Rewrite OpMemoryModel addressing model -> PhysicalStorageBuffer64 */
        if (i == mm_pos) {
            wb_push(&wb, (3u << 16) | OP_MEMORY_MODEL);
            wb_push(&wb, ADDR_MODEL_PSB64);
            wb_push(&wb, words[i + 2]);
        } else if (op == OP_ENTRY_POINT && words[1] >= SPV_VERSION_1_4) {
            /* SPIR-V 1.4+: list newly added StorageBuffer globals in OpEntryPoint interface */
            uint32_t new_wc = wc + tvar_cnt;
            wb_push(&wb, (new_wc << 16) | op);
            wb_push_n(&wb, &words[i + 1], wc - 1u);
            for (uint32_t k = 0; k < tvar_cnt; k++) wb_push(&wb, tvars[k].tbl_var_id);
        } else if (next_site < site_cnt && i == sites[next_site].atomic_off) {
            /* Emit BDA lookup sequence right before the OpAtomic* */
            const RewriteSite *s = &sites[next_site++];
            uint32_t ac_wc = words[s->ac_off] >> 16;
            uint32_t arr_idx_id = words[s->ac_off + 4];
            uint32_t rest_cnt = ac_wc - 5u;
            uint32_t id_tbl_ac = next_id++;
            uint32_t id_addr = next_id++;
            uint32_t id_base = next_id++;
            uint32_t id_new_ptr = next_id++;

            /* %id_tbl_ac = OpAccessChain %id_ptr_sb_v2u32 %tbl_var_id %id_u32_zero %arr_idx_id */
            wb_push(&wb, (6u << 16) | OP_ACCESS_CHAIN);
            wb_push(&wb, id_ptr_sb_v2u32);
            wb_push(&wb, id_tbl_ac);
            wb_push(&wb, s->tbl_var_id);
            wb_push(&wb, id_u32_zero);
            wb_push(&wb, arr_idx_id);

            /* %id_addr = OpLoad %id_v2u32 %id_tbl_ac */
            wb_push(&wb, (4u << 16) | OP_LOAD);
            wb_push(&wb, id_v2u32);
            wb_push(&wb, id_addr);
            wb_push(&wb, id_tbl_ac);

            /* %id_base = OpBitcast %psb_struct_ptr %id_addr */
            wb_push(&wb, (4u << 16) | OP_BITCAST);
            wb_push(&wb, s->psb_struct_ptr);
            wb_push(&wb, id_base);
            wb_push(&wb, id_addr);

            /* %id_new_ptr = OpAccessChain %psb_elem_ptr %id_base %rest... */
            wb_push(&wb, ((4u + rest_cnt) << 16) | OP_ACCESS_CHAIN);
            wb_push(&wb, s->psb_elem_ptr);
            wb_push(&wb, id_new_ptr);
            wb_push(&wb, id_base);
            if (rest_cnt > 0u) wb_push_n(&wb, &words[s->ac_off + 5], rest_cnt);

            /* Re-emit OpAtomic* with replaced pointer operand */
            for (uint32_t w = 0; w < wc; w++) {
                wb_push(&wb, (w == s->ptr_word_idx) ? id_new_ptr : words[i + w]);
            }
        } else {
            wb_push_n(&wb, &words[i], wc);
        }

        size_t end_i = i + wc;

        /* Insert PhysicalStorageBufferAddresses capability after existing capabilities */
        if (end_i == cap_end && !has_psb_cap) {
            wb_push(&wb, (2u << 16) | OP_CAPABILITY);
            wb_push(&wb, CAP_PSB_ADDRESSES);
            has_psb_cap = true;
        }
        /* Insert SPV_KHR_physical_storage_buffer extension for SPIR-V < 1.5 */
        if (end_i == ext_end && need_psb_ext) {
            static const char ext_str[] = "SPV_KHR_physical_storage_buffer";
            uint32_t sw[8] = {0};
            memcpy(sw, ext_str, sizeof(ext_str));
            wb_push(&wb, (9u << 16) | OP_EXTENSION);
            wb_push_n(&wb, sw, 8u);
            need_psb_ext = false;
        }
        /* Insert new decorations at end of annotation section */
        if (end_i == dec_end && (dec_end > ep_end || dec_end == 5)) {
            /* OpDecorate %id_rt_v2u32 ArrayStride 8 */
            wb_push(&wb, (4u << 16) | OP_DECORATE);
            wb_push(&wb, id_rt_v2u32);
            wb_push(&wb, DEC_ARRAY_STRIDE);
            wb_push(&wb, 8u);
            /* OpDecorate %id_tbl_struct Block */
            wb_push(&wb, (3u << 16) | OP_DECORATE);
            wb_push(&wb, id_tbl_struct);
            wb_push(&wb, DEC_BLOCK);
            /* OpMemberDecorate %id_tbl_struct 0 Offset 0 */
            wb_push(&wb, (5u << 16) | OP_MEMBER_DECORATE);
            wb_push(&wb, id_tbl_struct);
            wb_push(&wb, 0u);
            wb_push(&wb, DEC_OFFSET);
            wb_push(&wb, 0u);
            /* Address-table variable decorations */
            for (uint32_t k = 0; k < tvar_cnt; k++) {
                wb_push(&wb, (4u << 16) | OP_DECORATE);
                wb_push(&wb, tvars[k].tbl_var_id);
                wb_push(&wb, DEC_DESCRIPTOR_SET);
                wb_push(&wb, tvars[k].set);
                wb_push(&wb, (4u << 16) | OP_DECORATE);
                wb_push(&wb, tvars[k].tbl_var_id);
                wb_push(&wb, DEC_BINDING);
                wb_push(&wb, tvars[k].addr_binding);
                wb_push(&wb, (3u << 16) | OP_DECORATE);
                wb_push(&wb, tvars[k].tbl_var_id);
                wb_push(&wb, DEC_NON_WRITABLE);
            }
            /* Clone Block + MemberDecorate layout decorations for any legacy BufferBlock struct */
            for (uint32_t k = 0; k < smap_cnt; k++) {
                if (smaps[k].psb_struct_ty == smaps[k].orig_struct_ty) continue;
                wb_push(&wb, (3u << 16) | OP_DECORATE);
                wb_push(&wb, smaps[k].psb_struct_ty);
                wb_push(&wb, DEC_BLOCK);
                for (size_t d = ep_end; d < dec_end; ) {
                    uint32_t dwc = words[d] >> 16;
                    uint32_t dop = words[d] & 0xffffu;
                    if (!dwc || d + dwc > dec_end) break;
                    if (dop == OP_MEMBER_DECORATE && dwc >= 4u && words[d + 1] == smaps[k].orig_struct_ty) {
                        uint32_t mdec = words[d + 3];
                        if (mdec == DEC_OFFSET || mdec == 5u /* ColMajor */ ||
                            mdec == 4u /* RowMajor */ || mdec == 7u /* MatrixStride */) {
                            wb_push(&wb, (dwc << 16) | OP_MEMBER_DECORATE);
                            wb_push(&wb, smaps[k].psb_struct_ty);
                            wb_push_n(&wb, &words[d + 2], dwc - 2u);
                        }
                    }
                    d += dwc;
                }
            }
            dec_end = 0; /* mark emitted */
        }
        /* Insert new types, constant, and address-table OpVariables right before first OpFunction */
        if (end_i == first_func) {
            /* If no annotations existed at all, decorations were handled only if dec_end > 0 */
            if (!existing_u32) {
                wb_push(&wb, (4u << 16) | OP_TYPE_INT);
                wb_push(&wb, id_u32);
                wb_push(&wb, 32u);
                wb_push(&wb, 0u);
            }
            if (!existing_v2u32) {
                wb_push(&wb, (4u << 16) | OP_TYPE_VECTOR);
                wb_push(&wb, id_v2u32);
                wb_push(&wb, id_u32);
                wb_push(&wb, 2u);
            }
            wb_push(&wb, (3u << 16) | OP_TYPE_RUNTIME_ARRAY);
            wb_push(&wb, id_rt_v2u32);
            wb_push(&wb, id_v2u32);
            wb_push(&wb, (3u << 16) | OP_TYPE_STRUCT);
            wb_push(&wb, id_tbl_struct);
            wb_push(&wb, id_rt_v2u32);
            wb_push(&wb, (4u << 16) | OP_TYPE_POINTER);
            wb_push(&wb, id_ptr_sb_tbl);
            wb_push(&wb, SC_STORAGE_BUFFER);
            wb_push(&wb, id_tbl_struct);
            wb_push(&wb, (4u << 16) | OP_TYPE_POINTER);
            wb_push(&wb, id_ptr_sb_v2u32);
            wb_push(&wb, SC_STORAGE_BUFFER);
            wb_push(&wb, id_v2u32);
            wb_push(&wb, (4u << 16) | OP_CONSTANT);
            wb_push(&wb, id_u32);
            wb_push(&wb, id_u32_zero);
            wb_push(&wb, 0u);

            for (uint32_t k = 0; k < smap_cnt; k++) {
                if (smaps[k].psb_struct_ty != smaps[k].orig_struct_ty) {
                    uint32_t so = def_off[smaps[k].orig_struct_ty];
                    uint32_t swc = words[so] >> 16;
                    wb_push(&wb, (swc << 16) | OP_TYPE_STRUCT);
                    wb_push(&wb, smaps[k].psb_struct_ty);
                    if (swc > 2u) wb_push_n(&wb, &words[so + 2], swc - 2u);
                }
                wb_push(&wb, (4u << 16) | OP_TYPE_POINTER);
                wb_push(&wb, smaps[k].psb_struct_ptr);
                wb_push(&wb, SC_PSB);
                wb_push(&wb, smaps[k].psb_struct_ty);
            }
            for (uint32_t k = 0; k < emap_cnt; k++) {
                wb_push(&wb, (4u << 16) | OP_TYPE_POINTER);
                wb_push(&wb, emaps[k].psb_elem_ptr);
                wb_push(&wb, SC_PSB);
                wb_push(&wb, emaps[k].elem_ty);
            }
            for (uint32_t k = 0; k < tvar_cnt; k++) {
                wb_push(&wb, (4u << 16) | OP_VARIABLE);
                wb_push(&wb, id_ptr_sb_tbl);
                wb_push(&wb, tvars[k].tbl_var_id);
                wb_push(&wb, SC_STORAGE_BUFFER);
            }
        }

        i = end_i;
    }

    free(def_off); free(var_set); free(var_bind);
    free(var_has_set); free(var_has_bind); free(ty_is_block);
    free(sites); free(smaps); free(emaps); free(tvars);

    if (wb.oom || next_site != site_cnt) {
        free(wb.data);
        return false;
    }
    wb.data[3] = next_id;
    *out_words = wb.data;
    *out_size_bytes = wb.len * sizeof(uint32_t);
    return true;
}
