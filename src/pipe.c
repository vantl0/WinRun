// Named pipes: CreateNamedPipe, ConnectNamedPipe and the calls around them. Each instance of a pipe is a Unix socket that
// listens. A client takes one by renaming its file, which only one can do, and then connects. A marker file in <home>/named,
// like those of named events, says that the pipe exists and what kind it is. A "message" pipe sends each write's length first.
// Reads and writes of a handle opened for overlapped use wait in turn on a thread of their own, one for each direction.
// shortcut: no security descriptors, no pipes of other computers, no PIPE_NOWAIT, no listing of \\.\pipe\*. The end of a
// message pipe that is given to a child as its standard input or output shows the lengths to the child. Cancelling a message
// that is partly sent leaves the reader out of step. Waiting on the handle itself, with no event, does not wait.
#include <ctype.h>
#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include "engine.h"

enum { READ, WRITE, MEET };
typedef struct Op { // one read, write or ConnectNamedPipe. done: bytes so far; of a write, the length in front counts too
  struct Op *next; int kind; u8 *buf; u32 n, done, stop; void *ov, *routine; struct Obj *thread; Io io; // stop: the error to end with
} Op;
struct Pipe {
  int refs, fd, listener, marker, server, message, by_message, overlapped, disconnected, closed; // fd: the connection, -1 while there is none
  u32 type, most, out_size, in_size, server_pid; char key[17], *mark, sock[sizeof ((struct sockaddr_un *)0)->sun_path];
  u32 left; int in_message, have; u8 head[4]; // the message that is being read
  pthread_mutex_t lock; Op *queue[2]; int working[2], busy[2]; Pipe *next; // busy: an operation that has begun outside the queue has this direction. // next: the other server ends in this program
};
static Pipe *servers; static pthread_mutex_t all = PTHREAD_MUTEX_INITIALIZER;

static u64 hash_of(u64 h, const char *s) { for (; *s; s++) h = (h ^ (u8)tolower((u8)*s)) * 1099511628211ull; return h; }
#define SEED 14695981039346656037ull
static char sockets[PATH_MAX]; // the sockets' folder, not in home: a Mac socket's whole path holds 103 bytes
static void find_sockets(void) {
  char tmp[PATH_MAX]; size_t n = confstr(_CS_DARWIN_USER_TEMP_DIR, tmp, sizeof tmp); // this user's own temporary folder
  if (n && n <= sizeof tmp) snprintf(sockets, sizeof sockets, "%swinrun", tmp); else snprintf(sockets, sizeof sockets, "%s/named", home);
  mkdir(sockets, 0700);
}
static const char *socket_dir(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, find_sockets); return sockets; }
static int pipe_key(const char *s, char key[17]) { // \\.\pipe\name, in any case of letters. 0 for every other name
  if (strlen(s) < 10 || (s[0] != '\\' && s[0] != '/') || (s[1] != '\\' && s[1] != '/') || (s[2] != '.' && s[2] != '?') || (s[3] != '\\' && s[3] != '/') || strncasecmp(s + 4, "pipe", 4) || (s[8] != '\\' && s[8] != '/')) return 0;
  snprintf(key, 17, "%016llx", hash_of(hash_of(SEED, home), s + 9)); return 1; // one folder of sockets for every home, so the home is in the name
}
static Pipe *new_pipe(void) { Pipe *p = need(calloc(1, sizeof *p)); p->refs = 1; p->fd = p->listener = p->marker = -1; pthread_mutex_init(&p->lock, NULL); return p; }
void pipe_hold(Pipe *p) { __atomic_add_fetch(&p->refs, 1, __ATOMIC_SEQ_CST); }
void pipe_release(Pipe *p) { if (__atomic_sub_fetch(&p->refs, 1, __ATOMIC_SEQ_CST)) return; pthread_mutex_destroy(&p->lock); free(p); }
static void ready_socket(int s) { int room = 1 << 18; fcntl(s, F_SETFD, FD_CLOEXEC); fcntl(s, F_SETFL, 0); setsockopt(s, SOL_SOCKET, SO_SNDBUF, &room, sizeof room); setsockopt(s, SOL_SOCKET, SO_RCVBUF, &room, sizeof room); }
static void deaf(Pipe *p) { if (p->listener < 0) return; close(p->listener); p->listener = -1; unlink(p->sock); }
static void unmark(Pipe *p) { if (p->marker < 0) return; if (!flock(p->marker, LOCK_EX | LOCK_NB)) unlink(p->mark); close(p->marker); free(p->mark); p->marker = -1; }
static u32 listen_here(Pipe *p) { // a socket that a client can take. 0 when it is there
  static int serial; struct sockaddr_un a = {.sun_family = AF_UNIX};
  int n = snprintf(a.sun_path, sizeof a.sun_path, "%s/s%s.%d.%d!", socket_dir(), p->key, getpid(), __atomic_add_fetch(&serial, 1, __ATOMIC_SEQ_CST));
  if (n < 0 || (size_t)n >= sizeof a.sun_path) return 206;
  int s = socket(AF_UNIX, SOCK_STREAM, 0); memcpy(p->sock, a.sun_path, (size_t)n - 1); p->sock[n - 1] = 0;
  if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 1) || rename(a.sun_path, p->sock)) { if (s >= 0) close(s); unlink(a.sun_path); return 5; } // the name appears only once it listens
  fcntl(s, F_SETFD, FD_CLOEXEC); fcntl(s, F_SETFL, O_NONBLOCK); p->listener = s; p->disconnected = 0; return 0;
}
static int linked(Pipe *p) { // is there another end? A server takes the client that waits
  if (p->fd < 0 && p->listener >= 0) { int s = accept(p->listener, NULL, NULL); if (s >= 0) { ready_socket(s); p->fd = s; close(p->listener); p->listener = -1; } }
  return p->fd >= 0;
}

