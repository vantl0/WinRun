// Windows exceptions: __try, __except, __finally, crashes, and what the runtime libraries of compilers use.
#include "check.h"
typedef struct { u32 code, flags; void *next, *address; u32 n; u64 info[15]; } Rec; typedef struct { Rec *rec; char *ctx; } Pointers;
API void RaiseException(u32, u32, u32, const u64 *); API void *SetUnhandledExceptionFilter(void *); API void *AddVectoredExceptionHandler(u32, void *); API u32 RemoveVectoredExceptionHandler(void *); API void qsort(void *, u64, u64, int (*)(const void *, const void *)); API void RtlCaptureContext(void *); API void *RtlLookupFunctionEntry(u64, u64 *, void *); API H CreateThread(void *, u64, void *, void *, u32, u32 *);
unsigned long _exception_code(void); void *_exception_info(void); int _abnormal_termination(void);
static char order[64]; static int at; static void note(char c) { order[at++] = c; order[at] = 0; } static void clear(void) { at = 0; order[0] = 0; }
static volatile int zero, rethrow; static int *volatile bad = (int *)0x10;
__attribute__((noinline)) static int divide(int a) { return a / zero; }
__attribute__((noinline)) static int touch(void) { return *bad; }
__attribute__((noinline)) static void put(void) { *bad = 1; }
__attribute__((noinline)) static void raise(u32 code) { u64 a[2] = {11, 22}; RaiseException(code, 0, 2, a); note('R'); }
__attribute__((noinline)) static void illegal(void) { __asm__("ud2"); }
static int filter(Pointers *p, u32 want) { note('f'); return p->rec->code == want ? 1 : 0; }

__attribute__((noinline)) static int basic(u32 code) { __try { raise(code); note('x'); } __except (_exception_code() == code) { note('e'); return (int)_exception_code(); } return 0; }
__attribute__((noinline)) static void cleanup(int v) { volatile char big[300]; big[v] = 1; __try { raise(0xE0000001); } __finally { note(_abnormal_termination() ? 'a' : 'n'); } note('x'); }
__attribute__((noinline)) static void nested(void) {
  __try { __try { __try { cleanup(3); } __finally { note('1'); } } __except (filter(_exception_info(), 0xBAD)) { note('w'); } } __except (filter(_exception_info(), 0xE0000001)) { note('E'); }
}
__attribute__((noinline)) static int normal(int v) { __try { if (v) return 7; note('b'); } __finally { note(_abnormal_termination() ? 'a' : 'n'); } return 3; }
__attribute__((noinline)) static int again(void) { __try { __try { raise(1); } __except (1) { note('1'); raise(2); } } __except (_exception_code() == 2) { note('2'); } return at; }
__attribute__((noinline)) static void in_finally(void) { __try { __try { raise(1); } __finally { __try { raise(2); } __except (1) { note('i'); } note('f'); } } __except (_exception_code() == 1) { note('o'); } }
__attribute__((noinline)) static void collide(void) { __try { __try { __try { raise(1); } __finally { note('f'); raise(3); } } __finally { note('g'); } } __except (1) { note((char)('0' + _exception_code())); } } // a new exception replaces the one being cleaned up after
static int go_on(Pointers *p) { note('c'); return -1; }
static int repair(Pointers *p) { static int good = 99; bad = &good; for (int i = 0; i < 16; i++) if (*(u64 *)(p->ctx + 0x78 + 8 * i) == 0x10) *(u64 *)(p->ctx + 0x78 + 8 * i) = (u64)&good; return -1; }
static int compare(const void *a, const void *b) { raise(0xE0000002); return 0; }
static int bad_access(Pointers *p, u64 kind) { return p->rec->code == 0xC0000005 && p->rec->n == 2 && p->rec->info[0] == kind && p->rec->info[1] == 0x10; }
static u32 vectored(Pointers *p) { note('v'); return p->rec->code == 0xE0000009 ? (u32)-1 : 0; }
static u32 thread(void *p) { __try { touch(); } __except (1) { *(int *)p = 1; } return 0; }
static u32 last(Pointers *p) { print("last filter saw it\n"); return 1; }
__attribute__((noinline)) static double keeps(double a, double b, double c) { double d = a * b, e = b * c; __try { touch(); } __except (1) { note('k'); } return d + e; }

