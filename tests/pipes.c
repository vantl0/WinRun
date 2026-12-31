// Named pipes between two programs: this one is the server and starts itself again as the client.
#include "check.h"
API H CreateNamedPipeA(const char *, u32, u32, u32, u32, u32, u32, void *); API H CreateFileA(const char *, u32, u32, void *, u32, u32, H);
API int ConnectNamedPipe(H, void *); API int DisconnectNamedPipe(H); API int WaitNamedPipeA(const char *, u32); API int PeekNamedPipe(H, void *, u32, u32 *, u32 *, u32 *);
API int SetNamedPipeHandleState(H, u32 *, u32 *, u32 *); API int TransactNamedPipe(H, void *, u32, void *, u32, u32 *, void *); API int CallNamedPipeA(const char *, void *, u32, void *, u32, u32 *, u32);
API int GetNamedPipeClientProcessId(H, u32 *); API int GetNamedPipeServerProcessId(H, u32 *); API int GetNamedPipeInfo(H, u32 *, u32 *, u32 *, u32 *); API int CreatePipe(H *, H *, void *, u32);
API u32 GetFileType(H); API H CreateEventA(void *, int, int, const char *); API int GetOverlappedResult(H, void *, u32 *, int); API int CancelIo(H); API int CancelIoEx(H, void *);
API H CreateIoCompletionPort(H, H, uz, u32); API int GetQueuedCompletionStatus(H, u32 *, uz *, void **, u32); API int ReadFileEx(H, void *, u32, void *, void *); API u32 SleepEx(u32, int);
API void Sleep(u32); API u32 GetModuleFileNameA(H, char *, u32); API int SetHandleInformation(H, u32, u32);
API H CreateThread(void *, uz, void *, void *, u32, u32 *); API int GetExitCodeThread(H, u32 *); API int FlushFileBuffers(H);
typedef struct { uz status, count; u32 lo, hi; H event; } Over;
typedef struct { u32 cb; char *reserved, *desktop, *title; u32 x, y, xs, ys, xc, yc, fill, flags; u16 show, cb2; char *r2; H in, out, err; } Startup;
typedef struct { H process, thread; u32 pid, tid; } Process;

#define NAME (sizeof(void *) == 4 ? "\\\\.\\pipe\\WinRun-Test32" : "\\\\.\\pipe\\WinRun-Test64") // both sizes run at once
#define BAD ((H)(uz)-1)
#define BIG 600000
static char first[BIG], second[BIG];
static H client(u32 access) { return CreateFileA(NAME, access, 0, 0, 3, 0, 0); }
static H server(u32 open, u32 mode) { return CreateNamedPipeA(NAME, open, mode, 1, 4096, 4096, 0, 0); }
static int refused(u32 access, u32 error) { return client(access) == BAD && GetLastError() == error; }
static H start_child(const char *what, H out, u32 *pid) { // out: what the child gets as its output, or for "hear" as its input
  char line[600]; int n = 0, hears = same(what, "hear"); line[n++] = '"'; n += GetModuleFileNameA(0, line + n, 500); line[n++] = '"'; line[n++] = ' '; while (*what) line[n++] = *what++; line[n] = 0;
  Startup si = {0}; Process pi = {0}; si.cb = sizeof si; if (out) { si.flags = 0x100; si.out = out; if (hears) si.in = out, si.out = GetStdHandle(-11); }
  CHECK(CreateProcessA(0, line, 0, 0, 1, 0, 0, 0, &si, &pi)); if (pid) *pid = pi.pid; CloseHandle(pi.thread); return pi.process;
}
static void finish_child(H p) { u32 code = 99; CHECK(WaitForSingleObject(p, 20000) == 0 && GetExitCodeProcess(p, &code) && code == 0); CloseHandle(p); }
static u32 told; static void CB routine(u32 error, u32 count, Over *o) { told = error ? 1000 + error : count; }

