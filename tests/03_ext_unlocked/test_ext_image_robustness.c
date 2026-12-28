/* Extension: VK_EXT_image_robustness | Activation: unlocked (compute+frag, neg/pos/lod/layer/storage) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_imgrob", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_image_robustness")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceImageRobustnessFeatures fIR = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fIR };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fIR.robustImageAccess) { m13_fail(&ctx, "feature missing"); return 1; }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &fIR, VK_TRUE };
    const char *exts[] = { "VK_KHR_dynamic_rendering", "VK_EXT_image_robustness" };
    if (m13_init_dev(&ctx, &fDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateSampler, vkCreateSampler);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyBufferToImage, vkCmdCopyBufferToImage);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);

    VkImage imgRG, imgRGU, imgSN, imgArr, imgStor, rt;
    VkDeviceMemory mRG, mRGU, mSN, mArr, mStor, rtM;
    VkImageView ivRG, ivRGU, ivSN, ivArr, ivStor, rtV;
    m13_mk_img(&ctx, VK_FORMAT_R8G8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &imgRG, &mRG, &ivRG);
    m13_mk_img(&ctx, VK_FORMAT_R8G8_UINT, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &imgRGU, &mRGU, &ivRGU);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_SNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &imgSN, &mSN, &ivSN);
    m13_mk_img(&ctx, VK_FORMAT_R8G8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 2, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D_ARRAY, &imgArr, &mArr, &ivArr);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &imgStor, &mStor, &ivStor);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 16, 16, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &rt, &rtM, &rtV);

    VkBuffer stg, outB, rb; VkDeviceMemory stgM, outM, rbM; uint8_t *stgP, *outRaw, *rbP;
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &stg, &stgM, (void **)&stgP);
    m13_mk_host_buf(&ctx, 512, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &outB, &outM, (void **)&outRaw);
    m13_mk_host_buf(&ctx, 16 * 16 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbM, (void **)&rbP);
    memset(stgP, 0, 256);
    for (int i = 0; i < 16; i++) { stgP[i*2]=64; stgP[i*2+1]=191; stgP[32+i*2]=17; stgP[32+i*2+1]=42; }
    int8_t *sn = (int8_t *)(stgP + 64);
    for (int i = 0; i < 16; i++) { sn[i*4]=-64; sn[i*4+1]=32; sn[i*4+2]=-32; sn[i*4+3]=127; }
    for (int i = 0; i < 16; i++) { stgP[128+i*4]=51; stgP[128+i*4+1]=102; stgP[128+i*4+2]=153; stgP[128+i*4+3]=204; }
    float *of = (float *)outRaw; uint32_t *ou = (uint32_t *)(outRaw + 12 * 16);
    for (int i = 0; i < 48; i++) of[i] = 99.f;
    for (int i = 0; i < 16; i++) ou[i] = 99u;

    VkSampler smp; vkCreateSampler(ctx.dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &smp);
    VkDescriptorSetLayoutBinding bs[6] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT|VK_SHADER_STAGE_FRAGMENT_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 6, bs}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
    VkDescriptorPoolSize dps[3] = { {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,4}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1} };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 3, dps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorImageInfo ii0={smp,ivRG,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, ii1={smp,ivRGU,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                          ii2={smp,ivSN,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, ii3={smp,ivArr,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                          ii4={0,ivStor,VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo bi5={outB,0,512};
    VkWriteDescriptorSet ws[6] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds,0,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&ii0},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds,1,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&ii1},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds,2,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&ii2},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds,3,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&ii3},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds,4,0,1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,&ii4},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds,5,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,NULL,&bi5},
    };
    vkUpdateDescriptorSets(ctx.dev, 6, ws, 0, NULL);

    VkShaderModule csm=m13_load_sm(&ctx,"oob_robust.spv"), vsm=m13_load_sm(&ctx,"tri.spv"), fsm=m13_load_sm(&ctx,"oob_frag.spv");
    VkComputePipelineCreateInfo cci={VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; cci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module=csm; cci.stage.pName="main"; cci.layout=pl;
    VkPipeline cp; vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &cp);
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo pri={VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,NULL,0,1,&cf};
    VkPipelineShaderStageCreateInfo fst[2]={{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,NULL,0,VK_SHADER_STAGE_VERTEX_BIT,vsm,"main"},{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,NULL,0,VK_SHADER_STAGE_FRAGMENT_BIT,fsm,"main"}};
    VkPipelineVertexInputStateCreateInfo vis={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia={VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,NULL,0,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport vp0={0,0,16,16,0,1}; VkRect2D sc0={{0,0},{16,16}};
    VkPipelineViewportStateCreateInfo vp={VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,NULL,0,1,&vp0,1,&sc0};
    VkPipelineRasterizationStateCreateInfo rs={VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth=1.0f;
    VkPipelineMultisampleStateCreateInfo ms={VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,NULL,0,VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState cba={0}; cba.colorWriteMask=0xF;
    VkPipelineColorBlendStateCreateInfo cbs={VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,NULL,0,0,0,1,&cba};
    VkGraphicsPipelineCreateInfo gci={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,&pri,0,2,fst,&vis,&ia,NULL,&vp,&rs,&ms,NULL,&cbs,NULL,pl,0,0,0,-1};
    VkPipeline gp; vkCreateGraphicsPipelines(ctx.dev, 0, 1, &gci, NULL, &gp);

    m13_begin_cb(&ctx);
    VkImage imgs[5]={imgRG,imgRGU,imgSN,imgArr,imgStor}; VkDeviceSize offs[5]={0,32,64,0,128};
    for (int i = 0; i < 5; i++) {
        uint32_t lc = (i == 3) ? 2 : 1;
        VkImageMemoryBarrier b={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,NULL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,~0u,~0u,imgs[i],{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,lc}};
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkBufferImageCopy bic={offs[i],0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{4,4,1}};
        vkCmdCopyBufferToImage(ctx.cb, stg, imgs[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
        if (i == 3) { bic.imageSubresource.baseArrayLayer = 1; vkCmdCopyBufferToImage(ctx.cb, stg, imgs[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic); }
        b.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT; b.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.newLayout=(i==4)?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    }
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, 1, 1, 1);

    VkImageMemoryBarrier rtb={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,NULL,0,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,~0u,~0u,rt,{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &rtb);
    VkRenderingAttachmentInfo att={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,NULL,rtV,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,0,0,0,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,{{{1,0,1,1}}}};
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO,NULL,0,{{0,0},{16,16}},1,0,1,&att});
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    rtb.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; rtb.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT; rtb.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; rtb.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &rtb);
    VkBufferImageCopy rbic={0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{16,16,1}};
    vkCmdCopyImageToBuffer(ctx.cb, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &rbic);
    m13_submit_wait(&ctx);

    int f01[4]={1,2,3,8}, f00[4]={5,6,10,11};
    for (int k=0;k<4;k++) { int i=f01[k]; if(!(of[i*4]==0&&of[i*4+1]==0&&of[i*4+2]==0&&of[i*4+3]==1)) m13_fail(&ctx,"OOB (0,0,0,1)"); }
    for (int k=0;k<4;k++) { int i=f00[k]; if(!(of[i*4]==0&&of[i*4+1]==0&&of[i*4+2]==0&&of[i*4+3]==0)) m13_fail(&ctx,"OOB (0,0,0,0)"); }
    for (int i=1;i<=3;i++) if(!(ou[i*4]==0&&ou[i*4+1]==0&&ou[i*4+2]==0&&ou[i*4+3]==1)) m13_fail(&ctx,"OOB uint");
    uint8_t *fp = &rbP[(8*16+8)*4];
    if (!(fp[0]==0&&fp[1]==0&&fp[2]==0&&fp[3]==255)) m13_fail(&ctx,"OOB frag");
    if (fabsf(of[0]-64.f/255.f)>0.02f || ou[0]!=17 || ou[1]!=42 || fabsf(of[16]+64.f/127.f)>0.02f) m13_fail(&ctx,"in-bounds sanity");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_image_robustness (UNORM/UINT/SNORM/2DArray/storage/frag)\n");
    return 0;
}
