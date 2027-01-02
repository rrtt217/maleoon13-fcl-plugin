#!/data/data/com.termux/files/usr/bin/bash
# 编译 libmaleoon_wrap.so（供 build_apk.sh 与 build_adpkg.sh 共用）
# 可选参数：
#   --regen-spv   从 divisor_expand.comp 重新生成 SPIR-V 头文件
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"

REGEN_SPV="${REGEN_SPV:-0}"
for arg in "$@"; do
    case "$arg" in
        --regen-spv) REGEN_SPV=1 ;;
        *) echo "未知参数: $arg（支持 --regen-spv）" >&2; exit 1 ;;
    esac
done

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

if [ "$REGEN_SPV" = "1" ]; then
    "$ROOT/scripts/gen_spv_header.sh"
fi

clang -shared -fPIC -O2 -Wall -Wno-unused-function \
    -I"$INC" -I"$ROOT/src" -I"$ROOT/src/wa" -I"$ROOT/src/spv" \
    "$ROOT/src/maleoon_fcl.c" "$ROOT/src/vendor_loader.c" \
    "$ROOT/src/vk13_caps.c" "$ROOT/src/push_desc_emul.c" \
    "$ROOT/src/fmt_sub.c" "$ROOT/src/divisor_emul.c" \
    "$ROOT/src/async_present.c" \
    "$ROOT/src/spv/shader_mod.c" "$ROOT/src/spv/spv_ac_merge.c" \
    "$ROOT/src/spv/spv_struct_split.c" "$ROOT/src/spv/spv_sudot_fix.c" \
    "$ROOT/src/spv/spv_ssbo_atomic_bda.c" \
    "$ROOT/src/wa/wa_core.c" "$ROOT/src/wa/wa_empty_rp.c" \
    "$ROOT/src/wa/wa_gs_indirect.c" "$ROOT/src/wa/wa_vertex_stride.c" \
    "$ROOT/src/wa/wa_dyn_rendering.c" "$ROOT/src/wa/wa_sync.c" \
    "$ROOT/src/wa/wa_bda_table.c" \
    -o "$BUILD/libmaleoon_wrap.so" -ldl
