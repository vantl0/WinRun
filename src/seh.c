// Windows exceptions: raising, searching the stack for a handler, unwinding, and turning crashes into exceptions.
// Follows the x64 exception handling format that Microsoft documents (UNWIND_INFO, scope tables).
#include "engine.h"
#include <signal.h>
#include <sys/ucontext.h>

typedef struct Rec { u32 code, flags; struct Rec *next; u64 address; u32 n, pad; u64 info[15]; } Rec;
_Static_assert(sizeof(Rec) == 152, "EXCEPTION_RECORD");
typedef struct { _Alignas(16) u8 raw[1232]; } Ctx; // CONTEXT
#define REGS(c) ((u64 *)((c)->raw + 0x78)) // rax rcx rdx rbx rsp rbp rsi rdi r8-r15 rip
#define SP(c) REGS(c)[4]
#define PC(c) REGS(c)[16]
#define XMM(c, i) ((c)->raw + 0x1A0 + 16 * (i))
typedef struct { Rec *rec; Ctx *ctx; } Pointers;
typedef struct { u64 pc, base; const u32 *fn; u64 frame, target; Ctx *ctx; void *handler, *data, *history; u32 scope, pad; } Dispatcher;
typedef i32 WIN (*Handler)(Rec *, u64, Ctx *, Dispatcher *);
enum { NONCONTINUABLE = 1, UNWINDING = 2, EXIT_UNWIND = 4, NESTED = 0x10, TARGET_UNWIND = 0x20, COLLIDED = 0x40 };

// Our own code has no Windows unwind data. When it calls back into a program, a bridge on the stack says where the search goes on.
// The bridge of a C++ catch block also holds what was caught, and the state its function is in while the block runs (as Dispatcher.scope, +2).
struct Bridge { struct Bridge *prev; Ctx ctx; Dispatcher *running; const Rec *caught; u32 scope; };
static void push(struct Bridge *b, const Ctx *c, Dispatcher *running) { b->prev = self->bridge; b->ctx = *c; b->running = running; b->caught = NULL; b->scope = 0; self->bridge = b; }
static u64 WIN cxx_catch(Rec *rec); static void cxx_leave(const struct Bridge *b, const Rec *flying);
static struct Bridge *cross(Ctx *c) { for (struct Bridge *b = self->bridge; b; b = b->prev) if ((u64)b >= SP(c)) { *c = b->ctx; return b; } return NULL; }

__attribute__((naked)) static void WIN capture(void) { // RtlCaptureContext(rcx = context)
  __asm__("movq %rax,0x78(%rcx)\n movq %rcx,0x80(%rcx)\n movq %rdx,0x88(%rcx)\n movq %rbx,0x90(%rcx)\n leaq 8(%rsp),%rax\n movq %rax,0x98(%rcx)\n movq %rbp,0xA0(%rcx)\n movq %rsi,0xA8(%rcx)\n movq %rdi,0xB0(%rcx)\n movq %r8,0xB8(%rcx)\n movq %r9,0xC0(%rcx)\n movq %r10,0xC8(%rcx)\n movq %r11,0xD0(%rcx)\n movq %r12,0xD8(%rcx)\n movq %r13,0xE0(%rcx)\n movq %r14,0xE8(%rcx)\n movq %r15,0xF0(%rcx)\n"
          "movq (%rsp),%rax\n movq %rax,0xF8(%rcx)\n pushfq\n popq %rax\n movl %eax,0x44(%rcx)\n movl $0x10000F,0x30(%rcx)\n stmxcsr 0x34(%rcx)\n fxsave 0x100(%rcx)\n movq 0x78(%rcx),%rax\n ret");
}
__attribute__((naked, noreturn)) static void restore(const Ctx *c) { // goes on running at the saved place
  __asm__("fxrstor 0x100(%rdi)\n movq 0x98(%rdi),%rax\n movq 0xF8(%rdi),%rdx\n movq %rdx,-8(%rax)\n movq 0xB0(%rdi),%rdx\n movq %rdx,-16(%rax)\n movl 0x44(%rdi),%edx\n movq %rdx,-24(%rax)\n"
          "movq 0x78(%rdi),%rax\n movq 0x80(%rdi),%rcx\n movq 0x88(%rdi),%rdx\n movq 0x90(%rdi),%rbx\n movq 0xA0(%rdi),%rbp\n movq 0xA8(%rdi),%rsi\n movq 0xB8(%rdi),%r8\n movq 0xC0(%rdi),%r9\n movq 0xC8(%rdi),%r10\n movq 0xD0(%rdi),%r11\n movq 0xD8(%rdi),%r12\n movq 0xE0(%rdi),%r13\n movq 0xE8(%rdi),%r14\n movq 0xF0(%rdi),%r15\n"
          "movq 0x98(%rdi),%rsp\n leaq -24(%rsp),%rsp\n popfq\n popq %rdi\n ret");
}
// Enters a C function as fn(context of the Windows caller, first four arguments, fifth argument).
#define ENTER(fn) "subq $0x4E8,%rsp\n movq %rcx,0x80(%rsp)\n  movq %rax,0x78(%rsp)\n movq %rdx,0x88(%rsp)\n movq %rbx,0x90(%rsp)\n movq %rbp,0xA0(%rsp)\n movq %rsi,0xA8(%rsp)\n movq %rdi,0xB0(%rsp)\n movq %r8,0xB8(%rsp)\n movq %r9,0xC0(%rsp)\n movq %r10,0xC8(%rsp)\n movq %r11,0xD0(%rsp)\n movq %r12,0xD8(%rsp)\n movq %r13,0xE0(%rsp)\n movq %r14,0xE8(%rsp)\n movq %r15,0xF0(%rsp)\n" \
  "leaq 0x4F0(%rsp),%rax\n movq %rax,0x98(%rsp)\n movq 0x4E8(%rsp),%rax\n movq %rax,0xF8(%rsp)\n movl $0x202,0x44(%rsp)\n movl $0x10000F,0x30(%rsp)\n stmxcsr 0x34(%rsp)\n fxsave 0x100(%rsp)\n cld\n" \
  "movq %rsp,%rdi\n movq 0x80(%rsp),%rsi\n movq %r8,%rcx\n movq %r9,%r8\n movq 0x510(%rsp),%r9\n call _" #fn "\n"
