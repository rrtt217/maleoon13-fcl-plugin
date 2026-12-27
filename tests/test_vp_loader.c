#include <stdio.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    void *h = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    PFN_vkCreateInstance fCI = (PFN_vkCreateInstance)dlsym(h, "vkCreateInstance");
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(h, "vkGetInstanceProcAddr");
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "vp", 1, "none", 0, VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL };
    VkInstance inst=NULL; fCI(&ici, NULL, &inst);
    uint32_t n=1; VkPhysicalDevice pd=NULL;
    ((PFN_vkEnumeratePhysicalDevices)gipa(inst,"vkEnumeratePhysicalDevices"))(inst,&n,&pd);
    PFN_vkGetPhysicalDeviceFeatures fF = (PFN_vkGetPhysicalDeviceFeatures)gipa(inst,"vkGetPhysicalDeviceFeatures");
    VkPhysicalDeviceFeatures f; fF(pd,&f);
    printf("system loader vkGetPhysicalDeviceFeatures vertexStoresAndAtomics = %u\n", f.vertexPipelineStoresAndAtomics);
    float prio=1.0f; VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkPhysicalDeviceFeatures en = f; en.vertexPipelineStoresAndAtomics = VK_TRUE;
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &dyn, 0, 1, &qci, 0, NULL, 0, NULL, &en };
    VkDevice dev=NULL;
    VkResult r = ((PFN_vkCreateDevice)gipa(inst,"vkCreateDevice"))(pd,&dci,NULL,&dev);
    printf("system loader vkCreateDevice(vertexPipelineStoresAndAtomics=1) r=%d dev=%p\n", r, (void*)dev);
    if (r==0 && f.vertexPipelineStoresAndAtomics==1) { printf("VP_LOADER_TEST_PASSED\n"); return 0; }
    return 1;
}