// ---------- reading and writing. The lock is held, nothing here waits: 997 says to come back ----------
static u32 no_end(const Pipe *p) { return p->disconnected ? 233 : 536; }
static int gone(int fd) { u8 c; return recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT) == 0; } // the other end is closed and all it sent is read
static ssize_t some(Pipe *p, void *buf, size_t n, int flags) { ssize_t r; do r = recv(p->fd, buf, n, MSG_DONTWAIT | flags); while (r < 0 && errno == EINTR); return r; }
static int nothing_yet(ssize_t r) { return r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK); }
static u32 take(Pipe *p, Op *o) {
  ssize_t r; u8 c;
  if (!p->message) { r = o->n ? some(p, o->buf, o->n, 0) : some(p, &c, 1, MSG_PEEK); if (nothing_yet(r)) return 997; if (r <= 0) return 109; o->done = o->n ? (u32)r : 0; return 0; } // reading nothing is how programs wait for data
  while (!p->in_message) { r = some(p, p->head + p->have, (size_t)(4 - p->have), 0); if (nothing_yet(r)) return 997; if (r <= 0) return 109; if ((p->have += (int)r) == 4) { memcpy(&p->left, p->head, 4); p->have = 0; p->in_message = 1; } }
  while (o->done < o->n && p->left) {
    u32 want = o->n - o->done < p->left ? o->n - o->done : p->left; r = some(p, o->buf + o->done, want, 0);
    if (nothing_yet(r) || r <= 0) { if (o->done && !p->by_message) return 0; return nothing_yet(r) ? 997 : 109; }
    o->done += (u32)r; p->left -= (u32)r;
  }
  if (!p->left) { p->in_message = 0; return 0; }
  return p->by_message ? 234 : 0; // the rest of the message comes with the next read
}
static u32 give(Pipe *p, Op *o) {
  u32 front = p->message ? 4 : 0, e = 0;
  fcntl(p->fd, F_SETFL, O_NONBLOCK); // MSG_DONTWAIT does not hold back a send on a Mac. shortcut: a child that shares this end could see it
  while (!e && o->done < front + o->n) {
    const u8 *from = o->done < front ? (const u8 *)&o->n + o->done : o->buf + o->done - front; size_t n = o->done < front ? front - o->done : front + o->n - o->done;
    ssize_t r = send(p->fd, from, n, 0); if (r >= 0) o->done += (u32)r; else if (errno != EINTR) e = nothing_yet(r) ? 997 : 232;
  }
  fcntl(p->fd, F_SETFL, 0); return e;
}
static u32 attempt(Pipe *p, Op *o) { if (!linked(p)) return o->kind == MEET && !p->disconnected ? 997 : no_end(p); return o->kind == READ ? take(p, o) : o->kind == WRITE ? give(p, o) : 0; }
static void sit(Pipe *p, int kind, int held) { // lets go of the lock until something may have changed. held: another operation has this direction
  struct pollfd f = {held ? -1 : p->fd >= 0 ? p->fd : p->listener, kind == WRITE ? POLLOUT : POLLIN, 0}; pthread_mutex_unlock(&p->lock); poll(&f, 1, held ? 1 : 20);
}
static u32 status_for(u32 e) { return !e ? 0 : e == 109 ? 0xC000014B : e == 234 ? 0x80000005 : e == 995 ? 0xC0000120 : e == 233 ? 0xC00000B0 : e == 232 ? 0xC00000B1 : e == 536 ? 0xC00000B3 : 0xC0070000 | e; }
static u32 count_of(const Op *o, u32 e) { return o->kind == WRITE ? (e ? 0 : o->n) : o->done; }

