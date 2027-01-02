#ifndef M13_SPV_SSBO_ATOMIC_BDA_H
#define M13_SPV_SSBO_ATOMIC_BDA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct M13BdaBindingMap {
    uint32_t set;
    uint32_t binding;
    uint32_t addrBinding;
} M13BdaBindingMap;

/* Zero-allocation fast-path scan: returns true if the SPIR-V module contains any
 * OpAtomic* targeting a StorageBuffer or Uniform(BufferBlock) descriptor array
 * (OpTypeArray / OpTypeRuntimeArray). */
bool m13_spv_has_ssbo_array_atomic(const uint32_t *words, size_t size_bytes);

/* Rewrites OpAtomic* targeting mapped SSBO descriptor arrays to use
 * PhysicalStorageBuffer64 (BDA) pointers loaded from shadow uvec2 address tables.
 * Preserves all non-atomic OpLoad/OpStore on the original descriptor array.
 * Returns true and allocates *out_words (caller frees) iff at least one site was rewritten. */
bool m13_spv_rewrite_ssbo_array_atomic_bda(const uint32_t *words, size_t size_bytes,
                                           const M13BdaBindingMap *maps, uint32_t mapCount,
                                           uint32_t **out_words, size_t *out_size_bytes);

#endif /* M13_SPV_SSBO_ATOMIC_BDA_H */
