#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

static void *lh;
static PFN_vkGetDeviceProcAddr gdpa;
static PFN_vkGetInstanceProcAddr gipa;
static VkPhysicalDeviceMemoryProperties mp;
static int pick_mem(uint32_t bits, uint32_t flags) {
    for (int i=0;i<mp.memoryTypeCount;i++) if ((bits & (1u<<i)) && (mp.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return -1;
}
static uint32_t* read_spv(const char *p, size_t *sz) {
    FILE *f = fopen(p, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint32_t *b = malloc(n); fread(b, 1, n, f); fclose(f); *sz = n; return b;
}
static VkShaderModule mk_sm(VkDevice dev, const char *path) {
    PFN_vkCreateShaderModule f = (PFN_vkCreateShaderModule)gdpa(dev, "vkCreateShaderModule");
    size_t sz; uint32_t *c = read_spv(path, &sz);
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO }; ci.codeSize = sz; ci.pCode = c;
    VkShaderModule sm = NULL; f(dev, &ci, NULL, &sm); free(c); return sm;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)dlsym(lh, "vkCreateInstance");
    gipa = (PFN_vkGetInstanceProcAddr)dlsym(lh, "vkGetInstanceProcAddr");
    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)dlsym(lh, "vkEnumeratePhysicalDevices");
    PFN_vkCreateDevice vkCD = (PFN_vkCreateDevice)dlsym(lh, "vkCreateDevice");
    gdpa = (PFN_vkGetDeviceProcAddr)dlsym(lh, "vkGetDeviceProcAddr");

    const char *instExts[] = { "VK_KHR_get_physical_device_properties2" };
    VkInstance inst=NULL;
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "fs", 1, "none", 0, VK_API_VERSION_1_1 };
    vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,NULL,0,&app,0,NULL,1,instExts},NULL,&inst);
    PFN_vkGetPhysicalDeviceFormatProperties fFP = (PFN_vkGetPhysicalDeviceFormatProperties)gipa(inst, "vkGetPhysicalDeviceFormatProperties");
    PFN_vkGetPhysicalDeviceImageFormatProperties fIFP = (PFN_vkGetPhysicalDeviceImageFormatProperties)gipa(inst, "vkGetPhysicalDeviceImageFormatProperties");
    uint32_t n=1; VkPhysicalDevice pd=NULL; vkEPD(inst,&n,&pd);
    ((PFN_vkGetPhysicalDeviceMemoryProperties)dlsym(lh,"vkGetPhysicalDeviceMemoryProperties"))(pd,&mp);

    // 1. Format properties via system loader!
    VkFormatProperties p1, p2;
    fFP(pd, VK_FORMAT_R8G8B8A8_SNORM, &p1);
    fFP(pd, VK_FORMAT_R16G16B16A16_SNORM, &p2);
    VkImageFormatProperties ip1, ip2;
    VkResult r1 = fIFP(pd, VK_FORMAT_R8G8B8A8_SNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &ip1);
    VkResult r2 = fIFP(pd, VK_FORMAT_R16G16B16A16_SNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &ip2);
    printf("loader fmt props COLOR_ATT: RGBA8_SNORM=%d RGBA16_SNORM=%d; imageFormat(CA) r1=%d r2=%d\n",
        !!(p1.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT),
        !!(p2.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT), r1, r2);
    if (!(p1.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) || r2 != VK_SUCCESS) {
        printf("FORMAT_SUBST_QUERY_FAILED\n"); return 1;
    }

    const char *devExts[] = { "VK_KHR_dynamic_rendering", "VK_KHR_swapchain" };
    // Only enable extensions supported by loader: dynamic_rendering stripped by wrapper, swapchain supported by system loader
    const char *devExtsSafe[] = { "VK_KHR_dynamic_rendering" };
    (void)devExts;
    float prio=1.0f; VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDevice dev=NULL;
    vkCD(pd,&(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,NULL,0,1,&qci,0,NULL,1,devExtsSafe,NULL},NULL,&dev);
    if (!dev) { printf("no dev\n"); return 1; }

    #define G(t,n) t n=(t)gdpa(dev,#n)
    G(PFN_vkCreateImage,vkCreateImage); G(PFN_vkGetImageMemoryRequirements,vkGetImageMemoryRequirements);
    G(PFN_vkAllocateMemory,vkAllocateMemory); G(PFN_vkBindImageMemory,vkBindImageMemory);
    G(PFN_vkCreateImageView,vkCreateImageView); G(PFN_vkCreateBuffer,vkCreateBuffer);
    G(PFN_vkGetBufferMemoryRequirements,vkGetBufferMemoryRequirements); G(PFN_vkBindBufferMemory,vkBindBufferMemory);
    G(PFN_vkMapMemory,vkMapMemory); G(PFN_vkCreateSampler,vkCreateSampler);
    G(PFN_vkCreateDescriptorSetLayout,vkCreateDescriptorSetLayout); G(PFN_vkCreatePipelineLayout,vkCreatePipelineLayout);
    G(PFN_vkCreateDescriptorPool,vkCreateDescriptorPool); G(PFN_vkAllocateDescriptorSets,vkAllocateDescriptorSets);
    G(PFN_vkUpdateDescriptorSets,vkUpdateDescriptorSets); G(PFN_vkCreateComputePipelines,vkCreateComputePipelines);
    G(PFN_vkCreateGraphicsPipelines,vkCreateGraphicsPipelines); G(PFN_vkCreateCommandPool,vkCreateCommandPool);
    G(PFN_vkAllocateCommandBuffers,vkAllocateCommandBuffers); G(PFN_vkBeginCommandBuffer,vkBeginCommandBuffer);
    G(PFN_vkEndCommandBuffer,vkEndCommandBuffer); G(PFN_vkCmdBeginRendering,vkCmdBeginRendering);
    G(PFN_vkCmdEndRendering,vkCmdEndRendering); G(PFN_vkCmdBindPipeline,vkCmdBindPipeline);
    G(PFN_vkCmdDraw,vkCmdDraw); G(PFN_vkCmdPipelineBarrier,vkCmdPipelineBarrier);
    G(PFN_vkCmdDispatch,vkCmdDispatch); G(PFN_vkCmdSetViewport,vkCmdSetViewport); G(PFN_vkCmdSetScissor,vkCmdSetScissor); G(PFN_vkCreateFence,vkCreateFence);
    G(PFN_vkQueueSubmit,vkQueueSubmit); G(PFN_vkWaitForFences,vkWaitForFences);
    G(PFN_vkCmdCopyBufferToImage,vkCmdCopyBufferToImage); G(PFN_vkCmdBindDescriptorSets,vkCmdBindDescriptorSets);

    // Render target: RGBA16_SNORM with COLOR_ATTACHMENT usage + pNext VkImageFormatListCreateInfo immutability check
    VkFormat viewFmts[1] = { VK_FORMAT_R16G16B16A16_SNORM };
    VkImageFormatListCreateInfo fli = { VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, NULL, 1, viewFmts };
    VkImageCreateInfo ii={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &fli}; ii.imageType=VK_IMAGE_TYPE_2D; ii.format=VK_FORMAT_R16G16B16A16_SNORM;
    ii.extent.width=16;ii.extent.height=16;ii.extent.depth=1;ii.mipLevels=1;ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;
    ii.tiling=VK_IMAGE_TILING_OPTIMAL; ii.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImage rt; VkResult irc = vkCreateImage(dev,&ii,NULL,&rt);
    if (fli.pNext != NULL || viewFmts[0] != VK_FORMAT_R16G16B16A16_SNORM) {
        printf("FORMAT_SUBST_PNEXT_MUTATED_FAILED\n"); return 1;
    }
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev,rt,&mr);
    VkMemoryAllocateInfo am={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,NULL,mr.size,pick_mem(mr.memoryTypeBits,1)};
    VkDeviceMemory mrt; vkAllocateMemory(dev,&am,NULL,&mrt); vkBindImageMemory(dev,rt,mrt,0);
    VkImageViewCreateInfo ivci={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; ivci.image=rt;ivci.viewType=VK_IMAGE_VIEW_TYPE_2D;
    ivci.format=VK_FORMAT_R16G16B16A16_SNORM; ivci.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    ivci.subresourceRange.levelCount=1;ivci.subresourceRange.layerCount=1;
    VkImageView rtiv=NULL; VkResult ircv = vkCreateImageView(dev,&ivci,NULL,&rtiv);
    printf("RT image/view create: img r=%d view r=%d (expect 0,0)\n", irc, ircv);
    if (irc || ircv) { printf("FORMAT_SUBST_CREATE_FAILED\n"); return 1; }

    // Graphics pipeline targeting VK_FORMAT_R16G16B16A16_SNORM in VkPipelineRenderingCreateInfo
    VkFormat colFmt = VK_FORMAT_R16G16B16A16_SNORM;
    VkPipelineRenderingCreateInfo pri={VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; pri.colorAttachmentCount=1; pri.pColorAttachmentFormats=&colFmt;
    VkGraphicsPipelineCreateInfo gpci={VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pri};
    gpci.stageCount=0; // build below properly
    VkPipelineShaderStageCreateInfo stages[2]={ {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO} };
    VkShaderModule vs=mk_sm(dev,"tri.spv");
    VkShaderModule fs=mk_sm(dev,"snorm_frag.spv");
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT; stages[0].module=vs; stages[0].pName="main";
    stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module=fs; stages[1].pName="main";
    gpci.stageCount=2; gpci.pStages=stages;
    VkPipelineVertexInputStateCreateInfo vis={VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia={VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp={VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount=1; vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs={VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode=VK_POLYGON_MODE_FILL; rs.cullMode=VK_CULL_MODE_NONE; rs.frontFace=VK_FRONT_FACE_CLOCKWISE; rs.lineWidth=1.0f;
    VkPipelineMultisampleStateCreateInfo ms={VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba={0}; cba.colorWriteMask=0xF;
    VkPipelineColorBlendStateCreateInfo cb={VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount=1; cb.pAttachments=&cba;
    VkDynamicState dynS[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR}; VkPipelineDynamicStateCreateInfo dsi={VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dsi.dynamicStateCount=2; dsi.pDynamicStates=dynS;
    VkPipelineLayoutCreateInfo pli={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout gpPl; vkCreatePipelineLayout(dev,&pli,NULL,&gpPl);
    gpci.pVertexInputState=&vis; gpci.pInputAssemblyState=&ia; gpci.pViewportState=&vp; gpci.pRasterizationState=&rs; gpci.pMultisampleState=&ms; gpci.pColorBlendState=&cb; gpci.pDynamicState=&dsi; gpci.layout=gpPl;
    VkPipeline gp=NULL; VkResult prc = vkCreateGraphicsPipelines(dev,VK_NULL_HANDLE,1,&gpci,NULL,&gp);
    printf("SNORM target pipeline create r=%d pipe=%p (expect 0)\n", prc, (void*)gp);

    // Compute read pipeline (sampler2D)
    VkDescriptorSetLayoutBinding cb0[2]={{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,NULL},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,NULL}};
    VkDescriptorSetLayoutCreateInfo slci={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; slci.bindingCount=2;slci.pBindings=cb0;
    VkDescriptorSetLayout dsl; vkCreateDescriptorSetLayout(dev,&slci,NULL,&dsl);
    VkPipelineLayoutCreateInfo pli2={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pli2.setLayoutCount=1;pli2.pSetLayouts=&dsl;
    VkPipelineLayout cpPl; vkCreatePipelineLayout(dev,&pli2,NULL,&cpPl);
    VkShaderModule cs=mk_sm(dev,"read_img.spv");
    VkComputePipelineCreateInfo cpci={VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; cpci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;cpci.stage.module=cs;cpci.stage.pName="main";cpci.layout=cpPl;
    VkPipeline cp=NULL; vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&cpci,NULL,&cp);

    VkBufferCreateInfo bci={VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bci.size=64;bci.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer outB; vkCreateBuffer(dev,&bci,NULL,&outB); vkGetBufferMemoryRequirements(dev,outB,&mr);
    am.allocationSize=mr.size;am.memoryTypeIndex=pick_mem(mr.memoryTypeBits,6); VkDeviceMemory outM; vkAllocateMemory(dev,&am,NULL,&outM); vkBindBufferMemory(dev,outB,outM,0);
    float *fp=NULL; vkMapMemory(dev,outM,0,64,0,(void**)&fp);

    VkSamplerCreateInfo sci={VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sci.magFilter=sci.minFilter=VK_FILTER_NEAREST; VkSampler samp; vkCreateSampler(dev,&sci,NULL,&samp);
    VkDescriptorPoolSize ps[2]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}};
    VkDescriptorPoolCreateInfo dpci={VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,NULL,0,2,2,ps}; VkDescriptorPool dpool; vkCreateDescriptorPool(dev,&dpci,NULL,&dpool);
    VkDescriptorSetAllocateInfo dsai={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};dsai.descriptorPool=dpool;dsai.descriptorSetCount=1;dsai.pSetLayouts=&dsl;
    VkDescriptorSet dset; vkAllocateDescriptorSets(dev,&dsai,&dset);
    VkDescriptorImageInfo dii={samp,rtiv,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; VkDescriptorBufferInfo dbi={outB,0,64};
    VkWriteDescriptorSet wr[2]={{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    wr[0].dstSet=dset;wr[0].dstBinding=0;wr[0].descriptorCount=1;wr[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;wr[0].pImageInfo=&dii;
    wr[1].dstSet=dset;wr[1].dstBinding=1;wr[1].descriptorCount=1;wr[1].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;wr[1].pBufferInfo=&dbi;
    vkUpdateDescriptorSets(dev,2,wr,0,NULL);

    // Pure SNORM texture (no COLOR_ATTACHMENT usage) - test native byte layout preserved!
    VkImageCreateInfo tii={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; tii.imageType=VK_IMAGE_TYPE_2D; tii.format=VK_FORMAT_R8G8B8A8_SNORM;
    tii.extent.width=4;tii.extent.height=4;tii.extent.depth=1;tii.mipLevels=1;tii.arrayLayers=1;tii.samples=VK_SAMPLE_COUNT_1_BIT;tii.tiling=VK_IMAGE_TILING_OPTIMAL;
    tii.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage tex; vkCreateImage(dev,&tii,NULL,&tex); VkMemoryRequirements tmr; vkGetImageMemoryRequirements(dev,tex,&tmr);
    am.allocationSize=tmr.size;am.memoryTypeIndex=pick_mem(tmr.memoryTypeBits,1); VkDeviceMemory tm; vkAllocateMemory(dev,&am,NULL,&tm); vkBindImageMemory(dev,tex,tm,0);
    VkImageViewCreateInfo tivci={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};tivci.image=tex;tivci.viewType=VK_IMAGE_VIEW_TYPE_2D;tivci.format=VK_FORMAT_R8G8B8A8_SNORM;tivci.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;tivci.subresourceRange.levelCount=1;tivci.subresourceRange.layerCount=1;
    VkImageView tiv; vkCreateImageView(dev,&tivci,NULL,&tiv);
    // Upload staging buffer with R8G8B8A8_SNORM texels (-64, 32, -32, 127) for pixel(0,0)
    bci.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT; VkBuffer stg; vkCreateBuffer(dev,&bci,NULL,&stg); vkGetBufferMemoryRequirements(dev,stg,&mr);
    am.allocationSize=mr.size;am.memoryTypeIndex=pick_mem(mr.memoryTypeBits,6); VkDeviceMemory sm; vkAllocateMemory(dev,&am,NULL,&sm); vkBindBufferMemory(dev,stg,sm,0);
    int8_t *sb=NULL; vkMapMemory(dev,sm,0,64,0,(void**)&sb);
    for(int i=0;i<64;i++) sb[i]=0;
    sb[0]=-64; sb[1]=32; sb[2]=-32; sb[3]=127;

    // Separate readback buffer for texture value -> reuse compute shader? compute shader reads tex binding 0 - make second descriptor set with tex/tiv writing to outB at offset 16
    VkDescriptorSetAllocateInfo dsai2=dsai; VkDescriptorSet dset2; vkAllocateDescriptorSets(dev,&dsai2,&dset2);
    VkDescriptorImageInfo dii2={samp,tiv,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; VkDescriptorBufferInfo dbi2={outB,16,64};
    wr[0].dstSet=dset2;wr[0].pImageInfo=&dii2;wr[1].dstSet=dset2;wr[1].pBufferInfo=&dbi2; vkUpdateDescriptorSets(dev,2,wr,0,NULL);

    VkCommandPool pool; VkCommandPoolCreateInfo cpci2={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; vkCreateCommandPool(dev,&cpci2,NULL,&pool);
    VkCommandBuffer cmd; VkCommandBufferAllocateInfo cbai={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};cbai.commandPool=pool;cbai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cbai.commandBufferCount=1; vkAllocateCommandBuffers(dev,&cbai,&cmd);
    vkBeginCommandBuffer(cmd,&(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});

    VkImageSubresourceRange rng={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageMemoryBarrier bar={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; bar.srcQueueFamilyIndex=~0u;bar.dstQueueFamilyIndex=~0u;bar.image=tex;bar.subresourceRange=rng;
    bar.srcAccessMask=0;bar.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;bar.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;bar.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&bar);
    VkBufferImageCopy bic={0,0,0}; bic.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;bic.imageSubresource.layerCount=1;bic.imageExtent.width=4;bic.imageExtent.height=4;bic.imageExtent.depth=1;
    vkCmdCopyBufferToImage(cmd,stg,tex,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&bic);
    bar.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;bar.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;bar.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;bar.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,NULL,0,NULL,1,&bar);

    // Render to rt via dynamic rendering with format RG16_SNORM handle view
    VkRenderingAttachmentInfo rai={VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; rai.imageView=rtiv; rai.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    rai.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR; rai.storeOp=VK_ATTACHMENT_STORE_OP_STORE; rai.clearValue.color.float32[0]=0;
    VkRenderingInfo ri={VK_STRUCTURE_TYPE_RENDERING_INFO}; ri.renderArea.extent.width=16;ri.renderArea.extent.height=16;ri.layerCount=1;ri.colorAttachmentCount=1;ri.pColorAttachments=&rai;
    VkImageMemoryBarrier pbar={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; pbar.srcQueueFamilyIndex=~0u;pbar.dstQueueFamilyIndex=~0u;pbar.image=rt;pbar.subresourceRange=rng;
    pbar.srcAccessMask=0;pbar.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;pbar.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;pbar.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,NULL,0,NULL,1,&pbar);
    vkCmdBeginRendering(cmd,&ri);
    VkViewport vps={0,0,16,16,0.0f,1.0f}; vkCmdSetViewport(cmd,0,1,&vps);
    VkRect2D scr={{0,0},{16,16}}; vkCmdSetScissor(cmd,0,1,&scr);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,gp);
    vkCmdDraw(cmd,3,1,0,0);
    vkCmdEndRendering(cmd);

    // Barrier rt -> SHADER_READ_ONLY_OPTIMAL
    VkImageMemoryBarrier rbar={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; rbar.srcQueueFamilyIndex=~0u;rbar.dstQueueFamilyIndex=~0u;rbar.image=rt;rbar.subresourceRange=rng;
    rbar.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;rbar.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;rbar.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;rbar.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,NULL,0,NULL,1,&rbar);

    // Dispatch compute for rt -> dset, and for pure texture -> dset2
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,cp);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,cpPl,0,1,&dset,0,NULL); vkCmdDispatch(cmd,1,1,1);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,cpPl,0,1,&dset2,0,NULL); vkCmdDispatch(cmd,1,1,1);
    vkEndCommandBuffer(cmd);

    VkFence f; vkCreateFence(dev,&(VkFenceCreateInfo){VK_STRUCTURE_TYPE_FENCE_CREATE_INFO},NULL,&f);
    VkQueue q; ((PFN_vkGetDeviceQueue)gdpa(dev,"vkGetDeviceQueue"))(dev,0,0,&q);
    vkQueueSubmit(q,1,&(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO,NULL,0,NULL,NULL,1,&cmd,0,NULL},f);
    VkResult wrs=vkWaitForFences(dev,1,&f,VK_TRUE,5000000000ULL);

    printf("fence=%d RT readback floats: %.4f %.4f %.4f %.4f (expect 0.5 -0.25 0.75 1.0)\n", wrs, fp[0], fp[1], fp[2], fp[3]);
    printf("pure SNORM texel readback floats: %.4f %.4f %.4f %.4f (expect %.4f %.4f %.4f 1.0)\n", fp[4], fp[5], fp[6], fp[7], -64.0/127.0, 32.0/127.0, -32.0/127.0);
    int ok = (wrs==VK_SUCCESS && prc==VK_SUCCESS);
    ok = ok && fabsf(fp[0]-0.5f)<0.002f && fabsf(fp[1]+0.25f)<0.002f && fabsf(fp[2]-0.75f)<0.002f && fabsf(fp[3]-1.0f)<0.002f;
    ok = ok && fabsf(fp[4]-(-64.0f/127.0f))<0.01f && fabsf(fp[5]-(32.0f/127.0f))<0.01f && fabsf(fp[6]-(-32.0f/127.0f))<0.01f;
    if (ok) { printf("FORMAT_SUBST_GPU_TEST_PASSED\n"); return 0; }
    printf("FORMAT_SUBST_GPU_TEST_FAILED\n"); return 1;
}
