#include "spv_ac_merge.h"

#include <stdlib.h>
#include <string.h>

#define SPV_MAGIC                   0x07230203u
#define OP_FUNCTION                 54u
#define OP_ACCESS_CHAIN             65u
#define OP_IN_BOUNDS_ACCESS_CHAIN   66u
#define OP_DECORATE                 71u
#define OP_MEMBER_DECORATE          72u
#define OP_COPY_OBJECT              83u
#define OP_DECORATE_ID              332u
#define OP_DECORATE_STRING          5632u
#define OP_MEMBER_DECORATE_STRING   5633u
#define DEC_NON_UNIFORM             5300u

#define AC_MAX_CHAIN_DEPTH          64u
#define AC_MAX_MERGED_WORDS         60000u

typedef struct {
    uint32_t *data;
    size_t    len;
    size_t    cap;
    bool      oom;
} AcWordBuf;

static void ac_wb_reserve(AcWordBuf *wb, size_t extra) {
    if (wb->oom) return;
    if (wb->len + extra <= wb->cap) return;
    size_t ncap = wb->cap ? wb->cap : 1024;
    while (ncap < wb->len + extra) ncap *= 2;
    uint32_t *nd = (uint32_t *)realloc(wb->data, ncap * sizeof(uint32_t));
    if (!nd) { wb->oom = true; return; }
    wb->data = nd;
    wb->cap = ncap;
}

static void ac_wb_push(AcWordBuf *wb, uint32_t w) {
    ac_wb_reserve(wb, 1);
    if (!wb->oom) wb->data[wb->len++] = w;
}

static void ac_wb_push_n(AcWordBuf *wb, const uint32_t *src, size_t n) {
    if (n == 0) return;
    ac_wb_reserve(wb, n);
    if (!wb->oom) {
        memcpy(wb->data + wb->len, src, n * sizeof(uint32_t));
        wb->len += n;
    }
}

typedef struct {
    uint32_t anc_offs[AC_MAX_CHAIN_DEPTH];
    uint32_t anc_cnt;
    uint32_t root_base;
    uint32_t merged_op;
    uint32_t merged_wc;
    bool     inherited_nonuniform;
} AcChain;

static bool resolve_ac_chain(const uint32_t *words, uint32_t bound,
                             const uint32_t *def_off, const uint8_t *is_nonuniform,
                             size_t inst_off, AcChain *out) {
    uint32_t w0 = words[inst_off];
    uint32_t wc = w0 >> 16;
    uint32_t op = w0 & 0xffffu;
    if (wc < 4u) return false;

    uint32_t orig_base = words[inst_off + 3];
    uint32_t cur_base = orig_base;
    bool inh_nu = false;
    uint32_t anc_cnt = 0;

    for (uint32_t steps = 0; steps < AC_MAX_CHAIN_DEPTH; steps++) {
        if (cur_base >= bound) break;
        uint32_t poff = def_off[cur_base];
        if (poff == 0 || (size_t)poff == inst_off) break;

        uint32_t pw0 = words[poff];
        uint32_t pwc = pw0 >> 16;
        uint32_t pop = pw0 & 0xffffu;

        if (pop == OP_COPY_OBJECT && pwc == 4u) {
            if (is_nonuniform && is_nonuniform[cur_base]) inh_nu = true;
            uint32_t next_base = words[poff + 3];
            if (next_base == cur_base) break;
            cur_base = next_base;
            continue;
        }

        if ((pop == OP_ACCESS_CHAIN || pop == OP_IN_BOUNDS_ACCESS_CHAIN) && pwc >= 4u) {
            bool dup = false;
            for (uint32_t k = 0; k < anc_cnt; k++) {
                if (out->anc_offs[k] == poff) { dup = true; break; }
            }
            if (dup || anc_cnt >= AC_MAX_CHAIN_DEPTH) break;
            out->anc_offs[anc_cnt++] = poff;
            if (is_nonuniform && is_nonuniform[cur_base]) inh_nu = true;
            cur_base = words[poff + 3];
            continue;
        }

        break;
    }

    /* Nothing chained, no OpCopyObject alias, and already OpAccessChain (65) */
    if (anc_cnt == 0 && cur_base == orig_base && op != OP_IN_BOUNDS_ACCESS_CHAIN) return false;

    size_t merged_wc = (size_t)wc;
    for (uint32_t k = 0; k < anc_cnt; k++) {
        uint32_t pwc = words[out->anc_offs[k]] >> 16;
        merged_wc += (size_t)(pwc - 4u);
    }
    if (merged_wc > AC_MAX_MERGED_WORDS) return false;

    out->anc_cnt = anc_cnt;
    out->root_base = cur_base;
    /* Always emit OpAccessChain (65): Bisheng omits 0x42 (OpInBoundsAccessChain) in 9+ frontend checks */
    out->merged_op = OP_ACCESS_CHAIN;
    out->merged_wc = (uint32_t)merged_wc;
    out->inherited_nonuniform = inh_nu;
    return true;
}

