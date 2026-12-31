// COMCTL32's bars: tabs, toolbars, the holder of toolbars and the status bar. Also scroll bars of any window, and "subclassing", which puts a program's procedure before ours.
#include "ui.h"
#define ME(h) ((H)(u64)(h)->handle)
enum { CENTER = 1, VCENTER = 4, ONE_LINE = 0x20, NO_PREFIX = 0x800, ELLIPSIS = 0x8000 }; // for draw_text()
enum { PRINT = 0x318 }; // WM_PRINTCLIENT: paint into the DC in the first value
static const u32 GRAY = 0x6D6D6D, EDGE = 0xD9D9D9; // 0xBBGGRR
static u32 letters_of(Window *w) { return w->font ? w->font : default_font(); }
static u64 notify(Window *w, i32 code, const u32 *more, int n) { // WM_NOTIFY: window, id, code, and more numbers behind that
  if (!w->parent) return 0; static const char k[] = "ppi"; u8 *p = need(mem_alloc(128, 1)); set(p, k, 0, w->handle); set(p, k, 1, w->id); set(p, k, 2, (u32)code); if (n) memcpy(p + (is32 ? 12 : 24), more, (size_t)n * 4); u64 r = tell(w->parent, WM_NOTIFY, w->id, (u64)p); mem_free(p); return r;
}
static void dock(Window *w, int high, int bottom) { // bars place themselves at an edge of their parent, unless their style says no
  if (!w->parent || w->style & 4) return; Box p = client(w->parent); int free_place = w->style & 8; move_window(w, free_place ? w->r.l : 0, free_place ? w->r.t : bottom ? p.b - high : 0, free_place ? w->r.r - w->r.l : p.r, high);
}

// ---------- subclassing ----------
typedef struct Sub { struct Sub *next; u64 fn, id, data; int gone; } Sub; typedef struct Run { struct Run *up; Window *w; Sub *at; } Run; static _Thread_local Run *running;
static u64 go_on(Window *w, Sub *s, u32 msg, u64 wp, u64 lp) { // the next procedure in the row, and after them the window's own
  while (s && s->gone) s = s->next; if (!s) return call_proc(w, w->under, msg, wp, lp, 1, w->under_wide); Run r = {running, w, s}; running = &r; u64 v = CALL(s->fn, w->handle, msg, wp, lp, s->id, s->data); running = r.up; return is32 ? (u64)(i64)(i32)v : v;
}
static u64 WIN subclass_proc(H h, u32 msg, u64 wp, u64 lp) { Window *w = window((u64)h); return w ? go_on(w, w->subs, msg, wp, lp) : 0; }
static u64 WIN DefSubclassProc_(H h, u32 msg, u64 wp, u64 lp) { Window *w = window((u64)h); if (!w) return 0; Run *r = running; while (r && r->w != w) r = r->up; return go_on(w, r ? r->at->next : NULL, msg, wp, lp); }
static Sub *sub_of(Window *w, u64 fn, u64 id) { Sub *s = w ? w->subs : NULL; while (s && (s->gone || s->fn != fn || s->id != id)) s = s->next; return s; }
static u32 WIN SetWindowSubclass_(H h, void *fn, u64 id, u64 data) {
  Window *w = window((u64)h); if (!w || !fn) return 0; Sub *s = sub_of(w, (u64)fn, id); if (s) { s->data = data; return 1; } s = need(calloc(1, sizeof *s)); *s = (Sub){w->subs, (u64)fn, id, data, 0};
  if (!w->subs) { w->under = w->proc; w->under_wide = w->wide; w->proc = own_proc("-subclass"); w->wide = 1; } w->subs = s; return 1;
}
static u32 WIN RemoveWindowSubclass_(H h, void *fn, u64 id) { Sub *s = sub_of(window((u64)h), (u64)fn, id); if (s) s->gone = 1; return s != NULL; } // shortcut: its few bytes stay, because it may be running just now
static u32 WIN GetWindowSubclass_(H h, void *fn, u64 id, u64 *data) { Sub *s = sub_of(window((u64)h), (u64)fn, id); if (data) putp(data, 0, s ? s->data : 0); return s != NULL; }

