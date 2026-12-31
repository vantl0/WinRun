// Windows Sockets. A SOCKET is a handle like any other file. What differs in value between Windows and macOS (addresses, families,
// error numbers) is translated by the Blood library in winnet/. Sends and receives that do not finish at once go on in a thread of
// their own and end like every overlapped operation. Not done: completion routines, and ConnectEx and AcceptEx, which fail.
#include "engine.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#ifndef SIGNATURES
#include "winnet.h"
#endif

enum { E_PENDING = 997, E_FAULT = 10014, E_INVAL = 10022, E_WOULDBLOCK = 10035, E_MSGSIZE = 10040, E_NOTSOCK = 10038, E_NOPROTOOPT = 10042, E_SHUTDOWN = 10058, E_OPNOTSUPP = 10045, E_AFNOSUPPORT = 10047, E_TIMEDOUT = 10060 };
#define MAX_FD 65536
#define MAX_BUFS 64 // shortcut: a send or receive takes at most this many buffers
static u8 connecting[MAX_FD];  // a connect that has not finished, or that failed, by file number
static u32 generation[MAX_FD]; // counts the closing of each number, for the threads that still wait on it
// MSG_DONTWAIT alone does not hold back a send on a Mac, this second flag does.
// shortcut: it is not in the public header. A macOS that drops it stalls these sends again, and tests/net.c shows that.
#define NO_WAIT (MSG_DONTWAIT | 0x20000)
// Sends on one socket take turns in the order the program asked for them: one that does not fit at once goes on in a thread, and
// the next must not slip into the middle of it. By file number, under `turns`.
static pthread_mutex_t turns = PTHREAD_MUTEX_INITIALIZER;
// shortcut: each waiting send has a thread that looks every millisecond; an ordinary send that waits its turn ignores
// SO_SNDTIMEO; DisconnectEx reports the end while queued sends still go, so closing the socket right then loses them.
static u32 taken[MAX_FD], served[MAX_FD]; // overlapped sends asked for, and over
static u8 last_write[MAX_FD]; // the program shut down sending while some still waited
static void reset_turns(int fd) { // the number is a new socket's, or nobody's
  pthread_mutex_lock(&turns); __atomic_add_fetch(&generation[fd], 1, __ATOMIC_SEQ_CST); taken[fd] = served[fd] = 0; last_write[fd] = 0; pthread_mutex_unlock(&turns);
}
// An ordinary send does not go before the overlapped ones that wait. 0, or the Windows error
static u32 wait_turn(int fd) {
  for (u32 gen = __atomic_load_n(&generation[fd], __ATOMIC_SEQ_CST);;) {
    pthread_mutex_lock(&turns); int shut = last_write[fd], waiting = taken[fd] != served[fd]; pthread_mutex_unlock(&turns);
    if (shut) return E_SHUTDOWN; if (!waiting) return 0; if (fcntl(fd, F_GETFL) & O_NONBLOCK) return E_WOULDBLOCK;
    usleep(1000); if (__atomic_load_n(&generation[fd], __ATOMIC_SEQ_CST) != gen) return E_NOTSOCK;
  }
}
static int shut_down(int fd, int how) { // Windows sends what waits before it closes the sending side
  pthread_mutex_lock(&turns); int r = 0;
  if ((how == SHUT_WR || how == SHUT_RDWR) && taken[fd] != served[fd]) { last_write[fd] = 1; if (how == SHUT_RDWR) r = shutdown(fd, SHUT_RD); }
  else r = shutdown(fd, how);
  pthread_mutex_unlock(&turns); return r;
}

static i32 no(u32 code) { last_error = code; return -1; }
static i32 failed(void) { return no(winnet_error((u32)errno)); }
static i32 done(int r) { return r < 0 ? failed() : 0; }
static int sock(H h) { int fd = fd_of(h); if (fd < 0 || fd >= MAX_FD) { last_error = E_NOTSOCK; return -1; } return fd; }
static H wrap(int fd) { // no signal when the other side is gone, and programs that we start do not get it
  if (fd >= MAX_FD) { close(fd); last_error = 10024; return INVALID; }
  int one = 1; setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); fcntl(fd, F_SETFD, FD_CLOEXEC); connecting[fd] = 0; reset_turns(fd); return handle_for_fd(fd);
}

// ---------- addresses ----------
static int to_mac(const void *addr, u32 len, struct sockaddr_storage *s) { // the length, or 0 with last_error set
  if (!addr || len < 16) { last_error = E_FAULT; return 0; }
  u32 n = winnet_addr_to_mac(addr, len, (u8 *)s, sizeof *s); if (!n) last_error = E_AFNOSUPPORT; return (int)n;
}
static u32 to_win(const struct sockaddr_storage *s, void *addr, i32 *len) { // an error number, or 0. Nothing when the program does not ask
  u8 w[28]; u32 n = addr && len ? winnet_addr_to_win((const u8 *)s, sizeof *s, w, sizeof w) : 0; if (!n) return 0; // no address: a connected stream
  if (*len < (i32)n) return E_FAULT; memcpy(addr, w, n); *len = (i32)n; return 0;
}
static i32 name_of(H h, void *addr, i32 *len, int peer) {
  int fd = sock(h); if (fd < 0) return -1; struct sockaddr_storage s = {0}; socklen_t n = sizeof s;
  if (!addr || !len) return no(E_FAULT);
  if ((peer ? getpeername : getsockname)(fd, (struct sockaddr *)&s, &n)) return failed();
  u32 e = to_win(&s, addr, len); return e ? no(e) : 0;
}

