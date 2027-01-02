#ifndef FMT_SUB_H
#define FMT_SUB_H

#include <vulkan/vulkan.h>

VkFormat m13_subst_vk_format(VkFormat f);

void fmt_init_dev_funcs(VkDevice dev);
void fmt_on_destroy_device(VkDevice dev);

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFormatProperties(
    VkPhysicalDevice pd, VkFormat format, VkFormatProperties *pProps);
VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFormatProperties2(
    VkPhysicalDevice pd, VkFormat format, VkFormatProperties2 *p);
VKAPI_ATTR VkResult VKAPI_CALL m13_GetPhysicalDeviceImageFormatProperties(
    VkPhysicalDevice pd, VkFormat format, VkImageType type, VkImageTiling tiling,
    VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties *pOut);
VKAPI_ATTR VkResult VKAPI_CALL m13_GetPhysicalDeviceImageFormatProperties2(
    VkPhysicalDevice pd, const VkPhysicalDeviceImageFormatInfo2 *pIn,
    VkImageFormatProperties2 *pOut);

VKAPI_ATTR void VKAPI_CALL m13_GetDeviceBufferMemoryRequirements(
    VkDevice dev, const VkDeviceBufferMemoryRequirements *pInfo, VkMemoryRequirements2 *pOut);
VKAPI_ATTR void VKAPI_CALL m13_GetDeviceImageMemoryRequirements(
    VkDevice dev, const VkDeviceImageMemoryRequirements *pInfo, VkMemoryRequirements2 *pOut);
VKAPI_ATTR void VKAPI_CALL m13_GetDeviceImageSparseMemoryRequirements(
    VkDevice dev, const VkDeviceImageMemoryRequirements *pInfo,
    uint32_t *pCount, VkSparseImageMemoryRequirements2 *pOut);

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateImage(
    VkDevice dev, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *out);
VKAPI_ATTR void VKAPI_CALL m13_DestroyImage(
    VkDevice dev, VkImage image, const VkAllocationCallbacks *a);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreateImageView(
    VkDevice dev, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *a, VkImageView *out);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreateRenderPass(
    VkDevice dev, const VkRenderPassCreateInfo *ci, const VkAllocationCallbacks *a, VkRenderPass *out);
VKAPI_ATTR VkResult VKAPI_CALL m13_CreateRenderPass2(
    VkDevice dev, const VkRenderPassCreateInfo2 *ci, const VkAllocationCallbacks *a, VkRenderPass *out);

#endif /* FMT_SUB_H */