// What Microsoft's C++ "catch" does: the handler unwinds to its function, then a callback runs the catch block and says where to go on.
API void RtlUnwindEx(void *, void *, Rec *, void *, void *, void *);
int catcher(void); extern char landing[]; void thrower(void) { raise(rethrow ? 0xE0000021 : 0xE0000020); }
static void *consolidate(Rec *r) { note('C'); if (r->info[1] == 0xE0000021) raise(0xE0000022); return landing; }
int personality(Rec *r, void *frame, void *ctx, void *d) {
  static Rec u; static _Alignas(16) char scratch[1232]; if (r->flags & 0x66) { note('U'); return 1; } note('S');
  if (r->code == 0xE0000022) return 1;
  u.code = 0x80000029; u.n = 2; u.info[0] = (u64)consolidate; u.info[1] = r->code; RtlUnwindEx(frame, landing, &u, 0, scratch, 0); return 1;
}
__asm__(".text\n.globl catcher\n.p2align 4\ncatcher:\n.seh_proc catcher\n.seh_handler personality, @unwind, @except\npushq %rbx\n.seh_pushreg %rbx\nsubq $32, %rsp\n.seh_stackalloc 32\n.seh_endprologue\nmovl $1234, %ebx\ncallq thrower\nnop\nxorl %eax, %eax\nleave_it:\naddq $32, %rsp\npopq %rbx\nretq\n.globl landing\nlanding:\nmovl %ebx, %eax\njmp leave_it\n.seh_endproc\n");

void start(void) {
  CHECK(basic(0xE0000005) == (int)0xE0000005 && same(order, "e")); clear(); nested(); CHECK(same(order, "ffa1E")); clear();
  CHECK(normal(0) == 3 && same(order, "bn")); clear(); CHECK(normal(1) == 7 && at == 1); clear(); again(); CHECK(same(order, "12")); clear(); in_finally(); CHECK(same(order, "ifo")); clear(); collide(); CHECK(same(order, "fg3")); clear();
  __try { raise(4); note('y'); } __except (go_on(_exception_info())) { note('n'); } CHECK(same(order, "cRy")); clear();
  int
  hit = 0; __try { touch(); } __except (bad_access(_exception_info(), 0)) { hit = 1; } CHECK(hit);
  hit = 0; __try { put(); } __except (bad_access(_exception_info(), 1)) { hit = 1; } CHECK(hit);
 
  hit = 0; __try { zero = divide(5); } __except (_exception_code() == 0xC0000094) { hit = 1; } CHECK(hit);
  hit = 0; __try { ((void (*)(void))0x10)(); } __except (_exception_code() == 0xC0000005) { hit = 1; } CHECK(hit);
  hit = 0; __try { illegal(); } __except (_exception_code() == 0xC000001D) { hit = 1; } CHECK(hit);
  for (int i = 0; i < 1000; i++) { __try { touch(); } __except (1) { hit++; } } CHECK(hit == 1001);
  int v = 0; __try { v = touch(); } __except (repair(_exception_info())) { v = -1; } CHECK(v == 99); bad = (int *)0x10;
  int a[3] = {3, 2, 1};
  hit = 0; __try { qsort(a, 3, 4, compare); } __except (_exception_code() == 0xE0000002) { hit = 1; } CHECK(hit); clear();
  AddVectoredExceptionHandler(1, vectored); raise(0xE0000009); CHECK(same(order, "vR")); clear(); basic(5); CHECK(same(order, "ve")); clear(); CHECK(RemoveVectoredExceptionHandler(vectored));
  hit = 0; H t[4]; int saw[4] = {0}; for (int i = 0; i < 4; i++) t[i] = CreateThread(0, 0, thread, &saw[i], 0, 0); for (int i = 0; i < 4; i++) { WaitForSingleObject(t[i], -1); hit += saw[i]; } CHECK(hit == 4);
  CHECK(keeps(2, 3, 4) == 18);
  _Alignas(16) static char ctx[1232]; RtlCaptureContext(ctx); u64 base; CHECK(RtlLookupFunctionEntry(*(u64 *)(ctx + 0xF8), &base, 0) && base);
  clear(); CHECK(catcher() == 1234 && same(order, "SUC")); clear(); rethrow = 1; hit = 0; __try { catcher(); } __except (_exception_code() == 0xE0000022) { hit = 1; } CHECK(hit); print(order); print("\n"); clear();
  print(failed ? "seh failed\n" : "seh ok\n"); if (failed) ExitProcess(failed);
  SetUnhandledExceptionFilter(last); touch();
}
