// Runs 32-bit programs without an emulator: the processor switches to 32-bit mode for program code and back for ours.
// Everything such a program can see must lie below 2 GB, so it gets its own memory allocator, stacks and thread blocks here.
#include "engine.h"
#include <architecture/i386/table.h>
#include <i386/user_ldt.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>

int is32; static int tracing;
__attribute__((used)) u32 cs32, ds32; static u16 cs64;

// Rosetta accepts fixed table slots only, and a segment that does not start at 0 must be 4 KB small.
static u32 segment(int slot, u32 base, int code) {
  u64 v = (code ? 0x00CFFA000000FFFFull : base ? 0x0040F20000000FFFull : 0x00CFF2000000FFFFull) | (u64)(base & 0xFFFFFF) << 16 | (u64)(base >> 24) << 56;
  union ldt_entry e; memcpy(&e, &v, 8); if (i386_set_ldt(slot, &e, 1) < 0) die("this Mac cannot run 32-bit programs: %s", strerror(errno));
  return (u32)slot << 3 | 7;
}

// ---------- low memory, in steps of 64 KB ----------
#define UNIT 65536u
#define FIRST (0x10000000u / UNIT)
#define LAST (0x7FFE0000u / UNIT)
static u8 taken[LAST]; static pthread_mutex_t low_lock = PTHREAD_MUTEX_INITIALIZER;
static void low_init(void) { // keeps every free range, so that nothing of macOS lands there
  memset(taken, 1, sizeof taken);
  for (u64 a = FIRST * (u64)UNIT, end = LAST * (u64)UNIT; a < end;) {
    mach_vm_address_t s = a; mach_vm_size_t n = 0; vm_region_basic_info_data_64_t i; mach_msg_type_number_t c = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t o;
    if (mach_vm_region(mach_task_self(), &s, &n, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&i, &c, &o) || s > end) s = end;
    u64 stop = s & -(u64)UNIT;
    if (stop > a) { if (mmap((void *)a, stop - a, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0) == MAP_FAILED) die("out of memory"); memset(taken + a / UNIT, 0, (stop - a) / UNIT); }
    a = (s + n + UNIT - 1) & -(u64)UNIT; if (s == end) break;
  }
}
u64 low_map(u64 want, u64 n, int prot) { // want 0 means anywhere; 0 when there is no room
  u64 k = (n + UNIT - 1) / UNIT, i = want / UNIT; if (!n || k > LAST - FIRST || want % UNIT || (want && (i < FIRST || i + k > LAST))) return 0;
  pthread_mutex_lock(&low_lock);
  if (want) { for (u64 j = 0; j < k; j++) if (taken[i + j]) { i = 0; break; } }
  else { u64 run = 0; for (i = FIRST; i < LAST && run < k; i++) run = taken[i] ? 0 : run + 1; i = run == k ? i - k : 0; }
  if (i && mprotect((void *)(i * UNIT), (n + PAGE - 1) & -(u64)PAGE, prot)) i = 0;
  if (i) memset(taken + i, 1, k);
  pthread_mutex_unlock(&low_lock); return i * UNIT;
}
void low_unmap(u64 a, u64 n) {
  u64 k = (n + UNIT - 1) / UNIT; pthread_mutex_lock(&low_lock);
  if (mmap((void *)a, k * UNIT, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0) == MAP_FAILED) die("out of memory");
  memset(taken + a / UNIT, 0, k); pthread_mutex_unlock(&low_lock);
}

