// Our C runtime. Expected texts follow Microsoft's documentation of each function.
#include "check.h"
#include <stddef.h>
typedef struct FILE FILE; typedef int (*Cmp)(const void *, const void *);
CRT int sprintf(char *, const char *, ...); CRT int _snprintf(char *, uz, const char *, ...); CRT int sscanf(const char *, const char *, ...); CRT int fprintf(FILE *, const char *, ...); CRT int _snwprintf(u16 *, uz, const u16 *, ...);
CRT int __stdio_common_vsprintf(u64, char *, uz, const char *, void *, va); CRT int __stdio_common_vsprintf_s(u64, char *, uz, const char *, void *, va); CRT int __stdio_common_vsnprintf_s(u64, char *, uz, uz, const char *, void *, va); CRT int __stdio_common_vswprintf(u64, u16 *, uz, const u16 *, void *, va); CRT int __stdio_common_vsscanf(u64, const char *, uz, const char *, void *, va); CRT int __stdio_common_vswscanf(u64, const u16 *, uz, const u16 *, void *, va);
CRT FILE *fopen(const char *, const char *); CRT int fclose(FILE *); CRT uz fread(void *, uz, uz, FILE *); CRT uz fwrite(const void *, uz, uz, FILE *); CRT char *fgets(char *, int, FILE *); CRT int fseek(FILE *, int, int); CRT int ftell(FILE *); CRT int fgetc(FILE *); CRT int ungetc(int, FILE *); CRT int feof(FILE *); CRT int fputs(const char *, FILE *); CRT int remove(const char *); CRT int *_errno(void); CRT char *strerror(int); CRT int rename(const char *, const char *);
CRT int _open(const char *, int, ...); CRT int _read(int, void *, u32); CRT int _write(int, const void *, u32); CRT int _close(int); CRT i64 _lseeki64(int, i64, int); CRT int _stat64(const char *, void *);
CRT int strtol(const char *, char **, int); CRT u32 strtoul(const char *, char **, int); CRT double strtod(const char *, char **); CRT int strcpy_s(char *, uz, const char *); CRT int strncpy_s(char *, uz, const char *, uz); CRT int strcat_s(char *, uz, const char *); CRT char *strtok(char *, const char *); CRT char *_itoa(int, char *, int); CRT char *_i64toa(i64, char *, int); CRT int wcstol(const u16 *, u16 **, int);
CRT void qsort(void *, uz, uz, Cmp); CRT void *bsearch(const void *, const void *, uz, uz, Cmp); CRT void srand(u32); CRT int rand(void); CRT void *malloc(uz); CRT void *realloc(void *, uz); CRT void free(void *); CRT void *_aligned_malloc(uz, uz); CRT void _aligned_free(void *);
CRT double pow(double, double); CRT double fmod(double, double); CRT double floor(double); CRT float sqrtf(float); CRT double modf(double, double *);
CRT i64 _mkgmtime64(int *); CRT int *_gmtime64(const i64 *); CRT uz strftime(char *, uz, const char *, const int *); CRT char *asctime(const int *); CRT i64 _mktime64(int *); CRT int *_localtime64(const i64 *);
CRT int setlocale_unused(void); CRT uz mbstowcs(u16 *, const char *, uz); CRT int _wcsicmp(const u16 *, const u16 *); CRT u16 *wcstok(u16 *, const u16 *, u16 **); CRT void _splitpath(const char *, char *, char *, char *, char *); CRT void _makepath(char *, const char *, const char *, const char *, const char *); CRT char *getenv(const char *); CRT int _putenv(const char *); CRT int atexit(void (*)(void)); CRT void exit(int);
#ifdef _WIN64
CRT int _setjmp(void *, void *) __attribute__((returns_twice));
#else
CRT int _setjmp3(void *, int, ...) __attribute__((returns_twice));
#define _setjmp(b, x) _setjmp3(b, 0)
#endif
CRT void longjmp(void *, int) __attribute__((noreturn)); CRT int _isnan(double); CRT int isalpha(int); CRT int toupper(int);
static char b[4096]; static u16 w[512];
static int ucrt(u64 o, char *out, uz n, const char *f, ...) { va a; __builtin_va_start(a, f); int r = __stdio_common_vsprintf(o, out, n, f, 0, a); __builtin_va_end(a); return r; }
static int secure(char *out, uz n, const char *f, ...) { va a; __builtin_va_start(a, f); int r = __stdio_common_vsprintf_s(0, out, n, f, 0, a); __builtin_va_end(a); return r; }
static int cut(char *out, uz n, uz max, const char *f, ...) { va a; __builtin_va_start(a, f); int r = __stdio_common_vsnprintf_s(0, out, n, max, f, 0, a); __builtin_va_end(a); return r; }
static int wide(u64 o, u16 *out, uz n, const u16 *f, ...) { va a; __builtin_va_start(a, f); int r = __stdio_common_vswprintf(o, out, n, f, 0, a); __builtin_va_end(a); return r; }
static int scan_s(const char *t, const char *f, ...) { va a; __builtin_va_start(a, f); int r = __stdio_common_vsscanf(1, t, -1, f, 0, a); __builtin_va_end(a); return r; }
static int wscan(const u16 *t, const u16 *f, ...) { va a; __builtin_va_start(a, f); int r = __stdio_common_vswscanf(2, t, -1, f, 0, a); __builtin_va_end(a); return r; }
#define P(want, ...) (ucrt(2, b, sizeof b, __VA_ARGS__), check(same(b, want), b, __LINE__))
static int compare(const void *a, const void *c) { int x = *(int *)a, y = *(int *)c; return x < y ? -1 : x > y; }
static _Alignas(16) char jump[256]; static int jumps;
__attribute__((noinline)) static void deep(int n) { if (n) deep(n - 1); else longjmp(jump, 5); print(""); }
static void bye(void) { print("atexit ran\n"); } static void bye2(void) { print("second registered runs first\n"); }

