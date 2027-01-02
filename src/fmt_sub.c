#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <pthread.h>
#include <vulkan/vulkan.h>

#include "m13_common.h"
#include "fmt_sub.h"
#include "hvgr_workarounds.h"

/* =========================================================================
 * Transparent SNORM render-target -> FP16 substitution, FormatProperties3
 * missing bit completion, and Maintenance4 DeviceMemoryRequirements parity.
 * ========================================================================= */

static PFN_vkCreateImage real_CreateImage;
static PFN_vkDestroyImage real_DestroyImage;
static PFN_vkCreateImageView real_CreateImageView;
static PFN_vkCreateRenderPass real_CreateRenderPass;
static PFN_vkCreateRenderPass2 real_CreateRenderPass2;
static PFN_vkGetDeviceBufferMemoryRequirements real_GetDeviceBufferMemoryRequirements;
static PFN_vkGetDeviceImageMemoryRequirements real_GetDeviceImageMemoryRequirements;
static PFN_vkGetDeviceImageSparseMemoryRequirements real_GetDeviceImageSparseMemoryRequirements;

void fmt_init_dev_funcs(VkDevice dev) {
    if (!dev || real_CreateImage) return;
    real_CreateImage = (PFN_vkCreateImage)m13_real_dev_proc(dev, "vkCreateImage");
    real_DestroyImage = (PFN_vkDestroyImage)m13_real_dev_proc(dev, "vkDestroyImage");
    real_CreateImageView = (PFN_vkCreateImageView)m13_real_dev_proc(dev, "vkCreateImageView");
    real_CreateRenderPass = (PFN_vkCreateRenderPass)m13_real_dev_proc(dev, "vkCreateRenderPass");
    real_CreateRenderPass2 = (PFN_vkCreateRenderPass2)m13_real_dev_proc(dev, "vkCreateRenderPass2");
    real_GetDeviceBufferMemoryRequirements = (PFN_vkGetDeviceBufferMemoryRequirements)m13_real_dev_proc(dev, "vkGetDeviceBufferMemoryRequirements");
    if (!real_GetDeviceBufferMemoryRequirements)
        real_GetDeviceBufferMemoryRequirements = (PFN_vkGetDeviceBufferMemoryRequirements)m13_real_dev_proc(dev, "vkGetDeviceBufferMemoryRequirementsKHR");
    real_GetDeviceImageMemoryRequirements = (PFN_vkGetDeviceImageMemoryRequirements)m13_real_dev_proc(dev, "vkGetDeviceImageMemoryRequirements");
    if (!real_GetDeviceImageMemoryRequirements)
        real_GetDeviceImageMemoryRequirements = (PFN_vkGetDeviceImageMemoryRequirements)m13_real_dev_proc(dev, "vkGetDeviceImageMemoryRequirementsKHR");
    real_GetDeviceImageSparseMemoryRequirements = (PFN_vkGetDeviceImageSparseMemoryRequirements)m13_real_dev_proc(dev, "vkGetDeviceImageSparseMemoryRequirements");
    if (!real_GetDeviceImageSparseMemoryRequirements)
        real_GetDeviceImageSparseMemoryRequirements = (PFN_vkGetDeviceImageSparseMemoryRequirements)m13_real_dev_proc(dev, "vkGetDeviceImageSparseMemoryRequirementsKHR");
}

static int g_noSnormSub = -1;

VkFormat m13_subst_vk_format(VkFormat f) {
    int off = __atomic_load_n(&g_noSnormSub, __ATOMIC_RELAXED);
    if (off < 0) {
        const char *e = getenv("M13_NO_SNORM_SUB");
        off = (e && e[0] == '1') ? 1 : 0;
        __atomic_store_n(&g_noSnormSub, off, __ATOMIC_RELAXED);
    }
    if (off) return f;
    switch (f) {
        case VK_FORMAT_R8_SNORM:
        case VK_FORMAT_R16_SNORM: return VK_FORMAT_R16_SFLOAT;
        case VK_FORMAT_R8G8_SNORM:
        case VK_FORMAT_R16G16_SNORM: return VK_FORMAT_R16G16_SFLOAT;
        case VK_FORMAT_R8G8B8_SNORM: return VK_FORMAT_R16G16B16_SFLOAT;
        case VK_FORMAT_R8G8B8A8_SNORM:
        case VK_FORMAT_R16G16B16A16_SNORM: return VK_FORMAT_R16G16B16A16_SFLOAT;
        default: return f;
    }
}

