// Our versions of the KERNEL32, USER32 and SHLWAPI functions.
#include <CoreServices/CoreServices.h>
#include <fts.h>
#include "engine.h"
#include <sys/mount.h>
#include <sys/file.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <malloc/malloc.h>
#include <signal.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <wctype.h>

// ---------- text ----------
size_t wlen(const u16 *s) { size_t n = 0; while (s[n]) n++; return n; }

static _Thread_local int bad_text; // set by to16 when the input was not valid UTF-8
size_t to16(const char *in, size_t n, u16 *out, size_t cap) {
  const u8 *s = (const u8 *)in; size_t o = 0; bad_text = 0;
  for (size_t i = 0; i < n;) {
    u32 c = s[i], len = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
    if (len > 1) c &= 0x7F >> len;
    for (u32 k = 1; k < len; k++) {
      if (i + k >= n || (s[i + k] & 0xC0) != 0x80) { len = 0; break; }
      c = c << 6 | (s[i + k] & 0x3F);
    }
    if (!len || (len == 3 && (c < 0x800 || (c >= 0xD800 && c < 0xE000))) || (len == 4 && (c < 0x10000 || c > 0x10FFFF))) { c = 0xFFFD; len = 1; bad_text = 1; }
    i += len;
    if (c >= 0x10000) {
      if (o < cap) out[o] = (u16)(0xD800 + ((c - 0x10000) >> 10));
      if (o + 1 < cap) out[o + 1] = 0xDC00 + ((c - 0x10000) & 0x3FF);
      o += 2;
    } else { if (o < cap) out[o] = (u16)c; o++; }
  }
  return o;
}

size_t to8(const u16 *s, size_t n, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    u32 c = s[i], b[4]; int len;
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
    else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
    if (c < 0x80) { b[0] = c; len = 1; }
    else if (c < 0x800) { b[0] = 0xC0 | c >> 6; b[1] = 0x80 | (c & 63); len = 2; }
    else if (c < 0x10000) { b[0] = 0xE0 | c >> 12; b[1] = 0x80 | (c >> 6 & 63); b[2] = 0x80 | (c & 63); len = 3; }
    else { b[0] = 0xF0 | c >> 18; b[1] = 0x80 | (c >> 12 & 63); b[2] = 0x80 | (c >> 6 & 63); b[3] = 0x80 | (c & 63); len = 4; }
    for (int k = 0; k < len; k++, o++) if (o < cap) out[o] = (char)b[k];
  }
  return o;
}
u16 *dup16(const char *s) { size_t n = strlen(s) + 1, m = to16(s, n, NULL, 0); u16 *w = need(malloc(m * 2)); to16(s, n, w, m); return w; }
char *dup8(const u16 *s) { size_t n = wlen(s) + 1, m = to8(s, n, NULL, 0); char *a = need(malloc(m)); to8(s, n, a, m); return a; }
#define A8(s) ((s) ? dup8(s) : NULL)
char *give8(const char *s) { size_t n = strlen(s) + 1; return memcpy(need(mem_alloc(n, 0)), s, n); }
u16 *give16(const char *s) { size_t n = strlen(s) + 1, m = to16(s, n, NULL, 0); u16 *w = need(mem_alloc(m * 2, 0)); to16(s, n, w, m); return w; }

// Windows size rule: the length without the end mark when it fits, else the size needed with it.
static u32 put_w(const char *s, u16 *out, u32 cap) {
  size_t n = to16(s, strlen(s) + 1, NULL, 0); if (n > cap || !out) { last_error = 122; return (u32)n; }
  to16(s, strlen(s) + 1, out, cap); return (u32)n - 1;
}
static u32 put_a(const char *s, char *out, u32 cap) { size_t n = strlen(s) + 1; if (n > cap || !out) { last_error = 122; return (u32)n; } memcpy(out, s, n); return (u32)n - 1; }

// ---------- errors ----------
u32 err_from(int e) {
  switch (e) {
    case 0: return 0; case ENOENT: return 2; case ENOTDIR: return 3; case EMFILE: return 4; case EACCES: case EPERM: case EISDIR: case EROFS: return 5;
    case EBADF: return 6; case ENOMEM: return 8; case EXDEV: return 17; case EEXIST: return 80; case EINVAL: return 87; case EPIPE: return 109; case ENOSPC: return 112;
    case ENOTEMPTY: return 145; case ENAMETOOLONG: return 206; default: return 31;
  }
}
u32 fail(u32 code) { last_error = code; return 0; }
static u32 ok(int r) { return r ? fail(err_from(errno)) : 1; }
static u32 ok_path(int r, const char *p) { // Windows tells "no such file" from "no such folder", and programs create folders on the second
  u32 e = r ? err_from(errno) : 0; if (!r) return 1;
  if (e == 2) { const char *cut = strrchr(p, '/'); char dir[PATH_MAX]; struct stat st; if (cut && cut != p) { snprintf(dir, sizeof dir, "%.*s", (int)(cut - p), p); if (stat(dir, &st) || !S_ISDIR(st.st_mode)) e = 3; } }
  return fail(e);
}
static u32 WIN GetLastError_(void) { return last_error; }
static void WIN SetLastError_(u32 e) { last_error = e; }

static char *message(u32 flags, u32 id) {
  static const struct { u32 id; const char *t; } known[] = {
    {0, "The operation completed successfully."}, {1, "Incorrect function."}, {2, "The system cannot find the file specified."}, {3, "The system cannot find the path specified."},
    {4, "The system cannot open the file."}, {5, "Access is denied."}, {6, "The handle is invalid."}, {8, "Not enough memory resources are available to process this command."},
    {31, "A device attached to the system is not functioning."}, {38, "Reached the end of the file."}, {80, "The file exists."}, {87, "The parameter is incorrect."}, {109, "The pipe has been ended."},
    {112, "There is not enough space on the disk."}, {122, "The data area passed to a system call is too small."}, {126, "The specified module could not be found."},
    {127, "The specified procedure could not be found."}, {145, "The directory is not empty."}, {183, "Cannot create a file when that file already exists."},
    {193, "This is not a valid Windows program."}, {203, "The system could not find the environment option that was entered."}};
  if (!(flags & 0x1000)) { fail(87); return NULL; } // only system messages
  if (id >> 16 == 0x8007) id &= 0xFFFF; // an HRESULT that carries a Windows error
  char *r = NULL; for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (known[i].id == id) asprintf(&r, "%s\r\n", known[i].t);
  if (!r) asprintf(&r, "Windows error %u.\r\n", id);
  return need(r);
}
static u32 WIN FormatMessageW_(u32 flags, void *src, u32 id, u32 lang, u16 *out, u32 cap, void *args) {
  char *t = message(flags, id); if (!t) return 0;
  u32 n; if (flags & 0x100) { u16 *w = give16(t); putp(out, 0, (u64)w); n = (u32)wlen(w); } else { n = put_w(t, out, cap); if (n >= cap) n = 0; }
  free(t); return n;
}
static u32 WIN FormatMessageA_(u32 flags, void *src, u32 id, u32 lang, char *out, u32 cap, void *args) {
  char *t = message(flags, id); if (!t) return 0;
  u32 n; if (flags & 0x100) { putp(out, 0, (u64)give8(t)); n = (u32)strlen(t); } else { n = put_a(t, out, cap); if (n >= cap) n = 0; }
  free(t); return n;
}

// ---------- paths: Windows sees the whole Mac disk as drive Z:, and a folder of its own as drive C: ----------
static char c_drive[PATH_MAX]; char home[PATH_MAX];
void drives_init(void) { // Windows programs install here. WINRUN_HOME moves it, for tests
  const char *h = getenv("WINRUN_HOME"), *user = getenv("HOME"); char *p; if (h && *h) asprintf(&p, "%s", h); else asprintf(&p, "%s/Library/Application Support/WinRun", user ? user : "/tmp"); need(p);
  mkdir(p, 0755); if (!realpath(p, home)) strlcpy(home, p, sizeof home); free(p); snprintf(c_drive, sizeof c_drive, "%s/C", home);
  static const char *const dirs[] = {"", "/Windows", "/Windows/System32", "/Windows/SysWOW64", "/Windows/Temp", "/Windows/Fonts", "/Program Files", "/Program Files/Common Files", "/Program Files (x86)", "/Program Files (x86)/Common Files", "/ProgramData", "/Users", "/Users/Public", "/Users/Public/Desktop"};
  for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) { asprintf(&p, "%s%s", c_drive, dirs[i]); mkdir(need(p), 0755); free(p); }
}
char *mac_path(const char *win) {
  char *p = need(strdup(win)), *s = p;
  for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
  if (!strncmp(s, "//?/", 4)) s += 4;
  const char *special = !strcasecmp(s, "NUL") ? "/dev/null" : !strcasecmp(s, "CONIN$") || !strcasecmp(s, "CONOUT$") || !strcasecmp(s, "CON") ? "/dev/tty" : NULL;
  if (!special && s[0] && s[1] == ':' && (s[0] | 32) == 'c') { char *r; asprintf(&r, "%s%s%s", c_drive, s[2] && s[2] != '/' ? "/" : "", s + 2); free(p); return need(r); }
  if (s[0] && s[1] == ':') s = (s[0] | 32) == 'z' ? (s[2] ? s + 2 : ".") : ""; // other drives do not exist
  char *r = need(strdup(special ? special : s)); free(p); return r;
}
char *win_path(const char *mac) {
  char *p; size_t n = strlen(c_drive); int c = n && !strncmp(mac, c_drive, n) && (mac[n] == '/' || !mac[n]);
  asprintf(&p, "%s%s", c ? "C:" : *mac == '/' ? "Z:" : "", c ? mac[n] ? mac + n : "/" : mac); need(p);
  for (char *c = p; *c; c++) if (*c == '/') *c = '\\';
  return p;
}
// Makes a complete Windows path without "." and ".." parts.
char *full_path(const char *win) {
  char cwd[PATH_MAX], drive = 'Z', *s, *p = need(strdup(win)); for (char *c = p; *c; c++) if (*c == '/') *c = '\\';
  char *in = !strncmp(p, "\\\\?\\", 4) ? p + 4 : p; if (*in && in[1] == ':') { drive = *in; in += 2; }
  if (*in == '\\') s = need(strdup(in)); else { char *w = win_path(getcwd(cwd, sizeof cwd) ? cwd : "/"); if (in == p || in == p + 4 || (*w | 32) == (drive | 32)) { drive = *w; asprintf(&s, "%s\\%s", w + 2, in); } else asprintf(&s, "\\%s", in); need(s); free(w); }
  int tail = *in && in[strlen(in) - 1] == '\\'; char *out = need(malloc(strlen(s) + 5)), *root = out + 2, *o = root, *rest = s, *part; out[0] = drive; out[1] = ':';
  while ((part = strsep(&rest, "\\"))) {
    if (!*part || !strcmp(part, ".")) continue;
    if (!strcmp(part, "..")) { while (o > root && *--o != '\\'); continue; }
    *o++ = '\\'; o = stpcpy(o, part);
  }
  if (o == root || tail) *o++ = '\\';
  *o = 0; free(s); free(p); return out;
}

// ---------- environment: Windows names ignore case ----------
static pthread_mutex_t env_lock = PTHREAD_MUTEX_INITIALIZER;
static const char *env_name(const char *name) { // the name as stored
  size_t n = strlen(name); static _Thread_local char found[256];
  for (char **e = environ; *e; e++) if (!strncasecmp(*e, name, n) && (*e)[n] == '=' && n < sizeof found) { memcpy(found, *e, n); found[n] = 0; return found; }
  return name;
}
static char *drives[26]; // "=C:" and so on, where the C runtime notes the folder of each drive. A Mac variable cannot have such a name
static int drive_var(const char *k) { return k[0] == '=' && isalpha((u8)k[1]) && k[2] == ':' && !k[3] ? toupper((u8)k[1]) - 'A' : -1; }
char *env_get(const char *name) { int d = drive_var(name); pthread_mutex_lock(&env_lock); char *v = d >= 0 ? drives[d] : getenv(env_name(name)); pthread_mutex_unlock(&env_lock); return v; }
int env_set(const char *name, const char *value) {
  int d = drive_var(name); if (d >= 0) { pthread_mutex_lock(&env_lock); free(drives[d]); drives[d] = value ? need(strdup(value)) : NULL; pthread_mutex_unlock(&env_lock); return 0; }
  pthread_mutex_lock(&env_lock); const char *k = env_name(name); int r = value ? setenv(k, value, 1) : unsetenv(k); pthread_mutex_unlock(&env_lock); return r;
}
void env_init(void) {
  setenv("ProgramFiles", is32 ? "C:\\Program Files (x86)" : "C:\\Program Files", 1); setenv("CommonProgramFiles", is32 ? "C:\\Program Files (x86)\\Common Files" : "C:\\Program Files\\Common Files", 1); setenv("PROCESSOR_ARCHITECTURE", is32 ? "x86" : "AMD64", 1); if (is32) setenv("PROCESSOR_ARCHITEW6432", "AMD64", 1); else unsetenv("PROCESSOR_ARCHITEW6432");
  if (getenv("SystemRoot")) return; // a parent engine did this already
  static const char *const set[][2] = {{"SystemDrive", "C:"}, {"ProgramData", "C:\\ProgramData"}, {"ALLUSERSPROFILE", "C:\\ProgramData"}, {"PUBLIC", "C:\\Users\\Public"}, {"ProgramW6432", "C:\\Program Files"}, {"ProgramFiles(x86)", "C:\\Program Files (x86)"}, {"CommonProgramW6432", "C:\\Program Files\\Common Files"}, {"CommonProgramFiles(x86)", "C:\\Program Files (x86)\\Common Files"}, {"ComSpec", "C:\\Windows\\System32\\cmd.exe"}};
  for (size_t i = 0; i < sizeof set / sizeof *set; i++) setenv(set[i][0], set[i][1], 1);
  const char *old = getenv("PATH"); char *path = strdup(old ? old : ""), *rest = need(path), *dir, *all = need(strdup(""));
  while ((dir = strsep(&rest, ":"))) if (*dir) { char *w = win_path(dir), *t; asprintf(&t, "%s%s%s", all, *all ? ";" : "", w); free(all); free(w); all = need(t); }
  setenv("PATH", all, 1); free(all); free(path);
  const char *from[][2] = {{"USERPROFILE", "HOME"}, {"TEMP", "TMPDIR"}, {"TMP", "TMPDIR"}};
  for (int i = 0; i < 3; i++) { char *w = win_path(getenv(from[i][1]) ? getenv(from[i][1]) : "/tmp"); size_t n = strlen(w); if (n > 3 && w[n - 1] == '\\') w[n - 1] = 0; setenv(from[i][0], w, 0); free(w); }
  setenv("USERNAME", getenv("USER") ? getenv("USER") : "user", 0); static const char *const own[][2] = {{"APPDATA", "Roaming"}, {"LOCALAPPDATA", "Local"}};
  for (int i = 0; i < 2; i++) { char *app; asprintf(&app, "C:\\Users\\%s\\AppData\\%s", getenv("USERNAME"), own[i][1]); setenv(own[i][0], need(app), 0); char *m = mac_path(app); mkpath_np(m, 0755); free(m); free(app); } // settings of programs stay on drive C: setenv("OS", "Windows_NT", 0); setenv("PATHEXT", ".EXE", 0);
  char cpus[12]; snprintf(cpus, sizeof cpus, "%ld", sysconf(_SC_NPROCESSORS_ONLN)); setenv("NUMBER_OF_PROCESSORS", cpus, 0);
  setenv("windir", "C:\\Windows", 0); setenv("SystemRoot", "C:\\Windows", 1);
}
static char *WIN GetEnvironmentStrings_(void) {
  size_t n = 1; for (char **e = environ; *e; e++) n += strlen(*e) + 1;
  char *b = need(mem_alloc(n + 1, 1)), *p = b; for (char **e = environ; *e; e++) p = stpcpy(p, *e) + 1;
  return b;
}
static u16 *WIN GetEnvironmentStringsW_(void) {
  char *a = GetEnvironmentStrings_(); size_t n = 0; while (a[n]) n += strlen(a + n) + 1; n++;
  size_t m = to16(a, n, NULL, 0); u16 *w = need(mem_alloc(m * 2 + 2, 1)); to16(a, n, w, m); mem_free(a); return w;
}
static u32 WIN FreeEnvironmentStrings_(void *p) { mem_free(p); return 1; }
static u32 WIN SetEnvironmentVariableA_(const char *k, const char *v) { return env_set(k, v) ? fail(87) : 1; }
static u32 WIN SetEnvironmentVariableW_(const u16 *k, const u16 *v) { char *a = dup8(k), *b = A8(v); u32 r = SetEnvironmentVariableA_(a, b); free(a); free(b); return r; }
static u32 WIN GetEnvironmentVariableA_(const char *k, char *out, u32 cap) { char *v = env_get(k); return v ? put_a(v, out, cap) : fail(203); }
static u32 WIN GetEnvironmentVariableW_(const u16 *k, u16 *out, u32 cap) { char *a = dup8(k), *v = env_get(a); free(a); return v ? put_w(v, out, cap) : fail(203); }
static u32 WIN ExpandEnvironmentStringsW_(const u16 *in, u16 *out, u32 cap) {
  char *s = dup8(in), *r = need(strdup("")), *c = s, *t;
  while (*c) {
    char *end = *c == '%' ? strchr(c + 1, '%') : NULL, *v = NULL;
    if (end) { *end = 0; v = env_get(c + 1); *end = '%'; }
    if (v) { asprintf(&t, "%s%s", r, v); c = end + 1; } else { size_t n = 1 + strcspn(c + 1, "%"); asprintf(&t, "%s%.*s", r, (int)n, c); c += n; }
    free(r); r = need(t);
  }
  u32 n = put_w(r, out, cap); free(s); free(r); return n < cap && out ? n + 1 : n;
}
static u32 WIN ExpandEnvironmentStringsA_(const char *in, char *out, u32 cap) {
  u16 *w = dup16(in), *big = need(malloc(65536)); u32 n = ExpandEnvironmentStringsW_(w, big, 32768); char *s = dup8(n && n <= 32768 ? big : w); u32 size = (u32)strlen(s) + 1;
  if (out && size <= cap) memcpy(out, s, size);
  free(s); free(w); free(big); return size;
}

// ---------- handles and waiting ----------
enum { ANY, FD, PROC, THREAD, EVENT, MUTEX, SEM, JOB, FIND, MAP, PORT, TIMER };
typedef struct Obj {
  int kind, refs, fd, peer, on, manual, own_stdio, abandoned, killed, conin; i32 count, max; u32 code, access; pid_t pid; char *remove; Thread *owner;
  void *fn, *param; Thread *thread; pthread_t pt; int suspended; char *dir, **names, *name; int name_count, name_next; u64 size, stack; struct Apc *apcs; struct Watch *watch;
  struct Obj *port; u64 key; struct Packet *packets; // a file whose finished reads and writes go to a completion port, and the port's queue
  char *share; u32 *flag; // a name other programs can find: its file, and for an event the state in that file
  Pipe *np; // one end of a named pipe (pipe.c), which keeps its own connection: fd stays -1
} Obj; // apcs: calls that a thread makes when it waits. watch: a folder whose changes the program wants to hear
#define MAX_HANDLES 65536
static Obj *handles[MAX_HANDLES]; static u64 std_handle[3];
static pthread_mutex_t big = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t changed = PTHREAD_COND_INITIALIZER; // guard every Obj

static Obj *new_obj(int kind) { Obj *o = need(calloc(1, sizeof *o)); o->kind = kind; o->fd = -1; return o; }
static H add_locked(Obj *o) { // takes one reference; big is held
  static int next = 1;
  for (int k = 0; k < MAX_HANDLES; k++) { int i = next; next = next + 1 == MAX_HANDLES ? 1 : next + 1; if (!handles[i]) { handles[i] = o; o->refs++; return (H)(i * 4ull); } }
  die("this program opened too many files or objects");
}
static H add_handle(Obj *o) { pthread_mutex_lock(&big); H h = add_locked(o); pthread_mutex_unlock(&big); return h; }
static void end_watch(Obj *o);
typedef struct Packet { struct Packet *next; u32 n, status; u64 key, ov; } Packet; // one finished operation that waits at a completion port
static void set_event(Obj *o, int on) { o->on = on; if (o->flag) __atomic_store_n(o->flag, on != 0, __ATOMIC_SEQ_CST); } // big is held
static void drop(Obj *o) { // big is held
  if (--o->refs) return;
  if (o->flag) munmap(o->flag, 8);
  if (o->share) { if (!flock(o->fd, LOCK_EX | LOCK_NB)) unlink(o->share); free(o->share); } // the last one out takes the file along
  if (o->watch) end_watch(o);
  if (o->np) pipe_close(o->np);
  if (o->port) drop(o->port);
  for (Packet *p; (p = o->packets);) { o->packets = p->next; free(p); }
  if (o->fd >= 0 && !o->own_stdio) close(o->fd);
  if (o->peer) close(o->peer - 1);
  if (o->remove) { if (unlink(o->remove)) rmdir(o->remove); free(o->remove); }
  for (int i = 0; i < o->name_count; i++) free(o->names[i]);
  free(o->names); free(o->name); free(o->dir); free(o);
}
static Obj *me(void) { if (!self->obj) { Obj *o = new_obj(THREAD); o->refs = 1; o->thread = self; self->obj = o; } return self->obj; } // the first thread gets its object when somebody asks for it
static Obj *peek(H h, int kind) { // big is held
  u64 i = (u64)h / 4; Obj *o = (u64)h % 4 || i < 1 || i >= MAX_HANDLES ? NULL : handles[i];
  if (h == (H)-2) o = me(); // "this thread"
  if (!o || (kind && o->kind != kind)) { last_error = 6; return NULL; }
  return o;
}
static Obj *get(H h, int kind) { pthread_mutex_lock(&big); Obj *o = peek(h, kind); pthread_mutex_unlock(&big); return o; }
int fd_of(H h) { Obj *o = get(h, FD); return !o ? -1 : o->np ? pipe_fd(o->np) : o->fd; }
H pipe_handle(Pipe *p) { Obj *o = new_obj(FD); o->np = p; return add_handle(o); }
Pipe *pipe_of(H h) { // with a reference for the caller. last_error stays as it is
  pthread_mutex_lock(&big); u64 i = (u64)h / 4; Obj *o = (u64)h % 4 || !i || i >= MAX_HANDLES ? NULL : handles[i]; Pipe *p = o && o->kind == FD ? o->np : NULL; if (p) pipe_hold(p); pthread_mutex_unlock(&big); return p;
}
H handle_for_fd(int fd) { Obj *o = new_obj(FD); o->fd = fd; o->own_stdio = fd < 3; return add_handle(o); }

u32 WIN CloseHandle_(H h) {
  if (h == INVALID || h == (H)-2) return 1;
  pthread_mutex_lock(&big); Obj *o = peek(h, ANY); if (o) { handles[(u64)h / 4] = NULL; if (o->kind == PORT) { o->killed = 1; pthread_cond_broadcast(&changed); } drop(o); } pthread_mutex_unlock(&big); return o != NULL;
}
static u32 WIN DuplicateHandle_(H from, H h, H to, H *out, u32 access, u32 inherit, u32 options) {
  if (from != INVALID || to != INVALID) die("sharing handles with another process is not supported yet");
  if (h == INVALID) { *out = INVALID; return 1; }
  Obj *o = get(h, ANY); if (!o) return 0;
  *out = add_handle(o); if (options & 1) CloseHandle_(h);
  return 1;
}
static H WIN GetStdHandle_(u32 which) { u32 i = (u32)(-10 - (i32)which); if (i > 2) { last_error = 6; return INVALID; } return (H)std_handle[i]; }
static u32 WIN SetStdHandle_(u32 which, H h) { u32 i = (u32)(-10 - (i32)which); if (i > 2) return fail(6); std_handle[i] = (u64)h; return 1; }
static u32 WIN SetHandleInformation_(H h, u32 mask, u32 flags) { return 1; }
static u32 WIN GetHandleInformation_(H h, u32 *flags) { *flags = 0; return get(h, ANY) != NULL; }

static int asked(Obj *o);
static u64 now_ns(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (u64)t.tv_sec * 1000000000 + (u64)t.tv_nsec; }
static int keys_ready(Obj *o); static int is_keyboard(Obj *o);
static int ready(Obj *o) {
  switch (o->kind) {
    case FD: return is_keyboard(o) ? keys_ready(o) : !asked(o); case PROC: case THREAD: return o->on; case EVENT: return o->flag ? (int)__atomic_load_n(o->flag, __ATOMIC_SEQ_CST) : o->on;
    case SEM: return o->count > 0;
    case MUTEX: return !o->owner || o->owner == self;
    case TIMER: { // size: when it is due, max: the period in milliseconds, count: it is running
      u64 now = now_ns(), period = (u64)o->max * 1000000;
      if (o->count && now >= o->size) { o->on = 1; if (period) o->size += period * ((now - o->size) / period + 1); else o->count = 0; }
      return o->on;
    }
    default: return 1;
  }
}
static u32 take(Obj *o) { // 0x80 when the thread that held the mutex has ended
  u32 r = o->abandoned ? 0x80 : 0; o->abandoned = 0;
  if ((o->kind == EVENT || o->kind == TIMER) && !o->manual) set_event(o, 0); // shortcut: two programs waiting on one shared auto-reset event may both be let through
  if (o->kind == SEM) o->count--;
  if (o->kind == MUTEX) { o->owner = self; o->count++; }
  return r;
}
static void deadline(struct timespec *t, u32 ms) { clock_gettime(CLOCK_REALTIME, t); t->tv_sec += ms / 1000; t->tv_nsec += ms % 1000 * 1000000L; if (t->tv_nsec >= 1000000000) { t->tv_sec++; t->tv_nsec -= 1000000000; } }
static int wait_until(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t) { return t ? pthread_cond_timedwait(c, m, t) : pthread_cond_wait(c, m); }

// Calls that wait in a thread until it waits too, and says that it may be disturbed ("alertable").
typedef struct Apc { struct Apc *next; void *fn; int n; u64 v[3]; } Apc;
static void add_apc(Obj *o, void *fn, int n, u64 a, u64 b, u64 c) { Apc *x = need(malloc(sizeof *x)); *x = (Apc){NULL, fn, n, {a, b, c}}; Apc **p = &o->apcs; while (*p) p = &(*p)->next; *p = x; pthread_cond_broadcast(&changed); } // big is held
static int run_apcs(void) { // big is held, but not while they run
  Obj *o = self->obj; int n = 0; for (Apc *x; o && (x = o->apcs); n++) { o->apcs = x->next; pthread_mutex_unlock(&big); if (x->n == 1) CALL(x->fn, x->v[0]); else CALL(x->fn, x->v[0], x->v[1], x->v[2]); free(x); pthread_mutex_lock(&big); } return n;
}
static u32 WIN QueueUserAPC_(void *fn, H thread, u64 value) { pthread_mutex_lock(&big); Obj *o = peek(thread, THREAD); if (o && o->on) { o = NULL; last_error = 31; } if (o) add_apc(o, fn, 1, value, 0, 0); pthread_mutex_unlock(&big); return o != NULL; }

Obj *apc_target(void) { pthread_mutex_lock(&big); Obj *o = me(); o->refs++; pthread_mutex_unlock(&big); return o; } // this thread, for a call that another one queues
void apc_post(Obj *o, void *routine, u32 error, u32 n, void *ov) { pthread_mutex_lock(&big); add_apc(o, routine, 3, error, n, (u64)ov); drop(o); pthread_mutex_unlock(&big); }

