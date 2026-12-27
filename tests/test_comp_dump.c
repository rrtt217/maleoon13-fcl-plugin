#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    void *lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)dlsym(lh, "vkCreateInstance");
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lh, "vkGetInstanceProcAddr");
    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)dlsym(lh, "vkEnumeratePhysicalDevices");
    PFN_vkCreateDevice vkCD = (PFN_vkCreateDevice)dlsym(lh, "vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)dlsym(lh, "vkGetDeviceProcAddr");
    VkInstance inst=NULL;
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "cd", 1, "none", 0, VK_API_VERSION_1_1 };
    vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,NULL,0,&app,0,NULL,0,NULL},NULL,&inst);
    uint32_t n=1; VkPhysicalDevice pd=NULL; vkEPD(inst,&n,&pd);
    float prio=1.0f; VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDevice dev=NULL;
    vkCD(pd,&(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,NULL,0,1,&qci,0,NULL,0,NULL,NULL},NULL,&dev);
    PFN_vkCreateShaderModule mkSM = (PFN_vkCreateShaderModule)gdpa(dev, "vkCreateShaderModule");
    PFN_vkCreateComputePipelines cCP = (PFN_vkCreateComputePipelines)gdpa(dev, "vkCreateComputePipelines");

    FILE *f = fopen("read_img.spv","rb");
    fseek(f,0,SEEK_END); long sz=ftell(f); fseek(f,0,SEEK_SET);
    uint32_t *c = malloc(sz); fread(c,1,sz,f); fclose(f);
    VkShaderModule sm=NULL;
    mkSM(dev,&(VkShaderModuleCreateInfo){VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,NULL,0,sz,c},NULL,&sm);
    VkDescriptorSetLayoutBinding b0[2] = {
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    ((PFN_vkCreateDescriptorSetLayout)gdpa(dev, "vkCreateDescriptorSetLayout"))(
        dev, &(VkDescriptorSetLayoutCreateInfo){VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 2, b0}, NULL, &dsl);
    VkPipelineLayout pl=NULL;
    ((PFN_vkCreatePipelineLayout)gdpa(dev,"vkCreatePipelineLayout"))(
        dev,&(VkPipelineLayoutCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 0, NULL},NULL,&pl);

    // 1) Batch fast-path (all valid)
    VkComputePipelineCreateInfo okCpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    okCpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; okCpi.stage.module = sm; okCpi.stage.pName = "main"; okCpi.layout = pl;
    VkPipeline okPipe = VK_NULL_HANDLE;
    VkResult rOk = cCP(dev, VK_NULL_HANDLE, 1, &okCpi, NULL, &okPipe);
    printf("single ok compute r=%d pipe=%p\n", rOk, (void*)okPipe);

    // 2) Mixed batch (1 valid + 1 invalid entry -> fallback dump)
    VkComputePipelineCreateInfo cpi[2] = {
        { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO },
        { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO },
    };
    cpi[0].stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cpi[0].stage.module = sm; cpi[0].stage.pName = "main"; cpi[0].layout = pl;
    cpi[1].stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cpi[1].stage.module = sm; cpi[1].stage.pName = "definitely_nonexistent_entry_123"; cpi[1].layout = pl;
    VkPipeline p[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkResult r = cCP(dev, VK_NULL_HANDLE, 2, cpi, NULL, p);
    printf("batch compute (1 ok + 1 fail) r=%d p0=%p p1=%p\n", r, (void*)p[0], (void*)p[1]);
    return (rOk == VK_SUCCESS && okPipe != VK_NULL_HANDLE && r != VK_SUCCESS && p[0] != VK_NULL_HANDLE && p[1] == VK_NULL_HANDLE) ? 0 : 1;
}
