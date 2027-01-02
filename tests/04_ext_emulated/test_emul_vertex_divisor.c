/* Extension: VK_EXT_vertex_attribute_divisor | Activation: HW-first (firstInstance==0, VERTEX_RATE=0 fix) + compute fallback (firstInstance>0 / indirect / divisor==0) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_div", VK_API_VERSION_1_2, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_vertex_attribute_divisor")) { m13_fail(&ctx, "ext missing"); return 1; }
    if (!m13_has_ext(&ctx, "VK_KHR_vertex_attribute_divisor")) { m13_fail(&ctx, "khr ext missing"); return 1; }

    VkPhysicalDeviceVertexAttributeDivisorPropertiesKHR dpk = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_PROPERTIES_KHR };
    VkPhysicalDeviceProperties2 props2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &dpk };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &props2);
    if (dpk.maxVertexAttribDivisor < 128 || !dpk.supportsNonZeroFirstInstance) {
        m13_fail(&ctx, "khr divisor props missing"); return 1;
    }

    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT df = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &df };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!df.vertexAttributeInstanceRateDivisor || !df.vertexAttributeInstanceRateZeroDivisor) { m13_fail(&ctx, "feature missing"); return 1; }

    /* Pass VertexAttributeDivisorFeaturesEXT in pNext to exercise stripping path */
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT reqDiv = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, NULL, VK_TRUE, VK_TRUE };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR reqDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &reqDiv, VK_TRUE };
    const char *exts[] = { "VK_KHR_dynamic_rendering", "VK_EXT_vertex_attribute_divisor" };
    if (m13_init_dev(&ctx, &reqDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkCreateRenderPass, vkCreateRenderPass);
    M13_DP(&ctx, PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    M13_DP(&ctx, PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    M13_DP(&ctx, PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindVertexBuffers, vkCmdBindVertexBuffers);
    M13_DP(&ctx, PFN_vkCmdBindIndexBuffer, vkCmdBindIndexBuffer);
    M13_DP(&ctx, PFN_vkCmdSetViewport, vkCmdSetViewport);
    M13_DP(&ctx, PFN_vkCmdSetScissor, vkCmdSetScissor);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdDrawIndexed, vkCmdDrawIndexed);
    M13_DP(&ctx, PFN_vkCmdDrawIndirect, vkCmdDrawIndirect);
    M13_DP(&ctx, PFN_vkCmdDrawIndexedIndirect, vkCmdDrawIndexedIndirect);
    M13_DP(&ctx, PFN_vkCmdDrawIndirectCount, vkCmdDrawIndirectCount);
    M13_DP(&ctx, PFN_vkCmdDrawIndexedIndirectCount, vkCmdDrawIndexedIndirectCount);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkCmdExecuteCommands, vkCmdExecuteCommands);
    M13_DP(&ctx, PFN_vkAllocateCommandBuffers, vkAllocateCommandBuffers);
    M13_DP(&ctx, PFN_vkBeginCommandBuffer, vkBeginCommandBuffer);
    M13_DP(&ctx, PFN_vkEndCommandBuffer, vkEndCommandBuffer);
    M13_DP(&ctx, PFN_vkResetCommandPool, vkResetCommandPool);
    M13_DP(&ctx, PFN_vkFreeCommandBuffers, vkFreeCommandBuffers);

    VkImage rt; VkDeviceMemory rtm; VkImageView rtv;
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &rt, &rtm, &rtv);
    VkBuffer rb; VkDeviceMemory rbm; uint8_t *px;
    m13_mk_host_buf(&ctx, 64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbm, (void **)&px);

    /* Part A: direct + DrawIndirect + DrawIndexedIndirect (non-zero vertexOffset=6, firstInstance=1) + pool reset */
    VkBuffer vbPos, vbInst, indB; VkDeviceMemory mp1, mi1, min1; float *p1, *p2; uint32_t *ip;
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vbPos, &mp1, (void **)&p1);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vbInst, &mi1, (void **)&p2);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT, &indB, &min1, (void **)&ip);
    float quad2[24] = {
        -0.15f,-0.8f, 0.15f,-0.8f, 0.15f,-0.2f, -0.15f,-0.8f, 0.15f,-0.2f, -0.15f,-0.2f,
        -0.15f, 0.2f, 0.15f, 0.2f, 0.15f, 0.8f, -0.15f, 0.2f, 0.15f, 0.8f, -0.15f, 0.8f,
    };
    float instData[32] = { -0.6f,0,0,0, 1,0,0,1,  0.0f,0,0,0, 0,1,0,1,  0.0f,0,0,0, 0,0,1,1,  0.6f,0,0,0, 1,1,0,1 };
    memcpy(p1, quad2, sizeof(quad2)); memcpy(p2, instData, sizeof(instData));
    ip[0]=6; ip[1]=4; ip[2]=0; ip[3]=0; ip[4]=0;
    ip[8]=6; ip[9]=2; ip[10]=0; ip[11]=6; ip[12]=1;
    uint32_t *idxs = (uint32_t *)((char *)ip + 64); for (int i = 0; i < 6; i++) idxs[i] = (uint32_t)i;

    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &pl);
    VkShaderModule v1 = m13_load_sm(&ctx, "div_v.spv"), f1 = m13_load_sm(&ctx, "div_f.spv");
    VkVertexInputBindingDescription vbd1[2] = { {0,8,VK_VERTEX_INPUT_RATE_VERTEX}, {1,32,VK_VERTEX_INPUT_RATE_INSTANCE} };
    VkVertexInputAttributeDescription vad1[3] = { {0,0,VK_FORMAT_R32G32_SFLOAT,0}, {1,1,VK_FORMAT_R32G32_SFLOAT,0}, {2,1,VK_FORMAT_R32G32_SFLOAT,16} };
    VkVertexInputBindingDivisorDescriptionEXT dd1 = { 1, 2 };
    VkPipelineVertexInputDivisorStateCreateInfoEXT ds1 = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT, NULL, 1, &dd1 };
    VkPipelineVertexInputStateCreateInfo vis1 = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, &ds1, 0, 2, vbd1, 3, vad1 };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { 0 }; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dsi = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, dyn };
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo pri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf };
    VkPipelineShaderStageCreateInfo st1[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, v1, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, f1, "main" },
    };
    VkGraphicsPipelineCreateInfo gci1 = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pri, 0, 2, st1, &vis1, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, &dsi, pl, 0, 0, 0, -1 };
    VkPipeline pipe1; vkCreateGraphicsPipelines(ctx.dev, 0, 1, &gci1, NULL, &pipe1);

    for (int round = 0; round < 2; round++) {
        if (round == 1) vkResetCommandPool(ctx.dev, ctx.pool, 0);
        m13_begin_cb(&ctx);
        VkImageMemoryBarrier bar = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, rt, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1} };
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, rtv, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0,0,0,1}}} };
        vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{64,64}}, 1, 0, 1, &att});
        VkViewport vpp={0,0,64,64,0,1}; VkRect2D scc={{0,0},{64,64}};
        vkCmdSetViewport(ctx.cb, 0, 1, &vpp); vkCmdSetScissor(ctx.cb, 0, 1, &scc);
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe1);
        VkBuffer bs1[2]={vbPos,vbInst}; VkDeviceSize os1[2]={0,0};
        vkCmdBindVertexBuffers(ctx.cb, 0, 2, bs1, os1);
        if (round == 0) vkCmdDraw(ctx.cb, 6, 4, 0, 0);
        else {
            vkCmdDrawIndirect(ctx.cb, indB, 0, 1, 20);
            vkCmdBindIndexBuffer(ctx.cb, indB, 64, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexedIndirect(ctx.cb, indB, 32, 1, 20);
        }
        vkCmdEndRenderingKHR(ctx.cb);
        bar.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; bar.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT; bar.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; bar.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        VkBufferImageCopy bic={0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{64,64,1}};
        vkCmdCopyImageToBuffer(ctx.cb, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
        m13_submit_wait(&ctx);
        uint8_t *tL=&px[(16*64+12)*4], *tM=&px[(16*64+32)*4], *tR=&px[(16*64+51)*4];
        if (!(tL[0]==255&&tL[1]==0&&tM[1]==255&&tM[2]==0&&tR[0]==0&&tR[1]==0&&tR[2]==0)) m13_fail(&ctx, round==0?"direct div=2":"indirect div=2");
        if (round == 1) {
            uint8_t *bM=&px[(48*64+32)*4];
            if (!(bM[0]==0&&bM[1]==255&&bM[2]==0)) m13_fail(&ctx, "indexedIndirect vertexOffset=6 firstInst=1");
        }
    }
    vkDestroyPipeline(ctx.dev, pipe1, NULL);

    /* Part B: Dual divisor(2,3) + firstInstance=1 + drawCount=2 + non-zero pOffsets + RP + restore + div=128/1 */
    VkBuffer vbM, offB, colB, indM, idxM; VkDeviceMemory mvbM, moff, mcol, mindM, midxM;
    uint8_t *pvbM; float *pio, *pic; uint32_t *pindM, *pidxM;
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &vbM, &mvbM, (void **)&pvbM);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &offB, &moff, (void **)&pio);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &colB, &mcol, (void **)&pic);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, &indM, &mindM, (void **)&pindM);
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &idxM, &midxM, (void **)&pidxM);
    float quad[12] = { -0.15f,-0.25f, 0.15f,-0.25f, 0.15f,0.25f, -0.15f,-0.25f, 0.15f,0.25f, -0.15f,0.25f };
    float offs[8] = { -0.6f,-0.5f, 0.0f,-0.5f, 0.6f,0.5f, -0.6f,0.5f };
    float cols[16] = { 1,0,0,1, 0,1,0,1, 0,0,1,1, 0,1,1,1 };
    memcpy(pvbM + 64, quad, sizeof(quad)); memcpy(pio + 8, offs, sizeof(offs)); memcpy(pic, cols, sizeof(cols));
    for (int i = 0; i < 6; i++) pidxM[i] = (uint32_t)i;
    pindM[0]=6; pindM[1]=1; pindM[2]=0; pindM[3]=3; pindM[4]=0;
    pindM[5]=6; pindM[6]=1; pindM[7]=0; pindM[8]=0; pindM[9]=0;

    VkAttachmentDescription ad={0,VK_FORMAT_R8G8B8A8_UNORM,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
    VkAttachmentReference ar={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sd={0,VK_PIPELINE_BIND_POINT_GRAPHICS,0,NULL,1,&ar};
    VkRenderPass rp; vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,NULL,0,1,&ad,1,&sd}, NULL, &rp);
    VkFramebuffer fb; vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,NULL,0,rp,1,&rtv,64,64,1}, NULL, &fb);
    VkShaderModule vM=m13_load_sm(&ctx,"div_multi.spv"), fM=m13_load_sm(&ctx,"div_multi_frag.spv");
    VkPipelineShaderStageCreateInfo stM[2]={{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,NULL,0,VK_SHADER_STAGE_VERTEX_BIT,vM,"main"},{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,NULL,0,VK_SHADER_STAGE_FRAGMENT_BIT,fM,"main"}};
    VkVertexInputBindingDescription vbdM[3]={{0,8,VK_VERTEX_INPUT_RATE_VERTEX},{1,8,VK_VERTEX_INPUT_RATE_INSTANCE},{2,16,VK_VERTEX_INPUT_RATE_INSTANCE}};
    VkVertexInputAttributeDescription vadM[3]={{0,0,VK_FORMAT_R32G32_SFLOAT,0},{1,1,VK_FORMAT_R32G32_SFLOAT,0},{2,2,VK_FORMAT_R32G32B32A32_SFLOAT,0}};
    VkVertexInputBindingDivisorDescriptionEXT dDual[2]={{1,2},{2,3}}, d128[2]={{1,128},{2,1}}, dZero[2]={{1,0},{2,0}}, dNpot[2]={{1,5},{2,7}};
    VkPipelineVertexInputDivisorStateCreateInfoEXT dsDual={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,NULL,2,dDual};
    VkPipelineVertexInputDivisorStateCreateInfoEXT ds128={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,NULL,2,d128};
    VkPipelineVertexInputDivisorStateCreateInfoEXT dsZero={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,NULL,2,dZero};
    VkPipelineVertexInputDivisorStateCreateInfoEXT dsNpot={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,NULL,2,dNpot};
    VkPipelineVertexInputStateCreateInfo visDual={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,&dsDual,0,3,vbdM,3,vadM};
    VkPipelineVertexInputStateCreateInfo vis128={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,&ds128,0,3,vbdM,3,vadM};
    VkPipelineVertexInputStateCreateInfo visZero={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,&dsZero,0,3,vbdM,3,vadM};
    VkPipelineVertexInputStateCreateInfo visNpot={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,&dsNpot,0,3,vbdM,3,vadM};
    VkPipelineVertexInputStateCreateInfo visPlain={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,NULL,0,3,vbdM,3,vadM};
    VkViewport vpp={0,0,64,64,0,1}; VkRect2D scc={{0,0},{64,64}};
    VkPipelineViewportStateCreateInfo vpS={VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,NULL,0,1,&vpp,1,&scc};
    VkGraphicsPipelineCreateInfo gciM={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,NULL,0,2,stM,&visDual,&ia,NULL,&vpS,&rs,&ms,NULL,&cbs,NULL,pl,rp,0,0,-1};
    VkPipeline pDual, p128, pZero, pNpot, pPlain;
    vkCreateGraphicsPipelines(ctx.dev,0,1,&gciM,NULL,&pDual);
    gciM.pVertexInputState=&vis128; vkCreateGraphicsPipelines(ctx.dev,0,1,&gciM,NULL,&p128);
    gciM.pVertexInputState=&visZero; vkCreateGraphicsPipelines(ctx.dev,0,1,&gciM,NULL,&pZero);
    gciM.pVertexInputState=&visNpot; vkCreateGraphicsPipelines(ctx.dev,0,1,&gciM,NULL,&pNpot);
    gciM.pVertexInputState=&visPlain; vkCreateGraphicsPipelines(ctx.dev,0,1,&gciM,NULL,&pPlain);

    VkClearValue cv={{{0,0,0,1}}}; VkBuffer bsM[3]={vbM,offB,colB}; VkDeviceSize osM[3]={64,32,0};
    VkBufferImageCopy bic={0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{64,64,1}};
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb,&(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{64,64}},1,&cv},VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindVertexBuffers(ctx.cb,0,3,bsM,osM); vkCmdBindIndexBuffer(ctx.cb,idxM,0,VK_INDEX_TYPE_UINT32);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pDual);
    vkCmdDrawIndexed(ctx.cb,6,4,0,0,1);
    vkCmdDrawIndirect(ctx.cb,indM,0,2,20);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pPlain);
    vkCmdDraw(ctx.cb,6,1,0,0);
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb,rt,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb,1,&bic);
    m13_submit_wait(&ctx);
    uint8_t *pTM=&px[(16*64+32)*4], *pBR=&px[(48*64+51)*4], *pBL=&px[(48*64+12)*4], *pTL=&px[(16*64+12)*4];
    if (!(pTM[1]==255&&pTM[0]==0&&pBR[2]==255&&pBR[0]==0&&pBL[1]==255&&pBL[2]==255&&pTL[0]==255&&pTL[1]==0)) {
        m13_fail(&ctx, "dual(2,3)/firstInst/drawCount=2/pOffsets/restore");
    }

    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb,&(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{64,64}},1,&cv},VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindVertexBuffers(ctx.cb,0,3,bsM,osM);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p128);
    vkCmdDraw(ctx.cb,6,2,0,0);
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb,rt,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb,1,&bic);
    m13_submit_wait(&ctx);
    if (!(pTL[0]==0&&pTL[1]==255&&pTL[2]==0)) m13_fail(&ctx, "divisor=128/1");

    /* Part C: HW-native dual(2,3) firstInstance=0 + interleaved fallback firstInstance=1 -> HW firstInstance=0 */
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb,&(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{64,64}},1,&cv},VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindVertexBuffers(ctx.cb,0,3,bsM,osM); vkCmdBindIndexBuffer(ctx.cb,idxM,0,VK_INDEX_TYPE_UINT32);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pDual);
    /* First: fallback (firstInstance=1, inst 1..2 -> off[1]=TM, col[1]=green) */
    vkCmdDrawIndexed(ctx.cb,6,2,0,0,1);
    /* Immediately after without rebinding pipeline: HW native (firstInstance=0, inst 0..5 ->
     * inst 0,1: off[0]=TL, col[0]=red; inst 2: off[1]=TM, col[0]=red; inst 3: off[1]=TM, col[1]=green;
     * inst 4,5: off[2]=BR, col[1]=green) */
    vkCmdDrawIndexed(ctx.cb,6,6,0,0,0);
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb,rt,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb,1,&bic);
    m13_submit_wait(&ctx);
    if (!(pTL[0]==255&&pTL[1]==0&&pTL[2]==0 && pTM[0]==0&&pTM[1]==255&&pTM[2]==0 && pBR[0]==0&&pBR[1]==255&&pBR[2]==0 && pBL[0]==0&&pBL[1]==0&&pBL[2]==0)) {
        m13_fail(&ctx, "interleaved fallback->hw dual(2,3)");
    }

    /* Part D: HW-native NPOT dual(5,7) with firstInstance=0 (inst 0..9:
     * inst 0..4 -> off[0]=TL, col[0]=red; inst 5..6 -> off[1]=TM, col[0]=red; inst 7..9 -> off[1]=TM, col[1]=green) */
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb,&(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{64,64}},1,&cv},VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindVertexBuffers(ctx.cb,0,3,bsM,osM);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pNpot);
    vkCmdDraw(ctx.cb,6,10,0,0);
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb,rt,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb,1,&bic);
    m13_submit_wait(&ctx);
    if (!(pTL[0]==255&&pTL[1]==0&&pTL[2]==0 && pTM[0]==0&&pTM[1]==255&&pTM[2]==0 && pBR[0]==0&&pBR[1]==0&&pBR[2]==0)) {
        m13_fail(&ctx, "hw-native NPOT dual(5,7)");
    }

    /* Part E: divisor=0 (compute fallback) with firstInstance=0 and firstInstance=1 */
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb,&(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{64,64}},1,&cv},VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindVertexBuffers(ctx.cb,0,3,bsM,osM);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pZero);
    vkCmdDraw(ctx.cb,6,3,0,0); /* all 3 instances -> offs[0]=TL, cols[0]=red */
    vkCmdDraw(ctx.cb,6,3,0,1); /* all 3 instances -> offs[1]=TM, cols[1]=green */
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb,rt,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb,1,&bic);
    m13_submit_wait(&ctx);
    if (!(pTL[0]==255&&pTL[1]==0&&pTL[2]==0 && pTM[0]==0&&pTM[1]==255&&pTM[2]==0 && pBR[0]==0&&pBR[1]==0&&pBR[2]==0)) {
        m13_fail(&ctx, "divisor=0 (firstInst=0 & firstInst=1)");
    }

    /* Part F: DrawIndirectCount + DrawIndexedIndirectCount with dual(2,3) and firstInstance > 0 */
    VkBuffer cntB; VkDeviceMemory mcntB; uint32_t *pcnt;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, &cntB, &mcntB, (void **)&pcnt);
    /* Direct indirect cmd at offset 0: vertexCount=6, instanceCount=4, firstVertex=0, firstInstance=1
     *   -> off(div2): inst 1,2->off[1]=TM, inst 3,4->off[2]=BR; col(div3): inst 1,2,3->col[1]=green, inst 4->col[2]=blue
     * Indexed indirect cmd at offset 64: indexCount=6, instanceCount=1, firstIndex=0, vertexOffset=0, firstInstance=3
     *   -> off(div2): off[3]=BL, col(div3): col[3]=cyan */
    pindM[0]=6; pindM[1]=4; pindM[2]=0; pindM[3]=1;
    pindM[4]=6; pindM[5]=1; pindM[6]=0; pindM[7]=0; /* slot 1 must be skipped since countBuffer==1 */
    pindM[16]=6; pindM[17]=1; pindM[18]=0; pindM[19]=0; pindM[20]=3;
    pindM[21]=6; pindM[22]=1; pindM[23]=0; pindM[24]=0; pindM[25]=0; /* slot 1 must be skipped */
    pcnt[0] = 1;
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb,&(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,NULL,rp,fb,{{0,0},{64,64}},1,&cv},VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindVertexBuffers(ctx.cb,0,3,bsM,osM); vkCmdBindIndexBuffer(ctx.cb,idxM,0,VK_INDEX_TYPE_UINT32);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pDual);
    vkCmdDrawIndirectCount(ctx.cb, indM, 0, cntB, 0, 2, 16);
    vkCmdDrawIndexedIndirectCount(ctx.cb, indM, 64, cntB, 0, 2, 20);
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb,rt,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb,1,&bic);
    m13_submit_wait(&ctx);
    if (!(pTM[0]==0&&pTM[1]==255&&pTM[2]==0 && pBR[0]==0&&pBR[1]==0&&pBR[2]==255 && pBL[0]==0&&pBL[1]==255&&pBL[2]==255 && pTL[0]==0&&pTL[1]==0&&pTL[2]==0)) {
        m13_fail(&ctx, "draw[Indexed]IndirectCount dual(2,3) firstInstance>0");
    }

    /* Part G: Secondary command buffer with divisor=0 + firstInstance=1 executed via vkCmdExecuteCommands */
    VkCommandBuffer secCb = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(ctx.dev, &(VkCommandBufferAllocateInfo){
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, ctx.pool, VK_COMMAND_BUFFER_LEVEL_SECONDARY, 1
    }, &secCb);
    VkCommandBufferInheritanceInfo inh = {
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, NULL, rp, 0, fb, VK_FALSE, 0, 0
    };
    vkBeginCommandBuffer(secCb, &(VkCommandBufferBeginInfo){
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL,
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT, &inh
    });
    vkCmdBindVertexBuffers(secCb, 0, 3, bsM, osM);
    vkCmdBindPipeline(secCb, VK_PIPELINE_BIND_POINT_GRAPHICS, pZero);
    vkCmdDraw(secCb, 6, 3, 0, 1); /* all 3 instances -> offs[1]=TM, cols[1]=green */
    vkEndCommandBuffer(secCb);

    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{64,64}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    vkCmdExecuteCommands(ctx.cb, 1, &secCb);
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    m13_submit_wait(&ctx);
    if (!(pTM[0]==0&&pTM[1]==255&&pTM[2]==0 && pTL[0]==0&&pTL[1]==0&&pTL[2]==0)) {
        m13_fail(&ctx, "secondary CB divisor=0 firstInstance=1");
    }
    vkFreeCommandBuffers(ctx.dev, ctx.pool, 1, &secCb);

    vkDestroyPipeline(ctx.dev, pDual, NULL);
    vkDestroyPipeline(ctx.dev, p128, NULL);
    vkDestroyPipeline(ctx.dev, pZero, NULL);
    vkDestroyPipeline(ctx.dev, pNpot, NULL);
    vkDestroyPipeline(ctx.dev, pPlain, NULL);
    vkFreeCommandBuffers(ctx.dev, ctx.pool, 1, &ctx.cb);
    ctx.cb = VK_NULL_HANDLE;
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_vertex_divisor (hw-direct/npot-5-7/interleaved/zero-div/strip/ind/iind/dual/128/restore/lifecycle)\n");
    return 0;
}
