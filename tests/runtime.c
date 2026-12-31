// What the Go, Rust and Python runtimes ask for: timers, file changes by handle, ntdll pipes, a DLL folder, old socket lookups.
#include "check.h"
typedef unsigned char u8;
typedef struct { uz status, info; u32 offset, offset_high; H event; } Overlapped;
typedef struct { uz status, info; } Io;
typedef struct { u16 length, room; const u16 *text; } Name;
typedef struct { u32 length; H root; Name *name; u32 attributes; void *security, *quality; } Object;
typedef struct { uz replace; H root; u32 bytes; u16 name[16]; } Rename;
typedef struct { char *name, **aliases; unsigned short kind, length; u8 **addresses; } Host;
typedef struct { u32 length; void *descriptor; int inherit; } Security;
typedef struct { H window; u32 message; uz wp, lp; u32 time; int x, y; } Msg;
typedef struct { u32 size; H window; u32 id, flags, message; H icon; u16 tip[128]; u32 state, mask; u16 info[256]; u32 version; u16 title[64]; u32 info_flags; u8 guid[16]; H balloon; } Notify;

API H CreateWaitableTimerExW(void *, const u16 *, u32, u32); API int SetWaitableTimer(H, const i64 *, int, void *, void *, int); API int CancelWaitableTimer(H); API u32 GetTickCount(void);
API int ConvertSidToStringSidW(const void *, u16 **); API int ProcessPrng(u8 *, uz); API void *LocalAlloc(u32, uz); API uz LocalSize(void *); API void *LocalFree(void *);
API int SetFileInformationByHandle(H, int, const void *, u32); API u32 GetFileAttributesW(const u16 *); API int GetFileSizeEx(H, i64 *);
API int ReadFileEx(H, void *, u32, Overlapped *, void *); API u32 SleepEx(u32, int);
API int NtWriteFile(H, H, void *, void *, Io *, const void *, u32, const i64 *, const u32 *); API u32 RtlNtStatusToDosError(int); API void RtlInitUnicodeString(Name *, const u16 *);
API int NtOpenFile(H *, u32, Object *, Io *, u32, u32); API int NtCreateNamedPipeFile(H *, u32, Object *, Io *, u32, u32, u32, u32, u32, u32, u32, u32, u32, const i64 *);
API int CreateDirectoryW(const u16 *, void *); API int CopyFileW(const u16 *, const u16 *, int); API H LoadLibraryW(const u16 *); API H LoadLibraryA(const char *); API void *GetProcAddress(H, const char *);
API int SetDllDirectoryW(const u16 *); API H GetModuleHandleW(const u16 *); API H GetCurrentProcess(void); API int K32EnumProcessModules(H, H *, u32, u32 *);
API H CreateIcon(H, int, int, u8, u8, const u8 *, const u8 *); API int DestroyIcon(H);
API void GetCurrentThreadStackLimits(uz *, uz *);
API int PathCchSkipRoot(const u16 *, const u16 **); API int PathCchCombineEx(u16 *, uz, const u16 *, const u16 *, u32);
API int SysReAllocStringLen(u16 **, const u16 *, u32); API u32 SysStringLen(const u16 *); API void SysFreeString(u16 *);
API int UuidCreate(u8 *); API int UuidToStringA(const u8 *, char **); API int RpcStringFreeA(char **);
API u32 SearchPathA(const char *, const char *, const char *, u32, char *, char **);
API int WritePrivateProfileStringA(const char *, const char *, const char *, const char *); API u32 GetPrivateProfileStringA(const char *, const char *, const char *, char *, u32, const char *);
typedef struct { u32 size, major, minor, build, platform; char pack[128]; unsigned short sp_major, sp_minor, suite; u8 type, reserved; } Version; API int VerifyVersionInfoA(const Version *, u32, u64);
CRT int _wputenv_s(const u16 *, const u16 *); CRT char *getenv(const char *); CRT int *__sys_nerr(void); CRT char **__sys_errlist(void);
API void GetSystemTimeAsFileTime(u64 *); API void Sleep(u32);
API Host *gethostbyname(const char *); API Host *gethostbyaddr(const void *, int, int); API void *getservbyname(const char *, const char *);
CRT void *_popen(const char *, const char *);
API int OpenProcessToken(H, u32, H *); API int GetTokenInformation(H, int, void *, u32, u32 *); API int ConvertStringSecurityDescriptorToSecurityDescriptorW(const u16 *, u32, void **, u32 *);
API H CreateWindowExW(u32, const u16 *, const u16 *, u32, int, int, int, int, H, H, H, void *); API int GetMessageW(Msg *, H, u32, u32); API uz SetTimer(H, uz, u32, void *);
API int Shell_NotifyIconW(u32, Notify *);
typedef struct { u32 size; H window; u32 id; u8 guid[16]; } Which; typedef struct { int l, t, r, b; } Box; API int Shell_NotifyIconGetRect(const Which *, Box *);