// Small blocks: a 16-byte head, then the data. Freed blocks wait in a list for their size.
typedef struct { u32 size, room, magic, next; } Head;
enum { USED = 0x4B4C4255, FREED = 0x46524545, DIRECT = 0x40000 };
static u32 free_blocks[64], chunk, chunk_left; static pthread_mutex_t heap_lock = PTHREAD_MUTEX_INITIALIZER;
static int size_class(u32 n, u32 *room) { // steps of 16 bytes up to 128, then four steps per doubling
  if (n <= 128) { *room = n ? (n + 15) & ~15u : 16; return (int)(*room / 16) - 1; }
  int b = 31 - __builtin_clz(n - 1); u32 step = 1u << (b - 2); *room = (n + step - 1) / step * step; return 8 + (b - 7) * 4 + (int)(*room / step) - 5;
}
static Head *head_of(void *p) { Head *h = (Head *)((u64)p - 16); return (u64)p % 16 || (u64)p < FIRST * (u64)UNIT + 16 || (u64)p >= LAST * (u64)UNIT || !taken[(u64)h / UNIT] || h->magic != USED ? NULL : h; }
void *low_alloc(u64 n, int zero) {
  Head *h; u32 room; if (n > 0x7FF00000) return NULL;
  if (n > DIRECT) { room = (u32)((n + 16 + UNIT - 1) & -(u64)UNIT) - 16; h = (Head *)low_map(0, room + 16ull, PROT_READ | PROT_WRITE); if (!h) return NULL; }
  else {
    int c = size_class((u32)n, &room); pthread_mutex_lock(&heap_lock);
    if (free_blocks[c]) { h = (Head *)(u64)free_blocks[c]; free_blocks[c] = h->next; }
    else {
      if (chunk_left < room + 16) { u64 m = low_map(0, 16 * UNIT, PROT_READ | PROT_WRITE); if (!m) { pthread_mutex_unlock(&heap_lock); return NULL; } chunk = (u32)m; chunk_left = 16 * UNIT; }
      h = (Head *)(u64)chunk; chunk += room + 16; chunk_left -= room + 16;
    }
    pthread_mutex_unlock(&heap_lock); if (zero) memset(h + 1, 0, n);
  }
  h->size = (u32)n; h->room = room; h->magic = USED; return h + 1;
}
int low_free(void *p) {
  if (!p) return 1; pthread_mutex_lock(&heap_lock); Head *h = head_of(p); u32 room = h ? h->room : 0;
  if (h) { h->magic = FREED; if (room <= DIRECT) { int c = size_class(room, &room); h->next = free_blocks[c]; free_blocks[c] = (u32)(u64)h; } }
  pthread_mutex_unlock(&heap_lock); if (h && room > DIRECT) low_unmap((u64)h, room + 16ull);
  return h != NULL;
}
u64 low_size(void *p) { Head *h = head_of(p); return h ? h->size : ~0u; }
void *low_resize(void *p, u64 n, int zero, int stay) {
  Head *h = head_of(p); if (!h) return NULL; u32 old = h->size;
  if (n <= h->room) { h->size = (u32)n; if (zero && n > old) memset((u8 *)p + old, 0, n - old); return p; }
  void *q = stay ? NULL : low_alloc(n, 0); if (!q) return NULL;
  memcpy(q, p, old); if (zero) memset((u8 *)q + old, 0, n - old); low_free(p); return q;
}

