// Fibers: stacks that one thread goes between when the program says so. A fiber has a stack for our code and, in a 32-bit
// program, one more for the program's code. What the thread block says about the stack goes along with it.
// shortcut: a fiber that has run stays on its thread, and DeleteFiber does not call the fiber local storage's cleanup
// shortcut: in 64-bit programs GetCurrentFiber() and GetFiberData() do not work. They read gs:[0x20] directly, which is macOS's
#include "engine.h"

typedef struct Fiber {
  u8 *block;                 // what the program holds: its parameter first
  void *fn; Thread *home;    // home: the thread that ran it
  u64 sp; u8 *stack; u64 size; // our stack. A thread that turned itself into a fiber keeps its own: size is 0
  u64 seh, base, limit; void *fls[128];
  u32 esp, seh32, base32, limit32; u64 stack32, size32, host_sp; struct Frame *frames; struct Result *regs; // 32-bit programs only
} Fiber;

// Goes to another stack. The registers that a function must keep stay on the one that is left. ms_abi's own are saved by the caller.
void switch_stacks(u64 *from, u64 to);
__asm__(".text\n.globl _switch_stacks\n_switch_stacks:\n pushq %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n"
  " movq %rsp,(%rdi)\n movq %rsi,%rsp\n popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n ret\n");

static Fiber *fiber_of(const void *block) { return block ? (Fiber *)*(const u64 *)((const u8 *)block + 8) : NULL; }
static void name_current(Thread *t, const u8 *block) { // GetCurrentFiber() and GetFiberData() read this themselves, with fs:[0x10]
  if (is32) ((u32 *)t->teb32)[4] = (u32)(u64)block;
}
static Fiber *new_fiber(u64 parameter) {
  Fiber *f = need(calloc(1, sizeof *f)); f->block = need(mem_alloc(16, 1)); putp(f->block, 0, parameter); *(u64 *)(f->block + 8) = (u64)f; return f;
}
static void slots(void **to, void *const *from) { for (int i = 0; i < 128; i++) if (fiber_slot[i]) to[i] = from[i]; }
static void keep(Thread *t, Fiber *f) {
  f->seh = t->teb.seh; f->base = t->teb.stack_base; f->limit = t->teb.stack_limit; slots(f->fls, t->fls);
  if (!is32) return;
  u32 *w = (u32 *)t->teb32; f->seh32 = w[0]; f->base32 = w[1]; f->limit32 = w[2]; f->esp = t->esp; f->stack32 = t->stack32; f->size32 = t->stack32_size;
  f->host_sp = t->host_sp; f->frames = t->frames; f->regs = t->regs;
}
static void take(Thread *t, const Fiber *f) {
  t->teb.seh = f->seh; t->teb.stack_base = f->base; t->teb.stack_limit = f->limit; slots(t->fls, f->fls);
  if (!is32) return;
  u32 *w = (u32 *)t->teb32; w[0] = f->seh32; w[1] = f->base32; w[2] = f->limit32; t->esp = f->esp; t->stack32 = f->stack32; t->stack32_size = f->size32;
  t->host_sp = f->host_sp; t->frames = f->frames; t->regs = f->regs;
}
static void change(Thread *t, Fiber *to) {
  Fiber *from = t->fiber;
  if (to->home && to->home != t) die("this program moves a fiber to another thread, which is not supported yet");
  to->home = t; keep(t, from); take(t, to); t->fiber = to; name_current(t, to->block);
  switch_stacks(&from->sp, to->sp);
  if (t->leaving) { t->leaving = 0; end_thread(t->exit_code); } // a fiber ended the thread, which must happen on its own stack
}
static void begin(void) { // the first thing on a new fiber's stack
  Fiber *f = self->fiber; CALL(f->fn, getp(f->block, 0)); end_thread(0); // a fiber that returns ends its thread
}
void fiber_end(u32 code) { // from end_thread()
  Thread *t = self; if (!t->fiber || t->fiber == t->first_fiber) return;
  t->exit_code = code; t->leaving = 1; change(t, t->first_fiber);
}

static void *WIN ConvertThreadToFiber_(void *parameter) {
  Thread *t = self; if (t->fiber) { last_error = 1280; return NULL; }
  Fiber *f = new_fiber((u64)parameter); f->home = t; t->fiber = t->first_fiber = f; name_current(t, f->block); return f->block;
}
static u32 WIN ConvertFiberToThread_(void) {
  Thread *t = self; if (!t->fiber) return fail(1281);
  if (t->fiber != t->first_fiber) return fail(50); // shortcut: only the fiber that the thread began as can become it again
  mem_free(t->fiber->block); free(t->fiber); t->fiber = t->first_fiber = NULL; name_current(t, NULL); return 1;
}
static void *WIN CreateFiber_(u64 wanted, void *fn, void *parameter) {
  u64 size = wanted < 1u << 20 ? 1u << 20 : wanted > 64u << 20 ? 64u << 20 : (wanted + 65535) & ~65535ull;
  u64 own = is32 ? 1u << 20 : size; u8 *stack = mmap(NULL, own, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0), *low = NULL; // is32: our code's only
  if (stack == MAP_FAILED || mprotect(stack, PAGE, PROT_NONE)) { if (stack != MAP_FAILED) munmap(stack, own); last_error = 8; return NULL; }
  if (is32) {
    low = (u8 *)low_map(0, size, PROT_READ | PROT_WRITE); if (!low) { munmap(stack, own); last_error = 8; return NULL; }
    mprotect(low, PAGE, PROT_NONE);
  }
  Fiber *f = new_fiber((u64)parameter); f->fn = fn; f->stack = stack; f->size = own;
  f->base = (u64)stack + own; f->limit = (u64)stack + PAGE; // the thread block's numbers
  if (is32) { f->stack32 = (u64)low; f->size32 = size; f->seh32 = ~0u; f->base32 = (u32)((u64)low + size); f->limit32 = (u32)(u64)low; f->esp = (u32)((u64)low + size - 64); }
  u64 *top = (u64 *)(stack + own); top[-2] = (u64)begin; f->sp = (u64)(top - 8); // six kept registers, zero, then where to go
  return f->block;
}
static void WIN SwitchToFiber_(void *block) {
  Thread *t = self; Fiber *to = fiber_of(block); if (!t->fiber || !to || to == t->fiber) return;
  change(t, to);
}
static void WIN DeleteFiber_(void *block) {
  Thread *t = self; Fiber *f = fiber_of(block); if (!f) return;
  if (f == t->fiber) end_thread(0);
  if (!f->size) return; // a thread's own: it goes with the thread
  munmap(f->stack, f->size); if (f->stack32) low_unmap(f->stack32, f->size32);
  mem_free(f->block); free(f);
}

static u32 WIN IsThreadAFiber_(void) { return self->fiber != NULL; }
#define F(n) {#n, (void *)n##_, #n "_"}
const Export fiber_exports[] = {F(IsThreadAFiber), F(ConvertThreadToFiber), F(ConvertFiberToThread), F(CreateFiber), F(SwitchToFiber), F(DeleteFiber), {NULL, NULL, NULL}};
