/* Vendor private: vkSetDeviceCacheDirHUAWEI automatic super_cache + M13_SHADER_CACHE=0 disable switch */
#include "../common/m13_test.h"
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "huawei_cache", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    char cacheRoot[256];
    snprintf(cacheRoot, sizeof(cacheRoot), "./m13_test_cache_%d", (int)getpid());
    setenv("M13_SHADER_CACHE_DIR", cacheRoot, 1);
    unsetenv("M13_SHADER_CACHE");

    double tCold = 0.0, tWarm = 0.0;
    VkDescriptorSetLayoutBinding cb0[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    for (int run = 0; run < 2; run++) {
        if (m13_init_dev(&ctx, NULL, 0, NULL, NULL) != 0) return 2;
        M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
        M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
        M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
        VkDescriptorSetLayout dl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,NULL,0,2,cb0}, NULL, &dl);
        VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,NULL,0,1,&dl}, NULL, &pl);
        VkShaderModule sm = m13_load_sm(&ctx, "read_img.spv");
        VkComputePipelineCreateInfo cci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cci.stage.module = sm; cci.stage.pName = "main"; cci.layout = pl;
        VkPipeline p = VK_NULL_HANDLE;
        double t0 = now_ms();
        VkResult r = vkCreateComputePipelines(ctx.dev, 0, 1, &cci, NULL, &p);
        double t1 = now_ms();
        if (run == 0) tCold = t1 - t0; else tWarm = t1 - t0;
        if (r != VK_SUCCESS || !p) m13_fail(&ctx, "cache compile failed");
        ((PFN_vkDestroyFence)ctx.gdpa(ctx.dev, "vkDestroyFence"))(ctx.dev, ctx.fence, NULL);
        ((PFN_vkDestroyCommandPool)ctx.gdpa(ctx.dev, "vkDestroyCommandPool"))(ctx.dev, ctx.pool, NULL);
        ((PFN_vkDestroyDevice)ctx.gdpa(ctx.dev, "vkDestroyDevice"))(ctx.dev, NULL);
        ctx.fence = VK_NULL_HANDLE; ctx.pool = VK_NULL_HANDLE; ctx.dev = VK_NULL_HANDLE;
    }
    char superDir[300];
    snprintf(superDir, sizeof(superDir), "%s/super_cache", cacheRoot);
    struct stat st;
    int exists = (stat(superDir, &st) == 0 && S_ISDIR(st.st_mode));
    printf("[super_cache] exists=%d cold=%.2fms warm=%.2fms\n", exists, tCold, tWarm);
    if (!exists) m13_fail(&ctx, "super_cache dir missing");

    /* Disable switch check */
    char disDir[256];
    snprintf(disDir, sizeof(disDir), "./m13_disabled_cache_%d", (int)getpid());
    setenv("M13_SHADER_CACHE_DIR", disDir, 1);
    setenv("M13_SHADER_CACHE", "0", 1);
    if (m13_init_dev(&ctx, NULL, 0, NULL, NULL) != 0) return 3;
    int disCreated = (stat(disDir, &st) == 0);
    printf("[super_cache=0] dirCreated=%d (expect 0)\n", disCreated);
    if (disCreated) m13_fail(&ctx, "M13_SHADER_CACHE=0 created dir");

    unsetenv("M13_SHADER_CACHE"); unsetenv("M13_SHADER_CACHE_DIR");
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] huawei_super_cache\n");
    return 0;
}
