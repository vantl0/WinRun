#!/bin/bash
# Makes WinRun.pkg, the installer: it puts WinRun.app into /Applications. Needs what build.sh needs.
set -euo pipefail
cd "$(dirname "$0")"
./build.sh
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/root"; cp -R WinRun.app "$tmp/root/"
version="$(plutil -extract CFBundleShortVersionString raw WinRun.app/Contents/Info.plist)"
pkgbuild --analyze --root "$tmp/root" "$tmp/parts.plist" >/dev/null
plutil -replace 0.BundleIsRelocatable -bool NO "$tmp/parts.plist" # or Installer updates any other copy it finds instead
pkgbuild --root "$tmp/root" --component-plist "$tmp/parts.plist" --install-location /Applications --identifier local.winrun --version "$version" "$tmp/app.pkg" >/dev/null
# Only x86_64 is named, so that on Apple silicon Installer asks for Rosetta.
echo '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>os</key><array><string>26.0</string></array><key>arch</key><array><string>x86_64</string></array></dict></plist>' >"$tmp/needs.plist"
productbuild --product "$tmp/needs.plist" --package "$tmp/app.pkg" "$tmp/whole.pkg" >/dev/null
# A package's list of files names the account that built it, so it is packed again without the owners.
rm -f WinRun.pkg; out="$PWD/WinRun.pkg"; mkdir "$tmp/again"; cd "$tmp/again"; xar -xf "$tmp/whole.pkg"
xar --compression none --prop-exclude user --prop-exclude group --prop-exclude uid --prop-exclude gid -cf "$out" *
cd - >/dev/null
if xar --dump-toc=- -f WinRun.pkg | grep -q -F -e "<user>" -e "$HOME"; then echo "WinRun.pkg still names an account" >&2; rm WinRun.pkg; exit 1; fi
echo "Made $PWD/WinRun.pkg"
