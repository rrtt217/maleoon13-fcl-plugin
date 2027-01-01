/* Workaround: Bug 2 (GS indirect quadratic stride + 128 MB/draw VA/RAM exhaustion) | Activation: transparent in vkCmdDraw[Indexed]Indirect */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_gs_indirect", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;

    VkPhysicalDeviceFeatures avail = {0};
    ctx.vkGetPhysicalDeviceFeatures(ctx.pd, &avail);
    if (!avail.geometryShader || !avail.multiDrawIndirect) {
        m13_fail(&ctx, "geometryShader or multiDrawIndirect unavailable");
        return 1;
    }
    VkPhysicalDeviceFeatures req = {0};
    req.geometryShader = VK_TRUE;
    req.multiDrawIndirect = VK_TRUE;
    if (m13_init_dev(&ctx, NULL, 0, NULL, &req) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateRenderPass, vkCreateRenderPass);
    M13_DP(&ctx, PFN_vkDestroyRenderPass, vkDestroyRenderPass);
    M13_DP(&ctx, PFN_vkCreateFramebuffer, vkCreateFramebuffer);
    M13_DP(&ctx, PFN_vkDestroyFramebuffer, vkDestroyFramebuffer);
    M13_DP(&ctx, PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    M13_DP(&ctx, PFN_vkDestroyPipelineLayout, vkDestroyPipelineLayout);
    M13_DP(&ctx, PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    M13_DP(&ctx, PFN_vkDestroyPipeline, vkDestroyPipeline);
    M13_DP(&ctx, PFN_vkDestroyShaderModule, vkDestroyShaderModule);
    M13_DP(&ctx, PFN_vkCmdBeginRenderPass, vkCmdBeginRenderPass);
    M13_DP(&ctx, PFN_vkCmdEndRenderPass, vkCmdEndRenderPass);
    M13_DP(&ctx, PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    M13_DP(&ctx, PFN_vkCmdBindIndexBuffer, vkCmdBindIndexBuffer);
    M13_DP(&ctx, PFN_vkCmdPushConstants, vkCmdPushConstants);
    M13_DP(&ctx, PFN_vkCmdDrawIndirect, vkCmdDrawIndirect);
    M13_DP(&ctx, PFN_vkCmdDrawIndexedIndirect, vkCmdDrawIndexedIndirect);
    M13_DP(&ctx, PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    M13_DP(&ctx, PFN_vkCmdCopyBuffer, vkCmdCopyBuffer);
    M13_DP(&ctx, PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    M13_DP(&ctx, PFN_vkCreateBuffer, vkCreateBuffer);
    M13_DP(&ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(&ctx, PFN_vkGetBufferMemoryRequirements, vkGetBufferMemoryRequirements);
    M13_DP(&ctx, PFN_vkAllocateMemory, vkAllocateMemory);
    M13_DP(&ctx, PFN_vkFreeMemory, vkFreeMemory);
    M13_DP(&ctx, PFN_vkBindBufferMemory, vkBindBufferMemory);
    M13_DP(&ctx, PFN_vkMapMemory, vkMapMemory);
    M13_DP(&ctx, PFN_vkUnmapMemory, vkUnmapMemory);
    M13_DP(&ctx, PFN_vkResetFences, vkResetFences);
    M13_DP(&ctx, PFN_vkWaitForFences, vkWaitForFences);
    M13_DP(&ctx, PFN_vkResetCommandBuffer, vkResetCommandBuffer);
    M13_DP(&ctx, PFN_vkBeginCommandBuffer, vkBeginCommandBuffer);
    M13_DP(&ctx, PFN_vkEndCommandBuffer, vkEndCommandBuffer);
    M13_DP(&ctx, PFN_vkQueueSubmit, vkQueueSubmit);

    const uint32_t W = 16, H = 16;
    VkImage img; VkDeviceMemory im; VkImageView iv;
    if (m13_mk_img(&ctx, VK_FORMAT_R8G8B8A8_UNORM, W, H, VK_SAMPLE_COUNT_1_BIT, 1,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, &img, &im, &iv) != 0) return 3;
    VkBuffer rb; VkDeviceMemory rbm; uint8_t *px = NULL;
    if (m13_mk_host_buf(&ctx, W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rbm, (void **)&px) != 0) return 3;

    VkBuffer idxBuf; VkDeviceMemory idxM; uint32_t *idxP = NULL;
    if (m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &idxBuf, &idxM, (void **)&idxP) != 0) return 3;
    idxP[0] = 0; idxP[1] = 1; idxP[2] = 2;

    /* Tight indirect buffer (64 slots * 20 bytes = 1280 bytes) — quadratic bug would read byte 40320 (OOB/reset!) */
    VkBuffer indBuf; VkDeviceMemory indM; uint8_t *indP = NULL;
    if (m13_mk_host_buf(&ctx, 64 * 20, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, &indBuf, &indM, (void **)&indP) != 0) return 3;

    VkAttachmentDescription att = {
        0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT,
        VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
    };
    VkAttachmentReference cRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, &cRef };
    VkRenderPass rp;
    vkCreateRenderPass(ctx.dev, &(VkRenderPassCreateInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, &att, 1, &sp
    }, NULL, &rp);
    VkFramebuffer fb;
    vkCreateFramebuffer(ctx.dev, &(VkFramebufferCreateInfo){
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp, 1, &iv, W, H, 1
    }, NULL, &fb);

    VkShaderModule smV = m13_load_sm(&ctx, "tri.spv");
    VkShaderModule smG = m13_load_sm(&ctx, "gs_tri.spv");
    VkShaderModule smF = m13_load_sm(&ctx, "color_pc.spv");
    VkPushConstantRange pcr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20 };
    VkPipelineLayout pl;
    vkCreatePipelineLayout(ctx.dev, &(VkPipelineLayoutCreateInfo){
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 0, NULL, 1, &pcr
    }, NULL, &pl);
    VkPipelineShaderStageCreateInfo stages[3] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, smV, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_GEOMETRY_BIT, smG, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, smF, "main" },
    };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp0 = { 0, 0, (float)W, (float)H, 0, 1 };
    VkRect2D sc0 = { {0,0}, {W,H} };
    VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &vp0, 1, &sc0 };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState cba = {
        VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
        VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0xF
    };
    VkPipelineColorBlendStateCreateInfo cbs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, 0, 0, 1, &cba };
    VkGraphicsPipelineCreateInfo gci = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 3, stages, &vi, &ia, NULL, &vps, &rs, &ms, NULL, &cbs, NULL, pl, rp, 0, 0, -1
    };
    VkPipeline pipe = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(ctx.dev, VK_NULL_HANDLE, 1, &gci, NULL, &pipe) != VK_SUCCESS) {
        m13_fail(&ctx, "create GS pipeline");
        return 4;
    }

    VkClearValue cv = {{{ 0.0f, 0.0f, 0.0f, 0.0f }}};
    VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, {0,0,0}, {W,H,1} };
    float pc16[5] = { 16.0f / 255.0f, 0.0f, 0.0f, 1.0f, 0.0f };
    float pc8[5]  = { 8.0f / 255.0f,  0.0f, 0.0f, 1.0f, 0.0f };

    /* Case 1: vkCmdDrawIndirect with 4 valid draws in slots 0..3 (vendor bug skipped slot 2 -> R=48) */
    memset(indP, 0, 64 * 20);
    VkDrawIndirectCommand *dc = (VkDrawIndirectCommand *)indP;
    for (int i = 0; i < 4; i++) { dc[i] = (VkDrawIndirectCommand){ 3, 1, 0, 0 }; }
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc16);
    vkCmdDrawIndirect(ctx.cb, indBuf, 0, 4, sizeof(VkDrawIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    VkResult r = m13_submit_wait(&ctx);
    uint8_t r1 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case1: DrawIndirect dc=4] r=%d R=%u expect 64\n", r, r1);
    if (r != VK_SUCCESS || r1 != 64) m13_fail(&ctx, "case1 DrawIndirect dc=4");

    /* Case 2: vkCmdDrawIndexedIndirect with 4 valid draws in slots 0..3 */
    memset(indP, 0, 64 * 20);
    VkDrawIndexedIndirectCommand *dic = (VkDrawIndexedIndirectCommand *)indP;
    for (int i = 0; i < 4; i++) { dic[i] = (VkDrawIndexedIndirectCommand){ 3, 1, 0, 0, 0 }; }
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindIndexBuffer(ctx.cb, idxBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc16);
    vkCmdDrawIndexedIndirect(ctx.cb, indBuf, 0, 4, sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    r = m13_submit_wait(&ctx);
    uint8_t r2 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case2: DrawIndexedIndirect dc=4] r=%d R=%u expect 64\n", r, r2);
    if (r != VK_SUCCESS || r2 != 64) m13_fail(&ctx, "case2 DrawIndexedIndirect dc=4");

    /* Case 3: Stress tight 64-slot buffer (16 active draws scattered across slots 0..63, no OOB/reset) */
    memset(indP, 0, 64 * 20);
    for (int i = 0; i < 64; i += 4) { dic[i] = (VkDrawIndexedIndirectCommand){ 3, 1, 0, 0, 0 }; }
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindIndexBuffer(ctx.cb, idxBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc8);
    vkCmdDrawIndexedIndirect(ctx.cb, indBuf, 0, 64, sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    r = m13_submit_wait(&ctx);
    uint8_t r3 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case3: DrawIndexedIndirect dc=64 tight] r=%d R=%u expect 128\n", r, r3);
    if (r != VK_SUCCESS || r3 != 128) m13_fail(&ctx, "case3 DrawIndexedIndirect dc=64");

    /* Case 4: 2000 GS indirect draws in ONE CB (without direct conversion, hits 512 GB VA OOM at ~1339 draws!) */
    VkBuffer bigIndBuf; VkDeviceMemory bigIndM; VkDrawIndexedIndirectCommand *bigDic = NULL;
    if (m13_mk_host_buf(&ctx, 2000 * sizeof(VkDrawIndexedIndirectCommand), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                        &bigIndBuf, &bigIndM, (void **)&bigDic) != 0) return 3;
    for (int i = 0; i < 2000; i++) {
        bigDic[i] = (VkDrawIndexedIndirectCommand){ 3, 1, 0, 0, 0 };
    }
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindIndexBuffer(ctx.cb, idxBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc8);
    vkCmdDrawIndexedIndirect(ctx.cb, bigIndBuf, 0, 2000, sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    VkResult end4 = vkEndCommandBuffer(ctx.cb);
    VkResult r4 = end4;
    if (end4 == VK_SUCCESS) {
        r4 = vkQueueSubmit(ctx.q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &ctx.cb}, ctx.fence);
        if (r4 == VK_SUCCESS) r4 = vkWaitForFences(ctx.dev, 1, &ctx.fence, VK_TRUE, 10000000000ULL);
    }
    uint8_t px4 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case4: 2000 draws in 1 CB] end=%d r=%d R=%u expect 255\n", end4, r4, px4);
    if (end4 != VK_SUCCESS || r4 != VK_SUCCESS || px4 != 255) m13_fail(&ctx, "case4 2000 draws OOM/readback");
    vkDestroyBuffer(ctx.dev, bigIndBuf, NULL);
    vkFreeMemory(ctx.dev, bigIndM, NULL);

    /* Case 5: DEVICE_LOCAL indirect buffer populated via vkCmdCopyBuffer from host-mapped staging */
    VkBuffer stgBuf; VkDeviceMemory stgM; VkDrawIndexedIndirectCommand *stgP = NULL;
    if (m13_mk_host_buf(&ctx, 16 * sizeof(VkDrawIndexedIndirectCommand), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        &stgBuf, &stgM, (void **)&stgP) != 0) return 3;
    memset(stgP, 0, 16 * sizeof(VkDrawIndexedIndirectCommand));
    for (int i = 0; i < 16; i += 2) { stgP[i] = (VkDrawIndexedIndirectCommand){ 3, 1, 0, 0, 0 }; }
    VkBuffer devIndBuf = VK_NULL_HANDLE; VkDeviceMemory devIndM = VK_NULL_HANDLE;
    if (vkCreateBuffer(ctx.dev, &(VkBufferCreateInfo){
            VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 16 * sizeof(VkDrawIndexedIndirectCommand),
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
        }, NULL, &devIndBuf) != VK_SUCCESS) return 3;
    VkMemoryRequirements dmr; vkGetBufferMemoryRequirements(ctx.dev, devIndBuf, &dmr);
    int dmt = m13_pick_mem(&ctx, dmr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (dmt < 0 || vkAllocateMemory(ctx.dev, &(VkMemoryAllocateInfo){
            VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, dmr.size, (uint32_t)dmt
        }, NULL, &devIndM) != VK_SUCCESS) return 3;
    vkBindBufferMemory(ctx.dev, devIndBuf, devIndM, 0);
    m13_begin_cb(&ctx);
    VkBufferCopy cpReg = { 0, 0, 16 * sizeof(VkDrawIndexedIndirectCommand) };
    vkCmdCopyBuffer(ctx.cb, stgBuf, devIndBuf, 1, &cpReg);
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT };
    vkCmdPipelineBarrier(ctx.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindIndexBuffer(ctx.cb, idxBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc8);
    vkCmdDrawIndexedIndirect(ctx.cb, devIndBuf, 0, 16, sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    r = m13_submit_wait(&ctx);
    uint8_t r5 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case5: DEVICE_LOCAL CopyBuffer dc=16] r=%d R=%u expect 64\n", r, r5);
    if (r != VK_SUCCESS || r5 != 64) m13_fail(&ctx, "case5 DEVICE_LOCAL CopyBuffer");
    vkDestroyBuffer(ctx.dev, devIndBuf, NULL);
    vkFreeMemory(ctx.dev, devIndM, NULL);
    vkDestroyBuffer(ctx.dev, stgBuf, NULL);
    vkFreeMemory(ctx.dev, stgM, NULL);

    /* Case 6: Map -> write -> unmap HOST_VISIBLE indirect buffer */
    VkBuffer unmBuf; VkDeviceMemory unmM; VkDrawIndexedIndirectCommand *unmP = NULL;
    if (m13_mk_host_buf(&ctx, 8 * sizeof(VkDrawIndexedIndirectCommand), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                        &unmBuf, &unmM, (void **)&unmP) != 0) return 3;
    memset(unmP, 0, 8 * sizeof(VkDrawIndexedIndirectCommand));
    for (int i = 0; i < 8; i += 2) { unmP[i] = (VkDrawIndexedIndirectCommand){ 3, 1, 0, 0, 0 }; }
    vkUnmapMemory(ctx.dev, unmM);
    m13_begin_cb(&ctx);
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindIndexBuffer(ctx.cb, idxBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc16);
    vkCmdDrawIndexedIndirect(ctx.cb, unmBuf, 0, 8, sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    r = m13_submit_wait(&ctx);
    uint8_t r6 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case6: map-write-unmap dc=8] r=%d R=%u expect 64\n", r, r6);
    if (r != VK_SUCCESS || r6 != 64) m13_fail(&ctx, "case6 map-write-unmap");
    vkDestroyBuffer(ctx.dev, unmBuf, NULL);
    vkFreeMemory(ctx.dev, unmM, NULL);

    /* Case 7: SIMULTANEOUS_USE_BIT CB exercises Bug 2 split fallback (must NOT bake direct draws) */
    memset(indP, 0, 64 * 20);
    for (int i = 0; i < 4; i++) { dic[i] = (VkDrawIndexedIndirectCommand){ 3, 1, 0, 0, 0 }; }
    vkResetFences(ctx.dev, 1, &ctx.fence);
    vkResetCommandBuffer(ctx.cb, 0);
    vkBeginCommandBuffer(ctx.cb, &(VkCommandBufferBeginInfo){
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT
    });
    vkCmdBeginRenderPass(ctx.cb, &(VkRenderPassBeginInfo){
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp, fb, {{0,0},{W,H}}, 1, &cv
    }, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(ctx.cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindIndexBuffer(ctx.cb, idxBuf, 0, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(ctx.cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 20, pc16);
    vkCmdDrawIndexedIndirect(ctx.cb, indBuf, 0, 4, sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndRenderPass(ctx.cb);
    vkCmdCopyImageToBuffer(ctx.cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    r = m13_submit_wait(&ctx);
    uint8_t r7 = px[(8 * W + 8) * 4];
    printf("[gs_indirect case7: SIMULTANEOUS_USE fallback dc=4] r=%d R=%u expect 64\n", r, r7);
    if (r != VK_SUCCESS || r7 != 64) m13_fail(&ctx, "case7 SIMULTANEOUS_USE fallback");

    vkDestroyPipeline(ctx.dev, pipe, NULL);
    vkDestroyPipelineLayout(ctx.dev, pl, NULL);
    vkDestroyShaderModule(ctx.dev, smV, NULL);
    vkDestroyShaderModule(ctx.dev, smG, NULL);
    vkDestroyShaderModule(ctx.dev, smF, NULL);
    vkDestroyFramebuffer(ctx.dev, fb, NULL);
    vkDestroyRenderPass(ctx.dev, rp, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_gs_indirect\n");
    return 0;
}
