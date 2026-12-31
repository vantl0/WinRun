// What programs ask the system about. test.sh puts font.ttf beside the program: a Mac font with fixed widths, renamed, so
// that only a program that brings it can find it under that name.
#include "check.h"
// named objects are seen by other programs, and the two widths run at the same time, so each has its own names
#define ONE (sizeof(uz) == 8 ? "one-64" : "one-32")
#define LOCAL_ONE (sizeof(uz) == 8 ? (const u16 *)L"Local\\one-64" : (const u16 *)L"Local\\one-32")
#define SHARED (sizeof(uz) == 8 ? "shared-64" : "shared-32")
typedef struct { u32 cb, faults; uz peak, working, pool_peak, pool, other_peak, other, commit, commit_peak; } Memory;
typedef struct { void *base; u32 size; void *entry; } ModuleInfo;
typedef struct { int cx, cy; } Size;
API H OpenSCManagerW(const u16 *, const u16 *, u32); API int CloseServiceHandle(H); API int StartServiceCtrlDispatcherW(const void *); API H RegisterServiceCtrlHandlerW(const u16 *, void *);
API int ConvertStringSidToSidW(const u16 *, unsigned char **); API H LocalFree(void *); API int IsUserAnAdmin(void);
API int CreateProcessAsUserW(H, const u16 *, u16 *, void *, void *, int, u32, void *, const u16 *, void *, void *);
API H RegisterEventSourceW(const u16 *, const u16 *); API int ReportEventW(H, unsigned short, unsigned short, u32, void *, unsigned short, u32, const u16 **, void *); API int DeregisterEventSource(H);
API H GetProcessHeap(void); API u32 GetProcessHeaps(u32, H *); API int HeapQueryInformation(H, int, void *, uz, uz *); API int HeapLock(H); API void *HeapAlloc(H, u32, uz);
API int IsBadWritePtr(void *, uz); API H GetCurrentProcess(void); API int SetProcessAffinityMask(H, uz); API u32 GetCurrentProcessId(void); API int ProcessIdToSessionId(u32, u32 *);
API u32 ExpandEnvironmentStringsA(const char *, char *, u32); API int GetDiskFreeSpaceA(const char *, u32 *, u32 *, u32 *, u32 *);
API H OpenEventA(u32, int, const char *); API H CreateEventA(void *, int, int, const char *); API H CreateEventW(void *, int, int, const u16 *); API H OpenMutexA(u32, int, const char *); API int SetEvent(H);
API H CreateFileMappingA(H, void *, u32, u32, u32, const char *); API H OpenFileMappingA(u32, int, const char *); API char *MapViewOfFile(H, u32, u32, u32, uz); API int UnmapViewOfFile(const void *);
API H OpenThread(u32, int, u32); API u32 GetCurrentThreadId(void); API H CreateThread(void *, uz, void *, void *, u32, u32 *); API u32 ResumeThread(H); API u32 SuspendThread(H); API void Sleep(u32);
API H GetModuleHandleW(const u16 *); API u32 GetModuleFileNameExW(H, H, u16 *, u32); API int GetModuleInformation(H, H, ModuleInfo *, u32); API int GetProcessMemoryInfo(H, Memory *, u32);
API H GetProcessWindowStation(void); API int GetUserObjectInformationW(H, int, void *, u32, u32 *);
API H CreateICW(const u16 *, const u16 *, const u16 *, const void *); API int ChoosePixelFormat(H, const void *); API int SwapBuffers(H); API H AddFontMemResourceEx(void *, u32, void *, u32 *); API int RemoveFontMemResourceEx(H);
API H CreateFontW(int, int, int, int, int, u32, u32, u32, u32, u32, u32, u32, u32, const u16 *); API H SelectObject(H, H); API int DeleteObject(H); API int GetTextExtentPoint32W(H, const u16 *, int, Size *);

