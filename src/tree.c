// COMCTL32's tree of items that open and close (folders, functions of a file), and the small hints that show when the mouse rests.
#include "ui.h"
#define ME(h) ((H)(u64)(h)->handle)
enum { VCENTER = 4, WRAP = 0x10, ONE_LINE = 0x20, MEASURE = 0x400, NO_PREFIX = 0x800 }; // for draw_text()
static const u32 BLUE = 0xD77800, GRAY = 0x6D6D6D; // 0xBBGGRR
static u32 letters_of(Window *w) { return w->font ? w->font : default_font(); }
static int is_callback(u64 s) { return s == (is32 ? 0xFFFFFFFF : ~0ull); } // the program gives the text when it is needed

// ---------- the tree ----------
typedef struct Node { u32 magic; int image, chosen, kids; u32 state; struct Node *up, *child, *next; u16 *text; int asks; u64 data; } Node; // kids: 1 when it says that it has some, -1 to ask. asks: for its text. It lies in program memory, because its address is its handle
typedef struct { Node *root, *at, *drop, *held; Spot pressed; int n, top, left, high, own_high, indent, wide, busy, seek; u32 color, back; u64 images, states, tips; Window *edit; Node *edited; } Tree; // at: the selected one. top: the first row that shows. wide: of the widest row. seek: what the last letter key looked for
enum { CHOSEN = 2, DROPPED = 8, BOLD = 0x10, OPEN = 0x20, WAS_OPEN = 0x40 }; // states
enum { BUTTONS = 1, LINES = 2, ROOT_LINES = 4, EDITS = 8, NO_DRAG = 0x10, SHOW_ALWAYS = 0x20, CHECKS = 0x100, FULL_ROW = 0x1000 }; // styles
static const char ITEM[] = "ipiipiiiip"; // what counts, handle, state, state mask, text, its size, picture, picture when selected, children, number
static u32 item_size(void) { return is32 ? 40 : 56; }

static Node *node(Tree *t, u64 h) { u32 v = (u32)h; if (!h || (v == 0xFFFF0000 && (is32 || h >> 32 == 0xFFFFFFFF))) return t->root; Node *n = (Node *)h; return h > 0xFFFF && !(h & 3) && mem_size(n) >= sizeof *n && n->magic == 0x4E4F4445 ? n : NULL; }
static u64 handle(Tree *t, Node *n) { return n == t->root ? 0 : (u64)n; }
static Node *before(Node *n) { Node *p = n->up ? n->up->child : NULL; if (p == n) return NULL; while (p && p->next != n) p = p->next; return p; }
static int is_open(Tree *t, Node *n) { return n == t->root || n->state & OPEN; }
static Node *after(Tree *t, Node *n) { if (n->child && is_open(t, n)) return n->child; while (n && !n->next) n = n->up; return n ? n->next : NULL; } // the next row
static Node *row(Tree *t, int i) { Node *n = t->root->child; while (n && i-- > 0) n = after(t, n); return n; }
static int row_of(Tree *t, Node *n) { int i = 0; for (Node *k = t->root->child; k; k = after(t, k), i++) if (k == n) return i; return -1; }
static int rows(Tree *t) { int i = 0; for (Node *k = t->root->child; k; k = after(t, k)) i++; return i; }
static int depth(Node *n) { int d = -1; for (n = n->up; n; n = n->up) d++; return d; }

static void put_item(Tree *t, void *p, Node *n, u32 what) { if (!n) return; u64 v[] = {what, handle(t, n), n->state, n->state, 0, 0, (u32)n->image, (u32)n->chosen, (u32)(n->child != NULL), n->data}; for (int i = 0; i < 10; i++) set(p, ITEM, i, v[i]); }
u64 tell_parent(Window *w, i32 code, const void *more, u32 n) { // WM_NOTIFY: window, id, code, then more
  if (!w->parent) return 0; static const char k[] = "ppi"; u8 *p = need(mem_alloc(400, 1)); if (code <= -450 && code >= -460 && w->parent->wide != 1) code += 49; /* the tree's codes for programs without UTF-16 */ set(p, k, 0, w->handle); set(p, k, 1, w->id); set(p, k, 2, (u32)code); if (n) memcpy(p + (is32 ? 12 : 24), more, n); u64 r = tell(w->parent, WM_NOTIFY, w->id, (u64)p); mem_free(p); return r;
}
static u64 say_tree(Window *w, i32 code, u32 action, Node *old, Node *now, Spot at) { // action, old item, new item, place of the mouse
  Tree *t = w->data; u8 b[160] = {0}; u32 k = is32 ? 4 : 8, s = item_size(); memcpy(b, &action, 4); put_item(t, b + k, old, 0x1C); put_item(t, b + k + s, now, 0x1C); memcpy(b + k + 2 * s, &at, 8); return tell_parent(w, code, b, k + 2 * s + 8);
}
static void ask(Window *w, Node *n) { // the program for what it left open
  Tree *t = w->data; if (!w->parent || (!n->asks && n->image != -1 && n->chosen != -1 && n->kids != -1)) return; u32 off = is32 ? 12 : 24; u8 *p = need(mem_alloc(off + item_size() + 1040, 1)), *i = p + off; static const char k[] = "ppi"; set(p, k, 0, w->handle); set(p, k, 1, w->id); set(p, k, 2, (u32)(w->parent->wide == 1 ? -452 : -403));
  put_item(t, i, n, 0x14 | (n->asks ? 1 : 0) | (n->image == -1 ? 2 : 0) | (n->chosen == -1 ? 0x20 : 0) | (n->kids == -1 ? 0x40 : 0)); set(i, ITEM, 4, (u64)(i + item_size())); set(i, ITEM, 5, 260); tell(w->parent, WM_NOTIFY, w->id, (u64)p); if (w->dead || n->magic != 0x4E4F4445) { mem_free(p); return; }
  if (n->asks) { u64 s = get(i, ITEM, 4); free(n->text); n->text = !s || is_callback(s) ? NULL : w->parent->wide == 1 ? dup16_of((u16 *)s) : dup16((char *)s); } if ((u32)get(i, ITEM, 0) & 0x1000) n->asks = 0; if (n->kids == -1) n->kids = (int)get(i, ITEM, 8) ? 1 : 0; if (n->image == -1) n->image = (int)get(i, ITEM, 6); if (n->chosen == -1) n->chosen = (int)get(i, ITEM, 7); mem_free(p);
}

