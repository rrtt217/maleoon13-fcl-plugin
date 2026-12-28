/* Extension: VK_EXT_extended_dynamic_state + VK_EXT_extended_dynamic_state2 | Activation: unlocked + EXT->core alias */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_eds", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_extended_dynamic_state") ||
        !m13_has_ext(&ctx, "VK_EXT_extended_dynamic_state2")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceExtendedDynamicState2FeaturesEXT f2e2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT f2e1 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT, &f2e2 };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f2e1 };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!f2e1.extendedDynamicState || !f2e2.extendedDynamicState2 ||
        f2e2.extendedDynamicState2LogicOp || f2e2.extendedDynamicState2PatchControlPoints) {
        m13_fail(&ctx, "EDS1/2 feature flags"); return 1;
    }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &f2e1, VK_TRUE };
    const char *exts[] = { "VK_KHR_dynamic_rendering", "VK_EXT_extended_dynamic_state", "VK_EXT_extended_dynamic_state2" };
    VkPhysicalDeviceFeatures core = { 0 };
    core.depthBiasClamp = f2.features.depthBiasClamp;
    core.depthBounds = f2.features.depthBounds;
    if (m13_init_dev(&ctx, &fDyn, 3, exts, &core) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindIndexBuffer, vkCmdBindIndexBuffer);
    M13_DP(&ctx, PFN_vkCmdPushConstants, vkCmdPushConstants);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdDrawIndexed, vkCmdDrawIndexed);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkCmdSetCullModeEXT, vkCmdSetCullModeEXT);
    M13_DP(&ctx, PFN_vkCmdSetFrontFaceEXT, vkCmdSetFrontFaceEXT);
    M13_DP(&ctx, PFN_vkCmdSetViewportWithCountEXT, vkCmdSetViewportWithCountEXT);
    M13_DP(&ctx, PFN_vkCmdSetScissorWithCountEXT, vkCmdSetScissorWithCountEXT);
    M13_DP(&ctx, PFN_vkCmdSetPrimitiveTopologyEXT, vkCmdSetPrimitiveTopologyEXT);
    M13_DP(&ctx, PFN_vkCmdSetRasterizerDiscardEnableEXT, vkCmdSetRasterizerDiscardEnableEXT);
    M13_DP(&ctx, PFN_vkCmdBindVertexBuffers2EXT, vkCmdBindVertexBuffers2EXT);
    M13_DP(&ctx, PFN_vkCmdSetDepthTestEnableEXT, vkCmdSetDepthTestEnableEXT);
    M13_DP(&ctx, PFN_vkCmdSetDepthWriteEnableEXT, vkCmdSetDepthWriteEnableEXT);
    M13_DP(&ctx, PFN_vkCmdSetDepthCompareOpEXT, vkCmdSetDepthCompareOpEXT);
    M13_DP(&ctx, PFN_vkCmdSetDepthBoundsTestEnableEXT, vkCmdSetDepthBoundsTestEnableEXT);
    M13_DP(&ctx, PFN_vkCmdSetStencilTestEnableEXT, vkCmdSetStencilTestEnableEXT);
    M13_DP(&ctx, PFN_vkCmdSetStencilOpEXT, vkCmdSetStencilOpEXT);
    M13_DP(&ctx, PFN_vkCmdSetDepthBiasEnableEXT, vkCmdSetDepthBiasEnableEXT);
    M13_DP(&ctx, PFN_vkCmdSetPrimitiveRestartEnableEXT, vkCmdSetPrimitiveRestartEnableEXT);
    M13_DP(&ctx, PFN_vkCmdSetDepthBias, vkCmdSetDepthBias);
    M13_DP(&ctx, PFN_vkCmdSetStencilReference, vkCmdSetStencilReference);
    M13_DP(&ctx, PFN_vkCmdSetStencilCompareMask, vkCmdSetStencilCompareMask);
    M13_DP(&ctx, PFN_vkCmdSetStencilWriteMask, vkCmdSetStencilWriteMask);

    /* Part A: CullMode / FrontFace / RasterizerDiscard */
    VkImage colImg, dsImg; VkDeviceMemory colM, dsM; VkImageView colV, dsV;
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 16, 16, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &colImg, &colM, &colV);
    m13_mk_img(&ctx, VK_FORMAT_D24_UNORM_S8_UINT, 16, 16, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT, VK_IMAGE_VIEW_TYPE_2D, &dsImg, &dsM, &dsV);
    VkBuffer rb; VkDeviceMemory rbM; uint8_t *px;
    m13_mk_host_buf(&ctx, 16 * 16 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbM, (void **)&px);

    VkPipelineLayout plEmpty; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &plEmpty);
    VkShaderModule vTri = m13_load_sm(&ctx, "tri.spv"), fSnorm = m13_load_sm(&ctx, "snorm_frag.spv");
    VkPipelineShaderStageCreateInfo stA[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vTri, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fSnorm, "main" },
    };
    VkPipelineVertexInputStateCreateInfo visA = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo iaA = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { 0 }; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };
    VkDynamicState dsA[6] = { VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE };
    VkPipelineDynamicStateCreateInfo dsiA = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 6, dsA };
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM, dsf = VK_FORMAT_D24_UNORM_S8_UINT;
    VkPipelineRenderingCreateInfo priA = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf };
    VkGraphicsPipelineCreateInfo gciA = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &priA, 0, 2, stA, &visA, &iaA, NULL, &vp, &rs, &ms, NULL, &cbs, &dsiA, plEmpty, 0, 0, 0, -1 };
    VkPipeline gpA; vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciA, NULL, &gpA);

    uint8_t rVals[3] = { 0 };
    for (int rd = 0; rd < 3; rd++) {
        m13_begin_cb(&ctx);
        VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, colImg, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, colV, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0,0,0,1}}} };
        vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{16,16}}, 1, 0, 1, &att});
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gpA);
        VkViewport vpp = { 0, 0, 16, 16, 0, 1 }; VkRect2D scc = { {0, 0}, {16, 16} };
        vkCmdSetViewportWithCountEXT(ctx.cb, 1, &vpp);
        vkCmdSetScissorWithCountEXT(ctx.cb, 1, &scc);
        vkCmdSetPrimitiveTopologyEXT(ctx.cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        vkCmdSetFrontFaceEXT(ctx.cb, VK_FRONT_FACE_CLOCKWISE);
        vkCmdSetCullModeEXT(ctx.cb, rd == 1 ? VK_CULL_MODE_FRONT_AND_BACK : VK_CULL_MODE_NONE);
        vkCmdSetRasterizerDiscardEnableEXT(ctx.cb, rd == 2 ? VK_TRUE : VK_FALSE);
        vkCmdDraw(ctx.cb, 3, 1, 0, 0);
        vkCmdEndRenderingKHR(ctx.cb);
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT; b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {16,16,1} };
        vkCmdCopyImageToBuffer(ctx.cb, colImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
        m13_submit_wait(&ctx);
        rVals[rd] = px[(8*16 + 8)*4];
    }
    printf("[eds-cull] none=%u cullAll=%u discard=%u\n", rVals[0], rVals[1], rVals[2]);
    if (!(rVals[0] > 100 && rVals[1] == 0 && rVals[2] == 0)) m13_fail(&ctx, "cull/discard");

    /* Part B: BindVertexBuffers2 stride + Depth + Stencil + PrimitiveRestart + DepthBias */
    VkBuffer vb, ib; VkDeviceMemory vbm, ibm; float *vbp; uint16_t *ibp;
    m13_mk_host_buf(&ctx, 1024, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vb, &vbm, (void **)&vbp);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &ib, &ibm, (void **)&ibp);
    float triA[3][4] = { {-1,-1,0.5f,0}, {3,-1,0.5f,0}, {-1,3,0.5f,0} };
    float triB[3][4] = { {-1,-1,0.8f,0}, {3,-1,0.8f,0}, {-1,3,0.8f,0} };
    memcpy(vbp, triA, sizeof(triA)); memcpy(vbp + 12, triB, sizeof(triB));
    ibp[0]=0; ibp[1]=1; ibp[2]=2; ibp[3]=0xffff; ibp[4]=3; ibp[5]=4; ibp[6]=5;

    VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20 };
    VkPipelineLayout plB; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 0, NULL, 1, &pcr}, NULL, &plB);
    VkShaderModule vPos3 = m13_load_sm(&ctx, "vb_pos3.spv"), fPc = m13_load_sm(&ctx, "color_pc.spv");
    VkPipelineShaderStageCreateInfo stB[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vPos3, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fPc, "main" },
    };
    VkVertexInputBindingDescription vbd = { 0, 12, VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription vad = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 };
    VkPipelineVertexInputStateCreateInfo visB = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 1, &vbd, 1, &vad };
    VkPipelineInputAssemblyStateCreateInfo iaB = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP };
    VkPipelineDepthStencilStateCreateInfo dss = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    VkDynamicState dsB[15] = {
        VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT,
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE,
        VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
        VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,
        VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_DEPTH_BIAS,
        VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE
    };
    VkPipelineDynamicStateCreateInfo dsiB = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 15, dsB };
    VkPipelineRenderingCreateInfo priB = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf, dsf, dsf };
    VkGraphicsPipelineCreateInfo gciB = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &priB, 0, 2, stB, &visB, &iaB, NULL, &vp, &rs, &ms, &dss, &cbs, &dsiB, plB, 0, 0, 0, -1 };
    VkPipeline gpB; vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gciB, NULL, &gpB);

    m13_begin_cb(&ctx);
    VkImageMemoryBarrier cb1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, colImg, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
    VkImageMemoryBarrier db1 = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, ~0u, ~0u, dsImg, {VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT,0,1,0,1} };
    VkImageMemoryBarrier init2[2] = { cb1, db1 };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0, 0, NULL, 0, NULL, 2, init2);
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, colV, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0,0,0,1}}} };
    VkClearValue dcv; dcv.depthStencil.depth = 1.0f; dcv.depthStencil.stencil = 0;
    VkRenderingAttachmentInfo da = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, dsV, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, dcv };
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{16,16}}, 1, 0, 1, &ca, &da, &da});
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gpB);
    VkViewport vpp = { 0, 0, 16, 16, 0, 1 }; VkRect2D scc = { {0, 0}, {16, 16} };
    vkCmdSetViewportWithCountEXT(ctx.cb, 1, &vpp); vkCmdSetScissorWithCountEXT(ctx.cb, 1, &scc);
    vkCmdSetPrimitiveTopologyEXT(ctx.cb, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    vkCmdSetCullModeEXT(ctx.cb, VK_CULL_MODE_NONE); vkCmdSetFrontFaceEXT(ctx.cb, VK_FRONT_FACE_CLOCKWISE);
    vkCmdSetRasterizerDiscardEnableEXT(ctx.cb, VK_FALSE);
    VkDeviceSize voff = 0, vsz = 1024, vstr = 16;
    vkCmdBindVertexBuffers2EXT(ctx.cb, 0, 1, &vb, &voff, &vsz, &vstr);
    vkCmdBindIndexBuffer(ctx.cb, ib, 0, VK_INDEX_TYPE_UINT16);
    vkCmdSetPrimitiveRestartEnableEXT(ctx.cb, VK_TRUE);
    vkCmdSetDepthTestEnableEXT(ctx.cb, VK_TRUE); vkCmdSetDepthWriteEnableEXT(ctx.cb, VK_TRUE);
    vkCmdSetDepthCompareOpEXT(ctx.cb, VK_COMPARE_OP_LESS);
    vkCmdSetDepthBiasEnableEXT(ctx.cb, VK_FALSE); vkCmdSetDepthBias(ctx.cb, 0, 0, 0);
    vkCmdSetStencilTestEnableEXT(ctx.cb, VK_TRUE);
    vkCmdSetStencilCompareMask(ctx.cb, VK_STENCIL_FACE_FRONT_AND_BACK, 0xFF);
    vkCmdSetStencilWriteMask(ctx.cb, VK_STENCIL_FACE_FRONT_AND_BACK, 0xFF);
    vkCmdSetStencilReference(ctx.cb, VK_STENCIL_FACE_FRONT_AND_BACK, 1);
    vkCmdSetStencilOpEXT(ctx.cb, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS);

    float pc1[5]={0,1,0,1,0}, pc2[5]={1,0,0,1,0}, pc3[5]={0,0,1,1,0}, pc4[5]={1,1,0,1,0};
    vkCmdPushConstants(ctx.cb, plB, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc1); vkCmdDrawIndexed(ctx.cb, 3, 1, 0, 0, 0);
    vkCmdPushConstants(ctx.cb, plB, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc2); vkCmdDrawIndexed(ctx.cb, 7, 1, 0, 0, 0);
    vkCmdSetDepthCompareOpEXT(ctx.cb, VK_COMPARE_OP_ALWAYS);
    vkCmdSetStencilReference(ctx.cb, VK_STENCIL_FACE_FRONT_AND_BACK, 2);
    vkCmdSetStencilOpEXT(ctx.cb, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL);
    vkCmdPushConstants(ctx.cb, plB, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc3); vkCmdDrawIndexed(ctx.cb, 3, 1, 4, 0, 0);
    vkCmdSetStencilTestEnableEXT(ctx.cb, VK_FALSE);
    vkCmdSetDepthCompareOpEXT(ctx.cb, VK_COMPARE_OP_LESS);
    vkCmdSetDepthBiasEnableEXT(ctx.cb, VK_TRUE); vkCmdSetDepthBias(ctx.cb, -1000.0f, 0.0f, 0.0f);
    vkCmdPushConstants(ctx.cb, plB, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc4); vkCmdDrawIndexed(ctx.cb, 3, 1, 0, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    cb1.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; cb1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT; cb1.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; cb1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &cb1);
    VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {16,16,1} };
    vkCmdCopyImageToBuffer(ctx.cb, colImg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    m13_submit_wait(&ctx);

    uint8_t *p = &px[(8*16 + 8)*4];
    printf("[eds-depth-stencil] center=(%u,%u,%u,%u) expect (255,255,0,255)\n", p[0], p[1], p[2], p[3]);
    if (p[0]!=255 || p[1]!=255 || p[2]!=0 || p[3]!=255) m13_fail(&ctx, "VB2/depth/stencil/restart/bias");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_extended_dynamic_state (EDS1+EDS2)\n");
    return 0;
}
