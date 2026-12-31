// USER32: windows and their messages. Dialogs, menus and the smaller functions are in dialog.c, the controls in controls.c, the Mac side in mac.m.
#include "ui.h"

pthread_mutex_t ui = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
#define MAX_WINDOWS 30000
#define FIRST_WINDOW 0x10000u
static Window *table[MAX_WINDOWS], desktop_window = {.handle = FIRST_WINDOW, .style = 0x10000000, .wide = 1}; static u32 next_window = 1; static WinClass *classes;
Window *const desktop = &desktop_window; // its children are the windows that stand on the screen. Their own "parent" is NULL
int ui_keys[256]; static u16 letters[256]; // which keys are down, and the letter that each made in the last message that the program took

// ---------- where windows are ----------
Window *window(u64 h) { u32 i = ((u32)h - FIRST_WINDOW) / 2; if ((u32)h == FIRST_WINDOW) { desktop->r = mac_screen(0); return desktop; } Window *w = (u32)h > FIRST_WINDOW && !(h & 1) && i < MAX_WINDOWS ? table[i] : NULL; return w && !w->dead ? w : NULL; }
static Window *valid(u64 h) { Window *w = window(h); if (!w) last_error = 1400; return w; }
Window *top_of(Window *w) { while (w->parent) w = w->parent; return w; }
int visible(Window *w) { for (; w; w = w->parent) if (!(w->style & VISIBLE)) return 0; return 1; }
int is_child(Window *of, Window *w) { while (w && w != of) w = w->parent; return w != NULL; }
Window **siblings(Window *w) { return w->parent ? &w->parent->child : &desktop->child; }
Box edges(u32 style, u32 ex, int top) { // how much the border takes on each side. A title bar is drawn by the Mac, but Windows programs count with it
  int e; if (top) { int title = (style & 0xC00000) == 0xC00000; e = style & 0x40000 ? 8 : title || ex & 1 ? 3 : style & 0x800000 ? 1 : 0; return (Box){e, e + (title ? 23 : 0), e, e}; }
  e = (style & 0x800000 ? 1 : 0) + (ex & 0x200 ? 2 : 0) + (ex & 0x20000 ? 1 : 0); return (Box){e, e, e + (style & 0x200000 ? 17 : 0), e + (style & 0x100000 ? 17 : 0)};
}
static Box edges_of(Window *w) { return w == desktop ? (Box){0} : edges(w->style, w->ex, !w->parent); }
Box client(Window *w) { Box e = edges_of(w); int x = w->r.r - w->r.l - e.l - e.r, y = w->r.b - w->r.t - e.t - e.b; return (Box){0, 0, x > 0 ? x : 0, y > 0 ? y : 0}; }
Spot origin(Window *w) { Spot s = {0, 0}; for (; w->parent; w = w->parent) { Box e = edges_of(w); s.x += w->r.l + e.l; s.y += w->r.t + e.t; } return s; }
Spot on_screen(Window *w) { Spot s = origin(w); Window *t = top_of(w); Box e = edges_of(t); s.x += t->r.l + e.l; s.y += t->r.t + e.t; return s; } // of the client area
Box screen_box(Window *w) { if (!w->parent) return w->r; Spot s = on_screen(w->parent); return (Box){w->r.l + s.x, w->r.t + s.y, w->r.r + s.x, w->r.b + s.y}; }
static Box client_on_screen(Window *w) { Spot s = on_screen(w); Box c = client(w); return (Box){s.x, s.y, s.x + c.r, s.y + c.b}; }
static Window *at_point(Window *in, int x, int y, int skip_disabled) { // the deepest window at a place in the client area of "in"
  Box in_c = client(in); if (x < 0 || y < 0 || x >= in_c.r || y >= in_c.b) return in; // its border or scroll bar
  for (Window *k = in->child; k; k = k->next) {
    if (!(k->style & VISIBLE) || x < k->r.l || y < k->r.t || x >= k->r.r || y >= k->r.b || (skip_disabled && k->style & DISABLED) || k->ex & 0x20) continue;
    Box e = edges_of(k); Window *r = at_point(k, x - k->r.l - e.l, y - k->r.t - e.t, skip_disabled); if (r == k && k->cls && k->cls->pass_mouse && k->cls->pass_mouse(k)) continue; return r; // a label lets the mouse through, but not the windows in it
  }
  return in;
}
Window *window_at(Window *in, int x, int y) { return at_point(in, x, y, 1); }

// ---------- message queues ----------
typedef struct { u32 h, msg; u64 wp, lp; u32 time; Spot at; u16 letter; } Msg; // letter: that a key makes
typedef struct Sent { struct Sent *next; u32 h, msg; u64 wp, lp, r; int done, wide; Queue *from; } Sent; // a message that another thread waits for. from is NULL once it gave up
typedef struct Timer { struct Timer *next; u32 h, ms; u64 id, fn, due; } Timer;
struct Queue { Queue *next; u32 tid; Msg *ring; int count, room; Sent *sent, *now; Timer *timers; int quit; u32 code, focus, active, capture, caret, drawn; Box caret_at, drawn_at; int caret_hidden, caret_quiet; pthread_cond_t wake; Msg last; };
static Queue *queues; static Queue *front; // front: whose window gets the keys
enum { FROM_MAC_KEY = 1, MAC_MOVED = 0x10001, MAC_ACTIVE = 0x10002, MAC_RESTORED = 0x10003 }; // messages for ourselves are above 0xFFFF

static u32 now_ms(void) { return (u32)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); }
Queue *mine(void) {
  if (self->queue) return self->queue; Queue *q = need(calloc(1, sizeof *q)); q->tid = (u32)self->teb.tid; pthread_cond_init(&q->wake, NULL);
  LOCK(); q->next = queues; queues = q; UNLOCK(); return self->queue = q;
}
u32 queue_thread(Queue *q) { return q->tid; }
static void put(Queue *q, Msg m, int first) { // ui is held
  if (m.msg == WM_MOUSEMOVE && q->count && q->ring[q->count - 1].msg == WM_MOUSEMOVE && q->ring[q->count - 1].h == m.h) { q->ring[q->count - 1] = m; return; }
  if (q->count == 10000) return; if (q->count == q->room) { q->room = q->room ? q->room * 2 : 32; q->ring = need(realloc(q->ring, (size_t)q->room * sizeof *q->ring)); }
  if (first) { memmove(q->ring + 1, q->ring, (size_t)q->count * sizeof *q->ring); q->ring[0] = m; } else q->ring[q->count] = m; q->count++; pthread_cond_broadcast(&q->wake);
}
static void post_to(Queue *q, u32 h, u32 msg, u64 wp, u64 lp) { LOCK(); if (q) put(q, (Msg){h, msg, wp, lp, now_ms(), mac_mouse(), 0}, 0); UNLOCK(); }
void post(Window *w, u32 msg, u64 wp, u64 lp) { post_to(w->q, w->handle, msg, wp, lp); }

// Window procedures. Ours are called straight, those of the program through call_program(). "wide" says whether texts are UTF-16.
static struct { u64 at; Proc fn; } own[40]; static int own_count;
u64 own_proc(const char *name) { // the address that programs see
  int c; const Export *e = find_entry(name, &c); u64 at = (u64)find_builtin(name); if (!e || !at) die("internal: %s", name); for (int i = 0; i < own_count; i++) if (own[i].at == at) return at;
  if (own_count == 40) die("internal: too many window procedures"); own[own_count].at = at; own[own_count++].fn = (Proc)e->fn; return at;
}
static Proc ours(u64 proc) { for (int i = 0; i < own_count; i++) if (own[i].at == proc) return own[i].fn; return NULL; }
static int text_goes_in(u32 m) { return m == WM_SETTEXT || m == EM_REPLACESEL || m == LB_ADDSTRING || m == LB_INSERTSTRING || m == LB_SELECTSTRING || m == LB_FINDSTRING || m == LB_FINDSTRINGEXACT || m == CB_ADDSTRING || m == CB_INSERTSTRING || m == CB_FINDSTRING || m == CB_SELECTSTRING || m == CB_FINDSTRINGEXACT; }
u64 call_proc(Window *w, u64 proc, u32 msg, u64 wp, u64 lp, int from, int to) {
  if (from != to && lp && text_goes_in(msg)) { void *t; if (to) t = give16((char *)lp); else { char *a = dup8((u16 *)lp); t = give8(a); free(a); } u64 r = call_proc(w, proc, msg, wp, (u64)t, to, to); mem_free(t); return r; }
  if (from != to && lp && (msg == WM_GETTEXT || msg == LB_GETTEXT || msg == CB_GETLBTEXT)) {
    u32 cap = msg == WM_GETTEXT ? (u32)wp : 0xFFFF; void *t = need(mem_alloc(cap * 4ull + 4, 1)); u64 r = call_proc(w, proc, msg, wp, (u64)t, to, to); if ((i64)(i32)r < 0 || !cap) { mem_free(t); return r; }
    if (from) { u16 *u = dup16(t); size_t n = wlen(u); if (msg == WM_GETTEXT && n >= cap) n = cap - 1; memcpy((void *)lp, u, n * 2); ((u16 *)lp)[n] = 0; free(u); r = n; } else { char *a = dup8(t); size_t n = strlen(a); if (msg == WM_GETTEXT && n >= cap) n = cap - 1; memcpy((void *)lp, a, n); ((char *)lp)[n] = 0; free(a); r = n; }
    mem_free(t); return r;
  }
  Proc f = ours(proc); u64 r = f ? f((H)(u64)w->handle, msg, wp, lp) : CALL(proc, w->handle, msg, wp, lp); return is32 ? (u64)(i64)(i32)r : r;
}
static void run_sent(Queue *q) { // ui is held once, and released while the program works
  while (q->sent) {
    Sent *s = q->sent, *before = q->now; q->sent = s->next; q->now = s; UNLOCK(); Window *w = window(s->h); u64 r = w ? call_proc(w, w->proc, s->msg, s->wp, s->lp, s->wide, w->wide) : 0; LOCK(); q->now = before;
    if (!s->from) free(s); else if (!s->done) { s->r = r; s->done = 1; pthread_cond_broadcast(&s->from->wake); }
  }
}
static int wait_on(Queue *q, u64 until) { // ui is held once. until: in milliseconds, 0 is forever. Gives 0 when the time is over
  if (!until) { pthread_cond_wait(&q->wake, &ui); return 1; } i64 left = (i64)(until - clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); if (left <= 0) return 0;
  struct timespec t = {left / 1000, left % 1000 * 1000000}; return pthread_cond_timedwait_relative_np(&q->wake, &ui, &t) != ETIMEDOUT;
}
static u64 send_wait(Window *w, u32 msg, u64 wp, u64 lp, int wide, u32 ms, int *late) {
  Queue *me = mine(), *q = w->q; if (!q || q == me) return call_proc(w, w->proc, msg, wp, lp, wide, w->wide);
  Sent *s = need(calloc(1, sizeof *s)); *s = (Sent){.h = w->handle, .msg = msg, .wp = wp, .lp = lp, .wide = wide, .from = me}; u64 r = 0, until = ms ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000 + ms : 0;
  LOCK(); Sent **p = &q->sent; while (*p) p = &(*p)->next; *p = s; pthread_cond_broadcast(&q->wake);
  while (!s->done) { if (me->sent) run_sent(me); else if (!wait_on(me, until) && !s->done) { s->from = NULL; if (late) *late = 1; UNLOCK(); return 0; } }
  r = s->r; free(s); UNLOCK(); return r;
}
u64 tell(Window *w, u32 msg, u64 wp, u64 lp) { return send_wait(w, msg, wp, lp, 1, 0, NULL); }
u64 send_to(u32 h, u32 msg, u64 wp, u64 lp) { Window *w = window(h); return w ? tell(w, msg, wp, lp) : 0; }
static u32 WIN ReplyMessage_(u64 r) { Queue *q = mine(); LOCK(); Sent *s = q->now; u32 any = s && s->from && !s->done; if (any) { s->r = r; s->done = 1; pthread_cond_broadcast(&s->from->wake); s->from = NULL; } UNLOCK(); return any; }
static u32 WIN InSendMessage_(void) { return mine()->now != NULL; }

