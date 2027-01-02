/* Feature: vkCreateDescriptorSetLayout empty/dangling BindingFlags & pBindings sanitization (HVGR Bug 8A/8B) | Activation: transparent in vkCreateDescriptorSetLayout */
#include "../common/m13_test.h"

/* Minimal compute shader: writes 0xCAFE0001u to set=0, binding=0 SSBO uint[0] */
static const uint32_t kWriteMagicCompSpv[] = {
    0x07230203u, 0x00010000u, 0x00000000u, 0x00000011u, 0x00000000u,
    0x00020011u, 0x00000001u,                                     /* OpCapability Shader */
    0x0003000eu, 0x00000000u, 0x00000001u,                        /* OpMemoryModel Logical GLSL450 */
    0x0005000fu, 0x00000005u, 0x0000000bu, 0x6e69616du, 0x00000000u, /* OpEntryPoint GLCompute %11 "main" */
    0x00060010u, 0x0000000bu, 0x00000011u, 1u, 1u, 1u,            /* OpExecutionMode LocalSize 1 1 1 */
    0x00040047u, 0x00000004u, 0x00000006u, 4u,                    /* ArrayStride 4 */
    0x00030047u, 0x00000005u, 0x00000003u,                        /* BufferBlock */
    0x00050048u, 0x00000005u, 0u, 35u, 0u,                        /* Member 0 Offset 0 */
    0x00040047u, 0x00000007u, 34u, 0u,                            /* DescriptorSet 0 */
    0x00040047u, 0x00000007u, 33u, 0u,                            /* Binding 0 */
    0x00020013u, 1u,                                              /* %1 = void */
    0x00030021u, 2u, 1u,                                          /* %2 = void() */
    0x00040015u, 3u, 32u, 0u,                                     /* %3 = u32 */
    0x0003001du, 4u, 3u,                                          /* %4 = RuntimeArray<u32> */
    0x0003001eu, 5u, 4u,                                          /* %5 = Struct(%4) */
    0x00040020u, 6u, 2u, 5u,                                      /* %6 = Uniform* %5 */
    0x0004003bu, 6u, 7u, 2u,                                      /* %7 = Var Uniform */
    0x00040020u, 8u, 2u, 3u,                                      /* %8 = Uniform* u32 */
    0x0004002bu, 3u, 9u, 0u,                                      /* %9 = 0u */
    0x0004002bu, 3u, 10u, 0xcafe0001u,                            /* %10 = 0xcafe0001u */
    0x00050036u, 1u, 11u, 0u, 2u,                                 /* OpFunction %11 */
    0x000200f8u, 12u,                                             /* OpLabel %12 */
    0x00060041u, 8u, 13u, 7u, 9u, 9u,                             /* %13 = OpAccessChain %8 %7 %9 %9 */
    0x0003003eu, 13u, 10u,                                        /* OpStore %13 %10 */
    0x000100fdu,                                                  /* OpReturn */
    0x00010038u,                                                  /* OpFunctionEnd */
};

static void poison_16b_heap_bins(void) {
    /*
     * Pollute 16-byte allocator slabs with non-zero garbage so that unpatched
     * vendor parse_binding_flags (0x13e5ec alloc(16) + 0x2ccf9c early return
     * leaving out->pBindingFlags uninitialized -> 0x13e3e0 free(garbage))
     * deterministically triggers heap corruption when M13_NO_DSL_FIX=1.
     */
    void *ptrs[512];
    for (int i = 0; i < 512; i++) {
        ptrs[i] = malloc(16);
        if (ptrs[i]) {
            uint64_t *q = (uint64_t *)ptrs[i];
            q[0] = 0xdeadbeef00000010ULL;
            q[1] = 0xdeadbeefcafebabeULL;
        }
    }
    for (int i = 511; i >= 0; i--) {
        free(ptrs[i]);
    }
}