API int GetFileInformationByHandleEx(H, int, void *, u32); API int NtQueryDirectoryFile(H, H, void *, void *, Io *, void *, u32, int, int, void *, int); API int NtSetInformationFile(H, Io *, const void *, u32, int); API int NtQueryInformationProcess(H, int, void *, u32, u32 *); API int NtQueryInformationFile(H, Io *, void *, u32, int); API int NtReadFile(H, H, void *, void *, Io *, void *, u32, const i64 *, const u32 *); API int NtQueryVolumeInformationFile(H, Io *, void *, u32, int);
API void *AddVectoredExceptionHandler(u32, long (CB *)(void *)); API void *AddVectoredContinueHandler(u32, long (CB *)(void *)); API u32 RemoveVectoredExceptionHandler(void *); API u32 RemoveVectoredContinueHandler(void *); API void RaiseException(u32, u32, u32, const uz *);
API int GetProcessTimes(H, u64 *, u64 *, u64 *, u64 *);
API int IsThreadAFiber(void); API u16 *SysAllocStringByteLen(const char *, u32); API u32 SysStringByteLen(const u16 *); API u32 GetLogicalDriveStringsW(u32, u16 *);
API H CreateStatusWindowW(int, const u16 *, H, u32); API H CreateToolbarEx(H, u32, u32, int, H, uz, const void *, int, int, int, int, int, u32);

API H CreateFileMappingW(H, void *, u32, u32, u32, const u16 *); API H OpenFileMappingW(u32, int, const u16 *); API char *MapViewOfFile(H, u32, u32, u32, uz); API H CreateEventW(void *, int, int, const u16 *); API H OpenEventW(u32, int, const u16 *); API int SetEvent(H); API u32 WaitForMultipleObjects(u32, const H *, int, u32);

static int continued; static long CB carry_on(void *p) { return -1; } static long CB after(void *p) { continued++; return 0; }
static volatile u32 told_error = 99, told_bytes;
static void CB read_done(u32 error, u32 bytes, Overlapped *o) { told_error = error; told_bytes = bytes; }

// what a second program does with names that the first one made. The two widths run at the same time, so each has its own
#define SHARED_BLOCK (sizeof(uz) == 8 ? L"rt-shared-64" : L"rt-shared-32")
#define SHARED_GO (sizeof(uz) == 8 ? L"rt-go-64" : L"rt-go-32")
static void peer(void) {
  H block = OpenFileMappingW(0xF001F, 0, SHARED_BLOCK), go = OpenEventW(0x1F0003, 0, SHARED_GO), made = CreateEventW(0, 1, 0, SHARED_GO); u32 there = GetLastError(); char *p = block ? MapViewOfFile(block, 6, 0, 0, 0) : 0;
  if (!p || !go || !made || there != 183 || !same(p, "ping")) ExitProcess(1);
  p[1] = 'o'; SetEvent(go); ExitProcess(5);
}

