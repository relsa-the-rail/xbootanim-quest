#!/bin/sh
# SPDX-License-Identifier: MIT
# Run any x86_64 EGL/GLES application (for example your own x86_64 / Wayland port of vr_bootanimation) with the Xbox
# intro in place of its picture, on a normal desktop.
#
#   tools/preview.sh [options] -- COMMAND [ARGS...]
#
#   --mono               one centred picture filling the window (default is the headset layout: one picture per eye half)
#   --anaglyph           red/cyan glasses: left eye's brightness in red, right eye's in cyan
#   --anaglyph-color     the same in colour
#   --stereo N           3D strength (default 1.5)       --res H     picture height in pixels (default 1200)
#   --volume N           percent                         --no-audio  no sound
#   --wav FILE           record the sound to FILE instead of playing it
#   --fps N              frame cap (default: none)
#
# Needs out/libxboot_x86.so and out/xboot.pak (built on first use with `make x86 pack`, which needs XBOOT_REPO).
# The sound plays through PulseAudio / PipeWire (pipewire-pulse) if libpulse is installed.
ORIG=$PWD
cd "$(dirname "$0")/.." || exit 1
ROOT=$PWD
set --  "$@"
PREVIEW=""; SETTINGS=""
while [ $# -gt 0 ]; do
  case "$1" in
    --mono) PREVIEW=1; shift;;
    --anaglyph) PREVIEW=2; shift;;
    --anaglyph-color) PREVIEW=3; shift;;
    --stereo) SETTINGS="$SETTINGS XBOOT_STEREO=$2"; shift 2;;
    --res) SETTINGS="$SETTINGS XBOOT_RES=$2"; shift 2;;
    --volume) SETTINGS="$SETTINGS XBOOT_VOLUME=$2"; shift 2;;
    --fps) SETTINGS="$SETTINGS XBOOT_FPS=$2"; shift 2;;
    --no-audio) SETTINGS="$SETTINGS XBOOT_AUDIO=0"; shift;;
    --wav) SETTINGS="$SETTINGS XBOOT_AUDIO_WAV=$(cd "$ORIG" && realpath -m "$2")"; shift 2;;
    --) shift; break;;
    -h|--help) sed -n '3,19p' "$0"; exit 0;;
    *) echo "unknown option $1 (use -- before the command)"; exit 2;;
  esac
done
[ $# -gt 0 ] || { echo "usage: tools/preview.sh [options] -- COMMAND [ARGS...]"; exit 2; }
[ -f out/libxboot_x86.so ] || make x86 || exit 1
[ -f out/xboot.pak ] || make pack || exit 1
[ -z "$PREVIEW" ] || SETTINGS="$SETTINGS XBOOT_PREVIEW=$PREVIEW"
cd "$ORIG" || exit 1
# shellcheck disable=SC2086
exec env LD_PRELOAD="$ROOT/out/libxboot_x86.so" XBOOT_PACK="$ROOT/out/xboot.pak" $SETTINGS "$@"
