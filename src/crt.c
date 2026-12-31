// Our version of the Microsoft C runtime (msvcrt.dll, ucrtbase.dll, api-ms-win-crt-*.dll and the plain parts of vcruntime140.dll).
// Differences from macOS that matter everywhere here: long is 32 bits, wchar_t is 16 bits, error numbers and argument lists differ.
#include "engine.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <signal.h>
#include <malloc/malloc.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <wctype.h>
#define ERANGE_W 34
#define EINVAL_W 22

// ---------- errors ----------
static i32 win_errno(int e) {
  switch (e) { case EAGAIN: return 11; case EDEADLK: return 36; case ENAMETOOLONG: return 38; case ENOLCK: return 39; case ENOSYS: return 40; case ENOTEMPTY: return 41; case EILSEQ: return 42; case EOVERFLOW: return 132; case ETIMEDOUT: return 138; case ELOOP: return 114; default: return e <= 34 ? e : 22; }
}
// Runs one macOS call and passes its error on to the program.
#define ALL (is32 ? 0xFFFFFFFFull : ~0ull) // size_t -1, "as much as there is"
#define TRY(expr) ({ errno = 0; __typeof__(expr) r_ = (expr); if (errno) self->crt_errno = win_errno(errno); r_; })
static i32 *WIN _errno_(void) { return &self->crt_errno; }
static u32 *WIN __doserrno_(void) { return &last_error; }
static i32 WIN _get_errno_(i32 *e) { *e = self->crt_errno; return 0; }
static i32 WIN _set_errno_(i32 e) { self->crt_errno = e; return 0; }
static const char *error_text(i32 e) {
  static const char *const t[] = {"No error", "Operation not permitted", "No such file or directory", "No such process", "Interrupted function call", "Input/output error", "No such device or address", "Arg list too long", "Exec format error", "Bad file descriptor", "No child processes",
    "Resource temporarily unavailable", "Not enough space", "Permission denied", "Bad address", "Unknown error", "Resource device", "File exists", "Improper link", "No such device", "Not a directory", "Is a directory", "Invalid argument", "Too many open files in system", "Too many open files",
    "Inappropriate I/O control operation", "Unknown error", "File too large", "No space left on device", "Invalid seek", "Read-only file system", "Too many links", "Broken pipe", "Domain error", "Result too large", "Unknown error", "Resource deadlock avoided", "Unknown error", "Filename too long",
    "No locks available", "Function not implemented", "Directory not empty", "Illegal byte sequence"};
  return e >= 0 && e < 43 ? t[e] : "Unknown error";
}
static char *WIN strerror_(i32 e) { return (char *)error_text(e); }

// ---------- start and exit ----------
typedef void WIN (*Fn)(void); typedef void *Table; // a table of functions: its first, last and end address
static void *at_exit[3], *at_quick[3]; static pthread_mutex_t exit_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
static int argc_; static char **argv_; static u16 **wargv_, **wenv_; static char **env_; static i32 fmode_, commode_; static u16 *wcmdln; static char *acmdln;

static void set_table(Table *t, u64 first, u64 last, u64 end) { putp(t, 0, first); putp(t, 1, last); putp(t, 2, end); }
static i32 WIN _initialize_onexit_table_(Table *t) { if (!t) return -1; if (getp(t, 0) != getp(t, 2)) return 0; set_table(t, 0, 0, 0); return 0; }
static i32 WIN _register_onexit_function_(Table *t, Fn f) {
  pthread_mutex_lock(&exit_lock); u64 first = getp(t, 0), n = getp(t, 1) - first, cap = getp(t, 2) - first;
  if (n == cap) { cap = cap ? cap * 2 : 32 * PSIZE; first = (u64)need(mem_resize((void *)first, cap, 0)); }
  putp((void *)(first + n), 0, (u64)f); set_table(t, first, first + n + PSIZE, first + cap); pthread_mutex_unlock(&exit_lock); return 0;
}
static i32 WIN _execute_onexit_table_(Table *t) {
  pthread_mutex_lock(&exit_lock);
  while (getp(t, 1) != getp(t, 0)) { u64 at = getp(t, 1) - PSIZE, f = getp((void *)at, 0); putp(t, 1, at); if (f) CALL(f, 0); }
  mem_free((void *)getp(t, 0)); set_table(t, 0, 0, 0); pthread_mutex_unlock(&exit_lock); return 0;
}
static i32 WIN _crt_atexit_(Fn f) { return _register_onexit_function_(at_exit, f); }
static i32 WIN _crt_at_quick_exit_(Fn f) { return _register_onexit_function_(at_quick, f); }
static Fn WIN _onexit_(Fn f) { _crt_atexit_(f); return f; }
static void WIN _cexit_(void) { _execute_onexit_table_(at_exit); flush_all(); }
static void WIN _c_exit_(void) {}
static void WIN exit_(i32 code) { _cexit_(); leave((u32)code); }
static void WIN _exit_(i32 code) { leave((u32)code); }
static void WIN quick_exit_(i32 code) { _execute_onexit_table_(at_quick); finish((u32)code); }
static i32 WIN _initterm_e_(u64 a, u64 b) { for (; a < b; a += PSIZE) { u64 f = getp((void *)a, 0); if (f) { i32 r = (i32)CALL(f, 0); if (r) return r; } } return 0; }
static void WIN _initterm_(u64 a, u64 b) { for (; a < b; a += PSIZE) { u64 f = getp((void *)a, 0); if (f) CALL(f, 0); } }
typedef void WIN (*SigFn)(i32); static SigFn signals[23];
static SigFn WIN signal_(i32 s, SigFn f) {
  if (s != 2 && s != 4 && s != 8 && s != 11 && s != 15 && s != 21 && s != 22) { self->crt_errno = EINVAL_W; return (SigFn)-1; }
  SigFn old = signals[s]; signals[s] = f; if (s == 2) { int c; ((u32 WIN (*)(void *, u32))find_entry("SetConsoleCtrlHandler", &c)->fn)(NULL, 0); crt_ctrl_c = f; } return old;
}
static void WIN abort_(void) { if ((u64)signals[22] > 1) CALL(signals[22], 22); flush_all(); fprintf(stderr, "WinRun: the Windows program stopped itself with abort()\n"); finish(3); }
static i32 WIN raise_(i32 s) { if (s < 0 || s > 22) return -1; SigFn f = signals[s]; if ((u64)f == 1) return 0; if (!f) { if (s == 22) abort_(); finish(3); } signals[s] = NULL; CALL(f, (u64)s); return 0; }
static void WIN _amsg_exit_(i32 n) { die("the C runtime reported start-up error %d", n); }
static void WIN invalid_parameter(void) { die("the program passed a wrong value to the C runtime"); }
static void WIN purecall(void) { die("the program called a function that does not exist (pure virtual call)"); }
static i32 WIN zero(void) { return 0; } static i32 WIN one(void) { return 1; } static void WIN nothing(void) {}
static i32 *WIN __p___argc_(void) { return &argc_; } static char ***WIN __p___argv_(void) { return &argv_; } static u16 ***WIN __p___wargv_(void) { return &wargv_; }
static i32 *WIN __p__fmode_(void) { return &fmode_; } static i32 *WIN __p__commode_(void) { return &commode_; } static char ***WIN __p__environ_(void) { return &env_; } static u16 ***WIN __p__wenviron_(void) { return &wenv_; }
static char **WIN __p__acmdln_(void) { return &acmdln; } static u16 **WIN __p__wcmdln_(void) { return &wcmdln; }
static char **WIN get_env(void) { return env_; } static u16 **WIN get_wenv(void) { return wenv_; } static char *WIN _get_narrow_winmain_command_line_(void);
static i32 WIN __getmainargs_(i32 *c, char ***v, char ***e, i32 wild, void *si) { *c = argc_; *v = argv_; *e = env_; return 0; }
static i32 WIN __wgetmainargs_(i32 *c, u16 ***v, u16 ***e, i32 wild, void *si) { *c = argc_; *v = wargv_; *e = wenv_; return 0; }
static i32 WIN _get_pgmptr_(char **p) { *p = (char *)getp(argv_, 0); return 0; } static i32 WIN _set_fmode_(i32 m) { fmode_ = m; return 0; }

static void *for_program(char **v, int n) { // a list of texts as the program expects it
  if (!is32) return v; u32 *r = need(mem_alloc((u64)(n + 1) * 4, 1)); for (int i = 0; i < n; i++) r[i] = (u32)(u64)give8(v[i]);
  return r;
}
static void *for_program16(char **v, int n) { u8 *r = need(mem_alloc((u64)(n + 1) * PSIZE, 1)); for (int i = 0; i < n; i++) putp(r, i, (u64)give16(v[i])); return r; }

// Splits a command line by Microsoft's documented rules.
int split(const char *c, char ***list) {
  char **v = *list = need(calloc(strlen(c) / 2 + 3, sizeof *v)); int n = 0; char *o = need(malloc(strlen(c) * 2 + 2));
  for (int first = 1;; first = 0) {
    c += strspn(c, " \t"); if (!*c && !first) break;
    v[n++] = o; int quoted = 0;
    if (first) for (; *c && (quoted || !strchr(" \t", *c)); c++) { if (*c == '"') quoted = !quoted; else *o++ = *c; } // no backslash rules in the program name
    else for (; *c && (quoted || !strchr(" \t", *c));) {
      size_t bs = strspn(c, "\\"); c += bs;
      if (*c != '"') { memset(o, '\\', bs); o += bs; if (!bs) *o++ = *c++; continue; }
      memset(o, '\\', bs / 2); o += bs / 2; c++;
      if (bs % 2) *o++ = '"'; else if (quoted && *c == '"') { *o++ = '"'; c++; } else quoted = !quoted;
    }
    *o++ = 0;
  }
  return n;
}
static char *WIN _get_narrow_winmain_command_line_(void) { char *c = acmdln; int q = 0; for (; *c && (q || (*c != ' ' && *c != '\t')); c++) if (*c == '"') q = !q; return c + strspn(c, " \t"); }
static u16 *WIN _get_wide_winmain_command_line_(void) { u16 *c = wcmdln; int q = 0; for (; *c && (q || (*c != ' ' && *c != '\t')); c++) if (*c == '"') q = !q; while (*c == ' ' || *c == '\t') c++; return c; }
static void refresh_env(void) { int n = 0; while (environ[n]) n++; char **e = need(calloc((size_t)n + 1, 8)); for (int i = 0; i < n; i++) e[i] = need(strdup(environ[i])); env_ = for_program(e, n); wenv_ = for_program16(e, n); }
static char *WIN getenv_(const char *n) { char *v = n ? env_get(n) : NULL; return v && is32 ? give8(v) : v; }
static u16 *WIN _wgetenv_(const u16 *n) { char *a = dup8(n), *v = env_get(a); free(a); return v ? give16(v) : NULL; } // the copy must stay valid, so it is never freed
static i32 WIN getenv_s_(u64 *need_, char *out, u64 cap, const char *n) { char *v = env_get(n); *need_ = v ? strlen(v) + 1 : 0; if (cap) *out = 0; if (!v || !cap) return 0; if (*need_ > cap) return ERANGE_W; strcpy(out, v); return 0; }
static i32 WIN _dupenv_s_(char **out, u64 *n, const char *name) { char *v = env_get(name); *out = v ? give8(v) : NULL; if (n) *n = v ? strlen(v) + 1 : 0; return 0; }
static i32 WIN _putenv_s_(const char *k, const char *v) { int r = env_set(k, *v ? v : NULL); refresh_env(); return r ? EINVAL_W : 0; }
static i32 WIN _putenv_(const char *s) { char *k = need(strdup(s)), *eq = strchr(k, '='); i32 r = -1; if (eq) { *eq = 0; r = _putenv_s_(k, eq + 1) ? -1 : 0; } free(k); return r; }

// ---------- streams ----------
// A program only passes FILE pointers around, except that old ones step from stdin to stdout by 48 bytes.
typedef struct { FILE *f; int fd, text; char pad[32]; } File;
_Static_assert(sizeof(File) == 48, "msvcrt.dll programs expect 48 bytes");
static File files[512]; static struct { u8 text, has; char held; i64 start; ssize_t len; } fds[1024]; static pthread_mutex_t files_lock = PTHREAD_MUTEX_INITIALIZER; // start and len: the last piece read by a text stream

