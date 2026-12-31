// Fibers: going between stacks, what a fiber is told about itself, a callback, a deep stack and a caught fault on one, and a
// thread that ends from inside a fiber.
#include "check.h"
API void *ConvertThreadToFiber(void *); API int ConvertFiberToThread(void); API void *CreateFiber(uz, void *, void *); API void SwitchToFiber(void *); API void DeleteFiber(void *);
API H CreateThread(void *, uz, void *, void *, u32, u32 *); API int GetExitCodeThread(H, u32 *); API void ExitThread(u32); API u32 GetCurrentThreadId(void);
API int EnumSystemLocalesW(void *, u32);
API u32 TlsAlloc(void); API void *TlsGetValue(u32); API int TlsSetValue(u32, void *); API u32 FlsAlloc(void *); API void *FlsGetValue(u32); API int FlsSetValue(u32, void *);
static u32 thread_slot, fiber_slot_;
#if defined(_M_IX86) || defined(__i386__)
static void *current(void) { void *p; __asm__ volatile("movl %%fs:0x10,%0" : "=r"(p)); return p; }
#define TOLD(x) CHECK(x)
#else
static void *current(void) { return 0; }
#define TOLD(x) // shortcut: 64-bit programs read gs:[0x20] for this, and that place is macOS's own
#endif

static void *main_fiber, *other, *third; static int steps, called; static u32 main_id;
static int CB locale(const u16 *name) { called++; SwitchToFiber(main_fiber); called += 10; return 0; } // leaves in the middle of a callback
static int deep(int n) { volatile char room[4000]; room[0] = (char)n; room[3999] = 1; return n ? deep(n - 1) + room[3999] : 0; }
static int caught;
__declspec(noinline) static void poke(void) { *(volatile int *)8 = 1; } // clang catches only what a called function does
#ifdef _WIN64
static void fault(void) { __try { poke(); } __except (1) { caught++; } }
#else // the list at fs:[0], as in seh32.c
typedef struct { u32 code, flags; } Rec; typedef struct Reg { struct Reg *next; int (*handler)(Rec *, struct Reg *, u32 *, void *); int jump[16]; } Reg;
API void RtlUnwind(void *, void *, Rec *, void *); CRT int _setjmp3(int *, int, ...) __attribute__((returns_twice)); CRT void longjmp(int *, int) __attribute__((noreturn));
#define SET(r) __asm__ volatile("movl %0, %%fs:0" : : "r"(r))
static int handler(Rec *r, Reg *me, u32 *ctx, void *d) { if (r->flags & 6 || r->code != 0xC0000005) return 1; RtlUnwind(me, 0, r, 0); SET(me->next); longjmp(me->jump, 1); }
static void fault(void) { Reg r; __asm__ volatile("movl %%fs:0, %0" : "=r"(r.next)); r.handler = handler; SET(&r); if (!_setjmp3(r.jump, 0)) { poke(); SET(r.next); } else caught++; }
#endif
static void CB second(void *p) {
  CHECK(p == (void *)1234 && GetCurrentThreadId() == main_id); TOLD(current() == other && *(void **)current() == p);
  CHECK(TlsGetValue(thread_slot) == (void *)1 && !FlsGetValue(fiber_slot_)); TlsSetValue(thread_slot, (void *)3); FlsSetValue(fiber_slot_, (void *)4); // the thread's, and this fiber's
  int local = 40; double half = 0.5; steps++; SwitchToFiber(main_fiber);
  local += 2; half += 2; steps++; CHECK(local == 42 && half == 2.5); // what it had is still there
  CHECK(FlsGetValue(fiber_slot_) == (void *)4);
  CHECK(deep(200) == 200); fault(); CHECK(caught == 1);
  EnumSystemLocalesW((void *)locale, 1); steps++; CHECK(called == 11);
  SwitchToFiber(main_fiber); CHECK(0);
}
static void CB leaver(void *p) { ExitThread(55); }
static void CB returner(void *p) { } // returning ends the thread
static u32 CB worker(void *what) {
  void *me = ConvertThreadToFiber(0), *f = CreateFiber(0, what, 0); CHECK(me && f); SwitchToFiber(f); return 1;
}

void start(void) {
  main_id = GetCurrentThreadId();
  CHECK(!ConvertFiberToThread() && GetLastError() == 1281);
  main_fiber = ConvertThreadToFiber((void *)99); CHECK(main_fiber && *(void **)main_fiber == (void *)99); TOLD(current() == main_fiber);
  CHECK(!ConvertThreadToFiber(0) && GetLastError() == 1280);
  other = CreateFiber(0, (void *)second, (void *)1234); CHECK(other && other != main_fiber);
  thread_slot = TlsAlloc(); fiber_slot_ = FlsAlloc(0); TlsSetValue(thread_slot, (void *)1); FlsSetValue(fiber_slot_, (void *)2);
  int mine = 7; SwitchToFiber(other); CHECK(TlsGetValue(thread_slot) == (void *)3 && FlsGetValue(fiber_slot_) == (void *)2); CHECK(steps == 1 && mine == 7); TOLD(current() == main_fiber);
  SwitchToFiber(other); CHECK(steps == 2 && called == 1); // it left from inside a callback
  SwitchToFiber(other); CHECK(steps == 3 && called == 11);
  DeleteFiber(other);
  for (int i = 0; i < 200; i++) { third = CreateFiber(65536, (void *)second, 0); CHECK(third); DeleteFiber(third); } // their stacks come back
  CHECK(ConvertFiberToThread()); TOLD(!current());

  for (int i = 0; i < 2; i++) {
    H h = CreateThread(0, 0, (void *)worker, i ? (void *)returner : (void *)leaver, 0, 0); u32 code = 9;
    CHECK(h && WaitForSingleObject(h, 5000) == 0 && GetExitCodeThread(h, &code) && code == (i ? 0 : 55)); CloseHandle(h);
  }
  done("fibers");
}
