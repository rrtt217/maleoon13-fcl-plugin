/* Extension: VK_KHR_shader_integer_dot_product | Activation: unlocked + OpSUDot* i16 SPIR-V lowering */
#include "../common/m13_test.h"

/* Dynamically tests OpSUDot & OpSUDotAccSat on v2i16/v4i16 -> i32 via SSBO inputs/outputs
 * (prevents compile-time constant folding; exercises m13_spv_lower_sudot_i16 on real GPU). */
static const uint32_t kSudotI16Spv[] = {
    0x07230203u, 0x00010600u, 0x00070000u, 0x00000061u, 0x00000000u, 0x00020011u, 0x00000001u, 0x00020011u,
    0x00000016u, 0x00020011u, 0x00001783u, 0x00020011u, 0x00001780u, 0x0003000eu, 0x00000000u, 0x00000001u,
    0x0006000fu, 0x00000005u, 0x00000001u, 0x6e69616du, 0x00000000u, 0x00000002u, 0x00060010u, 0x00000001u,
    0x00000011u, 0x00000001u, 0x00000001u, 0x00000001u, 0x00040047u, 0x00000003u, 0x00000006u, 0x00000004u,
    0x00050048u, 0x00000004u, 0x00000000u, 0x00000023u, 0x00000000u, 0x00030047u, 0x00000004u, 0x00000002u,
    0x00040047u, 0x00000002u, 0x00000022u, 0x00000000u, 0x00040047u, 0x00000002u, 0x00000021u, 0x00000000u,
    0x00020013u, 0x00000005u, 0x00030021u, 0x00000006u, 0x00000005u, 0x00040015u, 0x00000007u, 0x00000010u,
    0x00000001u, 0x00040015u, 0x00000008u, 0x00000010u, 0x00000000u, 0x00040015u, 0x00000009u, 0x00000020u,
    0x00000001u, 0x00040017u, 0x0000000au, 0x00000007u, 0x00000002u, 0x00040017u, 0x0000000bu, 0x00000008u,
    0x00000002u, 0x00040017u, 0x0000000cu, 0x00000007u, 0x00000004u, 0x00040017u, 0x0000000du, 0x00000008u,
    0x00000004u, 0x0003001du, 0x00000003u, 0x00000009u, 0x0003001eu, 0x00000004u, 0x00000003u, 0x00040020u,
    0x0000000eu, 0x0000000cu, 0x00000004u, 0x00040020u, 0x0000000fu, 0x0000000cu, 0x00000009u, 0x0004003bu,
    0x0000000eu, 0x00000002u, 0x0000000cu, 0x0004002bu, 0x00000009u, 0x00000010u, 0x00000000u, 0x0004002bu,
    0x00000009u, 0x00000011u, 0x00000001u, 0x0004002bu, 0x00000009u, 0x00000012u, 0x00000002u, 0x0004002bu,
    0x00000009u, 0x00000013u, 0x00000003u, 0x0004002bu, 0x00000009u, 0x00000014u, 0x00000004u, 0x0004002bu,
    0x00000009u, 0x00000015u, 0x00000005u, 0x0004002bu, 0x00000009u, 0x00000016u, 0x00000006u, 0x0004002bu,
    0x00000009u, 0x00000017u, 0x00000007u, 0x0004002bu, 0x00000009u, 0x00000018u, 0x00000008u, 0x0004002bu,
    0x00000009u, 0x00000019u, 0x00000009u, 0x0004002bu, 0x00000009u, 0x0000001au, 0x0000000au, 0x0004002bu,
    0x00000009u, 0x0000001bu, 0x0000000bu, 0x0004002bu, 0x00000009u, 0x0000001cu, 0x0000000cu, 0x0004002bu,
    0x00000009u, 0x0000001du, 0x0000000du, 0x0004002bu, 0x00000009u, 0x0000001eu, 0x0000000eu, 0x0004002bu,
    0x00000009u, 0x0000001fu, 0x0000000fu, 0x0004002bu, 0x00000009u, 0x00000020u, 0x00000010u, 0x0004002bu,
    0x00000009u, 0x00000021u, 0x00000011u, 0x0004002bu, 0x00000009u, 0x00000022u, 0x00000012u, 0x0004002bu,
    0x00000009u, 0x00000023u, 0x00000013u, 0x0004002bu, 0x00000009u, 0x00000024u, 0x00000014u, 0x0004002bu,
    0x00000009u, 0x00000025u, 0x00000015u, 0x00050036u, 0x00000005u, 0x00000001u, 0x00000000u, 0x00000006u,
    0x000200f8u, 0x00000026u, 0x00060041u, 0x0000000fu, 0x00000027u, 0x00000002u, 0x00000010u, 0x00000010u,
    0x0004003du, 0x00000009u, 0x00000028u, 0x00000027u, 0x00060041u, 0x0000000fu, 0x00000029u, 0x00000002u,
    0x00000010u, 0x00000011u, 0x0004003du, 0x00000009u, 0x0000002au, 0x00000029u, 0x00060041u, 0x0000000fu,
    0x0000002bu, 0x00000002u, 0x00000010u, 0x00000012u, 0x0004003du, 0x00000009u, 0x0000002cu, 0x0000002bu,
    0x00060041u, 0x0000000fu, 0x0000002du, 0x00000002u, 0x00000010u, 0x00000013u, 0x0004003du, 0x00000009u,
    0x0000002eu, 0x0000002du, 0x00060041u, 0x0000000fu, 0x0000002fu, 0x00000002u, 0x00000010u, 0x00000014u,
    0x0004003du, 0x00000009u, 0x00000030u, 0x0000002fu, 0x00060041u, 0x0000000fu, 0x00000031u, 0x00000002u,
    0x00000010u, 0x00000015u, 0x0004003du, 0x00000009u, 0x00000032u, 0x00000031u, 0x00060041u, 0x0000000fu,
    0x00000033u, 0x00000002u, 0x00000010u, 0x00000016u, 0x0004003du, 0x00000009u, 0x00000034u, 0x00000033u,
    0x00060041u, 0x0000000fu, 0x00000035u, 0x00000002u, 0x00000010u, 0x00000017u, 0x0004003du, 0x00000009u,
    0x00000036u, 0x00000035u, 0x00060041u, 0x0000000fu, 0x00000037u, 0x00000002u, 0x00000010u, 0x00000018u,
    0x0004003du, 0x00000009u, 0x00000038u, 0x00000037u, 0x00060041u, 0x0000000fu, 0x00000039u, 0x00000002u,
    0x00000010u, 0x00000019u, 0x0004003du, 0x00000009u, 0x0000003au, 0x00000039u, 0x00060041u, 0x0000000fu,
    0x0000003bu, 0x00000002u, 0x00000010u, 0x0000001au, 0x0004003du, 0x00000009u, 0x0000003cu, 0x0000003bu,
    0x00060041u, 0x0000000fu, 0x0000003du, 0x00000002u, 0x00000010u, 0x0000001bu, 0x0004003du, 0x00000009u,
    0x0000003eu, 0x0000003du, 0x00060041u, 0x0000000fu, 0x0000003fu, 0x00000002u, 0x00000010u, 0x0000001cu,
    0x0004003du, 0x00000009u, 0x00000040u, 0x0000003fu, 0x00060041u, 0x0000000fu, 0x00000041u, 0x00000002u,
    0x00000010u, 0x0000001du, 0x0004003du, 0x00000009u, 0x00000042u, 0x00000041u, 0x00060041u, 0x0000000fu,
    0x00000043u, 0x00000002u, 0x00000010u, 0x0000001eu, 0x0004003du, 0x00000009u, 0x00000044u, 0x00000043u,
    0x00060041u, 0x0000000fu, 0x00000045u, 0x00000002u, 0x00000010u, 0x0000001fu, 0x0004003du, 0x00000009u,
    0x00000046u, 0x00000045u, 0x0004007cu, 0x0000000au, 0x00000047u, 0x00000028u, 0x0004007cu, 0x0000000bu,
    0x00000048u, 0x0000002au, 0x00051164u, 0x00000009u, 0x00000049u, 0x00000047u, 0x00000048u, 0x0004007cu,
    0x0000000au, 0x0000004au, 0x0000002cu, 0x0004007cu, 0x0000000au, 0x0000004bu, 0x0000002eu, 0x0009004fu,
    0x0000000cu, 0x0000004cu, 0x0000004au, 0x0000004bu, 0x00000000u, 0x00000001u, 0x00000002u, 0x00000003u,
    0x0004007cu, 0x0000000bu, 0x0000004du, 0x00000030u, 0x0004007cu, 0x0000000bu, 0x0000004eu, 0x00000032u,
    0x0009004fu, 0x0000000du, 0x0000004fu, 0x0000004du, 0x0000004eu, 0x00000000u, 0x00000001u, 0x00000002u,
    0x00000003u, 0x00051164u, 0x00000009u, 0x00000050u, 0x0000004cu, 0x0000004fu, 0x0004007cu, 0x0000000au,
    0x00000051u, 0x00000034u, 0x0004007cu, 0x0000000bu, 0x00000052u, 0x00000036u, 0x00061167u, 0x00000009u,
    0x00000053u, 0x00000051u, 0x00000052u, 0x00000038u, 0x0004007cu, 0x0000000au, 0x00000054u, 0x0000003au,
    0x0004007cu, 0x0000000bu, 0x00000055u, 0x0000003cu, 0x00061167u, 0x00000009u, 0x00000056u, 0x00000054u,
    0x00000055u, 0x0000003eu, 0x0004007cu, 0x0000000au, 0x00000057u, 0x00000040u, 0x0004007cu, 0x0000000bu,
    0x00000058u, 0x00000042u, 0x00061167u, 0x00000009u, 0x00000059u, 0x00000057u, 0x00000058u, 0x00000044u,
    0x00061167u, 0x00000009u, 0x0000005au, 0x0000004cu, 0x0000004fu, 0x00000046u, 0x00060041u, 0x0000000fu,
    0x0000005bu, 0x00000002u, 0x00000010u, 0x00000020u, 0x0003003eu, 0x0000005bu, 0x00000049u, 0x00060041u,
    0x0000000fu, 0x0000005cu, 0x00000002u, 0x00000010u, 0x00000021u, 0x0003003eu, 0x0000005cu, 0x00000050u,
    0x00060041u, 0x0000000fu, 0x0000005du, 0x00000002u, 0x00000010u, 0x00000022u, 0x0003003eu, 0x0000005du,
    0x00000053u, 0x00060041u, 0x0000000fu, 0x0000005eu, 0x00000002u, 0x00000010u, 0x00000023u, 0x0003003eu,
    0x0000005eu, 0x00000056u, 0x00060041u, 0x0000000fu, 0x0000005fu, 0x00000002u, 0x00000010u, 0x00000024u,
    0x0003003eu, 0x0000005fu, 0x00000059u, 0x00060041u, 0x0000000fu, 0x00000060u, 0x00000002u, 0x00000010u,
    0x00000025u, 0x0003003eu, 0x00000060u, 0x0000005au, 0x000100fdu, 0x00010038u,
};

