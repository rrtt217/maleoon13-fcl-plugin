#!/data/data/com.termux/files/usr/bin/bash
# 一键构建 Maleoon Vulkan FCL 自定义驱动插件 APK（在 Termux 中运行）
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"
MANIFEST="$ROOT/AndroidManifest.xml"

VERSION_NAME="$(sed -n 's/.*android:versionName="\([^"]*\)".*/\1/p' "$MANIFEST" | head -n 1)"
VERSION_CODE="$(sed -n 's/.*android:versionCode="\([^"]*\)".*/\1/p' "$MANIFEST" | head -n 1)"

# Vulkan 头文件目录自动探测（可通过 VULKAN_INCLUDE_DIR 覆盖）
if [ -n "${VULKAN_INCLUDE_DIR:-}" ]; then
    INC="$VULKAN_INCLUDE_DIR"
elif [ -d "$HOME/maleoon13/hdrs/include/vulkan" ]; then
    INC="$HOME/maleoon13/hdrs/include"
elif [ -f /data/data/com.termux/files/usr/include/vulkan/vulkan.h ]; then
    INC="/data/data/com.termux/files/usr/include"
else
    echo "错误: 未找到 Vulkan 头文件，请设置 VULKAN_INCLUDE_DIR 指向包含 vulkan/vulkan.h 的 include 目录" >&2
    exit 1
fi

mkdir -p "$BUILD/out"

# 1) 可选：若传 --regen-spv 或设置了 REGEN_SPV=1，则先从 .comp 重新生成 SPIR-V 头
if [ "${1:-}" = "--regen-spv" ] || [ "${REGEN_SPV:-0}" = "1" ]; then
    "$ROOT/scripts/gen_spv_header.sh"
fi

# 2) 收集厂商库（打包时不需要但测试需要；SKIP_VENDOR_COLLECT=1 可跳过）
if [ "${SKIP_VENDOR_COLLECT:-0}" != "1" ]; then
    "$ROOT/scripts/collect_vendor_libs.sh" "$BUILD/vendor_libs"
fi

# 3) 编译 C 包装层与异步呈现 Loader Shim
clang -shared -fPIC -O2 -Wall -Wno-unused-function \
    -I"$INC" -I"$ROOT/src" \
    "$ROOT/src/maleoon_fcl.c" "$ROOT/src/divisor_emul.c" \
    -o "$BUILD/libmaleoon_wrap.so" -ldl
clang -shared -fPIC -O2 -Wall -Wno-unused-function \
    -I"$INC" \
    "$ROOT/src/m13_vkloader.c" \
    -o "$BUILD/libm13_vkloader.so" -ldl
echo "[1/5] 编译 libmaleoon_wrap.so + libm13_vkloader.so 完成"

# 4) Java 编译与 D8 dex
rm -rf "$BUILD/classes" "$BUILD/stub_cls" "$BUILD/dex" "$BUILD/stubs"
mkdir -p "$BUILD/classes" "$BUILD/stub_cls" "$BUILD/dex" "$BUILD/stubs/android/app" "$BUILD/stubs/android/os"
echo 'package android.os; public class Bundle {}' > "$BUILD/stubs/android/os/Bundle.java"
echo 'package android.app; public class Activity { protected void onCreate(android.os.Bundle b) {} public void finish() {} }' > "$BUILD/stubs/android/app/Activity.java"
javac -d "$BUILD/stub_cls" "$BUILD/stubs/android/os/Bundle.java" "$BUILD/stubs/android/app/Activity.java"
(cd "$BUILD/stub_cls" && jar cf "$BUILD/stub-lib.jar" android)
javac --release 8 -Xlint:-options -cp "$BUILD/stub-lib.jar" -d "$BUILD/classes" "$ROOT/java/com/mio/plugin/maleoonwrap/MainActivity.java"
d8 --min-api 26 --lib "$BUILD/stub-lib.jar" --output "$BUILD/dex" "$BUILD/classes/com/mio/plugin/maleoonwrap/MainActivity.class" 2>/dev/null
echo "[2/5] classes.dex 编译完成"

# 5) aapt2 链接基础 APK
aapt2 link -o "$BUILD/base.apk" -I /system/framework/framework-res.apk \
    --manifest "$MANIFEST" --min-sdk-version 26 --target-sdk-version 28
echo "[3/5] aapt2 link 完成"

# 6) 打包 native 库与 classes.dex（extractNativeLibs=true 下压缩存储即可）
python3 - "$BUILD" "$ROOT/src" <<'PY'
import os, sys, zipfile, shutil
build = sys.argv[1]
out = os.path.join(build, 'unsigned.apk')
shutil.copyfile(os.path.join(build, 'base.apk'), out)
vdir = os.path.join(build, 'vendor_libs')
libs = ['libhvgr_vendor_orig.so','libbishenggpucompiler_v200.so','libc_secshared.so',
        'libz.so','liblog.so','libion.so','libcutils.so','libnativewindow.so','libutilscallstack.so','libsync.so']
with zipfile.ZipFile(out, 'a', compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    z.write(os.path.join(build, 'dex', 'classes.dex'), 'classes.dex')
    z.write(os.path.join(build, 'libmaleoon_wrap.so'), 'lib/arm64-v8a/libmaleoon_wrap.so')
    z.write(os.path.join(build, 'libm13_vkloader.so'), 'lib/arm64-v8a/libm13_vkloader.so')
    for l in libs:
        p = os.path.join(vdir, l)
        if not os.path.isfile(p):
            raise SystemExit('缺少打包库: ' + p + '（请先运行 collect_vendor_libs.sh）')
        z.write(p, 'lib/arm64-v8a/' + l)
print('已写入 unsigned.apk')
PY
echo "[4/5] 资源与库打包完成"

# 7) apksigner 签名并验证
KS="$ROOT/config/maleoon.keystore"
OUT="$BUILD/out/Maleoon-VK13-FCL-Driver-v${VERSION_NAME}.apk"
apksigner sign --ks "$KS" --ks-key-alias maleoon --ks-pass pass:maleoon123 --key-pass pass:maleoon123 \
    --min-sdk-version 26 --out "$OUT" "$BUILD/unsigned.apk"
apksigner verify --verbose "$OUT"
echo "[5/5] 签名完成: $OUT"
sha256sum "$OUT"
