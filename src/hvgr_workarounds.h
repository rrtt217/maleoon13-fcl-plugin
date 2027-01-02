#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

/*
 * Transparent workarounds for confirmed logic bugs in Huawei's Maleoon 910
 * vendor ICD (vulkan.hvgr_v200.so):
 *   Bug 1: >= 9 LOAD_OP_LOAD surfaces + 0 draws in RenderPass / NextSubpass /
 *          DynamicRendering emits an orphaned ReadBack BuildBinning job -> GPU reset.
 *   Bug 2: vkCmdDraw[Indexed]Indirect with GS (no TS) accumulates offset quadratically
 *          (base + stride * i * (i - 1) / 2) -> skipped draws / OOB GPU reset;
 *          and every vendor GS indirect draw allocates 3..9 x 128 MB growable GPU VA
 *          (plus 2 x 128 MB eager zone-0x1f RAM when GS output count is non-constant),
 *          exhausting the 512 GB 39-bit GPU VA / RAM -> VK_ERROR_OUT_OF_DEVICE_MEMORY.
 *          Host-written indirect buffers are converted to direct vkCmdDraw[Indexed]
 *          calls (KB-sized allocations, skipping 0-count slots), with per-draw
 *          split fallback for GPU-written indirect buffers / simultaneous CBs.
 *   Bug 4: vkCmdBindVertexBuffers2[EXT] dereferences NULL pStrides (SIGSEGV), wipes
 *          all 16 dynamic stride slots on partial updates, ignores VK_WHOLE_SIZE,
 *          and emits identical strides[attr2bind[i]] to both Position Shader (0x5280)
 *          and Varying Shader (0x6280) HW attribute slots even when TBDR split
 *          assigns different attributes to slot i (fixed via lazy static-stride
 *          pipeline specialization for >=2-binding dynamic-stride pipelines;
 *          M13_NO_DYN_STRIDE_FIX=1 disables). Also restores static scissor/viewport
 *          when vkCmdBindPipeline re-binds the same pipeline (vendor early-returns
 *          at 0xe86c4).
 *   Bug 5: vkCmdBeginRendering ignores pStencilAttachment->clearValue.stencil /
 *          resolveMode when pDepthAttachment != NULL, drops stencil when
 *          pDepthAttachment->imageView == VK_NULL_HANDLE, wipes the unbound
 *          aspect of a combined depth/stencil view when only depth or only
 *          stencil is attached, and corrupts partial hardware tiles outside an
 *          unaligned renderArea to (0,0,0,0) when SUSPENDING/RESUMING is used
 *          with LOAD_OP_LOAD (fixed by splitting suspended/resumed dynamic
 *          rendering passes into independent passes + barrier;
 *          M13_NO_SUSPEND_SPLIT=1 disables).
 *   Bug 6: vkCmdWaitEvents2 drops image barriers 0..N-2, omits srcStageMask for
 *          memory/buffer barriers, and skips wait when dstStageMask == 0; vendor
 *          event wait (0x388e9c) also skips waiting if SetEvent2 (tag 2) is paired
 *          with v1 WaitEvents (tag 1), so SetEvent2/ResetEvent2 are translated to
 *          v1 SetEvent/ResetEvent alongside WaitEvents2.
 *   Bug 7: vkCmdPipelineBarrier2 drops image barrier access/QFOT/subresource fields
 *          and ignores 64-bit AccessFlags2 bits; vkCmdPipelineBarrier early-returns
 *          on VK_PIPELINE_STAGE_NONE (0).
 *   Bug 8: vkCreateDescriptorSetLayout (0x13e110) allocates uninitialized 16B
 *          BindingFlags storage (0x13e5ec) and skips writing pBindingFlags when
 *          bfci->bindingCount == 0 && pBindingFlags != NULL (e.g. Rust/wgpu 0x4),
 *          causing free(garbage) at 0x13e3e0; and when ci->bindingCount > 0 with
 *          bfci->bindingCount == 0 (or pBindingFlags == NULL), add_binding
 *          (0x13ea24) unconditionally dereferences pBindingFlags[i] (SIGSEGV).
 */

void wa_init(PFN_vkGetDeviceProcAddr realGdpa, VkDevice dev);
PFN_vkVoidFunction wa_GetDeviceProcAddr(VkDevice dev, const char *name);

/* Pure read-only-pNext sanitizer for VkDescriptorSetLayoutCreateInfo (Bug 8). */
bool wa_sanitize_dsl_create_info(VkDescriptorSetLayoutCreateInfo *local);

/* Pure read-only-pNext sanitizer for VkCommandBufferBeginInfo inheritance flags (Bug 5e). */
bool wa_sanitize_begin_cb_info(const VkCommandBufferBeginInfo *orig,
                               VkCommandBufferBeginInfo *outBi,
                               VkCommandBufferInheritanceInfo *outInh,
                               VkCommandBufferInheritanceRenderingInfo *outInhRend);

/* Resource & lifecycle hooks called by maleoon_fcl.c and divisor_emul.c */
void wa_on_create_render_pass(VkDevice dev, const VkRenderPassCreateInfo *ci, VkRenderPass rp);
void wa_on_create_render_pass2(VkDevice dev, const VkRenderPassCreateInfo2 *ci, VkRenderPass rp);
void wa_on_create_image(VkDevice dev, VkSampleCountFlagBits samples, VkImage img);
void wa_on_destroy_image(VkImage img);
void wa_on_create_image_view(VkDevice dev, VkImage img, VkFormat realFormat, VkImageView view);
void wa_on_create_buffer(VkDevice dev, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer buf);
void wa_on_write_descriptors(uint32_t writeCount, const VkWriteDescriptorSet *pWrites);
void wa_on_create_graphics_pipelines(VkDevice dev, uint32_t count,
                                     const VkGraphicsPipelineCreateInfo *cis,
                                     const VkPipeline *pipes);
void wa_on_destroy_pipeline(VkPipeline pipe);

void wa_on_allocate_cbs(VkDevice dev, VkCommandPool pool, const VkCommandBuffer *cbs, uint32_t count);
void wa_on_free_cbs(VkDevice dev, const VkCommandBuffer *cbs, uint32_t count);
void wa_on_begin_cb(VkCommandBuffer cb, VkCommandBufferUsageFlags flags);
void wa_on_reset_command_pool(VkDevice dev, VkCommandPool pool);
void wa_on_destroy_command_pool(VkDevice dev, VkCommandPool pool);
void wa_on_destroy_device(VkDevice dev);

/* Command recording hooks called by divisor_emul.c */
void wa_on_bind_pipeline(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline pipe);
void wa_on_bind_vertex_buffers(VkCommandBuffer cb, uint32_t first, uint32_t count,
                               const VkBuffer *bufs, const VkDeviceSize *offs);
void wa_prepare_draw(VkCommandBuffer cb);
void wa_on_draw(VkCommandBuffer cb, bool nonEmpty);
void wa_emit_draw_indirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                           uint32_t drawCount, uint32_t stride, bool indexed);
void wa_emit_draw_indirect_count(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                                 VkBuffer countBuffer, VkDeviceSize countBufferOffset,
                                 uint32_t maxDrawCount, uint32_t stride, bool indexed);

/* Deferred handle destruction support for lazy dynamic-stride pipeline specialization */
bool wa_defer_destroy_shader_module(VkDevice dev, VkShaderModule mod);
bool wa_defer_destroy_pipeline_layout(VkDevice dev, VkPipelineLayout pl);

extern uint32_t g_m13_stats[24];
