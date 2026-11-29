# Contributing

Thanks for helping. This code runs inside a system process of a rooted headset, so changes are reviewed carefully.

## Before you send a change

```sh
export XBOOT_REPO=/path/to/xbox-boot-re
make lint test check-release
```

* `make lint` must stay warning-free (`-Wall -Wextra -Wshadow`).
* `make test` must pass. If you fix a bug, add a check that fails without the fix (the suite catches the winding and
  handedness bugs this project actually had).
* The Android build rejects libc imports that are not on the allowlist. Add to the list only for functions that exist
  on the oldest Android you support, and say so in the pull request. A missing symbol stops the whole boot animation.
* The core is bit-exact: keep `-ffp-contract=off`.

## What must never be committed

The data pack, any file from a headset (`vr_bootanimation`, `libstrataclient.so`, ...), the built module, recordings
or captures of the intro. `make check-release` fails if they are present; see [LEGAL.md](LEGAL.md).

## Reports

Include headset and firmware, the `xboot` log lines (`adb logcat -d -s xboot`) and the settings you changed.

## Style

C99/C11, 4 spaces, no tabs (except Makefiles), every source file starts with an SPDX line.