// ---------- making and joining ----------
static H WIN socket_(u32 family, u32 type, u32 protocol) {
  u32 f = 0; if (!winnet_family_to_mac(family, &f)) { last_error = E_AFNOSUPPORT; return INVALID; }
  int fd = socket((int)f, (int)type, (int)protocol); if (fd < 0) { failed(); return INVALID; }
  if (f == AF_INET6) { int one = 1; setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof one); } // what Windows does unless told otherwise
  return wrap(fd);
}
static H WIN WSASocketW_(u32 family, u32 type, u32 protocol, void *info, u32 group, u32 flags) { if (info) { last_error = E_OPNOTSUPP; return INVALID; } return socket_(family, type, protocol); }
static H WIN WSASocketA_(u32 family, u32 type, u32 protocol, void *info, u32 group, u32 flags) { return WSASocketW_(family, type, protocol, info, group, flags); }
static i32 WIN closesocket_(H h) {
  int fd = sock(h); if (fd < 0) return -1; struct stat st; if (fstat(fd, &st) || !S_ISSOCK(st.st_mode)) return no(E_NOTSOCK);
  reset_turns(fd); connecting[fd] = 0; shutdown(fd, SHUT_RDWR); CloseHandle_(h); return 0; // shutdown wakes a thread that waits in recv
}
static i32 WIN bind_(H h, const void *addr, u32 len) { int fd = sock(h); if (fd < 0) return -1; struct sockaddr_storage s; int n = to_mac(addr, len, &s); return n ? done(bind(fd, (struct sockaddr *)&s, (socklen_t)n)) : -1; }
static i32 WIN listen_(H h, i32 backlog) { int fd = sock(h); return fd < 0 ? -1 : done(listen(fd, backlog)); }
static H WIN accept_(H h, void *addr, i32 *len) {
  int fd = sock(h); if (fd < 0) return INVALID; struct sockaddr_storage s = {0}; socklen_t n = sizeof s; int c;
  do c = accept(fd, (struct sockaddr *)&s, &n); while (c < 0 && errno == EINTR);
  if (c < 0) { failed(); return INVALID; }
  to_win(&s, addr, len); return wrap(c);
}
// shortcut: after a connect that failed, the program has to make a new socket. Windows lets it try again on the same one
static i32 WIN connect_(H h, const void *addr, u32 len) {
  int fd = sock(h); if (fd < 0) return -1; struct sockaddr_storage s; int n = to_mac(addr, len, &s); if (!n) return -1;
  if (!connect(fd, (struct sockaddr *)&s, (socklen_t)n)) { connecting[fd] = 0; return 0; }
  if (errno == EINPROGRESS) { connecting[fd] = 1; return no(E_WOULDBLOCK); } // Windows says "would block" for this
  return failed();
}
static i32 WIN shutdown_(H h, i32 how) { int fd = sock(h); return fd < 0 ? -1 : done(shut_down(fd, how)); }
static i32 WIN getsockname_(H h, void *addr, i32 *len) { return name_of(h, addr, len, 0); }
static i32 WIN getpeername_(H h, void *addr, i32 *len) { return name_of(h, addr, len, 1); }

// ---------- sending and receiving ----------
static int mac_flags(u32 f) { return (int)(f & 7) | (f & 8 ? MSG_WAITALL : 0); } // out of band, peek and do not route are the same
static u32 data_error(int fd, int e) { // a blocking socket that gives "would block" ran out of its time
  return e == EAGAIN && !(fcntl(fd, F_GETFL) & O_NONBLOCK) ? E_TIMEDOUT : winnet_error((u32)e);
}
// The number of bytes, or -1. The Windows error goes to *error and not to last_error, as waiting threads call these too.
static i64 get_data(int fd, struct iovec *v, int n, int flags, struct sockaddr_storage *from, u32 *error) {
  struct msghdr m = {.msg_name = from, .msg_namelen = from ? sizeof *from : 0, .msg_iov = v, .msg_iovlen = n}; ssize_t r;
  do r = recvmsg(fd, &m, flags); while (r < 0 && errno == EINTR);
  if (r < 0) { *error = flags & MSG_DONTWAIT && errno == EAGAIN ? E_WOULDBLOCK : data_error(fd, errno); return -1; }
  if (m.msg_flags & MSG_TRUNC) { *error = E_MSGSIZE; return -1; } // Windows reports a datagram that did not fit
  *error = 0; return r;
}
static i64 put_data(int fd, struct iovec *v, int n, int flags, struct sockaddr_storage *to, int to_len, u32 *error) {
  struct msghdr m = {.msg_name = to_len ? to : NULL, .msg_namelen = (socklen_t)to_len, .msg_iov = v, .msg_iovlen = n}; ssize_t r;
  do r = sendmsg(fd, &m, flags); while (r < 0 && errno == EINTR);
  if (r < 0) { *error = flags & MSG_DONTWAIT && errno == EAGAIN ? E_WOULDBLOCK : data_error(fd, errno); return -1; }
  *error = 0; return r;
}
static i32 WIN recvfrom_(H h, void *buf, i32 len, u32 flags, void *from, i32 *fromlen) {
  int fd = sock(h); if (fd < 0) return -1; struct iovec v = {buf, (size_t)(u32)len}; struct sockaddr_storage s = {0}; u32 e;
  i64 r = get_data(fd, &v, 1, mac_flags(flags), from ? &s : NULL, &e); if (r < 0) return no(e);
  e = to_win(&s, from, fromlen); return e ? no(e) : (i32)r;
}
static i32 WIN recv_(H h, void *buf, i32 len, u32 flags) { return recvfrom_(h, buf, len, flags, NULL, NULL); }
static i32 WIN sendto_(H h, const void *buf, i32 len, u32 flags, const void *to, u32 tolen) {
  int fd = sock(h); if (fd < 0) return -1; struct sockaddr_storage s; int n = 0; if (to && !(n = to_mac(to, tolen, &s))) return -1;
  struct iovec v = {(void *)buf, (size_t)(u32)len}; u32 e = wait_turn(fd); if (e) return no(e); i64 r = put_data(fd, &v, 1, mac_flags(flags), &s, n, &e); return r < 0 ? no(e) : (i32)r;
}
static i32 WIN send_(H h, const void *buf, i32 len, u32 flags) { return sendto_(h, buf, len, flags, NULL, 0); }

