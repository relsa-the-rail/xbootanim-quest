# Third-party material

Nothing below is bundled in this repository; it is fetched or supplied by you at build time.

| Component | Licence | How it is used |
|---|---|---|
| **xbox-boot-re** (the core: `core/src`, `core/include`, `tools/pack`) | MIT; its `data/` folder is Microsoft's work and is *not* MIT | Compiled into `libxboot.so`; supplies the draw lists and the sound. Source: https://github.com/bennyborn/xbox-boot-re |
| Khronos EGL / OpenGL ES headers | Apache-2.0 / MIT (see the headers) | Downloaded by `tools/fetch_headers.sh` into `third_party/`. |
| Zig (`ziglang` on PyPI) | MIT | Used as a cross compiler for Android arm64, so no NDK is needed. |
| pyelftools | public domain (Unlicense) | Used by `tools/patch_needed.py`. |
| NumPy, Pillow | BSD / HPND | Test suite only. |

The upstream project credits further work it stands on (Ghidra, xemu, XboxBiosTool, LLVM); see its README.