#define WITH_CONTEXT(name, fn) __attribute__((naked)) static void WIN name(void) { __asm__(ENTER(fn) "ud2"); }
// The same for a function that returns: rsi, rdi and xmm6-xmm15 are the program's.
#define BRIDGED(name, fn) __attribute__((naked)) static void WIN name(void) { \
  __asm__(ENTER(fn) "movq 0xA8(%rsp),%rsi\n movq 0xB0(%rsp),%rdi\n movups 0x200(%rsp),%xmm6\n movups 0x210(%rsp),%xmm7\n movups 0x220(%rsp),%xmm8\n movups 0x230(%rsp),%xmm9\n movups 0x240(%rsp),%xmm10\n movups 0x250(%rsp),%xmm11\n movups 0x260(%rsp),%xmm12\n movups 0x270(%rsp),%xmm13\n movups 0x280(%rsp),%xmm14\n movups 0x290(%rsp),%xmm15\n addq $0x4E8,%rsp\n ret"); }

static const u32 *lookup(u64 pc, u64 *base) {
  Module *m = module_at(pc); *base = 0; if (!m) return NULL;
  *base = (u64)m->base; u32 rva = (u32)(pc - *base); const u32 *t = (const u32 *)(m->base + m->pdata);
  for (u32 a = 0, b = m->pdata_size / 12; a < b;) { u32 i = (a + b) / 2; const u32 *f = t + 3 * i; if (rva < f[0]) b = i; else if (rva >= f[1]) a = i + 1; else return f[2] & 1 ? (const u32 *)(*base + (f[2] & ~1u)) : f; }
  return NULL;
}

// Moves the context from inside a function to its caller. Returns the function's handler of the wanted type (1 exception, 2 unwind).
// shortcut: a crash inside the last instructions of a function (its epilogue) is unwound wrongly. Windows decodes those instructions.
static void *unwind(u32 type, u64 base, u64 pc, const u32 *f, Ctx *c, void **data, u64 *frame) {
  u64 *r = REGS(c); int machine = 0; void *handler = NULL; *frame = SP(c);
  if (f) {
    u32 off = (u32)(pc - base - f[0]);
    for (int first = 1;; first = 0) {
      const u8 *u = (const u8 *)(base + f[2]); const u16 *code = (const u16 *)(u + 4); u32 flags = u[0] >> 3, n = u[2], reg = u[3] & 15, at = u[3] >> 4;
      if (first && reg) for (u32 i = 0; i < n; i++) if ((code[i] >> 8 & 15) == 3) { if (off >= (code[i] & 0xFFu)) *frame = r[reg] - at * 16; break; }
      for (u32 i = 0; i < n;) {
        u32 op = code[i] >> 8 & 15, k = code[i] >> 12, run = !first || off >= (code[i] & 0xFFu), big = i + 2 < n + 1 ? code[i + 1] : 0, far = op == 1 || op == 5 || op == 9 ? (i + 2 < n ? big | (u32)code[i + 2] << 16 : 0) : 0;
        static const u8 slots[] = {1, 2, 1, 1, 2, 3, 1, 2, 2, 3, 1}; u32 size = op > 10 ? 1 : op == 1 && k ? 3 : slots[op]; i += size; if (!run) continue;
        switch (op) {
          case 0: r[k] = *(u64 *)SP(c); SP(c) += 8; break;
          case 1: SP(c) += k ? far : big * 8; break;
          case 2: SP(c) += k * 8 + 8; break;
          case 3: SP(c) = r[reg] - at * 16; break;
          case 4: r[k] = *(u64 *)(*frame + big * 8); break;
          case 5: r[k] = *(u64 *)(*frame + far); break;
          case 8: memcpy(XMM(c, k), (void *)(*frame + big * 16), 16); break;
          case 9: memcpy(XMM(c, k), (void *)(*frame + far), 16); break;
          case 10: { u64 *m = (u64 *)(SP(c) + k * 8); PC(c) = m[0]; SP(c) = m[3]; machine = 1; break; }
          default: break;
        }
      }
      const u32 *rest = (const u32 *)(code + ((n + 1) & ~1u));
      if (flags & 4) { f = rest; continue; } // continued in another entry
      if (flags & type && (!first || off >= u[1])) { handler = (void *)(base + rest[0]); *data = (void *)(rest + 1); }
      break;
    }
  }
  if (!machine) { PC(c) = *(u64 *)SP(c); SP(c) += 8; }
  return handler;
}

static u32 WIN (*top_filter)(Pointers *); static u32 WIN (*vectored[16])(Pointers *); static pthread_mutex_t vec_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 WIN (*continued[16])(Pointers *); // told that the program goes on after all, until one of them agrees
static const char *reason(u32 code) {
  switch (code) { case 0xC0000005: return "it used memory it may not use"; case 0xC0000094: return "it divided by zero"; case 0xC000001D: return "it ran an invalid instruction"; case 0x80000003: return "it hit a breakpoint"; case 0xC00000FD: return "it ran out of stack"; case 0xE06D7363: return "it threw a C++ exception that nothing caught"; default: return "an exception was not handled"; }
}
__attribute__((noreturn)) static void not_handled(u32 code, u64 address) {
  Module *m = module_at(address); flush_all(); restore_console(); char msg[300]; snprintf(msg, sizeof msg, "the Windows program crashed: %s (code %#x at %s+%#llx)", reason(code), code, m ? strrchr(m->path, '/') + 1 : "?", (unsigned long long)(address - (m ? (u64)m->base : 0)));
  fprintf(stderr, "WinRun: %s\n", msg); if (alerts) message_box(msg, "WinRun", 0x10);
  finish(code);
}
static void go_on(Pointers *p) { for (int i = 0; i < 16; i++) if (continued[i] && continued[i](p) == ~0u) break; }
__attribute__((noreturn)) static void unhandled(Rec *rec, Ctx *ctx) {
  Pointers p = {rec, ctx}; if (top_filter) { u32 r = top_filter(&p); if (r == ~0u) { go_on(&p); restore(ctx); } if (r == 1) finish(rec->code); }
  not_handled(rec->code, rec->address);
}

__attribute__((noreturn)) static void dispatch(Rec *rec, Ctx *ctx) {
  Pointers p = {rec, ctx}; for (int i = 0; i < 16; i++) if (vectored[i] && vectored[i](&p) == ~0u) { go_on(&p); restore(ctx); }
  struct Bridge b; push(&b, ctx, NULL); Ctx c = *ctx; u32 scope = 0;
  for (int depth = 0; depth < 1000000; depth++) {
    u64 base, pc = PC(&c), before = SP(&c), frame; void *data = NULL; if (!module_at(pc)) { struct Bridge *x = cross(&c); if (!x) break; scope = x->scope; continue; }
    const u32 *f = lookup(pc, &base); void *h = unwind(1, base, pc, f, &c, &data, &frame); if (SP(&c) <= before) break;
    Dispatcher d = {.pc = pc, .base = base, .fn = f, .frame = frame, .ctx = &c, .handler = h, .data = data, .scope = scope}; scope = 0;
    if (!h) continue;
    i32 r = ((Handler)h)(rec, frame, ctx, &d);
    if (r == 0) { if (rec->flags & NONCONTINUABLE) die("the program tried to go on after an exception that does not allow it"); self->bridge = b.prev; restore(ctx); }
    if (r == 2) rec->flags |= NESTED;
  }
  unhandled(rec, ctx);
}

