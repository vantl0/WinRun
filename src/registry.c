// The Windows registry, kept as files: a key is a folder, a value is a file "=Name" that holds the type (4 bytes) and the data.
// So every program sees changes at once, and a program that stops halfway cannot damage the rest.
#include "engine.h"
#include <dirent.h>
#include <sys/file.h>

enum { WOW64_64 = 0x100, WOW64_32 = 0x200 }; // which half of HKLM\Software: 32-bit programs have one of their own
#define MAX_KEYS 8192
static char *keys[MAX_KEYS]; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; // open keys: their path below the registry folder
#define FIRST_KEY 0x5000000u

// Names may hold characters that a file name cannot.
static void encode(const char *s, size_t n, char *o) {
  for (size_t i = 0; i < n; i++) { u8 c = (u8)s[i]; if (c < 32 || c == '/' || c == '%' || c == 127 || (!i && (c == '.' || c == '='))) o += sprintf(o, "%%%02X", c); else *o++ = (char)c; }
  *o = 0;
}
static char *decode(const char *s) { char *r = need(malloc(strlen(s) + 1)), *o = r; for (; *s; s++) { unsigned c; if (*s == '%' && sscanf(s + 1, "%2X", &c) == 1) { *o++ = (char)c; s += 2; } else *o++ = *s; } *o = 0; return r; }

// The path of a key below the registry folder, or NULL for a handle that is not open.
static char *key_path(H key, const char *sub, u32 access) {
  static const char *const roots[] = {"HKLM/Software/Classes", "HKCU", "HKLM", "HKU", NULL, "HKLM/System/CurrentControlSet/Hardware Profiles/Current"};
  u32 k = (u32)(u64)key; char base[PATH_MAX] = ""; int root = k >= 0x80000000 && k <= 0x80000005;
  if (root) { if (!roots[k & 7]) return NULL; strlcpy(base, roots[k & 7], sizeof base); }
  else { pthread_mutex_lock(&lock); u32 i = (k - FIRST_KEY) / 4; int good = k >= FIRST_KEY && k % 4 == 0 && i < MAX_KEYS && keys[i]; if (good) strlcpy(base, keys[i], sizeof base); pthread_mutex_unlock(&lock); if (!good) return NULL; }
  size_t n = strlen(base), len = sub ? strlen(sub) : 0; char *r = need(malloc(n + len * 3 + 32)); strcpy(r, base); int top = !strchr(base, '/'), parts = top ? 1 : 2, other = (access & WOW64_32) || (is32 && !(access & WOW64_64));
  for (const char *c = sub; c && *c;) {
    size_t m = strcspn(c, "\\"); if (!m) { c++; continue; }
    if (parts == 2 && other && !strcasecmp(r, "HKLM/Software") && strncasecmp(c, "Wow6432Node", 11) && !(m == 7 && !strncasecmp(c, "Classes", 7))) strcat(r, "/Wow6432Node");
    strcat(r, "/"); encode(c, m, r + strlen(r)); parts++; c += m;
  }
  if (top && other && !strcasecmp(r, "HKLM/Software")) strcat(r, "/Wow6432Node");
  return r;
}
static char *on_disk(const char *key, const char *value) { // the caller frees it. value NULL is the key itself
  char *r = need(malloc(strlen(home) + strlen(key) + (value ? strlen(value) * 3 : 0) + 16)); int n = sprintf(r, "%s/registry/%s", home, key);
  if (value) { strcpy(r + n, "/="); encode(value, strlen(value), r + n + 2); }
  return r;
}
static int is_dir(const char *p) { struct stat st; return !stat(p, &st) && S_ISDIR(st.st_mode); }
static void make_dirs(char *p) { for (char *c = p + strlen(home) + 1; (c = strchr(c, '/')); c++) { *c = 0; mkdir(p, 0755); *c = '/'; } mkdir(p, 0755); }
static u32 code(void) { return errno == ENOTDIR ? 2 : err_from(errno); }

