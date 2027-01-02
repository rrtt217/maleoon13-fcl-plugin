/* Feature: SPIR-V chained OpAccessChain / OpInBoundsAccessChain merge (Bisheng OpAtomic* CSE crash workaround) | Activation: transparent in vkCreateShaderModule */
#include "../common/m13_test.h"

/* Minimal SPIR-V builder for self-contained compute shaders */
typedef struct {
    uint32_t w[8192];
    uint32_t n;
} SpvB;

static void spv_push(SpvB *b, uint32_t v) {
    if (b->n < 8192) b->w[b->n++] = v;
}

static void spv_op1(SpvB *b, uint32_t op) { spv_push(b, (1u << 16) | op); }
static void spv_op2(SpvB *b, uint32_t op, uint32_t a) { spv_push(b, (2u << 16) | op); spv_push(b, a); }
static void spv_op3(SpvB *b, uint32_t op, uint32_t a, uint32_t c) {
    spv_push(b, (3u << 16) | op); spv_push(b, a); spv_push(b, c);
}
static void spv_op4(SpvB *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d) {
    spv_push(b, (4u << 16) | op); spv_push(b, a); spv_push(b, c); spv_push(b, d);
}
static void spv_op5(SpvB *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e) {
    spv_push(b, (5u << 16) | op); spv_push(b, a); spv_push(b, c); spv_push(b, d); spv_push(b, e);
}
static void spv_op6(SpvB *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e, uint32_t f) {
    spv_push(b, (6u << 16) | op); spv_push(b, a); spv_push(b, c); spv_push(b, d); spv_push(b, e); spv_push(b, f);
}
static void spv_op7(SpvB *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {
    spv_push(b, (7u << 16) | op); spv_push(b, a); spv_push(b, c); spv_push(b, d); spv_push(b, e); spv_push(b, f); spv_push(b, g);
}

static void spv_header(SpvB *b, uint32_t version, uint32_t bound) {
    b->n = 0;
    spv_push(b, 0x07230203u); /* Magic */
    spv_push(b, version);     /* SPIR-V version */
    spv_push(b, 0u);          /* Generator */
    spv_push(b, bound);       /* Bound */
    spv_push(b, 0u);          /* Schema */
}

/*
 * Case 1: Chained OpAccessChain into StorageBuffer RuntimeArray + OpAtomicLoad & OpAtomicIAdd
 * in the same basic block (reproduces Bisheng 0x293804c single-level unwrap -> 0x120f594 SIGSEGV).
 *   %arr = OpAccessChain %ptr_rtarr %ssbo %u0
 *   %p0  = OpAccessChain %ptr_u32 %arr %gid
 *   %old = OpAtomicLoad %u32 %p0 %dev %none
 *   %p1  = OpAccessChain %ptr_u32 %arr (%gid + 4)
 *   %pr  = OpAtomicIAdd %u32 %p1 %dev %none %add7
 *   %p2  = OpAccessChain %ptr_u32 %arr (%gid + 8)
 *   OpStore %p2 (%old + %pr)
 */
static void build_spv_chained_atomic(SpvB *b, bool use_inbounds_and_copy) {
    /* IDs */
    enum {
        ID_VOID = 1, ID_FN_VOID, ID_U32, ID_S32, ID_V3U32,
        ID_RTARR_U32, ID_BLOCK_SSBO, ID_PTR_SSBO, ID_VAR_SSBO,
        ID_PTR_IN_V3U32, ID_VAR_GID,
        ID_PTR_RTARR, ID_PTR_U32,
        ID_U0, ID_U4, ID_U7, ID_U8, ID_S1,
        ID_MAIN, ID_LBL,
        ID_GID_V, ID_GID_X,
        ID_P0_ZERO, ID_P0_COPY, ID_ARR_PTR,
        ID_ELEM_A, ID_AT_LOAD,
        ID_IDX_B, ID_ELEM_B, ID_AT_ADD,
        ID_IDX_C, ID_ELEM_C, ID_SUM,
        ID_BOUND
    };

    /* SPIR-V 1.6 (StorageBuffer storage class = 12, Block decoration) */
    spv_header(b, 0x00010600u, ID_BOUND);
    spv_op2(b, 17u, 1u);                /* OpCapability Shader */
    spv_op3(b, 14u, 0u, 1u);            /* OpMemoryModel Logical GLSL450 */
    /* OpEntryPoint GLCompute(5) %main "main" %gid %ssbo */
    spv_push(b, (7u << 16) | 15u);
    spv_push(b, 5u);
    spv_push(b, ID_MAIN);
    spv_push(b, 0x6e69616du);           /* "main" */
    spv_push(b, 0x00000000u);
    spv_push(b, ID_VAR_GID);
    spv_push(b, ID_VAR_SSBO);
    spv_op6(b, 16u, ID_MAIN, 17u, 4u, 1u, 1u); /* OpExecutionMode LocalSize 4 1 1 */

    /* Decorations */
    spv_op4(b, 71u, ID_RTARR_U32, 6u, 4u);          /* ArrayStride 4 */
    spv_op3(b, 71u, ID_BLOCK_SSBO, 2u);             /* Block */
    spv_op5(b, 72u, ID_BLOCK_SSBO, 0u, 35u, 0u);    /* Member 0 Offset 0 */
    spv_op4(b, 71u, ID_VAR_SSBO, 34u, 0u);          /* DescriptorSet 0 */
    spv_op4(b, 71u, ID_VAR_SSBO, 33u, 0u);          /* Binding 0 */
    spv_op4(b, 71u, ID_VAR_GID, 11u, 28u);          /* BuiltIn GlobalInvocationId (28) */

    /* Types & Constants */
    spv_op2(b, 19u, ID_VOID);                       /* OpTypeVoid */
    spv_op3(b, 33u, ID_FN_VOID, ID_VOID);           /* OpTypeFunction */
    spv_op4(b, 21u, ID_U32, 32u, 0u);               /* OpTypeInt 32 0 */
    spv_op4(b, 21u, ID_S32, 32u, 1u);               /* OpTypeInt 32 1 */
    spv_op4(b, 23u, ID_V3U32, ID_U32, 3u);          /* OpTypeVector %u32 3 */
    spv_op3(b, 29u, ID_RTARR_U32, ID_U32);          /* OpTypeRuntimeArray %u32 */
    spv_op3(b, 30u, ID_BLOCK_SSBO, ID_RTARR_U32);   /* OpTypeStruct %rtarr */
    spv_op4(b, 32u, ID_PTR_SSBO, 12u, ID_BLOCK_SSBO);
    spv_op4(b, 59u, ID_PTR_SSBO, ID_VAR_SSBO, 12u); /* OpVariable StorageBuffer */
    spv_op4(b, 32u, ID_PTR_IN_V3U32, 1u, ID_V3U32);
    spv_op4(b, 59u, ID_PTR_IN_V3U32, ID_VAR_GID, 1u);
    spv_op4(b, 32u, ID_PTR_RTARR, 12u, ID_RTARR_U32);
    spv_op4(b, 32u, ID_PTR_U32, 12u, ID_U32);

    spv_op4(b, 43u, ID_U32, ID_U0, 0u);
    spv_op4(b, 43u, ID_U32, ID_U4, 4u);
    spv_op4(b, 43u, ID_U32, ID_U7, 7u);
    spv_op4(b, 43u, ID_U32, ID_U8, 8u);
    spv_op4(b, 43u, ID_S32, ID_S1, 1u); /* Scope Device = 1 */

    /* Function */
    spv_op5(b, 54u, ID_VOID, ID_MAIN, 0u, ID_FN_VOID);
    spv_op2(b, 248u, ID_LBL);

    spv_op4(b, 61u, ID_V3U32, ID_GID_V, ID_VAR_GID);
    spv_op5(b, 81u, ID_U32, ID_GID_X, ID_GID_V, 0u);

    if (use_inbounds_and_copy) {
        /* 0-index OpInBoundsAccessChain -> OpCopyObject -> OpInBoundsAccessChain -> mixed OpAccessChain/InBounds */
        spv_op4(b, 66u, ID_PTR_SSBO, ID_P0_ZERO, ID_VAR_SSBO);
        spv_op4(b, 83u, ID_PTR_SSBO, ID_P0_COPY, ID_P0_ZERO);
        spv_op5(b, 66u, ID_PTR_RTARR, ID_ARR_PTR, ID_P0_COPY, ID_U0);
        spv_op5(b, 66u, ID_PTR_U32, ID_ELEM_A, ID_ARR_PTR, ID_GID_X); /* pure InBounds chain */
        spv_op6(b, 227u, ID_U32, ID_AT_LOAD, ID_ELEM_A, ID_S1, ID_U0);
        spv_op5(b, 128u, ID_U32, ID_IDX_B, ID_GID_X, ID_U4);
        spv_op5(b, 65u, ID_PTR_U32, ID_ELEM_B, ID_ARR_PTR, ID_IDX_B); /* mixed InBounds + AccessChain */
        spv_op7(b, 234u, ID_U32, ID_AT_ADD, ID_ELEM_B, ID_S1, ID_U0, ID_U7);
        spv_op5(b, 128u, ID_U32, ID_IDX_C, ID_GID_X, ID_U8);
        spv_op5(b, 66u, ID_PTR_U32, ID_ELEM_C, ID_ARR_PTR, ID_IDX_C);
        spv_op5(b, 128u, ID_U32, ID_SUM, ID_AT_LOAD, ID_AT_ADD);
        spv_op3(b, 62u, ID_ELEM_C, ID_SUM);
    } else {
        /* Exact Naga/wgpu pattern: chained OpAccessChain into RuntimeArray + OpAtomicLoad & OpAtomicIAdd */
        spv_op5(b, 65u, ID_PTR_RTARR, ID_ARR_PTR, ID_VAR_SSBO, ID_U0);
        spv_op5(b, 65u, ID_PTR_U32, ID_ELEM_A, ID_ARR_PTR, ID_GID_X);
        spv_op6(b, 227u, ID_U32, ID_AT_LOAD, ID_ELEM_A, ID_S1, ID_U0);
        spv_op5(b, 128u, ID_U32, ID_IDX_B, ID_GID_X, ID_U4);
        spv_op5(b, 65u, ID_PTR_U32, ID_ELEM_B, ID_ARR_PTR, ID_IDX_B);
        spv_op7(b, 234u, ID_U32, ID_AT_ADD, ID_ELEM_B, ID_S1, ID_U0, ID_U7);
        spv_op5(b, 128u, ID_U32, ID_IDX_C, ID_GID_X, ID_U8);
        spv_op5(b, 65u, ID_PTR_U32, ID_ELEM_C, ID_ARR_PTR, ID_IDX_C);
        spv_op5(b, 128u, ID_U32, ID_SUM, ID_AT_LOAD, ID_AT_ADD);
        spv_op3(b, 62u, ID_ELEM_C, ID_SUM);
    }

    spv_op1(b, 253u); /* OpReturn */
    spv_op1(b, 56u);  /* OpFunctionEnd */
}

/*
 * Case 3: Composition of spv_ac_merge + spv_struct_split:
 *   - Binding 0: 272-member Block UBO (members 0..271 at 16-byte stride; member 270 is Pair { u32 a, u32 b })
 *   - Binding 1: StorageBuffer RuntimeArray<u32>
 *   Shader does chained OpAccessChain into UBO member 270 -> field 1 (byte offset 270*16 + 4 = 4324),
 *   then atomically adds it into SSBO via chained OpAccessChain!
 */
static void build_spv_combo_split_and_ac(SpvB *b) {
    enum {
        ID_VOID = 1, ID_FN_VOID, ID_U32, ID_S32, ID_PAIR,
        ID_UBO_STRUCT, ID_PTR_UNIF_UBO, ID_VAR_UBO,
        ID_PTR_UNIF_PAIR, ID_PTR_UNIF_U32,
        ID_RTARR_U32, ID_SSBO_STRUCT, ID_PTR_SSBO, ID_VAR_SSBO,
        ID_PTR_RTARR, ID_PTR_SSBO_U32,
        ID_U0, ID_U1, ID_U270, ID_S1,
        ID_MAIN, ID_LBL,
        ID_PAIR_PTR, ID_FIELD_PTR, ID_UBO_VAL,
        ID_ARR_PTR, ID_ELEM0, ID_AT_LOAD, ID_ELEM1, ID_AT_ADD, ID_ELEM2, ID_SUM,
        ID_BOUND
    };

    const uint32_t M = 272u;
    spv_header(b, 0x00010600u, ID_BOUND);
    spv_op2(b, 17u, 1u);     /* Shader */
    spv_op3(b, 14u, 0u, 1u); /* Logical GLSL450 */
    spv_push(b, (7u << 16) | 15u);
    spv_push(b, 5u);
    spv_push(b, ID_MAIN);
    spv_push(b, 0x6e69616du);
    spv_push(b, 0u);
    spv_push(b, ID_VAR_UBO);
    spv_push(b, ID_VAR_SSBO);
    spv_op6(b, 16u, ID_MAIN, 17u, 1u, 1u, 1u);

    /* Decorations */
    spv_op5(b, 72u, ID_PAIR, 0u, 35u, 0u);
    spv_op5(b, 72u, ID_PAIR, 1u, 35u, 4u);
    spv_op3(b, 71u, ID_UBO_STRUCT, 2u); /* Block */
    for (uint32_t k = 0; k < M; k++) {
        spv_op5(b, 72u, ID_UBO_STRUCT, k, 35u, k * 16u);
    }
    spv_op4(b, 71u, ID_VAR_UBO, 34u, 0u);
    spv_op4(b, 71u, ID_VAR_UBO, 33u, 0u);

    spv_op4(b, 71u, ID_RTARR_U32, 6u, 4u);
    spv_op3(b, 71u, ID_SSBO_STRUCT, 2u);
    spv_op5(b, 72u, ID_SSBO_STRUCT, 0u, 35u, 0u);
    spv_op4(b, 71u, ID_VAR_SSBO, 34u, 0u);
    spv_op4(b, 71u, ID_VAR_SSBO, 33u, 1u);

    /* Types */
    spv_op2(b, 19u, ID_VOID);
    spv_op3(b, 33u, ID_FN_VOID, ID_VOID);
    spv_op4(b, 21u, ID_U32, 32u, 0u);
    spv_op4(b, 21u, ID_S32, 32u, 1u);
    spv_op4(b, 30u, ID_PAIR, ID_U32, ID_U32);

    /* 272-member Block OpTypeStruct: member 270 is ID_PAIR, others ID_U32 */
    spv_push(b, ((2u + M) << 16) | 30u);
    spv_push(b, ID_UBO_STRUCT);
    for (uint32_t k = 0; k < M; k++) {
        spv_push(b, (k == 270u) ? ID_PAIR : ID_U32);
    }
    spv_op4(b, 32u, ID_PTR_UNIF_UBO, 2u, ID_UBO_STRUCT);
    spv_op4(b, 59u, ID_PTR_UNIF_UBO, ID_VAR_UBO, 2u);
    spv_op4(b, 32u, ID_PTR_UNIF_PAIR, 2u, ID_PAIR);
    spv_op4(b, 32u, ID_PTR_UNIF_U32, 2u, ID_U32);

    spv_op3(b, 29u, ID_RTARR_U32, ID_U32);
    spv_op3(b, 30u, ID_SSBO_STRUCT, ID_RTARR_U32);
    spv_op4(b, 32u, ID_PTR_SSBO, 12u, ID_SSBO_STRUCT);
    spv_op4(b, 59u, ID_PTR_SSBO, ID_VAR_SSBO, 12u);
    spv_op4(b, 32u, ID_PTR_RTARR, 12u, ID_RTARR_U32);
    spv_op4(b, 32u, ID_PTR_SSBO_U32, 12u, ID_U32);

    spv_op4(b, 43u, ID_U32, ID_U0, 0u);
    spv_op4(b, 43u, ID_U32, ID_U1, 1u);
    spv_op4(b, 43u, ID_U32, ID_U270, 270u);
    spv_op4(b, 43u, ID_S32, ID_S1, 1u);

    /* Function */
    spv_op5(b, 54u, ID_VOID, ID_MAIN, 0u, ID_FN_VOID);
    spv_op2(b, 248u, ID_LBL);

    /* Chained AC into member 270 -> field 1 of >256-member UBO */
    spv_op5(b, 65u, ID_PTR_UNIF_PAIR, ID_PAIR_PTR, ID_VAR_UBO, ID_U270);
    spv_op5(b, 65u, ID_PTR_UNIF_U32, ID_FIELD_PTR, ID_PAIR_PTR, ID_U1);
    spv_op4(b, 61u, ID_U32, ID_UBO_VAL, ID_FIELD_PTR);

    /* Chained AC + OpAtomicLoad / OpAtomicIAdd on SSBO */
    spv_op5(b, 65u, ID_PTR_RTARR, ID_ARR_PTR, ID_VAR_SSBO, ID_U0);
    spv_op5(b, 65u, ID_PTR_SSBO_U32, ID_ELEM0, ID_ARR_PTR, ID_U0);
    spv_op6(b, 227u, ID_U32, ID_AT_LOAD, ID_ELEM0, ID_S1, ID_U0);
    spv_op5(b, 65u, ID_PTR_SSBO_U32, ID_ELEM1, ID_ARR_PTR, ID_U1);
    spv_op7(b, 234u, ID_U32, ID_AT_ADD, ID_ELEM1, ID_S1, ID_U0, ID_UBO_VAL);
    spv_op5(b, 128u, ID_U32, ID_SUM, ID_AT_LOAD, ID_AT_ADD);
    spv_op5(b, 65u, ID_PTR_SSBO_U32, ID_ELEM2, ID_ARR_PTR, ID_U1);
    /* Read back updated element 1 + sum into slot 0 */
    spv_op3(b, 62u, ID_ELEM0, ID_SUM);

    spv_op1(b, 253u);
    spv_op1(b, 56u);
}

static int run_chained_atomic_case(M13Ctx *ctx, const char *label, bool use_inbounds_and_copy) {
    M13_DP(ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(ctx, PFN_vkCreateShaderModule, vkCreateShaderModule);
    M13_DP(ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(ctx, PFN_vkDestroyDescriptorPool, vkDestroyDescriptorPool);
    M13_DP(ctx, PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    M13_DP(ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(ctx, PFN_vkFreeMemory, vkFreeMemory);

    VkBuffer buf = 0; VkDeviceMemory mem = 0; void *ptr = NULL;
    if (m13_mk_host_buf(ctx, 12 * sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &buf, &mem, &ptr) != 0) {
        m13_fail(ctx, label); return -1;
    }
    uint32_t *u = (uint32_t *)ptr;
    for (uint32_t i = 0; i < 4; i++) {
        u[i]     = 100u + i;   /* slot 0..3: read by OpAtomicLoad */
        u[4 + i] = 1000u + i;  /* slot 4..7: incremented by +7 via OpAtomicIAdd */
        u[8 + i] = 0u;         /* slot 8..11: stores (old_load + old_add) */
    }

    VkDescriptorSetLayoutBinding bind = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    VkDescriptorSetLayout dsl = 0;
    vkCreateDescriptorSetLayout(ctx->dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &bind
    }, NULL, &dsl);

    VkDescriptorPoolSize psz = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp = 0;
    vkCreateDescriptorPool(ctx->dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &psz
    }, NULL, &dp);

    VkDescriptorSet ds = 0;
    vkAllocateDescriptorSets(ctx->dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl
    }, &ds);

    VkDescriptorBufferInfo bi = { buf, 0, 12 * sizeof(uint32_t) };
    VkWriteDescriptorSet ws = {
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL
    };
    vkUpdateDescriptorSets(ctx->dev, 1, &ws, 0, NULL);

    VkPipelineLayout pl = 0;
    vkCreatePipelineLayout(ctx->dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 0, NULL
    }, NULL, &pl);

    SpvB spv;
    build_spv_chained_atomic(&spv, use_inbounds_and_copy);
    VkShaderModule sm = 0;
    VkResult r = vkCreateShaderModule(ctx->dev, &(VkShaderModuleCreateInfo){
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, spv.n * sizeof(uint32_t), spv.w
    }, NULL, &sm);
    if (r != VK_SUCCESS || !sm) { m13_fail(ctx, "vkCreateShaderModule failed"); return -1; }

    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cci.stage.module = sm;
    cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    r = vkCreateComputePipelines(ctx->dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe);
    if (r != VK_SUCCESS || !pipe) { m13_fail(ctx, "vkCreateComputePipelines failed"); return -1; }

    m13_begin_cb(ctx);
    vkCmdBindPipeline(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx->cb, 1, 1, 1);
    if (m13_submit_wait(ctx) != VK_SUCCESS) { m13_fail(ctx, "submit/wait failed"); return -1; }

    int errs = 0;
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t exp_add = 1000u + i + 7u;
        uint32_t exp_sum = (100u + i) + (1000u + i);
        if (u[4 + i] != exp_add || u[8 + i] != exp_sum) {
            printf("[FAIL] %s lane %u: add=%u(exp %u) sum=%u(exp %u)\n",
                   label, i, u[4 + i], exp_add, u[8 + i], exp_sum);
            errs++;
        }
    }
    if (errs) ctx->fails += errs;
    else printf("[OK] %s: 4/4 atomic lanes verified\n", label);

    vkDestroyPipeline(ctx->dev, pipe, NULL);
    vkDestroyShaderModule(ctx->dev, sm, NULL);
    vkDestroyPipelineLayout(ctx->dev, pl, NULL);
    vkDestroyDescriptorPool(ctx->dev, dp, NULL);
    vkDestroyDescriptorSetLayout(ctx->dev, dsl, NULL);
    vkDestroyBuffer(ctx->dev, buf, NULL);
    vkFreeMemory(ctx->dev, mem, NULL);
    return errs ? -1 : 0;
}

