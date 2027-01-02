/* Extension: VK_KHR_format_feature_flags2 | Activation: unlocked */
#include "../common/m13_test.h"
#include <inttypes.h>

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_fmt_flags2", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_format_feature_flags2")) { m13_fail(&ctx, "ext missing"); return 1; }

    /* Verify VkFormatProperties3 matches VkFormatProperties2 low 32 bits across key formats */
    VkFormat fmts[] = {
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_FORMAT_R8G8B8A8_SNORM,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R32_UINT,
        VK_FORMAT_D32_SFLOAT,
    };
    VkFormatProperties3 rgbaFp3 = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
    VkFormatProperties3 d32Fp3 = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
    for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
        VkFormatProperties3 fp3 = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
        VkFormatProperties2 fp2 = { VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, &fp3 };
        ctx.vkGetPhysicalDeviceFormatProperties2(ctx.pd, fmts[i], &fp2);
        /* Vulkan 1.0 VkFormatFeatureFlags occupies bits 0..30 (bit 31 is VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT). */
        if (((uint32_t)fp3.linearTilingFeatures & 0x7FFFFFFFu) != fp2.formatProperties.linearTilingFeatures ||
            ((uint32_t)fp3.optimalTilingFeatures & 0x7FFFFFFFu) != fp2.formatProperties.optimalTilingFeatures ||
            ((uint32_t)fp3.bufferFeatures & 0x7FFFFFFFu) != fp2.formatProperties.bufferFeatures) {
            printf("[FAIL] fmt=%d mismatch fp2=(0x%x,0x%x,0x%x) fp3=(0x%" PRIx64 ",0x%" PRIx64 ",0x%" PRIx64 ")\n",
                   fmts[i],
                   fp2.formatProperties.linearTilingFeatures,
                   fp2.formatProperties.optimalTilingFeatures,
                   fp2.formatProperties.bufferFeatures,
                   (uint64_t)fp3.linearTilingFeatures,
                   (uint64_t)fp3.optimalTilingFeatures,
                   (uint64_t)fp3.bufferFeatures);
            ctx.fails++;
        }
        if (fmts[i] == VK_FORMAT_R8G8B8A8_UNORM) rgbaFp3 = fp3;
        if (fmts[i] == VK_FORMAT_D32_SFLOAT) d32Fp3 = fp3;
    }

    const VkFormatFeatureFlags2 needBits =
        VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT |
        VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_2_TRANSFER_SRC_BIT |
        VK_FORMAT_FEATURE_2_TRANSFER_DST_BIT;
    if ((rgbaFp3.optimalTilingFeatures & needBits) != needBits) {
        printf("[FAIL] R8G8B8A8_UNORM missing expected optimal bits: 0x%" PRIx64 "\n",
               (uint64_t)rgbaFp3.optimalTilingFeatures);
        ctx.fails++;
    }
    const VkFormatFeatureFlags2 rwBits =
        VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT |
        VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
    if ((rgbaFp3.linearTilingFeatures & VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT) &&
        (rgbaFp3.linearTilingFeatures & rwBits) != rwBits) {
        printf("[FAIL] R8G8B8A8_UNORM linear missing STORAGE_READ/WRITE_WITHOUT_FORMAT: 0x%" PRIx64 "\n",
               (uint64_t)rgbaFp3.linearTilingFeatures);
        ctx.fails++;
    }
    if ((d32Fp3.linearTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT) &&
        !(d32Fp3.linearTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT)) {
        printf("[FAIL] D32_SFLOAT linear missing SAMPLED_IMAGE_DEPTH_COMPARISON_BIT: 0x%" PRIx64 "\n",
               (uint64_t)d32Fp3.linearTilingFeatures);
        ctx.fails++;
    }

    /* Real GPU execution: render clear color to R8G8B8A8_UNORM and read back via read_img.spv */
    VkPhysicalDeviceDynamicRenderingFeaturesKHR fDyn = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE
    };
    const char *exts[] = { "VK_KHR_format_feature_flags2", "VK_KHR_dynamic_rendering" };
    if (m13_init_dev(&ctx, &fDyn, 2, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCmdBeginRenderingKHR, vkCmdBeginRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdEndRenderingKHR, vkCmdEndRenderingKHR);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCreateSampler, vkCreateSampler);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    VkImage img = 0; VkDeviceMemory imgMem = 0; VkImageView imgView = 0;
    if (m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &img, &imgMem, &imgView) != 0) {
        m13_fail(&ctx, "create image"); return 3;
    }

    VkBuffer outBuf = 0; VkDeviceMemory outMem = 0; void *outPtr = NULL;
    if (m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &outBuf, &outMem, &outPtr) != 0) {
        m13_fail(&ctx, "create out buf"); return 3;
    }
    memset(outPtr, 0, 64);

    VkSampler samp = 0;
    vkCreateSampler(ctx.dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &samp);

    VkDescriptorSetLayoutBinding binds[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayout dsl = 0;
    vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, binds
    }, NULL, &dsl);

    VkDescriptorPoolSize psz[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 },
    };
    VkDescriptorPool dp = 0;
    vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, psz
    }, NULL, &dp);
    VkDescriptorSet ds = 0;
    vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl
    }, &ds);

    VkDescriptorImageInfo dii = { samp, imgView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorBufferInfo dbi = { outBuf, 0, 16 };
    VkWriteDescriptorSet ws[2] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dii, NULL, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &dbi, NULL },
    };
    vkUpdateDescriptorSets(ctx.dev, 2, ws, 0, NULL);

    VkPipelineLayout pl = 0;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl
    }, NULL, &pl);
    VkShaderModule sm = m13_load_sm(&ctx, "read_img.spv");
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = sm; cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    if (vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &pipe) != VK_SUCCESS) {
        m13_fail(&ctx, "create compute pipeline"); return 4;
    }

    m13_begin_cb(&ctx);
    VkImageMemoryBarrier b1 = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
    };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, NULL, 0, NULL, 1, &b1);

    VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    att.imageView = imgView;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.clearValue.color.float32[0] = 0.25f;
    att.clearValue.color.float32[1] = 0.50f;
    att.clearValue.color.float32[2] = 0.75f;
    att.clearValue.color.float32[3] = 1.00f;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent = (VkExtent2D){4, 4};
    ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &att;
    vkCmdBeginRenderingKHR(ctx.cb, &ri);
    vkCmdEndRenderingKHR(ctx.cb);

    VkImageMemoryBarrier b2 = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
    };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 0, NULL, 0, NULL, 1, &b2);

    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, 1, 1, 1);

    if (m13_submit_wait(&ctx) != VK_SUCCESS) { m13_fail(&ctx, "submit/wait"); return 5; }

    float *res = (float *)outPtr;
    printf("[fmtFlags2] readback=(%.3f, %.3f, %.3f, %.3f)\n", res[0], res[1], res[2], res[3]);
    if (fabsf(res[0] - 0.25f) > 0.02f || fabsf(res[1] - 0.50f) > 0.02f ||
        fabsf(res[2] - 0.75f) > 0.02f || fabsf(res[3] - 1.00f) > 0.02f) {
        m13_fail(&ctx, "GPU readback mismatch");
    }

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_format_feature_flags2\n");
    return 0;
}