static u32 open_key(H key, const char *sub, u32 access, int create, H *out, u32 *disp) {
  char *k = key_path(key, sub, access); if (out) *out = NULL; if (!k) return 6;
  char *p = on_disk(k, NULL); int there = is_dir(p); u32 e = 0;
  if (!there && create) { make_dirs(p); if (!is_dir(p)) e = code(); } else if (!there) e = 2;
  if (!e && disp) *disp = there ? 2 : 1;
  if (!e) {
    pthread_mutex_lock(&lock); int i = 0; while (i < MAX_KEYS && keys[i]) i++;
    if (i == MAX_KEYS) e = 1450; else { keys[i] = need(strdup(k)); if (out) *out = (H)(u64)(FIRST_KEY + (u32)i * 4); }
    pthread_mutex_unlock(&lock);
  }
  free(p); free(k); return e;
}
static u32 WIN RegCloseKey_(H key) {
  u32 k = (u32)(u64)key, e = 6; if (k >= 0x80000000 && k <= 0x80000005) return 0;
  pthread_mutex_lock(&lock); u32 i = (k - FIRST_KEY) / 4; if (k >= FIRST_KEY && k % 4 == 0 && i < MAX_KEYS && keys[i]) { free(keys[i]); keys[i] = NULL; e = 0; } pthread_mutex_unlock(&lock); return e;
}

