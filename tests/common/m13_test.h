#ifndef M13_TEST_H
#define M13_TEST_H

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

typedef struct M13Ctx {
    void *lib;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
    PFN_vkCreateInstance vkCreateInstance;
    PFN_vkDestroyInstance vkDestroyInstance;
    PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
    PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties;
    PFN_vkGetPhysicalDeviceProperties2 vkGetPhysicalDeviceProperties2;
    PFN_vkGetPhysicalDeviceFeatures vkGetPhysicalDeviceFeatures;
    PFN_vkGetPhysicalDeviceFeatures2 vkGetPhysicalDeviceFeatures2;
    PFN_vkGetPhysicalDeviceFormatProperties vkGetPhysicalDeviceFormatProperties;
    PFN_vkGetPhysicalDeviceFormatProperties2 vkGetPhysicalDeviceFormatProperties2;
    PFN_vkGetPhysicalDeviceImageFormatProperties vkGetPhysicalDeviceImageFormatProperties;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 vkGetPhysicalDeviceImageFormatProperties2;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
    PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion;
    PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties;
    PFN_vkCreateDevice vkCreateDevice;
    VkInstance inst;
    VkPhysicalDevice pd;
    VkPhysicalDeviceMemoryProperties mp;
    VkDevice dev;
    VkQueue q;
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkFence fence;
    int fails;
} M13Ctx;

static inline void m13_fail(M13Ctx *c, const char *msg) {
    printf("[FAIL] %s\n", msg);
    c->fails++;
}

static inline int m13_init_inst(M13Ctx *c, const char *appName, uint32_t apiVer,
                                uint32_t instExtCount, const char *const *instExts) {
    setvbuf(stdout, NULL, _IONBF, 0);
    memset(c, 0, sizeof(*c));
    c->lib = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!c->lib) { printf("[FAIL] dlopen libvulkan.so: %s\n", dlerror()); return -1; }
    #define M13_LD(f) c->f = (PFN_##f)dlsym(c->lib, #f)
    c->gipa = (PFN_vkGetInstanceProcAddr)dlsym(c->lib, "vkGetInstanceProcAddr");
    c->gdpa = (PFN_vkGetDeviceProcAddr)dlsym(c->lib, "vkGetDeviceProcAddr");
    M13_LD(vkCreateInstance);
    M13_LD(vkDestroyInstance);
    M13_LD(vkEnumeratePhysicalDevices);
    M13_LD(vkGetPhysicalDeviceProperties);
    M13_LD(vkGetPhysicalDeviceProperties2);
    M13_LD(vkGetPhysicalDeviceFeatures);
    M13_LD(vkGetPhysicalDeviceFeatures2);
    M13_LD(vkGetPhysicalDeviceFormatProperties);
    M13_LD(vkGetPhysicalDeviceFormatProperties2);
    M13_LD(vkGetPhysicalDeviceImageFormatProperties);
    M13_LD(vkGetPhysicalDeviceImageFormatProperties2);
    M13_LD(vkGetPhysicalDeviceMemoryProperties);
    M13_LD(vkEnumerateInstanceVersion);
    M13_LD(vkEnumerateDeviceExtensionProperties);
    M13_LD(vkCreateDevice);
    #undef M13_LD

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, appName, 1, "m13test", 1, apiVer };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, instExtCount, instExts };
    if (c->vkCreateInstance(&ici, NULL, &c->inst) != VK_SUCCESS || !c->inst) {
        printf("[FAIL] vkCreateInstance\n"); return -1;
    }
    uint32_t n = 1;
    if (c->vkEnumeratePhysicalDevices(c->inst, &n, &c->pd) != VK_SUCCESS || !c->pd) {
        printf("[FAIL] vkEnumeratePhysicalDevices\n"); return -1;
    }
    c->vkGetPhysicalDeviceMemoryProperties(c->pd, &c->mp);
    return 0;
}

static inline int m13_has_ext(M13Ctx *c, const char *name) {
    uint32_t cnt = 0;
    c->vkEnumerateDeviceExtensionProperties(c->pd, NULL, &cnt, NULL);
    VkExtensionProperties *ep = (VkExtensionProperties *)calloc(cnt, sizeof(*ep));
    c->vkEnumerateDeviceExtensionProperties(c->pd, NULL, &cnt, ep);
    int found = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        if (strcmp(ep[i].extensionName, name) == 0) { found = 1; break; }
    }
    free(ep);
    return found;
}

