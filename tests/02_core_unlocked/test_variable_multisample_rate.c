/* Activation: core feature variableMultisampleRate unlocked via wrapper Features/Features2 */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "var_ms", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!f2.features.variableMultisampleRate) { m13_fail(&ctx, "feature not reported"); return 1; }

    VkPhysicalDeviceFeatures req = { 0 };
    req.variableMultisampleRate = VK_TRUE;
    req.fragmentStoresAndAtomics = f2.features.fragmentStoresAndAtomics;
    if (m13_init_dev(&ctx, NULL, 0, NULL, &req) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateRenderPass, vkCreateRenderPass);
    M13_DP(&ctx, PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    M13_DP(&ctx, PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdPushConstants, vkCmdPushConstants);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);

    VkBuffer msB; VkDeviceMemory msM; uint32_t *msP = NULL;
    m13_mk_host_buf(&ctx, 512, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &msB, &msM, (void **)&msP);
    memset(msP, 0, 512);

    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &dsl);
    VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4 };
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 1, &pcr}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorBufferInfo bi = { msB, 0, 512 };
    vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi}, 0, NULL);

    VkShaderModule vs = m13_load_sm(&ctx, "tri.spv");
    VkShaderModule fs = m13_load_sm(&ctx, "ms_sample_count.spv");
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main" },
    };
    VkPipelineVertexInputStateCreateInfo vis = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp0 = { 0, 0, 8, 8, 0, 1 }; VkRect2D sc0 = { {0, 0}, {8, 8} };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp0, 1, &sc0 };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO }; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS };
    VkRenderPass rp; vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 0, NULL, 1, &sp}, NULL, &rp);
    VkFramebuffer fb; vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp, 0, NULL, 8, 8, 1}, NULL, &fb);
    VkGraphicsPipelineCreateInfo gci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, st, &vis, &ia, NULL, &vp, &rs, &ms, NULL, &cbs, NULL, pl, rp, 0, 0, -1 };
    VkPipeline p1, p4;
    if (vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gci, NULL, &p1) != VK_SUCCESS) { m13_fail(&ctx, "1x pipe"); return 3; }
    ms.rasterizationSamples = VK_SAMPLE_COUNT_4_BIT;
    if (vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gci, NULL, &p4) != VK_SUCCESS) { m13_fail(&ctx, "4x pipe"); return 3; }

    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{8,8}}}, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
    uint32_t s0 = 0, s1 = 1;
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p1);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &s0);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p4);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &s1);
    vkCmdDraw(ctx.cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(ctx.cb);
    m13_submit_wait(&ctx);

    int bad1 = 0, bad4 = 0;
    for (int i = 0; i < 64; i++) {
        if (msP[i] != 0x1u) bad1++;
        if (msP[64 + i] != 0xfu) bad4++;
    }
    printf("[varMS] 1x bad=%d/64 (m0=0x%x) 4x bad=%d/64 (m0=0x%x)\n", bad1, msP[0], bad4, msP[64]);
    if (bad1 || bad4) m13_fail(&ctx, "sample mask mismatch");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] variable_multisample_rate\n");
    return 0;
}
