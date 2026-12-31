// Calls many programs make: atoms, waits that run by themselves, work items, and what the machine and the module are.
#include "check.h"
typedef unsigned char u8;
API H FindFirstChangeNotificationW(const u16 *, int, u32); API int FindNextChangeNotification(H); API int FindCloseChangeNotification(H); API uz SHGetFileInfoW(const u16 *, u32, void *, u32, u32); API int ImageList_GetImageCount(H); API int CreateDirectoryW(const u16 *, void *);
API u16 AddAtomW(const u16 *); API u16 FindAtomW(const u16 *); API u16 FindAtomA(const char *); API u16 DeleteAtom(u16); API u32 GetAtomNameA(u16, char *, int); API u16 GlobalFindAtomW(const u16 *);
API H CreateEventW(void *, int, int, const u16 *); API int SetEvent(H); API void Sleep(u32);
API int RegisterWaitForSingleObject(H *, H, void *, void *, u32, u32); API int UnregisterWaitEx(H, H); API int UnregisterWait(H); API int QueueUserWorkItem(void *, void *, u32);
API int GetLogicalProcessorInformation(void *, u32 *); API int GetLogicalProcessorInformationEx(int, void *, u32 *); API u32 GetActiveProcessorCount(u16);
API int GetProcessMitigationPolicy(H, int, void *, uz); API int SetProcessMitigationPolicy(int, void *, uz); API int GetThreadTimes(H, u64 *, u64 *, u64 *, u64 *);
API int K32GetProcessMemoryInfo(H, void *, u32); API u32 K32GetModuleBaseNameW(H, H, u16 *, u32); API u32 GetWindowsDirectoryA(char *, u32); API u32 GetTempFileNameA(const char *, const char *, u32, char *);
API int DeleteFileA(const char *); API u32 LocaleNameToLCID(const u16 *, u32); API int LCIDToLocaleName(u32, u16 *, int, u32); API int GetDynamicTimeZoneInformation(void *);

API u32 timeGetTime(void); API u32 timeSetEvent(u32, u32, void *, uz, u32); API u32 timeKillEvent(u32); API u32 waveOutGetNumDevs(void);
API int EnumDisplaySettingsW(const u16 *, u32, void *); API int ChangeDisplaySettingsW(void *, u32); API int EnumDisplayDevicesW(const u16 *, u32, void *, u32); API int RegisterHotKey(H, int, u32, u32);
API u32 GetShortPathNameA(const char *, char *, u32); API u32 GetLongPathNameA(const char *, char *, u32); API int Wow64DisableWow64FsRedirection(void **); API int Wow64RevertWow64FsRedirection(void *);
static H a_ticked;
static volatile int signaled, timed, worked, ticks;
static void CB tick(u32 id, u32 msg, uz data, uz a, uz b) { if (data == 7 && ++ticks == 3) SetEvent(a_ticked); }
static void CB woke(void *p, u8 late) { if (late) timed++; else signaled++; SetEvent((H)p); }
static u32 CB work(void *p) { worked++; SetEvent((H)p); return 0; }

