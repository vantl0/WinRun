// Windows objects that a program calls through tables of functions, and helpers like them: a stream over global memory,
// the task allocator, and lists of plain values (SAFEARRAY).
#include "engine.h"
#include <pthread.h>

#define NOT_DONE 0x80004001u
#define NO_INTERFACE 0x80004002u
#define NO_POINTER 0x80004003u
#define BAD_ARG 0x80070057u
#define NO_ROOM 0x8007000Eu
#define FULL 0x80030070u
#define BAD_SEEK 0x80030001u
#define BAD_INDEX 0x8002000Bu
#define LOCKED_LIST 0x8002000Du
#define STREAM_MAGIC 0x53747265u

static const u32 IID_UNKNOWN[4] = {0, 0, 0xC0, 0x46000000}, IID_STREAM[4] = {0x0C, 0, 0xC0, 0x46000000},
  IID_SEQUENTIAL[4] = {0x0C733A30, 0x11CE2A1C, 0xAA00E5AD, 0x3D774400}, IID_MALLOC[4] = {0x02, 0, 0xC0, 0x46000000};

static u64 table(u64 *made, const char *prefix, const char *names) { // made once, in memory that the program can see
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&lock);
  if (!*made) {
    void *t = need(mem_alloc(20 * 8, 1)); char *all = need(strdup(names)), *rest = all, *one, name[64];
    for (int k = 0; (one = strsep(&rest, " "));) { snprintf(name, sizeof name, "-%s%s", prefix, one); putp(t, k++, (u64)need(find_builtin(name))); }
    free(all); *made = (u64)t;
  }
  pthread_mutex_unlock(&lock); return *made;
}

// ---------- a stream in memory ----------
typedef struct { u64 table; u32 magic, refs, owns, grows; u8 *data; u64 size, at; } Stream;
static Stream *stream(void *p) { Stream *s = p; return s && s->magic == STREAM_MAGIC ? s : NULL; }
static Stream *new_stream(u8 *data, int owns, int grows) {
  static u64 made; Stream *s = need(mem_alloc(sizeof *s, 1)); putp(&s->table, 0, table(&made, "stm", "Query Add Release Read Write Seek SetSize CopyTo Commit Revert Lock Unlock Stat Clone"));
  s->magic = STREAM_MAGIC; s->refs = 1; s->owns = (u32)owns; s->grows = (u32)grows; s->data = data; return s;
}
static u32 room(Stream *s, u64 n) { // makes the stream n bytes long
  if (n > s->size) {
    if (n > mem_size(s->data)) { // shortcut: memory that the program still holds does not move, so it cannot grow
      if (!s->grows || n > 1u << 30) return FULL; u8 *d = mem_resize(s->data, n, 0); if (!d) return NO_ROOM; s->data = d;
    }
    memset(s->data + s->size, 0, n - s->size);
  }
  s->size = n; return 0;
}
static u32 WIN stm_Query_(Stream *s, const u8 *iid, void *out) {
  if (!out) return NO_POINTER;
  if (!memcmp(iid, IID_UNKNOWN, 16) || !memcmp(iid, IID_STREAM, 16) || !memcmp(iid, IID_SEQUENTIAL, 16)) { __atomic_add_fetch(&s->refs, 1, __ATOMIC_SEQ_CST); putp(out, 0, (u64)s); return 0; }
  putp(out, 0, 0); return NO_INTERFACE;
}
static u32 WIN stm_Add_(Stream *s) { return __atomic_add_fetch(&s->refs, 1, __ATOMIC_SEQ_CST); }
static u32 WIN stm_Release_(Stream *s) {
  u32 r = __atomic_sub_fetch(&s->refs, 1, __ATOMIC_SEQ_CST); if (!r) { if (s->owns) mem_free(s->data); s->magic = 0; mem_free(s); } return r;
}
static u32 WIN stm_Read_(Stream *s, void *out, u32 n, u32 *got) {
  u64 left = s->at < s->size ? s->size - s->at : 0, k = n < left ? n : left; if (k) memcpy(out, s->data + s->at, k); s->at += k; if (got) *got = (u32)k; return 0;
}
static u32 WIN stm_Write_(Stream *s, const void *from, u32 n, u32 *put) {
  if (put) *put = 0; if (!n) return 0; u64 end = s->at + n; if (end > s->size) { u32 e = room(s, end); if (e) return e; }
  memcpy(s->data + s->at, from, n); s->at = end; if (put) *put = n; return 0;
}
static u32 WIN stm_Seek_(Stream *s, i64 move, u32 from, u64 *now) {
  if (from > 2) return BAD_SEEK; i64 to = (i64)(from == 0 ? 0 : from == 1 ? s->at : s->size) + move; if (to < 0) return BAD_SEEK; s->at = (u64)to; if (now) *now = s->at; return 0;
}
static u32 WIN stm_SetSize_(Stream *s, i64 n) { return n < 0 ? BAD_ARG : room(s, (u64)n); }
static u32 WIN stm_CopyTo_(Stream *s, void *to, i64 n, u64 *read, u64 *written) {
  Stream *d = stream(to); if (!d || d == s) return NOT_DONE; // shortcut: only into another stream of ours
  u64 left = s->at < s->size ? s->size - s->at : 0, k = (u64)n < left ? (u64)n : left; u32 put = 0, e = k ? stm_Write_(d, s->data + s->at, (u32)k, &put) : 0;
  s->at += put; if (read) *read = put; if (written) *written = put; return e;
}
static u32 WIN stm_Commit_(Stream *s, u32 how) { return 0; } // memory needs no saving
static u32 WIN stm_Revert_(Stream *s) { return 0; }
static u32 WIN stm_Lock_(Stream *s, i64 from, i64 n, u32 kind) { return BAD_SEEK; }
static u32 WIN stm_Unlock_(Stream *s, i64 from, i64 n, u32 kind) { return BAD_SEEK; }
static u32 WIN stm_Stat_(Stream *s, u8 *out, u32 flag) { // STATSTG
  if (!out) return NO_POINTER; memset(out, 0, is32 ? 72 : 80); *(u32 *)(out + (is32 ? 4 : 8)) = 2; memcpy(out + (is32 ? 8 : 16), &s->size, 8); return 0;
}
static u32 WIN stm_Clone_(Stream *s, void *out) { if (out) putp(out, 0, 0); return NOT_DONE; }

