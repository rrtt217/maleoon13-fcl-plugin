#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
static void *lh;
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
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)dlsym(lh, "vkCreateInstance");
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lh, "vkGetInstanceProcAddr");
    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)dlsym(lh, "vkEnumeratePhysicalDevices");
    PFN_vkCreateDevice vkCD = (PFN_vkCreateDevice)dlsym(lh, "vkCreateDevice");
    gdpa = (PFN_vkGetDeviceProcAddr)dlsym(lh, "vkGetDeviceProcAddr");
    VkInstance inst=NULL;
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "pi", 1, "none", 0, VK_API_VERSION_1_1 };
    vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,NULL,0,&app,0,NULL,0,NULL},NULL,&inst);
    uint32_t n=1; VkPhysicalDevice pd=NULL; vkEPD(inst,&n,&pd);
    ((PFN_vkGetPhysicalDeviceMemoryProperties)dlsym(lh,"vkGetPhysicalDeviceMemoryProperties"))(pd,&mp);
    float prio=1.0f; VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDevice dev=NULL;
    vkCD(pd,&(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,NULL,0,1,&qci,0,NULL,0,NULL,NULL},NULL,&dev);
    #define G(t,n) t n=(t)gdpa(dev,#n)
    G(PFN_vkCreateDescriptorSetLayout,vkCreateDescriptorSetLayout); G(PFN_vkCreatePipelineLayout,vkCreatePipelineLayout);
    G(PFN_vkCreateDescriptorPool,vkCreateDescriptorPool); G(PFN_vkAllocateDescriptorSets,vkAllocateDescriptorSets);
    G(PFN_vkUpdateDescriptorSets,vkUpdateDescriptorSets); G(PFN_vkCreateBuffer,vkCreateBuffer);
    G(PFN_vkGetBufferMemoryRequirements,vkGetBufferMemoryRequirements); G(PFN_vkAllocateMemory,vkAllocateMemory);
    G(PFN_vkBindBufferMemory,vkBindBufferMemory); G(PFN_vkMapMemory,vkMapMemory);
    G(PFN_vkCreateShaderModule,vkCreateShaderModule); G(PFN_vkCreateComputePipelines,vkCreateComputePipelines);
    G(PFN_vkCreateCommandPool,vkCreateCommandPool); G(PFN_vkAllocateCommandBuffers,vkAllocateCommandBuffers);
    G(PFN_vkBeginCommandBuffer,vkBeginCommandBuffer); G(PFN_vkEndCommandBuffer,vkEndCommandBuffer);
    G(PFN_vkCmdBindPipeline,vkCmdBindPipeline); G(PFN_vkCmdBindDescriptorSets,vkCmdBindDescriptorSets);
    G(PFN_vkCmdPushDescriptorSetKHR,vkCmdPushDescriptorSetKHR); G(PFN_vkCmdPushConstants,vkCmdPushConstants);
    G(PFN_vkCmdDispatch,vkCmdDispatch); G(PFN_vkCreateFence,vkCreateFence);
    G(PFN_vkQueueSubmit,vkQueueSubmit); G(PFN_vkWaitForFences,vkWaitForFences);
    G(PFN_vkCreateImage,vkCreateImage); G(PFN_vkGetImageMemoryRequirements,vkGetImageMemoryRequirements);
    G(PFN_vkBindImageMemory,vkBindImageMemory); G(PFN_vkCreateImageView,vkCreateImageView);
    G(PFN_vkCreateSampler,vkCreateSampler); G(PFN_vkCmdPipelineBarrier,vkCmdPipelineBarrier);
    G(PFN_vkCmdClearColorImage,vkCmdClearColorImage);

    // Setup buffers & image (same as push test)
    VkBufferCreateInfo bb = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO }; bb.size=256; bb.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    VkBuffer outB,uB1,uB2,sB;
    vkCreateBuffer(dev,&bb,NULL,&outB); vkCreateBuffer(dev,&bb,NULL,&uB1); vkCreateBuffer(dev,&bb,NULL,&uB2); vkCreateBuffer(dev,&bb,NULL,&sB);
    VkDeviceMemory mOut,mU1,mU2,mS; void *pO,*p1,*p2,*pS;
    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(dev,outB,&mr); VkMemoryAllocateInfo am={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,NULL,mr.size,pick_mem(mr.memoryTypeBits,3)};
    vkAllocateMemory(dev,&am,NULL,&mOut); vkBindBufferMemory(dev,outB,mOut,0);
    vkGetBufferMemoryRequirements(dev,uB1,&mr); am.allocationSize=mr.size; vkAllocateMemory(dev,&am,NULL,&mU1); vkBindBufferMemory(dev,uB1,mU1,0);
    vkGetBufferMemoryRequirements(dev,uB2,&mr); am.allocationSize=mr.size; vkAllocateMemory(dev,&am,NULL,&mU2); vkBindBufferMemory(dev,uB2,mU2,0);
    vkGetBufferMemoryRequirements(dev,sB,&mr); am.allocationSize=mr.size; vkAllocateMemory(dev,&am,NULL,&mS); vkBindBufferMemory(dev,sB,mS,0);
    vkMapMemory(dev,mOut,0,256,0,&pO); vkMapMemory(dev,mU1,0,256,0,&p1); vkMapMemory(dev,mU2,0,256,0,&p2); vkMapMemory(dev,mS,0,256,0,&pS);
    uint32_t *ov=pO,*u1=p1,*u2=p2,*sv=pS; memset(ov,0,256);
    u1[0]=3;u1[1]=5; u2[0]=10;u2[1]=1; for(int i=0;i<16;i++) sv[i]=100;

    VkImageCreateInfo ii={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.imageType=VK_IMAGE_TYPE_2D; ii.format=VK_FORMAT_R32_UINT; ii.extent.width=4;ii.extent.height=4;ii.extent.depth=1;ii.mipLevels=1;ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.tiling=VK_IMAGE_TILING_OPTIMAL;ii.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage timg; vkCreateImage(dev,&ii,NULL,&timg); vkGetImageMemoryRequirements(dev,timg,&mr);
    am.allocationSize=mr.size; am.memoryTypeIndex=pick_mem(mr.memoryTypeBits,1); VkDeviceMemory tm; vkAllocateMemory(dev,&am,NULL,&tm); vkBindImageMemory(dev,timg,tm,0);
    VkImageViewCreateInfo ivci={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; ivci.image=timg;ivci.viewType=VK_IMAGE_VIEW_TYPE_2D;ivci.format=VK_FORMAT_R32_UINT;ivci.subresourceRange.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;ivci.subresourceRange.levelCount=1;ivci.subresourceRange.layerCount=1;
    VkImageView tiv; vkCreateImageView(dev,&ivci,NULL,&tiv);
    VkSamplerCreateInfo sci={VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sci.magFilter=sci.minFilter=VK_FILTER_NEAREST; VkSampler samp; vkCreateSampler(dev,&sci,NULL,&samp);

    VkDescriptorSetLayoutBinding b0={0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,NULL};
    VkDescriptorSetLayoutCreateInfo s0i={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; s0i.bindingCount=1;s0i.pBindings=&b0; VkDescriptorSetLayout sl0; vkCreateDescriptorSetLayout(dev,&s0i,NULL,&sl0);
    VkDescriptorSetLayoutBinding pb[3]={{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,NULL},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,NULL},{2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,NULL}};
    VkDescriptorSetLayoutCreateInfo slp={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; slp.flags=VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;slp.bindingCount=3;slp.pBindings=pb; VkDescriptorSetLayout slpH; vkCreateDescriptorSetLayout(dev,&slp,NULL,&slpH);
    VkDescriptorSetLayout sls[2]={sl0,slpH}; VkPushConstantRange pcr={VK_SHADER_STAGE_COMPUTE_BIT,0,4};
    VkPipelineLayoutCreateInfo pli={VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pli.setLayoutCount=2;pli.pSetLayouts=sls;pli.pushConstantRangeCount=1;pli.pPushConstantRanges=&pcr; VkPipelineLayout pl; vkCreatePipelineLayout(dev,&pli,NULL,&pl);

    VkDescriptorPoolSize ps={VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,4}; VkDescriptorPoolCreateInfo dpci={VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,NULL,0,4,1,&ps}; VkDescriptorPool dpool; vkCreateDescriptorPool(dev,&dpci,NULL,&dpool);
    VkDescriptorSetAllocateInfo dsai={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; dsai.descriptorPool=dpool;dsai.descriptorSetCount=1;dsai.pSetLayouts=&sl0; VkDescriptorSet set0; vkAllocateDescriptorSets(dev,&dsai,&set0);
    VkDescriptorBufferInfo dbi={outB,0,256}; VkWriteDescriptorSet wd={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; wd.dstSet=set0;wd.dstBinding=0;wd.descriptorCount=1;wd.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;wd.pBufferInfo=&dbi; vkUpdateDescriptorSets(dev,1,&wd,0,NULL);

    size_t csz; uint32_t *code=read_spv("push_test.spv",&csz);
    VkShaderModuleCreateInfo smci={VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};smci.codeSize=csz;smci.pCode=code; VkShaderModule sm; vkCreateShaderModule(dev,&smci,NULL,&sm);
    VkPipelineShaderStageCreateInfo st={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};st.stage=VK_SHADER_STAGE_COMPUTE_BIT;st.module=sm;st.pName="main";
    VkComputePipelineCreateInfo cpi={VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};cpi.stage=st;cpi.layout=pl; VkPipeline pipe; vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&cpi,NULL,&pipe);

    VkCommandPool pool; VkCommandPoolCreateInfo cpci={VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; vkCreateCommandPool(dev,&cpci,NULL,&pool);
    VkCommandBuffer cb; VkCommandBufferAllocateInfo cbai={VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};cbai.commandPool=pool;cbai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cbai.commandBufferCount=1; vkAllocateCommandBuffers(dev,&cbai,&cb);
    vkBeginCommandBuffer(cb,&(VkCommandBufferBeginInfo){VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
    VkImageSubresourceRange range={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageMemoryBarrier tb={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};tb.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;tb.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;tb.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;tb.srcQueueFamilyIndex=~0u;tb.dstQueueFamilyIndex=~0u;tb.image=timg;tb.subresourceRange=range;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&tb);
    VkClearColorValue ccv; ccv.uint32[0]=7; ccv.uint32[1]=0; ccv.uint32[2]=0; ccv.uint32[3]=0; vkCmdClearColorImage(cb,timg,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&ccv,1,&range);
    tb.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;tb.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;tb.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;tb.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,NULL,0,NULL,1,&tb);

    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe); vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&set0,0,NULL);
    VkDescriptorBufferInfo ubi1={uB1,0,8},ubi2={uB2,0,8},sbi={sB,0,256}; VkDescriptorImageInfo ii1={samp,tiv,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet all3[3]={{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    all3[0].dstBinding=0;all3[0].descriptorCount=1;all3[0].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;all3[0].pBufferInfo=&ubi1;
    all3[1].dstBinding=1;all3[1].descriptorCount=1;all3[1].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;all3[1].pBufferInfo=&sbi;
    all3[2].dstBinding=2;all3[2].descriptorCount=1;all3[2].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;all3[2].pImageInfo=&ii1;

    // Push 1: all three -> expect out[0]=312
    vkCmdPushDescriptorSetKHR(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pl,1,3,all3);
    uint32_t idx=0; vkCmdPushConstants(cb,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,4,&idx); vkCmdDispatch(cb,1,1,1);

    // Push 2: ONLY binding 0 changed -> bindings 1 and 2 MUST persist! expect out[1] = 100*10+1+7 = 1008
    all3[0].pBufferInfo=&ubi2;
    vkCmdPushDescriptorSetKHR(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pl,1,1,all3);
    idx=1; vkCmdPushConstants(cb,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,4,&idx); vkCmdDispatch(cb,1,1,1);

    vkEndCommandBuffer(cb);
    VkFence f; vkCreateFence(dev,&(VkFenceCreateInfo){VK_STRUCTURE_TYPE_FENCE_CREATE_INFO},NULL,&f);
    VkQueue q; ((PFN_vkGetDeviceQueue)gdpa(dev,"vkGetDeviceQueue"))(dev,0,0,&q);
    vkQueueSubmit(q,1,&(VkSubmitInfo){VK_STRUCTURE_TYPE_SUBMIT_INFO,NULL,0,NULL,NULL,1,&cb,0,NULL},f);
    VkResult wr=vkWaitForFences(dev,1,&f,VK_TRUE,5000000000ULL);
    printf("PUSH INCR fence=%d out[0]=%u(expect 312) out[1]=%u(expect 1008)\n",wr,ov[0],ov[1]);
    if (wr==0 && ov[0]==312 && ov[1]==1008) { printf("PUSH_INCR_PASSED\n"); return 0; }
    printf("PUSH_INCR_FAILED\n"); return 1;
}