static int run_gpu_dispatch_with_layouts(M13Ctx *ctx, VkDescriptorSetLayout ssboDsl,
                                         VkDescriptorSetLayout emptyDsl, const char *label) {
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
    M13_DP(ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(ctx, PFN_vkFreeMemory, vkFreeMemory);

    VkBuffer buf = 0; VkDeviceMemory mem = 0; void *ptr = NULL;
    if (m13_mk_host_buf(ctx, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &buf, &mem, &ptr) != 0) {
        m13_fail(ctx, label); return -1;
    }
    memset(ptr, 0, 16);

    VkDescriptorPoolSize psz = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPool dp = 0;
    vkCreateDescriptorPool(ctx->dev, &(VkDescriptorPoolCreateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 2, 1, &psz
    }, NULL, &dp);

    VkDescriptorSetLayout setLayouts[2] = { ssboDsl, emptyDsl };
    uint32_t setCount = emptyDsl ? 2u : 1u;
    VkDescriptorSet sets[2] = { 0, 0 };
    VkResult r = vkAllocateDescriptorSets(ctx->dev, &(VkDescriptorSetAllocateInfo){
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, setCount, setLayouts
    }, sets);
    if (r != VK_SUCCESS) { m13_fail(ctx, "vkAllocateDescriptorSets"); return -1; }

    VkDescriptorBufferInfo bi = { buf, 0, 16 };
    VkWriteDescriptorSet ws = {
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, sets[0], 0, 0, 1,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL
    };
    vkUpdateDescriptorSets(ctx->dev, 1, &ws, 0, NULL);

    VkPipelineLayout pl = 0;
    if (vkCreatePipelineLayout(ctx->dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, setCount, setLayouts, 0, NULL
    }, NULL, &pl) != VK_SUCCESS || !pl) {
        m13_fail(ctx, "vkCreatePipelineLayout"); return -1;
    }

    VkShaderModule sm = 0;
    if (vkCreateShaderModule(ctx->dev, &(VkShaderModuleCreateInfo){
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(kWriteMagicCompSpv), kWriteMagicCompSpv
    }, NULL, &sm) != VK_SUCCESS || !sm) {
        m13_fail(ctx, "vkCreateShaderModule"); return -1;
    }

    VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cci.stage.module = sm;
    cci.stage.pName = "main";
    cci.layout = pl;
    VkPipeline pipe = 0;
    if (vkCreateComputePipelines(ctx->dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe) != VK_SUCCESS || !pipe) {
        m13_fail(ctx, "vkCreateComputePipelines"); return -1;
    }

    m13_begin_cb(ctx);
    vkCmdBindPipeline(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(ctx->cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, setCount, sets, 0, NULL);
    vkCmdDispatch(ctx->cb, 1, 1, 1);
    if (m13_submit_wait(ctx) != VK_SUCCESS) { m13_fail(ctx, "submit/wait"); return -1; }

    uint32_t got = ((const uint32_t *)ptr)[0];
    if (got != 0xcafe0001u) {
        printf("[FAIL] %s: got=0x%08x expect=0xcafe0001\n", label, got);
        ctx->fails++;
    } else {
        printf("[OK] %s: GPU readback 0x%08x verified\n", label, got);
    }

    vkDestroyPipeline(ctx->dev, pipe, NULL);
    vkDestroyShaderModule(ctx->dev, sm, NULL);
    vkDestroyPipelineLayout(ctx->dev, pl, NULL);
    vkDestroyDescriptorPool(ctx->dev, dp, NULL);
    vkDestroyBuffer(ctx->dev, buf, NULL);
    vkFreeMemory(ctx->dev, mem, NULL);
    return got == 0xcafe0001u ? 0 : -1;
}

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_dsl_binding_flags", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    VkPhysicalDeviceDescriptorIndexingFeatures diQuery = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES
    };
    VkPhysicalDeviceFeatures2 f2 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &diQuery
    };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);

    VkPhysicalDeviceDescriptorIndexingFeatures diEnable = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,
        .descriptorBindingPartiallyBound = diQuery.descriptorBindingPartiallyBound
    };
    if (m13_init_dev(&ctx, diQuery.descriptorBindingPartiallyBound ? &diEnable : NULL, 0, NULL, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkGetDescriptorSetLayoutSupport, vkGetDescriptorSetLayoutSupport);

    /* Case 1 (Bug 8A): bindingCount=0, Rust NonNull::dangling() pBindings=0x8 & pBindingFlags=0x4
     * after poisoning 16-byte heap slabs. */
    poison_16b_heap_bins();
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfEmptyDangling = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .pNext = NULL,
        .bindingCount = 0,
        .pBindingFlags = (const VkDescriptorBindingFlags *)(uintptr_t)0x4
    };
    VkDescriptorSetLayoutCreateInfo ciEmpty = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &bfEmptyDangling,
        .flags = 0,
        .bindingCount = 0,
        .pBindings = (const VkDescriptorSetLayoutBinding *)(uintptr_t)0x8
    };
    VkDescriptorSetLayout emptyDsl = VK_NULL_HANDLE;
    for (int iter = 0; iter < 64; iter++) {
        VkDescriptorSetLayout tmp = VK_NULL_HANDLE;
        VkResult r = vkCreateDescriptorSetLayout(ctx.dev, &ciEmpty, NULL, &tmp);
        if (r != VK_SUCCESS || !tmp) {
            printf("[FAIL] Case 1 Bug 8A iter=%d r=%d\n", iter, r);
            ctx.fails++;
            break;
        }
        if (iter == 0) emptyDsl = tmp;
        else vkDestroyDescriptorSetLayout(ctx.dev, tmp, NULL);
    }
    if (vkGetDescriptorSetLayoutSupport) {
        VkDescriptorSetLayoutSupport sup = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT };
        vkGetDescriptorSetLayoutSupport(ctx.dev, &ciEmpty, &sup);
        if (!sup.supported) m13_fail(&ctx, "Case 1 GetDescriptorSetLayoutSupport == FALSE");
    }
    if (ctx.fails == 0) printf("[OK] Case 1 (Bug 8A): 64x heap-poisoned 0-binding dangling layout passed\n");

    /* Case 2 (Bug 8B): ci.bindingCount=1 + bfci={bindingCount=0, pBindingFlags=NULL and 0x4}.
     * Legal per Vulkan VUID-03002; unpatched vendor crashes at 0x13ea24. */
    VkDescriptorSetLayoutBinding ssboBind = {
        0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL
    };
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfZeroNull = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .pNext = NULL,
        .bindingCount = 0,
        .pBindingFlags = NULL
    };
    VkDescriptorSetLayoutCreateInfo ciNonEmptyZeroNull = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &bfZeroNull,
        .flags = 0,
        .bindingCount = 1,
        .pBindings = &ssboBind
    };
    VkDescriptorSetLayout ssboDslNull = VK_NULL_HANDLE;
    VkResult r2a = vkCreateDescriptorSetLayout(ctx.dev, &ciNonEmptyZeroNull, NULL, &ssboDslNull);
    if (r2a != VK_SUCCESS || !ssboDslNull) {
        printf("[FAIL] Case 2a Bug 8B (pBindingFlags=NULL) r=%d\n", r2a);
        ctx.fails++;
    }

    poison_16b_heap_bins();
    VkDescriptorSetLayoutCreateInfo ciNonEmptyZeroDang = ciNonEmptyZeroNull;
    ciNonEmptyZeroDang.pNext = &bfEmptyDangling;
    VkDescriptorSetLayout ssboDslDang = VK_NULL_HANDLE;
    VkResult r2b = vkCreateDescriptorSetLayout(ctx.dev, &ciNonEmptyZeroDang, NULL, &ssboDslDang);
    if (r2b != VK_SUCCESS || !ssboDslDang) {
        printf("[FAIL] Case 2b Bug 8B (pBindingFlags=0x4) r=%d\n", r2b);
        ctx.fails++;
    }

    /* Real GPU dispatch using both the Case 2 SSBO layout and Case 1 empty layout */
    if (ssboDslNull && emptyDsl) {
        run_gpu_dispatch_with_layouts(&ctx, ssboDslNull, emptyDsl, "Case 1+2 GPU dispatch (Bug 8A+8B)");
    }

    /* Case 3: Buried empty BindingFlags behind another pNext struct (verify read-only const pNext!) */
    VkBaseInStructure dummyExt = {
        .sType = (VkStructureType)0x7fffffff,
        .pNext = (const VkBaseInStructure *)&bfEmptyDangling
    };
    VkDescriptorSetLayoutCreateInfo ciBuried = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &dummyExt,
        .flags = 0,
        .bindingCount = 1,
        .pBindings = &ssboBind
    };
    VkDescriptorSetLayout buriedDsl = VK_NULL_HANDLE;
    VkResult r3 = vkCreateDescriptorSetLayout(ctx.dev, &ciBuried, NULL, &buriedDsl);
    if (r3 != VK_SUCCESS || !buriedDsl) {
        printf("[FAIL] Case 3 buried empty BindingFlags r=%d\n", r3);
        ctx.fails++;
    } else if (dummyExt.pNext != (const VkBaseInStructure *)&bfEmptyDangling) {
        m13_fail(&ctx, "Case 3 mutated caller const pNext chain!");
    } else {
        printf("[OK] Case 3: buried empty BindingFlags stripped with caller pNext untouched\n");
    }

    /* Case 4: Valid non-empty BindingFlags passthrough (PARTIALLY_BOUND_BIT) + GPU dispatch */
    if (diQuery.descriptorBindingPartiallyBound) {
        VkDescriptorBindingFlags validFlag = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
        VkDescriptorSetLayoutBindingFlagsCreateInfo bfValid = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
            .pNext = NULL,
            .bindingCount = 1,
            .pBindingFlags = &validFlag
        };
        VkDescriptorSetLayoutCreateInfo ciValid = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = &bfValid,
            .flags = 0,
            .bindingCount = 1,
            .pBindings = &ssboBind
        };
        VkDescriptorSetLayout validDsl = VK_NULL_HANDLE;
        VkResult r4 = vkCreateDescriptorSetLayout(ctx.dev, &ciValid, NULL, &validDsl);
        if (r4 != VK_SUCCESS || !validDsl) {
            printf("[FAIL] Case 4 valid PARTIALLY_BOUND BindingFlags r=%d\n", r4);
            ctx.fails++;
        } else {
            run_gpu_dispatch_with_layouts(&ctx, validDsl, VK_NULL_HANDLE, "Case 4 valid BindingFlags passthrough");
            vkDestroyDescriptorSetLayout(ctx.dev, validDsl, NULL);
        }
    }

    if (buriedDsl) vkDestroyDescriptorSetLayout(ctx.dev, buriedDsl, NULL);
    if (ssboDslDang) vkDestroyDescriptorSetLayout(ctx.dev, ssboDslDang, NULL);
    if (ssboDslNull) vkDestroyDescriptorSetLayout(ctx.dev, ssboDslNull, NULL);
    if (emptyDsl) vkDestroyDescriptorSetLayout(ctx.dev, emptyDsl, NULL);
    m13_destroy(&ctx);

    if (ctx.fails) return 10;
    printf("[PASS] emul_dsl_binding_flags\n");
    return 0;
}