static int run_combo_split_and_ac(M13Ctx *ctx) {
    M13_DP(ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(ctx, PFN_vkCreateShaderModule, vkCreateShaderModule);
    M13_DP(ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(ctx, PFN_vkDestroyDescriptorPool, vkDestroyDescriptorPool);
    M13_DP(ctx, PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    M13_DP(ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(ctx, PFN_vkFreeMemory, vkFreeMemory);

    const uint32_t uboBytes = 272u * 16u; /* 4352 */
    VkBuffer uboBuf = 0, ssboBuf = 0;
    VkDeviceMemory uboMem = 0, ssboMem = 0;
    void *uboPtr = NULL, *ssboPtr = NULL;
    if (m13_mk_host_buf(ctx, uboBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &uboBuf, &uboMem, &uboPtr) != 0 ||
        m13_mk_host_buf(ctx, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &ssboBuf, &ssboMem, &ssboPtr) != 0) {
        m13_fail(ctx, "combo buffers"); return -1;
    }

    memset(uboPtr, 0, uboBytes);
    uint32_t *ubo = (uint32_t *)uboPtr;
    /* Member 270 is at byte offset 270*16 = 4320 (dword 1080); field 1 is dword 1081 */
    ubo[270u * 4u + 0u] = 0x11111111u;
    ubo[270u * 4u + 1u] = 0x00001234u;
    uint32_t *ssbo = (uint32_t *)ssboPtr;
    ssbo[0] = 0x00000050u;
    ssbo[1] = 0x00000100u;

    VkDescriptorSetLayoutBinding binds[2] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayout dsl = 0;
    vkCreateDescriptorSetLayout(ctx->dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, binds
    }, NULL, &dsl);

    VkDescriptorPoolSize psz[2] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 },
    };
    VkDescriptorPool dp = 0;
    vkCreateDescriptorPool(ctx->dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 2, psz
    }, NULL, &dp);

    VkDescriptorSet ds = 0;
    vkAllocateDescriptorSets(ctx->dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl
    }, &ds);

    VkDescriptorBufferInfo biUbo = { uboBuf, 0, uboBytes };
    VkDescriptorBufferInfo biSsbo = { ssboBuf, 0, 16 };
    VkWriteDescriptorSet ws[2] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &biUbo, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &biSsbo, NULL },
    };
    vkUpdateDescriptorSets(ctx->dev, 2, ws, 0, NULL);

    VkPipelineLayout pl = 0;
    vkCreatePipelineLayout(ctx->dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 0, NULL
    }, NULL, &pl);

    SpvB spv;
    build_spv_combo_split_and_ac(&spv);
    VkShaderModule sm = 0;
    if (vkCreateShaderModule(ctx->dev, &(VkShaderModuleCreateInfo){
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, spv.n * sizeof(uint32_t), spv.w
    }, NULL, &sm) != VK_SUCCESS || !sm) {
        m13_fail(ctx, "combo vkCreateShaderModule"); return -1;
    }

    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cci.stage.module = sm;
    cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    if (vkCreateComputePipelines(ctx->dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe) != VK_SUCCESS || !pipe) {
        m13_fail(ctx, "combo vkCreateComputePipelines"); return -1;
    }

    m13_begin_cb(ctx);
    vkCmdBindPipeline(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx->cb, 1, 1, 1);
    if (m13_submit_wait(ctx) != VK_SUCCESS) { m13_fail(ctx, "combo submit/wait"); return -1; }

    /* Expected: ssbo[1] = 0x100 + 0x1234 = 0x1334; ssbo[0] = 0x50 + 0x100 = 0x150 */
    if (ssbo[0] != 0x150u || ssbo[1] != 0x1334u) {
        printf("[FAIL] combo ac_merge+struct_split: ssbo[0]=0x%x(exp 0x150) ssbo[1]=0x%x(exp 0x1334)\n",
               ssbo[0], ssbo[1]);
        ctx->fails++;
    } else {
        printf("[OK] combo ac_merge+struct_split: m270.b=0x1234 + atomic verified (ssbo[0]=0x%x ssbo[1]=0x%x)\n",
               ssbo[0], ssbo[1]);
    }

    vkDestroyPipeline(ctx->dev, pipe, NULL);
    vkDestroyShaderModule(ctx->dev, sm, NULL);
    vkDestroyPipelineLayout(ctx->dev, pl, NULL);
    vkDestroyDescriptorPool(ctx->dev, dp, NULL);
    vkDestroyDescriptorSetLayout(ctx->dev, dsl, NULL);
    vkDestroyBuffer(ctx->dev, uboBuf, NULL);
    vkDestroyBuffer(ctx->dev, ssboBuf, NULL);
    vkFreeMemory(ctx->dev, uboMem, NULL);
    vkFreeMemory(ctx->dev, ssboMem, NULL);
    return ctx->fails ? -1 : 0;
}

