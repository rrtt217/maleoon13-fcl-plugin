/* Extension: VK_KHR_zero_initialize_workgroup_memory | Activation: unlocked (neg control + scalar + struct) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_zerowg", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_zero_initialize_workgroup_memory")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures fZW = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fZW };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fZW.shaderZeroInitializeWorkgroupMemory) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_KHR_zero_initialize_workgroup_memory" };
    if (m13_init_dev(&ctx, &fZW, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkBuffer wb; VkDeviceMemory wm; uint32_t *wp = NULL;
    m13_mk_host_buf(&ctx, 512, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &wb, &wm, (void **)&wp);
    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b0}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &ps}, NULL, &dp);
    VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
    VkDescriptorBufferInfo bi = { wb, 0, 512 };
    vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi}, 0, NULL);

    VkShaderModule smPoison = m13_load_sm(&ctx, "wg_poison.spv");
    VkShaderModule smRaw = m13_load_sm(&ctx, "wg_zero_raw.spv");
    VkShaderModule smZero = m13_load_sm(&ctx, "wg_zero.spv");
    VkShaderModule smStruct = m13_load_sm(&ctx, "wg_zero_struct.spv");
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.pName = "main"; cci.layout = pl;
    VkPipeline pPoison, pRaw, pZero, pStruct;
    cci.stage.module = smPoison; vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &pPoison);
    cci.stage.module = smRaw;    vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &pRaw);
    cci.stage.module = smZero;   vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &pZero);
    cci.stage.module = smStruct; vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &pStruct);
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT };

    /* 1. Negative control (no OpConstantNull) */
    memset(wp, 0x55, 512);
    m13_begin_cb(&ctx);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pPoison); vkCmdDispatch(ctx.cb, 16, 1, 1);
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pRaw); vkCmdDispatch(ctx.cb, 1, 1, 1);
    m13_submit_wait(&ctx);
    int rawNz = 0; for (int i = 0; i < 64; i++) if (wp[i] != 0) rawNz++;
    uint32_t rawFirst = wp[0];

    /* 2. Scalar array with OpConstantNull */
    memset(wp, 0x55, 512);
    m13_begin_cb(&ctx);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pPoison); vkCmdDispatch(ctx.cb, 16, 1, 1);
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pZero); vkCmdDispatch(ctx.cb, 1, 1, 1);
    m13_submit_wait(&ctx);
    int zNz = 0; for (int i = 0; i < 64; i++) if (wp[i] != 0) zNz++;

    /* 3. Struct with padding across 16 workgroups (clear outb.nz after poison finishes) */
    m13_begin_cb(&ctx);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pPoison); vkCmdDispatch(ctx.cb, 16, 1, 1);
    m13_submit_wait(&ctx);
    memset(wp, 0, 512);
    m13_begin_cb(&ctx);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pStruct); vkCmdDispatch(ctx.cb, 16, 1, 1);
    m13_submit_wait(&ctx);

    printf("[zeroWG] negCtrl=%d/64(0x%x) scalar=%d/64 struct16=%u\n", rawNz, rawFirst, zNz, wp[0]);
    if (zNz != 0 || wp[0] != 0) m13_fail(&ctx, "workgroup memory not zeroed");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_zero_init_workgroup\n");
    return 0;
}
