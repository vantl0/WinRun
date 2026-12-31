// WinRun engine: loads a Windows .exe (64-bit or 32-bit) and runs it with our own versions of Windows functions.
// Build as x86_64. On Apple silicon, Rosetta runs the result.
// usage: engine [--check] [--cmdline RAW] program.exe [args...]
#include "engine.h"
#include <stdatomic.h>
#include <locale.h>
#include <mach-o/dyld.h>
#include <signal.h>

Module modules[MAX_MODULES]; int module_count;
_Thread_local Thread *self;
char engine_path[PATH_MAX]; u16 *cmdline_w; char *cmdline_a; int alerts;
static int checking, tls_count, exit_fd = -1; int live_threads = 1;
static Thread *threads; static pthread_mutex_t threads_lock = PTHREAD_MUTEX_INITIALIZER, load_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;

void die(const char *fmt, ...) {
  char msg[1024]; va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
  fflush(stdout); restore_console();
  fprintf(stderr, "WinRun: %s\n", msg);
  if (alerts) message_box(msg, "WinRun", 0x10);
  _exit(125);
}
void *need(void *p) { if (!p) die("out of memory"); return p; }

void finish(u32 code) {
  restore_console();
  if (exit_fd >= 0) write(exit_fd, &code, 4); // macOS keeps 8 bits, so a parent engine gets all 32 through a pipe
  _exit(code && !(code & 0xFF) ? 1 : code & 0xFF);
}

// ---------- loader ----------
// Program files are untrusted input: every offset goes through at() or str_at() before use.
static void *at(Module *m, u64 rva, u64 size) { if (rva > m->size || size > m->size - rva) die("damaged file: data outside the program"); return m->base + rva; }
static const char *str_at(Module *m, u64 rva) { const char *s = at(m, rva, 1); if (!memchr(s, 0, m->size - rva)) die("damaged file: unterminated text"); return s; }
static u32 rd32(const void *p) { u32 v; memcpy(&v, p, 4); return v; }
static u16 rd16(const void *p) { u16 v; memcpy(&v, p, 2); return v; }
static u64 rd64(const void *p) { u64 v; memcpy(&v, p, 8); return v; }

Module *module_at(u64 a) { for (int i = 0; i < module_count; i++) if (a >= (u64)modules[i].base && a - (u64)modules[i].base < modules[i].size) return &modules[i]; return NULL; }

void WIN missing(const char *name) { die("this program needs the Windows function %s, which WinRun does not have yet", name); }

// Each missing import gets a small code stub that names itself when called.
static void *stub_for(const char *dll, const char *fn) {
  static u8 *page; static u32 used;
  char *name; asprintf(&name, "%s!%s", dll, fn); need(name); if (is32) return missing32(name);
  if (!page || used + 32 > PAGE) { page = mmap(NULL, PAGE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0); if (page == MAP_FAILED) die("out of memory"); used = 0; }
  u8 *p = page + used; used += 32; u64 a = (u64)name, b = (u64)missing;
  memcpy(p, "\x48\xB9", 2); memcpy(p + 2, &a, 8); memcpy(p + 10, "\x48\xB8", 2); memcpy(p + 12, &b, 8); memcpy(p + 20, "\xFF\xE0", 2); // mov rcx,a; mov rax,b; jmp rax
  return p;
}

static const char *base_name(const char *p) { for (const char *c = p; *c; c++) if (*c == '\\' || *c == '/') p = c + 1; return p; }

static const char *const names[] = {"kernel32", "kernelbase", "ntdll", "user32", "shlwapi", "msvcrt", "ucrtbase", "vcruntime140", "vcruntime140_1", "advapi32", "shell32", "ole32", "oleaut32", "version", "gdi32", "comctl32", "comdlg32", "uxtheme", "dwmapi", "imm32", "msimg32", "dbghelp", "imagehlp", "bcrypt", "crypt32", "wintrust", "wininet", "sensapi", "ws2_32", "wsock32", "psapi", "gdiplus", "urlmon", "uiautomationcore", "winspool.drv", "bcryptprimitives", "shcore", "rpcrt4", "userenv", "mpr", "winmm", NULL};
int builtin_dll(const char *name) {
  const char *b = base_name(name); size_t n = strlen(b);
  if (n > 4 && !strcasecmp(b + n - 4, ".dll")) n -= 4;
  if (!strncasecmp(b, "api-ms-win-", 11) || !strncasecmp(b, "ext-ms-", 7)) return 1;
  for (int i = 0; names[i]; i++) if (n == strlen(names[i]) && !strncasecmp(b, names[i], n)) return i + 1;
  return 0;
}