// ---------- crossing between 32-bit and 64-bit code ----------
// While 32-bit code runs, r15 keeps the place on our own stack. 32-bit instructions cannot touch it.
// A program may also leave a callback without returning, by an exception or longjmp(). The parts of our stack that this abandons are dropped at the next crossing.
typedef struct Result { u64 value; double fp; u32 pop, has_fp; u64 host_sp, pad, ebx, ebp, edi, esi, esp; } Result; // also the program's registers during a call
typedef struct Frame { struct Frame *prev; u64 host_sp; u32 esp, bytes; } Frame; // one callback that is running
extern u64 enter32(u32 fn, u32 esp, u32 fs, u32 *esp_after); extern char back64[], call64[], setjmp32[];
__attribute__((noreturn)) extern void rejoin32(u64 host_sp, u32 esp, u64 value); __attribute__((noreturn)) extern void jump32(const u32 *regs, u64 host_sp);
__asm__(".text\n.globl _enter32\n_enter32:\n"
  "pushq %rbx\n pushq %rbp\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n pushq %rcx\n movq %rsp,%r15\n"
  "movl _ds32(%rip),%eax\n movl _cs32(%rip),%ecx\n movw %ax,%ds\n movw %ax,%es\n movw %dx,%fs\n movl %edi,%edi\n movl %esi,%esi\n"
  "pushq %rax\n pushq %rsi\n pushq $0x202\n pushq %rcx\n pushq %rdi\n iretq\n"
  ".globl _back64\n_back64:\n" // the program's function returned
  "movl %esp,%ecx\n movq %r15,%rsp\n popq %rdi\n movl %ecx,(%rdi)\n movl %eax,%eax\n shlq $32,%rdx\n orq %rdx,%rax\n popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbp\n popq %rbx\n cld\n ret\n"
  ".globl _call64\n_call64:\n" // the program calls Windows function number eax
  "movl %esp,%ecx\n movq %r15,%rsp\n pushq %rcx\n pushq %rsi\n pushq %rdi\n pushq %rbp\n pushq %rbx\n subq $40,%rsp\n movl %ecx,%edi\n movl %eax,%esi\n movq %rsp,%rdx\n cld\n call _host32\n"
  "cmpl $0,20(%rsp)\n je 1f\n fldl 8(%rsp)\n1:\n movl (%rsp),%r8d\n movl 4(%rsp),%edx\n movl 16(%rsp),%r10d\n movq 24(%rsp),%r15\n addq $40,%rsp\n popq %rbx\n popq %rbp\n popq %rdi\n popq %rsi\n popq %rcx\n"
  "movl (%rcx),%r11d\n leal 4(%rcx,%r10),%ecx\n movl _ds32(%rip),%eax\n movw %ax,%ds\n movw %ax,%es\n pushq %rax\n pushq %rcx\n pushq $0x202\n movl _cs32(%rip),%eax\n pushq %rax\n pushq %r11\n movl %r8d,%eax\n iretq\n"
  ".globl _rejoin32\n_rejoin32:\n movq %rdi,%r15\n movl %edx,%eax\n shrq $32,%rdx\n movl %esi,%esp\n jmp _back64\n"
  ".globl _jump32\n_jump32:\n" // goes on in the program with these registers: edi esi ebx edx ecx eax ebp eip flags esp
  "movq %rsi,%r15\n movq %rsi,%rsp\n movl _ds32(%rip),%eax\n movw %ax,%ds\n movw %ax,%es\n pushq %rax\n movl 36(%rdi),%eax\n pushq %rax\n movl 32(%rdi),%eax\n pushq %rax\n movl _cs32(%rip),%eax\n pushq %rax\n movl 28(%rdi),%eax\n pushq %rax\n"
  "movl 4(%rdi),%esi\n movl 8(%rdi),%ebx\n movl 12(%rdi),%edx\n movl 16(%rdi),%ecx\n movl 20(%rdi),%eax\n movl 24(%rdi),%ebp\n movl (%rdi),%edi\n iretq\n"
  ".globl _setjmp32\n_setjmp32:\n .code32\n" // runs in 32-bit mode
  "movl 4(%esp),%edx\n movl %ebp,(%edx)\n movl %ebx,4(%edx)\n movl %edi,8(%edx)\n movl %esi,12(%edx)\n movl %esp,16(%edx)\n movl (%esp),%eax\n movl %eax,20(%edx)\n movl %fs:0,%eax\n movl %eax,24(%edx)\n xorl %eax,%eax\n ret\n .code64\n"
  ".globl _funclet32\n_funclet32:\n .code32\n" // (code, ebp): runs a C++ catch or cleanup block, which works with its function's EBP
  "pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n movl 20(%esp),%eax\n movl 24(%esp),%ebp\n calll *%eax\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n .code64\n"
  ".globl _member32\n_member32:\n .code32\n" // (code, object, source, flag): calls a member function, which wants the object in ecx and may remove its arguments
  "pushl %ebp\n movl %esp,%ebp\n pushl 20(%ebp)\n pushl 16(%ebp)\n movl 12(%ebp),%ecx\n calll *8(%ebp)\n movl %ebp,%esp\n popl %ebp\n ret\n .code64\n");