// ---------- values ----------
static u32 read_value(H key, const char *sub, const char *name, u32 access, u32 *type, u8 **data, u32 *len) { // the caller frees *data
  char *k = key_path(key, sub, access); if (!k) return 6;
  char *p = on_disk(k, name ? name : ""); int fd = open(p, O_RDONLY | O_CLOEXEC); struct stat st; u32 e = fd < 0 || fstat(fd, &st) ? code() : 0; free(p); free(k); if (e) { if (fd >= 0) close(fd); return e; }
  u8 *b = need(malloc((size_t)st.st_size + 8)); ssize_t n = read(fd, b, (size_t)st.st_size); close(fd); if (n < 4) { free(b); return 2; }
  memcpy(type, b, 4); *len = (u32)n - 4; memmove(b, b + 4, *len); memset(b + *len, 0, 4); *data = b; return 0;
}
static u32 write_value(H key, const char *sub, const char *name, u32 type, const void *data, u32 len) {
  char *k = key_path(key, sub, 0); if (!k) return 6; if (len && !data) { free(k); return 87; }
  char *dir = on_disk(k, NULL), *p = on_disk(k, name ? name : ""), *t; u32 e = 0; if (sub) make_dirs(dir);
  static u32 count; asprintf(&t, "%s/.new-%d-%u", dir, getpid(), __atomic_add_fetch(&count, 1, __ATOMIC_SEQ_CST)); need(t);
  int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); if (fd < 0 || write(fd, &type, 4) != 4 || (len && write(fd, data, len) != (ssize_t)len) || close(fd) || rename(t, p)) { e = errno == ENAMETOOLONG ? 87 : code(); unlink(t); }
  free(t); free(p); free(dir); free(k); return e;
}
static int is_text(u32 type) { return type == 1 || type == 2 || type == 7; }
static u8 *to_text8(const u8 *d, u32 *len) { size_t n = to8((const u16 *)d, *len / 2, NULL, 0); char *r = need(malloc(n + 2)); to8((const u16 *)d, *len / 2, r, n); r[n] = 0; *len = (u32)n; return (u8 *)r; }
static u32 give(const u8 *d, u32 n, void *out, u32 *len) { // the size rules that all these functions share
  if (!len) return out ? 87 : 0; u32 room = *len; *len = n; if (!out) return 0; if (n > room) return 234;
  memcpy(out, d, n); return 0;
}
static u32 query(H key, const char *sub, const char *name, u32 access, int wide, u32 *type, void *out, u32 *len) {
  u8 *d; u32 t, n, e = read_value(key, sub, name, access, &t, &d, &n); if (e) return e;
  if (!wide && is_text(t)) { u8 *a = to_text8(d, &n); free(d); d = a; }
  if (type) *type = t; e = give(d, n, out, len); free(d); return e;
}
#define TEXT(w) (w ? dup8(w) : NULL)
static u32 WIN RegQueryValueExW_(H k, const u16 *name, u32 *r, u32 *type, void *d, u32 *len) { char *n = TEXT(name); u32 e = query(k, NULL, n, 0, 1, type, d, len); free(n); return e; }
static u32 WIN RegQueryValueExA_(H k, const char *name, u32 *r, u32 *type, void *d, u32 *len) { return query(k, NULL, name, 0, 0, type, d, len); }
static u32 get_value(H k, const char *sub, const char *name, u32 fl, int wide, u32 *type, void *d, u32 *len) {
  u32 t = 0, e = query(k, sub, name, fl >> 8 & 0x300, wide, &t, d, len); if (type) *type = t; if (e && e != 234) return e;
  static const u8 bit[] = {1, 2, 4, 8, 0x10, 0, 0, 0x20, 0, 0, 0, 0x40}; if ((fl & 0xFFFF) != 0xFFFF && !((t < 12 ? bit[t] : 0) & fl)) return 1630;
  return e;
}
static u32 WIN RegGetValueW_(H k, const u16 *sub, const u16 *name, u32 fl, u32 *type, void *d, u32 *len) { char *s = TEXT(sub), *n = TEXT(name); u32 e = get_value(k, s, n, fl, 1, type, d, len); free(s); free(n); return e; }
static u32 WIN RegGetValueA_(H k, const char *sub, const char *name, u32 fl, u32 *type, void *d, u32 *len) { return get_value(k, sub, name, fl, 0, type, d, len); }
static u32 WIN RegSetValueExW_(H k, const u16 *name, u32 r, u32 type, const void *d, u32 len) { char *n = TEXT(name); u32 e = write_value(k, NULL, n, type, d, len); free(n); return e; }
static u32 WIN RegSetValueExA_(H k, const char *name, u32 r, u32 type, const void *d, u32 len) {
  if (!is_text(type) || !d) return write_value(k, NULL, name, type, d, len);
  size_t n = to16(d, len, NULL, 0); u16 *w = need(malloc(n * 2 + 2)); to16(d, len, w, n); u32 e = write_value(k, NULL, name, type, w, (u32)n * 2); free(w); return e;
}
static u32 WIN RegSetKeyValueW_(H k, const u16 *sub, const u16 *name, u32 type, const void *d, u32 len) { char *s = TEXT(sub), *n = TEXT(name); u32 e = write_value(k, s ? s : "", n, type, d, len); free(s); free(n); return e; }
static u32 WIN RegDeleteValueA_(H key, const char *name) { char *k = key_path(key, NULL, 0); if (!k) return 6; char *p = on_disk(k, name ? name : ""); u32 e = unlink(p) ? code() : 0; free(p); free(k); return e; }
static u32 WIN RegDeleteValueW_(H key, const u16 *name) { char *n = TEXT(name); u32 e = RegDeleteValueA_(key, n); free(n); return e; }