// Where things are: the lines and the button, a check box or state picture, the picture, the text.
typedef struct { int button, state, image, text, end; } Places;
static Places places(Window *w, Node *n) { // across, in the client area
  Tree *t = w->data; Places p; int cx = 0, cy = 0, d = depth(n) + (w->style & ROOT_LINES && w->style & (LINES | BUTTONS) ? 1 : 0); p.button = 3 + (d - 1) * t->indent - t->left; p.state = 3 + d * t->indent - t->left; images_size(t->states, &cx, &cy); int st = (int)(n->state >> 12 & 15); p.image = p.state + (st && (cx || w->style & CHECKS) ? cx ? cx : 16 : 0);
  cx = 0; images_size(t->images, &cx, &cy); p.text = p.image + (cx ? cx + 3 : 0); p.end = p.text + 5 + (n->text ? text_width(letters_of(w), n->text, (int)wlen(n->text)) : 0); return p;
}
static void fit(Window *w) { // the scroll bars
  Tree *t = w->data; if (!t || t->busy || w->no_redraw) return; t->busy = 1; int f = font_height(letters_of(w)), cx = 0, cy = 0; images_size(t->images, &cx, &cy); t->high = t->own_high ? t->own_high : (f > cy ? f : cy) + 2; t->n = rows(t);
  int wide = 0, i = 0; if (t->n < 5000) for (Node *k = t->root->child; k; k = after(t, k), i++) { int e = places(w, k).end + t->left; if (e > wide) wide = e; } t->wide = wide; // shortcut: very long trees do not move sideways
  for (int round = 0; round < 2 && !w->dead; round++) { Box c = client(w); int page = c.b / t->high; if (page < 1) page = 1; if (t->top > t->n - page) t->top = t->n - page; if (t->top < 0) t->top = 0; if (t->left > wide - c.r) t->left = wide - c.r; if (t->left < 0) t->left = 0; i32 v[7] = {28, 7, 0, t->n > 0 ? t->n - 1 : 0, page, t->top, 0}, h[7] = {28, 7, 0, wide > 0 ? wide - 1 : 0, c.r, t->left, 0}; SetScrollInfo_(ME(w), 1, v, 1); if (!w->dead && !(w->style & 0x8000)) SetScrollInfo_(ME(w), 0, h, 1); }
  if (!w->dead) { t->busy = 0; invalidate(w, NULL, 1); }
}
static void see(Window *w, Node *n) { Tree *t = w->data; for (Node *u = n->up; u && u != t->root; u = u->up) u->state |= OPEN; fit(w); if (w->dead) return; int i = row_of(t, n), page = client(w).b / (t->high ? t->high : 1); if (page < 1) page = 1; if (i >= 0 && i < t->top) t->top = i; else if (i >= t->top + page) t->top = i - page + 1; fit(w); }
static Node *hit(Window *w, int x, int y, u32 *where) { // 1 nothing, 2 picture, 4 text, 8 left of it, 0x10 button, 0x20 right of it, 0x40 state
  Tree *t = w->data; Node *n = y < 0 || !t->high ? NULL : row(t, t->top + y / t->high); if (!n) { *where = 1; return NULL; } Places p = places(w, n); int but = w->style & BUTTONS && (n->child || n->kids > 0); *where = x >= p.end ? 0x20 : x >= p.text ? 4 : x >= p.image ? 2 : x >= p.state ? 0x40 : but && x >= p.button ? 0x10 : 8; return n;
}
static Box line_of(Window *w, Node *n, int text) { Tree *t = w->data; int i = row_of(t, n) - t->top; Places p = places(w, n); Box c = client(w); return (Box){text ? p.text : 0, i * t->high, text ? p.end : c.r, (i + 1) * t->high}; }