// Text files made on Windows end lines with CR LF. Reading removes the CR. shortcut: writing keeps plain LF, the Mac way; add CR if a program needs byte-exact text files.
static ssize_t read_text(int fd, char *buf, size_t n) {
  if (n < 1) return 0;
  size_t k = 0; if (fds[fd & 1023].has) { buf[k++] = fds[fd & 1023].held; fds[fd & 1023].has = 0; }
  if (k < n) { ssize_t r; do r = read(fd, buf + k, n - k); while (r < 0 && errno == EINTR); if (r < 0 && !k) return -1; if (r > 0) k += (size_t)r; }
  size_t o = 0;
  for (size_t i = 0; i < k; i++) {
    if (buf[i] == '\r' && i + 1 < k && buf[i + 1] == '\n') continue;
    if (buf[i] == '\r' && i + 1 == k) { char c; ssize_t r = read(fd, &c, 1); if (r == 1) { if (c == '\n') { buf[o++] = '\n'; continue; } fds[fd & 1023].held = c; fds[fd & 1023].has = 1; } }
    buf[o++] = buf[i];
  }
  return (ssize_t)o;
}
static int fun_read(void *c, char *b, int n) {
  int fd = (int)(i64)c, i = fd & 1023; i64 at = lseek(fd, 0, SEEK_CUR); fds[i].start = at < 0 ? at : at - fds[i].has; ssize_t r;
  if (fds[i].text || fds[i].has) r = read_text(fd, b, (size_t)n); else do r = read(fd, b, (size_t)n); while (r < 0 && errno == EINTR); // _setmode() may have made it binary
  fds[i].len = r; return (int)r;
}
static int fun_write(void *c, const char *b, int n) { return (int)write((int)(i64)c, b, (size_t)n); }
static fpos_t fun_seek(void *c, fpos_t off, int how) { if (off || how != SEEK_CUR) fds[(i64)c & 1023].has = 0; return lseek((int)(i64)c, off, how); }
static int fun_close(void *c) { return close((int)(i64)c); }
static FILE *text_stream(int fd, int writes) { FILE *f = funopen((void *)(i64)fd, fun_read, writes ? fun_write : NULL, fun_seek, fun_close); if (f) setvbuf(f, NULL, _IOFBF, 16384); return f; }
static i64 tell(File *s) { // the place in the file, although the buffer has fewer characters because CRs were removed
  FILE *f = s->f; int i = s->fd & 1023; if (f->_read != fun_read || !(f->_flags & __SRD)) return ftello(f);
  i64 unread = f->_r + (f->_ub._base ? f->_ur : 0), end = lseek(s->fd, 0, SEEK_CUR), raw = end - fds[i].start, keep = fds[i].len - unread; if (end < 0) return -1;
  if (!unread) return end - fds[i].has;
  if (raw == fds[i].len) return end - unread;
  char *b = need(malloc((size_t)raw + 1)); ssize_t n = pread(s->fd, b, (size_t)raw, fds[i].start), k = 0; for (; k < n && keep > 0; k++) if (b[k] != '\r' || k + 1 >= n || b[k + 1] != '\n') keep--;
  free(b); return fds[i].start + k + keep; // keep is below zero after ungetc() at the very start
}
void flush_all(void) { // only streams that can be written: another thread may be waiting for input and hold that stream
  pthread_mutex_lock(&files_lock); for (int i = 1; i < 512; i++) { FILE *f = files[i].f; if (f && !ftrylockfile(f)) { if (f->_flags & __SWR) fflush(f); funlockfile(f); } } pthread_mutex_unlock(&files_lock);
}

static File *file_new(FILE *f, int fd, int text) {
  if (!f) return NULL;
  pthread_mutex_lock(&files_lock); for (int i = 3; i < 512; i++) if (!files[i].f) { files[i].f = f; files[i].fd = fd; files[i].text = text; pthread_mutex_unlock(&files_lock); return &files[i]; }
  pthread_mutex_unlock(&files_lock); fclose(f); self->crt_errno = 24; return NULL;
}
static File *open_stream(char *path, const char *mode, File *reuse) { // frees path
  int plus = strchr(mode, '+') != NULL, bin = strchr(mode, 'b') != NULL || (fmode_ == 0x8000 && !strchr(mode, 't')), fl = *mode == 'r' ? 0 : *mode == 'w' ? O_CREAT | O_TRUNC : *mode == 'a' ? O_CREAT | O_APPEND : -1; char m[4] = {*mode, plus ? '+' : 0, 0};
  if (fl < 0) { free(path); self->crt_errno = EINVAL_W; return NULL; }
  if (strchr(mode, 'x')) fl |= O_EXCL;
  int fd = TRY(open(path, fl | (plus ? O_RDWR : *mode == 'r' ? O_RDONLY : O_WRONLY) | O_CLOEXEC, 0666)); struct stat st; free(path); if (fd < 0) return NULL;
  if (!fstat(fd, &st) && S_ISDIR(st.st_mode)) { close(fd); self->crt_errno = 13; return NULL; }
  if (reuse) { int std = (int)(reuse - files); if (std < 3) { fflush(reuse->f); dup2(fd, std); close(fd); fd = std; } else fclose(reuse->f); reuse->fd = fd; reuse->text = !bin; if (std < 3) { clearerr(reuse->f); fds[fd].text = !bin; fds[fd].has = 0; return reuse; } }
  if (fd >= 1024) { close(fd); self->crt_errno = 24; return NULL; }
  fds[fd].text = !bin; fds[fd].has = 0; FILE *f = !bin && (*mode == 'r' || plus) ? text_stream(fd, plus) : fdopen(fd, m); if (reuse) { reuse->f = f; return f ? reuse : NULL; }
  return file_new(f, fd, !bin);
}
static File *WIN fopen_(const char *p, const char *m) { return open_stream(mac_path(p), m, NULL); }
static File *WIN _wfopen_(const u16 *p, const u16 *m) { char *a = dup8(p), *b = dup8(m); File *f = fopen_(a, b); free(a); free(b); return f; }
static File *WIN _fsopen_(const char *p, const char *m, i32 share) { return fopen_(p, m); }
static File *WIN _wfsopen_(const u16 *p, const u16 *m, i32 share) { return _wfopen_(p, m); }
static i32 WIN fopen_s_(File **f, const char *p, const char *m) { *f = fopen_(p, m); return *f ? 0 : self->crt_errno; }
static i32 WIN _wfopen_s_(File **f, const u16 *p, const u16 *m) { *f = _wfopen_(p, m); return *f ? 0 : self->crt_errno; }
static File *WIN freopen_(const char *p, const char *m, File *f) { if (!p) { fds[f->fd & 1023].text = f->text = !strchr(m, 'b'); return f; } return open_stream(mac_path(p), m, f); }
static i32 WIN freopen_s_(File **o, const char *p, const char *m, File *f) { *o = freopen_(p, m, f); return *o ? 0 : self->crt_errno; }
static i32 WIN fclose_(File *f) { if (!f || !f->f) { self->crt_errno = EINVAL_W; return -1; } if (f < files + 3) return TRY(fflush(f->f)); pthread_mutex_lock(&files_lock); FILE *old = f->f; f->f = NULL; pthread_mutex_unlock(&files_lock); return TRY(fclose(old)); }
static File *WIN tmpfile_(void) { FILE *f = TRY(tmpfile()); return f ? file_new(f, fileno(f), 0) : NULL; }
static File *WIN __acrt_iob_func_(u32 i) { return &files[i]; }
static File *WIN __iob_func_(void) { return files; }
static FILE *in(File *f) { if (f == files && isatty(1)) fflush(stdout); return f->f; }
static u64 WIN fread_(void *b, u64 s, u64 n, File *f) { return TRY(fread(b, s, n, in(f))); }
static u64 WIN fread_s_(void *b, u64 cap, u64 s, u64 n, File *f) { return s && n > cap / s ? 0 : fread_(b, s, n, f); }
static u64 WIN fwrite_(const void *b, u64 s, u64 n, File *f) { return TRY(fwrite(b, s, n, f->f)); }
static i32 WIN fflush_(File *f) { if (!f) { flush_all(); return 0; } return TRY(fflush(f->f)); }
static i32 WIN fgetc_(File *f) { return TRY(getc(in(f))); } static i32 WIN getchar_(void) { return fgetc_(files); }
static i32 WIN fputc_(i32 c, File *f) { return TRY(putc(c, f->f)); } static i32 WIN putchar_(i32 c) { return fputc_(c, files + 1); }
static i32 WIN ungetc_(i32 c, File *f) { return ungetc(c, f->f); }
static char *WIN fgets_(char *b, i32 n, File *f) { return TRY(fgets(b, n, in(f))); }
static char *WIN gets_s_(char *b, u64 n) { if (!fgets_(b, n > INT_MAX ? INT_MAX : (i32)n, files)) return NULL; b[strcspn(b, "\n")] = 0; return b; }
static char *WIN gets_(char *b) { return gets_s_(b, INT_MAX); }
static i32 WIN fputs_(const char *s, File *f) { return TRY(fputs(s, f->f)) < 0 ? -1 : 0; }
static i32 WIN puts_(const char *s) { return fputs_(s, files + 1) || fputc_('\n', files + 1) < 0 ? -1 : 0; }
static i32 WIN feof_(File *f) { return feof(f->f); } static i32 WIN ferror_(File *f) { return ferror(f->f); } static void WIN clearerr_(File *f) { clearerr(f->f); }
static i32 WIN _fseeki64_(File *f, i64 o, i32 h) { if (h == SEEK_CUR) { i64 at = tell(f); if (at >= 0) { o += at; h = SEEK_SET; } } return TRY(fseeko(f->f, o, h)); } static i32 WIN fseek_(File *f, i32 o, i32 h) { return _fseeki64_(f, o, h); }
static i64 WIN _ftelli64_(File *f) { return TRY(tell(f)); } static i32 WIN ftell_(File *f) { return (i32)TRY(tell(f)); } static void WIN rewind_(File *f) { rewind(f->f); }
static i32 WIN fgetpos_(File *f, i64 *p) { *p = TRY(tell(f)); return *p < 0; } static i32 WIN fsetpos_(File *f, const i64 *p) { return TRY(fseeko(f->f, *p, SEEK_SET)); }
static i32 WIN setvbuf_(File *f, char *b, i32 mode, u64 n) { return setvbuf(f->f, NULL, mode == 0 ? _IOFBF : mode == 4 ? _IONBF : _IOLBF, n); } // the program's own buffer may disappear early, so ours is used
static void WIN setbuf_(File *f, char *b) { setvbuf(f->f, NULL, b ? _IOFBF : _IONBF, 0); }
static i32 WIN _fileno_(File *f) { return f->fd; } static void WIN _lock_file_(File *f) { flockfile(f->f); } static void WIN _unlock_file_(File *f) { funlockfile(f->f); }
static u32 put_wide(u32 c, FILE *f) { u16 w = (u16)c; char b[4]; size_t n = to8(&w, 1, b, 4); return fwrite(b, 1, n, f) == n ? c : 0xFFFF; }
static u16 WIN fputwc_(u16 c, File *f) { return (u16)put_wide(c, f->f); } static u16 WIN putwchar_(u16 c) { return (u16)put_wide(c, stdout); }
static i32 WIN fputws_(const u16 *s, File *f) { char *a = dup8(s); i32 r = fputs_(a, f); free(a); return r; }
static i32 WIN _putws_(const u16 *s) { return fputws_(s, files + 1) || putchar_('\n') < 0 ? -1 : 0; }
static u16 *WIN fgetws_(u16 *b, i32 n, File *f) { if (n < 1) return NULL; char *a = need(malloc((size_t)n)); u16 *r = NULL; if (fgets_(a, n, f)) { to16(a, strlen(a) + 1, b, (size_t)n); r = b; } free(a); return r; }
static u16 WIN fgetwc_(File *f) { i32 c = fgetc_(f); if (c < 0) return 0xFFFF; char b[4] = {(char)c}; int n = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; for (int i = 1; i < n; i++) b[i] = (char)fgetc_(f); u16 w[2]; to16(b, (size_t)n, w, 2); return w[0]; }
static void WIN perror_(const char *s) { fflush(stdout); if (s && *s) fprintf(stderr, "%s: ", s); fprintf(stderr, "%s\n", error_text(self->crt_errno)); }