void windows_done(void) { // a thread ends
  Queue *q = self->queue; if (!q) return; for (int i = 1; i < MAX_WINDOWS; i++) { Window *w = table[i]; if (w && !w->dead && w->q == q) destroy(w); }
  LOCK(); for (Queue **p = &queues; *p; p = &(*p)->next) if (*p == q) { *p = q->next; break; } if (front == q) front = NULL;
  for (Sent *s = q->sent, *n; s; s = n) { n = s->next; if (s->from) { s->done = 1; pthread_cond_broadcast(&s->from->wake); } else free(s); }
  for (Timer *t = q->timers, *n; t; t = n) { n = t->next; free(t); } free(q->ring); self->queue = NULL; UNLOCK(); // shortcut: the queue itself stays, because another thread may still look at it
}

// ---------- repainting ----------
static Box both(Box a, Box b) { return (Box){a.l > b.l ? a.l : b.l, a.t > b.t ? a.t : b.t, a.r < b.r ? a.r : b.r, a.b < b.b ? a.b : b.b}; }
static int empty(Box b) { return b.r <= b.l || b.b <= b.t; }
void invalidate(Window *w, const Box *b, int erase) {
  if (w == desktop) return; LOCK(); Box c = client(w), d = b ? both(*b, c) : c; if (!visible(w) || w->no_redraw) { UNLOCK(); return; } if (erase) w->border = 1;
  if (!empty(d)) {
    if (w->is_dirty) d = (Box){d.l < w->dirty.l ? d.l : w->dirty.l, d.t < w->dirty.t ? d.t : w->dirty.t, d.r > w->dirty.r ? d.r : w->dirty.r, d.b > w->dirty.b ? d.b : w->dirty.b}; w->dirty = d; w->is_dirty = 1; if (erase) w->erase = 1;
    if (!(w->style & 0x02000000)) for (Window *k = w->child; k; k = k->next) if (k->style & VISIBLE) { Box e = edges_of(k), o = {d.l - k->r.l - e.l, d.t - k->r.t - e.t, d.r - k->r.l - e.l, d.b - k->r.t - e.t}, all = {-e.l, -e.t, k->r.r - k->r.l, k->r.b - k->r.t}; if (!empty(both(o, all))) invalidate(k, &o, 1); }
    if (w->q) pthread_cond_broadcast(&w->q->wake);
  } else if (erase && w->parent && w->q) { w->is_dirty = 1; w->dirty = (Box){0, 0, 0, 0}; }
  UNLOCK();
}
static void invalidate_all(Window *w) { LOCK(); if (w->style & VISIBLE) { invalidate(w, NULL, 1); for (Window *k = w->child; k; k = k->next) invalidate_all(k); } UNLOCK(); } // also the children of a window with WS_CLIPCHILDREN
static Window *dirty_window(Window *w, Queue *q) { // the first one made comes first. Programs count on it: a later control covers an earlier one, unless that one has WS_CLIPSIBLINGS
  if (w != desktop) { if (!(w->style & VISIBLE)) return NULL; if (w->is_dirty && w->q == q) return w; }
  for (Window *c = w->child; c; c = c->next) { Window *r = dirty_window(c, q); if (r) return r; } return NULL;
}
static void draw_border(Window *w) {
  if (w->scroll) scroll_draw(w);
  if (!w->parent || !(w->style & 0x800000 || w->ex & 0x20200)) { w->border = 0; return; } w->border = 0; H dc = new_dc(w->parent, NULL, 1); Box b = w->r; frame(dc, &b, w->ex & 0x200 ? 0x7A7A7A : w->ex & 0x20000 ? 0xA0A0A0 : 0x646464);
  if (w->ex & 0x200) { b = (Box){b.l + 1, b.t + 1, b.r - 1, b.b - 1}; u32 c = 0xFFFFFF; frame(dc, &b, w->style & DISABLED ? sys_color(15) : c); } DeleteDC_(dc);
}
static const char PAINT[] = "piiiii"; // PAINTSTRUCT: DC, erase, box
H WIN BeginPaint_(H h, void *ps) {
  Window *w = valid((u64)h); if (!w) return NULL; LOCK(); Box d = w->is_dirty ? w->dirty : (Box){0}; int erase = w->erase; w->is_dirty = w->erase = 0; if (w->border) draw_border(w); H dc = new_dc(w, &d, 0); UNLOCK();
  if (w->font) SelectObject_(dc, (H)(u64)w->font); if (erase) erase = !tell(w, WM_ERASEBKGND, (u64)dc, 0);
  memset(ps, 0, is32 ? 64 : 72); set(ps, PAINT, 0, (u64)dc); set(ps, PAINT, 1, (u64)erase); memcpy((u8 *)ps + place_of(PAINT, 2), &d, 16); return dc;
}
// The text cursor. shortcut: it does not blink. One with its own bitmap stays away, because those programs draw it themselves.
void flip_caret(Window *t) { // turns the colors around where it stands. Twice, and it is gone again
  Queue *q = t->q; Window *w = q ? window(q->caret) : NULL; if (!w || q->caret_hidden || q->caret_quiet || top_of(w) != t || !visible(w) || !t->s) return; Spot o = origin(w); Box b = both(q->caret_at, client(w)); b = both((Box){b.l + o.x, b.t + o.y, b.r + o.x, b.b + o.y}, (Box){0, 0, t->s->w, t->s->h});
  for (int y = b.t; y < b.b; y++) for (int x = b.l; x < b.r; x++) t->s->px[y * t->s->w + x] ^= 0xFFFFFF;
}
static void caret_moved(void) { Window *w = window(mine()->caret); if (w) top_of(w)->changed = 1; }
static u32 WIN CreateCaret_(H h, u64 bmp, i32 cx, i32 cy) { Queue *q = mine(); if (!valid((u64)h)) return 0; caret_moved(); q->caret = (u32)(u64)h; q->caret_at = (Box){0, 0, cx > 0 ? cx : 1, cy > 0 ? cy : 1}; q->caret_hidden = 1; q->caret_quiet = bmp > 1; return 1; }
static u32 WIN DestroyCaret_(void) { caret_moved(); mine()->caret = 0; return 1; } static u32 WIN ShowCaret_(H h) { Queue *q = mine(); if (!q->caret) return fail(5); if (q->caret_hidden) q->caret_hidden--; caret_moved(); return 1; } static u32 WIN HideCaret_(H h) { Queue *q = mine(); if (!q->caret) return fail(5); q->caret_hidden++; caret_moved(); return 1; }
static u32 WIN SetCaretPos_(i32 x, i32 y) { Box *b = &mine()->caret_at; *b = (Box){x, y, x + b->r - b->l, y + b->b - b->t}; caret_moved(); return 1; } static u32 WIN GetCaretPos_(Spot *p) { *p = (Spot){mine()->caret_at.l, mine()->caret_at.t}; return 1; } static u32 WIN GetCaretBlinkTime_(void) { return 530; }
static u64 last_flush;
// See-through children have pixels of their own, as many as the top window, and these come over the others when a picture goes to the Mac.
int see_through(Window *w) { return w->parent && w->clear && w->ex & 0x80000; }
Surface *surface_of(Window *w) { // where a window draws
  Window *t = top_of(w), *k = w; while (k && k != t && !see_through(k)) k = k->parent; if (!k || k == t || !t->s) return t->s; if (!k->s || k->s->w != t->s->w || k->s->h != t->s->h) { surface_free(k->s); k->s = surface(t->s->w, t->s->h); } return k->s;
}
static void lay(Window *w, Box seen, u32 **px, const Surface *s) { // shortcut: a see-through child also covers the siblings in front of it
  Spot o = origin(w); Box c = client(w); seen = both(seen, (Box){o.x, o.y, o.x + c.r, o.y + c.b}); if (empty(seen)) return; for (Window *k = w->child; k; k = k->next) {
    if (!(k->style & VISIBLE)) continue; if (!see_through(k)) { lay(k, seen, px, s); continue; } if (!k->s || k->s->w != s->w || k->s->h != s->h) continue; if (!*px) { *px = need(malloc((size_t)s->w * (size_t)s->h * 4)); memcpy(*px, s->px, (size_t)s->w * (size_t)s->h * 4); }
    Box b = both(both(seen, (Box){o.x + k->r.l, o.y + k->r.t, o.x + k->r.r, o.y + k->r.b}), (Box){0, 0, s->w, s->h}); u32 a = 255 - (u32)k->clear, z = (u32)k->clear;
    for (int y = b.t; y < b.b; y++) for (int x = b.l; x < b.r; x++) { u32 *d = &(*px)[y * s->w + x], f = k->s->px[y * s->w + x], r = 0; for (int i = 0; i < 24; i += 8) r |= ((f >> i & 255) * a + (*d >> i & 255) * z + 127) / 255 << i; *d = 0xFF000000 | r; }
  }
}
u32 *with_layers(Window *top) { u32 *px = NULL; if (top->s) lay(top, (Box){0, 0, top->s->w, top->s->h}, &px, top->s); return px; } // NULL: there are none
void flush_windows(void) { LOCK(); for (Window *w = desktop->child; w; w = w->next) if (w->changed && w->mac && w->s && w->style & VISIBLE) { w->changed = 0; flip_caret(w); u32 *px = with_layers(w); mac_picture(w->mac, px ? px : w->s->px, w->s->w, w->s->h); free(px); flip_caret(w); } last_flush = now_ms(); UNLOCK(); }
static void flush_sometimes(void) { if (now_ms() - last_flush > 100) flush_windows(); } // for programs that draw for a long time without asking for messages
u32 WIN EndPaint_(H h, const void *ps) { DeleteDC_((H)get(ps, PAINT, 0)); flush_sometimes(); return 1; }
H WIN GetDC_(H h) { if (!h) return CreateCompatibleDC_(NULL); Window *w = valid((u64)h); return !w ? NULL : w == desktop ? CreateCompatibleDC_(NULL) : new_dc(w, NULL, 0); }
static H WIN GetWindowDC_(H h) { return GetDC_(h); } static H WIN GetDCEx_(H h, H rgn, u32 fl) { return GetDC_(h); }
u32 WIN ReleaseDC_(H h, H dc) { u32 r = DeleteDC_(dc); flush_sometimes(); return r; }
static u32 WIN InvalidateRect_(H h, const Box *b, u32 erase) { if (!h) { LOCK(); for (Window *w = desktop->child; w; w = w->next) invalidate(w, NULL, 1); UNLOCK(); return 1; } Window *w = valid((u64)h); if (!w) return 0; invalidate(w, b, (int)erase); return 1; }
static u32 WIN InvalidateRgn_(H h, H rgn, u32 erase) { return InvalidateRect_(h, NULL, erase); }
static u32 WIN ValidateRect_(H h, const Box *b) { Window *w = valid((u64)h); if (!w) return 0; LOCK(); if (!b || empty(both(w->dirty, *b)) == 0) w->is_dirty = w->erase = 0; UNLOCK(); return 1; }
static u32 WIN GetUpdateRect_(H h, Box *b, u32 erase) { Window *w = valid((u64)h); if (!w) return 0; if (b) *b = w->is_dirty ? w->dirty : (Box){0}; return (u32)w->is_dirty; }
static u32 WIN GetUpdateRgn_(H h, H rgn, u32 erase) { Window *w = valid((u64)h); if (!w) return 0; region_box(rgn, w->is_dirty ? w->dirty : (Box){0}); return w->is_dirty ? 2 : 1; }
static void update(Window *w) { // 2: still what it was before, so the program did not paint. What became invalid while it painted counts
  for (int i = 0; i < 1000; i++) { LOCK(); Window *d = visible(w) ? dirty_window(w, w->q) : NULL; if (d) d->is_dirty = 2; UNLOCK(); if (!d) break; tell(d, WM_PAINT, 0, 0); LOCK(); if (d->is_dirty == 2) d->is_dirty = d->erase = 0; UNLOCK(); } flush_sometimes(); }
