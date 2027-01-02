#ifndef SHADER_MOD_H
#define SHADER_MOD_H

#include <stdbool.h>
#include <vulkan/vulkan.h>

void smod_init_dev_funcs(VkDevice dev);
void smod_on_destroy_device(VkDevice dev);

bool smod_maybe_rewrite_stage_bda(VkDevice dev, VkPipelineLayout layout,
                                  VkPipelineShaderStageCreateInfo *ioStage);

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateShaderModule(
    VkDevice dev, const VkShaderModuleCreateInfo *ci,
    const VkAllocationCallbacks *a, VkShaderModule *out);
VKAPI_ATTR void VKAPI_CALL m13_DestroyShaderModule(
    VkDevice dev, VkShaderModule mod, const VkAllocationCallbacks *a);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreateComputePipelines(
    VkDevice dev, VkPipelineCache cache, uint32_t n,
    const VkComputePipelineCreateInfo *cis, const VkAllocationCallbacks *a, VkPipeline *out);

#endif /* SHADER_MOD_H */
