# SPDX-License-Identifier: MIT
# Run from the project root.  XBOOT_REPO must point at your xbox-boot-re checkout (see docs/BUILDING.md).
export XBOOT_REPO
PY ?= python3

.PHONY: help headers pack android x86 tools test lint module check-release clean

help:
	@echo "make headers        fetch the Khronos EGL/GLES headers (once)"
	@echo "make pack           build out/xboot.pak from your xbox-boot-re checkout"
	@echo "make android        out/libxboot.so  (Android arm64, no NDK needed)"
	@echo "make x86 tools      desktop preview library and test tools"
	@echo "make test           automated tests (software GL is enough)"
	@echo "make lint           compile our sources with -Wall -Wextra -Wshadow"
	@echo "make module STOCK=path/to/vr_bootanimation   out/xbox_boot_patched.zip (for YOUR device only)"
	@echo "make check-release  refuse to release if forbidden files / TODOs are present"

headers:
	sh tools/fetch_headers.sh

pack:
	@test -n "$(XBOOT_REPO)" || { echo "set XBOOT_REPO"; exit 1; }
	mkdir -p out
	$(PY) $(XBOOT_REPO)/tools/pack/pack.py >/dev/null
	cp $(XBOOT_REPO)/out/pack/xboot.pak out/xboot.pak

android:
	sh scripts/build_android.sh

x86:
	sh scripts/build_x86.sh

tools:
	sh scripts/build_host_tools.sh

test: x86 tools pack
	$(PY) test/smoke.py

lint:
	@. scripts/common.sh; for f in src/xbr.c src/xaudio.c src/shim_main.c test/host_main.c test/fake_app.c test/audio_ref.c; do \
	  gcc -std=gnu11 -O2 -Wall -Wextra -Wshadow -Wno-unused-parameter -fsyntax-only $$CINC $$f || exit 1; done; echo "lint: clean"

module: android pack
	@test -n "$(STOCK)" || { echo "make module STOCK=/path/to/the/original/vr_bootanimation"; exit 1; }
	$(PY) tools/make_module.py --stock "$(STOCK)" --lib out/libxboot.so --pak out/xboot.pak --version "$$(cat VERSION)" -o out/xbox_boot_patched.zip

check-release:
	@sh tools/check_release.sh

clean:
	rm -rf out
