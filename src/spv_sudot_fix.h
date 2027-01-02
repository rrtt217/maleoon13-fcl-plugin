#ifndef M13_SPV_SUDOT_FIX_H
#define M13_SPV_SUDOT_FIX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Workaround for Huawei Bisheng GPU compiler (libbishenggpucompiler_v200.so):
 * Bisheng miscompiles OpSUDot / OpSUDotKHR (4452) and OpSUDotAccSat /
 * OpSUDotAccSatKHR (4455) when Vector 1 / Vector 2 are 16-bit integer vectors
 * (v2i16 / v3i16 / v4i16 -> 32-bit integer output), producing corrupted upper
 * 16 bits in the 32-bit result (signedness mismatch during 16->32 extension).
 *
 * This pass transparently lowers v{2,3,4}i16 -> i32/u32 OpSUDot and
 * OpSUDotAccSat into exact 32-bit SPIR-V arithmetic (without requiring Int64):
 *   - OpSUDot:       sum_k (sext(v1[k]) * zext(v2[k]))
 *   - OpSUDotAccSat: exact 64-bit signed (lo, hi) accumulation of acc + sum_k(...)
 *                    followed by signed 32-bit saturation to [INT32_MIN, INT32_MAX].
 *
 * Fast path: returns false with zero heap allocations when the module contains
 * no OpSUDot / OpSUDotAccSat instructions.
 *
 * On rewrite: allocates *out_words (caller must free()) and sets *out_size_bytes.
 */
bool m13_spv_lower_sudot_i16(const uint32_t *words, size_t size_bytes,
                             uint32_t **out_words, size_t *out_size_bytes);

#endif /* M13_SPV_SUDOT_FIX_H */
