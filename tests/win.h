// The few Windows declarations the test programs need. Apple ships no windows.h.
typedef unsigned int u32; typedef unsigned short u16; typedef void *H;
#define CRT __declspec(dllimport)
#define API __declspec(dllimport) __stdcall // 32-bit programs call Windows functions and C functions in different ways
#define CB __stdcall
typedef __SIZE_TYPE__ uz;
API H GetStdHandle(u32); API int WriteFile(H, const void *, u32, u32 *, void *); API int ReadFile(H, void *, u32, u32 *, void *);
API H CreateFileW(const u16 *, u32, u32, void *, u32, u32, H); API int CloseHandle(H); API u32 GetLastError(void);
API char *GetCommandLineA(void); API void ExitProcess(u32); API int MessageBoxW(H, const u16 *, const u16 *, u32); API int NotARealFunction(void);
API int CreateProcessA(char *, char *, void *, void *, int, u32, void *, char *, void *, void *); API u32 WaitForSingleObject(H, u32); API int GetExitCodeProcess(H, u32 *);
static void print(const char *s) { u32 n = 0, got; while (s[n]) n++; WriteFile(GetStdHandle(-11), s, n, &got, 0); }