// One overlapped send or receive. shortcut: two receives that wait on one socket may finish in either order
typedef struct { Io io; int fd, slot, sending, flags, n, to_len, joining; u32 gen, turn; size_t moved; void *from; i32 *fromlen; struct sockaddr_storage addr; struct iovec v[MAX_BUFS]; } Job;
static size_t room(const Job *j) { size_t n = 0; for (int i = 0; i < j->n; i++) n += j->v[i].iov_len; return n; }
static int step(Job *j, u32 *error) { // 0: would block. 1: over, well or with *error
  *error = 0;
  if (j->joining) { // ConnectEx: the connect is under way, then its first bytes go
    struct pollfd p = {j->fd, POLLOUT, 0}; if (poll(&p, 1, 0) <= 0) return 0; int e = 0; socklen_t n = sizeof e; getsockopt(j->fd, SOL_SOCKET, SO_ERROR, &e, &n);
    if (e) { *error = winnet_error((u32)e); return 1; } j->joining = 0; if (!room(j)) return 1;
  }
  if (j->sending) {
    size_t left = room(j); i64 r = put_data(j->fd, j->v, j->n, j->flags | NO_WAIT, &j->addr, j->to_len, error); if (r < 0) return *error != E_WOULDBLOCK;
    j->moved += (size_t)r; size_t over = (size_t)r; // all of it has to go
    for (int i = 0; i < j->n && over; i++) { size_t t = over < j->v[i].iov_len ? over : j->v[i].iov_len; j->v[i].iov_base = (char *)j->v[i].iov_base + t; j->v[i].iov_len -= t; over -= t; }
    return (size_t)r == left;
  }
  struct pollfd p = {j->fd, POLLIN, 0}; if (!room(j) && poll(&p, 1, 0) == 0) return 0; // receiving nothing is how programs wait for data
  i64 r = get_data(j->fd, j->v, j->n, j->flags | MSG_DONTWAIT, j->from ? &j->addr : NULL, error); if (r < 0) return *error != E_WOULDBLOCK;
  j->moved = (size_t)r; return 1;
}
static void end_job(Job *j, u32 error) {
  if (!error && !j->sending) error = to_win(&j->addr, j->from, j->fromlen);
  io_done(j->io, (u32)j->moved, error ? 0xC0070000 | error : 0);
}
static int behind(const Job *j) { // a send whose turn has not come
  if (!j->sending) return 0; pthread_mutex_lock(&turns); int b = j->turn != served[j->slot]; pthread_mutex_unlock(&turns); return b;
}
static void pass_on(const Job *j) { // a send is over: now the next one, or the shutdown that waited for the last
  if (!j->sending) return; pthread_mutex_lock(&turns);
  if (j->gen == generation[j->slot] && ++served[j->slot] == taken[j->slot] && last_write[j->slot]) shutdown(j->fd, SHUT_WR);
  pthread_mutex_unlock(&turns);
}
static void *wait_job(void *arg) {
  Job *j = arg; struct pollfd p = {j->fd, j->sending ? POLLOUT : POLLIN, 0}; u32 error;
  for (;;) {
    int wait = behind(j); if (wait) usleep(1000); else poll(&p, 1, 50);
    if (__atomic_load_n(&generation[j->slot], __ATOMIC_SEQ_CST) != j->gen) { io_done(j->io, 0, 0xC0000120); break; } // the socket was closed
    if (!wait && p.revents && step(j, &error)) {
      if ((error || !j->moved) && __atomic_load_n(&generation[j->slot], __ATOMIC_SEQ_CST) != j->gen) io_done(j->io, 0, 0xC0000120); else { end_job(j, error); pass_on(j); } // closed under the step
      break;
    }
  }
  close(j->fd); free(j); return NULL;
}
static i32 later(H h, int fd, Job *j, void *ov, u32 *moved) { // does what it can now. j is ours to free
  u32 error; j->fd = j->slot = fd; j->gen = generation[fd];
  if (j->sending) { pthread_mutex_lock(&turns); int shut = last_write[fd]; if (!shut) j->turn = taken[fd]++; pthread_mutex_unlock(&turns); if (shut) { free(j); return no(E_SHUTDOWN); } }
  j->io = io_begin(h, ov);
  if (!behind(j) && step(j, &error)) {
    if (error) { io_drop(j->io); pass_on(j); free(j); return no(error); }
    if (moved) *moved = (u32)j->moved; end_job(j, 0); pass_on(j); free(j); return 0;
  }
  pthread_t t; j->fd = dup(fd); // our own number: the program's may be closed and used again meanwhile
  if (j->fd < 0 || pthread_create(&t, NULL, wait_job, j)) { if (j->fd >= 0) close(j->fd); j->fd = fd; io_drop(j->io); pass_on(j); free(j); return no(10055); }
  pthread_detach(t); return no(E_PENDING);
}
static u32 WIN ConnectEx_(H h, const void *addr, u32 len, void *buf, u32 n, u32 *sent, void *ov) { // TRUE, or FALSE with 997 while it goes on
  int fd = sock(h); if (fd < 0) return 0; struct sockaddr_storage to, me = {0}; socklen_t ml = sizeof me; int tl = to_mac(addr, len, &to); if (!tl) return 0;
  if (!ov || getsockname(fd, (struct sockaddr *)&me, &ml) || !((struct sockaddr_in *)&me)->sin_port) { last_error = E_INVAL; return 0; } // Windows wants it bound first
  int f = fcntl(fd, F_GETFL); fcntl(fd, F_SETFL, f | O_NONBLOCK); int r = connect(fd, (struct sockaddr *)&to, (socklen_t)tl), e = errno; fcntl(fd, F_SETFL, f);
  if (r && e != EINPROGRESS) { errno = e; failed(); return 0; }
  Job *j = need(calloc(1, sizeof *j)); j->sending = j->joining = j->n = 1; j->v[0] = (struct iovec){buf, buf ? n : 0}; if (sent) *sent = 0;
  return !later(h, fd, j, ov, sent);
}
static u32 WIN DisconnectEx_(H h, void *ov, u32 flags, u32 reserved) { // shortcut: the socket cannot be used again (TF_REUSE_SOCKET)
  int fd = sock(h); if (fd < 0) return 0; if (flags) { last_error = E_OPNOTSUPP; return 0; }
  if (shut_down(fd, SHUT_RDWR)) { failed(); return 0; } connecting[fd] = 0; if (ov) io_done(io_begin(h, ov), 0, 0); return 1;
}
// WSABUF: the length, then the pointer
static int buffers(const u8 *b, u32 n, struct iovec *v) {
  if (!b || !n || n > MAX_BUFS) return 0;
  for (u32 i = 0; i < n; i++) { const u8 *p = b + 2 * PSIZE * i; u32 len; memcpy(&len, p, 4); v[i] = (struct iovec){(void *)getp(p, 1), len}; }
  return (int)n;
}
static i32 both(H h, const void *bufs, u32 count, u32 *moved, u32 flags, const void *to, u32 tolen, void *from, i32 *fromlen, int sending, void *ov, void *routine) {
  int fd = sock(h); if (fd < 0) return -1; if (routine) return no(E_OPNOTSUPP);
  Job *j = need(calloc(1, sizeof *j)); j->sending = sending; j->flags = mac_flags(flags); j->from = from; j->fromlen = fromlen; j->n = buffers(bufs, count, j->v);
  if (!j->n || (to && !(j->to_len = to_mac(to, tolen, &j->addr)))) { u32 e = j->n ? last_error : E_FAULT; free(j); return no(e); }
  if (moved) *moved = 0;
  if (ov) return later(h, fd, j, ov, moved);
  u32 error = sending ? wait_turn(fd) : 0; if (error) { free(j); return no(error); }
  i64 r = sending ? put_data(fd, j->v, j->n, j->flags, &j->addr, j->to_len, &error) : get_data(fd, j->v, j->n, j->flags, from ? &j->addr : NULL, &error);
  if (r >= 0) { if (moved) *moved = (u32)r; if (!sending) error = to_win(&j->addr, from, fromlen); }
  free(j); return error ? no(error) : 0;
}
static i32 WIN WSASendTo_(H h, const void *bufs, u32 count, u32 *sent, u32 flags, const void *to, u32 tolen, void *ov, void *routine) { return both(h, bufs, count, sent, flags, to, tolen, NULL, NULL, 1, ov, routine); }
static i32 WIN WSASend_(H h, const void *bufs, u32 count, u32 *sent, u32 flags, void *ov, void *routine) { return both(h, bufs, count, sent, flags, NULL, 0, NULL, NULL, 1, ov, routine); }
static i32 WIN WSARecvFrom_(H h, const void *bufs, u32 count, u32 *got, u32 *flags, void *from, i32 *fromlen, void *ov, void *routine) {
  u32 f = flags ? *flags : 0; if (flags) *flags = 0; return both(h, bufs, count, got, f, NULL, 0, from, fromlen, 0, ov, routine);
}
static i32 WIN WSARecv_(H h, const void *bufs, u32 count, u32 *got, u32 *flags, void *ov, void *routine) { return WSARecvFrom_(h, bufs, count, got, flags, NULL, NULL, ov, routine); }
static u32 WIN AcceptEx_(H listener, H taker, void *out, u32 data, u32 local, u32 remote, u32 *got, void *ov) { last_error = E_OPNOTSUPP; return 0; }