// ---------- keys ----------
static u32 WIN RegOpenKeyExA_(H k, const char *sub, u32 o, u32 access, H *out) { return out ? open_key(k, sub, access, 0, out, NULL) : 87; }
static u32 WIN RegOpenKeyExW_(H k, const u16 *sub, u32 o, u32 access, H *out) { char *s = TEXT(sub); u32 e = RegOpenKeyExA_(k, s, o, access, out); free(s); return e; }
static u32 WIN RegOpenKeyA_(H k, const char *sub, H *out) { return RegOpenKeyExA_(k, sub, 0, 0, out); }
static u32 WIN RegQueryValueW_(H k, const u16 *sub, u16 *out, u32 *len) { // the default value of a key
  H at = k; u32 e = sub && *sub ? RegOpenKeyExW_(k, sub, 0, 0, &at) : 0, kind = 0; if (e) return e; e = query(at, NULL, NULL, 0, 1, &kind, out, len); if (at != k) RegCloseKey_(at); if (e == 2) { if (len) *len = 2; if (out) *out = 0; return 0; } return e;
}
static u32 WIN RegOpenKeyW_(H k, const u16 *sub, H *out) { return RegOpenKeyExW_(k, sub, 0, 0, out); }
static u32 WIN RegCreateKeyExA_(H k, const char *sub, u32 r, const char *cls, u32 o, u32 access, void *sa, H *out, u32 *disp) { return out ? open_key(k, sub, access, 1, out, disp) : 87; }
static u32 WIN RegCreateKeyExW_(H k, const u16 *sub, u32 r, const u16 *cls, u32 o, u32 access, void *sa, H *out, u32 *disp) { char *s = TEXT(sub); u32 e = RegCreateKeyExA_(k, s, 0, NULL, 0, access, NULL, out, disp); free(s); return e; }
static u32 WIN RegCreateKeyA_(H k, const char *sub, H *out) { return RegCreateKeyExA_(k, sub, 0, NULL, 0, 0, NULL, out, NULL); }
static u32 WIN RegCreateKeyW_(H k, const u16 *sub, H *out) { return RegCreateKeyExW_(k, sub, 0, NULL, 0, 0, NULL, out, NULL); }
static u32 WIN RegOpenCurrentUser_(u32 access, H *out) { return open_key((H)0x80000001, NULL, access, 0, out, NULL); }

typedef struct { char **v; u32 n; } List; // sorted, so that numbers stay the same between two calls
static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static u32 list(const char *path, int values, List *l) {
  *l = (List){0}; DIR *d = opendir(path); if (!d) return code(); struct dirent *e;
  while ((e = readdir(d))) if (*e->d_name != '.' && (*e->d_name == '=') == values) { if (l->n % 64 == 0) l->v = need(realloc(l->v, (l->n + 64) * sizeof *l->v)); l->v[l->n++] = decode(e->d_name + values); }
  closedir(d); if (l->n) qsort(l->v, l->n, sizeof *l->v, by_name); return 0;
}
static void list_free(List *l) { for (u32 i = 0; i < l->n; i++) free(l->v[i]); free(l->v); }
static u32 list_key(H key, const char *sub, int values, List *l) { char *k = key_path(key, sub, 0); if (!k) return 6; char *p = on_disk(k, NULL); u32 e = list(p, values, l); free(p); free(k); return e == 3 ? 1018 : e; }