static void as_client(void) { // answers the overlapped part
  char b[64]; u32 n, id = 0; H c = client(0xC0000000); CHECK(c != BAD && GetNamedPipeServerProcessId(c, &id) && id);
  Sleep(100); CHECK(WriteFile(c, "ready", 5, &n, 0)); Sleep(200);
  u32 total = 0, wrong = 0; while (total < 2 * BIG && ReadFile(c, first, BIG, &n, 0)) { for (u32 i = 0; i < n; i++) wrong += first[i] != (total + i < BIG ? 'a' : 'b'); total += n; }
  CHECK(total == 2 * BIG && !wrong); CHECK(WriteFile(c, "done", 4, &n, 0)); CHECK(ReadFile(c, b, 2, &n, 0) && n == 2); CHECK(WriteFile(c, "yes", 3, &n, 0)); CloseHandle(c);
}
static void as_talker(void) { // messages
  char b[64]; u32 n, mode = 2; H c = client(0xC0000000); CHECK(c != BAD && SetNamedPipeHandleState(c, &mode, 0, 0));
  CHECK(WriteFile(c, "hello world", 11, &n, 0) && n == 11); CHECK(TransactNamedPipe(c, "ping", 4, b, 64, &n, 0) && n == 4 && b[1] == 'o'); CloseHandle(c);
}

static void as_listener(void) { // its input is the end of a named pipe
  char b[8]; u32 n, avail = 0; H in = GetStdHandle(-10); CHECK(GetFileType(in) == 3);
  CHECK(ReadFile(in, b, 1, &n, 0) && n == 1 && b[0] == 'h'); CHECK(PeekNamedPipe(in, b, 8, &n, &avail, 0) && n == 3 && avail == 3 && b[0] == 'e');
  CHECK(ReadFile(in, b, 8, &n, 0) && n == 3); CHECK(!ReadFile(in, b, 8, &n, 0) && GetLastError() == 109); CHECK(!PeekNamedPipe(in, 0, 0, 0, &avail, 0) && GetLastError() == 109);
}

static void one_program(void) { // both ends in one thread
  char b[64]; u32 n, avail, left, flags, out, in, most;
  CHECK(refused(0xC0000000, 2)); CHECK(!WaitNamedPipeA(NAME, 20) && GetLastError() == 2);
  H s = server(3, 0); CHECK(s != BAD); CHECK(!ReadFile(s, b, 1, &n, 0) && GetLastError() == 536); CHECK(WaitNamedPipeA(NAME, 20));
  H c = CreateFileA(sizeof(void *) == 4 ? "\\\\.\\PIPE\\winrun-TEST32" : "\\\\.\\PIPE\\winrun-TEST64", 0xC0000000, 0, 0, 3, 0, 0); CHECK(c != BAD); CHECK(!ConnectNamedPipe(s, 0) && GetLastError() == 535);
  CHECK(refused(0xC0000000, 231)); CHECK(!WaitNamedPipeA(NAME, 20) && GetLastError() == 121);
  CHECK(server(3 | 0x80000, 0) == BAD && GetLastError() == 5); CHECK(server(3, 0) == BAD && GetLastError() == 231);
  CHECK(GetFileType(s) == 3 && GetFileType(c) == 3); CHECK(GetNamedPipeInfo(s, &flags, &out, &in, &most) && flags == 1 && out == 4096 && most == 1);
  CHECK(WriteFile(c, "hello", 5, &n, 0) && n == 5); CHECK(PeekNamedPipe(s, b, 3, &n, &avail, &left) && n == 3 && avail == 5 && left == 0);
  CHECK(ReadFile(s, b, 64, &n, 0) && n == 5 && b[4] == 'o'); CHECK(WriteFile(s, "back", 4, &n, 0)); CHECK(ReadFile(c, b, 64, &n, 0) && n == 4);
  CHECK(WriteFile(c, "x", 1, &n, 0)); CHECK(CloseHandle(c));
  CHECK(ReadFile(s, b, 64, &n, 0) && n == 1); CHECK(!ReadFile(s, b, 64, &n, 0) && GetLastError() == 109);
  CHECK(!PeekNamedPipe(s, 0, 0, 0, &avail, 0) && GetLastError() == 109); CHECK(!WriteFile(s, "y", 1, &n, 0) && GetLastError() == 232);
  CHECK(DisconnectNamedPipe(s)); CHECK(!ReadFile(s, b, 1, &n, 0) && GetLastError() == 233); CHECK(refused(0xC0000000, 231));
  CHECK(CloseHandle(s)); CHECK(refused(0xC0000000, 2));
  H r, w; CHECK(CreatePipe(&r, &w, 0, 0) && WriteFile(w, "z", 1, &n, 0) && CloseHandle(w)); // an unnamed one says that it is over, too
  CHECK(PeekNamedPipe(r, 0, 0, 0, &avail, 0) && avail == 1 && ReadFile(r, b, 1, &n, 0)); CHECK(!PeekNamedPipe(r, 0, 0, 0, &avail, 0) && GetLastError() == 109); CloseHandle(r);
}

