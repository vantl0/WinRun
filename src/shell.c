// The smaller Windows libraries that installers use: SHELL32, OLE32, OLEAUT32, VERSION, and the rest of KERNEL32 and SHLWAPI.
#include "engine.h"
#include <copyfile.h>
#include <dirent.h>
#include <fnmatch.h>
#include <removefile.h>
#include <spawn.h>
#include <sys/mount.h>

#define TEXT(w) (w ? dup8(w) : NULL)
static u32 put(const char *s, u16 *out, u32 cap) { u16 *w = dup16(s); u32 n = (u32)wlen(w); if (cap) { u32 k = n < cap ? n : cap - 1; memcpy(out, w, k * 2); out[k] = 0; } free(w); return n; } // cuts what does not fit

// ---------- KERNEL32 texts ----------
static u16 *WIN lstrcatW_(u16 *d, const u16 *s) { memcpy(d + wlen(d), s, (wlen(s) + 1) * 2); return d; }
static char *WIN lstrcatA_(char *d, const char *s) { return strcat(d, s); }
static u16 *WIN lstrcpynW_(u16 *d, const u16 *s, i32 n) { if (n <= 0) return d; i32 i = 0; for (; i < n - 1 && s && s[i]; i++) d[i] = s[i]; d[i] = 0; return d; }
static char *WIN lstrcpynA_(char *d, const char *s, i32 n) { if (n > 0) strlcpy(d, s ? s : "", (size_t)n); return d; }
static i32 WIN lstrcmpA_(const char *a, const char *b) { return strcmp(a ? a : "", b ? b : ""); }
static i32 WIN lstrcmpW_(const u16 *a, const u16 *b) { static const u16 none[1]; int c; const Export *e = find_entry("CompareStringW", &c); return (i32)((u32 WIN (*)(u32, u32, const u16 *, int, const u16 *, int))e->fn)(0, 0, a ? a : none, -1, b ? b : none, -1) - 2; }
static i32 WIN InterlockedIncrement_(i32 *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static i32 WIN InterlockedDecrement_(i32 *p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
static i32 WIN InterlockedExchange_(i32 *p, i32 v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
static i32 WIN InterlockedExchangeAdd_(i32 *p, i32 v) { return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
static i32 WIN InterlockedCompareExchange_(i32 *p, i32 v, i32 old) { __atomic_compare_exchange_n(p, &old, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return old; }
static i32 WIN CompareFileTime_(const u64 *a, const u64 *b) { return *a < *b ? -1 : *a > *b; }

// ---------- KERNEL32 files ----------
static u32 WIN GetShortPathNameW_(const u16 *p, u16 *out, u32 cap) { // long names have no short form here, so the path stays as it is
  char *a = dup8(p), *m = mac_path(a); struct stat st; u32 n = (u32)wlen(p) + 1, r; if (stat(m, &st)) r = fail(2); else if (n > cap) r = n; else { memmove(out, p, n * 2); r = n - 1; }
  free(a); free(m); return r;
}
static int disk(const u16 *root, struct statfs *s) { char *a = root ? dup8(root) : strdup("."), *m = mac_path(a); int r = statfs(m, s); free(a); free(m); if (r) last_error = 3; return !r; }
static u32 WIN GetDiskFreeSpaceW_(const u16 *root, u32 *sectors, u32 *bytes, u32 *left, u32 *total) { // old programs count in signed numbers, so it never says more than 2 TB
  struct statfs s; if (!disk(root, &s)) return 0; u64 f = s.f_bavail * (u64)s.f_bsize / 32768, t = s.f_blocks * (u64)s.f_bsize / 32768, most = 0x3FFFFFF;
  if (sectors) *sectors = 64; if (bytes) *bytes = 512; if (left) *left = (u32)(f < most ? f : most); if (total) *total = (u32)(t < most ? t : most); return 1;
}
static u32 WIN GetDiskFreeSpaceA_(const char *root, u32 *sectors, u32 *bytes, u32 *left, u32 *total) { u16 *w = root ? dup16(root) : NULL; u32 r = GetDiskFreeSpaceW_(w, sectors, bytes, left, total); free(w); return r; }
static u32 WIN GetDiskFreeSpaceExW_(const u16 *root, u64 *mine, u64 *total, u64 *left) { struct statfs s; if (!disk(root, &s)) return 0; if (mine) *mine = s.f_bavail * (u64)s.f_bsize; if (total) *total = s.f_blocks * (u64)s.f_bsize; if (left) *left = s.f_bavail * (u64)s.f_bsize; return 1; }
static u32 WIN GetVolumeInformationW_(const u16 *root, u16 *name, u32 ncap, u32 *serial, u32 *most, u32 *flags, u16 *fs, u32 fcap) {
  struct statfs s; if (!disk(root, &s)) return 0; if (name) put("Mac", name, ncap); if (serial) *serial = (u32)s.f_fsid.val[0]; if (most) *most = 255; if (flags) *flags = 0x4 | 0x2; if (fs) put("NTFS", fs, fcap); return 1;
}

static u32 WIN GetVolumeInformationByHandleW_(H h, u16 *name, u32 ncap, u32 *serial, u32 *most, u32 *flags, u16 *fs, u32 fcap) { return GetVolumeInformationW_(NULL, name, ncap, serial, most, flags, fs, fcap); } // every handle is on the one disk

// Settings in .ini files.
static char *ini_path(const u16 *file) { char *a = dup8(file), *t = NULL; if (!strpbrk(a, "\\/")) { asprintf(&t, "C:\\Windows\\%s", a); free(a); a = need(t); } char *m = mac_path(a); free(a); return m; }
static char *ini_read(const char *path) { // the whole file as UTF-8 text
  int fd = open(path, O_RDONLY | O_CLOEXEC); struct stat st; if (fd < 0) return NULL; if (fstat(fd, &st) || st.st_size > 1 << 26) { close(fd); return NULL; }
  char *b = need(calloc(1, (size_t)st.st_size + 2)); ssize_t n = read(fd, b, (size_t)st.st_size); close(fd); if (n < 2 || memcmp(b, "\xFF\xFE", 2)) return b;
  size_t k = to8((u16 *)(b + 2), (size_t)(n - 2) / 2, NULL, 0); char *r = need(calloc(1, k + 1)); to8((u16 *)(b + 2), (size_t)(n - 2) / 2, r, k); free(b); return r;
}
static char *trim(char *s) { s += strspn(s, " \t\r"); size_t n = strlen(s); while (n && strchr(" \t\r", s[n - 1])) s[--n] = 0; return s; }
static u32 WIN GetPrivateProfileStringW_(const u16 *sec, const u16 *key, const u16 *dflt, u16 *out, u32 cap, const u16 *file) {
  if (!cap) return 0; char *p = ini_path(file), *text = ini_read(p), *s = TEXT(sec), *k = TEXT(key), *d = TEXT(dflt), *rest = text, *line; int in = 0, all = !s || !k; char *found = NULL; u32 n = 0; free(p); if (all) out[0] = 0;
  while (rest && !found && (line = strsep(&rest, "\n"))) {
    line = trim(line); char *end = strchr(line, ']'), *item = NULL;
    if (*line == '[' && end) { *end = 0; in = s && !strcasecmp(trim(line + 1), s); if (!s) item = line + 1; }
    else if (in && *line != ';') { char *eq = strchr(line, '='); if (eq) { *eq = 0; if (!k) item = trim(line); else if (!strcasecmp(trim(line), k)) found = trim(eq + 1); } }
    if (item && n + 2 < cap) n += put(item, out + n, cap - 1 - n) + 1; if (n > cap - 2) n = cap - 2;
  }
  if (all) { out[n] = 0; if (n + 1 < cap) out[n + 1] = 0; }
  else { if (found) { size_t m = strlen(found); if (m > 1 && (*found == '"' || *found == '\'') && found[m - 1] == *found) { found[m - 1] = 0; found++; } } n = put(found ? found : d ? d : "", out, cap); if (n >= cap) n = cap - 1; }
  free(text); free(s); free(k); free(d); return n;
}
static u32 WIN GetPrivateProfileSectionNamesW_(u16 *out, u32 cap, const u16 *file) { return GetPrivateProfileStringW_(NULL, NULL, NULL, out, cap, file); }
static u32 WIN GetPrivateProfileIntW_(const u16 *sec, const u16 *key, u32 dflt, const u16 *file) { u16 w[64]; if (!GetPrivateProfileStringW_(sec, key, NULL, w, 64, file)) return dflt; char *a = dup8(w); u32 v = (u32)strtol(a, NULL, 0); free(a); return v; }
static u32 WIN WritePrivateProfileStringW_(const u16 *sec, const u16 *key, const u16 *val, const u16 *file) {
  if (!sec) return 1; char *p = ini_path(file), *text = ini_read(p), *s = dup8(sec), *k = TEXT(key), *v = TEXT(val), *rest = text, *line; int in = 0, done = 0;
  char *out = NULL; size_t len = 0; FILE *o = open_memstream(&out, &len); need(o);
  #define LAST() if (in && !done && k && v) { fprintf(o, "%s=%s\r\n", k, v); done = 1; }
  while (rest && (line = strsep(&rest, "\n"))) {
    if (!rest && !*line) break; size_t n = strlen(line); if (n && line[n - 1] == '\r') line[n - 1] = 0;
    char *copy = need(strdup(line)), *t = trim(copy), *end = strchr(t, ']'), *eq = strchr(t, '='); int drop = 0;
    if (*t == '[' && end) { LAST() *end = 0; in = !strcasecmp(trim(t + 1), s); if (in && !k) { drop = 1; done = 1; } }
    else if (in && !k) drop = 1;
    else if (in && eq && *t != ';') { *eq = 0; if (!strcasecmp(trim(t), k)) { if (v && !done) fprintf(o, "%s=%s\r\n", k, v); done = 1; drop = 1; } }
    if (!drop) fprintf(o, "%s\r\n", line); free(copy);
  }
  LAST() if (!done && k && v) fprintf(o, "[%s]\r\n%s=%s\r\n", s, k, v); fclose(o);
  size_t n = to16(out, len, NULL, 0); u16 *w = need(malloc(n * 2 + 2)); w[0] = 0xFEFF; to16(out, len, w + 1, n); int plain = strlen(out) == n; // files with other than plain letters are written as UTF-16, as Windows reads them
  int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); ssize_t want = plain ? (ssize_t)len : (ssize_t)n * 2 + 2; u32 r = fd >= 0 && write(fd, plain ? (void *)out : (void *)w, (size_t)want) == want; if (!r) fail(err_from(errno)); if (fd >= 0) close(fd);
  free(w); free(out); free(text); free(s); free(k); free(v); free(p); return r;
}

// ---------- KERNEL32 processes and versions ----------
static H WIN OpenProcess_(u32 access, u32 inherit, u32 id) { last_error = 87; return NULL; } // shortcut: programs find only the ones that they started
static i64 WIN VerSetConditionMask_(i64 mask, u32 what, u8 how) { for (int i = 0; i < 8; i++) if (what >> i & 1) mask |= (i64)(how & 7) << (3 * i); return mask; }
static u32 WIN VerifyVersionInfoW_(const u32 *want, u32 what, i64 mask) { // OSVERSIONINFOEX: size, major 1, minor 2, build 3, platform 4, then a text of 128, service pack major and minor, suite, product type
  const u16 *w = (const u16 *)(want + 5) + 128; u32 now[8] = {0, 10, 19045, 2, 0, 0, 0x100, 1}, v[8] = {want[2], want[1], want[3], want[4], w[1], w[0], w[2], w[3] & 0xFF}; // in the order of the bits in "what"
  static const u8 version[] = {1, 0, 5, 4}, others[] = {2, 3, 6, 7}; u32 rule = 0; int order = 0;
  #define PASSES(how, d) ((how) == 1 ? (d) == 0 : (how) == 2 ? (d) > 0 : (how) == 3 ? (d) >= 0 : (how) == 4 ? (d) < 0 : (d) <= 0)
  for (int i = 0; i < 4; i++) { int k = version[i]; if (!(what >> k & 1)) continue; if (!rule) rule = (u32)(mask >> (3 * k)) & 7; if (!order) order = now[k] > v[k] ? 1 : now[k] < v[k] ? -1 : 0; } // the first part that differs decides
  if (rule && !PASSES(rule, order)) return fail(1150);
  for (int i = 0; i < 4; i++) { int k = others[i]; if (!(what >> k & 1)) continue; u32 how = (u32)(mask >> (3 * k)) & 7; int d = now[k] > v[k] ? 1 : now[k] < v[k] ? -1 : 0; if (how == 6 ? (now[k] & v[k]) != v[k] : how == 7 ? !(now[k] & v[k]) : !PASSES(how, d)) return fail(1150); }
  return 1;
}

// ---------- VERSION: the version data in a program file ----------
static u8 *version_data(const u16 *file, u32 *len) { // a copy that the caller frees
  char *a = dup8(file), *m = strpbrk(a, "\\/") ? mac_path(a) : NULL; if (!m) { char *full = full_path(a); m = mac_path(full); free(full); } int fd = open(m, O_RDONLY | O_CLOEXEC); struct stat st; free(a); free(m); if (fd < 0) { last_error = 2; return NULL; }
  u8 *f = NULL, *r = NULL; size_t n = fstat(fd, &st) ? 0 : (size_t)st.st_size; if (n > 512) f = mmap(NULL, n, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); last_error = 1812; if (!f || f == MAP_FAILED) return NULL;
  #define U32(o) ((u64)(o) + 4 <= n ? *(u32 *)(f + (o)) : 0)
  #define U16(o) ((u64)(o) + 2 <= n ? *(u16 *)(f + (o)) : 0)
  u32 pe = U32(60), secs = U16(pe + 6), opt = pe + 24, wide = U16(opt) == 0x20B, rva = U32(opt + (wide ? 112 : 96) + 16), base = 0; u64 table = (u64)opt + U16(pe + 20);
  for (u32 i = 0; i < secs && !base; i++) { u64 s = table + i * 40ull; u32 va = U32(s + 12), vs = U32(s + 16) > U32(s + 8) ? U32(s + 16) : U32(s + 8); if (rva && rva >= va && rva - va < vs) { base = U32(s + 20) + (rva - va); } }
  if (base) { // folders: type 16, then the first name, then the first language
    u32 at = base; int found = 1; for (int level = 0; level < 3 && found; level++) { found = 0; u32 c = U16(at + 12) + U16(at + 14); for (u32 i = 0; i < c && i < 4096; i++) { u32 id = U32(at + 16 + i * 8), to = U32(at + 20 + i * 8); if (level || id == 16) { at = base + (to & 0x7FFFFFFF); found = 1; break; } } }
    u32 d = found ? U32(at) : 0, size = found ? U32(at + 4) : 0; u64 off = (u64)base + d - rva; if (d && size && size < 1 << 20 && off + size <= n) { r = need(malloc(size)); memcpy(r, f + off, size); *len = size; }
  }
  munmap(f, n); return r;
}
static u32 WIN GetFileVersionInfoSizeW_(const u16 *file, u32 *zero) { u32 n = 0; u8 *d = version_data(file, &n); if (zero) *zero = 0; free(d); return d ? n : 0; }
static u32 WIN GetFileVersionInfoW_(const u16 *file, u32 z, u32 cap, void *out) { u32 n = 0; u8 *d = version_data(file, &n); if (!d) return 0; memcpy(out, d, n < cap ? n : cap); free(d); return 1; }
static u32 WIN VerQueryValueW_(const u8 *block, const u16 *path, void *out, u32 *len) { // blocks: length, value length, type, name, value, blocks inside
  char *a = dup8(path), *rest = a, *part; const u8 *b = block; int good = 1;
  while (good && (part = strsep(&rest, "\\"))) {
    if (!*part) continue; const u8 *end = b + *(u16 *)b; u32 k = 6; while (*(u16 *)(b + k)) k += 2; k = (k + 2 + 3) & ~3u; u32 v = *(u16 *)(b + 2) * (*(u16 *)(b + 4) ? 2u : 1u); const u8 *c = b + ((k + v + 3) & ~3u); good = 0;
    while (c + 6 < end && *(u16 *)c) { char *name = dup8((u16 *)(c + 6)); good = !strcasecmp(name, part); free(name); if (good) { b = c; break; } c += (*(u16 *)c + 3) & ~3; }
  }
  free(a); if (!good) { if (len) *len = 0; return 0; }
  u32 k = 6; while (*(u16 *)(b + k)) k += 2; k = (k + 2 + 3) & ~3u; putp(out, 0, (u64)(b + k)); if (len) *len = *(u16 *)(b + 2); return 1;
}

// ---------- SHELL32: folders ----------
static char *folder(int id) { // CSIDL number: a Windows path that the caller frees, or NULL
  const char *user = env_get("USERPROFILE"), *roam = env_get("APPDATA"), *local = env_get("LOCALAPPDATA"), *all = "C:\\ProgramData", *base = user, *sub = ""; if (!user || !roam || !local) return NULL;
  switch (id & 0xFF) {
    case 0x00: case 0x10: sub = "\\Desktop"; break; case 0x05: sub = "\\Documents"; break; case 0x0D: sub = "\\Music"; break; case 0x0E: sub = "\\Movies"; break; case 0x27: sub = "\\Pictures"; break; case 0x28: break;
    case 0x02: base = roam; sub = "\\Microsoft\\Windows\\Start Menu\\Programs"; break; case 0x07: base = roam; sub = "\\Microsoft\\Windows\\Start Menu\\Programs\\Startup"; break; case 0x0B: base = roam; sub = "\\Microsoft\\Windows\\Start Menu"; break;
    case 0x08: base = roam; sub = "\\Microsoft\\Windows\\Recent"; break; case 0x09: base = roam; sub = "\\Microsoft\\Windows\\SendTo"; break; case 0x15: base = roam; sub = "\\Microsoft\\Windows\\Templates"; break;
    case 0x1A: base = roam; break; case 0x1C: base = local; break; case 0x20: base = local; sub = "\\Microsoft\\Windows\\INetCache"; break; case 0x21: base = local; sub = "\\Microsoft\\Windows\\INetCookies"; break; case 0x22: base = local; sub = "\\Microsoft\\Windows\\History"; break;
    case 0x14: base = "C:\\Windows\\Fonts"; break; case 0x16: base = all; sub = "\\Microsoft\\Windows\\Start Menu"; break; case 0x17: base = all; sub = "\\Microsoft\\Windows\\Start Menu\\Programs"; break; case 0x18: base = all; sub = "\\Microsoft\\Windows\\Start Menu\\Programs\\Startup"; break;
    case 0x19: base = "C:\\Users\\Public\\Desktop"; break; case 0x23: base = all; break; case 0x2D: base = all; sub = "\\Microsoft\\Windows\\Templates"; break; case 0x2E: base = "C:\\Users\\Public\\Documents"; break; case 0x35: base = "C:\\Users\\Public\\Music"; break; case 0x36: base = "C:\\Users\\Public\\Pictures"; break; case 0x37: base = "C:\\Users\\Public\\Videos"; break;
    case 0x24: base = "C:\\Windows"; break; case 0x25: base = "C:\\Windows\\System32"; break; case 0x29: base = "C:\\Windows\\SysWOW64"; break;
    case 0x26: base = is32 ? "C:\\Program Files (x86)" : "C:\\Program Files"; break; case 0x2A: base = "C:\\Program Files (x86)"; break; case 0x2B: base = is32 ? "C:\\Program Files (x86)\\Common Files" : "C:\\Program Files\\Common Files"; break; case 0x2C: base = "C:\\Program Files (x86)\\Common Files"; break;
    default: return NULL;
  }
  char *r; asprintf(&r, "%s%s", base, sub); need(r); if ((*r | 32) == 'c') { char *m = mac_path(r); mkpath_np(m, 0755); free(m); } return r; // only our own drive gets new folders
}
static u32 WIN SHGetFolderPathW_(H w, i32 id, H token, u32 fl, u16 *out) { char *p = folder(id); *out = 0; if (!p) return 0x80070057; put(p, out, 260); free(p); return 0; }
static u32 WIN SHGetFolderPathA_(H w, i32 id, H token, u32 fl, char *out) { char *p = folder(id); *out = 0; if (!p) return 0x80070057; strlcpy(out, p, 260); free(p); return 0; }
static u32 WIN SHGetSpecialFolderPathW_(H w, u16 *out, i32 id, u32 create) { return !SHGetFolderPathW_(w, id, NULL, 0, out); }
// An item list from Windows is opaque to programs. Ours is one item with the path in it.
static u8 *item_list(const char *path) { u16 *w = dup16(path); u32 n = (u32)(wlen(w) + 1) * 2; u8 *r = need(mem_alloc(n + 8, 1)); *(u16 *)r = (u16)(n + 6); memcpy(r + 2, "WR\0\0", 4); memcpy(r + 6, w, n); free(w); return r; }
static u32 WIN SHGetSpecialFolderLocation_(H w, i32 id, void *out) { char *p = folder(id); putp(out, 0, 0); if (!p) return 0x80070057; putp(out, 0, (u64)item_list(p)); free(p); return 0; }
static u32 WIN SHGetPathFromIDListW_(const u8 *l, u16 *out) { *out = 0; if (!l || *(u16 *)l < 8 || memcmp(l + 2, "WR", 2)) return 0; memcpy(out, l + 6, (wlen((u16 *)(l + 6)) + 1) * 2); return 1; }
static u32 WIN SHParseDisplayName_(const u16 *name, void *how, void *out, u32 want, u32 *got) { putp(out, 0, 0); if (got) *got = 0; char *a = dup8(name), *w = full_path(a), *m = mac_path(w); struct stat st; u32 r = stat(m, &st) ? 0x80070002 : 0; if (!r) { putp(out, 0, (u64)item_list(w)); if (got) *got = want & (0x40000000 | (S_ISDIR(st.st_mode) ? 0x20000000 : 0)); } free(a); free(w); free(m); return r; }
static u32 WIN SHCreateDirectory_(H w, const u16 *path) { char *a = dup8(path), *m = mac_path(a); u32 r = !mkdir(m, 0755) ? 0 : errno == EEXIST ? 183 : errno == ENOENT ? 3 : err_from(errno); free(a); free(m); return r; }
static u32 mac_open(const char *how, const char *what);
static u32 WIN SHOpenFolderAndSelectItems_(const u8 *folder, u32 n, const void *items, u32 fl) { // shortcut: selects one file
  const u8 *l = n && items ? (const u8 *)getp(items, 0) : folder; u16 w[PATH_MAX]; if (!SHGetPathFromIDListW_(l, w)) return 0x80070057; char *a = dup8(w), *m = mac_path(a); u32 r = access(m, F_OK) ? 0x80070002 : mac_open("-R", m); free(a); free(m); return r;
}
static u32 WIN SHGetKnownFolderPath_(const u32 *id, u32 fl, H token, void *out) {
  static const struct { u32 first; int csidl; } known[] = {{0x3EB685DB, 0x1A}, {0xF1B32785, 0x1C}, {0x62AB5D82, 0x23}, {0xB4BFCC3A, 0x00}, {0xFDD39AD0, 0x05}, {0x5E6C858F, 0x28}, {0x905E63B6, 0x26}, {0x7C5A40EF, 0x2A}, {0x6D809377, 0x26}, {0x1AC14E77, 0x25}, {0xD65231B0, 0x29}, {0xF38BF404, 0x24}, {0x33E28130, 0x27}, {0x4BD8D571, 0x0D}, {0x18989B1D, 0x0E}, {0xA77F5D77, 0x02}, {0x0139D44E, 0x17}, {0xC4AA340D, 0x19}, {0xFD228CB7, 0x14}, {0xDFDF76A2, 0x2E}};
  putp(out, 0, 0); for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (known[i].first == *id) { char *p = folder(known[i].csidl); if (!p) break; putp(out, 0, (u64)give16(p)); free(p); return 0; }
  if (*id == 0x374DE290) { char *p; asprintf(&p, "%s\\Downloads", env_get("USERPROFILE")); putp(out, 0, (u64)give16(need(p))); free(p); return 0; }
  return 0x80070002;
}

// Moves, copies, deletes or renames files, with * and ? in the last part. SHFILEOPSTRUCT: window, function, from, to, flags, aborted, names, title.
static int one_file(u32 what, const char *from, const char *to) {
  if (what == 3) return removefile(from, NULL, REMOVEFILE_RECURSIVE); if (what == 2) return copyfile(from, to, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE);
  if (!rename(from, to)) return 0; if (errno != EXDEV) return -1; return copyfile(from, to, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE) ? -1 : removefile(from, NULL, REMOVEFILE_RECURSIVE);
}
static u32 WIN SHFileOperationW_(u8 *op) {
  int w = is32 ? 4 : 8; u32 what = *(u32 *)(op + w); const u16 *from = (const u16 *)getp(op, 2), *to = (const u16 *)getp(op, 3); if (what < 1 || what > 4 || !from || (what != 3 && !to)) return 87; *(u32 *)(op + (is32 ? 18 : 36)) = 0; u32 err = 0;
  char *t8 = to ? dup8(to) : NULL, *dst = t8 ? mac_path(t8) : NULL; struct stat st; int many = from[wlen(from) + 1] != 0;
  for (const u16 *f = from; *f && !err; f += wlen(f) + 1) {
    char *a = dup8(f), *m = mac_path(a), *slash = strrchr(m, '/'), *name = slash ? slash + 1 : m; int any = strpbrk(name, "*?") != NULL; char dir[PATH_MAX]; snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - m) : 1, slash ? m : ".");
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..")) err = 124; // never a whole drive or the folder above
    else if (!any) { char into[PATH_MAX * 2]; if (dst && what != 4 && (many || !stat(dst, &st)) && !stat(dst, &st) && S_ISDIR(st.st_mode)) snprintf(into, sizeof into, "%s/%s", dst, name); else strlcpy(into, dst ? dst : "", sizeof into); if (one_file(what, m, into)) err = err_from(errno); }
    else {
      DIR *d = opendir(dir); struct dirent *e; char **v = NULL; int n = 0; if (!d) err = 3; const char *pat = strcmp(name, "*.*") ? name : "*";
      while (d && (e = readdir(d))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && !fnmatch(pat, e->d_name, FNM_CASEFOLD)) { v = need(realloc(v, (size_t)(n + 1) * sizeof *v)); v[n++] = need(strdup(e->d_name)); }
      if (d) closedir(d); if (dst && n) mkpath_np(dst, 0755);
      for (int i = 0; i < n; i++) { char x[PATH_MAX * 2], y[PATH_MAX * 2]; snprintf(x, sizeof x, "%s/%s", dir, v[i]); snprintf(y, sizeof y, "%s/%s", dst ? dst : "", v[i]); if (!err && one_file(what, x, y)) err = err_from(errno); free(v[i]); } free(v);
    }
    free(a); free(m);
  }
  free(t8); free(dst); return err;
}
int file_picture(const char *ext, u64 *small, u64 *large); u64 picture_icon(u64 list, int i); // draw.c: the system's picture lists
static u64 WIN SHGetFileInfoW_(const u16 *p, u32 attr, u8 *info, u32 size, u32 fl) { // icon, place in the system's picture list, names
  u32 head = is32 ? 12 : 16; if (info && size >= 12) memset(info, 0, size); int pidl = (fl & 8) != 0; char *a = pidl ? strdup("") : dup8(p), *slash = strrchr(a, '\\'); const char *name = slash && slash[1] ? slash + 1 : a, *dot = strrchr(name, '.');
  int folder = pidl || (fl & 0x10 ? (attr & 0x10) != 0 : 0); if (!pidl && !(fl & 0x10) && *a) { char *m = mac_path(a); struct stat st; folder = m && !stat(m, &st) && S_ISDIR(st.st_mode); free(m); }
  if (info && fl & 0x200 && size >= head + 520) put(name, (u16 *)(info + head), 260);
  if (info && fl & 0x400 && size >= head + 520 + 160) { char type[80]; if (folder) snprintf(type, sizeof type, "Folder"); else if (dot) { int n = 0; for (const char *c = dot + 1; *c && n < 60; c++) type[n++] = *c >= 'a' && *c <= 'z' ? *c - 32 : *c; snprintf(type + n, sizeof type - (size_t)n, " File"); } else snprintf(type, sizeof type, "File"); put(type, (u16 *)(info + head + 520), 80); }
  u64 r = 1;
  if (fl & 0x4100) { u64 small, large; int at = file_picture(folder ? NULL : dot ? dot + 1 : "", &small, &large); u64 list = fl & 1 ? small : large; // small or large
    if (info && size >= head) { if (fl & 0x100) putp(info, 0, picture_icon(list, at)); memcpy(info + (is32 ? 4 : 8), &at, 4); } if (fl & 0x4000) r = list; }
  free(a); return r;
}
static u64 WIN SHGetFileInfoA_(const char *p, u32 attr, u8 *info, u32 size, u32 fl) { // the same record with narrow names
  u32 head = is32 ? 12 : 16; u8 wide[16 + 520 + 160]; u16 *w = p && !(fl & 8) ? dup16(p) : NULL; u64 r = SHGetFileInfoW_(w ? w : (const u16 *)p, attr, wide, head + 520 + 160, fl); free(w);
  if (info && size >= head) { memset(info, 0, size); memcpy(info, wide, head); if (size >= head + 340) { char *name = dup8((u16 *)(wide + head)), *type = dup8((u16 *)(wide + head + 520)); snprintf((char *)info + head, 260, "%s", name); snprintf((char *)info + head + 260, 80, "%s", type); free(name); free(type); } }
  return r;
}
static void WIN SHChangeNotify_(i32 what, u32 fl, void *a, void *b) {}
static H WIN SHBrowseForFolderW_(const void *info) { // owner, root, place for the name, title
  char *t = TEXT((const u16 *)getp(info, 3)), *m = mac_choose(2, t, NULL, NULL, NULL, NULL, NULL, 0); free(t); if (!m) return NULL; char *w = win_path(m); u16 *name = (u16 *)getp(info, 2); if (name) { char *cut = strrchr(w, '\\'); put(cut && cut[1] ? cut + 1 : w, name, 260); } H r = item_list(w); free(w); free(m); return r;
}

// Opens a program, a folder in the Finder, a web page in the Mac's browser, or a document in the Mac's program for it.
static u32 mac_open(const char *how, const char *what) { // how: a flag of the Mac's "open", or NULL
  if (robot) { fprintf(stderr, "robot: open %s%s%s\n", how ? how : "", how ? " " : "", what); return 0; } const char *v[] = {"/usr/bin/open", how ? how : what, how ? what : NULL, NULL}; pid_t pid; return posix_spawn(&pid, v[0], NULL, NULL, (char *const *)v, environ) ? 2 : 0;
}
static u32 show_file(const char *path) { char *m = mac_path(path), *name = strrchr(m, '/'); struct stat st; u32 e = stat(m, &st) ? 2 : mac_open(S_ISDIR(st.st_mode) && !(name && strchr(name, '.')) ? NULL : "-R", m); free(m); return e; } // a folder opens. A file, or a folder that the Mac may take for a program, only shows in the one above
static u32 explorer(const char *args) { // [/e,] [/select,] PATH
  char *a = strdup(args ? args : ""), *p = a, *q = a; int only = 0; for (char *c = a; *c; c++) if (*c != '"') *q++ = *c; *q = 0; for (;;) { p += strspn(p, " ,"); if (*p != '/') break; char *e = strchr(p, ','); if (!strncasecmp(p, "/select", 7)) only = 1; if (!e) { p += strcspn(p, " "); break; } p = e + 1; } p += strspn(p, " "); for (size_t n = strlen(p); n && p[n - 1] == ' ';) p[--n] = 0;
  u32 e; if (only) { char *m = mac_path(p); e = access(m, F_OK) ? 2 : mac_open("-R", m); free(m); } else e = show_file(*p ? p : "C:\\"); free(a); return e;
}
static int harmless(const char *name) { // documents that cannot run anything. Everything else stays closed
  static const char *const all[] = {"txt", "log", "ini", "cfg", "conf", "md", "csv", "tsv", "json", "xml", "yml", "yaml", "diff", "patch", "nfo", "pdf", "rtf", "png", "jpg", "jpeg", "gif", "bmp", "tif", "tiff", "ico", "webp", "heic", "svg", "mp3", "wav", "m4a", "flac", "mp4", "mov", "htm", "html", "c", "h", "cpp", "hpp", "cs", "java", "css", "sql", NULL};
  const char *dot = strrchr(name, '.'), *cut = strrchr(name, '\\'); if (!dot || (cut && dot < cut)) return 0; for (int i = 0; all[i]; i++) if (!strcasecmp(dot + 1, all[i])) return 1; return 0;
}
static u32 execute(const u16 *verb, const u16 *file, const u16 *args, const u16 *dir, i32 show, H *process) {
  char *f = TEXT(file), *a = TEXT(args), *d = TEXT(dir); u32 e = 2; if (!f) { free(a); free(d); return 2; } char *plain = f; while (*plain == '"' || *plain == ' ') plain++; plain = need(strdup(plain)); free(f); f = plain; for (size_t n = strlen(f); n && (f[n - 1] == '"' || f[n - 1] == ' ');) f[--n] = 0; // the name may stand in quotes
  char *v8 = TEXT(verb); int usual = !v8 || !*v8 || !strcasecmp(v8, "open") || !strcasecmp(v8, "edit") || !strcasecmp(v8, "runas") || !strcasecmp(v8, "explore"); free(v8); const char *cut = strrchr(f, '\\'), *name = cut ? cut + 1 : f; char *whole = d && *d && f[0] && f[1] != ':' && *f != '\\' ? NULL : full_path(f), *m = NULL; if (!whole) { char *both; asprintf(&both, "%s\\%s", d, f); whole = full_path(need(both)); free(both); } m = mac_path(whole); struct stat st; int there = !stat(m, &st);
  if (!strncasecmp(f, "http://", 7) || !strncasecmp(f, "https://", 8)) e = mac_open(NULL, f);
  else if (!usual) e = 1155; else if (!strcasecmp(name, "explorer") || !strcasecmp(name, "explorer.exe")) e = explorer(a); else if (there && S_ISDIR(st.st_mode)) e = show_file(whole); else if (there && harmless(whole)) e = mac_open(NULL, m);
  else {
    size_t n = strlen(f); char *cmd; asprintf(&cmd, "\"%s\"%s%s", f, a && *a ? " " : "", a ? a : ""); int program_file = (n > 4 && !strcasecmp(f + n - 4, ".exe")) || !strchr(f, '.');
    if (!program_file) e = 1155; else { char *full = d && *d ? full_path(d) : NULL; int c; u8 si[104] = {0}, pi[24]; *(u32 *)si = is32 ? 68 : 104; char *low = give8(need(cmd)), *low_dir = full ? give8(full) : NULL; void *si2 = need(mem_alloc(104, 1)), *pi2 = need(mem_alloc(24, 1)); memcpy(si2, si, 104);
      u32 r = ((u32 WIN (*)(char *, char *, void *, void *, u32, u32, void *, char *, void *, void *))find_entry("CreateProcessA", &c)->fn)(NULL, low, NULL, NULL, 0, 0, NULL, low_dir, si2, pi2); e = r ? 0 : last_error; memcpy(pi, pi2, 24);
      if (r) { void WIN (*done)(H) = (void WIN (*)(H))find_entry("CloseHandle", &c)->fn; done((H)geth(pi, 1)); if (process) *process = (H)geth(pi, 0); else done((H)geth(pi, 0)); }
      mem_free(low); mem_free(low_dir); mem_free(si2); mem_free(pi2); free(full); }
    free(cmd);
  }
  free(whole); free(m); free(f); free(a); free(d); return e;
}
static u64 WIN ShellExecuteW_(H w, const u16 *verb, const u16 *file, const u16 *args, const u16 *dir, i32 show) { u32 e = execute(verb, file, args, dir, show, NULL); return e ? (last_error = e, e > 31 ? 31 : e) : 42; }
static u32 WIN ShellExecuteExW_(u8 *x) { // SHELLEXECUTEINFO: size, flags, window, verb, file, arguments, folder, show, instance, ..., process
  int w = is32 ? 4 : 8; u8 *p = x + 8; H process = NULL; u32 want = *(u32 *)(x + 4) & 0x40, e = execute((const u16 *)getp(p, 1), (const u16 *)getp(p, 2), (const u16 *)getp(p, 3), (const u16 *)getp(p, 4), 0, want ? &process : NULL);
  putp(p + 5 * w, 1, e ? e > 31 ? 31 : e : 42); if (want) putp(x + (is32 ? 56 : 104), 0, (u64)process); if (e) last_error = e; return !e;
}

// ---------- OLE32 and OLEAUT32 ----------
static u32 WIN CoInitializeEx_(void *r, u32 how) { return 0; }
static u32 WIN CoInitialize_(void *r) { return 0; }
static void WIN CoUninitialize_(void) {}
static void *WIN CoTaskMemAlloc_(u64 n) { return mem_alloc(n, 0); }
static void *WIN CoTaskMemRealloc_(void *p, u64 n) { return p ? mem_resize(p, n, 0) : mem_alloc(n, 0); }
static void WIN CoTaskMemFree_(void *p) { if (p) mem_free(p); }
static u32 WIN CoCreateGuid_(u8 *g) { arc4random_buf(g, 16); g[7] = (g[7] & 0x0F) | 0x40; g[8] = (g[8] & 0x3F) | 0x80; return 0; }
static i32 WIN StringFromGUID2_(const u8 *g, u16 *out, i32 cap) { char t[40]; snprintf(t, sizeof t, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", *(u32 *)g, *(u16 *)(g + 4), *(u16 *)(g + 6), g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]); if (cap < 39) return 0; put(t, out, (u32)cap); return 39; }
static u32 WIN CLSIDFromString_(const u16 *s, u8 *g) {
  memset(g, 0, 16); if (!s) return 0; char *a = dup8(s); u32 v[11]; int n = sscanf(a, "{%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9, v + 10); free(a); if (n != 11) return 0x800401F3;
  *(u32 *)g = v[0]; *(u16 *)(g + 4) = (u16)v[1]; *(u16 *)(g + 6) = (u16)v[2]; for (int i = 0; i < 8; i++) g[8 + i] = (u8)v[3 + i]; return 0;
}
static u16 *WIN SysAllocStringLen_(const u16 *s, u32 n) { u8 *p = mem_alloc(n * 2ull + 24, 1); if (!p) return NULL; *(u32 *)(p + 12) = n * 2; if (s) memcpy(p + 16, s, n * 2ull); return (u16 *)(p + 16); }
static u16 *WIN SysAllocString_(const u16 *s) { return s ? SysAllocStringLen_(s, (u32)wlen(s)) : NULL; }
static void WIN SysFreeString_(u16 *s) { if (s) mem_free((u8 *)s - 16); }
static u32 WIN SysStringLen_(const u16 *s) { return s ? ((const u32 *)s)[-1] / 2 : 0; }
static void WIN VariantInit_(u16 *v) { *v = 0; }
static u32 WIN VariantCopy_(u16 *to, const u16 *from); static u32 WIN SysStringByteLen_(const u16 *s) { return s ? ((const u32 *)s)[-1] : 0; }
static u32 WIN VariantClear_(u16 *v) { if (*v == 8) SysFreeString_((u16 *)getp(v + 4, 0)); *v = 0; return 0; } // shortcut: only texts are freed, because nothing here hands out objects

// ---------- SHLWAPI ----------
static u32 WIN PathIsDirectoryW_(const u16 *p) { char *a = dup8(p), *m = mac_path(a); struct stat st; u32 r = !stat(m, &st) && S_ISDIR(st.st_mode) ? 16 : 0; free(a); free(m); return r; }
static u16 *WIN CommandLineToArgvW_(const u16 *line, i32 *n) { // one block, which the program frees: the list, then the texts
  char *c = *line ? dup8(line) : strdup(cmdline_a), **v; *n = split(c, &v); size_t bytes = ((size_t)*n + 1) * PSIZE; for (int i = 0; i < *n; i++) { u16 *t = dup16(v[i]); bytes += wlen(t) * 2 + 2; free(t); }
  u8 *r = need(mem_alloc(bytes, 1)); u16 *o = (u16 *)(r + ((size_t)*n + 1) * PSIZE); for (int i = 0; i < *n; i++) { u16 *t = dup16(v[i]); size_t k = wlen(t) + 1; memcpy(o, t, k * 2); putp(r, i, (u64)o); o += k; free(t); } free(v[0]); free(v); free(c); return (u16 *)r;
}
static u32 WIN VariantCopy_(u16 *to, const u16 *from) { if (to == from) return 0; VariantClear_(to); memcpy(to, from, is32 ? 16 : 24); if (*from == 8) { const u16 *t = (const u16 *)getp(from + 4, 0); putp(to + 4, 0, (u64)(t ? SysAllocStringLen_(t, SysStringLen_(t)) : NULL)); } return 0; }
static u16 *WIN PathAddBackslashW_(u16 *p) { size_t n = wlen(p); if (n && p[n - 1] != '\\') { if (n > 258) return NULL; p[n++] = '\\'; p[n] = 0; } return p + n; }
static u64 WIN FindExecutableW_(const u16 *f, const u16 *dir, u16 *out) { // the program that opens a file. Only programs open here: with themselves
  char *n = dup8(f), *d = TEXT(dir), *both = NULL; if (d && *d && *n != '\\' && !strchr(n, ':')) asprintf(&both, "%s\\%s", d, n); char *w = full_path(both ? both : n), *m = mac_path(w), *dot = strrchr(w, '.'); u64 r = access(m, F_OK) ? 2 : dot && !strcasecmp(dot, ".exe") ? 42 : 31; *out = 0; if (r == 42) put(w, out, 260); free(n); free(d); free(both); free(w); free(m); return r;
}
static u32 WIN SHGetMalloc_(H *out) { *out = NULL; return 0x80004005; }
static u32 WIN PathAppendW_(u16 *p, const u16 *more) { size_t n = wlen(p), k = wlen(more); while (n && p[n - 1] == '\\') n--; while (*more == '\\') more++, k--; if (n + k + 2 > 260) return 0; p[n] = '\\'; memmove(p + n + 1, more, (k + 1) * 2); return 1; }
static u16 *WIN PathFindExtensionW_(u16 *p) { u16 *r = NULL; for (; *p; p++) if (*p == '.') r = p; else if (*p == '\\' || *p == ' ') r = NULL; return r ? r : p; }
static u32 WIN SHAutoComplete_(H w, u32 fl) { return 0; }

// the same with a text of 128 bytes in the middle, not of 128 wide characters
static u32 WIN VerifyVersionInfoA_(const u8 *want, u32 what, i64 mask) { u32 w[71] = {0}; memcpy(w, want, 20); memcpy((u8 *)w + 20 + 256, want + 20 + 128, 8); return VerifyVersionInfoW_(w, what, mask); }
static u32 WIN SysReAllocStringLen_(void *held, const u16 *s, u32 n) {
  u16 *was = (u16 *)getp(held, 0), *now = SysAllocStringLen_(s, n); if (!now) return 0;
  if (!s && was) { u32 old = SysStringLen_(was); memcpy(now, was, (old < n ? old : n) * 2ull); }
  SysFreeString_(was); putp(held, 0, (u64)now); return 1;
}
static u32 WIN SysReAllocString_(void *held, const u16 *s) { return SysReAllocStringLen_(held, s, s ? (u32)wlen(s) : 0); }
static u16 *or_none(const char *s) { return s ? dup16(s) : NULL; }
static u32 WIN WritePrivateProfileStringA_(const char *sec, const char *key, const char *val, const char *file) {
  u16 *s = or_none(sec), *k = or_none(key), *v = or_none(val), *f = or_none(file); u32 r = WritePrivateProfileStringW_(s, k, v, f); free(s); free(k); free(v); free(f); return r;
}
static u32 WIN GetPrivateProfileStringA_(const char *sec, const char *key, const char *dflt, char *out, u32 cap, const char *file) {
  if (!out || !cap) return 0; u16 *s = or_none(sec), *k = or_none(key), *d = or_none(dflt), *f = or_none(file), *w = need(calloc((size_t)cap + 2, 2)); u32 n = GetPrivateProfileStringW_(s, k, d, w, cap, f), put = 0;
  for (u32 i = 0; i < n;) { char *a = dup8(w + i); u32 len = (u32)strlen(a), fit = put + len < cap - 1 ? len : cap - 1 - put; memcpy(out + put, a, fit); put += fit; i += (u32)wlen(w + i); free(a); if (i < n) { if (put < cap - 1) out[put++] = 0; i++; } } // a list has zeros between its names
  out[put] = 0; if ((!sec || !key) && put < cap - 1) out[put + 1] = 0; free(s); free(k); free(d); free(f); free(w); return put;
}
static u32 WIN GetPrivateProfileIntA_(const char *sec, const char *key, u32 dflt, const char *file) { u16 *s = or_none(sec), *k = or_none(key), *f = or_none(file); u32 r = GetPrivateProfileIntW_(s, k, dflt, f); free(s); free(k); free(f); return r; }
static u16 *WIN SysAllocStringByteLen_(const char *s, u32 n) { u8 *p = mem_alloc(n + 24ull, 1); if (!p) return NULL; *(u32 *)(p + 12) = n; if (s) memcpy(p + 16, s, n); return (u16 *)(p + 16); }
static u32 WIN ExtractIconExW_(const u16 *file, i32 index, H *large, H *small, u32 n) { return 0; } // shortcut: no icons out of files here
#define F(n) {#n, (void *)n##_, #n "_"}
#define AW(n) {#n "A", (void *)n##A_, #n "A_"}, {#n "W", (void *)n##W_, #n "W_"}
#define AS(n, f) {#n, (void *)f, #f}
static void WIN SHAddToRecentDocs_(u32 kind, const void *what) {} // the Mac keeps its own list of recent files

const Export shell_exports[] = {F(SHAddToRecentDocs),
  
  AW(lstrcat), AW(lstrcpyn), AW(lstrcmp), F(InterlockedIncrement), F(InterlockedDecrement), F(InterlockedExchange), F(InterlockedExchangeAdd), F(InterlockedCompareExchange), F(CompareFileTime), F(GetShortPathNameW), F(GetDiskFreeSpaceA), F(GetDiskFreeSpaceW), F(GetDiskFreeSpaceExW), F(GetVolumeInformationByHandleW), F(GetVolumeInformationW),
  F(WritePrivateProfileStringA), F(GetPrivateProfileStringA), F(GetPrivateProfileIntA), F(GetPrivateProfileStringW), F(GetPrivateProfileSectionNamesW), F(GetPrivateProfileIntW), F(WritePrivateProfileStringW), F(OpenProcess), F(VerSetConditionMask), F(VerifyVersionInfoA), F(VerifyVersionInfoW), F(GetFileVersionInfoSizeW), F(GetFileVersionInfoW), F(VerQueryValueW),
  AW(SHGetFolderPath), F(SHGetSpecialFolderPathW), F(SHGetSpecialFolderLocation), F(SHGetPathFromIDListW), F(SHGetFileInfoA), F(SHGetKnownFolderPath), F(SHParseDisplayName), F(SHCreateDirectory), F(SHOpenFolderAndSelectItems), F(SHFileOperationW), F(SHGetFileInfoW), F(SHChangeNotify), F(SHBrowseForFolderW), F(ShellExecuteW), F(ShellExecuteExW),
  F(CoInitializeEx), F(CoInitialize), AS(OleInitialize, CoInitialize_), F(CoUninitialize), AS(OleUninitialize, CoUninitialize_), F(CoTaskMemAlloc), F(CoTaskMemRealloc), F(CoTaskMemFree), F(CoCreateGuid), F(StringFromGUID2), F(CLSIDFromString),
  F(SysAllocStringLen), F(SysAllocString), F(SysFreeString), F(SysReAllocStringLen), F(SysReAllocString), F(SysStringLen), F(VariantInit), F(VariantClear), F(VariantCopy), F(SysAllocStringByteLen), F(ExtractIconExW), F(SysStringByteLen), F(PathIsDirectoryW), F(CommandLineToArgvW), F(PathAddBackslashW), F(FindExecutableW), F(SHGetMalloc), F(PathAppendW), F(PathFindExtensionW), F(SHAutoComplete), {NULL, NULL, NULL}};