// ---------- file numbers ----------
static i32 open_fd(const char *p, i32 flags, i32 mode) { // Windows flags: 1 write, 2 read+write, 8 append, 0x100 create, 0x200 empty, 0x400 only new, 0x4000 text, 0x8000 binary
  char *m = mac_path(p); int f = (flags & 3) | O_CLOEXEC | (flags & 8 ? O_APPEND : 0) | (flags & 0x100 ? O_CREAT : 0) | (flags & 0x200 ? O_TRUNC : 0) | (flags & 0x400 ? O_EXCL : 0), fd = TRY(open(m, f, mode & 0x80 || !(flags & 0x100) ? 0666 : 0444));
  if (fd >= 0 && flags & 0x40) unlink(m);
  free(m); if (fd >= 1024) { close(fd); self->crt_errno = 24; return -1; }
  if (fd >= 0) { fds[fd].text = !(flags & 0x8000) && (flags & 0x4000 || fmode_ != 0x8000); fds[fd].has = 0; }
  return fd;
}
static i32 WIN _open_(const char *p, i32 fl, ...) { __builtin_ms_va_list a; __builtin_ms_va_start(a, fl); i32 m = *(i32 *)a; __builtin_ms_va_end(a); return open_fd(p, fl, fl & 0x100 ? m : 0x180); }
static i32 WIN _wopen_(const u16 *p, i32 fl, ...) { __builtin_ms_va_list a; __builtin_ms_va_start(a, fl); i32 m = *(i32 *)a; __builtin_ms_va_end(a); char *s = dup8(p); i32 r = open_fd(s, fl, fl & 0x100 ? m : 0x180); free(s); return r; }
static i32 WIN _sopen_s_(i32 *fd, const char *p, i32 fl, i32 share, i32 m) { *fd = open_fd(p, fl, m); return *fd < 0 ? self->crt_errno : 0; }
static i32 WIN _wsopen_s_(i32 *fd, const u16 *p, i32 fl, i32 share, i32 m) { char *s = dup8(p); i32 r = _sopen_s_(fd, s, fl, share, m); free(s); return r; }
static i32 WIN _read_(i32 fd, void *b, u32 n) { if (fd < 0 || fd > 1023) { self->crt_errno = 9; return -1; } if (!fd) fflush(stdout); return (i32)(fds[fd].text ? TRY(read_text(fd, b, n)) : TRY(read(fd, b, n))); }
static i32 WIN _write_(i32 fd, const void *b, u32 n) { u32 d = 0; while (d < n) { ssize_t r = TRY(write(fd, (const char *)b + d, n - d)); if (r < 0) return d ? (i32)d : -1; d += (u32)r; } return (i32)n; }
static i32 WIN _close_(i32 fd) { return TRY(close(fd)); } static i64 WIN _lseeki64_(i32 fd, i64 o, i32 h) { fds[fd & 1023].has = 0; return TRY(lseek(fd, o, h)); } static i32 WIN _lseek_(i32 fd, i32 o, i32 h) { return (i32)_lseeki64_(fd, o, h); }
static i32 WIN _isatty_(i32 fd) { return isatty(fd) ? 64 : 0; } static i32 WIN _dup_(i32 fd) { i32 r = TRY(fcntl(fd, F_DUPFD_CLOEXEC, 0)); if (r >= 0) fds[r & 1023] = fds[fd & 1023]; return r; } static i32 WIN _dup2_(i32 a, i32 b) { flush_all(); if (TRY(dup2(a, b)) < 0) return -1; fds[b & 1023] = fds[a & 1023]; return 0; }
static i32 WIN _setmode_(i32 fd, i32 m) { if (fd < 0 || fd > 1023) { self->crt_errno = 9; return -1; } i32 old = fds[fd].text ? 0x4000 : 0x8000; fds[fd].text = m != 0x8000; return old; }
static i32 WIN _chsize_s_(i32 fd, i64 n) { return TRY(ftruncate(fd, n)) ? self->crt_errno : 0; } static i32 WIN _chsize_(i32 fd, i32 n) { return _chsize_s_(fd, n) ? -1 : 0; } static i32 WIN _commit_(i32 fd) { return TRY(fsync(fd)); }
static File *WIN _fdopen_(i32 fd, const char *m) { if (fd < 0 || fd > 1023) { self->crt_errno = 9; return NULL; } char k[4] = {*m, strchr(m, '+') ? '+' : 0, 0}; int text = !strchr(m, 'b'); fds[fd].text = (u8)text; return file_new(text && (*k == 'r' || k[1]) ? text_stream(fd, k[1]) : TRY(fdopen(fd, k)), fd, text); }
static i64 WIN _get_osfhandle_(i32 fd) { static H known[1024]; if (fd < 0 || fd > 1023 || fcntl(fd, F_GETFD) < 0) { self->crt_errno = 9; return -1; } if (!known[fd] || fd_of(known[fd]) != fd) known[fd] = handle_for_fd(fd); return (i64)known[fd]; }
static i32 WIN _open_osfhandle_(H h, i32 fl) { int fd = fd_of(h); if (fd >= 0 && fd < 1024) fds[fd].text = (fl & 0x4000) != 0; return fd; }
#define PATH1(name, expr) static i32 WIN name##_(const char *n) { char *p = mac_path(n); i32 r = TRY(expr); free(p); return r; } static i32 WIN w##name(const u16 *n) { char *s = dup8(n); i32 r = name##_(s); free(s); return r; }
PATH1(remove, unlink(p)) PATH1(_mkdir, mkdir(p, 0777)) PATH1(_rmdir, rmdir(p)) PATH1(_chdir, chdir(p))
static i32 WIN rename_(const char *a, const char *b) { char *p = mac_path(a), *q = mac_path(b); i32 r = TRY(renamex_np(p, q, RENAME_EXCL)); free(p); free(q); return r; }
static i32 WIN _wrename_(const u16 *a, const u16 *b) { char *p = dup8(a), *q = dup8(b); i32 r = rename_(p, q); free(p); free(q); return r; }
static i32 WIN _access_(const char *n, i32 m) { char *p = mac_path(n); i32 r = TRY(access(p, m & 6)); free(p); return r; } // same numbers: 2 write, 4 read, 0 exists
static i32 WIN _waccess_(const u16 *n, i32 m) { char *s = dup8(n); i32 r = _access_(s, m); free(s); return r; }
static i32 WIN _access_s_(const char *n, i32 m) { return _access_(n, m) ? self->crt_errno : 0; } static i32 WIN _chmod_(const char *n, i32 m) { char *p = mac_path(n); i32 r = TRY(chmod(p, m & 0x80 ? 0644 : 0444)); free(p); return r; }
static char *WIN _getcwd_(char *b, i32 n) { char d[PATH_MAX]; if (!TRY(getcwd(d, sizeof d))) return NULL; char *w = win_path(d); if (!b) return w; if (strlen(w) >= (size_t)n) { free(w); self->crt_errno = ERANGE_W; return NULL; } strcpy(b, w); free(w); return b; }
static char *WIN _fullpath_(char *b, const char *p, u64 n) { char *f = full_path(p); if (!b) return f; if (strlen(f) >= n) { free(f); return NULL; } strcpy(b, f); free(f); return b; }
static i32 put_stat(int r, const struct stat *s, u8 *o, int wide) { // _stat64 has a 64-bit size field, _stat64i32 a 32-bit one
  if (r) return -1;
  memset(o, 0, wide ? 56 : 48); *(u32 *)o = *(u32 *)(o + 16) = (u32)s->st_dev; *(u16 *)(o + 6) = (u16)((s->st_mode & S_IFMT) | (s->st_mode & 0700) | (s->st_mode >> 3 & 070) | 0) | (u16)((s->st_mode & 0700) >> 3) | (u16)((s->st_mode & 0700) >> 6); *(i16 *)(o + 8) = (i16)s->st_nlink;
  i64 t[3] = {s->st_atime, s->st_mtime, s->st_birthtime}; if (wide) { *(i64 *)(o + 24) = s->st_size; memcpy(o + 32, t, 24); } else { *(i32 *)(o + 20) = (i32)s->st_size; memcpy(o + 24, t, 24); } return 0;
}
static i32 WIN _stat64_(const char *n, u8 *o) { struct stat s; char *p = mac_path(n); int r = TRY(stat(p, &s)); free(p); return put_stat(r, &s, o, 1); } static i32 WIN _stat64i32_(const char *n, u8 *o) { struct stat s; char *p = mac_path(n); int r = TRY(stat(p, &s)); free(p); return put_stat(r, &s, o, 0); }
static i32 WIN _wstat64_(const u16 *n, u8 *o) { char *s = dup8(n); i32 r = _stat64_(s, o); free(s); return r; } static i32 WIN _wstat64i32_(const u16 *n, u8 *o) { char *s = dup8(n); i32 r = _stat64i32_(s, o); free(s); return r; }
static i32 WIN _fstat64_(i32 fd, u8 *o) { struct stat s; return put_stat(TRY(fstat(fd, &s)), &s, o, 1); } static i32 WIN _fstat64i32_(i32 fd, u8 *o) { struct stat s; return put_stat(TRY(fstat(fd, &s)), &s, o, 0); }
static void WIN _splitpath_(const char *p, char *drive, char *dir, char *name, char *ext) {
  size_t d = p[0] && p[1] == ':' ? 2 : 0; const char *b = p + d, *cut = b; for (const char *c = b; *c; c++) if (*c == '\\' || *c == '/') cut = c + 1; const char *dot = strrchr(cut, '.'); if (!dot) dot = cut + strlen(cut);
  if (drive) { memcpy(drive, p, d); drive[d] = 0; } if (dir) { memcpy(dir, b, (size_t)(cut - b)); dir[cut - b] = 0; } if (name) { memcpy(name, cut, (size_t)(dot - cut)); name[dot - cut] = 0; } if (ext) strcpy(ext, dot);
}
static void WIN _makepath_(char *o, const char *drive, const char *dir, const char *name, const char *ext) {
  if (drive && *drive) { *o++ = *drive; *o++ = ':'; } if (dir && *dir) { o = stpcpy(o, dir); if (o[-1] != '\\' && o[-1] != '/') *o++ = '\\'; } if (name) o = stpcpy(o, name); if (ext && *ext) { if (*ext != '.') *o++ = '.'; o = stpcpy(o, ext); } *o = 0;
}

// ---------- printf ----------
typedef struct { char *p; size_t n, cap; } Buf;
static void add(Buf *b, const char *s, size_t n) { if (b->n + n + 1 > b->cap) b->p = need(realloc(b->p, b->cap = (b->n + n + 1) * 2)); memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0; }
static void add_text(Buf *b, const char *s, size_t n, size_t shown, int width, int left, char fill) { // shown: length as the program counts it
  char f = left ? ' ' : fill; for (int i = 0; !left && i < width - (int)shown; i++) add(b, &f, 1); add(b, s, n); for (int i = 0; left && i < width - (int)shown; i++) add(b, " ", 1);
}
enum { WIDE_CALL = 1, WIDE_S = 2, EXP3 = 4 }; // called through a w-function; plain %s then means wide text; old three-digit exponents

// args is a Windows argument list: every argument takes 8 bytes.
static Buf format(const char *f, const char *args, int how) {
  Buf b = {0}; add(&b, "", 0);
  #define ARG(type) ({ type v_; memcpy(&v_, args, sizeof v_); args += is32 && sizeof v_ < 8 ? 4 : 8; v_; })
  #define ARGP(type) (is32 ? (type)(u64)ARG(u32) : ARG(type))
  while (*f) {
    size_t n = strcspn(f, "%"); add(&b, f, n); f += n; if (!*f) break;
    if (f[1] == '%') { add(&b, "%", 1); f += 2; continue; }
    f++; char flags[8] = "", *fl = flags; int width = 0, prec = -1, size = 4, wide = -1;
    for (; *f && strchr("-+ #0", *f); f++) if (!strchr(flags, *f) && fl < flags + 6) { *fl++ = *f; *fl = 0; }
    if (*f == '*') { width = ARG(i32); f++; if (width < 0) { width = -width; if (!strchr(flags, '-')) { *fl++ = '-'; *fl = 0; } } } else while (isdigit((u8)*f)) width = width * 10 + *f++ - '0';
    if (*f == '.') { f++; prec = 0; if (*f == '*') { prec = ARG(i32); f++; } else while (isdigit((u8)*f)) prec = prec * 10 + *f++ - '0'; }
    if (width > 1 << 24 || width < 0 || prec > 1 << 24) die("the program asked printf for an impossible width");
    for (;; f++) {
      if (*f == 'h') { size = size == 2 ? 1 : 2; wide = 0; } else if (*f == 'l') { size = f[1] == 'l' ? (f++, 8) : 4; wide = 1; } else if (*f == 'w') wide = 1;
      else if (*f == 'I' && !strncmp(f, "I64", 3)) { size = 8; f += 2; } else if (*f == 'I' && !strncmp(f, "I32", 3)) { size = 4; f += 2; }
      else if (*f == 'I' || *f == 'j' || *f == 'z' || *f == 't') size = is32 && *f != 'j' ? 4 : 8; else if (*f != 'L') break;
    }
    int left = strchr(flags, '-') != NULL; char c = *f ? *f++ : 0, spec[40], small[128]; char fill = strchr(flags, '0') ? '0' : ' ';
    if (c == 'S' || c == 'C') { if (wide < 0) wide = !(how & WIDE_S); c |= 32; } else if (wide < 0) wide = (how & WIDE_S) != 0;
    if (c == 'c') {
      u16 w = ARG(u16); char t[4]; size_t k = wide ? to8(&w, 1, t, 4) : 1; if (!wide) t[0] = (char)w; add_text(&b, t, k, 1, width, left, fill);
    } else if (c == 's') {
      const void *s = ARGP(const void *); char *t = NULL; size_t k = 0, max = prec < 0 ? SIZE_MAX : (size_t)prec;
      if (!s) { s = "(null)"; wide = 0; }
      if (wide) { const u16 *w = s; while (k < max && w[k]) k++; size_t m = to8(w, k, NULL, 0); t = need(malloc(m + 1)); to8(w, k, t, m); if (!(how & WIDE_CALL)) k = m; add_text(&b, t, m, k, width, left, fill); }
      else { k = strnlen(s, max); add_text(&b, s, k, how & WIDE_CALL ? to16(s, k, NULL, 0) : k, width, left, fill); }
      free(t);
    } else if (strchr("diuxXop", c) && c) {
      int is_signed = c == 'd' || c == 'i'; if (c == 'p') { size = is32 ? 4 : 8; c = 'X'; prec = size * 2; } u64 v = is32 && size < 8 ? ARG(u32) : ARG(u64);
      if (is_signed) v = size == 8 ? v : size == 4 ? (u64)(i64)(i32)v : size == 2 ? (u64)(i64)(i16)v : (u64)(i64)(int8_t)v; else v = size == 8 ? v : size == 4 ? (u32)v : size == 2 ? (u16)v : (u8)v;
      int len; char *big = NULL; if (prec >= 0) { snprintf(spec, sizeof spec, "%%%s%d.%dll%c", flags, width, prec, c); } else if (width) snprintf(spec, sizeof spec, "%%%s%dll%c", flags, width, c); else snprintf(spec, sizeof spec, "%%%sll%c", flags, c);
      len = asprintf(&big, spec, v); need(len < 0 ? NULL : big); add(&b, big, (size_t)len); free(big);
    } else if (strchr("eEfFgGaA", c) && c) {
      double v = ARG(double); char *big = NULL; if (!isfinite(v)) { char *z = strchr(flags, '0'); if (z) *z = ' '; }
      if (prec >= 0) snprintf(spec, sizeof spec, "%%%s*.%d%c", flags, prec, c); else snprintf(spec, sizeof spec, "%%%s*%c", flags, c);
      if (how & EXP3 && strchr("eEgG", c) && isfinite(v)) { // 1e+05 becomes 1e+005
        snprintf(small, sizeof small, "%s", spec); int len = asprintf(&big, small, 0, v); need(len < 0 ? NULL : big); char *e = strpbrk(big, "eE"); size_t m = strlen(big);
        if (e && strlen(e) == 4) { Buf t = {0}; add(&t, big, (size_t)(e + 2 - big)); add(&t, "0", 1); add(&t, e + 2, 2); add_text(&b, t.p, t.n, t.n, width, left, fill); free(t.p); } else add_text(&b, big, m, m, width, left, fill);
      } else { int len = asprintf(&big, spec, width, v); need(len < 0 ? NULL : big); add(&b, big, (size_t)len); }
      free(big);
    } else if (c == 'n') die("the program used %%n in printf, which Windows also refuses");
    else if (c) add(&b, &c, 1);
  }
  return b;
}
static int flags_of(u64 o, int wide) { return (wide ? WIDE_CALL : 0) | (wide && o & 4 ? WIDE_S : 0) | (o & 16 ? EXP3 : 0); }
static i32 to_file(File *f, Buf b) { size_t k = TRY(fwrite(b.p, 1, b.n, f->f)); free(b.p); return k == b.n ? (i32)k : -1; }
static Buf wformat(const u16 *f, const char *a, int how) { char *s = dup8(f); Buf b = format(s, a, how | WIDE_CALL); free(s); return b; }

