// Windows Sockets, only over this computer (127.0.0.1 and ::1). Run without arguments.
#include "check.h"
typedef unsigned char u8;
typedef uz SOCKET;
#define BAD ((SOCKET)-1)
typedef struct { u16 family, port; unsigned char ip[4], zero[8]; } Addr;
typedef struct { u16 family, port; u32 flow; unsigned char ip[16]; u32 scope; } Addr6;
typedef struct { u32 n; SOCKET s[64]; } Set;
typedef struct { int sec, usec; } Time;
typedef struct { u32 len; char *p; } Buf;
typedef struct { uz status, count; u32 off, high; H event; } Over;
typedef struct { uz key; Over *ov; uz status, count; } Entry;
typedef struct Info { int flags, family, type, protocol; uz len; char *name; Addr *addr; struct Info *next; } Info;
API int WSAStartup(u16, void *); API int WSACleanup(void); API int WSAGetLastError(void);
API SOCKET socket(int, int, int); API int closesocket(SOCKET); API int bind(SOCKET, const void *, int); API int listen(SOCKET, int); API SOCKET accept(SOCKET, void *, int *); API int connect(SOCKET, const void *, int);
API int getsockname(SOCKET, void *, int *); API int getpeername(SOCKET, void *, int *); API int send(SOCKET, const char *, int, int); API int recv(SOCKET, char *, int, int);
API int sendto(SOCKET, const char *, int, int, const void *, int); API int recvfrom(SOCKET, char *, int, int, void *, int *); API int shutdown(SOCKET, int);
API int ioctlsocket(SOCKET, u32, u32 *); API int setsockopt(SOCKET, int, int, const void *, int); API int getsockopt(SOCKET, int, int, void *, int *);
API int select(int, Set *, Set *, Set *, const Time *); API int __WSAFDIsSet(SOCKET, Set *);
API u16 htons(u16); API u32 htonl(u32); API u32 ntohl(u32); API u32 inet_addr(const char *); API char *inet_ntoa(u32); API int gethostname(char *, int);
API int getaddrinfo(const char *, const char *, const Info *, Info **); API void freeaddrinfo(Info *);
API int GetAddrInfoW(const u16 *, const u16 *, const Info *, Info **); API void FreeAddrInfoW(Info *); API const char *inet_ntop(int, const void *, char *, uz); API int inet_pton(int, const char *, void *); API const u16 *InetNtopW(int, const void *, u16 *, uz);
API int WSASend(SOCKET, Buf *, u32, u32 *, u32, Over *, void *); API int WSARecv(SOCKET, Buf *, u32, u32 *, u32 *, Over *, void *); API int WSAIoctl(SOCKET, u32, void *, u32, void *, u32, u32 *, Over *, void *);
API H CreateEventA(void *, int, int, const char *); API int GetOverlappedResult(H, Over *, u32 *, int); API H CreateThread(void *, uz, void *, void *, u32, u32 *); API void Sleep(u32);
API H CreateIoCompletionPort(H, H, uz, u32); API int PostQueuedCompletionStatus(H, u32, uz, Over *); API int GetQueuedCompletionStatus(H, u32 *, uz *, Over **, u32); API int GetQueuedCompletionStatusEx(H, Entry *, u32, u32 *, u32, int);
API H LoadLibraryA(const char *); API void *GetProcAddress(H, const char *);