static u32 WIN UpdateWindow_(H h) { Window *w = valid((u64)h); if (w && w->is_dirty) update(w); return w != NULL; }
static u32 WIN RedrawWindow_(H h, const Box *b, H rgn, u32 fl) { Window *w = h ? valid((u64)h) : NULL; if (!w) return !h; if (fl & 1) { if (fl & 0x80 && !b) invalidate_all(w); else invalidate(w, b, (fl & 4) != 0); } if (fl & 8) ValidateRect_(h, b); if (fl & 0x100) update(w); return 1; }
static u32 WIN LockWindowUpdate_(H h) { return 1; }

// ---------- getting messages ----------
const char MSG[] = "pippiii"; // window, message, two values, time, x, y
static int wanted(const Msg *m, u32 h, u32 lo, u32 hi) {
  if (m->msg > 0xFFFF) return 1; if (h == ~0u) { if (m->h) return 0; } else if (h && m->h != h) { Window *a = window(h), *b = window(m->h); if (!a || !b || !is_child(a, b)) return 0; }
  return (!lo && !hi) || (m->msg >= lo && m->msg <= hi);
}
static void moved(Window *w, Box c) { // by the person: c is the new client area on the screen
  Box e = edges_of(w); Box r = {c.l - e.l, c.t - e.t, c.r + e.r, c.b + e.b}; int size = r.r - r.l != w->r.r - w->r.l || r.b - r.t != w->r.b - w->r.t, place = r.l != w->r.l || r.t != w->r.t; if (!size && !place) return;
  LOCK(); w->r = r; UNLOCK(); if (size) { w->told = (Spot){c.r - c.l, c.b - c.t}; fit_surface(w); invalidate_all(w); } if (place) tell(w, WM_MOVE, 0, (u16)c.l | (u32)c.t << 16); if (size) tell(w, WM_SIZE, 0, (u16)(c.r - c.l) | (u32)(c.b - c.t) << 16);
}
static int before_mouse(Msg *m) { // what happens before a program sees a mouse message. Gives 0 when it must not
  Window *w = window(m->h); if (!w || m->msg < WM_MOUSEMOVE || m->msg > 0x20E) return 1; Window *t = top_of(w);
  if (t->style & DISABLED) { if (m->msg == WM_LBUTTONDOWN) { mac_beep(); for (Window *o = desktop->child; o; o = o->next) if (o->owner == t && o->style & VISIBLE) activate(o); } return 0; } // a dialog in front of it waits
  if (m->msg == WM_LBUTTONDOWN || m->msg == 0x204) { u64 a = tell(w, WM_MOUSEACTIVATE, t->handle, 1 | m->msg << 16); if (t->dead) return 0; if (a != 3 && a != 4 && t != window(mine()->active) && !(t->ex & 0x08000000)) { activate(t); if (t->mac && !t->dead && (t->style & 0xC00000) != 0xC00000) mac_show(t->mac, 1, 1); } if (a == 2 || a == 4 || w->dead) return 0; } // 2 and 4: the click only makes it active, or does nothing
  hint_mouse(w, m->msg, (i16)m->lp, (i16)(m->lp >> 16)); if (w->dead) return 0;
  if (w->scroll && m->msg <= WM_LBUTTONDBLCLK && scroll_mouse(w, m->msg, (i16)m->lp, (i16)(m->lp >> 16))) return 0;
  if (!mine()->capture) tell(w, WM_SETCURSOR, w->handle, 1 | m->msg << 16); return !w->dead;
}
static int pick(Msg *out, u32 h, u32 lo, u32 hi, int remove, int wait) { // 1: a message, 0: none
  Queue *q = mine(); LOCK();
  for (;;) {
    if (q->sent) { run_sent(q); continue; }
    int i = 0; while (i < q->count && !wanted(&q->ring[i], h, lo, hi)) i++;
    if (i < q->count) {
      Msg m = q->ring[i]; int inside = m.msg > 0xFFFF, mouse = m.msg >= WM_MOUSEMOVE && m.msg <= 0x20E; if (remove || inside || mouse) { memmove(q->ring + i, q->ring + i + 1, (size_t)(q->count - i - 1) * sizeof m); q->count--; }
      if (inside) { Window *w = window(m.h); UNLOCK(); if (w && m.msg == MAC_MOVED) moved(w, (Box){(i16)m.wp, (i16)(m.wp >> 16), (i16)(m.wp >> 32), (i16)(m.wp >> 48)}); else if (w && m.msg == MAC_RESTORED) minimize(w, 0); else if (w && m.msg == MAC_ACTIVE) { if (m.wp) { raise_owned(w); activate(w); } else if (q->active == w->handle) activate(NULL); } LOCK(); continue; }
      if ((m.msg == WM_KEYDOWN || m.msg == WM_SYSKEYDOWN) && (m.h == FROM_MAC_KEY || m.letter)) letters[m.wp & 255] = m.letter;
      if (m.h == FROM_MAC_KEY) { m.h = q->focus ? q->focus : q->active; if (!remove) q->ring[i] = m; if (!m.h) { if (!remove) { memmove(q->ring + i, q->ring + i + 1, (size_t)(q->count - i - 1) * sizeof m); q->count--; } continue; } }
      if (mouse && m.time != 0) { UNLOCK(); int good = before_mouse(&m); LOCK(); if (!good) continue; if (!remove) { u32 t = m.time; m.time = 0; put(q, m, 1); q->ring[0].time = 0; m.time = t; } } // time 0: it was looked at before
      if (mouse && !m.time) m.time = now_ms(); q->last = m; *out = m; UNLOCK(); return 1;
    }
    if (q->quit && (h == 0 || h == ~0u)) { if (remove) q->quit = 0; *out = (Msg){0, WM_QUIT, q->code, 0, now_ms(), mac_mouse(), 0}; UNLOCK(); return 1; }
    Msg m = {0, WM_PAINT, 0, 0, now_ms(), mac_mouse(), 0}; Window *d = dirty_window(desktop, q); if (d) { m.h = d->handle; if (wanted(&m, h, lo, hi)) { *out = m; UNLOCK(); return 1; } }
    u64 now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000, until = 0; m.msg = WM_TIMER;
    for (Timer *t = q->timers; t; t = t->next) { m.h = t->h; if (!wanted(&m, h, lo, hi)) continue; if (t->due <= now) { m.wp = t->id; m.lp = t->fn; if (remove) t->due = now + t->ms; *out = m; UNLOCK(); return 1; } if (!until || t->due < until) until = t->due; }
    flush_windows(); show_menu_bar(); if (!wait) { UNLOCK(); return 0; } wait_on(q, until);
  }
}
static void give(void *p, const Msg *m) { u64 v[] = {m->h, m->msg, m->wp, m->lp, m->time, (u32)m->at.x, (u32)m->at.y}; for (int i = 0; i < 7; i++) set(p, MSG, i, v[i]); }
u32 WIN GetMessageW_(void *p, H h, u32 lo, u32 hi) { Msg m; if (h && h != INVALID && !valid((u64)h)) return ~0u; pick(&m, (u32)(u64)h, lo, hi, 1, 1); give(p, &m); return m.msg != WM_QUIT; }
static u32 WIN PeekMessageW_(void *p, H h, u32 lo, u32 hi, u32 how) { Msg m; if (!pick(&m, (u32)(u64)h, lo, hi, how & 1, 0)) return 0; give(p, &m); return 1; }
static u32 WIN WaitMessage_(void) { Msg m; pick(&m, 0, 0, 0, 0, 1); return 1; }
static u32 WIN GetQueueStatus_(u32 what) { Msg m; return pick(&m, 0, 0, 0, 0, 0) ? 0xFFFF00FF & (what | what << 16) : 0; }
static u32 WIN MsgWaitForMultipleObjectsEx_(u32 n, const void *list, u32 ms, u32 what, u32 how) { // shortcut: looks at both every 10 ms, because handles and messages have different locks
  int c; u32 WIN (*wait)(u32, const void *, u32, u32) = (u32 WIN (*)(u32, const void *, u32, u32))find_entry("WaitForMultipleObjects", &c)->fn; u64 start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000;
  for (;;) { Msg m; if (pick(&m, 0, 0, 0, 0, 0)) return n; u64 gone = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000 - start; if (ms != ~0u && gone > ms) return 258; if (!n) { usleep(10000); continue; } u32 r = wait(n, list, how & 1, 10); if (r != 258) return r; }
}
static u32 WIN MsgWaitForMultipleObjects_(u32 n, const void *list, u32 all, u32 ms, u32 what) { return MsgWaitForMultipleObjectsEx_(n, list, ms, what, all ? 1 : 0); }
u32 WIN TranslateMessage_(const void *p) { u32 msg = (u32)get(p, MSG, 1), key = (u32)get(p, MSG, 2) & 255; if ((msg != WM_KEYDOWN && msg != 0x104) || !letters[key]) return 0; Queue *q = mine(); LOCK(); put(q, (Msg){(u32)get(p, MSG, 0), msg == WM_KEYDOWN ? WM_CHAR : 0x106, letters[key], get(p, MSG, 3), now_ms(), mac_mouse(), 0}, 1); UNLOCK(); return 1; }
u64 WIN DispatchMessageW_(const void *p) {
  u32 msg = (u32)get(p, MSG, 1); u64 wp = get(p, MSG, 2), lp = get(p, MSG, 3), h = get(p, MSG, 0); if (msg == WM_TIMER && lp) return CALL(lp, h, msg, wp, now_ms()); Window *w = window(h); if (!w) return 0;
  u64 r = call_proc(w, w->proc, msg, wp, lp, w->wide, w->wide); if (msg == WM_PAINT && !w->dead && w->is_dirty && empty(w->dirty)) w->is_dirty = 0; return r;
}
static u32 WIN PostMessageW_(H h, u32 msg, u64 wp, u64 lp) {
  if (!h) { post_to(mine(), 0, msg, wp, lp); return 1; } if ((u32)(u64)h == 0xFFFF) { LOCK(); for (Window *w = desktop->child; w; w = w->next) post(w, msg, wp, lp); UNLOCK(); return 1; } Window *w = valid((u64)h); if (!w) return 0; post(w, msg, wp, lp); return 1;
}
static u32 WIN PostThreadMessageW_(u32 tid, u32 msg, u64 wp, u64 lp) { LOCK(); Queue *q = queues; while (q && q->tid != tid) q = q->next; if (q) post_to(q, 0, msg, wp, lp); UNLOCK(); return q ? 1 : fail(1444); }
void WIN PostQuitMessage_(u32 code) { Queue *q = mine(); LOCK(); q->quit = 1; q->code = code; pthread_cond_broadcast(&q->wake); UNLOCK(); }
static u64 send_from(H h, u32 msg, u64 wp, u64 lp, int wide, u32 ms, int *late) {
  if ((u32)(u64)h == 0xFFFF) { u32 v[256]; int n = 0; LOCK(); for (Window *w = desktop->child; w && n < 256; w = w->next) v[n++] = w->handle; UNLOCK(); for (int i = 0; i < n; i++) { Window *w = window(v[i]); if (w) send_wait(w, msg, wp, lp, wide, ms, NULL); } return 1; }
  Window *w = valid((u64)h); return w ? send_wait(w, msg, wp, lp, wide, ms, late) : 0;
}
static u64 WIN SendMessageW_(H h, u32 msg, u64 wp, u64 lp) { return send_from(h, msg, wp, lp, 1, 0, NULL); } static u64 WIN SendMessageA_(H h, u32 msg, u64 wp, u64 lp) { return send_from(h, msg, wp, lp, 0, 0, NULL); }
static u64 timed(H h, u32 msg, u64 wp, u64 lp, u32 ms, void *out, int wide) { int late = 0; u64 r = send_from(h, msg, wp, lp, wide, ms ? ms : 1, &late); if (late) return fail(1460); if (out) putp(out, 0, r); return h == (H)0xFFFF || window((u64)h) ? 1 : 0; }
static u64 WIN SendMessageTimeoutW_(H h, u32 msg, u64 wp, u64 lp, u32 fl, u32 ms, void *out) { return timed(h, msg, wp, lp, ms, out, 1); } static u64 WIN SendMessageTimeoutA_(H h, u32 msg, u64 wp, u64 lp, u32 fl, u32 ms, void *out) { return timed(h, msg, wp, lp, ms, out, 0); }
static u32 WIN SendNotifyMessageW_(H h, u32 msg, u64 wp, u64 lp) { Window *w = valid((u64)h); if (!w) return 0; if (w->q == mine()) tell(w, msg, wp, lp); else post(w, msg, wp, lp); return 1; }
u64 WIN CallWindowProcW_(u64 proc, H h, u32 msg, u64 wp, u64 lp) { Window *w = window((u64)h); return w ? call_proc(w, proc, msg, wp, lp, 1, 1) : 0; }
static u64 WIN CallWindowProcA_(u64 proc, H h, u32 msg, u64 wp, u64 lp) { Window *w = window((u64)h); return w ? call_proc(w, proc, msg, wp, lp, 0, ours(proc) != NULL) : 0; }
static u32 WIN GetMessagePos_(void) { Msg *m = &mine()->last; return (u16)m->at.x | (u32)m->at.y << 16; } static u32 WIN GetMessageTime_(void) { return mine()->last.time; } static u64 WIN GetMessageExtraInfo_(void) { return 0; }
u64 WIN SetTimer_(H h, u64 id, u32 ms, void *fn) {
  Queue *q = h && window((u64)h) ? window((u64)h)->q : mine(); static u64 spare = 0x7000; LOCK(); if (!h && !id) id = ++spare; Timer *t = q->timers; while (t && (t->h != (u32)(u64)h || t->id != id)) t = t->next; if (!t) { t = need(calloc(1, sizeof *t)); Timer **p = &q->timers; while (*p) p = &(*p)->next; *p = t; } // at the end, so that each gets a turn
  t->h = (u32)(u64)h; t->id = id; t->ms = ms < 10 ? 10 : ms > 0x7FFFFFFF ? 0x7FFFFFFF : ms; t->fn = (u64)fn; t->due = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000 + t->ms; pthread_cond_broadcast(&q->wake); UNLOCK(); return id ? id : 1;
}
u32 WIN KillTimer_(H h, u64 id) { Window *w = window((u64)h); Queue *q = w ? w->q : mine(); u32 r = 0; LOCK(); for (Timer **p = &q->timers; *p; p = &(*p)->next) if ((*p)->h == (u32)(u64)h && (*p)->id == id) { Timer *t = *p; *p = t->next; free(t); r = 1; break; } UNLOCK(); return r; }

