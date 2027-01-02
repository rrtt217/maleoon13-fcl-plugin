#ifndef WA_BDA_TABLE_H
#define WA_BDA_TABLE_H

#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "spv/spv_ssbo_atomic_bda.h"

/* Workaround for BiSheng compiler bug (libbishenggpucompiler_v200.so 0x2938030..0x29380e4):
 * OpAtomic* targeting StorageBuffer/Uniform descriptor arrays drops the descriptor-array
 * index and always hits slot [0]. Redirects those atomics through PhysicalStorageBuffer64
 * (BDA) addresses stored in wrapper-managed per-array shadow uvec2 tables.
 * Set M13_NO_SSBO_ARR_ATOMIC_FIX=1 to disable. */

bool wa_bda_enabled(void);
void wa_bda_set_physical_device(VkPhysicalDevice pd);

/* Device feature / buffer / memory tracking */
VkBufferUsageFlags wa_bda_augment_buffer_usage(VkBufferUsageFlags usage);
VkResult wa_bda_allocate_memory(VkDevice dev, PFN_vkAllocateMemory realAlloc,
                                const VkMemoryAllocateInfo *ai,
                                const VkAllocationCallbacks *a, VkDeviceMemory *out);
void wa_bda_on_bind_buffer_memory(VkDevice dev, VkBuffer buf);
void wa_bda_on_destroy_buffer(VkBuffer buf);

/* Descriptor set layout & pipeline layout shadow-table injection (called from push_desc_emul.c) */
VkResult wa_bda_create_dsl(VkDevice dev, PFN_vkCreateDescriptorSetLayout realCreateDsl,
                           const VkDescriptorSetLayoutCreateInfo *sanitizedCi,
                           const VkAllocationCallbacks *a, VkDescriptorSetLayout *out);
void wa_bda_on_destroy_dsl(VkDescriptorSetLayout dsl);
void wa_bda_on_create_pl(VkDevice dev, const VkPipelineLayoutCreateInfo *ci, VkPipelineLayout pl);
void wa_bda_on_destroy_pl(VkPipelineLayout pl);

/* Lookup shadow addrBinding map for a PipelineLayout (returns count written to outMaps) */
bool wa_bda_pl_has_maps(VkPipelineLayout pl);
uint32_t wa_bda_get_pl_maps(VkPipelineLayout pl, M13BdaBindingMap *outMaps, uint32_t cap);

/* Descriptor pool / set allocation & updates (hooked via wa_GetDeviceProcAddr) */
VKAPI_ATTR VkResult VKAPI_CALL wa_bda_CreateDescriptorPool(
    VkDevice dev, const VkDescriptorPoolCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorPool *out);
VKAPI_ATTR VkResult VKAPI_CALL wa_bda_ResetDescriptorPool(
    VkDevice dev, VkDescriptorPool pool, VkDescriptorPoolResetFlags flags);
VKAPI_ATTR void VKAPI_CALL wa_bda_DestroyDescriptorPool(
    VkDevice dev, VkDescriptorPool pool, const VkAllocationCallbacks *a);
VKAPI_ATTR VkResult VKAPI_CALL wa_bda_AllocateDescriptorSets(
    VkDevice dev, const VkDescriptorSetAllocateInfo *ai, VkDescriptorSet *outSets);
VKAPI_ATTR VkResult VKAPI_CALL wa_bda_FreeDescriptorSets(
    VkDevice dev, VkDescriptorPool pool, uint32_t count, const VkDescriptorSet *sets);
void wa_bda_on_update_descriptors(VkDevice dev, uint32_t writeCount,
                                  const VkWriteDescriptorSet *pWrites,
                                  uint32_t copyCount, const VkCopyDescriptorSet *pCopies);

void wa_bda_on_destroy_device(VkDevice dev);

#endif /* WA_BDA_TABLE_H */