static void wipe(void *p, uz n) { for (volatile char *c = p; n; n--) *c++ = 0; }
static int bytes(const char *a, const char *b, int n) { while (n && *a == *b) a++, b++, n--; return !n; }
static Addr local(u16 port) { Addr a; wipe(&a, sizeof a); a.family = 2; a.port = htons(port); a.ip[0] = 127; a.ip[3] = 1; return a; }
static SOCKET listener(Addr *a) { // on a port that the system picks
  SOCKET s = socket(2, 1, 6); Addr x = local(0); int n = sizeof *a; CHECK(s != BAD && !bind(s, &x, sizeof x) && !listen(s, 4) && !getsockname(s, a, &n) && n == 16 && a->port && a->ip[0] == 127); return s;
}
static void pair(SOCKET *near, SOCKET *far) { // two ends of one connection
  Addr a, from; int n = sizeof from; SOCKET l = listener(&a); *near = socket(2, 1, 0); CHECK(!connect(*near, &a, sizeof a)); *far = accept(l, &from, &n); CHECK(*far != BAD && from.ip[0] == 127 && n == 16); closesocket(l);
}
static int wait_one(SOCKET s, int writing, int ms) { Set set; set.n = 1; set.s[0] = s; Time t = {ms / 1000, ms % 1000 * 1000}; return select(0, writing ? 0 : &set, writing ? &set : 0, 0, &t) == 1 && __WSAFDIsSet(s, &set); }
static volatile int woke;
static u32 CB accepting(void *p) { woke = accept((SOCKET)p, 0, 0) == BAD ? 1 : 2; return 0; }
static u32 CB serve(void *p) { SOCKET l = (SOCKET)p, c = accept(l, 0, 0); char b[64]; int n; while ((n = recv(c, b, sizeof b, 0)) > 0) send(c, b, n, 0); closesocket(c); return 0; }

API u32 GetTickCount(void); API int GetExitCodeThread(H, u32 *);
static char three[3][4 << 20]; // 'a', 'b' and 'c'
// A reader that starts late, so that a send which waits for it shows. The first 4 MB must be 'a', the next 'b', then 'c'
static u32 CB late_reader(void *p) {
  static char part[65536]; u32 total = 0; int n; Sleep(300);
  while ((n = recv((SOCKET)p, part, sizeof part, 0)) > 0) for (int i = 0; i < n; i++, total++) if (part[i] != (char)('a' + (total >> 22))) return 0;
  return n ? 0 : total;
}
static u32 ended(H t) { u32 code = 0; return !WaitForSingleObject(t, 10000) && GetExitCodeThread(t, &code) && CloseHandle(t) ? code : 0; }
static void queued_sends(void) {
  for (int k = 0; k < 3; k++) for (u32 i = 0; i < 4 << 20; i++) three[k][i] = (char)('a' + k);
  SOCKET near, far; Over o[3], last; Buf part[3]; u32 count = 0, moved, on = 1, off = 0; uz key; Over *what; H t; char b[8];
  for (int i = 0; i < 3; i++) part[i].len = 4 << 20, part[i].p = three[i];

  // a large overlapped send does not make the caller wait for the reader
  pair(&near, &far); wipe(o, sizeof o); o[0].event = CreateEventA(0, 1, 0, 0); t = CreateThread(0, 0, late_reader, (void *)far, 0, 0);
  Buf all = {8 << 20, three[0]}; u32 began = GetTickCount(); CHECK(WSASend(near, &all, 1, &count, 0, &o[0], 0) == -1 && WSAGetLastError() == 997 && GetTickCount() - began < 200);
  CHECK(GetOverlappedResult((H)near, &o[0], &count, 1) && count == 8 << 20); CHECK(!shutdown(near, 1) && ended(t) == 8 << 20); closesocket(near); closesocket(far);

  // several go in the order asked for, and a shutdown waits for them
  H port = CreateIoCompletionPort((H)-1, 0, 0, 0); pair(&near, &far); CHECK(CreateIoCompletionPort((H)near, port, 5, 0) == port); wipe(o, sizeof o); wipe(&last, sizeof last);
  t = CreateThread(0, 0, late_reader, (void *)far, 0, 0); for (int i = 0; i < 3; i++) CHECK(WSASend(near, &part[i], 1, &count, 0, &o[i], 0) == -1 && WSAGetLastError() == 997);
  CHECK(!shutdown(near, 1)); CHECK(WSASend(near, &part[0], 1, &count, 0, &last, 0) == -1 && WSAGetLastError() == 10058); CHECK(send(near, "no", 2, 0) == -1 && WSAGetLastError() == 10058);
  for (int i = 0; i < 3; i++) CHECK(GetQueuedCompletionStatus(port, &moved, &key, &what, 10000) && key == 5 && what == &o[i] && moved == 4 << 20);
  CHECK(ended(t) == 12 << 20); closesocket(near); closesocket(far); CloseHandle(port);

  // an ordinary send does not slip in before them
  pair(&near, &far); wipe(o, sizeof o); o[0].event = CreateEventA(0, 1, 0, 0); t = CreateThread(0, 0, late_reader, (void *)far, 0, 0);
  CHECK(WSASend(near, &part[0], 1, &count, 0, &o[0], 0) == -1 && WSAGetLastError() == 997);
  CHECK(!ioctlsocket(near, 0x8004667E, &on) && send(near, three[1], 1, 0) == -1 && WSAGetLastError() == 10035); CHECK(!ioctlsocket(near, 0x8004667E, &off));
  CHECK(send(near, three[1], 1 << 20, 0) == 1 << 20); CHECK(GetOverlappedResult((H)near, &o[0], &count, 1) && count == 4 << 20); CHECK(!shutdown(near, 1) && ended(t) == 5 << 20); closesocket(near); closesocket(far);

  // closing the socket ends all of them, and the next socket starts clean
  pair(&near, &far); wipe(o, sizeof o); for (int i = 0; i < 2; i++) { o[i].event = CreateEventA(0, 1, 0, 0); CHECK(WSASend(near, &part[i], 1, &count, 0, &o[i], 0) == -1 && WSAGetLastError() == 997); }
  closesocket(near); for (int i = 0; i < 2; i++) CHECK(!WaitForSingleObject(o[i].event, 2000) && !GetOverlappedResult((H)near, &o[i], &count, 0) && GetLastError() == 995); closesocket(far);
  pair(&near, &far); wipe(o, sizeof o); o[0].event = CreateEventA(0, 1, 0, 0); Buf two = {2, "ok"}; CHECK(!WSASend(near, &two, 1, &count, 0, &o[0], 0) && count == 2 && recv(far, b, 8, 0) == 2); closesocket(near); closesocket(far);
}