static u32 wait_for(u32 n, const H *h, u32 all, u32 ms, u32 alertable) {
  Obj *o[64]; struct timespec t; u32 r = 258; if (!n || n > 64) { last_error = 87; return ~0u; }
  if (ms != ~0u) deadline(&t, ms);
  pthread_mutex_lock(&big);
  for (u32 i = 0; i < n; i++) if (!(o[i] = peek(h[i], ANY))) { pthread_mutex_unlock(&big); return ~0u; }
  for (u32 i = 0; i < n; i++) o[i]->refs++;
  for (int late = 0;;) {
    u32 k = 0, first = n; for (u32 i = 0; i < n; i++) if (ready(o[i])) { k++; if (first == n) first = i; }
    if (all ? k == n : k > 0) { r = 0; if (all) for (u32 i = 0; i < n; i++) r |= take(o[i]); else r = first + take(o[first]); break; }
    if (alertable && run_apcs()) { r = 0xC0; break; }
    if (late) break;
    u64 until = ms == ~0u ? ~0ull : (u64)t.tv_sec * 1000000000 + (u64)t.tv_nsec; int timer = 0;
    for (u32 i = 0; i < n; i++) if (o[i]->kind == TIMER && o[i]->count && o[i]->size < until) { until = o[i]->size; timer = 1; } // wake up when a timer is due
    for (u32 i = 0; i < n; i++) if ((o[i]->flag || (o[i]->kind == FD && is_keyboard(o[i]))) && now_ns() + 10000000 < until) { until = now_ns() + 10000000; timer = 1; } // nothing announces a key or another program's event, so look again
    struct timespec w = {(time_t)(until / 1000000000), (long)(until % 1000000000)};
    late = wait_until(&changed, &big, until == ~0ull ? NULL : &w) == ETIMEDOUT && !timer;
  }
  for (u32 i = 0; i < n; i++) drop(o[i]);
  pthread_mutex_unlock(&big); return r;
}
static u32 WIN WaitForMultipleObjectsEx_(u32 n, const void *list, u32 all, u32 ms, u32 alertable) { H h[64]; if (n > 64) { last_error = 87; return ~0u; } for (u32 i = 0; i < n; i++) h[i] = (H)geth(list, (int)i); return wait_for(n, h, all, ms, alertable); }
static u32 WIN WaitForMultipleObjects_(u32 n, const void *list, u32 all, u32 ms) { return WaitForMultipleObjectsEx_(n, list, all, ms, 0); }
static u32 WIN WaitForSingleObject_(H h, u32 ms) { return wait_for(1, &h, 0, ms, 0); }
static u32 WIN WaitForSingleObjectEx_(H h, u32 ms, u32 alertable) { return wait_for(1, &h, 0, ms, alertable); }

