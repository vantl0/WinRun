// Shared by the bigger test programs: CHECK(x) reports what failed, done() ends with the number of failures.
#include "win.h"
typedef long long i64; typedef unsigned long long u64; typedef __builtin_va_list va;
int _fltused; // the compiler wants this symbol in programs that use floating point
static volatile int failed;
static void number(u64 v) { char b[24], *p = b + 23; *p = 0; do *--p = '0' + v % 10; while (v /= 10); print(p); }
static void check(int ok, const char *what, int line) { if (ok) return; failed++; print("FAILED line "); number(line); print(": "); print(what); print("\n"); }
#define CHECK(x) check(!!(x), #x, __LINE__)
static void done(const char *name) { print(name); print(failed ? " failed\n" : " ok\n"); ExitProcess(failed); }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int wsame(const u16 *a, const u16 *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
