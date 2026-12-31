# 架构与逆向实现要点参考

## 1. FCL 自定义驱动加载链与拦截点
- FCL `PluginManager.fullScan` 用 `pm.queryIntentActivities(Intent(ACTION_MAIN), GET_META_DATA)` 扫描插件，所以必须带含 `MAIN`+`LAUNCHER` 的 `MainActivity` 和 `classes.dex`。
- Manifest 需要 `fclPlugin=true`、`driver`、`driver_lib`、`driver_gpu`。Maleoon 的 `driver_gpu` 必须填 **`any`**（`mali`/`adreno` 按 GL_VENDOR/RENDERER 匹配会拒绝 Maleoon）。
- FCL `liblinkerhook.so` 创建隔离 `driverNs`（`ld_lib_path=NULL`、`default_lib_path=DRIVER_PATH`、`permitted_paths=NULL`、类型 `SHARED_ISOLATED=3`），加载 `/system/lib64/libvulkan.so` 保留 loader 的 `VK_KHR_swapchain` 等原生扩展；hook `android_dlopen_ext`：**文件名含 `"vulkan."` 子串**时替换为 `driver_lib` 句柄。
- **自引用陷阱**：包装层内部 `dlopen("vulkan.hvgr_v200.so")` 会再次命中 hook 拿到自身导致死循环。必须把原驱动重命名为 `libhvgr_vendor_orig.so` 打包。同时包装层从同目录预加载毕昇编译器与支撑库（隔离命名空间内 `LD_LIBRARY_PATH` 不生效）。

## 2. 原驱动 HAL 结构与 GIPA 替换
- 系统 `libvulkan.so` 调 `dlsym(handle, "HMI")`，再调 `HMI->methods->open(module, "vk0", &dev)`（`id` 必须为 `"vk0"`）。
- `open` 返回的结构体中 `0x70` 是 close，**`0x88`（第 17 个 qword）是 GIPA**。
- 包装层复制前 64 字节构造 `HMI` 并替换 `methods[0]` 为 `my_hal_open`：`my_hal_open` 调原 `open` 后复制 32 个 qword 到自有缓冲，只把第 17 个 qword 换成 `m13_GetInstanceProcAddr`。

## 3. 原厂驱动内部关键点（真机/反汇编核实）
- `vk_icdNegotiateLoaderICDInterfaceVersion` 硬编码返回 `3`。
- `vkCreateDevice` 内的校验器（偏移 `0x341148`）后有两处失败 `cbnz` 分支：`0x2c6fec`（机器码 `0x350006c0`）和 `0x2c7114`（`0x35fffd80`）。`ensure_loaded()` 校验机器码匹配后进程内改为 NOP（`0xd503201f`），解锁 `vertexPipelineStoresAndAtomics`（实测硬件与毕昇均支持，GPU 原子写结果精确）。
- `GDPA` 核心 Vulkan 1.3 命令是**非 KHR/EXT 名**（如 `vkCmdBeginRendering`、`vkQueueSubmit2`、`vkCmdSetCullMode`、`vkCreatePrivateDataSlot`），带 KHR/EXT 后缀名反而 NULL，故用别名表映射。
- 实测验证原厂驱动隐藏了完整的 `VK_EXT_extended_dynamic_state`、`VK_EXT_extended_dynamic_state2`、`VK_EXT_private_data`、`VK_EXT_pipeline_creation_cache_control`、`VK_EXT_subgroup_size_control`（支持 `requiredSubgroupSize=32/64`）、`VK_KHR_shader_integer_dot_product`（结果精确，但 `*Accelerated=0`）、`VK_EXT_tooling_info`；同时修复了原厂 `VkPhysicalDeviceVulkan13Properties::maxBufferSize == 0` 漏填问题。
- 实测确认**不可用**的特性（禁止伪造）：`shaderInt64` 与 `VK_EXT_shader_atomic_float` 触发毕昇 LLVM 后端崩溃；`VK_EXT_shader_demote_to_helper_invocation`（即使仅 `demote;`）与 `VK_KHR_shader_terminate_invocation` 分别崩溃在 `llvm.hivoyager.helper.mask` 与 `llvm.hivoyager.terminate`；`logicOp` 与 `dualSrcBlend` 硬件静默失效；`vertexPipelineStoresAndAtomics` 幂等写正确，但顶点 `atomicAdd` 在 TBDR 下执行 2 次（已知非 Conformant 实现缺陷）；片元着色器 `atomicAnd`/`atomicOr` 组合在 0 附件 RP 下读 `gl_SampleMaskIn` 存在异常（直接写每像素 `gl_SampleMaskIn[0]` 在 1x/4x 下 64/64 精确）。
- 原厂导出的私有接口 `vkSetDeviceCacheDirHUAWEI(VkDevice, const char*)` 可开启内部 `super_cache` 磁盘管线缓存（即使应用未传 `VkPipelineCache`，跨 Device 二次编译实测从 ~7-10ms 降至 <0.1ms）。