// ---------- what the Mac reports ----------
static u32 mouse_over; static void mouse_goes(u32 to) { Window *o = mouse_over != to ? window(mouse_over) : NULL; if (o && o->track) { o->track = 0; post(o, 0x2A3, 0, 0); } mouse_over = to; } // ui is held
void ui_mouse_gone(void) { LOCK(); mouse_goes(0); UNLOCK(); } void ui_post(u32 h, u32 msg, u64 wp, u64 lp) { LOCK(); Window *w = window(h); if (w) post(w, msg, wp, lp); UNLOCK(); } void ui_command(u32 h, u32 id) { LOCK(); Window *w = window(h); if (w && !(w->style & DISABLED)) post(w, WM_COMMAND, id, 0); UNLOCK(); }
static u32 WIN TrackMouseEvent_(const void *p) { u32 fl = (u32)get(p, "iipi", 1); Window *w = valid(get(p, "iipi", 2)); if (!w) return 0; if (fl & 2) w->track = !(fl & 0x80000000); return 1; } // shortcut: only the mouse that leaves
H WIN WindowFromPoint_(i64 p) { i32 x = (i32)p, y = (i32)(p >> 32); Window *r = NULL; LOCK(); for (Window *k = desktop->child; k && !r; k = k->next) if (k->style & VISIBLE && !(k->ex & 0x20) && x >= k->r.l && y >= k->r.t && x < k->r.r && y < k->r.b) { Spot s = on_screen(k); r = at_point(k, x - s.x, y - s.y, 1); } UNLOCK(); return r ? (H)(u64)r->handle : NULL; }
void ui_mouse(u32 h, u32 msg, int x, int y, int wheel) { // x, y: in the client area of a window on the screen
  LOCK(); Window *t = window(h); if (!t || !t->q) { UNLOCK(); return; } Window *w = window(t->q->capture); if (!w) w = at_point(t, x, y, 1); mouse_goes(w->handle); Spot a = on_screen(t), b = on_screen(w); x += a.x; y += a.y; static u64 last; static u32 last_h; static Spot last_at;
  int wide_click = w->cls && w->cls->style & 8; if (msg == WM_LBUTTONDOWN) { u64 n = now_ms(); if (wide_click && last_h == w->handle && n - last < 400 && abs(x - last_at.x) < 4 && abs(y - last_at.y) < 4) { msg = WM_LBUTTONDBLCLK; last_h = 0; } else { last = n; last_h = w->handle; last_at = (Spot){x, y}; } }
  if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) ui_keys[1] = 1; if (msg == WM_LBUTTONUP) ui_keys[1] = 0; u32 keys = (ui_keys[1] ? 1 : 0) | (ui_keys[16] ? 4 : 0) | (ui_keys[17] ? 8 : 0); if (msg == WM_MOUSEWHEEL && t->q->focus && window(t->q->focus)) { if (w == t) w = window(t->q->focus); }
  Msg m = {w->handle, msg, keys | (u32)wheel << 16, msg == WM_MOUSEWHEEL ? (u16)x | (u32)y << 16 : (u16)(x - b.x) | (u32)(y - b.y) << 16, now_ms() | 1, {x, y}, 0}; put(t->q, m, 0); UNLOCK();
}
void ui_key(u32 h, int down, u32 key, u16 letter) { LOCK(); Window *t = window(h); key &= 255; int alt = ui_keys[18] && !ui_keys[17]; if (t && t->q) { int again = ui_keys[key]; ui_keys[key] = down; put(t->q, (Msg){FROM_MAC_KEY, (alt ? 0x104 : WM_KEYDOWN) + !down, key, 1 | (alt ? 1u << 29 : 0) | (again ? 1u << 30 : 0) | (down ? 0 : 1u << 31 | 1u << 30), now_ms(), mac_mouse(), letter}, 0); } UNLOCK(); }
void ui_char(u32 h, u16 c) { LOCK(); Window *t = window(h); if (t && t->q) put(t->q, (Msg){FROM_MAC_KEY, WM_CHAR, c, 1, now_ms(), mac_mouse(), 0}, 0); UNLOCK(); } // a character that an input method made
int ui_caret(u32 h, Box *out) { // where the caret stands in this window of the Mac. 0: there is none
  LOCK(); Window *t = window(h); Queue *q = t ? t->q : NULL; Window *a = q ? window(q->caret) : NULL; Box c = q ? q->caret_at : (Box){0}; if (q && (!a || top_of(a) != t)) { a = q->focus == q->drawn ? window(q->drawn) : NULL; c = q->drawn_at; }
  int good = a && top_of(a) == t; if (good) { Spot o = origin(a); *out = (Box){c.l + o.x, c.t + o.y, c.r + o.x, c.b + o.y}; } UNLOCK(); return good;
}
void note_caret(Window *w, int x, int y, int high) { LOCK(); w->q->drawn = w->handle; w->q->drawn_at = (Box){x, y, x + 1, y + high}; UNLOCK(); } // where a control of ours drew a caret of its own
void ui_active(u32 h, int on) { LOCK(); Window *w = window(h); if (w) post_to(w->q, h, MAC_ACTIVE, (u64)on, 0); UNLOCK(); }
void ui_close(u32 h) { LOCK(); Window *w = window(h); if (w && !(w->style & DISABLED)) post(w, WM_SYSCOMMAND, 0xF060, 0); UNLOCK(); }
void ui_minimize(u32 h) { LOCK(); Window *w = window(h); if (w && !(w->style & DISABLED)) post(w, WM_SYSCOMMAND, 0xF020, 0); UNLOCK(); } // the yellow button: the program may do something else
void ui_restored(u32 h) { LOCK(); Window *w = window(h); if (w) post_to(w->q, h, MAC_RESTORED, 0, 0); UNLOCK(); }
void ui_moved(u32 h, Box c) { LOCK(); Window *w = window(h); if (w) post_to(w->q, h, MAC_MOVED, (u64)(u16)c.l | (u64)(u16)c.t << 16 | (u64)(u16)c.r << 32 | (u64)(u16)c.b << 48, 0); UNLOCK(); }
static u32 WIN GetKeyState_(i32 key) { return key >= 0 && key < 256 && ui_keys[key] ? 0xFFFFFF80 : 0; } static u32 WIN GetAsyncKeyState_(i32 key) { return key >= 0 && key < 256 && ui_keys[key] ? 0xFFFF8000 : 0; }
static u32 WIN GetKeyboardState_(u8 *k) { for (int i = 0; i < 256; i++) k[i] = ui_keys[i] ? 0x80 : 0; return 1; }