__attribute__((used, noreturn)) void seh_raise(Ctx *ctx, u32 code, u32 flags, u32 n, const u64 *args, void *unused) {
  Rec rec = {.code = code, .flags = flags & NONCONTINUABLE, .address = PC(ctx), .n = args ? n > 15 ? 15 : n : 0}; if (args) memcpy(rec.info, args, rec.n * 8); dispatch(&rec, ctx);
}
__attribute__((used, noreturn)) void seh_raise_record(Ctx *ctx, Rec *r, void *a, void *b, void *c, void *d) { r->address = PC(ctx); dispatch(r, ctx); }

__attribute__((noreturn)) static void resume(Ctx *c, Rec *rec) { // RtlRestoreContext
  if (rec && rec->code == 0x80000026 && rec->n) { // longjmp: the registers come from the jump buffer
    const u64 *j = (const u64 *)rec->info[0]; u64 *r = REGS(c); r[3] = j[1]; r[4] = j[2]; r[5] = j[3]; r[6] = j[4]; r[7] = j[5]; memcpy(r + 12, j + 6, 32); r[16] = j[10]; memcpy(c->raw + 0x118, j + 11, 4); memcpy(XMM(c, 6), j + 12, 160);
  } else if (rec && rec->code == 0x80000029 && rec->n) { // C++ catch: the block runs on top of the old stack and returns where to go on
    while (self->bridge && (u64)self->bridge < SP(c)) self->bridge = self->bridge->prev; // those are left for good
    struct Bridge b; push(&b, c, NULL); if (rec->info[0] == (u64)cxx_catch) { b.caught = rec; b.scope = (u32)rec->info[7]; }
    PC(c) = ((u64 WIN (*)(Rec *))rec->info[0])(rec); self->bridge = b.prev;
  }
  while (self->bridge && (u64)self->bridge < SP(c)) self->bridge = self->bridge->prev;
  restore(c);
}

__attribute__((used, noreturn)) void seh_unwind(Ctx *ctx, u64 target, u64 ip, Rec *rec, u64 result, Ctx *original) {
  Rec own = {.code = 0xC0000027, .address = PC(ctx)}; if (!rec) rec = &own;
  rec->flags |= UNWINDING | (target ? 0 : EXIT_UNWIND); Ctx cur = *ctx, next; u32 scope = 0;
  for (int depth = 0; depth < 1000000; depth++) {
    u64 base, pc = PC(&cur), before = SP(&cur), frame; void *data = NULL;
    if (!module_at(pc)) { struct Bridge *b = cross(&cur); if (!b) break; scope = b->caught ? b->scope : b->running ? b->running->scope : 0; if (b->caught) cxx_leave(b, rec); continue; } // an unwind that was interrupted goes on after the block it was running
    const u32 *f = lookup(pc, &base); next = cur; void *h = unwind(2, base, pc, f, &next, &data, &frame); if (SP(&next) <= before || (target && frame > target)) break;
    if (h) {
      if (frame == target) rec->flags |= TARGET_UNWIND;
      Dispatcher d = {.pc = pc, .base = base, .fn = f, .frame = frame, .target = ip, .ctx = &cur, .handler = h, .data = data, .scope = scope};
      struct Bridge b; push(&b, &cur, &d); ((Handler)h)(rec, frame, &cur, &d); self->bridge = b.prev; rec->flags &= ~(u32)(TARGET_UNWIND | COLLIDED);
    }
    scope = 0;
    if (target && frame == target) { REGS(&cur)[0] = result; if (rec->code != 0x80000029) PC(&cur) = ip; resume(&cur, rec); }
    cur = next;
  }
  if (!target) finish(rec->code);
  die("the program's exception data is damaged");
}
WITH_CONTEXT(raise_exception, seh_raise)
WITH_CONTEXT(raise_record, seh_raise_record)
WITH_CONTEXT(unwind_ex, seh_unwind)
__attribute__((used, noreturn)) void seh_unwind4(Ctx *ctx, u64 target, u64 ip, Rec *rec, u64 result, void *unused) { seh_unwind(ctx, target, ip, rec, result, NULL); }
WITH_CONTEXT(unwind_4, seh_unwind4)

// __try/__except/__finally in C programs.
static i32 WIN __C_specific_handler_(Rec *rec, u64 frame, Ctx *ctx, Dispatcher *d) {
  typedef struct { u32 begin, end, handler, target; } Scope; const u32 *data = d->data; const Scope *s = (const Scope *)(data + 1); u32 n = data[0], pc = (u32)(d->pc - d->base);
  for (u32 i = d->scope; i < n; i++) {
    if (pc < s[i].begin || pc >= s[i].end) continue;
    if (rec->flags & (UNWINDING | EXIT_UNWIND)) {
      u32 t = (u32)(d->target - d->base);
      if (rec->flags & TARGET_UNWIND && ((t >= s[i].begin && t < s[i].end) || (s[i].target && t == s[i].target))) return 1; // from here on the block is not being left
      if (!s[i].target) { d->scope = i + 1; ((void WIN (*)(u8, u64))(d->base + s[i].handler))(1, frame); }
    } else if (s[i].target) {
      Pointers p = {rec, ctx}; i32 r = s[i].handler == 1 ? 1 : ((i32 WIN (*)(Pointers *, u64))(d->base + s[i].handler))(&p, frame);
      if (r < 0) return 0;
      if (r > 0) ((void WIN (*)(u64, u64, Rec *, u64, Ctx *, void *))(void *)unwind_ex)(frame, d->base + s[i].target, rec, rec->code, ctx, NULL);
    }
  }
  return 1;
}

// ---------- C++ exceptions, as programs built with Microsoft's compiler expect them ----------
// Each function brings a table of states, of what to destroy when a state is left, and of try blocks with their catch blocks.
// 64-bit programs give places relative to the image, 32-bit programs give whole addresses, so their base is 0.
enum { CXX = 0xE06D7363, CXX_MAGIC = 0x19930520, CATCHING = 0x80000029 };
typedef struct { u32 magic; i32 states; u32 undo, tries, try_map, ips, ip_map, help, es, flags; } Func; // 32-bit programs have no help
typedef struct { i32 to; u32 action; } Undo;
typedef struct { i32 low, high, catch_high, n; u32 handlers; } Try;
typedef struct { u32 adjectives, type; i32 object; u32 code, frame; } Catch; // 32-bit programs have no frame
typedef struct { u32 attributes, destroy, forward, types; } Thrown;
typedef struct { u32 properties, type; i32 mdisp, pdisp, vdisp; u32 size, copy; } Catchable;
typedef struct { u32 ip; i32 state; } Ip;

