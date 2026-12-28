/* Extension: VK_EXT_subgroup_size_control | Activation: unlocked (req 32/64 + FULL_SUBGROUPS) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_sgctrl", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_subgroup_size_control")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceSubgroupSizeControlProperties props = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &props };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &p2);
    if (props.minSubgroupSize != 32 || props.maxSubgroupSize != 64 || props.requiredSubgroupSizeStages == 0) {
        m13_fail(&ctx, "subgroup size control props"); return 1;
    }

    VkPhysicalDeviceSubgroupSizeControlFeatures fSG = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fSG };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fSG.subgroupSizeControl || !fSG.computeFullSubgroups) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_EXT_subgroup_size_control" };
    if (m13_init_dev(&ctx, &fSG, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkBuffer sb; VkDeviceMemory smem; uint32_t *sp = NULL;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &sb, &smem, (void **)&sp);
    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorBufferInfo bi = { sb, 0, 64 };
    vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi}, 0, NULL);
    VkShaderModule sm = m13_load_sm(&ctx, "sg_size.spv");

    uint32_t reqs[2] = { 32, 64 };
    for (int k = 0; k < 2; k++) {
        memset(sp, 0, 64);
        VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rss = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, NULL, reqs[k] };
        VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cci.stage.pNext = &rss;
        cci.stage.flags = VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT;
        cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = sm; cci.stage.pName = "main"; cci.layout = pl;
        VkPipeline cp = VK_NULL_HANDLE;
        VkResult pr = vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp);
        if (pr == VK_SUCCESS) {
            m13_begin_cb(&ctx);
            vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
            vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
            vkCmdDispatch(ctx.cb, 1, 1, 1);
            m13_submit_wait(&ctx);
            vkDestroyPipeline(ctx.dev, cp, NULL);
        }
        printf("[sgCtrl] req=%u got=%u numSG=%u active=%u\n", reqs[k], sp[0], sp[1], sp[2]);
        if (pr != VK_SUCCESS || sp[0] != reqs[k] || sp[1] != 64 / reqs[k] || sp[2] != 64) {
            m13_fail(&ctx, "subgroup size mismatch");
        }
    }

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_subgroup_size_control (32 & 64)\n");
    return 0;
}
