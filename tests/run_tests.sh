#!/data/data/com.termux/files/usr/bin/bash
# 在与 FCL hook.c 完全一致的隔离 driverNs 中运行按“激活方式 / 扩展”分类的回归测试。
# 用法:
#   ./tests/run_tests.sh                   # 运行全部 28 项测试
#   ./tests/run_tests.sh 03_ext_unlocked   # 仅运行指定分类
#   ./tests/run_tests.sh copy_commands2    # 按路径子串筛选
# 默认零闭源模式（build/driver_path 中仅放 libmaleoon_wrap.so）；
# 旧版 bundled 模式: BUNDLE_VENDOR_LIBS=1 ./tests/run_tests.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build"
WORK="$BUILD/test_work"
DRIVER_SO_DIR="${DRIVER_SO_DIR:-}"
BUNDLE_VENDOR_LIBS="${BUNDLE_VENDOR_LIBS:-0}"
FILTER="${1:-}"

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
glslangValidator -V "$ROOT/tests/shaders/push_gfx.frag" -o "$WORK/push_gfx.spv"
glslangValidator -V "$ROOT/tests/shaders/div_v.vert" -o "$WORK/div_v.spv"
glslangValidator -V "$ROOT/tests/shaders/div_f.frag" -o "$WORK/div_f.spv"
glslangValidator -V "$ROOT/tests/shaders/div_multi.vert" -o "$WORK/div_multi.spv"
glslangValidator -V "$ROOT/tests/shaders/div_multi.frag" -o "$WORK/div_multi_frag.spv"
glslangValidator -V "$ROOT/tests/shaders/tri.vert" -o "$WORK/tri.spv"
glslangValidator -V "$ROOT/tests/shaders/snorm.frag" -o "$WORK/snorm_frag.spv"
glslangValidator -V "$ROOT/tests/shaders/read_img.comp" -o "$WORK/read_img.spv"
glslangValidator -V "$ROOT/tests/shaders/wg_poison.comp" -o "$WORK/wg_poison.spv"
glslangValidator -V "$ROOT/tests/shaders/wg_zero.comp" -o "$WORK/wg_zero_raw.spv"
cp -f "$WORK/wg_zero_raw.spv" "$WORK/wg_zero.spv"
glslangValidator -V "$ROOT/tests/shaders/wg_zero_struct.comp" -o "$WORK/wg_zero_struct.spv"
glslangValidator -V "$ROOT/tests/shaders/oob_robust.comp" -o "$WORK/oob_robust.spv"
glslangValidator -V "$ROOT/tests/shaders/oob_frag.frag" -o "$WORK/oob_frag.spv"
glslangValidator -V "$ROOT/tests/shaders/vs_atomic.vert" -o "$WORK/vs_atomic.spv"
glslangValidator -V "$ROOT/tests/shaders/noop.frag" -o "$WORK/noop.spv"
glslangValidator -V "$ROOT/tests/shaders/ms_sample_count.frag" -o "$WORK/ms_sample_count.spv"
glslangValidator -V "$ROOT/tests/shaders/vb_pos3.vert" -o "$WORK/vb_pos3.spv"
glslangValidator -V "$ROOT/tests/shaders/color_pc.frag" -o "$WORK/color_pc.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/maint4_local_id.comp" -o "$WORK/maint4_local_id.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/sg_size.comp" -o "$WORK/sg_size.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/dot_prod.comp" -o "$WORK/dot_prod.spv"
glslangValidator -V "$ROOT/tests/shaders/texel_buf_align.comp" -o "$WORK/texel_buf_align.spv"
glslangValidator -V "$ROOT/tests/shaders/spv_struct_split.comp" -o "$WORK/spv_struct_split.spv"
glslangValidator -V "$ROOT/tests/shaders/gs_tri.geom" -o "$WORK/gs_tri.spv"
glslangValidator -V "$ROOT/tests/shaders/vb2_dual.vert" -o "$WORK/vb2_dual_v.spv"
glslangValidator -V "$ROOT/tests/shaders/vb2_dual.frag" -o "$WORK/vb2_dual_f.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/ssbo_arr_atomic.comp" -o "$WORK/ssbo_arr_atomic.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/ssbo_arr_atomic_fs.vert" -o "$WORK/ssbo_arr_atomic_fs_v.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/ssbo_arr_atomic.frag" -o "$WORK/ssbo_arr_atomic_fs_f.spv"
glslangValidator -V --target-env vulkan1.3 "$ROOT/tests/shaders/ssbo_arr_atomic_uab.comp" -o "$WORK/ssbo_arr_atomic_uab.spv"

