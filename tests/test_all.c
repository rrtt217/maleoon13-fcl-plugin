#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

static void *lh;
#define LD(t, n) t n = (t)dlsym(lh, #n)
static VkInstance inst;
static VkPhysicalDevice pd;
static VkDevice dev;
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
static PFN_vkEnumerateDeviceExtensionProperties gEnumDevExt;
static VkPhysicalDeviceMemoryProperties mp;

#define GD(t, n) t p_##n = (t)gdpa(dev, #n); if(!p_##n){ printf("missing device proc %s\n", #n); return 2; }

static int has_ext(const char *name) {
    uint32_t c = 0; gEnumDevExt(pd, NULL, &c, NULL);
    VkExtensionProperties *e = calloc(c, sizeof(VkExtensionProperties));
    gEnumDevExt(pd, NULL, &c, e);
    int ok = 0;
    for (uint32_t i=0;i<c;i++) if (!strcmp(e[i].extensionName, name)) ok = 1;
    free(e); return ok;
}

static int pick_mem(uint32_t bits, uint32_t flags) {
    for (int i=0;i<mp.memoryTypeCount;i++) if ((bits & (1u<<i)) && (mp.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return -1;
}

static uint32_t* read_spv(const char *p, size_t *sz) {
    FILE *f = fopen(p, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint32_t *b = malloc(n); fread(b, 1, n, f); fclose(f); *sz = n; return b;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!lh) { printf("system libvulkan dlopen failed\n"); return 1; }
    LD(PFN_vkCreateInstance, vkCreateInstance);
    LD(PFN_vkGetInstanceProcAddr, vkGetInstanceProcAddr);
    LD(PFN_vkEnumerateInstanceVersion, vkEnumerateInstanceVersion);
    LD(PFN_vkGetPhysicalDeviceProperties2, vkGetPhysicalDeviceProperties2);
    LD(PFN_vkGetPhysicalDeviceFeatures2, vkGetPhysicalDeviceFeatures2);
    LD(PFN_vkEnumerateDeviceExtensionProperties, vkEnumerateDeviceExtensionProperties);
    gEnumDevExt = vkEnumerateDeviceExtensionProperties;
    LD(PFN_vkEnumeratePhysicalDevices, vkEnumeratePhysicalDevices);
    LD(PFN_vkGetPhysicalDeviceMemoryProperties, vkGetPhysicalDeviceMemoryProperties);
    LD(PFN_vkCreateDevice, vkCreateDevice);
    LD(PFN_vkGetDeviceProcAddr, vkGetDeviceProcAddr);

    uint32_t instVer = 0; vkEnumerateInstanceVersion(&instVer);
    printf("checker: Instance reports Vulkan %u.%u.%u\n", VK_API_VERSION_MAJOR(instVer), VK_API_VERSION_MINOR(instVer), VK_API_VERSION_PATCH(instVer));
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "FCL", 1, "none", 0, instVer };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL };
    VkResult r = vkCreateInstance(&ici, NULL, &inst);
    printf("vkCreateInstance r=%d\n", r);
    if (r) return 1;
    gipa = vkGetInstanceProcAddr;
    uint32_t n = 1; vkEnumeratePhysicalDevices(inst, &n, &pd);
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
    vkGetPhysicalDeviceProperties2(pd, &p2);
    printf("checker: device %s reports Vulkan %u.%u.%u\n", p2.properties.deviceName,
        VK_API_VERSION_MAJOR(p2.properties.apiVersion), VK_API_VERSION_MINOR(p2.properties.apiVersion), VK_API_VERSION_PATCH(p2.properties.apiVersion));

    const char *extNames[5] = { "VK_KHR_dynamic_rendering", "VK_KHR_push_descriptor", "VK_KHR_synchronization2", "VK_EXT_vertex_attribute_divisor", "VK_KHR_swapchain" };
    for (int i=0;i<5;i++) printf("  EXT %-34s : %s\n", extNames[i], has_ext(extNames[i]) ? "SUPPORTED" : "missing");

    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT featDiv = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR featDyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, &featDiv };
    VkPhysicalDeviceSynchronization2FeaturesKHR featSync2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, &featDyn };
    VkPhysicalDeviceHostQueryResetFeatures featHostQuery = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES, &featSync2 };
    VkPhysicalDeviceTimelineSemaphoreFeatures featTimeline = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, &featHostQuery };
    VkPhysicalDeviceShaderDrawParametersFeatures featShaderDraw = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES, &featTimeline };
    VkPhysicalDeviceFeatures2 feat2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &featShaderDraw };
    vkGetPhysicalDeviceFeatures2(pd, &feat2);
    printf("  features: multiDraw=%u fillMode=%u firstInst=%u aniso=%u drawParam=%u tls=%u hostQR=%u sync2=%u dynRend=%u divisor=%u\n",
        feat2.features.multiDrawIndirect, feat2.features.fillModeNonSolid, feat2.features.drawIndirectFirstInstance, feat2.features.samplerAnisotropy,
        featShaderDraw.shaderDrawParameters, featTimeline.timelineSemaphore, featHostQuery.hostQueryReset, featSync2.synchronization2,
        featDyn.dynamicRendering, featDiv.vertexAttributeInstanceRateDivisor);

    VkPhysicalDevicePushDescriptorPropertiesKHR pdProps = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR };
    VkPhysicalDeviceProperties2 p2b = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &pdProps };
    vkGetPhysicalDeviceProperties2(pd, &p2b);
    printf("maxPushDescriptors=%u\n", pdProps.maxPushDescriptors);

    // Create device enabling unlocked extensions + native synchronization2
    const char *enEx[] = { "VK_KHR_dynamic_rendering", "VK_KHR_push_descriptor", "VK_KHR_synchronization2" };
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &dyn, 0, 1, &qci, 0, NULL, 3, enEx, NULL };
    r = vkCreateDevice(pd, &dci, NULL, &dev);
    printf("vkCreateDevice(enable dyn_rend + push_desc + sync2) r=%d dev=%p\n", r, (void*)dev);
    if (r) return 2;
    gdpa = vkGetDeviceProcAddr;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);

    // ---- TEST A: dynamic rendering clear pixel via loader ----
    GD(PFN_vkCreateImage, vkCreateImage); GD(PFN_vkGetImageMemoryRequirements, vkGetImageMemoryRequirements);
    GD(PFN_vkAllocateMemory, vkAllocateMemory); GD(PFN_vkBindImageMemory, vkBindImageMemory);
    GD(PFN_vkCreateImageView, vkCreateImageView); GD(PFN_vkCreateBuffer, vkCreateBuffer);
    GD(PFN_vkGetBufferMemoryRequirements, vkGetBufferMemoryRequirements); GD(PFN_vkBindBufferMemory, vkBindBufferMemory);
    GD(PFN_vkCreateCommandPool, vkCreateCommandPool); GD(PFN_vkAllocateCommandBuffers, vkAllocateCommandBuffers);
    GD(PFN_vkBeginCommandBuffer, vkBeginCommandBuffer); GD(PFN_vkEndCommandBuffer, vkEndCommandBuffer);
    GD(PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier); GD(PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer);
    GD(PFN_vkGetDeviceQueue, vkGetDeviceQueue); GD(PFN_vkCreateFence, vkCreateFence);
    GD(PFN_vkQueueSubmit, vkQueueSubmit); GD(PFN_vkWaitForFences, vkWaitForFences);
    GD(PFN_vkMapMemory, vkMapMemory);
    PFN_vkCmdBeginRenderingKHR fnBeginR = (PFN_vkCmdBeginRenderingKHR)gdpa(dev, "vkCmdBeginRenderingKHR");
    PFN_vkCmdEndRenderingKHR fnEndR = (PFN_vkCmdEndRenderingKHR)gdpa(dev, "vkCmdEndRenderingKHR");

    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM; ii.extent.width=64; ii.extent.height=64; ii.extent.depth=1;
    ii.mipLevels=1; ii.arrayLayers=1; ii.samples=VK_SAMPLE_COUNT_1_BIT; ii.tiling=VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkImage img; p_vkCreateImage(dev, &ii, NULL, &img);
    VkMemoryRequirements mr; p_vkGetImageMemoryRequirements(dev, img, &mr);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, pick_mem(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
    VkDeviceMemory imem; p_vkAllocateMemory(dev, &mai, NULL, &imem); p_vkBindImageMemory(dev, img, imem, 0);
    VkImageViewCreateInfo ivci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    ivci.image=img; ivci.viewType=VK_IMAGE_VIEW_TYPE_2D; ivci.format=VK_FORMAT_R8G8B8A8_UNORM;
    ivci.components.r=ivci.components.g=ivci.components.b=ivci.components.a=VK_COMPONENT_SWIZZLE_IDENTITY;
    ivci.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT; ivci.subresourceRange.levelCount=1; ivci.subresourceRange.layerCount=1;
    VkImageView iv; p_vkCreateImageView(dev, &ivci, NULL, &iv);

    VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 64*64*4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL };
    VkBuffer buf; p_vkCreateBuffer(dev, &bci, NULL, &buf);
    VkMemoryRequirements bmr; p_vkGetBufferMemoryRequirements(dev, buf, &bmr);
    VkDeviceMemory bmem; p_vkAllocateMemory(dev, &(VkMemoryAllocateInfo){VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,NULL,bmr.size,pick_mem(bmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)}, NULL, &bmem);
    p_vkBindBufferMemory(dev, buf, bmem, 0);

    VkCommandPool pool; VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, 0, 0 };
    p_vkCreateCommandPool(dev, &cpci, NULL, &pool);
    VkCommandBuffer cb; VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    p_vkAllocateCommandBuffers(dev, &cbai, &cb);
    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    p_vkBeginCommandBuffer(cb, &cbi);
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImageMemoryBarrier bar = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    bar.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; bar.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; bar.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    bar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; bar.image = img; bar.subresourceRange = range;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
    VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    att.imageView = iv; att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.clearValue.color.float32[0]=0.2f; att.clearValue.color.float32[1]=0.4f; att.clearValue.color.float32[2]=0.6f; att.clearValue.color.float32[3]=1.0f;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent.width=64; ri.renderArea.extent.height=64; ri.layerCount=1; ri.colorAttachmentCount=1; ri.pColorAttachments=&att;
    fnBeginR(cb, &ri); fnEndR(cb);
    VkImageMemoryBarrier bar2 = bar;
    bar2.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; bar2.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    bar2.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; bar2.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar2);
    VkBufferImageCopy bic = {0}; bic.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bic.imageSubresource.layerCount=1; bic.imageExtent.width=64; bic.imageExtent.height=64; bic.imageExtent.depth=1;
    p_vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &bic);
    p_vkEndCommandBuffer(cb);
    VkQueue q; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkFence f; VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; p_vkCreateFence(dev, &fci, NULL, &f);
    p_vkQueueSubmit(q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO,NULL,0,NULL,NULL,1,&cb,0,NULL}, f);
    p_vkWaitForFences(dev, 1, &f, VK_TRUE, 5000000000ULL);
    volatile unsigned char *pix = NULL; p_vkMapMemory(dev, bmem, 0, 256, 0, (void**)&pix);
    printf("TEST A (dynamic rendering clear): pixel=(%u,%u,%u,%u) expect (51,102,153,255)\n", pix[0], pix[1], pix[2], pix[3]);
    int okA = (pix[0]==51 && pix[1]==102 && pix[2]==153 && pix[3]==255);

    // ---- TEST B: push_descriptor emulation in compute with mixed set0/set1, multiple pushes & CB reset ----
    GD(PFN_vkCreateDescriptorSetLayout, vkCreateDescriptorSetLayout);
    GD(PFN_vkCreatePipelineLayout, vkCreatePipelineLayout);
    GD(PFN_vkCreateDescriptorPool, vkCreateDescriptorPool);
    GD(PFN_vkAllocateDescriptorSets, vkAllocateDescriptorSets);
    GD(PFN_vkCreateShaderModule, vkCreateShaderModule);
    GD(PFN_vkCreateComputePipelines, vkCreateComputePipelines);
    GD(PFN_vkCmdBindPipeline, vkCmdBindPipeline);
    GD(PFN_vkCmdBindDescriptorSets, vkCmdBindDescriptorSets);
    GD(PFN_vkCmdPushDescriptorSetKHR, vkCmdPushDescriptorSetKHR);
    GD(PFN_vkCmdPushConstants, vkCmdPushConstants);
    GD(PFN_vkCmdDispatch, vkCmdDispatch);
    GD(PFN_vkUpdateDescriptorSets, vkUpdateDescriptorSets);
    GD(PFN_vkResetCommandBuffer, vkResetCommandBuffer);
    GD(PFN_vkDestroyFence, vkDestroyFence); GD(PFN_vkResetFences, vkResetFences);

    if (!p_vkCmdPushDescriptorSetKHR) { printf("TEST B missing push func ptr\n"); return 3; }

    // set0 normal layout
    VkDescriptorSetLayoutBinding b0 = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo sl0i = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    sl0i.bindingCount = 1; sl0i.pBindings = &b0;
    VkDescriptorSetLayout sl0; p_vkCreateDescriptorSetLayout(dev, &sl0i, NULL, &sl0);

    // set1 push layout with uniform buffer, storage buffer, combined sampler
    VkDescriptorSetLayoutBinding pb[3] = {
        { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
        { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
    };
    VkDescriptorSetLayoutCreateInfo slp = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    slp.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    slp.bindingCount = 3; slp.pBindings = pb;
    VkDescriptorSetLayout slpHandle; p_vkCreateDescriptorSetLayout(dev, &slp, NULL, &slpHandle);

    VkDescriptorSetLayout setLayouts[2] = { sl0, slpHandle };
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 2; pli.pSetLayouts = setLayouts;
    VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 };
    pli.pushConstantRangeCount = 1; pli.pPushConstantRanges = &pcr;
    VkPipelineLayout pl; p_vkCreatePipelineLayout(dev, &pli, NULL, &pl);

    // host buffers: normal output storage buffer (128 bytes), push uniform (2 buffers), push storage
    VkBufferCreateInfo bb = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL };
    VkBuffer outB, uB1, uB2, sB;
    p_vkCreateBuffer(dev, &bb, NULL, &outB); p_vkCreateBuffer(dev, &bb, NULL, &uB1); p_vkCreateBuffer(dev, &bb, NULL, &uB2); p_vkCreateBuffer(dev, &bb, NULL, &sB);
    VkMemoryRequirements rOut, rU1, rU2, rS;
    p_vkGetBufferMemoryRequirements(dev, outB, &rOut); p_vkGetBufferMemoryRequirements(dev, uB1, &rU1);
    p_vkGetBufferMemoryRequirements(dev, uB2, &rU2); p_vkGetBufferMemoryRequirements(dev, sB, &rS);
    VkMemoryAllocateInfo am = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, rOut.size, pick_mem(rOut.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
    VkDeviceMemory mOut, mU1, mU2, mS;
    p_vkAllocateMemory(dev, &am, NULL, &mOut); am.allocationSize=rU1.size; p_vkAllocateMemory(dev, &am, NULL, &mU1);
    am.allocationSize=rU2.size; p_vkAllocateMemory(dev, &am, NULL, &mU2); am.allocationSize=rS.size; p_vkAllocateMemory(dev, &am, NULL, &mS);
    p_vkBindBufferMemory(dev, outB, mOut, 0); p_vkBindBufferMemory(dev, uB1, mU1, 0); p_vkBindBufferMemory(dev, uB2, mU2, 0); p_vkBindBufferMemory(dev, sB, mS, 0);
    volatile uint32_t *ov = NULL; uint32_t *u1, *u2, *sv;
    p_vkMapMemory(dev, mU1, 0, 256, 0, (void**)&u1); p_vkMapMemory(dev, mU2, 0, 256, 0, (void**)&u2);
    p_vkMapMemory(dev, mS, 0, 256, 0, (void**)&sv); uint32_t *ovTmp = NULL; p_vkMapMemory(dev, mOut, 0, 256, 0, (void**)&ovTmp); ov = ovTmp;
    memset(ov, 0, 256);
    u1[0] = 3; u1[1] = 5;      // first push: *3 + 5
    u2[0] = 10; u2[1] = 1;     // second push: *10 + 1
    for (int i=0;i<16;i++) sv[i] = (i==3) ? 100 : 1; // vals[3]=100

    // R32_UINT 4x4 sampled image with value 7 + sampler
    VkImageCreateInfo ti = ii; ti.format = VK_FORMAT_R32_UINT; ti.extent.width=4; ti.extent.height=4;
    ti.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage timg; p_vkCreateImage(dev, &ti, NULL, &timg);
    VkMemoryRequirements tmr; p_vkGetImageMemoryRequirements(dev, timg, &tmr);
    am.allocationSize = tmr.size; am.memoryTypeIndex = pick_mem(tmr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory tm; p_vkAllocateMemory(dev, &am, NULL, &tm); p_vkBindImageMemory(dev, timg, tm, 0);
    VkImageViewCreateInfo tivi = ivci; tivi.image = timg; tivi.format = VK_FORMAT_R32_UINT;
    VkImageView tiv; p_vkCreateImageView(dev, &tivi, NULL, &tiv);
    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    PFN_vkCreateSampler fCS = (PFN_vkCreateSampler)gdpa(dev, "vkCreateSampler");
    PFN_vkCmdClearColorImage fCC = (PFN_vkCmdClearColorImage)gdpa(dev, "vkCmdClearColorImage");
    VkSampler samp; fCS(dev, &sci, NULL, &samp);
    // upload value 7 via host-visible linear image or clear? clear R32_UINT via vkCmdClearColorImage with uint32[0]=7!
    // clear timg to 7 inside command buffer before layout transition to shader read
    // (do in separate small command buffer first)
    VkCommandBuffer cbUp; VkCommandBufferAllocateInfo cbai2 = cbai; cbai2.commandBufferCount=1; // allocate below in same pool after freeing? use new CB handle
    p_vkAllocateCommandBuffers(dev, &cbai, &cbUp); // reuses cb? cbai same commandBufferCount=1 alloc NEW cb handle

    // allocate set0 descriptor set from normal pool
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 };
    VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpci.maxSets = 4; dpci.poolSizeCount = 1; dpci.pPoolSizes = &ps;
    VkDescriptorPool dpool; p_vkCreateDescriptorPool(dev, &dpci, NULL, &dpool);
    VkDescriptorSetAllocateInfo dsai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dsai.descriptorPool = dpool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &sl0;
    VkDescriptorSet set0; p_vkAllocateDescriptorSets(dev, &dsai, &set0);
    VkDescriptorBufferInfo dbi = { outB, 0, 256 };
    VkWriteDescriptorSet wd = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    wd.dstSet = set0; wd.dstBinding = 0; wd.descriptorCount = 1; wd.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; wd.pBufferInfo = &dbi;
    p_vkUpdateDescriptorSets(dev, 1, &wd, 0, NULL);

    // compile compute pipeline
    size_t csz; uint32_t *code = read_spv("push_test.spv", &csz);
    VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, csz, code };
    VkShaderModule sm; p_vkCreateShaderModule(dev, &smci, NULL, &sm);
    VkPipelineShaderStageCreateInfo stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; stage.module = sm; stage.pName = "main";
    VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage = stage; cpi.layout = pl;
    VkPipeline pipe = NULL;
    VkResult cpr = p_vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &pipe);
    printf("compute pipeline create r=%d pipe=%p\n", cpr, (void*)pipe);
    if (cpr) return 4;

    // Record CB1: clear timg to 7 -> transition -> bind pipeline & set0 -> push set1 twice -> dispatch twice
    VkCommandBufferBeginInfo cbi1 = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    p_vkBeginCommandBuffer(cb, &cbi1);
    VkImageMemoryBarrier tb = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    tb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; tb.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; tb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    tb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; tb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; tb.image = timg; tb.subresourceRange = range;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &tb);
    VkClearColorValue ccv = { .uint32 = {7,0,0,0} };
    fCC(cb, timg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &ccv, 1, &range);
    VkImageMemoryBarrier tb2 = tb;
    tb2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; tb2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    tb2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; tb2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &tb2);

    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set0, 0, NULL);

    VkDescriptorBufferInfo ubi1 = { uB1, 0, 8 }, ubi2 = { uB2, 0, 8 }, sbi = { sB, 0, 256 };
    VkDescriptorImageInfo ii1 = { samp, tiv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w1[3] = {
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, 0, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &ubi1, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, 0, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &sbi, NULL },
        { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, 0, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii1, NULL, NULL },
    };
    // push 1: mul=3, add=5 -> outv[0] = 100*3 + 5 + 7 = 312
    p_vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1, 3, w1);
    uint32_t idx0 = 0;
    p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx0);
    p_vkCmdDispatch(cb, 1, 1, 1);

    // push 2: mul=10, add=1 -> outv[1] = 100*10 + 1 + 7 = 1008
    w1[0].pBufferInfo = &ubi2;
    p_vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1, 3, w1);
    uint32_t idx1 = 1;
    p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx1);
    p_vkCmdDispatch(cb, 1, 1, 1);
    p_vkEndCommandBuffer(cb);

    VkFence f2; p_vkCreateFence(dev, &fci, NULL, &f2);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL };
    p_vkQueueSubmit(q, 1, &si, f2);
    VkResult wr = p_vkWaitForFences(dev, 1, &f2, VK_TRUE, 5000000000ULL);
    printf("TEST B round1 (two pushes same set in one CB): fence=%d out[0]=%u (expect 312) out[1]=%u (expect 1008)\n", wr, ov[0], ov[1]);
    int okB1 = (wr == VK_SUCCESS && ov[0] == 312 && ov[1] == 1008);

    // Round 2: reset command buffer -> wrapper recycles push sets -> push again with mul=2, add=0 (use uB3? reuse uB1 after changing mapped host mem to 2,0 since fence done!)
    u1[0] = 2; u1[1] = 0;
    p_vkResetCommandBuffer(cb, 0);
    p_vkBeginCommandBuffer(cb, &cbi1);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set0, 0, NULL);
    w1[0].pBufferInfo = &ubi1;
    p_vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 1, 3, w1);
    idx0 = 2; // outv[2] = 100*2 + 0 + 7 = 207
    p_vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &idx0);
    p_vkCmdDispatch(cb, 1, 1, 1);
    p_vkEndCommandBuffer(cb);
    p_vkResetFences(dev, 1, &f2);
    p_vkQueueSubmit(q, 1, &si, f2);
    wr = p_vkWaitForFences(dev, 1, &f2, VK_TRUE, 5000000000ULL);
    printf("TEST B round2 (after CB reset recycling): fence=%d out[2]=%u (expect 207)\n", wr, ov[2]);
    int okB2 = (wr == VK_SUCCESS && ov[2] == 207);

    if (okA && okB1 && okB2) { printf("M13_ALL_GPU_TESTS_PASSED\n"); return 0; }
    printf("M13_TESTS_FAILED A=%d B1=%d B2=%d\n", okA, okB1, okB2);
    return 5;
}
