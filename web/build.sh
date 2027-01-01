#!/bin/bash
# Web build, everything a web server needs will be in build-web/dist
#
# usage: web/build.sh [release|debug] [page]		("page" leaves out compiling)
#
# EMSDK   - path of the Emscripten SDK (https://emscripten.org), ~/git/vendor/emsdk by default
# PHYSFS  - source code of PhysFS 3, downloaded by default
# D1_DATA - folder with descent.hog and descent.pig of the shareware of Descent
# D2_DATA - folder with d2demo.hog, d2demo.ham and d2demo.pig of the demo of Descent 2
# PATCHES - folder with the DGGUSPAT instruments for the music, with timidity.cfg

set -e

TYPE="${1:-release}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build-web"
DIST="$OUT/dist"
EMSDK="${EMSDK:-$HOME/git/vendor/emsdk}"
export D1_DATA="${D1_DATA:-$ROOT/build/data}" D2_DATA="${D2_DATA:-$ROOT/build/d2-data}" PATCHES="${PATCHES:-$ROOT/build/dgguspat}"
case "$TYPE" in
release) FLAGS="-O3 -flto -g0"; LINK=""; DEBUG=0 ;;
debug) FLAGS="-O1 -g -Wno-limited-postlink-optimizations"; LINK="-sASSERTIONS=1 -sSTACK_OVERFLOW_CHECK=1"; DEBUG=1; DIST="$DIST-debug" ;;
*) echo "usage: $0 [release|debug] [page]" >&2; exit 1 ;;
esac

mkdir -p "$DIST" "$OUT/pkgconfig"
if [ "$2" != page ]; then
# shellcheck disable=SC1091
source "$EMSDK/emsdk_env.sh" 2> /dev/null

PREFIX="$OUT/physfs-$TYPE"
if [ ! -f "$PREFIX/lib/libphysfs.a" ]; then
	PHYSFS_VERSION=3.2.0
	PHYSFS_SHA256=1991500eaeb8d5325e3a8361847ff3bf8e03ec89252b7915e1f25b3f8ab5d560
	if [ -z "$PHYSFS" ]; then
		PHYSFS="$OUT/physfs-release-$PHYSFS_VERSION"
		curl -sSfL -o "$OUT/physfs.tar.gz" "https://github.com/icculus/physfs/archive/refs/tags/release-$PHYSFS_VERSION.tar.gz"
		echo "$PHYSFS_SHA256  $OUT/physfs.tar.gz" | sha256sum -c - > /dev/null
		tar -xf "$OUT/physfs.tar.gz" -C "$OUT"
	fi
	emcmake cmake -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -S "$PHYSFS" -B "$OUT/physfs-build-$TYPE" -DCMAKE_BUILD_TYPE=None -DCMAKE_C_FLAGS="$FLAGS" \
		-DCMAKE_INSTALL_PREFIX="$PREFIX" -DPHYSFS_BUILD_SHARED=OFF -DPHYSFS_BUILD_TEST=OFF -DPHYSFS_BUILD_DOCS=OFF \
		-DPHYSFS_ARCHIVE_{GRP,WAD,CSM,SLB,ISO9660,VDF,7Z}=OFF > "$OUT/physfs.log"
	cmake --build "$OUT/physfs-build-$TYPE" -j"$(nproc)" --target install >> "$OUT/physfs.log"
fi

# SConstruct already has the flags for the ports. Without these files, it would find the libraries of this computer.
for NAME in sdl2 SDL2_image SDL2_mixer; do
	printf 'Name: %s\nDescription: port of Emscripten\nVersion: 2\n' "$NAME" > "$OUT/pkgconfig/$NAME.pc"
done

WRAPPER=""
command -v ccache > /dev/null && WRAPPER="ccache "
build() {
	env PKG_CONFIG_LIBDIR="$OUT/pkgconfig" PKG_CONFIG_PATH= CPPFLAGS="-I$PREFIX/include" \
		CXXFLAGS="$FLAGS" LDFLAGS="-L$PREFIX/lib $LINK" \
		scons -C "$ROOT" -j$(($(nproc) / 2)) host_platform=emscripten use_udp=1 use_tracker=0 screenshot=none sharepath= \
		debug="$DEBUG" memdebug=0 builddir="build-web/$TYPE-d$1" CXX="${WRAPPER}em++" "d$1x=1" "d$((3 - $1))x=0" \
		> "$OUT/$TYPE-d$1.log" 2>&1 || { echo "Descent $1 failed, see $OUT/$TYPE-d$1.log" >&2; return 1; }
	cp "$OUT/$TYPE-d$1/d$1x-rebirth/d$1x-rebirth".{js,wasm} "$DIST/"
}
build 1 & FIRST=$!
build 2 & SECOND=$!
RESULT=0
wait $FIRST || RESULT=1
wait $SECOND || RESULT=1
[ $RESULT = 0 ] || exit 1
fi

node "$ROOT/web/pack.mjs" "$DIST"

# The hashes in the addresses make the browser load a file again only if it has changed.
hash() { cat "$@" | sha256sum | cut -c1-12; }
megabytes() { cat "$@" | gzip -c | wc -c | awk '{ printf "%.0f", $1 / 1000000 + 0.5 }'; }
cp "$ROOT"/web/{index.html,page.js,saves.js,touch.js} "$ROOT/COPYING.txt" "$DIST/"
cp "$ROOT/d2x-rebirth/d2x-rebirth.png" "$DIST/icon.png"
for N in 1 2; do
	sed -i -e "s/@PACK${N}_HASH@/$(hash "$DIST/d$N.pack")/" \
		-e "s/@GAME${N}_HASH@/$(hash "$DIST/d${N}x-rebirth".{js,wasm})/" \
		-e "s/@SIZE$N@/$(megabytes "$DIST/d$N.pack" "$DIST/d${N}x-rebirth".{js,wasm})/" "$DIST/index.html" "$DIST/page.js"
done
sed -i "s/@PAGE_HASH@/$(hash "$DIST"/{page,saves,touch}.js)/" "$DIST/index.html"
echo "Done, see $DIST"