static inline int m13_init_dev(M13Ctx *c, const void *pNext, uint32_t extCount,
                               const char *const *exts, const VkPhysicalDeviceFeatures *feats) {
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDeviceCreateInfo dci = {
        VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, pNext, 0, 1, &qci, 0, NULL, extCount, exts, feats
    };
    VkResult r = c->vkCreateDevice(c->pd, &dci, NULL, &c->dev);
    if (r != VK_SUCCESS || !c->dev) {
        printf("[FAIL] vkCreateDevice r=%d\n", r); return -1;
    }
    PFN_vkGetDeviceQueue gdq = (PFN_vkGetDeviceQueue)c->gdpa(c->dev, "vkGetDeviceQueue");
    PFN_vkCreateCommandPool ccp = (PFN_vkCreateCommandPool)c->gdpa(c->dev, "vkCreateCommandPool");
    PFN_vkAllocateCommandBuffers acb = (PFN_vkAllocateCommandBuffers)c->gdpa(c->dev, "vkAllocateCommandBuffers");
    PFN_vkCreateFence cf = (PFN_vkCreateFence)c->gdpa(c->dev, "vkCreateFence");
    gdq(c->dev, 0, 0, &c->q);
    ccp(c->dev, &(VkCommandPoolCreateInfo){
        VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0
    }, NULL, &c->pool);
    acb(c->dev, &(VkCommandBufferAllocateInfo){
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, c->pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1
    }, &c->cb);
    cf(c->dev, &(VkFenceCreateInfo){VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}, NULL, &c->fence);
    return 0;
}

static inline void m13_destroy(M13Ctx *c) {
    if (c->dev) {
        if (c->fence) ((PFN_vkDestroyFence)c->gdpa(c->dev, "vkDestroyFence"))(c->dev, c->fence, NULL);
        if (c->pool) ((PFN_vkDestroyCommandPool)c->gdpa(c->dev, "vkDestroyCommandPool"))(c->dev, c->pool, NULL);
        ((PFN_vkDestroyDevice)c->gdpa(c->dev, "vkDestroyDevice"))(c->dev, NULL);
        c->dev = VK_NULL_HANDLE;
    }
    if (c->inst) {
        c->vkDestroyInstance(c->inst, NULL);
        c->inst = VK_NULL_HANDLE;
    }
}

static inline int m13_pick_mem(const M13Ctx *c, uint32_t bits, uint32_t flags) {
    for (uint32_t i = 0; i < c->mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (c->mp.memoryTypes[i].propertyFlags & flags) == flags) return (int)i;
    }
    return -1;
}

static inline uint32_t *m13_read_spv(const char *path, size_t *outSz) {
    FILE *f = fopen(path, "rb");
    if (!f) { printf("[FAIL] missing spv: %s\n", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint32_t *buf = (uint32_t *)malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f); free(buf); return NULL;
    }
    fclose(f);
    *outSz = (size_t)n;
    return buf;
}

static inline VkShaderModule m13_load_sm(M13Ctx *c, const char *path) {
    size_t sz = 0;
    uint32_t *code = m13_read_spv(path, &sz);
    if (!code) return VK_NULL_HANDLE;
    PFN_vkCreateShaderModule csm = (PFN_vkCreateShaderModule)c->gdpa(c->dev, "vkCreateShaderModule");
    VkShaderModule sm = VK_NULL_HANDLE;
    VkResult r = csm(c->dev, &(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sz, code}, NULL, &sm);
    free(code);
    return (r == VK_SUCCESS) ? sm : VK_NULL_HANDLE;
}

