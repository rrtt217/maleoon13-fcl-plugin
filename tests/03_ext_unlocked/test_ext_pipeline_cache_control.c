/* Extension: VK_EXT_pipeline_creation_cache_control | Activation: unlocked */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_cachectrl", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_pipeline_creation_cache_control")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDevicePipelineCreationCacheControlFeatures fCC = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fCC };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fCC.pipelineCreationCacheControl) { m13_fail(&ctx, "feature missing"); return 1; }

    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &fCC, VK_TRUE };
    const char *exts[] = { "VK_KHR_dynamic_rendering", "VK_EXT_pipeline_creation_cache_control" };
    if (m13_init_dev(&ctx, &fDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreatePipelineCache, vkCreatePipelineCache);
    M13_DP(&ctx, PFN_vkDestroyPipelineCache, vkDestroyPipelineCache);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);

    VkPipelineCache pc;
    vkCreatePipelineCache(ctx.dev, &(VkPipelineCacheCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, NULL, VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT}, NULL, &pc);

    /* Compute cache control */
    VkDescriptorSetLayoutBinding cb0[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayout cdsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, cb0}, NULL, &cdsl);
    VkPipelineLayout cpl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &cdsl}, NULL, &cpl);
    VkShaderModule csm = m13_load_sm(&ctx, "read_img.spv");
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = csm; cci.stage.pName = "main"; cci.layout = cpl;
    VkPipeline cp1=0, cp2=0, cp3=0;
    VkResult rcMiss = vkCreateComputePipelines(ctx.dev, pc, 1, &cci, NULL, &cp1);
    cci.flags = 0;
    VkResult rcBuild = vkCreateComputePipelines(ctx.dev, pc, 1, &cci, NULL, &cp2);
    cci.flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    VkResult rcHit = vkCreateComputePipelines(ctx.dev, pc, 1, &cci, NULL, &cp3);
    printf("[cacheCtrl-comp] miss=%d build=%d hit=%d\n", rcMiss, rcBuild, rcHit);
    if (rcMiss != VK_PIPELINE_COMPILE_REQUIRED || rcBuild != VK_SUCCESS || rcHit != VK_SUCCESS) m13_fail(&ctx, "compute cache control");

    /* Graphics cache control + EARLY_RETURN + mixed batch (different fragment shader) */
    VkPipelineLayout gpl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}, NULL, &gpl);
    VkShaderModule vsm = m13_load_sm(&ctx, "tri.spv"), fsm1 = m13_load_sm(&ctx, "noop.spv"), fsm2 = m13_load_sm(&ctx, "snorm_frag.spv");
    VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo pri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf };
    VkPipelineShaderStageCreateInfo st1[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vsm, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm1, "main" },
    };
    VkPipelineShaderStageCreateInfo st2[2] = { st1[0], { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm2, "main" } };
    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp0 = { 0, 0, 8, 8, 0, 1 }; VkRect2D sc0 = { {0, 0}, {8, 8} };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp0, 1, &sc0 };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = { 0 }; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };
    VkGraphicsPipelineCreateInfo gci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pri, VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT | VK_PIPELINE_CREATE_EARLY_RETURN_ON_FAILURE_BIT, 2, st1, &vis, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, NULL, gpl, 0, 0, 0, -1 };
    VkPipeline gp=0, gm[2]={0,0};
    VkResult rgMiss = vkCreateGraphicsPipelines(ctx.dev, pc, 1, &gci, NULL, &gp);
    gci.flags = 0;
    VkResult rgBuild = vkCreateGraphicsPipelines(ctx.dev, pc, 1, &gci, NULL, &gp);
    VkGraphicsPipelineCreateInfo gcis[2] = { gci, gci };
    gcis[0].flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    gcis[1].flags = VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    gcis[1].pStages = st2;
    VkResult rgMix = vkCreateGraphicsPipelines(ctx.dev, pc, 2, gcis, NULL, gm);
    printf("[cacheCtrl-gfx] miss=%d build=%d mixed=%d(p0=%p p1=%p)\n", rgMiss, rgBuild, rgMix, (void*)gm[0], (void*)gm[1]);
    if (rgMiss != VK_PIPELINE_COMPILE_REQUIRED || rgBuild != VK_SUCCESS ||
        rgMix != VK_PIPELINE_COMPILE_REQUIRED || !gm[0] || gm[1]) {
        m13_fail(&ctx, "graphics cache control");
    }

    if (cp2) vkDestroyPipeline(ctx.dev, cp2, NULL);
    if (cp3) vkDestroyPipeline(ctx.dev, cp3, NULL);
    if (gp) vkDestroyPipeline(ctx.dev, gp, NULL);
    if (gm[0]) vkDestroyPipeline(ctx.dev, gm[0], NULL);
    vkDestroyPipelineCache(ctx.dev, pc, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_pipeline_cache_control\n");
    return 0;
}