const Export *find_entry(const char *name, int *is_c) { // is_c: the caller removes the arguments
  const Export *const all[] = {kernel_exports, seh_exports, crt_exports, registry_exports, shell_exports, window_exports, dialog_exports, control_exports, draw_exports, bar_exports, small_exports, picker_exports, tree_exports, listview_exports, share_exports, net_exports, cert_exports, system_exports, fiber_exports, gdiplus_exports, com_exports, absent_exports, media_exports, sheet_exports, pipe_exports};
  for (int t = 0; t < (int)(sizeof all / sizeof *all); t++) for (const Export *e = all[t]; e->name; e++) if (!strcmp(e->name, name)) { *is_c = t == 2; return e; }
  return NULL;
}
void *find_builtin(const char *name) { int c; const Export *e; return is32 ? find32(name) : (e = find_entry(name, &c)) ? e->fn : NULL; }

// Our own DLLs are not files, but programs read the headers behind a module handle. So each handle (0x20000 + 16 * number)
// holds "MZ" and points at one PE header with nothing in it. build.sh reserves the page, so that nothing else can be there.
static void our_headers(void) {
  u8 *p = (u8 *)0x20000;
  u8 *pe = p + 0x800, *opt = pe + 24; *(u32 *)pe = 0x4550; *(u16 *)(pe + 4) = is32 ? 0x14C : 0x8664; *(u16 *)(pe + 20) = is32 ? 0xE0 : 0xF0; *(u16 *)(pe + 22) = is32 ? 0x2102 : 0x2022;
  *(u16 *)opt = is32 ? 0x10B : 0x20B; *(u32 *)(opt + 56) = 0x1000; *(u32 *)(opt + (is32 ? 92 : 108)) = 16; // the size of the image, and 16 empty directories
  for (int i = 1; names[i - 1]; i++) { u8 *m = p + 16 * i; *(u16 *)m = 0x5A4D; *(u32 *)(m + 0x3C) = (u32)(pe - m); }
  mprotect(p, 0x1000, PROT_READ);
}
void *by_number(int dll, u32 n) { // the functions that programs import by number instead of by name
  static const struct { const char *dll; u32 n; const char *name; } known[] = {{"comctl32", 17, "InitCommonControls"}, {"winspool.drv", 203, "GetDefaultPrinterW"}, {"oleaut32", 16, "SafeArrayDestroy"}, {"oleaut32", 19, "SafeArrayGetUBound"}, {"oleaut32", 20, "SafeArrayGetLBound"}, {"oleaut32", 23, "SafeArrayAccessData"}, {"oleaut32", 24, "SafeArrayUnaccessData"}, {"oleaut32", 25, "SafeArrayGetElement"}, {"oleaut32", 26, "SafeArrayPutElement"}, {"oleaut32", 411, "SafeArrayCreateVector"}, {"shlwapi", 219, "QISearch"}, {"shlwapi", 12, "SHCreateMemStream"}, {"uxtheme", 49, "OpenThemeData"}, {"uxtheme", 104, "RefreshImmersiveColorPolicyState"}, {"uxtheme", 132, "ShouldAppsUseDarkMode"}, {"uxtheme", 133, "AllowDarkModeForWindow"}, {"uxtheme", 135, "SetPreferredAppMode"}, {"uxtheme", 136, "FlushMenuThemes"}, {"uxtheme", 137, "IsDarkModeAllowedForWindow"}, {"comctl32", 345, "TaskDialogIndirect"}, {"shell32", 165, "SHCreateDirectory"}, {"comctl32", 381, "LoadIconWithScaleDown"}, {"comctl32", 410, "SetWindowSubclass"}, {"comctl32", 411, "GetWindowSubclass"}, {"comctl32", 412, "RemoveWindowSubclass"}, {"comctl32", 413, "DefSubclassProc"}, {"oleaut32", 2, "SysAllocString"}, {"oleaut32", 3, "SysReAllocString"}, {"oleaut32", 4, "SysAllocStringLen"}, {"oleaut32", 5, "SysReAllocStringLen"}, {"oleaut32", 6, "SysFreeString"}, {"oleaut32", 7, "SysStringLen"}, {"oleaut32", 8, "VariantInit"}, {"oleaut32", 9, "VariantClear"}, {"oleaut32", 10, "VariantCopy"}, {"oleaut32", 149, "SysStringByteLen"}, {"oleaut32", 150, "SysAllocStringByteLen"}, {"ws2_32", 1, "accept"}, {"ws2_32", 2, "bind"}, {"ws2_32", 3, "closesocket"}, {"ws2_32", 4, "connect"}, {"ws2_32", 5, "getpeername"}, {"ws2_32", 6, "getsockname"}, {"ws2_32", 7, "getsockopt"}, {"ws2_32", 8, "htonl"}, {"ws2_32", 9, "htons"}, {"ws2_32", 10, "ioctlsocket"}, {"ws2_32", 11, "inet_addr"}, {"ws2_32", 12, "inet_ntoa"}, {"ws2_32", 13, "listen"}, {"ws2_32", 14, "ntohl"}, {"ws2_32", 15, "ntohs"}, {"ws2_32", 16, "recv"}, {"ws2_32", 17, "recvfrom"}, {"ws2_32", 18, "select"}, {"ws2_32", 19, "send"}, {"ws2_32", 20, "sendto"}, {"ws2_32", 21, "setsockopt"}, {"ws2_32", 22, "shutdown"}, {"ws2_32", 23, "socket"}, {"ws2_32", 57, "gethostname"}, {"ws2_32", 111, "WSAGetLastError"}, {"ws2_32", 112, "WSASetLastError"}, {"ws2_32", 115, "WSAStartup"}, {"ws2_32", 116, "WSACleanup"}, {"ws2_32", 151, "__WSAFDIsSet"}, {"wsock32", 1142, "AcceptEx"}, {"wsock32", 1, "accept"}, {"wsock32", 2, "bind"}, {"wsock32", 3, "closesocket"}, {"wsock32", 4, "connect"}, {"wsock32", 5, "getpeername"}, {"wsock32", 6, "getsockname"}, {"wsock32", 7, "getsockopt"}, {"wsock32", 8, "htonl"}, {"wsock32", 9, "htons"}, {"wsock32", 10, "inet_addr"}, {"wsock32", 11, "inet_ntoa"}, {"wsock32", 12, "ioctlsocket"}, {"wsock32", 13, "listen"}, {"wsock32", 14, "ntohl"}, {"wsock32", 15, "ntohs"}, {"wsock32", 16, "recv"}, {"wsock32", 17, "recvfrom"}, {"wsock32", 18, "select"}, {"wsock32", 19, "send"}, {"wsock32", 20, "sendto"}, {"wsock32", 21, "setsockopt"}, {"wsock32", 22, "shutdown"}, {"wsock32", 23, "socket"}, {"wsock32", 51, "gethostbyaddr"}, {"wsock32", 52, "gethostbyname"}, {"wsock32", 55, "getservbyname"}, {"wsock32", 56, "getservbyport"}, {"wsock32", 57, "gethostname"}, {"wsock32", 111, "WSAGetLastError"}, {"wsock32", 112, "WSASetLastError"}, {"wsock32", 115, "WSAStartup"}, {"wsock32", 116, "WSACleanup"}, {"wsock32", 151, "__WSAFDIsSet"}, {"ws2_32", 51, "gethostbyaddr"}, {"ws2_32", 52, "gethostbyname"}, {"ws2_32", 55, "getservbyname"}, {"ws2_32", 56, "getservbyport"}, {"shell32", 680, "IsUserAnAdmin"}};
  for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (known[i].n == n && !strcmp(names[dll - 1], known[i].dll)) return find_builtin(known[i].name);
  return NULL;
}