// ---------- options and waiting ----------
static i32 control(int fd, u32 cmd, u32 *arg) {
  if (!arg) return no(E_FAULT);
  if (cmd == 0x8004667E) { int f = fcntl(fd, F_GETFL); return done(f < 0 ? -1 : fcntl(fd, F_SETFL, *arg ? f | O_NONBLOCK : f & ~O_NONBLOCK)); }
  if (cmd == 0x4004667F) { int n = 0; if (ioctl(fd, FIONREAD, &n)) return failed(); *arg = (u32)n; return 0; }
  return no(E_OPNOTSUPP);
}
static i32 WIN ioctlsocket_(H h, u32 cmd, u32 *arg) { int fd = sock(h); return fd < 0 ? -1 : control(fd, cmd, arg); }
static i32 WIN WSAIoctl_(H h, u32 code, void *in, u32 inlen, void *out, u32 outlen, u32 *got, void *ov, void *routine) {
  int fd = sock(h); if (fd < 0) return -1; if (got) *got = 0; if (routine) return no(E_OPNOTSUPP);
  if (code == 0x8004667E) { if (inlen < 4 || control(fd, code, in)) return inlen < 4 ? no(E_FAULT) : -1; }
  else if (code == 0x4004667F) { if (outlen < 4 || control(fd, code, out)) return outlen < 4 ? no(E_FAULT) : -1; if (got) *got = 4; }
  else if (code == 0x9800000C && in && inlen >= 4 && !*(u32 *)in) {} // "do not report a closed UDP port": already so here
  else if (code == 0x98000004 && in && inlen >= 12) { // keep-alive: on, idle and interval in milliseconds
    const u32 *k = in; int on = k[0] != 0, idle = (int)((k[1] + 999) / 1000), gap = (int)((k[2] + 999) / 1000);
    if (setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on) || (on && (setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof idle) || setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &gap, sizeof gap)))) return failed();
  } else if (code == 0xC8000006 && in && inlen >= 16 && out && outlen >= PSIZE) { // a function that is asked for by its GUID
    static const u8 connect_id[16] = {0xB9, 0x07, 0xA2, 0x25, 0xF3, 0xDD, 0x60, 0x46, 0x8E, 0xE9, 0x76, 0xE5, 0x8C, 0x74, 0x06, 0x3E}, disconnect_id[16] = {0x11, 0x2E, 0xDA, 0x7F, 0x30, 0x86, 0x6F, 0x43, 0xA0, 0x31, 0xF5, 0x36, 0xA6, 0xEE, 0xC1, 0x57};
    const char *name = !memcmp(in, connect_id, 16) ? "-ConnectEx" : !memcmp(in, disconnect_id, 16) ? "-DisconnectEx" : NULL; if (!name) return no(E_OPNOTSUPP); // among them AcceptEx
    putp(out, 0, (u64)need(find_builtin(name))); if (got) *got = PSIZE;
  } else return no(E_OPNOTSUPP);
  if (ov) io_done(io_begin(h, ov), got ? *got : 0, 0);
  return 0;
}
// Level and name are the same numbers on both. Times are in milliseconds on Windows, and "linger" is two 16-bit numbers.
static int plain_option(u32 level, u32 name) { // 1: a number, 2: yes or no, 0: not known
  if (level == 0xFFFF) return name == SO_SNDBUF || name == SO_RCVBUF || name == SO_TYPE ? 1 : name == SO_REUSEADDR || name == SO_KEEPALIVE || name == SO_BROADCAST || name == SO_OOBINLINE || name == SO_DONTROUTE || name == SO_ACCEPTCONN ? 2 : 0;
  return level == IPPROTO_TCP && name == TCP_NODELAY ? 2 : level == 41 && name == IPV6_V6ONLY ? 2 : level == 0 && name == IP_TTL ? 1 : 0;
}
static i32 WIN setsockopt_(H h, u32 level, u32 name, const u8 *val, i32 len) {
  int fd = sock(h); if (fd < 0) return -1; if (level == 0xFFFF && (name == 0x7010 || name == 0x700B)) return 0; // told after ConnectEx and AcceptEx: nothing here to bring up to date
  if (!val || len < 1) return no(E_FAULT);
  int v = 0; memcpy(&v, val, len < 4 ? (size_t)len : 4); // yes or no may be a single byte
  int lv = level == 0xFFFF ? SOL_SOCKET : (int)level;
  if (level == 0xFFFF && (name == SO_SNDTIMEO || name == SO_RCVTIMEO)) { struct timeval t = {(u32)v / 1000, (int)((u32)v % 1000 * 1000)}; return done(setsockopt(fd, lv, (int)name, &t, sizeof t)); }
  if (level == 0xFFFF && (name == SO_LINGER || name == (u32)~SO_LINGER)) { // the second is "do not linger"
    struct linger l = {0, 0}; if (name == SO_LINGER) { u16 w[2]; if (len < 4) return no(E_FAULT); memcpy(w, val, 4); l.l_onoff = w[0]; l.l_linger = w[1]; } else l.l_onoff = !v;
    return done(setsockopt(fd, lv, SO_LINGER_SEC, &l, sizeof l));
  }
  if (level == 0xFFFF && name == (u32)~SO_REUSEADDR) return 0; // "nobody else on my port": already so here
  if (!plain_option(level, name)) return no(E_NOPROTOOPT);
  return done(setsockopt(fd, lv, (int)name, &v, sizeof v));
}
static i32 WIN getsockopt_(H h, u32 level, u32 name, u8 *val, i32 *len) {
  int fd = sock(h); if (fd < 0) return -1; if (!val || !len || *len < 1) return no(E_FAULT);
  int v = 0, lv = level == 0xFFFF ? SOL_SOCKET : (int)level; socklen_t n = sizeof v;
  if (level == 0xFFFF && name == SO_ERROR) { if (getsockopt(fd, lv, SO_ERROR, &v, &n)) return failed(); v = v ? (int)winnet_error((u32)v) : 0; }
  else if (level == 0xFFFF && (name == SO_SNDTIMEO || name == SO_RCVTIMEO)) { struct timeval t; n = sizeof t; if (getsockopt(fd, lv, (int)name, &t, &n)) return failed(); v = (int)(t.tv_sec * 1000 + t.tv_usec / 1000); }
  else if (level == 0xFFFF && name == SO_LINGER) { struct linger l; n = sizeof l; if (getsockopt(fd, lv, SO_LINGER_SEC, &l, &n)) return failed(); v = (l.l_onoff != 0) | l.l_linger << 16; }
  else { int kind = plain_option(level, name); if (!kind) return no(E_NOPROTOOPT); if (getsockopt(fd, lv, (int)name, &v, &n)) return failed(); if (kind == 2) v = v != 0; }
  if (*len > 4) *len = 4; memcpy(val, &v, (size_t)*len); return 0;
}
// fd_set: a count, then that many sockets. After the call it holds the ones that are ready.
typedef struct { i32 sec, usec; } WinTime;
static i64 now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
static i32 WIN select_(i32 nfds, void *read_set, void *write_set, void *except_set, const WinTime *wait) {
  void *set[3] = {read_set, write_set, except_set}; struct pollfd p[192]; H who[192]; u8 in[192], ready[192]; int n = 0;
  for (int k = 0; k < 3; k++) for (u32 i = 0, count = set[k] ? *(u32 *)set[k] : 0; i < count && i < 64; i++) {
    H h = (H)geth(set[k], 1 + (int)i); int fd = sock(h); if (fd < 0) return -1;
    p[n] = (struct pollfd){fd, k == 0 ? POLLIN : k == 1 ? POLLOUT : (short)(POLLPRI | (connecting[fd] ? POLLOUT : 0)), 0}; who[n] = h; in[n++] = (u8)k;
  }
  if (!n) return no(E_INVAL);
  i64 end = wait ? now_ms() + wait->sec * 1000ll + (wait->usec + 999) / 1000 : -1;
  for (;;) {
    i64 left = end < 0 ? -1 : end - now_ms(); if (end >= 0 && left < 0) left = 0;
    int r = poll(p, (nfds_t)n, left > 1000000 ? 1000000 : (int)left); if (r < 0 && errno != EINTR) return failed();
    int any = 0;
    for (int i = 0; i < n; i++) {
      int fd = p[i].fd, ev = r > 0 ? p[i].revents : 0, broken = 0;
      if (connecting[fd] && ev & (POLLOUT | POLLERR | POLLHUP)) { struct sockaddr_storage s; socklen_t sl = sizeof s; if (!getpeername(fd, (struct sockaddr *)&s, &sl)) connecting[fd] = 0; else broken = 1; }
      ready[i] = in[i] == 0 ? (ev & (POLLIN | POLLHUP | POLLERR)) != 0 : in[i] == 1 ? !connecting[fd] && ev & (POLLOUT | POLLERR) : broken || ev & POLLPRI;
      any |= ready[i];
    }
    if (any || (end >= 0 && now_ms() >= end)) break;
    if (r > 0) usleep(1000); // something happened that none of the sets asks about
  }
  i32 total = 0;
  for (int k = 0; k < 3; k++) if (set[k]) { u32 m = 0; for (int i = 0; i < n; i++) if (in[i] == k && ready[i]) putp(set[k], 1 + (int)m++, (u64)who[i]); *(u32 *)set[k] = m; total += (i32)m; }
  return total;
}
static i32 WIN __WSAFDIsSet_(H h, const void *set) { for (u32 i = 0; i < *(const u32 *)set && i < 64; i++) if ((H)geth(set, 1 + (int)i) == h) return 1; return 0; }

