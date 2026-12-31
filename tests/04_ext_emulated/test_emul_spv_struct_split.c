/* Feature: SPIR-V >256-member Block OpTypeStruct split (Bisheng Offset bug workaround) | Activation: transparent in vkCreateShaderModule */
#include "../common/m13_test.h"

#define NUM_GROUPS   37u
#define NUM_MEMBERS  (2u + NUM_GROUPS * 8u) /* 298 */
#define NUM_OUT      (NUM_MEMBERS + 8u)     /* 306 */
#define UBO_BYTES    (16u + NUM_GROUPS * 128u) /* 4752 */
#define UBO_DWORDS   (UBO_BYTES / 4u)       /* 1188 */

#define TAG_SINGLE   0x3f800000u
#define TAG_ARR0     0x40000000u
#define TAG_ARR1     0x40800000u

static void fill_tagged_dwords(uint32_t *dst, uint32_t count, uint32_t tag) {
    for (uint32_t k = 0; k < count; k++) {
        dst[k] = tag | k;
    }
}

static uint32_t expected_single_byte_off(uint32_t idx) {
    if (idx == 0) return 0u;  /* lead0.x */
    if (idx == 1) return 12u; /* lead1.y (offset 8 + 4) */
    uint32_t g = (idx - 2u) / 8u;
    uint32_t m = (idx - 2u) % 8u;
    uint32_t base = 16u + g * 128u;
    static const uint32_t subOff[8] = {
        0u,   /* float f0 */
        24u,  /* vec3  v0.z (16 + 8) */
        28u,  /* int   i0 */
        36u,  /* vec2  p0.y (32 + 4) */
        40u,  /* float f1 */
        52u,  /* vec3  v1.y (48 + 4) */
        60u,  /* int   i1 */
        124u, /* mat4  m0[3].w (64 + 60) */
    };
    return base + subOff[m];
}

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_spv_struct_split", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (m13_init_dev(&ctx, NULL, 0, NULL, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(&ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(&ctx, PFN_vkDestroyDescriptorPool, vkDestroyDescriptorPool);
    M13_DP(&ctx, PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(&ctx, PFN_vkFreeMemory, vkFreeMemory);

    VkBuffer uboBuf = 0, arr0Buf = 0, arr1Buf = 0, outBuf = 0;
    VkDeviceMemory uboMem = 0, arr0Mem = 0, arr1Mem = 0, outMem = 0;
    void *uboPtr = NULL, *arr0Ptr = NULL, *arr1Ptr = NULL, *outPtr = NULL;

    if (m13_mk_host_buf(&ctx, UBO_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &uboBuf, &uboMem, &uboPtr) != 0 ||
        m13_mk_host_buf(&ctx, UBO_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &arr0Buf, &arr0Mem, &arr0Ptr) != 0 ||
        m13_mk_host_buf(&ctx, UBO_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &arr1Buf, &arr1Mem, &arr1Ptr) != 0 ||
        m13_mk_host_buf(&ctx, NUM_OUT * sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &outBuf, &outMem, &outPtr) != 0) {
        m13_fail(&ctx, "create host buffers");
        return 3;
    }

    fill_tagged_dwords((uint32_t *)uboPtr, UBO_DWORDS, TAG_SINGLE);
    fill_tagged_dwords((uint32_t *)arr0Ptr, UBO_DWORDS, TAG_ARR0);
    fill_tagged_dwords((uint32_t *)arr1Ptr, UBO_DWORDS, TAG_ARR1);
    memset(outPtr, 0, NUM_OUT * sizeof(uint32_t));

    VkDescriptorSetLayoutBinding binds[3] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayout dsl = 0;
    vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, binds
    }, NULL, &dsl);

    VkDescriptorPoolSize psz[2] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3 },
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

    VkDescriptorBufferInfo biSingle = { uboBuf, 0, UBO_BYTES };
    VkDescriptorBufferInfo biArr[2] = {
        { arr0Buf, 0, UBO_BYTES },
        { arr1Buf, 0, UBO_BYTES },
    };
    VkDescriptorBufferInfo biOut = { outBuf, 0, NUM_OUT * sizeof(uint32_t) };
    VkWriteDescriptorSet ws[3] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &biSingle, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 1, 0, 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, biArr, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &biOut, NULL },
    };
    vkUpdateDescriptorSets(ctx.dev, 3, ws, 0, NULL);

    VkPipelineLayout pl = 0;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 0, NULL
    }, NULL, &pl);

    VkShaderModule sm = m13_load_sm(&ctx, "spv_struct_split.spv");
    if (!sm) {
        m13_fail(&ctx, "vkCreateShaderModule(spv_struct_split.spv)");
        return 4;
    }

    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cci.stage.module = sm;
    cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    if (vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe) != VK_SUCCESS || !pipe) {
        m13_fail(&ctx, "vkCreateComputePipelines");
        return 4;
    }

    m13_begin_cb(&ctx);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx.cb, 1, 1, 1);
    if (m13_submit_wait(&ctx) != VK_SUCCESS) {
        m13_fail(&ctx, "submit/wait");
        return 5;
    }

    const uint32_t *out = (const uint32_t *)outPtr;
    uint32_t singleMismatches = 0;
    for (uint32_t i = 0; i < NUM_MEMBERS; i++) {
        uint32_t expOff = expected_single_byte_off(i);
        uint32_t expect = TAG_SINGLE | (expOff / 4u);
        uint32_t got = out[i];
        if (got != expect) {
            if (singleMismatches < 12) {
                printf("[FAIL] single member %u: got=0x%08x (off=%u) expect=0x%08x (off=%u)\n",
                       i, got, (got & 0x007fffffu) * 4u, expect, expOff);
            }
            singleMismatches++;
        }
    }
    if (singleMismatches) {
        printf("[FAIL] single 298-member UBO mismatches: %u / %u\n", singleMismatches, NUM_MEMBERS);
        ctx.fails += (int)singleMismatches;
    }

    /* Verify UBO descriptor array probes (indices 298..305) */
    const uint32_t arrExpected[8] = {
        TAG_ARR0 | (expected_single_byte_off(0) / 4u),
        TAG_ARR0 | (expected_single_byte_off(255) / 4u),
        TAG_ARR0 | (expected_single_byte_off(256) / 4u),
        TAG_ARR0 | (expected_single_byte_off(297) / 4u),
        TAG_ARR1 | (expected_single_byte_off(0) / 4u),
        TAG_ARR1 | (expected_single_byte_off(255) / 4u),
        TAG_ARR1 | (expected_single_byte_off(256) / 4u),
        TAG_ARR1 | (expected_single_byte_off(297) / 4u),
    };
    uint32_t arrMismatches = 0;
    for (uint32_t j = 0; j < 8; j++) {
        uint32_t got = out[NUM_MEMBERS + j];
        if (got != arrExpected[j]) {
            printf("[FAIL] array probe %u: got=0x%08x expect=0x%08x\n", j, got, arrExpected[j]);
            arrMismatches++;
        }
    }
    if (arrMismatches) ctx.fails += (int)arrMismatches;

    printf("[spv_struct_split] single=%u/%u array=%u/8 (m255=0x%08x m256=0x%08x m297=0x%08x)\n",
           NUM_MEMBERS - singleMismatches, NUM_MEMBERS,
           8u - arrMismatches, out[255], out[256], out[297]);

    vkDestroyPipeline(ctx.dev, pipe, NULL);
    vkDestroyShaderModule(ctx.dev, sm, NULL);
    vkDestroyPipelineLayout(ctx.dev, pl, NULL);
    vkDestroyDescriptorPool(ctx.dev, dp, NULL);
    vkDestroyDescriptorSetLayout(ctx.dev, dsl, NULL);
    vkDestroyBuffer(ctx.dev, uboBuf, NULL);
    vkDestroyBuffer(ctx.dev, arr0Buf, NULL);
    vkDestroyBuffer(ctx.dev, arr1Buf, NULL);
    vkDestroyBuffer(ctx.dev, outBuf, NULL);
    vkFreeMemory(ctx.dev, uboMem, NULL);
    vkFreeMemory(ctx.dev, arr0Mem, NULL);
    vkFreeMemory(ctx.dev, arr1Mem, NULL);
    vkFreeMemory(ctx.dev, outMem, NULL);
    m13_destroy(&ctx);

    if (ctx.fails) return 10;
    printf("[PASS] emul_spv_struct_split\n");
    return 0;
}