void start(void) {
  const char *line = GetCommandLineA(); while (*line && !same(line, " peer")) line++; if (*line) peer();
  // a timer that is waited for, once, again and again, and stopped
  H timer = CreateWaitableTimerExW(0, 0, 0, 0x1F0003); i64 due = -500000; CHECK(timer && WaitForSingleObject(timer, 0) == 258); // 50 ms
  u32 began = GetTickCount(); CHECK(SetWaitableTimer(timer, &due, 0, 0, 0, 0) && WaitForSingleObject(timer, 0) == 258 && !WaitForSingleObject(timer, 5000)); u32 took = GetTickCount() - began; CHECK(took >= 45 && took < 2000);
  CHECK(WaitForSingleObject(timer, 0) == 258); // waiting used up the signal
  CHECK(SetWaitableTimer(timer, &due, 20, 0, 0, 0) && !WaitForSingleObject(timer, 5000) && !WaitForSingleObject(timer, 5000)); CHECK(CancelWaitableTimer(timer) && WaitForSingleObject(timer, 100) == 258); CloseHandle(timer);

  static const u8 administrators[16] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0}; u16 *text = 0; CHECK(ConvertSidToStringSidW(administrators, &text) && wsame(text, L"S-1-5-32-544")); LocalFree(text);
  u8 random[32] = {0}; int some = 0; CHECK(ProcessPrng(random, 32)); for (int i = 0; i < 32; i++) some |= random[i]; CHECK(some);
  void *p = LocalAlloc(0, 10); CHECK(LocalSize(p) >= 10); LocalFree(p);

  // cut short, renamed and deleted through the handle alone
  H f = CreateFileW(L"rt.tmp", 0xC0010000, 0, 0, 2, 0, 0); u32 n = 0; CHECK(WriteFile(f, "0123456789", 10, &n, 0));
  i64 end = 4, size = 0; CHECK(SetFileInformationByHandle(f, 6, &end, 8) && GetFileSizeEx(f, &size) && size == 4);
  Rename to = {0, 0, 14, L"rt2.tmp"}; CHECK(SetFileInformationByHandle(f, 3, &to, sizeof to) && GetFileAttributesW(L"rt.tmp") == ~0u && GetFileAttributesW(L"rt2.tmp") != ~0u);
  char b[16] = {0}; Overlapped o = {0}; o.offset = 1; CHECK(ReadFileEx(f, b, 8, &o, (void *)read_done) && told_error == 99); CHECK(SleepEx(1000, 1) == 0xC0 && !told_error && told_bytes == 3 && same(b, "123"));
  Io io = {0}; CHECK(!NtWriteFile(f, 0, 0, 0, &io, "ab", 2, 0, 0) && io.info == 2); CHECK(RtlNtStatusToDosError((int)0xC0000034) == 2);
  u8 gone = 1; CHECK(SetFileInformationByHandle(f, 4, &gone, 1) && CloseHandle(f) && GetFileAttributesW(L"rt2.tmp") == ~0u);

  // a pipe without a name, the way Rust makes one
  Name root_name, none; RtlInitUnicodeString(&root_name, L"\\Device\\NamedPipe\\"); RtlInitUnicodeString(&none, L""); CHECK(root_name.length == 36 && root_name.room == 38);
  Object a = {sizeof a, 0, &root_name}; H folder = 0, server = 0, client = 0; CHECK(!NtOpenFile(&folder, 0x80100000, &a, &io, 7, 0x20));
  a.root = folder; a.name = &none; i64 wait = -1200000000; CHECK(!NtCreateNamedPipeFile(&server, 0x80100000, &a, &io, 2, 2, 0x20, 0, 0, 0, 1, 4096, 4096, &wait));
  a.root = server; CHECK(!NtOpenFile(&client, 0x40100000, &a, &io, 3, 0x60)); CHECK(WriteFile(client, "ping", 4, &n, 0) && ReadFile(server, b, 16, &n, 0) && n == 4); b[4] = 0; CHECK(same(b, "ping"));
  CloseHandle(client); CloseHandle(server); CloseHandle(folder);

  // a DLL that is only found after the program names its folder
  CreateDirectoryW(L"rtsub", 0); CHECK(CopyFileW(L"own.dll", L"rtsub\\elsewhere.dll", 0)); CHECK(!LoadLibraryW(L"elsewhere.dll")); CHECK(SetDllDirectoryW(L"rtsub") && LoadLibraryW(L"elsewhere.dll"));
  H modules[64]; u32 needed = 0; CHECK(K32EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &needed) && needed >= 2 * sizeof(H) && modules[0] == GetModuleHandleW(0));

  static const u8 see[32], color[8 * 8 * 4]; H icon = CreateIcon(0, 8, 8, 1, 32, see, color); CHECK(icon && DestroyIcon(icon));

  // the older socket lookups, and the numbers wsock32 gives them (not those of ws2_32)
  Host *h = gethostbyname("localhost"); CHECK(h && h->kind == 2 && h->length == 4 && h->addresses[0] && h->addresses[0][0] == 127 && h->addresses[0][3] == 1);
  static const u8 loop[4] = {127, 0, 0, 1}; h = gethostbyaddr(loop, 4, 2); CHECK(h && same(h->name, "localhost"));
  u8 *s = getservbyname("http", "tcp"); CHECK(s); if (s) { u8 *port = s + (sizeof(void *) == 8 ? 3 : 2) * sizeof(void *); CHECK(port[0] == 0 && port[1] == 80); }
  H sockets = LoadLibraryA("wsock32.dll"); CHECK(GetProcAddress(sockets, (char *)10) == GetProcAddress(sockets, "inet_addr") && GetProcAddress(sockets, (char *)12) == GetProcAddress(sockets, "ioctlsocket"));

  CHECK(!_popen("dir", "r"));
  const u16 *rest = 0; CHECK(!PathCchSkipRoot(L"C:\\a", &rest) && rest[0] == 'a' && rest[1] == 0); CHECK(!PathCchSkipRoot(L"\\\\pc\\share\\b", &rest) && rest[0] == 'b'); CHECK(PathCchSkipRoot(L"a", &rest) < 0);
  // the ntdll ways to ask about a file, and a folder listed through its handle
  H g = CreateFileW(L"rt3.tmp", 0xC0000000, 0, 0, 2, 0, 0); CHECK(WriteFile(g, "12345", 5, &n, 0));
  struct { i64 allocation, end; u32 links; u8 dying, folder; } about = {0}; CHECK(!NtQueryInformationFile(g, &io, &about, sizeof about, 5) && about.end == 5 && about.links == 1 && !about.folder);
  i64 at = -1; CHECK(!NtQueryInformationFile(g, &io, &at, 8, 14) && at == 5);
  i64 from = 1; CHECK(!NtReadFile(g, 0, 0, 0, &io, b, 8, &from, 0) && io.info == 4 && b[0] == '2'); from = 5; CHECK(NtReadFile(g, 0, 0, 0, &io, b, 8, &from, 0) == (int)0xC0000011 && !io.info);
  u32 device[2] = {0}; CHECK(!NtQueryVolumeInformationFile(g, &io, device, 8, 4) && device[0] == 7); CloseHandle(g);
  CHECK(CreateDirectoryW(L"rtlist", 0)); CHECK(CloseHandle(CreateFileW(L"rtlist\\a", 0x40000000, 0, 0, 2, 0, 0)));
  H listed = CreateFileW(L"rtlist", 1, 7, 0, 3, 0x02000000, 0); u8 list[512]; CHECK(!GetFileInformationByHandleEx(listed, 15, list, 40) && GetLastError() == 234); CHECK(GetFileInformationByHandleEx(listed, 15, list, sizeof list));
  int entries = 0, seen = 0; for (u8 *e = list;; e += *(u32 *)e) { entries++; if (*(u32 *)(e + 60) == 2 && *(u16 *)(e + 68) == 'a') seen = 1; if (!*(u32 *)e) break; } CHECK(seen && entries == 3); // ".", ".." and "a"
  { Io q = {0}; int n = 0, a = 0; CHECK(!NtQueryDirectoryFile(listed, 0, 0, 0, &q, list, sizeof list, 1, 0, 0, 1) && q.info);
    for (u8 *e = list;; e += *(u32 *)e) { n++; if (*(u32 *)(e + 60) == 2 && *(u16 *)(e + 64) == 'a') a = 1; if (!*(u32 *)e) break; } CHECK(a && n == 3);
    CHECK(NtQueryDirectoryFile(listed, 0, 0, 0, &q, list, sizeof list, 1, 0, 0, 0) == (int)0x80000006);
    uz about[6] = {0}; u32 got = 0; CHECK(!NtQueryInformationProcess((H)(uz)-1, 0, about, sizeof about, &got) && got == sizeof about && about[0] == 259 && about[1] && about[4] && about[5] && about[4] != about[5]);
    H z = CreateFileW(L"rtlist\\z", 0xC0010000, 0, 0, 2, 0, 0); i64 end = 7; CHECK(!NtSetInformationFile(z, &q, &end, 8, 20) && !NtQueryInformationFile(z, &q, list, 24, 5) && *(i64 *)(list + 8) == 7);
    u8 gone = 1; CHECK(!NtSetInformationFile(z, &q, &gone, 1, 13)); CloseHandle(z); CHECK(GetFileAttributesW(L"rtlist\\z") == ~0u); }
  CHECK(!GetFileInformationByHandleEx(listed, 14, list, sizeof list) && GetLastError() == 18); CloseHandle(listed);
  void *first = AddVectoredExceptionHandler(1, carry_on), *then = AddVectoredContinueHandler(1, after); RaiseException(0xE0000001, 0, 0, 0); CHECK(continued == 1); CHECK(RemoveVectoredContinueHandler(then) && RemoveVectoredExceptionHandler(first));
  u64 born[2], unused[3], present; CHECK(GetProcessTimes(GetCurrentProcess(), &born[0], &unused[0], &unused[1], &unused[2])); Sleep(30); CHECK(GetProcessTimes(GetCurrentProcess(), &born[1], &unused[0], &unused[1], &unused[2])); GetSystemTimeAsFileTime(&present); CHECK(born[0] == born[1] && born[0] < present && present - born[0] < 600000000ull);
  CHECK(!IsThreadAFiber()); u16 drives[16]; CHECK(GetLogicalDriveStringsW(16, drives) == 8 && drives[0] == 'C' && drives[4] == 'Z');
  u16 *bytes = SysAllocStringByteLen("abc", 3); CHECK(SysStringByteLen(bytes) == 3 && SysStringLen(bytes) == 1); SysFreeString(bytes);

  // names that two programs share
  CHECK(!OpenFileMappingW(4, 0, L"rt-nothing") && GetLastError() == 2); CHECK(!OpenEventW(2, 0, L"rt-nothing") && GetLastError() == 2);
  H block = CreateFileMappingW((H)-1, 0, 4, 0, 4096, SHARED_BLOCK); char *both = MapViewOfFile(block, 6, 0, 0, 0); CHECK(both); both[0] = 'p'; both[1] = 'i'; both[2] = 'n'; both[3] = 'g';
  H go = CreateEventW(0, 0, 0, SHARED_GO); CHECK(go && WaitForSingleObject(go, 0) == 258);
  struct { u32 cb; uz rest[20]; } si = {0}; si.cb = sizeof(uz) == 8 ? 104 : 68; struct { H process, thread; u32 pid, tid; } pi = {0}; char command[] = "runtime.exe peer"; CHECK(CreateProcessA(0, command, 0, 0, 1, 0, 0, 0, &si, &pi));
  H either[2] = {go, pi.process}; CHECK(!WaitForMultipleObjects(2, either, 0, 10000) && both[1] == 'o'); u32 code = 0; CHECK(!WaitForSingleObject(pi.process, 10000) && GetExitCodeProcess(pi.process, &code) && code == 5);
  CHECK(WaitForSingleObject(go, 0) == 258); CloseHandle(go); CloseHandle(block);

  u16 joined[64]; CHECK(!PathCchCombineEx(joined, 64, L"C:\\d", L"e", 0) && joined[3] == 'd' && joined[5] == 'e' && !joined[6]); CHECK(PathCchCombineEx(joined, 3, L"C:\\d", L"e", 0) < 0 && !joined[0]);
  u16 *bstr = 0; CHECK(SysReAllocStringLen(&bstr, L"ab", 2) && SysStringLen(bstr) == 2); CHECK(SysReAllocStringLen(&bstr, 0, 5) && SysStringLen(bstr) == 5 && bstr[1] == 'b'); SysFreeString(bstr);
  u8 uuid[16]; char *id = 0; CHECK(!UuidCreate(uuid) && !UuidToStringA(uuid, &id) && id[8] == '-' && id[14] == '4' && !id[36]); CHECK(!RpcStringFreeA(&id) && !id);
  char ini[32], found[300], *file = 0; CHECK(WritePrivateProfileStringA("s", "k", "v", ".\\rt.ini") && WritePrivateProfileStringA("s", "l", "w", ".\\rt.ini"));
  CHECK(GetPrivateProfileStringA("s", "k", "", ini, sizeof ini, ".\\rt.ini") == 1 && ini[0] == 'v'); CHECK(GetPrivateProfileStringA("s", 0, "", ini, sizeof ini, ".\\rt.ini") >= 3 && ini[0] == 'k' && !ini[1] && ini[2] == 'l');
  CHECK(SearchPathA(".", "rt.ini", 0, sizeof found, found, &file) && file && file[0] == 'r' && file[2] == '.');
  Version want = {sizeof want, 6, 1}; CHECK(VerifyVersionInfoA(&want, 3, 3 | 3 << 3)); want.major = 99; CHECK(!VerifyVersionInfoA(&want, 3, 3 | 3 << 3));
  CHECK(!_wputenv_s(L"RT_WIDE", L"yes") && getenv("RT_WIDE") && getenv("RT_WIDE")[0] == 'y'); CHECK(*__sys_nerr() == 43 && __sys_errlist()[2][0] == 'N');
  volatile u32 *shared = (volatile u32 *)0x7FFE0000; u64 now = 0; GetSystemTimeAsFileTime(&now); u64 there = (u64)shared[6] << 32 | shared[5]; CHECK(shared[0x26C / 4] == 10 && there + 100000000 > now && now + 100000000 > there); // the time Go reads
  u32 before = shared[2]; Sleep(30); CHECK(shared[2] - before >= 100000);
  uz low = 0, high = 0; GetCurrentThreadStackLimits(&low, &high); CHECK(low && low < (uz)&low && (uz)&low < high);

  // who am I, and a folder for nobody else: how PyInstaller unpacks
  H token = 0; u8 user[64]; u32 need = 0; CHECK(OpenProcessToken(GetCurrentProcess(), 8, &token)); CHECK(!GetTokenInformation(token, 1, 0, 0, &need) && GetLastError() == 122 && need >= 36);
  CHECK(GetTokenInformation(token, 1, user, sizeof user, &need) && ConvertSidToStringSidW(*(void **)user, &text)); u32 elevated = 1; CHECK(GetTokenInformation(token, 20, &elevated, 4, &need) && !elevated);
  u8 groups[64]; CHECK(GetTokenInformation(token, 2, groups, sizeof groups, &need) && *(u32 *)groups == 1); u16 *group; CHECK(ConvertSidToStringSidW(*(void **)(groups + sizeof(void *)), &group) && group[9] == '5' && group[10] == '4' && group[11] == '5'); LocalFree(group);
  u16 sddl[96], *to_ = sddl; for (const u16 *c = L"D:(A;;FA;;;"; *c;) *to_++ = *c++; for (const u16 *c = text; *c;) *to_++ = *c++; *to_++ = ')'; *to_ = 0; LocalFree(text); CloseHandle(token);
  Security mine = {sizeof mine, 0, 0}; CHECK(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, 1, &mine.descriptor, 0) && mine.descriptor); CHECK(CreateDirectoryW(L"rtmine", &mine)); LocalFree(mine.descriptor);
  void *everyone = 0; CHECK(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;FA;;;WD)", 1, &everyone, 0) && !everyone);

  // an icon in the menu bar; the robot right-clicks it
  H window = CreateWindowExW(0, L"STATIC", L"tray", 0, 0, 0, 0, 0, (H)(uz)-3, 0, 0, 0); CHECK(window);
  CHECK(CreateStatusWindowW(0x40000000, L"ready", window, 5)); CHECK(CreateToolbarEx(window, 0x40000000, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, sizeof(uz) == 8 ? 32 : 20));
  static Notify note; note.size = sizeof note; note.window = window; note.id = 7; note.flags = 1 | 2 | 4; note.message = 0x8001; note.icon = CreateIcon(0, 8, 8, 1, 32, see, color); note.tip[0] = 'T';
  CHECK(Shell_NotifyIconW(0, &note)); CHECK(!Shell_NotifyIconW(0, &note)); CHECK(Shell_NotifyIconW(1, &note)); note.version = 4; CHECK(Shell_NotifyIconW(4, &note));
  Which which = {sizeof which, window, 7}; Box place = {0}; CHECK(!Shell_NotifyIconGetRect(&which, &place) && place.r > place.l && place.b > place.t); which.id = 8; CHECK(Shell_NotifyIconGetRect(&which, &place) < 0);
  SetTimer(window, 1, 15000, 0); Msg msg; int clicked = 0; while (!clicked && GetMessageW(&msg, 0, 0, 0) > 0 && msg.message != 0x113) if (msg.message == 0x8001 && msg.window == window && (msg.lp & 0xFFFF) == 0x7B) clicked = (int)(msg.lp >> 16 & 0xFFFF);
  note.size = 0; note.flags = 4; CHECK(Shell_NotifyIconW(1, &note)); CHECK(Shell_NotifyIconW(4, &note)); note.size = sizeof note;
  CHECK(clicked == 7); CHECK(Shell_NotifyIconW(2, &note)); CHECK(!Shell_NotifyIconW(2, &note));
  done("runtime");
}
