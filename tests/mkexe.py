"""Test-only linker: turns one clang COFF object (64-bit or 32-bit) into a Windows program. usage: mkexe.py in.obj out.exe console|gui|dll [base address]"""
import re, struct, sys

obj = open(sys.argv[1], "rb").read()
machine, nsec, _, symptr, nsym, opt, _ = struct.unpack_from("<HHIIIHH", obj)
X86 = machine == 0x14C
P, W = ("<I", 4) if X86 else ("<Q", 8)  # a pointer
BASE, FILE_ALIGN, PAGE = int(sys.argv[4], 0) if len(sys.argv) > 4 else 0x400000 if X86 else 0x140000000, 0x200, 0x1000
DLL = sys.argv[3] == "dll"
align = lambda n, a: (n + a - 1) // a * a
strtab = symptr + nsym * 18
cstr = lambda off: obj[off:obj.index(b"\0", off)].decode()

secs = []
for i in range(nsec):
    name, _, _, size, raw, relptr, _, nrel, _, flags = struct.unpack_from("<8sIIIIIIHHI", obj, 20 + opt + i * 40)
    name = name.rstrip(b"\0").decode()
    keep = not flags & 0x02000A00 and size  # skip info, removed and discardable sections
    secs.append(dict(name=name, data=bytearray(size if flags & 0x80 else obj[raw:raw + size]), rel=(relptr, nrel), flags=flags, keep=keep))

syms, i = [], 0
while i < nsym:
    e = symptr + i * 18
    zero, off = struct.unpack_from("<II", obj, e)
    name = cstr(strtab + off) if zero == 0 else obj[e:e + 8].rstrip(b"\0").decode()
    value, sec, _, _, aux = struct.unpack_from("<IhHBB", obj, e + 8)
    syms += [(name, value, sec)] * (1 + aux)
    i += 1 + aux

imports = sorted({n[6:] if n.startswith("__imp_") else n for n, v, s in syms if s == 0 and v == 0 and n != "__ImageBase"})
def plain(n):  # 32-bit objects write _name for C functions and _Name@bytes for Windows functions
    return re.sub(r"@\d+$", "", n[1:]) if X86 else n
LIBS = {"WS2_32.dll": r"(WSA|__WSA|socket|closesocket|bind|listen|accept|connect|getsockname|getpeername|send|recv|sendto|recvfrom|shutdown|ioctlsocket|setsockopt|getsockopt|select|htons|htonl|ntohl|inet_addr|inet_ntoa|gethostname|getaddrinfo|freeaddrinfo)\b", "gdiplus.dll": r"Gdip", "SHLWAPI.dll": r"Path", "WINTRUST.dll": r"WinVerify", "bcrypt.dll": r"BCrypt", "CRYPT32.dll": r"Cert", "ADVAPI32.dll": r"Reg|OpenProcessToken|LookupPriv|AdjustToken|SetFileSec|GetUserName|OpenSCManager|CloseServiceHandle|StartServiceCtrl|ConvertStringSid|CreateProcessAsUser|DeregisterEventSource|ReportEvent", "GDI32.dll": r"GetObject|SelectObject|DeleteObject|CreateFont|CreateSolid|SetBk|SetText|CreateCompatible|CreateBitmap|GdiAlpha|BitBlt|GetStockObject|TextOut|GetPixel|SetPixel|DeleteDC|GetDeviceCaps|CreateDIB|Rectangle|CreatePen",
        "SHELL32.dll": r"SH(Get|Browse|File|Create)|Shell|CommandLineTo", "ole32.dll": r"Co(Init|Uninit|Task|Create)|Ole|CLSID|StringFrom|SysAlloc|SysFree|SysString", "COMCTL32.dll": r"ImageList|InitCommon|SetWindowSubclass|RemoveWindowSubclass|DefSubclass",
        "USER32.dll": r"(MessageBox|wsprintf|wvsprintf|Char|CreateWindow|CreateDialog|Dialog|EndDialog|RegisterClass|DefWindow|DestroyWindow|ShowWindow|UpdateWindow|GetMessage|PeekMessage|TranslateMessage|DispatchMessage|PostMessage|PostQuit|SendMessage|SetWindow|GetWindow|FindWindow|GetDlg|SetDlg|GetClient|MoveWindow|EnableWindow|IsWindow|SetFocus|GetFocus|BeginPaint|EndPaint|InvalidateRect|FillRect|DrawText|GetDC|ReleaseDC|SetTimer|KillTimer|LoadImage|LoadIcon|LoadCursor|DestroyIcon|GetSys|CheckDlg|IsDlg|CallWindow|ScreenTo|ClientTo|SystemParam|GetParent|SetParent|MapWindow|SendDlg|IsDialog|AppendMenu|CreatePopup|EnableMenu|ExitWindows|SetCursor|GetProp|SetProp|RemoveProp|SetClass|GetClass|DrawFocus|GetKeyState|SetScroll|GetScroll|CreateMenu|SetMenu|GetMenu|GetSubMenu|CheckMenu|DeleteMenu|CreateAccel|TranslateAccel|DestroyAccel|GetComboBoxInfo)"}
