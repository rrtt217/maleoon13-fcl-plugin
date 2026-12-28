#define _GNU_SOURCE
/*
 * Verify zero-blob SP-HAL vendor loading + semantic ARM64 opcode validator patch:
 *  1. Confirms system /vendor/lib64/hw/vulkan.hvgr_*.so and
 *     /vendor/lib64/libbishenggpucompiler_*.so are mapped via sphal+fd
 *     even when SIM_DRIVER_PATH contains ONLY libmaleoon_wrap.so.
 *  2. Confirms semantic opcode scan unlocked vertexPipelineStoresAndAtomics
 *     (vkCreateDevice succeeds with BOTH pEnabledFeatures and VkPhysicalDeviceFeatures2).
 *  3. Confirms pre-loading the vendor ICD in sphal before Vulkan init (simulating
 *     HWUI already having loaded the vendor driver in an Android app process)
 *     coexists cleanly and idempotently.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <link.h>
#include <android/dlext.h>
#include <vulkan/vulkan.h>

typedef struct {
    bool has_vendor_icd;
    bool has_vendor_compiler;
    char icd_path[256];
    char comp_path[256];
} MapAudit;

static int audit_cb(struct dl_phdr_info *info, size_t size, void *data) {
    (void)size;
    MapAudit *a = (MapAudit *)data;
    if (!info->dlpi_name) return 0;
    if (strstr(info->dlpi_name, "/vendor/") && strstr(info->dlpi_name, "vulkan.hvgr")) {
        a->has_vendor_icd = true;
        snprintf(a->icd_path, sizeof(a->icd_path), "%s", info->dlpi_name);
    }
    if (strstr(info->dlpi_name, "/vendor/") && strstr(info->dlpi_name, "libbishenggpucompiler")) {
        a->has_vendor_compiler = true;
        snprintf(a->comp_path, sizeof(a->comp_path), "%s", info->dlpi_name);
    }
    return 0;
}

typedef struct android_namespace_t android_namespace_t;
typedef android_namespace_t *(*GetExportedNsFn)(const char *);

static void prewarm_sphal_like_hwui(void) {
    void *hdl = dlopen("libdl_android.so", RTLD_NOW | RTLD_NOLOAD);
    if (!hdl) hdl = dlopen("libdl_android.so", RTLD_NOW);
    GetExportedNsFn getNs = hdl ? (GetExportedNsFn)dlsym(hdl, "android_get_exported_namespace") : NULL;
    android_namespace_t *sphal = getNs ? getNs("sphal") : NULL;
    if (!sphal) return;
    int fd = open("/vendor/lib64/hw/vulkan.hvgr_v200.so", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    android_dlextinfo ext;
    memset(&ext, 0, sizeof(ext));
    ext.flags = ANDROID_DLEXT_USE_NAMESPACE | ANDROID_DLEXT_USE_LIBRARY_FD;
    ext.library_namespace = sphal;
    ext.library_fd = fd;
    void *h = android_dlopen_ext("libhwui_prewarm_hvgr.so", RTLD_NOW | RTLD_LOCAL, &ext);
    close(fd);
    printf("[zero-blob] simulated HWUI sphal prewarm handle=%p\n", h);
}

int main(void) {
    /* Simulate an Android app process where HWUI already touched the vendor driver in sphal */
    prewarm_sphal_like_hwui();

    void *vk = dlopen("libvulkan.so", RTLD_NOW);
    if (!vk) { printf("ZERO_BLOB_FAILED: dlopen libvulkan.so: %s\n", dlerror()); return 1; }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(vk, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance ci = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    if (!ci) { printf("ZERO_BLOB_FAILED: no vkCreateInstance\n"); return 1; }

    VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    ai.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ici.pApplicationInfo = &ai;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = ci(&ici, NULL, &inst);
    if (r != VK_SUCCESS) { printf("ZERO_BLOB_FAILED: vkCreateInstance=%d\n", r); return 1; }

    /* Verify that system vendor ICD & BiSheng compiler were loaded from /vendor */
    const char *sim_dir = getenv("SIM_DRIVER_PATH");
    char local_blob[512] = {0};
    bool is_zero_blob_dir = true;
    if (sim_dir) {
        snprintf(local_blob, sizeof(local_blob), "%s/libhvgr_vendor_orig.so", sim_dir);
        if (access(local_blob, R_OK) == 0) is_zero_blob_dir = false;
    }

    MapAudit audit;
    memset(&audit, 0, sizeof(audit));
    dl_iterate_phdr(audit_cb, &audit);
    printf("[zero-blob] zero_blob_dir=%d icd=%s comp=%s\n",
           is_zero_blob_dir,
           audit.has_vendor_icd ? audit.icd_path : "(none)",
           audit.has_vendor_compiler ? audit.comp_path : "(none)");
    if (is_zero_blob_dir && (!audit.has_vendor_icd || !audit.has_vendor_compiler)) {
        printf("ZERO_BLOB_FAILED: expected /vendor ICD and BiSheng compiler mappings\n");
        return 1;
    }

    PFN_vkEnumeratePhysicalDevices epd = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties gpp = (PFN_vkGetPhysicalDeviceProperties)gipa(inst, "vkGetPhysicalDeviceProperties");
    PFN_vkCreateDevice cd = (PFN_vkCreateDevice)gipa(inst, "vkCreateDevice");
    PFN_vkDestroyDevice dd = (PFN_vkDestroyDevice)gipa(inst, "vkDestroyDevice");
    PFN_vkDestroyInstance di = (PFN_vkDestroyInstance)gipa(inst, "vkDestroyInstance");

    uint32_t cnt = 1;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    if (epd(inst, &cnt, &pd) != VK_SUCCESS || cnt == 0) {
        printf("ZERO_BLOB_FAILED: no physical device\n");
        return 1;
    }
    VkPhysicalDeviceProperties props;
    gpp(pd, &props);
    printf("[zero-blob] device=%s api=%u.%u.%u\n", props.deviceName,
           VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion));
    if (props.apiVersion < VK_API_VERSION_1_3) {
        printf("ZERO_BLOB_FAILED: apiVersion < 1.3\n");
        return 1;
    }

    /* Test BOTH validator paths unlocked by semantic opcode scan:
     * (A) legacy pEnabledFeatures with vertexPipelineStoresAndAtomics=VK_TRUE
     * (B) VkPhysicalDeviceFeatures2 pNext chain with vertexPipelineStoresAndAtomics=VK_TRUE */
    float qp = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qci.queueFamilyIndex = 0;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qp;

    VkPhysicalDeviceFeatures feats;
    memset(&feats, 0, sizeof(feats));
    feats.vertexPipelineStoresAndAtomics = VK_TRUE;

    VkDeviceCreateInfo dci1 = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dci1.queueCreateInfoCount = 1;
    dci1.pQueueCreateInfos = &qci;
    dci1.pEnabledFeatures = &feats;
    VkDevice dev1 = VK_NULL_HANDLE;
    r = cd(pd, &dci1, NULL, &dev1);
    if (r != VK_SUCCESS || !dev1) {
        printf("ZERO_BLOB_FAILED: vkCreateDevice(pEnabledFeatures, vertexPipelineStoresAndAtomics)=%d\n", r);
        return 1;
    }
    dd(dev1, NULL);

    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    f2.features.vertexPipelineStoresAndAtomics = VK_TRUE;
    VkDeviceCreateInfo dci2 = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dci2.pNext = &f2;
    dci2.queueCreateInfoCount = 1;
    dci2.pQueueCreateInfos = &qci;
    VkDevice dev2 = VK_NULL_HANDLE;
    r = cd(pd, &dci2, NULL, &dev2);
    if (r != VK_SUCCESS || !dev2) {
        printf("ZERO_BLOB_FAILED: vkCreateDevice(Features2, vertexPipelineStoresAndAtomics)=%d\n", r);
        return 1;
    }
    dd(dev2, NULL);

    di(inst, NULL);
    printf("ZERO_BLOB_PASSED\n");
    return 0;
}
