/* Extension: VK_KHR_copy_commands2 | Activation: unlocked + KHR->core alias (all 6 cmds) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_copy2", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_copy_commands2")) { m13_fail(&ctx, "ext missing"); return 1; }

    const char *exts[] = { "VK_KHR_copy_commands2", "VK_KHR_dynamic_rendering" };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    if (m13_init_dev(&ctx, &fDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCmdCopyBuffer2KHR, vkCmdCopyBuffer2KHR);
    M13_DP(&ctx, PFN_vkCmdCopyImage2KHR, vkCmdCopyImage2KHR);
    M13_DP(&ctx, PFN_vkCmdCopyBufferToImage2KHR, vkCmdCopyBufferToImage2KHR);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer2KHR, vkCmdCopyImageToBuffer2KHR);
    M13_DP(&ctx, PFN_vkCmdBlitImage2KHR, vkCmdBlitImage2KHR);
    M13_DP(&ctx, PFN_vkCmdResolveImage2KHR, vkCmdResolveImage2KHR);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);

    VkBuffer bSrc, bDst, bImgSrc, bImgOut;
    VkDeviceMemory mSrc, mDst, mImgSrc, mImgOut;
    uint8_t *pSrc, *pDst, *pImgSrc, *pImgOut;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &bSrc, &mSrc, (void **)&pSrc);
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &bDst, &mDst, (void **)&pDst);
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &bImgSrc, &mImgSrc, (void **)&pImgSrc);
    m13_mk_host_buf(&ctx, 16 * 16 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &bImgOut, &mImgOut, (void **)&pImgOut);
    for (int i = 0; i < 64; i++) pSrc[i] = (uint8_t)(i + 0x20);
    memset(pDst, 0, 64); memset(pImgOut, 0, 16 * 16 * 4);
    for (int i = 0; i < 16; i++) { pImgSrc[i*4+0]=11; pImgSrc[i*4+1]=22; pImgSrc[i*4+2]=33; pImgSrc[i*4+3]=255; }

    VkImage iA, iB, iBlit, iMs, iRes; VkDeviceMemory miA, miB, miBlit, miMs, miRes; VkImageView ivMs;
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &iA, &miA, NULL);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &iB, &miB, NULL);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 8, 8, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &iBlit, &miBlit, NULL);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, VK_SAMPLE_COUNT_4_BIT, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &iMs, &miMs, &ivMs);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &iRes, &miRes, NULL);

    m13_begin_cb(&ctx);
    VkBufferCopy2 cbReg = { VK_STRUCTURE_TYPE_BUFFER_COPY_2, NULL, 0, 0, 64 };
    vkCmdCopyBuffer2KHR(ctx.cb, &(VkCopyBufferInfo2){VK_STRUCTURE_TYPE_COPY_BUFFER_INFO_2, NULL, bSrc, bDst, 1, &cbReg});

    VkImageMemoryBarrier ba = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ~0u, ~0u, iA, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
    VkImageMemoryBarrier bb = ba; bb.image = iB;
    VkImageMemoryBarrier bbl = ba; bbl.image = iBlit;
    VkImageMemoryBarrier bre = ba; bre.image = iRes;
    VkImageMemoryBarrier bms = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, iMs, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
    VkImageMemoryBarrier initB[5] = { ba, bb, bbl, bre, bms };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 5, initB);

    VkBufferImageCopy2 bic2 = { VK_STRUCTURE_TYPE_BUFFER_IMAGE_COPY_2, NULL, 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {4,4,1} };
    vkCmdCopyBufferToImage2KHR(ctx.cb, &(VkCopyBufferToImageInfo2){VK_STRUCTURE_TYPE_COPY_BUFFER_TO_IMAGE_INFO_2, NULL, bImgSrc, iA, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic2});
    ba.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ba.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT; ba.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ba.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ba);

    VkImageCopy2 ic2 = { VK_STRUCTURE_TYPE_IMAGE_COPY_2, NULL, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {4,4,1} };
    vkCmdCopyImage2KHR(ctx.cb, &(VkCopyImageInfo2){VK_STRUCTURE_TYPE_COPY_IMAGE_INFO_2, NULL, iA, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, iB, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic2});

    VkImageBlit2 bl2 = { VK_STRUCTURE_TYPE_IMAGE_BLIT_2, NULL, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {{0,0,0},{4,4,1}}, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {{0,0,0},{8,8,1}} };
    vkCmdBlitImage2KHR(ctx.cb, &(VkBlitImageInfo2){VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2, NULL, iA, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, iBlit, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl2, VK_FILTER_NEAREST});

    VkRenderingAttachmentInfo msAtt = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, ivMs, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{44.f/255.f, 88.f/255.f, 132.f/255.f, 1.f}}} };
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{4,4}}, 1, 0, 1, &msAtt});
    vkCmdEndRenderingKHR(ctx.cb);
    bms.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; bms.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT; bms.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; bms.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bms);
    VkImageResolve2 res2 = { VK_STRUCTURE_TYPE_IMAGE_RESOLVE_2, NULL, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {4,4,1} };
    vkCmdResolveImage2KHR(ctx.cb, &(VkResolveImageInfo2){VK_STRUCTURE_TYPE_RESOLVE_IMAGE_INFO_2, NULL, iMs, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, iRes, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &res2});

    bb.srcAccessMask = bbl.srcAccessMask = bre.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    bb.dstAccessMask = bbl.dstAccessMask = bre.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    bb.oldLayout = bbl.oldLayout = bre.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    bb.newLayout = bbl.newLayout = bre.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkImageMemoryBarrier rdB[3] = { bb, bbl, bre };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 3, rdB);

    VkBufferImageCopy2 rd1 = { VK_STRUCTURE_TYPE_BUFFER_IMAGE_COPY_2, NULL, 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {4,4,1} };
    VkBufferImageCopy2 rd2 = { VK_STRUCTURE_TYPE_BUFFER_IMAGE_COPY_2, NULL, 256, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {8,8,1} };
    VkBufferImageCopy2 rd3 = { VK_STRUCTURE_TYPE_BUFFER_IMAGE_COPY_2, NULL, 512, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {4,4,1} };
    vkCmdCopyImageToBuffer2KHR(ctx.cb, &(VkCopyImageToBufferInfo2){VK_STRUCTURE_TYPE_COPY_IMAGE_TO_BUFFER_INFO_2, NULL, iB, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, bImgOut, 1, &rd1});
    vkCmdCopyImageToBuffer2KHR(ctx.cb, &(VkCopyImageToBufferInfo2){VK_STRUCTURE_TYPE_COPY_IMAGE_TO_BUFFER_INFO_2, NULL, iBlit, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, bImgOut, 1, &rd2});
    vkCmdCopyImageToBuffer2KHR(ctx.cb, &(VkCopyImageToBufferInfo2){VK_STRUCTURE_TYPE_COPY_IMAGE_TO_BUFFER_INFO_2, NULL, iRes, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, bImgOut, 1, &rd3});
    m13_submit_wait(&ctx);

    if (memcmp(pSrc, pDst, 64) != 0) m13_fail(&ctx, "CopyBuffer2");
    if (pImgOut[0]!=11 || pImgOut[1]!=22 || pImgOut[2]!=33 || pImgOut[3]!=255) m13_fail(&ctx, "CopyImage2");
    if (pImgOut[256+(7*8+7)*4+0]!=11 || pImgOut[256+(7*8+7)*4+2]!=33) m13_fail(&ctx, "BlitImage2");
    if (pImgOut[512]!=44 || pImgOut[513]!=88 || pImgOut[514]!=132 || pImgOut[515]!=255) m13_fail(&ctx, "ResolveImage2");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_copy_commands2 (all 6 cmds)\n");
    return 0;
}