static void *work(void *arg) { // does the waiting operations of one direction in turn. Not a Windows thread
  int side = (int)((uintptr_t)arg & 1); Pipe *p = (Pipe *)((uintptr_t)arg & ~(uintptr_t)1);
  for (;;) {
    pthread_mutex_lock(&p->lock); Op **at = &p->queue[side]; while (*at && !(*at)->stop) at = &(*at)->next; if (!*at) at = &p->queue[side]; // one that was told to stop goes first, else the oldest
    Op *o = *at; if (!o) { p->working[side] = 0; pthread_mutex_unlock(&p->lock); break; }
    int held = p->busy[side]; u32 e = o->stop ? o->stop : p->closed ? 995 : held ? 997 : attempt(p, o); if (e == 997) { sit(p, o->kind, held); continue; }
    *at = o->next; pthread_mutex_unlock(&p->lock);
    if (o->routine) { putp(o->ov, 1, count_of(o, e)); __atomic_thread_fence(__ATOMIC_RELEASE); putp(o->ov, 0, status_for(e)); apc_post(o->thread, o->routine, e, count_of(o, e), o->ov); }
    else io_done(o->io, count_of(o, e), status_for(e));
    free(o);
  }
  pipe_release(p); return NULL;
}
static void pend(H h, Pipe *p, const Op *now, int mine) { // the lock is not held: io_begin takes the lock of the handles
  Op *o = need(malloc(sizeof *o)); *o = *now; int side = o->kind == WRITE;
  if (o->routine) { o->thread = apc_target(); putp(o->ov, 0, 0x103); } else o->io = io_begin(h, o->ov);
  pthread_mutex_lock(&p->lock); Op **at = &p->queue[side]; while (!mine && *at) at = &(*at)->next; o->next = *at; *at = o; if (mine) p->busy[side] = 0; // one that has begun goes first
  if (!p->working[side]) { pthread_t t; pipe_hold(p); p->working[side] = 1; if (pthread_create(&t, NULL, work, (void *)((uintptr_t)p | (uintptr_t)side))) die("cannot start a thread"); pthread_detach(t); }
  pthread_mutex_unlock(&p->lock);
}
static u32 transfer(H h, Pipe *p, int kind, void *buf, u32 n, u32 *got, void *ov, void *routine) {
  Op now = {.kind = kind, .buf = buf, .n = n, .ov = ov, .routine = routine}; int later = p->overlapped && ov, side = kind == WRITE, mine = 0; u32 e; if (got) *got = 0;
  for (;;) {
    pthread_mutex_lock(&p->lock); int held = !mine && (p->busy[side] || p->queue[side]);
    e = p->closed ? 6 : kind != MEET && !linked(p) ? no_end(p) : held ? 997 : attempt(p, &now);
    if (e == 997 && !held) mine = p->busy[side] = 1; // it has begun: nothing else may come between its parts
    if (e != 997 || later) break;
    sit(p, kind, held); // an ordinary handle waits here
  }
  if (!e && kind == MEET && later) e = 997; // Windows reports such a connect as pending, however soon the client comes
  if (mine && e != 997) p->busy[side] = 0;
  pthread_mutex_unlock(&p->lock);
  if (e == 997) { pend(h, p, &now, mine); if (routine) { last_error = 0; return 1; } return fail(997); }
  u32 count = count_of(&now, e); if (got) *got = count;
  if (routine) { if (e && e != 234) return fail(e); putp(ov, 1, count); putp(ov, 0, status_for(e)); apc_post(apc_target(), routine, e, count, ov); last_error = e; return 1; }
  if (ov && (!e || e == 234)) io_done(io_begin(h, ov), count, status_for(e)); // an operation that fails at once reports nowhere else
  return e ? fail(e) : 1;
}
u32 pipe_io(H h, Pipe *p, int write_, void *buf, u32 n, u32 *got, void *ov, void *routine) { return transfer(h, p, write_ ? WRITE : READ, buf, n, got, ov, routine); }
int pipe_fd(Pipe *p) { pthread_mutex_lock(&p->lock); linked(p); int fd = p->fd >= 0 ? p->fd : p->listener; pthread_mutex_unlock(&p->lock); if (fd < 0) fail(233); return fd; }
int pipe_overlapped(Pipe *p) { return p->overlapped; }
void pipe_flush(Pipe *p) { // the writes under way get done first: a server flushes and then disconnects
  for (;;) { pthread_mutex_lock(&p->lock); int more = !p->closed && (p->queue[1] || p->busy[1]); pthread_mutex_unlock(&p->lock); if (!more) return; usleep(1000); }
}
u32 pipe_cancel(Pipe *p, void *ov) { // how many were told to stop. shortcut: CancelIo stops those of every thread
  u32 n = 0; pthread_mutex_lock(&p->lock); for (int side = 0; side < 2; side++) for (Op *o = p->queue[side]; o; o = o->next) if ((!ov || o->ov == ov) && !o->stop) { o->stop = 995; n++; } pthread_mutex_unlock(&p->lock); return n;
}
void pipe_close(Pipe *p) { // its last handle is gone
  pthread_mutex_lock(&all); for (Pipe **at = &servers; *at; at = &(*at)->next) if (*at == p) { *at = p->next; break; } pthread_mutex_unlock(&all);
  pthread_mutex_lock(&p->lock); p->closed = 1; deaf(p); unmark(p); if (p->fd >= 0) close(p->fd); p->fd = -1; pthread_mutex_unlock(&p->lock);
  pipe_release(p);
}

