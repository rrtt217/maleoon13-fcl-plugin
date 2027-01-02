# AGENTS.md

面向 AI 编码代理的项目约束、结构索引与验证流程。面向人类用户的说明见 [README.md](README.md)，逆向细节见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)，测试目录说明见 [tests/README.md](tests/README.md)。

## 1. 不可违反的约束

- **零闭源默认**：禁止提交、默认打包或分发任何华为闭源/系统 `.so`（如 `vulkan.hvgr_v200.so`、`libbishenggpucompiler_v200.so`）。保留 `src/vendor_loader.c` 的 `sphal+fd` 直连机制；虚拟 soname **不得含 `"vulkan."` 子串**（会触发 FCL `liblinkerhook.so` 递归自引用）。
- **禁止硬编码原厂二进制偏移**：`m13_unlock_vendor_validator()` 仅允许基于 ARM64 语义特征码的唯一命中补丁（COW 私有页 + 幂等检查）。
- **禁止伪造能力**：硬件缺失或毕昇编译器崩溃的特性必须明确报 `VK_FALSE` 且不得加入 `kUnlockedExts[]`。
- **保持只读 `pNext` 与快路径**：不得原地篡改调用方 `const` `pNext` 链；保持 `g_pushLayoutCount`、`g_divPipeCount`、`g_divExpPending`、`g_subImageCount` 的无锁原子快路径。
- **不掩盖真实缺陷**：禁止为了变绿而放宽测试断言；若发现真机驱动/编译器异常，用独立用例或注释如实记录。
- **未要求时不升版/不推送**：未经用户要求不要改 `AndroidManifest.xml` 版本号、打 tag 或 push 远端。
- **不泄露凭据或私网地址**：不要在文档或提交中硬编码 SSH IP、密码或个人凭证。

## 2. 仓库索引

