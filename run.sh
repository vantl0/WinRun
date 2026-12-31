#!/bin/bash
# Opens one Windows .exe with the engine. Called by WinRun.app, which shows stderr in an alert.
set -euo pipefail
engine="$(cd "$(dirname "$0")" && pwd)/engine"
file="${1:?usage: run.sh /absolute/path/to/program.exe}"

if [ "$(uname -m)" = arm64 ] && ! arch -x86_64 /usr/bin/true 2>/dev/null; then
  echo "Rosetta is missing. In Terminal, run: softwareupdate --install-rosetta" >&2; exit 1
fi
kind="$("$engine" --check "$file" | tail -1)"

# Many programs look for their data files in the current folder.
cd "$(dirname "$file")"
if [ "$kind" = gui ]; then
  # Output must not go to the app, which would wait until the program quits.
  WINRUN_ALERT=1 "$engine" "$file" >/dev/null 2>&1 </dev/null &
else
  tmp="$(mktemp -d)"
  {
    echo '#!/bin/bash'
    printf 'rm -rf %q\ncd %q\nclear\n%q %q\n' "$tmp" "$PWD" "$engine" "$file"
    echo 'printf "\n[Program finished with code %s]\n" "$?"'
  } >"$tmp/WinRun.command"
  chmod +x "$tmp/WinRun.command"
  open -a Terminal "$tmp/WinRun.command"
fi
