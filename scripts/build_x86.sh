#!/bin/sh
# SPDX-License-Identifier: MIT
# Desktop preview library (LD_PRELOAD into an x86_64 EGL app). Needs gcc + libEGL/libGLESv2.
set -e
. "$(dirname "$0")/common.sh"
OUT=${1:-$ROOT/out/libxboot_x86.so}
gcc -shared -fPIC $CORE_FLAGS -fvisibility=hidden $CINC $CORE_SRC src/xbr.c src/xaudio.c src/shim_main.c -o "$OUT" $(host_gl_libs) -ldl -lpthread -lm
echo "built $OUT"