| 路径 | 职责 |
|---|---|
| `src/maleoon_fcl.c` | 薄入口分发：`HMI` / `GIPA` / `GDPA` / `kAliases[]`、CB/Pool/Device 生命周期扇出、`GetQueryPoolResults` 校验规范化、`QueueSignalReleaseImageANDROID` 同步兜底、`[m13-stat]` 统计与退出期 `pthread_mutex_destroy` no-op |
| `src/m13_common.h` | 跨模块公共哈希 `m13_bucket()`、具名统计下标 `enum M13StatIdx` 与核心转发声明 |
| `src/vk13_caps.{c,h}` | Vulkan 1.3 版本/属性/特性解锁、`kUnlockedExts[]`、`GDPA` 按设备扩展门控、`vkCreateDevice` 不支持特性校验（`m13_validate_requested_features`）与华为 `super_cache` 开启 |
| `src/push_desc_emul.{c,h}` | `VK_KHR_push_descriptor` 与 `DescriptorUpdateTemplate` 池分配、增量合并缓存、布局干扰清理与诊断转储 |
| `src/fmt_sub.{c,h}` | 7 种 SNORM 渲染目标 → FP16 映射、`FormatFeatureFlags2` 补位、`GetDevice*MemoryRequirements` 一致化与 Image/View/RenderPass 格式拦截 |
| `src/vendor_loader.{c,h}` | 零闭源 `sphal` + `ANDROID_DLEXT_USE_LIBRARY_FD` 加载原厂 ICD；ARM64 语义扫描解锁 `vertexPipelineStoresAndAtomics` 校验器 |
| `src/async_present.{c,h}` | 跨命名空间探测 SDL3 / `pojav_environ` 窗口，后台 FIFO 线程异步 `queueBuffer`（`M13_ASYNC_PRESENT=0` 关闭） |
| `src/divisor_emul.{c,h}` | `VK_EXT/KHR_vertex_attribute_divisor` compute 预展开（含 `Draw[Indexed]IndirectCount` 与二级 CB `ExecuteCommands`）、伴随 CB、屏障合并与生命周期回收 |
| `src/divisor_expand.comp` / `src/divisor_spv.h` | 预展开 compute shader 与预生成 SPIR-V 头（改 `.comp` 后需重跑 `scripts/gen_spv_header.sh` 或 `build_apk.sh --regen-spv`） |
| `src/spv/shader_mod.{c,h}` | `vkCreateShaderModule` Pass 0–3 编排（含 `LocalSizeId` 覆盖剥离）、Compute SPIR-V 缓存与 `vkCreateComputePipelines` 失败现场转储 |
| `src/spv/spv_ac_merge.{c,h}` | Pass 1：透明合并链式 `OpAccessChain` / `OpInBoundsAccessChain`（含 `OpCopyObject` 穿透与 `NonUniform` 传播；`M13_NO_SPV_AC_MERGE=1` 关闭） |
| `src/spv/spv_struct_split.{c,h}` | Pass 2：透明拆分 >256 成员 `Block`/`BufferBlock` `OpTypeStruct`（绕过毕昇丢弃 `member_idx >= 256` `Offset`；`M13_NO_SPV_STRUCT_SPLIT=1` 关闭） |
| `src/spv/spv_sudot_fix.{c,h}` | Pass 3：透明降级 `v{2,3,4}i16 -> i32` `OpSUDot` / `OpSUDotAccSat`（绕过毕昇 `SMUL16` 错选与饱和回绕；`M13_NO_SPV_SUDOT_FIX=1` 关闭） |
| `src/spv/spv_ssbo_atomic_bda.{c,h}` | Pass 4（管线期惰性）：将 SSBO/Uniform 描述符数组上的 `OpAtomic*` 经影子 `uvec2` 地址表重写为 `PhysicalStorageBuffer64`（`M13_NO_SSBO_ARR_ATOMIC_FIX=1` 关闭，统计项 `bdaFix`） |
| `src/hvgr_workarounds.h` + `src/wa/` | 原厂驱动确定性逻辑缺陷模块化修复：`wa_core.c`/`wa_internal.h`（共享状态、资源追踪、DSL 空 `BindingFlags` 清洗 `M13_NO_DSL_FIX=1`、GDPA 分发）、`wa_empty_rp.c`（≥9 LOAD 空 Pass 伪绘制 `M13_NO_EMPTY_RP_FIX=1`）、`wa_gs_indirect.c`（GS 间接绘制主机解包/拆分 `M13_NO_GS_INDIRECT_DIRECT=1`/`M13_NO_GS_INDIRECT_FIX=1`）、`wa_vertex_stride.c`（延迟句柄回收、动态 stride 管线特化 `M13_NO_DYN_STRIDE_FIX=1` 与 `BindVertexBuffers2`）、`wa_dyn_rendering.c`（`BeginRendering` D/S 与 `SUSPENDING`/`RESUMING` 拆 Pass `M13_NO_SUSPEND_SPLIT=1`）、`wa_sync.c`（`PipelineBarrier(2)` / `SetEvent2` / `WaitEvents(2)`）、`wa_bda_table.c`（零新增 Set 影子 GPU 地址表与池容量预留，`M13_NO_SSBO_ARR_ATOMIC_FIX=1` 关闭） |
| `scripts/build_so.sh` | 统一编译 `build/libmaleoon_wrap.so`（供 `build_apk.sh` 与 `build_adpkg.sh` 共用；支持 `--regen-spv`） |
| `scripts/build_apk.sh` | 构建纯开源 FCL APK（默认）及 `build/libmaleoon_wrap.so`；`--regen-spv` 重生头，`--bundle-vendor` 旧版离线打包，`--adpkg` 顺便打包 `.adpkg` |
| `scripts/build_adpkg.sh` | 构建 AdrenoTools 兼容驱动包（`.adpkg`，含 `meta.json` + `libmaleoon_wrap.so`，无需 Java/aapt2/apksigner；支持 `--regen-spv` / `--bundle-vendor` / `--skip-build`） |
| `tests/common/m13_test.h` | 测试公共 Vulkan 加载、内存、Buffer/Image/SPV 助手 |
| `tests/redirect_isolated.c` | 模拟 FCL `hook.c` 的隔离 `driverNs` 加载器 |
| `tests/run_tests.sh` | 自动发现并运行 `tests/0*/*.c`（支持分类或关键字参数过滤） |