// A constructor or destructor of the program.
static void member(u64 fn, u64 object, u64 from, u32 flag) { if (is32) CALL(member32, fn, object, from, flag); else CALL(fn, object, from, flag); }
// The part of the thrown object that has the type the catch block asks for.
static u8 *part_of(u8 *p, const Catchable *c) {
  u8 *r = p + c->mdisp; if (c->pdisp >= 0) r += c->pdisp + *(i32 *)(getp(p + c->pdisp, 0) + c->vdisp); // a virtual base
  return r;
}
// Which of the thrown object's types does this catch block take? NULL: none of them.
static const Catchable *takes(const Catch *h, u64 base, const Thrown *t, u64 tbase) {
  if ((t->attributes & 1 && !(h->adjectives & 1)) || (t->attributes & 2 && !(h->adjectives & 2))) return NULL; // const and volatile stay so
  const u32 *list = (const u32 *)(tbase + t->types); u32 name = is32 ? 8 : 16;
  for (u32 i = 0; i < list[0]; i++) { const Catchable *c = (const Catchable *)(tbase + list[1 + i]);
    if (c->properties & 2 && !(h->adjectives & 8)) continue;
    if (!strcmp((const char *)(base + h->type) + name, (const char *)(tbase + c->type) + name)) return c; }
  return NULL;
}
static int catches_all(const Catch *h, u64 base) { return !h->type || !((const char *)(base + h->type))[is32 ? 8 : 16]; }
// Fills the catch block's variable from the thrown object.
static void fill(u8 *to, const Catch *h, u8 *object, const Catchable *c, u64 tbase) {
  if (h->adjectives & 8) { putp(to, 0, (u64)part_of(object, c)); return; } // a reference
  if (c->properties & 1) { memcpy(to, object, c->size); if (c->size == (is32 ? 4 : 8) && getp(to, 0)) putp(to, 0, (u64)part_of((u8 *)getp(to, 0), c)); return; } // a number or a pointer
  if (!c->copy) memcpy(to, part_of(object, c), c->size); else member(tbase + c->copy, (u64)to, (u64)part_of(object, c), c->properties >> 2 & 1);
}
static void destroy(u64 object, u64 thrown, u64 tbase) { const Thrown *t = (const Thrown *)thrown; if (object && t && t->destroy) member(tbase + t->destroy, object, 0, 0); }

// The catch record: [0] cxx_catch, [1] state to unwind the function to, [2] the catch block, [3] the function's variables,
// [4] the object, [5] its Thrown, [6] the base of that, [7] the function's state while the block runs, +2.
static u64 object_of(const Rec *r) { return !r ? 0 : r->code == CXX ? r->info[1] : r->code == CATCHING && r->info[0] == (u64)cxx_catch ? r->info[4] : 0; }
// A catch block is over, and its exception dies, unless a block further out or the exception now in flight still has it.
static void cxx_leave(const struct Bridge *b, const Rec *flying) {
  const Rec *c = b->caught; if (!c->info[4] || c->info[4] == object_of(flying)) return;
  for (const struct Bridge *o = b->prev; o; o = o->prev) if (o->caught && o->caught->info[4] == c->info[4]) return;
  destroy(c->info[4], c->info[5], c->info[6]);
}
static u64 WIN cxx_catch(Rec *rec) {
  u64 next = ((u64 WIN (*)(u64, u64))rec->info[2])(rec->info[2], rec->info[3]); // returns where the function goes on
  cxx_leave(self->bridge, NULL); return next;
}

__attribute__((used, noreturn)) void seh_cxx_throw(Ctx *ctx, u64 object, u64 info) {
  u64 args[4] = {CXX_MAGIC, object, info, 0};
  if (!object && !info) { // "throw;" passes on what the innermost catch block has
    struct Bridge *b = self->bridge; while (b && !b->caught) b = b->prev; if (!b) die("the program passed on a C++ exception outside a catch block");
    args[1] = b->caught->info[4]; args[2] = b->caught->info[5]; args[3] = b->caught->info[6];
  } else { Module *m = module_at(info); args[3] = m ? (u64)m->base : 0; }
  seh_raise(ctx, CXX, NONCONTINUABLE, 4, args, NULL);
}
WITH_CONTEXT(cxx_throw, seh_cxx_throw)

static i32 state_at(u64 base, const Func *f, u64 pc) { const Ip *ip = (const Ip *)(base + f->ip_map); i32 s = -1; for (u32 i = 0; i < f->ips && ip[i].ip <= pc - base; i++) s = ip[i].state; return s; }
static i32 WIN cxx_frame(Rec *rec, u64 frame, Ctx *ctx, Dispatcher *d) {
  const Func *f = (const Func *)(d->base + *(const u32 *)d->data); const Try *tries = (const Try *)(d->base + f->try_map); const Undo *undo = (const Undo *)(d->base + f->undo);
  const Try *inside = NULL; u64 locals = frame; // a catch block is a function of its own that works on its parent's variables
  for (u32 i = 0; i < f->tries && !inside; i++) { const Catch *h = (const Catch *)(d->base + tries[i].handlers); for (i32 k = 0; k < tries[i].n; k++) if (h[k].code == d->fn[0]) { inside = &tries[i]; locals = *(u64 *)(frame + h[k].frame); break; } }
  i32 state = d->scope ? (i32)d->scope - 2 : state_at(d->base, f, d->pc);
  if (rec->flags & (UNWINDING | EXIT_UNWIND)) {
    i32 to = inside ? inside->high : -1; if (rec->flags & TARGET_UNWIND) to = rec->code == CATCHING && rec->info[0] == (u64)cxx_catch ? (i32)rec->info[1] : state_at(d->base, f, d->target);
    while (state > to && state < f->states) { const Undo *u = &undo[state]; state = u->to; d->scope = (u32)(state + 2); if (u->action) ((void WIN (*)(u64, u64))(d->base + u->action))(d->base + u->action, locals); }
    return 1;
  }
  int cxx = rec->code == CXX && rec->n >= 3; if (!cxx && f->magic >= CXX_MAGIC + 2 && f->flags & 1) return 1; // built so that catch(...) takes C++ exceptions only
  for (u32 i = 0; i < f->tries; i++) {
    const Try *t = &tries[i]; if (state < t->low || state > t->high || (inside && t->low <= inside->high)) continue; // inside a catch block, only the try blocks in it
    const Catch *h = (const Catch *)(d->base + t->handlers);
    for (i32 k = 0; k < t->n; k++) {
      const Catchable *c = NULL; if (!catches_all(&h[k], d->base) && !(cxx && (c = takes(&h[k], d->base, (const Thrown *)rec->info[2], rec->info[3])))) continue;
      if (c && h[k].object) fill((u8 *)locals + h[k].object, &h[k], (u8 *)rec->info[1], c, rec->info[3]);
      Rec go = {.code = CATCHING, .n = 8, .info = {(u64)cxx_catch, (u64)t->low, d->base + h[k].code, locals, cxx ? rec->info[1] : 0, cxx ? rec->info[2] : 0, cxx ? rec->info[3] : 0, (u64)(undo[t->low].to + 2)}};
      ((void WIN (*)(u64, u64, Rec *, u64, Ctx *, void *))(void *)unwind_ex)(frame, d->pc, &go, 0, ctx, NULL);
    }
  }
  return 1;
}
static void WIN terminate_(void) { die("the program gave up after a C++ exception"); }
static void WIN type_info_gone_(void *self_) { }
static void WIN type_info_gone32_(void) { }

