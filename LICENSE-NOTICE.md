# 许可与第三方组件说明

- 项目自编 C 源码（`src/`、`tests/`）、GLSL、Java（`java/`）与脚本（`scripts/`）按 **MIT License** 提供，可自由使用、修改与再分发。
- 自 **v0.2.0** 起，默认构建的 FCL 插件 APK 为**纯开源零闭源包（~57 KB）**：仅包含本项目自编的 `libmaleoon_wrap.so`、`classes.dex` 与清单资源，运行时通过 Android `sphal` 命名空间直接调用设备系统自带的原厂驱动，**不包含也不分发**任何华为闭源二进制（`vulkan.hvgr_v200.so`、`libbishenggpucompiler_v200.so`）或系统共享库。
- 仅在显式启用旧版兼容选项 `./scripts/build_apk.sh --bundle-vendor` 时，脚本才会调用 `scripts/collect_vendor_libs.sh` 从本机收集原厂/系统库用于本地离线打包；此类打包产物受原厂商与系统版权条款约束，请勿公开发布。
