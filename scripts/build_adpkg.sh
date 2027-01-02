#!/data/data/com.termux/files/usr/bin/bash
# 一键构建 Maleoon Vulkan 1.3 AdrenoTools 兼容驱动包 (.adpkg，在 Termux 中运行)
# 默认生成纯开源零闭源包（仅含 meta.json 与 libmaleoon_wrap.so，运行时通过 sphal+fd 直连系统原厂驱动），
# 无需 Java / aapt2 / d8 / apksigner，适用于支持 AdrenoTools .adpkg 的启动器/模拟器（如 Starling、Zalith 等）。
# 可选参数：
#   --regen-spv       从 divisor_expand.comp 重新生成 SPIR-V 头文件
#   --bundle-vendor   兼容模式：同时打包本地收集的原厂与系统共享库（输出 *-bundled.adpkg）
#   --skip-build      跳过编译，直接复用已有的 build/libmaleoon_wrap.so
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"
MANIFEST="$ROOT/AndroidManifest.xml"

VERSION_NAME="$(sed -n 's/.*android:versionName="\([^"]*\)".*/\1/p' "$MANIFEST" | head -n 1)"
if [ -z "$VERSION_NAME" ]; then
    echo "错误: 无法从 $MANIFEST 读取 versionName" >&2
    exit 1
fi

REGEN_SPV="${REGEN_SPV:-0}"
BUNDLE_VENDOR_LIBS="${BUNDLE_VENDOR_LIBS:-0}"
SKIP_BUILD="${SKIP_BUILD:-0}"
for arg in "$@"; do
    case "$arg" in
        --regen-spv) REGEN_SPV=1 ;;
        --bundle-vendor) BUNDLE_VENDOR_LIBS=1 ;;
        --skip-build) SKIP_BUILD=1 ;;
        *) echo "未知参数: $arg（支持 --regen-spv / --bundle-vendor / --skip-build）" >&2; exit 1 ;;
    esac
done

mkdir -p "$BUILD/out"

# 1) 编译 libmaleoon_wrap.so
if [ "$SKIP_BUILD" != "1" ] || [ ! -f "$BUILD/libmaleoon_wrap.so" ]; then
    REGEN_SPV="$REGEN_SPV" "$ROOT/scripts/build_so.sh"
    echo "[1/2] 编译 libmaleoon_wrap.so 完成"
else
    echo "[1/2] 复用已有 build/libmaleoon_wrap.so"
fi

# 2) 可选：仅在 --bundle-vendor 兼容模式下收集闭源厂商库与系统支撑库
if [ "$BUNDLE_VENDOR_LIBS" = "1" ] && [ "${SKIP_VENDOR_COLLECT:-0}" != "1" ]; then
    "$ROOT/scripts/collect_vendor_libs.sh" "$BUILD/vendor_libs"
fi

# 3) 生成 meta.json 并打包 .adpkg (ZIP_DEFLATED)
if [ "$BUNDLE_VENDOR_LIBS" = "1" ]; then
    OUT="$BUILD/out/Maleoon-VK13-Driver-v${VERSION_NAME}-bundled.adpkg"
else
    OUT="$BUILD/out/Maleoon-VK13-Driver-v${VERSION_NAME}.adpkg"
fi

python3 - "$BUILD" "$OUT" "$VERSION_NAME" "$BUNDLE_VENDOR_LIBS" <<'PY'
import json, os, sys, zipfile

build, out_path, version_name, bundle_flag = sys.argv[1:5]
bundle_vendor = (bundle_flag == '1')
ver_tag = f"{version_name}-bundled" if bundle_vendor else version_name

meta = {
    "schemaVersion": 1,
    "name": f"Maleoon 910 VK1.3 Wrap ({ver_tag})",
    "description": (
        "Maleoon 910 Vulkan 1.3 wrapper (bundled vendor libs, AdrenoTools compatible)"
        if bundle_vendor else
        "Maleoon 910 Vulkan 1.3 wrapper (zero-blob sphal+fd, AdrenoTools compatible)"
    ),
    "author": "rrtt217",
    "packageVersion": ver_tag,
    "vendor": "Huawei",
    "driverVersion": ver_tag,
    "minApi": 28,
    "libraryName": "libmaleoon_wrap.so",
}
meta_bytes = (json.dumps(meta, indent=2) + "\n").encode("utf-8")

def add_bytes(zf, arcname, data, mode):
    zi = zipfile.ZipInfo(arcname)
    zi.create_system = 3
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.external_attr = (0o100000 | mode) << 16
    zf.writestr(zi, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)

def add_file(zf, src, arcname, mode):
    with open(src, "rb") as f:
        add_bytes(zf, arcname, f.read(), mode)

with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    add_bytes(z, "meta.json", meta_bytes, 0o644)
    add_file(z, os.path.join(build, "libmaleoon_wrap.so"), "libmaleoon_wrap.so", 0o755)
    if bundle_vendor:
        vdir = os.path.join(build, "vendor_libs")
        libs = [
            "libhvgr_vendor_orig.so", "libbishenggpucompiler_v200.so", "libc_secshared.so",
            "libz.so", "liblog.so", "libion.so", "libcutils.so",
            "libnativewindow.so", "libutilscallstack.so", "libsync.so",
        ]
        for l in libs:
            p = os.path.join(vdir, l)
            if not os.path.isfile(p):
                raise SystemExit("缺少打包库: " + p + "（请先运行 collect_vendor_libs.sh）")
            add_file(z, p, l, 0o755)

print(f"已写入 {os.path.basename(out_path)} (bundle_vendor={bundle_vendor})")
PY

echo "[2/2] 打包完成: $OUT ($(stat -c%s "$OUT") bytes)"
sha256sum "$OUT"
