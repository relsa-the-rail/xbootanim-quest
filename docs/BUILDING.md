# Building

Everything builds on Linux (macOS should work; Windows via WSL). No Android NDK is needed: Zig is used as the cross
compiler and small stub libraries stand in for the Android system libraries at link time.

## What you need

| Thing | Notes |
|---|---|
| Python 3.9+ | `pip install -r requirements.txt` (Zig, pyelftools, and NumPy/Pillow for the tests) |
| `curl`, `readelf` (binutils), `make` | `readelf` only inspects ELF files; any host works |
| **xbox-boot-re** checkout https://github.com/bennyborn/xbox-boot-re. Set `XBOOT_REPO` to it. It supplies the core and the data pack tool. |
| For the module: the original `vr_bootanimation` from your headset | `adb pull /system_ext/bin/vr_bootanimation` (must be the unmodified one) |
| For tests / preview: Mesa (software GL is fine) | `libegl1 libgles2 libgl1-mesa-dri` on Debian/Ubuntu |

## One command

```sh
export XBOOT_REPO=/path/to/xbox-boot-re
tools/build_all.sh                           # or: tools/build_all.sh --stock /path/to/vr_bootanimation
```

## Step by step

```sh
make headers          # Khronos EGL/GLES headers into third_party/ (once)
make pack             # out/xboot.pak from your xbox-boot-re checkout
make android          # out/libxboot.so   (arm64, bionic)
make module STOCK=/path/to/original/vr_bootanimation     # out/xbox_boot_patched.zip
```

The build prints the library's dependencies and exports and **fails if it imports a libc function that is not on
the allowlist** in `scripts/build_android.sh`. That list holds only functions known to exist on the headset: a missing
symbol makes the dynamic linker refuse to start the whole boot animation (this happened once with `bcmp`).

## Desktop preview and tests

To look at and listen to the intro on a desktop, see [PREVIEW.md](PREVIEW.md) (`tools/preview.sh`).

```sh
make x86 tools        # out/libxboot_x86.so, out/host_xbr, out/fake_app, out/audio_ref
make test             # 39 checks: frames, stereo geometry, preload path, bit-exact sound and its sync modes, restart, ELF patcher
make lint             # -Wall -Wextra -Wshadow, must stay clean
```

Preview inside any x86_64 EGL/GLES application, or your own port of the stock binary:

```sh
LD_PRELOAD=$PWD/out/libxboot_x86.so XBOOT_PACK=$PWD/out/xboot.pak ./your_app
XBOOT_AUDIO_WAV=/tmp/intro.wav ...       # records the sound to a file (the desktop build has no speaker output)
```

Render single frames without any window: `EGL_PLATFORM=surfaceless out/host_xbr out/xboot.pak /tmp/frames 1.0 4.5 7.9`
(`XBR_RES=1200`, `XBR_RATIO=0.06` for stereo pairs).

## Reproducibility

The Android library is built with `-ffp-contract=off` like the core (it must stay bit-exact). Tool versions are
pinned in `requirements.txt`. `XBOOT_EXTRA_CFLAGS` adds flags (sanitizers, `-g`) to every build.