void start(void) {
  P("42|  42|42  |0042|+42|002a|0X2A|52", "%d|%4d|%-4d|%04d|%+d|%04x|%#X|%o", 42, 42, 42, 42, 42, 42, 42, 42);
  P("-1 4294967295 -1 18446744073709551615", "%ld %lu %lld %llu", -1, -1, -1ll, -1ll); // long has 32 bits
  P("-5000000000 12a05f200 -5000000000", "%I64d %I64x %lld", -5000000000ll, 5000000000ll, -5000000000ll);
  P("-1 255 -1 65535 7", "%hhd %hhu %hd %hu %zu", 255, 255, 65535, 65535, (uz)7);
  P("3.500000 3.5 3.50e+00 4 -0.0 1e+100", "%f %.1f %.2e %.0f %.1f %g", 3.5, 3.5, 3.5, 3.5, -0.0, 1e100);
  P("inf -inf nan", "%f %f %f", __builtin_inf(), -__builtin_inf(), __builtin_nan(""));
  P("[abc][  abc][abc  ][ab][%]", "[%s][%5s][%-5s][%.2s][%%]", "abc", "abc", "abc", "abc");
  P("[wide][W][(null)][  x]", "[%ls][%lc][%s][%*s]", u"wide", 'W', (char *)0, 3, "x");
  P("[wide][W][abc]", "[%S][%C][%hs]", u"wide", 'W', "abc"); P(sizeof(H) == 8 ? "00000000DEADBEEF" : "DEADBEEF", "%p", (void *)0xDEADBEEF); P("[00042][   42][]", "[%.5d][%5.2d][%.0d]", 42, 42, 0);
  P("1 2 3 4 5 6.5 7 8", "%d %d %d %d %d %.1f %d %d", 1, 2, 3, 4, 5, 6.5, 7, 8);
  sprintf(b, "%e %g", 12345.678, 1e-5); CHECK(same(b, "1.234568e+004 1e-005")); // msvcrt.dll shows three digits
  CHECK(ucrt(2, b, 4, "%s", "abcdef") == 6 && same(b, "abc")); CHECK(ucrt(2, 0, 0, "%d", 12345) == 5); CHECK(_snprintf(b, 3, "%s", "abc") == 3 && b[0] == 'a'); CHECK(_snprintf(b, 2, "%s", "abc") == -1);
  CHECK(secure(b, 4, "%s", "abcd") == -1 && !b[0]); CHECK(secure(b, 5, "%s", "abcd") == 4); CHECK(cut(b, 10, 3, "%s", "abcdef") == -1 && same(b, "abc")); CHECK(cut(b, 4, (uz)-1, "%s", "abcdef") == -1 && same(b, "abc"));
  CHECK(wide(4, w, 512, u"%s %d %ls %hs", u"é€", 5, u"b", "c") == 8 && wsame(w, u"é€ 5 b c")); _snwprintf(w, 512, u"[%5s][%S]", u"é", "n"); CHECK(wsame(w, u"[    é][n]"));

  int i = 0, j = 0, n = 0; i64 q = 0; short h = 0; double d = 0; float f = 0; char s[16] = "", c = 0; u16 ws[16];
  CHECK(sscanf("12 0x1F -7 rest", "%d %x %hd %s", &i, &j, &h, s) == 4 && i == 12 && j == 31 && h == -7 && same(s, "rest"));
  CHECK(sscanf("3.25,2.5;9000000000", "%f,%lf;%I64d%n", &f, &d, &q, &n) == 3 && f == 3.25f && d == 2.5 && q == 9000000000ll && n == 19);
  CHECK(sscanf("abc123", "%[a-z]%d", s, &i) == 2 && same(s, "abc") && i == 123); CHECK(sscanf("", "%d", &i) == -1); CHECK(sscanf("x", "%d", &i) == 0); CHECK(sscanf("5 6", "%*d %d", &i) == 1 && i == 6); CHECK(sscanf("a b", "%c %c", &c, s) == 2 && c == 'a' && s[0] == 'b');
  CHECK(scan_s("hello 5", "%s %d", s, 16, &i) == 2 && same(s, "hello") && i == 5); CHECK(scan_s("toolongword", "%s", s, 4) == 0); CHECK(wscan(u"é 7", u"%s %d", ws, &i) == 2 && wsame(ws, u"é") && i == 7);

  FILE *t = fopen("text é.txt", "wb"); CHECK(t); CHECK(fwrite("one\r\ntwo\r\n\r", 1, 11, t) == 11); fclose(t);
  t = fopen("text é.txt", "r"); CHECK(fgets(b, 99, t) && same(b, "one\n")); CHECK(fgetc(t) == 't' && ungetc('T', t) == 'T'); CHECK(fgets(b, 99, t) && same(b, "Two\n")); CHECK(fgetc(t) == '\r' && fgetc(t) == -1 && feof(t)); fclose(t);
  t = fopen("text é.txt", "rb"); CHECK(fread(b, 1, 99, t) == 11 && b[3] == '\r'); CHECK(!fseek(t, 5, 0) && ftell(t) == 5 && fgetc(t) == 't'); fclose(t);
  t = fopen("text é.txt", "ab"); fprintf(t, "%s", "end"); fclose(t); int fd = _open("text é.txt", 0x8000); CHECK(fd > 2 && _read(fd, b, 99) == 14 && _lseeki64(fd, -3, 2) == 11 && _read(fd, b, 99) == 3 && b[0] == 'e'); _close(fd);
  _Alignas(8) char st[64]; CHECK(!_stat64("text é.txt", st) && *(i64 *)(st + 24) == 14 && (*(u16 *)(st + 6) & 0xF000) == 0x8000); CHECK(!remove("text é.txt"));
  CHECK(!fopen("no such file", "r") && *_errno() == 2 && same(strerror(2), "No such file or directory")); CHECK(fopen("no folder\\x", "w") == 0 && *_errno() == 2);

  char *e; CHECK(strtol("99999999999", &e, 10) == 0x7FFFFFFF && *_errno() == 34 && !*e); CHECK(strtol(" -0x10z", &e, 0) == -16 && *e == 'z'); CHECK(strtoul("4294967295", 0, 10) == 0xFFFFFFFF); CHECK(strtoul("-1", 0, 10) == 0xFFFFFFFF); CHECK(strtod("1.5e3x", &e) == 1500 && *e == 'x'); u16 *we; CHECK(wcstol(u"77é", &we, 10) == 77 && *we == u'é');
  CHECK(strcpy_s(b, 3, "abc") == 34 && !b[0]); CHECK(!strcpy_s(b, 4, "abc")); CHECK(strcat_s(b, 5, "de") == 34 && !b[0]); CHECK(strncpy_s(b, 3, "abcdef", (uz)-1) == 80 && same(b, "ab")); CHECK(same(_itoa(-255, b, 10), "-255") && same(_itoa(-1, b, 16), "ffffffff") && same(_i64toa(-9000000000ll, b, 10), "-9000000000"));
  char tk[] = "a,b;;c"; CHECK(same(strtok(tk, ",;"), "a") && same(strtok(0, ",;"), "b") && same(strtok(0, ",;"), "c") && !strtok(0, ",;")); u16 wt[] = u"x y", *wp; CHECK(wsame(wcstok(wt, u" ", &wp), u"x") && wsame(wcstok(0, u" ", &wp), u"y") && !wcstok(0, u" ", &wp));
  CHECK(!_wcsicmp(u"ÉA", u"éa") && _wcsicmp(u"a", u"b") < 0); CHECK(isalpha('a') && !isalpha('1') && !isalpha(0xE9) && toupper('b') == 'B');
  int v[100]; srand(1); for (i = 0; i < 100; i++) v[i] = rand(); CHECK(v[0] == 41 && v[1] == 18467 && v[2] == 6334); qsort(v, 100, 4, compare); for (i = 1; i < 100; i++) if (v[i - 1] > v[i]) break; CHECK(i == 100); i = 18467; CHECK(*(int *)bsearch(&i, v, 100, 4, compare) == 18467);
  char *m = malloc(10); m[9] = 'z'; m = realloc(m, 100000); CHECK(m[9] == 'z'); free(m); m = _aligned_malloc(100, 4096); CHECK((uz)m % 4096 == 0); _aligned_free(m);
  CHECK(pow(2, 10) == 1024 && fmod(-7, 3) == -1 && floor(-1.5) == -2 && sqrtf(9) == 3 && modf(3.25, &d) == 0.25 && d == 3 && _isnan(__builtin_nan("")));
  int tm[9] = {5, 4, 3, 24, 11, 126, 0, 0, 0}; i64 sec = _mkgmtime64(tm); CHECK(sec == 1798081445 && tm[6] == 4); int *g = _gmtime64(&sec); CHECK(strftime(b, 99, "%Y-%m-%d %H:%M:%S %a", g) == 23 && same(b, "2026-12-24 03:04:05 Thu")); CHECK(same(asctime(g), "Thu Dec 24 03:04:05 2026\n")); g = _localtime64(&sec); CHECK(_mktime64(g) == sec); sec = -1; CHECK(!_gmtime64(&sec));
  char dr[4], di[99], na[99], ex[99]; _splitpath("C:\\a.b\\c d.tar.gz", dr, di, na, ex); CHECK(same(dr, "C:") && same(di, "\\a.b\\") && same(na, "c d.tar") && same(ex, ".gz")); _makepath(b, "C", "\\x", "n", "txt"); CHECK(same(b, "C:\\x\\n.txt"));
  CHECK(!_putenv("WinRun_Test=5") && same(getenv("WINRUN_TEST"), "5")); CHECK(getenv("no such variable") == 0); CHECK(mbstowcs(w, "abc", 99) == 3 && wsame(w, u"abc"));
  volatile double keep = 1.25; int r = _setjmp(jump, 0); jumps++; if (!r) deep(20); CHECK(r == 5 && jumps == 2 && keep == 1.25);
  print(failed ? "crt failed\n" : "crt ok\n"); atexit(bye); atexit(bye2); exit(failed);
}