void start(void) {
  unsigned char data[408]; CHECK(!WSAStartup(0x202, data) && data[0] == 2 && data[1] == 2);
  CHECK(htons(0x1234) == 0x3412 && htonl(0x01020304) == 0x04030201 && ntohl(0x04030201) == 0x01020304 && inet_addr("127.0.0.1") == 0x0100007F && same(inet_ntoa(0x0100007F), "127.0.0.1"));
  char host[64]; CHECK(!gethostname(host, sizeof host) && host[0]); CHECK(gethostname(host, 1) == -1 && WSAGetLastError() == 10014);

  // bytes go there and back, with a server on another thread
  Addr a; SOCKET l = listener(&a); H t = CreateThread(0, 0, serve, (void *)l, 0, 0); SOCKET c = socket(2, 1, 6); char b[64];
  CHECK(!connect(c, &a, sizeof a) && send(c, "hello", 5, 0) == 5); CHECK(recv(c, b, 5, 8) == 5 && bytes(b, "hello", 5)); // 8: wait for all
  Addr who; int n = sizeof who; CHECK(!getpeername(c, &who, &n) && who.port == a.port); CHECK(connect(c, &a, sizeof a) == -1 && WSAGetLastError() == 10056);
  CHECK(!shutdown(c, 1) && !recv(c, b, sizeof b, 0)); WaitForSingleObject(t, -1); closesocket(c); closesocket(l);
  CHECK(send(c, "x", 1, 0) == -1 && WSAGetLastError() == 10038); // closed

  // errors keep their Windows numbers
  c = socket(2, 1, 0); CHECK(connect(c, &a, sizeof a) == -1 && WSAGetLastError() == 10061); CHECK(bind(c, 0, 16) == -1 && WSAGetLastError() == 10014);
  closesocket(c); c = socket(2, 1, 0); CHECK(recv(c, b, 1, 0) == -1 && WSAGetLastError() == 10057); closesocket(c); CHECK(socket(5, 1, 0) == BAD && WSAGetLastError() == 10047);
  SOCKET near, far; pair(&near, &far); closesocket(far); int r = 0; for (int i = 0; i < 200 && r >= 0; i++) r = send(near, "gone", 4, 0), Sleep(2);
  CHECK(r == -1 && WSAGetLastError() == 10054); closesocket(near); // and no signal ended us

  // without waiting
  pair(&near, &far); u32 on = 1, waiting = 9; CHECK(!ioctlsocket(far, 0x8004667E, &on) && recv(far, b, 1, 0) == -1 && WSAGetLastError() == 10035);
  CHECK(!wait_one(far, 0, 20) && wait_one(near, 1, 1000) && send(near, "abc", 3, 0) == 3 && wait_one(far, 0, 1000)); CHECK(!ioctlsocket(far, 0x4004667F, &waiting) && waiting == 3);
  CHECK(recv(far, b, 8, 2) == 3 && recv(far, b, 8, 0) == 3); closesocket(near); closesocket(far); // 2: look without taking
  SOCKET l2 = listener(&a); c = socket(2, 1, 0); ioctlsocket(c, 0x8004667E, &on); CHECK(connect(c, &a, sizeof a) == -1 && WSAGetLastError() == 10035);
  CHECK(wait_one(l2, 0, 1000) && wait_one(c, 1, 1000)); int err = 9, len = 4; CHECK(!getsockopt(c, 0xFFFF, 0x1007, &err, &len) && !err); closesocket(c); closesocket(l2);
  c = socket(2, 1, 0); ioctlsocket(c, 0x8004667E, &on); CHECK(connect(c, &a, sizeof a) == -1); // nobody listens there now
  Set w, e; w.n = e.n = 1; w.s[0] = e.s[0] = c; Time two = {2, 0}; CHECK(select(0, 0, &w, &e, &two) == 1 && !w.n && e.n == 1 && e.s[0] == c);
  len = 4; CHECK(!getsockopt(c, 0xFFFF, 0x1007, &err, &len) && err == 10061); closesocket(c);
  w.n = 0; CHECK(select(0, &w, 0, 0, &two) == -1 && WSAGetLastError() == 10022);

  // options
  c = socket(2, 1, 0); int yes = 1, got = 9; len = 4; CHECK(!setsockopt(c, 6, 1, &yes, 4) && !getsockopt(c, 6, 1, &got, &len) && got == 1);
  CHECK(!setsockopt(c, 0xFFFF, 8, &yes, 4) && !getsockopt(c, 0xFFFF, 8, &got, &len) && got == 1); CHECK(!getsockopt(c, 0xFFFF, 0x1008, &got, &len) && got == 1);
  u16 linger[2] = {1, 3}; CHECK(!setsockopt(c, 0xFFFF, 0x80, linger, 4) && !getsockopt(c, 0xFFFF, 0x80, &got, &len) && got == (1 | 3 << 16));
  CHECK(setsockopt(c, 6, 999, &yes, 4) == -1 && WSAGetLastError() == 10042); closesocket(c);
  pair(&near, &far); int ms = 100; CHECK(!setsockopt(far, 0xFFFF, 0x1006, &ms, 4) && recv(far, b, 1, 0) == -1 && WSAGetLastError() == 10060); closesocket(near); closesocket(far);

  // datagrams, and one that does not fit
  SOCKET u = socket(2, 2, 17), v = socket(2, 2, 17); Addr ua = local(0); n = sizeof ua; CHECK(!bind(u, &ua, sizeof ua) && !getsockname(u, &ua, &n));
  CHECK(sendto(v, "datagram", 8, 0, &ua, sizeof ua) == 8); Addr from; int fn = sizeof from; CHECK(recvfrom(u, b, sizeof b, 0, &from, &fn) == 8 && from.ip[0] == 127 && from.port && bytes(b, "datagram", 8));
  CHECK(sendto(u, "back", 4, 0, &from, fn) == 4 && recv(v, b, sizeof b, 0) == 4); CHECK(sendto(v, "too long", 8, 0, &ua, sizeof ua) == 8 && recv(u, b, 3, 0) == -1 && WSAGetLastError() == 10040);
  closesocket(u); closesocket(v);

  // IPv6, and names
  Addr6 six, peer; wipe(&six, sizeof six); six.family = 23; six.ip[15] = 1; l = socket(23, 1, 6); n = sizeof six;
  CHECK(l != BAD && !bind(l, &six, sizeof six) && !listen(l, 1) && !getsockname(l, &six, &n) && n == 28 && six.family == 23 && six.ip[15] == 1);
  c = socket(23, 1, 6); fn = sizeof peer; CHECK(!connect(c, &six, sizeof six)); far = accept(l, &peer, &fn); CHECK(far != BAD && peer.family == 23 && fn == 28); closesocket(c); closesocket(far); closesocket(l);
  Info hints, *list; wipe(&hints, sizeof hints); hints.family = 2; hints.type = 1; hints.flags = 4;
  CHECK(!getaddrinfo("127.0.0.1", "8080", &hints, &list) && list->family == 2 && list->len == 16 && list->addr->ip[0] == 127 && list->addr->port == htons(8080) && !list->next); freeaddrinfo(list);
  CHECK(getaddrinfo("not a number", 0, &hints, &list) == 11001 && !list);

  // overlapped, finishing later: once with an event
  pair(&near, &far); Over ov, sv; wipe(&ov, sizeof ov); wipe(&sv, sizeof sv); ov.event = CreateEventA(0, 1, 0, 0); Buf in[2] = {{2, b}, {62, b + 2}}; u32 count = 99, flags = 0;
  CHECK(WSARecv(far, in, 2, &count, &flags, &ov, 0) == -1 && WSAGetLastError() == 997 && WaitForSingleObject(ov.event, 20) == 258);
  CHECK(send(near, "later", 5, 0) == 5 && !WaitForSingleObject(ov.event, 2000) && GetOverlappedResult((H)far, &ov, &count, 0) && count == 5 && bytes(b, "later", 5));
  Buf out = {4, "once"}; count = 0; CHECK(!WSASend(near, &out, 1, &count, 0, &sv, 0) && count == 4 && recv(far, b, sizeof b, 0) == 4);
  CHECK(WSARecv(far, in, 2, &count, &flags, &ov, 0) == -1 && WSAGetLastError() == 997); closesocket(far);
  CHECK(!WaitForSingleObject(ov.event, 2000) && !GetOverlappedResult((H)far, &ov, &count, 0) && GetLastError() == 995); closesocket(near);

  // and at a completion port
  H port = CreateIoCompletionPort((H)-1, 0, 0, 0); u32 moved; uz key; Over *what; CHECK(port && !GetQueuedCompletionStatus(port, &moved, &key, &what, 10) && !what && GetLastError() == 258);
  CHECK(PostQueuedCompletionStatus(port, 7, 42, &sv) && GetQueuedCompletionStatus(port, &moved, &key, &what, 1000) && moved == 7 && key == 42 && what == &sv);
  pair(&near, &far); CHECK(CreateIoCompletionPort((H)far, port, 1234, 0) == port); wipe(&ov, sizeof ov); flags = 0;
  CHECK(WSARecv(far, in, 2, &count, &flags, &ov, 0) == -1 && WSAGetLastError() == 997); CHECK(send(near, "queued", 6, 0) == 6);
  Entry entries[4]; u32 ready = 0; CHECK(GetQueuedCompletionStatusEx(port, entries, 4, &ready, 2000, 0) && ready == 1 && entries[0].key == 1234 && entries[0].ov == &ov && entries[0].count == 6);
  CHECK(WSARecv(far, in, 2, &count, &flags, &ov, 0) == -1 && WSAGetLastError() == 997); closesocket(far);
  CHECK(!GetQueuedCompletionStatus(port, &moved, &key, &what, 2000) && what == &ov && key == 1234 && GetLastError() == 995); closesocket(near); CloseHandle(port);

  // the extension functions are refused, not faked
  c = socket(2, 1, 0); void *fn2 = 0; unsigned char guid[16] = {0}; CHECK(WSAIoctl(c, 0xC8000006, guid, 16, &fn2, sizeof fn2, &count, 0, 0) == -1 && WSAGetLastError() == 10045 && !fn2); closesocket(c);

  // ConnectEx and DisconnectEx are asked for by their GUIDs
  typedef int (CB *Connect)(SOCKET, const void *, int, void *, u32, u32 *, Over *); typedef int (CB *Disconnect)(SOCKET, Over *, u32, u32);
  static unsigned char connect_id[16] = {0xB9, 0x07, 0xA2, 0x25, 0xF3, 0xDD, 0x60, 0x46, 0x8E, 0xE9, 0x76, 0xE5, 0x8C, 0x74, 0x06, 0x3E}, disconnect_id[16] = {0x11, 0x2E, 0xDA, 0x7F, 0x30, 0x86, 0x6F, 0x43, 0xA0, 0x31, 0xF5, 0x36, 0xA6, 0xEE, 0xC1, 0x57};
  Connect open_to = 0; Disconnect leave = 0; c = socket(2, 1, 6); CHECK(!WSAIoctl(c, 0xC8000006, connect_id, 16, &open_to, sizeof open_to, &count, 0, 0) && !WSAIoctl(c, 0xC8000006, disconnect_id, 16, &leave, sizeof leave, &count, 0, 0) && open_to && leave);
  l = listener(&a); wipe(&ov, sizeof ov); ov.event = CreateEventA(0, 1, 0, 0); CHECK(!open_to(c, &a, sizeof a, 0, 0, 0, &ov) && WSAGetLastError() == 10022); // not bound yet
  Addr any = local(0); u32 went = 9; CHECK(!bind(c, &any, sizeof any) && (open_to(c, &a, sizeof a, "first", 5, &went, &ov) || WSAGetLastError() == 997));
  CHECK(GetOverlappedResult((H)c, &ov, &went, 1) && went == 5 && !setsockopt(c, 0xFFFF, 0x7010, 0, 0));
  far = accept(l, 0, 0); CHECK(recv(far, b, 5, 8) == 5 && bytes(b, "first", 5)); CHECK(leave(c, 0, 0, 0) && !recv(far, b, 1, 0)); closesocket(far); closesocket(c); closesocket(l);
  l = listener(&a); closesocket(l); c = socket(2, 1, 0); CHECK(!bind(c, &any, sizeof any)); wipe(&ov, sizeof ov); ov.event = CreateEventA(0, 1, 0, 0); // nobody listens there now
  CHECK(!open_to(c, &a, sizeof a, 0, 0, &went, &ov) && (WSAGetLastError() != 997 || !GetOverlappedResult((H)c, &ov, &went, 1))); closesocket(c);

  // closing a socket wakes the thread that waits at it
  l = listener(&a); t = CreateThread(0, 0, accepting, (void *)l, 0, 0); Sleep(50); CHECK(!woke); closesocket(l); CHECK(!WaitForSingleObject(t, 2000) && woke == 1);

  queued_sends();

  // programs import these by number
  H lib = LoadLibraryA("ws2_32.dll"); const char *names[] = {"accept", "bind", "closesocket", "connect", "getpeername", "getsockname", "getsockopt", "htonl", "htons", "ioctlsocket", "inet_addr", "inet_ntoa", "listen", "ntohl", "ntohs", "recv", "recvfrom", "select", "send", "sendto", "setsockopt", "shutdown", "socket"};
  for (int i = 0; i < 23; i++) CHECK(GetProcAddress(lib, (char *)(uz)(i + 1)) && GetProcAddress(lib, (char *)(uz)(i + 1)) == GetProcAddress(lib, names[i]));
  CHECK(GetProcAddress(lib, (char *)115) == GetProcAddress(lib, "WSAStartup") && GetProcAddress(lib, (char *)151) == GetProcAddress(lib, "__WSAFDIsSet"));
  CHECK(!WSACleanup()); { Info *got = 0; CHECK(!GetAddrInfoW(L"127.0.0.1", L"80", 0, &got) && got); if (got) FreeAddrInfoW(got);
    u8 a[16]; char t[64]; u16 w[64]; CHECK(inet_pton(2, "10.1.2.3", a) == 1 && a[0] == 10 && a[3] == 3 && inet_ntop(2, a, t, sizeof t) && t[0] == '1' && t[1] == '0' && InetNtopW(2, a, w, 64) && w[3] == '1');
    CHECK(inet_pton(23, "::1", a) == 1 && a[15] == 1 && !inet_pton(2, "300.1.1.1", a)); }
  done("net");
}