// An exception in the program's compare function may end the sort. shortcut: other callbacks from our code cannot be left this way.
typedef i32 WIN (*Compare)(const void *, const void *); static int compare(void *f, const void *a, const void *b) { return ((Compare)f)(a, b); }
__attribute__((used)) void seh_qsort(Ctx *ctx, void *p, u64 n, u64 size, void *f, u64 unused) { struct Bridge b; push(&b, ctx, NULL); qsort_r(p, n, size, f, compare); self->bridge = b.prev; }
__attribute__((used)) void *seh_bsearch(Ctx *ctx, const void *key, const u8 *p, u64 n, u64 size, Compare f) {
  struct Bridge b; push(&b, ctx, NULL); void *r = NULL;
  for (u64 lo = 0, hi = n; lo < hi && !r;) { u64 m = (lo + hi) / 2; i32 c = f(key, p + m * size); if (!c) r = (void *)(p + m * size); else if (c < 0) hi = m; else lo = m + 1; }
  self->bridge = b.prev; return r;
}
BRIDGED(sort, seh_qsort)
BRIDGED(search, seh_bsearch)

static void *WIN RtlLookupFunctionEntry_(u64 pc, u64 *base, void *history) { return (void *)lookup(pc, base); }
static void *WIN RtlVirtualUnwind_(u32 type, u64 base, u64 pc, const u32 *f, Ctx *c, void **data, u64 *frame, void *pointers) { return unwind(type, base, pc, f, c, data, frame); }
static void WIN RtlRestoreContext_(Ctx *c, Rec *rec) { Ctx copy = *c; resume(&copy, rec); }
static u8 *WIN RtlPcToFileHeader_(u64 pc, u8 **base) { Module *m = module_at(pc); return *base = m ? m->base : NULL; }
static void *WIN SetUnhandledExceptionFilter_(void *f) { void *old = (void *)top_filter; top_filter = f; return old; }
static u32 WIN UnhandledExceptionFilter_(Pointers *p) { fflush(stdout); const Rec *r = p ? (const Rec *)getp(p, 0) : NULL; fprintf(stderr, "WinRun: the Windows program stopped because of an internal error (code %#x)\n", r ? r->code : 0); return 1; }
static void *add_handler(u32 WIN (**list)(Pointers *), u32 first, void *f) {
  pthread_mutex_lock(&vec_lock); int i = 0; while (i < 16 && list[i]) i++; if (i == 16) { pthread_mutex_unlock(&vec_lock); return NULL; }
  if (first) { memmove(list + 1, list, (size_t)i * 8); i = 0; } list[i] = f; pthread_mutex_unlock(&vec_lock); return f;
}
static u32 remove_handler(u32 WIN (**list)(Pointers *), void *f) { u32 r = 0; pthread_mutex_lock(&vec_lock); for (int i = 0; i < 16 && !r; i++) if (list[i] == f) { memmove(list + i, list + i + 1, (size_t)(15 - i) * 8); list[15] = NULL; r = 1; } pthread_mutex_unlock(&vec_lock); return r; }
static void *WIN AddVectoredExceptionHandler_(u32 first, void *f) { return add_handler(vectored, first, f); }
static void *WIN AddVectoredContinueHandler_(u32 first, void *f) { return add_handler(continued, first, f); }
static u32 WIN RemoveVectoredExceptionHandler_(void *f) { return remove_handler(vectored, f); }
static u32 WIN RemoveVectoredContinueHandler_(void *f) { return remove_handler(continued, f); }
static void **WIN __current_exception_(void) { return &self->exception; }
static void **WIN __current_exception_context_(void) { return &self->exception_context; }

// ---------- crashes ----------
#define ALT_SIZE 65536
typedef struct { Rec rec; Ctx ctx; } Fault;
__attribute__((noreturn)) static void after_crash(Fault *f) { Fault copy = *f; dispatch(&copy.rec, &copy.ctx); }