typedef struct SubImageNode {
    VkDevice dev;
    VkImage img;
    struct SubImageNode *next;
} SubImageNode;

static SubImageNode *g_subImages[M13_BUCKETS] = {0};
static volatile uint32_t g_subImageCount = 0;
static pthread_mutex_t g_fmtLock = PTHREAD_MUTEX_INITIALIZER;

static void add_sub_image(VkDevice dev, VkImage img) {
    SubImageNode *n = (SubImageNode *)malloc(sizeof(SubImageNode));
    if (!n) return;
    n->dev = dev;
    n->img = img;
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_fmtLock);
    n->next = g_subImages[b];
    g_subImages[b] = n;
    __atomic_add_fetch(&g_subImageCount, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_fmtLock);
}

static bool is_sub_image(VkImage img) {
    if (__atomic_load_n(&g_subImageCount, __ATOMIC_ACQUIRE) == 0) return false;
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_fmtLock);
    bool found = false;
    for (SubImageNode *n = g_subImages[b]; n; n = n->next) {
        if (n->img == img) { found = true; break; }
    }
    pthread_mutex_unlock(&g_fmtLock);
    return found;
}

static void del_sub_image(VkImage img) {
    if (__atomic_load_n(&g_subImageCount, __ATOMIC_ACQUIRE) == 0) return;
    uint32_t b = m13_bucket((uint64_t)(uintptr_t)img);
    pthread_mutex_lock(&g_fmtLock);
    SubImageNode **pp = &g_subImages[b];
    while (*pp) {
        if ((*pp)->img == img) {
            SubImageNode *t = *pp; *pp = t->next; free(t);
            __atomic_sub_fetch(&g_subImageCount, 1, __ATOMIC_RELEASE);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_fmtLock);
}

void fmt_on_destroy_device(VkDevice dev) {
    if (__atomic_load_n(&g_subImageCount, __ATOMIC_ACQUIRE) == 0) return;
    pthread_mutex_lock(&g_fmtLock);
    for (uint32_t b = 0; b < M13_BUCKETS; b++) {
        SubImageNode **pp = &g_subImages[b];
        while (*pp) {
            if ((*pp)->dev == dev) {
                SubImageNode *t = *pp; *pp = t->next; free(t);
                __atomic_sub_fetch(&g_subImageCount, 1, __ATOMIC_RELEASE);
            } else {
                pp = &(*pp)->next;
            }
        }
    }
    pthread_mutex_unlock(&g_fmtLock);
}

static bool m13_is_extended_storage_format(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SNORM:
        case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R8G8B8A8_SINT:
        case VK_FORMAT_R32_UINT:
        case VK_FORMAT_R32_SINT:
        case VK_FORMAT_R32_SFLOAT:
        case VK_FORMAT_R32G32_UINT:
        case VK_FORMAT_R32G32_SINT:
        case VK_FORMAT_R32G32_SFLOAT:
        case VK_FORMAT_R32G32B32A32_UINT:
        case VK_FORMAT_R32G32B32A32_SINT:
        case VK_FORMAT_R32G32B32A32_SFLOAT:
        case VK_FORMAT_R16G16B16A16_UINT:
        case VK_FORMAT_R16G16B16A16_SINT:
        case VK_FORMAT_R16G16B16A16_SFLOAT:
        case VK_FORMAT_R16G16_SFLOAT:
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
        case VK_FORMAT_R16_SFLOAT:
        case VK_FORMAT_R16G16B16A16_UNORM:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R16G16B16A16_SNORM:
        case VK_FORMAT_R16G16_SNORM:
        case VK_FORMAT_R8G8_SNORM:
        case VK_FORMAT_R16_SNORM:
        case VK_FORMAT_R8_SNORM:
        case VK_FORMAT_R16G16_SINT:
        case VK_FORMAT_R8G8_SINT:
        case VK_FORMAT_R16_SINT:
        case VK_FORMAT_R8_SINT:
        case VK_FORMAT_A2B10G10R10_UINT_PACK32:
        case VK_FORMAT_R16G16_UINT:
        case VK_FORMAT_R8G8_UINT:
        case VK_FORMAT_R16_UINT:
        case VK_FORMAT_R8_UINT:
            return true;
        default:
            return false;
    }
}

