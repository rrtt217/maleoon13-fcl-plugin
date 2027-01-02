# Maleoon 910 Vulkan 1.3 解锁与兼容 FCL 自定义驱动插件

本项目是一个 **FoldCraftLauncher (FCL) 自定义驱动插件** 的完整源码工程，用于在华为 Maleoon 910（`hvgr_v200`）GPU 上解锁并兼容运行 Minecraft Java 版（`renderpearl` 原生 Vulkan 后端）及 Iris 光影。

## 1. 背景与核心原理

Maleoon 910 的原厂闭源驱动 `vulkan.hvgr_v200.so` 内部包含大量 Vulkan 1.3 核心实现，但被硬编码在接口层与版本校验上（对外报告 `1.2.231`，ICD interface version 固定返回 `3`），且部分扩展/特性存在缺失或校验限制。本插件通过 FCL 的自定义驱动机制，在不修改系统驱动文件的前提下，在**隔离 driver 命名空间（driverNs）**内以包装层方式介入系统 loader 与原厂 ICD 之间。

核心链路（已在真机验证）：
1. 系统 loader 调 `HMI` → `methods->open("vk0")` 获取 `hw_device_t`；
2. 本包装层暴露 `HMI`，将其 `methods[0]` 替换为 `my_hal_open`：调用原厂 `open` 后复制结构体，仅把偏移 `0x88`（第 17 个槽位）的 GIPA 替换为 `m13_GetInstanceProcAddr`；
3. 系统 loader 随后的 `vkCreateInstance`/`vkCreateDevice`/`vkGetDeviceProcAddr` 及设备命令分发均通过本包装层转发到原厂驱动。

## 2. 实现的功能与源码对应

