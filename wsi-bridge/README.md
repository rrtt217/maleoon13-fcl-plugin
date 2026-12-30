# Maleoon 910 WSI 桥接（Termux-X11 / Wayland 窗口显示 Vulkan）研究分支

本目录位于分支 `research/wsi-termux-x11`（基于 `master` `0.2.6` 代码拉出），**不改动驱动包装层 C 源码本身**，只提供一组桥接库与启动脚本，解决“Maleoon 原厂驱动只支持 `VK_KHR_android_surface`、不能在 Termux-X11 的 X11 窗口呈现画面”的问题。

## 一、前期调研：Qualcomm / Mali 在 Termux 下是怎么解决 WSI 的

调研了 Termux 官方仓库与社区实践，主要有四类路线：

1. **换用原生支持桌面 WSI 的开源驱动（最主流）**：
   - 高通 Adreno 在 Termux 下跑原生 Vulkan 图形程序通常**不用原厂闭源驱动**，而是用 Mesa **Turnip**（`mesa-vulkan-icd-freedreno`），它编译时直接带 X11/XCB/Wayland WSI，外加 `MESA_VK_WSI_DEBUG=sw`（GPU 渲染读回 CPU → XShm 发给 Termux-X11）或 DRI3 路径上屏。
   - Mali 在 Termux 下也多用 **PanVK（`panvk-kbase`）** 这类 Mesa 开源 Vulkan 驱动，自带 Linux WSI。原厂 Mali 闭源驱动同样只有 `VK_KHR_android_surface`。