## 4. 各模拟层与性能优化要点
- **零触发快路径与 O(1) 哈希表**：`g_cbs`、`g_pls`、`g_subImages`、`g_dcbs`、`g_pipes` 均采用 256 桶开散列哈希表；未创建 push layout 或 divisor 管线时，高频 `CmdBindDescriptorSets` / `CmdDraw*` / `QueueSubmit*` 走原子无锁透传。
- **push_descriptor**：剥 `PUSH_DESCRIPTOR_BIT` 建真布局并跟踪；拦截 `vkCreate/DestroyDescriptorUpdateTemplate(KHR)`（对 `PUSH_DESCRIPTORS_KHR` 模板独立管理，常规模板透传），`vkCmdPushDescriptorSetWithTemplateKHR` 按 `offset`/`stride` 解包 Image/Buffer/TexelBuffer/InlineUniformBlock 后复用 `CmdPushDescriptorSetKHR` 路径；每次 push 从池分配真集合并把合并缓存后的全量 writes 写入后绑定到对应 set 槽位（`<=32` 写入走栈快速路径）；未推送的 binding 保留缓存旧值，布局变更、被不兼容 bind 干扰或 CB 重置时清空。MC 26.4 运行中 push 调用为 0。
- **divisor**：管线创建剥 `VkPipelineVertexInputDivisorStateCreateInfoEXT` 节点并记录规则；伴随 CB `expCb` 仅在开启时绑定一次 compute 管线，按直接绘制实例数动态计算 workgroup 数量，并在 `vkEndCommandBuffer` 前合并插入单条 `COMPUTE -> VERTEX_INPUT` 内存屏障。直接 draw 参数已知；间接 draw 区分 `mode=1`（`VkDrawIndirectCommand` `firstInstance` 在 `word+3`）与 `mode=2`（`VkDrawIndexedIndirectCommand` `firstInstance` 在 `word+4`），带 `maxDstElem` 片界保护。拦截 `vkCreateBuffer` 为顶点/间接缓冲自动追加 `STORAGE_BUFFER_BIT`；完整挂接 `Reset/DestroyCommandPool` 与 `DestroyDevice` 回收 Scratch 显存。
- **SNORM → FP16**：7 种 SNORM 原厂格式（含 `R8G8B8_SNORM`）不支持 `COLOR_ATTACHMENT`/`BLEND`。映射为同通道数 FP16（均支持颜色附件、混合、采样与线性过滤）；仅带 `COLOR_ATTACHMENT` usage 的 Image 与对应 `ImageFormatProperties` 查询被替换，普通 SNORM 贴图保持原生格式；绝不修改调用方只读 `pNext` 链。
- **SPIR-V 超大结构体拆分（`src/spv_struct_split.c`）**：真机回读与 RenderDoc 帧分析证实，毕昇编译器对 `OpTypeStruct` 中 `member_idx >= 256` 的成员会丢弃 `OpMemberDecorate Offset` 并退回紧凑自然对齐，导致含 295 成员的 Complementary/Iris `iris_FrameUniforms` UBO 后段偏移漂移 -136..-172 字节（`viewWidth` 读 0 引发 `TAAJitter` 产生 `-inf` 裁剪地形、`skyColor` 读错矩阵导致黑天绿云）。包装层在 `m13_CreateShaderModule` 中对所有含 >256 成员的 `Block`/`BufferBlock` 结构体执行零分配快路径检测，命中后将其拆分为 16 字节对齐、每块 ≤256 成员的两级嵌套子结构体，并同步重映射 `OpMemberName`、`OpMemberDecorate`、`OpMemberDecorateString` 及全路径 `OpAccessChain`（兼容单 UBO 与 UBO 描述符数组），全程不修改调用方 `const VkShaderModuleCreateInfo`（设 `M13_NO_SPV_STRUCT_SPLIT=1` 可关闭）。
- **`vkGetQueryPoolResults` 校验规范化（`src/maleoon_fcl.c`）**：原厂 `vkGetQueryPoolResults`（`0x2c9a40`）未区分 `queryCount == 1` 与 `queryCount > 1`，无条件检查 `stride >= minStride`（4/8/16）与 `dataSize / queryCount >= stride`，导致符合 Vulkan 规范的 `queryCount == 1, stride == 0`（如 Minecraft 原生 Vulkan 帧时间戳查询）反复刷屏 `Stride is too small` 并返回 `-1`。包装层在 `m13_GetQueryPoolResults` 中对 `queryCount == 1` 且 `dataSize >= minStride` 时将越界 `stride` 规范化为 `minStride`，并对 `queryCount > 1` 合法紧缩尾部 `dataSize` 补齐至 `queryCount * stride`（原厂内部读取器仅按 `i * stride` 写入，不越界触碰尾部）。
- **零配置内置异步呈现防闪回（`src/async_present.c` + ICD 兜底）**：FCL 使用 `TextureView` + HWUI Skia OpenGL 合成，且华为系统强制 `debug.sf.latch_unsignaled=1` 与 `debug.sf.disable_backpressure=1`。若仅在 ICD `vkQueueSignalReleaseImageANDROID` 内同步等待，虽然可根治闪回但会把 CPU/GPU 串行化（耗时变为 `T_cpu + T_gpu`，帧率腰斩）。`libmaleoon_wrap.so` 内置 `async_present` 引擎：在 `vkCreateDevice` / 呈现路径中通过 `dlsym` + `dl_iterate_phdr` 跨命名空间自动发现 `libpojavexec.so` 导出的 `pojav_environ->pojavWindow`（`ANativeWindow*`，校验 `_wnd` 魔数 `0x5f776e64`），默认直接将 `ANativeWindow::queueBuffer`（偏移 `0xb0`）与 `cancelBuffer`（偏移 `0xb8`）挂接到后台 FIFO 线程，主渲染线程非阻塞返回、后台线程 `poll(releaseFenceFd)` 完毕后以 `NO_FENCE(-1)` 提交，零配置实现 0 闪回且保留 CPU/GPU 并行流水线（可设 `M13_ASYNC_PRESENT=0` 关闭或 `M13_SYNC_PRESENT=1` 启用同步兜底）。