// shortcut: a name is seen only inside this program; two programs that share one need memory shared between engines
static char *object_name(const void *n, int wide) { if (!n) return NULL; char *s = wide ? dup8(n) : need(strdup(n)); if (!strncmp(s, "Local\\", 6)) memmove(s, s + 6, strlen(s + 6) + 1); return s; }
static Obj *object_by_name(const char *name) { for (int i = 1; i < MAX_HANDLES; i++) if (handles[i] && handles[i]->name && !strcmp(handles[i]->name, name)) return handles[i]; return NULL; } // big is held
// A named event or memory block is also a small file in <home>/named, so that programs find each other's. Whoever uses it holds a lock on it: a file that nobody holds is left over.
// shortcut: mutexes and semaphores are still seen only inside one program, and so is memory backed by a real file
static int share_open(const char *name, int kind, int create, int *first, char **path) { // kind 0: the marker of a named pipe
  if (strlen(name) > 200) return -1;
  char dir[PATH_MAX]; snprintf(dir, sizeof dir, "%s/named", home); if (create) mkdir(dir, 0700);
  static int swept; if (create && !swept) { swept = 1; DIR *d = opendir(dir); for (struct dirent *e; d && (e = readdir(d));) { int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW); struct stat st; if (fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) && !flock(fd, LOCK_EX | LOCK_NB)) unlinkat(dirfd(d), e->d_name, 0); if (fd >= 0) close(fd); } if (d) closedir(d); }
  char *p; asprintf(&p, "%s/%c-%s", dir, kind == EVENT ? 'e' : kind == MAP ? 'm' : 'p', name); need(p); for (char *c = p + strlen(dir) + 3; *c; c++) if (*c == '/' || *c == '\\') *c = '_';
  for (;;) {
    int fd = open(p, O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT : 0), 0600); if (fd < 0) break;
    *first = !flock(fd, LOCK_EX | LOCK_NB); if (*first && !create) { unlink(p); close(fd); break; }
    if (!*first) flock(fd, LOCK_SH); // waits until whoever made it has filled it
    struct stat st; if (!fstat(fd, &st) && st.st_nlink) { *path = p; return fd; }
    close(fd); // removed while we waited
  }
  free(p); return -1;
}
int share_marker(const char *name, int create, int *first, char **path) { return share_open(name, ANY, create, first, path); }
static int share_event(Obj *o, int create) { // fills in the file and the state of a named event. 1 when another program has it already
  int first = 0; char *path = NULL; int fd = share_open(o->name, EVENT, create, &first, &path); if (fd < 0) return 0;
  u32 *v = first && ftruncate(fd, 8) ? MAP_FAILED : mmap(NULL, 8, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (v == MAP_FAILED) { close(fd); free(path); return 0; }
  if (first) { v[0] = o->on != 0; v[1] = o->manual != 0; flock(fd, LOCK_SH); } else o->manual = v[1] != 0;
  o->fd = fd; o->flag = v; o->share = path; return !first;
}
static H named(Obj *o, const void *n, int wide) { // takes o. A name that is there already gives the object that has it
  char *name = object_name(n, wide); H h = NULL; pthread_mutex_lock(&big); Obj *was = name ? object_by_name(name) : NULL;
  if (was && was->kind != o->kind) last_error = 6;
  else { h = add_locked(was ? was : o); last_error = was ? 183 : 0; if (!was) { o->name = name; name = NULL; if (o->kind == EVENT && o->name && share_event(o, 1)) last_error = 183; o = NULL; } }
  pthread_mutex_unlock(&big); free(name); if (o) { if (o->fd >= 0) close(o->fd); free(o->share); free(o); } return h;
}
static H opened(const void *n, int wide, int kind) {
  char *name = object_name(n, wide); H h = NULL; if (!name) { last_error = 87; return NULL; }
  pthread_mutex_lock(&big); Obj *o = object_by_name(name); if (o) { if (o->kind != kind) last_error = 6; else h = add_locked(o); }
  else { // another program may have it
    Obj *x = new_obj(kind); x->name = name; name = NULL; int first; struct stat st; u32 found = 0;
    if (kind == EVENT) found = share_event(x, 0);
    else if (kind == MAP && (x->fd = share_open(x->name, MAP, 0, &first, &x->share)) >= 0 && !fstat(x->fd, &st)) { x->size = (u64)st.st_size; found = 1; }
    if (found) h = add_locked(x); else { last_error = 2; name = x->name; free(x); }
  }
  pthread_mutex_unlock(&big); free(name); return h;
}
static H new_event(u32 manual, u32 on, const void *name, int wide) { Obj *o = new_obj(EVENT); o->manual = manual != 0; o->on = on != 0; return named(o, name, wide); }
static H new_mutex(u32 mine, const void *name, int wide) { Obj *o = new_obj(MUTEX); if (mine) { o->owner = self; o->count = 1; } return named(o, name, wide); }
static H new_semaphore(i32 count, i32 max, const void *name, int wide) { if (count < 0 || max < 1 || count > max) { last_error = 87; return NULL; } Obj *o = new_obj(SEM); o->count = count; o->max = max; return named(o, name, wide); }
static H WIN CreateEventW_(void *sa, u32 manual, u32 on, const u16 *name) { return new_event(manual, on, name, 1); }
static H WIN CreateEventExW_(void *sa, const u16 *name, u32 flags, u32 access) { return new_event(flags & 1, flags & 2, name, 1); }
static H WIN OpenEventW_(u32 access, u32 inherit, const u16 *name) { return opened(name, 1, EVENT); }
static H WIN CreateMutexW_(void *sa, u32 mine, const u16 *name) { return new_mutex(mine, name, 1); }
static H WIN CreateMutexExW_(void *sa, const u16 *name, u32 flags, u32 access) { return new_mutex(flags & 1, name, 1); }
static H WIN OpenMutexW_(u32 access, u32 inherit, const u16 *name) { return opened(name, 1, MUTEX); }
static H WIN CreateSemaphoreW_(void *sa, i32 count, i32 max, const u16 *name) { return new_semaphore(count, max, name, 1); }
static H WIN CreateSemaphoreExW_(void *sa, i32 count, i32 max, const u16 *name, u32 flags, u32 access) { return new_semaphore(count, max, name, 1); }
static H WIN OpenSemaphoreW_(u32 access, u32 inherit, const u16 *name) { return opened(name, 1, SEM); }
static H WIN CreateEventA_(void *sa, u32 manual, u32 on, const char *name) { return new_event(manual, on, name, 0); }
static H WIN CreateEventExA_(void *sa, const char *name, u32 flags, u32 access) { return new_event(flags & 1, flags & 2, name, 0); }
static H WIN OpenEventA_(u32 access, u32 inherit, const char *name) { return opened(name, 0, EVENT); }
static H WIN CreateMutexA_(void *sa, u32 mine, const char *name) { return new_mutex(mine, name, 0); }
static H WIN CreateMutexExA_(void *sa, const char *name, u32 flags, u32 access) { return new_mutex(flags & 1, name, 0); }
static H WIN OpenMutexA_(u32 access, u32 inherit, const char *name) { return opened(name, 0, MUTEX); }
static H WIN CreateSemaphoreA_(void *sa, i32 count, i32 max, const char *name) { return new_semaphore(count, max, name, 0); }
static H WIN CreateSemaphoreExA_(void *sa, i32 count, i32 max, const char *name, u32 flags, u32 access) { return new_semaphore(count, max, name, 0); }
static H WIN OpenSemaphoreA_(u32 access, u32 inherit, const char *name) { return opened(name, 0, SEM); }
static u32 event(H h, int on) { pthread_mutex_lock(&big); Obj *o = peek(h, EVENT); if (o) { set_event(o, on); pthread_cond_broadcast(&changed); } pthread_mutex_unlock(&big); return o != NULL; }
static u32 WIN SetEvent_(H h) { return event(h, 1); }
static u32 WIN ResetEvent_(H h) { return event(h, 0); }
static u32 WIN ReleaseMutex_(H h) {
  pthread_mutex_lock(&big); Obj *o = peek(h, MUTEX); u32 r = o != NULL;
  if (o && o->owner != self) r = fail(288); else if (o && !--o->count) { o->owner = NULL; pthread_cond_broadcast(&changed); }
  pthread_mutex_unlock(&big); return r;
}
static u32 WIN ReleaseSemaphore_(H h, i32 n, i32 *old) {
  pthread_mutex_lock(&big); Obj *o = peek(h, SEM); u32 r = o != NULL;
  if (o && (n < 1 || n > o->max - o->count)) r = fail(298); else if (o) { if (old) *old = o->count; o->count += n; pthread_cond_broadcast(&changed); }
  pthread_mutex_unlock(&big); return r;
}

// ---------- locks inside program memory ----------
// Windows locks may start as plain zeros, so the first word points to a real lock made on first use.
typedef struct { pthread_mutex_t m; pthread_cond_t c; u64 seq; int readers, writer; } Lock;
static Lock *lock_in(Lock **slot, int recursive) {
  u32 *slot32 = (u32 *)slot, was = 0; Lock *l = is32 ? (Lock *)(u64)(was = __atomic_load_n(slot32, __ATOMIC_ACQUIRE)) : __atomic_load_n(slot, __ATOMIC_ACQUIRE); if (l && !(is32 && was == ~0u)) return l; // some 32-bit programs fill in -1 themselves
  l = need(mem_alloc(sizeof *l, 1)); pthread_mutexattr_t a; pthread_mutexattr_init(&a); if (recursive) pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_init(&l->m, &a); pthread_cond_init(&l->c, NULL); Lock *none = NULL;
  if (is32) { if (__atomic_compare_exchange_n(slot32, &was, (u32)(u64)l, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return l; none = (Lock *)(u64)was; }
  else if (__atomic_compare_exchange_n(slot, &none, l, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return l;
  mem_free(l); return none;
}
static void WIN EnterCriticalSection_(Lock **cs) { pthread_mutex_lock(&lock_in(cs, 1)->m); }
static u32 WIN TryEnterCriticalSection_(Lock **cs) { return !pthread_mutex_trylock(&lock_in(cs, 1)->m); }
static void WIN LeaveCriticalSection_(Lock **cs) { pthread_mutex_unlock(&lock_in(cs, 1)->m); }
static void WIN InitializeCriticalSection_(void *cs) { memset(cs, 0, is32 ? 24 : 40); }
static void WIN DeleteCriticalSection_(Lock **cs) { u64 l = getp(cs, 0); if (l && l != 0xFFFFFFFF) mem_free((void *)l); InitializeCriticalSection_(cs); }
static u32 WIN InitializeCriticalSectionAndSpinCount_(void *cs, u32 spin) { InitializeCriticalSection_(cs); return 1; }
static u32 WIN InitializeCriticalSectionEx_(void *cs, u32 spin, u32 f) { InitializeCriticalSection_(cs); return 1; }

static u32 srw(Lock **s, int write, int try) {
  Lock *l = lock_in(s, 0); u32 r = 1; pthread_mutex_lock(&l->m);
  while (l->writer || (write && l->readers)) { if (try) { r = 0; break; } pthread_cond_wait(&l->c, &l->m); }
  if (r) { if (write) l->writer = 1; else l->readers++; }
  pthread_mutex_unlock(&l->m); return r;
}
static void srw_done(Lock **s, int write) { Lock *l = lock_in(s, 0); pthread_mutex_lock(&l->m); if (write) l->writer = 0; else l->readers--; pthread_cond_broadcast(&l->c); pthread_mutex_unlock(&l->m); }
static void WIN AcquireSRWLockExclusive_(Lock **s) { srw(s, 1, 0); }
static void WIN AcquireSRWLockShared_(Lock **s) { srw(s, 0, 0); }
static u32 WIN TryAcquireSRWLockExclusive_(Lock **s) { return srw(s, 1, 1) & 0xFF; }
static u32 WIN TryAcquireSRWLockShared_(Lock **s) { return srw(s, 0, 1) & 0xFF; }
static void WIN ReleaseSRWLockExclusive_(Lock **s) { srw_done(s, 1); }
static void WIN ReleaseSRWLockShared_(Lock **s) { srw_done(s, 0); }
static void WIN zero_word(void *s) { putp(s, 0, 0); } // InitializeSRWLock, InitializeConditionVariable, InitOnceInitialize

static u32 cv_sleep(Lock **cv, Lock **lock, u32 ms, int kind) { // kind: 0 critical section, 1 exclusive, 2 shared
  Lock *l = lock_in(cv, 0); struct timespec t; int late = 0; if (ms != ~0u) deadline(&t, ms);
  pthread_mutex_lock(&l->m); u64 seq = l->seq;
  if (!kind) LeaveCriticalSection_(lock); else srw_done(lock, kind == 1);
  while (l->seq == seq && !late) late = wait_until(&l->c, &l->m, ms == ~0u ? NULL : &t) == ETIMEDOUT;
  pthread_mutex_unlock(&l->m);
  if (!kind) EnterCriticalSection_(lock); else srw(lock, kind == 1, 0);
  return late ? fail(1460) : 1;
}
static u32 WIN SleepConditionVariableCS_(Lock **cv, Lock **cs, u32 ms) { return cv_sleep(cv, cs, ms, 0); }
static u32 WIN SleepConditionVariableSRW_(Lock **cv, Lock **s, u32 ms, u32 f) { return cv_sleep(cv, s, ms, f & 1 ? 2 : 1); }
static void WIN WakeAllConditionVariable_(Lock **cv) { Lock *l = lock_in(cv, 0); pthread_mutex_lock(&l->m); l->seq++; pthread_cond_broadcast(&l->c); pthread_mutex_unlock(&l->m); }

static pthread_mutex_t small = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t small_changed = PTHREAD_COND_INITIALIZER;
static u32 WIN WaitOnAddress_(volatile void *a, void *old, u64 n, u32 ms) {
  struct timespec t; int late = 0; if (ms != ~0u) deadline(&t, ms);
  pthread_mutex_lock(&small);
  if (!memcmp((void *)a, old, n)) late = wait_until(&small_changed, &small, ms == ~0u ? NULL : &t) == ETIMEDOUT;
  pthread_mutex_unlock(&small); return late ? fail(1460) : 1;
}
static void WIN WakeByAddress_(void *a) { pthread_mutex_lock(&small); pthread_cond_broadcast(&small_changed); pthread_mutex_unlock(&small); }

static u32 WIN InitOnceBeginInitialize_(void *once, u32 flags, u32 *pending, void **ctx) { // low bits: 0 new, 1 running, 2 done
  u32 r = 1; pthread_mutex_lock(&small);
  if (flags & 1) { if ((getp(once, 0) & 3) == 2) *pending = 0; else r = fail(31); }
  else { if (!(flags & 2)) while ((getp(once, 0) & 3) == 1) pthread_cond_wait(&small_changed, &small); *pending = (getp(once, 0) & 3) != 2; if (*pending) putp(once, 0, 1); }
  if (r && !*pending && ctx) *ctx = (void *)(getp(once, 0) & ~3ull);
  pthread_mutex_unlock(&small); return r;
}
static u32 WIN InitOnceComplete_(void *once, u32 flags, void *ctx) {
  u32 r = 1; pthread_mutex_lock(&small);
  if ((getp(once, 0) & 3) != 1) r = fail(31); else putp(once, 0, flags & 4 ? 0 : (u64)ctx | 2);
  pthread_cond_broadcast(&small_changed); pthread_mutex_unlock(&small); return r;
}
static u32 WIN InitOnceExecuteOnce_(void *once, void *fn, void *param, void **ctx) {
  u32 pending; InitOnceBeginInitialize_(once, 0, &pending, ctx); if (!pending) return 1;
  void *place = need(mem_alloc(8, 1)); u32 r = (u32)CALL(fn, (u64)once, (u64)param, (u64)place); void *c = (void *)getp(place, 0); mem_free(place); InitOnceComplete_(once, r ? 0 : 4, c); if (r && ctx) *ctx = c;
  return r;
}
// A linked list: the depth in two bytes and the first node. The two come in another order in 32-bit programs.
#define FIRST_NODE (is32 ? 0 : 1)
static u16 *depth_of(void *l) { return (u16 *)((u8 *)l + (is32 ? 4 : 0)); }
static void WIN InitializeSListHead_(void *l) { memset(l, 0, is32 ? 8 : 16); }
static u64 WIN InterlockedPushEntrySList_(void *l, void *n) { pthread_mutex_lock(&small); u64 old = getp(l, FIRST_NODE); putp(n, 0, old); putp(l, FIRST_NODE, (u64)n); ++*depth_of(l); pthread_mutex_unlock(&small); return old; }
static u64 WIN InterlockedPopEntrySList_(void *l) { pthread_mutex_lock(&small); u64 n = getp(l, FIRST_NODE); if (n) { putp(l, FIRST_NODE, getp((void *)n, 0)); --*depth_of(l); } pthread_mutex_unlock(&small); return n; }
static u64 WIN InterlockedFlushSList_(void *l) { pthread_mutex_lock(&small); u64 n = getp(l, FIRST_NODE); putp(l, FIRST_NODE, 0); *depth_of(l) = 0; pthread_mutex_unlock(&small); return n; }
static u16 WIN QueryDepthSList_(void *l) { return *depth_of(l); }

// ---------- threads ----------
static void *thread_main(void *arg) {
  Obj *o = arg; pthread_setname_np("Windows thread"); thread_start(o->thread, o->stack);
  pthread_mutex_lock(&big); while (o->suspended > 0) pthread_cond_wait(&changed, &big); pthread_mutex_unlock(&big);
  end_thread((u32)CALL(o->fn, (u64)o->param));
}
H start_thread(void *fn, void *param, u64 stack, u32 flags, u32 *id) {
  static u32 next_id = 0x10000; Obj *o = new_obj(THREAD); o->fn = fn; o->param = param; o->suspended = flags & 4 ? 1 : 0; o->refs = 1; // the thread's own reference
  o->stack = stack > 1048576 ? stack : 1048576; o->thread = need(mem_alloc(sizeof(Thread), 1)); o->thread->obj = o; o->thread->teb.tid = __atomic_add_fetch(&next_id, 4, __ATOMIC_RELAXED); if (id) *id = (u32)o->thread->teb.tid;
  H h = add_handle(o); pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&a, is32 ? 1048576 : (o->stack + 65535) & ~65535ull);
  __atomic_add_fetch(&live_threads, 1, __ATOMIC_SEQ_CST); // counted here, so the program does not end before the thread begins
  if (pthread_create(&o->pt, &a, thread_main, o)) { __atomic_sub_fetch(&live_threads, 1, __ATOMIC_SEQ_CST); CloseHandle_(h); last_error = 8; return NULL; }
  return h;
}
static void forget_asker(Obj *file, Obj *thread);
void thread_done(Obj *o, u32 code) {
  pthread_mutex_lock(&big);
  for (int i = 1; i < MAX_HANDLES; i++) if (handles[i] && handles[i]->kind == MUTEX && handles[i]->owner == self) { handles[i]->owner = NULL; handles[i]->count = 0; handles[i]->abandoned = 1; }
  for (int i = 1; i < MAX_HANDLES; i++) if (handles[i] && handles[i]->watch) forget_asker(handles[i], o);
  for (Apc *x; (x = o->apcs);) { o->apcs = x->next; free(x); }
  o->code = code; o->on = 1; o->thread = NULL; pthread_cond_broadcast(&changed); drop(o); pthread_mutex_unlock(&big); }
static H WIN CreateThread_(void *sa, u64 stack, void *fn, void *param, u32 flags, u32 *id) { return start_thread(fn, param, stack, flags, id); }
static void WIN ExitThread_(u32 code) { end_thread(code); }
static u32 WIN ResumeThread_(H h) {
  pthread_mutex_lock(&big); Obj *o = peek(h, ANY); u32 old = ~0u;
  if (o && (o->kind == THREAD || o->kind == PROC)) { old = (u32)o->suspended; if (old && !--o->suspended) { if (o->kind == PROC) kill(o->pid, SIGCONT); else pthread_cond_broadcast(&changed); } }
  pthread_mutex_unlock(&big); return old;
}
// shortcut: only the calling thread and one that is already stopped can be suspended. One that runs may hold a lock of ours,
// and stopping it would freeze the rest. To lift this, stop it only while it is in the program's own code
static u32 WIN SuspendThread_(H h) {
  pthread_mutex_lock(&big); Obj *o = h == (H)-2 ? me() : peek(h, THREAD); u32 old = ~0u;
  if (o && (o == self->obj || (o->suspended > 0 && !o->on))) { old = (u32)o->suspended++; while (o == self->obj && o->suspended > 0) pthread_cond_wait(&changed, &big); }
  else if (o) last_error = 5;
  pthread_mutex_unlock(&big); return old;
}
static u32 WIN GetExitCodeThread_(H h, u32 *code) { Obj *o = get(h, ANY); if (!o) return 0; *code = o->on ? o->code : 259; return 1; }
static H WIN GetCurrentThread_(void) { return (H)-2; }
static u32 WIN GetCurrentThreadId_(void) { return (u32)self->teb.tid; }
static u32 WIN GetThreadId_(H h) { if (h == (H)-2) return (u32)self->teb.tid; Obj *o = get(h, THREAD); return o && o->thread ? (u32)o->thread->teb.tid : 0; }
static u32 WIN TerminateThread_(H h, u32 code) { return fail(5); } // shortcut: a thread cannot be stopped from outside without damage
static void WIN FreeLibraryAndExitThread_(H m, u32 code) { end_thread(code); } // DLLs stay loaded: see FreeLibrary
static u32 WIN GetProcessAffinityMask_(H p, u8 *mine, u8 *all) { u64 m = (1ull << sysconf(_SC_NPROCESSORS_ONLN)) - 1; putp(mine, 0, m); putp(all, 0, m); return 1; }
static u32 WIN AreFileApisANSI_(void) { return 1; } static void WIN SetFileApisToANSI_(void) {} static u32 WIN DeviceIoControl_(H h, u32 code, void *in, u32 n, void *out, u32 cap, u32 *got, void *o) { return fail(50); }
static u32 WIN SetThreadPriority_(H h, i32 p) { return 1; }
static u32 WIN GetThreadPriority_(H h) { return 0; }
static u32 WIN SwitchToThread_(void) { sched_yield(); return 1; }
static u64 WIN SetThreadAffinityMask_(H h, u64 m) { return m; }
static void WIN Sleep_(u32 ms) { if (ms == ~0u) for (;;) pause(); struct timespec t = {ms / 1000, ms % 1000 * 1000000}; if (!ms) sched_yield(); else while (nanosleep(&t, &t) && errno == EINTR); }
static u32 WIN SleepEx_(u32 ms, u32 alertable) {
  if (!alertable) { Sleep_(ms); return 0; } struct timespec t; if (ms != ~0u) deadline(&t, ms); u32 r; pthread_mutex_lock(&big);
  for (int late = 0; !(r = run_apcs() ? 0xC0 : 0) && !late;) late = wait_until(&changed, &big, ms == ~0u ? NULL : &t) == ETIMEDOUT; pthread_mutex_unlock(&big); return r;
}

// Work for other threads. shortcut: each piece gets a thread of its own, which is enough until a program hands over hundreds at once.
typedef struct { u32 magic; int left, closed; void *fn; u64 data; } Work;
static Work *work(void *p) { return p && mem_size(p) >= sizeof(Work) && ((Work *)p)->magic == 0x574F524B ? p : NULL; }
static u32 WIN run_work_(void *p) { // the thread
  Work *w = p; CALL(w->fn, (u64)w, w->data, (u64)w); pthread_mutex_lock(&big); int last = !--w->left && w->closed; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&big); if (last) mem_free(w); return 0;
}
static void *WIN CreateThreadpoolWork_(void *fn, u64 data, void *env) { Work *w = need(mem_alloc(sizeof *w, 1)); *w = (Work){0x574F524B, 0, 0, fn, data}; return w; }
static void WIN SubmitThreadpoolWork_(void *p) { Work *w = work(p); if (!w) return; pthread_mutex_lock(&big); w->left++; pthread_mutex_unlock(&big); H h = start_thread(find_builtin("-work"), w, 0, 0, NULL); if (h) CloseHandle_(h); else die("cannot start a thread"); }
static void WIN WaitForThreadpoolWorkCallbacks_(void *p, u32 cancel) { Work *w = work(p); if (!w) return; pthread_mutex_lock(&big); while (w->left) pthread_cond_wait(&changed, &big); pthread_mutex_unlock(&big); }
static void WIN CloseThreadpoolWork_(void *p) { Work *w = work(p); if (!w) return; pthread_mutex_lock(&big); w->closed = 1; int last = !w->left; pthread_mutex_unlock(&big); if (last) mem_free(w); }
static void WIN FreeLibraryWhenCallbackReturns_(void *instance, H m) {} // DLLs stay loaded: see FreeLibrary

static u8 slot_used[128]; static void *slot_end[128];
u8 fiber_slot[128]; // FlsAlloc made it, so every fiber has its own value. TlsAlloc's belong to the thread
void slots_done(void) { for (int i = 1; i < 128; i++) { void *v = self->fls[i]; self->fls[i] = NULL; if (v && slot_used[i] && slot_end[i]) CALL(slot_end[i], (u64)v); } } // at the end of a thread
static u32 WIN FlsAlloc_(void *cb) {
  pthread_mutex_lock(&small); u32 r = ~0u; for (u32 i = 1; i < 128 && r == ~0u; i++) if (!slot_used[i]) { slot_used[i] = 1; fiber_slot[i] = 1; slot_end[i] = cb; r = i; } pthread_mutex_unlock(&small);
  if (r == ~0u) last_error = 8; else clear_slot((int)r);
  return r;
}
static u32 WIN TlsAlloc_(void) { u32 i = FlsAlloc_(NULL); if (i != ~0u) fiber_slot[i] = 0; return i; }
static void *WIN FlsGetValue_(u32 i) { if (i >= 128 || !slot_used[i]) { last_error = 87; return NULL; } last_error = 0; return self->fls[i]; }
static u32 WIN FlsSetValue_(u32 i, void *v) { if (i >= 128 || !slot_used[i]) return fail(87); self->fls[i] = v; return 1; }
static u32 WIN FlsFree_(u32 i) { if (i >= 128 || !slot_used[i]) return fail(87); slot_used[i] = 0; return 1; }

// ---------- files ----------
static H open_file(char *p, u32 access, u32 how, u32 flags) {
  int wr = (access & 0x50000006) != 0, rd = (access & 0x90000001) != 0, f = (wr && rd ? O_RDWR : wr ? O_WRONLY : O_RDONLY) | O_CLOEXEC; struct stat st;
  if ((access & 0x40000006) == 4) f |= O_APPEND;
  int existed = !stat(p, &st);
  if (how == 1) f |= O_CREAT | O_EXCL; else if (how == 2) f |= O_CREAT | O_TRUNC; else if (how == 4) f |= O_CREAT; else if (how == 5) f |= O_TRUNC;
  else if (how != 3) { free(p); last_error = 87; return INVALID; }
  if (existed && S_ISDIR(st.st_mode) && !(flags & 0x02000000)) { free(p); last_error = 5; return INVALID; } // folders need FILE_FLAG_BACKUP_SEMANTICS
  int fd = open(p, f, 0666), e = errno;
  if (fd < 0) { errno = e; ok_path(-1, p); free(p); return INVALID; }
  Obj *o = new_obj(FD); o->fd = fd; o->access = access; if (flags & 0x04000000) o->remove = p; else free(p); // FILE_FLAG_DELETE_ON_CLOSE
  last_error = existed && (how == 2 || how == 4) ? 183 : 0; return add_handle(o);
}
static H note_keyboard(H h, const char *name, u32 access) { // remember that this one is the keyboard
  if (h != INVALID && (!strcasecmp(name, "CONIN$") || (!strcasecmp(name, "CON") && access & 0x80000000))) { Obj *o = get(h, FD); if (o) o->conin = 1; }
  return h;
}
static H create_file(const char *n, u32 a, u32 how, u32 fl) { H h; return pipe_open(n, a, fl, &h) ? h : note_keyboard(open_file(mac_path(n), a, how, fl), n, a); }
static H WIN CreateFileA_(const char *n, u32 a, u32 sh, void *sa, u32 how, u32 fl, H t) { return create_file(n, a, how, fl); }
static H WIN CreateFileW_(const u16 *n, u32 a, u32 sh, void *sa, u32 how, u32 fl, H t) { char *s = dup8(n); H h = create_file(s, a, how, fl); free(s); return h; }

typedef struct Overlapped Overlapped; // status, count (both pointer-sized), position (two halves), event. Reading and writing happen at once, only the watching of folders goes on in the background
static u64 ov_at(const Overlapped *ov) { u64 v; memcpy(&v, (const u8 *)ov + (is32 ? 8 : 16), 8); return v; }
// An overlapped operation: io_begin marks it pending, io_done says how it ended. io_done and io_drop may run on a thread that is not a Windows thread.
static void queue_packet(Obj *port, u64 key, u64 ov, u32 n, u32 status) { // big is held
  Packet *p = need(malloc(sizeof *p)), **at = &port->packets; *p = (Packet){NULL, n, status, key, ov}; while (*at) at = &(*at)->next; *at = p; pthread_cond_broadcast(&changed);
}
Io io_begin(H h, void *ov) {
  Io io = {NULL, 0, ov}; u64 e = getp((u8 *)ov + 8, 2);
  pthread_mutex_lock(&big);
  u64 i = (u64)h / 4; Obj *o = i < MAX_HANDLES ? handles[i] : NULL; if (o && o->port && !(e & 1)) { io.port = o->port; io.key = o->key; o->port->refs++; } // an odd event: the program wants no packet
  i = (e & ~1ull) / 4; Obj *ev = i && i < MAX_HANDLES ? handles[i] : NULL; if (ev && ev->kind == EVENT) set_event(ev, 0);
  putp(ov, 1, 0); putp(ov, 0, 0x103);
  pthread_mutex_unlock(&big); return io;
}
void io_done(Io io, u32 n, u32 status) {
  pthread_mutex_lock(&big);
  u64 i = (getp((u8 *)io.ov + 8, 2) & ~1ull) / 4; putp(io.ov, 1, n); __atomic_thread_fence(__ATOMIC_RELEASE); putp(io.ov, 0, status);
  Obj *ev = i && i < MAX_HANDLES ? handles[i] : NULL; if (ev && ev->kind == EVENT) set_event(ev, 1);
  if (io.port) { queue_packet(io.port, io.key, (u64)io.ov, n, status); drop(io.port); }
  pthread_cond_broadcast(&changed); pthread_mutex_unlock(&big);
}
void io_drop(Io io) { if (!io.port) return; pthread_mutex_lock(&big); drop(io.port); pthread_mutex_unlock(&big); } // the operation never started
static u32 WIN RtlNtStatusToDosError_(u32 status);
static u32 io_error(u32 status) { if (status >> 16 == 0xC007) return status & 0xFFFF; u32 e = RtlNtStatusToDosError_(status); return e != 317 ? e : status >> 30 == 3 ? 31 : 0; }
static H WIN CreateIoCompletionPort_(H file, H have, u64 key, u32 threads) {
  if (file == INVALID && have) { last_error = 87; return NULL; }
  H port = have ? have : add_handle(new_obj(PORT)); u32 bad = 0;
  pthread_mutex_lock(&big); Obj *p = peek(port, PORT), *f = file != INVALID ? peek(file, FD) : NULL;
  if (!p || (file != INVALID && !f)) bad = 6; else if (f && f->port) bad = 87; else if (f) { f->port = p; f->key = key; p->refs++; }
  pthread_mutex_unlock(&big);
  if (bad) { if (!have) CloseHandle_(port); last_error = bad; return NULL; }
  return port;
}
static u32 WIN PostQueuedCompletionStatus_(H port, u32 n, u64 key, void *ov) {
  pthread_mutex_lock(&big); Obj *o = peek(port, PORT); if (o) queue_packet(o, key, (u64)ov, n, 0); pthread_mutex_unlock(&big); return o != NULL;
}
static u32 take_packets(H port, Packet **out, u32 max, u32 ms) { // waits for the first one. 0 with last_error set when there is none
  struct timespec t; if (ms != ~0u) deadline(&t, ms); u32 n = 0;
  pthread_mutex_lock(&big); Obj *o = peek(port, PORT); if (!o) { pthread_mutex_unlock(&big); return 0; }
  o->refs++; for (int late = 0; !o->packets && !o->killed && !late;) late = wait_until(&changed, &big, ms == ~0u ? NULL : &t) == ETIMEDOUT;
  while (n < max && o->packets) { out[n++] = o->packets; o->packets = o->packets->next; }
  if (!n) last_error = o->killed ? 735 : 258;
  drop(o); pthread_mutex_unlock(&big); return n;
}
static u32 WIN GetQueuedCompletionStatus_(H port, u32 *n, void *key, void *ov, u32 ms) {
  Packet *p; putp(ov, 0, 0); if (!take_packets(port, &p, 1, ms)) return 0;
  *n = p->n; putp(key, 0, p->key); putp(ov, 0, p->ov); u32 status = p->status; free(p); return status ? fail(io_error(status)) : 1;
}
// shortcut: an alertable wait here does not run queued calls, add when a program queues them to a thread that waits at a port
static u32 WIN GetQueuedCompletionStatusEx_(H port, void *entries, u32 count, u32 *got, u32 ms, u32 alertable) { // an entry: key, operation, status, count
  Packet *p[64]; u32 n = count ? take_packets(port, p, count < 64 ? count : 64, ms) : 0; *got = n;
  for (u32 i = 0; i < n; i++) { u8 *e = (u8 *)entries + 4 * PSIZE * i; putp(e, 0, p[i]->key); putp(e, 1, p[i]->ov); putp(e, 2, p[i]->status); putp(e, 3, p[i]->n); free(p[i]); }
  return count ? n != 0 : fail(87);
}
static int half_line; static int line_mode(int fd) { struct termios t; return isatty(fd) && !tcgetattr(fd, &t) && t.c_lflag & ICANON; }
static int unix_socket(int fd) { struct sockaddr_storage a; socklen_t n = sizeof a; return !getsockname(fd, (struct sockaddr *)&a, &n) && a.ss_family == AF_UNIX; } // a pipe's end, not a Winsock socket
static u32 WIN ReadFile_(H h, void *buf, u32 n, u32 *got, Overlapped *ov) {
  if (got) *got = 0;
  Pipe *p = pipe_of(h); if (p) { u32 ok_ = pipe_io(h, p, 0, buf, n, got, ov, NULL); pipe_release(p); return ok_; }
  int fd = fd_of(h); if (fd < 0) return 0;
  struct stat st; if (fstat(fd, &st)) return ok(-1);
  int file = S_ISREG(st.st_mode); ssize_t r;
  if (n && half_line && isatty(fd)) { half_line = 0; *(char *)buf = '\n'; if (got) *got = 1; return 1; }
  do r = ov && file ? pread(fd, buf, n, (off_t)ov_at(ov)) : read(fd, buf, n); while (r < 0 && errno == EINTR);
  if (r < 0) return ok(-1);
  if (r > 0 && ((char *)buf)[r - 1] == '\n' && line_mode(fd)) { // Windows ends typed lines with CR LF, and programs cut off two characters
    ((char *)buf)[r - 1] = '\r'; if (r < n) ((char *)buf)[r++] = '\n'; else half_line = 1;
  }
  if (!r && n && (S_ISFIFO(st.st_mode) || (S_ISSOCK(st.st_mode) && unix_socket(fd)))) return fail(109);
  if (got) *got = (u32)r;
  if (ov) { io_done(io_begin(h, ov), (u32)r, 0); if (!r && n && file) return fail(38); }
  return 1;
}
static u32 WIN WriteFile_(H h, const void *buf, u32 n, u32 *put, Overlapped *ov) {
  if (put) *put = 0;
  Pipe *p = pipe_of(h); if (p) { u32 ok_ = pipe_io(h, p, 1, (void *)buf, n, put, ov, NULL); pipe_release(p); return ok_; }
  int fd = fd_of(h); if (fd < 0) return 0;
  struct stat st; if (fstat(fd, &st)) return ok(-1);
  for (u32 done = 0; done < n;) {
    ssize_t r = ov && S_ISREG(st.st_mode) ? pwrite(fd, (const char *)buf + done, n - done, (off_t)(ov_at(ov) + done)) : write(fd, (const char *)buf + done, n - done);
    if (r < 0 && errno == EINTR) continue;
    if (r < 0) return ok(-1);
    done += (u32)r; if (put) *put = done;
  }
  if (ov) io_done(io_begin(h, ov), n, 0);
  return 1;
}
static u32 WIN GetOverlappedResult_(H h, Overlapped *ov, u32 *n, u32 wait) {
  pthread_mutex_lock(&big); while (wait && (u32)getp(ov, 0) == 0x103) pthread_cond_wait(&changed, &big); u32 status = (u32)getp(ov, 0); *n = (u32)getp(ov, 1); pthread_mutex_unlock(&big); return status == 0x103 ? fail(996) : status >> 30 == 3 || status == 0x80000005 ? fail(io_error(status)) : 1;
}
static u32 WIN SetFilePointerEx_(H h, i64 off, i64 *now, u32 from) {
  int fd = fd_of(h); if (fd < 0) return 0;
  if (from > 2) return fail(87);
  off_t r = lseek(fd, off, from == 0 ? SEEK_SET : from == 1 ? SEEK_CUR : SEEK_END);
  if (r < 0) return fail(errno == EINVAL ? 131 : 1);
  if (now) *now = r;
  return 1;
}
static u32 WIN SetFilePointer_(H h, i32 lo, i32 *hi, u32 from) {
  i64 now; if (!SetFilePointerEx_(h, hi ? (i64)((u64)(u32)*hi << 32 | (u32)lo) : lo, &now, from)) return ~0u;
  if (hi) *hi = (i32)(now >> 32);
  last_error = 0; return (u32)now;
}
static u32 WIN SetEndOfFile_(H h) { int fd = fd_of(h); return fd < 0 ? 0 : ok(ftruncate(fd, lseek(fd, 0, SEEK_CUR))); }
static u32 WIN FlushFileBuffers_(H h) { Pipe *p = pipe_of(h); if (p) { pipe_flush(p); pipe_release(p); return 1; } int fd = fd_of(h); return fd < 0 ? 0 : fsync(fd) && errno != ENOTSUP && errno != EINVAL ? ok(-1) : 1; }
static u32 WIN GetFileSizeEx_(H h, i64 *size) { struct stat st; int fd = fd_of(h); if (fd < 0) return 0; if (fstat(fd, &st)) return ok(-1); *size = st.st_size; return 1; }
static u32 WIN GetFileSize_(H h, u32 *hi) { i64 n; if (!GetFileSizeEx_(h, &n)) return ~0u; if (hi) *hi = (u32)(n >> 32); last_error = 0; return (u32)n; }
static u32 WIN GetFileType_(H h) {
  Pipe *p = pipe_of(h); if (p) { pipe_release(p); last_error = 0; return 3; }
  struct stat st; int fd = fd_of(h); if (fd < 0 || fstat(fd, &st)) return fail(6);
  last_error = 0; return S_ISCHR(st.st_mode) ? 2 : S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode) ? 3 : 1;
}
static u32 lock_range(H h, u64 off, u64 n, int type, int wait) {
  int fd = fd_of(h); if (fd < 0) return 0;
  struct flock l = {.l_start = (off_t)(off & INT64_MAX), .l_len = (off_t)(n >= INT64_MAX - (off & INT64_MAX) ? 0 : n), .l_type = (short)type, .l_whence = SEEK_SET};
  return fcntl(fd, wait ? F_SETLKW : F_SETLK, &l) ? fail(33) : 1;
}
static u32 WIN LockFile_(H h, u32 lo, u32 hi, u32 n, u32 nhi) { return lock_range(h, (u64)hi << 32 | lo, (u64)nhi << 32 | n, F_WRLCK, 0); }
static u32 WIN UnlockFile_(H h, u32 lo, u32 hi, u32 n, u32 nhi) { return lock_range(h, (u64)hi << 32 | lo, (u64)nhi << 32 | n, F_UNLCK, 0); }
static u32 WIN LockFileEx_(H h, u32 f, u32 r, u32 n, u32 nhi, Overlapped *ov) { return lock_range(h, ov_at(ov), (u64)nhi << 32 | n, f & 2 ? F_WRLCK : F_RDLCK, !(f & 1)); }
static u32 WIN UnlockFileEx_(H h, u32 r, u32 n, u32 nhi, Overlapped *ov) { return lock_range(h, ov_at(ov), (u64)nhi << 32 | n, F_UNLCK, 0); }

// Watching a folder: macOS tells which paths changed, and what is there now shows how. known: the paths that are there, as numbers.
typedef struct Watch {
  FSEventStreamRef stream; dispatch_queue_t q; CFMutableSetRef known; char *root; struct timespec from; FSEventStreamEventId since; int deep, gone, broken, lost; u32 filter, n, room; u8 *found; // found: what the program has not taken yet
  void *buf, *fn; u8 *ov; u32 cap; Obj *who; // what the program waits for. buf is NULL when it does not wait
} Watch;
static int asked(Obj *o) { return o->watch && o->watch->buf; }
static void answer(Watch *w, u32 error) { // big is held
  u32 n = 0, last = 0; if (w->lost) w->n = 0; while (!error && n < w->n) { u32 k = *(u32 *)(w->found + n); if (n + k > w->cap) break; last = n; n += k; } // one record after the other, each begins with its length
  if (n) { memcpy(w->buf, w->found, n); memset((u8 *)w->buf + last, 0, 4); memmove(w->found, w->found + n, w->n - n); w->n -= n; } else if (!error) w->n = 0; if (!error) w->lost = 0; // no bytes at all: something was lost, and the program has to look for itself
  putp(w->ov, 0, error ? 0xC0000120 : 0); putp(w->ov, 1, n); u64 e = getp(w->ov + 8, 2) / 4; if (e && e < MAX_HANDLES && handles[e] && handles[e]->kind == EVENT) set_event(handles[e], 1);
  w->buf = NULL; if (w->fn) add_apc(w->who, w->fn, 3, error, n, (u64)w->ov); else pthread_cond_broadcast(&changed); drop(w->who);
}
static void forget_asker(Obj *file, Obj *thread) { Watch *w = file->watch; if (w->buf && w->who == thread) { w->buf = NULL; thread->refs--; } } // big is held. The thread ends, and holds one more reference
static void note(Watch *w, u32 what, const char *name) { // big is held. 1 new, 2 gone, 3 changed, 4 and 5 the old and the new name
  u16 *t = dup16(name); u32 n = (u32)wlen(t) * 2, k = (12 + n + 3) & ~3u; for (u16 *c = t; *c; c++) if (*c == '/') *c = '\\'; if (w->n + k > 1 << 20) w->lost = 1; if (w->lost) { free(t); return; }
  if (w->n + k > w->room) { w->room = 2 * (w->n + k); w->found = need(realloc(w->found, w->room)); } u32 *r = (u32 *)(w->found + w->n); memset(r, 0, k); r[0] = k; r[1] = what; r[2] = n; memcpy(r + 3, t, n); w->n += k; free(t);
}
static void *path_number(const char *p) { u64 h = 0xCBF29CE484222325; for (; *p; p++) h = (h ^ (u8)*p) * 0x100000001B3; return (void *)h; }
static int came_back(const char *p, struct stat *st) { return !lstat(p, st); }
static void watch_saw(ConstFSEventStreamRef s, void *info, size_t n, void *list, const FSEventStreamEventFlags *fl, const FSEventStreamEventId *id) { // on the queue of this watch. shortcut: a name that only changes between small and capital letters counts as new, and the old one does not go
  Watch *w = info; char **p = list; size_t cut = strlen(w->root); if (cut == 1) cut = 0; struct stat st;
  for (size_t i = 0; i < n; i++) {
    if (fl[i] & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagRootChanged)) { pthread_mutex_lock(&big); w->lost = 1; pthread_mutex_unlock(&big); continue; } if (strncmp(p[i], w->root, cut) || p[i][cut] != '/' || !p[i][cut + 1]) continue;
    const char *name = p[i] + cut + 1; if (!w->deep && strchr(name, '/')) continue; void *k = path_number(p[i]); int there = came_back(p[i], &st), knew = CFSetContainsValue(w->known, k), dir = !!(fl[i] & kFSEventStreamEventFlagItemIsDir); u32 names = w->filter & (dir ? 2 : 1);
    if (!there && knew && fl[i] & kFSEventStreamEventFlagItemRenamed && i + 1 < n && fl[i + 1] & kFSEventStreamEventFlagItemRenamed && !strncmp(p[i + 1], w->root, cut) && p[i + 1][cut] == '/') { // the old name, and then the new one
      const char *now = p[i + 1] + cut + 1; void *k2 = path_number(p[i + 1]); if ((w->deep || !strchr(now, '/')) && came_back(p[i + 1], &st) && !CFSetContainsValue(w->known, k2)) { CFSetRemoveValue(w->known, k); CFSetAddValue(w->known, k2); if (names) { pthread_mutex_lock(&big); note(w, 4, name); note(w, 5, now); pthread_mutex_unlock(&big); } i++; continue; } }
    if (there) CFSetAddValue(w->known, k); else CFSetRemoveValue(w->known, k); pthread_mutex_lock(&big);
    if (!there && knew && names) note(w, 2, name); if (there && !knew && names) note(w, 1, name); if (there && !dir && w->filter & 0x17C && (knew || fl[i] & kFSEventStreamEventFlagItemModified)) note(w, 3, name); pthread_mutex_unlock(&big);
  }
  pthread_mutex_lock(&big); if (w->buf && (w->n || w->lost) && !w->gone) answer(w, 0); pthread_mutex_unlock(&big);
}
static void watch_begin(void *p) { // on its queue
  Watch *w = p; char *v[] = {w->root, NULL}; FTS *f = fts_open(v, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, NULL); FTSENT *e;
  while (f && !__atomic_load_n(&w->gone, __ATOMIC_RELAXED) && (e = fts_read(f))) { if (e->fts_level < 1 || e->fts_info == FTS_DP) continue; if (!w->deep && e->fts_info == FTS_D) fts_set(f, e, FTS_SKIP); struct timespec b = e->fts_info == FTS_NS ? (struct timespec){0} : e->fts_statp->st_birthtimespec; if (b.tv_sec < w->from.tv_sec || (b.tv_sec == w->from.tv_sec && b.tv_nsec < w->from.tv_nsec)) CFSetAddValue(w->known, path_number(e->fts_path)); } // what is younger than the watch is still news
  if (f) fts_close(f); CFStringRef s = CFStringCreateWithFileSystemRepresentation(NULL, w->root); CFArrayRef a = CFArrayCreate(NULL, (const void **)&s, 1, &kCFTypeArrayCallBacks); FSEventStreamContext c = {0, w, NULL, NULL, NULL};
  w->stream = FSEventStreamCreate(NULL, watch_saw, &c, a, w->since, 0.1, kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer | kFSEventStreamCreateFlagWatchRoot); CFRelease(a); CFRelease(s); if (w->stream) FSEventStreamSetDispatchQueue(w->stream, w->q);
  if (!w->stream || !FSEventStreamStart(w->stream)) { pthread_mutex_lock(&big); w->broken = 1; if (w->buf) answer(w, 995); pthread_mutex_unlock(&big); }
}
static void watch_free(void *p) { Watch *w = p; if (w->stream) { FSEventStreamStop(w->stream); FSEventStreamInvalidate(w->stream); FSEventStreamRelease(w->stream); } CFRelease(w->known); free(w->root); free(w->found); dispatch_release(w->q); free(w); }
static void end_watch(Obj *o) { Watch *w = o->watch; o->watch = NULL; if (w->buf) answer(w, 995); __atomic_store_n(&w->gone, 1, __ATOMIC_RELAXED); dispatch_async_f(w->q, w, watch_free); } // big is held
static u32 WIN ReadDirectoryChangesW_(H h, void *buf, u32 cap, u32 deep, u32 filter, u32 *got, u8 *ov, void *fn) {
  if (got) *got = 0; struct stat st; char path[PATH_MAX]; pthread_mutex_lock(&big); Obj *o = peek(h, FD); u32 e = !o ? 6 : fstat(o->fd, &st) || !S_ISDIR(st.st_mode) || !buf || cap < 12 || !(filter & 0x17F) ? 87 : 0;
  if (!e && !o->watch) { if (fcntl(o->fd, F_GETPATH, path)) e = 2; else { Watch *w = o->watch = need(calloc(1, sizeof *w)); w->root = need(strdup(path)); w->deep = deep != 0; w->filter = filter; w->since = FSEventsGetCurrentEventId(); clock_gettime(CLOCK_REALTIME, &w->from); w->known = need(CFSetCreateMutable(NULL, 0, NULL)); w->q = dispatch_queue_create("folder", NULL); dispatch_async_f(w->q, w, watch_begin); } }
  Watch *w = e ? NULL : o->watch; if (w && w->buf) e = 170; if (w && w->broken) e = 1; if (e) { pthread_mutex_unlock(&big); return fail(e); }
  u8 *own = ov ? NULL : need(calloc(1, 32)); w->buf = buf; w->cap = cap; w->ov = ov ? ov : own; w->fn = ov ? fn : NULL; w->who = me(); w->who->refs++; putp(w->ov, 0, 0x103); putp(w->ov, 1, 0); if (w->n || w->lost) answer(w, 0);
  u32 r = 1; if (own) { o->refs++; while ((u32)getp(own, 0) == 0x103) pthread_cond_wait(&changed, &big); if (got) *got = (u32)getp(own, 1); if (getp(own, 0)) r = fail(995); drop(o); free(own); } pthread_mutex_unlock(&big); return r;
}
static u32 WIN CancelIo_(H h) { Pipe *p = pipe_of(h); if (p) { pipe_cancel(p, NULL); pipe_release(p); return 1; } pthread_mutex_lock(&big); Obj *o = peek(h, FD); if (o && asked(o) && o->watch->who == self->obj) answer(o->watch, 995); pthread_mutex_unlock(&big); return o != NULL; }
static u32 WIN CancelIoEx_(H h, u8 *ov) { Pipe *p = pipe_of(h); if (p) { u32 n = pipe_cancel(p, ov); pipe_release(p); return n ? 1 : fail(1168); } pthread_mutex_lock(&big); Obj *o = peek(h, FD); u32 r = o && asked(o) && (!ov || o->watch->ov == ov); if (r) answer(o->watch, 995); else if (o) last_error = 1168; pthread_mutex_unlock(&big); return r; }

static u64 filetime(struct timespec t) { return (u64)(t.tv_sec + 11644473600) * 10000000 + (u64)t.tv_nsec / 100; }
static struct timespec from_filetime(u64 v) { return (struct timespec){(time_t)(v / 10000000) - 11644473600, (long)(v % 10000000 * 100)}; }
static u32 attributes(const struct stat *st, const char *name) { return (S_ISDIR(st->st_mode) ? 0x10 : 0x20) | (st->st_mode & S_IWUSR ? 0 : 1) | (name && *name == '.' && strcmp(name, ".") && strcmp(name, "..") ? 2 : 0); }
static void put_times(u8 *p, const struct stat *st) { u64 v[3] = {filetime(st->st_birthtimespec), filetime(st->st_atimespec), filetime(st->st_mtimespec)}; memcpy(p, v, 24); }

// One body for the A and W form of functions that take one path.
#define PATH_FN(name, ...) \
  static u32 name##p(const char *p) { __VA_ARGS__ } \
  static u32 WIN name##A_(const char *n) { char *p = mac_path(n); u32 r = name##p(p); free(p); return r; } \
  static u32 WIN name##W_(const u16 *n) { char *s = dup8(n); u32 r = name##A_(s); free(s); return r; }
PATH_FN(GetFileAttributes, struct stat st; if (stat(p, &st)) { ok_path(-1, p); return ~0u; } return attributes(&st, strrchr(p, '/') ? strrchr(p, '/') + 1 : p);)
PATH_FN(DeleteFile, struct stat st; if (!lstat(p, &st) && (S_ISDIR(st.st_mode) || (S_ISREG(st.st_mode) && !(st.st_mode & S_IWUSR)))) return fail(5); return ok_path(unlink(p), p);)
PATH_FN(RemoveDirectory, return ok_path(rmdir(p), p);)
PATH_FN(SetCurrentDirectory, return ok_path(chdir(p), p);)
static u32 WIN CreateDirectoryA_(const char *n, void *sa) { char *p = mac_path(n); int r = mkdir(p, sa && getp(sa, 1) ? 0700 : 0777); u32 e = r && errno == EEXIST ? fail(183) : ok_path(r, p); free(p); return e; }
static u32 WIN CreateDirectoryW_(const u16 *n, void *sa) { char *s = dup8(n); u32 r = CreateDirectoryA_(s, sa); free(s); return r; }
static u32 WIN SetFileAttributesW_(const u16 *n, u32 a) { char *s = dup8(n), *p = mac_path(s); struct stat st; u32 r = ok(stat(p, &st) || chmod(p, a & 1 ? st.st_mode & ~0222u : st.st_mode | S_IWUSR)); free(s); free(p); return r; }
static u32 WIN GetFileAttributesExW_(const u16 *n, u32 level, u8 *out) {
  char *s = dup8(n), *p = mac_path(s); struct stat st; u32 r = ok_path(stat(p, &st), p);
  if (r) { u32 v[] = {(u32)(st.st_size >> 32), (u32)st.st_size}; *(u32 *)out = attributes(&st, strrchr(p, '/') ? strrchr(p, '/') + 1 : p); put_times(out + 4, &st); memcpy(out + 28, v, 8); }
  free(s); free(p); return r;
}
static u32 WIN GetFileInformationByHandle_(H h, u32 *out) {
  struct stat st; int fd = fd_of(h); if (fd < 0) return 0; if (fstat(fd, &st)) return ok(-1);
  out[0] = attributes(&st, NULL); put_times((u8 *)(out + 1), &st); out[7] = (u32)st.st_dev; out[8] = (u32)(st.st_size >> 32); out[9] = (u32)st.st_size; out[10] = st.st_nlink; out[11] = (u32)(st.st_ino >> 32); out[12] = (u32)st.st_ino; return 1;
}
static int by_name(const void *a, const void *b);
// What is in a folder, asked for by its handle. head is where an entry's name begins, which says which of Windows's layouts it is.
// Gives the bytes written, or 0 with the reason.
static u32 list_folder(H h, u32 head, int restart, int single, u8 *out, u32 cap) {
  Obj *o = get(h, FD); if (!o) return 0; u32 used = 0; u8 *last = NULL;
  if (restart || !o->names) {
    int d = openat(o->fd, ".", O_RDONLY | O_CLOEXEC); DIR *dir = d < 0 ? NULL : fdopendir(d); if (!dir) { if (d >= 0) close(d); return fail(87); }
    for (int i = 0; i < o->name_count; i++) free(o->names[i]); o->name_count = o->name_next = 0;
    for (struct dirent *e; (e = readdir(dir));) { o->names = need(realloc(o->names, (size_t)(o->name_count + 1) * sizeof(char *))); o->names[o->name_count++] = need(strdup(e->d_name)); }
    closedir(dir); if (o->name_count) qsort(o->names, (size_t)o->name_count, sizeof(char *), by_name);
  }
  while (o->name_next < o->name_count) {
    const char *n = o->names[o->name_next]; struct stat st; if (fstatat(o->fd, n, &st, 0) && fstatat(o->fd, n, &st, AT_SYMLINK_NOFOLLOW)) { o->name_next++; continue; }
    u32 len = (u32)to16(n, strlen(n), NULL, 0), size = (head + len * 2 + 7) & ~7u; if (used + size > cap) break; o->name_next++;
    u8 *e = out + used; memset(e, 0, size); put_times(e + 8, &st); u64 change = filetime(st.st_ctimespec), sizes[] = {S_ISDIR(st.st_mode) ? 0 : (u64)st.st_size, (u64)st.st_blocks * 512}; memcpy(e + 32, &change, 8); memcpy(e + 40, sizes, 16);
    *(u32 *)(e + 56) = attributes(&st, n); *(u32 *)(e + 60) = len * 2; if (head == 104) *(u64 *)(e + 96) = st.st_ino; to16(n, strlen(n), (u16 *)(e + head), len);
    if (last) *(u32 *)last = (u32)(e - last); last = e; used += size; if (single) break;
  }
  return used ? used : o->name_next < o->name_count ? fail(234) : fail(18);
}
static u32 WIN GetFileInformationByHandleEx_(H h, u32 what, u8 *out, u32 cap) { // 0 times and kind, 1 size, 2 name, 9 kind, 18 number of the file
  if (what == 10 || what == 11 || what == 14 || what == 15) return list_folder(h, what < 12 ? 104 : 68, what & 1, 0, out, cap) != 0; // the odd one starts over
  struct stat st; int fd = fd_of(h); if (fd < 0) return 0; if (fstat(fd, &st)) return ok(-1); static const u8 sizes[] = {40, 24, 8, 0, 0, 0, 0, 0, 0, 8}; u32 n = what == 18 ? 24 : what < 10 ? sizes[what] : 0; if (!n) return fail(87); if (cap < n) return fail(24);
  if (what == 2) { char p[PATH_MAX]; if (fcntl(fd, F_GETPATH, p)) return ok(-1); char *w = win_path(p); u16 *t = dup16(w[1] == ':' ? w + 2 : w); u32 k = (u32)wlen(t) * 2, fit = cap - 4 < k ? cap - 4 : k; *(u32 *)out = k; memcpy(out + 4, t, fit); free(t); free(w); return fit < k ? fail(234) : 1; } memset(out, 0, n);
  if (what == 0) { put_times(out, &st); u64 c = filetime(st.st_ctimespec); memcpy(out + 24, &c, 8); *(u32 *)(out + 32) = attributes(&st, NULL); } if (what == 9) *(u32 *)out = attributes(&st, NULL); if (what == 18) { u64 v[] = {(u32)st.st_dev, st.st_ino}; memcpy(out, v, 16); }
  if (what == 1) { u64 v[] = {(u64)st.st_blocks * 512, (u64)st.st_size}; memcpy(out, v, 16); *(u32 *)(out + 16) = st.st_nlink; out[21] = S_ISDIR(st.st_mode); } return 1;
}
static u32 WIN GetFileTime_(H h, u64 *c, u64 *a, u64 *m) { struct stat st; int fd = fd_of(h); if (fd < 0) return 0; if (fstat(fd, &st)) return ok(-1); u64 v[3]; put_times((u8 *)v, &st); if (c) *c = v[0]; if (a) *a = v[1]; if (m) *m = v[2]; return 1; }
static u32 WIN SetFileTime_(H h, u64 *c, u64 *a, u64 *m) { int fd = fd_of(h); if (fd < 0) return 0; struct timespec keep = {0, UTIME_OMIT}, t[2] = {a ? from_filetime(*a) : keep, m ? from_filetime(*m) : keep}; return ok(futimens(fd, t)); }

static u32 move(const char *a, const char *b, u32 flags) {
  char *p = mac_path(a), *q = mac_path(b); u32 r = ok(flags & 1 ? rename(p, q) : renamex_np(p, q, RENAME_EXCL)); if (!r && last_error == 80) last_error = 183;
  free(p); free(q); return r;
}
// shortcut: files to delete "at the next restart" stay
static u32 WIN MoveFileExA_(const char *a, const char *b, u32 f) { if (!b) return f & 4 ? 1 : fail(87); return move(a, b, f); }
static u32 WIN MoveFileExW_(const u16 *a, const u16 *b, u32 f) { char *p = dup8(a), *q = A8(b); u32 r = MoveFileExA_(p, q, f); free(p); free(q); return r; }
static u32 WIN MoveFileA_(const char *a, const char *b) { return move(a, b, 0); }
static u32 WIN ReplaceFileW_(const u16 *old, const u16 *new_, const u16 *backup, u32 fl, void *a, void *b) { // the new file takes the place of the old one, which may stay as a backup
  char *o = dup8(old), *n = dup8(new_), *k = A8(backup), *po = mac_path(o), *pn = mac_path(n); u32 r; if (access(po, F_OK) || access(pn, F_OK)) r = fail(2); else { r = !k || MoveFileExA_(o, k, 1); if (r && !(r = MoveFileExA_(n, o, 1)) && k) { u32 e = last_error; MoveFileExA_(k, o, 1); r = fail(e); } } free(o); free(n); free(k); free(po); free(pn); return r;
}
static u32 WIN MoveFileW_(const u16 *a, const u16 *b) { return MoveFileExW_(a, b, 0); }
static u32 WIN CopyFileA_(const char *a, const char *b, u32 keep) {
  char *p = mac_path(a), *q = mac_path(b); int in = open(p, O_RDONLY | O_CLOEXEC); struct stat st, to; u32 r = 0; char buf[65536]; ssize_t n = 0;
  if (in < 0 || fstat(in, &st)) ok_path(-1, p);
  else if (!stat(q, &to) && to.st_ino == st.st_ino && to.st_dev == st.st_dev) fail(32); // the same file: opening it for writing would empty it
  else {
    int out = open(q, O_WRONLY | O_CREAT | O_CLOEXEC | (keep ? O_EXCL : O_TRUNC), st.st_mode & 0777); r = ok_path(out < 0 ? -1 : 0, q);
    while (r && (n = read(in, buf, sizeof buf)) > 0) for (ssize_t d = 0, w; r && d < n; d += w) if ((w = write(out, buf + d, (size_t)(n - d))) < 0) { w = 0; r = ok(-1); }
    if (r && n < 0) r = ok(-1);
    if (out >= 0 && close(out) && r) r = ok(-1);
  }
  if (in >= 0) close(in);
  free(p); free(q); return r;
}
static u32 WIN CopyFileW_(const u16 *a, const u16 *b, u32 keep);
static u32 WIN CopyFileExW_(const u16 *a, const u16 *b, void *step, void *data, u32 *stop, u32 fl) { return stop && *stop ? fail(1235) : CopyFileW_(a, b, fl & 1); } // shortcut: it does not tell how far it is
static u32 WIN CopyFileW_(const u16 *a, const u16 *b, u32 keep) { char *p = dup8(a), *q = dup8(b); u32 r = CopyFileA_(p, q, keep); free(p); free(q); return r; }

static u32 WIN GetCurrentDirectoryA_(u32 cap, char *out) { char d[PATH_MAX]; if (!getcwd(d, sizeof d)) return ok(-1); char *w = win_path(d); u32 r = put_a(w, out, cap); free(w); return r; }
static u32 WIN GetCurrentDirectoryW_(u32 cap, u16 *out) { char d[PATH_MAX]; if (!getcwd(d, sizeof d)) return ok(-1); char *w = win_path(d); u32 r = put_w(w, out, cap); free(w); return r; }
static u32 WIN GetTempPathA_(u32 cap, char *out) { char *t; asprintf(&t, "%s\\", env_get("TEMP") ? env_get("TEMP") : "Z:\\tmp"); u32 r = put_a(need(t), out, cap); free(t); return r; }
static u32 WIN GetTempPathW_(u32 cap, u16 *out) { char *t; asprintf(&t, "%s\\", env_get("TEMP") ? env_get("TEMP") : "Z:\\tmp"); u32 r = put_w(need(t), out, cap); free(t); return r; }
static u32 WIN GetTempFileNameW_(const u16 *dir, const u16 *prefix, u32 unique, u16 *out) {
  char *d = dup8(dir), *x = dup8(prefix), *w; u32 id = unique & 0xFFFF, r = 0;
  for (int k = 0; k < 65535 && !r; k++) {
    if (!unique) id = arc4random_uniform(65535) + 1;
    asprintf(&w, "%s%s%.3s%X.tmp", d, *d && d[strlen(d) - 1] == '\\' ? "" : "\\", x, id); char *p = mac_path(need(w));
    int fd = unique ? -2 : open(p, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600); if (fd >= 0) close(fd);
    if (fd != -1) { put_w(w, out, 260); r = id; } else if (errno != EEXIST) { ok(-1); k = 65535; }
    free(p); free(w);
  }
  free(d); free(x); return r;
}
static u32 WIN GetFullPathNameA_(const char *n, u32 cap, char *out, char **part) {
  char *f = full_path(n); u32 r = put_a(f, out, cap); free(f);
  if (part && r < cap) { *part = strrchr(out, '\\') + 1; if (!**part) *part = NULL; }
  return r;
}
static u32 WIN GetFullPathNameW_(const u16 *n, u32 cap, u16 *out, u16 **part) {
  char *s = dup8(n), *f = full_path(s); u32 r = put_w(f, out, cap); free(s); free(f);
  if (part && r < cap) { *part = out; for (u16 *c = out; *c; c++) if (*c == '\\') *part = c + 1; if (!**part) *part = NULL; }
  return r;
}
static u32 WIN GetLongPathNameW_(const u16 *n, u16 *out, u32 cap) { if (GetFileAttributesW_(n) == ~0u) return 0; char *s = dup8(n); u32 r = put_w(s, out, cap); free(s); return r; }
static u32 WIN GetLongPathNameA_(const char *n, char *out, u32 cap) { u16 *w = dup16(n), t[1024]; u32 r = GetLongPathNameW_(w, t, 1024); free(w); if (!r || r >= 1024) return 0; char *a = dup8(t); r = put_a(a, out, cap); free(a); return r; }
static u32 WIN GetShortPathNameA_(const char *n, char *out, u32 cap) { return GetLongPathNameA_(n, out, cap); } // there are no short names
static u32 WIN Wow64EnableWow64FsRedirection_(u32 on) { return 1; } // no folder is swapped for another here
static u32 WIN Wow64DisableWow64FsRedirection_(void *old) { if (old) putp(old, 0, 0); return 1; }
static u32 WIN Wow64RevertWow64FsRedirection_(void *old) { return 1; }
static char *final_path(H h) { char p[PATH_MAX]; int fd = fd_of(h); if (fd < 0) return NULL; if (fcntl(fd, F_GETPATH, p)) { ok(-1); return NULL; } char *w = win_path(p), *r; asprintf(&r, "\\\\?\\%s", w); free(w); return need(r); }
static u32 WIN GetFinalPathNameByHandleA_(H h, char *out, u32 cap, u32 f) { char *p = final_path(h); if (!p) return 0; u32 r = put_a(p, out, cap); free(p); return r; }
static u32 WIN GetFinalPathNameByHandleW_(H h, u16 *out, u32 cap, u32 f) { char *p = final_path(h); if (!p) return 0; u32 r = put_w(p, out, cap); free(p); return r; }
static u32 WIN GetDriveTypeW_(const u16 *root) { return !root || (((root[0] | 32) == 'z' || (root[0] | 32) == 'c') && root[1] == ':') || root[0] == '\\' ? 3 : 1; }
static u32 WIN GetLogicalDrives_(void) { return 1u << 25 | 1u << 2; }
static u32 WIN GetSystemDirectoryW_(u16 *out, u32 cap) { return put_w("C:\\Windows\\System32", out, cap); }
static u32 WIN GetSystemDirectoryA_(char *out, u32 cap) { return put_a("C:\\Windows\\System32", out, cap); }
static u32 WIN GetWindowsDirectoryW_(u16 *out, u32 cap) { return put_w("C:\\Windows", out, cap); }

// Finds a program or file: the program's folder (for programs), the current folder, then PATH. Returns a Mac path or NULL.
static char *search(const char *name, const char *ext, int own_folder) {
  char *p = mac_path(name), *base = strrchr(p, '/'), *found = NULL, *file, *t; base = base ? base + 1 : p; struct stat st;
  asprintf(&file, "%s%s", p, ext && !strchr(base, '.') ? ext : ""); need(file);
  if (base == p && own_folder) { asprintf(&t, "%.*s%s", (int)(strrchr(modules[0].path, '/') + 1 - modules[0].path), modules[0].path, file); if (!stat(need(t), &st) && S_ISREG(st.st_mode)) found = realpath(t, NULL); free(t); }
  if (!found && !stat(file, &st) && S_ISREG(st.st_mode)) found = realpath(file, NULL);
  if (!found && base == p) {
    char *dirs = need(strdup(env_get("PATH") ? env_get("PATH") : "")), *rest = dirs, *d;
    while (!found && (d = strsep(&rest, ";"))) { char *m = mac_path(d); asprintf(&t, "%s/%s", m, file); if (*m && !stat(need(t), &st) && S_ISREG(st.st_mode)) found = realpath(t, NULL); free(t); free(m); }
    free(dirs);
  }
  free(p); free(file); return found;
}
static u32 WIN SearchPathW_(const u16 *path, const u16 *name, const u16 *ext, u32 cap, u16 *out, u16 **part) {
  char *n = dup8(name), *e = A8(ext), *f = NULL;
  if (path) { char *d = dup8(path), *t; asprintf(&t, "%s\\%s", d, n); f = search(need(t), e, 0);
    if (!f) { char *m = mac_path(t); struct stat st; if (!stat(m, &st) && S_ISDIR(st.st_mode)) f = realpath(m, NULL); free(m); } // a folder is found too, when the caller says where to look
    free(t); free(d); } else f = search(n, e, 1);
  free(n); free(e); if (!f) return fail(2);
  char *w = win_path(f); u32 r = put_w(w, out, cap); free(f); free(w);
  if (part && r < cap) { *part = out; for (u16 *c = out; *c; c++) if (*c == '\\') *part = c + 1; }
  return r;
}

static int wild(const char *p, const char *s) {
  for (; *p; p++, s++) {
    if (*p == '*') { while (*p == '*') p++; do if (wild(p, s)) return 1; while (*s++); return 0; }
    if (!*s || (*p != '?' && tolower((u8)*p) != tolower((u8)*s))) return 0;
  }
  return !*s;
}
static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static u32 next_file(Obj *o, u8 *out, int wide) {
  struct stat st; char *p, *n;
  do { if (o->name_next == o->name_count) return fail(18); n = o->names[o->name_next++]; asprintf(&p, "%s/%s", o->dir, n); int r = stat(need(p), &st) && lstat(p, &st); free(p); if (!r) break; } while (1);
  memset(out, 0, wide ? 592 : 320); *(u32 *)out = attributes(&st, n); put_times(out + 4, &st); u32 size[] = {(u32)(st.st_size >> 32), (u32)st.st_size}; if (!S_ISDIR(st.st_mode)) memcpy(out + 28, size, 8);
  if (wide) to16(n, strlen(n), (u16 *)(out + 44), 259); else strlcpy((char *)out + 44, n, 260);
  return 1;
}
static H find_first(const char *name, u8 *out, int wide) {
  char *p = mac_path(name), *cut = strrchr(p, '/'), *pat = cut ? cut + 1 : p; Obj *o = new_obj(FIND); struct dirent *e; o->refs = 1;
  if (cut == p) o->dir = need(strdup("/")); else if (cut) { *cut = 0; o->dir = need(strdup(p)); } else o->dir = need(strdup("."));
  DIR *d = *p || cut == p ? opendir(o->dir) : NULL; if (!strcmp(pat, "*.*")) pat = "*";
  if (d) {
    while ((e = readdir(d))) if (wild(pat, e->d_name)) { o->names = need(realloc(o->names, (size_t)(o->name_count + 1) * sizeof(char *))); o->names[o->name_count++] = need(strdup(e->d_name)); }
    closedir(d); if (o->name_count) qsort(o->names, (size_t)o->name_count, sizeof(char *), by_name);
  }
  free(p); H h = INVALID;
  if (!d) last_error = 3; else if (next_file(o, out, wide)) h = add_handle(o); else last_error = 2;
  pthread_mutex_lock(&big); drop(o); pthread_mutex_unlock(&big); return h;
}
static H WIN FindFirstFileA_(const char *n, u8 *out) { return find_first(n, out, 0); }
static H WIN FindFirstFileW_(const u16 *n, u8 *out) { char *s = dup8(n); H h = find_first(s, out, 1); free(s); return h; }
static H WIN FindFirstFileExW_(const u16 *n, u32 level, u8 *out, u32 op, void *f, u32 flags) { return FindFirstFileW_(n, out); }
static H WIN FindFirstFileExA_(const char *n, u32 level, u8 *out, u32 op, void *f, u32 flags) { return find_first(n, out, 0); }
static u32 WIN FindNextFileA_(H h, u8 *out) { Obj *o = get(h, FIND); return o ? next_file(o, out, 0) : 0; }
static u32 WIN FindNextFileW_(H h, u8 *out) { Obj *o = get(h, FIND); return o ? next_file(o, out, 1) : 0; }

static Obj *thread_object(Thread *t) { Obj *o = new_obj(THREAD); o->refs = 1; o->thread = t; return o; }
static H WIN OpenThread_(u32 access, u32 inherit, u32 id) {
  pthread_mutex_lock(&big); Obj *o = object_of_thread(id, thread_object);
  for (int i = 1; !o && i < MAX_HANDLES; i++) if (handles[i] && handles[i]->kind == THREAD && handles[i]->thread && (u32)handles[i]->thread->teb.tid == id) o = handles[i]; // made, not begun
  if (o) o->refs++; // the thread may end before the handle is made
  pthread_mutex_unlock(&big);
  if (!o) { last_error = 87; return NULL; }
  H h = add_handle(o); pthread_mutex_lock(&big); drop(o); pthread_mutex_unlock(&big); return h;
}
static u32 WIN CreatePipe_(H *r, H *w, void *sa, u32 size) { int p[2]; if (pipe(p)) return ok(-1); fcntl(p[0], F_SETFD, FD_CLOEXEC); fcntl(p[1], F_SETFD, FD_CLOEXEC); *r = handle_for_fd(p[0]); *w = handle_for_fd(p[1]); return 1; }
// ---------- console ----------
static struct termios tty_saved; static int tty_changed, tty_fd = -1; static u32 out_mode = 3, in_mode = 0x1F7;
void restore_console(void) { if (tty_changed) tcsetattr(tty_fd, TCSANOW, &tty_saved); }
static int is_keyboard(Obj *o) { return o->kind == FD && (o->conin || o->fd == 0) && isatty(o->fd); }
static u32 WIN GetConsoleMode_(H h, u32 *mode) { int fd = fd_of(h); if (fd < 0) return 0; if (!isatty(fd)) return fail(6); Obj *o = get(h, FD); *mode = o && is_keyboard(o) ? in_mode : out_mode; return 1; }
static u32 WIN SetConsoleMode_(H h, u32 mode) {
  int fd = fd_of(h); if (fd < 0) return 0; if (!isatty(fd)) return fail(6); Obj *o = get(h, FD); if (!o || !is_keyboard(o)) { out_mode = mode; return 1; }
  struct termios t; if (tcgetattr(fd, &t)) return ok(-1); if (!tty_changed) { tty_saved = t; tty_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3); tty_changed = 1; }
  tcflag_t bits = (mode & 1 ? ISIG : 0) | (mode & 2 ? ICANON : 0) | (mode & 4 ? ECHO : 0); t.c_lflag = (t.c_lflag & ~(tcflag_t)(ISIG | ICANON | ECHO)) | bits; in_mode = mode;
  if (mode & 2) { t.c_lflag |= tty_saved.c_lflag & IEXTEN; t.c_iflag |= tty_saved.c_iflag & (ICRNL | IXON); } // typed lines
  else { t.c_lflag &= ~(tcflag_t)IEXTEN; t.c_iflag &= ~(tcflag_t)(ICRNL | IXON); t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0; } // single keys: Enter is 13, and Ctrl+S, Q and V arrive too
  return ok(tcsetattr(fd, TCSANOW, &t));
}