// ---------- making and finding ----------
static u32 instances(const char *key) { u32 n = 0; for (Pipe *p = servers; p; p = p->next) n += !strcmp(p->key, key); return n; } // all is held
static void sweep(void) { // sockets of programs that ended without closing them
  static int swept; if (swept++) return; DIR *d = opendir(socket_dir());
  for (struct dirent *e; d && (e = readdir(d));) { int pid; if (e->d_name[0] == 's' && sscanf(e->d_name, "s%*16[0-9a-f].%d.", &pid) == 1 && pid > 0 && kill(pid, 0) && errno == ESRCH) unlinkat(dirfd(d), e->d_name, 0); }
  if (d) closedir(d);
}
static H create_pipe(const char *name, u32 open, u32 mode, u32 most, u32 out_size, u32 in_size) {
  char key[17]; u32 e = !pipe_key(name, key) ? 123 : !(open & 3) || !most || most > 255 ? 87 : mode & 1 ? 50 : 0; if (e) { fail(e); return INVALID; }
  Pipe *p = new_pipe(); memcpy(p->key, key, 17); p->server = 1; p->type = open & 3; p->message = (mode & 4) != 0; p->by_message = (mode & 2) != 0; p->most = most; p->out_size = out_size; p->in_size = in_size; p->overlapped = (open & 0x40000000) != 0;
  pthread_mutex_lock(&all); int first = 0; u32 want[3] = {p->type, (u32)p->message, most}, have[3] = {0};
  p->marker = share_marker(key, 1, &first, &p->mark);
  if (p->marker < 0) e = 5;
  else if (first) { if (pwrite(p->marker, want, sizeof want, 0) != sizeof want) e = 5; flock(p->marker, LOCK_SH); }
  else if (open & 0x80000 || pread(p->marker, have, sizeof have, 0) != sizeof have || have[0] != want[0] || have[1] != want[1]) e = 5; // FILE_FLAG_FIRST_PIPE_INSTANCE, or another kind of pipe
  else if (have[2] < 255 && instances(key) >= have[2]) e = 231; // shortcut: the instances of other programs do not count
  if (!e) { sweep(); e = listen_here(p); }
  if (!e) { p->next = servers; servers = p; }
  pthread_mutex_unlock(&all);
  if (e) { unmark(p); pipe_release(p); fail(e); return INVALID; }
  H h = pipe_handle(p); last_error = 0; return h;
}
static int read_mark(const char *key, u32 m[3]) { // 0: no such pipe
  int first; char *path = NULL; int fd = share_marker(key, 0, &first, &path); if (fd < 0) return 0; int good = pread(fd, m, 12, 0) == 12; close(fd); free(path); return good;
}
static int instance(const char *key, int *pid) { // with pid: takes a free one, -1 when none is. Without: 1 when one is free
  const char *dir = socket_dir(); char start[20]; snprintf(start, sizeof start, "s%s.", key); DIR *d = opendir(dir); int found = pid ? -1 : 0;
  for (struct dirent *e; d && found <= 0 && (e = readdir(d));) {
    if (strncmp(e->d_name, start, 18) || strchr(e->d_name, '!')) continue;
    if (!pid) { found = 1; break; }
    struct sockaddr_un a = {.sun_family = AF_UNIX}; char from[sizeof a.sun_path];
    if ((size_t)snprintf(from, sizeof from, "%s/%s", dir, e->d_name) >= sizeof from || (size_t)snprintf(a.sun_path, sizeof a.sun_path, "%s!", from) >= sizeof a.sun_path || rename(from, a.sun_path)) continue; // another client took it
    int s = socket(AF_UNIX, SOCK_STREAM, 0); if (s >= 0 && !connect(s, (struct sockaddr *)&a, sizeof a)) { ready_socket(s); found = s; sscanf(e->d_name + 18, "%d", pid); } else if (s >= 0) close(s);
    unlink(a.sun_path);
  }
  if (d) closedir(d); return found;
}
int pipe_open(const char *name, u32 access, u32 flags, H *out) { // CreateFile. 0: the name is no pipe's
  char key[17]; u32 m[3]; if (!pipe_key(name, key)) return 0; *out = INVALID;
  if (!read_mark(key, m)) { fail(2); return 1; }
  if ((access & 0x50000002 && m[0] == 2) || (access & 0x90000001 && m[0] == 1)) { fail(5); return 1; } // writing to what only sends, reading from what only receives
  int pid = 0, fd = instance(key, &pid); if (fd < 0) { fail(231); return 1; }
  Pipe *p = new_pipe(); memcpy(p->key, key, 17); p->fd = fd; p->type = m[0]; p->message = m[1] != 0; p->most = m[2]; p->server_pid = (u32)pid; p->overlapped = (flags & 0x40000000) != 0;
  *out = pipe_handle(p); last_error = 0; return 1;
}
static u32 wait_pipe(const char *name, u32 ms) {
  char key[17]; u32 m[3]; if (!pipe_key(name, key)) return fail(123); if (!ms) ms = 50; // the server's own default, which is this unless it asked for another
  for (u32 waited = 0;; waited += 10) { if (!read_mark(key, m)) return fail(2); if (instance(key, NULL)) return 1; if (ms != ~0u && waited >= ms) return fail(121); usleep(10000); }
}