static inline int m13_mk_host_buf(M13Ctx *c, VkDeviceSize sz, VkBufferUsageFlags usage,
                                  VkBuffer *outBuf, VkDeviceMemory *outMem, void **outPtr) {
    PFN_vkCreateBuffer cb = (PFN_vkCreateBuffer)c->gdpa(c->dev, "vkCreateBuffer");
    PFN_vkGetBufferMemoryRequirements gmr = (PFN_vkGetBufferMemoryRequirements)c->gdpa(c->dev, "vkGetBufferMemoryRequirements");
    PFN_vkAllocateMemory am = (PFN_vkAllocateMemory)c->gdpa(c->dev, "vkAllocateMemory");
    PFN_vkBindBufferMemory bbm = (PFN_vkBindBufferMemory)c->gdpa(c->dev, "vkBindBufferMemory");
    PFN_vkMapMemory mm = (PFN_vkMapMemory)c->gdpa(c->dev, "vkMapMemory");
    if (cb(c->dev, &(VkBufferCreateInfo){VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, sz, usage}, NULL, outBuf) != VK_SUCCESS) return -1;
    VkMemoryRequirements mr;
    gmr(c->dev, *outBuf, &mr);
    int mt = m13_pick_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt < 0 || am(c->dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)mt}, NULL, outMem) != VK_SUCCESS) return -1;
    bbm(c->dev, *outBuf, *outMem, 0);
    if (outPtr) mm(c->dev, *outMem, 0, sz, 0, outPtr);
    return 0;
}

static inline int m13_mk_img(M13Ctx *c, VkFormat fmt, uint32_t w, uint32_t h,
                             VkSampleCountFlagBits samples, uint32_t layers,
                             VkImageUsageFlags usage, VkImageAspectFlags aspect,
                             VkImageViewType vtype,
                             VkImage *outImg, VkDeviceMemory *outMem, VkImageView *outView) {
    PFN_vkCreateImage ci = (PFN_vkCreateImage)c->gdpa(c->dev, "vkCreateImage");
    PFN_vkGetImageMemoryRequirements gmr = (PFN_vkGetImageMemoryRequirements)c->gdpa(c->dev, "vkGetImageMemoryRequirements");
    PFN_vkAllocateMemory am = (PFN_vkAllocateMemory)c->gdpa(c->dev, "vkAllocateMemory");
    PFN_vkBindImageMemory bim = (PFN_vkBindImageMemory)c->gdpa(c->dev, "vkBindImageMemory");
    PFN_vkCreateImageView civ = (PFN_vkCreateImageView)c->gdpa(c->dev, "vkCreateImageView");
    if (ci(c->dev, &(VkImageCreateInfo){
        VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, fmt, {w, h, 1},
        1, layers, samples, VK_IMAGE_TILING_OPTIMAL, usage, VK_SHARING_MODE_EXCLUSIVE
    }, NULL, outImg) != VK_SUCCESS) return -1;
    VkMemoryRequirements mr;
    gmr(c->dev, *outImg, &mr);
    int mt = m13_pick_mem(c, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0 || am(c->dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, (uint32_t)mt}, NULL, outMem) != VK_SUCCESS) return -1;
    bim(c->dev, *outImg, *outMem, 0);
    if (outView) {
        if (civ(c->dev, &(VkImageViewCreateInfo){
            VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, *outImg, vtype, fmt,
            {0, 0, 0, 0}, {aspect, 0, 1, 0, layers}
        }, NULL, outView) != VK_SUCCESS) return -1;
    }
    return 0;
}

static inline VkResult m13_begin_cb(M13Ctx *c) {
    ((PFN_vkResetFences)c->gdpa(c->dev, "vkResetFences"))(c->dev, 1, &c->fence);
    ((PFN_vkResetCommandBuffer)c->gdpa(c->dev, "vkResetCommandBuffer"))(c->cb, 0);
    return ((PFN_vkBeginCommandBuffer)c->gdpa(c->dev, "vkBeginCommandBuffer"))(
        c->cb, &(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
}

static inline VkResult m13_submit_wait(M13Ctx *c) {
    ((PFN_vkEndCommandBuffer)c->gdpa(c->dev, "vkEndCommandBuffer"))(c->cb);
    VkResult r = ((PFN_vkQueueSubmit)c->gdpa(c->dev, "vkQueueSubmit"))(
        c->q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &c->cb}, c->fence);
    if (r != VK_SUCCESS) return r;
    return ((PFN_vkWaitForFences)c->gdpa(c->dev, "vkWaitForFences"))(c->dev, 1, &c->fence, VK_TRUE, 5000000000ULL);
}

#define M13_DP(c, t, nm) t nm = (t)(c)->gdpa((c)->dev, #nm); if (!nm) { printf("[FAIL] missing proc %s\n", #nm); return 2; }
#define M13_IP(c, t, nm) t nm = (t)(c)->gipa((c)->inst, #nm); if (!nm) { printf("[FAIL] missing inst proc %s\n", #nm); return 2; }

#endif /* M13_TEST_H */