static void overlapped(void) {
  char b[64]; u32 n = 0, pid = 0, peer = 0; uz key = 0; void *which = 0; Over o = {0}, w1 = {0}, w2 = {0}, p = {0};
  o.event = CreateEventA(0, 1, 0, 0); w1.event = CreateEventA(0, 1, 0, 0); w2.event = CreateEventA(0, 1, 0, 0);
  H s = server(3 | 0x40000000, 0); CHECK(!ConnectNamedPipe(s, &o) && GetLastError() == 997);
  H child = start_child("client", 0, &pid); CHECK(GetOverlappedResult(s, &o, &n, 1)); CHECK(GetNamedPipeClientProcessId(s, &peer) && peer == pid);
  CHECK(!ReadFile(s, b, 0, &n, &o) && GetLastError() == 997); CHECK(!GetOverlappedResult(s, &o, &n, 0) && GetLastError() == 996); // reading nothing waits for something
  CHECK(WaitForSingleObject(o.event, 10000) == 0 && GetOverlappedResult(s, &o, &n, 0) && n == 0); CHECK(ReadFile(s, b, 64, &n, &o) && n == 5);
  for (int i = 0; i < BIG; i++) first[i] = 'a', second[i] = 'b';
  CHECK(!WriteFile(s, first, BIG, &n, &w1) && GetLastError() == 997); CHECK(!WriteFile(s, second, BIG, &n, &w2) && GetLastError() == 997); // longer than the pipe holds
  CHECK(GetOverlappedResult(s, &w1, &n, 1) && n == BIG); CHECK(GetOverlappedResult(s, &w2, &n, 1) && n == BIG);
  if (!ReadFile(s, b, 64, &n, &o)) CHECK(GetLastError() == 997);
  CHECK(GetOverlappedResult(s, &o, &n, 1) && n == 4);
  CHECK(!ReadFile(s, b, 64, &n, &o) && GetLastError() == 997); CHECK(CancelIo(s)); CHECK(!GetOverlappedResult(s, &o, &n, 1) && GetLastError() == 995); CHECK(!CancelIoEx(s, &o) && GetLastError() == 1168);
  H port = CreateIoCompletionPort(s, 0, 77, 0); CHECK(port);
  CHECK(!ReadFile(s, b, 64, &n, &p) && GetLastError() == 997);
  w1.event = (H)((uz)w1.event | 1); CHECK(WriteFile(s, "go", 2, &n, &w1) && n == 2); // the odd event: no packet for this one
  CHECK(GetQueuedCompletionStatus(port, &n, &key, &which, 10000) && key == 77 && which == &p && n == 3);
  if (!ReadFile(s, b, 64, &n, &p) && GetLastError() == 997) CHECK(!GetQueuedCompletionStatus(port, &n, &key, &which, 10000) && which == &p);
  CHECK(GetLastError() == 109); // the client has gone
  finish_child(child); CloseHandle(s); CloseHandle(port);
}

