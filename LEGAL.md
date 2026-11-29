# Legal notes

This is an independent hobby project. It is **not affiliated with, endorsed by or sponsored by Microsoft, Meta
Platforms, or anyone else named here**. "Xbox" is a trademark of Microsoft Corporation;
"Meta", "Quest" and "Horizon OS" are trademarks of Meta Platforms, Inc. They are used only to say what this
software works with.

## What this repository contains

Only original source code and documentation, under the MIT licence (see `LICENSE`). It contains:

* a renderer and sound player that *consume* the data pack produced by the xbox-boot-re core,
* an EGL/GLES shim that is loaded into a process on a device **you own and have rooted**,
* build, test and packaging scripts.

## What it deliberately does not contain, and must not be published with

| Not included | Why |
|---|---|
| `xboot.pak` and anything built from `data/` of xbox-boot-re (geometry, sound samples, tables) | Extracted from a console BIOS: Microsoft's work. Upstream keeps it in one removable folder for this reason. |
| Meta's `vr_bootanimation` binary, `libstrataclient.so`, or any file copied from a headset | Meta's proprietary software. |
| The installable module (`out/xbox_boot_patched.zip`) | It contains both of the above. It is for **your own device only**. |
| Recordings of the sound or screen captures of the animation | Derived from Microsoft's work. |

`tools/check_release.sh` refuses to pass while any of these are in the tree, and `.gitignore` keeps them out.

## Your responsibilities

* You must obtain the BIOS-derived data yourself, lawfully, as described by the upstream project.
* You are responsible for complying with the laws of your country and with the terms you agreed to with Microsoft and
  Meta. Modifying system software of a device voids warranties and may violate service terms.
* The patch tool changes 16 bytes of a binary **you supply from your own device**; nothing of Meta's is distributed
  here. The technical notes in `docs/ARCHITECTURE.md` come from observing the behaviour of that binary and from the
  symbol names it exports, for the purpose of making independent software interoperate with it.

## No warranty

The software runs inside a system process of a rooted headset. It is provided as is (see `LICENSE`). A mistake can
leave you without a boot animation; recovery steps are in `docs/INSTALL.md`. Do not use it on a device you cannot
afford to repair.