static u64 drop_frames(Thread *t, u32 esp) { for (Frame *f = t->frames; f && esp >= f->esp; f = f->prev) { t->host_sp = f->host_sp; t->frames = f->prev; } return t->host_sp; }
void go32(const u32 *regs) { jump32(regs, drop_frames(self, regs[9])); }
// shortcut: __finally blocks of the function that called setjmp() are skipped
static void WIN longjmp32(const u32 *b, u32 v) { if (b[6] != *(u32 *)self->teb32) unwind32(b[6], 0); u32 r[10] = {b[2], b[3], b[1], 0, 0, v ? v : 1, b[0], b[5], 0x202, b[4] + 4}; go32(r); }

// Every Windows function a 32-bit program uses gets a small piece of 32-bit code: mov eax, number; jmp to the crossing.
#include "signatures.h"
typedef struct { const char *name, *sig; void *fn; int cdecl_; } Stub;
#define MAX_STUBS 4000
static Stub stubs[MAX_STUBS]; static u32 stub_count; static u8 *code; static pthread_mutex_t stub_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 stub_address(u32 i) { return (u32)(u64)code + 256 + i * 16; }
static u32 add_stub(const char *name, void *fn, const char *sig, int cdecl_, int keeps_eax) { // stub_lock is held
  if (stub_count == MAX_STUBS) die("this program uses too many Windows functions");
  u32 i = stub_count++; stubs[i] = (Stub){name, sig, fn, cdecl_}; u8 *p = (u8 *)(u64)stub_address(i); i32 rel = (i32)((u32)(u64)code - (stub_address(i) + 10 + (keeps_eax ? 6 : 0)));
  if (keeps_eax) { memcpy(p, "\x64\xA3\x14\x00\x00\x00", 6); p += 6; } // mov fs:[0x14], eax: the program passes something in eax
  p[0] = 0xB8; memcpy(p + 1, &i, 4); p[5] = 0xE9; memcpy(p + 6, &rel, 4); return stub_address(i);
}
// Functions that are different in 32-bit programs. impl holds the signature here; an extra c in front means that the caller removes the arguments.
static void WIN qsort32(u8 *p, u32 n, u32 size, u64 f) { // a shell sort, because every comparison crosses into the program
  u8 *t = need(malloc(size ? size : 1)); for (u32 gap = n / 2; gap; gap /= 2) for (u32 i = gap; i < n; i++) {
    u32 j = i; while (j >= gap && (i32)CALL(f, (u64)(p + (u64)(j - gap) * size), (u64)(p + (u64)j * size)) > 0) { u8 *a = p + (u64)(j - gap) * size, *b = p + (u64)j * size; memcpy(t, a, size); memcpy(a, b, size); memcpy(b, t, size); j -= gap; } }
  free(t);
}
static u32 WIN bsearch32(u32 key, u32 p, u32 n, u32 size, u64 f) { for (u32 lo = 0, hi = n; lo < hi;) { u32 m = (lo + hi) / 2, at = p + m * size; i32 c = (i32)CALL(f, key, at); if (!c) return at; if (c < 0) hi = m; else lo = m + 1; } return 0; }
static const Export only32[] = {{"qsort", (void *)qsort32, "ciiiii"}, {"bsearch", (void *)bsearch32, "ciiiiii"}, {"_setjmp3", setjmp32, NULL}, {"longjmp", (void *)longjmp32, "ciii"},
  {"_CxxThrowException", (void *)cxx_throw32, "iii"}, {"__CxxFrameHandler", (void *)cxx_frame32, "aciiiii"}, {"__CxxFrameHandler2", (void *)cxx_frame32, "aciiiii"}, {"__CxxFrameHandler3", (void *)cxx_frame32, "aciiiii"},
  {"_except_handler3", (void *)except_handler3_32, "ciiiii"}, {"_except_handler4_common", (void *)except_handler4_32, "ciiiiiii"}, {"_local_unwind2", (void *)local_unwind2_32, "ciii"},
  {"RaiseException", (void *)raise_exception32, "iiiii"}, {"RtlRaiseException", (void *)raise_record32, "ii"}, {"RtlUnwind", (void *)rtl_unwind32, "iiiii"}, {"RtlCaptureContext", (void *)capture32, "ii"}, {"-crash", (void *)crash32, "i"}, {NULL, NULL, NULL}};
