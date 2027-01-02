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
| 解锁 `apiVersion 1.3.0` 与原厂隐藏扩展/特性 | `src/vk13_caps.c`、`src/maleoon_fcl.c` | 解锁 13/15 `Vulkan13Features`（已移除导致毕昇 LLVM 崩溃的 `shaderDemoteToHelperInvocation` 与 `shaderTerminateInvocation`；`variableMultisampleRate` 因单 Subpass 混用采样率触发硬件 `RecoverCqError` 挂死而保持原厂诚实的 `VK_FALSE`）及 18 项隐藏/模拟扩展（含 `VK_KHR_vertex_attribute_divisor`、`VK_KHR_dynamic_rendering`、`VK_KHR_maintenance4` 等）；修复 `Vulkan13Properties::maxBufferSize=0`、`FormatProperties3` 缺失位与 `vkCreateDevice` 不支持特性校验；补全 KHR/EXT 别名映射与按设备扩展门控 |
| 华为原厂 `super_cache` 磁盘管线缓存 | `src/vk13_caps.c` | `vkCreateDevice` 后自动调用原厂 `vkSetDeviceCacheDirHUAWEI` 启用持久化管线缓存（优先 `<app_cache>/m13_vk_cache`，支持 `M13_SHADER_CACHE=0` 关闭或 `M13_SHADER_CACHE_DIR` 覆盖），大幅缩短二次启动与切换光影编译耗时 |
| 零配置内置异步呈现防闪回（满帧率） | `src/async_present.c`、`src/maleoon_fcl.c` | 直接内置于 `libmaleoon_wrap.so`：跨命名空间自动探测 **SDL3（MC 26.3/26.4+，`SDL.window.android.window`）** 与 **GLFW（`pojav_environ->pojavWindow`）** 的 `ANativeWindow*`，零环境变量/零手动配置自动把 `ANativeWindow::queueBuffer` 移交独立后台 FIFO 线程 `poll(releaseFenceFd)` 完毕后再以 `NO_FENCE(-1)` 提交，消除华为 `latch_unsignaled=1` + `TextureView` 整帧闪回且保持 CPU/GPU 流水线并行（默认开启，可设 `M13_ASYNC_PRESENT=0` 关闭，或 `M13_SYNC_PRESENT=1` 切回同步兜底） |
| 语义特征码解锁 `vertexPipelineStoresAndAtomics` | `src/vendor_loader.c` (`m13_unlock_vendor_validator`) | 扫描原厂可执行段 `PT_LOAD && PF_X`，按 Vulkan C ABI 偏移（`pEnabledFeatures +0x40`、`Features2.features +0x10` / `pNext +0x8`）+ 同目标 `bl` / `cbnz w0` 进行全局唯一性匹配，仅唯一命中时通过私有 COW 页 `mprotect` 写入 `NOP`（幂等安全，零硬编码偏移；可设 `M13_SKIP_VALIDATOR_PATCH=1` 跳过） |
| `protectedMemory` 修正与 mutex 生命周期保护 | `src/vk13_caps.c`、`src/maleoon_fcl.c` | 上报 `protectedMemory=false` 并拒绝非法开启；隔离命名空间内将 `pthread_mutex_destroy` 改为空操作，规避退出时 SIGABRT |
| `VK_KHR_push_descriptor` 软件模拟 | `src/push_desc_emul.c`、`src/push_desc_emul.h` | 池分配 + 增量合并缓存 + `vkCmdPushDescriptorSetWithTemplateKHR` 模板推送（含任意 stride 解包）+ 布局干扰清理 + CB 生命周期回收 + 未使用时无锁原子快路径透传 |
| `VK_EXT/KHR_vertex_attribute_divisor` 软件模拟 | `src/divisor_emul.c`、`src/divisor_expand.comp` | compute 预展开实例顶点属性（支持直接/间接/索引间接/`IndirectCount` 绘制与二级 CB `ExecuteCommands`、动态工作组数、统一屏障合并、未使用时无锁快路径及完整 Pool/Device 显存回收）；draw 后恢复原绑定；提交时插入伴随 CB |
| SNORM 渲染目标 → FP16 透明格式替代 | `src/fmt_sub.c`、`src/fmt_sub.h` | 7 种不支持 `COLOR_ATTACHMENT` 的 SNORM 格式（含 `R8G8B8_SNORM`）映射到同通道数 FP16；仅替换带 `COLOR_ATTACHMENT` usage 的 Image（普通 SNORM 贴图保持原生字节布局）；同步替换查询/视图/RenderPass/管线与 `GetDevice*MemoryRequirements` 格式（`M13_NO_SNORM_SUB=1` 可关闭） |
| SPIR-V 透明重写管线（Pass 0–4） | `src/spv/shader_mod.c`、`src/spv/spv_ac_merge.c`、`src/spv/spv_struct_split.c`、`src/spv/spv_sudot_fix.c`、`src/spv/spv_ssbo_atomic_bda.c` | 在 `vkCreateShaderModule` 中零分配快路径串联 Pass 0–3 修复毕昇编译器缺陷：Pass 0 剥离被 `BuiltIn WorkgroupSize` 覆盖的 `LocalSizeId`；Pass 1 扁平化链式 `OpAccessChain` 并降级 `OpInBoundsAccessChain`（`M13_NO_SPV_AC_MERGE=1` 可关闭）；Pass 2 拆分 >256 成员 `Block`/`BufferBlock` `OpTypeStruct`（`M13_NO_SPV_STRUCT_SPLIT=1` 可关闭）；Pass 3 将 `v{2,3,4}i16 -> i32` `OpSUDot*` 降级为 `sext*sext + corr<<16` 与 64 位饱和累加绕开毕昇 `SMUL16` 错选（`M13_NO_SPV_SUDOT_FIX=1` 可关闭）；Pass 4 在管线创建期惰性将 SSBO 描述符数组上的 `OpAtomic*` 重写为 `PhysicalStorageBuffer64`（BDA）并经影子 `uvec2` 地址表寻址，绕开毕昇丢弃描述符数组下标与 `hdaadd1D` 崩溃（`M13_NO_SSBO_ARR_ATOMIC_FIX=1` 可关闭） |
| `vkGetQueryPoolResults` 步长校验规范化 | `src/maleoon_fcl.c` | 修复原厂驱动在 `queryCount == 1` 且 `stride == 0`（或 `> dataSize`）及多查询紧缩尾部 `dataSize` 时过度报错刷屏 `Stride is too small` 并返回 `-1` 的规范违背问题，使 Minecraft 原生 Vulkan 帧时间戳等查询正常返回 |
| 原厂驱动确定性逻辑缺陷透明修复（Bliss / 春 v2 / Starling / Revelation 自动曝光等） | `src/hvgr_workarounds.h`、`src/wa/` | 按缺陷域拆分为 7 个模块透明修复经汇编与真机证实的原厂驱动缺陷：`wa_empty_rp.c`（≥9 `LOAD_OP_LOAD` 空 Pass GPU Reset，`M13_NO_EMPTY_RP_FIX=1` 关闭）、`wa_gs_indirect.c`（GS 间接绘制二次方步长与 128 MB/draw VA/RAM 耗尽，`M13_NO_GS_INDIRECT_DIRECT=1` / `M13_NO_GS_INDIRECT_FIX=1` 关闭）、`wa_vertex_stride.c`（`BindVertexBuffers2` 空指针/跨槽清零/`VK_WHOLE_SIZE` 与多绑定动态 stride 管线特化、`M13_NO_DYN_STRIDE_FIX=1` 关闭）、`wa_dyn_rendering.c`（`BeginRendering` D/S 补面与 `SUSPENDING`/`RESUMING` 拆 Pass，`M13_NO_SUSPEND_SPLIT=1` 关闭）、`wa_sync.c`（`PipelineBarrier(2)` / `SetEvent2` / `WaitEvents(2)` 修复）、`wa_core.c`（`CreateDescriptorSetLayout` 空 `BindingFlags` 与悬空 `pBindings` 修复，`M13_NO_DSL_FIX=1` 关闭）、`wa_bda_table.c`（零新增 Set 影子 GPU 地址表与池容量预留，配合 Pass 4 修复 SSBO 描述符数组 `OpAtomic*` 落回槽 `[0]` 缺陷，`M13_NO_SSBO_ARR_ATOMIC_FIX=1` 关闭） |
| 统计、批处理编译与失败 compute 现场抓取 | `src/maleoon_fcl.c`、`src/spv/shader_mod.c` | `[m13-stat]` 每 3 秒增量统计；`vkCreateComputePipelines` 优先整批并行编译，仅失败时回退转储 `/sdcard/FCL/m13_dump_<序号>.{spv,txt,spec}`；仅缓存 Compute SPIR-V 降低统一内存占用 |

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