// How a result that does not fit is reported differs per function.
enum { TRUNCATE_LEN, TRUNCATE_NEG, NO_END, STRICT };
static i32 put_text(void *out, u64 cap, Buf b, int wide, int rule) {
  u16 *w = NULL; size_t n = b.n; if (wide) { n = to16(b.p, b.n + 1, NULL, 0) - 1; w = need(malloc((n + 1) * 2)); to16(b.p, b.n + 1, w, n + 1); }
  const void *s = wide ? (void *)w : b.p; size_t u = wide ? 2 : 1; i32 r = (i32)n;
  if (!out) { if (rule == STRICT) r = -1; }
  else if (n < cap) memcpy(out, s, (n + 1) * u);
  else if (rule == NO_END) { memcpy(out, s, cap * u); r = n == cap ? (i32)n : -1; }
  else { if (cap) { memcpy(out, s, (cap - 1) * u); memset((char *)out + (cap - 1) * u, 0, u); if (rule == STRICT) memset(out, 0, u); } if (rule != TRUNCATE_LEN) r = -1; }
  free(w); free(b.p); return r;
}
static int rule_of(u64 o) { return o & 2 ? TRUNCATE_LEN : o & 1 ? NO_END : TRUNCATE_NEG; }
static i32 WIN __stdio_common_vfprintf_(i64 o, File *f, const char *s, void *l, char *a) { return to_file(f, format(s, a, flags_of(o, 0))); }
static i32 WIN __stdio_common_vfwprintf_(i64 o, File *f, const u16 *s, void *l, char *a) { return to_file(f, wformat(s, a, flags_of(o, 1))); }
static i32 WIN __stdio_common_vsprintf_(i64 o, char *b, u64 n, const char *s, void *l, char *a) { return put_text(b, n, format(s, a, flags_of(o, 0)), 0, rule_of(o)); }
static i32 WIN __stdio_common_vswprintf_(i64 o, u16 *b, u64 n, const u16 *s, void *l, char *a) { return put_text(b, n, wformat(s, a, flags_of(o, 1)), 1, rule_of(o)); }
static i32 WIN __stdio_common_vsprintf_s_(i64 o, char *b, u64 n, const char *s, void *l, char *a) { return put_text(b, n, format(s, a, flags_of(o, 0)), 0, STRICT); }
static i32 WIN __stdio_common_vswprintf_s_(i64 o, u16 *b, u64 n, const u16 *s, void *l, char *a) { return put_text(b, n, wformat(s, a, flags_of(o, 1)), 1, STRICT); }
static i32 WIN __stdio_common_vsnprintf_s_(i64 o, char *b, u64 n, u64 max, const char *s, void *l, char *a) { return put_text(b, max < n ? max + 1 : n, format(s, a, flags_of(o, 0)), 0, max == ALL || max < n ? TRUNCATE_NEG : STRICT); }
static i32 WIN __stdio_common_vsnwprintf_s_(i64 o, u16 *b, u64 n, u64 max, const u16 *s, void *l, char *a) { return put_text(b, max < n ? max + 1 : n, wformat(s, a, flags_of(o, 1)), 1, max == ALL || max < n ? TRUNCATE_NEG : STRICT); }
// msvcrt.dll exports the printf family by name.
#define VARARGS(last, expr) { __builtin_ms_va_list a; __builtin_ms_va_start(a, last); i32 r = expr; __builtin_ms_va_end(a); return r; }
static i32 WIN vfprintf_(File *f, const char *s, char *a) { return to_file(f, format(s, a, EXP3)); } static i32 WIN fprintf_(File *f, const char *s, ...) VARARGS(s, vfprintf_(f, s, a))
static i32 WIN vprintf_(const char *s, char *a) { return vfprintf_(files + 1, s, a); } static i32 WIN printf_(const char *s, ...) VARARGS(s, vprintf_(s, a))
static i32 WIN vfwprintf_(File *f, const u16 *s, char *a) { return to_file(f, wformat(s, a, EXP3 | WIDE_S)); } static i32 WIN fwprintf_(File *f, const u16 *s, ...) VARARGS(s, vfwprintf_(f, s, a))
static i32 WIN wprintf_(const u16 *s, ...) VARARGS(s, vfwprintf_(files + 1, s, a)) static i32 WIN vwprintf_(const u16 *s, char *a) { return vfwprintf_(files + 1, s, a); }
static i32 WIN _vsnprintf_(char *b, u64 n, const char *s, char *a) { return put_text(b, n, format(s, a, EXP3), 0, NO_END); } static i32 WIN _snprintf_(char *b, u64 n, const char *s, ...) VARARGS(s, _vsnprintf_(b, n, s, a))
static i32 WIN vsprintf_(char *b, const char *s, char *a) { return _vsnprintf_(b, INT_MAX, s, a); } static i32 WIN sprintf_(char *b, const char *s, ...) VARARGS(s, vsprintf_(b, s, a))
static i32 WIN _vsnwprintf_(u16 *b, u64 n, const u16 *s, char *a) { return put_text(b, n, wformat(s, a, EXP3 | WIDE_S), 1, NO_END); } static i32 WIN _snwprintf_(u16 *b, u64 n, const u16 *s, ...) VARARGS(s, _vsnwprintf_(b, n, s, a))
static i32 WIN _vscprintf_(const char *s, char *a) { return put_text(NULL, 0, format(s, a, EXP3), 0, NO_END); } static i32 WIN _vscwprintf_(const u16 *s, char *a) { return put_text(NULL, 0, wformat(s, a, EXP3 | WIDE_S), 1, NO_END); }

char *text_format(const char *f, const char *args, int wide_s) { return format(f, args, EXP3 | (wide_s ? WIDE_S : 0)).p; } // for wsprintf

// ---------- scanf ----------
// Each conversion is handed to macOS on its own, with its size changed to what the program expects.
static i32 scan(FILE *f, const char *s, const char *args, int wide_s, int secure) {
  i32 done = 0, total = 0;
  while (*s) {
    if (isspace((u8)*s)) { int c; while ((c = getc(f)) != EOF && isspace(c)) total++; if (c != EOF) ungetc(c, f); s++; continue; }
    if (*s != '%' || s[1] == '%') { int c = getc(f); if (*s == '%') { s++; while (c != EOF && isspace(c)) { total++; c = getc(f); } } if (c == EOF) return done ? done : -1; if (c != (u8)*s) { ungetc(c, f); return done; } total++; s++; continue; }
    s++; int skip = *s == '*', width = 0, size = 4, wide = -1; if (skip) s++;
    while (isdigit((u8)*s)) width = width * 10 + *s++ - '0';
    for (;; s++) { if (*s == 'h') { size = size == 2 ? 1 : 2; wide = 0; } else if (*s == 'l') { if (s[1] == 'l') { size = 8; s++; } else size = 5; wide = 1; } else if (!strncmp(s, "I64", 3)) { size = 8; s += 2; } else if (!strncmp(s, "I32", 3)) s += 2; else if (*s == 'I' || *s == 'j' || *s == 'z' || *s == 't') size = is32 && *s != 'j' ? 4 : 8; else if (*s == 'L') size = 5; else if (*s == 'w') wide = 1; else break; }
    char c = *s; if (!c) break; const char *set = s; s++; if (c == '[') { if (*s == '^') s++; if (*s == ']') s++; while (*s && *s != ']') s++; if (*s) s++; }
    if (c == 'S' || c == 'C') { if (wide < 0) wide = !wide_s; c |= 32; } else if (wide < 0) wide = wide_s;
    void *out = NULL; if (c != 'n' && skip) {} else { out = (void *)getp(args, 0); args += PSIZE; }
    if (c == 'n') { *(i32 *)out = total; continue; }
    char spec[300], w[16] = "", conv[260]; int text = c == 's' || c == 'c' || c == '[', used = 0, r; size_t cap = SIZE_MAX;
    if (text && secure && !skip) { u32 k; memcpy(&k, args, 4); args += PSIZE; cap = k; }
    if (c == '[') { if (s - set > 250) return done; snprintf(conv, sizeof conv, "%.*s", (int)(s - set), set); } else snprintf(conv, sizeof conv, "%c", c);
    if (text && !skip) {
      size_t limit = width ? (size_t)width : c == 'c' ? 1 : 1 << 20; char *t = need(calloc(1, limit * (wide ? 3 : 1) + 1)); snprintf(spec, sizeof spec, "%%%zu%s%%n", limit, conv); r = fscanf(f, spec, t, &used);
      if (r == 1) { size_t n = c == 'c' ? limit : strlen(t) + 1; if (wide) { size_t m = to16(t, n, NULL, 0); if (m > cap) { free(t); *(u16 *)out = 0; return done; } to16(t, n, out, m); } else { if (n > cap) { free(t); *(char *)out = 0; return done; } memcpy(out, t, n); } }
      free(t);
    } else {
      if (width) snprintf(w, sizeof w, "%d", width); const char *mod = text || strchr("eEfFgGaA", c) ? (size == 5 && !text ? "l" : "") : c == 'p' ? "ll" : size == 8 ? "ll" : size == 2 ? "h" : size == 1 ? "hh" : "";
      if (c == 'p') strcpy(conv, "x");
      snprintf(spec, sizeof spec, "%%%s%s%s%s%%n", skip ? "*" : "", w, mod, conv); r = skip ? fscanf(f, spec, &used) : fscanf(f, spec, out, &used); if (skip && r == 0 && used) r = 2;
    }
    if (r == EOF) return done ? done : -1;
    if (r < 1) return done;
    total += used; if (!skip) done++;
  }
  return done;
}
static i32 scan_text(const char *t, size_t n, const char *s, const char *a, int wide_s, int secure) {
  size_t len = strnlen(t, n); FILE *f = need(len ? fmemopen((void *)t, len, "r") : fopen("/dev/null", "r")); i32 r = scan(f, s, a, wide_s, secure); fclose(f); return r;
}
static i32 WIN __stdio_common_vfscanf_(i64 o, File *f, const char *s, void *l, char *a) { return scan(in(f), s, a, 0, o & 1); }
static i32 WIN __stdio_common_vsscanf_(i64 o, const char *t, u64 n, const char *s, void *l, char *a) { return scan_text(t, n, s, a, 0, o & 1); }
static i32 WIN __stdio_common_vfwscanf_(i64 o, File *f, const u16 *s, void *l, char *a) { char *x = dup8(s); i32 r = scan(in(f), x, a, (o & 2) != 0, o & 1); free(x); return r; }
static i32 WIN __stdio_common_vswscanf_(i64 o, const u16 *t, u64 n, const u16 *s, void *l, char *a) { char *x = dup8(s), *y = dup8(t); i32 r = scan_text(y, SIZE_MAX, x, a, (o & 2) != 0, o & 1); free(x); free(y); return r; }
static i32 WIN vscanf_(const char *s, char *a) { return scan(in(files), s, a, 0, 0); } static i32 WIN scanf_(const char *s, ...) VARARGS(s, vscanf_(s, a))
static i32 WIN vfscanf_(File *f, const char *s, char *a) { return scan(in(f), s, a, 0, 0); } static i32 WIN fscanf_(File *f, const char *s, ...) VARARGS(s, vfscanf_(f, s, a))
static i32 WIN vsscanf_(const char *t, const char *s, char *a) { return scan_text(t, SIZE_MAX, s, a, 0, 0); } static i32 WIN sscanf_(const char *t, const char *s, ...) VARARGS(s, vsscanf_(t, s, a))
static i32 WIN vswscanf_(const u16 *t, const u16 *s, char *a) { return __stdio_common_vswscanf_(0, t, SIZE_MAX, s, NULL, a); } static i32 WIN swscanf_(const u16 *t, const u16 *s, ...) VARARGS(s, vswscanf_(t, s, a))

