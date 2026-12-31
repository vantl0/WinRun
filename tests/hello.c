#include "win.h"
int _tls_index;
__declspec(thread) int per_thread = 41;

void start(void) {
  static char buf[64]; static uz si[sizeof(H) == 8 ? 13 : 17], pi[4]; u32 n, code = 0;
  print(GetCommandLineA()); print("\n");
  per_thread++; print(per_thread == 42 ? "thread variable ok\n" : "thread variable BAD\n");

  H f = CreateFileW(L"out \x00e9.txt", 0x40000000, 0, 0, 2, 0, 0);
  WriteFile(f, "written by Windows code", 23, &n, 0); CloseHandle(f);
  f = CreateFileW(L".\\out \x00e9.txt", 0x80000000, 0, 0, 3, 0, 0);
  ReadFile(f, buf, 63, &n, 0); CloseHandle(f); print(buf); print("\n");
  CreateFileW(L"C:\\nope.txt", 0x80000000, 0, 0, 3, 0, 0); print(GetLastError() == 2 ? "missing file ok\n" : "missing file BAD\n");

  si[0] = sizeof si; static char cmd[] = "child.exe from parent";
  if (CreateProcessA(0, cmd, 0, 0, 0, 0, 0, 0, si, pi)) { WaitForSingleObject((H)pi[0], -1); GetExitCodeProcess((H)pi[0], &code); }
  print(code == 9 ? "child ok\n" : "child BAD\n");
  ExitProcess(7);
}