static void again(void) { // a queued read is cancelled alone; an instance serves a second client; closing ends what waits
  char b[64], b2[64]; u32 n; Over o = {0}, q = {0}; o.event = CreateEventA(0, 1, 0, 0); q.event = CreateEventA(0, 1, 0, 0);
  H s = server(3 | 0x40000000, 0), c = client(0xC0000000); CHECK(!ConnectNamedPipe(s, &o) && GetLastError() == 535);
  CHECK(!ReadFile(s, b, 64, &n, &o) && GetLastError() == 997); CHECK(!ReadFile(s, b2, 64, &n, &q) && GetLastError() == 997);
  CHECK(CancelIoEx(s, &q) && WaitForSingleObject(q.event, 5000) == 0 && !GetOverlappedResult(s, &q, &n, 0) && GetLastError() == 995);
  CHECK(!GetOverlappedResult(s, &o, &n, 0) && GetLastError() == 996); // the older one still waits
  CHECK(DisconnectNamedPipe(s) && !GetOverlappedResult(s, &o, &n, 1) && GetLastError() == 233); CHECK(!ReadFile(c, b, 64, &n, 0) && GetLastError() == 109); CloseHandle(c);
  CHECK(!ConnectNamedPipe(s, &o) && GetLastError() == 997); c = client(0xC0000000); CHECK(c != BAD && GetOverlappedResult(s, &o, &n, 1));
  CHECK(WriteFile(c, "two", 3, &n, 0) && ReadFile(s, b, 64, &n, &o) && n == 3);
  CHECK(!ReadFile(s, b, 64, &n, &o) && GetLastError() == 997); CHECK(CloseHandle(s) && WaitForSingleObject(o.event, 5000) == 0 && o.status == 0xC0000120); CHECK(!ReadFile(c, b, 64, &n, 0) && GetLastError() == 109); CloseHandle(c);
}

static H shared;
static u32 CB ender(void *s) { FlushFileBuffers((H)s); DisconnectNamedPipe((H)s); return 0; }
static u32 CB flood(void *arg) { // many messages of one letter, while another thread does the same
  static char blocks[2][8192]; int which = (int)(uz)arg; u32 n; for (int i = 0; i < 8192; i++) blocks[which][i] = 'a' + which;
  for (int i = 0; i < 300; i++) if (!WriteFile(shared, blocks[which], 8192, &n, 0) || n != 8192) return 1; return 0;
}
static void two_writers(void) {
  u32 n, whole = 0, code = 9; H s = server(3, 4 | 2); shared = client(0xC0000000); H t[2]; for (int i = 0; i < 2; i++) t[i] = CreateThread(0, 0, (void *)flood, (void *)(uz)i, 0, 0);
  Sleep(200); // the writers fill the pipe and have to wait
  while (whole < 600 && ReadFile(s, first, 8192, &n, 0) && n == 8192) { u32 k = 0; while (k < n && first[k] == first[0]) k++; if (k != n || (first[0] != 'a' && first[0] != 'b')) break; whole++; }
  CHECK(whole == 600); for (int i = 0; i < 2; i++) CHECK(WaitForSingleObject(t[i], 5000) == 0 && GetExitCodeThread(t[i], &code) && code == 0 && CloseHandle(t[i]));
  CloseHandle(shared); CloseHandle(s);
}
static void goodbye(void) { // the usual end of a server: write, flush, disconnect. The client still gets all of it
  u32 n, total = 0; H s = server(3, 0), c = client(0xC0000000); CHECK(WriteFile(s, first, 100000, &n, 0) && n == 100000); CHECK(FlushFileBuffers(s) && DisconnectNamedPipe(s));
  while (ReadFile(c, second, BIG, &n, 0)) total += n; CHECK(total == 100000 && GetLastError() == 109); CloseHandle(c); CloseHandle(s);
  Over o = {0}; o.event = CreateEventA(0, 1, 0, 0); s = server(3 | 0x40000000, 0); c = client(0xC0000000); total = 0; // the same when the write is still under way
  CHECK(!WriteFile(s, first, BIG, &n, &o) && GetLastError() == 997); H t = CreateThread(0, 0, (void *)ender, s, 0, 0); Sleep(100);
  while (ReadFile(c, second, BIG, &n, 0)) total += n; CHECK(total == BIG); CHECK(WaitForSingleObject(t, 5000) == 0); CloseHandle(t); CloseHandle(c); CloseHandle(s);
}

