// Shared by all parts of the WinRun engine.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// Windows functions use another calling convention than macOS. Everything a Windows program calls, or that we call in it, is WIN.
#define WIN __attribute__((ms_abi))
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;
typedef void *H;
#define INVALID ((H)-1)
#define PAGE 4096u
#define MAX_MODULES 64
extern char **environ;

typedef struct { const char *name; void *fn; const char *impl; } Export; // impl is the name in our source, the key of its signature
extern const Export kernel_exports[], crt_exports[], seh_exports[], registry_exports[], shell_exports[], draw_exports[], window_exports[], dialog_exports[], control_exports[], bar_exports[], small_exports[], picker_exports[], tree_exports[], listview_exports[], net_exports[], cert_exports[], system_exports[], fiber_exports[], share_exports[], gdiplus_exports[], com_exports[], absent_exports[], media_exports[], sheet_exports[], pipe_exports[]; // each ends with {NULL, NULL}

typedef struct Module { // one loaded .exe or .dll
  u8 *base; u32 size, entry, pdata, pdata_size, exports, exports_size, tls, resources; int tls_index, gui; char path[PATH_MAX];
} Module;
extern Module modules[MAX_MODULES]; extern int module_count; // modules[0] is the program
extern char dll_dir[];  // set by SetDllDirectory
void user_numbers(void *out); // the five numbers of the user's SID

typedef struct Thread {
  union { // the Windows thread block, found by programs through gs:[0x30]
    u8 raw[0x1840];
    struct { u64 seh, stack_base, stack_limit, sub, fiber, user, self, env, pid, tid, rpc, tls, peb; u32 last_error; } teb;
  };
  void *tls_slots[MAX_MODULES], *fls[128]; u8 *altstack;
  i32 crt_errno; char *token; u16 *wtoken; i32 tm[9]; char text[64]; // C runtime state
  void *exception, *exception_context; struct Bridge *bridge;
  u8 *teb32; u32 *tls32, esp; u16 fs; u64 stack32, stack32_size, host_sp; struct Frame *frames; struct Result *regs; // 32-bit programs only
  struct Thread *next; struct Obj *obj; struct Queue *queue; // queue: its window messages
  struct Fiber *fiber, *first_fiber; u32 exit_code; int leaving; // fiber.c. leaving: a fiber is ending the thread
} Thread;
extern _Thread_local Thread *self;
#define last_error (self->teb.last_error)

extern char engine_path[PATH_MAX]; extern u16 *cmdline_w; extern char *cmdline_a; extern int alerts;

// engine.c
__attribute__((noreturn, format(printf, 1, 2))) void die(const char *fmt, ...);
__attribute__((noreturn)) void finish(u32 code);         // ends the process
__attribute__((noreturn)) void leave(u32 code);          // the same, after telling every DLL
__attribute__((noreturn)) void end_thread(u32 code);
extern u8 fiber_slot[128];                              // which slots a fiber takes with it
void fiber_end(u32 code);                                 // goes to the thread's own stack first, when a fiber ends the thread
extern int live_threads;
void clear_slot(int i);                                 // empties one FLS slot in every thread
void thread_start(Thread *t, u64 stack);                 // makes t the current Windows thread
Module *module_at(u64 address);
Module *load_library(const char *name);                  // NULL and last_error when not found
void *find_export(Module *m, const char *name);          // name below 0x10000 is an ordinal
void *find_builtin(const char *name);
const Export *find_entry(const char *name, int *is_c);
__attribute__((noreturn)) void WIN missing(const char *name);
int builtin_dll(const char *name);
void *need(void *p);

// bits32.c
extern int is32; // the program is a 32-bit one. All its pointers, handles and sizes take 4 bytes instead of 8
extern u32 cs32;
void *init32(u64 image); void peb32_image(u64 base);
#define PSIZE (is32 ? 4u : 8u)
u64 low_map(u64 want, u64 n, int prot); int split(const char *line, char ***list); void *by_number(int dll, u32 n); void low_unmap(u64 a, u64 n);
void *low_alloc(u64 n, int zero); int low_free(void *p); u64 low_size(void *p); void *low_resize(void *p, u64 n, int zero, int stay);
void *find32(const char *name); void *missing32(const char *name);
void thread32_start(Thread *t, u64 stack); void thread32_end(Thread *t);
u64 call_program(void *fn, int n, const u64 *args);
__attribute__((noreturn)) void go32(const u32 *regs); void regs32(u32 *regs); // edi esi ebx edx ecx eax ebp eip flags esp
void unwind32(u32 target, void *rec); void WIN raise_exception32(u32 code, u32 flags, u32 n, const u32 *args); void WIN raise_record32(void *rec); u32 WIN rtl_unwind32(u32 target, u32 ip, void *rec, u32 value); void WIN capture32(u32 *ctx); void WIN crash32(void); // in seh.c
extern char funclet32[], member32[]; struct Rec32; u32 WIN cxx_frame32(struct Rec32 *rec, u32 frame, u32 *ctx, void *disp); void WIN cxx_throw32(u32 object, u32 info); // C++ exceptions of 32-bit programs
u32 WIN except_handler3_32(struct Rec32 *rec, u32 frame, u32 *ctx, void *disp); u32 WIN except_handler4_32(const u32 *cookie, u32 check, struct Rec32 *rec, u32 frame, u32 *ctx, void *disp); void WIN local_unwind2_32(u32 frame, i32 to);
#define CALL(fn, ...) ({ u64 a_[] = {__VA_ARGS__}; call_program((void *)(fn), sizeof a_ / 8, a_); })
static inline u64 getp(const void *p, int i) { u32 a; u64 b; if (is32) { memcpy(&a, (const u8 *)p + 4 * i, 4); return a; } memcpy(&b, (const u8 *)p + 8 * i, 8); return b; } // the i-th pointer in a table
static inline u64 geth(const void *p, int i) { u64 v = getp(p, i); return is32 ? (u64)(i64)(i32)v : v; } // the same for handles, whose sign counts
static inline void putp(void *p, int i, u64 v) { if (is32) { u32 a = (u32)v; memcpy((u8 *)p + 4 * i, &a, 4); } else memcpy((u8 *)p + 8 * i, &v, 8); }