static unsigned char file[2 << 20];
static int wide(H dc, const u16 *face, const u16 *text) { // how wide four letters come out in that font
  H font = CreateFontW(-40, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 0, 0, face), old = SelectObject(dc, font); Size s = {0, 0}; GetTextExtentPoint32W(dc, text, 4, &s);
  SelectObject(dc, old); DeleteObject(font); return s.cx;
}
static u32 CB worker(void *arg) { return 7; }
static volatile int parked;
static u32 CB parker(void *arg) { parked = 1; u32 was = SuspendThread((H)-2); parked = 2; return was; }
static u32 CB spinner(void *arg) { while (parked != 3) Sleep(1); return 0; }

void start(void) {
  CHECK(!OpenSCManagerW(0, 0, 1) && GetLastError() == 5); CHECK(!CloseServiceHandle(0) && GetLastError() == 6);
  CHECK(!StartServiceCtrlDispatcherW(0) && GetLastError() == 1063); CHECK(!RegisterServiceCtrlHandlerW(u"x", 0) && GetLastError() == 1060);

  unsigned char *sid = 0; CHECK(ConvertStringSidToSidW(u"S-1-5-32-544", &sid) && sid);
  if (sid) { CHECK(sid[0] == 1 && sid[1] == 2 && !sid[2] && !sid[6] && sid[7] == 5 && *(u32 *)(sid + 8) == 32 && *(u32 *)(sid + 12) == 544); LocalFree(sid); }
  CHECK(!ConvertStringSidToSidW(u"BA", &sid) && GetLastError() == 1337 && !sid);
  CHECK(!IsUserAnAdmin()); CHECK(!CreateProcessAsUserW(0, u"x.exe", 0, 0, 0, 0, 0, 0, 0, 0, 0) && GetLastError() == 1314);

  H log = RegisterEventSourceW(0, u"test"); const u16 *texts[2] = {u"one", u"two"};
  CHECK(log && ReportEventW(log, 4, 0, 1000, 0, 2, 0, texts, 0) && DeregisterEventSource(log));

  H heaps[4] = {0}; u32 kind = 9; CHECK(GetProcessHeaps(4, heaps) == 1 && heaps[0] == GetProcessHeap()); CHECK(HeapQueryInformation(heaps[0], 0, &kind, 4, 0) && kind == 0);
  CHECK(!HeapLock(heaps[0]) && GetLastError() == 50);
  int on_stack = 0; CHECK(!IsBadWritePtr(&on_stack, 4)); CHECK(!IsBadWritePtr(HeapAlloc(heaps[0], 0, 100000), 100000)); CHECK(IsBadWritePtr(0, 4)); CHECK(IsBadWritePtr((void *)16, 1));
  u32 session = 9; CHECK(ProcessIdToSessionId(GetCurrentProcessId(), &session) && session == 1);
  CHECK(!SetProcessAffinityMask(GetCurrentProcess(), 1) && GetLastError() == 50);

  char text[300]; u32 n = ExpandEnvironmentStringsA("<%SystemRoot%>", text, sizeof text); CHECK(n > 3 && text[0] == '<' && text[1] != '%' && text[n - 2] == '>' && !text[n - 1]);
  u32 sectors = 0, bytes = 0, left = 0, total = 0; CHECK(GetDiskFreeSpaceA("C:\\", &sectors, &bytes, &left, &total) && bytes == 512 && total >= left && total);
  CHECK(!OpenEventA(0x1F0003, 0, "nothing") && GetLastError() == 2);

  // names: the same object comes back under the same name, with or without "Local\"
  H first = CreateEventA(0, 1, 0, ONE); CHECK(first && !GetLastError()); H again = CreateEventW(0, 1, 0, LOCAL_ONE); CHECK(again && again != first && GetLastError() == 183);
  CHECK(SetEvent(again) && WaitForSingleObject(first, 0) == 0); CHECK(!OpenMutexA(0x1F0001, 0, ONE) && GetLastError() == 6);
  H found = OpenEventA(0x1F0003, 0, ONE); CHECK(found && WaitForSingleObject(found, 0) == 0); CloseHandle(first); CloseHandle(again); CloseHandle(found);
  CHECK(!OpenEventA(0x1F0003, 0, ONE) && GetLastError() == 2);
  H memory = CreateFileMappingA((H)(uz)-1, 0, 4, 0, 4096, SHARED), same = OpenFileMappingA(6, 0, SHARED); CHECK(memory && same);
  char *one = MapViewOfFile(memory, 6, 0, 0, 0), *two = MapViewOfFile(same, 4, 0, 0, 0); CHECK(one && two && one != two); if (one && two) { one[7] = 'x'; CHECK(two[7] == 'x'); UnmapViewOfFile(one); UnmapViewOfFile(two); }
  CloseHandle(memory); CloseHandle(same);

  H me = OpenThread(0x1FFFFF, 0, GetCurrentThreadId()); CHECK(me && WaitForSingleObject(me, 0) == 258); CloseHandle(me);
  u32 id = 0; H made = CreateThread(0, 0, (void *)worker, 0, 4, &id), other = OpenThread(0x1FFFFF, 0, id); CHECK(made && other && other != made); CloseHandle(made);
  CHECK(ResumeThread(other) == 1 && WaitForSingleObject(other, 5000) == 0); CloseHandle(other);
  CHECK(!OpenThread(0x1FFFFF, 0, 12345677) && GetLastError() == 87);
  H late = CreateThread(0, 0, (void *)worker, 0, 4, 0); CHECK(SuspendThread(late) == 1 && ResumeThread(late) == 2 && WaitForSingleObject(late, 50) == 258 && ResumeThread(late) == 1 && WaitForSingleObject(late, 5000) == 0); CloseHandle(late);
  H self_stopped = CreateThread(0, 0, (void *)parker, 0, 0, 0); while (!parked) Sleep(1); CHECK(WaitForSingleObject(self_stopped, 100) == 258 && parked == 1);
  CHECK(ResumeThread(self_stopped) == 1 && WaitForSingleObject(self_stopped, 5000) == 0 && parked == 2); CloseHandle(self_stopped);
  H busy = CreateThread(0, 0, (void *)spinner, 0, 0, 0); CHECK(SuspendThread(busy) == ~0u && GetLastError() == 5); parked = 3; CHECK(WaitForSingleObject(busy, 5000) == 0); CloseHandle(busy);

  u16 path[300]; CHECK(GetModuleFileNameExW(GetCurrentProcess(), 0, path, 300) > 10 && path[1] == ':');
  ModuleInfo info; CHECK(GetModuleInformation(GetCurrentProcess(), 0, &info, sizeof info) && info.base == GetModuleHandleW(0) && info.size && (char *)info.entry > (char *)info.base && (char *)info.entry < (char *)info.base + info.size);
  Memory m; m.cb = 0; CHECK(GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) && m.cb == sizeof m && m.working > 1000000 && m.peak >= m.working);

  u16 station[20]; u32 flags[3] = {0}, need = 0;
  CHECK(GetUserObjectInformationW(GetProcessWindowStation(), 2, station, sizeof station, &need) && wsame(station, u"WinSta0") && need == 16);
  CHECK(GetUserObjectInformationW(GetProcessWindowStation(), 1, flags, sizeof flags, 0) && flags[2] == 1);

  H dc = CreateICW(u"DISPLAY", 0, 0, 0); CHECK(dc && !ChoosePixelFormat(dc, 0) && !SwapBuffers(dc));
  u32 count = 0, got = 0; H f = CreateFileW(u"font.ttf", 0x80000000, 1, 0, 3, 0, 0); CHECK(f != (H)-1 && ReadFile(f, file, sizeof file, &got, 0) && got > 1000 && got < sizeof file); CloseHandle(f);
  CHECK(wide(dc, u"Xourier New", u"iiii") != wide(dc, u"Xourier New", u"WWWW")); // not there yet: another font answers
  CHECK(!AddFontMemResourceEx(path, 40, 0, &count) && GetLastError() == 87);
  H font = AddFontMemResourceEx(file, got, 0, &count); CHECK(font && count == 1);
  CHECK(wide(dc, u"Xourier New", u"iiii") == wide(dc, u"Xourier New", u"WWWW"));
  CHECK(RemoveFontMemResourceEx(font) && !RemoveFontMemResourceEx(font));
  done("sysinfo");
}