static H WIN ChildWindowFromPointEx_(H h, i64 at, u32 skip) { // only the direct children. skip: 1 hidden, 2 disabled, 4 transparent ones
  Window *w = valid((u64)h), *r; if (!w) return NULL; int x = (i32)at, y = (i32)(at >> 32); Box c = client(w); if (x < 0 || y < 0 || x >= c.r || y >= c.b) return NULL; LOCK(); for (r = w->child; r; r = r->next) if (x >= r->r.l && y >= r->r.t && x < r->r.r && y < r->r.b && !(skip & 1 && !(r->style & VISIBLE)) && !(skip & 2 && r->style & DISABLED) && !(skip & 4 && r->ex & 0x20)) break; UNLOCK(); return (H)(u64)(r ? r : w)->handle;
}
static H WIN ChildWindowFromPoint_(H h, i64 at) { return ChildWindowFromPointEx_(h, at, 0); }

// ---------- focus ----------
H WIN GetFocus_(void) { return (H)(u64)mine()->focus; } H WIN GetActiveWindow_(void) { return (H)(u64)mine()->active; } static H WIN GetForegroundWindow_(void) { return front ? (H)(u64)front->active : NULL; } static H WIN GetCapture_(void) { return (H)(u64)mine()->capture; }
H WIN SetFocus_(H h) {
  Queue *q = mine(); u32 old = q->focus; Window *w = h ? valid((u64)h) : NULL; if (h && (!w || w->q != q || w == desktop)) return NULL; for (Window *p = w; p; p = p->parent) if (p->style & DISABLED) return NULL; if (w && old == w->handle) return (H)(u64)old;
  if (w && q->active != top_of(w)->handle) { activate(top_of(w)); if (w->dead) return NULL; } if (q->focus == (w ? w->handle : 0)) return (H)(u64)old; old = q->focus;
  q->focus = w ? w->handle : 0; if (old) send_to(old, WM_KILLFOCUS, w ? w->handle : 0, 0); if (w && q->focus == w->handle) tell(w, WM_SETFOCUS, old, 0); return (H)(u64)old;
}
void activate(Window *w) { // or NULL
  Queue *q = mine(); if (w && (w->q != q || w->parent)) return; u32 old = q->active, now = w ? w->handle : 0; if (w) front = q; if (old == now) return; q->active = now;
  if (window(old)) { send_to(old, WM_NCACTIVATE, 0, 0); send_to(old, WM_ACTIVATE, 0, now); if (q->focus && !w) SetFocus_(NULL); } if (w && !w->dead) { tell(w, WM_NCACTIVATE, 1, 0); tell(w, WM_ACTIVATE, 1, old); }
}
static void to_front(Window *w) { LOCK(); Window **p = siblings(w); while (*p && *p != w) p = &(*p)->next; if (*p) { *p = w->next; w->next = *siblings(w); *siblings(w) = w; } UNLOCK(); }
static u32 WIN SetForegroundWindow_(H h) { Window *w = valid((u64)h); if (!w) return 0; w = top_of(w); if (w->q != mine()) return 1; to_front(w); activate(w); if (w->mac && w->style & VISIBLE) mac_show(w->mac, 1, 1); return 1; }
static H WIN SetActiveWindow_(H h) { H old = GetActiveWindow_(); return SetForegroundWindow_(h) ? old : NULL; } static u32 WIN BringWindowToTop_(H h) { Window *w = valid((u64)h); if (w && w->parent) { to_front(w); invalidate(w, NULL, 1); } return SetForegroundWindow_(h); } /* a child also goes above the windows beside it */ static u32 WIN AllowSetForegroundWindow_(u32 pid) { return 1; }
H WIN SetCapture_(H h) { Queue *q = mine(); u32 old = q->capture; q->capture = (u32)(u64)h; if (old && old != q->capture) send_to(old, WM_CAPTURECHANGED, 0, (u64)h); return (H)(u64)old; }
u32 WIN ReleaseCapture_(void) { SetCapture_(NULL); return 1; }
static u32 WIN EnableWindow_(H h, u32 on) { Window *w = valid((u64)h); if (!w) return 0; int was = !!(w->style & DISABLED); if (was != !on) { if (on) w->style &= ~DISABLED; else { w->style |= DISABLED; Window *f = window(mine()->focus); if (f && is_child(w, f)) SetFocus_(NULL); } tell(w, WM_ENABLE, on, 0); if (w->parent) invalidate(w, NULL, 1); } return (u32)was; }