// ---------- keyboard ----------
static int key(int wait) { // -1 when nothing is waiting
  fflush(stdout); struct termios old, t; int tty = !tcgetattr(0, &old), n = 0; if (tty) { t = old; t.c_lflag &= ~(tcflag_t)(ICANON | ECHO); tcsetattr(0, TCSANOW, &t); }
  u8 c; int r = -1; if (wait) { if (read(0, &c, 1) == 1) r = c == '\n' ? '\r' : c == 127 ? 8 : c; } else if (!ioctl(0, FIONREAD, &n) && n) r = 0;
  if (tty) tcsetattr(0, TCSANOW, &old);
  return r;
}
static i32 WIN _getch_(void) { return key(1); } static i32 WIN _kbhit_(void) { return key(0) >= 0; } static i32 WIN _getche_(void) { i32 c = key(1); putchar(c == '\r' ? '\n' : c); fflush(stdout); return c; } static i32 WIN _putch_(i32 c) { putchar(c); fflush(stdout); return c; }
static i32 WIN system_(const char *c) { // there is no cmd.exe, but these two are in many small programs
  flush_all(); if (!c) return 0; char *t = need(strdup(c)), *s = t + strspn(t, " "); s[strcspn(s, " >")] = 0; i32 r = 0;
  if (!strcasecmp(s, "pause")) { printf("Press any key to continue . . . "); key(1); puts(""); } else if (!strcasecmp(s, "cls")) { if (isatty(1)) printf("\033[H\033[2J"); } else if (!strcasecmp(s, "color") || !strcasecmp(s, "title") || !strcasecmp(s, "chcp") || !strcasecmp(s, "mode")) {}
  else { i64 e = run_program(NULL, c, 1); if (e < 0) { fprintf(stderr, "WinRun: '%s' is not a Windows program, and command prompt commands are not supported\n", s); r = 1; } else r = (i32)e; }
  fflush(stdout); free(t); return r;
}
static i32 WIN _wsystem_(const u16 *c) { char *s = c ? dup8(c) : NULL; i32 r = system_(s); free(s); return r; }
static i64 spawn_args(i32 mode, const char *path, char *const *argv) { // Windows joins the arguments with spaces and adds no quotes
  int n = 0; while (argv[n]) n++; char *cmd = join(n, (char **)argv, 0); flush_all(); i64 r = run_program(path, cmd, mode != 1); free(cmd); if (r < 0) self->crt_errno = 2; else if (mode == 2) finish((u32)r); return r;
}
static i64 WIN _spawnv_(i32 mode, const char *p, char *const *v) { return spawn_args(mode, p, v); } static i64 WIN _execv_(const char *p, char *const *v) { return spawn_args(2, p, v); }

// ---------- memory ----------
static void *got(void *p) { if (!p) self->crt_errno = 12; return p; }
static void *WIN malloc_(u64 n) { return got(mem_alloc(n, 0)); } static void *WIN calloc_(u64 a, u64 b) { u64 n; return got(__builtin_mul_overflow(a, b, &n) ? NULL : mem_alloc(n, 1)); }
static void WIN free_(void *p) { mem_free(p); } static u64 WIN _msize_(void *p) { return p ? mem_size(p) : ~0ull; }
static void *WIN realloc_(void *p, u64 n) { if (p && !n) { mem_free(p); return NULL; } return got(mem_resize(p, n, 0)); }
static void *WIN _recalloc_(void *p, u64 a, u64 b) { u64 n; if (__builtin_mul_overflow(a, b, &n)) return got(NULL); if (p && !n) { mem_free(p); return NULL; } return got(mem_resize(p, n, 1)); }
static void *WIN _aligned_malloc_(u64 n, u64 al) { void *p; if (is32) return al > 16 ? got(NULL) : low_alloc(n, 0); return posix_memalign(&p, al < 16 ? 16 : al, n ? n : 1) ? NULL : p; }
static void *WIN _aligned_realloc_(void *p, u64 n, u64 al) { if (p && !n) { mem_free(p); return NULL; } void *q = _aligned_malloc_(n, al); if (p && q) { u64 old = is32 ? mem_size(p) : malloc_size(p); memcpy(q, p, old < n ? old : n); mem_free(p); } return q; }
static void *WIN memcpy_(void *d, const void *s, u64 n) { return memmove(d, s, n); } static void *WIN memset_(void *d, i32 c, u64 n) { return memset(d, c, n); } static i32 WIN memcmp_(const void *a, const void *b, u64 n) { return memcmp(a, b, n); }
static const void *WIN memchr_(const void *a, i32 c, u64 n) { return memchr(a, c, n); } static i32 WIN memcpy_s_(void *d, u64 cap, const void *s, u64 n) { if (!n) return 0; if (!d || !s || n > cap) { if (d) memset(d, 0, cap); return d && s ? ERANGE_W : EINVAL_W; } memmove(d, s, n); return 0; }