// ---------- scroll bars of a window ----------
typedef struct Scroll { int lo, hi, page, at, track, always; } Scroll; // two for each window: across and down
static const u32 BAR[] = {0x100000, 0x200000};
static int thumb(const Scroll *s, int room, int *size) { i64 all = (i64)s->hi - s->lo + 1, page = s->page > 0 ? s->page : 1; if (all <= page || room < 20) { *size = 0; return 0; } int n = (int)(room * page / all); if (n < 20) n = 20; *size = n; return (int)((i64)(room - n) * (s->track - s->lo) / (all - page)); }
void scroll_draw(Window *w) {
  if (!w->parent || !(w->style & 0x300000) || !visible(w)) return; Box e = edges(w->style, w->ex, 0), c = client(w); int x = w->r.l + e.l, y = w->r.t + e.t, d = is_dark(w); u32 under = d ? 0x2B2B2B : 0xF0F0F0; H dc = new_dc(w->parent, NULL, 1);
  for (int v = 0; v < 2; v++) if (w->style & BAR[v]) { int size, at = thumb(&w->scroll[v], v ? c.b : c.r, &size); Box b = v ? (Box){x + c.r, y, x + c.r + 17, y + c.b} : (Box){x, y + c.b, x + c.r, y + c.b + 17}; fill(dc, &b, under); if (size) { Box t = v ? (Box){b.l + 3, y + at, b.r - 3, y + at + size} : (Box){x + at, b.t + 3, x + at + size, b.b - 3}; fill(dc, &t, w->hold == v + 1 ? 0xA6A6A6 : d ? 0x6B6B6B : 0xCDCDCD); } }
  if ((w->style & 0x300000) == 0x300000) { Box b = {x + c.r, y + c.b, x + c.r + 17, y + c.b + 17}; fill(dc, &b, under); } DeleteDC_(dc);
}
static Scroll *scroll_of(Window *w, int v) { if (!w || v < 0 || v > 1) return NULL; if (!w->scroll) { w->scroll = need(calloc(2, sizeof(Scroll))); w->scroll[0].hi = w->scroll[1].hi = 100; } return &w->scroll[v]; }
static void bar_on(Window *w, int v, int on) { if (on == !!(w->style & BAR[v])) return; w->style ^= BAR[v]; set_position(w, 0, 0, 0, 0, 0, 1 | 2 | 4 | 0x10 | 0x20); if (!w->dead) invalidate(w, NULL, 1); }
i32 WIN SetScrollInfo_(H h, i32 v, const i32 *p, u32 paint) { // p: size, what counts, low, high, page, place, place while dragging
  Window *w = window((u64)h); Scroll *s = scroll_of(w, v); if (!s) return 0; u32 what = (u32)p[1]; if (what & 1) { s->lo = p[2]; s->hi = p[3] < p[2] ? p[2] : p[3]; } if (what & 2) s->page = p[4]; if (what & 4) s->at = p[5]; if (what & 8) s->always = 1; else if (what & 3) s->always = 0;
  int last = s->hi - (s->page > 1 ? s->page - 1 : 0); if (s->at > last) s->at = last; if (s->at < s->lo) s->at = s->lo; if (w->hold != v + 1) s->track = s->at; if (what & 3) bar_on(w, v, s->always || last > s->lo); if (!w->dead && paint) scroll_draw(w); return s->at;
}
int scroll_track(Window *w, int v) { return scroll_of(w, v)->track; }
static u32 WIN GetScrollBarInfo_(H h, i32 which, u32 *p) { // size, box, size of the arrows, thumb from and to, 0, six states
  Window *w = window((u64)h); int v = which == -5; if (!w || (which != -5 && which != -6)) return fail(87); memset(p + 1, 0, 56); if (!(w->style & BAR[v])) { p[9] = 0x8000; return 1; } Box c = client(w); Spot s = on_screen(w); Box b = v ? (Box){s.x + c.r, s.y, s.x + c.r + 17, s.y + c.b} : (Box){s.x, s.y + c.b, s.x + c.r, s.y + c.b + 17}; memcpy(p + 1, &b, 16); int size, at = thumb(scroll_of(w, v), v ? c.b : c.r, &size); p[6] = (u32)at; p[7] = (u32)(at + size); return 1;
}
static u32 WIN GetScrollInfo_(H h, i32 v, i32 *p) { Window *w = window((u64)h); Scroll *s = scroll_of(w, v); if (!s) return 0; u32 what = (u32)p[1]; if (what & 1) { p[2] = s->lo; p[3] = s->hi; } if (what & 2) p[4] = s->page; if (what & 4) p[5] = s->at; if (what & 16) p[6] = s->track; return 1; }
static i32 WIN SetScrollPos_(H h, i32 v, i32 at, u32 paint) { Scroll *s = scroll_of(window((u64)h), v); if (!s) return 0; i32 old = s->at, p[7] = {28, 4, 0, 0, 0, at, 0}; SetScrollInfo_(h, v, p, paint); return old; } static i32 WIN GetScrollPos_(H h, i32 v) { Scroll *s = scroll_of(window((u64)h), v); return s ? s->at : 0; }
static u32 WIN SetScrollRange_(H h, i32 v, i32 lo, i32 hi, u32 paint) { i32 p[7] = {28, 1, lo, hi, 0, 0, 0}; SetScrollInfo_(h, v, p, paint); return 1; } static u32 WIN GetScrollRange_(H h, i32 v, i32 *lo, i32 *hi) { Scroll *s = scroll_of(window((u64)h), v); *lo = s ? s->lo : 0; *hi = s ? s->hi : 0; return s != NULL; }
static u32 WIN ShowScrollBar_(H h, i32 v, u32 on) { Window *w = window((u64)h); if (!w || v == 2) return 0; scroll_of(w, 0); for (int i = 0; i < 2; i++) if ((v == i || v == 3) && !w->dead) bar_on(w, i, on != 0); return 1; } static u32 WIN EnableScrollBar_(H h, u32 v, u32 how) { return 1; }
static u32 WIN ScrollWindow_(H h, i32 x, i32 y, const Box *b, const Box *clip) { Window *w = window((u64)h); if (w) invalidate(w, NULL, 1); return w != NULL; } static u32 WIN ScrollWindowEx_(H h, i32 x, i32 y, const Box *b, const Box *clip, H rgn, Box *out, u32 fl) { Window *w = window((u64)h); if (w) invalidate(w, NULL, 1); return w ? 2 : 0; } // shortcut: everything is painted again
int scroll_mouse(Window *w, u32 msg, int x, int y) { // before the program sees the mouse. 1: it was for a scroll bar. x, y: in the client area
  Box c = client(w); if (w->hold) {
    int v = w->hold - 1; Scroll *s = &w->scroll[v]; u32 to = v ? WM_VSCROLL : WM_HSCROLL; if (msg == WM_MOUSEMOVE) { int size, room = v ? c.b : c.r; thumb(s, room, &size); i64 all = (i64)s->hi - s->lo + 1 - (s->page > 0 ? s->page : 1), at = size && room > size ? s->lo + ((i64)((v ? y : x) - w->grab) * all + (room - size) / 2) / (room - size) : s->lo; if (at < s->lo) at = s->lo; if (at > s->lo + all) at = s->lo + all; if (at != s->track) { s->track = (int)at; tell(w, to, 5 | (u64)(u16)at << 16, 0); if (!w->dead) scroll_draw(w); } }
    if (msg == WM_LBUTTONUP) { int at = s->track; w->hold = 0; ReleaseCapture_(); tell(w, to, 4 | (u64)(u16)at << 16, 0); if (!w->dead) tell(w, to, 8, 0); if (!w->dead) { s->track = s->at; scroll_draw(w); } } return 1;
  }
  if (!(w->style & 0x300000) || (x >= 0 && y >= 0 && x < c.r && y < c.b)) return 0; SetCursor_((H)0x09007F00); if (msg != WM_LBUTTONDOWN && msg != WM_LBUTTONDBLCLK) return 1; int v = x >= c.r; if (x < 0 || y < 0 || (x >= c.r && y >= c.b) || !(w->style & BAR[v])) return 1;
  int size, at = thumb(&w->scroll[v], v ? c.b : c.r, &size), here = v ? y : x; if (!size) return 1; if (here >= at && here < at + size) { w->hold = v + 1; w->grab = here - at; w->scroll[v].track = w->scroll[v].at; SetCapture_(ME(w)); scroll_draw(w); return 1; }
  u32 to = v ? WM_VSCROLL : WM_HSCROLL; tell(w, to, here < at ? 2 : 3, 0); if (!w->dead) tell(w, to, 8, 0); return 1;
}

