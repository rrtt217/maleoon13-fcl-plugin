#!/data/data/com.termux/files/usr/bin/bash
# Install the Maleoon WSI bridge (Mesa wrapper ICD + thin adapter + AdrenoTools override)
# into ~/.local/share/maleoon-wsi without touching Termux's default Vulkan config.
set -euo pipefail
P=/data/data/com.termux/files/usr
HERE="$(cd "$(dirname "$0")" && pwd)"
BASE="$HOME/.local/share/maleoon-wsi"
mkdir -p "$BASE/lib" "$P/lib" "$HOME/.local/lib/maleoon-vk"

echo "[1/4] Installing runtime deps for Mesa wrapper ICD..."
apt-get install -y --no-install-recommends libadrenotools libandroid-shmem libdrm libxcb libwayland >/dev/null

echo "[2/4] Fetching libvulkan_wrapper.so from Termux package..."
TMPD="$(mktemp -d)"
trap 'rm -rf "$TMPD"' EXIT
(cd "$TMPD" && apt-get download pipetto-crypto-vulkan-icd-wrapper >/dev/null 2>&1 && dpkg-deb -x pipetto-crypto-vulkan-icd-wrapper_*.deb "$TMPD/x")
cp -f "$TMPD/x$P/lib/libvulkan_wrapper.so" "$BASE/lib/libvulkan_wrapper.so"
chmod 755 "$BASE/lib/libvulkan_wrapper.so"

echo "[3/4] Preparing Maleoon wrapper plugin library..."
if [ -n "${1:-}" ] && [ -f "$1" ]; then
    python3 - "$1" "$BASE/lib/libmaleoon_wrap_plugin.so" <<'PY'
import sys, zipfile, os
apk, dest = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(apk) as z:
    data = z.read('lib/arm64-v8a/libmaleoon_wrap.so')
open(dest, 'wb').write(data)
os.chmod(dest, 0o755)
print("Extracted plugin from APK:", apk)
PY
elif [ -f "$HERE/../build/libmaleoon_wrap.so" ]; then
    cp -f "$HERE/../build/libmaleoon_wrap.so" "$BASE/lib/libmaleoon_wrap_plugin.so"
else
    cp -f "$HOME/.local/lib/maleoon-vk/libmaleoon_wrap.so" "$BASE/lib/libmaleoon_wrap_plugin.so"
fi
chmod 755 "$BASE/lib/libmaleoon_wrap_plugin.so"

echo "[4/4] Compiling bridge libraries and writing launcher..."
INC="$P/include"
[ -d "$INC/vulkan" ] || INC="$HOME/maleoon13/hdrs/include"
clang -shared -fPIC -O2 -Wall -I"$INC" "$HERE/adapter.c" -o "$BASE/lib/libm13_wsi_adapter.so" -ldl
clang -shared -fPIC -O2 -Wall "$HERE/at_override.c" -o "$BASE/lib/libm13_at_override.so" -ldl

cat > "$BASE/wrapper_icd.json" <<EOF_JSON
{
    "ICD": {
        "api_version": "1.2.231",
        "library_arch": "64",
        "library_path": "$BASE/lib/libvulkan_wrapper.so"
    },
    "file_format_version": "1.0.0"
}
EOF_JSON

cat > "$BASE/maleoon-x11-vk" <<EOF_RUN
#!/data/data/com.termux/files/usr/bin/bash
BASE="$BASE"
export LD_PRELOAD="\$BASE/lib/libm13_at_override.so\${LD_PRELOAD:+:\$LD_PRELOAD}"
export M13_WSI_UNDERLYING_SO="\$BASE/lib/libm13_wsi_adapter.so"
export M13_PLUGIN_SO="\$BASE/lib/libmaleoon_wrap_plugin.so"
export ADRENOTOOLS_DRIVER_PATH="\$BASE/lib"
export ADRENOTOOLS_DRIVER_NAME="libvulkan.so"
export VK_ICD_FILENAMES="\$BASE/wrapper_icd.json"
exec "\$@"
EOF_RUN
chmod 755 "$BASE/maleoon-x11-vk"
ln -sf "$BASE/maleoon-x11-vk" "$P/bin/maleoon-x11-vk"
echo "Done. Run X11/Wayland Vulkan apps via: maleoon-x11-vk <command> (e.g. DISPLAY=:1 maleoon-x11-vk vkmark)"