void *find_export(Module *m, const char *name) {
  if (m->exports_size < 40) return NULL;
  u8 *e = at(m, m->exports, 40); u32 first = rd32(e + 16), nfn = rd32(e + 20), nname = rd32(e + 24), i = 0;
  u8 *fns = at(m, rd32(e + 28), nfn * 4ull);
  if ((u64)name < 0x10000) i = (u32)(u64)name - first;
  else {
    u8 *names = at(m, rd32(e + 32), nname * 4ull), *ords = at(m, rd32(e + 36), nname * 2ull); u32 k = 0;
    while (k < nname && strcmp(str_at(m, rd32(names + 4 * k)), name)) k++;
    if (k == nname) return NULL;
    i = rd16(ords + 2 * k);
  }
  if (i >= nfn || !rd32(fns + 4 * i)) return NULL;
  u32 rva = rd32(fns + 4 * i);
  if (rva - m->exports >= m->exports_size) return at(m, rva, 1);
  // The entry points back into the export table: "OTHER.Function", found in another DLL.
  static _Thread_local int depth; char dll[256]; const char *fwd = str_at(m, rva), *dot = strrchr(fwd, '.'); void *r = NULL;
  if (!dot || dot - fwd > 250 || depth > 8) return NULL;
  snprintf(dll, sizeof dll, "%.*s.dll", (int)(dot - fwd), fwd); depth++;
  if (builtin_dll(dll)) r = find_builtin(dot + 1);
  else { Module *o = load_library(dll); if (o) r = find_export(o, dot[1] == '#' ? (char *)(u64)atoi(dot + 2) : dot + 1); }
  depth--; return r;
}