static int choose(Window *w, Node *n, u32 how) { // how: 0 by the program, 1 with the mouse, 2 with the keys
  Tree *t = w->data; Node *old = t->at; if (n == old) { if (n) see(w, n); return 1; } if (say_tree(w, -450, how, old, n, (Spot){0, 0})) return 0; if (w->dead || (n && n->magic != 0x4E4F4445)) return 0;
  if (old && old->magic == 0x4E4F4445) old->state &= ~(u32)CHOSEN; else old = NULL; t->at = n; if (n) { n->state |= CHOSEN; see(w, n); } else invalidate(w, NULL, 1); if (!w->dead) say_tree(w, -451, how, old, n, (Spot){0, 0}); return 1;
}
static int unfold(Window *w, Node *n, u32 how, int person) { // how: 1 close, 2 open, 3 the other way
  Tree *t = w->data; if (n == t->root) return 0; int is = !!(n->state & OPEN), want = (how & 3) == 3 ? !is : (how & 3) == 2; if (want == is || (want && !n->child && n->kids < 1)) return 0; int hear = person || !(n->state & WAS_OPEN);
  if (hear && say_tree(w, -454, want ? 2 : 1, NULL, n, (Spot){0, 0})) return 0; if (w->dead || n->magic != 0x4E4F4445) return 0; if (want && !n->child) { n->kids = 0; invalidate(w, NULL, 1); return 0; }
  if (want) n->state |= OPEN | WAS_OPEN; else n->state &= ~(u32)OPEN; if (!want) for (Node *k = t->at; k; k = k->up) if (k->up == n) { choose(w, n, 0); break; } if (w->dead) return 1; fit(w); if (!w->dead && hear) say_tree(w, -455, want ? 2 : 1, NULL, n, (Spot){0, 0}); return 1;
}
static void bury(Window *w, Node *n) { // with everything in it. It is out of the tree already
  Tree *t = w->data; for (Node *k = n->child, *next; k; k = next) { next = k->next; bury(w, k); } if (n->magic != 0x4E4F4445) return; if (!w->dead && n != t->root) say_tree(w, -458, 0, n, NULL, (Spot){0, 0}); if (t->drop == n) t->drop = NULL; if (t->held == n) t->held = NULL; if (t->edited == n) t->edited = NULL; free(n->text); n->magic = 0; mem_free(n);
}
static void cut(Window *w, Node *n) {
  Tree *t = w->data; if (n == t->root) { Node *k = n->child; n->child = NULL; t->at = NULL; for (Node *next; k; k = next) { next = k->next; bury(w, k); } fit(w); return; }
  Node *in = NULL, *b = before(n), *other = n->next ? n->next : b ? b : n->up == t->root ? NULL : n->up; for (Node *k = t->at; k; k = k->up) if (k == n) in = n; if (in) { choose(w, other, 0); if (w->dead || n->magic != 0x4E4F4445) return; if (t->at != other) t->at = NULL; b = before(n); }
  if (b) b->next = n->next; else n->up->child = n->next; if (!n->up->child) n->up->state &= ~(u32)OPEN; n->next = NULL; bury(w, n); fit(w);
}
static void take(Tree *t, Node *n, const void *p, int wide) {
  u32 what = (u32)get(p, ITEM, 0); u64 s = get(p, ITEM, 4); if (what & 1) { free(n->text); n->asks = is_callback(s); n->text = n->asks || !s ? NULL : wide ? dup16_of((u16 *)s) : dup16((char *)s); }
  if (what & 2) n->image = (int)get(p, ITEM, 6); if (what & 4) n->data = get(p, ITEM, 9); if (what & 8) { u32 m = (u32)get(p, ITEM, 3); n->state = (n->state & ~m) | ((u32)get(p, ITEM, 2) & m); } if (what & 0x20) n->chosen = (int)get(p, ITEM, 7); if (what & 0x40) n->kids = (int)get(p, ITEM, 8);
}
static int compare(const u16 *a, const u16 *b) { int c; return (int)((u32 WIN (*)(u32, u32, const u16 *, int, const u16 *, int))find_entry("CompareStringW", &c)->fn)(0, 1, a ? a : u"", -1, b ? b : u"", -1) - 2; }
static Node *insert(Window *w, const u8 *p, int wide) { // the item to put it in, the one before it, the new item
  Tree *t = w->data; Node *up = node(t, getp(p, 0)); u64 where = getp(p, 1); if (!up) return NULL; Node *n = need(mem_alloc(sizeof *n, 1)), **at = &up->child; n->magic = 0x4E4F4445; n->up = up; if (w->style & CHECKS) n->state = 0x1000; take(t, n, p + 2 * PSIZE, wide);
  u32 v = (u32)where; if (v == 0xFFFF0001) at = &up->child; else if (v == 0xFFFF0003) while (*at && compare((*at)->text, n->text) <= 0) at = &(*at)->next; else { Node *b = v == 0xFFFF0002 || !where ? NULL : node(t, where); if (b && b != t->root && b->up == up) at = &b->next; else while (*at) at = &(*at)->next; }
  n->next = *at; *at = n; if (n->state & CHOSEN) n->state &= ~(u32)CHOSEN; if (!w->no_redraw && !t->busy) { t->n = -1; invalidate(w, NULL, 1); } return n; // the bars are set before the next painting, so that adding thousands stays fast
}
static void sort(Window *w, Node *up, u64 fn, u64 data, int deep) {
  int n = 0; for (Node *k = up->child; k; k = k->next) n++; if (n < 2) return; Node **v = need(malloc((size_t)n * 2 * sizeof *v)), **o = v + n; n = 0; for (Node *k = up->child; k; k = k->next) v[n++] = k;
  for (int step = 1; step < n; step *= 2) { for (int i = 0; i < n; i += 2 * step) { int a = i, b = i + step < n ? i + step : n, ae = b, be = i + 2 * step < n ? i + 2 * step : n, k = i; while (a < ae || b < be) o[k++] = b >= be || (a < ae && (fn ? (i32)CALL(fn, v[a]->data, v[b]->data, data) : compare(v[a]->text, v[b]->text)) <= 0) ? v[a++] : v[b++]; } memcpy(v, o, (size_t)n * sizeof *v); }
  for (int i = 0; i < n; i++) v[i]->next = i + 1 < n ? v[i + 1] : NULL; up->child = v[0]; free(v); if (deep) for (Node *k = up->child; k; k = k->next) sort(w, k, fn, data, 1); fit(w);
}

