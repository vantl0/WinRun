// A DLL that comes with a program (see system.c).
#include "win.h"
#define OUT __declspec(dllexport)
API u32 TlsAlloc(void); static __declspec(thread) int per_thread = 40; static int started, threads; static const char *text = "from own.dll"; // the pointer needs a base relocation
OUT int ownAdd(int a, int b) { return a + b; }
OUT int ownThread(void) { return ++per_thread; }
OUT int ownStarted(void) { return started * 100 + threads; }
OUT const char *ownText(void) { return text; }
OUT int ownCall(int (*f)(int), int v) { return f(v); }
int CB start(H module, u32 reason, void *x) { if (reason == 1) started++; if (reason == 2) threads++; if (reason == 0) print("own.dll saw the end\n"); return 1; }