// Address ranges that build.sh reserves for programs that must load at a fixed place.
__asm__(".zerofill WINLOW,WINLOW,_reserve_low,0xFC00000,12\n.zerofill WINMAIN,WINMAIN,_reserve_main,0x40000000,12\n.zerofill WINDLLS,WINDLLS,_reserve_dlls,0x1000,12");
static int reserved(u64 a, u64 n) { // the addresses are written out because they are too far away for the linker
  if (!(a >= 0x400000 && a + n <= 0x10000000) && !(a >= 0x140000000 && a + n <= 0x180000000)) return 0;
  for (int i = 0; i < module_count; i++) if (modules[i].base && a < (u64)modules[i].base + modules[i].size && (u64)modules[i].base < a + n) return 0;
  return 1;
}

// Memory for a program file. A 32-bit one must lie below 2 GB, and may ask for a place that we keep free (see above) or that is still unused.
static u8 *place(u64 base, u64 size, int movable) {
  int keep = !movable && reserved(base, size);
  if (is32 && !keep) { u64 a = low_map(movable ? 0 : base, size, PROT_READ | PROT_WRITE); return a ? (u8 *)a : MAP_FAILED; }
  return mmap(movable ? NULL : (void *)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | (keep ? MAP_FIXED : 0), -1, 0);
}