def dll(n):
    n = plain(n)
    if n.startswith("own"):
        return "own.dll"
    for d, pattern in LIBS.items():
        if re.match(pattern, n) and not n.startswith(("GetSystemTime", "GetSystemInfo", "GetSystemDirectory", "GetWindowsDirectory")):
            return d
    return "ucrtbase.dll" if n[0] == "_" or n[0].islower() and not n.startswith("lstr") else "KERNEL32.dll"
groups = {d: [n for n in imports if dll(n) == d] for d in sorted({dll(n) for n in imports})}

va = PAGE
for s in secs:
    if s["keep"]:
        s["va"] = va
        va += align(len(s["data"]), PAGE)

# import section: descriptors, address tables, names
idata, iat = bytearray(20 * (len(groups) + 1)), {}
for k, (d, names) in enumerate(groups.items()):
    table = len(idata)
    idata += bytes(W * (len(names) + 1))
    for j, n in enumerate(names):
        idata += b"\0" * (len(idata) % 2)
        struct.pack_into(P, idata, table + W * j, va + len(idata))
        iat["__imp_" + n] = va + table + W * j
        idata += b"\0\0" + plain(n).encode() + b"\0"
    struct.pack_into("<IIIII", idata, 20 * k, 0, 0, 0, va + len(idata), va + table)
    idata += d.encode() + b"\0"
jumps, fixups = {}, []  # functions called without dllimport go through "jmp [address table]"
for n in imports:
    jumps[n] = va + len(idata)
    if X86:
        fixups.append(jumps[n] + 2)
    idata += b"\xFF\x25" + (struct.pack("<I", BASE + iat["__imp_" + n]) if X86 else struct.pack("<i", iat["__imp_" + n] - (jumps[n] + 6)))

def address(sym):
    name, value, sec = sym
    if name == "__ImageBase":
        return 0
    if sec > 0:
        return secs[sec - 1]["va"] + value
    return iat[name] if name in iat else jumps[name] if name in jumps else sys.exit("undefined symbol: " + name)

for s in secs:
    if not s["keep"]:
        continue
    for r in range(s["rel"][1]):
        at, symi, kind = struct.unpack_from("<IIH", obj, s["rel"][0] + r * 10)
        d = s["data"]
        old, = struct.unpack_from("<i", d, at)
        if X86:
            kind = {6: 100, 7: 3, 11: 11, 20: 4}.get(kind, kind + 200)
        if kind == 100:
            if syms[symi][0] == "__tls_array":  # the place of the thread's table in its block
                struct.pack_into("<I", d, at, 0x2C + old)
                continue
            struct.pack_into("<I", d, at, (BASE + address(syms[symi]) + old) & 0xFFFFFFFF)
            fixups.append(s["va"] + at)
        elif kind == 1:
            old, = struct.unpack_from("<q", d, at)
            struct.pack_into("<Q", d, at, BASE + address(syms[symi]) + old)
            fixups.append(s["va"] + at)
        elif kind == 3:
            struct.pack_into("<I", d, at, address(syms[symi]) + old)
        elif 4 <= kind <= 9:
            struct.pack_into("<i", d, at, address(syms[symi]) + old - (s["va"] + at + kind))
        elif kind == 11:
            struct.pack_into("<i", d, at, syms[symi][1] + old)
        else:
            sys.exit(f"relocation type {kind} not supported")