// Keys as Windows reports them, made from what the terminal sends. shortcut: no mouse and no resize events, and what was taken as a key event is not seen by ReadFile.
typedef struct { u16 type, pad; u32 down; u16 repeat, key, scan, ch; u32 ctrl; } Key; // INPUT_RECORD with a KEY_EVENT in it
static Key keys[512]; static u32 key_first, key_end; static pthread_mutex_t keys_lock = PTHREAD_MUTEX_INITIALIZER;
static void put_key(u16 vk, u16 ch, u32 ctrl) { for (int down = 1; down >= 0; down--) if (key_end - key_first < 512) keys[key_end++ % 512] = (Key){1, 0, (u32)down, 1, vk, 0, ch, ctrl}; }
static int more(int fd, int ms) { if (fd >= FD_SETSIZE) return 0; fd_set set; FD_ZERO(&set); FD_SET(fd, &set); struct timeval t = {0, ms * 1000}; return select(fd + 1, &set, NULL, NULL, &t) > 0; } // macOS cannot poll() a terminal
static size_t put_char(const u8 *b, size_t n, u32 ctrl) { // one character of UTF-8; returns its length
  size_t len = b[0] < 0xC0 ? 1 : b[0] < 0xE0 ? 2 : b[0] < 0xF0 ? 3 : 4; if (len > n) len = 1; u16 w[2]; size_t units = to16((const char *)b, len, w, 2);
  u16 c = w[0], vk = c < 128 && isalnum(c) ? (u16)toupper(c) : c == ' ' ? 32 : 0; if (c < 128 && isupper(c)) ctrl |= 0x10;
  for (size_t i = 0; i < units && i < 2; i++) put_key(vk, w[i], ctrl); return len;
}
static size_t put_sequence(const u8 *b, size_t n) { // ESC [ or ESC O: arrows and the keys around them; returns the length, 0 if it is not one
  size_t i = 2; u32 a = 0, m = 0; while (i < n && b[i] >= '0' && b[i] <= '9') a = a * 10 + b[i++] - '0'; if (i < n && b[i] == ';') for (i++; i < n && b[i] >= '0' && b[i] <= '9';) m = m * 10 + b[i++] - '0'; if (i >= n) return 0;
  u8 last = b[i]; u32 ctrl = m ? ((m - 1) & 1 ? 0x10 : 0) | ((m - 1) & 2 ? 2 : 0) | ((m - 1) & 4 ? 8 : 0) : 0;
  static const u16 tilde[25] = {0, 36, 45, 46, 35, 33, 34, 36, 35, 0, 0, 112, 113, 114, 115, 116, 0, 117, 118, 119, 120, 121, 0, 122, 123}; /* by the number before ~ */ u16 vk = last == 'A' ? 38 : last == 'B' ? 40 : last == 'C' ? 39 : last == 'D' ? 37 : last == 'H' ? 36 : last == 'F' ? 35 : last >= 'P' && last <= 'S' ? (u16)(112 + last - 'P') : last == '~' && a < 25 ? tilde[a] : last == 'Z' ? 9 : 0;
  if (last == 'Z') ctrl = 0x10; if (vk) put_key(vk, last == 'Z' ? 9 : 0, ctrl | (last == 'Z' ? 0 : 0x100)); return i + 1;
}
static void decode(const u8 *b, size_t n) {
  for (size_t i = 0; i < n;) {
    u8 c = b[i];
    if (in_mode & 0x200) { i += put_char(b + i, n - i, 0); continue; } // the program reads the terminal's own sequences
    if (c == 27 && i + 1 < n) { if ((b[i + 1] == '[' || b[i + 1] == 'O')) { size_t used = put_sequence(b + i, n - i); if (used) { i += used; continue; } } i++; i += put_char(b + i, n - i, 2); continue; } // Alt
    if (c == 27) put_key(27, 27, 0); else if (c == 13 || c == 10) put_key(13, 13, 0); else if (c == 9) put_key(9, 9, 0); else if (c == 127) put_key(8, 8, 0);
    else if (!c) put_key(32, 0, 8); else if (c < 32) put_key(c <= 26 ? (u16)('A' + c - 1) : 0, c, 8); else { i += put_char(b + i, n - i, 0); continue; }
    i++;
  }
}
static int unfinished(const u8 *b, size_t n) { // did the read stop inside a sequence or a character
  size_t i = n; while (i && ((b[i - 1] >= '0' && b[i - 1] <= '9') || b[i - 1] == ';')) i--;
  if (b[n - 1] == 27 || (i > 1 && b[i - 2] == 27 && (b[i - 1] == '[' || b[i - 1] == 'O'))) return 1;
  for (i = n; i && n - i < 3 && (b[i - 1] & 0xC0) == 0x80;) i--;
  return i && b[i - 1] >= 0xC0 && (size_t)(b[i - 1] < 0xE0 ? 2 : b[i - 1] < 0xF0 ? 3 : 4) > n - i + 1;
}
static void pump(int fd) { // keys_lock is held: takes in what has been typed
  while (key_end - key_first < 256 && more(fd, 0)) {
    u8 b[64]; ssize_t n = read(fd, b, 32); if (n <= 0) return;
    while (n < 60 && unfinished(b, (size_t)n) && more(fd, 50)) { ssize_t r = read(fd, b + n, 1); if (r <= 0) break; n += r; }
    decode(b, (size_t)n);
  }
}
static int keys_ready(Obj *o) { pthread_mutex_lock(&keys_lock); int r = key_end != key_first || more(o->fd, 0); pthread_mutex_unlock(&keys_lock); return r; } // looks only: ReadFile may be what takes it
static u32 take_keys(H h, Key *out, u32 n, u32 *got, int keep, int wait, int wide) {
  Obj *o = get(h, FD); if (!o || !is_keyboard(o)) return fail(6); *got = 0; if (!n) return 1;
  for (;;) {
    pthread_mutex_lock(&keys_lock); pump(o->fd); u32 at = key_first;
    while (at != key_end && *got < n) { Key k = keys[at++ % 512]; if (!wide && k.ch > 127) k.ch = '?'; out[(*got)++] = k; } // shortcut: the narrow form has no code page
    if (!keep) key_first = at; pthread_mutex_unlock(&keys_lock);
    if (*got || !wait) return 1; more(o->fd, 20);
  }
}
static u32 WIN ReadConsoleInputW_(H h, Key *out, u32 n, u32 *got) { return take_keys(h, out, n, got, 0, 1, 1); }
static u32 WIN ReadConsoleInputA_(H h, Key *out, u32 n, u32 *got) { return take_keys(h, out, n, got, 0, 1, 0); }
static u32 WIN PeekConsoleInputW_(H h, Key *out, u32 n, u32 *got) { return take_keys(h, out, n, got, 1, 0, 1); }
static u32 WIN PeekConsoleInputA_(H h, Key *out, u32 n, u32 *got) { return take_keys(h, out, n, got, 1, 0, 0); }
static u32 WIN GetNumberOfConsoleInputEvents_(H h, u32 *count) { Obj *o = get(h, FD); if (!o || !is_keyboard(o)) return fail(6); pthread_mutex_lock(&keys_lock); pump(o->fd); *count = key_end - key_first; pthread_mutex_unlock(&keys_lock); return 1; }
static u32 WIN FlushConsoleInputBuffer_(H h) { Obj *o = get(h, FD); if (!o || !is_keyboard(o)) return fail(6); pthread_mutex_lock(&keys_lock); key_first = key_end; tcflush(o->fd, TCIFLUSH); pthread_mutex_unlock(&keys_lock); return 1; }
static u32 WIN SetConsoleWindowInfo_(H h, u32 absolute, const void *box) { return 1; } // the window is the terminal's
static u32 WIN GetLargestConsoleWindowSize_(H h) { struct winsize w; int fd = fd_of(h); if (fd < 0 || ioctl(fd, TIOCGWINSZ, &w)) return 0; return (u32)w.ws_col | (u32)w.ws_row << 16; }
static u32 WIN GetConsoleCP_(void) { return 65001; }
static u32 WIN IsValidLocale_(u32 id, u32 how) { return 1; }
static u32 WIN yes1(u64 a) { return 1; } // SetConsoleCP, SetConsoleOutputCP: text is always UTF-8
static u32 WIN WriteConsoleA_(H h, const void *s, u32 n, u32 *put, void *r) { return WriteFile_(h, s, n, put, NULL); }
static u32 WIN WriteConsoleW_(H h, const u16 *s, u32 n, u32 *put, void *r) {
  size_t m = to8(s, n, NULL, 0); char *b = need(malloc(m + 1)); to8(s, n, b, m); u32 k = WriteFile_(h, b, (u32)m, NULL, NULL); free(b); if (put) *put = k ? n : 0; return k;
}
static u32 WIN ReadConsoleA_(H h, char *buf, u32 n, u32 *got, void *c) { return ReadFile_(h, buf, n, got, NULL); }
static u32 WIN ReadConsoleW_(H h, u16 *buf, u32 n, u32 *got, void *c) { // one 8-bit character never becomes more than one 16-bit unit, so reading n fits
  char *b = need(malloc(n + 1ull)); u32 k = 0, r = ReadFile_(h, b, n, &k, NULL); *got = r ? (u32)to16(b, k, buf, n) : 0; free(b); return r;
}
static void escape(H h, const char *fmt, ...) { char b[600]; va_list a; va_start(a, fmt); int n = vsnprintf(b, sizeof b, fmt, a); va_end(a); int fd = fd_of(h); if (fd >= 0 && isatty(fd) && n > 0) WriteFile_(h, b, (u32)(n < 600 ? n : 599), NULL, NULL); }
static u16 text_color = 7;
static u32 WIN SetConsoleTextAttribute_(H h, u16 a) {
  static const char map[] = "04261537"; text_color = a; // Windows counts blue=1 green=2 red=4, terminals red=1 green=2 blue=4
  if ((a & 0xFF) == 7) escape(h, "\033[0m"); else if (a & 0xF0) escape(h, "\033[%c%c;%s%cm", a & 8 ? '9' : '3', map[a & 7], a & 0x80 ? "10" : "4", map[a >> 4 & 7]); else escape(h, "\033[0;%c%cm", a & 8 ? '9' : '3', map[a & 7]);
  return 1;
}
static u32 WIN GetConsoleScreenBufferInfo_(H h, i16 *o) {
  struct winsize w; int fd = fd_of(h); if (fd < 0) return 0; if (ioctl(fd, TIOCGWINSZ, &w)) return fail(6);
  i16 c = (i16)(w.ws_col ? w.ws_col : 80), r = (i16)(w.ws_row ? w.ws_row : 25), v[11] = {c, r, 0, 0, (i16)text_color, 0, 0, (i16)(c - 1), (i16)(r - 1), c, r}; memcpy(o, v, 22); return 1; // the cursor position is not known
}
static u32 WIN SetConsoleCursorPosition_(H h, u32 xy) { escape(h, "\033[%u;%uH", (xy >> 16) + 1, (xy & 0xFFFF) + 1); return 1; }
static u32 WIN GetConsoleCursorInfo_(H h, u32 *i) { i[0] = 25; i[1] = 1; return 1; }
static u32 WIN SetConsoleCursorInfo_(H h, u32 *i) { escape(h, "\033[?25%c", i[1] ? 'h' : 'l'); return 1; }
static u32 WIN FillConsoleOutputCharacterA_(H h, char c, u32 n, u32 xy, u32 *put) { if (c != ' ' || xy) die("drawing in the console this way is not supported yet"); escape(h, "\033[2J"); *put = n; return 1; } // the usual way to clear the screen
static u32 WIN FillConsoleOutputCharacterW_(H h, u16 c, u32 n, u32 xy, u32 *put) { return FillConsoleOutputCharacterA_(h, (char)c, n, xy, put); }
static u32 WIN FillConsoleOutputAttribute_(H h, u16 a, u32 n, u32 xy, u32 *put) { *put = n; return 1; }
static u32 WIN SetConsoleTitleA_(const char *t) { escape((H)std_handle[1], "\033]0;%.500s\007", t); return 1; }
static u32 WIN SetConsoleTitleW_(const u16 *t) { char *s = dup8(t); SetConsoleTitleA_(s); free(s); return 1; }
static H WIN GetConsoleWindow_(void) { return NULL; }

