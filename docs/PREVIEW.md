# Previewing on a desktop (x86_64, X11 or Wayland)

You do not need the headset to see and hear the intro. The same library that runs inside `vr_bootanimation` on the
Quest builds for x86_64 and can be loaded (`LD_PRELOAD`) into **any x86_64 application that draws with EGL and OpenGL ES
and presents with `eglSwapBuffers`**, such as your own x86_64 / Wayland port of the stock binary. The intro replaces
whatever that application draws.

## Quick start

```sh
export XBOOT_REPO=/path/to/xbox-boot-re          # once, so the library and the data pack can be built
tools/preview.sh -- ./your_vr_bootanimation_x86 <its usual arguments>
```

`tools/preview.sh` builds `out/libxboot_x86.so` and `out/xboot.pak` on first use, then runs your command with
the right environment. Options (before `--`):

| Option | |
|---|---|
| *(none)* | the headset layout: the window is split into a left and a right eye, one picture in each |
| `--mono` | one centred picture filling the window. The easiest way to just watch it |
| `--anaglyph` | red/cyan glasses: the left eye's brightness in red, the right eye's in cyan (shows depth even though the scene is nearly one colour) |
| `--anaglyph-color` | the same in colour |
| `--stereo N`, `--res H`, `--fps N` | 3D strength, picture height in pixels, frame cap |
| `--volume N`, `--no-audio` | sound level in percent, or no sound |
| `--wav FILE` | record the sound to a file instead of playing it |

Without the script: `LD_PRELOAD=$PWD/out/libxboot_x86.so XBOOT_PACK=$PWD/out/xboot.pak ./your_app`; every setting in
[SETTINGS.md](SETTINGS.md) is an environment variable here (`debug.xboot.stereo` is `XBOOT_STEREO`, and
`debug.xboot.preview` is `XBOOT_PREVIEW`: 0 headset layout, 1 mono, 2 anaglyph, 3 colour anaglyph).

## Sound

The sound plays through PulseAudio's API, which PipeWire serves on a normal desktop (`pipewire-pulse`); `libpulse` must
be installed (it is loaded at run time, so nothing is needed to build). If there is no sound server the library says so on
stderr and the picture carries on. `--wav FILE` records instead; headphones give a better idea of the timing than speakers.
The device buffer is 50 ms; trim the alignment with `XBOOT_AUDIO_OFFSET` (milliseconds, positive = sound earlier).

## Wayland notes

* Nothing Wayland-specific is needed. The library creates its own context from the window surface's EGL config and
  reads the surface size every frame, so resizing the window works; each eye is half the window in the default layout.
* The hook works only if the application links `libEGL` and calls `eglSwapBuffers` by name. If it fetches EGL functions
  with `eglGetProcAddress` or `dlsym`, the library is loaded but never called: there is no `[xboot]` line on stderr. A
  working run starts with `[xboot] surface WxH ...`.
* On a desktop the library does **not** wait for the audio service and does **not** hold the application's loop
  (it would make the window impossible to close or move). The boot-time behaviour can still be tried:
  `XBOOT_AUDIO_SYNC=1 XBOOT_AUDIO_DELAY_MS=3000 XBOOT_FINISH_MS=9800` (wait for a sound server that appears after 3 s,
  and keep the loop until the intro has played). Closing the window during that hold is blocked until it ends.

## What a desktop preview cannot tell you

How fast it runs on the Quest's GPU, whether the audio service and SELinux allow the sound there, and how the picture
sits in the real optics. Use `XBOOT_PERF=1` on the desktop only to compare changes, not to judge the headset.

## No picture, wrong picture

* Nothing changed in the window: see the Wayland note on `eglSwapBuffers` above.
* `[xboot] falling back to the stock animation (-5)`: the data pack is not found; set `XBOOT_PACK` or use the script.
* Very slow: software rendering (`llvmpipe`). Lower `--res`, or use `--stereo 0`.
