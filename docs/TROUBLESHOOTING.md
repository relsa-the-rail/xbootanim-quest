# Troubleshooting

Collect first: `adb logcat -d -s xboot` (our lines) and, for crashes, `adb logcat -d | grep -i -E "linker|bootanim|FATAL"`.

## Nothing changed, the stock animation plays

* No `xboot` lines at all: the files were not there when the service started (module manager starts too late), or
  the installer refused. Check the module is enabled and `ls -l /system_ext/lib64/libxboot.so` exists.
* `falling back to the stock animation (-N)`: the library started but could not set up. The number tells where
  (`-5` data pack not found or unreadable, `-6` renderer init failed, `-2`/`-3`/`-4` EGL).

## The boot animation does not appear at all

The linker rejected the library, usually a missing symbol: `CANNOT LINK EXECUTABLE ... cannot locate symbol "X"`.
The build has an allowlist of libc imports to prevent this; if you changed the code, keep to it
(`scripts/build_android.sh`).

## Flicker

Make sure `debug.xboot.sync` is not 0. The picture is drawn in a different GL context than the one that queues the
buffer; without waiting for the GPU the swap can overtake it.

## Low frame rate

`debug.xboot.perf 1`, see [SETTINGS.md](SETTINGS.md#tuning-for-speed). `debug.xboot.skip 2` shows the ceiling of the
empty loop (about the display refresh).

## Sideways or off-centre picture

`debug.xboot.rot 90` (or 270, 180). The default is `ro.minui.rotation_degrees`, which is 0 on a Quest 2.

## The sound starts late, or the intro starts after a delay

Early in the boot the audio service is not up yet, so the sound cannot play from the first moment of a picture that
is already running. `debug.xboot.audio_sync` chooses what happens (default 1: the screen stays black until the audio
device is open, then the intro starts from the beginning with its sound; `wait_screen 1` shows the stock animation
instead; see [SETTINGS.md](SETTINGS.md)).
`adb logcat -d -s xboot` shows `audio ready after N ms` (N is how long the service took) or, if it never came up within
`audio_wait_ms`, `starting the intro without waiting`. If the wait is too long for your taste, lower `audio_wait_ms`;
if you prefer the picture at once, use `audio_sync 2` (restarts in sync) or `0` (sound joins late).

## The intro is cut off at the end

The system tells the boot animation to leave as soon as the boot is over; the audio service (and so the start of the
intro) usually arrives shortly before that. `debug.xboot.finish_ms` (default 9800) holds the stock loop until the intro
has played. If it still ends early, look for `holding the boot animation until the intro has played` in the log; if it
is missing, the hold is off (`finish_ms 0`) or the library was not in charge yet. If something outside the process
stops it (an init rule that stops the service), the hold cannot help; send the log.

## No sound

1. `adb logcat -d -s xboot | grep audio`.
   * `audio: playing (...)`: it reached the device; check the volume and `debug.xboot.audio_offset`.
   * `audio: open failed: ... retrying`: the audio service is not up yet this early; it retries for about 30 s. What the
     picture does meanwhile depends on `debug.xboot.audio_sync` (see above).
   * `audio: giving up`: look for SELinux denials: `adb logcat -d -b all | grep "avc:"`. Test with `setenforce 0`
     (as root); if the sound then plays, turn the denials into rules with
     `adb logcat -d -b all | grep "avc:" | python3 tools/avc2rule.py` and add them to a module's `sepolicy.rule`.
     Review every rule: it widens what a system process may do.
2. `debug.xboot.audio 1` and `debug.xboot.volume` above 0.

## The installer says my binary is different

`vr_bootanimation` on the device is neither the one the module was built from nor its own patched copy: the
firmware changed. Remove the module, reboot, pull the new original and rebuild ([INSTALL.md](INSTALL.md)).

## Reporting a problem

Open an issue with: headset and firmware version, the `xboot` log lines, what you see, and the settings you changed.
Do not attach the data pack, the stock binary or the module (see [../LEGAL.md](../LEGAL.md)).