/*
 * Case 4: Single UNCHAINED OpInBoundsAccessChain (66) + OpStore.
 * Reproduces Bisheng omitting opcode 0x42 in 9+ frontend checks (silently drops store -> 0).
 */
static void build_spv_single_inbounds_store(SpvB *b) {
    enum {
        ID_VOID = 1, ID_FN_VOID, ID_U32,
        ID_RTARR_U32, ID_BLOCK_SSBO, ID_PTR_SSBO, ID_VAR_SSBO,
        ID_PTR_U32, ID_U0, ID_MAGIC,
        ID_MAIN, ID_LBL, ID_ELEM0,
        ID_BOUND
    };

    spv_header(b, 0x00010600u, ID_BOUND);
    spv_op2(b, 17u, 1u);
    spv_op3(b, 14u, 0u, 1u);
    spv_push(b, (6u << 16) | 15u);
    spv_push(b, 5u);
    spv_push(b, ID_MAIN);
    spv_push(b, 0x6e69616du);
    spv_push(b, 0u);
    spv_push(b, ID_VAR_SSBO);
    spv_op6(b, 16u, ID_MAIN, 17u, 1u, 1u, 1u);

    spv_op4(b, 71u, ID_RTARR_U32, 6u, 4u);
    spv_op3(b, 71u, ID_BLOCK_SSBO, 2u);
    spv_op5(b, 72u, ID_BLOCK_SSBO, 0u, 35u, 0u);
    spv_op4(b, 71u, ID_VAR_SSBO, 34u, 0u);
    spv_op4(b, 71u, ID_VAR_SSBO, 33u, 0u);

    spv_op2(b, 19u, ID_VOID);
    spv_op3(b, 33u, ID_FN_VOID, ID_VOID);
    spv_op4(b, 21u, ID_U32, 32u, 0u);
    spv_op3(b, 29u, ID_RTARR_U32, ID_U32);
    spv_op3(b, 30u, ID_BLOCK_SSBO, ID_RTARR_U32);
    spv_op4(b, 32u, ID_PTR_SSBO, 12u, ID_BLOCK_SSBO);
    spv_op4(b, 59u, ID_PTR_SSBO, ID_VAR_SSBO, 12u);
    spv_op4(b, 32u, ID_PTR_U32, 12u, ID_U32);

    spv_op4(b, 43u, ID_U32, ID_U0, 0u);
    spv_op4(b, 43u, ID_U32, ID_MAGIC, 0xCAFEBABEu);

    spv_op5(b, 54u, ID_VOID, ID_MAIN, 0u, ID_FN_VOID);
    spv_op2(b, 248u, ID_LBL);
    /* Single OpInBoundsAccessChain (66) directly on %ssbo */
    spv_op6(b, 66u, ID_PTR_U32, ID_ELEM0, ID_VAR_SSBO, ID_U0, ID_U0);
    spv_op3(b, 62u, ID_ELEM0, ID_MAGIC);
    spv_op1(b, 253u);
    spv_op1(b, 56u);
}

