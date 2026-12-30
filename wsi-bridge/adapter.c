/*
 * Thin ABI bridge so Mesa's wrapper Vulkan ICD (libvulkan_wrapper.so) can use
 * libmaleoon_wrap.so (an ICD-only library exposing vk_icdGetInstanceProcAddr)
 * as its underlying driver.
 *
 * Also normalizes vkFreeMemory allocator to NULL: Mesa's wrapper passes its own
 * VkAllocationCallbacks pointer to vendor FreeMemory, which crashes vendor's
 * allocator when default (NULL) allocated memory is freed via custom callbacks.
 */
#define _GNU_SOURCE
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

static void *g_plugin = NULL;
static PFN_vkGetInstanceProcAddr g_plugGipa = NULL;

static void ensure_plugin(void) {
    if (g_plugin) return;
    const char *path = getenv("M13_PLUGIN_SO");
    if (!path) path = "/data/data/com.termux/files/home/.local/lib/maleoon-vk/libmaleoon_wrap.so";
    g_plugin = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!g_plugin) {
        const char m[] = "[m13-wsi-adapter] ERROR: dlopen plugin failed\n";
        write(2, m, sizeof(m) - 1);
        return;
    }
    g_plugGipa = (PFN_vkGetInstanceProcAddr)dlsym(g_plugin, "vk_icdGetInstanceProcAddr");
    if (!g_plugGipa) g_plugGipa = (PFN_vkGetInstanceProcAddr)dlsym(g_plugin, "vkGetInstanceProcAddr");
}

static bool is_surface_or_loader_ext(const char *n) {
    return !strcmp(n, "VK_KHR_surface") || !strncmp(n, "VK_KHR_x", 8) ||
           !strcmp(n, "VK_KHR_wayland_surface") || !strcmp(n, "VK_KHR_android_surface") ||
           !strcmp(n, "VK_KHR_portability_enumeration") || !strcmp(n, "VK_KHR_surface_protected_capabilities") ||
           !strcmp(n, "VK_EXT_surface_maintenance1") || !strcmp(n, "VK_EXT_headless_surface");
}

static VKAPI_ATTR VkResult VKAPI_CALL a_CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    ensure_plugin();
    if (!g_plugGipa) return VK_ERROR_INCOMPATIBLE_DRIVER;
    PFN_vkCreateInstance fn = (PFN_vkCreateInstance)g_plugGipa(NULL, "vkCreateInstance");
    if (!fn) return VK_ERROR_INCOMPATIBLE_DRIVER;
    const char **keep = (const char**)calloc(ci->enabledExtensionCount + 1, sizeof(char*));
    uint32_t kc = 0;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; i++)
        if (!is_surface_or_loader_ext(ci->ppEnabledExtensionNames[i])) keep[kc++] = ci->ppEnabledExtensionNames[i];
    VkInstanceCreateInfo local = *ci;
    local.enabledExtensionCount = kc; local.ppEnabledExtensionNames = keep;
    VkResult r = fn(&local, a, out);
    free(keep);
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL a_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    ensure_plugin();
    if (!g_plugGipa) return VK_ERROR_DEVICE_LOST;
    PFN_vkCreateDevice fn = (PFN_vkCreateDevice)g_plugGipa(NULL, "vkCreateDevice");
    if (!fn) return VK_ERROR_DEVICE_LOST;
    const char **keep = (const char**)calloc(ci->enabledExtensionCount + 1, sizeof(char*));
    uint32_t kc = 0;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) {
        const char *n = ci->ppEnabledExtensionNames[i];
        if (!strcmp(n, "VK_KHR_swapchain") || !strcmp(n, "VK_EXT_map_memory_placed")) continue;
        keep[kc++] = n;
    }
    VkDeviceCreateInfo local = *ci;
    local.enabledExtensionCount = kc; local.ppEnabledExtensionNames = keep;
    VkResult r = fn(pd, &local, a, out);
    free(keep);
    return r;
}

static VKAPI_ATTR void VKAPI_CALL a_FreeMemory(VkDevice dev, VkDeviceMemory mem, const VkAllocationCallbacks *a) {
    (void)a;
    ensure_plugin();
    if (!g_plugGipa || !mem) return;
    PFN_vkGetDeviceProcAddr gd = (PFN_vkGetDeviceProcAddr)g_plugGipa(NULL, "vkGetDeviceProcAddr");
    PFN_vkFreeMemory fn = gd ? (PFN_vkFreeMemory)gd(dev, "vkFreeMemory") : NULL;
    if (fn) fn(dev, mem, NULL);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_GetDeviceProcAddr(VkDevice dev, const char *name) {
    if (!name) return NULL;
    if (!strcmp(name, "vkFreeMemory")) return (PFN_vkVoidFunction)a_FreeMemory;
    ensure_plugin();
    if (!g_plugGipa) return NULL;
    PFN_vkGetDeviceProcAddr gd = (PFN_vkGetDeviceProcAddr)g_plugGipa(NULL, "vkGetDeviceProcAddr");
    return gd ? gd(dev, name) : NULL;
}

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst, const char *name) {
    if (!name) return NULL;
    if (!strcmp(name, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)vkGetInstanceProcAddr;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)w_GetDeviceProcAddr;
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)a_CreateInstance;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)a_CreateDevice;
    if (!strcmp(name, "vkFreeMemory")) return (PFN_vkVoidFunction)a_FreeMemory;
    ensure_plugin();
    return g_plugGipa ? g_plugGipa(inst, name) : NULL;
}

__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice dev, const char *name) {
    return w_GetDeviceProcAddr(dev, name);
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    return a_CreateInstance(ci, a, out);
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t *pVer) {
    ensure_plugin();
    PFN_vkEnumerateInstanceVersion fn = g_plugGipa ? (PFN_vkEnumerateInstanceVersion)g_plugGipa(NULL, "vkEnumerateInstanceVersion") : NULL;
    if (fn) return fn(pVer);
    if (pVer) *pVer = VK_MAKE_API_VERSION(0, 1, 2, 0);
    return VK_SUCCESS;
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *pCount, VkExtensionProperties *props) {
    if (layer) { if (pCount) *pCount = 0; return VK_SUCCESS; }
    const char *names[] = { "VK_KHR_get_physical_device_properties2", "VK_KHR_surface", "VK_KHR_external_fence_capabilities", "VK_KHR_external_memory_capabilities", "VK_KHR_external_semaphore_capabilities", "VK_KHR_get_surface_capabilities2" };
    uint32_t total = sizeof(names)/sizeof(names[0]);
    if (!props) { *pCount = total; return VK_SUCCESS; }
    uint32_t n = *pCount < total ? *pCount : total;
    for (uint32_t i = 0; i < n; i++) { strncpy(props[i].extensionName, names[i], VK_MAX_EXTENSION_NAME_SIZE-1); props[i].specVersion = 1; }
    *pCount = n;
    return (n < total) ? VK_INCOMPLETE : VK_SUCCESS;
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t *pCount, VkLayerProperties *props) {
    if (!props) { *pCount = 0; return VK_SUCCESS; }
    *pCount = 0; return VK_SUCCESS;
}
