// Started several at once on a new home: each must find the values that a fresh Windows holds. Exit code 0 when it does.
#include "check.h"
API int RegGetValueW(H, const u16 *, const u16 *, u32, u32 *, void *, u32 *);
void start(void) { u16 w[200]; u32 n = sizeof w; ExitProcess(RegGetValueW((H)(uz)0x80000002, L"Software\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName", 2, 0, w, &n) != 0); }