static const char *const renamed[][2] = {{"time", "_time32"}, {"localtime", "_localtime32"}, {"gmtime", "_gmtime32"}, {"mktime", "_mktime32"}, {"difftime", "_difftime32"}, {"ctime", "_ctime32"}}; // these use 4-byte times here
static const char *const listed[][2] = {{"printf", "vprintf"}, {"fprintf", "vfprintf"}, {"sprintf", "vsprintf"}, {"_snprintf", "_vsnprintf"}, {"wprintf", "vwprintf"}, {"fwprintf", "vfwprintf"}, {"_snwprintf", "_vsnwprintf"}, {"scanf", "vscanf"}, {"fscanf", "vfscanf"}, {"sscanf", "vsscanf"}, {"swscanf", "vswscanf"}, {"wsprintfA", "wvsprintfA"}, {"wsprintfW", "wvsprintfW"}}; // the form that takes a list
void *find32(const char *name) {
  pthread_mutex_lock(&stub_lock); u32 r = 0; const char *use = name, *sig = NULL; int c_code = 0, any = 0;
  for (u32 i = 0; i < stub_count && !r; i++) if (stubs[i].fn && !strcmp(stubs[i].name, name)) r = stub_address(i);
  for (const Export *e = only32; !r && e->name; e++) if (!strcmp(e->name, name)) r = e->impl ? add_stub(e->name, e->fn, e->impl + strspn(e->impl, "ac"), strchr(e->impl, 'c') != NULL, e->impl[0] == 'a') : (u32)(u64)e->fn;
  for (size_t i = 0; i < sizeof renamed / sizeof *renamed; i++) if (!strcmp(name, renamed[i][0])) use = renamed[i][1];
  for (size_t i = 0; i < sizeof listed / sizeof *listed; i++) if (!strcmp(name, listed[i][0])) { use = listed[i][1]; any = 1; }
  const Export *e = r ? NULL : find_entry(use, &c_code);
  if (e && !e->impl) r = (u32)(u64)e->fn; // a variable
  else if (e) for (size_t k = 0; k < sizeof signatures / sizeof *signatures && !sig; k++) if (!strcmp(signatures[k].impl, e->impl)) sig = signatures[k].sig;
  if (sig && any) { char *s = need(strdup(sig)); s[strlen(s) - 1] = 'v'; sig = s; }
  if (sig) r = add_stub(need(strdup(name)), e->fn, sig, c_code || any, 0);
  pthread_mutex_unlock(&stub_lock); return (void *)(u64)r;
}
void *missing32(const char *name) { pthread_mutex_lock(&stub_lock); u32 r = add_stub(name, NULL, "", 0, 0); pthread_mutex_unlock(&stub_lock); return (void *)(u64)r; }