// ---------- strings ----------
#define S static
#define CS const char *
#define WS const u16 *
S u64 WIN strlen_(CS s) { return strlen(s); } S u64 WIN strnlen_(CS s, u64 n) { return strnlen(s, n); } S char *WIN strcpy_(char *d, CS s) { return strcpy(d, s); } S char *WIN strncpy_(char *d, CS s, u64 n) { return strncpy(d, s, n); }
S char *WIN strcat_(char *d, CS s) { return strcat(d, s); } S char *WIN strncat_(char *d, CS s, u64 n) { return strncat(d, s, n); } S i32 WIN strcmp_(CS a, CS b) { return strcmp(a, b); } S i32 WIN strncmp_(CS a, CS b, u64 n) { return strncmp(a, b, n); }
S CS WIN strchr_(CS s, i32 c) { return strchr(s, c); } S CS WIN strrchr_(CS s, i32 c) { return strrchr(s, c); } S CS WIN strstr_(CS a, CS b) { return strstr(a, b); } S u64 WIN strspn_(CS a, CS b) { return strspn(a, b); } S u64 WIN strcspn_(CS a, CS b) { return strcspn(a, b); } S CS WIN strpbrk_(CS a, CS b) { return strpbrk(a, b); }
S i32 WIN _stricmp_(CS a, CS b) { return strcasecmp(a, b); } S i32 WIN _strnicmp_(CS a, CS b, u64 n) { return strncasecmp(a, b, n); } S char *WIN _strdup_(CS s) { char *d = s ? mem_alloc(strlen(s) + 1, 0) : NULL; return d ? strcpy(d, s) : NULL; } S u64 WIN strxfrm_(char *d, CS s, u64 n) { return strlcpy(d, s, n); }
S i32 WIN tolower_(i32 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; } S i32 WIN toupper_(i32 c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
S char *WIN _strlwr_(char *s) { for (char *c = s; *c; c++) *c = (char)tolower_(*c); return s; } S char *WIN _strupr_(char *s) { for (char *c = s; *c; c++) *c = (char)toupper_(*c); return s; } S char *WIN _strrev_(char *s) { for (char *a = s, *b = s + strlen(s); a < b;) { char t = *a; *a++ = *--b; *b = t; } return s; }
S char *WIN strtok_s_(char *s, CS d, char **p) { return strtok_r(s, d, p); } S char *WIN strtok_(char *s, CS d) { return strtok_r(s, d, &self->token); }
S i32 WIN strncpy_s_(char *d, u64 cap, CS s, u64 n) { if (!d || !cap) return EINVAL_W; if (!s) { *d = 0; return EINVAL_W; } u64 k = strnlen(s, n == ALL ? cap : n); if (k >= cap) { if (n != ALL) { *d = 0; return ERANGE_W; } memcpy(d, s, cap - 1); d[cap - 1] = 0; return 80; } memcpy(d, s, k); d[k] = 0; return 0; }
S i32 WIN strcpy_s_(char *d, u64 cap, CS s) { return strncpy_s_(d, cap, s, INT64_MAX); } S i32 WIN strncat_s_(char *d, u64 cap, CS s, u64 n) { if (!d || !cap) return EINVAL_W; u64 k = strnlen(d, cap); if (k == cap) { *d = 0; return EINVAL_W; } i32 r = strncpy_s_(d + k, cap - k, s, n); if (r && r != 80) *d = 0; return r; } S i32 WIN strcat_s_(char *d, u64 cap, CS s) { return strncat_s_(d, cap, s, INT64_MAX); }
S i32 WIN strerror_s_(char *b, u64 n, i32 e) { return strncpy_s_(b, n, error_text(e), ~0ull); }
// In the "C" language setting only ASCII characters belong to a class.
#define CT(name) S i32 WIN name##_(i32 c) { return c >= 0 && c < 128 && name(c); } S i32 WIN w##name(u16 c) { return isw##name##_of(c); }
#define iswisalpha_of(c) iswalpha(c)
#define iswisdigit_of(c) ((c) >= '0' && (c) <= '9')
#define iswisalnum_of(c) iswalnum(c)
#define iswisspace_of(c) iswspace(c)
#define iswisupper_of(c) iswupper(c)
#define iswislower_of(c) iswlower(c)
#define iswispunct_of(c) iswpunct(c)
#define iswisprint_of(c) iswprint(c)
#define iswisgraph_of(c) iswgraph(c)
#define iswiscntrl_of(c) iswcntrl(c)
#define iswisxdigit_of(c) ((c) < 128 && iswxdigit(c))
CT(isalpha) CT(isdigit) CT(isalnum) CT(isspace) CT(isupper) CT(islower) CT(ispunct) CT(isprint) CT(isgraph) CT(iscntrl) CT(isxdigit)
S u16 WIN towlower_(u16 c) { return (u16)towlower(c); } S u16 WIN towupper_(u16 c) { return (u16)towupper(c); }

S u64 WIN wcslen_(WS s) { return wlen(s); } S u64 WIN wcsnlen_(WS s, u64 n) { u64 k = 0; while (k < n && s[k]) k++; return k; } S u16 *WIN wcscpy_(u16 *d, WS s) { return memmove(d, s, (wlen(s) + 1) * 2); }
S u16 *WIN wcsncpy_(u16 *d, WS s, u64 n) { u64 k = wcsnlen_(s, n); memmove(d, s, k * 2); memset(d + k, 0, (n - k) * 2); return d; } S u16 *WIN wcscat_(u16 *d, WS s) { wcscpy_(d + wlen(d), s); return d; }
S u16 *WIN wcsncat_(u16 *d, WS s, u64 n) { u64 k = wcsnlen_(s, n); u16 *e = d + wlen(d); memcpy(e, s, k * 2); e[k] = 0; return d; }
S i32 wcompare(WS a, WS b, u64 n, int fold) { for (; n; n--, a++, b++) { u32 x = fold ? towlower(*a) : *a, y = fold ? towlower(*b) : *b; if (x != y) return x < y ? -1 : 1; if (!x) break; } return 0; }
S i32 WIN wcscmp_(WS a, WS b) { return wcompare(a, b, ~0ull, 0); } S i32 WIN wcsncmp_(WS a, WS b, u64 n) { return wcompare(a, b, n, 0); } S i32 WIN _wcsicmp_(WS a, WS b) { return wcompare(a, b, ~0ull, 1); } S i32 WIN _wcsnicmp_(WS a, WS b, u64 n) { return wcompare(a, b, n, 1); }
S WS WIN wcschr_(WS s, u16 c) { for (;; s++) { if (*s == c) return s; if (!*s) return NULL; } } S WS WIN wcsrchr_(WS s, u16 c) { WS r = NULL; for (;; s++) { if (*s == c) r = s; if (!*s) return r; } }
S WS WIN wcsstr_(WS s, WS t) { u64 n = wlen(t); for (;; s++) { if (!wcompare(s, t, n, 0)) return s; if (!*s) return NULL; } } S u64 WIN wcsspn_(WS s, WS t) { u64 n = 0; while (s[n] && wcschr_(t, s[n])) n++; return n; } S u64 WIN wcscspn_(WS s, WS t) { u64 n = 0; while (s[n] && !wcschr_(t, s[n])) n++; return n; }
S WS WIN wcspbrk_(WS s, WS t) { s += wcscspn_(s, t); return *s ? s : NULL; } S u16 *WIN _wcsdup_(WS s) { u16 *d = s ? mem_alloc((wlen(s) + 1) * 2, 0) : NULL; return d ? wcscpy_(d, s) : NULL; }
S u16 *WIN wcstok_s_(u16 *s, WS d, u16 **p) { if (!s) s = *p; if (!s) return NULL; s += wcsspn_(s, d); if (!*s) { *p = NULL; return NULL; } u16 *e = s + wcscspn_(s, d); if (*e) *e++ = 0; else e = NULL; *p = e; return s; } S u16 *WIN wcstok_(u16 *s, WS d, u16 **p) { return wcstok_s_(s, d, p ? p : &self->wtoken); }
S i32 WIN wcsncpy_s_(u16 *d, u64 cap, WS s, u64 n) { if (!d || !cap) return EINVAL_W; if (!s) { *d = 0; return EINVAL_W; } u64 k = wcsnlen_(s, n == ALL ? cap : n); if (k >= cap) { if (n != ALL) { *d = 0; return ERANGE_W; } memcpy(d, s, (cap - 1) * 2); d[cap - 1] = 0; return 80; } memcpy(d, s, k * 2); d[k] = 0; return 0; }
S i32 WIN wcscpy_s_(u16 *d, u64 cap, WS s) { return wcsncpy_s_(d, cap, s, INT64_MAX); } S i32 WIN wcscat_s_(u16 *d, u64 cap, WS s) { if (!d || !cap) return EINVAL_W; u64 k = wcsnlen_(d, cap); if (k == cap) { *d = 0; return EINVAL_W; } i32 r = wcscpy_s_(d + k, cap - k, s); if (r) *d = 0; return r; }
S u16 *WIN _wcslwr_(u16 *s) { for (u16 *c = s; *c; c++) *c = (u16)towlower(*c); return s; } S u16 *WIN _wcsupr_(u16 *s) { for (u16 *c = s; *c; c++) *c = (u16)towupper(*c); return s; }
S u16 *WIN wmemcpy_(u16 *d, WS s, u64 n) { return memmove(d, s, n * 2); } S u16 *WIN wmemset_(u16 *d, u16 c, u64 n) { for (u64 i = 0; i < n; i++) d[i] = c; return d; }

// ---------- text conversion ----------
S i32 WIN strtol_(CS s, char **e, i32 b) { i64 v = TRY(strtoll(s, e, b)); if (v > INT_MAX || v < INT_MIN) { self->crt_errno = ERANGE_W; return v > 0 ? INT_MAX : INT_MIN; } return (i32)v; }
S u32 WIN strtoul_(CS s, char **e, i32 b) { errno = 0; u64 v = strtoull(s, e, b); int neg = s[strspn(s, " \t\n\v\f\r")] == '-'; if (errno || (neg ? 0 - v : v) > UINT_MAX) { self->crt_errno = ERANGE_W; return UINT_MAX; } return (u32)v; }
S i64 WIN strtoll_(CS s, char **e, i32 b) { return TRY(strtoll(s, e, b)); } S u64 WIN strtoull_(CS s, char **e, i32 b) { return TRY(strtoull(s, e, b)); } S double WIN strtod_(CS s, char **e) { return TRY(strtod(s, e)); } S float WIN strtof_(CS s, char **e) { return TRY(strtof(s, e)); }
S i32 WIN atoi_(CS s) { return strtol_(s, NULL, 10); } S i64 WIN atoll_(CS s) { return strtoll(s, NULL, 10); } S double WIN atof_(CS s) { return strtod(s, NULL); }
// Numbers are plain ASCII, so the position in the 8-bit copy is also the position in the wide text.
#define WNUM(name, type, call) S type WIN name##_(WS s, u16 **e, i32 b) { u64 n = 0; while (s[n] && s[n] < 128) n++; char *t = need(malloc(n + 1)), *end = t; to8(s, n, t, n); t[n] = 0; type v = call; if (e) *e = (u16 *)s + (end - t); free(t); return v; }
WNUM(wcstol, i32, strtol_(t, &end, b)) WNUM(wcstoul, u32, strtoul_(t, &end, b)) WNUM(wcstoll, i64, strtoll_(t, &end, b)) WNUM(wcstoull, u64, strtoull_(t, &end, b)) WNUM(wcstod, double, strtod_(t, &end)) S i32 WIN _wtoi_(WS s) { return wcstol_(s, NULL, 10); } S double WIN _wtof_(WS s) { return wcstod_(s, NULL, 0); }
S char *digits(char *o, u64 v, int neg, i32 base) { char t[70], *p = t + 69; *p = 0; do *--p = "0123456789abcdefghijklmnopqrstuvwxyz"[v % (u32)base]; while (v /= (u32)base); if (neg) *--p = '-'; return strcpy(o, p); }
S char *WIN _itoa_(i32 v, char *o, i32 b) { return digits(o, b == 10 && v < 0 ? 0 - (u64)(i64)v : (u32)v, b == 10 && v < 0, b); } S char *WIN _ultoa_(u32 v, char *o, i32 b) { return digits(o, v, 0, b); } S char *WIN _i64toa_(i64 v, char *o, i32 b) { return digits(o, b == 10 && v < 0 ? 0 - (u64)v : (u64)v, b == 10 && v < 0, b); } S char *WIN _ui64toa_(i64 v, char *o, i32 b) { return digits(o, v, 0, b); }
S i32 fits(char *o, u64 cap, const char *t) { return strncpy_s_(o, cap, t, INT64_MAX); } S i32 WIN _itoa_s_(i32 v, char *o, u64 n, i32 b) { char t[70]; return fits(o, n, _itoa_(v, t, b)); } S i32 WIN _i64toa_s_(i64 v, char *o, u64 n, i32 b) { char t[70]; return fits(o, n, _i64toa_(v, t, b)); } S i32 WIN _ultoa_s_(u32 v, char *o, u64 n, i32 b) { char t[70]; return fits(o, n, _ultoa_(v, t, b)); } S i32 WIN _ui64toa_s_(i64 v, char *o, u64 n, i32 b) { char t[70]; return fits(o, n, _ui64toa_(v, t, b)); }
S u16 *WIN _itow_(i32 v, u16 *o, i32 b) { char t[70]; _itoa_(v, t, b); to16(t, strlen(t) + 1, o, 70); return o; }
S i32 WIN mbtowc_(u16 *o, CS s, u64 n) { if (!s) return 0; if (!n) return -1; if (o) *o = (u8)*s; return *s != 0; } S i32 WIN wctomb_(char *o, u16 c) { if (!o) return 0; if (c > 255) { self->crt_errno = 42; return -1; } *o = (char)c; return 1; }
S u64 WIN mbrtowc_(u16 *o, CS s, u64 n, void *st) { if (!s) return 0; if (!n) return (u64)-2; if (o) *o = (u8)*s; return *s != 0; } S u64 WIN wcrtomb_(char *o, u16 c, void *st) { if (!o) return 1; i32 r = wctomb_(o, c); return (u64)(i64)r; }
S u64 WIN mbstowcs_(u16 *o, CS s, u64 n) { u64 m = to16(s, strlen(s) + 1, o, o ? n : 0) - 1; return !o || m < n ? m : n; } S u64 WIN wcstombs_(char *o, WS s, u64 n) { u64 m = to8(s, wlen(s) + 1, o, o ? n : 0) - 1; return !o || m < n ? m : n; }
S i32 WIN mbstowcs_s_(u64 *r, u16 *o, u64 cap, CS s, u64 n) { u64 m = to16(s, strlen(s) + 1, NULL, 0); if (r) *r = m; if (!o) return 0; if (m > cap && n != ALL) { if (cap) *o = 0; return ERANGE_W; } to16(s, strlen(s) + 1, o, cap); if (m > cap && cap) { o[cap - 1] = 0; if (r) *r = cap; return 80; } return 0; }
S i32 WIN wcstombs_s_(u64 *r, char *o, u64 cap, WS s, u64 n) { u64 m = to8(s, wlen(s) + 1, NULL, 0); if (r) *r = m; if (!o) return 0; if (m > cap && n != ALL) { if (cap) *o = 0; return ERANGE_W; } to8(s, wlen(s) + 1, o, cap); if (m > cap && cap) { o[cap - 1] = 0; if (r) *r = cap; return 80; } return 0; }
S u16 WIN btowc_(i32 c) { return c < 0 || c > 255 ? 0xFFFF : (u16)c; }

// ---------- random numbers, bits ---------- (sorting is in seh.c)
static _Thread_local u32 seed = 1; S void WIN srand_(u32 s) { seed = s; } S i32 WIN rand_(void) { seed = seed * 214013 + 2531011; return seed >> 16 & 0x7FFF; } S i32 WIN rand_s_(u32 *o) { *o = arc4random(); return 0; }
S i32 WIN abs_(i32 v) { return v < 0 ? (i32)(0u - (u32)v) : v; } S i64 WIN llabs_(i64 v) { return v < 0 ? (i64)(0ull - (u64)v) : v; } S u32 WIN _rotl_(u32 v, i32 n) { n &= 31; return v << n | v >> (-n & 31); } S u32 WIN _rotr_(u32 v, i32 n) { n &= 31; return v >> n | v << (-n & 31); } S u64 WIN div_(i32 a, i32 b) { return (u32)(a / b) | (u64)(u32)(a % b) << 32; }
S u16 WIN _byteswap_ushort_(u16 v) { return __builtin_bswap16(v); } S u32 WIN _byteswap_ulong_(u32 v) { return __builtin_bswap32(v); } S u64 WIN _byteswap_uint64_(i64 v) { return __builtin_bswap64(v); }

// ---------- time ----------
typedef struct { i32 v[9]; } Tm; // the same nine numbers as on macOS, without the extra fields
static struct tm mac_tm(const Tm *t) { struct tm r = {0}; memcpy(&r, t, 36); return r; }
S i64 WIN _time64_(i64 *o) { i64 t = time(NULL); if (o) *o = t; return t; } S i32 WIN _time32_(i32 *o) { i32 t = (i32)time(NULL); if (o) *o = t; return t; }
S i32 WIN _localtime64_s_(Tm *o, const i64 *t) { struct tm m; time_t s = *t; if (s < 0 || !localtime_r(&s, &m)) { memset(o, -1, 36); return EINVAL_W; } memcpy(o, &m, 36); return 0; } S i32 WIN _gmtime64_s_(Tm *o, const i64 *t) { struct tm m; time_t s = *t; if (s < 0 || !gmtime_r(&s, &m)) { memset(o, -1, 36); return EINVAL_W; } memcpy(o, &m, 36); return 0; }
S Tm *WIN _localtime64_(const i64 *t) { return _localtime64_s_((Tm *)self->tm, t) ? NULL : (Tm *)self->tm; } S Tm *WIN _gmtime64_(const i64 *t) { return _gmtime64_s_((Tm *)self->tm, t) ? NULL : (Tm *)self->tm; }
S i64 WIN _mktime64_(Tm *t) { struct tm m = mac_tm(t); i64 r = mktime(&m); memcpy(t, &m, 36); return r; } S i64 WIN _mkgmtime64_(Tm *t) { struct tm m = mac_tm(t); i64 r = timegm(&m); memcpy(t, &m, 36); return r; }
S u64 WIN strftime_(char *b, u64 n, CS f, const Tm *t) {
  struct tm m = mac_tm(t), l = m; l.tm_isdst = m.tm_isdst; mktime(&l); m.tm_gmtoff = l.tm_gmtoff; m.tm_zone = l.tm_zone; char *g = need(malloc(strlen(f) * 2 + 1)), *o = g; for (; *f; f++) { if (*f == '%' && f[1] == '#') { *o++ = '%'; f++; continue; } *o++ = *f; if (*f == '%' && f[1]) *o++ = *++f; } *o = 0; // %#d and similar mean "no leading zero": the zero stays
  u64 r = strftime(b, n, g, &m); free(g); return r;
}
S u64 WIN wcsftime_(u16 *b, u64 n, WS f, const Tm *t) { char *g = dup8(f), x[1024]; u64 k = strftime_(x, sizeof x, g, t); free(g); u64 m = to16(x, k, NULL, 0); if (!k || m >= n) return 0; to16(x, k, b, n); b[m] = 0; return m; }
S i32 WIN asctime_s_(char *b, u64 n, const Tm *t) { struct tm m = mac_tm(t); char x[64]; asctime_r(&m, x); return strcpy_s_(b, n, x); } S char *WIN asctime_(const Tm *t) { asctime_s_(self->text, 64, t); return self->text; } S char *WIN _ctime64_(const i64 *t) { Tm *m = _localtime64_(t); return m ? asctime_(m) : NULL; } S i32 WIN _ctime64_s_(char *b, u64 n, const i64 *t) { Tm m; i32 r = _localtime64_s_(&m, t); return r ? r : asctime_s_(b, n, &m); }
// 32-bit programs keep times in 4 bytes.
S Tm *WIN _localtime32_(const i32 *t) { i64 v = *t; return _localtime64_(&v); } S Tm *WIN _gmtime32_(const i32 *t) { i64 v = *t; return _gmtime64_(&v); } S i32 WIN _mktime32_(Tm *t) { return (i32)_mktime64_(t); } S double WIN _difftime32_(i32 a, i32 b) { return (double)a - b; } S char *WIN _ctime32_(const i32 *t) { i64 v = *t; return _ctime64_(&v); }
S i32 WIN _localtime32_s_(Tm *o, const i32 *t) { i64 v = t ? *t : -1; return _localtime64_s_(o, &v); } S i32 WIN _gmtime32_s_(Tm *o, const i32 *t) { i64 v = t ? *t : -1; return _gmtime64_s_(o, &v); }
static u64 started; S i32 WIN clock_(void) { return (i32)((clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / 1000000); } S double WIN _difftime64_(i64 a, i64 b) { return (double)(a - b); }
S u64 WIN _timespec64_get_(i64 *o, i32 base) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); o[0] = t.tv_sec; o[1] = t.tv_nsec; return (u64)base; } S i32 WIN _get_timezone_(i32 *o) { tzset(); *o = (i32)timezone; return 0; } S i32 WIN _get_daylight_(i32 *o) { tzset(); *o = daylight; return 0; } S void WIN _tzset_(void) { tzset(); }
S void WIN _ftime64_(u8 *o) { struct timespec t; struct tm m; clock_gettime(CLOCK_REALTIME, &t); localtime_r(&t.tv_sec, &m); memset(o, 0, 16); *(i64 *)o = t.tv_sec; *(u16 *)(o + 8) = (u16)(t.tv_nsec / 1000000); *(i16 *)(o + 10) = (i16)((m.tm_isdst > 0 ? 60 : 0) - m.tm_gmtoff / 60); *(i16 *)(o + 12) = (i16)(m.tm_isdst > 0); }