static u64 main_stack = 8 << 20;
static void load(const char *path, Module *m, int is_dll) {
  int fd = open(path, O_RDONLY | O_CLOEXEC); struct stat st;
  if (fd < 0 || fstat(fd, &st)) die("cannot open %s: %s", path, strerror(errno));
  if (!S_ISREG(st.st_mode) || st.st_size < 64) die("not a Windows program: %s", path);
  size_t size = st.st_size; u8 *f = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd);
  if (f == MAP_FAILED) die("cannot read %s", path);
  if (memcmp(f, "MZ", 2)) die("not a Windows program: %s", path);
  u64 pe = rd32(f + 60);
  if (pe + 24 + 224 > size || memcmp(f + pe, "PE\0\0", 4)) die("this is an old DOS or 16-bit program, or the file is damaged");
  u32 machine = rd16(f + pe + 4), nsec = rd16(f + pe + 6), optsize = rd16(f + pe + 20); u8 *opt = f + pe + 24;
  if (machine == 0xAA64) die("this is a Windows-on-ARM program. WinRun runs x64 and 32-bit programs only");
  int bits32 = machine == 0x14C; u32 dirs = bits32 ? 96 : 112;
  if ((!bits32 && machine != 0x8664) || rd16(opt) != (bits32 ? 0x10B : 0x20B) || optsize < dirs + 128 || pe + 24 + dirs + 128 > size) die("not a Windows program for this kind of processor, or damaged");
  if (!is_dll && rd16(f + pe + 22) & 0x2000) die("this is a DLL, not a program");
  if (rd32(opt + dirs - 4) < 16) die("damaged file: bad header");
  #define DIR(i) rd32(opt + dirs + 8 * (i))
  #define DIRSIZE(i) rd32(opt + dirs + 4 + 8 * (i))
  if (DIR(14)) die("this is a .NET program, which is not supported");
  if (!is_dll && bits32) init32(0); else if (bits32 != is32) die("%s is a %s-bit DLL in a %s-bit program", path, bits32 ? "32" : "64", is32 ? "32" : "64");
  int wide = is32 ? 4 : 8; u64 base = is32 ? rd32(opt + 28) : rd64(opt + 24), secs = pe + 24 + optsize; u32 headers = rd32(opt + 60), reloc = DIR(5), relsize = DIRSIZE(5);
  u32 want = rd32(opt + 56);
  if (rd32(opt + 32) != PAGE || !want || want > 1u << 30 || headers > size || headers > want || secs + nsec * 40ull > size) die("damaged file: bad header");
  if (!reloc && base % PAGE) die("damaged file: bad base address");
  m->size = (want + PAGE - 1) & -PAGE;
  m->base = place(base, m->size, reloc != 0);
  if (m->base == MAP_FAILED && reloc) die("out of memory");
  if (!reloc && (u64)m->base != base) die("the memory address this program needs (%#llx) is taken", (unsigned long long)base);
  strlcpy(m->path, path, sizeof m->path);

  memcpy(m->base, f, headers);
  for (u32 i = 0; i < nsec; i++) {
    u8 *s = f + secs + i * 40; u32 vs = rd32(s + 8), va = rd32(s + 12), rs = rd32(s + 16), raw = rd32(s + 20), n = vs && vs < rs ? vs : rs;
    if (va % PAGE || (n && (u64)raw + n > size)) die("damaged file: bad section");
    at(m, va, vs > n ? vs : n); memcpy(m->base + va, f + raw, n);
  }

  u64 delta = (u64)m->base - base;
  for (u64 pos = 0; reloc && pos + 8 <= relsize;) {
    u8 *b = at(m, reloc + pos, 8); u32 page = rd32(b), len = rd32(b + 4);
    if (len < 8 || len > relsize - pos) die("damaged file: bad relocation");
    at(m, reloc + pos, len);
    for (u32 k = 8; k + 2 <= len; k += 2) {
      u32 r = rd16(b + k);
      if (is32 && r >> 12 == 3) { u8 *p = at(m, (u64)page + (r & 0xFFF), 4); u32 v = rd32(p) + (u32)delta; memcpy(p, &v, 4); }
      else if (!is32 && r >> 12 == 10) { u8 *p = at(m, (u64)page + (r & 0xFFF), 8); u64 v = rd64(p) + delta; memcpy(p, &v, 8); }
      else if (r >> 12) die("damaged file: bad relocation");
    }
    pos += len;
  }

  m->entry = rd32(opt + 16); m->gui = rd16(opt + 68) == 2; m->tls = DIR(9); m->resources = DIR(2); m->tls_index = -1;
  m->pdata = DIR(3); m->pdata_size = DIRSIZE(3); m->exports = DIR(0); m->exports_size = m->exports ? DIRSIZE(0) : 0;
  if (!is_dll) { u64 want_stack = is32 ? rd32(opt + 72) : rd64(opt + 72); if (is32) { peb32_image((u64)m->base); main_stack = 1 << 20; } if (want_stack > main_stack) main_stack = want_stack < 1 << 28 ? want_stack : 1 << 28; }
  if (is32) m->pdata = 0; // 32-bit programs keep their exception handlers on the stack
  if (m->pdata) at(m, m->pdata, m->pdata_size); else m->pdata_size = 0;
  if (m->exports_size) at(m, m->exports, m->exports_size);
  if (m->entry) at(m, m->entry, 1); else if (!is_dll) die("damaged file: no start address");
  if (m->tls) {
    u8 *t = at(m, m->tls, 4ull * wide + 8); u64 start = getp(t, 0), end = getp(t, 1);
    if (end < start || rd32(t + 4 * wide) > 1u << 28) die("damaged file: bad thread data");
    if (end > start) at(m, start - (u64)m->base, end - start);
    m->tls_index = tls_count++; memcpy(at(m, getp(t, 2) - (u64)m->base, 4), &m->tls_index, 4);
  }

  for (u64 d = DIR(1); d; d += 20) {
    u8 *imp = at(m, d, 20); u32 names = rd32(imp), iat = rd32(imp + 16); if (!rd32(imp + 12) || !iat) break;
    const char *dll = str_at(m, rd32(imp + 12)); int ours = builtin_dll(dll);
    Module *from = !ours || ours == 8 || ours == 9 ? load_library(dll) : NULL; // a program may bring its own vcruntime140.dll, which knows C++ exceptions
    for (u64 k = 0;; k += wide) {
      u64 n = getp(at(m, (u64)(names ? names : iat) + k, wide), 0); if (!n) break;
      char ord[16]; const char *fn = ord; void *ptr = NULL;
      if (n >> (8 * wide - 1)) { snprintf(ord, sizeof ord, "#%u", (u32)(n & 0xFFFF)); if (from) ptr = find_export(from, (char *)(n & 0xFFFF)); else if (ours) ptr = by_number(ours, (u32)n & 0xFFFF); }
      else { fn = str_at(m, (n & 0x7FFFFFFF) + 2); ptr = from ? find_export(from, fn) : ours ? find_builtin(fn) : NULL; }
      if (!ptr) {
        if (checking) printf("missing %s!%s\n", dll, fn);
        else if (*fn == '?' && strstr(fn, "@@3")) die("this program needs the Windows data %s!%s, which WinRun does not have yet", dll, fn);
        ptr = stub_for(dll, fn);
      }
      putp(at(m, (u64)iat + k, wide), 0, (u64)ptr);
    }
  }

  for (u32 i = 0; i < nsec; i++) {
    u8 *s = f + secs + i * 40; u32 vs = rd32(s + 8), va = rd32(s + 12), rs = rd32(s + 16), fl = rd32(s + 36); u64 n = vs ? vs : rs; if (!n) continue;
    at(m, va, n);
    int prot = (fl >> 30 & 1 ? PROT_READ : 0) | (fl >> 31 ? PROT_READ | PROT_WRITE : 0) | (fl >> 29 & 1 ? PROT_READ | PROT_EXEC : 0);
    if (mprotect(m->base + va, n, prot)) die("cannot protect memory");
  }
  munmap(f, size);
}

