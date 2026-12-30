/* Extension: VK_EXT_texel_buffer_alignment | Activation: unlocked */
#include "../common/m13_test.h"
#include <inttypes.h>

static int is_pow2(VkDeviceSize v) { return v != 0 && (v & (v - 1)) == 0; }

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_texel_align", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_texel_buffer_alignment")) { m13_fail(&ctx, "ext missing"); return 1; }

    /* 1. Verify feature & properties consistency across EXT and Vulkan13 structs */
    VkPhysicalDeviceTexelBufferAlignmentFeaturesEXT fTba = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_FEATURES_EXT
    };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fTba };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fTba.texelBufferAlignment) { m13_fail(&ctx, "texelBufferAlignment feature false"); return 1; }

    VkPhysicalDeviceTexelBufferAlignmentProperties pTba = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_PROPERTIES
    };
    VkPhysicalDeviceVulkan13Properties p13 = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES, &pTba
    };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &p13 };
    ctx.vkGetPhysicalDeviceProperties2(ctx.pd, &p2);

    VkDeviceSize minAlign = p2.properties.limits.minTexelBufferOffsetAlignment;
    printf("[texelAlign] min=%" PRIu64 " storage=%" PRIu64 "(single=%u) uniform=%" PRIu64 "(single=%u)\n",
           (uint64_t)minAlign,
           (uint64_t)pTba.storageTexelBufferOffsetAlignmentBytes, pTba.storageTexelBufferOffsetSingleTexelAlignment,
           (uint64_t)pTba.uniformTexelBufferOffsetAlignmentBytes, pTba.uniformTexelBufferOffsetSingleTexelAlignment);

    if (!is_pow2(pTba.storageTexelBufferOffsetAlignmentBytes) ||
        !is_pow2(pTba.uniformTexelBufferOffsetAlignmentBytes) ||
        pTba.storageTexelBufferOffsetAlignmentBytes > minAlign ||
        pTba.uniformTexelBufferOffsetAlignmentBytes > minAlign ||
        pTba.storageTexelBufferOffsetAlignmentBytes != p13.storageTexelBufferOffsetAlignmentBytes ||
        pTba.uniformTexelBufferOffsetAlignmentBytes != p13.uniformTexelBufferOffsetAlignmentBytes ||
        pTba.storageTexelBufferOffsetSingleTexelAlignment != p13.storageTexelBufferOffsetSingleTexelAlignment ||
        pTba.uniformTexelBufferOffsetSingleTexelAlignment != p13.uniformTexelBufferOffsetSingleTexelAlignment) {
        m13_fail(&ctx, "texel buffer alignment properties invalid or inconsistent");
        return 1;
    }

    /* 2. Create device requesting VK_EXT_texel_buffer_alignment + feature struct */
    const char *exts[] = { "VK_EXT_texel_buffer_alignment" };
    if (m13_init_dev(&ctx, &fTba, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateBufferView, vkCreateBufferView);
    M13_DP(&ctx, PFN_vkDestroyBufferView, vkDestroyBufferView);
    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);

    /* 3. Real GPU test: bind uniform & storage texel buffer views at reported alignment offsets */
    VkDeviceSize uOff = pTba.uniformTexelBufferOffsetAlignmentBytes;
    VkDeviceSize sOff = pTba.storageTexelBufferOffsetAlignmentBytes;
    const uint32_t elemCount = 4; /* 4 * vec4(RGBA32F) = 64 bytes */
    VkDeviceSize viewBytes = elemCount * 16;

    VkBuffer inBuf = 0, outBuf = 0;
    VkDeviceMemory inMem = 0, outMem = 0;
    void *inPtr = NULL, *outPtr = NULL;
    if (m13_mk_host_buf(&ctx, uOff + viewBytes, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, &inBuf, &inMem, &inPtr) != 0 ||
        m13_mk_host_buf(&ctx, sOff + viewBytes, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT, &outBuf, &outMem, &outPtr) != 0) {
        m13_fail(&ctx, "create texel buffers"); return 3;
    }

    memset(inPtr, 0, (size_t)(uOff + viewBytes));
    memset(outPtr, 0xA5, (size_t)(sOff + viewBytes));

    float *inFloats = (float *)((uint8_t *)inPtr + uOff);
    for (uint32_t i = 0; i < elemCount * 4; i++) inFloats[i] = (float)(i + 1) * 0.5f;

    VkBufferView inView = 0, outView = 0;
    if (vkCreateBufferView(ctx.dev, &(VkBufferViewCreateInfo){
            VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, NULL, 0, inBuf, VK_FORMAT_R32G32B32A32_SFLOAT, uOff, viewBytes
        }, NULL, &inView) != VK_SUCCESS ||
        vkCreateBufferView(ctx.dev, &(VkBufferViewCreateInfo){
            VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, NULL, 0, outBuf, VK_FORMAT_R32G32B32A32_SFLOAT, sOff, viewBytes
        }, NULL, &outView) != VK_SUCCESS) {
        m13_fail(&ctx, "vkCreateBufferView at alignment offset"); return 3;
    }

    VkDescriptorSetLayoutBinding binds[2] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayout dsl = 0;
    vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, binds
    }, NULL, &dsl);
    VkDescriptorPoolSize psz[2] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1 },
        { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1 },
    };
    VkDescriptorPool dp = 0;
    vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, psz
    }, NULL, &dp);
    VkDescriptorSet ds = 0;
    vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl
    }, &ds);
    VkWriteDescriptorSet ws[2] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, NULL, NULL, &inView },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, NULL, NULL, &outView },
    };
    vkUpdateDescriptorSets(ctx.dev, 2, ws, 0, NULL);

    VkPipelineLayout pl = 0;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl
    }, NULL, &pl);
    VkShaderModule sm = m13_load_sm(&ctx, "texel_buf_align.spv");
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = sm; cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    if (vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &pipe) != VK_SUCCESS) {
        m13_fail(&ctx, "create compute pipeline"); return 4;
    }

    m13_begin_cb(&ctx);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, elemCount, 1, 1);
    if (m13_submit_wait(&ctx) != VK_SUCCESS) { m13_fail(&ctx, "submit/wait"); return 5; }

    /* Verify sentinel bytes before sOff untouched */
    uint8_t *outBytes = (uint8_t *)outPtr;
    for (VkDeviceSize i = 0; i < sOff; i++) {
        if (outBytes[i] != 0xA5) {
            printf("[FAIL] prefix byte %" PRIu64 " corrupted: 0x%02x\n", (uint64_t)i, outBytes[i]);
            ctx.fails++;
            break;
        }
    }

    /* Verify transformed output values at sOff */
    float *outFloats = (float *)(outBytes + sOff);
    const float mul[4] = { 2.0f, 3.0f, 4.0f, 5.0f };
    const float add[4] = { 1.0f, 2.0f, 3.0f, 4.0f };
    for (uint32_t i = 0; i < elemCount; i++) {
        for (uint32_t c = 0; c < 4; c++) {
            float expect = inFloats[i * 4 + c] * mul[c] + add[c];
            float got = outFloats[i * 4 + c];
            if (fabsf(got - expect) > 1e-4f) {
                printf("[FAIL] elem=%u comp=%u got=%.4f expect=%.4f\n", i, c, got, expect);
                ctx.fails++;
            }
        }
    }
    printf("[texelAlign] out[0]=(%.2f, %.2f, %.2f, %.2f) out[3]=(%.2f, %.2f, %.2f, %.2f)\n",
           outFloats[0], outFloats[1], outFloats[2], outFloats[3],
           outFloats[12], outFloats[13], outFloats[14], outFloats[15]);

    vkDestroyBufferView(ctx.dev, inView, NULL);
    vkDestroyBufferView(ctx.dev, outView, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_texel_buffer_alignment\n");
    return 0;
}
