#ifndef M13_SPV_AC_MERGE_H
#define M13_SPV_AC_MERGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Workarounds for Huawei Bisheng GPU compiler (libbishenggpucompiler_v200.so):
 * 1. Bisheng's SPIR-V frontend only unwraps a single level of OpAccessChain (65) /
 *    OpInBoundsAccessChain (66) when lowering OpAtomic* (0x293804c) and several
 *    other pointer consumers. When SPIR-V contains chained access chains (e.g.
 *    Naga/wgpu emitting %arr = OpAccessChain %ssbo %0 followed by
 *    %elem = OpAccessChain %arr %idx, then OpAtomic* %elem), Bisheng treats the
 *    intermediate pointer %arr as an OpVariable Symbol* (IR opcode 0x42), whose
 *    name field [+0x10] is NULL, crashing CSE hashing at +0x120f594 (SIGSEGV) and
 *    corrupting the target buffer symbol.
 * 2. Bisheng checks only opcode 0x41 (OpAccessChain) — omitting 0x42
 *    (OpInBoundsAccessChain) — in 9+ frontend paths (0x293cd88, 0x2938644,
 *    0x29381a0, 0x2944058, 0x2949c74, 0x294ac7c, 0x294b898, 0x294e070,
 *    0x295266c), silently dropping OpStore writes through OpInBoundsAccessChain.
 *
 * This pass transparently flattens chained OpAccessChain / OpInBoundsAccessChain
 * instructions (including through intermediate OpCopyObject aliases and 0-index
 * chains) into a single OpAccessChain (65) rooted at the base pointer, lowers
 * all OpInBoundsAccessChain (66) to semantically equivalent OpAccessChain (65),
 * and propagates NonUniform (5300) decorations without mutating the input buffer.
 *
 * Fast path: if the module has no OpInBoundsAccessChain and (< 2 access chains
 * with no OpCopyObject), returns false with zero heap allocations; if no access
 * chain needs rewriting, returns false without allocating an output buffer.
 *
 * On rewrite: allocates *out_words (caller must free()) and sets *out_size_bytes.
 */
bool m13_spv_combine_access_chains(const uint32_t *words, size_t size_bytes,
                                   uint32_t **out_words, size_t *out_size_bytes);

#endif /* M13_SPV_AC_MERGE_H */