static u32 WIN CreateStreamOnHGlobal_(u8 *memory, u32 release, void *out) {
  if (!out) return BAD_ARG; u8 *data = memory ? memory : need(mem_alloc(0, 0)); Stream *s = new_stream(data, release != 0, !memory || release);
  s->size = memory ? mem_size(memory) : 0; putp(out, 0, (u64)s); return 0;
}
static u32 WIN GetHGlobalFromStream_(void *p, void *out) { Stream *s = stream(p); if (!s || !out) return BAD_ARG; putp(out, 0, (u64)s->data); return 0; }
static void *WIN SHCreateMemStream_(const void *from, u32 n) {
  Stream *s = new_stream(need(mem_alloc(0, 0)), 1, 1); if (from && n) { if (room(s, n)) return NULL; memcpy(s->data, from, n); } return s;
}

// ---------- the task allocator (IMalloc) ----------
static u32 WIN mal_Query_(void *self, const u8 *iid, void *out) {
  if (!out) return NO_POINTER; int ok = !memcmp(iid, IID_UNKNOWN, 16) || !memcmp(iid, IID_MALLOC, 16); putp(out, 0, ok ? (u64)self : 0); return ok ? 0 : NO_INTERFACE;
}
static u32 WIN mal_Add_(void *self) { return 1; }
static u32 WIN mal_Release_(void *self) { return 1; }
static void *WIN mal_Alloc_(void *self, u64 n) { return mem_alloc(n, 0); }
static void *WIN mal_Realloc_(void *self, void *p, u64 n) { if (!p) return mem_alloc(n, 0); if (!n) { mem_free(p); return NULL; } return mem_resize(p, n, 0); }
static void WIN mal_Free_(void *self, void *p) { if (p) mem_free(p); }
static u64 WIN mal_GetSize_(void *self, void *p) { return p ? mem_size(p) : ~0ull; }
static i32 WIN mal_DidAlloc_(void *self, void *p) { return -1; }
static void WIN mal_Minimize_(void *self) {}
static u32 WIN CoGetMalloc_(u32 context, void *out) {
  static u64 made, one; if (context != 1 || !out) return BAD_ARG;
  if (!one) { void *a = need(mem_alloc(8, 1)); putp(a, 0, table(&made, "mal", "Query Add Release Alloc Realloc Free GetSize DidAlloc Minimize")); one = (u64)a; }
  putp(out, 0, one); return 0;
}

