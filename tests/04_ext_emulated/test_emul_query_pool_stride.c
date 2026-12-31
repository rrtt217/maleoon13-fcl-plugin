/* Feature: vkGetQueryPoolResults stride/dataSize conformance fix | Activation: transparent in vkGetQueryPoolResults */
#include "../common/m13_test.h"
#include <inttypes.h>

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "emul_query_pool_stride", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (m13_init_dev(&ctx, NULL, 0, NULL, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreateQueryPool, vkCreateQueryPool);
    M13_DP(&ctx, PFN_vkDestroyQueryPool, vkDestroyQueryPool);
    M13_DP(&ctx, PFN_vkCmdResetQueryPool, vkCmdResetQueryPool);
    M13_DP(&ctx, PFN_vkCmdWriteTimestamp, vkCmdWriteTimestamp);
    M13_DP(&ctx, PFN_vkGetQueryPoolResults, vkGetQueryPoolResults);

    VkQueryPool qp = VK_NULL_HANDLE;
    VkResult r = vkCreateQueryPool(ctx.dev, &(VkQueryPoolCreateInfo){
        VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP, 4, 0
    }, NULL, &qp);
    if (r != VK_SUCCESS || !qp) {
        m13_fail(&ctx, "vkCreateQueryPool(TIMESTAMP)");
        return 3;
    }

    m13_begin_cb(&ctx);
    vkCmdResetQueryPool(ctx.cb, qp, 0, 4);
    vkCmdWriteTimestamp(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 0);
    vkCmdWriteTimestamp(ctx.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);
    vkCmdWriteTimestamp(ctx.cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, 2);
    vkCmdWriteTimestamp(ctx.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 3);
    if (m13_submit_wait(&ctx) != VK_SUCCESS) {
        m13_fail(&ctx, "submit/wait timestamp commands");
        return 4;
    }

    /* Baseline: standard packed read of all 4 64-bit timestamps */
    uint64_t base[4] = {0};
    r = vkGetQueryPoolResults(ctx.dev, qp, 0, 4, sizeof(base), base, sizeof(uint64_t),
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS) {
        printf("[FAIL] baseline vkGetQueryPoolResults r=%d\n", r);
        ctx.fails++;
    }
    printf("[query_stride] baseline ts=[%" PRIu64 ", %" PRIu64 ", %" PRIu64 ", %" PRIu64 "]\n",
           base[0], base[1], base[2], base[3]);

    /* Case 1: queryCount == 1, stride == 0, 64-bit (valid per VUID-vkGetQueryPoolResults-queryCount-09438) */
    uint64_t v64 = 0xdeadbeefcafebabeULL;
    r = vkGetQueryPoolResults(ctx.dev, qp, 1, 1, sizeof(v64), &v64, 0,
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS || v64 != base[1]) {
        printf("[FAIL] case1 (cnt=1 stride=0 64b): r=%d got=%" PRIu64 " expect=%" PRIu64 "\n", r, v64, base[1]);
        ctx.fails++;
    }

    /* Case 2: queryCount == 1, stride == 0, 32-bit (compare against standard stride=4 32-bit baseline) */
    uint32_t base32 = 0x12345678u;
    r = vkGetQueryPoolResults(ctx.dev, qp, 2, 1, sizeof(base32), &base32, sizeof(uint32_t), VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS) {
        printf("[FAIL] case2 baseline (cnt=1 stride=4 32b): r=%d\n", r);
        ctx.fails++;
    }
    uint32_t v32 = 0xdeadbeefu;
    r = vkGetQueryPoolResults(ctx.dev, qp, 2, 1, sizeof(v32), &v32, 0, VK_QUERY_RESULT_WAIT_BIT);
    uint32_t exp32 = (base[2] > UINT32_MAX) ? UINT32_MAX : (uint32_t)base[2];
    if (r != VK_SUCCESS || v32 != base32 || (v32 != exp32 && v32 != (uint32_t)base[2])) {
        printf("[FAIL] case2 (cnt=1 stride=0 32b): r=%d got=%u base32=%u exp32=%u\n", r, v32, base32, exp32);
        ctx.fails++;
    }

    /* Case 3: queryCount == 1, stride == 0, 64-bit + WITH_AVAILABILITY */
    uint64_t pair0[2] = { 0xdeadbeefULL, 0 };
    r = vkGetQueryPoolResults(ctx.dev, qp, 0, 1, sizeof(pair0), pair0, 0,
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS || pair0[0] != base[0] || pair0[1] == 0) {
        printf("[FAIL] case3 (cnt=1 stride=0 64b+avail): r=%d val=%" PRIu64 " avail=%" PRIu64 "\n",
               r, pair0[0], pair0[1]);
        ctx.fails++;
    }

    /* Case 4: queryCount == 1, 0 < stride < 16 (stride=8), 64-bit + WITH_AVAILABILITY */
    uint64_t pair1[2] = { 0xdeadbeefULL, 0 };
    r = vkGetQueryPoolResults(ctx.dev, qp, 3, 1, sizeof(pair1), pair1, 8,
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS || pair1[0] != base[3] || pair1[1] == 0) {
        printf("[FAIL] case4 (cnt=1 stride=8 64b+avail): r=%d val=%" PRIu64 " avail=%" PRIu64 "\n",
               r, pair1[0], pair1[1]);
        ctx.fails++;
    }

    /* Case 5: queryCount == 1, stride > dataSize (stride=64, dataSize=8) + guard canary */
    uint64_t guarded[2] = { 0, 0x55aa55aa55aa55aaULL };
    r = vkGetQueryPoolResults(ctx.dev, qp, 1, 1, sizeof(uint64_t), &guarded[0], 64,
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS || guarded[0] != base[1] || guarded[1] != 0x55aa55aa55aa55aaULL) {
        printf("[FAIL] case5 (cnt=1 stride=64 dataSize=8): r=%d v=%" PRIu64 " canary=0x%" PRIx64 "\n",
               r, guarded[0], guarded[1]);
        ctx.fails++;
    }

    /* Case 6: queryCount == 2, stride == 16, dataSize == 24 ((2-1)*16 + 8 < 2*16) + gap & tail canaries */
    const uint64_t kCanary = 0xa5a5a5a5a5a5a5a5ULL;
    uint64_t buf6[4] = { 0, kCanary, 0, kCanary };
    r = vkGetQueryPoolResults(ctx.dev, qp, 0, 2, 24, buf6, 16,
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r != VK_SUCCESS || buf6[0] != base[0] || buf6[2] != base[1] ||
        buf6[1] != kCanary || buf6[3] != kCanary) {
        printf("[FAIL] case6 (cnt=2 stride=16 dataSize=24): r=%d b=[%" PRIu64 ", 0x%" PRIx64 ", %" PRIu64 ", 0x%" PRIx64 "]\n",
               r, buf6[0], buf6[1], buf6[2], buf6[3]);
        ctx.fails++;
    }

    vkDestroyQueryPool(ctx.dev, qp, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] emul_query_pool_stride\n");
    return 0;
}