| 功能 | 实现位置 | 说明 |
|---|---|---|
| 零闭源系统 SP-HAL 直连加载 | `src/vendor_loader.c`、`src/vendor_loader.h` | **v0.2.0+ 默认模式**：APK 不再内置任何华为闭源驱动或系统 `.so`（体积 ~57 KB）；运行时通过三级 `sphal` 命名空间探测 + `open("/vendor/lib64/hw/vulkan.*.so")` + `ANDROID_DLEXT_USE_LIBRARY_FD`（非 `"vulkan."` 虚拟名，避免 FCL hook 递归）直接映射本机原厂驱动与毕昇编译器，并向下兼容本地 `libhvgr_vendor_orig.so` / `M13_VENDOR_LIB` |
| HMI / GIPA / GDPA 拦截与系统扩展保留 | `src/maleoon_fcl.c` | 保留系统 `libvulkan.so` 的原生 `VK_KHR_swapchain`、`VK_KHR_android_surface` 等 loader 扩展 |
| 解锁 `apiVersion 1.3.0` 与原厂隐藏扩展/特性 | `src/maleoon_fcl.c` | 解锁 13/15 `Vulkan13Features`（已移除导致毕昇 LLVM 崩溃的 `shaderDemoteToHelperInvocation` 与 `shaderTerminateInvocation`）及隐藏扩展：`VK_KHR_dynamic_rendering`、`VK_KHR_copy_commands2`、`VK_KHR_maintenance4`、`VK_EXT_extended_dynamic_state`、`VK_EXT_extended_dynamic_state2`、`VK_EXT_private_data`、`VK_EXT_pipeline_creation_cache_control`、`VK_EXT_subgroup_size_control`、`VK_KHR_shader_integer_dot_product`、`VK_KHR_zero_initialize_workgroup_memory`、`VK_EXT_image_robustness`、`VK_KHR_format_feature_flags2`、`VK_EXT_pipeline_creation_feedback`、`VK_EXT_texel_buffer_alignment`、`VK_EXT_tooling_info` 及 core 特性 `variableMultisampleRate`；修复 `Vulkan13Properties::maxBufferSize=0`；补全 KHR/EXT 别名映射 |
| 华为原厂 `super_cache` 磁盘管线缓存 | `src/maleoon_fcl.c` | `vkCreateDevice` 后自动调用原厂 `vkSetDeviceCacheDirHUAWEI` 启用持久化管线缓存（优先 `<app_cache>/m13_vk_cache`，支持 `M13_SHADER_CACHE=0` 关闭或 `M13_SHADER_CACHE_DIR` 覆盖），大幅缩短二次启动与切换光影编译耗时 |
| 零配置内置异步呈现防闪回（满帧率） | `src/async_present.c`、`src/maleoon_fcl.c` | 直接内置于 `libmaleoon_wrap.so`：跨命名空间自动探测 **SDL3（MC 26.3/26.4+，`SDL.window.android.window`）** 与 **GLFW（`pojav_environ->pojavWindow`）** 的 `ANativeWindow*`，零环境变量/零手动配置自动把 `ANativeWindow::queueBuffer` 移交独立后台 FIFO 线程 `poll(releaseFenceFd)` 完毕后再以 `NO_FENCE(-1)` 提交，消除华为 `latch_unsignaled=1` + `TextureView` 整帧闪回且保持 CPU/GPU 流水线并行（默认开启，可设 `M13_ASYNC_PRESENT=0` 关闭，或 `M13_SYNC_PRESENT=1` 切回同步兜底） |
| 语义特征码解锁 `vertexPipelineStoresAndAtomics` | `src/vendor_loader.c` (`m13_unlock_vendor_validator`) | 扫描原厂可执行段 `PT_LOAD && PF_X`，按 Vulkan C ABI 偏移（`pEnabledFeatures +0x40`、`Features2.features +0x10` / `pNext +0x8`）+ 同目标 `bl` / `cbnz w0` 进行全局唯一性匹配，仅唯一命中时通过私有 COW 页 `mprotect` 写入 `NOP`（幂等安全，零硬编码偏移；可设 `M13_SKIP_VALIDATOR_PATCH=1` 跳过） |
| `protectedMemory` 修正与 mutex 生命周期保护 | `src/maleoon_fcl.c` | 上报 `protectedMemory=false`；隔离命名空间内将 `pthread_mutex_destroy` 改为空操作，规避退出时 SIGABRT |
| `VK_KHR_push_descriptor` 软件模拟 | `src/maleoon_fcl.c` | 池分配 + 增量合并缓存 + `vkCmdPushDescriptorSetWithTemplateKHR` 模板推送（含任意 stride 解包）+ 布局干扰清理 + CB 生命周期回收 + 未使用时无锁原子快路径透传 |
| `VK_EXT_vertex_attribute_divisor` 软件模拟 | `src/divisor_emul.c`、`src/divisor_expand.comp` | compute 预展开实例顶点属性（支持直接/间接/索引间接绘制、动态工作组数、统一屏障合并、未使用时无锁快路径及完整 Pool/Device 显存回收）；draw 后恢复原绑定；提交时插入伴随 CB |
| SNORM 渲染目标 → FP16 透明格式替代 | `src/maleoon_fcl.c`、`src/fmt_sub.h` | 7 种不支持 `COLOR_ATTACHMENT` 的 SNORM 格式（含 `R8G8B8_SNORM`）映射到同通道数 FP16；仅替换带 `COLOR_ATTACHMENT` usage 的 Image（普通 SNORM 贴图保持原生字节布局）；同步替换查询/视图/RenderPass/管线格式 |
| SPIR-V 超大结构体透明拆分（毕昇偏移缺陷修复） | `src/spv_struct_split.c`、`src/spv_struct_split.h`、`src/maleoon_fcl.c` | 毕昇编译器对超过 256 成员的 `OpTypeStruct` 会丢弃 `member_idx >= 256` 的 `Offset` 装饰并退化为紧凑对齐（导致 Complementary 等光影的 295 成员 `iris_FrameUniforms` 漂移 -136..-172 字节，出现黑天/地形消失/绿云）。`vkCreateShaderModule` 中零分配快路径检测并透明拆分为 16 字节对齐、每块 ≤256 成员的两级嵌套子结构体与重映射 `OpAccessChain`（`M13_NO_SPV_STRUCT_SPLIT=1` 可关闭） |
| SPIR-V 链式 `OpAccessChain` 扁平化与 `OpInBoundsAccessChain` 降级（毕昇缺陷修复） | `src/spv_ac_merge.c`、`src/spv_ac_merge.h`、`src/maleoon_fcl.c` | 毕昇编译器对 `OpAtomic*` 仅解包 1 层 `OpAccessChain`/`OpInBoundsAccessChain`（及 1 层 `OpCopyObject`），链式嵌套访问链会构造空符号名 IR 节点并在 CSE/GVN 哈希时 `SIGSEGV`；且前端 9+ 处路径仅识别 `OpAccessChain (65)` 而遗漏 `OpInBoundsAccessChain (66)` 导致 `OpStore` 写入静默丢弃。`vkCreateShaderModule` 中在结构体拆分之前以零分配快路径透明合并链式访问链、将所有 `OpInBoundsAccessChain` 降级为语义等价的 `OpAccessChain`、穿透中间 `OpCopyObject` 并传播 `NonUniform` 装饰（`M13_NO_SPV_AC_MERGE=1` 可关闭） |
| `vkGetQueryPoolResults` 步长校验规范化 | `src/maleoon_fcl.c` | 修复原厂驱动在 `queryCount == 1` 且 `stride == 0`（或 `> dataSize`）及多查询紧缩尾部 `dataSize` 时过度报错刷屏 `Stride is too small` 并返回 `-1` 的规范违背问题，使 Minecraft 原生 Vulkan 帧时间戳等查询正常返回 |
| 原厂驱动确定性逻辑缺陷透明修复（Bliss / 春 v2 / Starling 崩溃与 OOM 等） | `src/hvgr_workarounds.c`、`src/hvgr_workarounds.h` | 透明修复 7 组经汇编与真机证实的原厂驱动缺陷：① ≥9 个 `LOAD_OP_LOAD` 表面 + 0 draw（RenderPass / NextSubpass / DynamicRendering）引发的孤立 ReadBack Binning GPU Reset（Bliss 根因，自动补发零副作用视锥外 VS-only 绘制，`M13_NO_EMPTY_RP_FIX=1` 可关闭）；② 几何着色器（GS）间接绘制二次方步长越界 GPU Reset 及每 draw `3..9 × 128 MB` VA / 物理内存耗尽 OOM（春 v2 根因：主机写入的间接缓冲透明转为直接 `vkCmdDraw[Indexed]` 降至 KB 级分配并跳过空槽，`M13_NO_GS_INDIRECT_DIRECT=1` 可关闭；GPU 写入或 `SIMULTANEOUS_USE` CB 自动回退单次拆分，`M13_NO_GS_INDIRECT_FIX=1` 可关闭）；③ `vkCmdBindVertexBuffers2[EXT]` 空 `pStrides` 崩溃、跨槽清零动态 stride 与未识别 `VK_WHOLE_SIZE`；④ `vkCmdBeginRendering` 深度/模板清除值与空深度视图丢弃模板；⑤ `vkCmdWaitEvents2` 多图像屏障丢弃与阶段遗漏；⑥ `vkCmdPipelineBarrier(2)` `STAGE_NONE` 早退与图像屏障/64 位访问掩码丢失；⑦ `vkCreateDescriptorSetLayout` / `vkGetDescriptorSetLayoutSupport` 空 `BindingFlags` 导致未初始化 `pfnFree` 堆损坏（如 Rust 悬空切片指针 `0x4`）与 `ci->bindingCount > 0` 空标志解引用崩溃（`M13_NO_DSL_FIX=1` 可关闭） |
| 统计、批处理编译与失败 compute 现场抓取 | `src/maleoon_fcl.c` | `[m13-stat]` 每 3 秒增量统计；`vkCreateComputePipelines` 优先整批并行编译，仅失败时回退转储 `/sdcard/FCL/m13_dump_<序号>.{spv,txt,spec}`；仅缓存 Compute SPIR-V 降低统一内存占用 |