// Signature: the result (i, or D and F for floating point), then the arguments. i, f: 32 bits. h: a handle, whose sign counts. l, d: 64 bits. P: place for a pointer. v: a list of any length. x: some more numbers.
__attribute__((used)) void host32(u32 esp, u32 index, Result *r) {
  const Stub *s = &stubs[index]; if (!s->fn) missing(s->name);
  const u32 *first = (const u32 *)(u64)(esp + 4), *a = first; u64 v[16] = {0}, out[6]; u32 *slot[6]; int n = 0, outs = 0; Thread *t = self; drop_frames(t, esp); u32 keep = t->esp; Result *keep_regs = t->regs; t->esp = esp; t->regs = r; if ((u64)(r + 1) != t->host_sp) t->host_sp = (u64)(r + 1);
  for (const char *c = s->sig + 1; *c && n < 16; c++, n++) switch (*c) {
    case 'h': v[n] = (u64)(i64)(i32)*a++; break;
    case 'l': case 'd': memcpy(&v[n], a, 8); a += 2; break;
    case 'P': if (*a && outs < 6) { slot[outs] = (u32 *)(u64)*a; out[outs] = *slot[outs]; v[n] = (u64)&out[outs++]; } a++; break;
    case 'v': v[n] = (u64)a; break;
    case 'x': while (n < 15) v[n++] = *a++; break; // open() and others with a few more numbers
    default: v[n] = *a++;
  }
  if (tracing) { fprintf(stderr, "[%u] %s(", (u32)t->teb.tid, s->name); for (int i = 0; i < n; i++) fprintf(stderr, i ? ", %llx" : "%llx", (unsigned long long)v[i]); fprintf(stderr, ") from %#x\n", first[-1]); }
  r->has_fp = 0; r->pop = s->cdecl_ ? 0 : (u32)(a - first) * 4;
  double x[16]; memcpy(x, v, sizeof x); // passed like this, each of the first four values is in both kinds of registers, so the function finds it either way
  #define ARGS x[0], x[1], x[2], x[3], x[4], x[5], x[6], x[7], x[8], x[9], x[10], x[11], x[12], x[13], x[14], x[15]
  if (s->sig[0] == 'D') { r->has_fp = 1; r->fp = ((double WIN (*)(double, ...))s->fn)(ARGS); r->value = 0; }
  else if (s->sig[0] == 'F') { r->has_fp = 1; r->fp = ((float WIN (*)(double, ...))s->fn)(ARGS); r->value = 0; }
  else r->value = ((u64 WIN (*)(double, ...))s->fn)(ARGS);
  for (int i = 0; i < outs; i++) *slot[i] = (u32)out[i];
  if (tracing) fprintf(stderr, "[%u] %s = %llx\n", (u32)t->teb.tid, s->name, (unsigned long long)r->value);
  t->esp = keep; t->regs = keep_regs; r->host_sp = t->host_sp;
}