## 3. 构建与验证流程

- **先判断当前主机**：运行 `uname -m` 与 `git remote -v`。非 Android `aarch64` 主机无 Maleoon GPU，只能做语法与 shader 编译检查；真机验证需在 `termux` 远端（地址见本地 `git remote -v`）执行。
- **本地主机预检**：
  - Shader：`glslangValidator -V tests/shaders/<file>`（Vulkan 1.3 扩展/SPIR-V 1.6 用 `--target-env vulkan1.3`）。
  - C 语法：`gcc -fsyntax-only -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Itests tests/0{2,3,4,5}_*/*.c`（`01_loader/*` 依赖 Android `<android/dlext.h>`，仅在 Termux 编译）。
- **Termux 真机验证**：
  - 临时文件写 `$TMPDIR`（Termux 无 `/tmp`）。
  - 改了 `src/` 必须先跑 `./scripts/build_apk.sh`（或仅更新 `.so`/`.adpkg` 时跑 `./scripts/build_adpkg.sh`）更新 `build/libmaleoon_wrap.so`（改了 `divisor_expand.comp` 加 `--regen-spv`）。
  - 全量测试：`./tests/run_tests.sh`（默认零闭源、`env -u LD_LIBRARY_PATH`、`LD_PRELOAD=libredirect_iso.so`）。
  - 单项/分类：`./tests/run_tests.sh 03_ext_unlocked` 或 `./tests/run_tests.sh copy_commands2`。

## 4. 新增扩展与测试规范

- **解锁扩展检查清单**（缺一不可）：
  1. 在 `src/vk13_caps.c` 的 `kUnlockedExts[]` 声明；
  2. 在 `src/vk13_caps.c` 的 `m13_GetPhysicalDeviceFeatures2` 同时处理 `Vulkan13Features` 与独立 `*Features` 结构体（保持与 `m13_CreateDevice` / `m13_validate_requested_features` 一致，例如 `protectedMemory` 两处均须置 `VK_FALSE`）；
  3. 必要时补齐 `src/maleoon_fcl.c` 的 `kAliases[]` 与 `src/vk13_caps.c` 的扩展门控位图（原厂 1.3 命令多为无 KHR/EXT 后缀名）；
  4. 在 `src/vk13_caps.c` 的 `m13_CreateDevice` 剥离原厂不认识的扩展名与模拟扩展特征结构体；
  5. **必须**添加真 GPU 执行回读测试（仅验证 `vkCreateDevice == VK_SUCCESS` 不算通过）。
- **测试目录组织**（严禁在 `tests/` 根目录堆放杂项测试或死 shader）：
  - `01_loader/`：加载链、`sphal+fd`、呈现拦截（不靠扩展名）。
  - `02_core_unlocked/`：Core 版本、属性、Features、校验器补丁。
  - `03_ext_unlocked/`：原厂隐藏扩展解锁/别名映射，**一扩展一文件**。
  - `04_ext_emulated/`：软件模拟与透明替代层。
  - `05_vendor_private/`：华为私有接口与包装层诊断设施。
  - 每个测试文件首行注释标明扩展/特性名与激活方式，统一复用 `../common/m13_test.h`，新增 shader 必须同步加入 `tests/run_tests.sh`。

## 5. 已知硬件 / 毕昇 / 驱动陷阱（避免重复踩坑）

