# 测试说明

测试按**激活方式**分目录、按**单一扩展/特性**拆分为独立文件（共 35 项），共用 `common/m13_test.h`：

```
tests/
├── common/m13_test.h              # 公共 Vulkan 加载、内存、Buffer/Image/SPV 助手
├── shaders/                       # 测试用 GLSL 着色器
├── 01_loader/                     # 加载链 / SP-HAL / 呈现拦截（不靠扩展名）
│   ├── test_zero_blob.c           # 零闭源 sphal+fd + HWUI 预热共存 + 语义特征码解锁
│   ├── test_present_sync.c        # vkQueueSignalReleaseImageANDROID 同步兜底开关
│   └── test_present_async.c       # ANativeWindow 异步防闪回 (SDL3/pojav/cancel/disable)
├── 02_core_unlocked/              # Core 版本/属性/Features/校验器补丁解锁
│   ├── test_vk13_props_features.c # apiVersion 1.3.0 / Vulkan13Properties / protectedMemory=0 / 13/15 特性 / demote&term 禁用 / CreateDevice 不支持特性拒绝
│   ├── test_vertex_pipeline_stores.c # vertexPipelineStoresAndAtomics (GPU 幂等写 + 2x TBDR atomic quirk 记录)
│   └── test_variable_multisample_rate.c # variableMultisampleRate 诚实报 VK_FALSE、拒绝启用及跨 Subpass 1x/4x MSAA 验证
├── 03_ext_unlocked/               # 原厂隐藏扩展解锁 / KHR·EXT 别名映射（一扩展一文件）
│   ├── test_ext_dynamic_rendering.c
│   ├── test_ext_copy_commands2.c
│   ├── test_ext_maintenance4.c
│   ├── test_ext_synchronization2.c      # 原厂原生报真 + 包装层补 KHR 别名
│   ├── test_ext_extended_dynamic_state.c # EDS1 + EDS2 全量 + logicOp/patch=0
│   ├── test_ext_private_data.c
│   ├── test_ext_pipeline_cache_control.c
│   ├── test_ext_subgroup_size_control.c
│   ├── test_ext_integer_dot_product.c
│   ├── test_ext_zero_init_workgroup.c
│   ├── test_ext_image_robustness.c
│   ├── test_ext_format_feature_flags2.c
│   ├── test_ext_pipeline_creation_feedback.c
│   ├── test_ext_texel_buffer_alignment.c
│   └── test_ext_tooling_info.c
├── 04_ext_emulated/               # 包装层软件模拟 / 透明替代与 SPIR-V 修复
│   ├── test_emul_push_descriptor.c
│   ├── test_emul_vertex_divisor.c
│   ├── test_emul_snorm_format.c
│   ├── test_emul_spv_struct_split.c   # >256 成员 Block OpTypeStruct 透明拆分（单 UBO + UBO 数组）
│   ├── test_emul_spv_ac_merge.c       # 链式 OpAccessChain / OpInBoundsAccessChain / OpCopyObject 透明扁平化（含 OpAtomic* 与 >256 结构体拆分组合）
│   ├── test_emul_query_pool_stride.c  # vkGetQueryPoolResults queryCount=1 stride=0/过宽与多查询紧缩 dataSize 修复
│   ├── test_emul_empty_rp_preload.c   # ≥9 LOAD 表面 + 0 draw GPU Reset 修复（RP/D32S8/DynamicRendering/NextSubpass/rasterDiscard/管线恢复）
│   ├── test_emul_gs_indirect.c        # GS 间接绘制二次方步长与 128 MB/draw 耗尽修复（2,000 draw 单 CB 压测、CopyBuffer、map-unmap、SIMULTANEOUS_USE 回退）
│   ├── test_emul_vb2_and_dynrend_ds.c # BindVertexBuffers2 空 pStrides/跨槽保留/VK_WHOLE_SIZE + BeginRendering D/S 模板清除与空深度视图
│   ├── test_emul_sync2_barriers.c     # Barrier1 STAGE_NONE + Barrier2/WaitEvents2 多图像屏障与 64 位 Stage2/Access2 修复
│   ├── test_emul_dsl_binding_flags.c  # CreateDescriptorSetLayout / GetDescriptorSetLayoutSupport 空 BindingFlags 堆释放损坏与空指针解引用修复
│   └── test_emul_ssbo_array_atomic.c  # SSBO 描述符数组 OpAtomic* 下标丢失透明修复（BDA 影子地址表 + NonUniform + FS + UAB/VarCount）
└── 05_vendor_private/             # 华为私有接口 / 包装层诊断设施
    ├── test_huawei_super_cache.c
    └── test_compute_batch_dump.c
```

## 运行方式

- 运行全部 35 项（默认零闭源模式）：`./tests/run_tests.sh`
- 仅运行指定激活方式分类：`./tests/run_tests.sh 03_ext_unlocked`
- 按扩展名或关键字筛选：`./tests/run_tests.sh copy_commands2`
- 兼容测试旧版 bundled 模式：`BUNDLE_VENDOR_LIBS=1 ./tests/run_tests.sh`
- 测试最终 APK 抽出的库：解压 `lib/arm64-v8a/*.so` 到 `build/apk_extracted` 后运行 `DRIVER_SO_DIR="$PWD/build/apk_extracted" ./tests/run_tests.sh`