// kernel32.c
size_t wlen(const u16 *s);
size_t to16(const char *in, size_t n, u16 *out, size_t cap); // both return the full length needed
size_t to8(const u16 *s, size_t n, char *out, size_t cap);
u16 *dup16(const char *s); char *dup8(const u16 *s);
extern char home[PATH_MAX]; void drives_init(void);     // the folder with drive C: and the registry
char *mac_path(const char *win); char *win_path(const char *mac); char *full_path(const char *win);
char *join(int n, char **v, int quote);
u32 err_from(int e); u32 fail(u32 code);
char *env_get(const char *name); int env_set(const char *name, const char *value); void env_init(void);
H handle_for_fd(int fd); int fd_of(H h);
void slots_done(void);                                  // runs the FLS clean-up functions of this thread
void *mem_alloc(u64 n, int zero); void *mem_resize(void *p, u64 n, int zero); u64 mem_size(void *p); int mem_free(void *p); // for everything the program gets to see
char *give8(const char *s); u16 *give16(const char *s); // copies of our text in program memory
H start_thread(void *fn, void *param, u64 stack, u32 flags, u32 *id);
i64 run_program(const char *app, const char *cmd, int wait); // -1 and last_error on failure
void thread_done(struct Obj *o, u32 code);
typedef struct { struct Obj *port; u64 key; void *ov; } Io; // an overlapped operation under way, and where its end goes
Io io_begin(H h, void *ov); void io_done(Io io, u32 n, u32 status); void io_drop(Io io);
typedef struct Pipe Pipe; // one end of a named pipe
H pipe_handle(Pipe *p); Pipe *pipe_of(H h); // pipe_of holds a reference, or NULL when h is no named pipe
struct Obj *apc_target(void); void apc_post(struct Obj *thread, void *routine, u32 error, u32 n, void *ov);
int share_marker(const char *name, int create, int *first, char **path);

// pipe.c
int pipe_open(const char *name, u32 access, u32 flags, H *out); u32 pipe_io(H h, Pipe *p, int write_, void *buf, u32 n, u32 *got, void *ov, void *routine);
int pipe_fd(Pipe *p), pipe_overlapped(Pipe *p); void pipe_flush(Pipe *p); u32 pipe_cancel(Pipe *p, void *ov); void pipe_hold(Pipe *p), pipe_release(Pipe *p), pipe_close(Pipe *p);
u32 WIN CloseHandle_(H h);
u32 WIN GetModuleFileNameW_(H m, u16 *out, u32 cap);
struct Obj *object_of_thread(u32 tid, struct Obj *(*make)(Thread *));
void kernel_init(void);
int message_box(const char *text, const char *title, u32 type); int ask_box(const char *text, const char *title, const char *const b[3], u32 type); // ask_box: with other buttons
void restore_console(void);
extern void WIN (*crt_ctrl_c)(i32);

// crt.c
void crt_init(void); void crt_files32(void); void flush_all(void);
char *text_format(const char *f, const char *args, int wide_s); // the caller frees it

// registry.c
void registry_init(void); int mac_is_dark(void);

// window.c and mac.m
// A control that a program adds to a file window. value: ticked, or the number of the chosen item. state: 1 usable, 2 shown
enum { X_HIDDEN, X_CHECK, X_LIST, X_RADIO, X_EDIT, X_TEXT };
typedef struct { u32 id, value, state; int kind, items; char *label, *text; u32 *item; char **name; } Control;
void windows_done(void); void mac_run(void); extern int robot; char *mac_choose(int what, const char *title, const char *start, const char *ext, const char *kinds, u32 *kind, Control *extra, int extras); // the last one asks for a file or folder. kinds: names and patterns of the kinds of files, one after the other, then an empty text. kind: which one, from 1

// seh.c
void crash_handlers(void);
void thread_altstack(Thread *t); void thread_noaltstack(Thread *t);