out = [(s["name"], s["va"], s["data"], s["flags"] & 0xE0000060) for s in secs if s["keep"]]
dirs = [(0, 0)] * 16
if imports:
    dirs[1] = (va, len(idata))
    out.append((".idata", va, idata, 0xE0000060))
    va += align(len(idata), PAGE)
tls = [s for s in secs if s["keep"] and s["name"].startswith(".tls$")]
if tls:
    start, index = BASE + tls[0]["va"], BASE + address(next(s for s in syms if s[0] == "_" * X86 + "_tls_index"))
    data = struct.pack("<IIIIII" if X86 else "<QQQQII", start, start + len(tls[0]["data"]), index, 0, 0, 0)
    dirs[9] = (va, len(data))
    fixups += [va, va + W, va + 2 * W]
    out.append((".tlsdir", va, data, 0x40000040))
    va += PAGE

def section(name, data, directory):
    global va
    dirs[directory] = (va, len(data))
    out.append((name, va, data, 0x40000040))
    va += align(len(data), PAGE)

resources = [s for s in secs if s["keep"] and s["name"] == ".rsrc"]
if resources:
    dirs[2] = (resources[0]["va"], len(resources[0]["data"]))
functions = b"".join(sorted((bytes(s["data"][i:i + 12]) for s in secs if s["keep"] and s["name"] == ".pdata" for i in range(0, len(s["data"]), 12)), key=lambda e: struct.unpack("<I", e[:4])))
if functions:
    section(".pdata2", functions, 3)
if DLL:
    symbols = sorted(re.findall(rb"/EXPORT:(\w+)", obj))
    names = [x[1:] if X86 else x for x in symbols]
    n, text = len(names), va + 40 + 10 * len(names)
    offsets = [text + sum(len(x) + 1 for x in names[:i]) for i in range(n + 1)]
    data = struct.pack("<IIIIIIIIII", 0, 0, 0, offsets[n], 1, n, n, va + 40, va + 40 + 4 * n, va + 40 + 8 * n)
    data += b"".join(struct.pack("<I", address(next(s for s in syms if s[0] == x.decode()))) for x in symbols)
    data += b"".join(struct.pack("<I", o) for o in offsets[:n]) + b"".join(struct.pack("<H", i) for i in range(n))
    section(".edata", data + b"".join(x + b"\0" for x in names) + b"own.dll\0", 0)
    data = b""
    for page in sorted({f // PAGE for f in fixups}):
        items = [(0x3000 if X86 else 0xA000) | f % PAGE for f in fixups if f // PAGE == page]
        items += [0] * (len(items) % 2)
        data += struct.pack("<II", page * PAGE, 8 + 2 * len(items)) + struct.pack(f"<{len(items)}H", *items)
    section(".reloc", data or struct.pack("<II", 0, 8), 5)

entry = address(next(s for s in syms if s[0] in (("_start", "_start@12") if X86 else ("start",))))
subsystem = 2 if sys.argv[3] == "gui" else 3
head = bytearray(b"MZ".ljust(60, b"\0") + struct.pack("<I", 64) + b"PE\0\0")
head += struct.pack("<HHIIIHH", machine, len(out), 0, 0, 0, 224 if X86 else 240, (0x2022 if DLL else 0x22) | (0x100 if X86 else 0))
head += struct.pack("<HBBIIIIIIIIIHHHHHHIIIIHHIIIIII" if X86 else "<HBBIIIIIQIIHHHHHHIIIIHHQQQQII", 0x10B if X86 else 0x20B, 0, 0, 0, 0, 0, entry, PAGE, *([0] if X86 else []), BASE, PAGE, FILE_ALIGN, 6, 0, 0, 0, 6, 0, 0,
                    va, PAGE, 0, subsystem, 0, 1 << 20, PAGE, 1 << 20, PAGE, 0, 16)
head += b"".join(struct.pack("<II", *d) for d in dirs)
raw, body = align(len(head) + 40 * len(out), FILE_ALIGN), b""
struct.pack_into("<I", head, 64 + 24 + 60, raw)
for name, a, data, flags in out:
    size = align(len(data), FILE_ALIGN)
    head += struct.pack("<8sIIIIIIHHI", name.encode()[:8], len(data), a, size, raw + len(body), 0, 0, 0, 0, flags)
    body += bytes(data).ljust(size, b"\0")
open(sys.argv[2], "wb").write(bytes(head).ljust(raw, b"\0") + body)