// ---------- making, moving and removing windows ----------
static u16 *class_key(const u16 *n) { if ((u64)n >= 0x10000) return dup16_of(n); char t[16]; snprintf(t, sizeof t, "#%u", (u32)(u64)n); return dup16(t); }
static WinClass *find_class(const u16 *n) { if ((u64)n < 0x10000) { for (WinClass *c = classes; c; c = c->next) if (c->atom == (u32)(u64)n) return c; return NULL; } char *a = dup8(n); WinClass *r = NULL; for (WinClass *c = classes; c && !r; c = c->next) { char *b = dup8(c->name); if (!strcasecmp(a, b)) r = c; free(b); } free(a); return r; }
static u32 add_class(WinClass c, const u16 *name) { static u32 atom = 0xC100; LOCK(); WinClass *n = need(malloc(sizeof *n)); *n = c; n->name = class_key(name); n->atom = atom++; n->next = classes; classes = n; UNLOCK(); return n->atom; }
WinClass *builtin_class(const char *name, const char *proc, u32 style, int extra) { u16 *n = dup16(name); add_class((WinClass){.proc = own_proc(proc), .style = style | 0x4000, .extra = extra, .wide = 1, .cursor = 0x09007F00}, n); free(n); return classes; }
static const char WNDCLASS[] = "ipiipppppp", WNDCLASSEX[] = "iipiippppppp"; // (size), style, procedure, class bytes, window bytes, instance, icon, cursor, brush, menu, name, (small icon)
static u32 register_class(const u8 *p, int wide) { // p: at the style
  u64 v[10]; for (int i = 0; i < 10; i++) v[i] = get(p, WNDCLASS, i); u16 *n = (u16 *)v[9]; if (!v[1] || !n) return fail(87); int made = !wide && v[9] >= 0x10000; if (made) n = dup16((char *)n);
  controls_init(); WinClass *old = find_class(n); if (old && !(old->style & 0x4000)) { if (made) free(n); return fail(1410); } // ours may be replaced by the program's
  u32 r = add_class((WinClass){.style = (u32)v[0] & ~0x4000u, .proc = v[1], .extra = (int)v[3], .instance = v[4], .icon = v[5], .cursor = v[6], .brush = v[7], .menu = v[8], .wide = wide}, n); if (made) free(n); return r;
}
static u32 WIN RegisterClassW_(const u8 *p) { return register_class(p, 1); } static u32 WIN RegisterClassA_(const u8 *p) { return register_class(p, 0); }
static u32 register_ex(const u8 *p, int wide) { u8 t[80]; for (int i = 0; i < 10; i++) set(t, WNDCLASS, i, get(p, WNDCLASSEX, i + 1)); return register_class(t, wide); }
static u32 WIN RegisterClassExW_(const u8 *p) { return register_ex(p, 1); } static u32 WIN RegisterClassExA_(const u8 *p) { return register_ex(p, 0); }
static u32 WIN UnregisterClassW_(const u16 *n, H inst) { LOCK(); WinClass *c = find_class(n); u32 r = c != NULL; for (WinClass **p = &classes; c && *p; p = &(*p)->next) if (*p == c) { *p = c->next; break; } UNLOCK(); return r; } // shortcut: its memory stays, because windows may still use it
static u32 class_info(const u16 *n, u8 *out, const char *kinds, int skip) { controls_init(); WinClass *c = find_class(n); if (!c) return fail(1411); u64 v[] = {c->style & ~0x4000u, c->proc, 0, (u64)c->extra, c->instance, c->icon, c->cursor, c->brush, c->menu, (u64)n, 0}; for (int i = 0; i < 10 + skip; i++) set(out, kinds, i + skip, v[i]); return c->atom; }
static u32 WIN GetClassInfoW_(H inst, const u16 *n, u8 *out) { return class_info(n, out, WNDCLASS, 0); } static u32 WIN GetClassInfoExW_(H inst, const u16 *n, u8 *out) { return class_info(n, out, WNDCLASSEX, 1); }

void fit_surface(Window *w) { // a window on the screen: its pixels
  Box c = client(w); LOCK(); if (!w->s || w->s->w != (c.r > 0 ? c.r : 1) || w->s->h != (c.b > 0 ? c.b : 1)) { Surface *n = surface(c.r, c.b); if (n) { for (int y = 0; w->s && y < n->h && y < w->s->h; y++) memcpy(n->px + y * n->w, w->s->px + y * w->s->w, (size_t)(n->w < w->s->w ? n->w : w->s->w) * 4); surface_free(w->s); w->s = n; } } UNLOCK();
}
static Window *root_of(Window *w) { w = top_of(w); while (w->owner) w = top_of(w->owner); return w; }
int is_dark(Window *w) { return root_of(w)->dark; } // the dialogs of a window follow it
static void repaint(Window *w) { invalidate(w, NULL, 1); for (Window *c = w->child; c; c = c->next) repaint(c); }
void go_dark(Window *w, int on) { // the scroll bars, buttons and column heads follow the title bar
  if (!w || (w = root_of(w))->dark == on) return; LOCK(); w->dark = on; for (Window *o = desktop->child; o; o = o->next) if (root_of(o) == w) { repaint(o); if (o->mac) mac_dark(o->mac, on); } UNLOCK();
}
void raise_owned(Window *w) { for (Window *o = desktop->child; o; o = o->next) if (o->owner == w && o->style & VISIBLE && o->mac) { mac_show(o->mac, 1, 0); raise_owned(o); } } // a dialog stays in front of the window that it belongs to
static void give_up(Window *w);
void show(Window *w, int on) { // on 2: without making it active
  int quiet = on == 2 || w->ex & 0x08000000; on = !!on;
  if (on && w->no_redraw) { w->no_redraw = 0; if (visible(w)) invalidate(w, NULL, 1); } // as in Windows, showing a window ends WM_SETREDRAW 0
  if (w == desktop || on == !!(w->style & VISIBLE)) { if (on && w->mac) mac_show(w->mac, 1, 0); return; }
  tell(w, WM_SHOWWINDOW, (u64)on, 0); if (w->dead) return; LOCK(); Window *f = window(mine()->focus); int had = !on && f && is_child(w, f); if (on) w->style |= VISIBLE; else w->style &= ~VISIBLE; UNLOCK();
  if (on && w->size_later) { w->size_later = 0; Box b = client(w); Spot s = on_screen(w); tell(w, WM_SIZE, 0, (u16)b.r | (u32)b.b << 16); if (!w->dead) tell(w, WM_MOVE, 0, (u16)s.x | (u32)s.y << 16); if (w->dead) return; }
  if (w->parent) { if (on) invalidate_all(w); else { invalidate(w->parent, &w->r, 1); if (had) SetFocus_((H)(u64)w->parent->handle); } return; }
  if (w->message_only) return; Box c = client_on_screen(w);
  if (on) {
    fit_surface(w); if (!w->mac) { char *t = w->text ? dup8(w->text) : strdup(""); int title = (w->style & 0xC00000) == 0xC00000; w->mac = mac_window(w->handle, t, c, (title ? MAC_TITLE : 0) | (w->style & 0x80000 ? MAC_CLOSE : 0) | (w->style & 0x40000 ? MAC_SIZE : 0) | (w->style & 0x20000 ? MAC_MINI : 0) | (w->ex & 8 ? MAC_TOP : 0) | (w->ex & 0x08000000 || (quiet && !title) ? MAC_QUIET : 0)); free(t); if (w->clear && w->ex & 0x80000) mac_alpha(w->mac, 255 - w->clear); if (is_dark(w)) mac_dark(w->mac, 1); }
    invalidate_all(w); update(w); flush_windows(); mac_show(w->mac, 1, !quiet); if (!quiet) { to_front(w); activate(w); }
  } else { if (w->mac) mac_show(w->mac, 0, 0); if (window(mine()->active) == w) give_up(w); }
}
static void give_up(Window *w) { // a window that left the screen: another of the program's becomes active
  Window *o = w->owner; while (o && !(o->style & VISIBLE)) o = o->owner; if (!o) for (o = desktop->child; o && (o == w || o->q != w->q || !(o->style & VISIBLE) || o->style & (DISABLED | MINIMIZED) || o->ex & 0x08000000); o = o->next); if (o) { to_front(o); activate(o); if (o->mac) mac_show(o->mac, 1, 1); } else activate(NULL);
}
// Minimizing keeps the window's place and sizes, and says so with WS_MINIMIZE. shortcut: GetWindowRect and GetClientRect answer
// as before, where Windows gives a place off the screen and nothing
void minimize(Window *w, int on) {
  if (w->dead || w == desktop || w->parent || !(w->style & VISIBLE) || !on == !(w->style & MINIMIZED)) return;
  LOCK(); if (on) w->style |= MINIMIZED; else w->style &= ~MINIMIZED; UNLOCK();
  if (w->mac) mac_mini(w->mac, on);
  for (Window *o = desktop->child; o; o = o->next) if (o->owner == w && o->style & VISIBLE && o->mac) mac_show(o->mac, !on, 0); // what belongs to it goes along
  Box c = client(w); tell(w, WM_SIZE, on, on ? 0 : (u16)c.r | (u32)c.b << 16); if (w->dead) return;
  if (!on) { invalidate_all(w); to_front(w); activate(w); } else if (window(mine()->active) == w) give_up(w);
}
static const char WINPOS[] = "ppiiiii"; // window, after, x, y, width, height, flags
void set_position(Window *w, u64 after, int x, int y, int cx, int cy, u32 fl) {
  if (w == desktop) return; Box old = w->r, r = old; if (!(fl & 2)) { r.r += x - r.l; r.b += y - r.t; r.l = x; r.t = y; } if (!(fl & 1)) { r.r = r.l + (cx > 0 ? cx : 0); r.b = r.t + (cy > 0 ? cy : 0); }
  int place = r.l != old.l || r.t != old.t, size = r.r - r.l != old.r - old.l || r.b - r.t != old.b - old.t;
  if (!(fl & 4)) { // the order: after 0 is the top, 1 the bottom, -1 always on top, -2 not any more
    LOCK(); Window **p = siblings(w); while (*p && *p != w) p = &(*p)->next; if (*p) { *p = w->next; Window *a = after > 1 && (u32)after < 0xFFFFFFF0 ? window(after) : NULL; if (a && a != w && siblings(a) == siblings(w)) { w->next = a->next; a->next = w; } else if (after == 1) { p = siblings(w); while (*p) p = &(*p)->next; *p = w; w->next = NULL; } else { w->next = *siblings(w); *siblings(w) = w; } } UNLOCK(); if (w->parent) invalidate(w, NULL, 1);
  }
  if (place || size) {
    if (w->parent && visible(w)) invalidate(w->parent, &old, 1); LOCK(); w->r = r; UNLOCK(); if (w->parent) { if (visible(w) && !(fl & 8)) invalidate(w->parent, &w->r, 1); if (size) invalidate(w, NULL, 1); } else if (size && w->s) { fit_surface(w); invalidate_all(w); }
    if (w->mac) mac_place(w->mac, client_on_screen(w));
  }
  Box in = client(w); size |= fl & 0x20 && (in.r != w->told.x || in.b != w->told.y); if (size) w->told = (Spot){in.r, in.b}; // a scroll bar that comes or goes also changes the size
  if (place || size || fl & 0x20) { void *p = need(mem_alloc(64, 1)); u64 v[] = {w->handle, after, (u32)r.l, (u32)r.t, (u32)(r.r - r.l), (u32)(r.b - r.t), (fl & ~3u) | (place ? 0 : 2) | (size ? 0 : 1)}; for (int i = 0; i < 7; i++) set(p, WINPOS, i, v[i]); tell(w, WM_WINDOWPOSCHANGED, 0, (u64)p); mem_free(p); }
  if (!w->dead && fl & 0x40) show(w, fl & 0x10 ? 2 : 1); if (!w->dead && fl & 0x80) show(w, 0);
}
void move_window(Window *w, int x, int y, int cx, int cy) { set_position(w, 0, x, y, cx, cy, 4 | 0x10); }
static u32 WIN SetWindowPos_(H h, u64 after, i32 x, i32 y, i32 cx, i32 cy, u32 fl) { Window *w = valid((u64)h); if (!w) return 0; set_position(w, after, x, y, cx, cy, fl); return 1; }
static u32 WIN MoveWindow_(H h, i32 x, i32 y, i32 cx, i32 cy, u32 paint) { Window *w = valid((u64)h); if (!w) return 0; set_position(w, 0, x, y, cx, cy, 4 | 0x10 | (paint ? 0 : 8)); return 1; }
static u32 WIN ShowWindow_(H h, i32 how) {
  Window *w = valid((u64)h); if (!w) return 0; int was = !!(w->style & VISIBLE), small = how == 2 || how == 6 || how == 7 || how == 11;
  if (small && (w->parent || w->message_only)) return (u32)was; // shortcut: a window inside another cannot be minimized
  if (small) { if (!was) show(w, 2); if (!w->dead) minimize(w, 1); return (u32)was; }
  show(w, how == 4 || how == 8 ? 2 : how != 0); if (!w->dead && (how == 1 || how == 3 || how == 4 || how == 9 || how == 10)) minimize(w, 0); return (u32)was;
}
static u32 WIN ShowWindowAsync_(H h, i32 how) { return ShowWindow_(h, how); } static u32 WIN AnimateWindow_(H h, u32 ms, u32 fl) { return ShowWindow_(h, fl & 0x10000 ? 0 : 5) + 1; } static u32 WIN ShowOwnedPopups_(H h, u32 on) { return 1; }
static H WIN BeginDeferWindowPos_(i32 n) { return (H)1; } static H WIN DeferWindowPos_(H d, H h, u64 after, i32 x, i32 y, i32 cx, i32 cy, u32 fl) { SetWindowPos_(h, after, x, y, cx, cy, fl); return d; } static u32 WIN EndDeferWindowPos_(H d) { return 1; }