// ---------- thread variables and start-up calls ----------
static void tls_block(Thread *t, Module *m) {
  if (m->tls_index < 0) return;
  u8 *d = m->base + m->tls; u64 start = getp(d, 0), n = getp(d, 1) - start; u32 zeros = rd32(d + (is32 ? 16 : 32)); void *block = NULL;
  if (is32) block = low_alloc(n + zeros + 1, 0); else if (posix_memalign(&block, 64, n + zeros + 1)) block = NULL;
  memcpy(need(block), (void *)start, n); memset((u8 *)block + n, 0, zeros); t->tls_slots[m->tls_index] = block; if (is32) t->tls32[m->tls_index] = (u32)(u64)block;
}
static u32 notify(Module *m, u32 reason) { // 1 = process start, 0 = process end, 2 = thread start, 3 = thread end
  u64 w = is32 ? 4 : 8, base = (u64)m->base;
  if (m->tls) for (u64 cb = getp(m->base + m->tls, 3); cb; cb += w) { u64 fn = getp(at(m, cb - base, w), 0); if (!fn) break; CALL(at(m, fn - base, 1), base, reason, 0); }
  return m != modules && m->entry ? (u32)CALL(m->base + m->entry, base, reason, 0) : 1;
}

static int attached;
static int file_kind(const char *path) { // the processor in the header, or 0
  u8 h[64], p[6]; int fd = open(path, O_RDONLY | O_CLOEXEC), r = 0; if (fd < 0) return 0;
  if (pread(fd, h, 64, 0) == 64 && !memcmp(h, "MZ", 2) && pread(fd, p, 6, rd32(h + 60)) == 6 && !memcmp(p, "PE\0\0", 4)) r = rd16(p + 4);
  close(fd); return r;
}
// A DLL always has a higher number than the first module that uses it, so counting down starts it first.
static void attach(int from) { for (int i = module_count - 1; i >= from; i--) if (!notify(&modules[i], 1)) die("%s could not start", modules[i].path); }