// ---------- tabs ----------
typedef struct { u16 *text; int image; u32 state; u64 data; Box r; } Tab; typedef struct { Tab *v; int n, at, wide, high, padx, pady, least; u64 images, tips; u32 ex; } Tabs; static const char TCITEM[] = "iiipiip"; // what counts, state, state mask, text, its size, picture, number
static void tabs_place(Window *w) { // shortcut: always one row at the top. When there are too many, it moves so that the chosen one shows
  Tabs *t = w->data; u32 f = letters_of(w); int high = t->high ? t->high : font_height(f) + 2 * t->pady + 2, x = 2, cx = 0, cy = 0, room = client(w).r; images_size(t->images, &cx, &cy);
  for (int i = 0; i < t->n; i++) { Tab *k = &t->v[i]; int n = k->text ? text_width(f, k->text, (int)wlen(k->text)) : 0, wide = n + 2 * t->padx + (cx && k->image >= 0 ? cx + (n ? t->padx : 0) : 0); if (wide < t->least) wide = t->least; if (t->wide && w->style & 0x400) wide = t->wide; k->r = (Box){x, 2, x + wide, 2 + high}; x += wide; }
  if (t->at >= 0 && t->at < t->n && x > room) { int off = t->v[t->at].r.r > room - 2 ? t->v[t->at].r.r - room + 2 : 0; for (int i = 0; i < t->n; i++) { t->v[i].r.l -= off; t->v[i].r.r -= off; } } invalidate(w, NULL, 1);
}
static int tab_at(Tabs *t, int x, int y) { for (int i = 0; i < t->n; i++) if (x >= t->v[i].r.l && x < t->v[i].r.r && y >= t->v[i].r.t && y < t->v[i].r.b) return i; return -1; }
static void take_tab(Tab *k, const void *p, int wide) { u32 what = (u32)get(p, TCITEM, 0); u64 s = get(p, TCITEM, 3); if (what & 1) { free(k->text); k->text = s ? wide ? dup16_of((u16 *)s) : dup16((char *)s) : NULL; } if (what & 2) k->image = (int)get(p, TCITEM, 5); if (what & 8) k->data = get(p, TCITEM, 6); if (what & 16) { u32 m = (u32)get(p, TCITEM, 2); k->state = (k->state & ~m) | ((u32)get(p, TCITEM, 1) & m); } }
static void tabs_paint(Window *w, H dc) {
  Tabs *t = w->data; Box all = client(w); int bottom = t->n ? t->v[0].r.b : 0, d = is_dark(w); u32 EDGE = d ? 0x646464 : 0xD9D9D9, plain = d ? 0x202020 : sys_color(15), chosen = d ? 0x404040 : 0xFFFFFF; fill(dc, &all, plain); SelectObject_(dc, (H)(u64)letters_of(w)); SetBkMode_(dc, 1); if (t->n) { Box p = {0, bottom, all.r, all.b}; frame(dc, &p, EDGE); }
  for (int round = 0; round < 2; round++) for (int i = 0; i < t->n; i++) { // the chosen one last, because it is a little bigger
    int on = i == t->at; if (on != round) continue; Tab *k = &t->v[i]; Box b = k->r; if (on) b = (Box){b.l - 2, b.t - 2, b.r + 2, b.b + 1}; if (b.r < 0 || b.l > all.r) continue; if (w->style & 0x2000) { fill(dc, &b, on ? chosen : plain); frame(dc, &b, EDGE); Box in = {b.l + 1, b.t + 1, b.r - 1, b.b - !on}; owner_draws(w, 101, (u32)i, (u32)on, dc, &in, k->data); if (w->dead) return; continue; }
    fill(dc, &b, on ? chosen : plain); frame(dc, &b, EDGE); if (on) hline(dc, b.l + 1, b.b - 1, b.r - b.l - 2, chosen); int cx = 0, cy = 0; images_size(t->images, &cx, &cy); Box s = {b.l + 2, b.t, b.r - 2, b.b}; if (cx && k->image >= 0) { draw_image(t->images, k->image, dc, b.l + t->padx, (b.t + b.b - cy) / 2, 0); s.l = b.l + t->padx + cx; } SetTextColor_(dc, d ? 0xE0E0E0 : 0); if (k->text) draw_text(dc, k->text, -1, &s, CENTER | VCENTER | ONE_LINE);
  }
}
static u64 WIN tabs_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; Tabs *t = w->data; if (msg == WM_CREATE) { t = w->data = need(calloc(1, sizeof *t)); t->at = -1; t->padx = 6; t->pady = 3; return 0; } if (!t) return DefWindowProcW_(h, msg, wp, lp); int i = (i32)wp, there = i >= 0 && i < t->n, x = (i16)lp, y = (i16)(lp >> 16); const void *p = (void *)lp;
  switch (msg) {
    case WM_NCDESTROY: for (int k = 0; k < t->n; k++) free(t->v[k].text); free(t->v); free(t); w->data = NULL; return 0; case WM_SETFONT: w->font = (u32)wp; tabs_place(w); return 0; case WM_GETFONT: return w->font; case WM_SIZE: tabs_place(w); return 0; case WM_ERASEBKGND: return 1; case WM_GETDLGCODE: return 0x81;
    case WM_PAINT: case PRINT: { u8 ps[80]; H dc = msg == PRINT ? (H)wp : BeginPaint_(h, ps); tabs_paint(w, dc); if (msg == WM_PAINT) EndPaint_(h, ps); return 0; }
    case WM_LBUTTONDOWN: { int k = tab_at(t, x, y); if (k < 0 || k == t->at) return 0; if (notify(w, -552, NULL, 0) || w->dead) return 0; t->at = k; tabs_place(w); notify(w, -551, NULL, 0); return 0; } case WM_LBUTTONUP: notify(w, -2, NULL, 0); return 0; case 0x205: notify(w, -5, NULL, 0); return DefWindowProcW_(h, msg, wp, lp);
    case WM_KEYDOWN: { int k = t->at + (wp == 39) - (wp == 37); if (k == t->at || k < 0 || k >= t->n || notify(w, -552, NULL, 0) || w->dead) return 0; t->at = k; tabs_place(w); notify(w, -551, NULL, 0); return 0; }
    case 0x133E: case 0x1307: { if (i < 0 || i > t->n) i = t->n; t->v = need(realloc(t->v, (size_t)(t->n + 1) * sizeof *t->v)); memmove(t->v + i + 1, t->v + i, (size_t)(t->n - i) * sizeof *t->v); t->n++; t->v[i] = (Tab){.image = -1}; take_tab(&t->v[i], p, msg == 0x133E); if (t->at < 0) t->at = 0; else if (t->at >= i && t->n > 1) t->at++; tabs_place(w); return (u64)i; }
    case 0x133D: case 0x1306: if (!there) return 0; take_tab(&t->v[i], p, msg == 0x133D); tabs_place(w); return 1;
    case 0x133C: case 0x1305: { if (!there) return 0; u32 what = (u32)get(p, TCITEM, 0), cap = (u32)get(p, TCITEM, 4); u64 out = get(p, TCITEM, 3); if (what & 1 && out && cap) { char *a = t->v[i].text ? dup8(t->v[i].text) : strdup(""); if (msg == 0x1305) strlcpy((char *)out, a, cap); else { u16 *s = dup16(a); size_t n = wlen(s); if (n >= cap) n = cap - 1; memcpy((void *)out, s, n * 2); ((u16 *)out)[n] = 0; free(s); } free(a); } if (what & 2) set((void *)lp, TCITEM, 5, (u32)t->v[i].image); if (what & 8) set((void *)lp, TCITEM, 6, t->v[i].data); if (what & 16) set((void *)lp, TCITEM, 1, t->v[i].state); return 1; }
    case 0x1308: if (!there) return 0; free(t->v[i].text); memmove(t->v + i, t->v + i + 1, (size_t)(t->n - i - 1) * sizeof *t->v); t->n--; if (t->at == i) t->at = -1; else if (t->at > i) t->at--; tabs_place(w); return 1; case 0x1309: while (t->n) free(t->v[--t->n].text); t->at = -1; tabs_place(w); return 1;
    case 0x1304: return (u64)t->n; case 0x130A: if (!there) return 0; *(Box *)lp = t->v[i].r; return 1; case 0x130B: case 0x132F: return (u64)(i64)t->at; case 0x130C: { int old = t->at; if (i >= t->n) return ~0ull; t->at = i < 0 ? -1 : i; tabs_place(w); return (u64)(i64)old; } case 0x1330: if (there) { t->at = i; tabs_place(w); } return 0;
    case 0x130D: { int k = tab_at(t, ((i32 *)lp)[0], ((i32 *)lp)[1]); ((u32 *)lp)[2] = k < 0 ? 1 : 6; return (u64)(i64)k; } case 0x1328: { int top = t->n ? t->v[0].r.b : (t->high ? t->high : font_height(letters_of(w)) + 2 * t->pady + 2) + 2, s = wp ? -1 : 1; Box *b = (Box *)lp; b->l += s * 4; b->t += s * (top + 2); b->r -= s * 4; b->b -= s * 4; return 0; }
    case 0x1302: return t->images; case 0x1303: { u64 old = t->images; t->images = lp; tabs_place(w); return old; } case 0x1329: { u32 old = (u32)t->wide | (u32)t->high << 16; t->wide = (int)(lp & 0xFFFF); t->high = (int)(lp >> 16 & 0xFFFF); tabs_place(w); return old; } case 0x132B: t->padx = (int)(lp & 0xFFFF); t->pady = (int)(lp >> 16 & 0xFFFF); tabs_place(w); return 0;
    case 0x132C: return t->n > 0; case 0x132D: return t->tips; case 0x132E: t->tips = wp; return 0; case 0x1331: { int old = t->least; t->least = (int)lp > 0 ? (int)lp : 0; tabs_place(w); return (u64)old; } case 0x1334: { u32 old = t->ex; t->ex = (u32)lp; return old; } case 0x1335: return t->ex; case 0x1333: case 0x2005: return 1;
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- toolbars ----------
typedef struct { int image, id; u8 state, style; u64 data; u16 *text; Box r; int wide; } Tool; // state: 1 on, 2 pressed, 4 enabled, 8 hidden, 0x20 the last of a row. style: 1 a gap, 2 stays down, 4 only one of its group, 8 and 0x80 with a menu
typedef struct { Tool *v; int n, hot, down, bw, bh, least_w, least_h, padx, pady, indent; u64 images[4], off, tips; u32 ex, own; int ix, iy; } Tools; static const char TBBUTTON[] = "iibbpp", TBINFO[] = "iiiibbwppi"; // least: the size that the program asked for. own: our list of pictures, ix and iy big. TBBUTTON: picture, command, state, style, number, text. TBBUTTONINFO: size, what counts, command, picture, state, style, width, number, text, its size
static int is_gap(const Tool *b) { return (b->style & 0x81) == 1; }
static int has_label(const Tools *t, const Tool *b) { return b->text && *b->text && (!(t->ex & 8) || b->style & 0x40); } // with TBSTYLE_EX_MIXEDBUTTONS only BTNS_SHOWTEXT buttons show their text; for the others it is the tooltip
static void tools_place(Window *w) {
  Tools *t = w->data; int cx = 16, cy = 16, x = t->indent, y = 2; images_size(t->images[0], &cx, &cy); t->bw = cx + t->padx; t->bh = cy + t->pady; if (t->bw < t->least_w) t->bw = t->least_w; if (t->bh < t->least_h) t->bh = t->least_h; u32 f = letters_of(w);
  for (int i = 0; i < t->n; i++) { Tool *b = &t->v[i]; if (b->state & 8) { b->r = (Box){0}; continue; } int wide = b->wide ? b->wide : is_gap(b) ? b->image > 0 ? b->image : 8 : t->bw; if (!is_gap(b) && !b->wide) { if (has_label(t, b)) { int n = text_width(f, b->text, (int)wlen(b->text)) + 10 + (b->image >= 0 ? cx + 4 : 0); if (n > wide) wide = n; } if (b->style & 8) wide += 12; } b->r = (Box){x, y, x + wide, y + t->bh}; x += wide; if (b->state & 0x20) { x = t->indent; y += t->bh; } } invalidate(w, NULL, 1);
}
static int tool_at(Tools *t, int x, int y) { for (int i = 0; i < t->n; i++) { Tool *b = &t->v[i]; if (!is_gap(b) && x >= b->r.l && x < b->r.r && y >= b->r.t && y < b->r.b) return i; } return -1; }
static int tool_of(Tools *t, u64 id) { for (int i = 0; i < t->n; i++) if ((u32)t->v[i].id == (u32)id && !is_gap(&t->v[i])) return i; return -1; }
static Box tools_size(Tools *t) { Box b = {0}; for (int i = 0; i < t->n; i++) { if (t->v[i].r.r > b.r) b.r = t->v[i].r.r; if (t->v[i].r.b + 2 > b.b) b.b = t->v[i].r.b + 2; } if (!b.b) b.b = t->bh + 4; return b; }
static void redraw_tool(Window *w, int i) { Tools *t = w->data; if (i >= 0 && i < t->n) invalidate(w, &t->v[i].r, 1); }
static u32 ask_tool(Window *w, u32 stage, H dc, const Box *b, int i, u32 *front) { // NM_CUSTOMDRAW: the program may paint the background and choose the color of the text
  static const char k[] = "ipiiiipippppiiiiii", h[] = "ppi"; Tools *t = w->data; Tool *a = i < 0 ? NULL : &t->v[i]; u32 off = is32 ? 12 : 24; u8 *p = need(mem_alloc(256, 1)); set(p, h, 0, w->handle); set(p, h, 1, w->id); set(p, h, 2, (u32)-12);
  u64 v[] = {stage, (u64)dc, (u32)b->l, (u32)b->t, (u32)b->r, (u32)b->b, a ? (u32)a->id : 0, !a ? 0 : (a->state & 4 ? 0 : 4) | (a->state & 1 ? 8 : 0) | (a->state & 2 || (t->down == i && t->hot == i) ? 1 : 0) | (t->hot == i ? 0x40 : 0), a ? a->data : 0, 0, 0, 0, *front, 0xFFFFFF, *front, sys_color(15), 0xFFFFFF, 0xFFFFFF};
  for (int j = 0; j < 18; j++) set(p + off, k, j, v[j]); u32 r = w->parent ? (u32)tell(w->parent, WM_NOTIFY, w->id, (u64)p) : 0; *front = (u32)get(p + off, k, 12); mem_free(p); return r;
}
static void tools_paint(Window *w, H dc) {
  Tools *t = w->data; Box all = client(w); fill(dc, &all, sys_color(15)); u32 ink = 0, how = ask_tool(w, 1, dc, &all, -1, &ink); if (w->dead || how & 4) return; SelectObject_(dc, (H)(u64)letters_of(w)); SetBkMode_(dc, 1);
  for (int i = 0; i < t->n; i++) {
    Tool *b = &t->v[i]; if (b->state & 8) continue; Box r = b->r; if (is_gap(b)) { vline(dc, (r.l + r.r) / 2, r.t + 2, r.b - r.t - 4, 0xC5C5C5); continue; } u32 one = 0; ink = 0; if (how & 0x20) { one = ask_tool(w, 0x10001, dc, &r, i, &ink); if (w->dead || i >= t->n) return; if (one & 4) continue; b = &t->v[i]; } int off = !(b->state & 4), down = b->state & 3 || (t->down == i && t->hot == i); if (!(one & 0x400000) && !off && (down || t->hot == i)) { fill(dc, &r, down ? 0xF7E4CC : 0xFBF3E5); frame(dc, &r, down ? 0xD1A266 : 0xE8D0B0); }
    int cx = 0, cy = 0, menu = b->style & 8 ? 12 : 0; u64 list = t->images[b->image >> 16 & 3]; images_size(list, &cx, &cy); if (b->image >= 0 && cx) { int text = has_label(t, b); draw_image(off && t->off ? t->off : list, b->image & 0xFFFF, dc, text ? r.l + 4 : (r.l + r.r - menu - cx) / 2, (r.t + r.b - cy) / 2, off && !t->off); if (text) r.l += cx + 4; }
    SetTextColor_(dc, off ? GRAY : ink); if (has_label(t, b)) { Box s = {r.l, r.t, r.r - menu, r.b}; draw_text(dc, b->text, -1, &s, CENTER | VCENTER | ONE_LINE); } if (b->style & 0x88) draw_arrow(dc, r.r - 10, (r.t + r.b) / 2 - 2, off ? GRAY : ink ? ink : 0x404040);
  }
}
static void take_tool(Tool *b, const u8 *p, int wide) { u64 s = get(p, TBBUTTON, 5); *b = (Tool){(int)get(p, TBBUTTON, 0), (int)get(p, TBBUTTON, 1), (u8)get(p, TBBUTTON, 2), (u8)get(p, TBBUTTON, 3), get(p, TBBUTTON, 4), s > 0xFFFF && s != (is32 ? 0xFFFFFFFF : ~0ull) ? wide ? dup16_of((u16 *)s) : dup16((char *)s) : NULL, {0}, 0}; } // shortcut: texts by number stay empty
static void tool_state(Window *w, int i, u8 bits, int on) { Tools *t = w->data; if (i < 0 || i >= t->n) return; u8 was = t->v[i].state; t->v[i].state = (u8)(on ? was | bits : was & ~bits); if (was == t->v[i].state) return; if (bits & 0x28) tools_place(w); else redraw_tool(w, i); }
static void only_one(Window *w, int i) { // of a group of buttons
  Tools *t = w->data; if (!(t->v[i].style & 4)) return; for (int k = i - 1; k >= 0 && t->v[k].style & 4 && !is_gap(&t->v[k]); k--) tool_state(w, k, 1, 0); for (int k = i + 1; k < t->n && t->v[k].style & 4 && !is_gap(&t->v[k]); k++) tool_state(w, k, 1, 0);
}
static u64 WIN tools_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; Tools *t = w->data; if (msg == WM_CREATE) { t = w->data = need(calloc(1, sizeof *t)); t->hot = t->down = -1; t->padx = 7; t->pady = 6; t->bw = 23; t->bh = 22; t->ix = 16; t->iy = 15; return 0; } if (!t) return DefWindowProcW_(h, msg, wp, lp); int i = (i32)wp, there = i >= 0 && i < t->n, x = (i16)lp, y = (i16)(lp >> 16), k;
  switch (msg) {
    case WM_NCDESTROY: for (k = 0; k < t->n; k++) free(t->v[k].text); if (t->own) DeleteObject_((H)(u64)t->own); free(t->v); free(t); w->data = NULL; return 0; case WM_SETFONT: w->font = (u32)wp; tools_place(w); return 0; case WM_GETFONT: return w->font; case WM_ERASEBKGND: return 1; case WM_SIZE: case 0x421: tools_place(w); dock(w, tools_size(t).b, 0); return 0; case WM_COMMAND: case WM_NOTIFY: case WM_DRAWITEM: return w->parent ? tell(w->parent, msg, wp, lp) : 0; // from windows inside it
    case WM_PAINT: case PRINT: { u8 ps[80]; H dc = msg == PRINT ? (H)wp : BeginPaint_(h, ps); tools_paint(w, dc); if (msg == WM_PAINT) EndPaint_(h, ps); return 0; }
    case WM_MOUSEMOVE: k = tool_at(t, x, y); w->track = 1; if (t->down >= 0 && k != t->down) k = -1; if (k != t->hot) { redraw_tool(w, t->hot); t->hot = k; redraw_tool(w, k); } return 0; case 0x2A3: redraw_tool(w, t->hot); t->hot = -1; return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: { k = tool_at(t, x, y); if (k < 0 || !(t->v[k].state & 4)) return 0; t->hot = k; if (t->v[k].style & 0x80 || (t->v[k].style & 8 && x >= t->v[k].r.r - 12)) { u32 v = (u32)t->v[k].id; notify(w, -710, &v, 1); return 0; } t->down = k; SetCapture_(h); redraw_tool(w, k); return 0; }
    case WM_LBUTTONUP: { k = t->down; t->down = -1; if (k < 0) return 0; ReleaseCapture_(); redraw_tool(w, k); if (k >= t->n || tool_at(t, x, y) != k) return 0; if (t->v[k].style & 2) { if (t->v[k].style & 4) { tool_state(w, k, 1, 1); only_one(w, k); } else tool_state(w, k, 1, !(t->v[k].state & 1)); } if (w->parent) tell(w->parent, WM_COMMAND, (u16)t->v[k].id, w->handle); return 0; }
    case 0x401: k = tool_of(t, wp); tool_state(w, k, 4, (int)(lp & 0xFFFF)); return k >= 0; case 0x402: k = tool_of(t, wp); tool_state(w, k, 1, (int)(lp & 0xFFFF)); if (k >= 0 && lp & 0xFFFF) only_one(w, k); return k >= 0; case 0x403: k = tool_of(t, wp); tool_state(w, k, 2, (int)(lp & 0xFFFF)); return k >= 0; case 0x404: k = tool_of(t, wp); tool_state(w, k, 8, (int)(lp & 0xFFFF)); return k >= 0;
    case 0x409: case 0x40A: case 0x40B: case 0x40C: { static const u8 bit[] = {4, 1, 2, 8}; k = tool_of(t, wp); return k >= 0 && t->v[k].state & bit[msg - 0x409]; } case 0x411: k = tool_of(t, wp); if (k < 0) return 0; tool_state(w, k, 0x3F, 0); tool_state(w, k, (u8)lp, 1); return 1; case 0x412: k = tool_of(t, wp); return k < 0 ? ~0ull : t->v[k].state;
    case 0x414: case 0x444: t->v = need(realloc(t->v, ((size_t)t->n + wp + 1) * sizeof *t->v)); for (u64 j = 0; j < wp; j++) take_tool(&t->v[t->n++], (u8 *)lp + j * (is32 ? 20 : 32), msg == 0x444); tools_place(w); return 1;
    case 0x415: case 0x443: if (i < 0 || i > t->n) i = t->n; t->v = need(realloc(t->v, (size_t)(t->n + 1) * sizeof *t->v)); memmove(t->v + i + 1, t->v + i, (size_t)(t->n - i) * sizeof *t->v); t->n++; take_tool(&t->v[i], (u8 *)lp, msg == 0x443); tools_place(w); return 1;
    case 0x416: if (!there) return 0; free(t->v[i].text); memmove(t->v + i, t->v + i + 1, (size_t)(t->n - i - 1) * sizeof *t->v); t->n--; t->hot = t->down = -1; tools_place(w); return 1;
    case 0x417: { if (!there) return 0; u64 v[] = {(u32)t->v[i].image, (u32)t->v[i].id, t->v[i].state, t->v[i].style, t->v[i].data, 0}; for (int j = 0; j < 6; j++) set((void *)lp, TBBUTTON, j, v[j]); return 1; } case 0x418: return (u64)t->n; case 0x419: return (u64)(i64)tool_of(t, wp);
    case 0x41D: if (!there || t->v[i].state & 8) return 0; *(Box *)lp = t->v[i].r; return 1; case 0x467: if (!there || !(t->v[i].style & 0x88)) return 0; *(Box *)lp = t->v[i].r; ((Box *)lp)->l = t->v[i].r.r - 12; return 1; /* its arrow */ case 0x433: k = tool_of(t, wp); if (k < 0) return 0; *(Box *)lp = t->v[k].r; return 1; case 0x41F: t->least_w = (int)(lp & 0xFFFF); t->least_h = (int)(lp >> 16 & 0xFFFF); tools_place(w); return 1; case 0x456: return (u32)t->padx | (u32)t->pady << 16; case 0x457: { u32 old = (u32)t->padx | (u32)t->pady << 16; t->padx = (int)(lp & 0xFFFF); t->pady = (int)(lp >> 16 & 0xFFFF); tools_place(w); return old; } case 0x43A: return (u32)t->bw | (u32)t->bh << 16; case 0x453: { Box b = tools_size(t); ((i32 *)lp)[0] = b.r; ((i32 *)lp)[1] = t->bh; return 1; }
    case 0x430: { u64 old = t->images[wp & 3]; t->images[wp & 3] = lp; tools_place(w); return old; } case 0x431: return t->images[wp & 3]; case 0x434: return 0; case 0x435: return 0; case 0x436: { u64 old = t->off; t->off = lp; invalidate(w, NULL, 1); return old; } case 0x437: return t->off; case 0x423: return t->tips; case 0x424: t->tips = wp; return 0; case 0x42F: t->indent = i; tools_place(w); return 1;
    case 0x438: w->style = (u32)lp | (w->style & VISIBLE); tools_place(w); return 0; case 0x439: return w->style; case 0x454: { u32 old = t->ex; t->ex = (u32)lp; return old; } case 0x455: return t->ex; case 0x42A: if (!there) return 0; t->v[i].id = (int)lp; return 1; case 0x42B: k = tool_of(t, wp); if (k < 0) return 0; t->v[k].image = (int)lp; redraw_tool(w, k); return 1; case 0x42C: k = tool_of(t, wp); return k < 0 ? 0 : (u32)t->v[k].image;
    case 0x445: k = tool_at(t, ((i32 *)lp)[0], ((i32 *)lp)[1]); return (u64)(i64)k; case 0x447: return (u64)(i64)t->hot; case 0x428: return 1; case 0x420: if (t->own) return 0; t->ix = (int)(lp & 0xFFFF); t->iy = (int)(lp >> 16 & 0xFFFF); return 1; case 0x41E: case 0x43C: case 0x2005: return 1; case 0x413: { u64 inst = get((void *)lp, "pp", 0), id = get((void *)lp, "pp", 1); int at;
      if (inst == (is32 ? 0xFFFFFFFF : ~0ull)) at = system_pictures(&t->own, (int)(id & 15), id & 1 ? 24 : 16); else { u64 bmp = inst ? load_picture(module_of(inst), id, 0, 0, 0, NULL, 1) : id; at = images_from(&t->own, bmp, t->ix, t->iy); if (inst && bmp) DeleteObject_((H)bmp); }
      if (!t->images[0]) t->images[0] = t->own; tools_place(w); return (u64)(i64)at; }
    case 0x43F: case 0x440: { u8 *p = (u8 *)lp; u32 what = (u32)get(p, TBINFO, 1); k = what & 0x80000000 ? i : tool_of(t, wp); for (int j = 0; k < 0 && j < t->n; j++) if ((u32)t->v[j].id == (u32)wp) k = j; /* separators have numbers too */ if (k < 0 || k >= t->n) return msg == 0x43F ? ~0ull : 0; Tool *b = &t->v[k];
      if (msg == 0x43F) { if (what & 1) set(p, TBINFO, 3, (u32)b->image); if (what & 4) set(p, TBINFO, 4, b->state); if (what & 8) set(p, TBINFO, 5, b->style); if (what & 0x10) set(p, TBINFO, 7, b->data); if (what & 0x20) set(p, TBINFO, 2, (u32)b->id); if (what & 0x40) set(p, TBINFO, 6, (u32)(b->r.r - b->r.l)); return (u64)k; }
      if (what & 1) b->image = (int)get(p, TBINFO, 3); if (what & 2) { u64 s = get(p, TBINFO, 8); free(b->text); b->text = s > 0xFFFF ? dup16_of((u16 *)s) : NULL; } if (what & 4) b->state = (u8)get(p, TBINFO, 4); if (what & 8) b->style = (u8)get(p, TBINFO, 5); if (what & 0x10) b->data = get(p, TBINFO, 7); if (what & 0x20) b->id = (int)get(p, TBINFO, 2); if (what & 0x40) b->wide = (int)get(p, TBINFO, 6); tools_place(w); return 1; }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

int hint_of(Window *w, int x, int y, u64 *id, Box *b) {
  if (!w->data || !w->parent) return 0; static u64 tabs, tools; if (!tabs) { tools = own_proc("-tools"); tabs = own_proc("-tabs"); } if (w->cls->proc == tools && w->style & 0x100) { Tools *t = w->data; int i = tool_at(t, x, y); if (i < 0) return 0; *id = (u32)t->v[i].id; *b = t->v[i].r; return 1; }
  if (w->cls->proc == tabs && w->style & 0x4000) { Tabs *t = w->data; int i = tab_at(t, x, y); if (i < 0) return 0; *id = (u64)i; *b = t->v[i].r; return 1; } return 0;
}

// ---------- the holder of toolbars ----------
typedef struct { u32 style, child, id, front, back; int least_x, least_y, wide, ideal; u64 data; u16 *text; Box r; } Band; typedef struct { Band *v; int n, high, busy; } Bands;
static const char BANDINFO[] = "iiiiipiipiiipiiiiipi"; // size, what counts, style, colors, text, its size, picture, child, least width and height, width, back picture, id, heights, step, ideal width, number, head
static void bands_place(Window *w) { // one row, until a band starts a new one. The last band of a row takes the rest. shortcut: a person cannot move them
  Bands *t = w->data; if (t->busy) return; t->busy = 1; int all = client(w).r, y = 0, i = 0;
  while (i < t->n && !w->dead) {
    int e = i, high = 0, seen = 0; for (; e < t->n; e++) { Band *b = &t->v[e]; if (b->style & 8) continue; if (seen && b->style & 1) break; seen = 1; if (b->least_y > high) high = b->least_y; } int x = 0, last = -1; for (int k = i; k < e; k++) if (!(t->v[k].style & 8)) last = k; if (seen) high += 4;
    for (int k = i; k < e && !w->dead; k++) { Band *b = &t->v[k]; Window *c = window(b->child); if (b->style & 8) { b->r = (Box){0}; if (c && c->style & VISIBLE) show(c, 0); continue; } int wide = k == last ? all - x : b->wide > b->least_x ? b->wide : b->least_x + 8; if (wide > all - x) wide = all - x; if (wide < 0) wide = 0; b->r = (Box){x, y, x + wide, y + high}; x += wide; if (c) { move_window(c, b->r.l + 4, b->r.t + 2, wide > 6 ? wide - 6 : 0, high - 4); if (!c->dead && !(c->style & VISIBLE)) show(c, 1); } } y += high; i = e;
  }
  t->busy = 0; if (w->dead) return; int want = y + (w->style & 0x40 ? 0 : 2); if (want != w->r.b - w->r.t && !(w->style & 4)) { t->busy = 1; move_window(w, w->r.l, w->r.t, w->r.r - w->r.l, want); t->busy = 0; } if (w->dead || y == t->high) { if (!w->dead) invalidate(w, NULL, 1); return; } t->high = y; notify(w, -831, NULL, 0); if (!w->dead) invalidate(w, NULL, 1);
}
static void take_band(Window *w, Band *b, const void *p, int wide) {
  u32 what = (u32)get(p, BANDINFO, 1); u64 s = get(p, BANDINFO, 5); if (what & 1) b->style = (u32)get(p, BANDINFO, 2); if (what & 2) { b->front = (u32)get(p, BANDINFO, 3); b->back = (u32)get(p, BANDINFO, 4); } if (what & 4) { free(b->text); b->text = s ? wide ? dup16_of((u16 *)s) : dup16((char *)s) : NULL; }
  if (what & 0x20) { b->least_x = (int)get(p, BANDINFO, 9); b->least_y = (int)get(p, BANDINFO, 10); } if (what & 0x40) b->wide = (int)get(p, BANDINFO, 11); if (what & 0x100) b->id = (u32)get(p, BANDINFO, 13); if (what & 0x200) b->ideal = (int)get(p, BANDINFO, 17); if (what & 0x400) b->data = get(p, BANDINFO, 18);
  if (what & 0x10) { b->child = (u32)get(p, BANDINFO, 8); Window *c = window(b->child); if (c && c->parent != w) set_parent(c, w); }
}
static u64 WIN bands_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; Bands *t = w->data; if (msg == WM_CREATE) { w->data = need(calloc(1, sizeof *t)); return 0; } if (!t) return DefWindowProcW_(h, msg, wp, lp); int i = (i32)wp, there = i >= 0 && i < t->n;
  switch (msg) {
    case WM_NCDESTROY: for (int k = 0; k < t->n; k++) free(t->v[k].text); free(t->v); free(t); w->data = NULL; return 0; case WM_SETFONT: w->font = (u32)wp; return 0; case WM_GETFONT: return w->font; case WM_ERASEBKGND: { Box b = client(w); fill((H)wp, &b, sys_color(15)); return 1; } /* also for a window inside it, that asks for the same background */ case WM_COMMAND: case WM_NOTIFY: return w->parent ? tell(w->parent, msg, wp, lp) : 0;
    case WM_SIZE: if (!t->busy && w->parent && !(w->style & 12)) { t->busy = 1; move_window(w, 0, w->r.t, client(w->parent).r, w->r.b - w->r.t); t->busy = 0; } bands_place(w); return 0;
    case WM_PAINT: case PRINT: { u8 ps[80]; H dc = msg == PRINT ? (H)wp : BeginPaint_(h, ps); Box b = client(w); tell(w, WM_ERASEBKGND, (u64)dc, 0); if (w->dead) return 0; u32 c = GetPixel_(dc, 0, 0); if (c != ~0u) go_dark(w, (c & 255) + (c >> 8 & 255) + (c >> 16 & 255) < 3 * 0x60); /* Notepad++ tells only its dialogs that they are dark now */ if (!(w->style & 0x40) && !is_dark(w)) hline(dc, 0, b.b - 1, b.r, EDGE); if (msg == WM_PAINT) EndPaint_(h, ps); return 0; }
    case 0x401: case 0x40A: { if (i < 0 || i > t->n) i = t->n; t->v = need(realloc(t->v, (size_t)(t->n + 1) * sizeof *t->v)); memmove(t->v + i + 1, t->v + i, (size_t)(t->n - i) * sizeof *t->v); t->n++; t->v[i] = (Band){0}; Band b = {0}; take_band(w, &b, (void *)lp, msg == 0x40A); t->v[i] = b; bands_place(w); return 1; } case 0x406: case 0x40B: if (!there) return 0; take_band(w, &t->v[i], (void *)lp, msg == 0x40B); bands_place(w); return 1;
    case 0x41C: { if (!there) return 0; void *p = (void *)lp; Band *b = &t->v[i]; u32 what = (u32)get(p, BANDINFO, 1); static const struct { u32 bit; u8 at; } f[] = {{1, 2}, {2, 3}, {2, 4}, {0x10, 8}, {0x20, 9}, {0x20, 10}, {0x40, 11}, {0x100, 13}, {0x200, 17}, {0x400, 18}}; u64 v[] = {b->style, b->front, b->back, b->child, (u32)b->least_x, (u32)b->least_y, (u32)(b->r.r - b->r.l), b->id, (u32)b->ideal, b->data}; for (int k = 0; k < 10; k++) if (what & f[k].bit) set(p, BANDINFO, f[k].at, v[k]); return 1; }
    case 0x402: { if (!there) return 0; Window *c = window(t->v[i].child); if (c) show(c, 0); if (w->dead) return 0; free(t->v[i].text); memmove(t->v + i, t->v + i + 1, (size_t)(t->n - i - 1) * sizeof *t->v); t->n--; bands_place(w); return 1; } case 0x423: if (!there) return 0; t->v[i].style = lp ? t->v[i].style & ~8u : t->v[i].style | 8; bands_place(w); return 1;
    case 0x409: if (!there) return 0; *(Box *)lp = t->v[i].r; return 1; case 0x40C: return (u64)t->n; case 0x40D: { u64 n = 0; int y = -1; for (int k = 0; k < t->n; k++) if (!(t->v[k].style & 8) && t->v[k].r.t != y) { n++; y = t->v[k].r.t; } return n; } case 0x40E: return there ? (u64)(t->v[i].r.b - t->v[i].r.t) : 0; case 0x410: for (int k = 0; k < t->n; k++) if (t->v[k].id == (u32)wp) return (u64)k; return ~0ull; case 0x41B: return (u64)(t->high + (w->style & 0x40 ? 0 : 2));
    case 0x404: case 0x403: case 0x413: case 0x415: case 0x2005: return 1; case 0x422: if (there) *(Box *)lp = (Box){4, 2, 2, 2}; return 0;
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- the status bar ----------
typedef struct { u16 *text; int right; u32 how; u64 data; } Part; typedef struct { Part v[256]; int n, least; } Status;
static u64 WIN status_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; Status *t = w->data; if (msg == WM_CREATE) { t = w->data = need(calloc(1, sizeof *t)); t->n = 1; t->v[0].right = -1; if (w->text) t->v[0].text = dup16_of(w->text); dock(w, font_height(letters_of(w)) + 9, 1); return 0; } if (!t) return DefWindowProcW_(h, msg, wp, lp); int i = (int)(wp & 0xFF), wide = msg == 0x40B; if (wp & 0xFF && msg != 0x404) i = i < t->n ? i : t->n;
  Box c = client(w); const u16 *s = i < t->n && t->v[i].text ? t->v[i].text : u"";
  switch (msg) {
    case WM_NCDESTROY: for (int k = 0; k < 256; k++) free(t->v[k].text); free(t); w->data = NULL; return 0; case WM_SETFONT: w->font = (u32)wp; invalidate(w, NULL, 1); return 0; case WM_GETFONT: return w->font; case WM_ERASEBKGND: return 1;
    case WM_SIZE: { int high = font_height(letters_of(w)) + 9; dock(w, high > t->least ? high : t->least, 1); invalidate(w, NULL, 1); return 0; }
    case WM_PAINT: case PRINT: { u8 ps[80]; H dc = msg == PRINT ? (H)wp : BeginPaint_(h, ps); fill(dc, &c, sys_color(15)); hline(dc, 0, 0, c.r, EDGE); SelectObject_(dc, (H)(u64)letters_of(w)); SetBkMode_(dc, 1); int x = 0; for (int k = 0; k < t->n; k++) { int r = t->v[k].right == -1 ? c.r : t->v[k].right; if (r <= x) continue; Box b = {x + 4, 2, r - 3, c.b}; if (t->v[k].how & 0x1000) owner_draws(w, 0, (u32)k, 0, dc, &b, t->v[k].data); else if (t->v[k].text) draw_text(dc, t->v[k].text, -1, &b, VCENTER | ONE_LINE | NO_PREFIX | ELLIPSIS); if (k + 1 < t->n) vline(dc, r - 1, 4, c.b - 7, 0xD0D0D0); x = r; } if (msg == WM_PAINT) EndPaint_(h, ps); return 0; }
    case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: case 0x205: { int k = 0, x = (i16)lp; while (k + 1 < t->n && x >= t->v[k].right) k++; u64 v[] = {(u32)k}; u32 m[8] = {0}; memcpy(m, v, 4); m[is32 ? 3 : 4] = (u32)x; notify(w, msg == WM_LBUTTONUP ? -2 : msg == WM_LBUTTONDBLCLK ? -3 : -5, m, 8); return 0; }
    case 0x404: if (wp < 1 || wp > 256) return 0; t->n = (int)wp; for (int k = 0; k < t->n; k++) t->v[k].right = ((i32 *)lp)[k]; invalidate(w, NULL, 1); return 1; case 0x406: for (int k = 0; lp && k < t->n && k < (i32)wp; k++) ((i32 *)lp)[k] = t->v[k].right; return (u64)t->n; case 0x407: { i32 v[3] = {0, 2, 2}; memcpy((void *)lp, v, 12); return 1; } case 0x408: t->least = (int)wp + 2; return 0;
    case WM_SETTEXT: free(t->v[0].text); t->v[0].text = lp ? dup16_of((u16 *)lp) : NULL; invalidate(w, NULL, 1); return 1; case 0x40B: case 0x401: if (i >= t->n) return 0; free(t->v[i].text); t->v[i].how = (u32)wp & 0xFF00; t->v[i].data = lp; t->v[i].text = lp && !(wp & 0x1000) ? wide ? dup16_of((u16 *)lp) : dup16((char *)lp) : NULL; invalidate(w, NULL, 1); return 1;
    case 0x40D: { if (i < t->n && t->v[i].how & 0x1000) return t->v[i].data; size_t n = wlen(s); memcpy((void *)lp, s, n * 2 + 2); return n | (i < t->n ? t->v[i].how : 0) << 16; } case 0x40C: case 0x403: case WM_GETTEXTLENGTH: return wlen(s); case 0x40A: { if (i >= t->n) return 0; int l = i ? t->v[i - 1].right : 0; *(Box *)lp = (Box){l, 2, t->v[i].right == -1 ? c.r : t->v[i].right - 2, c.b}; return 1; } case 0x409: case 0x40E: case 0x40F: case 0x2005: return 0;
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

void bars_init(void) { builtin_class("SysTabControl32", "-tabs", 8, 0); builtin_class("ToolbarWindow32", "-tools", 8, 0); builtin_class("ReBarWindow32", "-bands", 8, 0); builtin_class("msctls_statusbar32", "-status", 8, 0); }
static H WIN CreateStatusWindowW_(i32 style, const u16 *text, H parent, u32 id) { Window *w = create_window(0, (const u16 *)u"msctls_statusbar32", text, (u32)style, 0, 0, 0, 0, (u64)parent, id, 0, 0, 1); return w ? (H)(u64)w->handle : NULL; }
static H WIN CreateToolbarEx_(H parent, u32 style, u32 id, i32 bitmaps, H inst, u64 bitmap, const void *buttons, i32 n, i32 bw, i32 bh, i32 ix, i32 iy, u32 size) {
  Window *w = create_window(0, (const u16 *)u"ToolbarWindow32", NULL, style, 0, 0, 0, 0, (u64)parent, id, 0, 0, 1); if (!w) return NULL;
  tell(w, 0x41E, size, 0); if (ix > 0 && iy > 0) tell(w, 0x420, 0, (u64)(u32)(ix | iy << 16)); if (bw > 0 && bh > 0) tell(w, 0x41F, 0, (u64)(u32)(bw | bh << 16)); if (bitmap || inst == (H)(is32 ? 0xFFFFFFFFull : ~0ull) || inst == (H)-1) { u8 *a = need(mem_alloc(32, 1)); set(a, "pp", 0, (u64)inst); set(a, "pp", 1, bitmap); tell(w, 0x413, (u64)bitmaps, (u64)a); mem_free(a); }
  if (buttons && n > 0) tell(w, 0x444, (u64)n, (u64)buttons);
  return (H)(u64)w->handle;
}
#define F(n) {#n, (void *)n##_, #n "_"}
const Export bar_exports[] = {{"-subclass", (void *)subclass_proc, "subclass_proc"}, {"-tabs", (void *)tabs_proc, "tabs_proc"}, {"-tools", (void *)tools_proc, "tools_proc"}, {"-bands", (void *)bands_proc, "bands_proc"}, {"-status", (void *)status_proc, "status_proc"},
  F(CreateStatusWindowW), F(CreateToolbarEx), F(SetWindowSubclass), F(RemoveWindowSubclass), F(GetWindowSubclass), F(DefSubclassProc), F(SetScrollInfo), F(GetScrollInfo), F(GetScrollBarInfo), F(SetScrollPos), F(GetScrollPos), F(SetScrollRange), F(GetScrollRange), F(ShowScrollBar), F(EnableScrollBar), F(ScrollWindow), F(ScrollWindowEx), {NULL, NULL, NULL}};
