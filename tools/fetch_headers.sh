#!/bin/sh
# SPDX-License-Identifier: MIT
# Downloads the official Khronos EGL/GLES3 headers into third_party/gles-include (only needed once).
set -e
D=${1:-third_party/gles-include}; R=https://raw.githubusercontent.com/KhronosGroup
mkdir -p $D/EGL $D/KHR $D/GLES2 $D/GLES3
for f in EGL/egl.h EGL/eglext.h EGL/eglplatform.h KHR/khrplatform.h; do curl -sSfL $R/EGL-Registry/main/api/$f -o $D/$f; done
for f in GLES2/gl2.h GLES2/gl2platform.h GLES2/gl2ext.h GLES3/gl3.h GLES3/gl3platform.h; do curl -sSfL $R/OpenGL-Registry/main/api/$f -o $D/$f; done
echo "headers in $D"