## 3. 目录结构

```
maleoon13-fcl-plugin/
├── README.md                         # 项目总说明
├── LICENSE-NOTICE.md                 # 许可与第三方闭源组件说明
├── AndroidManifest.xml               # FCL 插件元数据与版本号
├── java/com/mio/plugin/maleoonwrap/  # 带 LAUNCHER intent-filter 的 Activity（FCL 扫描插件必需）
├── src/                              # C 包装层与 SPIR-V 源码
├── config/maleoon.keystore           # 自建 APK 签名密钥库（见下方签名说明）
├── scripts/                          # 构建、厂商库收集、SPIR-V 头生成脚本
├── tests/                            # 隔离命名空间 GPU 回归测试套件
└── docs/ARCHITECTURE.md              # 逆向要点与实现细节参考
```

## 4. 构建环境（Termux）

在 Android 的 Termux（bionic 环境）中执行，依赖工具：
`clang`、`glslangValidator`、`aapt2`、`d8`、`apksigner`、`openjdk-21`（`javac`/`jar`）、`python3`。

头文件目录自动探测顺序：环境变量 `VULKAN_INCLUDE_DIR` → `$HOME/maleoon13/hdrs/include` → Termux 默认 include（`$PREFIX/include`）。

### 一键构建 FCL APK（默认纯开源零闭源 APK）
```sh
./scripts/build_apk.sh
```
输出：`build/out/Maleoon-VK13-FCL-Driver-v<versionName>.apk`（版本号自动读取 `AndroidManifest.xml`，**无需收集任何厂商闭源或系统 `.so`**）。传入 `--adpkg` 可在同一命令中顺便生成 `.adpkg`。