static const char CREATE[] = "ppppiiiiippi"; // CREATESTRUCT: parameter, instance, menu, parent, height, width, y, x, style, name, class, extended style
Window *create_window(u32 ex, const u16 *cls, const u16 *text, u32 style, int x, int y, int cx, int cy, u64 parent, u64 menu, u64 instance, u64 param, int wide) { // NULL and last_error when it fails
  controls_init(); LOCK(); WinClass *c = find_class(cls); UNLOCK(); if (!c) { last_error = 1407; return NULL; } int only = is32 ? (u32)parent == (u32)-3 : parent == (u64)-3; Window *p = parent && !only ? valid(parent) : NULL; if (parent && !only && !p) return NULL; if (p == desktop) p = NULL;
  int child = (style & 0xC0000000) == 0x40000000; if (child && !p) { last_error = 1406; return NULL; } Queue *q = mine(); if (!child && !(style & 0x80000000)) style |= 0xC00000; if (style & 0xC00000 && !child) ex |= 0x100;
  Box s = child ? (Box){0} : mac_screen(1); static int step; if (x == (int)0x80000000) { step = (step + 26) % 260; x = child ? 0 : s.l + 26 + step; y = child ? 0 : s.t + 26 + step; } if (cx == (int)0x80000000) { cx = child ? 0 : (s.r - s.l) * 3 / 4; cy = child ? 0 : (s.b - s.t) * 3 / 4; }
  LOCK(); u32 i = next_window, tries = 0; while (table[i] && !table[i]->dead && tries++ < MAX_WINDOWS) i = i + 1 < MAX_WINDOWS ? i + 1 : 1; if (table[i] && !table[i]->dead) { UNLOCK(); last_error = 1158; return NULL; } next_window = i + 1 < MAX_WINDOWS ? i + 1 : 1;
  Window *w = table[i] = need(calloc(1, sizeof *w)); // shortcut: a removed window keeps its few hundred bytes, because code further up may still look at it
  *w = (Window){.handle = FIRST_WINDOW + 2 * i, .cls = c, .proc = c->proc, .wide = c->wide, .style = style & ~VISIBLE, .ex = ex, .r = {x, y, x + (cx > 0 ? cx : 0), y + (cy > 0 ? cy : 0)}, .q = q, .instance = instance, .message_only = only, .id = child ? menu : 0, .menu = child ? 0 : (u32)menu, .icon = c->icon, .base_x = 8, .base_y = 16};
  if (!child && !menu && c->menu) w->menu = (u32)(u64)LoadMenuW_((H)c->instance, c->menu);
  if (child) w->parent = p; else w->owner = p ? top_of(p) : NULL; w->extra = need(mem_alloc((u64)c->extra + 8, 1)); if ((u64)text >= 0x10000) w->text = dup16_of(text); else if (text) w->picture = (u32)(u64)text;
  if (!only) { Window **at = siblings(w); if (child) while (*at) at = &(*at)->next; w->next = *at; *at = w; } UNLOCK();
  void *cs = need(mem_alloc(96, 1)), *name = NULL, *cname = NULL; char *t8 = NULL; if ((u64)text >= 0x10000) { if (c->wide) name = give16(t8 = dup8(text)); else name = give8(t8 = dup8(text)); free(t8); } if ((u64)cls >= 0x10000) { t8 = dup8(cls); cname = c->wide ? (void *)give16(t8) : (void *)give8(t8); free(t8); }
  u64 v[] = {param, instance, menu, parent, (u32)cy, (u32)cx, (u32)y, (u32)x, style, name ? (u64)name : (u64)text, cname ? (u64)cname : (u64)cls, ex}; for (int k = 0; k < 12; k++) set(cs, CREATE, k, v[k]);
  int good = tell(w, WM_NCCREATE, 0, (u64)cs) != 0; if (good && !w->dead) { Box *r = need(mem_alloc(64, 1)); *r = w->r; tell(w, WM_NCCALCSIZE, 0, (u64)r); mem_free(r); good = (i32)tell(w, WM_CREATE, 0, (u64)cs) != -1; }
  { Box b = client(w); w->told = (Spot){b.r, b.b}; } if (good && !child && !(style & 0x80000000)) w->size_later = 1; else if (good && !w->dead) { Box b = client(w); tell(w, WM_SIZE, 0, (u16)b.r | (u32)b.b << 16); tell(w, WM_MOVE, 0, (u16)(w->r.l) | (u32)w->r.t << 16); if (child && p && !(ex & 4)) tell(p, WM_PARENTNOTIFY, 1 | (w->id & 0xFFFF) << 16, w->handle); }
  mem_free(cs); if (name) mem_free(name); if (cname) mem_free(cname); if (!good) { if (!w->dead) destroy(w); return NULL; } if (w->dead) return NULL; if (style & VISIBLE) show(w, 1); return w->dead ? NULL : w;
}
static H WIN CreateWindowExW_(u32 ex, const u16 *cls, const u16 *text, u32 style, i32 x, i32 y, i32 cx, i32 cy, H parent, u64 menu, H inst, u64 param) { Window *w = create_window(ex, cls, text, style, x, y, cx, cy, (u64)parent, menu, (u64)inst, param, 1); return w ? (H)(u64)w->handle : NULL; }
static H WIN CreateWindowExA_(u32 ex, const char *cls, const char *text, u32 style, i32 x, i32 y, i32 cx, i32 cy, H parent, u64 menu, H inst, u64 param) {
  u16 *c = (u64)cls >= 0x10000 ? dup16(cls) : (u16 *)cls, *t = (u64)text >= 0x10000 ? dup16(text) : (u16 *)text; Window *w = create_window(ex, c, t, style, x, y, cx, cy, (u64)parent, menu, (u64)inst, param, 0); if ((u64)cls >= 0x10000) free(c); if ((u64)text >= 0x10000) free(t); return w ? (H)(u64)w->handle : NULL;
}
void destroy(Window *w) {
  if (w->dead || w == desktop) return; Queue *q = w->q; if (visible(w) && w->q == mine()) show(w, 0); if (w->dead) return;
  if (!w->parent) for (Window *o = desktop->child, *n; o; o = n) { n = o->next; if (o->owner == w && o->q == q) { destroy(o); n = desktop->child; } }
  tell(w, WM_DESTROY, 0, 0); while (!w->dead && w->child) { Window *k = w->child; destroy(k); if (w->child == k) break; } if (w->dead) return; tell(w, WM_NCDESTROY, 0, 0);
  LOCK(); for (Window **p = siblings(w); *p; p = &(*p)->next) if (*p == w) { *p = w->next; break; } w->dead = 1; if (q->focus == w->handle) q->focus = 0; if (q->capture == w->handle) q->capture = 0; if (q->active == w->handle) q->active = 0;
  for (Timer **p = &q->timers; *p;) if ((*p)->h == w->handle) { Timer *t = *p; *p = t->next; free(t); } else p = &(*p)->next; for (int i = 0; i < q->count;) if (q->ring[i].h == w->handle && q->ring[i].msg != WM_QUIT) { memmove(q->ring + i, q->ring + i + 1, (size_t)(q->count - i - 1) * sizeof *q->ring); q->count--; } else i++;
  for (Prop *p = w->props, *n; p; p = n) { n = p->next; free(p->name); free(p); } surface_free(w->s); free(w->text); mem_free(w->extra); w->props = NULL; w->s = NULL; w->text = NULL; w->extra = NULL; void *mac = w->mac; w->mac = NULL; UNLOCK(); if (mac) mac_close(mac);
}
static u32 WIN DestroyWindow_(H h) { Window *w = valid((u64)h); if (!w || w == desktop) return 0; if (w->q != mine()) return fail(5); destroy(w); return 1; }

