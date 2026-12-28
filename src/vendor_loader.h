#ifndef M13_VENDOR_LOADER_H
#define M13_VENDOR_LOADER_H

#include <stddef.h>

/*
 * Load the vendor Maleoon Vulkan ICD without bundling proprietary blobs.
 *
 * Resolution order:
 *  1. M13_VENDOR_LIB env var (explicit absolute path)
 *  2. Local bundled libhvgr_vendor_orig.so next to libmaleoon_wrap.so
 *     (legacy compatibility mode, skipped when M13_PREFER_SYSTEM_VENDOR=1)
 *  3. System SP-HAL driver via sphal namespace + ANDROID_DLEXT_USE_LIBRARY_FD
 *     using a non-"vulkan." virtual name to avoid FCL hook recursion:
 *       /vendor/lib64/hw/vulkan.<ro.hardware.vulkan>.so
 *       /odm/lib64/hw/vulkan.<ro.hardware.vulkan>.so
 *       /vendor/lib64/hw/vulkan.hvgr_{v200,v300,v350}.so
 *       /odm/lib64/hw/vulkan.hvgr_v200.so
 *
 * self_gipa is used to guard against accidental self-recursion.
 */
void *m13_load_vendor_icd(const void *self_gipa, char *out_desc, size_t out_desc_sz);

/*
 * Unlock the vendor vkCreateDevice feature validator in-memory (private COW page)
 * so hardware-supported vertexPipelineStoresAndAtomics passes device creation.
 * Uses a strict ARM64 semantic opcode scan over PT_LOAD PF_X segments and only
 * patches when a unique unambiguous match is found (idempotent across reloads).
 */
void m13_unlock_vendor_validator(void *vendor_base);

#endif /* M13_VENDOR_LOADER_H */