### 构建 AdrenoTools 兼容驱动包（`.adpkg`）
适用于支持 AdrenoTools `.adpkg` 驱动包的启动器/模拟器（如 Starling、Zalith 等，仅需 `clang` 与 `python3`，无需 Java/`aapt2`/`d8`/`apksigner`）：
```sh
./scripts/build_adpkg.sh
```
输出：`build/out/Maleoon-VK13-Driver-v<versionName>.adpkg`（ZIP 内含标准 `schemaVersion=1` 的 `meta.json` 与 `libmaleoon_wrap.so`；支持 `--regen-spv`、`--bundle-vendor`、`--skip-build`）。

如需兼容旧版“内置厂商库”本地打包方式，可传 `--bundle-vendor`（原厂驱动来源默认 `$HOME/hvgr`，可通过 `export VENDOR_DIR=/path/to/libs` 覆盖）：
```sh
./scripts/build_apk.sh --bundle-vendor
./scripts/build_adpkg.sh --bundle-vendor
```
输出：`build/out/Maleoon-VK13-FCL-Driver-v<versionName>-bundled.apk` / `Maleoon-VK13-Driver-v<versionName>-bundled.adpkg`。

若修改了 `src/divisor_expand.comp`，先重生成内嵌 SPIR-V 头再打包（也可 `./scripts/build_apk.sh --regen-spv` 一步完成）：
```sh
./scripts/gen_spv_header.sh
./scripts/build_apk.sh
```
`src/divisor_spv.h` 已随包附带预生成版本，没改 `.comp` 时直接构建即可。

### 签名说明（同签名覆盖升级必需）
`config/maleoon.keystore` 是本项目自建的签名密钥，保证不同次构建的版本可同签名覆盖安装：
- alias：`maleoon`
- storepass / keypass：`maleoon123`
（这是公开的测试密钥，不含任何个人凭证；如需分发可换为自己的密钥并同步修改 `scripts/build_apk.sh` 中的参数。）

## 5. 回归测试（隔离 driverNs）

在 Termux 中运行：
```sh
./tests/run_tests.sh
```
`tests/redirect_isolated.c` 通过 linker 内部接口创建与 FCL `hook.c` 相同参数的隔离命名空间（`type=3`、`ld_lib_path=NULL`、`default_lib_path=DRIVER_PATH`、`permitted_paths=NULL`）加载插件，并在**不设置 `LD_LIBRARY_PATH`、不预加载外部 mutex shim** 的条件下做真 GPU 测试。

