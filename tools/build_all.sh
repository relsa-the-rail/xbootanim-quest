#!/bin/sh
# SPDX-License-Identifier: MIT
# One command from a fresh checkout to a module you can install on YOUR OWN headset.
#
#   XBOOT_REPO=/path/to/xbox-boot-re  tools/build_all.sh [--stock /path/to/vr_bootanimation]
#
# Without --stock the stock binary is pulled from the connected headset over adb (it must be the ORIGINAL one:
# if the module is already installed, remove it and reboot first, or pass the file explicitly).
# The result stays on your machine: it contains Meta's binary and Microsoft's data and must not be shared.
set -e
cd "$(dirname "$0")/.."
: "${XBOOT_REPO:?set XBOOT_REPO to your xbox-boot-re checkout}"
STOCK=""
while [ $# -gt 0 ]; do case "$1" in --stock) STOCK=$2; shift 2;; *) echo "unknown option $1"; exit 2;; esac; done

need() { command -v "$1" >/dev/null 2>&1 || { echo "missing: $1 ($2)"; exit 1; }; }
need python3 "apt/brew install python3"; need curl "needed once for the Khronos headers"; need readelf "binutils"
python3 -c "import ziglang" 2>/dev/null || { echo "missing: ziglang (pip install -r requirements.txt)"; exit 1; }
python3 -c "import elftools" 2>/dev/null || { echo "missing: pyelftools (pip install -r requirements.txt)"; exit 1; }

[ -f third_party/gles-include/GLES3/gl3.h ] || sh tools/fetch_headers.sh
mkdir -p out
echo "== data pack (from your xbox-boot-re checkout)"
python3 "$XBOOT_REPO/tools/pack/pack.py" >/dev/null
cp "$XBOOT_REPO/out/pack/xboot.pak" out/xboot.pak
echo "== libxboot.so"
sh scripts/build_android.sh out/libxboot.so | tail -n +1

if [ -z "$STOCK" ]; then
  command -v adb >/dev/null 2>&1 || { echo "no --stock given and adb not found"; exit 1; }
  echo "== pulling the stock vr_bootanimation from the headset"
  adb pull /system_ext/bin/vr_bootanimation out/vr_bootanimation.stock >/dev/null
  STOCK=out/vr_bootanimation.stock
fi
echo "== module"
python3 tools/make_module.py --stock "$STOCK" --lib out/libxboot.so --pak out/xboot.pak \
        --version "$(cat VERSION)" -o out/xbox_boot_patched.zip
echo
echo "Done: out/xbox_boot_patched.zip  -- for your own device only (see LEGAL.md)."
