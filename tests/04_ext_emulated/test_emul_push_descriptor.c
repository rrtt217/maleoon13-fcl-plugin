/* Extension: VK_KHR_push_descriptor | Activation: software emulation (pool + incremental cache) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_push", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_push_descriptor")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDevicePushDescriptorPropertiesKHR pdp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &pdp };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &p2);
    if (pdp.maxPushDescriptors < 32) { m13_fail(&ctx, "maxPushDescriptors too small"); return 1; }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    const char *exts[] = { "VK_KHR_dynamic_rendering", "VK_KHR_push_descriptor" };
    if (m13_init_dev(&ctx, &fDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorUpdateTemplate, vkCreateDescriptorUpdateTemplate);
    M13_DP(&ctx, PFN_vkDestroyDescriptorUpdateTemplate, vkDestroyDescriptorUpdateTemplate);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSetWithTemplate, vkUpdateDescriptorSetWithTemplate);
    M13_DP(&ctx, PFN_vkGetDescriptorSetLayoutSupport, vkGetDescriptorSetLayoutSupport);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkCreateSampler, vkCreateSampler);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdPushDescriptorSetKHR, vkCmdPushDescriptorSetKHR);
    M13_DP(&ctx, PFN_vkCmdPushDescriptorSetWithTemplateKHR, vkCmdPushDescriptorSetWithTemplateKHR);
    M13_DP(&ctx, PFN_vkCmdPushConstants, vkCmdPushConstants);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdClearColorImage, vkCmdClearColorImage);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);

    /* Part A: Compute multi-push, CB reset recycling, and incremental persistence */
    VkBuffer outB, uB1, uB2, sB; VkDeviceMemory mOut, mU1, mU2, mS;
    uint32_t *ov, *u1, *u2, *sv;
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &outB, &mOut, (void **)&ov);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &uB1, &mU1, (void **)&u1);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &uB2, &mU2, (void **)&u2);
    m13_mk_host_buf(&ctx, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &sB, &mS, (void **)&sv);
    memset(ov, 0, 256); u1[0]=3; u1[1]=5; u2[0]=10; u2[1]=1;
    for (int i = 0; i < 16; i++) sv[i] = 100;

    VkImage timg; VkDeviceMemory tm; VkImageView tiv;
    m13_mk_img(&ctx, VK_FORMAT_R32_UINT, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &timg, &tm, &tiv);
    VkSampler samp; vkCreateSampler(ctx.dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &samp);

    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayout sl0; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &sl0);
    VkDescriptorSetLayoutBinding pb[3] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayoutCreateInfo pslci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, 3, pb };
    VkDescriptorSetLayoutSupport sup = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT };
    vkGetDescriptorSetLayoutSupport(ctx.dev, &pslci, &sup);
    if (!sup.supported) m13_fail(&ctx, "GetDescriptorSetLayoutSupport");
    VkDescriptorSetLayout slp; vkCreateDescriptorSetLayout(ctx.dev, &pslci, NULL, &slp);
    VkDescriptorSetLayout sls[2] = { sl0, slp };
    VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 };
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 2, sls, 1, &pcr}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 4, 1, &ps}, NULL, &dp);
    VkDescriptorSet set0; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &sl0}, &set0);
    VkDescriptorBufferInfo obi = { outB, 0, 256 };
    vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set0, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &obi}, 0, NULL);

    VkShaderModule csm = m13_load_sm(&ctx, "push_test.spv");
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = csm; cci.stage.pName = "main"; cci.layout = pl;
    VkPipeline cp; vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &cp);

    VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    m13_begin_cb(&ctx);
    VkImageMemoryBarrier tb = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ~0u, ~0u, timg, rng };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &tb);
    VkClearColorValue ccv = { .uint32 = {7, 0, 0, 0} };
    vkCmdClearColorImage(ctx.cb, timg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &ccv, 1, &rng);
    tb.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; tb.dstAccessMask=VK_ACCESS_SHADER_READ_BIT; tb.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; tb.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &tb);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set0, 0, NULL);
    VkDescriptorBufferInfo ubi1={uB1,0,8}, ubi2={uB2,0,8}, sbi={sB,0,256}; VkDescriptorImageInfo ii1={samp,tiv,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w3[3] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,0,0,0,1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,NULL,&ubi1},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,0,1,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,NULL,&sbi},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,0,2,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&ii1},
    };
    uint32_t idx = 0;
    vkCmdPushDescriptorSetKHR(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1, 3, w3);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx); vkCmdDispatch(ctx.cb, 1, 1, 1);
    /* Incremental: update ONLY binding 0; bindings 1 and 2 must persist */
    w3[0].pBufferInfo = &ubi2; idx = 1;
    vkCmdPushDescriptorSetKHR(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1, 1, w3);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx); vkCmdDispatch(ctx.cb, 1, 1, 1);
    m13_submit_wait(&ctx);
    if (ov[0] != 312 || ov[1] != 1008) m13_fail(&ctx, "compute push/incremental");

    /* CB reset recycling */
    u1[0] = 2; u1[1] = 0; w3[0].pBufferInfo = &ubi1; idx = 2;
    m13_begin_cb(&ctx);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set0, 0, NULL);
    vkCmdPushDescriptorSetKHR(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1, 3, w3);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx); vkCmdDispatch(ctx.cb, 1, 1, 1);
    m13_submit_wait(&ctx);
    if (ov[2] != 207) m13_fail(&ctx, "CB reset recycling");

    /* Part A2: vkCmdPushDescriptorSetWithTemplateKHR (compute + incremental + regular template passthrough) */
    struct CompPushPayload {
        uint64_t pad0;
        VkDescriptorBufferInfo ubo;
        uint32_t pad1[4]; /* intentional gap to verify entry offset */
        VkDescriptorBufferInfo ssbo;
        VkDescriptorImageInfo img;
    } cPayload;
    memset(&cPayload, 0, sizeof(cPayload));
    u1[0] = 4; u1[1] = 3; /* 4*100 + 3 + 7 = 410 */
    u2[0] = 7; u2[1] = 2; /* 7*100 + 2 + 7 = 709 */
    cPayload.ubo = ubi1;
    cPayload.ssbo = sbi;
    cPayload.img = ii1;

    VkDescriptorUpdateTemplateEntry ctEntries[3] = {
        { 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, offsetof(struct CompPushPayload, ubo), sizeof(VkDescriptorBufferInfo) },
        { 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, offsetof(struct CompPushPayload, ssbo), sizeof(VkDescriptorBufferInfo) },
        { 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, offsetof(struct CompPushPayload, img), sizeof(VkDescriptorImageInfo) },
    };
    VkDescriptorUpdateTemplateCreateInfo ctci = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, NULL, 0,
        3, ctEntries, VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR,
        VK_NULL_HANDLE, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1
    };
    VkDescriptorUpdateTemplate compTmpl = VK_NULL_HANDLE;
    if (vkCreateDescriptorUpdateTemplate(ctx.dev, &ctci, NULL, &compTmpl) != VK_SUCCESS || !compTmpl)
        m13_fail(&ctx, "create push template (compute)");

    /* Partial template: updates ONLY binding 0 to verify incremental cache merge with template */
    VkDescriptorUpdateTemplateEntry ctPartEntry = {
        0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 0, sizeof(VkDescriptorBufferInfo)
    };
    VkDescriptorUpdateTemplateCreateInfo ctPartCi = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, NULL, 0,
        1, &ctPartEntry, VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR,
        VK_NULL_HANDLE, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1
    };
    VkDescriptorUpdateTemplate compPartTmpl = VK_NULL_HANDLE;
    if (vkCreateDescriptorUpdateTemplate(ctx.dev, &ctPartCi, NULL, &compPartTmpl) != VK_SUCCESS || !compPartTmpl)
        m13_fail(&ctx, "create partial push template");

    /* Regular (non-push) template passthrough regression check on set0 */
    VkDescriptorUpdateTemplateEntry regEntry = { 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 0, sizeof(VkDescriptorBufferInfo) };
    VkDescriptorUpdateTemplateCreateInfo regCi = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, NULL, 0,
        1, &regEntry, VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET,
        sl0, VK_PIPELINE_BIND_POINT_COMPUTE, VK_NULL_HANDLE, 0
    };
    VkDescriptorUpdateTemplate regTmpl = VK_NULL_HANDLE;
    if (vkCreateDescriptorUpdateTemplate(ctx.dev, &regCi, NULL, &regTmpl) != VK_SUCCESS || !regTmpl)
        m13_fail(&ctx, "create regular descriptor update template");
    vkUpdateDescriptorSetWithTemplate(ctx.dev, set0, regTmpl, &obi);

    m13_begin_cb(&ctx);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set0, 0, NULL);
    idx = 3;
    vkCmdPushDescriptorSetWithTemplateKHR(ctx.cb, compTmpl, pl, 1, &cPayload);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx); vkCmdDispatch(ctx.cb, 1, 1, 1);
    idx = 4;
    vkCmdPushDescriptorSetWithTemplateKHR(ctx.cb, compPartTmpl, pl, 1, &ubi2);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx); vkCmdDispatch(ctx.cb, 1, 1, 1);
    m13_submit_wait(&ctx);
    if (ov[3] != 410 || ov[4] != 709) m13_fail(&ctx, "compute push template / incremental");
    vkDestroyDescriptorUpdateTemplate(ctx.dev, compTmpl, NULL);
    vkDestroyDescriptorUpdateTemplate(ctx.dev, compPartTmpl, NULL);
    vkDestroyDescriptorUpdateTemplate(ctx.dev, regTmpl, NULL);

    /* Part B: Graphics pipeline + >32 heap fallback + incompatible bind disturbance */
    VkBuffer ub; VkDeviceMemory um; float *up;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &ub, &um, (void **)&up);
    up[0]=0.25f; up[1]=0.5f; up[2]=0.0f; up[3]=1.0f;
    VkImage tex, rt; VkDeviceMemory txm, rtm; VkImageView tv, rtv;
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 2, 2, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &tex, &txm, &tv);
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 8, 8, VK_SAMPLE_COUNT_1_BIT, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &rt, &rtm, &rtv);
    VkBuffer rb; VkDeviceMemory rbm; uint8_t *rbp;
    m13_mk_host_buf(&ctx, 8 * 8 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbm, (void **)&rbp);

    VkDescriptorSetLayoutBinding gb[2] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT },
    };
    VkDescriptorSetLayout gdsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, 2, gb}, NULL, &gdsl);
    VkPipelineLayout gpl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &gdsl}, NULL, &gpl);
    VkDescriptorSetLayoutBinding b36[36]; VkDescriptorBufferInfo bi36[36]; VkWriteDescriptorSet w36[36];
    for (int i = 0; i < 36; i++) {
        b36[i] = (VkDescriptorSetLayoutBinding){ (uint32_t)i, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT };
        bi36[i] = (VkDescriptorBufferInfo){ ub, 0, 16 };
        w36[i] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, 0, (uint32_t)i, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &bi36[i] };
    }
    VkDescriptorSetLayout dsl36; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, 36, b36}, NULL, &dsl36);
    VkPipelineLayout pl36; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl36}, NULL, &pl36);

    VkShaderModule vsm = m13_load_sm(&ctx, "tri.spv"), fsm = m13_load_sm(&ctx, "push_gfx.spv");
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo pri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf };
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vsm, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm, "main" },
    };
    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp0 = { 0, 0, 8, 8, 0, 1 }; VkRect2D sc0 = { {0, 0}, {8, 8} };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp0, 1, &sc0 };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { 0 }; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };
    VkGraphicsPipelineCreateInfo gci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pri, 0, 2, st, &vis, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, NULL, gpl, 0, 0, 0, -1 };
    VkPipeline gp; vkCreateGraphicsPipelines(ctx.dev, 0, 1, &gci, NULL, &gp);

    m13_begin_cb(&ctx);
    VkImageMemoryBarrier bt = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ~0u, ~0u, tex, rng };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bt);
    VkClearColorValue tcc = {{0.5f, 0.25f, 0.75f, 0.0f}};
    vkCmdClearColorImage(ctx.cb, tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &tcc, 1, &rng);
    bt.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; bt.dstAccessMask=VK_ACCESS_SHADER_READ_BIT; bt.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; bt.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &bt);
    vkCmdPushDescriptorSetKHR(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl36, 0, 36, w36);
    VkImageMemoryBarrier brt = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ~0u, ~0u, rt, rng };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &brt);
    VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, rtv, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, {{{0,0,0,1}}} };
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{8,8}}, 1, 0, 1, &att});
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
    VkDescriptorBufferInfo pbi = { ub, 0, 16 }; VkDescriptorImageInfo pii = { samp, tv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet pw[2] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,0,0,0,1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,NULL,&pbi},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,NULL,0,1,0,1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&pii},
    };
    vkCmdPushDescriptorSetKHR(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gpl, 0, 2, pw);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    brt.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; brt.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT; brt.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; brt.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &brt);
    VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {8,8,1} };
    vkCmdCopyImageToBuffer(ctx.cb, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    m13_submit_wait(&ctx);

    uint8_t *px = &rbp[(4*8 + 4)*4];
    if (abs((int)px[0]-191)>3 || abs((int)px[1]-191)>3 || abs((int)px[2]-191)>3 || px[3]!=255) m13_fail(&ctx, "gfx/>32 push");

    /* Part C: Graphics push descriptor with template (verifies Zink's exact draw path) */
    struct GfxPushPayload {
        VkDescriptorBufferInfo ubo;
        uint64_t gap;
        VkDescriptorImageInfo img;
    } gPayload = { { ub, 0, 16 }, 0x12345678ULL, { samp, tv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } };
    up[0] = 0.0f; up[1] = 0.25f; up[2] = 0.25f; up[3] = 1.0f; /* tex(0.5,0.25,0.75)+ubo(0,0.25,0.25) = (0.5,0.5,1.0) -> (128,128,255,255) */
    VkDescriptorUpdateTemplateEntry gtEntries[2] = {
        { 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, offsetof(struct GfxPushPayload, ubo), sizeof(VkDescriptorBufferInfo) },
        { 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, offsetof(struct GfxPushPayload, img), sizeof(VkDescriptorImageInfo) },
    };
    VkDescriptorUpdateTemplateCreateInfo gtci = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, NULL, 0,
        2, gtEntries, VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_PUSH_DESCRIPTORS_KHR,
        VK_NULL_HANDLE, VK_PIPELINE_BIND_POINT_GRAPHICS, gpl, 0
    };
    VkDescriptorUpdateTemplate gfxTmpl = VK_NULL_HANDLE;
    if (vkCreateDescriptorUpdateTemplate(ctx.dev, &gtci, NULL, &gfxTmpl) != VK_SUCCESS || !gfxTmpl)
        m13_fail(&ctx, "create push template (graphics)");

    m13_begin_cb(&ctx);
    brt.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT; brt.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; brt.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; brt.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &brt);
    vkCmdBeginRenderingKHR(ctx.cb, &(VkRenderingInfo){VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, {{0,0},{8,8}}, 1, 0, 1, &att});
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
    vkCmdPushDescriptorSetWithTemplateKHR(ctx.cb, gfxTmpl, gpl, 0, &gPayload);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);
    brt.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; brt.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT; brt.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; brt.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &brt);
    vkCmdCopyImageToBuffer(ctx.cb, rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    m13_submit_wait(&ctx);
    vkDestroyDescriptorUpdateTemplate(ctx.dev, gfxTmpl, NULL);

    uint8_t *px2 = &rbp[(4*8 + 4)*4];
    if (abs((int)px2[0]-128)>3 || abs((int)px2[1]-128)>3 || abs((int)px2[2]-255)>3 || px2[3]!=255) m13_fail(&ctx, "gfx push template");
    printf("[push] comp=(%u,%u,%u) tmplComp=(%u,%u) gfx=(%u,%u,%u,%u) tmplGfx=(%u,%u,%u,%u)\n",
           ov[0], ov[1], ov[2], ov[3], ov[4], px[0], px[1], px[2], px[3], px2[0], px2[1], px2[2], px2[3]);

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_push_descriptor\n");
    return 0;
}
