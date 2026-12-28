/* Workaround: transparent SNORM COLOR_ATTACHMENT -> FP16 substitution (queries + 7 formats + RP1/RP2 + pNext safety) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    const char *iExts[] = { "VK_KHR_get_physical_device_properties2" };
    if (m13_init_inst(&ctx, "emul_snorm", VK_API_VERSION_1_3, 1, iExts) != 0) return 1;

    /* 1. FormatProperties(1/2) & ImageFormatProperties(1/2) with pNext preservation */
    VkFormatProperties p1; ctx.vkGetPhysicalDeviceFormatProperties(ctx.pd, VK_FORMAT_R8G8B8A8_SNORM, &p1);
    VkFormatProperties2 p2 = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2 };
    ctx.vkGetPhysicalDeviceFormatProperties2(ctx.pd, VK_FORMAT_R8G8B8A8_SNORM, &p2);
    VkImageFormatProperties ip1;
    VkResult ri1 = ctx.vkGetPhysicalDeviceImageFormatProperties(ctx.pd, VK_FORMAT_R16G16B16A16_SNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &ip1);
    VkExternalImageFormatProperties eifp = { VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES };
    VkImageFormatProperties2 ip2 = { VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &eifp };
    VkPhysicalDeviceImageFormatInfo2 info = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, NULL, VK_FORMAT_R8G8B8A8_SNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0 };
    VkResult ri2 = ctx.vkGetPhysicalDeviceImageFormatProperties2(ctx.pd, &info, &ip2);
    if (!(p1.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) ||
        !(p2.formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) ||
        ri1 != VK_SUCCESS || ri2 != VK_SUCCESS || ip2.pNext != &eifp) {
        m13_fail(&ctx, "FormatProperties(1/2) / ImageFormatProperties(1/2)");
    }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    const char *exts[] = { "VK_KHR_dynamic_rendering" };
    if (m13_init_dev(&ctx, &fDyn, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateImage, vkCreateImage);
    M13_DP(&ctx, PFN_vkDestroyImage, vkDestroyImage);
    M13_DP(&ctx, PFN_vkGetImageMemoryRequirements, vkGetImageMemoryRequirements);
    M13_DP(&ctx, PFN_vkAllocateMemory, vkAllocateMemory);
    M13_DP(&ctx, PFN_vkFreeMemory, vkFreeMemory);
    M13_DP(&ctx, PFN_vkBindImageMemory, vkBindImageMemory);
    M13_DP(&ctx, PFN_vkCreateImageView, vkCreateImageView);
    M13_DP(&ctx, PFN_vkDestroyImageView, vkDestroyImageView);
    M13_DP(&ctx, PFN_vkCreateRenderPass, vkCreateRenderPass);
    M13_DP(&ctx, PFN_vkCreateRenderPass2, vkCreateRenderPass2);
    M13_DP(&ctx, PFN_vkDestroyRenderPass, vkDestroyRenderPass);
    M13_DP(&ctx, PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    M13_DP(&ctx, PFN_vkDestroyFramebuffer, vkDestroyFramebuffer);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateSampler, vkCreateSampler);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    M13_DP(&ctx, PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdSetViewport, vkCmdSetViewport);
    M13_DP(&ctx, PFN_vkCmdSetScissor, vkCmdSetScissor);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyBufferToImage, vkCmdCopyBufferToImage);

    VkShaderModule vsm = m13_load_sm(&ctx, "tri.spv"), fsm = m13_load_sm(&ctx, "snorm_frag.spv"), csm = m13_load_sm(&ctx, "read_img.spv");
    VkPipelineLayout gpl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &gpl);
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vsm, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm, "main" },
    };
    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp0={0,0,16,16,0,1}; VkRect2D sc0={{0,0},{16,16}};
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp0, 1, &sc0 };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { 0 }; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };

    /* 2. All 7 SNORM formats as COLOR_ATTACHMENT render targets + RP1 + RP2 + non-FLI pNext immutability */
    struct { VkFormat fmt; const char *name; } fmts[7] = {
        { VK_FORMAT_R8_SNORM, "R8_SNORM" }, { VK_FORMAT_R16_SNORM, "R16_SNORM" },
        { VK_FORMAT_R8G8_SNORM, "R8G8_SNORM" }, { VK_FORMAT_R16G16_SNORM, "R16G16_SNORM" },
        { VK_FORMAT_R8G8B8_SNORM, "R8G8B8_SNORM" }, { VK_FORMAT_R8G8B8A8_SNORM, "R8G8B8A8_SNORM" },
        { VK_FORMAT_R16G16B16A16_SNORM, "R16G16B16A16_SNORM" },
    };
    for (int i = 0; i < 7; i++) {
        VkFormat vf = fmts[i].fmt;
        VkImageFormatListCreateInfo fli = { VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, NULL, 1, &vf };
        VkImageStencilUsageCreateInfo stu = { VK_STRUCTURE_TYPE_IMAGE_STENCIL_USAGE_CREATE_INFO, &fli, 0 };
        VkImage img; VkDeviceMemory im; VkImageView iv;
        VkResult rImg = vkCreateImage(ctx.dev, &(VkImageCreateInfo){VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &stu, 0, VK_IMAGE_TYPE_2D, vf, {8,8,1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT}, NULL, &img);
        if (rImg != VK_SUCCESS || stu.pNext != &fli || fli.pNext != NULL || vf != fmts[i].fmt) { m13_fail(&ctx, fmts[i].name); continue; }
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(ctx.dev, img, &mr);
        vkAllocateMemory(ctx.dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, m13_pick_mem(&ctx, mr.memoryTypeBits, 1)}, NULL, &im);
        vkBindImageMemory(ctx.dev, img, im, 0);
        VkResult rView = vkCreateImageView(ctx.dev, &(VkImageViewCreateInfo){VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, img, VK_IMAGE_VIEW_TYPE_2D, vf, {0,0,0,0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}}, NULL, &iv);
        VkAttachmentDescription ad1={0,vf,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference ar1={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}; VkSubpassDescription sd1={0,VK_PIPELINE_BIND_POINT_GRAPHICS,0,NULL,1,&ar1};
        VkRenderPass rp1; VkResult rRp1 = vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,NULL,0,1,&ad1,1,&sd1}, NULL, &rp1);
        VkAttachmentDescription2 ad2={VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2,NULL,0,vf,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference2 ar2={VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2,NULL,0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_ASPECT_COLOR_BIT};
        VkSubpassDescription2 sd2={VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2,NULL,0,VK_PIPELINE_BIND_POINT_GRAPHICS,0,0,NULL,1,&ar2};
        VkRenderPass rp2; VkResult rRp2 = vkCreateRenderPass2(ctx.dev, &(VkRenderPassCreateInfo2){VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2,NULL,0,1,&ad2,1,&sd2}, NULL, &rp2);
        VkPipeline gp; VkGraphicsPipelineCreateInfo gci={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,NULL,0,2,st,&vis,&ia,NULL,&vp,&rs,&ms,NULL,&cbs,NULL,gpl,rp2,0,0,-1};
        VkResult rPipe = vkCreateGraphicsPipelines(ctx.dev, 0, 1, &gci, NULL, &gp);
        if (rView || rRp1 || rRp2 || rPipe) m13_fail(&ctx, fmts[i].name);
        if (gp) vkDestroyPipeline(ctx.dev, gp, NULL);
        if (rp2) vkDestroyRenderPass(ctx.dev, rp2, NULL);
        if (rp1) vkDestroyRenderPass(ctx.dev, rp1, NULL);
        vkDestroyImageView(ctx.dev, iv, NULL); vkDestroyImage(ctx.dev, img, NULL); vkFreeMemory(ctx.dev, im, NULL);
    }

    /* 3. Exact negative-value RT readback (RGBA16_SNORM) + native byte-layout pure SNORM texture (RGBA8_SNORM) */
    VkImage rt, tex; VkDeviceMemory rtm, txm; VkImageView rtv, tv;
    m13_mk_img(&ctx, VK_FORMAT_R16G16B16A16_SNORM, 16, 16, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &rt, &rtm, &rtv);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_SNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &tex, &txm, &tv);
    VkBuffer outB, stg; VkDeviceMemory om, sm; float *fp; int8_t *sb;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &outB, &om, (void **)&fp);
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &stg, &sm, (void **)&sb);
    memset(sb, 0, 64); sb[0]=-64; sb[1]=32; sb[2]=-32; sb[3]=127;

    VkFormat colFmt = VK_FORMAT_R16G16B16A16_SNORM;
    VkPipelineRenderingCreateInfo pri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &colFmt };
    VkGraphicsPipelineCreateInfo gci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pri, 0, 2, st, &vis, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, NULL, gpl, 0, 0, 0, -1 };
    VkPipeline gp; vkCreateGraphicsPipelines(ctx.dev, 0, 1, &gci, NULL, &gp);

    VkDescriptorSetLayoutBinding cb0[2]={{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,NULL,0,2,cb0}, NULL, &dsl);
    VkPipelineLayout cpl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,NULL,0,1,&dsl}, NULL, &cpl);
    VkComputePipelineCreateInfo cpci={VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; cpci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; cpci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; cpci.stage.module=csm; cpci.stage.pName="main"; cpci.layout=cpl;
    VkPipeline cp; vkCreateComputePipelines(ctx.dev, 0, 1, &cpci, NULL, &cp);

    VkSampler samp; vkCreateSampler(ctx.dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &samp);
    VkDescriptorPoolSize ps[2]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}};
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,NULL,0,2,2,ps}, NULL, &dp);
    VkDescriptorSet ds1, ds2;
    vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,NULL,dp,1,&dsl}, &ds1);
    vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,NULL,dp,1,&dsl}, &ds2);
    VkDescriptorImageInfo di1={samp,rtv,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, di2={samp,tv,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo db1={outB,0,64}, db2={outB,16,64};
    VkWriteDescriptorSet w[4]={
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds1,0,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&di1},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds1,1,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,NULL,&db1},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds2,0,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&di2},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,ds2,1,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,NULL,&db2},
    };
    vkUpdateDescriptorSets(ctx.dev, 4, w, 0, NULL);

    VkImageSubresourceRange rng={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    m13_begin_cb(&ctx);
    VkImageMemoryBarrier bar={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,NULL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,~0u,~0u,tex,rng};
    vkCmdPipelineBarrier(ctx.cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&bar);
    VkBufferImageCopy bic={0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{4,4,1}};
    vkCmdCopyBufferToImage(ctx.cb,stg,tex,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&bic);
    bar.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; bar.dstAccessMask=VK_ACCESS_SHADER_READ_BIT; bar.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; bar.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,NULL,0,NULL,1,&bar);
    VkImageMemoryBarrier rb={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,NULL,0,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,~0u,~0u,rt,rng};
    vkCmdPipelineBarrier(ctx.cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,NULL,0,NULL,1,&rb);
    VkRenderingAttachmentInfo att={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,NULL,rtv,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,0,0,0,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,{{{0,0,0,1}}}};
    vkCmdBeginRenderingKHR(ctx.cb,&(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO,NULL,0,{{0,0},{16,16}},1,0,1,&att});
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,gp); vkCmdDraw(ctx.cb,3,1,0,0);
    vkCmdEndRenderingKHR(ctx.cb);
    rb.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; rb.dstAccessMask=VK_ACCESS_SHADER_READ_BIT; rb.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; rb.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,NULL,0,NULL,1,&rb);
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_COMPUTE,cp);
    vkCmdBindDescriptorSets(ctx.cb,VK_PIPELINE_BIND_POINT_COMPUTE,cpl,0,1,&ds1,0,NULL); vkCmdDispatch(ctx.cb,1,1,1);
    vkCmdBindDescriptorSets(ctx.cb,VK_PIPELINE_BIND_POINT_COMPUTE,cpl,0,1,&ds2,0,NULL); vkCmdDispatch(ctx.cb,1,1,1);
    m13_submit_wait(&ctx);

    printf("[snorm] RT=(%.3f,%.3f,%.3f,%.3f) tex=(%.3f,%.3f,%.3f,%.3f)\n", fp[0],fp[1],fp[2],fp[3], fp[4],fp[5],fp[6],fp[7]);
    if (fabsf(fp[0]-0.5f)>0.002f || fabsf(fp[1]+0.25f)>0.002f || fabsf(fp[2]-0.75f)>0.002f || fabsf(fp[3]-1.0f)>0.002f ||
        fabsf(fp[4]+64.f/127.f)>0.01f || fabsf(fp[5]-32.f/127.f)>0.01f || fabsf(fp[6]+32.f/127.f)>0.01f) {
        m13_fail(&ctx, "SNORM RT/texture readback");
    }

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_snorm_format (7 formats + RP1/2 + FP2/IFP2 + native tex)\n");
    return 0;
}