void start(void) {
  u16 a = AddAtomW(L"common atom"); CHECK(a >= 0xC000 && FindAtomW(L"COMMON ATOM") == a && FindAtomA("common atom") == a && !GlobalFindAtomW(L"common atom"));
  char text[64]; CHECK(GetAtomNameA(a, text, sizeof text) == 11 && same(text, "common atom")); CHECK(!DeleteAtom(a) && !FindAtomW(L"common atom"));

  H go = CreateEventW(0, 0, 0, 0), seen = CreateEventW(0, 0, 0, 0), wait = 0;
  CHECK(RegisterWaitForSingleObject(&wait, go, (void *)woke, seen, -1, 8)); SetEvent(go); CHECK(!WaitForSingleObject(seen, 10000) && signaled == 1 && !timed); CHECK(UnregisterWaitEx(wait, (H)-1));
  CHECK(RegisterWaitForSingleObject(&wait, go, (void *)woke, seen, 20, 0)); CHECK(!WaitForSingleObject(seen, 10000) && !WaitForSingleObject(seen, 10000) && timed >= 2); CHECK(UnregisterWaitEx(wait, (H)-1));
  int were = timed; Sleep(100); CHECK(timed == were); // no more calls afterwards
  CHECK(RegisterWaitForSingleObject(&wait, go, (void *)woke, seen, -1, 0) && UnregisterWait(wait)); CHECK(!UnregisterWait((H)0));
  CHECK(QueueUserWorkItem((void *)work, seen, 0) && !WaitForSingleObject(seen, 10000) && worked == 1);

  u32 n = GetActiveProcessorCount(0xFFFF), len = 0; static u8 info[8192]; CHECK(n >= 1);
  CHECK(!GetLogicalProcessorInformation(0, &len) && GetLastError() == 122 && len == (n + 2) * (sizeof(uz) == 8 ? 32 : 24)); CHECK(GetLogicalProcessorInformation(info, &len) && *(uz *)info == 1);
  len = 0; CHECK(!GetLogicalProcessorInformationEx(0, 0, &len) && GetLastError() == 122 && len == n * (sizeof(uz) == 8 ? 48 : 44)); CHECK(GetLogicalProcessorInformationEx(0, info, &len) && *(u32 *)info == 0 && *(u32 *)(info + 4) * n == len && *(uz *)(info + 32) == 1);
  len = sizeof info; CHECK(GetLogicalProcessorInformationEx(0xFFFF, info, &len) && len > 0);

  u8 policy[8] = {9, 9}; CHECK(GetProcessMitigationPolicy((H)-1, 1, policy, 4) && !policy[0] && !policy[1]); CHECK(!SetProcessMitigationPolicy(1, policy, 4) && GetLastError() == 50);
  u64 t[4]; CHECK(GetThreadTimes((H)-2, t, t + 1, t + 2, t + 3) && t[0]);
  static uz memory[16]; CHECK(K32GetProcessMemoryInfo((H)-1, memory, sizeof memory) && memory[2]);
  u16 name[64]; CHECK(K32GetModuleBaseNameW((H)-1, 0, name, 64) == 10 && name[0] == 'c' && name[6] == '.');
  CHECK(GetWindowsDirectoryA(text, sizeof text) == 10 && same(text, "C:\\Windows"));
  char made[260]; CHECK(GetTempFileNameA(".", "cm", 0, made) && DeleteFileA(made));
  CHECK(LocaleNameToLCID(L"en-US", 0) == 0x409 && LCIDToLocaleName(0x409, name, 64, 0) == 6 && name[0] == 'e' && name[3] == 'U');
  static u8 zone[432]; CHECK(GetDynamicTimeZoneInformation(zone) >= 0);
  a_ticked = CreateEventW(0, 0, 0, 0); u32 from = timeGetTime(), timer = timeSetEvent(10, 1, (void *)tick, 7, 1); CHECK(timer && !WaitForSingleObject(a_ticked, 10000) && timeGetTime() - from >= 25);
  CHECK(!timeKillEvent(timer) && timeKillEvent(timer) == 97); were = ticks; Sleep(60); CHECK(ticks <= were + 1);
  CHECK(timeSetEvent(10, 1, seen, 0, 0x10) && !WaitForSingleObject(seen, 10000)); // an event instead of a function, once
  CHECK(!waveOutGetNumDevs());
  static u8 mode[220], device[840]; CHECK(EnumDisplaySettingsW(0, -1, mode) && *(u32 *)(mode + 172) >= 640 && *(u32 *)(mode + 176) >= 480 && *(u32 *)(mode + 168) == 32 && !EnumDisplaySettingsW(0, 1, mode));
  CHECK(!ChangeDisplaySettingsW(mode, 0)); *(u32 *)(mode + 172) = 1; CHECK(ChangeDisplaySettingsW(mode, 0) == -2);
  *(u32 *)device = sizeof device; CHECK(EnumDisplayDevicesW(0, 0, device, 0) && *(u32 *)(device + 324) == 5 && ((u16 *)(device + 4))[4] == 'D' && !EnumDisplayDevicesW(0, 1, device, 0));
  CHECK(!RegisterHotKey(0, 1, 0, 'A') && GetLastError() == 1409);
  CHECK(GetTempFileNameA(".", "cm", 0, made) && GetShortPathNameA(made, text, sizeof text) && GetLongPathNameA(made, text, sizeof text) && DeleteFileA(made));
  void *old; CHECK(Wow64DisableWow64FsRedirection(&old) && Wow64RevertWow64FsRedirection(old));
  CreateDirectoryW(L"watched", 0); DeleteFileA("watched\\new.txt"); // a watched folder says when something in it changes
  H watch = FindFirstChangeNotificationW(L"watched", 0, 1); CHECK(watch != (H)-1 && WaitForSingleObject(watch, 0) == 0x102);
  H made_file = CreateFileW(L"watched\\new.txt", 0x40000000, 0, 0, 2, 0x80, 0); CHECK(made_file != (H)-1); CloseHandle(made_file);
  CHECK(!WaitForSingleObject(watch, 10000) && FindNextChangeNotification(watch) && WaitForSingleObject(watch, 0) == 0x102);
  CHECK(DeleteFileA("watched\\new.txt") && !WaitForSingleObject(watch, 10000)); CHECK(FindCloseChangeNotification(watch) && !FindNextChangeNotification(watch));
  CHECK(FindFirstChangeNotificationW(L"no such folder", 0, 1) == (H)-1);
  u8 about[696] = {0}; uz pictures = SHGetFileInfoW(L"notes.txt", 0x80, about, sizeof(void *) == 8 ? 696 : 692, 0x4000 | 0x10 | 1); CHECK(pictures && ImageList_GetImageCount((H)pictures) >= 1);
  CHECK(SHGetFileInfoW(L"a.\u00fc\u00fc\u00fc\u00fc\u00fc\u00fc\u00fc\u00fc", 0x80, about, sizeof(void *) == 8 ? 696 : 692, 0x4000 | 0x10 | 1)); // an ending that is cut in the middle of a letter
  done("common");
}