static bool m13_is_depth_format(VkFormat format) {
    switch (format) {
        case VK_FORMAT_D16_UNORM:
        case VK_FORMAT_X8_D24_UNORM_PACK32:
        case VK_FORMAT_D32_SFLOAT:
        case VK_FORMAT_D16_UNORM_S8_UINT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return true;
        default:
            return false;
    }
}

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFormatProperties(
    VkPhysicalDevice pd, VkFormat format, VkFormatProperties *pProps) {
    PFN_vkGetPhysicalDeviceFormatProperties fn =
        (PFN_vkGetPhysicalDeviceFormatProperties)m13_real_inst_proc("vkGetPhysicalDeviceFormatProperties");
    fn(pd, m13_subst_vk_format(format), pProps);
}

VKAPI_ATTR void VKAPI_CALL m13_GetPhysicalDeviceFormatProperties2(
    VkPhysicalDevice pd, VkFormat format, VkFormatProperties2 *p) {
    PFN_vkGetPhysicalDeviceFormatProperties2 fn =
        (PFN_vkGetPhysicalDeviceFormatProperties2)m13_real_inst_proc("vkGetPhysicalDeviceFormatProperties2");
    VkFormat qf = m13_subst_vk_format(format);
    if (fn) fn(pd, qf, p);
    else m13_GetPhysicalDeviceFormatProperties(pd, format, &p->formatProperties);
    if (!p) return;
    /* Vendor sets STORAGE_READ/WRITE_WITHOUT_FORMAT on optimal/buffer but omits them on linearTilingFeatures
     * (even though shaderStorageImageRead/WriteWithoutFormat are both VK_TRUE), and omits
     * SAMPLED_IMAGE_DEPTH_COMPARISON_BIT on several sampled depth formats. */
    for (VkBaseOutStructure *b = (VkBaseOutStructure *)p->pNext; b; b = b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3) {
            VkFormatProperties3 *fp3 = (VkFormatProperties3 *)b;
            if (m13_is_extended_storage_format(format)) {
                const VkFormatFeatureFlags2 rwBits =
                    VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT |
                    VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
                if (fp3->linearTilingFeatures & VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT)
                    fp3->linearTilingFeatures |= rwBits;
                if (fp3->optimalTilingFeatures & VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT)
                    fp3->optimalTilingFeatures |= rwBits;
            }
            if (m13_is_depth_format(format)) {
                if (fp3->linearTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT)
                    fp3->linearTilingFeatures |= VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
                if (fp3->optimalTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT)
                    fp3->optimalTilingFeatures |= VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
            }
        }
    }
}

