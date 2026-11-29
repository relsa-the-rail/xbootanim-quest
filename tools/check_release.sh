#!/bin/sh
# SPDX-License-Identifier: MIT
# Run before every release / push to a public place:  sh tools/check_release.sh
# Fails if the tree contains something that must never be published, or anything the publisher still has to fill in.
cd "$(dirname "$0")/.." || exit 1
fail=0
bad() { echo "FAIL: $*"; fail=1; }
FILES=$(if git rev-parse --git-dir >/dev/null 2>&1; then git ls-files --cached --others --exclude-standard; else find . -type f -not -path './out/*' -not -path './third_party/*' -not -path './.git/*' | sed 's|^\./||'; fi)

# 1. data and binaries that are not ours to publish
for f in $FILES; do
  case "$f" in
    *.pak|*.glb|*.bios|*.rom|*bios*.bin|*.zip|*.apk|*.so|*.dex|vr_bootanimation*|*libstrataclient*|*.stock|*.wav|*.raw|*.ppm|*.pcm)
      bad "must not be published: $f";;
  esac
  [ -f "$f" ] || continue
  if head -c 4 "$f" | od -An -c | grep -q 'E   L   F'; then bad "ELF binary in the tree: $f"; fi
  sz=$(wc -c < "$f"); [ "$sz" -le 400000 ] || bad "large file ($sz bytes): $f"
done

# 2. personal / machine specific paths
HITS=$(echo "$FILES" | grep -v '^tools/check_release.sh$' | xargs grep -n -E '/home/[a-z]|/Users/[A-Za-z]|/tmp/(w|xbq|dev|release)|C:\\Users' 2>/dev/null)
[ -z "$HITS" ] || { bad "machine specific paths:"; echo "$HITS" | head; }

# 3. things the publisher has to decide
TODO=$(echo "$FILES" | grep -v '^tools/check_release.sh$' | xargs grep -n 'TODO(publisher)' 2>/dev/null)
if [ -n "$TODO" ]; then echo "TODO before publishing (search TODO(publisher)):"; echo "$TODO" | cut -c1-140; fail=1; fi

# 4. every source file carries a licence line
for f in $(echo "$FILES" | grep -E '\.(c|h|py|sh)$'); do head -3 "$f" | grep -q 'SPDX-License-Identifier' || bad "no SPDX line: $f"; done

[ $fail -eq 0 ] && echo "release check: OK" || { echo "release check: NOT ready"; exit 1; }
