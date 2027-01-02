#pragma once
#include <vulkan/vulkan.h>

void div_init(PFN_vkGetDeviceProcAddr realGdpa);
VkResult div_CreateGraphicsPipelines(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo *cis, const VkAllocationCallbacks *a, VkPipeline *out);
void div_DestroyPipeline(VkDevice dev, VkPipeline p, const VkAllocationCallbacks *a);
void div_CmdBindPipeline(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline p);
void div_CmdBindVertexBuffers(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkBuffer *bufs, const VkDeviceSize *offs);
void div_on_bind_vertex_buffers(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkBuffer *bufs, const VkDeviceSize *offs);
void div_on_execute_commands(VkCommandBuffer primaryCb, uint32_t count, const VkCommandBuffer *pSecondary);
void div_CmdDraw(VkCommandBuffer cb, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance);
void div_CmdDrawIndexed(VkCommandBuffer cb, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance);
void div_on_create_command_pool(VkDevice dev, VkCommandPool pool, uint32_t queueFamilyIndex);
void div_on_allocate_cbs(VkDevice dev, VkCommandPool pool, const VkCommandBuffer *cbs, uint32_t count);
void div_on_begin_cb(VkCommandBuffer cb);
void div_on_end_cb(VkCommandBuffer cb);
void div_on_free_cbs(VkDevice dev, const VkCommandBuffer *cbs, uint32_t count);
void div_on_reset_command_pool(VkDevice dev, VkCommandPool pool);
void div_on_destroy_command_pool(VkDevice dev, VkCommandPool pool);
void div_on_destroy_device(VkDevice dev);
VkResult div_QueueSubmit(VkQueue q, uint32_t count, const VkSubmitInfo *sis, VkFence f);
VkResult div_QueueSubmit2(VkQueue q, uint32_t count, const VkSubmitInfo2 *sis, VkFence f);
PFN_vkVoidFunction div_GetDeviceProcAddr(VkDevice dev, const char *name);
void div_CmdDrawIndirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, uint32_t drawCount, uint32_t stride);
void div_CmdDrawIndexedIndirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, uint32_t drawCount, uint32_t stride);
void div_CmdDrawIndirectCount(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride);
void div_CmdDrawIndexedIndirectCount(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t stride);
extern uint32_t g_m13_stats[24];
void m13_stat_tick(void);
