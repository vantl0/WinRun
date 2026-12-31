// 32-bit __try with the handler newer compilers leave to the runtime. clang writes only the older one's name, so test.sh
// renames it in the compiler's middle form, and the compiler then makes the newer tables.
#include "check.h"
API void RaiseException(u32, u32, u32, const u32 *);
CRT int _except_handler4_common(u32 *, void *, void *, void *, void *, void *);
u32 __security_cookie = 0xBB40E64E;
static volatile int ran, checks, exact; static int *volatile bad = (int *)0x10;
// (clang does not put its own secret number where Microsoft's runtime looks for it: only the hand-written case below can ask for the value)
static void __fastcall cookie_check(u32 v) { checks++; exact += v == __security_cookie; }
int _except_handler4(void *r, void *f, void *c, void *d) { return _except_handler4_common(&__security_cookie, (void *)cookie_check, r, f, c, d); }
__attribute__((noinline)) static int filtered(u32 code, u32 want) { ran = ran * 10 + 1; return code == want; }
__attribute__((noinline)) static void boom(void) { *bad = 1; }
__attribute__((noinline)) static void fault(void) { __try { boom(); } __finally { ran = ran * 10 + 2; } }
// A function as Microsoft's compiler lays it out: the entry on the list right under EBP, and EBP mixed with the secret number below it.
void filter(void) __asm__("_the_filter"); void after(void) __asm__("_the_block");
struct { int gs, gsx, eh, ehx, outer; void (*filter)(void), (*handler)(void); } table = {-2, 0, -28, 0, -2, filter, after};
int by_hand(void);
__asm__(".globl _by_hand\n_by_hand:\n pushl %ebp\n movl %esp, %ebp\n pushl $-2\n movl $_table, %eax\n xorl ___security_cookie, %eax\n pushl %eax\n"
  " pushl $__except_handler4\n pushl %fs:0\n subl $24, %esp\n movl %ebp, %eax\n xorl ___security_cookie, %eax\n movl %eax, -28(%ebp)\n movl %esp, -24(%ebp)\n"
  " leal -16(%ebp), %eax\n movl %eax, %fs:0\n movl $0, -4(%ebp)\n movl $1, 0x10\n ud2\n"
  "_the_filter:\n movl $1, %eax\n retl\n"
  "_the_block:\n movl -24(%ebp), %esp\n movl -16(%ebp), %ecx\n movl %ecx, %fs:0\n movl %ebp, %esp\n popl %ebp\n movl $7, %eax\n retl\n");

void start(void) {
  CHECK(by_hand() == 7); CHECK(exact == 1 && checks == 1);
  int got = 0; __try { boom(); } __except (1) { got = 1; } CHECK(got == 1);
  ran = 0; __try { fault(); } __except (filtered(_exception_code(), 0xC0000005)) { ran = ran * 10 + 3; } CHECK(ran == 123);
  ran = 0; got = 0; __try { __try { RaiseException(0xE0000002, 0, 0, 0); } __except (filtered(_exception_code(), 1)) { got = -1; } } __except (1) { got = 2; } CHECK(got == 2 && ran == 1);
  got = 0; __try { RaiseException(0xE0000003, 0, 0, 0); got = 3; } __except (-1) { got = -1; } CHECK(got == 3);
  for (int i = 0; i < 1000; i++) { got = 0; __try { boom(); } __except (1) { got = 1; } if (!got) break; } CHECK(got == 1);
  CHECK(checks > 1000);
  done("eh4");
}
