#!/bin/bash
# Builds WinRun.app in this folder. Needs Apple's command line tools (xcode-select --install) and Blood (github.com/anomalyco/blood).
set -euo pipefail
cd "$(dirname "$0")"
export MACOSX_DEPLOYMENT_TARGET=26.0 # the oldest macOS it was tried on; installer.sh asks for the same
rm -rf WinRun.app
osacompile -o WinRun.app WinRun.applescript
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
files="kernel32 crt seh registry shell window dialog controls draw bars small picker tree listview share net certs system fiber gdiplus com absent media sheet pipe"
lib=WinRun.app/Contents/Resources/libwinnet.dylib # the part written in Blood (winnet/). It needs macOS 15
root="$PWD"; (cd winnet && "${BLOOD:-$HOME/.blood/bin/blood}" build . --emit cdylib --target macos-x64 --emit-header "$tmp/winnet.h" -o "$root/$lib" --offline) >"$tmp/blood.log" 2>&1 || { cat "$tmp/blood.log"; exit 1; }
python3 src/signatures.py $(printf 'src/%s.c ' $files) >"$tmp/signatures.h"
jobs=()
for f in engine.c bits32.c $(printf '%s.c ' $files) mac.m; do
  clang -arch x86_64 -O1 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-empty-body -Wno-deprecated-declarations -Wno-misleading-indentation $([[ $f == *.m ]] && echo -fobjc-arc) -I "$tmp" -c "src/$f" -o "$tmp/$f.o" & jobs+=($!)
done
for j in "${jobs[@]}"; do wait "$j"; done
# The engine itself sits just below 2 GB, where 32-bit programs can still see its data, and keeps two ranges free where many Windows programs must load (see "reserve" in engine.c).
clang -arch x86_64 -framework AppKit -framework QuartzCore -framework PDFKit -framework CoreServices -framework Security -framework UniformTypeIdentifiers \
  -Wl,-no_pie,-image_base,0x7E000000,-pagezero_size,0x10000,-segaddr,WINLOW,0x400000,-segaddr,WINMAIN,0x140000000,-segaddr,WINDLLS,0x20000 "$tmp"/*.o "$lib" -Wl,-rpath,@executable_path -o WinRun.app/Contents/Resources/engine
cp run.sh winnet/LICENSE-Blood.txt WinRun.app/Contents/Resources/
plist=WinRun.app/Contents/Info.plist
plutil -replace CFBundleIdentifier -string local.winrun $plist
plutil -replace CFBundleShortVersionString -string 0.1.0 $plist
plutil -replace CFBundleVersion -string 0.1.0 $plist
plutil -replace LSMinimumSystemVersion -string $MACOSX_DEPLOYMENT_TARGET $plist
plutil -remove LSMinimumSystemVersionByArchitecture $plist 2>/dev/null || true
plutil -replace CFBundleDocumentTypes -json '[{"CFBundleTypeName":"Windows program","CFBundleTypeRole":"Viewer","LSHandlerRank":"Alternate","CFBundleTypeExtensions":["exe"]}]' $plist
# Editing the bundle breaks osacompile's signature.
codesign --force --sign - "$lib"
codesign --force --sign - WinRun.app/Contents/Resources/engine WinRun.app
echo "Built $PWD/WinRun.app"
