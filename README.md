# WinRun

Runs some Windows programs (`.exe`) on a Mac. It has its own engine: no Wine, no CrossOver, no Windows.

> **WinRun is not a sandbox.** A Windows program opened with it can read and change your files and use the network, like any Mac app. Open only programs you trust.

## Install

1. Download `WinRun.pkg` from [Releases](../../releases).
2. Open it. The package is not signed with an Apple developer certificate, so macOS blocks it the first time. Go to System Settings > Privacy & Security and click **Open Anyway**.
3. On Apple silicon, let the installer add Rosetta if it asks.

Needs macOS 26. Tried on Apple silicon only.

To remove it, move WinRun from Applications to the Trash. What Windows programs installed or saved inside WinRun is in `~/Library/Application Support/WinRun`.

## Use

Right-click a `.exe` and choose Open With > WinRun. Or open WinRun and choose the file.

## What works

Tried and working: Notepad++, SumatraPDF, 7-Zip, ripgrep, fzf. That means their main tasks were tried, not every feature.

Does not work:

- 3D graphics (Direct3D, OpenGL), sound, game controllers
- .NET programs and ARM64 Windows programs
- drivers and anti-cheat, so many games will not start
- printing
- cancelling a network transfer that is under way (`CancelIo` on a socket)

Most programs have not been tried. One that needs something missing stops with a message that names it.

## Build

Needs Apple's command line tools (`xcode-select --install`) and [Blood](https://github.com/anomalyco/blood).

```bash
./build.sh      # makes WinRun.app
./test.sh       # builds, then runs the test programs
./installer.sh  # makes WinRun.pkg
```

The bundled `libwinnet.dylib` contains Blood's runtime; its license is in [winnet/LICENSE-Blood.txt](winnet/LICENSE-Blood.txt).