// Go reads the time straight from the page Windows shares with every program. Its place is taken at the start; it gets its contents,
// and a thread that keeps them current, when a program first reads it.
#define SHARED ((u8 *)0x7FFE0000)
static int shared_state = -1; // 0 reserved, 1 being filled, 2 in use, -1 the place is not ours
static void put_time(u8 *at, u64 v) { u32 *w = (u32 *)at, high = (u32)(v >> 32); __atomic_store_n(w + 2, high, __ATOMIC_RELEASE); __atomic_store_n(w, (u32)v, __ATOMIC_RELEASE); __atomic_store_n(w + 1, high, __ATOMIC_RELEASE); } // a reader takes the high half before and after the low one
static void shared_time(void) {
  struct timespec t; clock_gettime(CLOCK_REALTIME, &t); u64 up = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
  put_time(SHARED + 8, up / 100); put_time(SHARED + 0x14, (u64)(t.tv_sec + 11644473600) * 10000000 + (u64)t.tv_nsec / 100); put_time(SHARED + 0x320, up / 1000000);
}
static void *shared_clock(void *unused) { for (;;) { usleep(1000); shared_time(); } return NULL; } // shortcut: wakes every millisecond for as long as the program runs
static int shared_page(u64 at) { // a program touched it: true if it can try again
  if (at - (u64)SHARED >= 4096 || shared_state < 0) return 0;
  int none = 0; if (!__atomic_compare_exchange_n(&shared_state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { while (__atomic_load_n(&shared_state, __ATOMIC_ACQUIRE) == 1) sched_yield(); return 1; }
  mprotect(SHARED, 4096, PROT_READ | PROT_WRITE);
  *(u32 *)(SHARED + 4) = 1 << 24; *(u32 *)(SHARED + 0x260) = 19045; *(u32 *)(SHARED + 0x264) = 1; SHARED[0x268] = 1; *(u32 *)(SHARED + 0x26C) = 10; // ticks are milliseconds; Windows 10
  shared_time(); pthread_t thread; if (!pthread_create(&thread, NULL, shared_clock, NULL)) pthread_detach(thread);
  __atomic_store_n(&shared_state, 2, __ATOMIC_RELEASE); return 1;
}

static u32 crash_stub; static void on_crash32(int sig, siginfo_t *si, ucontext_t *uc);
static void on_crash(int sig, siginfo_t *si, void *arg) {
  ucontext_t *uc = arg; __typeof__(uc->uc_mcontext->__ss) *s = &uc->uc_mcontext->__ss;
  if (sig != SIGTRAP && !(uc->uc_mcontext->__es.__err & 16) && shared_page((u64)si->si_addr)) return;
  if (is32 && (u32)s->__cs == cs32 && self) { on_crash32(sig, si, uc); return; }
  u64 pc = s->__rip; Module *m = module_at(pc); u32 err = uc->uc_mcontext->__es.__err;
  int jumped = !m && sig == SIGSEGV && pc == (u64)si->si_addr && module_at(*(u64 *)s->__rsp); // the program called a bad address
  if ((!m && !jumped) || !self) { static const char t[] = "WinRun: the Windows program crashed inside a Windows function, probably because it passed a wrong address\n"; write(2, t, sizeof t - 1); finish(0xC0000005); }
  if (m && pc + 2 <= (u64)m->base + m->size && !memcmp((void *)pc, "\xCD\x29", 2)) { static const char t[] = "WinRun: the Windows program found damaged data and stopped itself\n"; write(2, t, sizeof t - 1); finish(0xC0000409); }
  Fault *f = (Fault *)self->altstack; memset(f, 0, sizeof *f); if (jumped) { pc = *(u64 *)s->__rsp; s->__rsp += 8; }
  if (sig == SIGTRAP) pc--;
  u64 r[17] = {s->__rax, s->__rcx, s->__rdx, s->__rbx, s->__rsp, s->__rbp, s->__rsi, s->__rdi, s->__r8, s->__r9, s->__r10, s->__r11, s->__r12, s->__r13, s->__r14, s->__r15, pc};
  memcpy(REGS(&f->ctx), r, sizeof r); *(u32 *)(f->ctx.raw + 0x44) = (u32)s->__rflags; *(u32 *)(f->ctx.raw + 0x30) = 0x10000F; memcpy(f->ctx.raw + 0x100, (u8 *)&uc->uc_mcontext->__fs + 8, 512); memcpy(f->ctx.raw + 0x34, f->ctx.raw + 0x118, 4);
  f->rec.address = pc; f->rec.code = sig == SIGFPE ? 0xC0000094 : sig == SIGILL ? 0xC000001D : sig == SIGTRAP ? 0x80000003 : 0xC0000005;
  if (f->rec.code == 0xC0000005) { f->rec.n = 2; f->rec.info[0] = jumped || err & 16 ? 8 : err >> 1 & 1; f->rec.info[1] = (u64)si->si_addr; }
  if ((u64)si->si_addr >= s->__rsp - 65536 && s->__rsp < self->teb.stack_limit + 65536) { static const char t[] = "WinRun: the Windows program crashed: it ran out of stack\n"; write(2, t, sizeof t - 1); finish(0xC00000FD); }
  s->__rdi = (u64)f; s->__rsp = ((s->__rsp - 256) & ~15ull) - 8; s->__rip = (u64)after_crash; // go on outside the signal handler, on the program's stack
}
void thread_altstack(Thread *t) {
  t->altstack = mmap(NULL, ALT_SIZE + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); if (t->altstack == MAP_FAILED) die("out of memory");
  stack_t ss = {.ss_sp = t->altstack + 4096, .ss_size = ALT_SIZE}; sigaltstack(&ss, NULL);
}
void thread_noaltstack(Thread *t) { stack_t off = {.ss_flags = SS_DISABLE, .ss_size = ALT_SIZE}; sigaltstack(&off, NULL); munmap(t->altstack, ALT_SIZE + 4096); }
void crash_handlers(void) { void *page = mmap(SHARED, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0); if (page == SHARED) shared_state = 0; else if (page != MAP_FAILED) munmap(page, 4096);
  if (is32) crash_stub = (u32)(u64)find32("-crash"); struct sigaction sa = {.sa_sigaction = on_crash, .sa_flags = SA_ONSTACK | SA_SIGINFO}; int s[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP}; for (int i = 0; i < 5; i++) sigaction(s[i], &sa, NULL); }

// ---------- 32-bit programs ----------
// They keep a list of handlers on the stack, starting at fs:[0]: the next entry, then the handler. The compiler's own code does the rest.
typedef struct Rec32 { u32 code, flags, next, address, n, info[15]; } Rec32; typedef struct { u32 rec, ctx; } Pointers32;
static const u8 ctx_place[10] = {0x9C / 4, 0xA0 / 4, 0xA4 / 4, 0xA8 / 4, 0xAC / 4, 0xB0 / 4, 0xB4 / 4, 0xB8 / 4, 0xC0 / 4, 0xC4 / 4}; // of the registers in the order of go32()
static void to_ctx32(u32 *c, const u32 *regs) { memset(c, 0, 716); c[0] = 0x10007; for (int i = 0; i < 10; i++) c[ctx_place[i]] = regs[i]; c[0xBC / 4] = 0x23; c[0xC8 / 4] = 0x2B; }
__attribute__((noreturn)) static void go_ctx32(const u32 *c) { u32 r[10]; for (int i = 0; i < 10; i++) r[i] = c[ctx_place[i]]; go32(r); }
static u32 *next_handler(u32 at, u32 below) { Thread *t = self; return at % 4 || at < below || at < t->stack32 || at > t->stack32 + t->stack32_size - 8 ? NULL : (u32 *)(u64)at; }

__attribute__((noreturn)) static void dispatch32(const Rec32 *from, const u32 *regs) {
  Thread *t = self; u32 *c = (u32 *)(u64)((t->esp - 1024) & ~15u); Rec32 *rec = (Rec32 *)c - 1; Pointers32 *p = (Pointers32 *)rec - 1; u32 *extra = (u32 *)p - 4; // on the program's stack, where it can see them
  to_ctx32(c, regs); *rec = *from; *p = (Pointers32){(u32)(u64)rec, (u32)(u64)c}; t->esp = (u32)(u64)extra;
  for (int i = 0; i < 16; i++) if (vectored[i] && (u32)CALL(vectored[i], (u64)p) == ~0u) { for (int k = 0; k < 16; k++) if (continued[k] && (u32)CALL(continued[k], (u64)p) == ~0u) break; go_ctx32(c); }
  u32 low = regs[9] & ~3u;
  for (u32 *h = next_handler(*(u32 *)t->teb32, low); h; h = next_handler(h[0], (u32)(u64)h + 8)) {
    i32 r = (i32)CALL((u64)h[1], (u64)rec, (u64)h, (u64)c, (u64)extra);
    if (r == 0) { if (rec->flags & NONCONTINUABLE) die("the program tried to go on after an exception that does not allow it"); go_ctx32(c); }
    if (r == 2) rec->flags |= NESTED;
  }
  if (top_filter) { u32 r = (u32)CALL(top_filter, (u64)p); if (r == ~0u) go_ctx32(c); if (r == 1) finish(rec->code); }
  not_handled(rec->code, rec->address);
}
void unwind32(u32 target, void *from) { Rec32 *rec = from;
  Thread *t = self; u32 *c = (u32 *)(u64)((t->esp - 1024) & ~15u), regs[10]; Rec32 *own = (Rec32 *)c - 1; u32 *extra = (u32 *)own - 4, keep = t->esp; regs32(regs); to_ctx32(c, regs); t->esp = (u32)(u64)extra;
  if (!rec) { memset(own, 0, sizeof *own); own->code = 0xC0000027; own->address = regs[7]; rec = own; }
  rec->flags |= UNWINDING | (target ? 0 : EXIT_UNWIND);
  for (u32 *h; *(u32 *)t->teb32 != target && (h = next_handler(*(u32 *)t->teb32, 0));) { i32 r = (i32)CALL((u64)h[1], (u64)rec, (u64)h, (u64)c, (u64)extra); if (r == 3) h = (u32 *)(u64)extra[0]; *(u32 *)t->teb32 = h[0]; }
  t->esp = keep;
}
u32 WIN rtl_unwind32(u32 target, u32 ip, void *rec, u32 value) { unwind32(target == ~0u ? 0 : target, rec); return value; }
void WIN raise_exception32(u32 code, u32 flags, u32 n, const u32 *args) {
  u32 regs[10]; regs32(regs); Rec32 r = {.code = code, .flags = flags & NONCONTINUABLE, .address = regs[7], .n = args ? n > 15 ? 15 : n : 0}; if (args) memcpy(r.info, args, r.n * 4); dispatch32(&r, regs);
}
void WIN raise_record32(void *rec) { u32 regs[10]; regs32(regs); Rec32 r = *(Rec32 *)rec; r.address = regs[7]; dispatch32(&r, regs); }
void WIN capture32(u32 *ctx) { u32 regs[10]; regs32(regs); to_ctx32(ctx, regs); }

// __try in 32-bit programs whose compiler left the handler to the runtime. The function's entry on the list of handlers is
// { next, handler, table, level }. Its EBP is 16 beyond that, the stack pointer to go on with 8 before it, and what a filter may ask 4 before it.
typedef struct { i32 outer; u32 filter, handler; } Block32; // a __finally block has no filter
static void leave_blocks32(u32 frame, const Block32 *table, i32 none, i32 to) { // runs the __finally blocks between the level and "to"
  i32 *level = (i32 *)(u64)(frame + 12);
  while (*level != none && *level != to) { Block32 b = table[*level]; *level = b.outer; if (!b.filter) CALL(funclet32, b.handler, frame + 16); }
}
static u32 try_handler32(const Block32 *table, i32 none, Rec32 *rec, u32 frame, u32 *ctx) {
  if (rec->flags & (UNWINDING | EXIT_UNWIND)) { leave_blocks32(frame, table, none, none); return 1; }
  Thread *t = self; u32 keep = t->esp, *p = (u32 *)(u64)((keep - 16) & ~15u); p[0] = (u32)(u64)rec; p[1] = (u32)(u64)ctx; t->esp = (u32)(u64)p; // EXCEPTION_POINTERS
  *(u32 *)(u64)(frame - 4) = (u32)(u64)p;
  for (i32 l = *(i32 *)(u64)(frame + 12); l != none; l = table[l].outer) {
    if (!table[l].filter) continue;
    i32 r = (i32)CALL(funclet32, table[l].filter, frame + 16);
    if (r < 0) { t->esp = keep; return 0; } if (!r) continue;
    unwind32(frame, rec); leave_blocks32(frame, table, none, l); *(i32 *)(u64)(frame + 12) = table[l].outer;
    u32 regs[10] = {0, 0, 0, 0, 0, 0, frame + 16, table[l].handler, 0x202, *(u32 *)(u64)(frame - 8)}; go32(regs);
  }
  t->esp = keep; return 1;
}
u32 WIN except_handler3_32(Rec32 *rec, u32 frame, u32 *ctx, void *disp) { return try_handler32((const Block32 *)(u64)*(u32 *)(u64)(frame + 8), -1, rec, frame, ctx); }
// The newer kind keeps the table's place mixed with the program's secret number, and checks the secret numbers on the stack first.
u32 WIN except_handler4_32(const u32 *cookie, u32 check, Rec32 *rec, u32 frame, u32 *ctx, void *disp) {
  const i32 *head = (const i32 *)(u64)(*(u32 *)(u64)(frame + 8) ^ *cookie);
  for (int i = 0; i < 4; i += 2) if (head[i] != -2) CALL(member32, check, *(u32 *)(u64)(frame + 16 + head[i]) ^ (frame + 16 + head[i + 1]), 0, 0);
  return try_handler32((const Block32 *)(head + 4), -2, rec, frame, ctx);
}
void WIN local_unwind2_32(u32 frame, i32 to) { leave_blocks32(frame, (const Block32 *)(u64)*(u32 *)(u64)(frame + 8), -1, to); }

// 32-bit programs hang each function that has such a table on the list of handlers: { next, handler, state }. Its EBP is 12 beyond that,
// and the stack pointer to go on with after a catch block lies just before it.
typedef struct { u32 adjectives, type; i32 object; u32 code; } Catch32;
static _Thread_local struct Active { u32 frame, object, thrown; i32 high, catch_high; } active[32]; static _Thread_local int actives; // shortcut: 32 catch blocks inside each other
static void end32(u32 flying) { // the innermost catch block is over
  struct Active a = active[--actives]; if (!a.object || a.object == flying) return;
  for (int i = 0; i < actives; i++) if (active[i].object == a.object) return;
  destroy(a.object, a.thrown, 0);
}
// Ends the catch blocks of this function that the state is not inside.
static void left32(u32 frame, i32 state, u32 flying) { while (actives && active[actives - 1].frame == frame && (state <= active[actives - 1].high || state > active[actives - 1].catch_high)) end32(flying); }
static void unwind_states32(u32 frame, const Func *f, i32 to, u32 flying) {
  const Undo *undo = (const Undo *)(u64)f->undo; i32 *state = (i32 *)(u64)(frame + 8);
  while (*state > to && *state < f->states) { const Undo *u = &undo[*state]; *state = u->to; if (u->action) CALL(funclet32, u->action, frame + 12); left32(frame, *state, flying); }
}
u32 WIN cxx_frame32(Rec32 *rec, u32 frame, u32 *ctx, void *disp) {
  const Func *f = (const Func *)(u64)*(u32 *)(self->teb32 + 0x14); const Try *tries = (const Try *)(u64)f->try_map; // the program's code put the table's place there
  int cxx = rec->code == CXX && rec->n >= 3; u32 flying = cxx ? rec->info[1] : 0; i32 state = *(i32 *)(u64)(frame + 8);
  if (rec->flags & (UNWINDING | EXIT_UNWIND)) { unwind_states32(frame, f, -1, flying); left32(frame, -1, flying); return 1; }
  if (!cxx && f->magic >= CXX_MAGIC + 2 && ((const u32 *)f)[8] & 1) return 1; // built so that catch(...) takes C++ exceptions only
  for (u32 i = 0; i < f->tries; i++) {
    const Try *t = &tries[i]; if (state < t->low || state > t->high) continue;
    const Catch32 *h = (const Catch32 *)(u64)t->handlers;
    for (i32 k = 0; k < t->n; k++) {
      const Catch *as = (const Catch *)&h[k]; const Catchable *c = NULL; if (!catches_all(as, 0) && !(cxx && (c = takes(as, 0, (const Thrown *)(u64)rec->info[2], 0)))) continue;
      u32 object = flying, thrown = cxx ? rec->info[2] : 0, block = h[k].code;
      if (c && h[k].object) fill((u8 *)(u64)(frame + 12 + h[k].object), as, (u8 *)(u64)object, c, 0);
      unwind32(frame, rec); // the functions further in are left first
      unwind_states32(frame, f, t->low, flying); left32(frame, t->low, flying);
      if (actives == 32) die("the program has too many C++ catch blocks inside each other");
      int mine = actives; active[actives++] = (struct Active){frame, object, thrown, t->high, t->catch_high}; *(i32 *)(u64)(frame + 8) = t->high + 1;
      u32 *kept = (u32 *)(u64)(frame - 4), sp = *kept, next = (u32)CALL(funclet32, block, frame + 12); *kept = sp;
      while (actives > mine) end32(0);
      u32 regs[10] = {0, 0, 0, 0, 0, 0, frame + 12, next, 0x202, sp}; go32(regs);
    }
  }
  return 1;
}
void WIN cxx_throw32(u32 object, u32 info) {
  u32 args[3] = {CXX_MAGIC, object, info};
  if (!object && !info) { if (!actives) die("the program passed on a C++ exception outside a catch block"); args[1] = active[actives - 1].object; args[2] = active[actives - 1].thrown; } // "throw;"
  raise_exception32(CXX, NONCONTINUABLE, 3, args);
}

// The signal handler notes what happened and lets the program "call" crash32, which goes on outside the handler.
static _Thread_local struct { Rec32 rec; u32 regs[10]; } fault32;
void WIN crash32(void) { dispatch32(&fault32.rec, fault32.regs); }
static void on_crash32(int sig, siginfo_t *si, ucontext_t *uc) {
  __typeof__(uc->uc_mcontext->__ss) *s = &uc->uc_mcontext->__ss; Rec32 *r = &fault32.rec; Module *m = module_at((u32)s->__rip); u32 err = uc->uc_mcontext->__es.__err, bad = (u32)(u64)si->si_addr, pc = (u32)s->__rip;
  if (m && pc + 2 <= (u64)m->base + m->size && !memcmp((void *)(u64)pc, "\xCD\x29", 2)) { static const char t[] = "WinRun: the Windows program found damaged data and stopped itself\n"; write(2, t, sizeof t - 1); finish(0xC0000409); }
  if ((u32)s->__rsp < self->stack32 + 8192) { static const char t[] = "WinRun: the Windows program crashed: it ran out of stack\n"; write(2, t, sizeof t - 1); finish(0xC00000FD); }
  memset(r, 0, sizeof *r); r->code = sig == SIGFPE ? 0xC0000094 : sig == SIGILL ? 0xC000001D : sig == SIGTRAP ? 0x80000003 : 0xC0000005; if (sig == SIGTRAP) pc--; r->address = pc;
  if (r->code == 0xC0000005) { r->n = 2; r->info[0] = pc == bad ? 8 : err >> 1 & 1; r->info[1] = bad; }
  u32 regs[10] = {(u32)s->__rdi, (u32)s->__rsi, (u32)s->__rbx, (u32)s->__rdx, (u32)s->__rcx, (u32)s->__rax, (u32)s->__rbp, pc, (u32)s->__rflags, (u32)s->__rsp}; memcpy(fault32.regs, regs, sizeof regs);
  s->__rsp = (u32)s->__rsp - 16; s->__rip = crash_stub; s->__rflags &= ~0x500ull;
}

#define F(n) {#n, (void *)n##_, #n "_"}
const Export seh_exports[] = {
  {"RaiseException", (void *)raise_exception, "raise_exception"}, {"RtlRaiseException", (void *)raise_record, "raise_record"}, {"RtlUnwindEx", (void *)unwind_ex, "unwind_ex"}, {"RtlUnwind", (void *)unwind_4, "unwind_4"}, {"RtlCaptureContext", (void *)capture, "capture"},
  F(RtlLookupFunctionEntry), F(RtlVirtualUnwind), F(RtlRestoreContext), F(RtlPcToFileHeader), F(SetUnhandledExceptionFilter), F(UnhandledExceptionFilter), F(AddVectoredContinueHandler), F(RemoveVectoredContinueHandler), F(AddVectoredExceptionHandler), F(RemoveVectoredExceptionHandler),
  {"_CxxThrowException", (void *)cxx_throw, "cxx_throw"}, {"__CxxFrameHandler", (void *)cxx_frame, "cxx_frame"}, {"__CxxFrameHandler2", (void *)cxx_frame, "cxx_frame"}, {"__CxxFrameHandler3", (void *)cxx_frame, "cxx_frame"},
  {"?terminate@@YAXXZ", (void *)terminate_, "terminate_"}, {"__std_terminate", (void *)terminate_, "terminate_"}, {"??1type_info@@UEAA@XZ", (void *)type_info_gone_, "type_info_gone_"}, {"??1type_info@@UAE@XZ", (void *)type_info_gone32_, "type_info_gone32_"},
  {"qsort", (void *)sort, "sort"}, {"bsearch", (void *)search, "search"}, F(__C_specific_handler), F(__current_exception), F(__current_exception_context), {NULL, NULL, NULL}};