// Ctrl+C: the signal only writes to a pipe, and a waiting thread calls the program's handlers, as Windows does.
static void *ctrl_handlers[16]; static int ctrl_ignore, ctrl_pipe[2]; void WIN (*crt_ctrl_c)(i32);
static void on_sigint(int s) { char c = 0; write(ctrl_pipe[1], &c, 1); }
static u32 WIN ctrl_thread(void *p) {
  for (char c; read(ctrl_pipe[0], &c, 1) >= 0;) {
    if (ctrl_ignore) continue;
    int done = 0; for (int i = 15; i >= 0 && !done; i--) if (ctrl_handlers[i]) done = (u32)CALL(ctrl_handlers[i], 0) != 0;
    if (!done && crt_ctrl_c == (void *)1) done = 1; else if (!done && crt_ctrl_c) { void WIN (*f)(i32) = crt_ctrl_c; crt_ctrl_c = NULL; CALL(f, 2); done = 1; }
    if (!done) finish(0xC000013A);
  }
  return 0;
}
static void *ctrl_main(void *p) { thread_start(p, 1 << 20); ctrl_thread(NULL); return NULL; }
static void ctrl_start(void) {
  static int on; pthread_mutex_lock(&small); int first = !on; on = 1; pthread_mutex_unlock(&small); if (!first) return;
  pthread_t t; if (pipe(ctrl_pipe)) die("cannot create a pipe"); fcntl(ctrl_pipe[0], F_SETFD, FD_CLOEXEC); fcntl(ctrl_pipe[1], F_SETFD, FD_CLOEXEC);
  pthread_create(&t, NULL, ctrl_main, need(mem_alloc(sizeof(Thread), 1))); signal(SIGINT, on_sigint);
}
static u32 WIN SetConsoleCtrlHandler_(void *f, u32 add) {
  ctrl_start(); if (!f) { ctrl_ignore = add != 0; return 1; }
  for (int i = 0; i < 16; i++) if (add ? !ctrl_handlers[i] : ctrl_handlers[i] == f) { ctrl_handlers[i] = add ? f : NULL; return 1; }
  return fail(87);
}
static u32 WIN GenerateConsoleCtrlEvent_(u32 ev, u32 group) { return ok(kill(0, SIGINT)); }

// ---------- memory ----------
static H WIN GetProcessHeap_(void) { return (H)0x10000; }
static H WIN HeapCreate_(u32 f, u64 a, u64 b) { return (H)0x10000; }
static u32 WIN HeapSetInformation_(H h, u32 c, void *p, u64 n) { return 1; }
static u32 WIN HeapValidate_(H h, u32 f, void *p) { return 1; }
// Programs may ask how big a block is and expect the exact answer, so its last four bytes hold how much of it is spare.
static void *sized(void *p, u64 n) { if (p) { u64 all = malloc_size(p); u32 spare = (u32)(all - n); memcpy((u8 *)p + all - 4, &spare, 4); } return p; }
int mem_free(void *p) { if (is32) return low_free(p); free(p); return 1; }
void *mem_alloc(u64 n, int zero) { return is32 ? low_alloc(n, zero) : n > 1ull << 46 ? NULL : sized(zero ? calloc(1, n + 4) : malloc(n + 4), n); }
u64 mem_size(void *p) { if (is32) return low_size(p); u64 all = malloc_size(p); u32 spare; if (all < 4) return all; memcpy(&spare, (u8 *)p + all - 4, 4); return spare < 4 || spare > all ? all : all - spare; }
void *mem_resize(void *p, u64 n, int zero) { if (!p) return mem_alloc(n, zero); if (is32) return low_resize(p, n, zero, 0); u64 old = mem_size(p); void *q = n > 1ull << 46 ? NULL : sized(realloc(p, n + 4), n); if (q && zero && n > old) { memset((u8 *)q + old, 0, n - old); sized(q, n); } return q; }
static void *WIN HeapAlloc_(H h, u32 f, u64 n) { void *p = mem_alloc(n, f & 8); if (!p) last_error = 8; return p; }
static u32 WIN HeapFree_(H h, u32 f, void *p) { return mem_free(p) ? 1 : fail(87); }
static u64 WIN HeapSize_(H h, u32 f, void *p) { return p ? mem_size(p) : 0; }
static void *WIN HeapReAlloc_(H h, u32 f, void *p, u64 n) {
  if (is32) { void *q = low_resize(p, n, f & 8, f & 0x10); if (!q) last_error = 8; return q; }
  if (f & 0x10 && n > mem_size(p)) { last_error = 8; return NULL; } // must stay where it is
  if (f & 0x10) return sized(p, n);
  void *q = mem_resize(p, n, f & 8); if (!q) last_error = 8;
  return q;
}
// Global and local memory: we never hand out movable blocks, so a handle is the address itself.
static void *WIN LocalAlloc_(u32 f, u64 n) { return HeapAlloc_(NULL, f & 0x40 ? 8 : 0, n); }
static void *WIN LocalReAlloc_(void *p, u64 n, u32 f) { return HeapReAlloc_(NULL, f & 0x40 ? 8 : 0, p, n); }
static void *WIN LocalFree_(void *p) { mem_free(p); return NULL; }
static void *WIN GlobalLock_(void *p) { return p; }
static u32 WIN GlobalUnlock_(void *p) { last_error = 0; return 0; }
static u64 WIN GlobalSize_(void *p) { return p ? mem_size(p) : 0; }

static struct { u64 base, size; } areas[4096]; static pthread_mutex_t area_lock = PTHREAD_MUTEX_INITIALIZER; // from VirtualAlloc and MapViewOfFile
static int area_add(u64 b, u64 n) { pthread_mutex_lock(&area_lock); int i = 0; while (i < 4096 && areas[i].base) i++; if (i < 4096) { areas[i].base = b; areas[i].size = n; } pthread_mutex_unlock(&area_lock); return i < 4096; }
static u64 area_of(u64 a, u64 *base) { for (int i = 0; i < 4096; i++) if (areas[i].base && a >= areas[i].base && a - areas[i].base < areas[i].size) { *base = areas[i].base; return areas[i].size; } return 0; }
static u32 area_free(u64 b) {
  pthread_mutex_lock(&area_lock); u32 r = 0; for (int i = 0; i < 4096; i++) if (b && areas[i].base == b) { if (is32) low_unmap(b, areas[i].size); else munmap((void *)b, areas[i].size); areas[i].base = 0; r = 1; break; } pthread_mutex_unlock(&area_lock);
  return r ? r : fail(487);
}
static int prot_of(u32 p) { switch (p & 0xFF) { case 1: return 0; case 2: return 1; case 4: case 8: return 3; case 0x10: case 0x20: return 5; case 0x40: case 0x80: return 7; default: return -1; } }
static u32 protect_of(int p) { static const u8 t[] = {1, 2, 4, 4, 0x10, 0x20, 0x40, 0x40}; return t[p & 7]; }
static void *WIN VirtualAlloc_(u64 want, u64 n, u32 type, u32 protect) {
  int p = prot_of(protect); if (p < 0 || !n) { last_error = 87; return NULL; }
  u64 base, start = want & -(u64)PAGE, len = (want - start + n + PAGE - 1) & -(u64)PAGE;
  if (want && area_of(start, &base)) { // commit part of an earlier reservation
    u64 size = area_of(start, &base); if (start + len > base + size || !(type & 0x1000)) { last_error = 487; return NULL; }
    if (mprotect((void *)start, len, p)) { ok(-1); return NULL; }
    return (void *)start;
  }
  if (!(type & 0x3000)) { last_error = 87; return NULL; }
  if (!(type & 0x1000)) p = 0;
  u64 a; if (is32) { start = want & -65536ull; len = (want - start + n + PAGE - 1) & -(u64)PAGE; a = low_map(start, len, p); if (!a) { last_error = want ? 487 : 8; return NULL; } }
  else if (want) { start = want & -65536ull; len = (want - start + n + PAGE - 1) & -(u64)PAGE; a = (u64)mmap((void *)start, len, p, MAP_PRIVATE | MAP_ANON, -1, 0); if (a != start) { if (a != ~0ull) munmap((void *)a, len); last_error = 487; return NULL; } }
  else { // Windows gives out addresses in steps of 64 KB
    u64 raw = (u64)mmap(NULL, len + 65536, p, MAP_PRIVATE | MAP_ANON, -1, 0); if (raw == ~0ull) { last_error = 8; return NULL; }
    a = (raw + 65535) & -65536ull; if (a > raw) munmap((void *)raw, a - raw); munmap((void *)(a + len), raw + 65536 - a);
  }
  if (!area_add(a, len)) { if (is32) low_unmap(a, len); else munmap((void *)a, len); last_error = 8; return NULL; }
  return (void *)a;
}
static u32 WIN VirtualFree_(u64 a, u64 n, u32 type) {
  if (type == 0x8000) return n ? fail(87) : area_free(a);
  u64 base, size = area_of(a, &base); if (type != 0x4000 || !size) return fail(487);
  if (!n) { a = base; n = size; } u64 s = a & -(u64)PAGE, e = (a + n + PAGE - 1) & -(u64)PAGE; if (e > base + size) return fail(487);
  return mmap((void *)s, e - s, 0, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED ? ok(-1) : 1;
}
static int region(u64 a, u64 *start, u64 *size, int *prot) {
  mach_vm_address_t s = a; mach_vm_size_t n = 0; vm_region_basic_info_data_64_t i; mach_msg_type_number_t c = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t o;
  if (mach_vm_region(mach_task_self(), &s, &n, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&i, &c, &o)) return 0;
  *start = s; *size = n; *prot = i.protection; return 1;
}
static u32 WIN VirtualProtect_(u64 a, u64 n, u32 protect, u32 *old) {
  int p = prot_of(protect), was; u64 s, z, from = a & -(u64)PAGE; if (p < 0 || !old) return fail(87);
  if (!region(from, &s, &z, &was) || s > from) return fail(487);
  *old = protect_of(was); return ok(mprotect((void *)from, (a + n - from + PAGE - 1) & -(u64)PAGE, p));
}
static u64 WIN VirtualQuery_(u64 a, u64 *result, u64 n) {
  u64 full[6], *out = is32 ? full : result, size_ = is32 ? 28 : 48; if (n < size_) return fail(24);
  #define ANSWER { if (is32) { u32 *q = (u32 *)result, *f = (u32 *)full; q[0] = (u32)full[0]; q[1] = (u32)full[1]; q[2] = f[4]; q[3] = (u32)full[3]; q[4] = f[8]; q[5] = f[9]; q[6] = f[10]; } return size_; }
  if (is32 && a >= 0x7FFF0000) return fail(87);
  u64 page = a & -(u64)PAGE, s, z, base = page; int p; memset(out, 0, 48); u32 *w = (u32 *)out; out[0] = page;
  int mapped = region(page, &s, &z, &p); if (!mapped) { if (page >> 47) return fail(87); s = 1ull << 47; }
  if (!mapped || s > page) { out[3] = s - page; w[8] = 0x10000; w[9] = 1; ANSWER } // free
  u64 end = s + z; Module *m = module_at(page); u64 size = area_of(page, &base);
  if (m) { base = (u64)m->base; if (end > base + m->size) end = base + m->size; } else if (size) { if (end > base + size) end = base + size; } else base = s;
  out[1] = base; w[4] = m ? 0x80 : 4; out[3] = end - page; w[8] = !m && size && !p ? 0x2000 : 0x1000; w[9] = w[8] == 0x2000 ? 0 : protect_of(p); w[10] = m ? 0x1000000 : 0x20000; ANSWER
}
static void WIN GetSystemInfo_(u8 *o) { if (is32) { u32 n = (u32)sysconf(_SC_NPROCESSORS_ONLN), v[9] = {0, PAGE, 0x10000, 0x7FFEFFFF, (1u << n) - 1, n, 586, 0x10000, 6}; memcpy(o, v, 36); return; } memset(o, 0, 48); *(u16 *)o = 9; *(u32 *)(o + 4) = PAGE; *(u64 *)(o + 8) = 0x10000; *(u64 *)(o + 16) = 0x7FFFFFFEFFFF; long n = sysconf(_SC_NPROCESSORS_ONLN); *(u64 *)(o + 24) = (1ull << n) - 1; *(u32 *)(o + 32) = (u32)n; *(u32 *)(o + 36) = 8664; *(u32 *)(o + 40) = 0x10000; *(u16 *)(o + 44) = 6; }
static u32 WIN GlobalMemoryStatusEx_(u32 *o) {
  u64 total = 0; size_t n = 8; sysctlbyname("hw.memsize", &total, &n, NULL, 0); vm_statistics64_data_t v; mach_msg_type_number_t c = HOST_VM_INFO64_COUNT;
  u64 avail = host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&v, &c) ? total / 4 : (u64)(v.free_count + v.inactive_count) * vm_kernel_page_size;
  u64 q[7] = {total, avail, total, avail, 0x7FFFFFFE0000, 0x7FFF00000000, 0}; o[1] = (u32)(100 - avail * 100 / total); memcpy(o + 2, q, 56); return 1;
}

static void WIN GlobalMemoryStatus_(u8 *o) { // the old one. In 32-bit programs its numbers stop at 2 GB
  u64 q[8]; GlobalMemoryStatusEx_((u32 *)q); u32 load = ((u32 *)q)[1]; *(u32 *)o = is32 ? 32 : 56; *(u32 *)(o + 4) = load; for (int i = 0; i < 6; i++) putp(o + 8, i, is32 && q[i + 1] > 0x7FFFFFFF ? 0x7FFFFFFF : q[i + 1]);
}

static H mapping(H h, u32 protect, u32 hi, u32 lo, const void *name, int wide) {
  u64 size = (u64)hi << 32 | lo; int fd; struct stat st;
  char *path = NULL; int first = 1; fd = -1;
  if (h == INVALID && name) { char *n = object_name(name, wide); if (n && (fd = share_open(n, MAP, 1, &first, &path)) >= 0) {
    if (first) { if (ftruncate(fd, 0) || ftruncate(fd, (off_t)size)) { ok(-1); unlink(path); free(path); free(n); close(fd); return NULL; } flock(fd, LOCK_SH); } else if (!fstat(fd, &st)) size = (u64)st.st_size; } free(n); }
  if (h != INVALID) { int from = fd_of(h); if (from < 0) return NULL; fd = fcntl(from, F_DUPFD_CLOEXEC, 0); if (fd < 0 || fstat(fd, &st)) { ok(-1); return NULL; } if (!size) size = (u64)st.st_size; else if ((u64)st.st_size < size && (protect & 0xFF) == 4) ftruncate(fd, (off_t)size); }
  else if (fd < 0) { const char *dir = getenv("TMPDIR"); char t[PATH_MAX]; snprintf(t, sizeof t, "%s/winrun.XXXXXX", dir && *dir ? dir : "/tmp"); fd = mkstemp(t); if (fd < 0) { ok(-1); return NULL; } unlink(t); if (ftruncate(fd, (off_t)size)) { ok(-1); close(fd); return NULL; } }
  if (!size) { close(fd); free(path); last_error = 1006; return NULL; }
  Obj *o = new_obj(MAP); o->fd = fd; o->size = size; o->share = path; H made = named(o, name, wide); if (made && !first) last_error = 183; return made;
}
static H WIN CreateFileMappingW_(H h, void *sa, u32 protect, u32 hi, u32 lo, const u16 *name) { return mapping(h, protect, hi, lo, name, 1); }
static H WIN CreateFileMappingA_(H h, void *sa, u32 protect, u32 hi, u32 lo, const char *name) { return mapping(h, protect, hi, lo, name, 0); }
static void *WIN MapViewOfFile_(H h, u32 access, u32 hi, u32 lo, u64 n) {
  Obj *o = get(h, MAP); if (!o) return NULL; u64 off = (u64)hi << 32 | lo; if (off % 65536 || off > o->size || n > o->size - off) { last_error = 87; return NULL; }
  if (!n) n = o->size - off;
  u64 low = is32 ? low_map(0, n, PROT_READ) : 0; if (is32 && !low) { last_error = 8; return NULL; }
  void *p = mmap((void *)low, n, PROT_READ | (access & 3 ? PROT_WRITE : 0), (access & 1 ? MAP_PRIVATE : MAP_SHARED) | (is32 ? MAP_FIXED : 0), o->fd, (off_t)off); if (p == MAP_FAILED) { ok(-1); return NULL; }
  area_add((u64)p, n); return p;
}
static u32 WIN UnmapViewOfFile_(u64 p) { return area_free(p); }
static u32 WIN FlushViewOfFile_(void *p, u64 n) { u64 b, s = area_of((u64)p, &b); return s ? ok(msync((void *)b, s, MS_SYNC)) : fail(487); }

// ---------- processes ----------
static void WIN ExitProcess_(u32 code) { leave(code); }
static H WIN GetCurrentProcess_(void) { return INVALID; }
static u32 WIN GetCurrentProcessId_(void) { return (u32)getpid(); }
static u32 WIN GetProcessId_(H h) { if (h == INVALID) return (u32)getpid(); Obj *o = get(h, PROC); return o ? (u32)o->pid : 0; }
static u32 WIN TerminateProcess_(H h, u32 code) { if (h == INVALID) finish(code); 
  pthread_mutex_lock(&big); Obj *o = peek(h, PROC); u32 r = o != NULL; if (o && !o->on) { if (kill(o->pid, SIGKILL)) r = fail(5); else { o->killed = 1; o->code = code; } } pthread_mutex_unlock(&big); return r;
}
static char *WIN GetCommandLineA_(void) { return cmdline_a; }
static u16 *WIN GetCommandLineW_(void) { return cmdline_w; }
static void WIN GetStartupInfo_(u8 *si) { u32 n = is32 ? 68 : 104; memset(si, 0, n); *(u32 *)si = n; }

char *join(int n, char **v, int quote) { // quotes arguments the way Windows programs split them again
  size_t cap = 1; for (int i = 0; i < n; i++) cap += strlen(v[i]) * 2 + 3;
  char *out = need(malloc(cap)), *o = out;
  for (int i = 0; i < n; i++) {
    if (i) *o++ = ' ';
    int q = quote && (!*v[i] || i == 0 || strpbrk(v[i], " \t\"")), bs = 0; if (q) *o++ = '"';
    for (char *c = v[i]; *c; c++) { if (quote && *c == '"') while (bs-- >= 0) *o++ = '\\'; bs = *c == '\\' ? bs + 1 : 0; *o++ = *c; }
    if (q) { while (bs-- > 0) *o++ = '\\'; *o++ = '"'; }
  }
  *o = 0; return out;
}

typedef struct { Obj *o; int pipe; } Child;
static void *watch_child(void *arg) { // turns the end of a child into a waitable object
  Child c = *(Child *)arg; free(arg); u32 code; int st, r; ssize_t n; while ((n = read(c.pipe, &code, 4)) < 0 && errno == EINTR); close(c.pipe);
  siginfo_t si; while (waitid(P_PID, (id_t)c.o->pid, &si, WEXITED | WNOWAIT) < 0 && errno == EINTR);
  pthread_mutex_lock(&big); // reaped under the lock, so TerminateProcess never hits another process with the same number
  while ((r = waitpid(c.o->pid, &st, 0)) < 0 && errno == EINTR);
  if (n != 4) code = r < 0 ? 1 : WIFEXITED(st) ? (u32)WEXITSTATUS(st) : 128 + (u32)WTERMSIG(st);
  if (n == 4 || !c.o->killed) c.o->code = code;
  c.o->on = 1; pthread_cond_broadcast(&changed); drop(c.o); pthread_mutex_unlock(&big); return NULL;
}
static Obj *spawn(const char *app, const char *cmd, u32 flags, char **env, const char *dir, const u8 *si) { // the result has one reference
  if (!app && !cmd) { last_error = 87; return NULL; }
  char *exe = NULL, *name = need(strdup(app ? app : cmd));
  if (app) exe = search(name, NULL, 0);
  else if (*name == '"') { name[1 + strcspn(name + 1, "\"")] = 0; exe = search(name + 1, ".exe", 1); }
  else for (char *end = name + strcspn(name, " \t"); !exe;) { char c = *end; *end = 0; exe = search(name, ".exe", 1); *end = c; if (!c) break; end += 1 + strcspn(end + 1, " \t"); } // "C:\My Program\a.exe x" may have no quotes
  free(name); if (!exe) { last_error = 2; return NULL; }
  char mz[2] = {0}; int fd = open(exe, O_RDONLY | O_CLOEXEC), out[2], std[3]; if (fd >= 0) { read(fd, mz, 2); close(fd); }
  if (memcmp(mz, "MZ", 2)) { free(exe); last_error = 193; return NULL; }
  if (pipe(out)) { free(exe); ok(-1); return NULL; }
  posix_spawn_file_actions_t fa; posix_spawnattr_t at; posix_spawn_file_actions_init(&fa); posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at, (short)(POSIX_SPAWN_CLOEXEC_DEFAULT | (flags & 4 ? POSIX_SPAWN_START_SUSPENDED : 0)));
  for (int i = 0; i < 3; i++) { // copies above 9 first, so swapped handles do not overwrite each other
    int s = si && *(const u32 *)(si + (is32 ? 44 : 60)) & 0x100 ? fd_of((H)geth(si + (is32 ? 56 : 80), i)) : fd_of((H)std_handle[i]); std[i] = s < 0 ? -1 : fcntl(s, F_DUPFD_CLOEXEC, 10); if (std[i] >= 0) posix_spawn_file_actions_adddup2(&fa, std[i], i);
  }
  int high = fcntl(out[1], F_DUPFD_CLOEXEC, 10); close(out[1]); fcntl(out[0], F_SETFD, FD_CLOEXEC); posix_spawn_file_actions_adddup2(&fa, high, 3);
  if (dir) { char *d = mac_path(dir); posix_spawn_file_actions_addchdir_np(&fa, d); free(d); }
  char **from = env ? env : environ; int n = 0; while (from[n]) n++;
  char **e = need(calloc((size_t)n + 3, sizeof *e)); memcpy(e, from, (size_t)n * sizeof *e); e[n++] = "WINRUN_EXIT_FD=3"; if (env) e[n] = "SystemRoot=C:\\Windows";
  char *argv[] = {engine_path, "--cmdline", (char *)(cmd ? cmd : app), exe, NULL}; pid_t pid; int r = posix_spawn(&pid, engine_path, &fa, &at, argv, e);
  posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at); free(exe); free(e); close(high); for (int i = 0; i < 3; i++) if (std[i] >= 0) close(std[i]);
  if (r) { close(out[0]); last_error = err_from(r); return NULL; }
  Obj *o = new_obj(PROC); o->pid = pid; o->refs = 2; o->suspended = flags & 4 ? 1 : 0; Child *c = need(malloc(sizeof *c)); *c = (Child){o, out[0]}; pthread_t t; if (pthread_create(&t, NULL, watch_child, c)) die("cannot start a thread"); pthread_detach(t);
  return o;
}
static void release(Obj *o) { pthread_mutex_lock(&big); drop(o); pthread_mutex_unlock(&big); }
i64 run_program(const char *app, const char *cmd, int wait) {
  Obj *o = spawn(app, cmd, 0, NULL, NULL, NULL); if (!o) return -1;
  if (!wait) { H h = add_handle(o); release(o); return (i64)h; }
  pthread_mutex_lock(&big); while (!o->on) pthread_cond_wait(&changed, &big); u32 code = o->code; drop(o); pthread_mutex_unlock(&big); return code;
}
static u32 create_process(char *app, char *cmd, u32 flags, void *env, int wide, char *dir, u8 *si, u64 *pi) {
  char **e = NULL; int n = 0;
  if (env) for (size_t i = 0;; ) { char *s = wide ? dup8((u16 *)env + i) : need(strdup((char *)env + i)); if (!*s) { free(s); break; } i += (wide ? wlen((u16 *)env + i) : strlen(s)) + 1; e = need(realloc(e, (size_t)(n + 2) * sizeof *e)); e[n++] = s; e[n] = NULL; }
  char *none[] = {NULL}; Obj *o = spawn(app, cmd, flags, env ? (e ? e : none) : NULL, dir, si);
  for (int i = 0; i < n; i++) free(e[i]);
  free(e); if (!o) return 0;
  putp(pi, 0, (u64)add_handle(o)); putp(pi, 1, (u64)add_handle(o)); u32 *id = (u32 *)pi + (is32 ? 2 : 4); id[0] = id[1] = (u32)o->pid; release(o); return 1;
}