// ---------- what a window does by itself ----------
void set_text(Window *w, const u16 *s) { LOCK(); free(w->text); w->text = s ? dup16_of(s) : NULL; void *mac = w->mac; UNLOCK(); if (mac) { char *t = s ? dup8(s) : strdup(""); mac_title(mac, t); free(t); } }
u64 notify_parent(Window *w, u32 code) { return w->parent ? tell(w->parent, WM_COMMAND, (w->id & 0xFFFF) | code << 16, w->handle) : 0; }
static u64 default_proc(Window *w, u32 msg, u64 wp, u64 lp, int wide) {
  if (!w) return 0; if (wide != 1 && lp && (msg == WM_SETTEXT || msg == WM_GETTEXT)) return call_proc(w, own_proc("DefWindowProcW"), msg, wp, lp, 0, 1);
  switch (msg) {
    case WM_NCCREATE: case WM_QUERYENDSESSION: case 0x13: case WM_NCHITTEST: case WM_NCACTIVATE: return 1; case WM_MOUSEACTIVATE: { u64 a = w->parent ? tell(w->parent, msg, wp, lp) : 0; return a ? a : 1; } // the window around it decides
    case WM_SETTEXT: set_text(w, (u16 *)lp); return 1;
    case WM_GETTEXTLENGTH: return w->text ? wlen(w->text) : 0;
    case WM_GETTEXT: { if (!wp) return 0; size_t n = w->text ? wlen(w->text) : 0; if (n >= wp) n = wp - 1; if (n) memcpy((void *)lp, w->text, n * 2); ((u16 *)lp)[n] = 0; return n; }
    case WM_PAINT: { u8 ps[80]; H h = (H)(u64)w->handle; BeginPaint_(h, ps); EndPaint_(h, ps); return 0; }
    case WM_ERASEBKGND: { u32 c; if (!w->cls->brush || !brush_color(w->cls->brush, &c)) return 0; Box b = client(w); fill((H)wp, &b, c); return 1; }
    case WM_CLOSE: destroy(w); return 0;
    case 0x317: if (lp & 8) tell(w, WM_ERASEBKGND, wp, 0); if (lp & 4 && !w->dead) tell(w, 0x318, wp, lp); return 0; // WM_PRINT: paint into the DC in wp. shortcut: without the border and the children
    case WM_SYSCOMMAND: if ((wp & 0xFFF0) == 0xF060) tell(w, WM_CLOSE, 0, 0); else if ((wp & 0xFFF0) == 0xF020) minimize(w, 1); else if ((wp & 0xFFF0) == 0xF120) minimize(w, 0); return 0;
    case WM_ACTIVATE: if ((wp & 0xFFFF) && !(w->style & DISABLED)) SetFocus_((H)(u64)w->handle); return 0;
    case WM_WINDOWPOSCHANGED: { u32 fl = (u32)get((void *)lp, WINPOS, 6); Box c = client(w); if (!(fl & 2)) { Spot s = w->parent ? (Spot){w->r.l, w->r.t} : on_screen(w); tell(w, WM_MOVE, 0, (u16)s.x | (u32)s.y << 16); } if (!(fl & 1) && !w->dead) tell(w, WM_SIZE, 0, (u16)c.r | (u32)c.b << 16); return 0; }
    case WM_SETCURSOR: if (w->parent && tell(w->parent, msg, wp, lp)) return 1; if ((lp & 0xFFFF) == 1 && w->cls->cursor && wp == w->handle) SetCursor_((H)w->cls->cursor); return 0;
    case 0x132: case 0x133: case 0x134: case 0x135: case 0x136: case 0x137: case 0x138: { int white = msg == 0x133 || msg == 0x134; SetBkColor_((H)wp, sys_color(white ? 5 : 15)); SetTextColor_((H)wp, sys_color(8)); return (u64)GetSysColorBrush_(white ? 5 : 15); }
    case WM_MOUSEWHEEL: case WM_CONTEXTMENU: return w->parent ? tell(w->parent, msg, wp, lp) : 0;
    case WM_SETICON: { u64 old = w->icon; if (lp) w->icon = lp; return old; } case WM_GETICON: return w->icon;
    case WM_SETREDRAW: w->no_redraw = !wp; if (wp) invalidate(w, NULL, 1); return 0;
    case WM_SYSKEYDOWN: if (wp == 0x73) post(w, WM_SYSCOMMAND, 0xF060, 0); return 0;
    case WM_GETFONT: return w->font; case WM_SETFONT: w->font = (u32)wp; if (lp) invalidate(w, NULL, 1); return 0;
  }
  return 0;
}
u64 WIN DefWindowProcW_(H h, u32 msg, u64 wp, u64 lp) { return default_proc(window((u64)h), msg, wp, lp, 1); }
static u64 WIN DefWindowProcA_(H h, u32 msg, u64 wp, u64 lp) { return default_proc(window((u64)h), msg, wp, lp, 0); }

#define F(n) {#n, (void *)n##_, #n "_"}
#define AW(n) {#n "A", (void *)n##A_, #n "A_"}, {#n "W", (void *)n##W_, #n "W_"}
#define SAME(n) {#n "A", (void *)n##W_, #n "W_"}, {#n "W", (void *)n##W_, #n "W_"} // both kinds of program can use the same function
const Export window_exports[] = {
  F(ReplyMessage), F(InSendMessage), F(BeginPaint), F(EndPaint), F(GetDC), F(GetWindowDC), F(GetDCEx), F(ReleaseDC), F(InvalidateRect), F(InvalidateRgn), F(ValidateRect), F(GetUpdateRect), F(GetUpdateRgn), F(CreateCaret), F(DestroyCaret), F(ShowCaret), F(HideCaret), F(SetCaretPos), F(GetCaretPos), F(GetCaretBlinkTime), F(TrackMouseEvent), {"_TrackMouseEvent", (void *)TrackMouseEvent_, "TrackMouseEvent_"}, F(WindowFromPoint), F(ChildWindowFromPoint), F(ChildWindowFromPointEx), F(UpdateWindow), F(RedrawWindow), F(LockWindowUpdate),
  SAME(GetMessage), SAME(PeekMessage), F(WaitMessage), F(GetQueueStatus), F(MsgWaitForMultipleObjectsEx), F(MsgWaitForMultipleObjects), F(TranslateMessage), SAME(DispatchMessage), SAME(PostMessage), SAME(PostThreadMessage), F(PostQuitMessage), AW(SendMessage), AW(SendMessageTimeout), SAME(SendNotifyMessage), AW(CallWindowProc),
  F(GetMessagePos), F(GetMessageTime), F(GetMessageExtraInfo), F(SetTimer), F(KillTimer), F(GetKeyState), F(GetAsyncKeyState), F(GetKeyboardState), F(GetFocus), F(GetActiveWindow), F(GetForegroundWindow), F(GetCapture), F(SetFocus), F(SetForegroundWindow), F(SetActiveWindow), F(BringWindowToTop), F(AllowSetForegroundWindow), F(SetCapture), F(ReleaseCapture), F(EnableWindow),
  AW(RegisterClass), AW(RegisterClassEx), F(UnregisterClassW), F(GetClassInfoW), F(GetClassInfoExW), F(SetWindowPos), F(MoveWindow), F(ShowWindow), F(ShowWindowAsync), F(AnimateWindow), F(ShowOwnedPopups), F(BeginDeferWindowPos), F(DeferWindowPos), F(EndDeferWindowPos), AW(CreateWindowEx), F(DestroyWindow), AW(DefWindowProc), {NULL, NULL, NULL}};
