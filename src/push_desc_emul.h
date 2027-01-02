#ifndef PUSH_DESC_EMUL_H
#define PUSH_DESC_EMUL_H

#include <stdint.h>
#include <vulkan/vulkan.h>

void push_init_dev_funcs(VkDevice dev);

void push_on_allocate_cbs(VkDevice dev, VkCommandPool pool, const VkCommandBuffer *cbs, uint32_t count);
void push_on_free_cbs(VkDevice dev, const VkCommandBuffer *cbs, uint32_t count);
void push_on_reset_cb(VkCommandBuffer cb);
void push_on_reset_command_pool(VkDevice dev, VkCommandPool pool);
void push_on_destroy_command_pool(VkDevice dev, VkCommandPool pool);
void push_on_destroy_device(VkDevice dev);

/* Diagnostic helper used by shader_mod compute pipeline failure dump */
void push_dump_layout_info(int fd, VkPipelineLayout pl);

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDescriptorSetLayout(
    VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorSetLayout *out);
VKAPI_ATTR void VKAPI_CALL m13_DestroyDescriptorSetLayout(
    VkDevice dev, VkDescriptorSetLayout layout, const VkAllocationCallbacks *a);
VKAPI_ATTR void VKAPI_CALL m13_GetDescriptorSetLayoutSupport(
    VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci, VkDescriptorSetLayoutSupport *sup);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreatePipelineLayout(
    VkDevice dev, const VkPipelineLayoutCreateInfo *ci,
    const VkAllocationCallbacks *a, VkPipelineLayout *out);
VKAPI_ATTR void VKAPI_CALL m13_DestroyPipelineLayout(
    VkDevice dev, VkPipelineLayout pl, const VkAllocationCallbacks *a);
VKAPI_ATTR void VKAPI_CALL m13_CmdPushDescriptorSetKHR(
    VkCommandBuffer cb, VkPipelineBindPoint bindPoint, VkPipelineLayout pl, uint32_t set,
    uint32_t writeCount, const VkWriteDescriptorSet *pWrites);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDescriptorUpdateTemplate(
    VkDevice dev, const VkDescriptorUpdateTemplateCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorUpdateTemplate *out);
VKAPI_ATTR void VKAPI_CALL m13_DestroyDescriptorUpdateTemplate(
    VkDevice dev, VkDescriptorUpdateTemplate tmpl, const VkAllocationCallbacks *a);
VKAPI_ATTR void VKAPI_CALL m13_CmdPushDescriptorSetWithTemplateKHR(
    VkCommandBuffer cb, VkDescriptorUpdateTemplate tmpl,
    VkPipelineLayout pl, uint32_t set, const void *pData);
VKAPI_ATTR void VKAPI_CALL m13_CmdBindDescriptorSets(
    VkCommandBuffer cb, VkPipelineBindPoint bindPoint, VkPipelineLayout pl,
    uint32_t firstSet, uint32_t count, const VkDescriptorSet *pSets,
    uint32_t dynCount, const uint32_t *pDyn);

#endif /* PUSH_DESC_EMUL_H */
