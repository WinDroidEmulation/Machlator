#!/bin/sh
# Mesa's Zink (OpenGL over Vulkan) + EGL (surfaceless) for Android arm64, for OpenGL games (runtime/graphics/gl).
# Run in Linux / WSL:
#   sh tools/zink/build_zink.sh <mesa-26.3.2.tar.xz> [<android-ndk dir>]
# Needs meson >= 1.4, ninja, bison, flex, glslangValidator, pkg-config, python3 with mako and yaml, and a Linux
# Android NDK (r27c used). Mesa's own wrap downloads libdrm (hash pinned by Mesa) on the first run.
# Output: work/zink/libEGL_mesa.so, libgallium-<version>.so (stripped) and Mesa-*.txt licences; tools/build_apk.py
# packs them when they are there.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
TARBALL=$(realpath "$1")
NDK=${2:-$HOME/android-ndk-r27c}
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64
WORKDIR=${ZINK_WORKDIR:-$HOME/zink}
mkdir -p "$WORKDIR/aosp-stub/cutils" "$WORKDIR/pc"
cp "$HERE/native_handle.h" "$WORKDIR/aosp-stub/cutils/"
# zlib from the NDK's sysroot.
printf 'Name: zlib\nDescription: zlib from the Android NDK\nVersion: 1.3.1\nLibs: -lz\nCflags:\n' > "$WORKDIR/pc/zlib.pc"
cat > "$WORKDIR/android-arm64.ini" <<EOF
[binaries]
c = '$TC/bin/aarch64-linux-android30-clang'
cpp = '$TC/bin/aarch64-linux-android30-clang++'
ar = '$TC/bin/llvm-ar'
strip = '$TC/bin/llvm-strip'
pkg-config = '$(command -v pkg-config)'

[properties]
pkg_config_libdir = ['$WORKDIR/pc']

[built-in options]
c_args = ['-fPIC', '-I$WORKDIR/aosp-stub']
cpp_args = ['-fPIC', '-I$WORKDIR/aosp-stub']
c_link_args = ['-static-libstdc++', '-llog', '-lsync']
cpp_link_args = ['-static-libstdc++', '-llog', '-lsync']

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
EOF
cd "$WORKDIR"
SRC=$(basename "$TARBALL" .tar.xz)
[ -d "$SRC" ] || tar xf "$TARBALL"
cd "$SRC"
python3 -I "$HERE/patch_zink.py" .
[ -d subprojects/libdrm-2.4.133 ] || meson subprojects download libdrm
rm -rf build
meson setup build --cross-file "$WORKDIR/android-arm64.ini" --wrap-mode=nodownload \
  -Dallow-fallback-for=libdrm -Dlibdrm:default_library=static \
  -Dbuildtype=release -Db_ndebug=true \
  -Dplatforms= -Degl=enabled -Dglx=disabled -Dgbm=disabled \
  -Dopengl=true -Dgles1=disabled -Dgles2=enabled -Degl-lib-suffix=_mesa -Dgles-lib-suffix=_mesa \
  -Dgallium-drivers=zink -Dvulkan-drivers= \
  -Dllvm=disabled -Dxmlconfig=disabled -Dzstd=disabled -Dlibunwind=disabled \
  -Dvalgrind=disabled -Dandroid-libbacktrace=disabled -Dlmsensors=disabled \
  -Dbuild-tests=false -Dtools=
ninja -C build -j"${JOBS:-6}"
OUT="$ROOT/work/zink"
mkdir -p "$OUT"
rm -f "$OUT"/*.so "$OUT"/*.txt
"$TC/bin/llvm-strip" --strip-unneeded -o "$OUT/libEGL_mesa.so" build/src/egl/libEGL_mesa.so
for g in build/src/gallium/targets/dri/libgallium-*.so; do
  "$TC/bin/llvm-strip" --strip-unneeded -o "$OUT/$(basename "$g")" "$g"
done
# The licences of what is compiled in: MIT (Mesa, libdrm) and BSL-1.0 (src/c11/impl/threads_posix.c); the GPL texts
# in Bison's generated parsers carry Bison's exception. Checked for 26.3.2 by the SPDX tags of compile_commands.json.
cp docs/license.rst "$OUT/Mesa-license.txt"
cp licenses/MIT "$OUT/Mesa-MIT.txt"
cp licenses/BSL-1.0 "$OUT/Mesa-BSL-1.0.txt"
ls -l "$OUT"
