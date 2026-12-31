// Exceptions in 32-bit programs: the list of handlers at fs:[0], and leaving callbacks early.
#include "check.h"
typedef struct { u32 code, flags; void *next, *address; u32 n, info[15]; } Rec; typedef struct Reg { struct Reg *next; int (*handler)(Rec *, struct Reg *, u32 *, void *); int jump[16], unwound, want; } Reg;
API void RaiseException(u32, u32, u32, const u32 *); API void RtlUnwind(void *, void *, Rec *, void *); API void *SetUnhandledExceptionFilter(void *); API int EnumSystemLocalesA(void *, u32); API H CreateThread(void *, u32, void *, void *, u32, u32 *);
CRT int _setjmp3(int *, int, ...) __attribute__((returns_twice)); CRT void longjmp(int *, int) __attribute__((noreturn)); CRT void qsort(void *, u32, u32, int (*)(const void *, const void *));
#define HEAD() ({ Reg *r; __asm__("movl %%fs:0, %0" : "=r"(r)); r; })
#define SET(r) __asm__("movl %0, %%fs:0" : : "r"(r))
static volatile int zero, seen; static int *volatile bad = (int *)0x10;
static int handler(Rec *r, Reg *me, u32 *ctx, void *d) {
  if (r->flags & 6) { me->unwound++; return 1; }
  if (r->code != (u32)me->want) return 1;
  if (r->code == 0xE0000007) return 0; // go on after RaiseException
  if (r->code == 0xC0000005 && me->want == (int)0xC0000005) seen = r->info[1];
  RtlUnwind(me, 0, r, 0); SET(me->next); longjmp(me->jump, 7);
}
#define TRY(code, body) ({ Reg r = {HEAD(), handler}; r.want = (int)(code); SET(&r); volatile int got = 0; if (!_setjmp3(r.jump, 0)) { body; SET(r.next); } else got = 1; got; })
static int raising(const void *a, const void *b) { RaiseException(0xE0000001, 0, 0, 0); return 0; } static int jump[16]; static int jumping(const void *a, const void *b) { longjmp(jump, 3); }
static int inner(const void *a, const void *b) { int v[2] = {2, 1}; qsort(v, 2, 4, raising); return 0; }
__attribute__((noinline)) static int nested(int code) { Reg r = {HEAD(), handler}; r.want = 1; SET(&r); TRY(2, RaiseException(code, 0, 0, 0)); SET(r.next); return 0; }
static u32 CB thread(void *p) { *(int *)p = TRY(0xC0000005, *bad = 1); return 0; }
__attribute__((noinline)) static int sum(int a, int b) { int v[3] = {a, b, 0}; TRY(0xE0000001, qsort(v, 2, 4, raising)); return v[0] + v[1]; }
static int sorts(const void *a, const void *b) { return sum(*(int *)a, 0) - sum(*(int *)b, 0); }
static u32 CB last(void **p) { print("last filter saw it\n"); return 1; }
static volatile int ran;
__attribute__((noinline)) static int filtered(u32 code, u32 want) { ran = ran * 10 + 1; return code == want; }
__attribute__((noinline)) static void boom(void) { *bad = 1; } // the compiler guards calls only
__attribute__((noinline)) static void fault(void) { __try { boom(); } __finally { ran = ran * 10 + 2; } }
static void compilers_try(void) { // __try as Microsoft's runtime handles it
  int got = 0; __try { boom(); } __except (1) { got = 1; } CHECK(got == 1);
  ran = 0; __try { fault(); } __except (filtered(_exception_code(), 0xC0000005)) { ran = ran * 10 + 3; } CHECK(ran == 123); // the filter, then the finally, then the block
  ran = 0; got = 0; __try { __try { RaiseException(0xE0000002, 0, 0, 0); } __except (filtered(_exception_code(), 1)) { got = -1; } } __except (1) { got = 2; } CHECK(got == 2 && ran == 1);
  got = 0; __try { RaiseException(0xE0000003, 0, 0, 0); got = 3; } __except (-1) { got = -1; } CHECK(got == 3); // go on where it was raised
  for (int i = 0; i < 1000; i++) { got = 0; __try { boom(); } __except (1) { got = 1; } if (!got) break; } CHECK(got == 1);
}

void start(void) {
  compilers_try();
  CHECK(TRY(0xE0000001, RaiseException(0xE0000001, 0, 0, 0)) == 1); CHECK(TRY(0xE0000007, RaiseException(0xE0000007, 0, 0, 0)) == 0); CHECK(TRY(0xE0000001, nested(0xE0000001)) == 1);
  CHECK(TRY(0xC0000005, *bad = 1) == 1 && seen == 0x10); CHECK(TRY(0xC0000094, zero = 5 / zero) == 1); CHECK(TRY(0xC000001D, __asm__("ud2")) == 1); CHECK(TRY(0x80000003, __asm__("int3")) == 1); CHECK(TRY(0xC0000005, ((void (*)(void))0x20)()) == 1 && seen == 0x20);
  int v[4] = {4, 3, 2, 1}, hits = 0; for (int i = 0; i < 20000; i++) hits += TRY(0xE0000001, qsort(v, 4, 4, raising)); CHECK(hits == 20000); hits = 0; for (int i = 0; i < 20000; i++) hits += TRY(0xE0000001, qsort(v, 4, 4, inner)); CHECK(hits == 20000);
  volatile int n = 0; if (_setjmp3(jump, 0) == 0 || n < 20000) { n++; qsort(v, 4, 4, jumping); } CHECK(n == 20000);
  qsort(v, 4, 4, sorts); CHECK(v[0] == 1 && v[1] == 2 && v[2] == 3 && v[3] == 4); // a callback that catches exceptions itself, then returns
  H t[4]; int saw[4] = {0}; for (int i = 0; i < 4; i++) t[i] = CreateThread(0, 0, thread, &saw[i], 0, 0); for (int i = 0; i < 4; i++) WaitForSingleObject(t[i], -1); CHECK(saw[0] + saw[1] + saw[2] + saw[3] == 4);
  print(failed ? "seh32 failed\n" : "seh32 ok\n"); SetUnhandledExceptionFilter(last); *bad = failed; ExitProcess(1);
}
