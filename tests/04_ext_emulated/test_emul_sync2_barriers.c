/* Workaround: Bug 6 (WaitEvents2 multi-image/srcStage/dstStage=0) & Bug 7 (PipelineBarrier(2) STAGE_NONE/Access2/image fields) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_sync2_barriers", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    VkPhysicalDeviceSynchronization2Features fSync2 = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES, NULL, VK_TRUE
    };
    const char *exts[] = { "VK_KHR_synchronization2" };
    if (m13_init_dev(&ctx, &fSync2, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateEvent, vkCreateEvent);
    M13_DP(&ctx, PFN_vkDestroyEvent, vkDestroyEvent);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier2, vkCmdPipelineBarrier2);
    M13_DP(&ctx, PFN_vkCmdSetEvent2, vkCmdSetEvent2);
    M13_DP(&ctx, PFN_vkCmdWaitEvents2, vkCmdWaitEvents2);
    M13_DP(&ctx, PFN_vkCmdResetEvent2, vkCmdResetEvent2);
    M13_DP(&ctx, PFN_vkCmdClearColorImage, vkCmdClearColorImage);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);

    const uint32_t W = 32, H = 32;
    VkImage img[3]; VkDeviceMemory im[3];
    for (int i = 0; i < 3; i++) {
        if (m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &img[i], &im[i], NULL) != 0) return 3;
    }
    VkBuffer rb[3]; VkDeviceMemory rbm[3]; uint8_t *px[3] = { NULL, NULL, NULL };
    for (int i = 0; i < 3; i++) {
        if (m13_mk_host_buf(&ctx, W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb[i], &rbm[i], (void **)&px[i]) != 0) return 3;
    }

    VkEvent ev;
    vkCreateEvent(ctx.dev, &(VkEventCreateInfo){VK_STRUCTURE_TYPE_EVENT_CREATE_INFO}, NULL, &ev);
    VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {W,H,1} };

    /* ---- Case 1 (Bug 7c): vkCmdPipelineBarrier v1 with VK_PIPELINE_STAGE_NONE (0) ---- */
    m13_begin_cb(&ctx);
    VkImageMemoryBarrier b1 = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img[0], cr
    };
    /* srcStageMask = VK_PIPELINE_STAGE_NONE (0) — vendor previously early-returned! */
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_NONE, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b1);
    VkClearColorValue cc0 = {{ 0.2f, 0.4f, 0.6f, 1.0f }};
    vkCmdClearColorImage(ctx.cb, img[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc0, 1, &cr);
    b1.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b1.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b1);
    vkCmdCopyImageToBuffer(ctx.cb, img[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb[0], 1, &bic);
    VkResult r = m13_submit_wait(&ctx);
    printf("[sync2 case1: Barrier1 STAGE_NONE] r=%d px=(%u,%u,%u,%u) expect (51,102,153,255)\n",
           r, px[0][0], px[0][1], px[0][2], px[0][3]);
    if (r != VK_SUCCESS || px[0][0] != 51 || px[0][1] != 102 || px[0][2] != 153 || px[0][3] != 255) {
        m13_fail(&ctx, "case1 Barrier1 STAGE_NONE");
    }

    /* ---- Case 2 (Bug 6a/6b/6c + Bug 7a/7b): WaitEvents2 with 3 simultaneous image barriers + 64-bit STAGE_2/ACCESS_2 ---- */
    VkClearColorValue cols[3] = {
        {{ 1.0f, 0.0f, 0.0f, 1.0f }},
        {{ 0.0f, 1.0f, 0.0f, 1.0f }},
        {{ 0.0f, 0.0f, 1.0f, 1.0f }},
    };
    m13_begin_cb(&ctx);
    VkImageMemoryBarrier2 toDst[3];
    for (int i = 0; i < 3; i++) {
        toDst[i] = (VkImageMemoryBarrier2){
            VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, NULL,
            VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img[i], cr
        };
    }
    VkDependencyInfo depToDst = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO, NULL, 0, 0, NULL, 0, NULL, 3, toDst };
    vkCmdPipelineBarrier2(ctx.cb, &depToDst);
    for (int i = 0; i < 3; i++) {
        vkCmdClearColorImage(ctx.cb, img[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cols[i], 1, &cr);
    }

    /* Signal event at CLEAR stage, wait with 3 image barriers + 64-bit access flags (vendor bug dropped img[0] & img[1]!) */
    VkImageMemoryBarrier2 toSrc[3];
    for (int i = 0; i < 3; i++) {
        toSrc[i] = (VkImageMemoryBarrier2){
            VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, NULL,
            VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img[i], cr
        };
    }
    VkDependencyInfo depWait = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO, NULL, 0, 0, NULL, 0, NULL, 3, toSrc };
    vkCmdSetEvent2(ctx.cb, ev, &depWait);
    vkCmdWaitEvents2(ctx.cb, 1, &ev, &depWait);
    vkCmdResetEvent2(ctx.cb, ev, VK_PIPELINE_STAGE_2_COPY_BIT);

    for (int i = 0; i < 3; i++) {
        vkCmdCopyImageToBuffer(ctx.cb, img[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb[i], 1, &bic);
    }
    /* Also verify dstStageMask=NONE WaitEvents2 doesn't crash or hang */
    VkMemoryBarrier2 mbNone = {
        VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, NULL,
        VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
        VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE
    };
    VkDependencyInfo depNone = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO, NULL, 0, 1, &mbNone };
    vkCmdSetEvent2(ctx.cb, ev, &depNone);
    vkCmdWaitEvents2(ctx.cb, 1, &ev, &depNone);
    vkCmdResetEvent2(ctx.cb, ev, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);

    r = m13_submit_wait(&ctx);
    printf("[sync2 case2: WaitEvents2 3 imgs] r=%d p0=(%u,%u,%u) p1=(%u,%u,%u) p2=(%u,%u,%u)\n",
           r, px[0][0], px[0][1], px[0][2], px[1][0], px[1][1], px[1][2], px[2][0], px[2][1], px[2][2]);
    if (r != VK_SUCCESS ||
        px[0][0] != 255 || px[0][1] != 0 || px[0][2] != 0 ||
        px[1][0] != 0   || px[1][1] != 255 || px[1][2] != 0 ||
        px[2][0] != 0   || px[2][1] != 0 || px[2][2] != 255) {
        m13_fail(&ctx, "case2 WaitEvents2 / Barrier2 3 images");
    }

    vkDestroyEvent(ctx.dev, ev, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_sync2_barriers\n");
    return 0;
}
