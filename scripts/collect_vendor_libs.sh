#!/data/data/com.termux/files/usr/bin/bash
# 收集打包进 APK 的非开源依赖库（不包含我们自编译的 libmaleoon_wrap.so）
# 闭源厂商驱动与编译器版权归属厂商，不随源码包分发，由本脚本在本地收集。
# 可用环境变量覆盖来源目录：
#   VENDOR_DIR     原厂驱动与毕昇编译器所在目录（默认 ~/hvgr）
#   SYSTEM_LIB_DIR 系统共享库目录（默认 /system/lib64）
set -euo pipefail
DEST="${1:?用法: collect_vendor_libs.sh <目标目录>}"
VENDOR_DIR="${VENDOR_DIR:-$HOME/hvgr}"
SYSTEM_LIB_DIR="${SYSTEM_LIB_DIR:-/system/lib64}"
mkdir -p "$DEST"

# 1) 原厂 Vulkan ICD：复制并重命名为 libhvgr_vendor_orig.so
#    重命名至关重要：FCL 的 hook 会把任何文件名含 "vulkan." 的 dlopen 都重定向回包装层，改名可避免自引用死循环。
if [ -f "$VENDOR_DIR/libhvgr_vendor_orig.so" ]; then
    cp -f "$VENDOR_DIR/libhvgr_vendor_orig.so" "$DEST/libhvgr_vendor_orig.so"
elif [ -f "$VENDOR_DIR/vulkan.hvgr_v200.so" ]; then
    cp -f "$VENDOR_DIR/vulkan.hvgr_v200.so" "$DEST/libhvgr_vendor_orig.so"
else
    echo "错误: 在 $VENDOR_DIR 找不到 vulkan.hvgr_v200.so 或 libhvgr_vendor_orig.so（可通过 VENDOR_DIR 指定）" >&2
    exit 1
fi

# 2) 毕昇 GPU 编译器
if [ ! -f "$VENDOR_DIR/libbishenggpucompiler_v200.so" ]; then
    echo "错误: $VENDOR_DIR/libbishenggpucompiler_v200.so 不存在" >&2
    exit 1
fi
cp -f "$VENDOR_DIR/libbishenggpucompiler_v200.so" "$DEST/libbishenggpucompiler_v200.so"

# 3) 系统/支撑库（随包装层预加载以隔离命名空间依赖）
SYS_LIBS="libc_secshared.so libz.so liblog.so libion.so libcutils.so libnativewindow.so libutilscallstack.so libsync.so"
for lib in $SYS_LIBS; do
    if [ -f "$SYSTEM_LIB_DIR/$lib" ]; then
        cp -f "$SYSTEM_LIB_DIR/$lib" "$DEST/$lib"
    elif [ -f "$VENDOR_DIR/$lib" ]; then
        cp -f "$VENDOR_DIR/$lib" "$DEST/$lib"
    else
        echo "错误: 找不到系统库 $lib（$SYSTEM_LIB_DIR 和 $VENDOR_DIR 都没有）" >&2
        exit 1
    fi
done
echo "Vendor libraries collected into $DEST"