static u32 WIN CreateProcessA_(char *app, char *cmd, void *a, void *b, u32 inh, u32 fl, void *env, char *dir, u8 *si, u64 *pi) { return create_process(app, cmd, fl, env, (fl & 0x400) != 0, dir, si, pi); }
static u32 WIN CreateProcessW_(u16 *app, u16 *cmd, void *a, void *b, u32 inh, u32 fl, void *env, u16 *dir, u8 *si, u64 *pi) {
  char *A = A8(app), *C = A8(cmd), *D = A8(dir); u32 r = create_process(A, C, fl, env, (fl & 0x400) != 0, D, si, pi); free(A); free(C); free(D); return r;
}
static u32 WIN QueryFullProcessImageNameW_(H h, u32 fl, u16 *out, u32 *n) { if (h != INVALID) return fail(31); u32 k = GetModuleFileNameW_(NULL, out, *n); if (k >= *n) return fail(122); *n = k; return 1; }
static H WIN CreateToolhelp32Snapshot_(u32 what, u32 id) { last_error = 5; return INVALID; } static u32 WIN Process32FirstW_(H h, void *p) { return fail(6); } static u32 WIN Process32First_(H h, void *p) { return fail(6); } static u32 WIN Process32Next_(H h, void *p) { return fail(6); } static u32 WIN Process32NextW_(H h, void *p) { return fail(6); } // a program does not get to see the others
static H WIN OpenFileMappingW_(u32 access, u32 inherit, const u16 *name) { return opened(name, 1, MAP); }
static H WIN OpenFileMappingA_(u32 access, u32 inherit, const char *name) { return opened(name, 0, MAP); }
static u32 WIN EnumSystemLocalesW_(void *fn, u32 fl) { u16 *t = give16("00000409"); CALL(fn, (u64)t); mem_free(t); return 1; }
static u32 WIN GetExitCodeProcess_(H h, u32 *code) { if (h == INVALID) { *code = 259; return 1; } Obj *o = get(h, PROC); if (!o) return 0; *code = o->on ? o->code : 259; return 1; }
// shortcut: job objects group nothing, so child programs outlive a killed parent. Use process groups if that matters.
static H WIN CreateJobObjectA_(void *sa, const char *n) { return add_handle(new_obj(JOB)); }
static u32 WIN QueryInformationJobObject_(H h, u32 c, void *p, u32 n, u32 *ret) { memset(p, 0, n); if (ret) *ret = n; return 1; }
static u32 WIN SetInformationJobObject_(H h, u32 c, void *p, u32 n) { return 1; }
static u32 WIN AssignProcessToJobObject_(H h, H p) { return 1; }

// ---------- DLLs ----------
static H module_handle(const char *name, int load) {
  int i = builtin_dll(name); if (i) return (H)(0x20000ull + 16 * (u32)i); // our own DLLs are not in memory as files, so this is only a number
  if (load) { Module *m = load_library(name); return m ? m->base : NULL; }
  const char *b = strrchr(name, '\\'); b = b ? b + 1 : name; size_t n = strlen(b);
  for (int k = 0; k < module_count; k++) { char *f = strrchr(modules[k].path, '/') + 1; if (!strcasecmp(f, b) || (!strncasecmp(f, b, n) && !strcasecmp(f + n, ".dll"))) return modules[k].base; }
  last_error = 126; return NULL;
}
static H WIN GetModuleHandleA_(const char *n) { return n ? module_handle(n, 0) : modules[0].base; }
static H WIN GetModuleHandleW_(const u16 *n) { if (!n) return modules[0].base; char *s = dup8(n); H r = module_handle(s, 0); free(s); return r; }
static u32 WIN GetModuleHandleExW_(u32 f, const u16 *n, H *out) { if (f & 4) { Module *m = module_at((u64)n); *out = m ? m->base : NULL; if (!m) last_error = 126; } else *out = GetModuleHandleW_(n); return *out != NULL; }
static H WIN LoadLibraryA_(const char *n) { return module_handle(n, 1); }
static H WIN LoadLibraryExA_(const char *n, H f, u32 fl) { return module_handle(n, 1); }
static H WIN LoadLibraryW_(const u16 *n) { char *s = dup8(n); H r = module_handle(s, 1); free(s); return r; }
static H WIN LoadLibraryExW_(const u16 *n, H f, u32 fl) { return LoadLibraryW_(n); }
static u32 WIN FreeLibrary_(H m) { return 1; } // shortcut: DLLs stay loaded until the program ends
static void *WIN GetProcAddress_(H h, const char *name) {
  Module *m = h ? module_at((u64)h) : &modules[0]; void *f = m ? find_export(m, name) : (u64)name < 0x10000 ? by_number((int)(((u64)h - 0x20000) / 16), (u32)(u64)name) : find_builtin(name); if (!f) last_error = 127; return f;
}
static char *module_file(H h) { Module *m = h ? module_at((u64)h) : &modules[0]; return m ? win_path(m->path) : need(strdup("C:\\Windows\\System32\\kernel32.dll")); }
static u32 WIN GetModuleHandleExA_(u32 f, const char *n, H *out) { u16 *w = !(f & 4) && n ? dup16(n) : NULL; u32 r = GetModuleHandleExW_(f, f & 4 ? (const u16 *)n : w, out); free(w); return r; }
u32 WIN GetModuleFileNameW_(H m, u16 *out, u32 cap) { char *w = module_file(m); size_t n = to16(w, strlen(w) + 1, out, cap); free(w); if (n <= cap) { last_error = 0; return (u32)n - 1; } if (cap) out[cap - 1] = 0; last_error = 122; return cap; }
static u32 WIN GetModuleFileNameA_(H m, char *out, u32 cap) { char *w = module_file(m); size_t n = strlcpy(out, w, cap); free(w); if (n < cap) { last_error = 0; return (u32)n; } last_error = 122; return cap; }
static u32 WIN DisableThreadLibraryCalls_(H m) { return 1; }

// ---------- time ----------
static void WIN GetSystemTimeAsFileTime_(u64 *ft) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); u64 v = filetime(t); memcpy(ft, &v, 8); }
static u32 WIN QueryPerformanceCounter_(u64 *c) { *c = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 100; return 1; }
static u32 WIN QueryPerformanceFrequency_(u64 *c) { *c = 10000000; return 1; }
static u64 WIN GetTickCount64_(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000; }
static u32 WIN GetTickCount_(void) { return (u32)GetTickCount64_(); }
static void put_system(u16 *o, const struct tm *t, u64 ft) { u16 v[8] = {(u16)(t->tm_year + 1900), (u16)(t->tm_mon + 1), (u16)t->tm_wday, (u16)t->tm_mday, (u16)t->tm_hour, (u16)t->tm_min, (u16)t->tm_sec, (u16)(ft / 10000 % 1000)}; memcpy(o, v, 16); }
static u32 WIN FileTimeToSystemTime_(const u64 *ft, u16 *o) { struct tm t; u64 v; memcpy(&v, ft, 8); time_t s = from_filetime(v).tv_sec; if (v >> 63 || !gmtime_r(&s, &t)) return fail(87); put_system(o, &t, v); return 1; }
static u32 WIN SystemTimeToFileTime_(const u16 *s, u64 *ft) {
  struct tm t = {.tm_year = s[0] - 1900, .tm_mon = s[1] - 1, .tm_mday = s[3], .tm_hour = s[4], .tm_min = s[5], .tm_sec = s[6]};
  if (s[0] < 1601 || !s[1] || s[1] > 12 || !s[3] || s[3] > 31 || s[4] > 23 || s[5] > 59 || s[6] > 59 || s[7] > 999) return fail(87);
  u64 v = filetime((struct timespec){timegm(&t), s[7] * 1000000L}); memcpy(ft, &v, 8); return 1;
}
static u32 WIN FileTimeToLocalFileTime_(const u64 *a, u64 *b) { u64 v; struct tm t; memcpy(&v, a, 8); time_t s = from_filetime(v).tv_sec; localtime_r(&s, &t); v += (u64)(t.tm_gmtoff * 10000000); memcpy(b, &v, 8); return 1; }
static u32 WIN LocalFileTimeToFileTime_(const u64 *a, u64 *b) { u64 v; struct tm t; memcpy(&v, a, 8); time_t s = from_filetime(v).tv_sec; gmtime_r(&s, &t); t.tm_isdst = -1; time_t u = mktime(&t); v += (u64)((u - s) * 10000000); memcpy(b, &v, 8); return 1; }
static u32 WIN SystemTimeToTzSpecificLocalTime_(const void *tz, const u16 *a, u16 *b) { if (tz) die("time zones other than the current one are not supported yet"); u64 v; return SystemTimeToFileTime_(a, &v) && FileTimeToLocalFileTime_(&v, &v) && FileTimeToSystemTime_(&v, b); }
static u32 WIN TzSpecificLocalTimeToSystemTime_(const void *tz, const u16 *a, u16 *b) { if (tz) die("time zones other than the current one are not supported yet"); u64 v; return SystemTimeToFileTime_(a, &v) && LocalFileTimeToFileTime_(&v, &v) && FileTimeToSystemTime_(&v, b); }
static void WIN GetSystemTime_(u16 *o) { u64 v; GetSystemTimeAsFileTime_(&v); FileTimeToSystemTime_(&v, o); }
static u32 WIN DosDateTimeToFileTime_(u16 d, u16 t, u64 *ft) { u16 s[8] = {(u16)(1980 + (d >> 9)), d >> 5 & 15, 0, d & 31, t >> 11, t >> 5 & 63, (u16)((t & 31) * 2), 0}; return SystemTimeToFileTime_(s, ft); }
static void WIN GetLocalTime_(u16 *o) { u64 v; GetSystemTimeAsFileTime_(&v); FileTimeToLocalFileTime_(&v, &v); FileTimeToSystemTime_(&v, o); }
static u32 WIN GetTimeZoneInformation_(u8 *o) { // shortcut: today's offset without the summer time rule, so old dates may be an hour off
  time_t now = time(NULL); struct tm t; localtime_r(&now, &t); memset(o, 0, 172); *(i32 *)o = (i32)(-t.tm_gmtoff / 60); to16(t.tm_zone, strlen(t.tm_zone), (u16 *)(o + 4), 31); to16(t.tm_zone, strlen(t.tm_zone), (u16 *)(o + 88), 31); return 0;
}

// ---------- language ----------
// Programs are told "code page 1252", but 8-bit text is really UTF-8 and passes through unchanged.
static u32 WIN GetACP_(void) { return 1252; }
static u32 WIN IsValidCodePage_(u32 cp) { return cp == 1252 || cp == 65001; }
static u32 WIN GetCPInfo_(u32 cp, u8 *info) { memset(info, 0, 20); *(u32 *)info = cp == 65001 ? 4 : 1; info[4] = '?'; return 1; }
static u32 WIN IsDBCSLeadByte_(u8 c) { return 0; }
static u32 WIN MultiByteToWideChar_(u32 cp, u32 f, const char *s, int n, u16 *out, int cap) {
  if (!n || !s || cap < 0) return fail(87);
  size_t len = n < 0 ? strlen(s) + 1 : (size_t)n, m = to16(s, len, cap ? out : NULL, (size_t)cap);
  return f & 8 && bad_text ? fail(1113) : cap && m > (size_t)cap ? fail(122) : (u32)m;
}
static u32 WIN WideCharToMultiByte_(u32 cp, u32 f, const u16 *s, int n, char *out, int cap, void *d, u32 *used) {
  if (!n || !s || cap < 0) return fail(87);
  size_t len = n < 0 ? wlen(s) + 1 : (size_t)n, m = to8(s, len, cap ? out : NULL, (size_t)cap); if (used) *used = 0;
  return cap && m > (size_t)cap ? fail(122) : (u32)m;
}
static u16 ctype1(u16 c) {
  static u16 known[0x10000]; // Programs ask one character at a time, and the locale is set once. 0: not asked yet, as no kind is empty
  if (known[c]) return known[c];
  wint_t w = c;
  return known[c] = (u16)((iswupper(w) ? 1 : 0) | (iswlower(w) ? 2 : 0) | (c >= '0' && c <= '9' ? 4 : 0) | (iswspace(w) ? 8 : 0) | (iswpunct(w) ? 16 : 0) |
    (iswcntrl(w) ? 32 : 0) | (c == ' ' || c == '\t' ? 64 : 0) | (c < 128 && iswxdigit(w) ? 128 : 0) | (iswalpha(w) ? 256 : 0) | (c ? 0x200 : 0x220));
}
static u32 WIN GetStringTypeW_(u32 type, const u16 *s, int n, u16 *out) { if (type != 1) return fail(87); size_t len = n < 0 ? wlen(s) + 1 : (size_t)n; for (size_t i = 0; i < len; i++) out[i] = ctype1(s[i]); return 1; }
static u32 WIN GetStringTypeExW_(u32 lc, u32 type, const u16 *s, int n, u16 *out) { return GetStringTypeW_(type, s, n, out); }
static u32 WIN GetStringTypeA_(u32 lc, u32 type, const u8 *s, int n, u16 *out) { if (type != 1) return fail(87); size_t len = n < 0 ? strlen((char *)s) + 1 : (size_t)n; for (size_t i = 0; i < len; i++) out[i] = s[i] < 128 ? ctype1(s[i]) : 0; return 1; }
static u32 WIN GetStringTypeExA_(u32 lc, u32 type, const u8 *s, int n, u16 *out) { return GetStringTypeA_(lc, type, s, n, out); }
static u32 map_case(u32 f, u32 c) { return (u32)(f & 0x200 ? towupper((wint_t)c) : f & 0x100 ? towlower((wint_t)c) : (wint_t)c); }
static u32 WIN LCMapStringW_(u32 lc, u32 f, const u16 *s, int n, u16 *out, int cap) {
  if (f & 0x400) return fail(87);
  size_t len = n < 0 ? wlen(s) + 1 : (size_t)n; if (!cap) return (u32)len; if (len > (size_t)cap) return fail(122);
  for (size_t i = 0; i < len; i++) out[i] = (u16)map_case(f, s[i]);
  return (u32)len;
}
static u32 WIN LCMapStringEx_(const u16 *lc, u32 f, const u16 *s, int n, u16 *out, int cap, void *v, void *r, u64 p) { return LCMapStringW_(0, f, s, n, out, cap); }
static u32 WIN LCMapStringA_(u32 lc, u32 f, const u8 *s, int n, u8 *out, int cap) {
  if (f & 0x400) return fail(87);
  size_t len = n < 0 ? strlen((char *)s) + 1 : (size_t)n; if (!cap) return (u32)len; if (len > (size_t)cap) return fail(122);
  for (size_t i = 0; i < len; i++) out[i] = s[i] < 128 ? (u8)map_case(f, s[i]) : s[i];
  return (u32)len;
}
static u32 WIN CompareStringW_(u32 lc, u32 f, const u16 *a, int n, const u16 *b, int m) {
  size_t x = n < 0 ? wlen(a) : (size_t)n, y = m < 0 ? wlen(b) : (size_t)m;
  for (size_t i = 0; i < x && i < y; i++) { u32 p = a[i], q = b[i]; if (f & 1) { p = map_case(0x100, p); q = map_case(0x100, q); } if (p != q) return p < q ? 1 : 3; }
  return x < y ? 1 : x > y ? 3 : 2;
}
static u32 WIN CompareStringEx_(const u16 *lc, u32 f, const u16 *a, int n, const u16 *b, int m, void *v, void *r, u64 p) { return CompareStringW_(0, f, a, n, b, m); }
static u32 WIN CompareStringOrdinal_(const u16 *a, int n, const u16 *b, int m, u32 ignore) { return CompareStringW_(0, ignore ? 1 : 0, a, n, b, m); }
static u32 WIN CompareStringA_(u32 lc, u32 f, const char *a, int n, const char *b, int m) {
  size_t x = n < 0 ? strlen(a) : (size_t)n, y = m < 0 ? strlen(b) : (size_t)m, k = x < y ? x : y; int r = f & 1 ? strncasecmp(a, b, k) : strncmp(a, b, k);
  return r < 0 ? 1 : r > 0 ? 3 : x < y ? 1 : x > y ? 3 : 2;
}
static const char *locale_info(u32 type) {
  switch (type & 0xFFFF) { case 1: return "0409"; case 2: return "English (United States)"; case 0xE: return "."; case 0xF: return ","; case 0x59: return "en"; case 0x5A: return "US"; case 0x5C: return "en-US"; case 0x1004: return "1252"; case 0xB: return "437"; case 0x1001: return "English"; case 0x1002: return "United States"; case 3: return "ENU"; default: return NULL; }
}
static u32 WIN GetLocaleInfoA_(u32 lc, u32 type, char *out, int cap) { const char *s = locale_info(type); if (!s) return fail(87); u32 n = (u32)strlen(s) + 1; if (!cap) return n; if ((u32)cap < n) return fail(122); memcpy(out, s, n); return n; }
static u32 WIN GetLocaleInfoW_(u32 lc, u32 type, u16 *out, int cap) {
  const char *s = locale_info(type); if (!s) return fail(87); u32 n = (u32)strlen(s) + 1, v = (u32)atoi(s);
  if (type & 0x20000000) { if (!cap) return 2; if (cap < 2) return fail(122); memcpy(out, &v, 4); return 2; }
  if (!cap) return n; if ((u32)cap < n) return fail(122); to16(s, n, out, n); return n;
}
static u32 WIN GetLocaleInfoEx_(const u16 *lc, u32 type, u16 *out, int cap) { return GetLocaleInfoW_(0, type, out, cap); }
static u32 WIN GetUserDefaultLCID_(void) { return 0x409; }
static u32 WIN GetUserDefaultUILanguage_(void) { return 0x409; }
static u32 WIN GetUserDefaultLocaleName_(u16 *out, int cap) { return put_w("en-US", out, (u32)cap) + 1; }

// ---------- system ----------
static void WIN RtlGetNtVersionNumbers_(u32 *major, u32 *minor, u32 *build) { if (major) *major = 10; if (minor) *minor = 0; if (build) *build = 0xF0000000 | 19045; }
static u32 WIN GetVersion_(void) { return 19045u << 16 | 10; } // Windows 10
static u32 WIN GetVersionEx_(u32 *o) { o[1] = 10; o[2] = 0; o[3] = 19045; o[4] = 2; return 1; }
static u32 WIN IsProcessorFeaturePresent_(u32 f) { return f == 6 || f == 8 || f == 10 || f == 12 || f == 13 || f == 14 || f == 36 || f == 37 || f == 38; } // SSE up to 4.2, cmpxchg16b
static u32 WIN IsWow64Process_(H h, u32 *r) { *r = (u32)is32; return 1; }
static u32 WIN GetComputerNameW_(u16 *out, u32 *n) { char h[256]; gethostname(h, sizeof h); h[strcspn(h, ".")] = 0; u32 cap = *n; *n = put_w(h, out, cap); return *n < cap; }
static u32 WIN SetErrorMode_(u32 m) { return 0; }
static void WIN OutputDebugStringA_(const char *s) {} // only a debugger would show it
static u32 WIN MulDiv_(i32 a, i32 b, i32 c) { if (!c) return ~0u; i64 n = (i64)a * b; if (c < 0) { n = -n; c = -c; } return (u32)((n + (n < 0 ? -c : c) / 2) / c); }
static void *WIN EncodePointer_(void *p) { return p; }
static u32 WIN zero0(void) { return 0; }
static u32 WIN lstrlenA_(const char *s) { return s ? (u32)strlen(s) : 0; }
static u32 WIN lstrlenW_(const u16 *s) { return s ? (u32)wlen(s) : 0; }
static u32 WIN lstrcmpiW_(const u16 *a, const u16 *b) { return CompareStringW_(0, 1, a, -1, b, -1) - 2; }
static u32 WIN lstrcmpiA_(const char *a, const char *b) { return (u32)strcasecmp(a, b); }
static u16 *WIN lstrcpyW_(u16 *d, const u16 *s) { return memcpy(d, s, (wlen(s) + 1) * 2); }
static char *WIN lstrcpyA_(char *d, const char *s) { return strcpy(d, s); }

// ---------- USER32 and SHLWAPI ----------
int ask_box(const char *text, const char *title, const char *const b[3], u32 type) { // the number of the button that was pressed, 3 for the Esc key, -1 when it could not be shown
  if (robot) { fprintf(stderr, "robot: message \"%s\" (%s)\n", text ? text : "", title ? title : ""); return (int)(type >> 8 & 3); } // a test: the button that Enter would press
  // System code may call localtime(), which would write into the slot that holds the process block. Empty it meanwhile.
  u64 slot; __asm__ volatile("movq %%gs:0x60, %0\n movq $0, %%gs:0x60" : "=r"(slot));
  CFStringRef s[5]; const char *src[5] = {title ? title : "Error", text ? text : "", b[0], b[1], b[2]};
  for (int i = 0; i < 5; i++) s[i] = src[i] ? CFStringCreateWithCString(NULL, src[i], kCFStringEncodingUTF8) : NULL;
  CFOptionFlags level = (type & 0xF0) == 0x10 ? kCFUserNotificationStopAlertLevel : (type & 0xF0) == 0x30 ? kCFUserNotificationCautionAlertLevel : kCFUserNotificationNoteAlertLevel, r = 0;
  int e = CFUserNotificationDisplayAlert(0, level, NULL, NULL, NULL, s[0], s[1], s[2], s[3], s[4], &r);
  for (int i = 0; i < 5; i++) if (s[i]) CFRelease(s[i]);
  __asm__ volatile("movq %0, %%gs:0x60" : : "r"(slot));
  return e ? -1 : (int)(r & 3);
}
int message_box(const char *text, const char *title, u32 type) {
  static const struct { const char *b[3]; u8 id[4]; } sets[] = { // what each button returns; the last value is for the Esc key
    {{"OK"}, {1, 0, 0, 1}}, {{"OK", "Cancel"}, {1, 2, 0, 2}}, {{"Abort", "Retry", "Ignore"}, {3, 4, 5, 3}},
    {{"Yes", "No", "Cancel"}, {6, 7, 2, 2}}, {{"Yes", "No"}, {6, 7, 0, 7}}, {{"Retry", "Cancel"}, {4, 2, 0, 2}}};
  if ((type & 15) > 5) return 0; int r = ask_box(text, title, sets[type & 15].b, type); return r < 0 ? 0 : sets[type & 15].id[r];
}
static u32 WIN MessageBoxA_(H w, const char *text, const char *title, u32 type) { u32 r = (u32)message_box(text, title, type); return r ? r : fail(87); }
static u32 WIN MessageBoxW_(H w, const u16 *text, const u16 *title, u32 type) { char *a = A8(text), *b = A8(title); u32 r = MessageBoxA_(w, a, b, type); free(a); free(b); return r; }
static u32 WIN PathRemoveFileSpecW_(u16 *p) { u16 *cut = NULL; for (u16 *c = p; *c; c++) if (*c == '\\') cut = c; if (!cut) return 0; if (cut > p && cut[-1] == ':') cut++; if (!*cut) return 0; *cut = 0; return 1; }
static u16 *WIN PathCombineW_(u16 *out, const u16 *dir, const u16 *file) {
  char *d = dir ? dup8(dir) : need(strdup("")), *f = file ? dup8(file) : need(strdup("")), *t, *r;
  if (*f && (f[1] == ':' || !*d)) t = need(strdup(f)); else { asprintf(&t, *f == '\\' ? "%.2s%s" : *d && d[strlen(d) - 1] == '\\' ? "%s%s" : "%s\\%s", d, f); need(t); }
  r = t[0] && t[1] == ':' ? full_path(t) : need(strdup(t)); u32 n = put_w(r, out, 260); if (n >= 260) *out = 0;
  free(d); free(f); free(t); free(r); return n >= 260 ? NULL : out;
}
static u32 WIN PathFileExistsW_(const u16 *p) { return GetFileAttributesW_(p) != ~0u; }
static u16 *WIN PathFindFileNameW_(u16 *p) { u16 *r = p; for (u16 *c = p; *c; c++) if ((*c == '\\' || *c == '/') && c[1]) r = c + 1; return r; }
static const u16 *WIN StrStrIW_(const u16 *s, const u16 *t) {
  size_t n = wlen(t); if (!n) return NULL;
  for (; *s; s++) { size_t i = 0; while (i < n && s[i] && map_case(0x100, s[i]) == map_case(0x100, t[i])) i++; if (i == n) return s; }
  return NULL;
}

void kernel_init(void) { for (int k = 0; k < 3; k++) std_handle[k] = (u64)handle_for_fd(k); }