// ---------- names ----------
static u32 WIN htonl_(u32 v) { return __builtin_bswap32(v); } static u32 WIN ntohl_(u32 v) { return __builtin_bswap32(v); }
static u32 WIN htons_(u32 v) { return __builtin_bswap16((u16)v); } static u32 WIN ntohs_(u32 v) { return __builtin_bswap16((u16)v); }
static u32 WIN inet_addr_(const char *s) { return s ? inet_addr(s) : ~0u; }
static char *WIN inet_ntoa_(u32 a) { // shortcut: the text is used again after 64 calls
  static char ring[64][16]; static u32 next; char *t = ring[__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) % 64]; const u8 *b = (const u8 *)&a;
  snprintf(t, 16, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); return t;
}
static i32 WIN gethostname_(char *name, i32 len) {
  char h[256] = {0}; if (gethostname(h, sizeof h - 1)) return failed(); h[strcspn(h, ".")] = 0; // Windows gives the name without a domain
  if (!name || len <= (i32)strlen(h)) return no(E_FAULT); strcpy(name, h); return 0;
}
// addrinfo: flags, family, type, protocol, then four of pointer size: address length, name, address, next
static u32 lookup_error(int e) { return e == EAI_AGAIN ? 11002 : e == EAI_FAIL ? 11003 : e == EAI_FAMILY ? E_AFNOSUPPORT : e == EAI_SOCKTYPE ? 10044 : e == EAI_SERVICE ? 10109 : e == EAI_MEMORY ? 8 : e == EAI_BADFLAGS ? E_INVAL : 11001; }
static void WIN freeaddrinfo_(u8 *p) { while (p) { u8 *next = (u8 *)getp(p + 16, 3); mem_free(p); p = next; } }
static i32 lookup(const char *node, const char *service, const u8 *hints, u8 **out, int wide) {
  struct addrinfo h = {0}, *list; if (!out) return no(E_FAULT), E_FAULT; *out = NULL;
  if (hints) {
    i32 w[4]; memcpy(w, hints, 16); u32 f = 0; if (!winnet_family_to_mac((u32)w[1], &f)) { last_error = E_AFNOSUPPORT; return E_AFNOSUPPORT; }
    h.ai_flags = (w[0] & (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_ADDRCONFIG)) | (w[0] & 8 ? AI_NUMERICSERV : 0); h.ai_family = (int)f; h.ai_socktype = w[2]; h.ai_protocol = w[3];
  }
  int e = getaddrinfo(node, service, hints ? &h : NULL, &list); if (e) { last_error = lookup_error(e); return (i32)last_error; }
  u8 *first = NULL, *last = NULL;
  for (struct addrinfo *a = list; a; a = a->ai_next) {
    u8 addr[28]; u32 n = winnet_addr_to_win((const u8 *)a->ai_addr, a->ai_addrlen, addr, sizeof addr); if (!n) continue;
    u16 *wname = wide && a->ai_canonname ? dup16(a->ai_canonname) : NULL;
    size_t head = 16 + 4 * PSIZE, name = !a->ai_canonname ? 0 : wname ? (size_t)(wlen(wname) + 1) * 2 : strlen(a->ai_canonname) + 1; u8 *p = need(mem_alloc(head + 28 + name, 1));
    i32 w[4] = {a->ai_flags & (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST), addr[0], a->ai_socktype, a->ai_protocol}; memcpy(p, w, 16);
    memcpy(p + head, addr, n); putp(p + 16, 0, n); putp(p + 16, 2, (u64)(p + head));
    if (name) { memcpy(p + head + 28, wname ? (const void *)wname : (const void *)a->ai_canonname, name); putp(p + 16, 1, (u64)(p + head + 28)); } free(wname);
    if (last) putp(last + 16, 3, (u64)p); else first = p; last = p;
  }
  freeaddrinfo(list); *out = first; if (!first) { last_error = 11001; return 11001; } return 0;
}
static i32 WIN getaddrinfo_(const char *node, const char *service, const u8 *hints, u8 **out) { return lookup(node, service, hints, out, 0); }
static i32 WIN GetAddrInfoW_(const u16 *node, const u16 *service, const u8 *hints, u8 **out) {
  char *n = node ? dup8(node) : NULL, *s = service ? dup8(service) : NULL; i32 r = lookup(n, s, hints, out, 1); free(n); free(s); return r;
}
static void WIN FreeAddrInfoW_(u8 *p) { freeaddrinfo_(p); }
static int mac_family(i32 family) { return family == 2 ? AF_INET : family == 23 ? AF_INET6 : -1; }
static const char *WIN inet_ntop_(i32 family, const void *from, char *out, u64 n) {
  if (mac_family(family) < 0 || !from || !out || !inet_ntop(mac_family(family), from, out, (socklen_t)n)) { last_error = E_INVAL; return NULL; } return out;
}
static i32 WIN inet_pton_(i32 family, const char *from, void *to) { if (mac_family(family) < 0 || !from || !to) return no(E_AFNOSUPPORT); return inet_pton(mac_family(family), from, to); }
static const u16 *WIN InetNtopW_(i32 family, const void *from, u16 *out, u64 n) {
  char a[64]; if (!inet_ntop_(family, from, a, sizeof a) || strlen(a) >= n) return NULL; for (size_t i = 0; i <= strlen(a); i++) out[i] = (u8)a[i]; return out;
}
static i32 WIN InetPtonW_(i32 family, const u16 *from, void *to) { char *a = from ? dup8(from) : NULL; i32 r = inet_pton_(family, a, to); free(a); return r; }

