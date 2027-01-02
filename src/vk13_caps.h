#ifndef VK13_CAPS_H
#define VK13_CAPS_H

#include <stdint.h>
#include <stdbool.h>
#include <vulkan/vulkan.h>

uint64_t m13_cmd_required_ext_bit(const char *name);
bool caps_dev_has_ext(VkDevice dev, uint64_t bit);

/* Unregister device on vkDestroyDevice; returns another live VkDevice (or VK_NULL_HANDLE)
 * and sets *outNoDevsLeft = true when no live devices remain. */
VkDevice caps_unregister_dev(VkDevice dev, bool *outNoDevsLeft);

VKAPI_ATTR void VKAPI_CALL m13_CmdSetLogicOpEXT(VkCommandBuffer cb, VkLogicOp logicOp);
VKAPI_ATTR void VKAPI_CALL m13_CmdSetPatchControlPointsEXT(VkCommandBuffer cb, uint32_t patchControlPoints);

VKAPI_ATTR VkResult VKAPI_CALL m13_EnumerateDeviceExtensionProperties(
    VkPhysicalDevice pd, const char *layer, uint32_t *pCount, VkExtensionProperties *pProps);
VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceProperties(
    VkPhysicalDevice pd, VkPhysicalDeviceProperties *p);
VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceProperties2(
    VkPhysicalDevice pd, VkPhysicalDeviceProperties2 *p);
VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFeatures(
    VkPhysicalDevice pd, VkPhysicalDeviceFeatures *pF);
VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFeatures2(
    VkPhysicalDevice pd, VkPhysicalDeviceFeatures2 *pF);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreateDevice(
    VkPhysicalDevice pd, const VkDeviceCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDevice *out);

#endif /* VK13_CAPS_H */
