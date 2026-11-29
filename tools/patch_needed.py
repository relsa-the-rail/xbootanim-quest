#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""patch_needed.py - make vr_bootanimation load libxboot.so by itself (no LD_PRELOAD, no .rc change).

In-place, size-preserving edit of the dynamic section:
  * the string of the long dependency 'vendor.meta.hardware.fwupdate-V1-ndk.so' becomes 'libxboot.so'
  * dynamic entry 0 (first DT_NEEDED, was libEGL.so) -> libxboot.so   => our eglSwapBuffers is found first
  * the fwupdate entry -> libEGL.so (moved), and libxboot.so itself depends on the fwupdate lib
Usage: patch_needed.py vr_bootanimation vr_bootanimation.patched
"""
import struct, sys
from elftools.elf.elffile import ELFFile

src, dst = sys.argv[1], sys.argv[2]
data = bytearray(open(src, 'rb').read())
e = ELFFile(open(src, 'rb'))
dyn = e.get_section_by_name('.dynamic'); dstr = e.get_section_by_name('.dynstr')
assert e.elfclass == 64 and e.header['e_machine'] == 'EM_AARCH64'
ent = dyn['sh_entsize']; base = dyn['sh_offset']; sbase = dstr['sh_offset']
NEW, VICTIM = b'libxboot.so', 'vendor.meta.hardware.fwupdate-V1-ndk.so'

entries = []   # (index, d_val, name)
for i, t in enumerate(dyn.iter_tags()):
    if t.entry.d_tag == 'DT_NEEDED':
        entries.append((i, t.entry.d_val, t.needed))
assert entries[0][2] == 'libEGL.so', entries[0]
(i0, v0, n0), = [entries[0]]
vic = [x for x in entries if x[2] == VICTIM]
assert len(vic) == 1, 'victim dependency not found'
iv, vv, nv = vic[0]
assert len(NEW) + 1 <= len(nv) + 1

# nothing else may point into the victim string (suffix sharing) - symbols and version needs
span = range(vv, vv + len(nv) + 1)
refs = {s['st_name'] for s in e.get_section_by_name('.dynsym').iter_symbols()}
bad = [r for r in refs if r in span]
assert not bad, f'string shared with symbols: {bad}'
vr = e.get_section_by_name('.gnu.version_r')
if vr is not None:
    for verneed, aux in vr.iter_versions():
        assert verneed.name != VICTIM, 'victim is referenced by version needs'

# 1. string
pos = sbase + vv
data[pos:pos + len(NEW) + 1] = NEW + b'\0'
# 2. dynamic entries (d_tag, d_val are 8 bytes each)
def set_val(idx, val):
    struct.pack_into('<Q', data, base + idx * ent + 8, val)
set_val(i0, vv)      # first dependency = libxboot.so
set_val(iv, v0)      # old first dependency (libEGL.so) now sits in the victim's slot
open(dst, 'wb').write(data)

# report
print('patched ->', dst)
print('  first NEEDED entry :', n0, '->', NEW.decode())
print('  entry', iv, ':', nv, '->', n0)
print('  libxboot.so must therefore depend on:', VICTIM)
