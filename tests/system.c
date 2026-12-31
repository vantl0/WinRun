// The program's own DLL, the process block, starting programs and exit codes. Run without arguments.
#include "check.h"
CRT int ownAdd(int, int); CRT int ownThread(void); CRT int ownStarted(void); CRT const char *ownText(void); CRT int ownCall(int (*)(int), int);
API H LoadLibraryW(const u16 *); API H LoadLibraryA(const char *); API void *GetProcAddress(H, const char *); API int FreeLibrary(H); API H CreateThread(void *, uz, void *, void *, u32, u32 *); API int GetExitCodeThread(H, u32 *); API H GetModuleHandleW(const u16 *); API u32 GetModuleFileNameA(H, char *, u32); API int CreatePipe(H *, H *, void *, u32); API int SetHandleInformation(H, u32, u32); API int DeleteFileW(const u16 *); API int CopyFileW(const u16 *, const u16 *, int); API int CreateDirectoryW(const u16 *, void *); API int RemoveDirectoryW(const u16 *); API int TerminateProcess(H, u32); API u32 ResumeThread(H);
typedef struct { u32 cb; void *a, *b, *title; u32 x, y, w, h, cw, ch, fill, flags; u16 show, r; void *r2; H in, out, err; } Startup; typedef struct { H process, thread; u32 pid, tid; } Info;
#ifdef _WIN64
#define PEB() ({ u64 p; __asm__("movq %%gs:0x60, %0" : "=r"(p)); (char *)p; })
enum { IMAGE = 0x10, PARAMETERS = 0x20, FLAGS = 0xBC, VERSION = 0x118 };
#else
#define PEB() ({ u32 p; __asm__("movl %%fs:0x30, %0" : "=r"(p)); (char *)p; })
enum { IMAGE = 8, PARAMETERS = 0x10, FLAGS = 0x68, VERSION = 0xA4 };
#endif
static int twice(int v) { return v * 2; }
static u32 CB thread(void *p) { return (u32)ownThread() + (PEB() != p) * 1000; }
static int has(const char *t, const char *w) { for (; *t; t++) { const char *a = t, *b = w; while (*b && *a == *b) a++, b++; if (!*b) return 1; } return 0; }
static u32 run(char *app, const char *line, u32 flags, Startup *si, Info *pi) { char b[600]; int i = 0; while ((b[i] = line[i])) i++; Startup none = {sizeof none}; Info i2; if (!pi) pi = &i2; if (!CreateProcessA(app, b, 0, 0, 1, flags, 0, 0, si ? si : &none, pi)) return 0x10000 + GetLastError(); if (flags & 4 && WaitForSingleObject(pi->process, 100) == 258) ResumeThread(pi->thread); u32 code; WaitForSingleObject(pi->process, -1); GetExitCodeProcess(pi->process, &code); return code; }
void start(void) {
  const char *c = GetCommandLineA(); if (has(c, "exit256")) ExitProcess(256); if (has(c, "exit-1")) ExitProcess(-1); if (has(c, "crash")) *(volatile int *)8 = 1; if (has(c, "forever")) for (;;) WaitForSingleObject((H)-1, 1000);
  if (has(c, "echo")) { char b[99]; u32 n; ReadFile(GetStdHandle(-10), b, 99, &n, 0); WriteFile(GetStdHandle(-11), b, n, &n, 0); WriteFile(GetStdHandle(-12), "E", 1, &n, 0); ExitProcess(4); }
  CHECK(ownAdd(2, 3) == 5 && same(ownText(), "from own.dll") && ownCall(twice, 21) == 42 && ownStarted() == 100 && ownThread() == 41 && ownThread() == 42);
  char *peb = PEB(); u32 code; H t = CreateThread(0, 0, thread, peb, 0, 0); WaitForSingleObject(t, -1); GetExitCodeThread(t, &code); CHECK(code == 41 && ownStarted() == 101);
  CHECK(*(H *)(peb + IMAGE) == GetModuleHandleW(0) && !peb[2] && *(uz *)(peb + PARAMETERS) && !*(u32 *)(peb + FLAGS) && *(u32 *)(peb + VERSION) == 10);
  H d = LoadLibraryW(u"OWN"); int (*add)(int, int) = GetProcAddress(d, "ownAdd"); CHECK(d && add && add(1, 1) == 2 && GetProcAddress(d, (char *)1) == add && !GetProcAddress(d, "nothing") && ownStarted() == 101); char p[600]; CHECK(GetModuleFileNameA(d, p, 600) && has(p, "\\own.dll")); CHECK(!LoadLibraryA("nothere.dll") && GetLastError() == 126); CHECK(LoadLibraryA("kernel32.dll") && FreeLibrary(d) && add(4, 4) == 8);
  CHECK(run(0, "system.exe exit256", 0, 0, 0) == 256); CHECK(run(0, "system exit-1", 0, 0, 0) == 0xFFFFFFFF); CHECK(run(0, "\"system.exe\" crash", 0, 0, 0) == 0xC0000005); CHECK(run("system.exe", "any words exit256", 0, 0, 0) == 256); CHECK(run(0, "system.exe exit256", 4, 0, 0) == 256); CHECK(run(0, "nothere.exe", 0, 0, 0) == 0x10002);
  CHECK(CreateDirectoryW(u"a folder", 0) && CopyFileW(u"system.exe", u"a folder\\sy s.exe", 0) && CopyFileW(u"own.dll", u"a folder\\own.dll", 0)); CHECK(run(0, "a folder\\sy s.exe exit256", 0, 0, 0) == 256); CHECK(DeleteFileW(u"a folder\\sy s.exe") && DeleteFileW(u"a folder\\own.dll") && RemoveDirectoryW(u"a folder"));
  struct { u32 n; void *sd; int inherit; } sa = {sizeof sa, 0, 1}; H in, feed, out, back; char b[99]; u32 n; CreatePipe(&in, &feed, &sa, 0); CreatePipe(&back, &out, &sa, 0); SetHandleInformation(feed, 1, 0); SetHandleInformation(back, 1, 0); WriteFile(feed, "ping", 4, &n, 0); Startup si = {sizeof si}; si.flags = 0x100; si.in = in; si.out = out; si.err = out; CHECK(run(0, "system.exe echo", 0, &si, 0) == 4); CloseHandle(out); CHECK(ReadFile(back, b, 5, &n, 0) && n == 5 && b[0] == 'p' && b[4] == 'E'); while (ReadFile(back, b, 99, &n, 0)) {} CHECK(GetLastError() == 109);
  char line[] = "system.exe forever"; Info pi; Startup s2 = {sizeof s2}; CHECK(CreateProcessA(0, line, 0, 0, 0, 0, 0, 0, &s2, &pi) && WaitForSingleObject(pi.process, 50) == 258 && TerminateProcess(pi.process, 77) && WaitForSingleObject(pi.process, 5000) == 0 && GetExitCodeProcess(pi.process, &code) && code == 77);
  // programs walk the headers behind a module handle, also behind a handle of our DLLs: the delayed imports (number 13) end at once
  const unsigned char *h = (const unsigned char *)GetModuleHandleW(L"comctl32.dll"), *pe = h + *(const u32 *)(h + 0x3C), *dirs = pe + 24 + (sizeof(uz) == 8 ? 112 : 96);
  CHECK(h[0] == 'M' && h[1] == 'Z' && pe[0] == 'P' && pe[1] == 'E' && !*(const u32 *)(dirs + 13 * 8) && !*(const u32 *)(h + 4));
  done("system");
}
