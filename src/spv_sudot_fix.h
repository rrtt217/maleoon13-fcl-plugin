#ifndef M13_SPV_SUDOT_FIX_H
#define M13_SPV_SUDOT_FIX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Workaround for Huawei Bisheng GPU compiler (libbishenggpucompiler_v200.so):
 * Bisheng miscompiles OpSUDot / OpSUDotKHR (4452) and OpSUDotAccSat /
 * OpSUDotAccSatKHR (4455) when Vector 1 / Vector 2 are 16-bit integer vectors
 * (v2i16 / v3i16 / v4i16 -> 32-bit integer output):
 *   1) Bisheng LLVM ISel lowers mul(sext(i16), zext(i16)) into signed*signed
 *      SMUL16, corrupting the upper 16 bits whenever any v2[k] >= 32768.
 *   2) OpSUDotAccSat wraps mod 2^32 instead of saturating to [INT32_MIN, INT32_MAX].
 *
 * This pass transparently lowers v{2,3,4}i16 -> i32/u32 OpSUDot and
 * OpSUDotAccSat into exact 32-bit SPIR-V arithmetic (without requiring Int64):
 *   - Per-component product avoids mul(sext, zext) completely by decomposing
 *     zext(b) = sext(b) + ((sext(b) < 0) ? 65536 : 0):
 *       pk = sext(a) * sext(b) + ((sext(a) & (sext(b) >>a 31)) << 16)
 *   - OpSUDotAccSat: exact 64-bit signed (lo, hi) accumulation of acc + sum_k(pk)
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