// ---------- math ----------
#define M1(n) S double WIN n##_(double a) { return n(a); } S float WIN n##f_(float a) { return n##f(a); }
#define M2(n) S double WIN n##_(double a, double b) { return n(a, b); } S float WIN n##f_(float a, float b) { return n##f(a, b); }
M1(sin) M1(cos) M1(tan) M1(asin) M1(acos) M1(atan) M1(sinh) M1(cosh) M1(tanh) M1(exp) M1(log) M1(log10) M1(log2) M1(sqrt) M1(floor) M1(ceil) M1(fabs) M1(cbrt) M1(exp2) M1(expm1) M1(log1p) M1(asinh) M1(acosh) M1(atanh) M1(erf) M1(erfc) M1(tgamma) M1(lgamma) M1(round) M1(trunc) M1(rint) M1(nearbyint) M1(logb)
M2(pow) M2(fmod) M2(atan2) M2(hypot) M2(fmin) M2(fmax) M2(fdim) M2(copysign) M2(remainder) M2(nextafter)
S double WIN frexp_(double a, i32 *e) { return frexp(a, e); } S float WIN frexpf_(float a, i32 *e) { return frexpf(a, e); } S double WIN ldexp_(double a, i32 e) { return ldexp(a, e); } S float WIN ldexpf_(float a, i32 e) { return ldexpf(a, e); } S double WIN modf_(double a, double *i) { return modf(a, i); } S float WIN modff_(float a, float *i) { return modff(a, i); }
S i32 WIN lround_(double a) { return (i32)lround(a); } S i32 WIN lroundf_(float a) { return (i32)lroundf(a); } S i64 WIN llround_(double a) { return llround(a); } S i32 WIN lrint_(double a) { return (i32)lrint(a); } S i64 WIN llrint_(double a) { return llrint(a); } S double WIN fma_(double a, double b, double c) { return fma(a, b, c); } S i32 WIN ilogb_(double a) { return ilogb(a); }
S i32 WIN _isnan_(double a) { return isnan(a); } S i32 WIN _finite_(double a) { return isfinite(a); } S i16 fclass(int c) { return c == FP_NAN ? 2 : c == FP_INFINITE ? 1 : c == FP_ZERO ? 0 : c == FP_SUBNORMAL ? -2 : -1; } S i16 WIN _dclass_(double a) { return fclass(fpclassify(a)); } S i16 WIN _fdclass_(float a) { return fclass(fpclassify(a)); } S i16 WIN _dtest_(double *a) { return fclass(fpclassify(*a)); } S i16 WIN _fdtest_(float *a) { return fclass(fpclassify(*a)); } S i32 WIN _dsign_(double a) { return signbit(a) ? 0x8000 : 0; } S i32 WIN _fdsign_(float a) { return signbit(a) ? 0x8000 : 0; }
S u32 WIN _controlfp_(u32 v, u32 m) { return 0x9001F; } S i32 WIN _controlfp_s_(u32 *o, u32 v, u32 m) { if (o) *o = 0x9001F; return 0; } // the normal setting, which programs may read but not change

// ---------- language settings: only "C" ----------
static struct { char *s[10]; char n[14]; u16 *w[10]; } conv; static u16 class_table[257]; static const u16 *class_ptr = class_table + 1;
S void *WIN localeconv_(void) { static u32 small[24]; if (!is32) return &conv; for (int i = 0; i < 10; i++) { small[i] = (u32)(u64)conv.s[i]; small[14 + i] = (u32)(u64)conv.w[i]; } memcpy(small + 10, conv.n, 14); return small; } S char *WIN setlocale_(i32 cat, CS s) { return !s || !*s || !strcmp(s, "C") || strcasestr(s, "utf") || !strncasecmp(s, "en", 2) || !strcmp(s, ".1252") || !strcmp(s, ".ACP") ? "C" : NULL; } S u16 *WIN _wsetlocale_(i32 c, WS s) { static u16 t[] = {'C', 0}; char *a = s ? dup8(s) : NULL; char *r = setlocale_(c, a); free(a); return r ? t : NULL; }
S const u16 *WIN __pctype_func_(void) { return class_ptr; } S u32 WIN ___lc_codepage_func_(void) { return 0; } S i32 WIN _isctype_(i32 c, i32 m) { return c >= -1 && c < 256 ? class_ptr[c] & m : 0; }

// ---------- threads ----------
typedef u32 WIN (*ThreadFn)(void *);
S H WIN _beginthreadex_(void *sa, u32 stack, ThreadFn f, void *p, u32 fl, u32 *id) { return start_thread((void *)f, p, stack, fl, id); } S H WIN _beginthread_(void *f, u32 stack, void *p) { return start_thread(f, p, stack, 0, NULL); } S void WIN _endthreadex_(u32 c) { end_thread(c); } S void WIN _endthread_(void) { end_thread(0); }
static pthread_mutex_t crt_locks[64]; S void WIN _lock_(i32 n) { pthread_mutex_lock(&crt_locks[n & 63]); } S void WIN _unlock_(i32 n) { pthread_mutex_unlock(&crt_locks[n & 63]); }

// ---------- setjmp ----------
// Saves what a Windows function must keep: rbx rsp rbp rsi rdi r12-r15, the return address and xmm6-xmm15.
__attribute__((naked)) static void WIN crt_setjmp(void) {
  __asm__("movq %rdx,(%rcx)\n movq %rbx,8(%rcx)\n leaq 8(%rsp),%rax\n movq %rax,16(%rcx)\n movq %rbp,24(%rcx)\n movq %rsi,32(%rcx)\n movq %rdi,40(%rcx)\n movq %r12,48(%rcx)\n movq %r13,56(%rcx)\n movq %r14,64(%rcx)\n movq %r15,72(%rcx)\n movq (%rsp),%rax\n movq %rax,80(%rcx)\n stmxcsr 88(%rcx)\n fnstcw 92(%rcx)\n"
          "movups %xmm6,96(%rcx)\n movups %xmm7,112(%rcx)\n movups %xmm8,128(%rcx)\n movups %xmm9,144(%rcx)\n movups %xmm10,160(%rcx)\n movups %xmm11,176(%rcx)\n movups %xmm12,192(%rcx)\n movups %xmm13,208(%rcx)\n movups %xmm14,224(%rcx)\n movups %xmm15,240(%rcx)\n xorl %eax,%eax\n ret");
}
// shortcut: __finally blocks between longjmp and setjmp are skipped
__attribute__((naked)) static void WIN crt_longjmp(void) {
  __asm__("movl %edx,%eax\n testl %eax,%eax\n jnz 1f\n incl %eax\n1: movq 8(%rcx),%rbx\n movq 16(%rcx),%rsp\n movq 24(%rcx),%rbp\n movq 32(%rcx),%rsi\n movq 40(%rcx),%rdi\n movq 48(%rcx),%r12\n movq 56(%rcx),%r13\n movq 64(%rcx),%r14\n movq 72(%rcx),%r15\n ldmxcsr 88(%rcx)\n fldcw 92(%rcx)\n"
          "movups 96(%rcx),%xmm6\n movups 112(%rcx),%xmm7\n movups 128(%rcx),%xmm8\n movups 144(%rcx),%xmm9\n movups 160(%rcx),%xmm10\n movups 176(%rcx),%xmm11\n movups 192(%rcx),%xmm12\n movups 208(%rcx),%xmm13\n movups 224(%rcx),%xmm14\n movups 240(%rcx),%xmm15\n jmpq *80(%rcx)");
}

void crt_init(void) {
  acmdln = cmdline_a; wcmdln = cmdline_w; argc_ = split(cmdline_a, &argv_); wargv_ = for_program16(argv_, argc_); argv_ = for_program(argv_, argc_); refresh_env(); started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
  files[0] = (File){.f = text_stream(0, 0), .fd = 0, .text = 1}; files[1] = (File){.f = stdout, .fd = 1, .text = 1}; files[2] = (File){.f = stderr, .fd = 2, .text = 1}; for (int i = 0; i < 1024; i++) fds[i].text = 1;
  if (isatty(1)) setvbuf(stdout, NULL, _IONBF, 0); // Windows shows "Name: " at once, even without a new line
  static char empty[] = "", dot[] = "."; static u16 wempty[] = {0}, wdot[] = {'.', 0}; for (int i = 0; i < 10; i++) { conv.s[i] = i ? empty : dot; conv.w[i] = i > 7 ? NULL : wempty; } memset(conv.n, 127, sizeof conv.n); conv.w[0] = wdot;
  for (int c = 0; c < 128; c++) class_table[c + 1] = (u16)((isupper(c) ? 1 : 0) | (islower(c) ? 2 : 0) | (isdigit(c) ? 4 : 0) | (isspace(c) ? 8 : 0) | (ispunct(c) ? 16 : 0) | (iscntrl(c) ? 32 : 0) | (c == ' ' ? 64 : 0) | (isxdigit(c) ? 128 : 0) | (isalpha(c) ? 256 : 0));
  pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); for (int i = 0; i < 64; i++) pthread_mutex_init(&crt_locks[i], &a);
}

// In 32-bit programs a FILE takes 32 bytes, so stdout and stderr must also be found 32 and 64 bytes after stdin. That space is unused.
void crt_files32(void) { memcpy((u8 *)files + 32, files + 1, 16); memcpy((u8 *)files + 64, files + 2, 16); }

static i32 WIN __lconv_init_(void) { return 0; }
static void *WIN _popen_(const char *command, const char *mode) { return NULL; } // there is no cmd.exe to run it
static void *WIN _wpopen_(const u16 *command, const u16 *mode) { return NULL; }
static i32 WIN _pclose_(void *f) { return -1; }
static void WIN _sleep_(u32 ms) { usleep(ms >= 4000000 ? 4000000000u : ms * 1000); }

static i32 WIN __fpe_flt_rounds_(void) { return 1; } // to the nearest
static i32 WIN _wputenv_s_(const u16 *k, const u16 *v) { char *a = dup8(k), *b = dup8(v); i32 r = _putenv_s_(a, b); free(a); free(b); return r; }
static i32 WIN _wputenv_(const u16 *s) { char *a = dup8(s); i32 r = _putenv_(a); free(a); return r; }
static i32 *WIN __sys_nerr_(void) { static i32 n = 43; return &n; }
static char **WIN __sys_errlist_(void) { static char *list[43]; static u64 room[43]; if (!list[0]) for (int i = 0; i < 43; i++) { list[i] = (char *)error_text(i); putp(room, i, (u64)list[i]); } return (char **)room; }
static i32 *WIN __timezone_(void) { static i32 v; tzset(); v = (i32)timezone; return &v; }
static i32 *WIN __daylight_(void) { static i32 v; tzset(); v = daylight; return &v; }
static char **WIN __tzname_(void) { static u64 both[2]; static char text[2][16]; tzset(); for (int i = 0; i < 2; i++) { strlcpy(text[i], tzname[i], 16); putp(both, i, (u64)text[i]); } return (char **)both; }
// Our C runtime reports wrong arguments by returning an error, so the program's handler is only remembered.
static void *WIN _set_thread_local_invalid_parameter_handler_(void *h) { static _Thread_local void *mine; void *was = mine; mine = h; return was; }
static void *WIN _set_invalid_parameter_handler_(void *h) { static void *all; return __atomic_exchange_n(&all, h, __ATOMIC_SEQ_CST); }
#define F(n) {#n, (void *)n##_, #n "_"}
#define AS(n, f) {#n, (void *)f, #f}
#define D(n, v) {#n, &v, NULL} // data, not a function: the program reads the variable itself
#define FF(n) {#n, (void *)n##_, #n "_"}, {#n "f", (void *)n##f_, #n "f_"}
// What the C++ library's headers ask of the runtime. The structure: the text, then whether it is a copy to free.
static void WIN __std_exception_copy_(const void *from, void *to) {
  const char *what = (const char *)getp(from, 0); int own = ((const u8 *)from)[is32 ? 4 : 8] && what;
  if (own) { size_t n = strlen(what) + 1; char *copy = is32 ? low_alloc(n, 0) : malloc(n); own = copy != NULL; what = own ? memcpy(copy, what, n) : NULL; }
  putp(to, 0, (u64)what); ((u8 *)to)[is32 ? 4 : 8] = (u8)own;
}
static void WIN __std_exception_destroy_(void *e) { if (((u8 *)e)[is32 ? 4 : 8]) { if (is32) low_free((void *)getp(e, 0)); else free((void *)getp(e, 0)); } putp(e, 0, 0); ((u8 *)e)[is32 ? 4 : 8] = 0; }
static i32 WIN __std_type_info_compare_(const char *a, const char *b) { return strcmp(a + (is32 ? 4 : 8) + 1, b + (is32 ? 4 : 8) + 1); }

