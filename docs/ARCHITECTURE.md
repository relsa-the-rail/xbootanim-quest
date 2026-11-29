# Architecture

## Goal and constraints

Show the Xbox intro as the boot animation of a Quest 2, in 3D, at full resolution, with sound, without replacing
the system's own boot animation process. Constraints found on the way:

* The stock renderer is unlit (`colour = factor x vertex colour x texture`). The intro's chamber needs normal maps,
  shadow maps and combiner maths, so it cannot be expressed as a glTF the stock binary plays. A renderer of our own
  has to run inside the process.
* The stock binary creates the window through the Strata compositor client; the window is 3664x1920 (two eyes of
  1832x1920), multisampled. Re-implementing that client is the risky part, so we reuse it.

## Process model

```
init -> vr_bootanimation (stock, 16 bytes patched)
          loads libxboot.so FIRST, so its symbols win the lookup
            eglSwapBuffers / ...WithDamage*   our frame is drawn, then the real swap
            glDrawElements / glDrawArrays / glClear   dropped once we run: nothing stock reaches the surface
            usleep                           re-targeted for the render thread only
          audio thread (own core instance) -> AAudio
```

`tools/patch_needed.py` makes the binary load the library without `LD_PRELOAD` (an `.rc` change is not seen when
the overlay is mounted after init parsed the rc files): it writes `libxboot.so` over the name of a long dependency
(`vendor.meta.hardware.fwupdate-V1-ndk.so`), makes it the first `DT_NEEDED` entry, moves `libEGL.so` into the freed
slot, and `libxboot.so` itself depends on the displaced library. 16 bytes change; size and layout are untouched.

## The frame

Per `eglSwapBuffers` on the app's thread:

1. Make our own GLES3 context current on the same window surface (isolates our GL state from the app's).
2. `xb_advance(ms)`: the core advances to the animation clock.
3. Stereo: from the core's camera, eye = camera shifted by +-baseline/2 along `cross(forward, up)`, target shifted the
   same (parallel axes), baseline = 0.04 x strength x distance to the blob. `xb_frame_from` gives each eye's draw
   list. Light views do not depend on the camera and are drawn once; the logo texture is refreshed every 8th frame
   while the chamber is on. After the chamber the picture is flat (the logo has no camera to offset).
4. Replay the draw lists with GLES3 into per-eye surfaces (`xbr.c`).
5. Draw each surface into its eye's half of the window as a 4:3 picture, converged on the blob (each eye image is
   shifted by the same amount the parallel cameras displaced it), plus the picture's own parallax for its plane.
6. Wait for the GPU (`glFinish` or an EGL fence), restore the app's context, real swap.

### Renderer notes (`xbr.c`)

* A port of the WebGPU host of xbox-boot-re: same passes (two light views 512x512, glow target 1024x512, logo
  texture 1024x1024, then the picture) and the same shaders, translated to GLSL ES 3.0.
* Render targets are drawn with y negated and z remapped from [0,w] to [-w,w], which makes OpenGL reproduce
  WebGPU's texture layout and depth exactly; every number from the core stays valid.
* Front faces are **counter-clockwise**. The opposite winding renders almost black.
* The surface is square-pixel 4:3 at `res` rows (the console used 1280x480 with two samples per pixel).
* Redundant GL calls are skipped (program, uniforms, vertex layout, textures, state): 4.1 M calls became 0.26 M over
  the same animation with identical pixels. Depth buffers are invalidated after each pass (tiled GPU).

### Sound (`xaudio.c`)

The core's sound has its own clock (48 stereo frames per millisecond of animation time) and does not depend on
`xb_advance`, so it runs in a second core instance on its own thread, like the web host's audio worklet. AAudio is
loaded with `dlopen` so that a missing or unusable audio stack can never stop the process. If the device opens late
(the audio service may not be up yet), the synth, which runs far faster than real time, fast-forwards to the current
animation time before starting the stream. Desktop builds write a WAV file instead (tests).

**Sound at boot.** The audio service usually is not up yet when the boot animation starts, so a picture that is already
running cannot have its sound from the first moment. The device is therefore opened on the audio thread and held at a
gate; what happens next is `debug.xboot.audio_sync`:

* `1` (default): the screen stays black (or shows the stock animation, `wait_screen 1`) until the device is open (or
  `audio_wait_ms` has passed); then the animation clock starts and the gate opens: picture and sound begin together
  from zero.
* `2`: the intro starts at once; when the device is open the renderer is restarted (`xbr_restart()` re-initialises
  the core; GL resources are static data and stay) and the gate opens.
* `0`: the gate is open from the start; the sound is fast-forwarded to the current time when the device opens.

**Holding the loop.** The stock loop only runs while we hand control back to it, and it leaves as soon as the system
says the boot is over, which is usually soon after the audio service comes up. Once the intro has started, the hook
keeps the loop's thread inside `eglSwapBuffers`, drawing and swapping itself at the configured pace, until the intro
and its sound have played (`finish_ms`); then it returns and the stock loop carries on (and exits if the boot is over).
If a swap fails (the surface was torn down) the hold ends at once.

## Facts about the stock binary that the design relies on

* The render loop (`BootAnimation::loadingAnimationVR`) ends every frame with `usleep(33333 - frame_time_us)`:
  that is its entire 30 fps limit. Nothing else sleeps in the loop.
* It draws with `glDrawElements`, `glDrawArrays` and `glClear` only, and presents with `eglSwapBuffers`, all
  imported dynamically; hence interposition works.
* The window is multisampled; clearing it twice (stock and ours) costs a full extra pass, so the stock clear is dropped.
* Exit: `service.bootanim.exit`, a signal from the VR compositor, or a timeout. We leave all of it alone.

## Performance notes

* Without waiting for the GPU the swap overtakes our work and the compositor shows half-drawn buffers (flicker).
* An empty loop runs at the display rate, so the compositor is not the limit.
* The GPU clock can stay low during light frames: a nearly empty logo frame took 27 ms in the window pass while the
  heavy chamber phase took 20 ms for the same pass. Check `cat /sys/class/kgsl/kgsl-3d0/gpuclk`; forcing the
  governor to `performance` as root removes the effect. Keeping the clock up from inside the process is an open item.

## Open items

* Confirm AAudio output on hardware, tune `audio_offset`.
* Give the logo phase real depth.
* A replacement for the stock binary (own Strata client) would allow exact control of window creation and exit; not needed so far.