char dll_dir[PATH_MAX];
Module *load_library(const char *name) {
  const char *b = base_name(name); char *found = NULL, file[256];
  snprintf(file, sizeof file, "%s%s", b, strchr(b, '.') ? "" : ".dll");
  pthread_mutex_lock(&load_lock);
  for (int i = 0; i < module_count; i++) if (!strcasecmp(base_name(modules[i].path), file)) { pthread_mutex_unlock(&load_lock); return &modules[i]; }
  if (b != name) { char *p = mac_path(name); found = realpath(p, NULL); free(p); }
  else { // the program's folder. Windows also looks in the current folder, which lets strangers' files in, so we do not.
    char *p, *cut = strrchr(modules[0].path, '/'); asprintf(&p, "%.*s/%s", (int)(cut - modules[0].path), modules[0].path, file); found = realpath(need(p), NULL); free(p);
    if (!found && dll_dir[0]) { asprintf(&p, "%s/%s", dll_dir, file); found = realpath(need(p), NULL); free(p); }
  }
  if (!found) { pthread_mutex_unlock(&load_lock); if (self) last_error = 126; return NULL; }
  int kind = file_kind(found); if (attached && kind != (is32 ? 0x14C : 0x8664)) { pthread_mutex_unlock(&load_lock); free(found); last_error = 193; return NULL; } // programs may try files that are not DLLs for them
  if (module_count == MAX_MODULES) die("this program uses too many DLLs");
  int first = module_count; Module *m = &modules[module_count++]; load(found, m, 1); free(found);
  if (attached) {
    pthread_mutex_lock(&threads_lock);
    for (Thread *t = threads; t; t = t->next) for (int i = first; i < module_count; i++) tls_block(t, &modules[i]);
    pthread_mutex_unlock(&threads_lock); attach(first);
  }
  pthread_mutex_unlock(&load_lock); return m;
}

// ---------- threads ----------
// Windows code finds its thread block through gs:[0x30], thread variables through gs:[0x58] and the process block through gs:[0x60].
// Apple keeps the first two slots free for this. The third belongs to localtime(), so we use localtime_r() only and clear it when a thread ends.
static u8 peb[4096], parameters[1024];
static void set_slots(Thread *t) {
  __asm__ volatile("movq %0, %%gs:0x30\n movq %1, %%gs:0x58\n movq %2, %%gs:0x60" : : "r"(t ? t->raw : NULL), "r"(t ? t->tls_slots : NULL), "r"(t ? peb : NULL));
}

void thread_start(Thread *t, u64 stack) {
  self = t; t->teb.self = (u64)t->raw; t->teb.tls = (u64)t->tls_slots; t->teb.peb = (u64)peb; t->teb.pid = getpid(); if (!t->teb.tid) t->teb.tid = pthread_mach_thread_np(pthread_self());
  if (is32) thread32_start(t, stack);
  t->teb.stack_base = (u64)pthread_get_stackaddr_np(pthread_self()); t->teb.stack_limit = t->teb.stack_base - pthread_get_stacksize_np(pthread_self());
  thread_altstack(t);
  pthread_mutex_lock(&threads_lock);
  for (int i = 0; i < module_count; i++) tls_block(t, &modules[i]);
  t->next = threads; threads = t;
  pthread_mutex_unlock(&threads_lock);
  if (!is32) set_slots(t);
  if (t->obj) for (int i = 0; i < module_count; i++) notify(&modules[i], 2);
}

