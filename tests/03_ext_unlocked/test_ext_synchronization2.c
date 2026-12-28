/* Extension: VK_KHR_synchronization2 | Activation: vendor native + wrapper KHR->core alias (all 6 cmds) */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_sync2", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_KHR_synchronization2")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDeviceSynchronization2FeaturesKHR fSync2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fSync2 };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fSync2.synchronization2) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_KHR_synchronization2" };
    if (m13_init_dev(&ctx, &fSync2, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCmdPipelineBarrier2KHR, vkCmdPipelineBarrier2KHR);
    M13_DP(&ctx, PFN_vkCmdSetEvent2KHR, vkCmdSetEvent2KHR);
    M13_DP(&ctx, PFN_vkCmdResetEvent2KHR, vkCmdResetEvent2KHR);
    M13_DP(&ctx, PFN_vkCmdWaitEvents2KHR, vkCmdWaitEvents2KHR);
    M13_DP(&ctx, PFN_vkCmdWriteTimestamp2KHR, vkCmdWriteTimestamp2KHR);
    M13_DP(&ctx, PFN_vkQueueSubmit2KHR, vkQueueSubmit2KHR);
    M13_DP(&ctx, PFN_vkCmdCopyBuffer, vkCmdCopyBuffer);
    M13_DP(&ctx, PFN_vkCreateEvent, vkCreateEvent);
    M13_DP(&ctx, PFN_vkCreateQueryPool, vkCreateQueryPool);
    M13_DP(&ctx, PFN_vkGetQueryPoolResults, vkGetQueryPoolResults);
    M13_DP(&ctx, PFN_vkCmdResetQueryPool, vkCmdResetQueryPool);
    M13_DP(&ctx, PFN_vkEndCommandBuffer, vkEndCommandBuffer);
    M13_DP(&ctx, PFN_vkWaitForFences, vkWaitForFences);

    VkBuffer bA, bB; VkDeviceMemory mA, mB; uint32_t *pA, *pB;
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &bA, &mA, (void **)&pA);
    m13_mk_host_buf(&ctx, 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &bB, &mB, (void **)&pB);
    pA[0] = 0x12345678u; pB[0] = 0;

    VkEvent ev; vkCreateEvent(ctx.dev, &(VkEventCreateInfo){VK_STRUCTURE_TYPE_EVENT_CREATE_INFO}, NULL, &ev);
    VkQueryPool qp; vkCreateQueryPool(ctx.dev, &(VkQueryPoolCreateInfo){VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP, 2}, NULL, &qp);

    m13_begin_cb(&ctx);
    vkCmdResetQueryPool(ctx.cb, qp, 0, 2);
    vkCmdWriteTimestamp2KHR(ctx.cb, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, qp, 0);
    VkMemoryBarrier2 mb2 = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, NULL, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT };
    VkDependencyInfo dep = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO, NULL, 0, 1, &mb2 };
    vkCmdPipelineBarrier2KHR(ctx.cb, &dep);
    vkCmdSetEvent2KHR(ctx.cb, ev, &dep);
    vkCmdWaitEvents2KHR(ctx.cb, 1, &ev, &dep);
    vkCmdResetEvent2KHR(ctx.cb, ev, VK_PIPELINE_STAGE_2_TRANSFER_BIT);
    VkBufferCopy bc = { 0, 0, 64 };
    vkCmdCopyBuffer(ctx.cb, bA, bB, 1, &bc);
    vkCmdWriteTimestamp2KHR(ctx.cb, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, qp, 1);
    vkEndCommandBuffer(ctx.cb);

    VkCommandBufferSubmitInfo cbsi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, NULL, ctx.cb, 0 };
    VkSubmitInfo2 si2 = { VK_STRUCTURE_TYPE_SUBMIT_INFO_2, NULL, 0, 0, NULL, 1, &cbsi };
    if (vkQueueSubmit2KHR(ctx.q, 1, &si2, ctx.fence) != VK_SUCCESS ||
        vkWaitForFences(ctx.dev, 1, &ctx.fence, VK_TRUE, 5000000000ULL) != VK_SUCCESS) {
        m13_fail(&ctx, "QueueSubmit2KHR");
    }
    uint64_t ts[2] = { 0, 0 };
    if (vkGetQueryPoolResults(ctx.dev, qp, 0, 2, sizeof(ts), ts, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) != VK_SUCCESS) {
        m13_fail(&ctx, "WriteTimestamp2KHR query");
    }
    if (pB[0] != 0x12345678u) m13_fail(&ctx, "copy data mismatch");
    printf("[sync2] data=0x%x ts=(%llu,%llu)\n", pB[0], (unsigned long long)ts[0], (unsigned long long)ts[1]);

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_synchronization2 (all 6 cmds)\n");
    return 0;
}