static i32 WIN WSAStartup_(u32 version, u8 *data) {
  u32 major = version & 255, minor = version >> 8 & 255; if (!major) return 10092; if (!data) return E_FAULT;
  u16 use = major > 2 || (major == 2 && minor > 2) ? 0x202 : (u16)version, newest = 0x202;
  size_t text = is32 ? 4 : 16, state = text + 257; memset(data, 0, is32 ? 400 : 408);
  memcpy(data, &use, 2); memcpy(data + 2, &newest, 2); strcpy((char *)data + text, "WinSock 2.0"); strcpy((char *)data + state, "Running"); return 0;
}
static i32 WIN WSACleanup_(void) { return 0; }
static i32 WIN WSAGetLastError_(void) { return (i32)last_error; }
static void WIN WSASetLastError_(u32 code) { last_error = code; }

// The older lookups. Each thread gets its answer in a block of its own, which the next call replaces.
static u8 *host_entry(const char *name, const struct in_addr *a, int n) { // h_name, h_aliases, two shorts, h_addr_list
  static _Thread_local u8 *was; if (was) mem_free(was);
  size_t head = 4 * PSIZE, len = strlen(name) + 1; u8 *p = was = need(mem_alloc(head + (size_t)(n + 2) * PSIZE + 4 * (size_t)n + len, 1)), *aliases = p + head, *list = aliases + PSIZE, *data = list + (size_t)(n + 1) * PSIZE, *text = data + 4 * n;
  memcpy(text, name, len); for (int i = 0; i < n; i++) { memcpy(data + 4 * i, a + i, 4); putp(list, i, (u64)(data + 4 * i)); }
  u16 kind[2] = {2, 4}; putp(p, 0, (u64)text); putp(p, 1, (u64)aliases); memcpy(p + 2 * PSIZE, kind, 4); putp(p, 3, (u64)list); return p;
}
static u8 *WIN gethostbyname_(const char *name) {
  char own[256] = {0}; if (!name || !*name) { gethostname(own, sizeof own - 1); name = own; }
  struct addrinfo h = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *list; int e = getaddrinfo(name, NULL, &h, &list); if (e) { last_error = lookup_error(e); return NULL; }
  struct in_addr found[8]; int n = 0; for (struct addrinfo *a = list; a && n < 8; a = a->ai_next) found[n++] = ((struct sockaddr_in *)a->ai_addr)->sin_addr;
  freeaddrinfo(list); return host_entry(name, found, n);
}
static u8 *WIN gethostbyaddr_(const u8 *address, i32 len, i32 kind) {
  if (!address || len != 4 || kind != 2) { last_error = E_AFNOSUPPORT; return NULL; }
  struct sockaddr_in a = {.sin_len = sizeof a, .sin_family = AF_INET}; memcpy(&a.sin_addr, address, 4); char name[1025];
  int e = getnameinfo((struct sockaddr *)&a, sizeof a, name, sizeof name, NULL, 0, NI_NAMEREQD); if (e) { last_error = lookup_error(e); return NULL; }
  return host_entry(name, &a.sin_addr, 1);
}
static u8 *serv_entry(const struct servent *s) { // 64-bit: name, aliases, protocol, port. 32-bit: the port comes before the protocol
  if (!s) { last_error = 11004; return NULL; }
  static _Thread_local u8 *was; if (was) mem_free(was);
  size_t head = 4 * PSIZE, n = strlen(s->s_name) + 1, m = strlen(s->s_proto) + 1; u8 *p = was = need(mem_alloc(head + PSIZE + n + m, 1)), *aliases = p + head, *name = aliases + PSIZE, *proto = name + n;
  memcpy(name, s->s_name, n); memcpy(proto, s->s_proto, m); u16 port = (u16)s->s_port;
  putp(p, 0, (u64)name); putp(p, 1, (u64)aliases); putp(p, is32 ? 3 : 2, (u64)proto); memcpy(p + (is32 ? 2 : 3) * PSIZE, &port, 2); return p;
}
static u8 *WIN getservbyname_(const char *name, const char *proto) { return serv_entry(getservbyname(name, proto)); }
static u8 *WIN getservbyport_(i32 port, const char *proto) { return serv_entry(getservbyport(port, proto)); }