VKAPI_ATTR VkResult VKAPI_CALL m13_GetPhysicalDeviceImageFormatProperties(
    VkPhysicalDevice pd, VkFormat format, VkImageType type, VkImageTiling tiling,
    VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties *pOut) {
    PFN_vkGetPhysicalDeviceImageFormatProperties fn =
        (PFN_vkGetPhysicalDeviceImageFormatProperties)m13_real_inst_proc("vkGetPhysicalDeviceImageFormatProperties");
    VkFormat qf = (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ? m13_subst_vk_format(format) : format;
    return fn(pd, qf, type, tiling, usage, flags, pOut);
}

VKAPI_ATTR VkResult VKAPI_CALL m13_GetPhysicalDeviceImageFormatProperties2(
    VkPhysicalDevice pd, const VkPhysicalDeviceImageFormatInfo2 *pIn,
    VkImageFormatProperties2 *pOut) {
    PFN_vkGetPhysicalDeviceImageFormatProperties2 fn =
        (PFN_vkGetPhysicalDeviceImageFormatProperties2)m13_real_inst_proc("vkGetPhysicalDeviceImageFormatProperties2");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkPhysicalDeviceImageFormatInfo2 localIn = *pIn;
    if (pIn->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) {
        localIn.format = m13_subst_vk_format(pIn->format);
    }
    VkImageFormatProperties2 localOut = *pOut;
    void *savedNext = pOut->pNext;
    localOut.pNext = savedNext;
    VkResult r = fn(pd, &localIn, &localOut);
    *pOut = localOut;
    pOut->pNext = savedNext;
    return r;
}

static size_t known_img_pnext_size(VkStructureType st) {
    switch (st) {
        case VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO: return sizeof(VkImageFormatListCreateInfo);
        case VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO: return sizeof(VkExternalMemoryImageCreateInfo);
        case VK_STRUCTURE_TYPE_IMAGE_STENCIL_USAGE_CREATE_INFO: return sizeof(VkImageStencilUsageCreateInfo);
        case VK_STRUCTURE_TYPE_IMAGE_SWAPCHAIN_CREATE_INFO_KHR: return sizeof(VkImageSwapchainCreateInfoKHR);
        case VK_STRUCTURE_TYPE_DEDICATED_ALLOCATION_IMAGE_CREATE_INFO_NV: return sizeof(VkDedicatedAllocationImageCreateInfoNV);
        default: return 0;
    }
}

VKAPI_ATTR void VKAPI_CALL m13_GetDeviceBufferMemoryRequirements(
    VkDevice dev, const VkDeviceBufferMemoryRequirements *pInfo, VkMemoryRequirements2 *pOut) {
    m13_init_all_dev_funcs(dev);
    if (!real_GetDeviceBufferMemoryRequirements) return;
    /* Keep requirements consistent with div_CreateBuffer(), which adds STORAGE_BUFFER_BIT
     * to VERTEX_BUFFER_BIT / INDIRECT_BUFFER_BIT buffers for divisor compute pre-expansion. */
    if (pInfo && pInfo->pCreateInfo &&
        (pInfo->pCreateInfo->usage & (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)) &&
        !(pInfo->pCreateInfo->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        VkBufferCreateInfo localBci = *pInfo->pCreateInfo;
        localBci.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VkDeviceBufferMemoryRequirements localInfo = *pInfo;
        localInfo.pCreateInfo = &localBci;
        real_GetDeviceBufferMemoryRequirements(dev, &localInfo, pOut);
        return;
    }
    real_GetDeviceBufferMemoryRequirements(dev, pInfo, pOut);
}

VKAPI_ATTR void VKAPI_CALL m13_GetDeviceImageMemoryRequirements(
    VkDevice dev, const VkDeviceImageMemoryRequirements *pInfo, VkMemoryRequirements2 *pOut) {
    m13_init_all_dev_funcs(dev);
    if (!real_GetDeviceImageMemoryRequirements) return;
    /* Keep requirements consistent with m13_CreateImage() SNORM->FP16 substitution. */
    if (pInfo && pInfo->pCreateInfo && (pInfo->pCreateInfo->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        const VkImageCreateInfo *ci = pInfo->pCreateInfo;
        VkFormat sf = m13_subst_vk_format(ci->format);
        if (sf != ci->format) {
            VkImageCreateInfo localIci = *ci;
            localIci.format = sf;
            VkImageFormatListCreateInfo fliCopy;
            VkFormat fmtsStack[32];
            VkFormat *fmtsDyn = NULL;
            const VkImageFormatListCreateInfo *targetFli = NULL;
            for (const VkBaseInStructure *b = (const VkBaseInStructure *)ci->pNext; b; b = (const VkBaseInStructure *)b->pNext) {
                if (b->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) {
                    targetFli = (const VkImageFormatListCreateInfo *)b;
                    break;
                }
            }
            if (targetFli) {
                fliCopy = *targetFli;
                if (targetFli->pViewFormats && targetFli->viewFormatCount > 0) {
                    VkFormat *dstFmts = fmtsStack;
                    if (targetFli->viewFormatCount > 32) {
                        fmtsDyn = (VkFormat *)malloc(sizeof(VkFormat) * targetFli->viewFormatCount);
                        dstFmts = fmtsDyn;
                    }
                    if (dstFmts) {
                        for (uint32_t f = 0; f < targetFli->viewFormatCount; f++) {
                            dstFmts[f] = m13_subst_vk_format(targetFli->pViewFormats[f]);
                        }
                        fliCopy.pViewFormats = dstFmts;
                    }
                }
                fliCopy.pNext = (ci->pNext == (const void *)targetFli) ? targetFli->pNext : ci->pNext;
                localIci.pNext = &fliCopy;
            }
            VkDeviceImageMemoryRequirements localInfo = *pInfo;
            localInfo.pCreateInfo = &localIci;
            real_GetDeviceImageMemoryRequirements(dev, &localInfo, pOut);
            free(fmtsDyn);
            return;
        }
    }
    real_GetDeviceImageMemoryRequirements(dev, pInfo, pOut);
}

VKAPI_ATTR void VKAPI_CALL m13_GetDeviceImageSparseMemoryRequirements(
    VkDevice dev, const VkDeviceImageMemoryRequirements *pInfo,
    uint32_t *pCount, VkSparseImageMemoryRequirements2 *pOut) {
    m13_init_all_dev_funcs(dev);
    if (!real_GetDeviceImageSparseMemoryRequirements) return;
    if (pInfo && pInfo->pCreateInfo && (pInfo->pCreateInfo->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        const VkImageCreateInfo *ci = pInfo->pCreateInfo;
        VkFormat sf = m13_subst_vk_format(ci->format);
        if (sf != ci->format) {
            VkImageCreateInfo localIci = *ci;
            localIci.format = sf;
            VkDeviceImageMemoryRequirements localInfo = *pInfo;
            localInfo.pCreateInfo = &localIci;
            real_GetDeviceImageSparseMemoryRequirements(dev, &localInfo, pCount, pOut);
            return;
        }
    }
    real_GetDeviceImageSparseMemoryRequirements(dev, pInfo, pCount, pOut);
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateImage(
    VkDevice dev, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *out) {
    m13_init_all_dev_funcs(dev);
    VkFormat sf = m13_subst_vk_format(ci->format);
    bool sub = (sf != ci->format) && (ci->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0;
    /* Never touch non-substituted images (keeps native SNORM textures and caller pNext intact) */
    if (!sub) {
        VkResult r0 = real_CreateImage(dev, ci, a, out);
        if (r0 == VK_SUCCESS && out && *out) wa_on_create_image(dev, ci->samples, *out);
        return r0;
    }

    VkImageCreateInfo local = *ci;
    local.format = sf;

    /* Locate VkImageFormatListCreateInfo if present; never mutate caller const pNext chain */
    const VkImageFormatListCreateInfo *targetFli = NULL;
    for (const VkBaseInStructure *b = (const VkBaseInStructure *)ci->pNext; b; b = (const VkBaseInStructure *)b->pNext) {
        if (b->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) {
            targetFli = (const VkImageFormatListCreateInfo *)b;
            break;
        }
    }

    VkImageFormatListCreateInfo fliCopy;
    VkFormat fmtsStack[32];
    VkFormat *fmtsDyn = NULL;
    void *prefixCopies[16];
    int prefixCount = 0;

    if (targetFli) {
        fliCopy = *targetFli;
        if (targetFli->pViewFormats && targetFli->viewFormatCount > 0) {
            VkFormat *dstFmts = fmtsStack;
            if (targetFli->viewFormatCount > 32) {
                fmtsDyn = (VkFormat *)malloc(sizeof(VkFormat) * targetFli->viewFormatCount);
                dstFmts = fmtsDyn;
            }
            for (uint32_t f = 0; f < targetFli->viewFormatCount; f++) {
                dstFmts[f] = m13_subst_vk_format(targetFli->pViewFormats[f]);
            }
            fliCopy.pViewFormats = dstFmts;
        }
        if (ci->pNext == (const void *)targetFli) {
            fliCopy.pNext = targetFli->pNext;
            local.pNext = &fliCopy;
        } else {
            bool allKnown = true;
            for (const VkBaseInStructure *b = (const VkBaseInStructure *)ci->pNext;
                 b && b != (const VkBaseInStructure *)targetFli;
                 b = (const VkBaseInStructure *)b->pNext) {
                if (known_img_pnext_size(b->sType) == 0 || prefixCount >= 16) { allKnown = false; break; }
            }
            if (allKnown) {
                VkBaseOutStructure *prev = NULL;
                for (const VkBaseInStructure *b = (const VkBaseInStructure *)ci->pNext;
                     b && b != (const VkBaseInStructure *)targetFli;
                     b = (const VkBaseInStructure *)b->pNext) {
                    size_t sz = known_img_pnext_size(b->sType);
                    VkBaseOutStructure *cp = (VkBaseOutStructure *)malloc(sz);
                    memcpy(cp, b, sz);
                    cp->pNext = NULL;
                    prefixCopies[prefixCount++] = cp;
                    if (prev) prev->pNext = cp; else local.pNext = cp;
                    prev = cp;
                }
                fliCopy.pNext = targetFli->pNext;
                if (prev) prev->pNext = (VkBaseOutStructure *)&fliCopy;
                else local.pNext = &fliCopy;
            } else {
                fliCopy.pNext = ci->pNext;
                local.pNext = &fliCopy;
            }
        }
    }

    VkResult r = real_CreateImage(dev, &local, a, out);
    free(fmtsDyn);
    for (int i = 0; i < prefixCount; i++) free(prefixCopies[i]);
    if (r == VK_SUCCESS && out && *out) {
        add_sub_image(dev, *out);
        wa_on_create_image(dev, ci->samples, *out);
        m13_inc_stat(M13_STAT_FMT_SUBST);
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL m13_DestroyImage(VkDevice dev, VkImage image, const VkAllocationCallbacks *a) {
    if (image) {
        del_sub_image(image);
        wa_on_destroy_image(image);
    }
    if (real_DestroyImage) real_DestroyImage(dev, image, a);
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateImageView(
    VkDevice dev, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *a, VkImageView *out) {
    m13_init_all_dev_funcs(dev);
    VkImageViewCreateInfo local = *ci;
    if (is_sub_image(ci->image)) local.format = m13_subst_vk_format(ci->format);
    VkResult r = real_CreateImageView(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out) {
        wa_on_create_image_view(dev, ci->image, local.format, *out);
    }
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateRenderPass(
    VkDevice dev, const VkRenderPassCreateInfo *ci, const VkAllocationCallbacks *a, VkRenderPass *out) {
    m13_init_all_dev_funcs(dev);
    bool need = false;
    for (uint32_t i = 0; i < ci->attachmentCount; i++) {
        if (m13_subst_vk_format(ci->pAttachments[i].format) != ci->pAttachments[i].format) {
            need = true;
            break;
        }
    }
    if (!need) {
        VkResult r0 = real_CreateRenderPass(dev, ci, a, out);
        if (r0 == VK_SUCCESS && out && *out) wa_on_create_render_pass(dev, ci, *out);
        return r0;
    }
    VkRenderPassCreateInfo local = *ci;
    VkAttachmentDescription *att =
        (VkAttachmentDescription *)malloc(sizeof(VkAttachmentDescription) * (ci->attachmentCount + 1));
    memcpy(att, ci->pAttachments, sizeof(VkAttachmentDescription) * ci->attachmentCount);
    for (uint32_t i = 0; i < ci->attachmentCount; i++) att[i].format = m13_subst_vk_format(att[i].format);
    local.pAttachments = att;
    VkResult r = real_CreateRenderPass(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out) wa_on_create_render_pass(dev, &local, *out);
    free(att);
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL m13_CreateRenderPass2(
    VkDevice dev, const VkRenderPassCreateInfo2 *ci, const VkAllocationCallbacks *a, VkRenderPass *out) {
    m13_init_all_dev_funcs(dev);
    bool need = false;
    for (uint32_t i = 0; i < ci->attachmentCount; i++) {
        if (m13_subst_vk_format(ci->pAttachments[i].format) != ci->pAttachments[i].format) {
            need = true;
            break;
        }
    }
    PFN_vkCreateRenderPass2 f2 = real_CreateRenderPass2
        ? real_CreateRenderPass2
        : (PFN_vkCreateRenderPass2)m13_real_dev_proc(dev, "vkCreateRenderPass2KHR");
    if (!need) {
        VkResult r0 = f2(dev, ci, a, out);
        if (r0 == VK_SUCCESS && out && *out) wa_on_create_render_pass2(dev, ci, *out);
        return r0;
    }
    VkRenderPassCreateInfo2 local = *ci;
    VkAttachmentDescription2 *att =
        (VkAttachmentDescription2 *)malloc(sizeof(VkAttachmentDescription2) * (ci->attachmentCount + 1));
    memcpy(att, ci->pAttachments, sizeof(VkAttachmentDescription2) * ci->attachmentCount);
    for (uint32_t i = 0; i < ci->attachmentCount; i++) att[i].format = m13_subst_vk_format(att[i].format);
    local.pAttachments = att;
    VkResult r = f2(dev, &local, a, out);
    if (r == VK_SUCCESS && out && *out) wa_on_create_render_pass2(dev, &local, *out);
    free(att);
    return r;
}