# 为 wg_zero.spv 与 wg_zero_struct.spv 注入 OpConstantNull Workgroup 初始化器
python3 - "$WORK/wg_zero.spv" "$WORK/wg_zero_struct.spv" <<'PY'
import struct, sys
for p in sys.argv[1:]:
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
    assert patched, p
    out[3] = bound
    with open(p, 'wb') as f: f.write(struct.pack(f'<{len(out)}I', *out))
PY

# 2) 编译隔离命名空间加载 hook
clang -shared -fPIC -O2 -Wall "$ROOT/tests/redirect_isolated.c" -o "$WORK/libredirect_iso.so" -ldl

# 3) 按分类顺序收集测试（支持可选 FILTER）
mapfile -t TEST_FILES < <(find "$ROOT/tests" -mindepth 2 -maxdepth 2 -path "$ROOT/tests/0*/*.c" | sort)
SELECTED=()
for f in "${TEST_FILES[@]}"; do
    rel="${f#$ROOT/tests/}"
    if [ -z "$FILTER" ] || [[ "$rel" == *"$FILTER"* ]]; then
        SELECTED+=("$rel")
    fi
done
if [ "${#SELECTED[@]}" -eq 0 ]; then
    echo "未匹配到测试 (filter='$FILTER')"
    exit 1
fi

echo "=== 测试目标目录: $DRIVER_SO_DIR (文件数: $(ls -1 "$DRIVER_SO_DIR" | wc -l)) | 选定测试: ${#SELECTED[@]} ==="
pass=0
fail=0
cur_cat=""
cd "$WORK"
for rel in "${SELECTED[@]}"; do
    cat_name="${rel%%/*}"
    base="$(basename "$rel" .c)"
    bin="$WORK/${cat_name}__${base}"
    log="$WORK/result_${cat_name}__${base}.log"
    if [ "$cat_name" != "$cur_cat" ]; then
        cur_cat="$cat_name"
        echo "--- [$cur_cat] ---"
    fi
    clang -O1 -rdynamic -Wall -Wno-incompatible-pointer-types-discards-qualifiers -Wno-unused-variable \
        -I"$INC" -I"$ROOT/tests" "$ROOT/tests/$rel" -o "$bin" -ldl -lm

    BEFORE="$(ls /sdcard/FCL/m13_dump_* /sdcard/m13_dump_* 2>/dev/null || true)"
    set +e
    env -u LD_LIBRARY_PATH SIM_DRIVER_PATH="$DRIVER_SO_DIR" LD_PRELOAD="$WORK/libredirect_iso.so" \
        timeout 60 "$bin" > "$log" 2>&1
    rc=$?
    set -e
    AFTER="$(ls /sdcard/FCL/m13_dump_* /sdcard/m13_dump_* 2>/dev/null || true)"
    for df in $AFTER; do
        case " $BEFORE " in *" $df "*) ;; *) rm -f "$df" ;; esac
    done

    if [ $rc -eq 0 ] && ! grep -q '_FAILED\|\[FAIL\]' "$log"; then
        echo "  [PASS] $rel"
        pass=$((pass+1))
    else
        echo "  [FAIL] $rel (rc=$rc) — 详情见 $log"
        tail -n 15 "$log" || true
        fail=$((fail+1))
    fi
done

echo "=== 测试结果汇总: PASS=$pass, FAIL=$fail ==="
[ "$fail" -eq 0 ]
