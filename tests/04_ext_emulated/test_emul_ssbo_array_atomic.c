/* BiSheng OpAtomic* on SSBO descriptor arrays (auto-emulated via BDA shadow address tables) */
#include "../common/m13_test.h"
#include <string.h>

static int mk_ssbo(M13Ctx *ctx, VkDeviceSize sz, VkBuffer *ob, VkDeviceMemory *om, void **op) {
    M13_DP(ctx, PFN_vkCreateBuffer, vkCreateBuffer);
    M13_DP(ctx, PFN_vkGetBufferMemoryRequirements, vkGetBufferMemoryRequirements);
    M13_DP(ctx, PFN_vkAllocateMemory, vkAllocateMemory);
    M13_DP(ctx, PFN_vkBindBufferMemory, vkBindBufferMemory);
    M13_DP(ctx, PFN_vkMapMemory, vkMapMemory);
    if (vkCreateBuffer(ctx->dev, &(VkBufferCreateInfo){VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, sz,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE}, NULL, ob) != VK_SUCCESS) return -1;
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(ctx->dev, *ob, &mr);
    int mt = m13_pick_mem(ctx, mr.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt < 0) return -2;
    if (vkAllocateMemory(ctx->dev, &(VkMemoryAllocateInfo){
            VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)mt}, NULL, om) != VK_SUCCESS) return -3;
    if (vkBindBufferMemory(ctx->dev, *ob, *om, 0) != VK_SUCCESS) return -4;
    if (vkMapMemory(ctx->dev, *om, 0, sz, 0, op) != VK_SUCCESS) return -5;
    memset(*op, 0, (size_t)sz);
    return 0;
}

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "test_emul_ssbo_array_atomic", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    /* Deliberately do NOT request bufferDeviceAddress to verify wrapper works transparently */
    VkPhysicalDeviceFeatures coreReq = {0};
    coreReq.fragmentStoresAndAtomics = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    f12.runtimeDescriptorArray = VK_TRUE;
    f12.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
    f12.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
    f12.descriptorBindingPartiallyBound = VK_TRUE;
    f12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    if (m13_init_dev(&ctx, &f12, 0, NULL, &coreReq) != 0) {
        printf("[FAIL] m13_init_dev\n"); return 2;
    }

    M13_DP(&ctx, PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    M13_DP(&ctx, PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    M13_DP(&ctx, PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    M13_DP(&ctx, PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(&ctx, PFN_vkDestroyDescriptorPool, vkDestroyDescriptorPool);
    M13_DP(&ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(&ctx, PFN_vkDestroyDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    M13_DP(&ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(&ctx, PFN_vkFreeMemory, vkFreeMemory);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    M13_DP(&ctx, PFN_vkCmdDispatch, vkCmdDispatch);
    M13_DP(&ctx, PFN_vkCmdDraw, vkCmdDraw);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCreateImage, vkCreateImage);
    M13_DP(&ctx, PFN_vkGetImageMemoryRequirements, vkGetImageMemoryRequirements);
    M13_DP(&ctx, PFN_vkAllocateMemory, vkAllocateMemory);
    M13_DP(&ctx, PFN_vkBindImageMemory, vkBindImageMemory);
    M13_DP(&ctx, PFN_vkCreateImageView, vkCreateImageView);
    M13_DP(&ctx, PFN_vkCreateSampler, vkCreateSampler);
    M13_DP(&ctx, PFN_vkCreateRenderPass, vkCreateRenderPass);
    M13_DP(&ctx, PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    M13_DP(&ctx, PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    M13_DP(&ctx, PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    M13_DP(&ctx, PFN_vkCmdCopyBufferToImage, vkCmdCopyBufferToImage);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkDestroyImage, vkDestroyImage);
    M13_DP(&ctx, PFN_vkDestroyImageView, vkDestroyImageView);
    M13_DP(&ctx, PFN_vkDestroySampler, vkDestroySampler);
    M13_DP(&ctx, PFN_vkDestroyRenderPass, vkDestroyRenderPass);
    M13_DP(&ctx, PFN_vkDestroyFramebuffer, vkDestroyFramebuffer);

    int fails = 0;

    /* Test 1: Compute SSBO array[256] (nested struct + RTA + shared + NonUniform + off=256 + all atomic ops) */
    {
        VkBuffer bufs[6], bOut; VkDeviceMemory mems[6], mOut;
        uint32_t *ps[6], *pOut;
        for (int k = 0; k < 6; k++) {
            if (mk_ssbo(&ctx, 1024, &bufs[k], &mems[k], (void **)&ps[k]) != 0) return 3;
        }
        if (mk_ssbo(&ctx, 256, &bOut, &mOut, (void **)&pOut) != 0) return 3;

        /* vec4 pad (4 uints) + uint val (1 uint) => arr[] starts at uint index 5 (byte offset 20) */
        ps[0][5 + 7] = 999;  /* sentinel: slot [0] must NEVER be corrupted */
        ps[0][5 + 1] = 888;
        ps[2][5 + 7] = 100;
        ps[2][5 + 1] = 11;
        ps[2][5 + 2] = 0x5;
        ps[2][5 + 3] = 55;
        ps[2][5 + 4] = 66;
        ps[2][5 + 0] = 1000;
        ps[3][64 + 5 + 0] = 2000; /* slot [3] bound with descriptor offset = 256 bytes */
        ps[4][5 + 0] = 3000;
        ps[5][5 + 0] = 4000;
        for (int k = 2; k <= 5; k++) {
            int o = (k == 3 ? 64 : 0) + 5;
            ps[k][o + 8] = 150; ps[k][o + 9] = 50; ps[k][o + 10] = 0xFu; ps[k][o + 11] = 0u;
        }

        VkDescriptorSetLayoutBinding bs[2] = {
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 256, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
            {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,   VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        };
        VkDescriptorSetLayout dsl;
        vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, bs}, NULL, &dsl);
        VkPipelineLayout pl;
        vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
            VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
        /* Deliberately tight pool size (exactly 257) to verify pool cushioning works */
        VkDescriptorPoolSize psz = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 257};
        VkDescriptorPool dp;
        vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){
            VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &psz}, NULL, &dp);
        VkDescriptorSet ds;
        if (vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){
                VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds) != VK_SUCCESS) {
            printf("[FAIL] T1 vkAllocateDescriptorSets\n"); return 4;
        }
        static VkDescriptorBufferInfo bis[256];
        for (int i = 0; i < 256; i++) {
            int k = i < 6 ? i : 0;
            bis[i] = (VkDescriptorBufferInfo){bufs[k], i == 3 ? 256 : 0, i == 3 ? 512 : 1024};
        }
        VkDescriptorBufferInfo biOut = {bOut, 0, 256};
        VkWriteDescriptorSet ws[2] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 2, 0, 256, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, bis, NULL},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &biOut, NULL},
        };
        vkUpdateDescriptorSets(ctx.dev, 2, ws, 0, NULL);

        VkShaderModule sm = m13_load_sm(&ctx, "ssbo_arr_atomic.spv");
        if (!sm) { printf("[FAIL] missing ssbo_arr_atomic.spv\n"); return 5; }
        VkComputePipelineCreateInfo cci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cci.stage = (VkPipelineShaderStageCreateInfo){
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
            VK_SHADER_STAGE_COMPUTE_BIT, sm, "main", NULL};
        cci.layout = pl;
        VkPipeline pipe = VK_NULL_HANDLE;
        VkResult cr = vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe);
        if (cr != VK_SUCCESS || !pipe) { printf("[FAIL] T1 compile r=%d\n", cr); return 6; }

        m13_begin_cb(&ctx);
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        vkCmdDispatch(ctx.cb, 2, 1, 1);
        VkResult sr = m13_submit_wait(&ctx);
        if (sr != VK_SUCCESS) { printf("[FAIL] T1 submit r=%d\n", sr); return 7; }

        bool ok = (ps[0][12] == 999 && ps[0][6] == 888 && ps[0][5] == 0 &&
                   ps[2][12] == 116 && pOut[0] == 116 &&
                   pOut[1] == 11 && ps[2][6] == 777 &&
                   pOut[2] == 5 && ps[2][7] == 261 &&
                   pOut[3] == 55 && ps[2][8] == 99 &&
                   pOut[4] == 66 && ps[2][9] == 66 &&
                   ps[2][5] == 1040 && pOut[8] == 1040 &&
                   ps[3][69] == 2044 && pOut[9] == 2044 &&
                   ps[4][5] == 3048 && pOut[10] == 3048 &&
                   ps[5][5] == 4052 && pOut[11] == 4052 &&
                   ps[2][13] == 100 && ps[2][14] == 112 && ps[2][15] == 14 && ps[2][16] == 0 &&
                   ps[3][77] == 101 && ps[3][78] == 113 && ps[3][79] == 13 && ps[3][80] == 0 &&
                   ps[4][13] == 102 && ps[4][14] == 114 && ps[4][15] == 11 && ps[4][16] == 0 &&
                   ps[5][13] == 103 && ps[5][14] == 115 && ps[5][15] == 7  && ps[5][16] == 0);
        printf("[%s] T1 compute SSBO[256] b0=(%u,%u,%u) b2[12]=%u/%u xchg=%u->%u or=%u->%u cas=%u->%u/%u->%u nu=(%u,%u,%u,%u)\n",
               ok ? "PASS" : "FAIL", ps[0][12], ps[0][6], ps[0][5], ps[2][12], pOut[0],
               pOut[1], ps[2][6], pOut[2], ps[2][7], pOut[3], ps[2][8], pOut[4], ps[2][9],
               ps[2][5], ps[3][69], ps[4][5], ps[5][5]);
        if (!ok) fails++;

        vkDestroyPipeline(ctx.dev, pipe, NULL);
        vkDestroyShaderModule(ctx.dev, sm, NULL);
        vkDestroyDescriptorPool(ctx.dev, dp, NULL);
        vkDestroyPipelineLayout(ctx.dev, pl, NULL);
        vkDestroyDescriptorSetLayout(ctx.dev, dsl, NULL);
        for (int k = 0; k < 6; k++) { vkDestroyBuffer(ctx.dev, bufs[k], NULL); vkFreeMemory(ctx.dev, mems[k], NULL); }
        vkDestroyBuffer(ctx.dev, bOut, NULL); vkFreeMemory(ctx.dev, mOut, NULL);
    }

    /* Test 2: Fragment shader NonUniform SSBO[256] atomicAdd alongside UBO + sampler2D + OpLoad */
    {
        VkBuffer bufs[6], bUbo, bRb, bTexSrc;
        VkDeviceMemory mems[6], mUbo, mRb, mTexSrc, mImg, mTex;
        uint32_t *ps[6]; float *pUbo; uint8_t *pRb, *pTexSrc;
        for (int k = 0; k < 6; k++) if (mk_ssbo(&ctx, 512, &bufs[k], &mems[k], (void **)&ps[k]) != 0) return 8;
        ps[0][0] = 777; ps[2][1] = 128;
        m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &bUbo, &mUbo, (void **)&pUbo);
        m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &bRb, &mRb, (void **)&pRb);
        m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &bTexSrc, &mTexSrc, (void **)&pTexSrc);
        pUbo[0] = 1.0f; pUbo[1] = 1.0f; pUbo[2] = 0.5f; pUbo[3] = 1.0f;
        memset(pRb, 0, 64);
        for (int i = 0; i < 16; i++) { pTexSrc[i*4+0]=200; pTexSrc[i*4+1]=0; pTexSrc[i*4+2]=0; pTexSrc[i*4+3]=255; }

        VkImageCreateInfo ici = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D,
            VK_FORMAT_R8G8B8A8_UNORM, {4,4,1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED};
        VkImage img, tex; vkCreateImage(ctx.dev, &ici, NULL, &img);
        ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        vkCreateImage(ctx.dev, &ici, NULL, &tex);
        VkMemoryRequirements mr;
        vkGetImageMemoryRequirements(ctx.dev, img, &mr);
        vkAllocateMemory(ctx.dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)m13_pick_mem(&ctx, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)}, NULL, &mImg);
        vkBindImageMemory(ctx.dev, img, mImg, 0);
        vkGetImageMemoryRequirements(ctx.dev, tex, &mr);
        vkAllocateMemory(ctx.dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)m13_pick_mem(&ctx, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)}, NULL, &mTex);
        vkBindImageMemory(ctx.dev, tex, mTex, 0);
        VkImageView iv, tv;
        vkCreateImageView(ctx.dev, &(VkImageViewCreateInfo){VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}}, NULL, &iv);
        vkCreateImageView(ctx.dev, &(VkImageViewCreateInfo){VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, tex, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {0}, {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}}, NULL, &tv);
        VkSampler samp; vkCreateSampler(ctx.dev, &(VkSamplerCreateInfo){VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}, NULL, &samp);
        VkAttachmentDescription ad = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
        VkAttachmentReference ar = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sd = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, &ar};
        VkRenderPass rp; vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, &ad, 1, &sd}, NULL, &rp);
        VkFramebuffer fb; vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp, 1, &iv, 4, 4, 1}, NULL, &fb);

        VkDescriptorSetLayoutBinding bs[3] = {
            {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
            {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 256, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        };
        VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, bs}, NULL, &dsl);
        VkPipelineLayout pl; vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
        VkDescriptorPoolSize pszs[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,256}};
        VkDescriptorPool dp; vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 3, pszs}, NULL, &dp);
        VkDescriptorSet ds; vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &dsl}, &ds);
        static VkDescriptorBufferInfo bis[256];
        for (int i = 0; i < 256; i++) bis[i] = (VkDescriptorBufferInfo){bufs[i < 6 ? i : 0], i == 3 ? 256 : 0, 256};
        VkDescriptorBufferInfo biUbo = {bUbo, 0, 64};
        VkDescriptorImageInfo iiTex = {samp, tv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet ws[3] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &biUbo, NULL},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iiTex, NULL, NULL},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 2, 0, 256, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, bis, NULL},
        };
        vkUpdateDescriptorSets(ctx.dev, 3, ws, 0, NULL);

        VkShaderModule smV = m13_load_sm(&ctx, "ssbo_arr_atomic_fs_v.spv");
        VkShaderModule smF = m13_load_sm(&ctx, "ssbo_arr_atomic_fs_f.spv");
        VkPipelineShaderStageCreateInfo stgs[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, smV, "main", NULL},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, smF, "main", NULL},
        };
        VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0};
        VkViewport vp = {0,0,4,4,0,1}; VkRect2D sc = {{0,0},{4,4}};
        VkPipelineViewportStateCreateInfo vps = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp, 1, &sc};
        VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, NULL, 0, 0, 0, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, 0, 0, 0, 0, 0, 1.0f};
        VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT};
        VkPipelineColorBlendAttachmentState cba = {0}; cba.colorWriteMask = 0xf;
        VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba};
        VkGraphicsPipelineCreateInfo gci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, stgs, &vi, &ia, NULL, &vps, &rs, &ms, NULL, &cb, NULL, pl, rp, 0};
        VkPipeline pipe = VK_NULL_HANDLE;
        VkResult cr = vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gci, NULL, &pipe);
        if (cr != VK_SUCCESS || !pipe) { printf("[FAIL] T2 FS compile r=%d\n", cr); return 9; }

        m13_begin_cb(&ctx);
        VkImageSubresourceRange rng = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VkImageMemoryBarrier b1 = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 0, tex, rng};
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b1);
        VkBufferImageCopy bic = {0,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},{4,4,1}};
        vkCmdCopyBufferToImage(ctx.cb, bTexSrc, tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
        VkImageMemoryBarrier b2 = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 0, tex, rng};
        vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b2);
        VkClearValue cv = {{{0,0,0,1}}};
        vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{4,4}}, 1, &cv}, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &ds, 0, NULL);
        vkCmdDraw(ctx.cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(ctx.cb);
        vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, bRb, 1, &bic);
        VkResult sr = m13_submit_wait(&ctx);
        bool ok = (sr == VK_SUCCESS && ps[0][0] == 777 && ps[2][0] == 4 && ps[3][64] == 4 &&
                   ps[4][0] == 4 && ps[5][0] == 4 && pRb[0] == 200 && pRb[1] == 128 && pRb[2] == 128 && pRb[3] == 255);
        printf("[%s] T2 FS NonUni SSBO[256] b0=%u(777) b2=%u b3off=%u b4=%u b5=%u px=(%u,%u,%u,%u)\n",
               ok ? "PASS" : "FAIL", ps[0][0], ps[2][0], ps[3][64], ps[4][0], ps[5][0],
               pRb[0], pRb[1], pRb[2], pRb[3]);
        if (!ok) fails++;

        vkDestroyPipeline(ctx.dev, pipe, NULL);
        vkDestroyShaderModule(ctx.dev, smV, NULL);
        vkDestroyShaderModule(ctx.dev, smF, NULL);
        vkDestroyDescriptorPool(ctx.dev, dp, NULL);
        vkDestroyPipelineLayout(ctx.dev, pl, NULL);
        vkDestroyDescriptorSetLayout(ctx.dev, dsl, NULL);
        vkDestroyFramebuffer(ctx.dev, fb, NULL);
        vkDestroyRenderPass(ctx.dev, rp, NULL);
        vkDestroySampler(ctx.dev, samp, NULL);
        vkDestroyImageView(ctx.dev, iv, NULL);
        vkDestroyImageView(ctx.dev, tv, NULL);
        vkDestroyImage(ctx.dev, img, NULL); vkFreeMemory(ctx.dev, mImg, NULL);
        vkDestroyImage(ctx.dev, tex, NULL); vkFreeMemory(ctx.dev, mTex, NULL);
        for (int k = 0; k < 6; k++) { vkDestroyBuffer(ctx.dev, bufs[k], NULL); vkFreeMemory(ctx.dev, mems[k], NULL); }
        vkDestroyBuffer(ctx.dev, bUbo, NULL); vkFreeMemory(ctx.dev, mUbo, NULL);
        vkDestroyBuffer(ctx.dev, bRb, NULL); vkFreeMemory(ctx.dev, mRb, NULL);
        vkDestroyBuffer(ctx.dev, bTexSrc, NULL); vkFreeMemory(ctx.dev, mTexSrc, NULL);
    }

    /* Test 3: UPDATE_AFTER_BIND + PARTIALLY_BOUND + VARIABLE_DESCRIPTOR_COUNT (hole < maxBinding) */
    {
        VkBuffer b0, b2, b3; VkDeviceMemory m0, m2, m3; uint32_t *p0, *p2, *p3;
        if (mk_ssbo(&ctx, 256, &b0, &m0, (void **)&p0) != 0) return 10;
        if (mk_ssbo(&ctx, 256, &b2, &m2, (void **)&p2) != 0) return 10;
        if (mk_ssbo(&ctx, 256, &b3, &m3, (void **)&p3) != 0) return 10;
        p0[0] = 111; p2[0] = 200; p3[0] = 300;

        VkDescriptorBindingFlags bf = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                                      VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                      VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
        VkDescriptorSetLayoutBindingFlagsCreateInfo bfci = {
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, NULL, 1, &bf};
        VkDescriptorSetLayoutBinding b = {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
        VkDescriptorSetLayout dsl;
        vkCreateDescriptorSetLayout(ctx.dev, &(VkDescriptorSetLayoutCreateInfo){
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &bfci,
            VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, 1, &b}, NULL, &dsl);
        VkPipelineLayout pl;
        vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
            VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl}, NULL, &pl);
        VkDescriptorPoolSize psz = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16};
        VkDescriptorPool dp;
        vkCreateDescriptorPool(ctx.dev, &(VkDescriptorPoolCreateInfo){
            VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL,
            VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, 1, 1, &psz}, NULL, &dp);
        uint32_t varCnt = 8;
        VkDescriptorSetVariableDescriptorCountAllocateInfo vcai = {
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO, NULL, 1, &varCnt};
        VkDescriptorSet ds;
        if (vkAllocateDescriptorSets(ctx.dev, &(VkDescriptorSetAllocateInfo){
                VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, &vcai, dp, 1, &dsl}, &ds) != VK_SUCCESS) {
            printf("[FAIL] T3 UAB+VarCount allocate failed\n"); return 11;
        }
        VkShaderModule sm = m13_load_sm(&ctx, "ssbo_arr_atomic_uab.spv");
        VkComputePipelineCreateInfo cci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cci.stage = (VkPipelineShaderStageCreateInfo){
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
            VK_SHADER_STAGE_COMPUTE_BIT, sm, "main", NULL};
        cci.layout = pl;
        VkPipeline pipe = VK_NULL_HANDLE;
        VkResult cr = vkCreateComputePipelines(ctx.dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe);
        if (cr != VK_SUCCESS || !pipe) { printf("[FAIL] T3 compile r=%d\n", cr); return 12; }

        /* Submit 1: bind DS before updating slot [2] -> b2 */
        m13_begin_cb(&ctx);
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        vkCmdDispatch(ctx.cb, 1, 1, 1);
        VkDescriptorBufferInfo bi2 = {b2, 0, 256};
        vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 2, 2, 1,
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi2, NULL}, 0, NULL);
        VkResult s1 = m13_submit_wait(&ctx);

        /* Submit 2: re-point slot [2] -> b3 after bind */
        m13_begin_cb(&ctx);
        vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(ctx.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        vkCmdDispatch(ctx.cb, 1, 1, 1);
        VkDescriptorBufferInfo bi3 = {b3, 0, 256};
        vkUpdateDescriptorSets(ctx.dev, 1, &(VkWriteDescriptorSet){
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, 2, 2, 1,
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi3, NULL}, 0, NULL);
        VkResult s2 = m13_submit_wait(&ctx);

        bool ok = (s1 == VK_SUCCESS && s2 == VK_SUCCESS && p0[0] == 111 && p2[0] == 300 && p3[0] == 400);
        printf("[%s] T3 UAB+VarCount b0=%u(111) b2=%u(300) b3=%u(400)\n",
               ok ? "PASS" : "FAIL", p0[0], p2[0], p3[0]);
        if (!ok) fails++;

        vkDestroyPipeline(ctx.dev, pipe, NULL);
        vkDestroyShaderModule(ctx.dev, sm, NULL);
        vkDestroyDescriptorPool(ctx.dev, dp, NULL);
        vkDestroyPipelineLayout(ctx.dev, pl, NULL);
        vkDestroyDescriptorSetLayout(ctx.dev, dsl, NULL);
        vkDestroyBuffer(ctx.dev, b0, NULL); vkFreeMemory(ctx.dev, m0, NULL);
        vkDestroyBuffer(ctx.dev, b2, NULL); vkFreeMemory(ctx.dev, m2, NULL);
        vkDestroyBuffer(ctx.dev, b3, NULL); vkFreeMemory(ctx.dev, m3, NULL);
    }

    m13_destroy(&ctx);
    return fails ? 1 : 0;
}
