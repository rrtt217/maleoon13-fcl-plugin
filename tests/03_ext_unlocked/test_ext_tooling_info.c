/* Extension: VK_EXT_tooling_info | Activation: unlocked + EXT->core alias */
#include "../common/m13_test.h"

int main(void) {
    M13Ctx ctx;
    if (m13_init_inst(&ctx, "ext_tooling", VK_API_VERSION_1_3, 0, NULL) != 0) return 1;
    if (!m13_has_ext(&ctx, "VK_EXT_tooling_info")) { m13_fail(&ctx, "ext missing"); return 1; }

    M13_IP(&ctx, PFN_vkGetPhysicalDeviceToolPropertiesEXT, vkGetPhysicalDeviceToolPropertiesEXT);
    uint32_t tc = 0;
    VkResult r1 = vkGetPhysicalDeviceToolPropertiesEXT(ctx.pd, &tc, NULL);
    VkResult r2 = VK_SUCCESS;
    if (r1 == VK_SUCCESS && tc > 0) {
        VkPhysicalDeviceToolPropertiesEXT *tools = (VkPhysicalDeviceToolPropertiesEXT *)calloc(tc, sizeof(*tools));
        for (uint32_t i = 0; i < tc; i++) tools[i].sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TOOL_PROPERTIES_EXT;
        r2 = vkGetPhysicalDeviceToolPropertiesEXT(ctx.pd, &tc, tools);
        free(tools);
    }
    printf("[tooling] count=%u r1=%d r2=%d\n", tc, r1, r2);
    if (r1 != VK_SUCCESS || r2 != VK_SUCCESS) m13_fail(&ctx, "tooling two-pass failed");

    m13_destroy(&ctx);
    if (ctx.fails) return 10;
    printf("[PASS] ext_tooling_info\n");
    return 0;
}