static u32 put_name(const char *s, void *out, u32 *cap, int wide) { // *cap is in characters, with the end mark on the way in and without it on the way out
  size_t n = wide ? to16(s, strlen(s) + 1, NULL, 0) : strlen(s) + 1; if (n > *cap || !out) return 234;
  if (wide) to16(s, n * 3, out, n); else memcpy(out, s, n); *cap = (u32)n - 1; return 0;
}
static u32 enum_key(H k, u32 i, void *name, u32 *cap, int wide, u64 *when) {
  List l; u32 e = list_key(k, NULL, 0, &l); if (e) return e;
  if (i >= l.n) e = 259; else { size_t len = strlen(l.v[i]) + 1; char *z = need(calloc(1, len * 3)); memcpy(z, l.v[i], len); e = put_name(z, name, cap, wide); free(z); if (when) *when = 0x1DA000000000000; }
  list_free(&l); return e;
}
static u32 WIN RegEnumKeyExW_(H k, u32 i, u16 *name, u32 *cap, u32 *r, u16 *cls, u32 *clen, u64 *when) { if (cls && clen && *clen) *cls = 0; if (clen) *clen = 0; return enum_key(k, i, name, cap, 1, when); }
static u32 WIN RegEnumKeyExA_(H k, u32 i, char *name, u32 *cap, u32 *r, char *cls, u32 *clen, u64 *when) { if (cls && clen && *clen) *cls = 0; if (clen) *clen = 0; return enum_key(k, i, name, cap, 0, when); }
static u32 WIN RegEnumKeyW_(H k, u32 i, u16 *name, u32 cap) { return enum_key(k, i, name, &cap, 1, NULL); }
static u32 WIN RegEnumKeyA_(H k, u32 i, char *name, u32 cap) { return enum_key(k, i, name, &cap, 0, NULL); }
static u32 enum_value(H k, u32 i, void *name, u32 *cap, int wide, u32 *type, void *d, u32 *len) {
  List l; u32 e = list_key(k, NULL, 1, &l); if (e) return e;
  if (i >= l.n) e = 259; else { size_t n = strlen(l.v[i]) + 1; char *z = need(calloc(1, n * 3)); memcpy(z, l.v[i], n); e = put_name(z, name, cap, wide); if (!e) e = query(k, NULL, z, 0, wide, type, d, len); free(z); }
  list_free(&l); return e;
}
static u32 WIN RegEnumValueW_(H k, u32 i, u16 *name, u32 *cap, u32 *r, u32 *type, void *d, u32 *len) { return enum_value(k, i, name, cap, 1, type, d, len); }
static u32 WIN RegEnumValueA_(H k, u32 i, char *name, u32 *cap, u32 *r, u32 *type, void *d, u32 *len) { return enum_value(k, i, name, cap, 0, type, d, len); }
static u32 key_info(H k, int wide, u32 *nsub, u32 *maxsub, u32 *nval, u32 *maxname, u32 *maxdata) {
  List a, b; u32 e = list_key(k, NULL, 0, &a); if (e) return e; e = list_key(k, NULL, 1, &b); if (e) { list_free(&a); return e; }
  u32 s = 0, v = 0, d = 0; for (u32 i = 0; i < a.n; i++) { u32 n = (u32)to16(a.v[i], strlen(a.v[i]), NULL, 0); if (n > s) s = n; }
  for (u32 i = 0; i < b.n; i++) { u32 n = (u32)to16(b.v[i], strlen(b.v[i]), NULL, 0), len = 0; if (n > v) v = n; if (!query(k, NULL, b.v[i], 0, wide, NULL, NULL, &len) && len > d) d = len; }
  if (nsub) *nsub = a.n; if (maxsub) *maxsub = s; if (nval) *nval = b.n; if (maxname) *maxname = v; if (maxdata) *maxdata = d; list_free(&a); list_free(&b); return 0;
}
static u32 WIN RegQueryInfoKeyW_(H k, u16 *cls, u32 *clen, u32 *r, u32 *nsub, u32 *maxsub, u32 *maxcls, u32 *nval, u32 *maxname, u32 *maxdata, u32 *sd, u64 *when) {
  if (cls && clen && *clen) *cls = 0; if (clen) *clen = 0; if (maxcls) *maxcls = 0; if (sd) *sd = 0; if (when) *when = 0x1DA000000000000; return key_info(k, 1, nsub, maxsub, nval, maxname, maxdata);
}
static u32 WIN RegQueryInfoKeyA_(H k, char *cls, u32 *clen, u32 *r, u32 *nsub, u32 *maxsub, u32 *maxcls, u32 *nval, u32 *maxname, u32 *maxdata, u32 *sd, u64 *when) {
  if (cls && clen && *clen) *cls = 0; if (clen) *clen = 0; if (maxcls) *maxcls = 0; if (sd) *sd = 0; if (when) *when = 0x1DA000000000000; return key_info(k, 0, nsub, maxsub, nval, maxname, maxdata);
}

