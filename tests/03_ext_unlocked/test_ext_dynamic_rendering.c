/* Extension: VK_KHR_dynamic_rendering | Activation: unlocked + KHR->core alias */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_dyn_rend", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_dynamic_rendering")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fDyn };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fDyn.dynamicRendering) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_KHR_dynamic_rendering" };
    if (m13_init_dev(&ctx, &fDyn, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);

    VkImage img; VkDeviceMemory im; VkImageView iv;
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, VK_SAMPLE_COUNT_1_BIT, 1,
               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
               VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &img, &im, &iv);
    VkBuffer rb; VkDeviceMemory rm; uint8_t *px = NULL;
    m13_mk_host_buf(&ctx, 64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rm, (void **)&px);

    m13_begin_cb(&ctx);
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, img, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, iv,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0.2f, 0.4f, 0.6f, 1.0f}}} };
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{64,64}}, 1, 0, 1, &att});
    vkCmdEndRenderingKHR(ctx.cb);
    b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {64,64,1} };
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    m13_submit_wait(&ctx);

    printf("[dynamic_rendering] clear=(%u,%u,%u,%u) expect (51,102,153,255)\n", px[0], px[1], px[2], px[3]);
    if (px[0] != 51 || px[1] != 102 || px[2] != 153 || px[3] != 255) m13_fail(&ctx, "clear pixel mismatch");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_dynamic_rendering\n");
    return 0;
}
