# Changelog

## 1.6.0
* Desktop preview: sound through PulseAudio / PipeWire (loaded at run time), `tools/preview.sh`, preview modes
  (`debug.xboot.preview`: headset layout, one centred picture, red/cyan anaglyph in brightness or colour).
* Desktop builds default to no audio wait and no loop hold, so a window stays usable.
* Tests: 39 checks (PulseAudio via a stand-in server, preview modes, launcher, desktop defaults).

## 1.5.0
* While waiting for the audio service the screen is black (`debug.xboot.wait_screen`, 1 = the stock animation as before).
* The intro is no longer cut off: once started, the stock loop is held inside the swap hook until the intro and its sound
  have played (`debug.xboot.finish_ms`, default 9800 ms; 0 = off).
* Audio device retry interval 300 -> 100 ms (the intro starts as soon as the service is up).
* Tests: 31 checks (wait screen, hold, no hold).

## 1.4.1
* Sound at boot: the audio service is usually not up when the animation starts. New `debug.xboot.audio_sync`
  (default `wait`: the stock animation plays until the audio device is open, then the intro starts from zero with its
  sound; `restart`; `late` = the old behaviour) and `debug.xboot.audio_wait_ms`.
* `xbr_restart()`: start the intro over; verified identical to a fresh run.
* Tests: 26 checks (sync modes, restart).

## 1.4.0
* Sound: the core's synthesiser on its own thread, AAudio output (loaded at run time), late-open fast-forward,
  `debug.xboot.audio`, `volume`, `audio_offset`. Desktop builds record WAV for tests.
* Public release preparation: test suite (`make test`), lint, release checker, CI, documentation, licence.
* Build guard: only allowlisted libc imports.

## 1.3.x (pre-release)
* GL call elimination (4.1 M -> 0.26 M calls), depth invalidation, window clear dropped, logo refresh every 8th stereo frame.
* Fixed: `memcmp` compiled to `bcmp`, which the device's libc does not export.

## 1.2 (pre-release)
* Per-stage performance log, `debug.xboot.skip`, fence-based sync mode.

## 1.1 (pre-release)
* Square-pixel surface at a chosen resolution, frame cap via the stock loop's `usleep`.

## 1.0 (pre-release)
* Live stereo renderer inside `vr_bootanimation`, loaded by a 16-byte ELF patch; GPU sync fixing flicker.
