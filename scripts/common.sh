# SPDX-License-Identifier: MIT
# sourced by the build scripts. Run them from the project root (the Makefile does).
ROOT=$(pwd)
: "${XBOOT_REPO:?set XBOOT_REPO to your xbox-boot-re checkout (the one with core/ and tools/pack/)}"
mkdir -p "$ROOT/out"
INC=${GLES_INC:-$ROOT/third_party/gles-include}
[ -f "$INC/GLES3/gl3.h" ] || { echo "GLES headers missing: run tools/fetch_headers.sh (or set GLES_INC)"; exit 1; }
CORE_FILES="core pack Timing x87 Overview Camera Chamber Blob Logo Textures Effects FrameOrder Audio"
CORE_SRC=""; for f in $CORE_FILES; do CORE_SRC="$CORE_SRC $XBOOT_REPO/core/src/$f.c"; done
# the core is bit-exact: keep these flags
CORE_FLAGS="-std=gnu11 -O2 -ffp-contract=off -fno-math-errno -w $XBOOT_EXTRA_CFLAGS"   # gnu11: aligned_alloc; extra: e.g. sanitizers
CINC="-I$INC -I$XBOOT_REPO/core/include -I$XBOOT_REPO/core/src -I$ROOT/src"

# GL libraries for host builds: use -l if the dev symlinks exist, else the versioned runtime files
host_gl_libs() {
  if echo 'int main(){return 0;}' | gcc -x c - -lEGL -lGLESv2 -o /dev/null 2>/dev/null; then echo "-lEGL -lGLESv2"; return; fi
  e=$(ldconfig -p | awk '/libEGL\.so\.1 /{print $NF; exit}'); g=$(ldconfig -p | awk '/libGLESv2\.so\.2 /{print $NF; exit}')
  [ -n "$e" ] && [ -n "$g" ] || { echo "libEGL / libGLESv2 not found" >&2; exit 1; }
  echo "$e $g"
}
