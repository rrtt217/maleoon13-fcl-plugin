/* Extension: VK_EXT_private_data | Activation: unlocked + EXT->core alias */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_privdata", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_private_data")) { m13_fail(&ctx, "ext missing"); return 1; }

    VkPhysicalDevicePrivateDataFeatures fPD = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIVATE_DATA_FEATURES };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fPD };
    ctx.vkGetPhysicalDeviceFeatures2(ctx.pd, &f2);
    if (!fPD.privateData) { m13_fail(&ctx, "feature missing"); return 1; }

    const char *exts[] = { "VK_EXT_private_data" };
    if (m13_init_dev(&ctx, &fPD, 1, exts, NULL) != 0) return 2;

    M13_DP(&ctx, PFN_vkCreatePrivateDataSlotEXT, vkCreatePrivateDataSlotEXT);
    M13_DP(&ctx, PFN_vkDestroyPrivateDataSlotEXT, vkDestroyPrivateDataSlotEXT);
    M13_DP(&ctx, PFN_vkSetPrivateDataEXT, vkSetPrivateDataEXT);
    M13_DP(&ctx, PFN_vkGetPrivateDataEXT, vkGetPrivateDataEXT);
    M13_DP(&ctx, PFN_vkCreateBuffer, vkCreateBuffer);
    M13_DP(&ctx, PFN_vkDestroyBuffer, vkDestroyBuffer);
    M13_DP(&ctx, PFN_vkCreateImage, vkCreateImage);
    M13_DP(&ctx, PFN_vkDestroyImage, vkDestroyImage);

    VkPrivateDataSlot s1, s2;
    vkCreatePrivateDataSlotEXT(ctx.dev, &(VkPrivateDataSlotCreateInfo){VK_STRUCTURE_TYPE_PRIVATE_DATA_SLOT_CREATE_INFO}, NULL, &s1);
    vkCreatePrivateDataSlotEXT(ctx.dev, &(VkPrivateDataSlotCreateInfo){VK_STRUCTURE_TYPE_PRIVATE_DATA_SLOT_CREATE_INFO}, NULL, &s2);
    VkBuffer tb; vkCreateBuffer(ctx.dev, &(VkBufferCreateInfo){VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT}, NULL, &tb);
    VkImage ti; vkCreateImage(ctx.dev, &(VkImageCreateInfo){VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, {4,4,1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT}, NULL, &ti);

    vkSetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_DEVICE, (uint64_t)(uintptr_t)ctx.dev, s1, 0xCAFEBABE12345678ULL);
    vkSetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)tb, s1, 0x1111ULL);
    vkSetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)tb, s1, 0x2222ULL);
    vkSetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)tb, s2, 0x3333ULL);
    vkSetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)ti, s1, 0x4444ULL);
    vkSetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)(uintptr_t)ctx.cb, s1, 0x5555ULL);

    uint64_t vd=0, vb1=0, vb2=0, vi=0, vc=0;
    vkGetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_DEVICE, (uint64_t)(uintptr_t)ctx.dev, s1, &vd);
    vkGetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)tb, s1, &vb1);
    vkGetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_BUFFER, (uint64_t)(uintptr_t)tb, s2, &vb2);
    vkGetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)ti, s1, &vi);
    vkGetPrivateDataEXT(ctx.dev, VK_OBJECT_TYPE_COMMAND_BUFFER, (uint64_t)(uintptr_t)ctx.cb, s1, &vc);
    if (vd != 0xCAFEBABE12345678ULL || vb1 != 0x2222ULL || vb2 != 0x3333ULL || vi != 0x4444ULL || vc != 0x5555ULL) {
        m13_fail(&ctx, "privateData mismatch");
    }
    vkDestroyImage(ctx.dev, ti, NULL); vkDestroyBuffer(ctx.dev, tb, NULL);
    vkDestroyPrivateDataSlotEXT(ctx.dev, s1, NULL); vkDestroyPrivateDataSlotEXT(ctx.dev, s2, NULL);
    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_private_data (dev/buf/img/cb + multi-slot + overwrite)\n");
    return 0;
}