// "C:\" , "\\server\share\" or "\": where the part after the root begins
static i32 WIN PathCchSkipRoot_(const u16 *p, void *after) {
  const u16 *c = p;
  if (c && c[0] == 92 && c[1] == 92 && c[2] == 63 && c[3] == 92) c += 4; // the long form, \\?\C:\...
  if (c && c[0] && c[1] == 58) c += c[2] == 92 ? 3 : 2;
  else if (c == p && c && c[0] == 92 && c[1] == 92) { c += 2; for (int part = 0; part < 2; part++) { while (*c && *c != 92) c++; if (*c) c++; } }
  else if (c && c[0] == 92) c++;
  else return (i32)0x80070057;
  putp(after, 0, (u64)c); return 0;
}
static i32 WIN PathCchCombineEx_(u16 *out, u64 cch, const u16 *dir, const u16 *more, u32 flags) {
  if (!out || !cch) return (i32)0x80070057; u16 full[260];
  if (!PathCombineW_(full, dir, more) || wlen(full) >= cch) { *out = 0; return (i32)0x8007007A; } // shortcut: up to 260 characters
  memcpy(out, full, (wlen(full) + 1) * 2); return 0;
}
// The one attribute we take is the list of handles a child may inherit; what a child inherits is the same with or without it.
static u32 WIN InitializeProcThreadAttributeList_(u32 *list, u32 count, u32 flags, u64 *size) {
  u64 need_ = 24 + 24ull * count, had = getp(size, 0); putp(size, 0, need_); if (!list || had < need_) return fail(122); memset(list, 0, need_); list[0] = count; return 1;
}
static u32 WIN UpdateProcThreadAttribute_(u32 *list, u32 flags, u64 attribute, void *value, u64 size, void *old, u64 *got) { return attribute == 0x20002 ? 1 : fail(50); }
static void WIN DeleteProcThreadAttributeList_(u32 *list) {}
static u32 WIN SearchPathA_(const char *path, const char *name, const char *ext, u32 cap, char *out, char **part) {
  u16 *p = path ? dup16(path) : NULL, *n = dup16(name), *e = ext ? dup16(ext) : NULL, full[260]; u32 r = SearchPathW_(p, n, e, 260, full, NULL); free(p); free(n); free(e); if (!r || r >= 260) return 0;
  char *a = dup8(full); u32 len = (u32)strlen(a); if (len >= cap) { free(a); return len + 1; } memcpy(out, a, len + 1); free(a);
  if (part) { *part = out; for (char *c = out; *c; c++) if (*c == 92) *part = c + 1; } return len;
}
static u32 WIN NtReadFile_(H h, H event, void *routine, void *context, void *io, void *buf, u32 n, const i64 *offset, const u32 *key) {
  int fd = fd_of(h); if (fd < 0) return 0xC0000008; if (routine) return 0xC00000BB;
  u32 got = 0, status = 0; struct stat st; int file = !fstat(fd, &st) && S_ISREG(st.st_mode);
  if (offset && *offset >= 0 && file) { ssize_t r = pread(fd, buf, n, *offset); if (r < 0) status = 0xC0000022; else got = (u32)r; }
  else if (!ReadFile_(h, buf, n, &got, NULL)) status = 0xC000014B;
  if (!status && n && !got) status = file ? 0xC0000011 : 0xC000014B; // the end of the file, or of the pipe
  putp(io, 0, status); putp(io, 1, got); if (event) SetEvent_(event); return status;
}
// What kind of thing a handle is (class 4) or which volume it is on (class 1).
static u32 WIN NtQueryVolumeInformationFile_(H h, void *io, u32 *out, u32 cap, u32 kind) {
  int fd = fd_of(h); struct stat st, null; if (fd < 0 || fstat(fd, &st)) return 0xC0000008; u32 n = kind == 4 ? 8 : kind == 1 ? 24 : 0;
  if (!n) return 0xC0000003; if (cap < n) return 0xC0000004; memset(out, 0, n);
  if (kind == 4) out[0] = S_ISCHR(st.st_mode) ? !stat("/dev/null", &null) && st.st_rdev == null.st_rdev ? 0x15 : 0x50 : S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode) ? 0x11 : 7;
  else out[2] = (u32)st.st_dev;
  putp(io, 0, 0); putp(io, 1, n); return 0;
}
static u32 WIN QueryDosDeviceW_(const u16 *name, u16 *out, u32 cap) { // the two drives a program sees
  if (!name) { if (cap < 7) return fail(122); memcpy(out, u"C:\0Z:\0", 14); return 7; }
  int d = name[0] | 32; if ((d != 99 && d != 122) || name[1] != 58 || name[2]) return fail(2);
  char to[40]; snprintf(to, sizeof to, "\\Device\\HarddiskVolume%d", d == 99 ? 1 : 2); u32 n = (u32)strlen(to); if (cap < n + 2) return fail(122); for (u32 i = 0; i < n; i++) out[i] = (u8)to[i]; out[n] = out[n + 1] = 0; return n + 2;
}
static u32 WIN GetComputerNameExW_(u32 form, u16 *out, u32 *n) { // forms 2 and 6 ask for the domain; a Mac is in none
  if (form > 7) return fail(87); char h[256] = ""; if (form != 2 && form != 6) { gethostname(h, sizeof h); h[strcspn(h, ".")] = 0; }
  u32 len = (u32)strlen(h); if (!out || *n <= len) { *n = len + 1; return fail(234); } *n = put_w(h, out, *n); return 1;
}
static void *WIN RtlGetCurrentPeb_(void) { return is32 ? (void *)(u64)*(u32 *)(self->teb32 + 0x30) : (void *)self->teb.peb; }
static u32 WIN NtQueryInformationFile_(H h, void *io, u8 *out, u32 cap, u32 kind) { // 5 size and links, 14 position, 16 mode
  int fd = fd_of(h); struct stat st; if (fd < 0 || fstat(fd, &st)) return 0xC0000008; u32 n = kind == 5 ? 24 : kind == 14 ? 8 : kind == 16 ? 4 : 0;
  if (!n) return 0xC0000003; if (cap < n) return 0xC0000004; memset(out, 0, n);
  if (kind == 5) { ((u64 *)out)[0] = (u64)st.st_blocks * 512; ((u64 *)out)[1] = (u64)st.st_size; *(u32 *)(out + 16) = (u32)st.st_nlink; out[21] = S_ISDIR(st.st_mode); }
  else if (kind == 14) { off_t at = lseek(fd, 0, SEEK_CUR); *(u64 *)out = at < 0 ? 0 : (u64)at; }
  else { Pipe *p = pipe_of(h); *(u32 *)out = p && pipe_overlapped(p) ? 0 : 0x20; if (p) pipe_release(p); } // shortcut: only named pipes say that they do not wait
  putp(io, 0, 0); putp(io, 1, n); return 0;
}
static u32 WIN FindNextStreamW_(H h, void *out) { return fail(38); } // Mac files have no other streams
static u64 WIN GetLargePageMinimum_(void) { return 0; } // no large pages
static u32 WIN GetLogicalDriveStringsW_(u32 cap, u16 *out) { if (cap < 9) return 9; memcpy(out, u"C:\\\0Z:\\\0", 18); return 8; }
static u32 WIN MoveFileWithProgressW_(const u16 *from, const u16 *to, void *progress, void *data, u32 flags) { return MoveFileExW_(from, to, flags); } // a move on one disk has no progress to report
static u32 WIN SetPriorityClass_(H h, u32 what) { return 1; }
static struct timespec born; __attribute__((constructor)) static void note_start(void) { clock_gettime(CLOCK_REALTIME, &born); }
static u32 WIN GetProcessTimes_(H h, u64 *created, u64 *ended, u64 *kernel, u64 *user) { // of this program only
  struct rusage r; if ((u64)h != ~0ull) return fail(50); getrusage(RUSAGE_SELF, &r);
  *created = filetime(born); *ended = 0; *kernel = (u64)r.ru_stime.tv_sec * 10000000 + (u64)r.ru_stime.tv_usec * 10; *user = (u64)r.ru_utime.tv_sec * 10000000 + (u64)r.ru_utime.tv_usec * 10; return 1;
}
static u32 WIN GetSystemDefaultLangID_(void) { return 0x409; }
// Folders that a program watches: a thread for each signals its event when something in the folder is made, removed or renamed.
// shortcut: not the folders inside it, and not writing into a file it already has; 64 folders at once
static struct Folder_watch { H event; int fd, queue, stop; pthread_t thread; } watches[64]; static pthread_mutex_t watch_lock = PTHREAD_MUTEX_INITIALIZER;
static void *watch_run(void *p) {
  struct Folder_watch *w = p; struct kevent e; struct timespec wait = {0, 100000000};
  while (!__atomic_load_n(&w->stop, __ATOMIC_SEQ_CST)) if (kevent(w->queue, NULL, 0, &e, 1, &wait) > 0) event(w->event, 1);
  return NULL;
}
static H WIN FindFirstChangeNotificationW_(const u16 *path, u32 deep, u32 filter) {
  char *a = dup8(path), *m = mac_path(a); free(a); int fd = open(m, O_EVTONLY); if (fd < 0) { ok_path(-1, m); free(m); return (H)-1; } free(m);
  pthread_mutex_lock(&watch_lock); struct Folder_watch *w = watches; while (w < watches + 64 && w->event) w++;
  if (w == watches + 64) { pthread_mutex_unlock(&watch_lock); close(fd); last_error = 8; return (H)-1; }
  *w = (struct Folder_watch){CreateEventW_(NULL, 1, 0, NULL), fd, kqueue(), 0, 0}; struct kevent e; EV_SET(&e, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE | NOTE_DELETE | NOTE_RENAME, 0, NULL);
  kevent(w->queue, &e, 1, NULL, 0, NULL); pthread_create(&w->thread, NULL, watch_run, w); H h = w->event; pthread_mutex_unlock(&watch_lock); return h;
}
static H WIN FindFirstChangeNotificationA_(const char *path, u32 deep, u32 filter) { u16 *w = dup16(path); H h = FindFirstChangeNotificationW_(w, deep, filter); free(w); return h; }
static struct Folder_watch *watch_of(H h) { struct Folder_watch *w = watches; while (w < watches + 64 && w->event != h) w++; return w < watches + 64 && h ? w : NULL; }
static u32 WIN FindNextChangeNotification_(H h) { pthread_mutex_lock(&watch_lock); int good = watch_of(h) != NULL; pthread_mutex_unlock(&watch_lock); if (!good) { last_error = 6; return 0; } event(h, 0); return 1; }
static u32 WIN FindCloseChangeNotification_(H h) {
  pthread_mutex_lock(&watch_lock); struct Folder_watch *w = watch_of(h); if (!w) { pthread_mutex_unlock(&watch_lock); last_error = 6; return 0; }
  __atomic_store_n(&w->stop, 1, __ATOMIC_SEQ_CST); pthread_join(w->thread, NULL); close(w->queue); close(w->fd); w->event = NULL; pthread_mutex_unlock(&watch_lock); return CloseHandle_(h);
}
static u32 WIN GetCompressedFileSizeW_(const u16 *path, u32 *high) { char *a = dup8(path), *m = mac_path(a); struct stat st; int r = stat(m, &st); u64 n = r ? 0 : (u64)st.st_blocks * 512; if (r) ok_path(-1, m); free(a); free(m); if (r) return ~0u; if ((u64)st.st_size < n) n = (u64)st.st_size; if (high) *high = (u32)(n >> 32); last_error = 0; return (u32)n; }
// ---------- waits and work that run by themselves ----------
typedef struct { u32 magic, ms, flags, tid; H object, stop, thread; void *fn; u64 data; int users; } Waiter; // users: its thread, and whoever registered it
static void drop_waiter(Waiter *w) { if (!__atomic_sub_fetch(&w->users, 1, __ATOMIC_ACQ_REL)) { CloseHandle_(w->stop); mem_free(w); } }
static u32 WIN run_wait_(void *p) { // the thread
  Waiter *w = p; H both[2] = {w->stop, w->object};
  for (u32 r; (r = wait_for(2, both, 0, w->ms, 0)) == 1 || r == 0x102;) { CALL(w->fn, w->data, r == 0x102); if (w->flags & 8) break; } // 8: only once
  drop_waiter(w); return 0;
}
static u32 WIN RegisterWaitForSingleObject_(H *out, H object, void *fn, u64 data, u32 ms, u32 flags) {
  if (!out || !fn) return fail(87);
  Waiter *w = need(mem_alloc(sizeof *w, 1)); *w = (Waiter){0x57414954, ms, flags, 0, object, CreateEventW_(NULL, 1, 0, NULL), NULL, fn, data, 2};
  w->thread = start_thread(find_builtin("-wait"), w, 0, 0, &w->tid); if (!w->thread) { CloseHandle_(w->stop); mem_free(w); return fail(8); }
  *out = (H)w; return 1;
}
static u32 WIN UnregisterWaitEx_(H h, H done) {
  Waiter *w = (Waiter *)h; if (!w || mem_size(w) < sizeof *w || w->magic != 0x57414954) return fail(6);
  w->magic = 0; SetEvent_(w->stop);
  if (done && w->tid != (u32)self->teb.tid) WaitForSingleObject_(w->thread, ~0u); // from inside its own callback there is nothing to wait for
  if (done && done != INVALID) SetEvent_(done);
  CloseHandle_(w->thread); drop_waiter(w); return 1;
}
static u32 WIN UnregisterWait_(H h) { return UnregisterWaitEx_(h, NULL); }
static u32 WIN QueueUserWorkItem_(void *fn, u64 data, u32 flags) { // shortcut: a thread for each piece, like the thread pool's work
  H h = start_thread(fn, (void *)data, 0, 0, NULL); if (!h) return fail(8); CloseHandle_(h); return 1;
}

// ---------- the machine ----------
static u32 processors(void) { u32 n = (u32)sysconf(_SC_NPROCESSORS_ONLN); return n > (is32 ? 32 : 64) ? (is32 ? 32 : 64) : n; }
static u32 WIN GetActiveProcessorCount_(u32 group) { return processors(); }
static u32 WIN GetMaximumProcessorCount_(u32 group) { return processors(); }
static u32 WIN GetActiveProcessorGroupCount_(void) { return 1; }
static u32 WIN GetMaximumProcessorGroupCount_(void) { return 1; }
static u32 WIN GetCurrentProcessorNumber_(void) { return 0; } // shortcut: the Mac does not say
static void WIN GetCurrentProcessorNumberEx_(u32 *out) { *out = 0; }
static u64 all_processors(void) { u32 n = processors(); return n >= 64 ? ~0ull : (1ull << n) - 1; }
static u32 WIN GetLogicalProcessorInformation_(u8 *out, u32 *len) { // a core for each processor, then the memory node and the chip
  u32 n = processors(), each = is32 ? 24 : 32, total = (n + 2) * each; if (!len) return fail(87);
  if (!out || *len < total) { *len = total; return fail(122); }
  memset(out, 0, total);
  for (u32 i = 0; i < n + 2; i++, out += each) { putp(out, 0, i < n ? 1ull << i : all_processors()); u32 kind = i < n ? 0 : i == n ? 1 : 3; memcpy(out + PSIZE, &kind, 4); }
  *len = total; return 1;
}
static u32 WIN GetLogicalProcessorInformationEx_(u32 what, u8 *out, u32 *len) { // caches are not told
  if (!len || (what > 7 && what != 0xFFFF)) return fail(87);
  u32 n = processors(), each = is32 ? 44 : 48, group = is32 ? 76 : 80, cores = what == 0 || what == 0xFFFF ? n : 0;
  int node = what == 1 || what == 6 || what == 0xFFFF, chip = what == 3 || what == 0xFFFF, groups = what == 4 || what == 0xFFFF;
  u32 total = (cores + node + chip) * each + (groups ? group : 0), room = *len; *len = total;
  if (total > room || (total && !out)) return fail(122);
  if (total) memset(out, 0, total);
  for (u32 i = 0; i < cores + node + chip; i++, out += each) {
    u32 kind = i < cores ? 0 : i == cores && node ? 1 : 3; memcpy(out, &kind, 4); memcpy(out + 4, &each, 4);
    *(u16 *)(out + 30) = 1; putp(out + 32, 0, i < cores ? 1ull << i : all_processors());
  }
  if (groups) { u32 kind = 4; memcpy(out, &kind, 4); memcpy(out + 4, &group, 4); *(u16 *)(out + 8) = 1; *(u16 *)(out + 10) = 1; out[32] = out[33] = (u8)n; putp(out + 72, 0, all_processors()); }
  return 1;
}
static u32 WIN GetSystemPowerStatus_(u8 *o) { if (!o) return fail(87); memset(o, 255, 12); o[3] = 0; return 1; } // shortcut: "unknown"
static u32 WIN GetPriorityClass_(H process) { return 0x20; } // normal
static u32 WIN GetProcessIoCounters_(H process, u64 *o) { if (!o) return fail(87); memset(o, 0, 48); return 1; } // shortcut: nothing is counted
static u64 cpu_time(clockid_t which) { return clock_gettime_nsec_np(which); }
static int is_self(H thread) { if (thread == (H)-2) return 1; Obj *o = get(thread, THREAD); return o && o->thread == self; }
static u32 WIN GetThreadTimes_(H h, u64 *created, u64 *ended, u64 *kernel, u64 *user) { // of the calling thread only
  if (!is_self(h)) return fail(50); *created = filetime(born); *ended = 0; *kernel = 0; *user = cpu_time(CLOCK_THREAD_CPUTIME_ID) / 100; return 1;
}
static u32 WIN QueryThreadCycleTime_(H h, u64 *out) { if (!is_self(h)) return fail(50); *out = cpu_time(CLOCK_THREAD_CPUTIME_ID); return 1; }
static u32 WIN QueryProcessCycleTime_(H h, u64 *out) { if (h != INVALID) return fail(50); *out = cpu_time(CLOCK_PROCESS_CPUTIME_ID); return 1; }
static u32 WIN CheckRemoteDebuggerPresent_(H process, u32 *out) { if (!out) return fail(87); *out = 0; return 1; }
static u32 WIN GetProcessMitigationPolicy_(H process, u32 policy, u8 *out, u64 n) { if (!out || !n || n > 256) return fail(87); memset(out, 0, (size_t)n); return 1; } // none is on
static u32 WIN SetProcessMitigationPolicy_(u32 policy, void *in, u64 n) { return fail(50); } // no protection is claimed that is not there
static u32 WIN VirtualLock_(u64 a, u64 n) { return ok(mlock((void *)a, (size_t)n)); }
static u32 WIN VirtualUnlock_(u64 a, u64 n) { return ok(munlock((void *)a, (size_t)n)); }
static void *WIN MapViewOfFileEx_(H h, u32 access, u32 hi, u32 lo, u64 n, void *where) { if (where) { last_error = 487; return NULL; } return MapViewOfFile_(h, access, hi, lo, n); }
static u32 WIN SetDefaultDllDirectories_(u32 flags) { return 1; } // the current folder is never searched
static u32 WIN GetCurrentPackageFullName_(u32 *len, u16 *out) { return 15700; } // not from the Store
static u32 WIN RtlCaptureStackBackTrace_(u32 skip, u32 n, void *frames, u32 *hash) { return 0; } // shortcut: no frames are collected

// ---------- places, names and time ----------
static u32 WIN GetWindowsDirectoryA_(char *out, u32 cap) { return put_a("C:\\Windows", out, cap); }
static u32 WIN GetTempFileNameA_(const char *dir, const char *prefix, u32 unique, char *out) {
  u16 *d = dir ? dup16(dir) : NULL, *p = prefix ? dup16(prefix) : NULL, w[261]; u32 r = GetTempFileNameW_(d, p, unique, w); free(d); free(p);
  if (r) { char *a = dup8(w); strcpy(out, a); free(a); } return r;
}
static u32 WIN LocaleNameToLCID_(const u16 *name, u32 flags) { return name && !*name ? 0x7F : 0x409; } // shortcut: en-US is the only language
static i32 WIN LCIDToLocaleName_(u32 lcid, u16 *out, i32 cap, u32 flags) {
  const char *t = lcid == 0x7F ? "" : "en-US"; i32 n = (i32)strlen(t) + 1; if (!cap) return n; if (cap < n) return (i32)fail(122);
  for (i32 i = 0; i < n; i++) out[i] = (u8)t[i]; return n;
}
static u32 WIN EnumSystemLocalesEx_(void *fn, u32 flags, u64 param, void *reserved) { u16 *t = give16("en-US"); CALL(fn, (u64)t, 0x21, param); mem_free(t); return 1; }
static u32 WIN GetUserGeoID_(u32 class) { return 244; } // the United States
static u32 WIN GetDynamicTimeZoneInformation_(u8 *o) { u32 r = GetTimeZoneInformation_(o); memset(o + 172, 0, 432 - 172); memcpy(o + 172, o + 4, 64); return r; }

#define F(n) {#n, n##_, #n "_"}
// ---------- waitable timers ----------
static H new_timer(u32 manual, const void *name, int wide) { Obj *o = new_obj(TIMER); o->manual = manual != 0; return named(o, name, wide); }
static H WIN CreateWaitableTimerA_(void *sa, u32 manual, const char *name) { return new_timer(manual, name, 0); }
static H WIN CreateWaitableTimerW_(void *sa, u32 manual, const u16 *name) { return new_timer(manual, name, 1); }
static H WIN CreateWaitableTimerExW_(void *sa, const u16 *name, u32 flags, u32 access) { return new_timer(flags & 1, name, 1); }
static u32 WIN SetWaitableTimer_(H h, const i64 *due, i32 period, void *routine, void *arg, u32 resume) {
  if (routine) return fail(50); // shortcut: no completion routine; waiting on the timer works
  pthread_mutex_lock(&big); Obj *o = peek(h, TIMER);
  if (o) { o->on = 0; o->count = 1; o->max = period > 0 ? period : 0; o->size = *due <= 0 ? now_ns() + (u64)-*due * 100 : ((u64)*due - 116444736000000000ull) * 100; pthread_cond_broadcast(&changed); }
  pthread_mutex_unlock(&big); return o != NULL;
}
static u32 WIN CancelWaitableTimer_(H h) { pthread_mutex_lock(&big); Obj *o = peek(h, TIMER); if (o) o->count = 0; pthread_mutex_unlock(&big); return o != NULL; }

// ---------- what the Go, Rust and Python runtimes ask for ----------
static void WIN GetCurrentThreadStackLimits_(void *low, void *high) { putp(low, 0, is32 ? self->stack32 : self->teb.stack_limit); putp(high, 0, is32 ? self->stack32 + self->stack32_size : self->teb.stack_base); }
static u64 WIN LocalSize_(void *p) { return p ? mem_size(p) : 0; }
static u64 WIN HeapCompact_(H heap, u32 flags) { return 1 << 20; }
static u32 WIN SetProcessPriorityBoost_(H process, u32 off) { return 1; }
static u32 WIN SetThreadStackGuarantee_(u32 *size) { *size = 0; return 1; }
static void WIN RaiseFailFastException_(void *record, void *context, u32 flags) { flush_all(); fprintf(stderr, "WinRun: the Windows program found an error of its own and stopped itself\n"); finish(0xC0000409); }
static i32 WIN WerGetFlags_(H process, u32 *flags) { *flags = 0; return 0; }
static i32 WIN WerSetFlags_(u32 flags) { return 0; }
static u32 WIN RtlAddFunctionTable_(void *table, u32 n, u64 base) { return 0; } // shortcut: code made at run time gets no unwind data
static u32 WIN SetDllDirectoryW_(const u16 *dir) { if (!dir || !*dir) { dll_dir[0] = 0; return 1; } char *s = dup8(dir), *p = mac_path(s); strlcpy(dll_dir, p, PATH_MAX); free(s); free(p); return 1; }
static u32 WIN SetDllDirectoryA_(const char *dir) { u16 *w = dir ? dup16(dir) : NULL; u32 r = SetDllDirectoryW_(w); free(w); return r; }
static u32 WIN SetFileAttributesA_(const char *n, u32 a) { u16 *w = dup16(n); u32 r = SetFileAttributesW_(w, a); free(w); return r; }
static u32 WIN CreateSymbolicLinkW_(const u16 *link, const u16 *target, u32 flags) {
  char *l = dup8(link), *t = dup8(target), *lp = mac_path(l), *tp = t[0] && (t[1] == ':' || t[0] == '\\') ? mac_path(t) : need(strdup(t)); // a relative target stays relative
  for (char *c = tp; *c; c++) if (*c == '\\') *c = '/';
  u32 r = ok(symlink(tp, lp)); free(l); free(t); free(lp); free(tp); return r;
}
static u32 WIN SetFileInformationByHandle_(H h, u32 what, const u8 *in, u32 size) {
  Obj *o = get(h, FD); if (!o) return 0;
  if ((what == 4 || what == 21) && size) { // delete when closed
    char p[PATH_MAX]; if (!(in[0] & 1)) { free(o->remove); o->remove = NULL; return 1; }
    if (fcntl(o->fd, F_GETPATH, p)) return ok(-1); free(o->remove); o->remove = need(strdup(p)); return 1;
  }
  if ((what == 6 || what == 5) && size >= 8) { i64 end; memcpy(&end, in, 8); struct stat st; if (fstat(o->fd, &st)) return ok(-1); return what == 5 && end >= st.st_size ? 1 : ok(ftruncate(o->fd, end)); }
  if (what == 0 && size >= 36) { // times; 0 and -1 leave one alone
    u64 v[4]; memcpy(v, in, 32); for (int i = 0; i < 4; i++) if (v[i] == ~0ull) v[i] = 0;
    return SetFileTime_(h, NULL, v[1] ? &v[1] : NULL, v[2] ? &v[2] : NULL);
  }
  if ((what == 3 || what == 22) && size >= (is32 ? 12u : 20u)) { // rename
    int at = is32 ? 8 : 16; u32 bytes; memcpy(&bytes, in + at, 4); if (bytes > size - at - 4 || bytes > 2 * PATH_MAX) return fail(87);
    u16 name[PATH_MAX + 1]; memcpy(name, in + at + 4, bytes); name[bytes / 2] = 0;
    char from[PATH_MAX], *s = dup8(name), *to = mac_path(s); free(s); struct stat st; u32 r;
    if (fcntl(o->fd, F_GETPATH, from)) r = ok(-1); else if (!(in[0] & 1) && !lstat(to, &st)) r = fail(183); else r = ok(rename(from, to));
    free(to); return r;
  }
  if (what == 12) return 1; // how urgent its reads are
  return fail(87);
}
// The read or write happens at once; the program's routine runs when this thread next waits.
// shortcut: an unnamed pipe with nothing in it blocks here. A program that reads two such pipes this way can stall.
static u32 io_then_call(H h, void *buf, u32 n, Overlapped *ov, void *routine, int write_) {
  Pipe *p = pipe_of(h); if (p) { u32 ok_ = pipe_io(h, p, write_, buf, n, NULL, ov, routine); pipe_release(p); return ok_; }
  int fd = fd_of(h); if (fd < 0) return 0; struct stat st; if (fstat(fd, &st)) return ok(-1); u32 done = 0, error = 0;
  if (S_ISREG(st.st_mode)) { ssize_t r = write_ ? pwrite(fd, buf, n, (off_t)ov_at(ov)) : pread(fd, buf, n, (off_t)ov_at(ov)); if (r < 0) return ok(-1); done = (u32)r; if (!write_ && !r && n) error = 38; }
  else if (!(write_ ? WriteFile_(h, buf, n, &done, NULL) : ReadFile_(h, buf, n, &done, NULL))) return 0;
  putp(ov, 0, error); putp(ov, 1, done);
  pthread_mutex_lock(&big); add_apc(me(), routine, 3, error, done, (u64)ov); pthread_mutex_unlock(&big); last_error = 0; return 1;
}
static u32 WIN ReadFileEx_(H h, void *buf, u32 n, Overlapped *ov, void *routine) { return io_then_call(h, buf, n, ov, routine, 0); }
static u32 WIN WriteFileEx_(H h, const void *buf, u32 n, Overlapped *ov, void *routine) { return io_then_call(h, (void *)buf, n, ov, routine, 1); }

// ---------- the few ntdll calls runtimes use directly ----------
static u32 WIN RtlNtStatusToDosError_(u32 status) {
  static const u32 known[][2] = {{0, 0}, {0x103, 997}, {0x80000006, 18}, {0xC0000008, 6}, {0xC000000D, 87}, {0xC0000011, 38}, {0xC0000022, 5}, {0xC0000034, 2}, {0xC0000035, 183}, {0xC000003A, 3}, {0xC0000043, 32}, {0xC00000BB, 50}, {0xC000014B, 109}, {0x80000005, 234}, {0xC00000B0, 233}, {0xC00000B1, 232}, {0xC00000B3, 536}, {0xC0000120, 995}};
  for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (known[i][0] == status) return known[i][1];
  return 317; // Windows says this for a status it has no number for
}
// The reverse of RtlNtStatusToDosError, for the calls below.
static u32 status_of(u32 error) { return error == 2 ? 0xC0000034 : error == 3 ? 0xC000003A : error == 5 ? 0xC0000022 : error == 6 ? 0xC0000008 : error == 32 ? 0xC0000043 : error == 87 ? 0xC000000D : error == 183 ? 0xC0000035 : 0xC0000001; }
static u32 WIN NtQueryDirectoryFile_(H h, H event, void *routine, void *context, void *io, u8 *out, u32 cap, u32 kind, u32 single, const void *pattern, u32 restart) {
  u32 head = kind == 1 ? 64 : kind == 2 ? 68 : kind == 37 ? 104 : 0; if (!head) return 0xC0000003; if (routine || pattern) return 0xC00000BB; // shortcut: no name pattern
  u32 used = list_folder(h, head, (int)(restart & 0xFF), (int)(single & 0xFF), out, cap), status = used ? 0 : last_error == 18 ? 0x80000006 : last_error == 234 ? 0x80000005 : status_of(last_error);
  putp(io, 0, status); putp(io, 1, used); if (event) SetEvent_(event); return status;
}
static u32 WIN NtSetInformationFile_(H h, void *io, const u8 *in, u32 size, u32 kind) {
  u32 r; int fd = fd_of(h); if (fd < 0) return 0xC0000008;
  if (kind == 14) r = size >= 8 && lseek(fd, (off_t)*(const i64 *)in, SEEK_SET) >= 0; // the position
  else if (kind == 30) r = size >= (is32 ? 8u : 16u) && CreateIoCompletionPort_(h, (H)getp(in, 0), getp(in, 1), 0) != NULL; // report to a completion port
  else { u32 what = kind == 4 ? 0 : kind == 10 ? 3 : kind == 13 ? 4 : kind == 19 ? 5 : kind == 20 ? 6 : kind == 64 ? 21 : ~0u; if (what == ~0u) return 0xC0000003; r = SetFileInformationByHandle_(h, what, in, size); }
  u32 status = r ? 0 : status_of(last_error); putp(io, 0, status); putp(io, 1, 0); return status;
}
static u32 WIN NtQueryInformationProcess_(H process, u32 kind, u8 *out, u32 cap, u32 *len) { // of this program only
  u32 n = kind == 0 ? (is32 ? 24 : 48) : kind == 7 || kind == 26 ? (is32 ? 4 : 8) : kind == 31 ? 4 : 0; if (!n) return 0xC0000003; if (cap < n) return 0xC0000004;
  if ((u64)process != ~0ull) return 0xC0000022; memset(out, 0, n); if (len) *len = n;
  if (kind == 0) { putp(out, 0, 0x103); putp(out, 1, is32 ? *(u32 *)(self->teb32 + 0x30) : (u64)self->teb.peb); putp(out, 2, (1ull << sysconf(_SC_NPROCESSORS_ONLN)) - 1); putp(out, 3, 8); putp(out, 4, (u64)getpid()); putp(out, 5, (u64)getppid()); }
  else if (kind == 31) *(u32 *)out = 1; // not being debugged
  return 0;
}
static u32 WIN NtQuerySystemInformation_(u32 kind, u8 *out, u32 cap, u32 *len) {
  if (kind != 8) return 0xC0000003; u32 n = 48 * (u32)sysconf(_SC_NPROCESSORS_ONLN); if (len) *len = n; if (cap < n) return 0xC0000004;
  memset(out, 0, n); return 0; // shortcut: processor times are all 0
}
static u32 WIN NtDeviceIoControlFile_(H file, H event, void *routine, void *context, void *io, u32 code, void *in, u32 in_size, void *out, u32 out_size) { return 0xC00000BB; } // shortcut: no device or socket driver to talk to
static void WIN RtlInitUnicodeString_(void *to, const u16 *s) { u16 n = s ? (u16)(wlen(s) * 2) : 0, *half = to; half[0] = n; half[1] = s ? n + 2 : 0; putp(to, 1, (u64)s); }
static u32 WIN NtClose_(H h) { return CloseHandle_(h) ? 0 : 0xC0000008; }
static u32 WIN NtWriteFile_(H h, H event, void *routine, void *context, void *io, const void *buf, u32 n, const i64 *offset, const u32 *key) {
  int fd = fd_of(h); if (fd < 0) return 0xC0000008; if (routine) return 0xC00000BB;
  u32 put = 0, status = 0;
  if (offset && *offset >= 0) { ssize_t r = pwrite(fd, buf, n, *offset); if (r < 0) status = 0xC0000022; else put = (u32)r; }
  else if (!WriteFile_(h, buf, n, &put, NULL)) status = 0xC000014B;
  putp(io, 0, status); putp(io, 1, put); if (event) SetEvent_(event); return status;
}
// Unnamed pipes, the way Rust makes them: one end is created under \Device\NamedPipe\, the other opened from that one.
static u32 WIN NtCreateNamedPipeFile_(H *out, u32 access, void *attributes, void *io, u32 share, u32 how, u32 options, u32 type, u32 read_mode, u32 completion, u32 most, u32 in_size, u32 out_size, const i64 *timeout) {
  const u16 *name = (const u16 *)getp(attributes, 2); if (name && *name) return 0xC00000BB; // shortcut: no named pipes between programs
  int p[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, p)) return 0xC0000022; fcntl(p[0], F_SETFD, FD_CLOEXEC); fcntl(p[1], F_SETFD, FD_CLOEXEC);
  *out = handle_for_fd(p[0]); get(*out, FD)->peer = p[1] + 1; putp(io, 0, 0); putp(io, 1, 2); return 0;
}
static u32 WIN NtOpenFile_(H *out, u32 access, void *attributes, void *io, u32 share, u32 options) {
  H root = (H)geth(attributes, 1); const u16 *s = (const u16 *)getp(attributes, 2); char *name = dup8(s && getp((const void *)s, 1) ? (const u16 *)getp((const void *)s, 1) : (const u16 *)L"");
  int fd = -1;
  if (root) { pthread_mutex_lock(&big); Obj *o = peek(root, FD); if (o && o->peer && !*name) { fd = o->peer - 1; o->peer = 0; } pthread_mutex_unlock(&big); }
  else if (!strncasecmp(name, "\\Device\\NamedPipe", 17)) fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
  free(name); if (fd < 0) return 0xC00000BB;
  *out = handle_for_fd(fd); putp(io, 0, 0); putp(io, 1, 1); return 0;
}

