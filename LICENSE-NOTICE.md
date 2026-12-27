# 许可与第三方组件说明

- 项目自编 C 源码（`src/`、`tests/`）、GLSL、Java（`java/`）与脚本（`scripts/`）按 **MIT License** 提供，可自由使用、修改与再分发。
- **不随源码包分发**任何华为闭源厂商二进制（`vulkan.hvgr_v200.so`、`libbishenggpucompiler_v200.so`）。版权与使用条款归原厂商所有；请在你的设备上通过 `scripts/collect_vendor_libs.sh` 从原厂驱动/个人备份目录本地收集。
- 打包时从 `/system/lib64` 复制的系统共享库属于 Android 系统运行时组件，由脚本在本机构建时本地收集。