static void others(void) {
  char b[64]; u32 n, avail, left;
  H s = server(3, 4 | 2), child = start_child("talk", 0, 0); CHECK(ConnectNamedPipe(s, 0) || GetLastError() == 535);
  CHECK(!ReadFile(s, b, 5, &n, 0) && GetLastError() == 234 && n == 5); CHECK(PeekNamedPipe(s, 0, 0, 0, &avail, &left) && left == 6);
  CHECK(ReadFile(s, b, 64, &n, 0) && n == 6 && b[5] == 'd'); CHECK(ReadFile(s, b, 64, &n, 0) && n == 4 && b[1] == 'i'); CHECK(WriteFile(s, "pong", 4, &n, 0));
  finish_child(child); CloseHandle(s);
  s = server(3, 4 | 2); child = start_child("call", 0, 0); CHECK(ConnectNamedPipe(s, 0) || GetLastError() == 535);
  CHECK(ReadFile(s, b, 64, &n, 0) && n == 1 && b[0] == 'q'); CHECK(WriteFile(s, "a", 1, &n, 0)); finish_child(child); CloseHandle(s);
  static Over a; s = server(3 | 0x40000000, 0); H c = client(0xC0000000); // a routine that runs when the read is done
  CHECK(ReadFileEx(s, b, 64, &a, (void *)routine)); CHECK(!told && WriteFile(c, "apc", 3, &n, 0)); CHECK(SleepEx(5000, 1) == 0xC0 && told == 3); CloseHandle(c); CloseHandle(s);
  s = server(1, 0); CHECK(refused(0x80000000, 5)); H out = client(0x40000000); CHECK(out != BAD && SetHandleInformation(out, 1, 1)); // a child's output goes into the pipe
  child = start_child("say", out, 0); CloseHandle(out);
  u32 total = 0; while (ReadFile(s, b + total, 64 - total, &n, 0)) total += n; CHECK(GetLastError() == 109 && total == 4 && b[0] == 's'); finish_child(child); CloseHandle(s);
  s = server(2, 0); H in = client(0x80000000); CHECK(in != BAD && SetHandleInformation(in, 1, 1)); child = start_child("hear", in, 0); CloseHandle(in);
  CHECK(WriteFile(s, "hear", 4, &n, 0)); CloseHandle(s); finish_child(child);
}

void start(void) {
  const char *what = GetCommandLineA(); for (const char *c = what; *c; c++) if (*c == ' ') what = c + 1;
  char b[8]; u32 n;
  if (same(what, "client")) as_client();
  else if (same(what, "talk")) as_talker();
  else if (same(what, "hear")) as_listener();
  else if (same(what, "call")) CHECK(CallNamedPipeA(NAME, "q", 1, b, 8, &n, 5000) && n == 1 && b[0] == 'a');
  else if (same(what, "say")) { WriteFile(GetStdHandle(-11), "said", 4, &n, 0); ExitProcess(0); }
  else { one_program(); overlapped(); again(); two_writers(); goodbye(); others(); done("pipes"); }
  ExitProcess(failed);
}
