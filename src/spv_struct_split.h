#ifndef M13_SPV_STRUCT_SPLIT_H
#define M13_SPV_STRUCT_SPLIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Workaround for Huawei Bisheng GPU compiler (libbishenggpucompiler_v200.so) bug:
 * For any Block/BufferBlock OpTypeStruct with > 256 members, Bisheng drops
 * OpMemberDecorate Offset annotations for member index >= 256 and falls back
 * to packed natural alignment (causing -136..-172 byte drift on iris_FrameUniforms).
 *
 * This pass transparently splits any > 256-member Block/BufferBlock OpTypeStruct
 * into nested sub-structs (each <= 256 members, 16-byte aligned sub-struct offsets)
 * while preserving the exact binary UBO/SSBO memory layout and rewriting affected
 * OpMemberName / OpMemberDecorate / OpAccessChain instructions.
 *
 * Fast path: if no Block/BufferBlock struct has > 256 members, returns false
 * immediately with zero heap allocations.
 *
 * On rewrite: allocates *out_words (caller must free()) and sets *out_size_bytes.
 */
bool m13_spv_split_large_structs(const uint32_t *words, size_t size_bytes,
                                 uint32_t **out_words, size_t *out_size_bytes);

#endif /* M13_SPV_STRUCT_SPLIT_H */