// Deletes one key. all: with the keys below it, as RegDeleteTree does.
static u32 remove_dir(const char *p, int all) {
  List l; u32 e = list(p, 0, &l); if (e) return e == 3 ? 2 : e;
  if (l.n && !all) { list_free(&l); return 5; }
  for (u32 i = 0; i < l.n && !e; i++) { char *q = need(malloc(strlen(p) + strlen(l.v[i]) * 3 + 2)); int n = sprintf(q, "%s/", p); encode(l.v[i], strlen(l.v[i]), q + n); e = remove_dir(q, 1); free(q); }
  list_free(&l); if (e) return e;
  DIR *d = opendir(p); struct dirent *f; if (!d) return code();
  while ((f = readdir(d))) if (f->d_type != DT_DIR) unlinkat(dirfd(d), f->d_name, 0); // values, and what an interrupted write left
  closedir(d); return rmdir(p) ? code() : 0;
}
static u32 delete_key(H key, const char *sub, u32 access, int all) {
  if (!sub || !sub[strspn(sub, "\\")]) return all ? 5 : 87; char *k = key_path(key, sub, access); if (!k) return 6;
  char *p = on_disk(k, NULL); u32 e = is_dir(p) ? remove_dir(p, all) : 2; free(p); free(k); return e;
}
static u32 WIN RegDeleteKeyA_(H k, const char *sub) { return delete_key(k, sub, 0, 0); }
static u32 WIN RegDeleteKeyW_(H k, const u16 *sub) { char *s = TEXT(sub); u32 e = delete_key(k, s, 0, 0); free(s); return e; }
static u32 WIN RegDeleteKeyExA_(H k, const char *sub, u32 access, u32 r) { return delete_key(k, sub, access, 0); }
static u32 WIN RegDeleteKeyExW_(H k, const u16 *sub, u32 access, u32 r) { char *s = TEXT(sub); u32 e = delete_key(k, s, access, 0); free(s); return e; }
static u32 WIN RegDeleteTreeA_(H k, const char *sub) { return delete_key(k, sub, 0, 1); }
static u32 WIN RegDeleteTreeW_(H k, const u16 *sub) { char *s = TEXT(sub); u32 e = delete_key(k, s, 0, 1); free(s); return e; }
static u32 WIN SHDeleteKeyA_(H k, const char *sub) { return delete_key(k, sub, 0, 1); }
static u32 WIN SHDeleteKeyW_(H k, const u16 *sub) { char *s = TEXT(sub); u32 e = delete_key(k, s, 0, 1); free(s); return e; }
static u32 WIN RegFlushKey_(H k) { return 0; }
static u32 WIN RegNotifyChangeKeyValue_(H k, u32 all, u32 filter, H event, u32 later) { return later ? 0 : 120; } // shortcut: the event is never set, so programs notice changes of others only when they read again

// The Mac's look, for programs that follow the Windows theme.
// shortcut: read at start, so a switch while a program runs is seen by the next start. Send WM_SETTINGCHANGE "ImmersiveColorSet" when that matters.
static void theme_values(void) {
  H h; u32 light = !mac_is_dark(); if (open_key((H)0x80000001, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, 1, &h, NULL)) return;
  write_value(h, NULL, "AppsUseLightTheme", 4, &light, 4); write_value(h, NULL, "SystemUsesLightTheme", 4, &light, 4); RegCloseKey_(h);
}
// What a fresh Windows holds and installers look for.
static void first_values(void) {
  char *p = on_disk("HKLM", NULL); int there = is_dir(p); free(p); if (there) return;
  char *k = on_disk("HKLM/Software/Classes", NULL); make_dirs(k); free(k); k = on_disk("HKCU/Software", NULL); make_dirs(k); free(k);
  #define NOW "Microsoft\\Windows\\CurrentVersion"
  #define NT "Microsoft\\Windows NT\\CurrentVersion"
  static const char *const set[][4] = { // key, name, value in the 64-bit half, value in the 32-bit half
    {NOW, "ProgramFilesDir", "C:\\Program Files", "C:\\Program Files (x86)"}, {NOW, "CommonFilesDir", "C:\\Program Files\\Common Files", "C:\\Program Files (x86)\\Common Files"}, {NOW, "ProgramFilesDir (x86)", "C:\\Program Files (x86)", NULL}, {NOW, "CommonFilesDir (x86)", "C:\\Program Files (x86)\\Common Files", NULL},
    {NOW, "ProgramW6432Dir", "C:\\Program Files", NULL}, {NOW, "CommonW6432Dir", "C:\\Program Files\\Common Files", NULL}, {NT, "ProductName", "Windows 10 Pro", NULL}, {NT, "CurrentVersion", "6.3", NULL}, {NT, "CurrentBuild", "19045", NULL}, {NT, "CurrentBuildNumber", "19045", NULL}, {NT, "SystemRoot", "C:\\Windows", NULL}};
  for (size_t i = 0; i < sizeof set / sizeof *set; i++) for (int half = 0; half < 2; half++) {
    char key[200]; snprintf(key, sizeof key, "Software\\%s%s", half ? "Wow6432Node\\" : "", set[i][0]); H h; if (open_key((H)0x80000002, key, WOW64_64, 1, &h, NULL)) continue;
    u16 *w = dup16(half && set[i][3] ? set[i][3] : set[i][2]); write_value(h, NULL, set[i][1], 1, w, (u32)(wlen(w) + 1) * 2); free(w); RegCloseKey_(h);
  }
}
void registry_init(void) {
  theme_values();
  char lock[PATH_MAX]; snprintf(lock, sizeof lock, "%s/registry.lock", home); int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd >= 0) flock(fd, LOCK_EX); // programs that start together wait until the first has written it all
  first_values();
  if (fd >= 0) close(fd);
}