// Changing a name in place: a text field over the item. Its procedure is ours, with Enter and Escape added.
static u64 say_name(Window *w, i32 code, Node *n, const u16 *text) { Tree *t = w->data; u8 b[64] = {0}; put_item(t, b, n, 5); u16 *s = text ? give16_of(text) : NULL; set(b, ITEM, 4, (u64)s); if (s) set(b, ITEM, 5, wlen(s) + 1); u64 r = tell_parent(w, code, b, item_size()); if (s) mem_free(s); return r; }
static void end_edit(Window *w, int keep) {
  Tree *t = w->data; Window *e = t->edit; Node *n = t->edited; if (!e) return; t->edit = NULL; t->edited = NULL; u16 *full = NULL; if (keep) { size_t k = (size_t)tell(e, WM_GETTEXTLENGTH, 0, 0) + 1; u16 *got = need(mem_alloc(k * 2, 1)); tell(e, WM_GETTEXT, k, (u64)got); full = dup16_of(got); mem_free(got); }
  int focus = GetFocus_() == ME(e); destroy(e); if (focus && !w->dead) SetFocus_(ME(w)); if (!w->dead && n && say_name(w, -460, n, full) && full && n->magic == 0x4E4F4445) { free(n->text); n->text = full; full = NULL; } free(full); if (!w->dead) fit(w);
}
static Window *edit(Window *w, Node *n) {
  Tree *t = w->data; end_edit(w, 0); if (w->dead || !n || n == t->root) return NULL; see(w, n); if (say_name(w, -459, n, n->text)) return NULL; if (w->dead || n->magic != 0x4E4F4445) return NULL; Box b = line_of(w, n, 1), c = client(w); int right = b.r + 40; if (right > c.r) right = c.r; if (right < b.l + 60) right = b.l + 60;
  Window *e = create_window(0, u"-treename", n->text ? n->text : u"", 0x40800080 | VISIBLE, b.l, b.t, right - b.l, t->high, w->handle, 1, 0, 0, 1); if (!e) return NULL; t->edit = e; t->edited = n; tell(e, WM_SETFONT, letters_of(w), 0); SetFocus_(ME(e)); tell(e, 0xB1, 0, is32 ? 0xFFFFFFFF : ~0ull); return e;
}
static u64 WIN tree_name_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; if (msg == WM_KEYDOWN && (wp == 13 || wp == 27) && w->parent) { post(w->parent, 0x1116, wp == 27, 0); return 0; } if (msg == WM_CHAR && (wp == 13 || wp == 27)) return 0; if (msg == WM_GETDLGCODE) return 0x8D; return call_proc(w, own_proc("-edit"), msg, wp, lp, 1, 1);
}

