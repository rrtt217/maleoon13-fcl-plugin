/* Extension: VK_EXT_pipeline_creation_feedback | Activation: unlocked */
#include "../common/m13_test.h"
#include <inttypes.h>

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_pipe_feedback", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_pipeline_creation_feedback")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT fDiv = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, NULL, VK_TRUE, VK_TRUE
    };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &fDiv, VK_TRUE
    };
    const char *exts[] = {
        "VK_EXT_pipeline_creation_feedback",
        "VK_KHR_dynamic_rendering",
        "VK_EXT_vertex_attribute_divisor",
    };
    if (m13_init_dev(&ctx, &fDyn, 3, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreatePipelineCache, vkCreatePipelineCache);
    M13_DP(&ctx, PFN_vkDestroyPipelineCache, vkDestroyPipelineCache);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateSampler, vkCreateSampler);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkPipelineCache pc = 0;
    vkCreatePipelineCache(ctx.dev, &(VkPipelineCacheCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}, NULL, &pc);

    /* 1. Compute pipeline feedback (miss then cache hit) */
    VkDescriptorSetLayoutBinding cb0[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayout cdsl = 0;
    vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, cb0
    }, NULL, &cdsl);
    VkPipelineLayout cpl = 0;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &cdsl
    }, NULL, &cpl);
    VkShaderModule csm = m13_load_sm(&ctx, "read_img.spv");

    VkPipelineCreationFeedback cFb = {0}, cStFb[1] = {{0}};
    VkPipelineCreationFeedbackCreateInfo cFbci = {
        VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO, NULL, &cFb, 1, cStFb
    };
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, &cFbci };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = csm; cci.stage.pName = "main";
    cci.layout = cpl;

    VkPipeline cp1 = 0, cp2 = 0;
    VkResult cr1 = vkCreateComputePipelines(ctx.dev, pc, 1, &cci, NULL, &cp1);
    printf("[fb-comp 1st] r=%d flags=0x%x dur=%" PRIu64 "\n", cr1, cFb.flags, (uint64_t)cFb.duration);
    if (cr1 != VK_SUCCESS ||
        !(cFb.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ||
        (cFb.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) ||
        cFb.duration == 0) {
        m13_fail(&ctx, "compute 1st feedback");
    }

    memset(&cFb, 0, sizeof(cFb)); memset(cStFb, 0, sizeof(cStFb));
    VkResult cr2 = vkCreateComputePipelines(ctx.dev, pc, 1, &cci, NULL, &cp2);
    printf("[fb-comp 2nd] r=%d flags=0x%x dur=%" PRIu64 "\n", cr2, cFb.flags, (uint64_t)cFb.duration);
    if (cr2 != VK_SUCCESS ||
        (cFb.flags & (VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT | VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) !=
        (VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT | VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) {
        m13_fail(&ctx, "compute 2nd feedback cache hit");
    }

    /* 2. Graphics pipeline feedback (miss then cache hit) + real GPU draw */
    VkPipelineLayout gpl = 0;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &gpl);
    VkShaderModule vsm = m13_load_sm(&ctx, "tri.spv");
    VkShaderModule fsm = m13_load_sm(&ctx, "snorm_frag.spv");
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo pri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf };
    VkPipelineCreationFeedback gFb = {0}, gStFb[2] = {{0}, {0}};
    VkPipelineCreationFeedbackCreateInfo gFbci = {
        VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO, &pri, &gFb, 2, gStFb
    };
    VkPipelineShaderStageCreateInfo stages[2] = {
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

    VkGraphicsPipelineCreateInfo gci = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &gFbci, 0, 2, stages,
        &vis, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, NULL, gpl, 0, 0, 0, -1
    };
    VkPipeline gp1 = 0, gp2 = 0;
    VkResult gr1 = vkCreateGraphicsPipelines(ctx.dev, pc, 1, &gci, NULL, &gp1);
    printf("[fb-gfx  1st] r=%d flags=0x%x dur=%" PRIu64 "\n", gr1, gFb.flags, (uint64_t)gFb.duration);
    if (gr1 != VK_SUCCESS ||
        !(gFb.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ||
        (gFb.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) ||
        gFb.duration == 0) {
        m13_fail(&ctx, "graphics 1st feedback");
    }

    memset(&gFb, 0, sizeof(gFb)); memset(gStFb, 0, sizeof(gStFb));
    VkResult gr2 = vkCreateGraphicsPipelines(ctx.dev, pc, 1, &gci, NULL, &gp2);
    printf("[fb-gfx  2nd] r=%d flags=0x%x dur=%" PRIu64 "\n", gr2, gFb.flags, (uint64_t)gFb.duration);
    if (gr2 != VK_SUCCESS ||
        (gFb.flags & (VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT | VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) !=
        (VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT | VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) {
        m13_fail(&ctx, "graphics 2nd feedback cache hit");
    }

    /* 3. Graphics pipeline with vertex_attribute_divisor: ensure internal fallbackPipe does not clobber feedback */
    VkVertexInputBindingDescription bds[2] = {
        { 0, 8, VK_VERTEX_INPUT_RATE_VERTEX },
        { 1, 16, VK_VERTEX_INPUT_RATE_INSTANCE },
    };
    VkVertexInputAttributeDescription attrs[2] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
        { 1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
    };
    VkVertexInputBindingDivisorDescriptionEXT divDesc = { 1, 2 };
    VkPipelineVertexInputDivisorStateCreateInfoEXT divCi = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT, NULL, 1, &divDesc
    };
    VkPipelineVertexInputStateCreateInfo divVis = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, &divCi, 0, 2, bds, 2, attrs
    };
    VkShaderModule dvsm = m13_load_sm(&ctx, "div_v.spv");
    VkShaderModule dfsm = m13_load_sm(&ctx, "div_f.spv");
    VkPipelineShaderStageCreateInfo dStages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, dvsm, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, dfsm, "main" },
    };
    VkPipelineCreationFeedback dFb = {0}, dStFb[2] = {{0}, {0}};
    VkPipelineCreationFeedbackCreateInfo dFbci = {
        VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO, &pri, &dFb, 2, dStFb
    };
    VkGraphicsPipelineCreateInfo dgci = gci;
    dgci.pNext = &dFbci;
    dgci.pStages = dStages;
    dgci.pVertexInputState = &divVis;

    VkPipeline dp1 = 0, dp2 = 0;
    VkResult dr1 = vkCreateGraphicsPipelines(ctx.dev, pc, 1, &dgci, NULL, &dp1);
    printf("[fb-div  1st] r=%d flags=0x%x dur=%" PRIu64 "\n", dr1, dFb.flags, (uint64_t)dFb.duration);
    if (dr1 != VK_SUCCESS ||
        !(dFb.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ||
        (dFb.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) {
        m13_fail(&ctx, "divisor graphics 1st feedback clobbered");
    }

    memset(&dFb, 0, sizeof(dFb)); memset(dStFb, 0, sizeof(dStFb));
    VkResult dr2 = vkCreateGraphicsPipelines(ctx.dev, pc, 1, &dgci, NULL, &dp2);
    printf("[fb-div  2nd] r=%d flags=0x%x dur=%" PRIu64 "\n", dr2, dFb.flags, (uint64_t)dFb.duration);
    if (dr2 != VK_SUCCESS ||
        (dFb.flags & (VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT | VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) !=
        (VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT | VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) {
        m13_fail(&ctx, "divisor graphics 2nd feedback cache hit");
    }

    /* 4. Real GPU execution of cached graphics (gp2) + cached compute (cp2) pipelines */
    VkImage img = 0; VkDeviceMemory imgMem = 0; VkImageView imgView = 0;
    m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 8, 8, VK_SAMPLE_COUNT_1_BIT, 1,
               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
               VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &img, &imgMem, &imgView);
    VkBuffer outBuf = 0; VkDeviceMemory outMem = 0; void *outPtr = NULL;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &outBuf, &outMem, &outPtr);
    memset(outPtr, 0, 64);

    VkSampler samp = 0;
    vkCreateSampler(ctx.dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &samp);
    VkDescriptorPoolSize psz[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 },
    };
    VkDescriptorPool dpool = 0;
    vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, psz
    }, NULL, &dpool);
    VkDescriptorSet ds = 0;
    vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dpool, 1, &cdsl
    }, &ds);
    VkDescriptorImageInfo dii = { samp, imgView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorBufferInfo dbi = { outBuf, 0, 16 };
    VkWriteDescriptorSet ws[2] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dii, NULL, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &dbi, NULL },
    };
    vkUpdateDescriptorSets(ctx.dev, 2, ws, 0, NULL);

    m13_begin_cb(&ctx);
    VkImageMemoryBarrier b1 = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
    };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, NULL, 0, NULL, 1, &b1);
    VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    att.imageView = imgView; att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent = (VkExtent2D){8, 8}; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;
    vkCmdBeginRenderingKHR(ctx.cb, &ri);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp2);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderingKHR(ctx.cb);

    VkImageMemoryBarrier b2 = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
    };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 0, NULL, 0, NULL, 1, &b2);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp2);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cpl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, 1, 1, 1);

    if (m13_submit_wait(&ctx) != VK_SUCCESS) { m13_fail(&ctx, "submit/wait"); return 5; }
    float *res = (float *)outPtr;
    printf("[fb-exec] readback=(%.3f, %.3f, %.3f, %.3f)\n", res[0], res[1], res[2], res[3]);
    if (res[3] < 0.9f) m13_fail(&ctx, "cached pipeline draw readback failed");

    if (cp1) vkDestroyPipeline(ctx.dev, cp1, NULL);
    if (cp2) vkDestroyPipeline(ctx.dev, cp2, NULL);
    if (gp1) vkDestroyPipeline(ctx.dev, gp1, NULL);
    if (gp2) vkDestroyPipeline(ctx.dev, gp2, NULL);
    if (dp1) vkDestroyPipeline(ctx.dev, dp1, NULL);
    if (dp2) vkDestroyPipeline(ctx.dev, dp2, NULL);
    vkDestroyPipelineCache(ctx.dev, pc, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_pipeline_creation_feedback\n");
    return 0;
}
