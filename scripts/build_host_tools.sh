#!/bin/sh
# SPDX-License-Identifier: MIT
# Test tools: host_xbr (renders frames to PPM, no window) and fake_app (stand-in for vr_bootanimation).
set -e
. "$(dirname "$0")/common.sh"
mkdir -p out
gcc $CORE_FLAGS $CINC $CORE_SRC src/xbr.c test/host_main.c -o out/host_xbr $(host_gl_libs) -lm
gcc -I"$INC" test/fake_app.c -o out/fake_app $(host_gl_libs)
mkdir -p out
gcc $CORE_FLAGS $CINC $CORE_SRC test/audio_ref.c -o out/audio_ref -lm
mkdir -p out/fakepulse
gcc -shared -fPIC -O1 -w test/fake_pulse.c -o out/fakepulse/libpulse-simple.so.0
echo "built out/host_xbr out/fake_app out/audio_ref out/fakepulse/"
