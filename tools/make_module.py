#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""make_module.py - assemble the Magisk/overlay module.

  tools/make_module.py --stock vr_bootanimation --lib build/libxboot.so --pak xboot.pak -o xbox_boot_patched.zip

The module carries: a copy of the stock vr_bootanimation patched to load libxboot.so itself
(tools/patch_needed.py), libxboot.so, and the data pack.  The installer refuses to run if the
device's binary is neither --stock nor this module's own patched copy (the patch is tied to that exact build).
"""
import argparse, hashlib, os, subprocess, sys, tempfile, zipfile

p = argparse.ArgumentParser()
p.add_argument('--stock', required=True, help="the device's original /system_ext/bin/vr_bootanimation")
p.add_argument('--lib', required=True); p.add_argument('--pak', required=True)
p.add_argument('-o', '--out', default='xbox_boot_patched.zip')
p.add_argument('--version', default='1.0')
a = p.parse_args()

here = os.path.dirname(os.path.abspath(__file__))
sha = hashlib.sha256(open(a.stock, 'rb').read()).hexdigest()
tmp = tempfile.mkdtemp()
patched = os.path.join(tmp, 'vr_bootanimation')
subprocess.check_call([sys.executable, os.path.join(here, 'patch_needed.py'), a.stock, patched])
# Once the module is active the overlay shows the PATCHED file at /system_ext/bin/vr_bootanimation, so an
# update or reinstall sees that one: both hashes are valid.
sha_patched = hashlib.sha256(open(patched, 'rb').read()).hexdigest()

vcode = int(''.join(f'{int(x):02d}' for x in (a.version.split('.') + ['0', '0'])[:3]))
prop = f"""id=xbox_boot_patched
name=Xbox boot animation (patched binary)
version={a.version}
versionCode={vcode}
author=xbox-boot-re quest port
description=Replaces vr_bootanimation with a copy that loads libxboot.so itself (no .rc change needed) and installs the renderer + data pack.
"""
custom = f"""BIN=/system_ext/bin/vr_bootanimation
STOCK={sha}
PATCHED={sha_patched}
[ -f "$BIN" ] || abort "! $BIN not found"
HAVE=$(sha256sum "$BIN" | cut -d' ' -f1)
# the stock binary (first install) or this module's own patched copy (update / reinstall: the overlay is already active)
if [ "$HAVE" = "$STOCK" ]; then
  ui_print "- stock vr_bootanimation found"
elif [ "$HAVE" = "$PATCHED" ]; then
  ui_print "- patched vr_bootanimation found (update)"
else
  ui_print "! vr_bootanimation on this device is neither the stock binary this module was built for"
  ui_print "! nor its own patched copy."
  ui_print "! have:    $HAVE"
  ui_print "! stock:   $STOCK"
  ui_print "! patched: $PATCHED"
  abort "! Refusing to install: the patch is tied to one exact binary."
fi
CTX=$(ls -Z "$BIN" 2>/dev/null | awk '{{print $1}}')
case "$CTX" in u:object_r:*) ;; *) CTX=u:object_r:system_file:s0;; esac
ui_print "- binary label: $CTX"
set_perm $MODPATH/system/system_ext/bin/vr_bootanimation 0 2000 0755 "$CTX"
set_perm $MODPATH/system/system_ext/lib64/libxboot.so 0 0 0644 u:object_r:system_lib_file:s0
set_perm $MODPATH/system/system_ext/etc/bootanim/xboot.pak 0 0 0644 u:object_r:system_file:s0
"""
with zipfile.ZipFile(a.out, 'w', zipfile.ZIP_DEFLATED) as z:
    z.writestr('module.prop', prop)
    z.writestr('customize.sh', custom)
    z.write(patched, 'system/system_ext/bin/vr_bootanimation')
    z.write(a.lib, 'system/system_ext/lib64/libxboot.so')
    z.write(a.pak, 'system/system_ext/etc/bootanim/xboot.pak')
print('module:', a.out, os.path.getsize(a.out), 'bytes\n  stock   sha256', sha, '\n  patched sha256', sha_patched)
