/* Extension: VK_KHR_shader_integer_dot_product | Activation: unlocked (exact results; *Accelerated=0) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_dotprod", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_shader_integer_dot_product")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceShaderIntegerDotProductProperties dotProps = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &dotProps };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &p2);
    printf("[dotProps] acc4x8S=%u acc4x8U=%u acc4x8SU=%u accSat=%u\n",
           dotProps.integerDotProduct4x8BitPackedSignedAccelerated,
           dotProps.integerDotProduct4x8BitPackedUnsignedAccelerated,
           dotProps.integerDotProduct4x8BitPackedMixedSignednessAccelerated,
           dotProps.integerDotProductAccumulatingSaturating4x8BitPackedSignedAccelerated);

    VkPhysicalDeviceShaderIntegerDotProductFeatures fDot = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fDot };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fDot.shaderIntegerDotProduct) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_KHR_shader_integer_dot_product" };
    if (m13_init_dev(&ctx, &fDot, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkBuffer db; VkDeviceMemory dm; uint32_t *dpOut = NULL;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &db, &dm, (void **)&dpOut);
    memset(dpOut, 0, 64);
    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorBufferInfo bi = { db, 0, 64 };
    vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi}, 0, NULL);

    VkShaderModule sm = m13_load_sm(&ctx, "dot_prod.spv");
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = sm; cci.stage.pName = "main"; cci.layout = pl;
    VkPipeline cp = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cp) != VK_SUCCESS) { m13_fail(&ctx, "pipe create"); return 3; }
    m13_begin_cb(&ctx);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, 1, 1, 1);
    m13_submit_wait(&ctx);

    int32_t *si = (int32_t *)dpOut;
    printf("[dotProd] s=%d(72) u=%u(300) su=%d(100) sat=0x%x(0x7fffffff)\n", si[2], dpOut[3], si[4], dpOut[5]);
    if (si[2] != 72 || dpOut[3] != 300u || si[4] != 100 || si[5] != 0x7fffffff) m13_fail(&ctx, "dot product mismatch");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_integer_dot_product\n");
    return 0;
}
