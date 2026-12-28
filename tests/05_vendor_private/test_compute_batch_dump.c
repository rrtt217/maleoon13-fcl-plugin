/* Wrapper diagnostic: compute batch fast-path + mixed-batch failure isolation & dump */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "comp_dump", VK_API_VERSION_1_1, 0, NULL) != 0) return 1;
    if (m13_init_dev(&ctx, NULL, 0, NULL, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);

    VkShaderModule sm = m13_load_sm(&ctx, "read_img.spv");
    VkDescriptorSetLayoutBinding b0[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT },
    };
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,NULL,0,2,b0}, NULL, &dsl);
    VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,NULL,0,1,&dsl}, NULL, &pl);

    VkComputePipelineCreateInfo okCpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    okCpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    okCpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; okCpi.stage.module = sm; okCpi.stage.pName = "main"; okCpi.layout = pl;
    VkPipeline okPipe = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(ctx.dev, 0, 1, &okCpi, NULL, &okPipe) != VK_SUCCESS || !okPipe) m13_fail(&ctx, "fast path");

    VkComputePipelineCreateInfo cpi[2] = { okCpi, okCpi };
    cpi[1].stage.pName = "definitely_nonexistent_entry_123";
    VkPipeline p[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkResult r = vkCreateComputePipelines(ctx.dev, 0, 2, cpi, NULL, p);
    printf("[compDump] mixed r=%d p0=%p p1=%p\n", r, (void *)p[0], (void *)p[1]);
    if (r == VK_SUCCESS || !p[0] || p[1]) m13_fail(&ctx, "mixed fallback dump");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] compute_batch_dump\n");
    return 0;
}
