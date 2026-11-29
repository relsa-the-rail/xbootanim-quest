#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""avc2rule.py - turn SELinux denials into allow rules.

If the sound is silent on an enforcing device, `logcat -b all | grep avc` will show denials of the boot animation's
domain talking to the audio service.  Feed that text in (file or stdin) and put the output into a module's
sepolicy.rule (Magisk / KernelSU).  Review every rule before using it: this widens what a system process may do.

    adb logcat -d -b all | grep "avc:" | python3 tools/avc2rule.py
"""
import re, sys
rx = re.compile(r"avc:\s+denied\s+\{([^}]*)\}.*?scontext=u:r:([\w]+):s0.*?tcontext=u:(?:object_)?r:([\w]+):s0\s+tclass=(\w+)")
rules = {}
for line in (open(sys.argv[1]) if len(sys.argv) > 1 else sys.stdin):
    m = rx.search(line)
    if not m:
        continue
    perms, src, tgt, cls = m.group(1).split(), m.group(2), m.group(3), m.group(4)
    rules.setdefault((src, tgt, cls), set()).update(perms)
for (src, tgt, cls), perms in sorted(rules.items()):
    print(f"allow {src} {tgt}:{cls} {{ {' '.join(sorted(perms))} }};")
if not rules:
    sys.stderr.write("no avc denials found in the input\n")
    sys.exit(1)
