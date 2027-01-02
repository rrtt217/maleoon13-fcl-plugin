/* Workaround: Bug 4 (BindVertexBuffers2 NULL pStrides/cross-slot wipe/VK_WHOLE_SIZE) & Bug 5 (BeginRendering D/S stencil clear & NULL depth view) */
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
    if (m13_init_inst(&ctx, "emul_vb2_dynrend_ds", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT fEds = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT, NULL, VK_TRUE
    };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &fEds, VK_TRUE
    };
    const char *exts[] = { "VK_KHR_dynamic_rendering", "VK_EXT_extended_dynamic_state" };
    if (m13_init_dev(&ctx, &fDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindVertexBuffers2, vkCmdBindVertexBuffers2);
    M13_DP(&ctx, PFN_vkCmdSetViewport, vkCmdSetViewport);
    M13_DP(&ctx, PFN_vkCmdSetScissor, vkCmdSetScissor);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdClearAttachments, vkCmdClearAttachments);
    M13_DP(&ctx, PFN_vkCmdClearColorImage, vkCmdClearColorImage);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkAllocateCommandBuffers, vkAllocateCommandBuffers);
    M13_DP(&ctx, PFN_vkFreeCommandBuffers, vkFreeCommandBuffers);
    M13_DP(&ctx, PFN_vkBeginCommandBuffer, vkBeginCommandBuffer);
    M13_DP(&ctx, PFN_vkEndCommandBuffer, vkEndCommandBuffer);
    M13_DP(&ctx, PFN_vkQueueSubmit, vkQueueSubmit);
    M13_DP(&ctx, PFN_vkQueueWaitIdle, vkQueueWaitIdle);

    const uint32_t W = 16, H = 16;
    VkImage colImg, dsImg; VkDeviceMemory colM, dsM; VkImageView colV, dsV;
    if (m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &colImg, &colM, &colV) != 0) return 3;
    if (m13_mk_img(&ctx, VK_FORMAT_D24_UNORM_S8_UINT, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_VIEW_TYPE_2D,
                   &dsImg, &dsM, &dsV) != 0) return 3;

    VkBuffer rb; VkDeviceMemory rbm; uint8_t *px = NULL;
    if (m13_mk_host_buf(&ctx, W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbm, (void **)&px) != 0) return 3;

    /* Slot 0: 3 vertices with stride=16 (vec2 pos + 8 bytes padding)
     * Slot 1: 3 vertices with stride=32 (vec4 green + 16 bytes padding) */
    VkBuffer vb0, vb1; VkDeviceMemory vbm0, vbm1; float *vp0 = NULL, *vp1 = NULL;
    if (m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vb0, &vbm0, (void **)&vp0) != 0) return 3;
    if (m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vb1, &vbm1, (void **)&vp1) != 0) return 3;
    memset(vp0, 0, 256); memset(vp1, 0, 256);
    float pos3[3][4] = { {-1.0f,-1.0f,0,0}, {3.0f,-1.0f,0,0}, {-1.0f,3.0f,0,0} };
    memcpy(vp0, pos3, sizeof(pos3));
    for (int i = 0; i < 3; i++) {
        vp1[i * 8 + 0] = 0.0f; vp1[i * 8 + 1] = 1.0f; vp1[i * 8 + 2] = 0.0f; vp1[i * 8 + 3] = 1.0f;
    }

    VkPipelineLayout pl;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &pl);
    VkShaderModule smV = m13_load_sm(&ctx, "vb2_dual_v.spv");
    VkShaderModule smF = m13_load_sm(&ctx, "vb2_dual_f.spv");
    VkPipelineShaderStageCreateInfo stages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, smV, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, smF, "main" },
    };
    VkVertexInputBindingDescription bdsDyn[2] = {
        { 0, 8, VK_VERTEX_INPUT_RATE_VERTEX },
        { 1, 16, VK_VERTEX_INPUT_RATE_VERTEX },
    };
    VkVertexInputBindingDescription bdsStat[2] = {
        { 0, 16, VK_VERTEX_INPUT_RATE_VERTEX },
        { 1, 32, VK_VERTEX_INPUT_RATE_VERTEX },
    };
    VkVertexInputAttributeDescription ads[2] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
        { 1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
    };
    VkPipelineVertexInputStateCreateInfo viDyn = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 2, bdsDyn, 2, ads
    };
    VkPipelineVertexInputStateCreateInfo viStat = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 2, bdsStat, 2, ads
    };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp = { 0, 0, (float)W, (float)H, 0, 1 };
    VkRect2D sc = { {0,0}, {W,H} };
    VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp, 1, &sc };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { 0 }; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };
    VkDynamicState dynStride = VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE;
    VkPipelineDynamicStateCreateInfo dsi = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 1, &dynStride };
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo prci = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf };

    VkGraphicsPipelineCreateInfo gciDyn = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &prci, 0, 2, stages, &viDyn, &ia, NULL, &vps, &rs, &ms, NULL, &cbs, &dsi, pl, 0, 0, 0, -1
    };
    VkGraphicsPipelineCreateInfo gciStat = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &prci, 0, 2, stages, &viStat, &ia, NULL, &vps, &rs, &ms, NULL, &cbs, NULL, pl, 0, 0, 0, -1
    };
    VkPipeline pipeDyn = VK_NULL_HANDLE, pipeStat = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciDyn, NULL, &pipeDyn);
    vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciStat, NULL, &pipeStat);

    VkBufferImageCopy bicCol = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {W,H,1} };
    VkRenderingAttachmentInfo colAtt = {
        VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, colV,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0,
        VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0,0,0,1}}}
    };
    VkRenderingInfo riCol = { VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{W,H}}, 1, 0, 1, &colAtt };

    /* ---- Bug 4a: pSizes=NULL, pStrides=NULL & pSizes!=NULL, pStrides=NULL (no SIGSEGV + static strides preserved) ---- */
    for (int mode = 0; mode < 2; mode++) {
        m13_begin_cb(&ctx);
        barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        vkCmdBeginRenderingKHR(ctx.cb, &riCol);
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeStat);
        VkBuffer bs[2] = { vb0, vb1 };
        VkDeviceSize offs[2] = { 0, 0 };
        VkDeviceSize szs[2] = { VK_WHOLE_SIZE, VK_WHOLE_SIZE };
        vkCmdBindVertexBuffers2(ctx.cb, 0, 2, bs, offs, mode == 0 ? NULL : szs, NULL);
        vkCmdDraw(ctx.cb, 3, 1, 0, 0);
        vkCmdEndRenderingKHR(ctx.cb);
        barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdCopyImageToBuffer(ctx.cb, colImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicCol);
        VkResult r = m13_submit_wait(&ctx);
        uint8_t *p = &px[(8 * W + 8) * 4];
        printf("[vb2 case4a mode=%d] r=%d px=(%u,%u,%u,%u) expect (0,255,0,255)\n", mode, r, p[0], p[1], p[2], p[3]);
        if (r != VK_SUCCESS || p[0] != 0 || p[1] != 255 || p[2] != 0 || p[3] != 255) {
            m13_fail(&ctx, "case4a BindVertexBuffers2 pStrides=NULL");
        }
    }

    /* ---- Bug 4b + 4c: Split BindVertexBuffers2(slot 0) then (slot 1) with VK_WHOLE_SIZE ---- */
    m13_begin_cb(&ctx);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    vkCmdBeginRenderingKHR(ctx.cb, &riCol);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeDyn);
    VkDeviceSize off0 = 0, whole = VK_WHOLE_SIZE, s0 = 16, s1 = 32;
    vkCmdBindVertexBuffers2(ctx.cb, 0, 1, &vb0, &off0, &whole, &s0);
    vkCmdBindVertexBuffers2(ctx.cb, 1, 1, &vb1, &off0, &whole, &s1);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, colImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicCol);
    VkResult r = m13_submit_wait(&ctx);
    uint8_t *p = &px[(8 * W + 8) * 4];
    printf("[vb2 case4b+4c split+WHOLE_SIZE] r=%d px=(%u,%u,%u,%u) expect (0,255,0,255)\n", r, p[0], p[1], p[2], p[3]);
    if (r != VK_SUCCESS || p[0] != 0 || p[1] != 255 || p[2] != 0 || p[3] != 255) {
        m13_fail(&ctx, "case4b+4c split BindVertexBuffers2 / VK_WHOLE_SIZE");
    }

    /* ---- Bug 4d: TBDR split-VS dynamic stride (binding 0 = col stride=0, binding 1 = pos stride=16)
     * Also destroys VkShaderModule right after pipeline creation to verify deferred handle release. ---- */
    VkShaderModule smV2 = m13_load_sm(&ctx, "vb2_dual_v.spv");
    VkShaderModule smF2 = m13_load_sm(&ctx, "vb2_dual_f.spv");
    VkPipelineShaderStageCreateInfo stages2[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, smV2, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, smF2, "main" },
    };
    VkVertexInputBindingDescription bdsSwap[2] = {
        { 0, 99, VK_VERTEX_INPUT_RATE_VERTEX },
        { 1, 99, VK_VERTEX_INPUT_RATE_VERTEX },
    };
    VkVertexInputAttributeDescription adsSwap[2] = {
        { 0, 1, VK_FORMAT_R32G32_SFLOAT, 0 },        /* pos -> binding 1 (Position Shader slot 0) */
        { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },  /* col -> binding 0 (Varying Shader slot 0) */
    };
    VkPipelineVertexInputStateCreateInfo viSwap = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 2, bdsSwap, 2, adsSwap
    };
    VkGraphicsPipelineCreateInfo gciSwap = gciDyn;
    gciSwap.pStages = stages2;
    gciSwap.pVertexInputState = &viSwap;
    VkPipeline pipeSwap = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciSwap, NULL, &pipeSwap);
    vkDestroyShaderModule(ctx.dev, smV2, NULL);
    vkDestroyShaderModule(ctx.dev, smF2, NULL);

    /* Put blue (0,0,1,1) in vp1[0..3] with stride=0; pos in vp0 with stride=16 */
    vp1[0] = 0.0f; vp1[1] = 0.0f; vp1[2] = 1.0f; vp1[3] = 1.0f;
    m13_begin_cb(&ctx);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    vkCmdBeginRenderingKHR(ctx.cb, &riCol);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeSwap);
    VkBuffer bsSwap[2] = { vb1, vb0 };
    VkDeviceSize offsSwap[2] = { 0, 0 };
    VkDeviceSize szsSwap[2] = { 64, 64 };
    VkDeviceSize strSwap[2] = { 0, 16 };
    vkCmdBindVertexBuffers2(ctx.cb, 0, 2, bsSwap, offsSwap, szsSwap, strSwap);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, colImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicCol);
    r = m13_submit_wait(&ctx);
    p = &px[(8 * W + 8) * 4];
    printf("[vb2 case4d split-VS stride 0/16] r=%d px=(%u,%u,%u,%u) expect (0,0,255,255)\n", r, p[0], p[1], p[2], p[3]);
    if (r != VK_SUCCESS || p[0] != 0 || p[1] != 0 || p[2] != 255 || p[3] != 255) {
        m13_fail(&ctx, "case4d TBDR split-VS dynamic stride");
    }
    vkDestroyPipeline(ctx.dev, pipeSwap, NULL);

    /* ---- Double static bind: re-binding same pipeline must restore static scissor overwritten by vkCmdSetScissor ---- */
    vp1[0] = 0.0f; vp1[1] = 1.0f; vp1[2] = 0.0f; vp1[3] = 1.0f;
    VkDynamicState dynVpOnly = VK_DYNAMIC_STATE_VIEWPORT;
    VkPipelineDynamicStateCreateInfo dsiVpOnly = {
        VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 1, &dynVpOnly
    };
    VkGraphicsPipelineCreateInfo gciDouble = gciStat;
    gciDouble.pDynamicState = &dsiVpOnly;
    VkPipeline pipeDouble = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciDouble, NULL, &pipeDouble);

    m13_begin_cb(&ctx);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    vkCmdBeginRenderingKHR(ctx.cb, &riCol);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeDouble);
    VkRect2D badSc = { {0, 0}, {1, 1} };
    vkCmdSetScissor(ctx.cb, 0, 1, &badSc);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeDouble);
    vkCmdSetViewport(ctx.cb, 0, 1, &vp);
    VkBuffer bs2[2] = { vb0, vb1 };
    VkDeviceSize offs2[2] = { 0, 0 };
    vkCmdBindVertexBuffers2(ctx.cb, 0, 2, bs2, offs2, NULL, NULL);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, colImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, colImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicCol);
    r = m13_submit_wait(&ctx);
    p = &px[(8 * W + 8) * 4];
    printf("[vb2 double_static_bind] r=%d px=(%u,%u,%u,%u) expect (0,255,0,255)\n", r, p[0], p[1], p[2], p[3]);
    if (r != VK_SUCCESS || p[0] != 0 || p[1] != 255 || p[2] != 0 || p[3] != 255) {
        m13_fail(&ctx, "double_static_bind static scissor restore");
    }
    vkDestroyPipeline(ctx.dev, pipeDouble, NULL);

    /* ---- Bug 5a: BeginRendering with both pDepth (stencil=0x11) and pStencil (stencil=0x5a) ---- */
    VkBufferImageCopy bicSten = { 0, 0, 0, {VK_IMAGE_ASPECT_STENCIL_BIT,0,0,1}, {0,0,0}, {W,H,1} };
    VkClearValue cvD = { .depthStencil = { 1.0f, 0x11u } };
    VkClearValue cvS = { .depthStencil = { 0.0f, 0x5au } };
    VkRenderingAttachmentInfo dAtt = {
        VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, dsV,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0, 0, 0,
        VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, cvD
    };
    VkRenderingAttachmentInfo sAtt = {
        VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, dsV,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0, 0, 0,
        VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, cvS
    };
    m13_begin_cb(&ctx);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, dsImg, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){
        VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{W,H}}, 1, 0, 0, NULL, &dAtt, &sAtt
    });
    vkCmdEndRenderingKHR(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, dsImg, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, dsImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicSten);
    r = m13_submit_wait(&ctx);
    printf("[dynrend_ds case5a both D+S CLEAR] r=%d stencil=0x%02x expect 0x5a\n", r, px[0]);
    if (r != VK_SUCCESS || px[0] != 0x5au) m13_fail(&ctx, "case5a BeginRendering stencil clearValue");

    /* ---- Bug 5b: BeginRendering with pDepth->imageView == VK_NULL_HANDLE + valid pStencil (0x3c) ---- */
    VkRenderingAttachmentInfo dNull = dAtt;
    dNull.imageView = VK_NULL_HANDLE;
    sAtt.clearValue.depthStencil.stencil = 0x3cu;
    m13_begin_cb(&ctx);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, dsImg, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){
        VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{W,H}}, 1, 0, 0, NULL, &dNull, &sAtt
    });
    vkCmdEndRenderingKHR(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, dsImg, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, dsImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicSten);
    r = m13_submit_wait(&ctx);
    printf("[dynrend_ds case5b pDepth.imageView=NULL + S CLEAR] r=%d stencil=0x%02x expect 0x3c\n", r, px[0]);
    if (r != VK_SUCCESS || px[0] != 0x3cu) m13_fail(&ctx, "case5b BeginRendering NULL depth view dropped stencil");

    /* ---- Bug 5d: Partial D/S binding (only pDepthAttachment bound on combined D24S8 image; stencil must stay 0x3c) ---- */
    VkRenderingAttachmentInfo dLoadOnly = dAtt;
    dLoadOnly.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    dLoadOnly.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    m13_begin_cb(&ctx);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, dsImg, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){
        VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{W,H}}, 1, 0, 0, NULL, &dLoadOnly, NULL
    });
    VkClearAttachment caDepth = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, { .depthStencil = { 0.25f, 0u } } };
    VkClearRect crDepth = { { {0, 0}, {W, H} }, 0, 1 };
    vkCmdClearAttachments(ctx.cb, 1, &caDepth, 1, &crDepth);
    vkCmdEndRenderingKHR(ctx.cb);
    barrier_img(vkCmdPipelineBarrier, ctx.cb, dsImg, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImageToBuffer(ctx.cb, dsImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bicSten);
    r = m13_submit_wait(&ctx);
    printf("[dynrend_ds case5d partial D-only preserves stencil] r=%d stencil=0x%02x expect 0x3c\n", r, px[0]);
    if (r != VK_SUCCESS || px[0] != 0x3cu) m13_fail(&ctx, "case5d partial_binding_depth_stencil wiped unbound stencil");

    /* ---- Bug 5e: SUSPENDING + RESUMING with unaligned renderArea & LOAD_OP_LOAD must not wipe outer partial tiles ---- */
    const uint32_t SW = 256, SH = 256;
    VkImage srImg; VkDeviceMemory srM; VkImageView srV;
    if (m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, SW, SH, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &srImg, &srM, &srV) != 0) return 3;
    VkBuffer srRb; VkDeviceMemory srRbM; uint8_t *srPx = NULL;
    if (m13_mk_host_buf(&ctx, SW * SH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &srRb, &srRbM, (void **)&srPx) != 0) return 3;
    VkCommandBuffer srCbs[2] = {0};
    vkAllocateCommandBuffers(ctx.dev, &(VkCommandBufferAllocateInfo){
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, ctx.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2
    }, srCbs);

    VkRect2D srArea = { {111, 51}, {86, 42} }; /* x:[111..197), y:[51..93) — unaligned bottom tile [64..95] */
    VkRenderingAttachmentInfo srAtt = {
        VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, srV,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0,
        VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, {{{0}}}
    };
    VkCommandBufferBeginInfo cbbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(srCbs[0], &cbbi);
    barrier_img(vkCmdPipelineBarrier, srCbs[0], srImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkClearColorValue bgCol = { .float32 = { 0.5f, 0.25f, 0.75f, 1.0f } };
    VkImageSubresourceRange srRng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(srCbs[0], srImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &bgCol, 1, &srRng);
    barrier_img(vkCmdPipelineBarrier, srCbs[0], srImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    vkCmdBeginRenderingKHR(srCbs[0], &(VkRenderingInfo){
        VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, VK_RENDERING_SUSPENDING_BIT, srArea, 1, 0, 1, &srAtt, NULL, NULL
    });
    VkClearAttachment caGrn = { VK_IMAGE_ASPECT_COLOR_BIT, 0, { .color = { .float32 = {0.0f, 1.0f, 0.0f, 1.0f} } } };
    VkClearRect crGrn = { { {121, 61}, {20, 20} }, 0, 1 };
    vkCmdClearAttachments(srCbs[0], 1, &caGrn, 1, &crGrn);
    vkCmdEndRenderingKHR(srCbs[0]);
    vkEndCommandBuffer(srCbs[0]);

    vkBeginCommandBuffer(srCbs[1], &cbbi);
    vkCmdBeginRenderingKHR(srCbs[1], &(VkRenderingInfo){
        VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, VK_RENDERING_RESUMING_BIT, srArea, 1, 0, 1, &srAtt, NULL, NULL
    });
    VkClearAttachment caBlu = { VK_IMAGE_ASPECT_COLOR_BIT, 0, { .color = { .float32 = {0.0f, 0.0f, 1.0f, 1.0f} } } };
    VkClearRect crBlu = { { {126, 66}, {10, 10} }, 0, 1 };
    vkCmdClearAttachments(srCbs[1], 1, &caBlu, 1, &crBlu);
    vkCmdEndRenderingKHR(srCbs[1]);
    barrier_img(vkCmdPipelineBarrier, srCbs[1], srImg, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy bicSr = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {SW,SH,1} };
    vkCmdCopyImageToBuffer(srCbs[1], srImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, srRb, 1, &bicSr);
    vkEndCommandBuffer(srCbs[1]);

    r = vkQueueSubmit(ctx.q, 1, &(VkSubmitInfo){
        VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 2, srCbs, 0, NULL
    }, VK_NULL_HANDLE);
    if (r == VK_SUCCESS) r = vkQueueWaitIdle(ctx.q);
    uint32_t badOuter = 0;
    for (uint32_t y = 0; y < SH; y++) {
        for (uint32_t x = 0; x < SW; x++) {
            if ((int32_t)x >= srArea.offset.x && x < (uint32_t)srArea.offset.x + srArea.extent.width &&
                (int32_t)y >= srArea.offset.y && y < (uint32_t)srArea.offset.y + srArea.extent.height) continue;
            const uint8_t *sp = &srPx[(y * SW + x) * 4];
            if (sp[0] < 120 || sp[0] > 135 || sp[1] < 58 || sp[1] > 70 || sp[2] < 185 || sp[2] > 198 || sp[3] != 255) {
                badOuter++;
            }
        }
    }
    const uint8_t *pGrn = &srPx[(62 * SW + 122) * 4];
    const uint8_t *pBlu = &srPx[(68 * SW + 128) * 4];
    printf("[dynrend case5e SUSP+RES unaligned LOAD] r=%d badOuter=%u grn=(%u,%u,%u) blu=(%u,%u,%u)\n",
           r, badOuter, pGrn[0], pGrn[1], pGrn[2], pBlu[0], pBlu[1], pBlu[2]);
    if (r != VK_SUCCESS || badOuter != 0 ||
        pGrn[0] != 0 || pGrn[1] != 255 || pGrn[2] != 0 ||
        pBlu[0] != 0 || pBlu[1] != 0 || pBlu[2] != 255) {
        m13_fail(&ctx, "case5e SUSPENDING/RESUMING unaligned renderArea partial tile wipe");
    }
    vkFreeCommandBuffers(ctx.dev, ctx.pool, 2, srCbs);

    vkDestroyPipeline(ctx.dev, pipeDyn, NULL);
    vkDestroyPipeline(ctx.dev, pipeStat, NULL);
    vkDestroyPipelineLayout(ctx.dev, pl, NULL);
    vkDestroyShaderModule(ctx.dev, smV, NULL);
    vkDestroyShaderModule(ctx.dev, smF, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_vb2_and_dynrend_ds\n");
    return 0;
}
