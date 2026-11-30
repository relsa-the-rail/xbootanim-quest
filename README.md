# xbootanim-quest

[xbootanim-showcase.webm](https://github.com/user-attachments/assets/e1f228b3-9f03-4f43-85ee-babd49868c73)


Replaces the boot animation of a **rooted Meta Quest 2** with the original Xbox start-up intro, rendered live in
**stereoscopic 3D** at the headset's resolution, with the original **sound**.

It is not a video. The scene is the real one: the chamber, the blob, the camera flight and the logo are produced
every frame by the [xbox-boot-re](#credits) core (a bit-exact reconstruction of the original intro) and drawn with
the original shaders ported to OpenGL ES 3.

> **Read [LEGAL.md](LEGAL.md) first.** This repository contains no Microsoft data and no Meta software. You build
> the installable module yourself, from your own sources, for your own device.

## Status

| Part | State |
|---|---|
| Video: live 3D, per-eye stereo, up to 1440 rows, uncapped frame rate | works on a rooted Quest 2 (TODO(publisher): HorizonOS version it was tested on) |
| Sound | the synthesis, its timing and the boot-time sync modes are verified bit-exact by the test suite; the AAudio output path is implemented and awaiting confirmation on a headset (TODO(publisher): update after testing) |
| Other headsets, other firmware | untested. The patch is tied to one exact binary (checked by hash) |

## How it works, in short

The stock `vr_bootanimation` keeps doing everything it does today (Strata window, timing, exit logic), but loads
`libxboot.so` first. That library takes over `eglSwapBuffers`, drops the stock draw calls, renders the Xbox intro in
its own GL context on the same surface (once per eye), plays the sound on its own thread, and lets the original
binary swap. Details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Quick start (for your own headset)

You need: a rooted Quest 2 with an overlay-capable module manager (Magisk / KernelSU style), `adb`, Python 3, and
a checkout of xbox-boot-re with its data.

```sh
git clone <this repository> && cd xbootanim-quest
pip install -r requirements.txt
export XBOOT_REPO=/path/to/xbox-boot-re
tools/build_all.sh                  # pulls the stock binary over adb, builds everything
# -> out/xbox_boot_patched.zip : install it as a module on YOUR headset and reboot
```

Step by step: [docs/BUILDING.md](docs/BUILDING.md).

**No headset?** Preview it on a desktop, with sound, in any x86_64 EGL/GLES application (X11 or Wayland), in headset
layout, as one picture, or as red/cyan 3D: `tools/preview.sh --mono -- ./your_app` ([docs/PREVIEW.md](docs/PREVIEW.md)).
Installing, verifying and **uninstalling**: [docs/INSTALL.md](docs/INSTALL.md).

## Settings

Everything is a system property (`adb shell setprop debug.xboot.<name> <value>`), read once when the animation
starts: stereo strength, picture size and distance, resolution, frame cap, volume and more. Defaults are sensible.
See [docs/SETTINGS.md](docs/SETTINGS.md). When something looks wrong: [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md).

## Repository layout

```
src/        libxboot: renderer (xbr.c), sound (xaudio.c), the EGL hook (shim_main.c)
scripts/    cross-build for Android (zig, no NDK), desktop build
tools/      build_all.sh, preview.sh, make_module.py, patch_needed.py, check_release.sh, avc2rule.py, fetch_headers.sh
test/       automated tests (make test) and the programs they use
docs/       building, installing, desktop preview, settings, troubleshooting, architecture
```

`make help` lists the targets. `make test` needs no headset: software GL is enough.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Please run `make lint test check-release` before sending changes.

## Credits

* **xbox-boot-re**: the reconstruction of the Xbox boot sequence this project renders. https://github.com/bennyborn/xbox-boot-re
* Everyone upstream credits: Ghidra, xemu, XboxBiosTool, LLVM.
* Third-party build tools are listed in [NOTICE.md](NOTICE.md).

## Licence

MIT for the code in this repository ([LICENSE](LICENSE)). The Xbox data and Meta's software have their own owners
and are not covered; see [LEGAL.md](LEGAL.md).
