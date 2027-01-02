#ifndef M13_COMMON_H
#define M13_COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <vulkan/vulkan.h>

#define M13_BUCKETS 256u

static inline uint32_t m13_bucket(uint64_t h) {
    h ^= h >> 17;
    h *= 0xed5ad4bbULL;
    return (uint32_t)((h ^ (h >> 11)) & (M13_BUCKETS - 1u));
}

enum M13StatIdx {
    M13_STAT_PUSH_CALLS   = 0,
    M13_STAT_PUSH_WRITES  = 1,
    M13_STAT_PUSH_REEMIT  = 2,
    M13_STAT_PUSH_RESET   = 3,
    M13_STAT_BIND_DS      = 4,
    M13_STAT_PUSH_ERR     = 5,
    M13_STAT_DRAW         = 6,
    M13_STAT_DRAW_IDX     = 7,
    M13_STAT_DRAW_IND     = 8,
    M13_STAT_DRAW_IIND    = 9,
    M13_STAT_DIV_EXP_D    = 10,
    M13_STAT_DIV_EXP_I    = 11,
    M13_STAT_DIV_MISS     = 12,
    M13_STAT_PIPE_ERR     = 13,
    M13_STAT_SUBMIT       = 14,
    M13_STAT_FMT_SUBST    = 15,
    M13_STAT_DUMP_SEQ     = 16,
    M13_STAT_SYNC_PRES    = 17,
    M13_STAT_SPV_SPLIT    = 18,
    M13_STAT_EMPTY_RP     = 19,
    M13_STAT_GS_IND_SPLIT = 20,
    M13_STAT_GS_IND_DIR   = 21,
    M13_STAT_SPV_AC       = 22,
    M13_STAT_DSL_FIX      = 23,
    M13_STAT_BDA_FIX      = 24,
    M13_STAT_COUNT        = 25
};

extern uint32_t g_m13_stats[M13_STAT_COUNT];

static inline void m13_inc_stat(int idx) {
    __sync_fetch_and_add(&g_m13_stats[idx], 1);
}

static inline void m13_add_stat(int idx, uint32_t n) {
    __sync_fetch_and_add(&g_m13_stats[idx], n);
}

void m13_stat_tick(void);
void m13_log_msg(const char *s);

/* Core vendor dispatch & device bootstrap helpers (implemented in maleoon_fcl.c) */
PFN_vkVoidFunction m13_real_inst_proc(const char *name);
PFN_vkVoidFunction m13_real_dev_proc(VkDevice dev, const char *name);
VkDevice m13_get_first_dev(void);
void m13_init_all_dev_funcs(VkDevice dev);
void m13_on_device_created(VkDevice dev);

#endif /* M13_COMMON_H */
