# Installing on a headset

**For your own, rooted device only.** Read [../LEGAL.md](../LEGAL.md). Everything here assumes you built the module
yourself (`out/xbox_boot_patched.zip`); there is no prebuilt download, by design.

## Requirements

* A rooted Quest 2 with a module manager that mounts module files over `/system_ext` at boot (Magisk, KernelSU,
  or an overlayfs module).
* The service starts very early. If your root method injects the manager *after* that point, the files are not there
  yet when the animation starts and you will keep seeing the stock one.

## Install

1. Build the module ([BUILDING.md](BUILDING.md)). The installer inside the zip compares the SHA-256 of
   `/system_ext/bin/vr_bootanimation` with the one it was built from and refuses anything else (a patched copy
   from an earlier install is accepted, so updates work).
2. Install the zip in your module manager and reboot.
3. Check: `adb logcat -d -s xboot` should contain a line starting `surface 3664x1920` followed by `renderer ready`.

## What gets installed

| Path on the device | What |
|---|---|
| `/system_ext/bin/vr_bootanimation` | the stock binary with 16 bytes changed so it loads `libxboot.so` first |
| `/system_ext/lib64/libxboot.so` | renderer, sound, EGL hook |
| `/system_ext/etc/bootanim/xboot.pak` | the data pack |

Nothing on the system partition is modified; it is all an overlay.

## Uninstall / recovery

* Remove the module in the manager and reboot: the stock animation is back.
* If the manager is not reachable: delete `/data/adb/modules/xbox_boot_patched` (adb shell, as root) and reboot.
* If the library cannot be loaded the boot animation service simply fails to start; the system itself boots normally.
  `adb logcat -d | grep -i -E "linker|bootanim"` shows why.

## After a firmware update

The patched binary is tied to one exact stock binary. After an update the installer will refuse (and tell you the
hashes). Remove the module, boot once, pull the new stock binary and build the module again.

## Sound and SELinux

Sound is played through AAudio from inside the boot animation process. If it is silent, see
[TROUBLESHOOTING.md](TROUBLESHOOTING.md#no-sound); `tools/avc2rule.py` turns SELinux denials into policy rules.