bool m13_spv_combine_access_chains(const uint32_t *words, size_t size_bytes,
                                   uint32_t **out_words, size_t *out_size_bytes) {
    if (!words || !out_words || !out_size_bytes) return false;
    if (size_bytes < 20 || (size_bytes & 3u) != 0) return false;
    if (words[0] != SPV_MAGIC) return false;

    size_t nwords = size_bytes >> 2;
    uint32_t bound = words[3];
    if (bound == 0 || bound > (1u << 24)) return false;

    /* Fast path (zero heap allocation): validate stream, locate OpFunction & decorations, count ACs */
    size_t first_func_pos = nwords;
    size_t last_decor_end = 5;
    uint32_t ac_count = 0;
    uint32_t ib_count = 0;
    uint32_t copy_count = 0;
    bool has_nonuniform_decor = false;

    for (size_t i = 5; i < nwords; ) {
        uint32_t w0 = words[i];
        uint32_t wc = w0 >> 16;
        uint32_t op = w0 & 0xffffu;
        if (wc == 0 || i + wc > nwords) return false;

        if (first_func_pos == nwords) {
            if (op == OP_FUNCTION) {
                first_func_pos = i;
            } else if (op == OP_DECORATE || op == OP_MEMBER_DECORATE ||
                       op == OP_DECORATE_ID || op == OP_DECORATE_STRING ||
                       op == OP_MEMBER_DECORATE_STRING) {
                last_decor_end = i + wc;
                if (op == OP_DECORATE && wc >= 3u && words[i + 2] == DEC_NON_UNIFORM) {
                    has_nonuniform_decor = true;
                }
            }
        } else {
            if ((op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN) && wc >= 4u) {
                ac_count++;
                if (op == OP_IN_BOUNDS_ACCESS_CHAIN) ib_count++;
            } else if (op == OP_COPY_OBJECT && wc == 4u) {
                copy_count++;
            }
        }
        i += wc;
    }

    /* Fast bailout when no OpInBoundsAccessChain and no possible chained AC / CopyObject base */
    if (first_func_pos >= nwords || ac_count == 0 ||
        (ib_count == 0 && ac_count < 2u && copy_count == 0)) {
        return false;
    }

    /* Pass 1: index OpAccessChain / OpInBoundsAccessChain / OpCopyObject definitions */
    uint32_t *def_off = (uint32_t *)calloc(bound, sizeof(uint32_t));
    if (!def_off) return false;

    uint8_t *is_nonuniform = NULL;
    uint8_t *add_nonuniform = NULL;
    if (has_nonuniform_decor) {
        is_nonuniform = (uint8_t *)calloc(bound, 1);
        add_nonuniform = (uint8_t *)calloc(bound, 1);
        if (!is_nonuniform || !add_nonuniform) {
            free(def_off); free(is_nonuniform); free(add_nonuniform);
            return false;
        }
        for (size_t i = 5; i < first_func_pos; ) {
            uint32_t wc = words[i] >> 16;
            uint32_t op = words[i] & 0xffffu;
            if (op == OP_DECORATE && wc >= 3u && words[i + 2] == DEC_NON_UNIFORM) {
                uint32_t tid = words[i + 1];
                if (tid < bound) is_nonuniform[tid] = 1;
            }
            i += wc;
        }
    }

    for (size_t i = first_func_pos; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if (((op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN) && wc >= 4u) ||
            (op == OP_COPY_OBJECT && wc == 4u)) {
            uint32_t rid = words[i + 2];
            if (rid < bound) def_off[rid] = (uint32_t)i;
        }
        i += wc;
    }

    /* Check whether any access chain actually needs flattening before allocating output */
    bool need_rewrite = false;
    uint32_t extra_nu_count = 0;
    for (size_t i = first_func_pos; i < nwords; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if ((op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN) && wc >= 4u) {
            AcChain ch;
            if (resolve_ac_chain(words, bound, def_off, is_nonuniform, i, &ch)) {
                need_rewrite = true;
                if (ch.inherited_nonuniform && is_nonuniform && add_nonuniform) {
                    uint32_t rid = words[i + 2];
                    if (rid < bound && !is_nonuniform[rid] && !add_nonuniform[rid]) {
                        add_nonuniform[rid] = 1;
                        extra_nu_count++;
                    }
                }
            }
        }
        i += wc;
    }

    if (!need_rewrite) {
        free(def_off);
        free(is_nonuniform);
        free(add_nonuniform);
        return false;
    }

    /* Pass 2: single linear emit into AcWordBuf (zero per-instruction allocations) */
    AcWordBuf out = {0};
    ac_wb_reserve(&out, nwords + (size_t)extra_nu_count * 3u + 64u);

    if (extra_nu_count > 0 && last_decor_end > 5 && last_decor_end <= first_func_pos) {
        ac_wb_push_n(&out, words, last_decor_end);
        for (uint32_t id = 0; id < bound; id++) {
            if (add_nonuniform[id]) {
                ac_wb_push(&out, (3u << 16) | OP_DECORATE);
                ac_wb_push(&out, id);
                ac_wb_push(&out, DEC_NON_UNIFORM);
            }
        }
        ac_wb_push_n(&out, words + last_decor_end, first_func_pos - last_decor_end);
    } else {
        ac_wb_push_n(&out, words, first_func_pos);
    }

    for (size_t i = first_func_pos; i < nwords && !out.oom; ) {
        uint32_t wc = words[i] >> 16;
        uint32_t op = words[i] & 0xffffu;
        if ((op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN) && wc >= 4u) {
            AcChain ch;
            if (resolve_ac_chain(words, bound, def_off, is_nonuniform, i, &ch)) {
                ac_wb_push(&out, (ch.merged_wc << 16) | ch.merged_op);
                ac_wb_push(&out, words[i + 1]); /* Result Type */
                ac_wb_push(&out, words[i + 2]); /* Result <id> */
                ac_wb_push(&out, ch.root_base); /* Flattened Base */
                for (uint32_t k = ch.anc_cnt; k > 0; k--) {
                    uint32_t poff = ch.anc_offs[k - 1];
                    uint32_t pwc = words[poff] >> 16;
                    ac_wb_push_n(&out, words + poff + 4, (size_t)(pwc - 4u));
                }
                ac_wb_push_n(&out, words + i + 4, (size_t)(wc - 4u));
                i += wc;
                continue;
            }
        }
        ac_wb_push_n(&out, words + i, wc);
        i += wc;
    }

    free(def_off);
    free(is_nonuniform);
    free(add_nonuniform);

    if (out.oom || out.len == 0) {
        free(out.data);
        return false;
    }

    *out_words = out.data;
    *out_size_bytes = out.len * sizeof(uint32_t);
    return true;
}
