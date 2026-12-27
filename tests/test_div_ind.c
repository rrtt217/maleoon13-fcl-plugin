#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

static void *lh;
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
static VkPhysicalDeviceMemoryProperties mp;
static int pick_mem(uint32_t bits, uint32_t flags) {
    for (int i=0;i<mp.memoryTypeCount;i++) if ((bits & (1u<<i)) && (mp.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return -1;
}
static uint32_t* read_spv(const char *p, size_t *sz) {
    FILE *f = fopen(p, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint32_t *b = malloc(n); fread(b, 1, n, f); fclose(f); *sz = n; return b;
}
#define LD(t, n) t n = (t)dlsym(lh, #n)
#define GD(t, n) t p_##n = (t)gdpa(dev, #n); if(!p_##n){ printf("missing %s\n", #n); return 2; }

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    LD(PFN_vkCreateInstance, vkCreateInstance); LD(PFN_vkGetInstanceProcAddr, vkGetInstanceProcAddr);
    LD(PFN_vkEnumeratePhysicalDevices, vkEnumeratePhysicalDevices); LD(PFN_vkGetPhysicalDeviceMemoryProperties, vkGetPhysicalDeviceMemoryProperties);
    LD(PFN_vkCreateDevice, vkCreateDevice); LD(PFN_vkGetDeviceProcAddr, vkGetDeviceProcAddr);
    LD(PFN_vkGetPhysicalDeviceFeatures2, vkGetPhysicalDeviceFeatures2);
    LD(PFN_vkEnumerateDeviceExtensionProperties, vkEnumerateDeviceExtensionProperties);

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "div", 1, "none", 0, VK_API_VERSION_1_2 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL };
    VkInstance inst = NULL; vkCreateInstance(&ici, NULL, &inst);
    uint32_t n=1; VkPhysicalDevice pd=NULL; vkEnumeratePhysicalDevices(inst, &n, &pd);
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);

    // check feature bit reported by wrapper
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT df = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &df };
    vkGetPhysicalDeviceFeatures2(pd, &f2);
    printf("queried divisor feature = %u\n", df.vertexAttributeInstanceRateDivisor);

    const char *enEx[] = { "VK_KHR_dynamic_rendering", "VK_EXT_vertex_attribute_divisor" };
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dyn = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, NULL, VK_TRUE };
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &dyn, 0, 1, &qci, 0, NULL, 2, enEx, NULL };
    VkDevice dev = NULL;
    VkResult r = vkCreateDevice(pd, &dci, NULL, &dev);
    printf("vkCreateDevice(divisor) r=%d\n", r);
    if (r) return 1;
    gipa = vkGetInstanceProcAddr; gdpa = vkGetDeviceProcAddr;

    GD(PFN_vkCreateBuffer, vkCreateBuffer); GD(PFN_vkGetBufferMemoryRequirements, vkGetBufferMemoryRequirements);
    GD(PFN_vkAllocateMemory, vkAllocateMemory); GD(PFN_vkBindBufferMemory, vkBindBufferMemory);
    GD(PFN_vkMapMemory, vkMapMemory); GD(PFN_vkCreateImage, vkCreateImage);
    GD(PFN_vkGetImageMemoryRequirements, vkGetImageMemoryRequirements); GD(PFN_vkBindImageMemory, vkBindImageMemory);
    GD(PFN_vkCreateImageView, vkCreateImageView); GD(PFN_vkCreateCommandPool, vkCreateCommandPool);
    GD(PFN_vkAllocateCommandBuffers, vkAllocateCommandBuffers); GD(PFN_vkBeginCommandBuffer, vkBeginCommandBuffer);
    GD(PFN_vkEndCommandBuffer, vkEndCommandBuffer); GD(PFN_vkCmdPipelineBarrier, vkCmdPipelineBarrier);
    GD(PFN_vkCmdCopyImageToBuffer, vkCmdCopyImageToBuffer); GD(PFN_vkCmdCopyBuffer, vkCmdCopyBuffer);
    GD(PFN_vkGetDeviceQueue, vkGetDeviceQueue); GD(PFN_vkCreateFence, vkCreateFence);
    GD(PFN_vkWaitForFences, vkWaitForFences); GD(PFN_vkQueueSubmit, vkQueueSubmit); GD(PFN_vkCreateShaderModule, vkCreateShaderModule);
    GD(PFN_vkCreatePipelineLayout, vkCreatePipelineLayout); GD(PFN_vkCreateGraphicsPipelines, vkCreateGraphicsPipelines);
    GD(PFN_vkCmdBindPipeline, vkCmdBindPipeline); GD(PFN_vkCmdBindVertexBuffers, vkCmdBindVertexBuffers);
    GD(PFN_vkCmdDraw, vkCmdDraw); GD(PFN_vkCmdDrawIndirect, vkCmdDrawIndirect); GD(PFN_vkCmdDrawIndexedIndirect, vkCmdDrawIndexedIndirect); GD(PFN_vkCmdSetViewport, vkCmdSetViewport); GD(PFN_vkCmdSetScissor, vkCmdSetScissor);

    // Two quads in one vertex buffer:
    // vertices 0..5 (top half y in [-0.8, -0.2]) for vkCmdDrawIndirect
    // vertices 6..11 (bottom half y in [+0.2, +0.8]) for vkCmdDrawIndexedIndirect with vertexOffset=6
    float quad[24] = {
        -0.15f,-0.8f,  0.15f,-0.8f,  0.15f,-0.2f,  -0.15f,-0.8f,  0.15f,-0.2f, -0.15f,-0.2f,
        -0.15f, 0.2f,  0.15f, 0.2f,  0.15f, 0.8f,  -0.15f, 0.2f,  0.15f, 0.8f, -0.15f, 0.8f,
    };
    // Instance buffer stride 32 (vec4 instPos, vec4 instColor), 4 elements:
    // E0: x=-0.6, red; E1: x=0.0, green; E2: x=0.0, blue; E3: x=+0.6, yellow
    float instData[32] = {
        -0.6f,0,0,0,  1,0,0,1,
         0.0f,0,0,0,  0,1,0,1,
         0.0f,0,0,0,  0,0,1,1,
         0.6f,0,0,0,  1,1,0,1,
    };
    // Allocate buffers with HOST_VISIBLE to simplify upload (GPU compute reads regardless of host visibility)
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = 256; bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer vbPos, vbInst; p_vkCreateBuffer(dev, &bi, NULL, &vbPos); p_vkCreateBuffer(dev, &bi, NULL, &vbInst);
    VkMemoryRequirements mPos, mInst; p_vkGetBufferMemoryRequirements(dev, vbPos, &mPos); p_vkGetBufferMemoryRequirements(dev, vbInst, &mInst);
    VkMemoryAllocateInfo am = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mPos.size, pick_mem(mPos.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
    VkDeviceMemory mmPos, mmInst; p_vkAllocateMemory(dev, &am, NULL, &mmPos); am.allocationSize = mInst.size; p_vkAllocateMemory(dev, &am, NULL, &mmInst);
    p_vkBindBufferMemory(dev, vbPos, mmPos, 0); p_vkBindBufferMemory(dev, vbInst, mmInst, 0);
    void *p1=NULL, *p2=NULL; p_vkMapMemory(dev, mmPos, 0, 256, 0, &p1); p_vkMapMemory(dev, mmInst, 0, 256, 0, &p2);
    memcpy(p1, quad, sizeof(quad)); memcpy(p2, instData, sizeof(instData));

    // Render target 64x64 R8G8B8A8_UNORM
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM; ii.extent.width=64; ii.extent.height=64; ii.extent.depth=1;
    ii.mipLevels=1; ii.arrayLayers=1; ii.samples=VK_SAMPLE_COUNT_1_BIT; ii.tiling=VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkImage img; p_vkCreateImage(dev, &ii, NULL, &img);
    VkMemoryRequirements imr; p_vkGetImageMemoryRequirements(dev, img, &imr);
    am.allocationSize = imr.size; am.memoryTypeIndex = pick_mem(imr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory imem; p_vkAllocateMemory(dev, &am, NULL, &imem); p_vkBindImageMemory(dev, img, imem, 0);
    VkImageViewCreateInfo ivci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    ivci.image=img; ivci.viewType=VK_IMAGE_VIEW_TYPE_2D; ivci.format=VK_FORMAT_R8G8B8A8_UNORM;
    ivci.components.r=ivci.components.g=ivci.components.b=ivci.components.a=VK_COMPONENT_SWIZZLE_IDENTITY;
    ivci.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT; ivci.subresourceRange.levelCount=1; ivci.subresourceRange.layerCount=1;
    VkImageView iv; p_vkCreateImageView(dev, &ivci, NULL, &iv);

    bi.size = 64*64*4; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer rb; p_vkCreateBuffer(dev, &bi, NULL, &rb);
    VkMemoryRequirements rmr; p_vkGetBufferMemoryRequirements(dev, rb, &rmr);
    am.allocationSize = rmr.size; am.memoryTypeIndex = pick_mem(rmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory rmem; p_vkAllocateMemory(dev, &am, NULL, &rmem); p_vkBindBufferMemory(dev, rb, rmem, 0);

    // Pipeline with divisor=2 on binding 1
    size_t vsz, fsz; uint32_t *vc = read_spv("div_v.spv", &vsz), *fc = read_spv("div_f.spv", &fsz);
    VkShaderModuleCreateInfo smci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smci.codeSize = vsz; smci.pCode = vc; VkShaderModule smv; p_vkCreateShaderModule(dev, &smci, NULL, &smv);
    smci.codeSize = fsz; smci.pCode = fc; VkShaderModule smf; p_vkCreateShaderModule(dev, &smci, NULL, &smf);

    VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    VkPipelineLayout pl; p_vkCreatePipelineLayout(dev, &plci, NULL, &pl);

    VkVertexInputBindingDescription vbd[2] = {
        { 0, 8, VK_VERTEX_INPUT_RATE_VERTEX },
        { 1, 32, VK_VERTEX_INPUT_RATE_INSTANCE },
    };
    VkVertexInputAttributeDescription vad[3] = {
        { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
        { 1, 1, VK_FORMAT_R32G32_SFLOAT, 0 },
        { 2, 1, VK_FORMAT_R32G32_SFLOAT, 16 },
    };
    VkVertexInputBindingDivisorDescriptionEXT divs[1] = { { 1, 2 } };
    VkPipelineVertexInputDivisorStateCreateInfoEXT divState = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT, NULL, 1, divs };
    VkPipelineVertexInputStateCreateInfo visci = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, &divState };
    visci.vertexBindingDescriptionCount = 2; visci.pVertexBindingDescriptions = vbd;
    visci.vertexAttributeDescriptionCount = 3; visci.pVertexAttributeDescriptions = vad;

    VkPipelineInputAssemblyStateCreateInfo iasci = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    iasci.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vsci = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vsci.viewportCount = 1; vsci.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rsci = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rsci.polygonMode = VK_POLYGON_MODE_FILL; rsci.cullMode = VK_CULL_MODE_NONE; rsci.frontFace = VK_FRONT_FACE_CLOCKWISE; rsci.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo msci = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    msci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo dssci = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    VkPipelineColorBlendAttachmentState cbas = {0}; cbas.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cbsci = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cbsci.attachmentCount = 1; cbsci.pAttachments = &cbas;
    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dsc = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dsc.dynamicStateCount = 2; dsc.pDynamicStates = dynStates;
    VkFormat colFmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo prci = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    prci.colorAttachmentCount = 1; prci.pColorAttachmentFormats = &colFmt;

    VkPipelineShaderStageCreateInfo stages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, smv, "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, smf, "main", NULL },
    };
    VkGraphicsPipelineCreateInfo gpci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &prci };
    gpci.stageCount = 2; gpci.pStages = stages; gpci.pVertexInputState = &visci; gpci.pInputAssemblyState = &iasci;
    gpci.pViewportState = &vsci; gpci.pRasterizationState = &rsci; gpci.pMultisampleState = &msci;
    gpci.pDepthStencilState = &dssci; gpci.pColorBlendState = &cbsci; gpci.pDynamicState = &dsc;
    gpci.layout = pl; gpci.renderPass = VK_NULL_HANDLE;
    VkPipeline pipe = NULL;
    r = p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe);
    printf("divisor pipeline create r=%d pipe=%p\n", r, (void*)pipe);
    if (r) return 2;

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

    PFN_vkCmdBeginRenderingKHR fnBeginR = (PFN_vkCmdBeginRenderingKHR)gdpa(dev, "vkCmdBeginRenderingKHR");
    PFN_vkCmdEndRenderingKHR fnEndR = (PFN_vkCmdEndRenderingKHR)gdpa(dev, "vkCmdEndRenderingKHR");
    VkRenderingAttachmentInfo att = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    att.imageView = iv; att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.clearValue.color.float32[0]=0; att.clearValue.color.float32[1]=0; att.clearValue.color.float32[2]=0; att.clearValue.color.float32[3]=1;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent.width=64; ri.renderArea.extent.height=64; ri.layerCount=1; ri.colorAttachmentCount=1; ri.pColorAttachments=&att;
    fnBeginR(cb, &ri);
    VkViewport vp = { 0, 0, 64, 64, 0, 1 }; VkRect2D sc = { {0,0}, {64,64} };
    p_vkCmdSetViewport(cb, 0, 1, &vp); p_vkCmdSetScissor(cb, 0, 1, &sc);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkBuffer bufs[2] = { vbPos, vbInst }; VkDeviceSize offs[2] = { 0, 0 };
    p_vkCmdBindVertexBuffers(cb, 0, 2, bufs, offs);
    VkBufferCreateInfo ibi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO }; ibi.size=256; ibi.usage=VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer indB; p_vkCreateBuffer(dev,&ibi,NULL,&indB);
    VkMemoryRequirements imr2; p_vkGetBufferMemoryRequirements(dev,indB,&imr2);
    am.allocationSize=imr2.size; am.memoryTypeIndex=pick_mem(imr2.memoryTypeBits,3);
    VkDeviceMemory indM; p_vkAllocateMemory(dev,&am,NULL,&indM); p_vkBindBufferMemory(dev,indB,indM,0);
    uint32_t *ip=NULL; p_vkMapMemory(dev,indM,0,256,0,(void**)&ip);
    // Top half: vkCmdDrawIndirect {vertexCount=6, instanceCount=4, firstVertex=0, firstInstance=0}
    ip[0]=6; ip[1]=4; ip[2]=0; ip[3]=0; ip[4]=0;
    uint32_t *idxs=(uint32_t*)((char*)ip+64); for(int i=0;i<6;i++) idxs[i]=i; // indices at byte 64
    p_vkCmdDrawIndirect(cb, indB, 0, 1, 20);
    // Bottom half: vkCmdDrawIndexedIndirect with NON-ZERO vertexOffset=6 and NON-ZERO firstInstance=1!
    // VkDrawIndexedIndirectCommand = {indexCount=6, instanceCount=2, firstIndex=0, vertexOffset=6, firstInstance=1}
    // With divisor=2 and firstInstance=1: both instances read E1 (x=0.0, green) and draw in bottom-center.
    // (If shader mistakenly read word+3 (vertexOffset=6) as firstInstance, bottom-center would be black/wrong!)
    ip[8]=6; ip[9]=2; ip[10]=0; ip[11]=6; ip[12]=1;
    PFN_vkCmdBindIndexBuffer fCBIndex = (PFN_vkCmdBindIndexBuffer)gdpa(dev, "vkCmdBindIndexBuffer");
    fCBIndex(cb, indB, 64, VK_INDEX_TYPE_UINT32);
    p_vkCmdDrawIndexedIndirect(cb, indB, 32, 1, 20);
    fnEndR(cb);

    VkImageMemoryBarrier bar2 = bar;
    bar2.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; bar2.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    bar2.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; bar2.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar2);
    VkBufferImageCopy bic = {0}; bic.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT; bic.imageSubresource.layerCount=1; bic.imageExtent.width=64; bic.imageExtent.height=64; bic.imageExtent.depth=1;
    p_vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &bic);
    p_vkEndCommandBuffer(cb);

    VkQueue q; p_vkGetDeviceQueue(dev, 0, 0, &q);
    VkFence f; VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; p_vkCreateFence(dev, &fci, NULL, &f);
    r = p_vkQueueSubmit(q, 1, &(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO,NULL,0,NULL,NULL,1,&cb,0,NULL}, f);
    VkResult wr = p_vkWaitForFences(dev, 1, &f, VK_TRUE, 5000000000ULL);
    printf("submit r=%d fence wait=%d\n", r, wr);

    volatile unsigned char *px = NULL; p_vkMapMemory(dev, rmem, 0, 64*64*4, 0, (void**)&px);
    // Top half (y=16, NDC y=-0.5): drawIndirect
    unsigned char *tLeft  = &px[(16*64 + 12)*4]; // x=-0.6 -> RED (E0)
    unsigned char *tMid   = &px[(16*64 + 32)*4]; // x=0.0  -> GREEN (E1, div2)
    unsigned char *tRight = &px[(16*64 + 51)*4]; // x=+0.6 -> BLACK (E3 not drawn)
    // Bottom half (y=48, NDC y=+0.5): drawIndexedIndirect (vertexOffset=6, firstInstance=1, instanceCount=2)
    unsigned char *bLeft  = &px[(48*64 + 12)*4]; // x=-0.6 -> BLACK (E0 not drawn)
    unsigned char *bMid   = &px[(48*64 + 32)*4]; // x=0.0  -> GREEN (E1, firstInstance=1, div2)
    unsigned char *bRight = &px[(48*64 + 51)*4]; // x=+0.6 -> BLACK
    printf("top left(12,16): (%u,%u,%u,%u) expect (255,0,0,255)\n", tLeft[0], tLeft[1], tLeft[2], tLeft[3]);
    printf("top mid (32,16): (%u,%u,%u,%u) expect (0,255,0,255)\n", tMid[0], tMid[1], tMid[2], tMid[3]);
    printf("top rgt (51,16): (%u,%u,%u,%u) expect (0,0,0,255)\n", tRight[0], tRight[1], tRight[2], tRight[3]);
    printf("bot left(12,48): (%u,%u,%u,%u) expect (0,0,0,255)\n", bLeft[0], bLeft[1], bLeft[2], bLeft[3]);
    printf("bot mid (32,48): (%u,%u,%u,%u) expect (0,255,0,255) [non-zero vertexOffset=6 firstInstance=1]\n", bMid[0], bMid[1], bMid[2], bMid[3]);
    printf("bot rgt (51,48): (%u,%u,%u,%u) expect (0,0,0,255)\n", bRight[0], bRight[1], bRight[2], bRight[3]);
    if (tLeft[0]==255 && tLeft[1]==0 && tMid[1]==255 && tMid[2]==0 && tRight[0]==0 && tRight[1]==0 && tRight[2]==0 &&
        bLeft[0]==0 && bLeft[1]==0 && bMid[0]==0 && bMid[1]==255 && bMid[2]==0 && bRight[0]==0 && bRight[1]==0) {
        printf("DIVISOR_INDIRECT_GPU_TEST_PASSED\n");
        return 0;
    }
    printf("DIVISOR_INDIRECT_GPU_TEST_FAILED\n");
    return 6;
}