// Calls a function of the program, whatever its size: a window procedure, a thread, a DLL's start function.
u64 call_program(void *fn, int n, const u64 *a) {
  if (!is32) {
    u64 v[12] = {0}; memcpy(v, a, (size_t)(n > 12 ? 12 : n) * 8);
    return n <= 4 ? ((u64 WIN (*)(u64, u64, u64, u64))fn)(v[0], v[1], v[2], v[3]) : ((u64 WIN (*)(u64, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64))fn)(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
  }
  Thread *t = self; u32 keep = t->esp, *sp = (u32 *)(u64)(((keep - (u32)n * 4) & ~15u) + 0), after; for (int i = 0; i < n; i++) sp[i] = (u32)a[i];
  Frame f = {t->frames, t->host_sp, (u32)(u64)sp, (u32)n * 4}; Result *regs = t->regs; t->frames = &f;
  sp[-1] = (u32)(u64)code + 16; u64 r = enter32((u32)(u64)fn, (u32)(u64)(sp - 1), t->fs, &after);
  while (t->frames && after - t->frames->esp > t->frames->bytes) { // an outer callback has returned, and the inner ones were abandoned
    u64 to = t->frames->host_sp; t->frames = t->frames->prev; if (!t->frames) die("the program damaged its stack");
    if (after - t->frames->esp <= t->frames->bytes) rejoin32(to, after, r);
  }
  t->frames = f.prev; t->host_sp = f.host_sp; t->esp = keep; t->regs = regs; return r; // the stack is put back whoever removed the arguments
}
void regs32(u32 *r) { // the program's registers where it called us, in the order of jump32
  const Result *c = self->regs; const u32 *sp = (const u32 *)(u64)self->esp; u32 v[10] = {(u32)c->edi, (u32)c->esi, (u32)c->ebx, 0, 0, 0, (u32)c->ebp, sp[0], 0x202, (u32)c->esp + 4 + c->pop}; memcpy(r, v, sizeof v);
}

// ---------- threads ----------
#define MAX_THREADS32 1000
static u8 *blocks; static u8 block_used[MAX_THREADS32], block_ready[MAX_THREADS32]; static u8 *peb32;
void thread32_start(Thread *t, u64 stack) { // one fixed block and segment per number, because a changed segment may stay cached
  int i = 0; pthread_mutex_lock(&low_lock); while (i < MAX_THREADS32 && block_used[i]) i++; if (i == MAX_THREADS32) die("this program uses too many threads"); block_used[i] = 1; pthread_mutex_unlock(&low_lock);
  u8 *b = t->teb32 = blocks + i * 8192; memset(b, 0, 8192); if (!block_ready[i]) { segment(32 + i, (u32)(u64)b, 0); block_ready[i] = 1; }
  t->fs = (32 + (u32)i) << 3 | 7; t->tls32 = (u32 *)(b + 4096); t->stack32_size = (stack + UNIT - 1) & -(u64)UNIT; t->stack32 = low_map(0, t->stack32_size, PROT_READ | PROT_WRITE); if (!t->stack32) die("out of memory");
  mprotect((void *)t->stack32, PAGE, PROT_NONE); t->esp = (u32)(t->stack32 + t->stack32_size - 64);
  u32 *w = (u32 *)b; w[0] = ~0u; w[1] = (u32)(t->stack32 + t->stack32_size); w[2] = (u32)t->stack32; w[6] = (u32)(u64)b; w[8] = (u32)getpid(); w[9] = (u32)t->teb.tid; w[11] = (u32)(u64)t->tls32; w[12] = (u32)(u64)peb32;
}
void thread32_end(Thread *t) { low_unmap(t->stack32, t->stack32_size); pthread_mutex_lock(&low_lock); block_used[(t->teb32 - blocks) / 8192] = 0; pthread_mutex_unlock(&low_lock); }

void *init32(u64 image) { // returns the process block
  is32 = 1; tracing = getenv("WINRUN_TRACE") != NULL; low_init(); __asm__("mov %%cs,%0" : "=r"(cs64)); cs32 = segment(16, 0, 1); ds32 = segment(17, 0, 0);
  code = (u8 *)low_map(0, 256 + MAX_STUBS * 16, PROT_READ | PROT_WRITE | PROT_EXEC); blocks = (u8 *)low_map(0, MAX_THREADS32 * 8192, PROT_READ | PROT_WRITE); peb32 = (u8 *)low_map(0, 8192, PROT_READ | PROT_WRITE);
  if (!code || !blocks || !peb32) die("out of memory");
  const void *to[2] = {call64, back64}; // a far jump takes a 32-bit address, so it goes to a jump here first
  for (u32 i = 0; i < 2; i++) { u8 *j = code + 16 * i, *cell = code + 64 + 8 * i, *far = code + 96 + 16 * i; u32 c = (u32)(u64)cell, f = (u32)(u64)far; memcpy(j, "\xFF\x2D", 2); memcpy(j + 2, &c, 4); memcpy(cell, &f, 4); memcpy(cell + 4, &cs64, 2); memcpy(far, "\xFF\x25\0\0\0\0", 6); memcpy(far + 6, &to[i], 8); }
  u32 *p = (u32 *)peb32; p[2] = (u32)image; p[4] = (u32)(u64)peb32 + 4096; *(u32 *)(peb32 + 4096 + 8) = 1; p[25] = (u32)sysconf(_SC_NPROCESSORS_ONLN); p[41] = 10; p[43] = 19045; return peb32;
}
void peb32_image(u64 base) { ((u32 *)peb32)[2] = (u32)base; }