// ---------- rights: WinRun has no Windows users, so a program only learns that it cannot raise its rights ----------
// The user's SID: S-1-5-21-1000-2000-3000-(1000 + the Mac's number for the user).
void user_numbers(void *out) { u32 sub[5] = {21, 1000, 2000, 3000, 1000 + getuid()}; memcpy(out, sub, 20); }
// The program asks who it runs as: one person, who is not an administrator. 1 the user, 2 the groups, 18 kind of elevation, 20 elevated.
static u32 WIN GetTokenInformation_(H t, u32 kind, void *out, u32 cap, u32 *need_) {
  u32 size = kind == 1 ? (is32 ? 8 : 16) + 28 : kind == 2 ? (is32 ? 12 : 24) + 16 : kind == 18 || kind == 20 ? 4 : 0; if (!size) return fail(87);
  if (need_) *need_ = size; if (cap < size) return fail(122);
  if (kind == 2) { // one group, BUILTIN\Users, so not Administrators
    static const u8 users[16] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 33, 2, 0, 0}; u8 *at = (u8 *)out + size - 16; memset(out, 0, size); memcpy(at, users, 16); *(u32 *)out = 1; putp((u8 *)out + (is32 ? 4 : 8), 0, (u64)at); *(u32 *)((u8 *)out + (is32 ? 8 : 16)) = 7; return 1; }
  if (kind != 1) { *(u32 *)out = kind == 18; return 1; }
  u8 *sid = (u8 *)out + size - 28; static const u8 head[8] = {1, 5, 0, 0, 0, 0, 0, 5}; memset(out, 0, size); memcpy(sid, head, 8); user_numbers(sid + 8); putp(out, 0, (u64)sid); return 1;
}
static u32 WIN OpenProcessToken_(H p, u32 access, H *out) { *out = handle_for_fd(open("/dev/null", O_RDONLY | O_CLOEXEC)); return 1; }
static u32 WIN LookupPrivilegeValueW_(const u16 *sys, const u16 *name, void *out) { return fail(1313); }
static u32 WIN LookupPrivilegeValueA_(const char *sys, const char *name, void *out) { return fail(1313); }
static u32 WIN AdjustTokenPrivileges_(H t, u32 off, void *now, u32 n, void *old, u32 *len) { return fail(5); }
static u32 WIN SetFileSecurityW_(const u16 *name, u32 what, void *sd) { return 1; } // shortcut: Windows access lists are not kept. Files belong to the Mac user
static u32 WIN InitializeSecurityDescriptor_(void *sd, u32 rev) { memset(sd, 0, is32 ? 20 : 40); *(u8 *)sd = 1; return 1; }
static u32 WIN SetSecurityDescriptorDacl_(void *sd, u32 there, void *acl, u32 dflt) { return 1; }
static u32 WIN GetUserNameW_(u16 *out, u32 *n) { char *u = env_get("USERNAME"); u16 *w = dup16(u ? u : "user"); u32 len = (u32)wlen(w) + 1, r = 1; if (!out || *n < len) r = fail(122); else memcpy(out, w, len * 2); *n = len; free(w); return r; }
static u32 WIN GetUserNameA_(char *out, u32 *n) { char *u = env_get("USERNAME"); if (!u) u = "user"; u32 len = (u32)strlen(u) + 1, r = 1; if (!out || *n < len) r = fail(122); else memcpy(out, u, len); *n = len; return r; }