const Export crt_exports[] = {
  F(__std_exception_copy), F(__std_exception_destroy), F(__std_type_info_compare),
  F(_errno), F(__doserrno), F(_get_errno), F(_set_errno), F(strerror), F(strerror_s), F(perror), F(_initialize_onexit_table), F(_register_onexit_function), F(_execute_onexit_table), F(_crt_atexit), F(_crt_at_quick_exit), AS(atexit, _crt_atexit_), F(_onexit), AS(__dllonexit, _onexit_),
  F(__lconv_init), F(_popen), F(_wpopen), F(_pclose), F(_sleep), F(__fpe_flt_rounds), F(_wputenv_s), F(_wputenv), F(__sys_nerr), F(__sys_errlist), F(__timezone), F(__daylight), F(__tzname), F(_set_thread_local_invalid_parameter_handler), F(_set_invalid_parameter_handler), F(_cexit), F(_c_exit), F(exit), F(_exit), AS(_Exit, _exit_), F(quick_exit), F(_initterm), F(_initterm_e), F(signal), F(raise), F(abort), AS(terminate, abort_), F(_amsg_exit), AS(_invalid_parameter_noinfo, nothing), AS(_invalid_parameter_noinfo_noreturn, invalid_parameter), AS(_invoke_watson, invalid_parameter), AS(_purecall, purecall),
  F(__p___argc), F(__p___argv), F(__p___wargv), F(__p__fmode), F(__p__commode), F(__p__environ), F(__p__wenviron), F(__p__acmdln), F(__p__wcmdln), AS(_get_initial_narrow_environment, get_env), AS(_get_initial_wide_environment, get_wenv), F(_get_narrow_winmain_command_line), F(_get_wide_winmain_command_line), F(__getmainargs), F(__wgetmainargs), F(_get_pgmptr), F(_set_fmode),
  AS(_configure_narrow_argv, zero), AS(_configure_wide_argv, zero), AS(_initialize_narrow_environment, zero), AS(_initialize_wide_environment, zero), AS(_set_app_type, zero), AS(__set_app_type, zero), AS(_set_new_mode, zero), AS(_configthreadlocale, zero), AS(__setusermatherr, zero), AS(_register_thread_local_exe_atexit_callback, zero), AS(_set_abort_behavior, zero), AS(_set_error_mode, zero), AS(_callnewh, zero), AS(_set_new_handler, zero), AS(_XcptFilter, zero), AS(_CrtSetDbgFlag, zero), AS(_query_new_mode, zero), AS(_seh_filter_exe, zero), AS(_seh_filter_dll, zero), AS(_crt_debugger_hook, nothing), AS(__security_init_cookie, nothing), AS(_get_startup_thread_locale_mode, zero),
  D(_fmode, fmode_), D(_commode, commode_), D(_environ, env_), D(__initenv, env_), D(_wenviron, wenv_), D(__argc, argc_), D(__argv, argv_), D(__wargv, wargv_), D(_acmdln, acmdln), D(_wcmdln, wcmdln), D(_iob, files), D(_pctype, class_ptr),
  F(getenv), F(_wgetenv), F(getenv_s), F(_dupenv_s), F(_putenv), F(_putenv_s), F(fopen), F(_wfopen), F(_fsopen), F(_wfsopen), F(fopen_s), F(_wfopen_s), F(freopen), F(freopen_s), F(fclose), F(tmpfile), F(__acrt_iob_func), F(__iob_func), F(fread), F(fread_s), F(fwrite), F(fflush), F(fgetc), AS(getc, fgetc_), F(getchar), F(fputc), AS(putc, fputc_), F(putchar), F(ungetc), F(fgets), F(gets), F(gets_s), F(fputs), F(puts), F(feof), F(ferror), F(clearerr),
  F(_fseeki64), F(fseek), F(_ftelli64), F(ftell), F(rewind), F(fgetpos), F(fsetpos), F(setvbuf), F(setbuf), F(_fileno), F(_lock_file), F(_unlock_file), F(fputwc), AS(putwc, fputwc_), F(putwchar), F(fputws), F(_putws), F(fgetws), F(fgetwc), AS(getwc, fgetwc_),
  F(_open), F(_wopen), F(_sopen_s), F(_wsopen_s), F(_read), F(_write), F(_close), F(_lseeki64), F(_lseek), F(_isatty), F(_dup), F(_dup2), F(_setmode), F(_chsize), F(_chsize_s), F(_commit), F(_fdopen), F(_get_osfhandle), F(_open_osfhandle), AS(remove, remove_), AS(_unlink, remove_), AS(unlink, remove_), AS(_wremove, wremove), AS(_wunlink, wremove), F(_mkdir), AS(_wmkdir, w_mkdir), F(_rmdir), AS(_wrmdir, w_rmdir), F(_chdir), AS(_wchdir, w_chdir), F(rename), F(_wrename), F(_access), F(_waccess), F(_access_s), F(_chmod), F(_getcwd), F(_fullpath), F(_stat64), F(_stat64i32), F(_wstat64), F(_wstat64i32), F(_fstat64), F(_fstat64i32), F(_splitpath), F(_makepath),
  F(__stdio_common_vfprintf), AS(__stdio_common_vfprintf_s, __stdio_common_vfprintf_), F(__stdio_common_vfwprintf), F(__stdio_common_vsprintf), F(__stdio_common_vswprintf), F(__stdio_common_vsprintf_s), F(__stdio_common_vswprintf_s), F(__stdio_common_vsnprintf_s), F(__stdio_common_vsnwprintf_s), F(printf), F(vprintf), F(fprintf), F(vfprintf), F(sprintf), F(vsprintf), F(_snprintf), F(_vsnprintf), F(wprintf), F(vwprintf), F(fwprintf), F(vfwprintf), F(_snwprintf), F(_vsnwprintf), F(_vscprintf), F(_vscwprintf),
  F(__stdio_common_vfscanf), F(__stdio_common_vsscanf), F(__stdio_common_vfwscanf), F(__stdio_common_vswscanf), F(scanf), F(vscanf), F(fscanf), F(vfscanf), F(sscanf), F(vsscanf), F(swscanf), F(vswscanf), F(_getch), F(_getche), F(_kbhit), F(_putch), F(system), F(_wsystem), F(_spawnv), F(_execv), AS(_spawnvp, _spawnv_), AS(_execvp, _execv_),
  {"??2@YAPAXI@Z", (void *)malloc_, "malloc_"}, {"??3@YAXPAX@Z", (void *)free_, "free_"}, F(malloc), F(calloc), F(realloc), F(free), F(_msize), F(_recalloc), F(_aligned_malloc), F(_aligned_realloc), AS(_aligned_free, free_), F(memcpy), AS(memmove, memcpy_), F(memset), F(memcmp), F(memchr), F(memcpy_s), AS(memmove_s, memcpy_s_), AS(_malloc_base, malloc_), AS(_free_base, free_), AS(_calloc_base, calloc_),
  F(strlen), F(strnlen), F(strcpy), F(strncpy), F(strcat), F(strncat), F(strcmp), F(strncmp), AS(strcoll, strcmp_), F(strchr), F(strrchr), F(strstr), F(strspn), F(strcspn), F(strpbrk), F(_stricmp), AS(_strcmpi, _stricmp_), F(_strnicmp), F(_strdup), F(strxfrm), F(tolower), F(toupper), F(_strlwr), F(_strupr), F(_strrev), F(strtok), F(strtok_s), F(strcpy_s), F(strncpy_s), F(strcat_s), F(strncat_s),
  F(isalpha), F(isdigit), F(isalnum), F(isspace), F(isupper), F(islower), F(ispunct), F(isprint), F(isgraph), F(iscntrl), F(isxdigit), AS(iswalpha, wisalpha), AS(iswdigit, wisdigit), AS(iswalnum, wisalnum), AS(iswspace, wisspace), AS(iswupper, wisupper), AS(iswlower, wislower), AS(iswpunct, wispunct), AS(iswprint, wisprint), AS(iswgraph, wisgraph), AS(iswcntrl, wiscntrl), AS(iswxdigit, wisxdigit), F(towlower), F(towupper),
  F(wcslen), F(wcsnlen), F(wcscpy), F(wcsncpy), F(wcscat), F(wcsncat), F(wcscmp), F(wcsncmp), AS(wcscoll, wcscmp_), F(_wcsicmp), F(_wcsnicmp), F(wcschr), F(wcsrchr), F(wcsstr), F(wcsspn), F(wcscspn), F(wcspbrk), F(_wcsdup), F(wcstok), F(wcstok_s), F(wcscpy_s), F(wcsncpy_s), F(wcscat_s), F(_wcslwr), F(_wcsupr), F(wmemcpy), AS(wmemmove, wmemcpy_), F(wmemset),
  F(strtol), F(strtoul), F(strtoll), F(strtoull), AS(_strtoi64, strtoll_), AS(_strtoui64, strtoull_), F(strtod), F(strtof), F(atoi), AS(atol, atoi_), F(atoll), AS(_atoi64, atoll_), F(atof), F(wcstol), F(wcstoul), F(wcstoll), F(wcstoull), AS(_wcstoi64, wcstoll_), AS(_wcstoui64, wcstoull_), F(wcstod), F(_wtoi), F(_wtof), F(_itoa), AS(_ltoa, _itoa_), F(_ultoa), F(_i64toa), F(_ui64toa), F(_itoa_s), AS(_ltoa_s, _itoa_s_), F(_i64toa_s), F(_ultoa_s), F(_ui64toa_s), F(_itow), F(mbtowc), F(wctomb), F(mbrtowc), F(wcrtomb), F(mbstowcs), F(wcstombs), F(mbstowcs_s), F(wcstombs_s), F(btowc),
  F(srand), F(rand), F(rand_s), F(abs), AS(labs, abs_), F(llabs), AS(_abs64, llabs_), F(_rotl), F(_rotr), F(div), AS(ldiv, div_), F(_byteswap_ushort), F(_byteswap_ulong), F(_byteswap_uint64),
  F(_time64), F(_time32), F(_localtime32), F(_localtime32_s), F(_gmtime32), F(_gmtime32_s), F(_mktime32), F(_difftime32), F(_ctime32), F(_localtime64), F(_localtime64_s), F(_gmtime64), F(_gmtime64_s), F(_mktime64), F(_mkgmtime64), F(strftime), F(wcsftime), F(asctime), F(asctime_s), F(_ctime64), F(_ctime64_s), F(clock), F(_difftime64), F(_timespec64_get), F(_get_timezone), F(_get_daylight), F(_tzset), F(_ftime64), AS(time, _time64_), AS(localtime, _localtime64_), AS(gmtime, _gmtime64_), AS(mktime, _mktime64_), AS(difftime, _difftime64_),
  FF(sin), FF(cos), FF(tan), FF(asin), FF(acos), FF(atan), FF(sinh), FF(cosh), FF(tanh), FF(exp), FF(log), FF(log10), FF(log2), FF(sqrt), FF(floor), FF(ceil), FF(fabs), FF(cbrt), FF(exp2), FF(expm1), FF(log1p), FF(asinh), FF(acosh), FF(atanh), FF(erf), FF(erfc), FF(tgamma), FF(lgamma), FF(round), FF(trunc), FF(rint), FF(nearbyint), FF(logb), FF(pow), FF(fmod), FF(atan2), FF(hypot), FF(fmin), FF(fmax), FF(fdim), FF(copysign), FF(remainder), FF(nextafter), FF(frexp), FF(ldexp), FF(modf), AS(scalbn, ldexp_), AS(_hypot, hypot_), AS(_copysign, copysign_),
  F(lround), F(lroundf), F(llround), F(lrint), F(llrint), F(fma), F(ilogb), F(_isnan), F(_finite), F(_dclass), F(_fdclass), F(_dtest), F(_fdtest), F(_dsign), F(_fdsign), F(_controlfp), AS(_control87, _controlfp_), F(_controlfp_s), AS(_clearfp, zero), AS(_statusfp, zero), AS(_fpreset, nothing), AS(fegetround, zero),
  F(localeconv), F(setlocale), F(_wsetlocale), F(__pctype_func), F(___lc_codepage_func), AS(___lc_locale_name_func, zero), F(_isctype), AS(___mb_cur_max_func, one), AS(__mb_cur_max_func, one), F(_beginthreadex), F(_beginthread), F(_endthreadex), F(_endthread), F(_lock), F(_unlock),
  AS(_setjmp, crt_setjmp), AS(_setjmpex, crt_setjmp), AS(__intrinsic_setjmp, crt_setjmp), AS(__intrinsic_setjmpex, crt_setjmp), AS(longjmp, crt_longjmp), {NULL, NULL, NULL}};