- **毕昇 LLVM 后端崩溃（必须禁用）**：
  - `shaderInt64`、`VK_EXT_shader_atomic_float`；
  - `VK_EXT_shader_demote_to_helper_invocation`：`LLVM ERROR: Cannot select: intrinsic %llvm.hivoyager.helper.mask`（即使仅写 `demote;` 不调 `helperInvocationEXT()` 也崩溃）；
  - `VK_KHR_shader_terminate_invocation`：`LLVM ERROR: Cannot select: intrinsic %llvm.hivoyager.terminate`。
- **硬件静默失效或挂死（必须禁用）**：
  - `logicOp`、`dualSrcBlend`（含 `extendedDynamicState2LogicOp` / `PatchControlPoints`）；
  - `variableMultisampleRate`：0 附件单 Subpass 内混用采样率会触发 Maleoon TBDR 硬件挂死（`<GPU> RecoverCqError` / `VK_ERROR_DEVICE_LOST`，包括单 tile 降采样 `4x→1x` 以及多 tile 32×32 升采样 `2x→4x`）；**禁止伪造为 `VK_TRUE`**，保持原厂诚实的 `VK_FALSE`（通过 `vkCmdNextSubpass` 拆分为独立 Subpass 可正常使用不同采样率）。
- **已验证的非 Conformant / 特殊行为**：
  - `vertexPipelineStoresAndAtomics`：幂等 SSBO 写精确，VS/TCS/TES/GS 32 位原子操作在有合法输出时均正常工作（CTS `glsl.atomic_operations` VS/TCS/TES/FS/CS 32 位整数 160/160 PASS；独立探针验证 GS `atomicAdd` 精确），但 TBDR 下顶点 `atomicAdd` 可能执行 **2 次**；**原厂 GS→FS 缺失输出 varying 挂死陷阱**：当 Geometry Shader 输出未初始化变量（被毕昇 DCE 消除）导致 FS 读取无匹配 GS 输出的 location 时，原厂打印 `Interface match corresponding output is not found` 并触发 GPU 挂死重置（`MsyncDoErrFlow` / `VK_ERROR_DEVICE_LOST`，即使无任何原子操作亦必现；VS→FS 则安全容忍；这也是 CTS `glsl.atomic_operations.*_geometry[_reference]` 32 条全部 `DeviceLost` 的唯一根因）。
  - `VK_KHR_shader_integer_dot_product`：原厂 `*Accelerated` 属性均报 `0`；此外毕昇 LLVM 后端将 `mul(sext i16, zext i16)` 错选为有符号 `SMUL16` 且 `OpSUDotAccSat` 回绕而非饱和，导致 `v{2,3,4}i16 -> i32` `OpSUDot*` 全部高 16 位错误；包装层在 `m13_CreateShaderModule` 中通过 `src/spv/spv_sudot_fix.c` 分解为 `sext*sext + ((sext(a) & (sext(b) >>a 31)) << 16)` + 64 位 `(lo, hi)` 饱和累加透明修复（`M13_NO_SPV_SUDOT_FIX=1` 可关闭，CTS `09_integer_dot_product` 1,392/1,392 100% 通过）。
  - `VK_KHR_maintenance4`：毕昇错误地将 `OpExecutionModeId LocalSizeId` 置于 `BuiltIn WorkgroupSize` 之前（触发 `Alloc_memory_context error: size is invalid!`），包装层在 `m13_CreateShaderModule` Pass 0 透明剥离被 `BuiltIn WorkgroupSize` 覆盖的 `LocalSizeId`；同时拦截 `vkGetDevice{Buffer,Image}MemoryRequirements[KHR]` 与 `div_CreateBuffer`/`m13_CreateImage` 保持一致。**已知未修复编译器缺陷**：前光栅化阶段间（`VS/TC/TE → GS/TC/TE`）输出向量宽于输入向量（如 `vec4 → vec2/vec3`）时毕昇存在 inter-stage varying 布局不匹配（`-> frag` 全部正常，CTS 30 条 `interface_matching.vector_length` 失败）。
  - `VK_KHR_synchronization2`：CTS 中 23 条 `*_read_vertex_input` 失败源于 CTS 顶点着色器不写 `gl_Position` 且仅在 VS 写 SSBO，Maleoon TBDR 会在未写 `gl_Position` 时跳过顶点图元；常规带有效 `gl_Position` 的 `VERTEX_ATTRIBUTE_INPUT` 同步正常。
  - `VK_EXT_pipeline_creation_cache_control`：图形管线仅改 `colorWriteMask` 时原厂直接复用已编 shader 返回 `VK_SUCCESS`；测批次 miss 需更换 shader stage。
  - `VK_EXT/KHR_vertex_attribute_divisor`：按 Vulkan 规范为 `StepIndex = firstInstance + floor((instanceIndex - firstInstance) / divisor)`（即 `firstInstance + i / divisor`），不是 `floor(instanceIndex / divisor)`；已完整覆盖 `Draw[Indexed]IndirectCount` 与二级 CB `vkCmdExecuteCommands`。
  - SNORM→FP16：`GetPhysicalDeviceFormatProperties(2)` 当前无条件映射，`CreateImage` 仅在带 `COLOR_ATTACHMENT` 时映射（可设 `M13_NO_SNORM_SUB=1` 关闭以进行纯规范一致性测试）。
  - `vkCreateDevice` 特性校验：原厂驱动不校验不支持的特性位（导致传入 `VK_FALSE` 特性仍返回 `VK_SUCCESS`），包装层在 `m13_CreateDevice` 中经 `m13_validate_requested_features()` 按精确字段偏移校验核心与扩展 `*Features*` 结构体（避开 64 位奇数 `VkBool32` 结构体尾部 4 字节 padding），命中不支持特性直接返回 `VK_ERROR_FEATURE_NOT_PRESENT`。
  - 原厂 `vkCmdBeginRendering` 与 `SUSPENDING`/`RESUMING`：原厂 `0x395760` 在 `RESUMING` 时跳过 preload/clear，导致 `SUSPENDING`+`RESUMING` 配合 `LOAD_OP_LOAD` 擦除非对齐 `renderArea` 的半块硬件 tile 为 0；此外组合 D/S 视图仅绑定单方面时丢弃未绑定平面；包装层在 `src/wa/` 将 `SUSPENDING`/`RESUMING` 拆分为独立常规 Pass（`STORE` + 屏障 + `LOAD`，`M13_NO_SUSPEND_SPLIT=1` 可关闭）并为未绑定 D/S 平面补 `LOAD+STORE`（只读布局 `STORE_OP_NONE`）。
  - 毕昇 `OpTypeStruct` 成员索引 `>= 256` 偏移丢失：对含 >256 成员的 `Block`/`BufferBlock` 结构体，毕昇丢弃 `member_idx >= 256` 的 `OpMemberDecorate Offset` 并退化为紧凑对齐（如 Iris/Complementary `iris_FrameUniforms` 295 成员整体漂移 -136..-172 字节）；包装层在 `vkCreateShaderModule` 中通过 `src/spv/spv_struct_split.c` 透明拆分为 `<= 256` 成员的嵌套子结构体并重写 `OpAccessChain`（`M13_NO_SPV_STRUCT_SPLIT=1` 可关闭）。
  - 毕昇单层 `OpAccessChain` 解包导致 `OpAtomic*` 崩溃与遗漏 `OpInBoundsAccessChain (66)` 缺陷（Starling 等着色器根因）：① 毕昇前端在降低 `Uniform`/`Image`/`StorageBuffer` 指针的 `OpAtomic*` 时至多解包 1 层 `OpCopyObject` + 1 层 `OpAccessChain`/`OpInBoundsAccessChain`，将链式内层 `OpAccessChain` 的 `Base` 误当根 `OpVariable` 构造缺符号名 IR 节点，随后 CSE/GVN 递归哈希读取 `sym->name` 空指针触发 `SIGSEGV`；② 毕昇前端在 9+ 处路径仅判断 `opcode == 0x41`（`OpAccessChain`）而遗漏 `0x42`（`OpInBoundsAccessChain`），导致经 `OpInBoundsAccessChain` 的 `OpStore` 写入被静默丢弃；包装层在 `vkCreateShaderModule` 中先于 `spv_struct_split` 运行 `src/spv/spv_ac_merge.c` 透明扁平化链式访问链、统一降级 `OpInBoundsAccessChain` → `OpAccessChain`（穿透中间 `OpCopyObject` 并传播 `NonUniform`，`M13_NO_SPV_AC_MERGE=1` 可关闭）。
  - 原厂 `vkCreateDescriptorSetLayout` / `vkGetDescriptorSetLayoutSupport` 空 `BindingFlags` 崩溃（Starling / Rust `wgpu`/`ash` 根因）：① 当 `BindingFlagsCreateInfo` 中 `bindingCount == 0` 且 `pBindingFlags` 非空（如 Rust `NonNull::dangling() = 0x4`）时，原厂分配 16 字节未初始化结构后早退且未清零 `out->pBindingFlags`，析构时对其调用 `pfnFree` 触发堆损坏 `SIGABRT`/`SIGSEGV`；② 当 `ci->bindingCount > 0` 而 `BindingFlagsCreateInfo::bindingCount == 0`（符合 VUID-03002）时，`add_binding` 仅判外层结构非空即直接索引 `out->pBindingFlags[i]` 必现 `SIGSEGV`；包装层在 `src/wa/` 的 `wa_sanitize_dsl_create_info()` 中无原地篡改地剔除空 `BindingFlags` 节点并清零 `bindingCount == 0` 时的悬空 `pBindings`（`M13_NO_DSL_FIX=1` 可关闭）。
  - `vkGetQueryPoolResults` 过度校验：原厂驱动无条件校验 `stride >= minStride`（4/8/16）且 `dataSize / queryCount >= stride`，违背规范中 `queryCount == 1` 允许 `stride == 0`（或 `> dataSize`）及 `queryCount > 1` 允许 `dataSize == (queryCount - 1) * stride + lastSize` 的规则，失败时刷屏 `Stride is too small` 并返回 `-1`；包装层在 `m13_GetQueryPoolResults` 中透明规范化 `stride`/`dataSize`。
  - 原厂 ≥9 `LOAD_OP_LOAD` 表面空 Pass GPU Reset（Bliss 根因）：硬件 FBD Preload 上限 8 表面；当 subpass 或 DynamicRendering 的 `colorLoadCount + dsLoadPlanes >= 9`（`D32_SFLOAT_S8_UINT` 深度与模板同为 LOAD 计 2 平面）时，原厂发射 `ReadBack BuildBinning` 却遗漏递增 `cmdBuf->drawCount`（哨兵 `0xa`），导致 0 draw 时 `EndRenderPass`/`EndRendering`/`NextSubpass` 跳过 FBD 挂死 GPU；包装层在 `src/wa/` 自动插入视锥外 VS-only 绘制（`M13_NO_EMPTY_RP_FIX=1` 可关闭）。
  - 原厂 GS 间接绘制二次方步长与 128 MB/draw 虚拟地址/物理内存耗尽（春 v2 根因）：① `stageMask == 0x19`（VS+GS+FS，无 TS）间接绘制循环把 `stride * i` 累加到偏移导致按 `0, 1, 3, 6, 10...` 读槽跳绘并越界 GPU Reset；② 单次 GS indirect 发射器 `0x2dc08c` 对每次绘制硬编码分配 `0x2ddff8`（3×128 MB）+ `0x2d6500`（每活跃 varying 1×128 MB，最多 6 槽）`zone=0x26` 虚拟地址（并当非固定输出顶点标记 `[x24+0x368]==0` 时由 `0x2d5578` 额外分配 2×128 MB `zone=0x1f` 急切物理内存），数百个区块绘制即可耗尽 512 GB 39 位 GPU VA 导致 `VK_ERROR_OUT_OF_DEVICE_MEMORY`。包装层在 `src/wa/` 对主机写入的间接缓冲（持久映射 `HOST_VISIBLE`、map-write-unmap、`vkCmdCopyBuffer(2)`/`vkCmdUpdateBuffer` 填充的 `DEVICE_LOCAL`）在非 `SIMULTANEOUS_USE` CB 中透明解包为直接 `vkCmdDraw[Indexed]`（跳过 0 计数空槽，降至 KB 级分配；`M13_NO_GS_INDIRECT_DIRECT=1` 可关闭），对 GPU 写入或 `SIMULTANEOUS_USE` 场景保守回退至 `drawCount=1` 拆分（`M13_NO_GS_INDIRECT_FIX=1` 可关闭）。另 `vkCmdDraw[Indexed]IndirectCount` 在 GS/TS 管线下会忽略 `countBuffer`（已知未模拟缺陷）。
  - 原厂 `vkCmdBindVertexBuffers2[EXT]`、`vkCmdBeginRendering` 与 `Sync2` 逻辑错误：原厂 `BindVertexBuffers2` 未判空 `pStrides`（必现 `SIGSEGV`）、每次调用用全 0 覆盖全部 16 槽动态 stride 且不识别 `VK_WHOLE_SIZE`；`BeginRendering` 仅从 `pDepthAttachment` 读 16 字节 `clearValue`/resolve 并在 `pDepth->imageView==NULL` 时丢弃有效 `pStencilAttachment`；`WaitEvents2` 丢弃前 `N-1` 个图像屏障与 `srcStageMask`；`PipelineBarrier2` 丢弃图像屏障 access/QFOT/subresource 字段且忽略 64 位 `AccessFlags2` 高位，`PipelineBarrier` 遇到 `STAGE_NONE (0)` 早退；上述缺陷均已在 `src/wa/` 中透明修复。
  - 毕昇 SSBO 描述符数组 `OpAtomic*` 丢弃数组下标与 `hdaadd1D` 崩溃（Revelation 自动曝光全黑根因）：毕昇前端 `0x2938030..0x29380e4` 剥离单层 `OpAccessChain` 后直接跳到根 `OpVariable` 仅传静态 `DescriptorSet`/`Binding`（`0x1bc4a78 -> 0x17fc4a4` 无数组下标参数），导致非零槽 `OpAtomic*` 全部错落槽 `[0]`，部分 `NonUniform`/运行时数组组合还触发 `LLVM ERROR: Cannot select: intrinsic %llvm.hivoyager.hdaadd1D` 崩溃；包装层通过 `src/wa/wa_bda_table.c` + `src/spv/spv_ssbo_atomic_bda.c` 将命中原子操作重写至 `PhysicalStorageBuffer64` 干净路径 `0x29381ec`（`M13_NO_SSBO_ARR_ATOMIC_FIX=1` 可关闭）。另毕昇在 `Workgroup` 内存中将 `vec3` 按 16 字节对齐填充，导致 `shared vec3[9] sharedSkySH[256]` 占 `36,864 B > maxComputeSharedMemorySize (32,768 B)` 编译失败（边界 `227` OK / `228` FAIL）。
- **ICD 固定细节**：`vk_icdNegotiateLoaderICDInterfaceVersion` 固定返回 `3`；原厂 `HMI->methods->open("vk0")` 返回结构偏移 `0x88`（第 17 个 qword）为 GIPA。

## 6. 文档分工

- `README.md`：人类用户（原理概述、构建打包、FCL 使用与已知边界）。
- `AGENTS.md`：AI 代理（硬约束、索引、验证命令、陷阱）。
- `docs/ARCHITECTURE.md`：逆向结论与实现要点备忘。
- `tests/README.md`：测试分类树与筛选命令。
- `LICENSE-NOTICE.md`：MIT 许可与零闭源分发声明。
