"""Lists the arguments of every Windows function we have, so that 32-bit programs can call the same code. usage: signatures.py files... > signatures.h"""
import re, subprocess, sys

ASSEMBLY = {"crt_setjmp", "crt_longjmp", "RtlCaptureContext_", "RtlRestoreContext_"}  # written for 64-bit programs only

def kind(arg):
    arg = re.sub(r"\b(volatile|struct)\b|__attribute__\(\(\w+\)\)", "", arg).strip()
    if arg in ("void", ""):
        return ""
    if arg == "...":
        return "x"
    if "(" in arg:
        return "i"  # a function
    t = re.sub(r"\bconst\b", "", re.sub(r"\w+$", "", arg) if re.search(r"[\w)*]\W*\w+$", arg) else arg)
    t = re.sub(r"\s+", "", t)
    simple = {"H": "h", "i64": "l", "double": "d", "float": "f"}
    if t in simple:
        return simple[t]
    if not re.match(r"const\b.*\*\s*\w*$|H const", arg) and (t == "H*" or (t.endswith("**") and not t.startswith("Lock")) or (crt and t == "u64*")):
        return "P"
    return "i"

def split(args):
    depth, out = 0, [""]
    for c in args:
        depth += (c == "(") - (c == ")")
        if c == "," and not depth:
            out.append("")
        else:
            out[-1] += c
    return out

print("static const struct { const char *impl, *sig; } signatures[] = {")
known, used = set(), {}
for path in sys.argv[1:]:
    crt = path.endswith("crt.c")
    text = subprocess.run(["clang", "-arch", "x86_64", "-E", "-P", "-DSIGNATURES", path], capture_output=True, text=True, check=True).stdout
    text = re.sub(r"__attribute__\(\(ms_abi\)\)", "WIN", text)
    for m in re.finditer(r"([\w ]*[\w ][ *]*)\bWIN (\w+)\(", text):
        end, depth = m.end(), 1
        while depth:
            depth += {"(": 1, ")": -1}.get(text[end], 0)
            end += 1
        if text[end:end + 40].lstrip()[:1] != "{" or m[2] in known or m[2] in ASSEMBLY:
            continue
        known.add(m[2])
        result = "D" if re.search(r"\bdouble\s*$", m[1]) else "F" if re.search(r"\bfloat\s*$", m[1]) else "i"
        print(f'  {{"{m[2]}", "{result}{"".join(kind(a) for a in split(text[m.end():end - 1]))}"}},')
    for name, impl in re.findall(r'\{"([^"]+)"(?: "\w+")*, \(void \*\)\s*(\w+),', text):
        used[impl] = name
print("};")
unknown = sorted(n for i, n in used.items() if i not in known and i not in ASSEMBLY)
if unknown:
    sys.exit("no signature for: " + " ".join(unknown))