2. **Mesa `wrapper` Vulkan ICD 虚拟桌面 WSI（本方案采用的核心先例）**：
   - Termux 官方包 **`pipetto-crypto-vulkan-icd-wrapper`**（描述：`Android's Vulkan driver as a Vulkan ICD`），源自 [termux/termux-packages PR #22500](https://github.com/termux/termux-packages/pull/22500)（xMeM 的 `vulkan-wrapper-android` 前身）与 Pipetto-crypto 的 [Mesa `wrapper` 驱动](https://github.com/Pipetto-crypto/mesa)。
   - 关键实现（`src/vulkan/wrapper/` + Mesa `src/vulkan/wsi/wsi_common_*`）：
     - 用补丁关掉 `DETECT_OS_ANDROID`，使它不在 Android 上走 `ANativeWindow` surface，而是走 Linux 的 **XCB/Xlib（DRI3 + XShm，`libandroid-shmem`）与 Wayland WSI**；
     - **自己在底层驱动上用普通 `VkImage` 分配虚拟交换链图像**，再 blit/copy 到 X11 的共享内存/Pixmap 交给 Termux-X11 显示——因此**不要求底层驱动支持 `VK_KHR_swapchain` 或 X11 surface**！
     - 针对 Termux-X11 专门禁用了 `IMMEDIATE` present mode（补丁 `0002-vulkan-x11-disable-immediate-mode.patch`，可用 FIFO/MAILBOX）。
   - 实测在本机 Maleoon 上直接用它包系统驱动，跑 `DISPLAY=:1 vkmark` 直接得分 **631** 并可干净运行。

3. **ARM `vulkan-wsi-layer`（不适配 Maleoon）**：
   - ArmSoM/vulkan-wsi-layer 独立实现 Wayland/X11 WSI 的层，但它依赖 **`VK_EXT_external_memory_dma_buf`**。
   - Maleoon 原厂驱动（及多数安卓闭源驱动）不支持该扩展（只有 `VK_KHR_external_memory_fd`（opaque fd）和 `VK_ANDROID_external_memory_android_hardware_buffer`），因此这条路线在 Maleoon 上走不通。

4. **libhybris Vulkan WSI / 跨驱动 Wayland 子类（不适合标准 Termux-X11）**：
   - libhybris 的 `WaylandNativeWindow`（继承 `ANativeWindow`）把 `VK_KHR_android_surface` 换成自定义 `VK_KHR_wayland_surface` 实现，但依赖 Sailfish/libhybris 的私有 `android_wlegl` 协议和 gralloc 分配器，普通 Termux 环境不可用。
   - 参考综述见 `wmww/tawc` 的 `notes/gpu-strategy.md`：Termux 社区至今主要靠“GPU→CPU readback→X server”的非零拷贝路径完成跨窗口显示。

## 二、本方案的架构（保留我们的解锁包装层）

Termux 自带的 `pipetto-crypto-vulkan-icd-wrapper` 默认通过 AdrenoTools 加载底层驱动，只认导出 `vkCreateInstance` 等 5 个全局函数的 `libvulkan.so` 形态，而我们的插件是 ICD 形态（只导出 `vk_icdGetInstanceProcAddr`），且 AdrenoTools 的 Turnip 式 ELF 补丁流程套在我们的 `.so` 上会失败。

因此加了两个极小的桥接 `.so`（共约 150 行 C，源码见同目录）：

```
上层 Linux Vulkan 程序（vkmark / vkcube 等）
   ↓ 链接通用 Khronos loader（vulkan-loader-generic）
Mesa wrapper ICD（libvulkan_wrapper.so，来自 Termux 官方包）
   · 提供 VK_KHR_xcb_surface / VK_KHR_xlib_surface / VK_KHR_surface / VK_KHR_swapchain
   · 自管虚拟交换链图像并拷贝到 X11 XShm/Pixmap 上屏
   ↓ 调用 adrenotools_open_libvulkan（被 libm13_at_override.so 拦截为纯 dlopen）
薄适配库 libm13_wsi_adapter.so
   · 以 libvulkan.so 的 5 个标准导出符号包装我们的插件（vkCreateInstance 等转发到插件 GIPA）
   · 在 vkCreateInstance 前剥掉 VK_KHR_surface 等 loader 专用实例扩展
   · 在 vkCreateDevice 前剥掉 VK_KHR_swapchain / VK_EXT_map_memory_placed
   · 统一将转给底层的 vkFreeMemory 的 allocator 规范为 NULL（见下面“踩坑记录”）
   ↓ dlopen
我们的插件 libmaleoon_wrap.so（1.3.0 解锁、divisor/格式/push 模拟、validator 补丁等）
   ↓ sphal+fd
Maleoon 原厂 ICD / 毕昇编译器
```

### 踩坑与根因记录
1. **AdrenoTools 打不开包装插件 / 适配 `.so`**：AdrenoTools 的拷贝与 hook 补丁流程针对 Turnip 设计；通过 `LD_PRELOAD` 一个只实现 `adrenotools_open_libvulkan`（内部纯 `dlopen(M13_WSI_UNDERLYING_SO)`）的小库覆盖该符号即可，同时保留真正的 `libadrenotools.so` 加载以维持系统命名空间链接。
2. **`vkmark` 跑分结束后退出时 `SIGSEGV`（`je_free` 在 `vulkan.hvgr_v200.so` 里崩溃）**：
   - gdb 定位在交换链销毁 `vkDestroySwapchainKHR` → `wrapper_FreeMemory` → 底层 `FreeMemory`。
   - 在 `w_FreeMemory` 打印参数实锤：前两次 `pAllocator=NULL` 释放正常，**第三次传入 `pAllocator = 0x7dfb...`（wrapper 自己的 `VkAllocationCallbacks` 结构体）时必崩**。
   - 原因：wrapper 分配内存时向底层传的是调用方的 `NULL` 分配器，释放时却把内部 `mem->alloc`（Mesa 回调表）传给底层 `FreeMemory`；原厂按规范调用非空 `pAllocator->pfnFree` 去释放自己分配的元数据指针导致堆破坏。在适配层统一把转给底层的 `FreeMemory` 分配器改为 `NULL` 后，**全套跑分 `rc=0` 干净退出**。

## 三、安装与使用

前置：Termux 默认 loader 使用 `vulkan-loader-generic`（可用现有配置，不冲突）。启动器会自动确保依赖库存在。

```bash
# 在仓库根目录（research/wsi-termux-x11 分支）执行：
# 默认使用当前 build/libmaleoon_wrap.so；也可传入一个 APK 路径自动提取其中的插件 .so
./wsi-bridge/setup_wsi.sh
# 或指定 APK：./wsi-bridge/setup_wsi.sh /path/to/Maleoon-VK13-FCL-Driver.apk
```

安装位置：`~/.local/share/maleoon-wsi/`，启动器软链接在 `$PREFIX/bin/maleoon-x11-vk`。

启动 `termux-x11 :1` 后，在 Termux 中运行：
```bash
# 查看设备（应显示 Wrapper(Maleoon 910)，apiVersion = 1.3.0）
DISPLAY=:1 maleoon-x11-vk vulkaninfo --summary

# vkmark 全套跑分（本机实测全套 13 场景约 816–911 分，rc=0 正常退出）
DISPLAY=:1 maleoon-x11-vk vkmark

# vkcube（注意 present_mode 参数传数字：0=IMMEDIATE 被禁用，用 1=MAILBOX 或 2=FIFO）
DISPLAY=:1 maleoon-x11-vk vkcube --present_mode 1 --c 300
```

卸载/清理（不影响 Termux 默认 Vulkan）：
```bash
rm -f /data/data/com.termux/files/usr/bin/maleoon-x11-vk
rm -rf ~/.local/share/maleoon-wsi
```