static void paint_tree(Window *w, H dc) {
  Tree *t = w->data; Box c = client(w); u32 back = t->back != ~0u ? t->back : 0xFFFFFF, color = t->color != ~0u ? t->color : sys_color(8); fill(dc, &c, back); SelectObject_(dc, (H)(u64)letters_of(w)); SetBkMode_(dc, 1); int focus = GetFocus_() == ME(w) || t->edit, y = 0, cx = 0, cy = 0, sx = 0, sy = 0; images_size(t->images, &cx, &cy); images_size(t->states, &sx, &sy);
  for (Node *n = row(t, t->top); n && y < c.b; n = after(t, n), y += t->high) {
    ask(w, n); if (w->dead || n->magic != 0x4E4F4445) return; Places p = places(w, n); int mid = y + t->high / 2, on = n->state & CHOSEN && (focus || w->style & SHOW_ALWAYS), lit = n == t->drop || n->state & DROPPED; u32 mark = focus || lit ? BLUE : 0xD9D9D9; Box all = {0, y, c.r, y + t->high};
    if ((on || lit) && w->style & FULL_ROW) fill(dc, &all, mark);
    if (w->style & LINES) { Node *k = n; for (int x = p.button + t->indent / 2 - 1; k && k != t->root; k = k->up, x -= t->indent) { if (k->up == t->root && !(w->style & ROOT_LINES)) break; if (k == n) { hline(dc, x, mid, t->indent / 2, 0xC8C8C8); vline(dc, x, y, t->high / 2, 0xC8C8C8); } if (k->next) vline(dc, x, y, t->high, 0xC8C8C8); } }
    if (w->style & BUTTONS && (n->child || n->kids > 0) && (depth(n) || w->style & ROOT_LINES)) { int x = p.button + t->indent / 2 - 5; Box b = {x, mid - 4, x + 9, mid + 5}; fill(dc, &b, 0xFFFFFF); frame(dc, &b, 0x919191); hline(dc, x + 2, mid, 5, 0x404040); if (!(n->state & OPEN)) vline(dc, x + 4, mid - 2, 5, 0x404040); }
    int st = (int)(n->state >> 12 & 15); if (st && sx) draw_image(t->states, st, dc, p.state, y + (t->high - sy) / 2, 0); else if (st && w->style & CHECKS) draw_check(dc, p.state + 1, mid - 6, 0, st == 2, 0); if (cx) draw_image(t->images, n->state & CHOSEN ? n->chosen : n->image, dc, p.image, y + (t->high - cy) / 2, 0);
    if (!n->text || n == t->edited) continue; Box b = {p.text, y, p.end, y + t->high}; if ((on || lit) && !(w->style & FULL_ROW)) fill(dc, &b, mark); SetTextColor_(dc, (on && focus) || lit ? 0xFFFFFF : on ? 0 : w->style & DISABLED ? GRAY : color); b.l += 2; b.r += 40; draw_text(dc, n->text, -1, &b, ONE_LINE | VCENTER | NO_PREFIX); if (n->state & BOLD) { b.l++; draw_text(dc, n->text, -1, &b, ONE_LINE | VCENTER | NO_PREFIX); }
  }
}
static u64 WIN tree_proc(H h, u32 msg, u64 wp, u64 lp) { // shortcut: no custom drawing by the program
  Window *w = window((u64)h); if (!w) return 0; Tree *t = w->data; if (msg == WM_CREATE) { t = w->data = need(calloc(1, sizeof *t)); t->root = need(mem_alloc(sizeof(Node), 1)); t->root->magic = 0x4E4F4445; t->indent = 19; t->color = t->back = ~0u; w->style &= ~0x300000u; fit(w); return 0; } if (!t) return DefWindowProcW_(h, msg, wp, lp);
  int x = (i16)lp, y = (i16)(lp >> 16); u32 where; Node *n; void *p = (void *)lp; if (t->n < 0 && msg >= WM_KEYDOWN && msg < 0x210 && msg != WM_TIMER) fit(w); if (w->dead) return 0;
  switch (msg) {
    case WM_NCDESTROY: { Node *r = t->root; t->at = t->drop = NULL; cut(w, r); free(r->text); r->magic = 0; mem_free(r); free(t); w->data = NULL; return 0; } case WM_ERASEBKGND: return 1; case WM_GETDLGCODE: return t->edit ? 4 : 0x81; case WM_ENABLE: invalidate(w, NULL, 1); return 0;
    case WM_SETFONT: w->font = (u32)wp; fit(w); return 0; case WM_GETFONT: return w->font; case WM_SIZE: fit(w); return 0; case WM_SETREDRAW: DefWindowProcW_(h, msg, wp, lp); if (wp) fit(w); return 0; case WM_SETFOCUS: case WM_KILLFOCUS: invalidate(w, NULL, 1); tell_parent(w, msg == WM_SETFOCUS ? -7 : -8, NULL, 0); return 0;
    case WM_PAINT: case 0x318: { if (t->n < 0) fit(w); u8 ps[80]; H dc = msg == WM_PAINT ? BeginPaint_(h, ps) : (H)wp; paint_tree(w, dc); if (msg == WM_PAINT) EndPaint_(h, ps); return 0; }
    case WM_VSCROLL: case WM_HSCROLL: { int v = msg == WM_VSCROLL, *at = v ? &t->top : &t->left, page = v ? client(w).b / (t->high ? t->high : 1) : client(w).r, step = v ? 1 : 16; switch (wp & 0xFFFF) { case 0: *at -= step; break; case 1: *at += step; break; case 2: *at -= page; break; case 3: *at += page; break; case 4: case 5: *at = scroll_track(w, v); break; case 6: *at = 0; break; case 7: *at = v ? t->n : t->wide; break; } end_edit(w, 1); if (!w->dead) fit(w); return 0; }
    case WM_MOUSEWHEEL: t->top -= (i16)(wp >> 16) / 40; end_edit(w, 1); if (!w->dead) fit(w); return 0;
    case WM_COMMAND: if (t->edit && (u32)lp == t->edit->handle && (wp >> 16 & 0xFFFF) == 0x200) post(w, 0x1116, 0, 0); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case 0x204:
      end_edit(w, 1); if (w->dead) return 0; SetFocus_(h); if (w->dead) return 0; n = hit(w, x, y, &where); t->held = NULL; if (n && where == 0x10 && msg != 0x204) { unfold(w, n, 3, 1); return 0; }
      if (n && where == 0x40 && w->style & CHECKS && msg != 0x204) { n->state = (n->state & ~0xF000u) | ((n->state >> 12 & 15) == 2 ? 0x1000 : 0x2000); invalidate(w, NULL, 1); return 0; }
      if (msg == 0x204) { t->held = n; t->pressed = (Spot){x, y}; return 0; } if (n && (where & 0x46 || w->style & FULL_ROW)) { if (msg == WM_LBUTTONDOWN) { t->held = n; t->pressed = (Spot){x, y}; } choose(w, n, 1); if (w->dead) return 0; }
      if (msg == WM_LBUTTONDBLCLK) { u64 r = tell_parent(w, -3, NULL, 0); if (!w->dead && !r && n && n->magic == 0x4E4F4445 && where & 6) unfold(w, n, 3, 1); } return 0;
    case WM_MOUSEMOVE: if (t->held && wp & 1 && (abs(x - t->pressed.x) > 4 || abs(y - t->pressed.y) > 4)) { n = t->held; t->held = NULL; if (!(w->style & NO_DRAG)) say_tree(w, -456, 0, NULL, n, t->pressed); } return 0;
    case WM_LBUTTONUP: t->held = NULL; tell_parent(w, -2, NULL, 0); return 0; case 0x205: t->held = NULL; if (tell_parent(w, -5, NULL, 0) || w->dead) return 0; return DefWindowProcW_(h, msg, wp, lp);
    case WM_KEYDOWN: {
      u8 k[6]; u16 key = (u16)wp; memset(k, 0, 6); memcpy(k, &key, 2); if (tell_parent(w, -412, k, 6) && wp >= 32 && wp > 40) return 0; if (w->dead) return 0; int i = row_of(t, t->at), page = client(w).b / (t->high ? t->high : 1); n = t->at;
      switch (wp) {
        case 38: i--; break; case 40: i++; break; case 33: i -= page; break; case 34: i += page; break; case 36: i = 0; break; case 35: i = t->n - 1; break; case 8: if (n && n->up != t->root) choose(w, n->up, 2); return 0; case 13: tell_parent(w, -4, NULL, 0); return 0; case 113: if (n && w->style & EDITS) edit(w, n); return 0;
        case 37: case 0x6D: if (n && is_open(t, n) && n->child) unfold(w, n, 1, 1); else if (n && wp == 37 && n->up != t->root) choose(w, n->up, 2); return 0; case 39: case 0x6B: if (n && !is_open(t, n)) unfold(w, n, 2, 1); else if (n && wp == 39 && n->child) choose(w, n->child, 2); return 0;
        case 32: if (n && w->style & CHECKS) { n->state = (n->state & ~0xF000u) | ((n->state >> 12 & 15) == 2 ? 0x1000 : 0x2000); invalidate(w, NULL, 1); } return 0; default: return 0; }
      if (i > t->n - 1) i = t->n - 1; if (i < 0) i = 0; n = row(t, i); if (n) choose(w, n, 2); return 0; }
    case WM_CHAR: if (wp > 32) { u16 c = (u16)(wp | (wp < 128 && wp >= 'A' && wp <= 'Z' ? 32 : 0)); Node *from = t->at ? after(t, t->at) : NULL; for (int turn = 0; turn < 2; turn++, from = NULL) for (n = from ? from : t->root->child; n; n = after(t, n)) if (n->text && (*n->text == c || (*n->text >= 'A' && *n->text <= 'Z' && (*n->text | 32) == c))) { choose(w, n, 2); return 0; } } return 0;
    case 0x1100: case 0x1132: return (u64)insert(w, p, msg == 0x1132); case 0x1101: n = node(t, lp); if (n) cut(w, n); return n != NULL; case 0x1102: n = node(t, lp); if (!n) return 0; { int r = unfold(w, n, (u32)wp, 0); if (r && wp & 0x8000 && !w->dead) { while (n->child) cut(w, n->child); n->state &= ~(u32)WAS_OPEN; } return (u64)r; }
    case 0x1104: { if (t->n < 0) fit(w); n = node(t, getp(p, 0)); if (!n || n == t->root || row_of(t, n) < 0) return 0; *(Box *)lp = line_of(w, n, wp & 1); return ((Box *)lp)->b > 0 && ((Box *)lp)->t < client(w).b; }
    case 0x1105: { u64 all = 0; for (n = t->root->child; n;) { all++; if (n->child) n = n->child; else { while (n && !n->next) n = n->up; n = n ? n->next : NULL; } } return all; } case 0x1106: return (u64)t->indent; case 0x1107: t->indent = (int)wp < 5 ? 5 : (int)wp; fit(w); return 0; case 0x1108: return wp == 2 ? t->states : t->images; case 0x1109: { u64 old = wp == 2 ? t->states : t->images; if (wp == 2) t->states = lp; else t->images = lp; fit(w); return old; }
    case 0x110A: { n = node(t, lp); switch (wp) { case 0: return (u64)t->root->child; case 5: if (t->n < 0) fit(w); return (u64)row(t, t->top); case 8: return (u64)t->drop; case 9: return (u64)t->at; case 10: return (u64)row(t, rows(t) - 1); } if (!n) return 0; switch (wp) { case 1: return (u64)n->next; case 2: return n == t->root ? 0 : (u64)before(n); case 3: return n->up ? handle(t, n->up) : 0; case 4: return (u64)n->child; case 6: return (u64)after(t, n); case 7: { int i = row_of(t, n); return i > 0 ? (u64)row(t, i - 1) : 0; } } return 0; }
    case 0x110B: n = lp ? node(t, lp) : NULL; if (lp && !n) return 0; if (n == t->root) n = NULL; if (wp & 8 && !(wp & 1)) { t->drop = n; invalidate(w, NULL, 1); return 1; } if (wp == 5) { if (n) { see(w, n); t->top = row_of(t, n); fit(w); } return 1; } return (u64)choose(w, n, 0);
    case 0x110C: case 0x113E: { n = node(t, get(p, ITEM, 1)); if (!n || n == t->root) return 0; u32 what = (u32)get(p, ITEM, 0), cap = (u32)get(p, ITEM, 5); u64 out = get(p, ITEM, 4); if (what & 0x63) ask(w, n); if (w->dead) return 0; if (what & 1 && out && cap) { const u16 *s = n->text ? n->text : u""; if (msg == 0x110C) { char *a = dup8(s); strlcpy((char *)out, a, cap); free(a); } else { size_t k = wlen(s); if (k >= cap) k = cap - 1; memcpy((void *)out, s, k * 2); ((u16 *)out)[k] = 0; } }
      if (what & 2) set(p, ITEM, 6, (u32)n->image); if (what & 4) set(p, ITEM, 9, n->data); if (what & 8) set(p, ITEM, 2, n->state); if (what & 0x20) set(p, ITEM, 7, (u32)n->chosen); if (what & 0x40) set(p, ITEM, 8, (u32)(n->child || n->kids > 0)); return 1; }
    case 0x110D: case 0x113F: n = node(t, get(p, ITEM, 1)); if (!n || n == t->root) return 0; take(t, n, p, msg == 0x113F); t->n = -1; invalidate(w, NULL, 1); return 1; case 0x1127: n = node(t, wp); return n ? n->state & (u32)lp : 0;
    case 0x110E: case 0x1141: { Window *e = edit(w, node(t, lp)); return e ? e->handle : 0; } case 0x110F: return t->edit ? t->edit->handle : 0; case 0x1116: end_edit(w, !wp); return 1; case 0x1110: return (u64)(client(w).b / (t->high ? t->high : 1)); case 0x1111: { static const char k[] = "iiip"; if (t->n < 0) fit(w); n = hit(w, (i32)get(p, k, 0), (i32)get(p, k, 1), &where); set(p, k, 2, where); set(p, k, 3, (u64)n); return (u64)n; }
    case 0x1112: return 0; case 0x1113: n = node(t, lp); if (n) sort(w, n, 0, 0, wp != 0); return n != NULL; case 0x1115: n = node(t, getp(p, 0)); if (n) sort(w, n, getp(p, 1), getp(p, 2), wp != 0); return n != NULL; case 0x1114: n = node(t, lp); if (n && n != t->root) see(w, n); return 0; case 0x1118: { u64 old = t->tips; t->tips = wp; return old; } case 0x1119: return t->tips;
    case 0x111B: { int old = t->high; t->own_high = (i32)wp > 0 ? (int)wp : 0; fit(w); return (u64)old; } case 0x111C: return (u64)t->high; case 0x111D: { u32 old = t->back; t->back = (u32)lp; invalidate(w, NULL, 1); return old; } case 0x111E: { u32 old = t->color; t->color = (u32)lp; invalidate(w, NULL, 1); return old; } case 0x111F: return t->back; case 0x1120: return t->color; case 0x112C: case 0x112D: case 0x111A: case 0x1125: case 0x1128: case 0x1129: case 0x113A: return 0; case 0x2005: return 1; case 0x2006: return 1;
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- hints ----------
typedef struct { u32 flags; u64 h, id, inst, data; Box r; u16 *text; int asks; } Tool; // flags: 1 id is a window, and all of it counts. 0x20 the program places the hint itself
typedef struct Tips { struct Tips *next; Window *w; Tool *v; int n, off, wide, shown; u32 back, color; Spot at; u16 *title; } Tips; static Tips *all_tips; static u32 bar_tips; // ui guards the list. bar_tips: the window for toolbars and tabs, which ask their parent
static struct { u32 tip, over; u64 id; Box r; int tool, shown; u64 since; } now; // what the mouse rests on: tool is a number in the list, or -1 for a button of a bar
static const char TOOLINFO[] = "iippiiiippp"; // size, flags, window, id, box, instance, text, number
static void hide_hint(void) { Window *w = window(now.tip); now.over = 0; if (!w) return; KillTimer_(ME(w), 1); if (now.shown) { now.shown = 0; show(w, 0); } }
static u16 *ask_hint(Window *to, u32 from, u64 id, u32 flags, u64 data) { // the text that a program gives for one tool. The caller frees it
  static const char k[] = "ppip"; u8 *p = need(mem_alloc(256, 1)); set(p, k, 0, from); set(p, k, 1, id); set(p, k, 2, (u32)-530); u32 text = place_of(k, 3), room = text + PSIZE, inst = room + 160, fl = inst + PSIZE; putp(p + text, 0, (u64)(p + room)); *(u32 *)(p + fl) = flags; putp(p + ((fl + 4 + PSIZE - 1) & ~(PSIZE - 1)), 0, data);
  Window *w = to; tell(w, WM_NOTIFY, id, (u64)p); u64 s = getp(p + text, 0), in = getp(p + inst, 0); u16 *r = !s ? NULL : s < 0x10000 ? resource_text(in, (u32)s) : dup16_of((u16 *)s); mem_free(p); if (r && !*r) { free(r); r = NULL; } return r;
}
static void show_hint(Window *w, Tips *t, const u16 *text, Spot at) {
  set_text(w, text); Box b = {0, 0, t->wide > 0 ? t->wide : 600, 0}; H dc = CreateCompatibleDC_(NULL); SelectObject_(dc, (H)(u64)letters_of(w)); draw_text(dc, text, -1, &b, MEASURE | WRAP | NO_PREFIX); DeleteDC_(dc); int cx = b.r - b.l + 13, cy = b.b - b.t + 7; Box s = mac_screen(1); if (at.x + cx > s.r) at.x = s.r - cx; if (at.y + cy > s.b) at.y -= cy + 24; if (at.x < s.l) at.x = s.l;
  set_position(w, 0, at.x, at.y, cx, cy, 0x10); show(w, 1); invalidate(w, NULL, 1); now.shown = 1;
}
void hint_mouse(Window *w, u32 msg, int x, int y) { // before the program sees the mouse. x, y: in the client area of w
  if (msg != WM_MOUSEMOVE) { hide_hint(); return; } if (w->handle == now.over && x >= now.r.l && x < now.r.r && y >= now.r.t && y < now.r.b) return; hide_hint(); u64 id = 0; Box r = client(w); u32 tip = 0; int tool = -1;
  if (hint_of(w, x, y, &id, &r)) { if (!window(bar_tips)) { Window *n = create_window(0x080000A8, u"tooltips_class32", NULL, 0x80000000, 0, 0, 10, 10, top_of(w)->handle, 0, 0, 0, 1); bar_tips = n ? n->handle : 0; } tip = bar_tips; }
  LOCK(); for (Tips *t = all_tips; t && !tip; t = t->next) if (!t->off && t->w->q == w->q) for (int i = t->n - 1; i >= 0 && !tip; i--) { Tool *k = &t->v[i]; if (k->flags & 0x20) continue; if (k->flags & 1 ? k->id == w->handle : k->h == w->handle && x >= k->r.l && x < k->r.r && y >= k->r.t && y < k->r.b) { tip = t->w->handle; tool = i; id = k->id; if (!(k->flags & 1)) r = k->r; } } UNLOCK();
  if (!tip) return; now.tip = tip; now.over = w->handle; now.id = id; now.r = r; now.tool = tool; now.since = 0; SetTimer_((H)(u64)tip, 1, 500, NULL);
}
static void hint_time(Window *w, Tips *t) { // the mouse rests, or may have gone
  Window *o = window(now.over); Spot m = mac_mouse(); if (!o || now.tip != w->handle) { KillTimer_(ME(w), 1); return; } Spot s = on_screen(o); int in = m.x >= s.x + now.r.l && m.x < s.x + now.r.r && m.y >= s.y + now.r.t && m.y < s.y + now.r.b; if (!in || (now.shown && now.since++ > 40)) { u32 over = now.over; Box r = now.r; hide_hint(); if (in) { now.over = over; now.r = r; } return; } if (now.shown) return; // it goes after 8 seconds, and does not come back on the same place
  u16 *text = NULL; if (now.tool < 0) text = o->parent ? ask_hint(o->parent, w->handle, now.id, 0, 0) : NULL; else if (now.tool < t->n) { Tool *k = &t->v[now.tool]; Window *to = window(k->h); text = k->asks ? to ? ask_hint(to, w->handle, k->id, k->flags, k->data) : NULL : k->text ? dup16_of(k->text) : NULL; } if (w->dead) { free(text); return; } SetTimer_(ME(w), 1, 200, NULL); if (text && *text) show_hint(w, t, text, (Spot){m.x, m.y + 20}); else KillTimer_(ME(w), 1); free(text);
}
static int find_tool(Tips *t, const void *p) { u64 h = get(p, TOOLINFO, 2), id = get(p, TOOLINFO, 3); for (int i = 0; i < t->n; i++) if (t->v[i].h == h && t->v[i].id == id) return i; return -1; }
static void take_text(Tool *k, const void *p, int wide) { u64 s = get(p, TOOLINFO, 9), inst = get(p, TOOLINFO, 8); free(k->text); k->asks = is_callback(s); k->text = k->asks || !s ? NULL : s < 0x10000 ? resource_text(inst, (u32)s) : wide ? dup16_of((u16 *)s) : dup16((char *)s); }
static void take_tool(Tool *k, const void *p, int wide) { k->flags = (u32)get(p, TOOLINFO, 1); k->h = get(p, TOOLINFO, 2); k->id = get(p, TOOLINFO, 3); for (int i = 0; i < 4; i++) ((i32 *)&k->r)[i] = (i32)get(p, TOOLINFO, 4 + i); k->data = (u32)get(p, TOOLINFO, 0) >= place_of(TOOLINFO, 10) + PSIZE ? get(p, TOOLINFO, 10) : 0; take_text(k, p, wide); }
static u64 WIN tips_proc(H h, u32 msg, u64 wp, u64 lp) { // shortcut: always one plain box, without a title or a balloon
  Window *w = window((u64)h); if (!w) return 0; Tips *t = w->data; if (msg == WM_CREATE) { t = w->data = need(calloc(1, sizeof *t)); t->w = w; t->back = 0xFFFFFF; t->color = 0x575757; w->style = (w->style | 0x80000000) & ~0xC00000u; w->ex |= 0x080000A8; LOCK(); t->next = all_tips; all_tips = t; UNLOCK(); return 0; } if (!t) return DefWindowProcW_(h, msg, wp, lp); int i; const void *p = (void *)lp;
  switch (msg) {
    case WM_NCDESTROY: LOCK(); for (Tips **k = &all_tips; *k; k = &(*k)->next) if (*k == t) { *k = t->next; break; } UNLOCK(); for (i = 0; i < t->n; i++) free(t->v[i].text); free(t->v); free(t); w->data = NULL; return 0; case WM_ERASEBKGND: return 1; case WM_TIMER: hint_time(w, t); return 0;
    case WM_SETFONT: w->font = (u32)wp; return 0; case WM_GETFONT: return w->font; case WM_PAINT: { u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w); fill(dc, &b, t->back); frame(dc, &b, 0xCCCCCC); b.l += 6; b.t += 3; b.r -= 4; SetTextColor_(dc, t->color); SetBkMode_(dc, 1); SelectObject_(dc, (H)(u64)letters_of(w)); if (w->text) draw_text(dc, w->text, -1, &b, WRAP | NO_PREFIX); EndPaint_(h, ps); return 0; }
    case 0x401: t->off = !wp; if (t->off && now.tip == w->handle) hide_hint(); return 0; case 0x404: case 0x432: i = find_tool(t, p); if (i < 0) { LOCK(); t->v = need(realloc(t->v, (size_t)(t->n + 1) * sizeof *t->v)); i = t->n; t->v[i] = (Tool){0}; t->n++; UNLOCK(); } take_tool(&t->v[i], p, msg == 0x432); return 1;
    case 0x405: case 0x433: i = find_tool(t, p); if (i < 0) return 0; if (now.tip == w->handle) hide_hint(); LOCK(); free(t->v[i].text); memmove(t->v + i, t->v + i + 1, (size_t)(t->n - i - 1) * sizeof *t->v); t->n--; UNLOCK(); return 0; case 0x406: case 0x434: i = find_tool(t, p); if (i >= 0) for (int k = 0; k < 4; k++) ((i32 *)&t->v[i].r)[k] = (i32)get(p, TOOLINFO, 4 + k); return 0;
    case 0x409: case 0x436: i = find_tool(t, p); if (i >= 0) take_tool(&t->v[i], p, msg == 0x436); return 0; case 0x40C: case 0x439: i = find_tool(t, p); if (i >= 0) take_text(&t->v[i], p, msg == 0x439); if (i >= 0 && now.shown && now.tip == w->handle && now.tool == i && t->v[i].text) show_hint(w, t, t->v[i].text, (Spot){w->r.l, w->r.t}); return 0; case 0x408: case 0x435: i = find_tool(t, p); return i >= 0; case 0x40D: return (u64)t->n;
    case 0x411: i = find_tool(t, p); if (!wp) { if (now.tip == w->handle) hide_hint(); show(w, 0); } else if (i >= 0 && t->v[i].text) { now.tip = w->handle; show_hint(w, t, t->v[i].text, t->at); } return 0; case 0x412: t->at = (Spot){(i16)lp, (i16)(lp >> 16)}; if (w->style & VISIBLE) set_position(w, 0, t->at.x, t->at.y, 0, 0, 1 | 4 | 0x10); return 0;
    case 0x413: t->back = (u32)wp; return 0; case 0x414: t->color = (u32)wp; return 0; case 0x416: return t->back; case 0x417: return t->color; case 0x418: { int old = t->wide ? t->wide : -1; t->wide = (i32)lp; return (u64)(i64)old; } case 0x419: return (u64)(i64)(t->wide ? t->wide : -1); case 0x41C: if (now.tip == w->handle) hide_hint(); return 0; case 0x420: case 0x421: return 1; case 0x2005: return 1;
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

void trees_init(void) { builtin_class("SysTreeView32", "-tree", 8, 0); builtin_class("-treename", "-treename", 8, 0)->cursor = 0x09007F01; builtin_class("tooltips_class32", "-tips", 0, 0); }
const Export tree_exports[] = {{"-tree", (void *)tree_proc, "tree_proc"}, {"-treename", (void *)tree_name_proc, "tree_name_proc"}, {"-tips", (void *)tips_proc, "tips_proc"}, {NULL, NULL, NULL}};