static int run_single_inbounds_store(M13Ctx *ctx) {
    M13_DP(ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(ctx, PFN_vkCreateShaderModule, vkCreateShaderModule);
    M13_DP(ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(ctx, PFN_vkDestroyDescriptorPool, vkDestroyDescriptorPool);
    M13_DP(ctx, PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    M13_DP(ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(ctx, PFN_vkFreeMemory, vkFreeMemory);

    VkBuffer buf = 0; VkDeviceMemory mem = 0; void *ptr = NULL;
    if (m13_mk_host_buf(ctx, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &buf, &mem, &ptr) != 0) {
        m13_fail(ctx, "single_inbounds_store buf"); return -1;
    }
    uint32_t *u = (uint32_t *)ptr;
    u[0] = 0u;

    VkDescriptorSetLayoutBinding bind = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    VkDescriptorSetLayout dsl = 0;
    vkCreateDescriptorSetLayout(ctx->dev, &(VkDescriptorSetLayoutCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &bind
    }, NULL, &dsl);
    VkDescriptorPoolSize psz = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp = 0;
    vkCreateDescriptorPool(ctx->dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &psz
    }, NULL, &dp);
    VkDescriptorSet ds = 0;
    vkAllocateDescriptorSets(ctx->dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl
    }, &ds);
    VkDescriptorBufferInfo bi = { buf, 0, 16 };
    VkWriteDescriptorSet ws = {
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL
    };
    vkUpdateDescriptorSets(ctx->dev, 1, &ws, 0, NULL);
    VkPipelineLayout pl = 0;
    vkCreatePipelineLayout(ctx->dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 0, NULL
    }, NULL, &pl);

    SpvB spv;
    build_spv_single_inbounds_store(&spv);
    VkShaderModule sm = 0;
    if (vkCreateShaderModule(ctx->dev, &(VkShaderModuleCreateInfo){
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, spv.n * sizeof(uint32_t), spv.w
    }, NULL, &sm) != VK_SUCCESS || !sm) {
        m13_fail(ctx, "single_inbounds_store sm"); return -1;
    }
    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cci.stage.module = sm;
    cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    if (vkCreateComputePipelines(ctx->dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe) != VK_SUCCESS || !pipe) {
        m13_fail(ctx, "single_inbounds_store pipe"); return -1;
    }

    m13_begin_cb(ctx);
    vkCmdBindPipeline(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
    vkCmdDispatch(ctx->cb, 1, 1, 1);
    if (m13_submit_wait(ctx) != VK_SUCCESS) { m13_fail(ctx, "single_inbounds_store submit"); return -1; }

    if (u[0] != 0xCAFEBABEu) {
        printf("[FAIL] single_inbounds_store: u[0]=0x%08x (exp 0xCAFEBABE)\n", u[0]);
        ctx->fails++;
    } else {
        printf("[OK] single_inbounds_store: standalone OpInBoundsAccessChain lowered to OpAccessChain (u[0]=0x%08x)\n", u[0]);
    }

    vkDestroyPipeline(ctx->dev, pipe, NULL);
    vkDestroyShaderModule(ctx->dev, sm, NULL);
    vkDestroyPipelineLayout(ctx->dev, pl, NULL);
    vkDestroyDescriptorPool(ctx->dev, dp, NULL);
    vkDestroyDescriptorSetLayout(ctx->dev, dsl, NULL);
    vkDestroyBuffer(ctx->dev, buf, NULL);
    vkFreeMemory(ctx->dev, mem, NULL);
    return ctx->fails ? -1 : 0;
}

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_spv_ac_merge", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (m13_init_dev(&ctx, NULL, 0, NULL, NULL) != 0) return 2;

    run_chained_atomic_case(&ctx, "chained_OpAccessChain_atomic", false);
    run_chained_atomic_case(&ctx, "chained_InBounds_CopyObject_atomic", true);
    run_combo_split_and_ac(&ctx);
    run_single_inbounds_store(&ctx);

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_spv_ac_merge\n");
    return 0;
}