// ---------- SAFEARRAY, one dimension ----------
// shortcut: numbers only; text, objects and variants need their own rules for copying and freeing
static u32 element(u32 kind) {
  switch (kind) { case 16: case 17: return 1; case 2: case 11: case 18: return 2; case 3: case 4: case 10: case 19: case 22: case 23: return 4; case 5: case 6: case 7: case 20: case 21: return 8; default: return 0; }
}
static u8 *items(const u8 *a) { return (u8 *)getp(a + (is32 ? 12 : 16), 0); }
static u32 *bound(u8 *a) { return (u32 *)(a + (is32 ? 16 : 24)); } // how many, then the first number
static void *WIN SafeArrayCreateVector_(u32 kind, i32 low, u32 n) {
  u32 each = element(kind & 0xFFFF); if (!each || n > 1u << 24) return NULL;
  u8 *all = mem_alloc(16 + 32, 1), *data = mem_alloc((u64)n * each, 1); if (!all || !data) return NULL;
  u8 *a = all + 16; *(u16 *)(all + 12) = (u16)kind; *(u16 *)a = 1; *(u16 *)(a + 2) = 0x80; *(u32 *)(a + 4) = each; putp(a + (is32 ? 12 : 16), 0, (u64)data);
  bound(a)[0] = n; bound(a)[1] = (u32)low; return a;
}
static u8 *item(u8 *a, const i32 *at) { if (!a || !at) return NULL; i64 i = (i64)at[0] - (i32)bound(a)[1]; return i < 0 || i >= (i64)bound(a)[0] ? NULL : items(a) + i * *(u32 *)(a + 4); }
static u32 WIN SafeArrayPutElement_(u8 *a, const i32 *at, const void *v) { u8 *p = item(a, at); if (!p) return BAD_INDEX; memcpy(p, v, *(u32 *)(a + 4)); return 0; }
static u32 WIN SafeArrayGetElement_(u8 *a, const i32 *at, void *v) { u8 *p = item(a, at); if (!p) return BAD_INDEX; memcpy(v, p, *(u32 *)(a + 4)); return 0; }
static u32 WIN SafeArrayAccessData_(u8 *a, void *out) { if (!a || !out) return BAD_ARG; (*(u32 *)(a + 8))++; putp(out, 0, (u64)items(a)); return 0; }
static u32 WIN SafeArrayUnaccessData_(u8 *a) { if (!a || !*(u32 *)(a + 8)) return BAD_ARG; (*(u32 *)(a + 8))--; return 0; }
static u32 WIN SafeArrayGetLBound_(u8 *a, u32 dim, i32 *out) { if (!a || dim != 1) return BAD_INDEX; *out = (i32)bound(a)[1]; return 0; }
static u32 WIN SafeArrayGetUBound_(u8 *a, u32 dim, i32 *out) { if (!a || dim != 1) return BAD_INDEX; *out = (i32)(bound(a)[1] + bound(a)[0]) - 1; return 0; }
static u32 WIN SafeArrayGetDim_(u8 *a) { return a ? 1 : 0; }
static u32 WIN SafeArrayGetElemsize_(u8 *a) { return a ? *(u32 *)(a + 4) : 0; }
static u32 WIN SafeArrayDestroy_(u8 *a) { if (!a) return 0; if (*(u32 *)(a + 8)) return LOCKED_LIST; mem_free(items(a)); mem_free(a - 16); return 0; }

// ---------- QueryInterface from a list of places inside an object ----------
static u32 WIN QISearch_(u8 *object, const u8 *list, const u8 *iid, void *out) {
  if (!out) return NO_POINTER;
  for (const u8 *e = list; getp(e, 0); e += is32 ? 8 : 16) {
    if (memcmp((void *)getp(e, 0), iid, 16) && !(e == list && !memcmp(iid, IID_UNKNOWN, 16))) continue;
    u8 *p = object + *(u32 *)(e + (is32 ? 4 : 8)); CALL(getp((void *)getp(p, 0), 1), (u64)p); putp(out, 0, (u64)p); return 0;
  }
  putp(out, 0, 0); return NO_INTERFACE;
}

#define F(n) {#n, (void *)n##_, #n "_"}
#define M(p, n) {"-" #p #n, (void *)p##_##n##_, #p "_" #n "_"}
const Export com_exports[] = {F(CreateStreamOnHGlobal), F(GetHGlobalFromStream), F(SHCreateMemStream), F(CoGetMalloc), F(SafeArrayCreateVector), F(SafeArrayPutElement), F(SafeArrayGetElement),
  F(SafeArrayAccessData), F(SafeArrayUnaccessData), F(SafeArrayGetLBound), F(SafeArrayGetUBound), F(SafeArrayGetDim), F(SafeArrayGetElemsize), F(SafeArrayDestroy), F(QISearch),
  M(stm, Query), M(stm, Add), M(stm, Release), M(stm, Read), M(stm, Write), M(stm, Seek), M(stm, SetSize), M(stm, CopyTo), M(stm, Commit), M(stm, Revert), M(stm, Lock), M(stm, Unlock), M(stm, Stat), M(stm, Clone),
  M(mal, Query), M(mal, Add), M(mal, Release), M(mal, Alloc), M(mal, Realloc), M(mal, Free), M(mal, GetSize), M(mal, DidAlloc), M(mal, Minimize), {0}};
