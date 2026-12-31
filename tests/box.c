#include "win.h"
void start(void) { ExitProcess(MessageBoxW(0, L"This window was opened by a Windows program.", L"WinRun test", 4)); }