struct Obj *object_of_thread(u32 tid, struct Obj *(*make)(Thread *)) { // the object of a thread that runs, made when nobody asked before
  pthread_mutex_lock(&threads_lock); struct Obj *o = NULL;
  for (Thread *t = threads; t && !o; t = t->next) if ((u32)t->teb.tid == tid) { if (!t->obj) t->obj = make(t); o = t->obj; }
  pthread_mutex_unlock(&threads_lock); return o;
}
void clear_slot(int i) { pthread_mutex_lock(&threads_lock); for (Thread *t = threads; t; t = t->next) t->fls[i] = NULL; pthread_mutex_unlock(&threads_lock); }

void leave(u32 code) { // ExitProcess: tells every module first
  static atomic_flag once = ATOMIC_FLAG_INIT;
  if (attached && !atomic_flag_test_and_set(&once)) { slots_done(); for (int i = 0; i < module_count; i++) notify(&modules[i], 0); }
  flush_all(); finish(code);
}

void end_thread(u32 code) {
  fiber_end(code);
  Thread *t = self; windows_done(); slots_done();
  for (int i = 0; i < module_count; i++) notify(&modules[i], 3);
  pthread_mutex_lock(&threads_lock);
  for (Thread **p = &threads; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
  int left = __atomic_sub_fetch(&live_threads, 1, __ATOMIC_SEQ_CST);
  pthread_mutex_unlock(&threads_lock);
  if (!left) leave(code);
  if (!is32) set_slots(NULL);
  if (t->obj) thread_done(t->obj, code);
  for (int i = 0; i < MAX_MODULES; i++) if (is32) low_free(t->tls_slots[i]); else free(t->tls_slots[i]);
  if (is32) thread32_end(t);
  thread_noaltstack(t); self = NULL; if (t->obj) mem_free(t);
  pthread_exit(NULL);
}

// ---------- start ----------
static void *program(void *arg) {
  thread_start(need(mem_alloc(sizeof(Thread), 1)), main_stack);
  kernel_init(); crt_init(); if (is32) crt_files32();
  attached = 1; attach(0);
  end_thread((u32)CALL(modules[0].base + modules[0].entry, is32 ? rd32(self->teb32 + 48) : (u64)peb));
}

int main(int argc, char **argv) {
  const char *raw = NULL; int i = 1;
  alerts = getenv("WINRUN_ALERT") != NULL;
  if (i < argc && !strcmp(argv[i], "--check")) { checking = 1; i++; }
  if (i + 1 < argc && !strcmp(argv[i], "--cmdline")) { raw = argv[i + 1]; i += 2; }
  if (i >= argc) { fprintf(stderr, "usage: engine [--check] program.exe [arguments]\n"); return 2; }
  char path[PATH_MAX]; if (!realpath(argv[i], path)) die("cannot open %s: %s", argv[i], strerror(errno));
  module_count = 1; load(path, &modules[0], 0);
  if (checking) { puts(modules[0].gui ? "gui" : "console"); return 0; }

  u32 n = sizeof engine_path; char tmp[PATH_MAX];
  if (_NSGetExecutablePath(tmp, &n) || !realpath(tmp, engine_path)) die("cannot find the engine");
  char *fd = getenv("WINRUN_EXIT_FD"); if (fd) { exit_fd = atoi(fd); fcntl(exit_fd, F_SETFD, FD_CLOEXEC); unsetenv("WINRUN_EXIT_FD"); }
  setlocale(LC_CTYPE, "en_US.UTF-8"); signal(SIGPIPE, SIG_IGN);
  *(u64 *)(peb + 0x10) = (u64)modules[0].base; *(u64 *)(peb + 0x20) = (u64)parameters; *(u32 *)(parameters + 8) = 1; // "parameters are normalized"
  *(u32 *)(peb + 0x118) = 10; *(u32 *)(peb + 0x120) = 19045; // Windows 10

  our_headers(); drives_init(); argv[i] = win_path(path); cmdline_a = give8(raw ? raw : join(argc - i, argv + i, 1)); cmdline_w = give16(cmdline_a);
  env_init(); registry_init(); crash_handlers();
  // The program gets a thread of its own, because macOS lets only the first thread handle windows.
  pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, is32 ? 8 << 20 : (main_stack + 65535) & ~65535ull);
  if (pthread_create(&t, &a, program, NULL)) die("cannot start a thread");
  mac_run(); return 0;
}
