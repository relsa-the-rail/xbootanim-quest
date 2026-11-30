# Settings

All settings are Android system properties, read **once** when the animation starts. Set them, then run the
animation again (reboot, or restart the service):

```sh
adb shell su -c 'setprop debug.xboot.stereo 2.0'
```

On a desktop build the same name is an environment variable: `debug.xboot.stereo` becomes `XBOOT_STEREO`.
Two defaults differ there because there is no boot: `audio_sync` is 0 (no waiting) and `finish_ms` is 0 (no hold), so the
window stays usable. See [PREVIEW.md](PREVIEW.md).

## Picture

| Property | Default | Meaning |
|---|---|---|
| `debug.xboot.stereo` | 1.5 | Strength of the 3D effect. 0 = flat (one render, cheaper), about 1 = natural, 2 and more = exaggerated. |
| `debug.xboot.depth` | 13 | Apparent distance of the picture's plane (scene units). Larger = farther away, less parallax on the plane itself. |
| `debug.xboot.fill` | 0.92 | Picture width as a fraction of one eye's width. |
| `debug.xboot.res` | 1200 | Picture height in pixels (4:3, square pixels): 960, 1080, 1200, 1440 are sensible. 0 = the console's own 1280x480. Cost grows with the area, twice (two eyes). |
| `debug.xboot.preview` | 0 | For looking at it on an ordinary screen: 0 = the headset layout, 1 = one centred picture, 2 = red/cyan anaglyph (brightness), 3 = red/cyan anaglyph in colour. See [PREVIEW.md](PREVIEW.md). |
| `debug.xboot.rot` | `ro.minui.rotation_degrees` | Rotation of the picture in degrees, if it comes out sideways. |

## Frame rate and synchronisation

| Property | Default | Meaning |
|---|---|---|
| `debug.xboot.fps` | 0 | Frame cap. 0 = uncapped: the compositor's swap pacing decides (about the display refresh). 72, 90, 120 to cap. |
| `debug.xboot.sync` | 1 | How the swap is ordered after our drawing: 1 = `glFinish` (safe), 2 = EGL fence (faster, no CPU stall), 0 = none (**flickers**; for comparison only). |

## Sound

| Property | Default | Meaning |
|---|---|---|
| `debug.xboot.audio` | 1 | 0 = no sound. |
| `debug.xboot.volume` | 100 | Percent. The recording itself is moderate (peaks near 0.3 of full scale). |
| `debug.xboot.audio_sync` | 1 | What to do when the audio service is not up yet (it usually is not, early in the boot). **1 = wait**: the screen stays black (see `wait_screen`) until the audio device is open; then the intro starts from its beginning, picture and sound together. **2 = restart**: the intro starts at once without sound and restarts from the beginning, in sync, when the sound is ready. **0 = late**: the intro starts at once and the sound joins at the current moment. |
| `debug.xboot.wait_screen` | 0 | What is shown while waiting for the audio (mode 1): 0 = black, 1 = the stock animation. |
| `debug.xboot.finish_ms` | 9800 | Keeps the boot animation process alive until the intro and its sound have played this long, even if the system says the boot is over (it usually is, by the time the audio service is up). 0 = let the stock loop exit whenever it wants (the intro can then be cut off). |
| `debug.xboot.audio_wait_ms` | 10000 | Longest wait in mode 1. After that the intro starts anyway (the sound joins late if the service ever comes up). |
| `debug.xboot.audio_offset` | 0 | Milliseconds. Positive = sound earlier relative to the picture; use it to trim output latency. |

## Diagnostics

| Property | Default | Meaning |
|---|---|---|
| `debug.xboot.perf` | 0 | 1 = log per-stage milliseconds every 2 s: CPU submit, GPU passes, eye drawing and wait, real swap, time outside our code. |
| `debug.xboot.skip` | 0 | 1 = do not render the scene, 2 = also skip the eye drawing. Shows what the surface and compositor alone allow. |
| `debug.xboot.freeze` | 0 | Seconds. Plays up to that moment and holds that frame (for inspecting a frame). |
| `debug.xboot.keep` | 0 | 1 = let the stock draw calls through (debugging only). |
| `debug.xboot.off` | 0 | 1 = do nothing; the stock animation plays. |

## Tuning for speed

1. `debug.xboot.perf 1`, play, `adb logcat -d -s xboot | grep -E "perf|fps"`.
2. The budget per frame is 13.9 ms at 72 Hz, 11.1 ms at 90 Hz. If `perf` exceeds it, lower `res` first, then try
   `stereo 0` (one render instead of two). If there is headroom, raise `res` or try `sync 2`.
3. If the GPU clock stays low during light frames (`cat /sys/class/kgsl/kgsl-3d0/gpuclk`), passes take longer than
   their work warrants; see [ARCHITECTURE.md](ARCHITECTURE.md#performance-notes).
