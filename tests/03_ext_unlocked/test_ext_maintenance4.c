/* Extension: VK_KHR_maintenance4 | Activation: unlocked + KHR->core alias */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_maint4", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_maintenance4")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceMaintenance4FeaturesKHR fM4 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES_KHR };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fM4 };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fM4.maintenance4) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_KHR_maintenance4" };
    if (m13_init_dev(&ctx, &fM4, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkGetDeviceBufferMemoryRequirementsKHR, vkGetDeviceBufferMemoryRequirementsKHR);
    M13_DP(&ctx, PFN_vkGetDeviceImageMemoryRequirementsKHR, vkGetDeviceImageMemoryRequirementsKHR);
    M13_DP(&ctx, PFN_vkGetDeviceImageSparseMemoryRequirementsKHR, vkGetDeviceImageSparseMemoryRequirementsKHR);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 4096, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT };
    VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {64,64,1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT };
    VkMemoryRequirements2 bmr = { VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2 };
    VkMemoryRequirements2 imr = { VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2 };
    vkGetDeviceBufferMemoryRequirementsKHR(ctx.dev, &(VkDeviceBufferMemoryRequirements){VK_STRUCTURE_TYPE_DEVICE_BUFFER_MEMORY_REQUIREMENTS, NULL, &bci}, &bmr);
    vkGetDeviceImageMemoryRequirementsKHR(ctx.dev, &(VkDeviceImageMemoryRequirements){VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS, NULL, &ici}, &imr);
    uint32_t sc = 0;
    vkGetDeviceImageSparseMemoryRequirementsKHR(ctx.dev, &(VkDeviceImageMemoryRequirements){VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS, NULL, &ici}, &sc, NULL);
    if (bmr.memoryRequirements.size < 4096 || imr.memoryRequirements.size < 64 * 64 * 4) m13_fail(&ctx, "memory reqs");

    /* LocalSizeId + destroy shader module immediately after pipeline creation */
    VkBuffer mb; VkDeviceMemory mm; uint32_t *mpOut = NULL;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &mb, &mm, (void **)&mpOut);
    mpOut[0] = 0;
    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorBufferInfo bi = { mb, 0, 64 };
    vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi}, 0, NULL);

    VkShaderModule sm = m13_load_sm(&ctx, "maint4_local_id.spv");
    uint32_t specVals[2] = { 7, 3 };
    VkSpecializationMapEntry entries[2] = { {0, 0, 4}, {1, 4, 4} };
    VkSpecializationInfo si = { 2, entries, sizeof(specVals), specVals };
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = sm; cci.stage.pName = "main"; cci.stage.pSpecializationInfo = &si; cci.layout = pl;
    VkPipeline cp = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp) != VK_SUCCESS) m13_fail(&ctx, "LocalSizeId pipe");
    vkDestroyShaderModule(ctx.dev, sm, NULL);
    m13_begin_cb(&ctx);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, 2, 1, 1);
    m13_submit_wait(&ctx);
    printf("[maint4] buf=%llu img=%llu sparse=%u localSizeId=%u(42)\n",
           (unsigned long long)bmr.memoryRequirements.size, (unsigned long long)imr.memoryRequirements.size, sc, mpOut[0]);
    if (mpOut[0] != 42) m13_fail(&ctx, "LocalSizeId dispatch count");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_maintenance4\n");
    return 0;
}