#define AW(n) {#n "A", n##A_, #n "A_"}, {#n "W", n##W_, #n "W_"}
#define AS(n, f) {#n, f, #f}
// ---------- disks, links, times, text ----------
static u32 WIN GetDriveTypeA_(const char *root) { u16 *w = root ? dup16(root) : NULL; u32 r = GetDriveTypeW_(w); free(w); return r; }
static u32 WIN CreateHardLinkW_(const u16 *name, const u16 *to, void *sa) {
  char *n = dup8(name), *t = dup8(to), *np = mac_path(n), *tp = mac_path(t); u32 r = ok(link(tp, np)); free(n); free(t); free(np); free(tp); return r;
}
static u32 WIN FileTimeToDosDateTime_(const u64 *ft, u16 *date, u16 *clock) {
  if (!ft || !date || !clock) return fail(87); time_t t = (time_t)(*ft / 10000000) - 11644473600ll; struct tm c; if (!gmtime_r(&t, &c) || c.tm_year < 80 || c.tm_year > 207) return fail(87);
  *date = (u16)((c.tm_year - 80) << 9 | (c.tm_mon + 1) << 5 | c.tm_mday); *clock = (u16)(c.tm_hour << 11 | c.tm_min << 5 | c.tm_sec / 2); return 1;
}
static u32 WIN GetVolumePathNameW_(const u16 *path, u16 *out, u32 cap) {
  u16 full[PATH_MAX], *part; u32 n = GetFullPathNameW_(path, PATH_MAX, full, &part); if (!n || n >= PATH_MAX || full[1] != ':' || cap < 4) return fail(87);
  memcpy(out, full, 4); out[2] = '\\'; out[3] = 0; return 1;
}
static u32 WIN FlushInstructionCache_(H process, const void *at, u64 n) { return 1; } // an Intel processor keeps them right by itself
static i32 WIN FoldStringW_(u32 flags, const u16 *s, i32 n, u16 *out, i32 cap) {
  if (!s || !n || cap < 0) return (i32)fail(87); if (!(flags & 0x20F0)) return (i32)fail(1004); size_t len = n < 0 ? wlen(s) + 1 : (size_t)n;
  CFMutableStringRef m = CFStringCreateMutable(NULL, 0); CFStringAppendCharacters(m, s, (CFIndex)len);
  if (flags & 0x2010) CFStringNormalize(m, kCFStringNormalizationFormKC); else if (flags & 0x20) CFStringNormalize(m, kCFStringNormalizationFormC); else if (flags & 0x40) CFStringNormalize(m, kCFStringNormalizationFormD);
  i32 got = (i32)CFStringGetLength(m); if (cap && got > cap) { CFRelease(m); return (i32)fail(122); }
  if (cap) { CFStringGetCharacters(m, CFRangeMake(0, got), out);
    static const u16 zero[] = {0x660, 0x6F0, 0x966, 0x9E6, 0xA66, 0xAE6, 0xB66, 0xBE6, 0xC66, 0xCE6, 0xD66, 0xE50, 0xED0, 0xF20}; // shortcut: the digits of these scripts
    if (flags & 0x80) for (i32 i = 0; i < got; i++) for (int k = 0; k < 14; k++) if (out[i] >= zero[k] && out[i] <= zero[k] + 9) out[i] = (u16)('0' + out[i] - zero[k]); }
  CFRelease(m); return got;
}
// ---------- atoms: names that stand for numbers ----------
static struct { char *name; u32 refs; } tables[2][0x4000]; static pthread_mutex_t atom_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 atom_in(int which, const u16 *name, int add) { // 0 the shared table, 1 the program's own
  __typeof__(tables[0][0]) *atoms = tables[which];
  if ((u64)name < 0x10000) return (u32)(u64)name; char *s = dup8(name); u32 found = 0; int empty = -1; pthread_mutex_lock(&atom_lock);
  for (int i = 0; i < 0x4000 && !found; i++) { if (!atoms[i].name) { if (empty < 0) empty = i; } else if (!strcasecmp(atoms[i].name, s)) { found = 0xC000u + (u32)i; if (add) atoms[i].refs++; } }
  if (!found && add && empty >= 0) { atoms[empty].name = s; atoms[empty].refs = 1; s = NULL; found = 0xC000u + (u32)empty; }
  pthread_mutex_unlock(&atom_lock); free(s); if (!found) last_error = add ? 8 : 2; return found;
}
static u32 atom(const u16 *name, int add) { return atom_in(0, name, add); }
static u32 WIN GlobalAddAtomW_(const u16 *name) { return atom(name, 1); }
static u32 WIN GlobalFindAtomW_(const u16 *name) { return atom(name, 0); }
static u32 WIN GlobalAddAtomA_(const char *name) { if ((u64)name < 0x10000) return (u32)(u64)name; u16 *w = dup16(name); u32 r = atom(w, 1); free(w); return r; }
static u32 delete_atom(int which, u32 a) {
  __typeof__(tables[0][0]) *atoms = tables[which]; u32 i = (a & 0xFFFF) - 0xC000; pthread_mutex_lock(&atom_lock); if (i < 0x4000 && atoms[i].name && !--atoms[i].refs) { free(atoms[i].name); atoms[i].name = NULL; } pthread_mutex_unlock(&atom_lock); return 0;
}
static u32 WIN GlobalDeleteAtom_(u32 a) { return delete_atom(0, a); }
static u32 atom_name(int which, u32 a, u16 *out, i32 cap) {
  __typeof__(tables[0][0]) *atoms = tables[which]; u32 i = (a & 0xFFFF) - 0xC000; u32 n = 0; pthread_mutex_lock(&atom_lock);
  if (i < 0x4000 && atoms[i].name && cap > 0) { u16 *w = dup16(atoms[i].name); n = (u32)wlen(w); if (n >= (u32)cap) n = (u32)cap - 1; memcpy(out, w, n * 2); out[n] = 0; free(w); }
  pthread_mutex_unlock(&atom_lock); if (!n) last_error = 6; return n;
}
static u32 WIN GlobalGetAtomNameW_(u32 a, u16 *out, i32 cap) { return atom_name(0, a, out, cap); }
static u32 local_atom_a(const char *name, int add) { if ((u64)name < 0x10000) return (u32)(u64)name; u16 *w = dup16(name); u32 r = atom_in(1, w, add); free(w); return r; }
static u32 name_a(int which, u32 a, char *out, i32 cap) { u16 w[256]; if (!atom_name(which, a, w, 256) || cap <= 0) return 0; char *t = dup8(w); size_t n = strlcpy(out, t, (size_t)cap); free(t); return n < (size_t)cap ? (u32)n : (u32)cap - 1; }
static u32 WIN AddAtomW_(const u16 *name) { return atom_in(1, name, 1); }
static u32 WIN AddAtomA_(const char *name) { return local_atom_a(name, 1); }
static u32 WIN FindAtomW_(const u16 *name) { return atom_in(1, name, 0); }
static u32 WIN FindAtomA_(const char *name) { return local_atom_a(name, 0); }
static u32 WIN DeleteAtom_(u32 a) { return delete_atom(1, a); }
static u32 WIN GetAtomNameW_(u32 a, u16 *out, i32 cap) { return atom_name(1, a, out, cap); }
static u32 WIN GetAtomNameA_(u32 a, char *out, i32 cap) { return name_a(1, a, out, cap); }
static u32 WIN GlobalGetAtomNameA_(u32 a, char *out, i32 cap) { return name_a(0, a, out, cap); }
static u32 WIN GlobalFindAtomA_(const char *name) { if ((u64)name < 0x10000) return (u32)(u64)name; u16 *w = dup16(name); u32 r = atom(w, 0); free(w); return r; }
static u32 WIN InitAtomTable_(u32 size) { return 1; }
// ---------- threads and consoles ----------
static u32 WIN SetThreadExecutionState_(u32 state) { return 0; } // the Mac decides when it sleeps
static u32 WIN GetThreadGroupAffinity_(H thread, void *out) { // GROUP_AFFINITY: one group with every processor
  if (!out) return fail(87); memset(out, 0, is32 ? 12 : 16); putp(out, 0, (1ull << sysconf(_SC_NPROCESSORS_ONLN)) - 1); return 1;
}
static u32 WIN AllocConsole_(void) { return fail(5); }
static u32 WIN AttachConsole_(u32 pid) { return fail(6); }
static u32 WIN SetConsoleScreenBufferSize_(H h, u32 size) { return fail(120); } // the Mac's terminal has its own
// ---------- text helpers of user32 and shlwapi ----------
static u32 WIN CharToOemA_(const char *from, char *to) { memmove(to, from, strlen(from) + 1); return 1; } // one character set for both
static u32 WIN OemToCharA_(const char *from, char *to) { memmove(to, from, strlen(from) + 1); return 1; }
static u32 WIN OemToCharBuffA_(const char *from, char *to, u32 n) { memmove(to, from, n); return 1; }
static u32 WIN CharToOemBuffW_(const u16 *from, char *to, u32 n) { for (u32 i = 0; i < n; i++) to[i] = from[i] < 128 ? (char)from[i] : '?'; return 1; } // shortcut: English letters only
static const u16 *WIN StrStrW_(const u16 *s, const u16 *t) {
  if (!s || !t || !*t) return NULL; size_t n = wlen(t); for (; *s; s++) { size_t i = 0; while (i < n && s[i] == t[i]) i++; if (i == n) return s; } return NULL;
}
static const u16 *WIN StrRStrIW_(const u16 *s, const u16 *end, const u16 *t) {
  if (!s || !t || !*t) return NULL; if (!end) end = s + wlen(s); size_t n = wlen(t); const u16 *last = NULL;
  for (; s < end && *s; s++) { size_t i = 0; while (i < n && s[i] && map_case(0x100, s[i]) == map_case(0x100, t[i])) i++; if (i == n) last = s; }
  return last;
}
static u16 *WIN StrCatBuffW_(u16 *to, const u16 *from, i32 cap) { i32 a = (i32)wlen(to), i = 0; while (a + i + 1 < cap && from[i]) { to[a + i] = from[i]; i++; } if (a + i < cap) to[a + i] = 0; return to; }
static u32 WIN UrlEscapeW_(const u16 *url, u16 *out, u32 *cap, u32 flags) {
  if (!url || !out || !cap || !*cap) return 0x80070057u; char *s = dup8(url), *to = need(malloc(strlen(s) * 3 + 1)); size_t n = 0; int query = 0, spaces = !!(flags & 0x04000000), whole = !!(flags & 0x2000);
  for (const u8 *c = (u8 *)s; *c; c++) {
    if (!whole && (*c == '?' || *c == '#')) query = 1;
    int bad = !query && (spaces ? *c == ' ' : *c < 33 || *c >= 127 || strchr("<>\"{}|\\^`[]", *c) || (*c == '%' && flags & 0x1000) || (whole && strchr("/?#&", *c)));
    n += bad ? (size_t)sprintf(to + n, "%%%02X", *c) : (to[n] = (char)*c, 1);
  }
  to[n] = 0; u16 *w = dup16(to); u32 len = (u32)wlen(w), r = 0; if (len >= *cap) { *cap = len + 1; r = 0x80004003u; } else { memcpy(out, w, (len + 1) * 2); *cap = len; }
  free(w); free(to); free(s); return r;
}

const Export kernel_exports[] = {F(GetLongPathNameA), F(GetShortPathNameA), F(Wow64EnableWow64FsRedirection), F(Wow64DisableWow64FsRedirection), F(Wow64RevertWow64FsRedirection),
  F(AddAtomW), F(AddAtomA), F(FindAtomW), F(FindAtomA), F(DeleteAtom), F(GetAtomNameW), F(GetAtomNameA), F(GlobalGetAtomNameA), F(GlobalFindAtomA), F(InitAtomTable), F(RegisterWaitForSingleObject), F(UnregisterWaitEx), F(UnregisterWait), F(QueueUserWorkItem), F(GetActiveProcessorCount), F(GetMaximumProcessorCount), F(GetActiveProcessorGroupCount), F(GetMaximumProcessorGroupCount), F(GetCurrentProcessorNumber), F(GetCurrentProcessorNumberEx), F(GetLogicalProcessorInformation), F(GetLogicalProcessorInformationEx), F(GetSystemPowerStatus), F(GetPriorityClass), F(GetProcessIoCounters), F(GetThreadTimes), F(QueryThreadCycleTime), F(QueryProcessCycleTime), F(CheckRemoteDebuggerPresent), F(GetProcessMitigationPolicy), F(SetProcessMitigationPolicy), F(VirtualLock), F(VirtualUnlock), F(MapViewOfFileEx), F(SetDefaultDllDirectories), F(GetCurrentPackageFullName), F(RtlCaptureStackBackTrace), F(GetWindowsDirectoryA), F(GetTempFileNameA), F(LocaleNameToLCID), F(LCIDToLocaleName), F(EnumSystemLocalesEx), F(GetUserGeoID), F(GetDynamicTimeZoneInformation), {"-wait", (void *)run_wait_, "run_wait_"},
  F(GetDriveTypeA), F(CreateHardLinkW), F(FileTimeToDosDateTime), F(GetVolumePathNameW), F(FlushInstructionCache), F(FoldStringW), F(GlobalAddAtomW), F(GlobalFindAtomW), F(GlobalAddAtomA), F(GlobalDeleteAtom), F(GlobalGetAtomNameW),
  F(SetThreadExecutionState), F(GetThreadGroupAffinity), F(AllocConsole), F(AttachConsole), F(SetConsoleScreenBufferSize), F(CharToOemA), F(OemToCharA), F(OemToCharBuffA), F(CharToOemBuffW),
  F(StrStrW), F(StrRStrIW), F(StrCatBuffW), F(UrlEscapeW),
  
  F(ExpandEnvironmentStringsA), F(GetModuleHandleExA), F(Process32First), F(Process32Next), F(OpenEventA), F(OpenEventW), AW(CreateEventEx), AW(CreateMutexEx), AW(CreateSemaphoreEx), AW(OpenMutex), AW(OpenSemaphore), F(OpenFileMappingA), F(GetUserDefaultUILanguage), F(OpenThread), F(SuspendThread),
  F(CreateIoCompletionPort), F(PostQueuedCompletionStatus), F(GetQueuedCompletionStatus), F(GetQueuedCompletionStatusEx),
  F(QueueUserAPC), {"-work", (void *)run_work_, "run_work_"}, F(CreateThreadpoolWork), F(SubmitThreadpoolWork), F(WaitForThreadpoolWorkCallbacks), F(CloseThreadpoolWork), F(FreeLibraryWhenCallbackReturns), F(ReadDirectoryChangesW), F(CancelIo), F(CancelIoEx), F(CopyFileExW), F(GetStringTypeExA), F(GetFileInformationByHandleEx),
  F(QueryFullProcessImageNameW), F(CreateToolhelp32Snapshot), F(Process32FirstW), F(Process32NextW), F(OpenFileMappingW), F(EnumSystemLocalesW),
  F(GetLastError), F(SetLastError), AS(RtlGetLastWin32Error, GetLastError_), AW(FormatMessage), AW(SetEnvironmentVariable), AW(GetEnvironmentVariable), F(ExpandEnvironmentStringsW),
  F(GetEnvironmentStrings), F(GetEnvironmentStringsW), AS(FreeEnvironmentStringsA, FreeEnvironmentStrings_), AS(FreeEnvironmentStringsW, FreeEnvironmentStrings_),
  F(CloseHandle), F(DuplicateHandle), F(GetStdHandle), F(SetStdHandle), F(SetHandleInformation), F(GetHandleInformation),
  F(WaitForMultipleObjects), F(WaitForMultipleObjectsEx), F(WaitForSingleObject), F(WaitForSingleObjectEx), AW(CreateEvent), AW(CreateMutex), AW(CreateSemaphore), F(SetEvent), F(ResetEvent), F(ReleaseMutex), F(ReleaseSemaphore),
  F(EnterCriticalSection), F(TryEnterCriticalSection), F(LeaveCriticalSection), F(DeleteCriticalSection), F(InitializeCriticalSection), F(InitializeCriticalSectionEx), F(InitializeCriticalSectionAndSpinCount),
  AS(InitializeSRWLock, zero_word), F(AcquireSRWLockExclusive), F(AcquireSRWLockShared), F(TryAcquireSRWLockExclusive), F(TryAcquireSRWLockShared), F(ReleaseSRWLockExclusive), F(ReleaseSRWLockShared),
  AS(InitializeConditionVariable, zero_word), F(SleepConditionVariableCS), F(SleepConditionVariableSRW), F(WakeAllConditionVariable), AS(WakeConditionVariable, WakeAllConditionVariable_),
  F(WaitOnAddress), AS(WakeByAddressSingle, WakeByAddress_), AS(WakeByAddressAll, WakeByAddress_), AS(InitOnceInitialize, zero_word), F(InitOnceBeginInitialize), F(InitOnceComplete), F(InitOnceExecuteOnce),
  F(InitializeSListHead), F(InterlockedPushEntrySList), F(InterlockedPopEntrySList), F(InterlockedFlushSList), F(QueryDepthSList),
  F(CreateWaitableTimerA), F(CreateWaitableTimerW), F(CreateWaitableTimerExW), F(SetWaitableTimer), F(CancelWaitableTimer), F(SetDllDirectoryA), F(SetDllDirectoryW), F(GetCurrentThreadStackLimits), F(PathCchSkipRoot), F(PathCchCombineEx), F(InitializeProcThreadAttributeList), F(UpdateProcThreadAttribute), F(DeleteProcThreadAttributeList), F(SearchPathA), F(NtReadFile), F(NtQueryVolumeInformationFile), F(QueryDosDeviceW), F(GetComputerNameExW), F(RtlGetCurrentPeb), F(NtQueryInformationFile), F(FindNextStreamW), F(NtQueryDirectoryFile), F(NtSetInformationFile), F(NtQueryInformationProcess), F(NtQuerySystemInformation), F(NtDeviceIoControlFile), F(GetLargePageMinimum), F(GetLogicalDriveStringsW), F(MoveFileWithProgressW), F(SetPriorityClass), F(GetProcessTimes), F(GetSystemDefaultLangID), F(FindFirstChangeNotificationW), F(FindFirstChangeNotificationA), F(FindNextChangeNotification), F(FindCloseChangeNotification), F(GetCompressedFileSizeW), F(LocalSize), F(HeapCompact), F(SetProcessPriorityBoost), F(SetThreadStackGuarantee), F(RaiseFailFastException), F(WerGetFlags), F(WerSetFlags), F(RtlAddFunctionTable), F(SetFileAttributesA), F(CreateSymbolicLinkW), F(SetFileInformationByHandle), F(ReadFileEx), F(WriteFileEx), F(RtlNtStatusToDosError), F(RtlInitUnicodeString), F(NtClose), F(NtWriteFile), F(NtCreateNamedPipeFile), F(NtOpenFile),
  F(CreateThread), F(ExitThread), F(ResumeThread), F(GetExitCodeThread), F(GetCurrentThread), F(GetCurrentThreadId), F(GetThreadId), F(SetThreadPriority), F(GetThreadPriority), F(TerminateThread), F(FreeLibraryAndExitThread), F(GetProcessAffinityMask), F(AreFileApisANSI), F(SetFileApisToANSI), AS(SetFileApisToOEM, SetFileApisToANSI_), F(DeviceIoControl), F(DosDateTimeToFileTime), AS(GlobalHandle, GlobalLock_), F(GlobalMemoryStatus), F(SwitchToThread), F(SetThreadAffinityMask), F(Sleep), F(SleepEx),
  F(FlsAlloc), F(FlsGetValue), F(FlsSetValue), F(FlsFree), F(TlsAlloc), AS(TlsGetValue, FlsGetValue_), AS(TlsSetValue, FlsSetValue_), AS(TlsFree, FlsFree_),
  AW(CreateFile), F(ReadFile), F(WriteFile), F(GetOverlappedResult), F(SetFilePointer), F(SetFilePointerEx), F(SetEndOfFile), F(FlushFileBuffers), F(GetFileSizeEx), F(GetFileSize), F(GetFileType),
  F(LockFile), F(UnlockFile), F(LockFileEx), F(UnlockFileEx), AW(GetFileAttributes), AW(DeleteFile), AW(RemoveDirectory), AW(SetCurrentDirectory), AW(CreateDirectory), F(SetFileAttributesW), F(GetFileAttributesExW),
  F(GetFileInformationByHandle), F(GetFileTime), F(SetFileTime), AW(MoveFileEx), F(ReplaceFileW), AW(MoveFile), AW(CopyFile), AW(GetCurrentDirectory), AW(GetTempPath), F(GetTempFileNameW), AW(GetFullPathName), F(GetLongPathNameW), AW(GetFinalPathNameByHandle),
  F(GetDriveTypeW), F(GetLogicalDrives), AW(GetSystemDirectory), F(GetWindowsDirectoryW), F(SearchPathW), AW(FindFirstFile), AW(FindFirstFileEx), AW(FindNextFile), AS(FindClose, CloseHandle_), F(CreatePipe),
  F(ReadConsoleInputW), F(ReadConsoleInputA), F(PeekConsoleInputW), F(PeekConsoleInputA), F(GetNumberOfConsoleInputEvents), F(FlushConsoleInputBuffer), F(SetConsoleWindowInfo), F(GetLargestConsoleWindowSize), F(GetConsoleMode), F(SetConsoleMode), F(GetConsoleCP), AS(GetConsoleOutputCP, GetConsoleCP_), AS(SetConsoleCP, yes1), AS(SetConsoleOutputCP, yes1), AW(WriteConsole), AW(ReadConsole), F(SetConsoleTextAttribute), F(GetConsoleScreenBufferInfo),
  F(SetConsoleCursorPosition), F(GetConsoleCursorInfo), F(SetConsoleCursorInfo), AW(FillConsoleOutputCharacter), F(FillConsoleOutputAttribute), AW(SetConsoleTitle), F(GetConsoleWindow), F(SetConsoleCtrlHandler), F(GenerateConsoleCtrlEvent),
  F(GetProcessHeap), F(HeapCreate), AS(HeapDestroy, yes1), F(HeapSetInformation), F(HeapValidate), F(HeapAlloc), F(HeapFree), F(HeapSize), F(HeapReAlloc), F(LocalAlloc), F(LocalReAlloc), F(LocalFree), AS(GlobalAlloc, LocalAlloc_), AS(GlobalReAlloc, LocalReAlloc_), AS(GlobalFree, LocalFree_),
  F(GlobalLock), F(GlobalUnlock), F(GlobalSize), F(VirtualAlloc), F(VirtualFree), F(VirtualProtect), F(VirtualQuery), F(GetSystemInfo), AS(GetNativeSystemInfo, GetSystemInfo_), F(GlobalMemoryStatusEx), AW(CreateFileMapping), F(MapViewOfFile), F(UnmapViewOfFile), F(FlushViewOfFile),
  F(ExitProcess), F(GetCurrentProcess), F(GetCurrentProcessId), F(GetProcessId), F(TerminateProcess), F(GetCommandLineA), F(GetCommandLineW), AS(GetStartupInfoA, GetStartupInfo_), AS(GetStartupInfoW, GetStartupInfo_), AW(CreateProcess), F(GetExitCodeProcess),
  F(CreateJobObjectA), AS(CreateJobObjectW, CreateJobObjectA_), F(QueryInformationJobObject), F(SetInformationJobObject), F(AssignProcessToJobObject),
  AW(GetModuleHandle), F(GetModuleHandleExW), AW(LoadLibrary), AW(LoadLibraryEx), F(FreeLibrary), F(GetProcAddress), AW(GetModuleFileName), F(DisableThreadLibraryCalls),
  F(GetSystemTimeAsFileTime), AS(GetSystemTimePreciseAsFileTime, GetSystemTimeAsFileTime_), F(QueryPerformanceCounter), F(QueryPerformanceFrequency), F(GetTickCount), F(GetTickCount64), F(FileTimeToSystemTime), F(SystemTimeToFileTime), F(FileTimeToLocalFileTime), F(LocalFileTimeToFileTime),
  F(SystemTimeToTzSpecificLocalTime), F(TzSpecificLocalTimeToSystemTime), F(GetSystemTime), F(GetLocalTime), F(GetTimeZoneInformation),
  F(GetACP), AS(GetOEMCP, GetACP_), F(IsValidCodePage), F(GetCPInfo), F(IsDBCSLeadByte), F(MultiByteToWideChar), F(WideCharToMultiByte), F(GetStringTypeA), F(GetStringTypeW), F(GetStringTypeExW), F(LCMapStringA), F(LCMapStringW), F(LCMapStringEx),
  F(CompareStringA), F(CompareStringW), F(CompareStringEx), F(CompareStringOrdinal), F(GetLocaleInfoA), F(GetLocaleInfoW), F(GetLocaleInfoEx), F(GetUserDefaultLCID), AS(GetThreadLocale, GetUserDefaultLCID_), AS(GetSystemDefaultLCID, GetUserDefaultLCID_), AS(GetUserDefaultLangID, GetUserDefaultLCID_), F(GetUserDefaultLocaleName),
  F(IsValidLocale), F(RtlGetNtVersionNumbers), AS(IsValidLocaleName, yes1), F(GetVersion), AS(GetVersionExA, GetVersionEx_), AS(GetVersionExW, GetVersionEx_), AS(RtlGetVersion, GetVersionEx_), F(IsProcessorFeaturePresent), F(IsWow64Process), F(GetComputerNameW), F(SetErrorMode), F(OutputDebugStringA), AS(OutputDebugStringW, OutputDebugStringA_),
  F(MulDiv), F(EncodePointer), AS(DecodePointer, EncodePointer_), AS(EncodeSystemPointer, EncodePointer_), AS(DecodeSystemPointer, EncodePointer_), AS(SetHandleCount, EncodePointer_), AS(IsDebuggerPresent, zero0), AS(GetErrorMode, zero0),
  AS(lstrlenA, lstrlenA_), AS(lstrlenW, lstrlenW_), AS(lstrcmpiA, lstrcmpiA_), AS(lstrcmpiW, lstrcmpiW_), AS(lstrcpyA, lstrcpyA_), AS(lstrcpyW, lstrcpyW_),
  AW(MessageBox), F(PathRemoveFileSpecW), F(PathCombineW), F(PathFileExistsW), F(PathFindFileNameW), F(StrStrIW), {NULL, NULL, NULL}};
