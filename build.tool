#!/bin/bash
# Build BrcmSmartPatch.kext with Xcode or the Command Line Tools.
# Usage: double-click build.tool, or
#        ./build.tool           build into build/BrcmSmartPatch.kext
#        ./build.tool clean     remove build/
set -euo pipefail
cd "$(cd "$(dirname "$0")" && pwd)"

NAME=BrcmSmartPatch
BUILD=build
KEXT="$BUILD/$NAME.kext"
LOG="$BUILD/build.log"

if [ -t 1 ]; then B=$'\033[1m'; G=$'\033[32m'; R=$'\033[31m'; N=$'\033[0m'; else B=; G=; R=; N=; fi
step() { printf '%s==>%s %s\n' "$B" "$N" "$1"; }
fail() { printf '%sBuild failed:%s %s\n' "$R" "$N" "$1"; [ -s "$LOG" ] && cat "$LOG"; exit 1; }

if [ "${1:-}" = "clean" ]; then rm -rf "$BUILD"; echo "Cleaned."; exit 0; fi

SDK="$(xcrun --sdk macosx --show-sdk-path 2>/dev/null)" || fail "Xcode or Command Line Tools not found (xcode-select --install)"
KH="$SDK/System/Library/Frameworks/Kernel.framework/Headers"
[ -d "$KH" ] || fail "Kernel.framework headers not found in $SDK"

PLIST_VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' Info.plist)"
KMOD_VERSION="$(sed -n 's/.*KMOD_EXPLICIT_DECL([^,]*, *"\([^"]*\)".*/\1/p' src/kext_info.c)"
[ "$PLIST_VERSION" = "$KMOD_VERSION" ] || fail "version mismatch: Info.plist $PLIST_VERSION, kext_info.c $KMOD_VERSION"

rm -rf "$BUILD" && mkdir -p "$KEXT/Contents/MacOS"
: > "$LOG"

ARCH="-arch x86_64 -mmacosx-version-min=10.15 -isysroot $SDK"
CFLAGS="$ARCH -I$KH -mkernel -nostdinc -fno-builtin -fno-common -fno-stack-protector \
 -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -O2 -Wall \
 -Wno-inconsistent-missing-override -Wno-deprecated-declarations"

echo "${B}$NAME $PLIST_VERSION${N}  (SDK $(xcrun --sdk macosx --show-sdk-version))"

step "Compiling kext_info.c"
xcrun clang $CFLAGS -c src/kext_info.c -o "$BUILD/kext_info.o" 2>>"$LOG" || fail "kext_info.c"

step "Compiling BrcmSmartPatch.cpp (firmware table, takes a moment)"
xcrun clang++ $CFLAGS -fapple-kext -std=gnu++17 -fno-rtti -fno-exceptions -nostdinc++ \
    -c src/BrcmSmartPatch.cpp -o "$BUILD/$NAME.o" 2>>"$LOG" || fail "BrcmSmartPatch.cpp"

step "Linking"
# The SDK's libkmod.a is built for the SDK's macOS version; ld warns about it
# when the kext targets an older macOS. That warning is expected and filtered.
xcrun clang++ $ARCH -nostdlib -Xlinker -kext -Xlinker -export_dynamic \
    "$BUILD/kext_info.o" "$BUILD/$NAME.o" -lkmodc++ -lkmod -lcc_kext \
    -o "$KEXT/Contents/MacOS/$NAME" 2>"$BUILD/ld.log" || { cat "$BUILD/ld.log" >>"$LOG"; fail "link"; }
grep -v "was built for newer 'macOS' version" "$BUILD/ld.log" >>"$LOG" || true

step "Creating bundle"
cp Info.plist "$KEXT/Contents/Info.plist"

step "Checking"
plutil -lint -s "$KEXT/Contents/Info.plist" || fail "Info.plist is not valid"
[ "$(lipo -archs "$KEXT/Contents/MacOS/$NAME")" = "x86_64" ] || fail "binary is not x86_64"
DEVICES="$(/usr/libexec/PlistBuddy -c 'Print :IOKitPersonalities' Info.plist | grep -c 'idProduct = ')"
SIZE="$(du -h "$KEXT/Contents/MacOS/$NAME" | cut -f1)"

if [ -s "$LOG" ]; then
    printf '\n%sWarnings:%s\n' "$B" "$N"; cat "$LOG"
fi
rm -f "$BUILD"/*.o "$BUILD/ld.log"
[ -s "$LOG" ] || rm -f "$LOG"

printf '\n%sBuilt%s %s  (%s, %s devices)\n' "$G" "$N" "$KEXT" "$SIZE" "$DEVICES"
open ./build