默认以**零闭源模式**运行（`build/driver_path` 中仅放 1 个 `libmaleoon_wrap.so`，不含任何厂商或系统 `.so`），按**激活方式分 5 类、共 34 项**（支持 `./tests/run_tests.sh <分类或关键字>` 筛选，详见 [tests/README.md](tests/README.md)）：
- `01_loader/`（3 项）：零闭源 `sphal+fd` 加载与 HWUI 共存、`vkQueueSignalReleaseImageANDROID` 同步兜底、`ANativeWindow` 异步防闪回（SDL3 / `pojav_environ` / `cancelBuffer` / 禁用开关）。
- `02_core_unlocked/`（3 项）：`apiVersion 1.3.0` / `Vulkan13Properties` / `protectedMemory=0` / 13/15 `Vulkan13Features`（`demote`/`terminate` 明确关闭）、`vertexPipelineStoresAndAtomics` 真 GPU 写与 2× TBDR 原子记录、`variableMultisampleRate` 0 附件 1x/4x `gl_SampleMaskIn` 64/64 精确。
- `03_ext_unlocked/`（15 项，一扩展一文件）：`dynamic_rendering`、`copy_commands2`、`maintenance4`、`synchronization2`（原生+KHR 别名）、`extended_dynamic_state`（含 EDS2）、`private_data`、`pipeline_creation_cache_control`、`subgroup_size_control`、`shader_integer_dot_product`、`zero_initialize_workgroup_memory`、`image_robustness`、`format_feature_flags2`、`pipeline_creation_feedback`、`texel_buffer_alignment`、`tooling_info`。
- `04_ext_emulated/`（11 项）：`VK_KHR_push_descriptor` 模拟、`VK_EXT_vertex_attribute_divisor` 硬件优先/compute 混合路径、SNORM → FP16 透明替代（全 7 格式 + `RenderPass(2)` + `FormatProperties(2)`）、SPIR-V >256 成员 `Block` 结构体透明拆分（单 UBO + UBO 数组）、SPIR-V 链式 `OpAccessChain` 透明扁平化（含 `OpCopyObject` / `OpAtomic*` 及与 >256 结构体拆分组合）、`vkGetQueryPoolResults` `stride`/`dataSize` 规范化修复、≥9 LOAD 表面空 Pass GPU Reset 修复、GS 间接绘制二次方步长修复、`BindVertexBuffers2` & `BeginRendering` D/S 修复、`PipelineBarrier(2)` / `WaitEvents2` 修复、`vkCreateDescriptorSetLayout` / `vkGetDescriptorSetLayoutSupport` 空 `BindingFlags` 与悬空指针修复。
- `05_vendor_private/`（2 项）：`HUAWEI super_cache` 跨 Device 缓存与禁用开关、compute 批处理快速路径与失败转储。

若要对**最终打包签名后的 APK 抽出的库**做闭环测试：
```sh
mkdir -p build/apk_extracted
unzip -j build/out/Maleoon-VK13-FCL-Driver-*.apk 'lib/arm64-v8a/*.so' -d build/apk_extracted
DRIVER_SO_DIR="$PWD/build/apk_extracted" ./tests/run_tests.sh
```

## 6. 在 FCL 中的使用与已知边界

- 安装后在 FCL「插件管理」确认启用，版本设置驱动选 **`Maleoon 910 VK1.3 Wrap`**，并**关闭「使用系统 Vulkan 驱动」**。
- 「跳过 Vulkan 检测」建议开启（FCL 自带检测脚本对自定义驱动 hook 可能误报 `linker hook inactive`，不影响游戏实际加载）。
- **MC 26.4+**：默认 `preferredGraphicsBackend: "default"` 即自动进入原生 Vulkan，且不启用 `push_descriptor` 与 `dynamic_rendering`（包装层模拟零触发）。
- **MC 26.2–26.3**：把 `preferredGraphicsBackend` 设为 `"vulkan"`；Iris 需要的 `vertexPipelineStoresAndAtomics` 已由插件解锁。
- 实测可在 26.4.1 原生 Vulkan 正常出画面的光影：**Complementary Shaders、BSL v10.1.10、photon v1.4、MakeUp-UltraFast 9.6b、Nostalgia v5.1、Sundial-Lite v1.3.0、Bliss、春 v2（功能正常，当前约 1 FPS）**。
- **硬件与原厂编译器边界**：不支持伪造硬件缺失的能力，包括光追（无 RT 硬件调度）、FP64（无硬件 fp64）、`logicOp`、`dualSrcBlend`、`shaderInt64`、`VK_EXT_shader_atomic_float`、`VK_EXT_shader_demote_to_helper_invocation` 与 `VK_KHR_shader_terminate_invocation`（后两者触发毕昇 LLVM 后端崩溃）；`maxComputeSharedMemorySize = 32768`（32KB）。此外 `vertexPipelineStoresAndAtomics` 幂等 SSBO 写正常，但真机 `atomicAdd` 会执行 2 次（已知 TBDR 非 Conformant 行为）；`VK_KHR_shader_integer_dot_product` 运算精确，但原厂 `*Accelerated` 属性报 `0`。部分重型光影若依赖上述桌面端特性或超出毕昇编译器/硬件上限，可能出现编译失败或画面异常。
- **统一内存压力**：GPU 显存与 JVM 堆共用系统内存，堆分配过大（>3.5GB）叠加超大光影编译峰值可能触发系统 LMK 杀进程。
