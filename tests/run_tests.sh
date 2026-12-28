#!/data/data/com.termux/files/usr/bin/bash
# 在与 FCL hook.c 完全一致的隔离 driverNs 中运行包装层回归测试。
# 默认使用零闭源模式（build/driver_path 中仅放 libmaleoon_wrap.so，不放任何厂商/系统 .so）；
# 如需测试旧版 bundled 模式，可传 BUNDLE_VENDOR_LIBS=1 或用 DRIVER_SO_DIR 指定目录。
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"
WORK="$BUILD/test_work"
DRIVER_SO_DIR="${DRIVER_SO_DIR:-}"
BUNDLE_VENDOR_LIBS="${BUNDLE_VENDOR_LIBS:-0}"

if [ -z "$DRIVER_SO_DIR" ]; then
    if [ ! -f "$BUILD/libmaleoon_wrap.so" ]; then
        echo "未找到 build/libmaleoon_wrap.so，先执行构建..."
        "$ROOT/scripts/build_apk.sh"
    fi
    DRIVER_SO_DIR="$BUILD/driver_path"
    rm -rf "$DRIVER_SO_DIR"
    mkdir -p "$DRIVER_SO_DIR"
    if [ "$BUNDLE_VENDOR_LIBS" = "1" ]; then
        "$ROOT/scripts/collect_vendor_libs.sh" "$DRIVER_SO_DIR"
    fi
    cp -f "$BUILD/libmaleoon_wrap.so" "$DRIVER_SO_DIR/libmaleoon_wrap.so"
fi

# Vulkan 头文件探测（与 build_apk.sh 一致）
if [ -n "${VULKAN_INCLUDE_DIR:-}" ]; then
    INC="$VULKAN_INCLUDE_DIR"
elif [ -d "$HOME/maleoon13/hdrs/include/vulkan" ]; then
    INC="$HOME/maleoon13/hdrs/include"
else
    INC="/data/data/com.termux/files/usr/include"
fi

rm -rf "$WORK"
mkdir -p "$WORK"

# 1) 编译测试用 shader
glslangValidator -V "$ROOT/tests/shaders/push_test.comp" -o "$WORK/push_test.spv"
glslangValidator -V "$ROOT/tests/shaders/div_v.vert" -o "$WORK/div_v.spv"
glslangValidator -V "$ROOT/tests/shaders/div_f.frag" -o "$WORK/div_f.spv"
glslangValidator -V "$ROOT/tests/shaders/tri.vert" -o "$WORK/tri.spv"
glslangValidator -V "$ROOT/tests/shaders/snorm.frag" -o "$WORK/snorm_frag.spv"
glslangValidator -V "$ROOT/tests/shaders/read_img.comp" -o "$WORK/read_img.spv"
glslangValidator -V "$ROOT/tests/shaders/wg_poison.comp" -o "$WORK/wg_poison.spv"
glslangValidator -V "$ROOT/tests/shaders/wg_zero.comp" -o "$WORK/wg_zero.spv"
glslangValidator -V "$ROOT/tests/shaders/oob_rg.comp" -o "$WORK/oob_rg.spv"
# 为 wg_zero.spv 注入 OpConstantNull Workgroup 初始化器，以真实检验 VK_KHR_zero_initialize_workgroup_memory
python3 - "$WORK/wg_zero.spv" <<'PY'
import struct, sys
p = sys.argv[1]
with open(p, 'rb') as f: raw = f.read()
words = list(struct.unpack(f'<{len(raw)//4}I', raw))
bound = words[3]; idx = 5; out = words[:5]; patched = False
while idx < len(words):
    wc = words[idx] >> 16; op = words[idx] & 0xffff; ins = words[idx:idx+wc]
    if op == 59 and wc == 4 and ins[3] == 4:
        ptr_ty = ins[1]; pointee = None; j = 5
        while j < len(words):
            c2 = words[j] >> 16; o2 = words[j] & 0xffff
            if o2 == 32 and words[j+1] == ptr_ty: pointee = words[j+3]; break
            j += c2
        assert pointee is not None
        null_id = bound; bound += 1
        out.extend([(3 << 16) | 46, pointee, null_id])
        out.extend([(5 << 16) | 59, ins[1], ins[2], ins[3], null_id])
        patched = True
    else:
        out.extend(ins)
    idx += wc
assert patched
out[3] = bound
with open(p, 'wb') as f: f.write(struct.pack(f'<{len(out)}I', *out))
PY

# 2) 编译隔离命名空间加载 hook（精确模拟 FCL hook.c 的 driverNs 参数）
clang -shared -fPIC -O2 -Wall "$ROOT/tests/redirect_isolated.c" -o "$WORK/libredirect_iso.so" -ldl

# 3) 编译 11 个测试程序（-rdynamic 供 test_async_present 导出模拟 pojav_environ 符号）
TESTS="test_all test_div test_push_incr test_div_ind test_vp_loader test_fmt_subst test_comp_dump test_vk13_ext test_sync_present test_async_present test_zero_blob"
for t in $TESTS; do
    clang -O1 -rdynamic -Wall -Wno-incompatible-pointer-types-discards-qualifiers -Wno-unused-variable \
        -I"$INC" "$ROOT/tests/$t.c" -o "$WORK/$t" -ldl -lm
done

# 4) 运行测试（不依赖外部 LD_LIBRARY_PATH）
echo "=== 测试目标目录: $DRIVER_SO_DIR (文件数: $(ls -1 "$DRIVER_SO_DIR" | wc -l)) ==="
pass=0
fail=0
cd "$WORK"
for t in $TESTS; do
    # 记录运行前已有 dump 文件，测试后只清理本次新增的 dump，避免误删用户文件
    BEFORE="$(ls /sdcard/FCL/m13_dump_* /sdcard/m13_dump_* 2>/dev/null || true)"
    set +e
    env -u LD_LIBRARY_PATH SIM_DRIVER_PATH="$DRIVER_SO_DIR" LD_PRELOAD="$WORK/libredirect_iso.so" \
        timeout 60 "$WORK/$t" > "$WORK/result_$t.log" 2>&1
    rc=$?
    set -e
    AFTER="$(ls /sdcard/FCL/m13_dump_* /sdcard/m13_dump_* 2>/dev/null || true)"
    for f in $AFTER; do
        case " $BEFORE " in *" $f "*) ;; *) rm -f "$f" ;; esac
    done

    if [ $rc -eq 0 ] && ! grep -q '_FAILED' "$WORK/result_$t.log"; then
        echo "  [PASS] $t"
        pass=$((pass+1))
    else
        echo "  [FAIL] $t (rc=$rc) — 详情见 $WORK/result_$t.log"
        tail -n 15 "$WORK/result_$t.log" || true
        fail=$((fail+1))
    fi
done

echo "=== 测试结果汇总: PASS=$pass, FAIL=$fail ==="
[ "$fail" -eq 0 ]