static u32 WIN OpenThreadToken_(H thread, u32 access, u32 as_self, H *out) { *out = NULL; return fail(1008); } // no thread acts for somebody else
static u32 WIN GetUserProfileDirectoryW_(H token, u16 *out, u32 *n) {
  char *home = env_get("USERPROFILE"); u16 *w = dup16(home ? home : "C:\\"); u32 len = (u32)wlen(w) + 1, r = 1; if (!out || *n < len) r = fail(122); else memcpy(out, w, len * 2); *n = len; free(w); return r;
}
static u32 WIN GetFileSecurityW_(const u16 *name, u32 what, void *sd, u32 cap, u32 *need_) { return fail(50); } // Windows access lists are not kept
#define F(n) {#n, (void *)n##_, #n "_"}
#define AW(n) {#n "A", (void *)n##A_, #n "A_"}, {#n "W", (void *)n##W_, #n "W_"}
// ---------- the short ways of shlwapi ----------
static u32 WIN SHGetValueW_(H key, const u16 *sub, const u16 *name, u32 *type, void *data, u32 *len) {
  H k; u32 e = RegOpenKeyExW_(key, sub, 0, 0x20019, &k); if (e) return e; e = RegQueryValueExW_(k, name, NULL, type, data, len); RegCloseKey_(k); return e;
}
static u32 WIN SHSetValueW_(H key, const u16 *sub, const u16 *name, u32 type, const void *data, u32 len) {
  H k; u32 e = RegCreateKeyExW_(key, sub, 0, NULL, 0, 0xF003F, NULL, &k, NULL); if (e) return e; e = RegSetValueExW_(k, name, 0, type, data, len); RegCloseKey_(k); return e;
}
static u32 WIN SHDeleteValueW_(H key, const u16 *sub, const u16 *name) {
  H k; u32 e = RegOpenKeyExW_(key, sub, 0, 2, &k); if (e) return e; e = RegDeleteValueW_(k, name); RegCloseKey_(k); return e;
}

const Export registry_exports[] = {F(SHGetValueW), F(SHSetValueW), F(SHDeleteValueW),
  
  F(RegCloseKey), AW(RegQueryValueEx), AW(RegGetValue), AW(RegSetValueEx), F(RegSetKeyValueW), AW(RegDeleteValue), AW(RegOpenKeyEx), AW(RegOpenKey), AW(RegCreateKeyEx), AW(RegCreateKey), F(RegOpenCurrentUser), AW(RegEnumKeyEx), AW(RegEnumKey), AW(RegEnumValue), AW(RegQueryInfoKey),
  AW(RegDeleteKey), AW(RegDeleteKeyEx), AW(RegDeleteTree), F(RegFlushKey), F(RegNotifyChangeKeyValue),
  F(RegQueryValueW), F(GetTokenInformation), F(OpenThreadToken), F(GetUserProfileDirectoryW), F(OpenProcessToken), F(LookupPrivilegeValueA), F(LookupPrivilegeValueW), F(SHDeleteKeyA), F(SHDeleteKeyW), F(AdjustTokenPrivileges), F(GetFileSecurityW), F(SetFileSecurityW), F(InitializeSecurityDescriptor), F(SetSecurityDescriptorDacl), AW(GetUserName), {NULL, NULL, NULL}};