#define F(n) {#n, (void *)n##_, #n "_"}
const Export net_exports[] = {F(gethostbyname), F(gethostbyaddr), F(getservbyname), F(getservbyport), F(WSAStartup), F(WSACleanup), F(WSAGetLastError), F(WSASetLastError), F(socket), F(WSASocketA), F(WSASocketW), F(closesocket), F(bind), F(listen), F(accept), F(connect),
  F(shutdown), F(getsockname), F(getpeername), F(send), F(recv), F(sendto), F(recvfrom), F(WSASend), F(WSARecv), F(WSASendTo), F(WSARecvFrom), F(AcceptEx), F(ioctlsocket), F(WSAIoctl),
  F(setsockopt), F(getsockopt), F(select), F(__WSAFDIsSet), F(htons), F(htonl), F(ntohs), F(ntohl), F(inet_addr), F(inet_ntoa), F(gethostname), F(getaddrinfo), F(freeaddrinfo), F(GetAddrInfoW), F(FreeAddrInfoW), F(inet_ntop), F(inet_pton), F(InetNtopW), F(InetPtonW), {"-ConnectEx", (void *)ConnectEx_, "ConnectEx_"}, {"-DisconnectEx", (void *)DisconnectEx_, "DisconnectEx_"}, {NULL, NULL, NULL}};
