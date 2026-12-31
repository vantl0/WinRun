#!/bin/bash
# Builds WinRun.app, then runs our own Windows test programs and damaged files through it. Takes a few seconds.
set -euo pipefail
cd "$(dirname "$0")"
root="$PWD"
t="$(cd "$(mktemp -d)" && pwd -P)"; trap 'rm -rf "$t"' EXIT
dir="$t/it's a test"; mkdir -p "$dir/32"
export WINRUN_HOME="$t/home" # drive C: and the registry of the tests
fail() { echo "FAILED: $1"; exit 1; }

compile() { # compile SOURCE OUTPUT KIND [ADDRESS] : an output in 32/ becomes a 32-bit program
  local cpu=x86_64 src="tests/$1.c" more=; [[ $2 != 32/* ]] || cpu=i686; [[ -f $src ]] || { src="tests/$1.cpp"; more="-fexceptions -fcxx-exceptions"; }
  clang --target=$cpu-pc-windows-msvc -O1 -ffreestanding -fno-builtin -fasynchronous-unwind-tables $more -Wall -Wno-unused-function -c "$src" -o "$t/${2/\//-}.obj"
  python3 tests/mkexe.py "$t/${2/\//-}.obj" "$dir/$2" "${@:3}"
}
compile_eh4() { # clang writes _except_handler3 only: the newer tables come from renaming it in its middle form
  clang --target=i686-pc-windows-msvc -O1 -ffreestanding -fno-builtin -S -emit-llvm -Wall -Wno-unused-function tests/eh4.c -o "$t/eh4.ll"
  sed -e '/^declare.*_except_handler3/d' -e 's/_except_handler3/_except_handler4/g' "$t/eh4.ll" > "$t/eh4b.ll"
  clang --target=i686-pc-windows-msvc -O1 -Wno-override-module -c "$t/eh4b.ll" -o "$t/eh4.obj"; python3 tests/mkexe.py "$t/eh4.obj" "$dir/32/eh4.exe" console
}
./build.sh >"$t/build.log" 2>&1 & jobs=($!)
compile_eh4 & jobs+=($!)
for p in hello child missing crt seh threads files system stdio console registry; do compile $p $p.exe console & jobs+=($!); done
compile box box.exe gui & jobs+=($!)
compile gui gui.exe gui & jobs+=($!)
compile gui 32/gui.exe gui & jobs+=($!)
compile bars bars.exe gui & jobs+=($!)
compile bars 32/bars.exe gui & jobs+=($!)
compile picker picker.exe gui & jobs+=($!)
compile fibers fibers.exe console & jobs+=($!)
compile fibers 32/fibers.exe console & jobs+=($!)
compile fibers fibers.exe console & jobs+=($!)
compile fibers 32/fibers.exe console & jobs+=($!)
compile sysinfo sysinfo.exe console & jobs+=($!)
compile sysinfo 32/sysinfo.exe console & jobs+=($!)
compile certs certs.exe console & jobs+=($!)
compile certs 32/certs.exe console & jobs+=($!)
compile net net.exe console & jobs+=($!)
compile net 32/net.exe console & jobs+=($!)
compile extras extras.exe console & jobs+=($!)
compile extras 32/extras.exe console & jobs+=($!)
compile common common.exe console & jobs+=($!)
compile common 32/common.exe console & jobs+=($!)
compile sheet sheet.exe console & jobs+=($!)
compile sheet 32/sheet.exe console & jobs+=($!)
compile pipes pipes.exe console & jobs+=($!)
compile pipes 32/pipes.exe console & jobs+=($!)
compile runtime runtime.exe console & jobs+=($!)
compile runtime 32/runtime.exe console & jobs+=($!)
compile console 32/console.exe console & jobs+=($!)
compile gdiplus gdiplus.exe console & jobs+=($!)
compile gdiplus 32/gdiplus.exe console & jobs+=($!)
compile panels panels.exe gui & jobs+=($!)
compile panels 32/panels.exe gui & jobs+=($!)
compile picker 32/picker.exe gui & jobs+=($!)
compile hello low.exe console 0x400000 & jobs+=($!)
compile own own.dll dll 0x180000000 & jobs+=($!)
for p in hello child missing crt seh32 threads files system stdio registry; do compile $p 32/$p.exe console & jobs+=($!); done
compile own 32/own.dll dll 0x10000000 & jobs+=($!)
compile hello 32/high.exe console 0x50000000 & jobs+=($!)
compile together together.exe console & jobs+=($!)
compile cxx cxx.exe console & jobs+=($!)
compile cxx 32/cxx.exe console & jobs+=($!)
for j in "${jobs[@]}"; do wait "$j" || { cat "$t/build.log"; fail "building"; }; done
codesign --verify --strict WinRun.app
engine="$root/WinRun.app/Contents/Resources/engine"; run="$root/WinRun.app/Contents/Resources/run.sh"
cd "$dir"
# for certs.exe: a certificate that signs itself, made now and its key thrown away, and one that the Mac trusts
openssl req -x509 -newkey rsa:2048 -nodes -keyout /dev/null -subj "/CN=winrun test" -days 30 -outform der -out self.der 2>/dev/null
security find-certificate -c "ISRG Root X1" -p /System/Library/Keychains/SystemRootCertificates.keychain | openssl x509 -outform der -out root.der
cp self.der root.der 32/
# for sysinfo.exe: a Mac font under a name that no Mac has
python3 -c 'd = open("/System/Library/Fonts/Supplemental/Courier New.ttf", "rb").read(); open("font.ttf", "wb").write(d.replace("Courier".encode("utf-16-be"), "Xourier".encode("utf-16-be")).replace(b"Courier", b"Xourier"))'
cp font.ttf 32/

expect() { # expect CODE TEXT COMMAND... : stops a command that takes longer than 30 seconds
  local code=0 want=$1 text=$2 out; shift 2
  out="$(perl -e 'alarm 30; exec @ARGV' "$@" 2>&1)" || code=$?
  [ "$code" = "$want" ] && [[ "$out" == *"$text"* ]] || fail "$* gave code $code: $out"
}
# Exit codes are the last 8 bits of the Windows code: 5 is 0xC0000005, a crash.
job() { "$@" & jobs+=($!); }
in32() { cd "$dir/32"; expect "$@"; } # both sizes write the same files, so they get a folder each
for i in 1 2 3 4 5 6 7 8; do WINRUN_HOME="$t/fresh" expect 0 '' "$engine" together.exe & pids[i]=$!; done # the registry is written once, while the others wait
for p in "${pids[@]}"; do wait "$p" || exit 1; done
jobs=()
job expect 7 'hello.exe" one "two words" "q\"uote" end\' "$engine" hello.exe one "two words" 'q"uote' 'end\'
job expect 7 'child ok' "$engine" low.exe
job expect 125 'KERNEL32.dll!NotARealFunction' "$engine" missing.exe
job expect 0 gui "$engine" --check box.exe
job expect 0 $'crt ok\nsecond registered runs first\natexit ran' "$engine" crt.exe
job expect 5 $'seh ok\nlast filter saw it' "$engine" seh.exe
job expect 0 'cxx ok' "$engine" cxx.exe
job expect 0 'threads ok' "$engine" threads.exe
job expect 0 'files ok' "$engine" files.exe
job expect 0 'system ok' "$engine" system.exe
job expect 0 'stdio ok' "$engine" stdio.exe
job in32 7 'hello.exe" one "two words" "q\"uote" end\' "$engine" hello.exe one "two words" 'q"uote' 'end\'
job in32 7 'child ok' "$engine" high.exe
job in32 125 'KERNEL32.dll!NotARealFunction' "$engine" missing.exe
job in32 0 $'crt ok\nsecond registered runs first\natexit ran' "$engine" crt.exe
job in32 5 $'seh32 ok\nlast filter saw it' "$engine" seh32.exe
job in32 0 'eh4 ok' "$engine" eh4.exe
job in32 0 'cxx ok' "$engine" cxx.exe
for p in threads files system stdio; do job in32 0 "$p ok" "$engine" $p.exe; done
job expect 0 'registry ok' "$engine" registry.exe
job expect 0 'fibers ok' "$engine" fibers.exe
job in32 0 'fibers ok' "$engine" fibers.exe
job expect 0 'gdiplus ok' "$engine" gdiplus.exe
job in32 0 'gdiplus ok' "$engine" gdiplus.exe
job expect 0 'sysinfo ok' "$engine" sysinfo.exe
job in32 0 'sysinfo ok' "$engine" sysinfo.exe
job expect 0 'certs ok' "$engine" certs.exe
job in32 0 'certs ok' "$engine" certs.exe
job expect 0 'extras ok' "$engine" extras.exe
job expect 0 'common ok' "$engine" common.exe
job expect 0 'pipes ok' "$engine" pipes.exe
cp "$root/tests/sheet.robot" .; job expect 0 'sheet ok' env WINRUN_ROBOT="$dir/sheet.robot" "$engine" sheet.exe
job in32 0 'extras ok' "$engine" extras.exe
job in32 0 'common ok' "$engine" common.exe
job in32 0 'pipes ok' "$engine" pipes.exe
job in32 0 'sheet ok' env WINRUN_ROBOT="$dir/sheet.robot" "$engine" sheet.exe
job expect 0 'runtime ok' env WINRUN_ROBOT="$root/tests/runtime.robot" "$engine" runtime.exe
job in32 0 'runtime ok' env WINRUN_ROBOT="$root/tests/runtime.robot" "$engine" runtime.exe
job expect 0 'net ok' "$engine" net.exe
job in32 0 'net ok' "$engine" net.exe
piped() { printf 'a\r\nb' | "$engine" stdio.exe "$1"; }; quiet() { "$engine" stdio.exe "$1" 2>/dev/null; }; busy() { sleep 1 | "$engine" stdio.exe busy; }
export engine; export -f piped quiet busy
for c in '4 piped binary' '4 piped reopen' '3 piped text' '0 quiet leave' '3 quiet abort' '5 quiet crash' '3 busy'; do
  set -- $c; job expect $1 "$([ $2 = piped ] || echo 'still here')" bash -c "${*:2}"
done
cp "$root/tests/gui.robot" "$root/tests/bars.robot" "$root/tests/picker.robot" "$root/tests/panels.robot" . # it presses the buttons. Nothing shows on the screen
job expect 0 'gui ok' env WINRUN_ROBOT="$dir/gui.robot" "$engine" gui.exe
job in32 0 'gui ok' env WINRUN_ROBOT="$dir/gui.robot" "$engine" gui.exe
job expect 0 'bars ok' env WINRUN_ROBOT="$dir/bars.robot" "$engine" bars.exe
job in32 0 'bars ok' env WINRUN_ROBOT="$dir/bars.robot" "$engine" bars.exe
job expect 0 'picker ok' env WINRUN_ROBOT="$dir/picker.robot" "$engine" picker.exe
job in32 0 'picker ok' env WINRUN_ROBOT="$dir/picker.robot" "$engine" picker.exe
job expect 0 'panels ok' env WINRUN_ROBOT="$dir/panels.robot" "$engine" panels.exe
job in32 0 'panels ok' env WINRUN_ROBOT="$dir/panels.robot" "$engine" panels.exe
job expect 0 '' python3 "$root/tests/console.py" "$engine" console.exe
job expect 0 '' python3 "$root/tests/console.py" "$engine" 32/console.exe
# run.sh with a fake "open" that runs the script it would hand to Terminal
mkdir "$t/bin"; printf '#!/bin/bash\n"$3"\n' >"$t/bin/open"; chmod +x "$t/bin/open"
job expect 0 'finished with code 7' env TERM=xterm PATH="$t/bin:$PATH" "$run" "$dir/hello.exe"
echo text >note.exe; job expect 125 'not a Windows program' "$run" "$dir/note.exe"
for j in "${jobs[@]}"; do wait "$j" || exit 1; done
[ "$(stat -f %Lp "$dir/rtmine")$(stat -f %Lp "$dir/32/rtmine")" = 700700 ] || fail "a folder with a descriptor is open to others"
(in32 0 'registry ok' "$engine" registry.exe) || exit 1 # after the 64-bit one, because it reads what that wrote

# Damaged files must give a message, never crash the loader (code 128 and up).
python3 - child.exe hello.exe seh.exe own.dll 32/hello.exe 32/own.dll <<'PY'
import os, random, shutil, sys
random.seed(1)
for f in sys.argv[1:]:
    good = open(f, "rb").read()
    tables = good.index(b".text") // 512 * 512 + 512
    for i in range(100):
        bad = bytearray(good)
        if i < 25:
            bad = bad[:len(bad) * i // 25]
        else:
            for _ in range(4):
                bad[random.choice([random.randrange(64, 600), random.randrange(len(bad) - 3072, len(bad)), random.randrange(tables, len(bad))])] = random.choice([0, 1, 0x7F, 0xFF, random.randrange(256)])
        folder, name = "bad-" + f.replace("/", "-") + f"-{i}", os.path.basename(f)
        os.mkdir(folder)
        open(f"{folder}/{name}", "wb").write(bad)
        if name == "own.dll":
            shutil.copy(os.path.join(os.path.dirname(f), "system.exe"), f"{folder}/system.exe")
PY
ls -d bad-*/*.exe | xargs -P4 -n1 bash -c '"$0" --check "$1" >/dev/null 2>&1; c=$?; [ $c = 0 ] || [ $c = 125 ] || echo "FAILED: $1 gave code $c"' "$engine" >bad.log
[ ! -s bad.log ] || { cat bad.log; exit 1; }
echo "all checks passed"
