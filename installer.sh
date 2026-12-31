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
productbuild --product "$tmp/needs.plist" --package "$tmp/app.pkg" WinRun.pkg >/dev/null
echo "Made $PWD/WinRun.pkg"