// ---------- the Windows calls ----------
static H WIN CreateNamedPipeA_(const char *name, u32 open, u32 mode, u32 most, u32 out_size, u32 in_size, u32 ms, void *security) { return create_pipe(name, open, mode, most, out_size, in_size); }
static H WIN CreateNamedPipeW_(const u16 *name, u32 open, u32 mode, u32 most, u32 out_size, u32 in_size, u32 ms, void *security) { char *s = dup8(name); H h = create_pipe(s, open, mode, most, out_size, in_size); free(s); return h; }
static u32 WIN ConnectNamedPipe_(H h, void *ov) {
  Pipe *p = pipe_of(h); if (!p) return fail(6); u32 e = 0, r;
  pthread_mutex_lock(&p->lock); int waits = !p->queue[READ];
  if (!p->server) e = 1; else if (p->fd >= 0) e = gone(p->fd) ? 232 : 535; else if (p->disconnected) e = listen_here(p); else if (waits && linked(p)) e = 535; // a client that came before this call
  pthread_mutex_unlock(&p->lock);
  r = e ? fail(e) : transfer(h, p, MEET, NULL, 0, NULL, ov, NULL); pipe_release(p); return r;
}
static u32 WIN DisconnectNamedPipe_(H h) {
  Pipe *p = pipe_of(h); if (!p) return fail(6); int server = p->server;
  if (server) {
    pthread_mutex_lock(&p->lock); for (int side = 0; side < 2; side++) for (Op *o = p->queue[side]; o; o = o->next) if (!o->stop) o->stop = 233;
    if (p->fd >= 0) { shutdown(p->fd, SHUT_RDWR); close(p->fd); p->fd = -1; } deaf(p); p->disconnected = 1; p->in_message = p->have = 0; p->left = 0; pthread_mutex_unlock(&p->lock);
  }
  pipe_release(p); return server ? 1 : fail(1);
}
static u32 WIN WaitNamedPipeA_(const char *name, u32 ms) { return wait_pipe(name, ms); }
static u32 WIN WaitNamedPipeW_(const u16 *name, u32 ms) { char *s = dup8(name); u32 r = wait_pipe(s, ms); free(s); return r; }
static u32 WIN PeekNamedPipe_(H h, u8 *buf, u32 n, u32 *got, u32 *avail, u32 *left) { // looks without taking
  if (got) *got = 0; if (avail) *avail = 0; if (left) *left = 0;
  Pipe *p = pipe_of(h); int k = 0;
  if (!p) { // an unnamed pipe, or an end that the program which started this one gave it
    int fd = fd_of(h); struct stat st; if (fd < 0) return 0; if (ioctl(fd, FIONREAD, &k) || fstat(fd, &st)) return fail(err_from(errno));
    struct pollfd f = {fd, POLLIN, 0}; if (!k && (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode)) && poll(&f, 1, 0) > 0 && f.revents & (POLLIN | POLLHUP)) { ioctl(fd, FIONREAD, &k); if (!k) return fail(109); }
    if (buf && n && k) { ssize_t r = recv(fd, buf, n, MSG_PEEK | MSG_DONTWAIT); if (r < 0) die("looking ahead in a pipe is not supported yet"); if (got) *got = (u32)r; }
    if (avail) *avail = (u32)k; return 1;
  }
  pthread_mutex_lock(&p->lock); u32 e = 0, total = 0, first = 0, put = 0;
  if (!linked(p)) e = no_end(p);
  else if (ioctl(p->fd, FIONREAD, &k)) e = 109;
  else if (!k && !(p->in_message && p->left) && gone(p->fd)) e = 109;
  else {
    u8 *raw = need(malloc((size_t)k + 1)); ssize_t r = k ? some(p, raw, (size_t)k, MSG_PEEK) : 0; size_t size = r > 0 ? (size_t)r : 0;
    if (!p->message) { total = (u32)size; if (buf) { put = n < total ? n : total; memcpy(buf, raw, put); } }
    else { // step through the messages that are there, without moving on in them
      u32 rest = p->left, in = (u32)p->in_message, have = (u32)p->have, seen = 0; u8 head[4]; memcpy(head, p->head, 4);
      for (size_t at = 0; in || at < size;) {
        if (!in) { while (have < 4 && at < size) head[have++] = raw[at++]; if (have < 4) break; memcpy(&rest, head, 4); have = 0; in = 1; }
        u32 here = rest < size - at ? rest : (u32)(size - at);
        if (!seen) first = rest;
        if (buf && (!p->by_message || !seen)) { u32 c = n - put < here ? n - put : here; memcpy(buf + put, raw + at, c); put += c; }
        total += here; at += here; rest -= here; seen++; if (rest) break; in = 0;
      }
    }
    free(raw);
  }
  pthread_mutex_unlock(&p->lock); pipe_release(p);
  if (e) return fail(e); if (got) *got = put; if (avail) *avail = total; if (left) *left = first > put ? first - put : 0; return 1;
}
static u32 WIN SetNamedPipeHandleState_(H h, const u32 *mode, const u32 *count, const u32 *ms) {
  Pipe *p = pipe_of(h); u32 m = mode ? *mode : 0, e = 0;
  if (!p) { struct stat st; int fd = fd_of(h); e = fd < 0 || fstat(fd, &st) || !(S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode)) ? 6 : m & 2 ? 87 : m & 1 ? 50 : 0; return e ? fail(e) : 1; }
  if (mode) { e = m & ~3u || (m & 2 && !p->message) ? 87 : m & 1 ? 50 : 0; if (!e) p->by_message = (m & 2) != 0; }
  pipe_release(p); return e ? fail(e) : 1;
}
static u32 WIN GetNamedPipeHandleStateW_(H h, u32 *state, u32 *count, u32 *collect, u32 *ms, u16 *user, u32 cap) {
  Pipe *p = pipe_of(h); if (!p) return fail(6);
  if (state) *state = p->by_message ? 2 : 0; if (count) { pthread_mutex_lock(&all); *count = p->server ? instances(p->key) : 1; pthread_mutex_unlock(&all); }
  if (collect) *collect = 0; if (ms) *ms = 0; if (user && cap) *user = 0; pipe_release(p); return 1;
}
static u32 WIN GetNamedPipeInfo_(H h, u32 *flags, u32 *out_size, u32 *in_size, u32 *most) {
  Pipe *p = pipe_of(h); if (!p) return fail(6);
  if (flags) *flags = (u32)p->server | (p->message ? 4 : 0); if (out_size) *out_size = p->out_size; if (in_size) *in_size = p->in_size; if (most) *most = p->most; pipe_release(p); return 1;
}
static u32 WIN GetNamedPipeClientProcessId_(H h, u32 *id) {
  Pipe *p = pipe_of(h); if (!p) return fail(6); pid_t peer = 0; socklen_t n = sizeof peer; u32 e = 0;
  if (!p->server) peer = getpid();
  else { pthread_mutex_lock(&p->lock); if (!linked(p) || getsockopt(p->fd, SOL_LOCAL, LOCAL_PEERPID, &peer, &n)) e = 233; pthread_mutex_unlock(&p->lock); }
  pipe_release(p); if (e) return fail(e); *id = (u32)peer; return 1;
}
static u32 WIN GetNamedPipeServerProcessId_(H h, u32 *id) { Pipe *p = pipe_of(h); if (!p) return fail(6); *id = p->server ? (u32)getpid() : p->server_pid; pipe_release(p); return 1; }
static u32 WIN TransactNamedPipe_(H h, void *in, u32 n_in, void *out, u32 n_out, u32 *got, void *ov) { // one message there, one back
  Pipe *p = pipe_of(h); if (!p) return fail(6); u32 r = !p->message || !p->by_message ? fail(230) : transfer(h, p, WRITE, in, n_in, NULL, NULL, NULL);
  if (r) r = transfer(h, p, READ, out, n_out, got, ov, NULL); pipe_release(p); return r;
}
static u32 call_pipe(const char *name, void *in, u32 n_in, void *out, u32 n_out, u32 *got, u32 ms) { // open, one there and back, close
  H h; for (;;) { if (!pipe_open(name, 0xC0000000, 0, &h)) return fail(123); if (h != INVALID) break; if (last_error != 231 || ms == 1 || !wait_pipe(name, ms)) return 0; } // 1: NMPWAIT_NOWAIT
  u32 mode = 2, r = SetNamedPipeHandleState_(h, &mode, NULL, NULL) && TransactNamedPipe_(h, in, n_in, out, n_out, got, NULL); u32 e = last_error; CloseHandle_(h); last_error = e; return r;
}
static u32 WIN CallNamedPipeA_(const char *name, void *in, u32 n_in, void *out, u32 n_out, u32 *got, u32 ms) { return call_pipe(name, in, n_in, out, n_out, got, ms); }
static u32 WIN CallNamedPipeW_(const u16 *name, void *in, u32 n_in, void *out, u32 n_out, u32 *got, u32 ms) { char *s = dup8(name); u32 r = call_pipe(s, in, n_in, out, n_out, got, ms); free(s); return r; }
static u32 WIN ImpersonateNamedPipeClient_(H h) { return fail(1368); } // nobody can be impersonated here, and saying so is the only safe answer

#define F(n) {#n, (void *)n##_, #n "_"}
const Export pipe_exports[] = {
  F(CreateNamedPipeA), F(CreateNamedPipeW), F(ConnectNamedPipe), F(DisconnectNamedPipe), F(WaitNamedPipeA), F(WaitNamedPipeW), F(PeekNamedPipe),
  F(SetNamedPipeHandleState), F(GetNamedPipeHandleStateW), F(GetNamedPipeInfo), F(GetNamedPipeClientProcessId), F(GetNamedPipeServerProcessId),
  F(TransactNamedPipe), F(CallNamedPipeA), F(CallNamedPipeW), F(ImpersonateNamedPipeClient), {NULL, NULL, NULL}};