/* Direct 16-bit StorageBuffer OpLoad %v2i16 / %v2u16 -> OpSUDot / OpSUDotAccSat -> i32.
 * Exposes BiSheng LLVM's mul(sext i16, zext i16) -> SMUL16 ISel bug if lowering is bypassed. */
static const uint32_t kSudotLoad16Spv[] = {
    0x07230203u, 0x00010600u, 0x00070000u, 0x00000027u, 0x00000000u, 0x00020011u, 0x00000001u, 0x00020011u,
    0x00000016u, 0x00020011u, 0x00001151u, 0x00020011u, 0x00001783u, 0x00020011u, 0x00001780u, 0x0003000eu,
    0x00000000u, 0x00000001u, 0x0008000fu, 0x00000005u, 0x00000001u, 0x6e69616du, 0x00000000u, 0x00000002u,
    0x00000003u, 0x00000004u, 0x00060010u, 0x00000001u, 0x00000011u, 0x00000001u, 0x00000001u, 0x00000001u,
    0x00040047u, 0x00000005u, 0x00000006u, 0x00000004u, 0x00040047u, 0x00000006u, 0x00000006u, 0x00000004u,
    0x00040047u, 0x00000007u, 0x00000006u, 0x00000004u, 0x00050048u, 0x00000008u, 0x00000000u, 0x00000023u,
    0x00000000u, 0x00050048u, 0x00000009u, 0x00000000u, 0x00000023u, 0x00000000u, 0x00050048u, 0x0000000au,
    0x00000000u, 0x00000023u, 0x00000000u, 0x00030047u, 0x00000008u, 0x00000002u, 0x00030047u, 0x00000009u,
    0x00000002u, 0x00030047u, 0x0000000au, 0x00000002u, 0x00040047u, 0x00000002u, 0x00000022u, 0x00000000u,
    0x00040047u, 0x00000002u, 0x00000021u, 0x00000000u, 0x00040047u, 0x00000003u, 0x00000022u, 0x00000000u,
    0x00040047u, 0x00000003u, 0x00000021u, 0x00000001u, 0x00040047u, 0x00000004u, 0x00000022u, 0x00000000u,
    0x00040047u, 0x00000004u, 0x00000021u, 0x00000002u, 0x00020013u, 0x0000000bu, 0x00030021u, 0x0000000cu,
    0x0000000bu, 0x00040015u, 0x0000000du, 0x00000010u, 0x00000001u, 0x00040015u, 0x0000000eu, 0x00000010u,
    0x00000000u, 0x00040015u, 0x0000000fu, 0x00000020u, 0x00000001u, 0x00040017u, 0x00000010u, 0x0000000du,
    0x00000002u, 0x00040017u, 0x00000011u, 0x0000000eu, 0x00000002u, 0x0003001du, 0x00000005u, 0x00000010u,
    0x0003001du, 0x00000006u, 0x00000011u, 0x0003001du, 0x00000007u, 0x0000000fu, 0x0003001eu, 0x00000008u,
    0x00000005u, 0x0003001eu, 0x00000009u, 0x00000006u, 0x0003001eu, 0x0000000au, 0x00000007u, 0x00040020u,
    0x00000012u, 0x0000000cu, 0x00000008u, 0x00040020u, 0x00000013u, 0x0000000cu, 0x00000009u, 0x00040020u,
    0x00000014u, 0x0000000cu, 0x0000000au, 0x00040020u, 0x00000015u, 0x0000000cu, 0x00000010u, 0x00040020u,
    0x00000016u, 0x0000000cu, 0x00000011u, 0x00040020u, 0x00000017u, 0x0000000cu, 0x0000000fu, 0x0004003bu,
    0x00000012u, 0x00000002u, 0x0000000cu, 0x0004003bu, 0x00000013u, 0x00000003u, 0x0000000cu, 0x0004003bu,
    0x00000014u, 0x00000004u, 0x0000000cu, 0x0004002bu, 0x0000000fu, 0x00000018u, 0x00000000u, 0x0004002bu,
    0x0000000fu, 0x00000019u, 0x00000001u, 0x00050036u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x0000000cu,
    0x000200f8u, 0x0000001au, 0x00060041u, 0x00000015u, 0x0000001bu, 0x00000002u, 0x00000018u, 0x00000018u,
    0x0004003du, 0x00000010u, 0x0000001cu, 0x0000001bu, 0x00060041u, 0x00000016u, 0x0000001du, 0x00000003u,
    0x00000018u, 0x00000018u, 0x0004003du, 0x00000011u, 0x0000001eu, 0x0000001du, 0x00051164u, 0x0000000fu,
    0x0000001fu, 0x0000001cu, 0x0000001eu, 0x00060041u, 0x00000017u, 0x00000020u, 0x00000004u, 0x00000018u,
    0x00000018u, 0x0003003eu, 0x00000020u, 0x0000001fu, 0x00060041u, 0x00000015u, 0x00000021u, 0x00000002u,
    0x00000018u, 0x00000019u, 0x0004003du, 0x00000010u, 0x00000022u, 0x00000021u, 0x00060041u, 0x00000016u,
    0x00000023u, 0x00000003u, 0x00000018u, 0x00000019u, 0x0004003du, 0x00000011u, 0x00000024u, 0x00000023u,
    0x00061167u, 0x0000000fu, 0x00000025u, 0x00000022u, 0x00000024u, 0x00000018u, 0x00060041u, 0x00000017u,
    0x00000026u, 0x00000004u, 0x00000018u, 0x00000019u, 0x0003003eu, 0x00000026u, 0x00000025u, 0x000100fdu,
    0x00010038u,
};

