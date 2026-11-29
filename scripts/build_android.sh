#!/bin/sh
# SPDX-License-Identifier: MIT
# Android arm64 libxboot.so without the NDK: needs  pip install ziglang
# usage: scripts/build_android.sh [out.so]        (run from the project root)
set -e
. "$(dirname "$0")/common.sh"
OUT=${1:-$ROOT/out/libxboot.so}; T=$ROOT/out/android; Z="python3 -m ziglang cc"
FWUPDATE=vendor.meta.hardware.fwupdate-V1-ndk.so      # the dependency tools/patch_needed.py displaces
rm -rf "$T"; mkdir -p "$T/obj" "$T/stubs"
# objects are compiled with zig's musl headers (ABI-compatible) but for Android: hence -D__ANDROID__
CF="-D__ANDROID__=1 -fno-builtin-bcmp -fno-builtin-memcmp $CORE_FLAGS -fPIC -fvisibility=hidden -fno-stack-protector $CINC"
for f in $CORE_SRC $ROOT/src/xbr.c $ROOT/src/xaudio.c $ROOT/src/shim_main.c; do
  $Z -target aarch64-linux-musl $CF -c "$f" -o "$T/obj/$(basename "$f" .c).o"; done
# link stubs: one tiny .so per Android library, only for the symbols we import
readelf -W -s "$T"/obj/*.o | awk '$7=="UND" && $8!="" {print $8}' | sort -u > "$T/undef.txt"
readelf -W -s "$T"/obj/*.o | awk '$7!="UND" && $4!="SECTION" && $5=="GLOBAL" {print $8}' | sort -u > "$T/def.txt"
comm -23 "$T/undef.txt" "$T/def.txt" > "$T/need.txt"
# Guard: only libc functions that are known to exist on the device may be imported (a missing one makes the
# linker refuse to start the whole boot animation).  Add to this list only after it has run on the headset.
ALLOWED="dlopen nanosleep pthread_create pthread_detach __system_property_get aligned_alloc atof clock_gettime cosf dlsym fclose fopen fread free fseek ftell getenv malloc memcpy memset pthread_self sinf vsnprintf usleep"
BAD=""
for s in $(grep -v -E "^(egl|gl[A-Z]|__android_log)" "$T/need.txt"); do
  case " $ALLOWED " in *" $s "*) ;; *) BAD="$BAD $s";; esac; done
[ -z "$BAD" ] || { echo "ERROR: unexpected libc imports:$BAD"; echo "(may not exist on the device; see ALLOWED in scripts/build_android.sh)"; exit 1; }
lib_of() { case "$1" in
  egl*) echo libEGL;; gl[A-Z]*) echo libGLESv3;; __android_log*) echo liblog;; __system_property*) echo libc;;
  dlsym|dlopen|dlclose|dlerror) echo libdl;;
  sinf|cosf|tanf|sqrtf|powf|floorf|ceilf|fabsf|fmodf|atan2f|asinf|acosf|expf|logf|sin|cos|sqrt|pow|floor|ceil|fmod|atan2|exp|log|fabs|trunc|truncf|roundf|round) echo libm;;
  *) echo libc;; esac; }
for l in libEGL libGLESv3 liblog libc libdl libm; do : > "$T/stubs/$l.c"; done
while read s; do [ -z "$s" ] && continue; echo "void $s(void);void $s(void){}" >> "$T/stubs/$(lib_of $s).c"; done < "$T/need.txt"
LIBS=""
for l in libEGL libGLESv3 liblog libc libdl libm; do
  [ -s "$T/stubs/$l.c" ] || continue
  $Z -target aarch64-linux-android -w -shared -fPIC -nostdlib -Wl,-soname,$l.so -o "$T/stubs/$l.so" "$T/stubs/$l.c"
  LIBS="$LIBS $T/stubs/$l.so"; done
echo "void xboot_stub_fwupdate(void);void xboot_stub_fwupdate(void){}" > "$T/stubs/fw.c"
$Z -target aarch64-linux-android -w -shared -fPIC -nostdlib -Wl,-soname,$FWUPDATE -o "$T/stubs/fw.so" "$T/stubs/fw.c"
$Z -target aarch64-linux-android -shared -fPIC -nostdlib -Wl,--no-undefined -Wl,--no-as-needed -Wl,-z,max-page-size=4096 -Wl,--gc-sections \
   -o "$OUT" "$T"/obj/*.o $LIBS "$T/stubs/fw.so"
echo "built $OUT"; readelf -d "$OUT" | grep NEEDED | sed 's/.*Shared library: /  needs /'
echo "exports:"; readelf -W --dyn-syms "$OUT" | awk '$7!="UND" && $5=="GLOBAL" {print "  "$8}'
