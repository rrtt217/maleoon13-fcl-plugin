/* Workaround: Bug 1 (>= 9 LOAD_OP_LOAD surfaces + 0 draws GPU reset) | Activation: transparent in RenderPass/NextSubpass/DynamicRendering */
#include "../common/m13_test.h"

static void barrier_img(PFN_vkCmdPipelineBarrier fn, VkCommandBuffer cb, VkImage img,
                        VkImageAspectFlags aspect, VkImageLayout oldL, VkImageLayout newL,
                        VkAccessFlags srcA, VkAccessFlags dstA,
                        VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, srcA, dstA, oldL, newL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, { aspect, 0, 1, 0, 1 }
    };
    fn(cb, srcS, dstS, 0, 0, NULL, 0, NULL, 1, &b);
}

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_empty_rp_preload", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE
    };
    const char *exts[] = { "VK_KHR_dynamic_rendering" };
    if (m13_init_dev(&ctx, &fDyn, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateRenderPass, vkCreateRenderPass);
    M13_DP(&ctx, PFN_vkDestroyRenderPass, vkDestroyRenderPass);
    M13_DP(&ctx, PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    M13_DP(&ctx, PFN_vkDestroyFramebuffer, vkDestroyFramebuffer);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(&ctx, PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    M13_DP(&ctx, PFN_vkCmdNextSubpass, vkCmdNextSubpass);
    M13_DP(&ctx, PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdPushConstants, vkCmdPushConstants);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdClearColorImage, vkCmdClearColorImage);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);

    const uint32_t W = 32, H = 32;
    VkImage colImg[8], d32Img, d32s8Img;
    VkDeviceMemory colM[8], d32M, d32s8M;
    VkImageView colV[8], d32V, d32s8V;
    for (int i = 0; i < 8; i++) {
        if (m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &colImg[i], &colM[i], &colV[i]) != 0) return 3;
    }
    if (m13_mk_img(&ctx, VK_FORMAT_D32_SFLOAT, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                   VK_IMAGE_VIEW_TYPE_2D, &d32Img, &d32M, &d32V) != 0) return 3;
    if (m13_mk_img(&ctx, VK_FORMAT_D32_SFLOAT_S8_UINT, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                   VK_IMAGE_VIEW_TYPE_2D, &d32s8Img, &d32s8M, &d32s8V) != 0) return 3;

    VkBuffer rb; VkDeviceMemory rbm; uint8_t *px = NULL;
    if (m13_mk_host_buf(&ctx, W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbm, (void **)&px) != 0) return 3;

    /* Pre-initialize all 8 color images to (51, 102, 153, 255) and transition D32/D32S8 */
    m13_begin_cb(&ctx);
    VkClearColorValue cc = {{ 0.2f, 0.4f, 0.6f, 1.0f }};
    VkImageSubresourceRange cr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    for (int i = 0; i < 8; i++) {
        barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg[i], VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdClearColorImage(ctx.cb, colImg[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
        barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg[i], VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
    barrier_img(vkCmdPipelineBarrier, ctx.cb, d32Img, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, d32s8Img, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
    if (m13_submit_wait(&ctx) != VK_SUCCESS) { m13_fail(&ctx, "init clear"); return 4; }

    /* ---- Case 1: Legacy RP (8 color LOAD + 1 D32 LOAD + 0 draws) ---- */
    VkAttachmentDescription atts9[9];
    VkAttachmentReference cRefs8[8];
    for (int i = 0; i < 8; i++) {
        atts9[i] = (VkAttachmentDescription){
            0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT,
            VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
            VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
        };
        cRefs8[i] = (VkAttachmentReference){ (uint32_t)i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    }
    atts9[8] = (VkAttachmentDescription){
        0, VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_1_BIT,
        VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
    };
    VkAttachmentReference dsRef8 = { 8, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp1 = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 8, cRefs8, NULL, &dsRef8, 0, NULL };
    VkRenderPass rp9;
    vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 9, atts9, 1, &sp1
    }, NULL, &rp9);
    VkImageView fbViews9[9] = { colV[0], colV[1], colV[2], colV[3], colV[4], colV[5], colV[6], colV[7], d32V };
    VkFramebuffer fb9;
    vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp9, 9, fbViews9, W, H, 1
    }, NULL, &fb9);

    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp9, fb9, {{0,0},{W,H}}, 0, NULL
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg[7], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {W,H,1} };
    vkCmdCopyImageToBuffer(ctx.cb, colImg[7], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg[7], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkResult r = m13_submit_wait(&ctx);
    printf("[empty_rp case1: 8col+D32] r=%d px7=(%u,%u,%u,%u)\n", r, px[0], px[1], px[2], px[3]);
    if (r != VK_SUCCESS || px[0] != 51 || px[1] != 102 || px[2] != 153 || px[3] != 255) {
        m13_fail(&ctx, "case1 8col+D32 empty RP");
    }

    /* ---- Case 2: 7 color LOAD + D32_SFLOAT_S8_UINT (D=LOAD, S=LOAD) + 0 draws (7+2=9) ---- */
    VkAttachmentDescription atts8s[8];
    for (int i = 0; i < 7; i++) atts8s[i] = atts9[i];
    atts8s[7] = (VkAttachmentDescription){
        0, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_SAMPLE_COUNT_1_BIT,
        VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
    };
    VkAttachmentReference dsRef7 = { 7, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp2 = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 7, cRefs8, NULL, &dsRef7, 0, NULL };
    VkRenderPass rpD32S8;
    vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 8, atts8s, 1, &sp2
    }, NULL, &rpD32S8);
    VkImageView fbViews8s[8] = { colV[0], colV[1], colV[2], colV[3], colV[4], colV[5], colV[6], d32s8V };
    VkFramebuffer fbD32S8;
    vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rpD32S8, 8, fbViews8s, W, H, 1
    }, NULL, &fbD32S8);

    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rpD32S8, fbD32S8, {{0,0},{W,H}}, 0, NULL
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass(ctx.cb);
    r = m13_submit_wait(&ctx);
    printf("[empty_rp case2: 7col+D32S8(D+S LOAD)] r=%d\n", r);
    if (r != VK_SUCCESS) m13_fail(&ctx, "case2 7col+D32S8 empty RP");

    /* ---- Case 3: Dynamic Rendering (8 color LOAD + 1 D32 LOAD + 0 draws) ---- */
    VkRenderingAttachmentInfo dCols[8];
    for (int i = 0; i < 8; i++) {
        dCols[i] = (VkRenderingAttachmentInfo){
            VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, colV[i],
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, {{{0}}}
        };
    }
    VkRenderingAttachmentInfo dDep = {
        VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, d32V,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, {{{0}}}
    };
    m13_begin_cb(&ctx);
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){
        VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{W,H}}, 1, 0, 8, dCols, &dDep, NULL
    });
    vkCmdEndRenderingKHR(ctx.cb);
    r = m13_submit_wait(&ctx);
    printf("[empty_rp case3: DynamicRendering 8col+D32] r=%d\n", r);
    if (r != VK_SUCCESS) m13_fail(&ctx, "case3 DynamicRendering 8col+D32");

    /* ---- Case 4: Multi-subpass vkCmdNextSubpass (subpass 0 empty 8col+D32) ---- */
    VkSubpassDescription sps[2] = { sp1, sp1 };
    VkRenderPass rpMulti;
    vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 9, atts9, 2, sps
    }, NULL, &rpMulti);
    VkFramebuffer fbMulti;
    vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rpMulti, 9, fbViews9, W, H, 1
    }, NULL, &fbMulti);

    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rpMulti, fbMulti, {{0,0},{W,H}}, 0, NULL
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdNextSubpass(ctx.cb, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass(ctx.cb);
    r = m13_submit_wait(&ctx);
    printf("[empty_rp case4: NextSubpass 8col+D32] r=%d\n", r);
    if (r != VK_SUCCESS) m13_fail(&ctx, "case4 NextSubpass empty 8col+D32");

    /* ---- Case 5: rasterizerDiscardEnable=TRUE draw + pipeline state restore across empty RP ---- */
    VkShaderModule smV = m13_load_sm(&ctx, "tri.spv");
    VkShaderModule smF = m13_load_sm(&ctx, "color_pc.spv");
    VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20 };
    VkPipelineLayout pl;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 0, NULL, 1, &pcr
    }, NULL, &pl);
    VkPipelineShaderStageCreateInfo stages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, smV, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, smF, "main" },
    };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp0 = { 0, 0, (float)W, (float)H, 0, 1 };
    VkRect2D sc0 = { {0,0}, {W,H} };
    VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp0, 1, &sc0 };
    VkPipelineRasterizationStateCreateInfo rsDisc = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rsDisc.rasterizerDiscardEnable = VK_TRUE; rsDisc.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    VkPipelineColorBlendAttachmentState cba[8];
    memset(cba, 0, sizeof(cba));
    for (int i = 0; i < 8; i++) cba[i].colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs8 = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 8, cba };
    VkGraphicsPipelineCreateInfo gciDisc = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 1, stages, &vi, &ia, NULL, &vps, &rsDisc, &ms, &ds, &cbs8, NULL, pl, rp9, 0, 0, -1
    };
    VkPipeline pipeDisc = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciDisc, NULL, &pipeDisc);

    /* 1-attachment RP + normal pipeline to verify prior bound pipeline is restored after empty RP */
    VkSubpassDescription spSingle = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, cRefs8, NULL, NULL, 0, NULL };
    VkRenderPass rp1;
    vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, atts9, 1, &spSingle
    }, NULL, &rp1);
    VkFramebuffer fb1;
    vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp1, 1, &colV[0], W, H, 1
    }, NULL, &fb1);
    VkPipelineRasterizationStateCreateInfo rsNorm = rsDisc;
    rsNorm.rasterizerDiscardEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo cbs1 = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, cba };
    VkGraphicsPipelineCreateInfo gciNorm = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, stages, &vi, &ia, NULL, &vps, &rsNorm, &ms, NULL, &cbs1, NULL, pl, rp1, 0, 0, -1
    };
    VkPipeline pipeNorm = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciNorm, NULL, &pipeNorm);

    m13_begin_cb(&ctx);
    /* Case 5a: rasterizerDiscardEnable=TRUE draw inside empty 8+1 RP */
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp9, fb9, {{0,0},{W,H}}, 0, NULL
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeDisc);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(ctx.cb);

    /* Case 5b: bind pipeNorm, run empty rp9 without binding, then draw in rp1 without rebinding */
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeNorm);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp9, fb9, {{0,0},{W,H}}, 0, NULL
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass(ctx.cb);

    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp1, fb1, {{0,0},{W,H}}, 0, NULL
    }, VK_SUBPASS_CONTENTS_INLINE);
    float green[5] = { 0.0f, 1.0f, 0.0f, 1.0f, 0.0f };
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, green);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(ctx.cb);

    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg[0], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, colImg[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    r = m13_submit_wait(&ctx);
    printf("[empty_rp case5: discard+restore] r=%d px0=(%u,%u,%u,%u) expect (0,255,0,255)\n",
           r, px[0], px[1], px[2], px[3]);
    if (r != VK_SUCCESS || px[0] != 0 || px[1] != 255 || px[2] != 0 || px[3] != 255) {
        m13_fail(&ctx, "case5 discard or pipeline restore");
    }

    vkDestroyPipeline(ctx.dev, pipeDisc, NULL);
    vkDestroyPipeline(ctx.dev, pipeNorm, NULL);
    vkDestroyPipelineLayout(ctx.dev, pl, NULL);
    vkDestroyShaderModule(ctx.dev, smV, NULL);
    vkDestroyShaderModule(ctx.dev, smF, NULL);
    vkDestroyFramebuffer(ctx.dev, fb9, NULL);
    vkDestroyFramebuffer(ctx.dev, fbD32S8, NULL);
    vkDestroyFramebuffer(ctx.dev, fbMulti, NULL);
    vkDestroyFramebuffer(ctx.dev, fb1, NULL);
    vkDestroyRenderPass(ctx.dev, rp9, NULL);
    vkDestroyRenderPass(ctx.dev, rpD32S8, NULL);
    vkDestroyRenderPass(ctx.dev, rpMulti, NULL);
    vkDestroyRenderPass(ctx.dev, rp1, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_empty_rp_preload\n");
    return 0;
}