默认以**零闭源模式**运行（`build/driver_path` 中仅放 1 个 `libmaleoon_wrap.so`，不含任何厂商或系统 `.so`），按**激活方式分 5 类、共 35 项**（支持 `./tests/run_tests.sh <分类或关键字>` 筛选，详见 [tests/README.md](tests/README.md)）：
- `01_loader/`（3 项）：零闭源 `sphal+fd` 加载与 HWUI 共存、`vkQueueSignalReleaseImageANDROID` 同步兜底、`ANativeWindow` 异步防闪回（SDL3 / `pojav_environ` / `cancelBuffer` / 禁用开关）。
- `02_core_unlocked/`（3 项）：`apiVersion 1.3.0` / `Vulkan13Properties` / `protectedMemory=0` / 13/15 `Vulkan13Features`（`demote`/`terminate` 明确关闭）与 `vkCreateDevice` 不支持特性校验、`vertexPipelineStoresAndAtomics` 真 GPU 写与 2× TBDR 原子记录、`variableMultisampleRate == VK_FALSE` 诚实上报与拒启用校验及跨 Subpass 1x/4x MSAA 正常验证。
- `03_ext_unlocked/`（15 项，一扩展一文件）：`dynamic_rendering`、`copy_commands2`、`maintenance4`（含 `LocalSizeId` 覆盖剥离与 `GetDevice*MemoryRequirements` 一致性）、`synchronization2`（原生+KHR 别名）、`extended_dynamic_state`（含 EDS2 与动静管线切换）、`private_data`、`pipeline_creation_cache_control`、`subgroup_size_control`、`shader_integer_dot_product`（含 `OpSUDot*` 16 位向量 SPIR-V Pass 3 降级校验）、`zero_initialize_workgroup_memory`、`image_robustness`、`format_feature_flags2`、`pipeline_creation_feedback`、`texel_buffer_alignment`、`tooling_info`。
- `04_ext_emulated/`（12 项）：`VK_KHR_push_descriptor` 模拟、`VK_EXT/KHR_vertex_attribute_divisor` 硬件优先/compute 混合路径（含 `Draw[Indexed]IndirectCount` 与二级 CB 转发）、SNORM → FP16 透明替代（全 7 格式 + `RenderPass(2)` + `FormatProperties(2)`）、SPIR-V >256 成员 `Block` 结构体透明拆分（单 UBO + UBO 数组）、SPIR-V 链式 `OpAccessChain` 透明扁平化（含 `OpCopyObject` / `OpAtomic*` 及与 >256 结构体拆分组合）、SSBO 描述符数组 `OpAtomic*` 下标丢失透明修复（BDA 影子地址表 + `NonUniform` + Fragment + `UPDATE_AFTER_BIND`/`VARIABLE_DESCRIPTOR_COUNT`）、`vkGetQueryPoolResults` `stride`/`dataSize` 规范化修复、≥9 LOAD 表面空 Pass GPU Reset 修复、GS 间接绘制二次方步长修复、`BindVertexBuffers2` & `BeginRendering` D/S 与 `SUSPENDING`/`RESUMING` 拆 Pass 修复、`PipelineBarrier(2)` / `SetEvent2` / `WaitEvents2` 修复、`vkCreateDescriptorSetLayout` / `vkGetDescriptorSetLayoutSupport` 空 `BindingFlags` 与悬空指针修复。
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
- 实测可在 26.4.1 原生 Vulkan 正常出画面的光影：**Complementary Shaders、BSL v10.1.10、photon v1.4、MakeUp-UltraFast 9.6b、Nostalgia v5.1、Sundial-Lite v1.3.0、Bliss、春 v2（功能正常，当前约 1 FPS）、Revelation（启用 `SUBGROUP_OPS` 避开 `GenSkySH.comp` 32 KB `shared` 填充超限，自动曝光已修复）**。
- **硬件与原厂编译器边界**：不支持伪造硬件缺失的能力，包括光追（无 RT 硬件调度）、FP64（无硬件 fp64）、`logicOp`、`dualSrcBlend`、`shaderInt64`、`VK_EXT_shader_atomic_float`、`VK_EXT_shader_demote_to_helper_invocation` 与 `VK_KHR_shader_terminate_invocation`（后两者触发毕昇 LLVM 后端崩溃）；`maxComputeSharedMemorySize = 32768`（32KB）。此外 `vertexPipelineStoresAndAtomics` 幂等 SSBO 写正常，但真机 `atomicAdd` 会执行 2 次（已知 TBDR 非 Conformant 行为）；`VK_KHR_shader_integer_dot_product` 运算精确，但原厂 `*Accelerated` 属性报 `0`。部分重型光影若依赖上述桌面端特性或超出毕昇编译器/硬件上限，可能出现编译失败或画面异常。
- **统一内存压力**：GPU 显存与 JVM 堆共用系统内存，堆分配过大（>3.5GB）叠加超大光影编译峰值可能触发系统 LMK 杀进程。
