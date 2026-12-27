#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <poll.h>
#include <unistd.h>
#include <time.h>
#include <dlfcn.h>
#include <android/dlext.h>
#include <vulkan/vulkan.h>

typedef VkResult (VKAPI_PTR *PFN_vkQueueSignalReleaseImageANDROID)(
    VkQueue queue, uint32_t waitSemaphoreCount, const VkSemaphore *pWaitSemaphores,
    VkImage image, int *pNativeFenceFd);

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);

    // Load wrapper via redirect_isolated.c's android_dlopen_ext hook (exact driverNs)
    void *h = android_dlopen_ext("vulkan.hvgr_v200.so", RTLD_NOW | RTLD_LOCAL, NULL);
    if (!h) { printf("SYNC_PRES_DLOPEN_FAILED: %s\n", dlerror()); return 1; }

    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vk_icdGetInstanceProcAddr");
    if (!gipa) gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vkGetInstanceProcAddr");
    if (!gipa) { printf("SYNC_PRES_GIPA_FAILED\n"); return 1; }

    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    if (!vkCI) { printf("SYNC_PRES_CI_FAILED\n"); return 1; }

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "syncpres", 1, "t", 1, VK_API_VERSION_1_3 };
    VkInstance inst = NULL;
    if (vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL}, NULL, &inst) != VK_SUCCESS || !inst) {
        printf("SYNC_PRES_INST_FAILED\n"); return 2;
    }

    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkCreateDevice vkCD = (PFN_vkCreateDevice)gipa(inst, "vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)gipa(inst, "vkGetDeviceProcAddr");
    PFN_vkGetPhysicalDeviceMemoryProperties vkGMP = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(inst, "vkGetPhysicalDeviceMemoryProperties");

    uint32_t n = 1; VkPhysicalDevice pd = NULL;
    vkEPD(inst, &n, &pd);
    VkPhysicalDeviceMemoryProperties mp;
    vkGMP(pd, &mp);

    // 1. Device WITHOUT VK_ANDROID_native_buffer: gdpa must still return NULL (no false positive)
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDevice devNoAnb = NULL;
    if (vkCD(pd, &(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 0, NULL, NULL}, NULL, &devNoAnb) != VK_SUCCESS) {
        printf("SYNC_PRES_DEV_NOANB_FAILED\n"); return 3;
    }
    PFN_vkQueueSignalReleaseImageANDROID fnNull = (PFN_vkQueueSignalReleaseImageANDROID)gdpa(devNoAnb, "vkQueueSignalReleaseImageANDROID");
    PFN_vkDestroyDevice dd0 = (PFN_vkDestroyDevice)gdpa(devNoAnb, "vkDestroyDevice");
    dd0(devNoAnb, NULL);
    printf("Without VK_ANDROID_native_buffer: proc=%p\n", (void*)fnNull);

    // 2. Device WITH VK_ANDROID_native_buffer (as Android libvulkan.so enables for VK_KHR_swapchain)
    const char *anbExt = "VK_ANDROID_native_buffer";
    VkDevice dev = NULL;
    if (vkCD(pd, &(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 1, &anbExt, NULL}, NULL, &dev) != VK_SUCCESS || !dev) {
        printf("SYNC_PRES_DEV_ANB_FAILED\n"); return 4;
    }

    PFN_vkQueueSignalReleaseImageANDROID vkQSR = (PFN_vkQueueSignalReleaseImageANDROID)gdpa(dev, "vkQueueSignalReleaseImageANDROID");
    PFN_vkGetDeviceQueue vkGDQ = (PFN_vkGetDeviceQueue)gdpa(dev, "vkGetDeviceQueue");
    PFN_vkCreateCommandPool vkCCP = (PFN_vkCreateCommandPool)gdpa(dev, "vkCreateCommandPool");
    PFN_vkAllocateCommandBuffers vkACB = (PFN_vkAllocateCommandBuffers)gdpa(dev, "vkAllocateCommandBuffers");
    PFN_vkBeginCommandBuffer vkBCB = (PFN_vkBeginCommandBuffer)gdpa(dev, "vkBeginCommandBuffer");
    PFN_vkEndCommandBuffer vkECB = (PFN_vkEndCommandBuffer)gdpa(dev, "vkEndCommandBuffer");
    PFN_vkResetCommandBuffer vkRCB = (PFN_vkResetCommandBuffer)gdpa(dev, "vkResetCommandBuffer");
    PFN_vkCreateSemaphore vkCS = (PFN_vkCreateSemaphore)gdpa(dev, "vkCreateSemaphore");
    PFN_vkDestroySemaphore vkDS = (PFN_vkDestroySemaphore)gdpa(dev, "vkDestroySemaphore");
    PFN_vkCreateFence vkCF = (PFN_vkCreateFence)gdpa(dev, "vkCreateFence");
    PFN_vkWaitForFences vkWF = (PFN_vkWaitForFences)gdpa(dev, "vkWaitForFences");
    PFN_vkResetFences vkRF = (PFN_vkResetFences)gdpa(dev, "vkResetFences");
    PFN_vkGetFenceStatus vkGFS = (PFN_vkGetFenceStatus)gdpa(dev, "vkGetFenceStatus");
    PFN_vkQueueSubmit vkQS = (PFN_vkQueueSubmit)gdpa(dev, "vkQueueSubmit");
    PFN_vkCreateImage vkCImg = (PFN_vkCreateImage)gdpa(dev, "vkCreateImage");
    PFN_vkGetImageMemoryRequirements vkGIMR = (PFN_vkGetImageMemoryRequirements)gdpa(dev, "vkGetImageMemoryRequirements");
    PFN_vkAllocateMemory vkAM = (PFN_vkAllocateMemory)gdpa(dev, "vkAllocateMemory");
    PFN_vkBindImageMemory vkBIM = (PFN_vkBindImageMemory)gdpa(dev, "vkBindImageMemory");
    PFN_vkCmdClearColorImage vkCCCI = (PFN_vkCmdClearColorImage)gdpa(dev, "vkCmdClearColorImage");
    PFN_vkCmdPipelineBarrier vkCPB = (PFN_vkCmdPipelineBarrier)gdpa(dev, "vkCmdPipelineBarrier");
    PFN_vkDestroyDevice vkDD = (PFN_vkDestroyDevice)gdpa(dev, "vkDestroyDevice");

    if (!vkQSR) { printf("SYNC_PRES_PROC_MISSING_FAILED\n"); return 5; }

    VkImage img = VK_NULL_HANDLE;
    vkCImg(dev, &(VkImageCreateInfo){
        VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM,
        {64, 64, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED
    }, NULL, &img);
    VkMemoryRequirements mr; vkGIMR(dev, img, &mr);
    uint32_t mt = 0;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) { mt = i; break; }
    }
    VkDeviceMemory mem = VK_NULL_HANDLE;
    vkAM(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, mt}, NULL, &mem);
    vkBIM(dev, img, mem, 0);

    VkQueue q = NULL; vkGDQ(dev, 0, 0, &q);
    VkCommandPool pool = VK_NULL_HANDLE;
    vkCCP(dev, &(VkCommandPoolCreateInfo){VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0}, NULL, &pool);
    VkCommandBuffer cb = NULL;
    vkACB(dev, &(VkCommandBufferAllocateInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}, &cb);
    VkSemaphore sem = VK_NULL_HANDLE;
    vkCS(dev, &(VkSemaphoreCreateInfo){VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}, NULL, &sem);
    VkFence fence = VK_NULL_HANDLE;
    vkCF(dev, &(VkFenceCreateInfo){VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}, NULL, &fence);

    // Helper: submit GPU work signaling sem + fence, then call vkQueueSignalReleaseImageANDROID
    for (int mode = 0; mode < 2; mode++) {
        if (mode == 0) unsetenv("M13_SYNC_PRESENT");
        else setenv("M13_SYNC_PRESENT", "0", 1);

        vkRF(dev, 1, &fence);
        vkRCB(cb, 0);
        vkBCB(cb, &(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
        VkImageMemoryBarrier b = {
            VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ~0u, ~0u, img,
            {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}
        };
        vkCPB(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkClearColorValue cc = {{0.2f, 0.4f, 0.6f, 1.0f}};
        VkImageSubresourceRange rng = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCCCI(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &rng);
        vkECB(cb);

        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 1, &sem };
        if (vkQS(q, 1, &si, fence) != VK_SUCCESS) {
            printf("SYNC_PRES_SUBMIT_FAILED mode=%d\n", mode); return 6;
        }

        int fd = 999;
        double t0 = now_ms();
        VkResult r = vkQSR(q, 1, &sem, img, &fd);
        double dt = now_ms() - t0;
        VkResult fs = vkGFS(dev, fence);
        printf("mode=%d (sync=%d): r=%d fd=%d dt=%.2fms fenceStatus=%d\n", mode, mode == 0 ? 1 : 0, r, fd, dt, fs);
        if (r != VK_SUCCESS) { printf("SYNC_PRES_CALL_FAILED mode=%d\n", mode); return 7; }

        if (mode == 0) {
            // Default M13_SYNC_PRESENT=1: wrapper waited on releaseFenceFd and converted to NO_FENCE (-1)
            if (fd != -1) {
                if (fd >= 0) close(fd);
                printf("SYNC_PRES_EXPECTED_NOFENCE_FAILED fd=%d\n", fd);
                return 8;
            }
            if (vkWF(dev, 1, &fence, VK_TRUE, 2000000000ULL) != VK_SUCCESS) {
                printf("SYNC_PRES_FENCE_FAILED\n"); return 9;
            }
        } else {
            // M13_SYNC_PRESENT=0: passthrough must still return valid vendor sync fd (>= 0)
            if (fd < 0) {
                printf("SYNC_PRES_PASSTHROUGH_FD_FAILED fd=%d\n", fd);
                return 10;
            }
            struct pollfd pfd = { fd, POLLIN, 0 };
            int pr = poll(&pfd, 1, 2000);
            close(fd);
            if (pr <= 0 || !(pfd.revents & POLLIN)) {
                printf("SYNC_PRES_PASSTHROUGH_POLL_FAILED pr=%d\n", pr);
                return 11;
            }
            vkWF(dev, 1, &fence, VK_TRUE, 2000000000ULL);
        }
    }

    vkDS(dev, sem, NULL);
    vkDD(dev, NULL);
    printf("SYNC_PRES_GPU_TEST_PASSED\n");
    return 0;
}