static uint32_t pack_i16(int16_t lo, int16_t hi) {
    return (uint32_t)(uint16_t)lo | ((uint32_t)(uint16_t)hi << 16);
}
static uint32_t pack_u16(uint16_t lo, uint16_t hi) {
    return (uint32_t)lo | ((uint32_t)hi << 16);
}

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

    VkPhysicalDevice16BitStorageFeatures f16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES };
    VkPhysicalDeviceShaderIntegerDotProductFeatures fDot = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES, &f16 };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fDot };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fDot.shaderIntegerDotProduct) { m13_fail(&ctx, "feature missing"); return 1; }

    VkPhysicalDeviceFeatures coreReq = { 0 };
    coreReq.shaderInt16 = f2.features.shaderInt16;
    const char *exts[] = { "VK_KHR_shader_integer_dot_product" };
    if (m13_init_dev(&ctx, &fDot, 1, exts, &coreReq) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateShaderModule, vkCreateShaderModule);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkBuffer db; VkDeviceMemory dm; uint32_t *dpOut = NULL;
    m13_mk_host_buf(&ctx, 128, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &db, &dm, (void **)&dpOut);
    memset(dpOut, 0, 128);
    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorBufferInfo bi = { db, 0, 128 };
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

    /* Part 2: v2i16 / v4i16 -> i32 OpSUDot & OpSUDotAccSat (verifies spv_sudot_fix lowering on GPU) */
    if (f2.features.shaderInt16) {
        memset(dpOut, 0, 128);
        dpOut[0]  = pack_i16(-32768, 1);
        dpOut[1]  = pack_u16(65535u, 100u);
        dpOut[2]  = pack_i16(-1, 32767);
        dpOut[3]  = pack_i16(-100, 200);
        dpOut[4]  = pack_u16(65535u, 40000u);
        dpOut[5]  = pack_u16(50000u, 60000u);
        dpOut[6]  = pack_i16(32767, 32767);
        dpOut[7]  = pack_u16(65535u, 65535u);
        si[8]     = 0;
        dpOut[9]  = pack_i16(-32768, -32768);
        dpOut[10] = pack_u16(65535u, 65535u);
        si[11]    = 0;
        dpOut[12] = pack_i16(-32768, 32767);
        dpOut[13] = pack_u16(65535u, 65535u);
        si[14]    = -1000000;
        si[15]    = 1000000000;

        VkShaderModule smSu = VK_NULL_HANDLE;
        if (vkCreateShaderModule(ctx.dev, &(VkShaderModuleCreateInfo){
                VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(kSudotI16Spv), kSudotI16Spv
            }, NULL, &smSu) != VK_SUCCESS) {
            m13_fail(&ctx, "sudot i16 sm create");
        } else {
            cci.stage.module = smSu;
            VkPipeline cpSu = VK_NULL_HANDLE;
            if (vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &cpSu) != VK_SUCCESS) {
                m13_fail(&ctx, "sudot i16 pipe create");
            } else {
                m13_begin_cb(&ctx);
                vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cpSu);
                vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
                vkCmdDispatch(ctx.cb, 1, 1, 1);
                m13_submit_wait(&ctx);

                printf("[sudot_i16] r0=%d(-2147450780) r1=%d(1317614465) r2=0x%x(0x7fffffff) r3=0x%x(0x80000000) r4=%d(-1065535) r5=0x%x(0x7fffffff)\n",
                       si[16], si[17], (unsigned)si[18], (unsigned)si[19], si[20], (unsigned)si[21]);
                if (si[16] != -2147450780 ||
                    si[17] != 1317614465 ||
                    si[18] != INT32_MAX ||
                    si[19] != INT32_MIN ||
                    si[20] != -1065535 ||
                    si[21] != INT32_MAX) {
                    m13_fail(&ctx, "sudot i16 mismatch");
                }
            }
        }
    }

    /* Part 3: direct 16-bit StorageBuffer OpLoad %v2i16 / %v2u16 (catches BiSheng SMUL16 ISel bug) */
    if (f2.features.shaderInt16 && f16.storageBuffer16BitAccess) {
        VkBuffer lb[3]; VkDeviceMemory lm[3]; void *lp[3];
        for (int i = 0; i < 3; i++) m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &lb[i], &lm[i], &lp[i]);
        int16_t *inA = (int16_t *)lp[0];
        uint16_t *inB = (uint16_t *)lp[1];
        int32_t *outC = (int32_t *)lp[2];
        inA[0] = -32768; inA[1] = 1;      inB[0] = 65535u; inB[1] = 100u;
        inA[2] = -32768; inA[3] = -32768; inB[2] = 65535u; inB[3] = 65535u;
        outC[0] = 0; outC[1] = 0;

        VkDescriptorSetLayoutBinding b3[3] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
            { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        };
        VkDescriptorSetLayout dsl3; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, b3}, NULL, &dsl3);
        VkPipelineLayout pl3; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl3}, NULL, &pl3);
        VkDescriptorPoolSize ps3 = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 };
        VkDescriptorPool dp3; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps3}, NULL, &dp3);
        VkDescriptorSet ds3; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp3, 1, &dsl3}, &ds3);
        VkDescriptorBufferInfo bi3[3] = { {lb[0], 0, 64}, {lb[1], 0, 64}, {lb[2], 0, 64} };
        VkWriteDescriptorSet w3[3] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds3, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi3[0] },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds3, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi3[1] },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds3, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi3[2] },
        };
        vkUpdateDescriptorSets(ctx.dev, 3, w3, 0, NULL);

        VkShaderModule sm16 = VK_NULL_HANDLE;
        if (vkCreateShaderModule(ctx.dev, &(VkShaderModuleCreateInfo){
                VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(kSudotLoad16Spv), kSudotLoad16Spv
            }, NULL, &sm16) != VK_SUCCESS) {
            m13_fail(&ctx, "sudot load16 sm create");
        } else {
            VkComputePipelineCreateInfo cci3 = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
            cci3.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            cci3.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci3.stage.module = sm16; cci3.stage.pName = "main"; cci3.layout = pl3;
            VkPipeline cp16 = VK_NULL_HANDLE;
            if (vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci3, NULL, &cp16) != VK_SUCCESS) {
                m13_fail(&ctx, "sudot load16 pipe create");
            } else {
                m13_begin_cb(&ctx);
                vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, cp16);
                vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl3, 0, 1, &ds3, 0, NULL);
                vkCmdDispatch(ctx.cb, 1, 1, 1);
                m13_submit_wait(&ctx);
                printf("[sudot_load16] r0=%d(-2147450780) r1=0x%x(0x80000000)\n", outC[0], (unsigned)outC[1]);
                if (outC[0] != -2147450780 || outC[1] != INT32_MIN) {
                    m13_fail(&ctx, "sudot load16 mismatch");
                }
            }
        }
    }

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_integer_dot_product\n");
    return 0;
}
