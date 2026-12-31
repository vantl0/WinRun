// The controls of USER32 and COMCTL32: buttons, labels, text fields, lists, combo boxes, progress bars, sliders, arrow pairs
// and links. Drawn by ourselves.
#include "ui.h"
#define ME(h) ((H)(u64)(h)->handle)
enum { CENTER = 1, RIGHT = 2, VCENTER = 4, WRAP = 0x10, ONE_LINE = 0x20, MEASURE = 0x400, NO_PREFIX = 0x800, ELLIPSIS = 0x8000 }; // for draw_text()
static const u32 BLUE = 0xD77800, GRAY = 0x6D6D6D; // 0xBBGGRR
static u32 letters_of(Window *w) { return w->font ? w->font : default_font(); }

static void background(Window *w, u32 msg, H dc, const Box *b) { // the parent chooses the colors
  u64 brush = tell(w->parent ? w->parent : w, msg, (u64)dc, w->handle); u32 c; if (w->dead) return; if (!brush) brush = (u64)DefWindowProcW_(ME(w), msg, (u64)dc, w->handle); if (brush_color(brush, &c)) fill(dc, b, c); SetBkMode_(dc, 1);
}
static void label(H dc, const u16 *t, Box b, u32 fl, int off) { if (!t) return; if (off) { SetTextColor_(dc, GRAY); } draw_text(dc, t, -1, &b, fl); }
static const char DRAWITEM[] = "iiiiippiiiip"; // kind, id, item, action, state, window, DC, box, the item's number
void owner_draws(Window *w, u32 kind, u32 item, u32 state, H dc, const Box *b, u64 data) {
  void *d = need(mem_alloc(80, 1)); u64 v[] = {kind, w->id, item, 1, state, w->handle, (u64)dc, (u32)b->l, (u32)b->t, (u32)b->r, (u32)b->b, data}; for (int i = 0; i < 12; i++) set(d, DRAWITEM, i, v[i]); if (w->parent) tell(w->parent, WM_DRAWITEM, w->id, (u64)d); mem_free(d);
}
static int own_font(Window *w, u32 msg, u64 wp, u64 lp, u64 *r) { // messages that all of them treat alike
  if (msg == WM_SETFONT) { w->font = (u32)wp; if (lp) invalidate(w, NULL, 1); *r = 0; return 1; } if (msg == WM_GETFONT) { *r = w->font; return 1; } if (msg == WM_ERASEBKGND) { *r = 1; return 1; } return 0;
}
// A scroll bar at the right side. Clicking or dragging goes straight to that place.
static void bar(Window *w, int top, int page, int total) {
  if (!(w->style & 0x200000) || !w->parent) return; Box e = edges(w->style, w->ex, 0), b = {w->r.r - e.r, w->r.t + e.t, w->r.r - e.r + 17, w->r.b - e.b}; H dc = new_dc(w->parent, NULL, 1); int d = is_dark(w); fill(dc, &b, d ? 0x2B2B2B : 0xF0F0F0); int high = b.b - b.t;
  if (total > page && total > 0) { int size = high * page / total; if (size < 16) size = 16; int y = (int)((i64)(high - size) * top / (total - page)); Box t = {b.l + 3, b.t + y, b.r - 3, b.t + y + size}; fill(dc, &t, d ? 0x6B6B6B : 0xCDCDCD); } DeleteDC_(dc);
}
static int bar_place(Window *w, int y, int page, int total) { int high = client(w).b; if (y < 0) y = 0; if (y > high) y = high; return total > page && high ? (int)((i64)(total - page) * y / high) : 0; }

// ---------- buttons ----------
typedef struct { int check, down, inside; u32 image; } Button;
enum { PUSH, DEFAULT, CHECK, AUTO_CHECK, RADIO, THREE, AUTO_THREE, GROUP, USER, AUTO_RADIO, OWNER_DRAWN = 11 };
static int group_box(Window *w) { return (w->style & 15) == GROUP; }
static void press(Window *w) {
  Button *b = w->data; int kind = w->style & 15; if (kind == AUTO_CHECK) b->check = !b->check; if (kind == AUTO_THREE) b->check = (b->check + 1) % 3;
  if (kind == AUTO_RADIO) { // only one of a group is on
    Window *k = *siblings(w), *first = k; for (; k && k != w; k = k->next) if (k->next && k->next->style & 0x20000) first = k->next; for (k = first; k; k = k->next) { if (k != first && k->style & 0x20000) break; if (k != w && k->cls == w->cls && (k->style & 15) == AUTO_RADIO && ((Button *)k->data)->check) { ((Button *)k->data)->check = 0; invalidate(k, NULL, 1); } } b->check = 1;
  }
  invalidate(w, NULL, 1); notify_parent(w, 0);
}
static void paint_button(Window *w, H dc) {
  Button *d = w->data; Box b = client(w); int kind = w->style & 15, off = !!(w->style & DISABLED), focus = (u32)(u64)GetFocus_() == w->handle; SelectObject_(dc, (H)(u64)letters_of(w)); int high = font_height(letters_of(w)); u32 align = w->style >> 8 & 3;
  if (kind == OWNER_DRAWN) { owner_draws(w, 4, 0, (d->down && d->inside ? 1u : 0) | (off ? 4u : 0) | (focus ? 16u : 0), dc, &b, 0); return; }
  if (kind == GROUP) { Box f = {0, high / 2, b.r, b.b}; frame(dc, &f, 0xDCDCDC); if (w->text && *w->text) { int n = text_width(letters_of(w), w->text, (int)wlen(w->text)); u32 c = sys_color(15); brush_color(tell(w->parent ? w->parent : w, WM_CTLCOLORSTATIC, (u64)dc, w->handle), &c); Box t = {7, 0, 11 + n, high}; fill(dc, &t, c); t.l = 9; label(dc, w->text, t, ONE_LINE, off); } return; }
  if (kind == PUSH || kind == DEFAULT || kind > AUTO_RADIO || w->style & 0x1000) {
    int down = (d->down && d->inside) || d->check, dark = is_dark(w); background(w, WM_CTLCOLORBTN, dc, &b); fill(dc, &b, dark ? off ? 0x2B2B2B : down ? 0x666666 : 0x383838 : off ? 0xCCCCCC : down ? 0xF7E4CC : 0xE1E1E1); frame(dc, &b, off ? dark ? 0x484848 : 0xBFBFBF : down ? 0x995400 : kind == DEFAULT || focus ? BLUE : dark ? 0x9B9B9B : 0xADADAD); if (kind == DEFAULT && !off) { Box i = {1, 1, b.r - 1, b.b - 1}; frame(dc, &i, BLUE); }
    Surface *s = picture(d->image); if (s && w->style & 0xC0) { draw_surface(dc, s, (b.r - s->w) / 2, (b.b - s->h) / 2, s->w, s->h, 1); return; } SetTextColor_(dc, dark ? 0xE0E0E0 : 0);
    Box t = {4, 0, b.r - 4, b.b}; if (w->style & 0x2000) { Box m = t; draw_text(dc, w->text ? w->text : u"", -1, &m, MEASURE | WRAP); t.t = (b.b - (m.b - m.t)) / 2; label(dc, w->text, t, CENTER | WRAP, off); } else label(dc, w->text, t, ONE_LINE | VCENTER | (align == 1 ? 0 : align == 2 ? RIGHT : CENTER), off); if (focus) { Box f = {3, 3, b.r - 3, b.b - 3}; focus_box(dc, &f); } return;
  }
  background(w, WM_CTLCOLORSTATIC, dc, &b); int left = !(w->style & 0x20), at = w->style & 0x400 ? 1 : (b.b - 13) / 2; draw_check(dc, left ? 0 : b.r - 13, at < 0 ? 0 : at, kind == RADIO || kind == AUTO_RADIO, d->check, off);
  Box t = {left ? 17 : 0, 0, left ? b.r : b.r - 17, b.b}, m = t; int many = w->style & 0x2000; if (many) { draw_text(dc, w->text ? w->text : u"", -1, &m, MEASURE | WRAP); if (!(w->style & 0x400)) t.t = (b.b - (m.b - m.t)) / 2; } label(dc, w->text, t, many ? WRAP : ONE_LINE | VCENTER, off);
  if (focus && w->text && *w->text) { if (!many) { m.r = m.l + text_width(letters_of(w), w->text, (int)wlen(w->text)); m.t = (b.b - high) / 2; m.b = m.t + high; } Box f = {m.l - 1, m.t, m.r + 1, m.b}; focus_box(dc, &f); }
}
static u64 WIN button_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); u64 r = 0; if (!w) return 0; Button *b = w->data; int kind = w->style & 15; if (!b && msg != WM_CREATE) return DefWindowProcW_(h, msg, wp, lp); if (own_font(w, msg, wp, lp, &r)) return r;
  switch (msg) {
    case 0x1601: { u32 f = letters_of(w); Surface *s = picture(b->image); i32 *o = (i32 *)lp; o[0] = (w->text ? text_width(f, w->text, (int)wlen(w->text)) : 0) + (kind == PUSH || kind == DEFAULT ? 16 : 20) + (s ? s->w : 0); o[1] = font_height(f) + 8; if (s && s->h + 8 > o[1]) o[1] = s->h + 8; return 1; } // the size that fits
    case WM_CREATE: w->data = need(calloc(1, sizeof(Button))); return 0; case WM_NCDESTROY: free(b); w->data = NULL; return 0;
    case WM_GETDLGCODE: return kind == GROUP ? 0x100 : kind == PUSH || kind == OWNER_DRAWN ? 0x2020 : kind == DEFAULT ? 0x2010 : kind == RADIO || kind == AUTO_RADIO ? 0x2040 : 0x2000;
    case WM_PAINT: { u8 ps[80]; H dc = BeginPaint_(h, ps); paint_button(w, dc); EndPaint_(h, ps); return 0; }
    case WM_SETTEXT: set_text(w, (u16 *)lp); if (kind == GROUP && w->parent) invalidate(w->parent, &w->r, 1); else invalidate(w, NULL, 1); return 1;
    case WM_ENABLE: invalidate(w, NULL, 1); return 0; case WM_SETFOCUS: case WM_KILLFOCUS: if (msg == WM_KILLFOCUS) b->down = 0; invalidate(w, NULL, 1); if (w->style & 0x4000) notify_parent(w, msg == WM_SETFOCUS ? 6 : 7); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: if (kind == GROUP) return 0; SetFocus_(h); if (w->dead) return 0; SetCapture_(h); b->down = b->inside = 1; invalidate(w, NULL, 1); return 0;
    case WM_MOUSEMOVE: if (b->down) { Box c = client(w); int x = (i16)lp, y = (i16)(lp >> 16), in = x >= 0 && y >= 0 && x < c.r && y < c.b; if (in != b->inside) { b->inside = in; invalidate(w, NULL, 1); } } return 0;
    case WM_LBUTTONUP: if (b->down) { int go = b->inside; b->down = 0; ReleaseCapture_(); invalidate(w, NULL, 1); if (go) press(w); } return 0;
    case WM_KEYDOWN: if (wp == 32) { b->down = b->inside = 1; invalidate(w, NULL, 1); } return 0; case WM_KEYUP: if (wp == 32 && b->down) { b->down = 0; press(w); } return 0;
    case 0xF0: return (u64)b->check; case 0xF1: if (b->check != (int)wp) { b->check = (int)wp; invalidate(w, NULL, 1); } return 0; case 0xF2: return (u64)(b->check | (b->down && b->inside ? 4 : 0) | ((u32)(u64)GetFocus_() == w->handle ? 8 : 0)); case 0xF3: b->down = b->inside = wp != 0; invalidate(w, NULL, 1); return 0;
    case 0xF4: w->style = (w->style & ~15u) | (wp & 15); invalidate(w, NULL, 1); return 0; case 0xF5: if (!(w->style & DISABLED)) press(w); return 0; case 0xF6: return b->image; case 0xF7: { u64 old = b->image; b->image = (u32)lp; invalidate(w, NULL, 1); return old; }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- labels and pictures ----------
static int quiet_label(Window *w) { return !(w->style & 0x100); }
static u64 set_image(Window *w, u64 image) { u64 old = w->picture; Surface *s = picture(image); w->picture = (u32)image; if (s && !(w->style & 0x240)) { Box e = edges(w->style, w->ex, 0); move_window(w, w->r.l, w->r.t, s->w + e.l + e.r, s->h + e.t + e.b); } invalidate(w, NULL, 1); return old; }
static u64 WIN static_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); u64 r = 0; if (!w) return 0; int kind = w->style & 31, is_picture = kind == 3 || kind == 14; if (own_font(w, msg, wp, lp, &r)) return r;
  switch (msg) {
    case WM_CREATE: { u64 id = w->picture; if (w->text && is_picture && *w->text) id = (u64)w->text; w->picture = 0; if (id && is_picture) set_image(w, load_picture(module_of(w->instance), id, kind == 3, kind == 3 ? 32 : 0, kind == 3 ? 32 : 0, NULL, kind == 14)); return 0; }
    case WM_GETDLGCODE: return 0x100; case WM_ENABLE: invalidate(w, NULL, 1); return 0; case WM_SETTEXT: set_text(w, (u16 *)lp); invalidate(w, NULL, 1); return 1;
    case WM_NCHITTEST: return quiet_label(w) ? ~0ull : 1; case WM_LBUTTONDOWN: if (!quiet_label(w)) notify_parent(w, 0); return 0; case WM_LBUTTONDBLCLK: if (!quiet_label(w)) notify_parent(w, 1); return 0;
    case 0x170: return set_image(w, wp); case 0x171: case 0x173: return w->picture; case 0x172: return set_image(w, lp);
    case WM_PAINT: {
      u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w); SelectObject_(dc, (H)(u64)letters_of(w)); static const u32 solid[] = {0, 0x808080, 0xFFFFFF};
      if (kind == 13) owner_draws(w, 5, 0, w->style & DISABLED ? 4 : 0, dc, &b, 0); else if (kind >= 4 && kind <= 6) fill(dc, &b, solid[kind - 4]); else if (kind >= 7 && kind <= 9) frame(dc, &b, solid[kind - 7]);
      else {
        background(w, WM_CTLCOLORSTATIC, dc, &b); if (kind == 16) { hline(dc, 0, 0, b.r, 0xA0A0A0); hline(dc, 0, 1, b.r, 0xFFFFFF); } else if (kind == 17) { vline(dc, 0, 0, b.b, 0xA0A0A0); vline(dc, 1, 0, b.b, 0xFFFFFF); } else if (kind == 18) frame(dc, &b, 0xA0A0A0);
        else if (is_picture) { Surface *s = picture(w->picture); if (s) { int mid = w->style & 0x200; int fit = w->style & 0x40; draw_surface(dc, s, mid ? (b.r - s->w) / 2 : 0, mid ? (b.b - s->h) / 2 : 0, fit ? b.r : s->w, fit ? b.b : s->h, kind == 3); } }
        else label(dc, w->text, b, (kind == 1 ? CENTER : kind == 2 ? RIGHT : 0) | (kind == 11 || kind == 12 || w->style & 0xC200 ? kind == 12 && !(w->style & 0xC200) ? 0 : ONE_LINE : WRAP) | (w->style & 0x200 ? VCENTER : 0) | (w->style & 0x80 ? NO_PREFIX : 0) | (w->style & 0xC000 ? ELLIPSIS : 0), !!(w->style & DISABLED));
      }
      EndPaint_(h, ps); return 0;
    }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- text fields ----------
typedef struct { int at, from, left, top, changed; u32 limit; u16 hide; int *line, lines, width; u32 back; int rich; } Edit; // at: the caret, from: the other end of the selection. line: where each line starts
static const u16 *edit_text(Window *w) { static const u16 none[1]; return w->text ? w->text : none; }
static void find_lines(Window *w) {
  Edit *e = w->data; const u16 *t = edit_text(w); int n = (int)wlen(t), room = client(w).r - 6, many = w->style & 4; free(e->line); e->line = need(malloc(sizeof(int) * 2)); e->line[0] = 0; e->lines = 1; e->width = room; if (!many) { e->line[1] = n; return; }
  int cap = 2; u32 f = letters_of(w); for (int i = 0, x = 0, word = 0; i < n; i++) {
    int next = -1; if (t[i] == '\n') next = i + 1; else if (!(w->style & 0x80) && t[i] != '\r') { x += text_width(f, t + i, 1); if (x > room && i > e->line[e->lines - 1]) next = word > e->line[e->lines - 1] ? word : i; if (t[i] == ' ') word = i + 1; }
    if (next >= 0) { if (e->lines + 2 > cap) e->line = need(realloc(e->line, sizeof(int) * (size_t)(cap *= 2))); e->line[e->lines++] = next; x = 0; if (next <= i) { i = next - 1; } }
  }
  if (e->lines + 1 > cap) e->line = need(realloc(e->line, sizeof(int) * (size_t)(cap + 1))); e->line[e->lines] = n;
}
static int line_of(Edit *e, int at) { int i = e->lines - 1; while (i > 0 && e->line[i] > at) i--; return i; }
static int line_length(Window *w, int i) { Edit *e = w->data; const u16 *t = edit_text(w); int a = e->line[i], b = e->line[i + 1]; while (b > a && i < e->lines - 1 && (t[b - 1] == '\n' || t[b - 1] == '\r')) b--; return b - a; }
static u16 *shown(Window *w, int from, int n) { u16 *s = need(malloc(((size_t)n + 1) * 2)); Edit *e = w->data; memcpy(s, edit_text(w) + from, (size_t)n * 2); for (int i = 0; i < n; i++) if (e->hide) s[i] = 0x25CF; else if (s[i] == '\t') s[i] = ' '; s[n] = 0; return s; }
static int width_to(Window *w, int from, int to) { if (to <= from) return 0; u16 *s = shown(w, from, to - from); int x = text_width(letters_of(w), s, to - from); free(s); return x; }
static int line_x(Window *w, int i) { Edit *e = w->data; int align = w->style & 3; if (!align) return 3 - e->left; int n = width_to(w, e->line[i], e->line[i] + line_length(w, i)), room = client(w).r - 6; return n > room ? 3 - e->left : 3 + (align == 1 ? (room - n) / 2 : room - n); }
static int page_lines(Window *w) { int n = client(w).b / font_height(letters_of(w)); return n > 0 ? n : 1; }
static void show_caret(Window *w) {
  Edit *e = w->data; int i = line_of(e, e->at), room = client(w).r - 6, page = page_lines(w); if (w->style & 4) { if (i < e->top) e->top = i; if (i >= e->top + page) e->top = i - page + 1; }
  if (w->style & 0x80 || !(w->style & 4)) { int x = width_to(w, e->line[i], e->at); if (x - e->left > room - 1) e->left = x - room + 1; if (x < e->left) e->left = x > 20 ? x - 20 : 0; } invalidate(w, NULL, 1);
}
static void select_text(Window *w, int from, int at) { Edit *e = w->data; int n = (int)wlen(edit_text(w)); if (from > n) from = n; if (at > n) at = n; e->from = from < 0 ? 0 : from; e->at = at < 0 ? 0 : at; show_caret(w); }
static void replace(Window *w, const u16 *s, int tell) { // the selection
  Edit *e = w->data; const u16 *t = edit_text(w); int n = (int)wlen(t), a = e->from < e->at ? e->from : e->at, b = e->from < e->at ? e->at : e->from, k = (int)wlen(s); if (a > n) a = n; if (b > n) b = n;
  if (!(w->style & 4)) for (int i = 0; i < k; i++) if (s[i] == '\r' || s[i] == '\n') { k = i; break; } if (tell && e->limit && (u32)(n - (b - a) + k) > e->limit) { k = (int)e->limit - (n - (b - a)); if (k < 0) k = 0; notify_parent(w, 0x501); if (w->dead) return; t = edit_text(w); }
  u16 *r = need(malloc(((size_t)(n - (b - a) + k) + 1) * 2)); memcpy(r, t, (size_t)a * 2); for (int i = 0; i < k; i++) { u16 c = s[i]; if (w->style & 8 && c >= 'a' && c <= 'z') c -= 32; if (w->style & 16 && c >= 'A' && c <= 'Z') c += 32; r[a + i] = c; } memcpy(r + a + k, t + b, (size_t)(n - b + 1) * 2);
  set_text(w, r); free(r); e->changed = 1; find_lines(w); select_text(w, a + k, a + k); if (tell) { notify_parent(w, 0x400); if (!w->dead) notify_parent(w, 0x300); }
}
static void copy(Window *w) { Edit *e = w->data; int a = e->from < e->at ? e->from : e->at, b = e->from < e->at ? e->at : e->from; if (a == b || e->hide) return; u16 *s = shown(w, a, b - a); char *c = dup8(s); mac_set_clipboard(c); free(c); free(s); }
static int place_at(Window *w, int x, int y) { Edit *e = w->data; int i = w->style & 4 ? e->top + (y < 0 ? -1 : y / font_height(letters_of(w))) : 0; if (i < 0) i = 0; if (i >= e->lines) i = e->lines - 1; int at = e->line[i], n = line_length(w, i), left = line_x(w, i), best = 0; for (int k = 1; k <= n; k++) { int a = width_to(w, at, at + k - 1), b = width_to(w, at, at + k); if (x - left >= (a + b) / 2) best = k; else break; } return at + best; }
static void paint_edit(Window *w, H dc) {
  Edit *e = w->data; Box b = client(w); int off = !!(w->style & DISABLED), focus = (u32)(u64)GetFocus_() == w->handle, high = font_height(letters_of(w)), many = w->style & 4; if (!e->line || e->width != b.r - 6) find_lines(w); background(w, off || w->style & 0x800 ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT, dc, &b); if (w->dead) return; if (e->back != ~0u) fill(dc, &b, e->back);
  SelectObject_(dc, (H)(u64)letters_of(w)); u32 color = off ? GRAY : GetTextColor_(dc); int a = e->from < e->at ? e->from : e->at, z = e->from < e->at ? e->at : e->from, y = many ? 1 : (b.b - high) / 2; if (y < 0) y = 0; if (!focus && !(w->style & 0x100)) a = z = e->at;
  for (int i = many ? e->top : 0; i < e->lines && y < b.b; i++, y += high) {
    int at = e->line[i], n = line_length(w, i), x = line_x(w, i); u16 *s = shown(w, at, n); SetTextColor_(dc, color); text_at(dc, x, y, s, n); int p = a > at ? a - at : 0, q = z - at < n ? z - at : n;
    if (q > p) { int l = x + text_width(letters_of(w), s, p), m = text_width(letters_of(w), s + p, q - p); Box sel = {l, y, l + m, y + high}; fill(dc, &sel, BLUE); SetTextColor_(dc, 0xFFFFFF); text_at(dc, l, y, s + p, q - p); }
    if (focus && !off && a == z && e->at >= at && line_of(e, e->at) == i) { int cx = x + text_width(letters_of(w), s, e->at - at); vline(dc, cx, y, high, 0); note_caret(w, cx, y, high); } free(s); // shortcut: the caret does not blink
  }
  if (many) bar(w, e->top, page_lines(w), e->lines);
}
static char *plain_text(const char *s, size_t n) { // from RTF: leaves out commands and the groups that hold no text
  char *o = need(malloc(n * 4 + 1)); size_t k = 0; int skip = 0, depth = 0; if (n < 5 || memcmp(s, "{\\rtf", 5)) { memcpy(o, s, n); o[n] = 0; return o; }
  for (size_t i = 0; i < n;) {
    char c = s[i++]; if (c == '{') { depth++; continue; } if (c == '}') { if (skip == depth) skip = 0; depth--; continue; } if (c == '\r' || c == '\n') continue; if (c != '\\') { if (!skip) o[k++] = c; continue; } if (i >= n) break; c = s[i];
    if (c == '\\' || c == '{' || c == '}') { if (!skip) o[k++] = c; i++; continue; } if (c == '*') { if (!skip) skip = depth; i++; continue; } if (c == '~') { if (!skip) o[k++] = ' '; i++; continue; } if (c == '\'') { unsigned v = 0; if (i + 3 <= n) sscanf(s + i + 1, "%2x", &v); i += 3; if (!skip && v) { if (v < 128) o[k++] = (char)v; else { if (v == 0x92 || v == 0x91) o[k++] = '\''; else if (v == 0x93 || v == 0x94) o[k++] = '"'; else { o[k++] = (char)(0xC0 | v >> 6); o[k++] = (char)(0x80 | (v & 63)); } } } continue; }
    char word[32]; size_t m = 0; while (i < n && ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z')) { if (m < 31) word[m++] = s[i]; i++; } word[m] = 0; if (!m) { i++; continue; } while (i < n && (s[i] == '-' || (s[i] >= '0' && s[i] <= '9'))) i++; if (i < n && s[i] == ' ') i++;
    if (!strcmp(word, "fonttbl") || !strcmp(word, "colortbl") || !strcmp(word, "stylesheet") || !strcmp(word, "info") || !strcmp(word, "pict")) { if (!skip) skip = depth; } else if (skip) continue; else if (!strcmp(word, "par") || !strcmp(word, "line")) { o[k++] = '\r'; o[k++] = '\n'; } else if (!strcmp(word, "tab")) o[k++] = ' ';
  }
  o[k] = 0; return o;
}
static u64 stream_in(Window *w, u64 lp) { // asks the program for the text piece by piece: cookie, error, function
  u64 cookie = getp((void *)lp, 0), fn; if (is32) fn = *(u32 *)(lp + 8); else memcpy(&fn, (void *)(lp + 12), 8); char *all = NULL; size_t n = 0; u8 *buf = need(mem_alloc(4096, 1)); i32 *got = need(mem_alloc(4, 1));
  for (;;) { *got = 0; if ((u32)CALL(fn, cookie, (u64)buf, 4096, (u64)got) || *got <= 0 || *got > 4096) break; all = need(realloc(all, n + (size_t)*got)); memcpy(all + n, buf, (size_t)*got); n += (size_t)*got; } mem_free(buf); mem_free(got); if (w->dead) { free(all); return 0; }
  char *t; if (n > 1 && !memcmp(all, "\xFF\xFE", 2)) { u16 *u = need(calloc(n / 2 + 1, 2)); memcpy(u, all + 2, n - 2); t = dup8(u); free(u); } else t = plain_text(all ? all : "", n); u16 *u = dup16(t); set_text(w, u); free(u); free(t); free(all); find_lines(w); select_text(w, 0, 0); return n;
}
static int combo_key(Window *w, u64 key); // Enter or Escape in the field of a ComboBoxEx32
static u64 WIN edit_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); u64 r = 0; if (!w) return 0; Edit *e = w->data; if (!e && msg != WM_CREATE) return DefWindowProcW_(h, msg, wp, lp); if (msg != WM_SETFONT && own_font(w, msg, wp, lp, &r)) return r; int many = !!(w->style & 4), fixed = !!(w->style & 0x800), n = (int)wlen(edit_text(w));
  switch (msg) {
    case WM_CREATE: e = w->data = need(calloc(1, sizeof *e)); e->limit = 30000; e->back = ~0u; if (w->style & 0x20) e->hide = '*'; { char *c = dup8(w->cls->name); e->rich = !strncasecmp(c, "rich", 4); free(c); } if (many) e->limit = 0; find_lines(w); return 0;
    case WM_NCDESTROY: free(e->line); free(e); w->data = NULL; return 0; case WM_SETFONT: w->font = (u32)wp; find_lines(w); invalidate(w, NULL, 1); return 0; case WM_SIZE: find_lines(w); invalidate(w, NULL, 1); return 0;
    case WM_GETDLGCODE: return (u64)(0x89 | (many ? 4 : 0)) & ~(u64)(many && fixed ? 4 : 0);
    case WM_SETTEXT: { u16 *s = lp ? dup16_of((u16 *)lp) : dup16(""); if (!many) for (u16 *c = s; *c; c++) if (*c == '\r' || *c == '\n') { *c = 0; break; } set_text(w, s); free(s); e->left = e->top = 0; e->changed = 0; find_lines(w); select_text(w, 0, 0); if (!many) { notify_parent(w, 0x400); if (!w->dead) notify_parent(w, 0x300); } return 1; }
    case WM_PAINT: { u8 ps[80]; H dc = BeginPaint_(h, ps); paint_edit(w, dc); EndPaint_(h, ps); return 0; }
    case WM_ENABLE: invalidate(w, NULL, 1); return 0; case WM_SETFOCUS: case WM_KILLFOCUS: invalidate(w, NULL, 1); notify_parent(w, msg == WM_SETFOCUS ? 0x100 : 0x200); return 0;
    case WM_LBUTTONDOWN: SetFocus_(h); if (w->dead) return 0; SetCapture_(h); if ((i16)lp >= client(w).r && w->style & 0x200000) { e->from = e->at; e->top = bar_place(w, (i16)(lp >> 16), page_lines(w), e->lines); w->user_drag = 2; invalidate(w, NULL, 1); return 0; } { int at = place_at(w, (i16)lp, (i16)(lp >> 16)); w->user_drag = 1; select_text(w, wp & 4 ? e->from : at, at); return 0; }
    case WM_LBUTTONDBLCLK: { const u16 *t = edit_text(w); int a = place_at(w, (i16)lp, (i16)(lp >> 16)), b = a; while (a > 0 && t[a - 1] > ' ') a--; while (b < n && t[b] > ' ') b++; select_text(w, a, b); return 0; }
    case WM_MOUSEMOVE: if (w->user_drag == 1) select_text(w, e->from, place_at(w, (i16)lp, (i16)(lp >> 16))); else if (w->user_drag == 2) { e->top = bar_place(w, (i16)(lp >> 16), page_lines(w), e->lines); invalidate(w, NULL, 1); } return 0;
    case WM_LBUTTONUP: if (w->user_drag) { w->user_drag = 0; ReleaseCapture_(); } return 0;
    case WM_MOUSEWHEEL: if (many) { int most = e->lines - page_lines(w), d = (i16)(wp >> 16); e->top -= d / 40; if (e->top > most) e->top = most; if (e->top < 0) e->top = 0; invalidate(w, NULL, 1); } return 0;
    case WM_CHAR: {
      if (wp < 32 && wp != 8 && wp != 13 && wp != 9) { if (wp == 3) copy(w); else if (wp == 1) select_text(w, 0, n); else if (wp == 22) tell(w, WM_PASTE, 0, 0); else if (wp == 24) tell(w, WM_CUT, 0, 0); return 0; } if (fixed) return 0; if (wp == 9 && !many) return 0; if (wp == 13 && !many) return 0; if (wp == 127) return 0;
      if (wp == 8) { if (e->from == e->at) { if (!e->at) return 0; const u16 *t = edit_text(w); e->from = e->at - (e->at > 1 && t[e->at - 1] == '\n' && t[e->at - 2] == '\r' ? 2 : e->at > 1 && t[e->at - 1] >> 10 == 0x37 ? 2 : 1); } replace(w, u"", 1); return 0; }
      if (w->style & 0x2000 && (wp < '0' || wp > '9')) { mac_beep(); return 0; } u16 s[3] = {(u16)wp, 0, 0}; if (wp == 13) { s[0] = '\r'; s[1] = '\n'; } replace(w, s, 1); return 0;
    }
    case WM_KEYDOWN: {
      if ((wp == 13 || wp == 27) && w->parent && combo_key(w->parent, wp)) return 0;
      int shift = ui_keys[16], at = e->at, i = line_of(e, at); switch (wp) {
        case 37: if (e->from != at && !shift) at = e->from < at ? e->from : at; else if (at) { const u16 *t = edit_text(w); at -= at > 1 && t[at - 1] == '\n' ? 2 : 1; } break; case 39: if (e->from != at && !shift) at = e->from > at ? e->from : at; else if (at < n) at += edit_text(w)[at] == '\r' ? 2 : 1; break;
        case 36: at = ui_keys[17] ? 0 : e->line[i]; break; case 35: at = ui_keys[17] ? n : e->line[i] + line_length(w, i); break;
        case 38: case 40: case 33: case 34: { if (!many) return 0; int to = i + (wp == 38 ? -1 : wp == 40 ? 1 : wp == 33 ? -page_lines(w) : page_lines(w)), x = line_x(w, i) + width_to(w, e->line[i], at); if (to < 0) to = 0; if (to >= e->lines) to = e->lines - 1; int keep = e->top; e->top = to; at = place_at(w, x, 0); e->top = keep; break; }
        case 46: if (!fixed) { if (e->from == at) { if (at == n) return 0; e->from = at + (edit_text(w)[at] == '\r' ? 2 : 1); } replace(w, u"", 1); } return 0; default: return 0; } select_text(w, shift ? e->from : at, at); return 0;
    }
    case WM_COPY: copy(w); return 0; case WM_CUT: copy(w); if (!fixed && !e->hide) replace(w, u"", 1); return 0; case WM_CLEAR: if (!fixed) replace(w, u"", 1); return 0;
    case WM_PASTE: { char *t = fixed ? NULL : mac_clipboard(); if (t) { u16 *s = dup16(t); replace(w, s, 1); free(s); free(t); } return 0; }
    case 0xB0: { u32 a = (u32)(e->from < e->at ? e->from : e->at), b = (u32)(e->from < e->at ? e->at : e->from); if (wp) *(u32 *)wp = a; if (lp) *(u32 *)lp = b; return (a & 0xFFFF) | b << 16; }
    case 0xB1: if ((i32)wp == -1) select_text(w, e->at, e->at); else select_text(w, (i32)wp, (i32)lp < 0 ? n : (i32)lp); return 0; case 0x437: select_text(w, *(i32 *)lp, ((i32 *)lp)[1] < 0 ? n : ((i32 *)lp)[1]); return (u64)e->at;
    case 0xB6: e->top += (i32)lp; if (e->top > e->lines - 1) e->top = e->lines - 1; if (e->top < 0) e->top = 0; invalidate(w, NULL, 1); return 1; case 0xB7: show_caret(w); return 0; case 0xB8: return (u64)e->changed; case 0xB9: e->changed = wp != 0; return 0; case 0xBA: return (u64)e->lines;
    case 0xBB: { int i = (i32)wp < 0 ? line_of(e, e->at) : (int)wp; return i < e->lines ? (u64)e->line[i] : ~0ull; } case 0xC1: return (u64)line_length(w, (i32)wp < 0 ? line_of(e, e->at) : line_of(e, (int)wp)); case EM_REPLACESEL: replace(w, (u16 *)lp, 1); return 0;
    case 0xC4: { int i = (int)wp; if (i >= e->lines) return 0; int k = line_length(w, i), cap = *(u16 *)lp; if (k > cap) k = cap; memcpy((void *)lp, edit_text(w) + e->line[i], (size_t)k * 2); return (u64)k; } case 0xC5: e->limit = (u32)wp ? (u32)wp : 0; return 0; case 0x435: e->limit = (u32)lp; return 0; case 0xD5: return e->limit ? e->limit : 0x7FFFFFFE;
    case 0xC9: return (u64)line_of(e, (i32)wp < 0 ? e->at : (int)wp); case 0xCC: e->hide = (u16)wp; invalidate(w, NULL, 1); return 0; case 0xD2: return e->hide; case 0xCE: return (u64)(many ? e->top : 0); case 0xCF: if (wp) w->style |= 0x800; else w->style &= ~0x800u; invalidate(w, NULL, 1); return 1;
    case 0x443: if (e->rich) { e->back = wp ? ~0u : (u32)lp & 0xFFFFFF; invalidate(w, NULL, 1); } return 0; case 0x449: return e->rich ? stream_in(w, lp) : 0;
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- list boxes ----------
typedef struct { u16 *text; u64 data; int on; } Row; typedef struct { Row *v; int n, top, at, high, bar; Window *combo; } List; // at: the selected row, -1 is none
static int rows_fit(Window *w) { List *l = w->data; int n = client(w).b / l->high; return n > 0 ? n : 1; }
static void see_row(Window *w, int i) { List *l = w->data; int fit = rows_fit(w); if (i >= 0) { if (i < l->top) l->top = i; if (i >= l->top + fit) l->top = i - fit + 1; } if (l->top > l->n - fit) l->top = l->n - fit; if (l->top < 0) l->top = 0; if (l->bar && !(w->style & 0x200000) == (l->n > fit || w->style & 0x1000)) { w->style ^= 0x200000; set_position(w, 0, 0, 0, 0, 0, 1 | 2 | 4 | 0x10 | 0x20); if (w->dead) return; } invalidate(w, NULL, 1); } // the scroll bar only shows when there is something to scroll
static int compare(const u16 *a, const u16 *b) { int c; return (int)((u32 WIN (*)(u32, u32, const u16 *, int, const u16 *, int))find_entry("CompareStringW", &c)->fn)(0, 1, a, -1, b, -1) - 2; }
static int add_row(List *l, int at, u16 *text, u64 data) { l->v = need(realloc(l->v, sizeof(Row) * (size_t)(l->n + 1))); memmove(l->v + at + 1, l->v + at, sizeof(Row) * (size_t)(l->n - at)); l->v[at] = (Row){.text = text, .data = data}; l->n++; if (l->at >= at) l->at++; return at; }
static void drop_row(List *l, int i) { Row *r = &l->v[i]; free(r->text); memmove(r, r + 1, sizeof(Row) * (size_t)(l->n - i - 1)); l->n--; if (l->at == i) l->at = -1; else if (l->at > i) l->at--; }
static int find_row(List *l, int after, const u16 *t, int whole) { char *a = dup8(t), *b; int r = -1; for (int k = 1; k <= l->n && r < 0; k++) { int i = (after + k) % l->n; if (i < 0) i += l->n; if (!l->v[i].text) continue; b = dup8(l->v[i].text); if (whole ? !strcasecmp(a, b) : !strncasecmp(a, b, strlen(a))) r = i; free(b); } free(a); return r; }
static void paint_list(Window *w, H dc) {
  List *l = w->data; Box b = client(w); background(w, WM_CTLCOLORLISTBOX, dc, &b); if (w->dead) return; u32 color = GetTextColor_(dc); SelectObject_(dc, (H)(u64)letters_of(w)); int focus = (u32)(u64)GetFocus_() == w->handle, y = 0;
  for (int i = l->top; i < l->n && y < b.b; i++, y += l->high) {
    Row *r = &l->v[i]; Box k = {0, y, b.r, y + l->high}; int on = r->on || i == l->at; if (w->style & 0x30 && !l->combo) { owner_draws(w, 2, (u32)i, (on ? 1u : 0) | (focus && on ? 16u : 0), dc, &k, r->data); continue; } if (on) fill(dc, &k, BLUE); SetTextColor_(dc, on ? 0xFFFFFF : w->style & DISABLED ? GRAY : color);
    k.l = 4; if (r->text) draw_text(dc, r->text, -1, &k, ONE_LINE | VCENTER | NO_PREFIX);
  }
  bar(w, l->top, rows_fit(w), l->n);
}
static void close_combo(Window *list, int take); static void choose_row(Window *w, int i, int tell) { List *l = w->data; if (i >= l->n) i = l->n - 1; if (i < 0) return; l->at = i; see_row(w, i); if (tell && !l->combo) notify_parent(w, 1); }
static u64 list_common(Window *w, u32 msg, u64 wp, u64 lp, int *known) { // mouse and keys
  List *l = w->data; H h = ME(w); *known = 1; int row = l->top + (i16)(lp >> 16) / l->high, x = (i16)lp, y = (i16)(lp >> 16); Box c = client(w); u64 r;
  if (msg == WM_SETFONT) { w->font = (u32)wp; if (!(w->style & 0x30)) l->high = font_height(letters_of(w)) + (l->combo ? 4 : 0); see_row(w, -1); return 0; } if (own_font(w, msg, wp, lp, &r)) return r;
  switch (msg) {
    case WM_NCDESTROY: while (l->n) drop_row(l, l->n - 1); free(l->v); free(l); w->data = NULL; return 0; case WM_GETDLGCODE: return 0x81; case WM_ENABLE: case WM_SIZE: see_row(w, -1); return 0;
    case WM_PAINT: { u8 ps[80]; H dc = BeginPaint_(h, ps); paint_list(w, dc); EndPaint_(h, ps); return 0; }
    case WM_SETFOCUS: case WM_KILLFOCUS: invalidate(w, NULL, 1); if (!l->combo) notify_parent(w, msg == WM_SETFOCUS ? 4 : 5); return 0;
    case WM_LBUTTONDOWN: if (l->combo && (x < 0 || y < 0 || x > c.r + 17 || y >= c.b)) { close_combo(w, 0); return 0; } if (!l->combo) { SetFocus_(h); if (w->dead) return 0; SetCapture_(h); } if (x >= c.r && w->style & 0x200000) { w->user_drag = 2; l->top = bar_place(w, y, rows_fit(w), l->n); see_row(w, -1); return 0; } w->user_drag = 1; if (row >= 0 && row < l->n) { if (w->style & 8) l->v[row].on ^= 1; choose_row(w, row, 1); } return 0;
    case WM_MOUSEMOVE: if (w->user_drag == 2) { l->top = bar_place(w, y, rows_fit(w), l->n); see_row(w, -1); } else if (l->combo && x >= 0 && x < c.r && y >= 0 && y < c.b && row < l->n && row != l->at) { l->at = row; invalidate(w, NULL, 1); } return 0;
    case WM_LBUTTONUP: { int was = w->user_drag; w->user_drag = 0; if (l->combo) { if (was != 2 && x >= 0 && x < c.r && y >= 0 && y < c.b && row < l->n) close_combo(w, 1); } else if (was) ReleaseCapture_(); return 0; }
    case WM_LBUTTONDBLCLK: if (!l->combo) notify_parent(w, 2); return 0; case WM_MOUSEWHEEL: l->top -= (i16)(wp >> 16) / 40; if (l->top < 0) l->top = 0; see_row(w, -1); return 0;
    case WM_KEYDOWN: { int to = l->at; switch (wp) { case 38: to--; break; case 40: to++; break; case 33: to -= rows_fit(w); break; case 34: to += rows_fit(w); break; case 36: to = 0; break; case 35: to = l->n - 1; break; default: return 0; } choose_row(w, to < 0 ? 0 : to, 1); return 0; }
    case WM_CHAR: if (wp >= 32 && l->n) { u16 t[2] = {(u16)wp, 0}; int i = find_row(l, l->at, t, 0); if (i >= 0) choose_row(w, i, 1); } return 0;
  }
  *known = 0; return 0;
}
static List *new_list(Window *w, int more) { List *l = w->data = need(calloc(1, sizeof *l)); l->at = -1; l->high = font_height(letters_of(w)) + more; return l; }
static int measured(Window *w, u32 kind, int high) { // the program says how high the rows are that it draws itself. shortcut: all rows are as high as the first
  static const char k[] = "iiiiip"; if (!(w->style & 0x30) || !w->parent) return high; void *p = need(mem_alloc(64, 1)); set(p, k, 0, kind); set(p, k, 1, w->id); set(p, k, 4, (u32)high); tell(w->parent, WM_MEASUREITEM, w->id, (u64)p); int n = (int)get(p, k, 4); mem_free(p); return n > 0 && n < 1000 ? n : high;
}
static u64 WIN listbox_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; List *l = w->data; if (msg == WM_CREATE) { l = new_list(w, 0); l->bar = w->style & 0x200000; w->style &= ~0x100000u; l->high = measured(w, 2, l->high); if (w->dead) return 0; see_row(w, -1); return 0; } if (!l) return DefWindowProcW_(h, msg, wp, lp); int known, i = (i32)wp, there = i >= 0 && i < l->n; u64 r = list_common(w, msg, wp, lp, &known); if (known) return r; int texts = !(w->style & 0x30) || w->style & 0x40;
  switch (msg) {
    case WM_CTLCOLORLISTBOX: if (l->combo && l->combo->parent) return tell(l->combo->parent, msg, wp, lp); break;
    case LB_ADDSTRING: { int at = l->n; if (texts && w->style & 2) for (at = 0; at < l->n && compare(l->v[at].text, (u16 *)lp) <= 0; at++); at = add_row(l, at, texts ? dup16_of((u16 *)lp) : NULL, texts ? 0 : lp); see_row(w, -1); return (u64)at; } case LB_INSERTSTRING: { int at = add_row(l, i < 0 || i > l->n ? l->n : i, texts ? dup16_of((u16 *)lp) : NULL, texts ? 0 : lp); see_row(w, -1); return (u64)at; }
    case 0x182: if (!there) return ~0ull; drop_row(l, i); see_row(w, -1); return (u64)l->n; case 0x184: while (l->n) drop_row(l, l->n - 1); l->at = -1; l->top = 0; invalidate(w, NULL, 1); return 0;
    case 0x185: for (int k = 0; k < l->n; k++) if ((i32)lp == -1 || k == (i32)lp) l->v[k].on = wp != 0; invalidate(w, NULL, 1); return 0; case 0x186: if (i >= l->n) return ~0ull; l->at = i < 0 ? -1 : i; see_row(w, l->at); return i < 0 ? ~0ull : (u64)i; case 0x187: return there ? (u64)(w->style & 8 ? l->v[i].on : i == l->at) : ~0ull; case 0x188: return (u64)(i64)l->at;
    case LB_GETTEXT: { if (!there) return ~0ull; if (!texts) { putp((void *)lp, 0, l->v[i].data); return is32 ? 4 : 8; } size_t n = wlen(l->v[i].text); memcpy((void *)lp, l->v[i].text, n * 2 + 2); return n; } case 0x18A: return !there ? ~0ull : texts ? wlen(l->v[i].text) : 4; case 0x18B: return (u64)l->n;
    case LB_FINDSTRING: case LB_FINDSTRINGEXACT: return (u64)(i64)find_row(l, i, (u16 *)lp, msg == LB_FINDSTRINGEXACT); case LB_SELECTSTRING: { int k = find_row(l, i, (u16 *)lp, 0); if (k >= 0) { l->at = k; see_row(w, k); } return (u64)(i64)k; }
    case 0x190: { u64 n = 0; for (int k = 0; k < l->n; k++) n += (u64)l->v[k].on; return n; } case 0x191: { u64 n = 0; for (int k = 0; k < l->n && n < wp; k++) if (l->v[k].on) ((u32 *)lp)[n++] = (u32)k; return n; } case 0x18E: return (u64)l->top; case 0x197: l->top = i; see_row(w, -1); return 0;
    case 0x198: if (!there) return ~0ull; *(Box *)lp = (Box){0, (i - l->top) * l->high, client(w).r, (i - l->top + 1) * l->high}; return 1; case 0x199: return there ? l->v[i].data : ~0ull; case 0x19A: if (!there) return ~0ull; l->v[i].data = lp; return 0; case 0x1A0: if (lp) l->high = (int)(lp & 0xFFFF); return 0; case 0x1A1: return (u64)l->high; case 0x1A8: return (u64)(l->n + i);
    case 0x1A9: { Box b = client(w); int x = (i16)lp, y = (i16)(lp >> 16), at = l->top + (y < 0 ? -1 : y / l->high); if (at >= l->n) at = l->n - 1; return (u64)(u16)(at < 0 ? 0 : at) | (x < 0 || y < 0 || x >= b.r || y >= b.b ? 0x10000 : 0); } // the row at a point, and whether that lies outside
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- combo boxes ----------
typedef struct { Window *list, *edit; int open, drop, before, ex, changed; u32 styles; u64 images; } Combo; // drop: the height with the list. ex: it is a ComboBoxEx32
static int combo_high(Window *w) { return font_height(letters_of(w)) + 8; }
static void combo_changed(Window *w) { Combo *c = w->data; List *l = c->list->data; if (c->edit && l->at >= 0 && l->v[l->at].text) { u16 *t = give16_of(l->v[l->at].text); tell(c->edit, WM_SETTEXT, 0, (u64)t); mem_free(t); if (!c->edit->dead) tell(c->edit, 0xB1, 0, is32 ? 0xFFFFFFFF : ~0ull); } invalidate(w, NULL, 1); }
static void open_combo(Window *w) {
  Combo *c = w->data; List *l = c->list->data; if (c->open || w->style & DISABLED) return; notify_parent(w, 7); if (w->dead) return; Box b = screen_box(w), s = mac_screen(1); int rows = l->n < 1 ? 1 : l->n > 20 ? 20 : l->n, high = rows * l->high + 2; if (high > c->drop - (w->r.b - w->r.t) && c->drop > 60) high = c->drop - (w->r.b - w->r.t); int y = b.b + high > s.b ? b.t - high : b.b;
  c->before = l->at; c->list->style = (c->list->style & ~0x200000u) | (l->n * l->high > high - 2 ? 0x200000 : 0); set_position(c->list, 0, b.l, y, b.r - b.l, high, 0x10); see_row(c->list, l->at); c->open = 1; show(c->list, 1); SetCapture_(ME(c->list)); invalidate(w, NULL, 1);
}
static void close_combo(Window *list, int take) { Window *w = ((List *)list->data)->combo; Combo *c = w->data; List *l = list->data; if (!c->open) return; c->open = 0; ReleaseCapture_(); show(list, 0); if (!take) l->at = c->before; notify_parent(w, 8); if (w->dead) return; if (take) { combo_changed(w); notify_parent(w, 9); if (!w->dead) notify_parent(w, 1); } if (!w->dead) invalidate(w, NULL, 1); }
// ComboBoxEx32: the same box, with items that are records, and a parent that hears when typing in it is over. shortcut: no pictures
static const char ITEMEX[] = "ippiiiiip"; // what counts, place, text, room, picture, chosen picture, overlay, indent, number
static void field_text(Window *w, void *out, int room, int wide) { // what a window's text is, cut to fit
  if (room < 1) return; u16 *t = window_text(w); size_t n = wlen(t); if (wide) { if (n >= (size_t)room) n = (size_t)room - 1; memcpy(out, t, n * 2); ((u16 *)out)[n] = 0; } else { char *a = dup8(t); snprintf(out, (size_t)room, "%s", a); free(a); } free(t);
}
static void combo_note(Window *w, int code, int why) { // WM_NOTIFY. why: 0 it begins, else it ended by losing the keys (1), Enter (2) or Escape (3)
  Combo *c = w->data; Window *p = w->parent; if (!p) return; int hdr = is32 ? 12 : 24, wide = p->wide; u8 *m = need(mem_alloc((size_t)hdr + 8 + 520 + 4, 1));
  set(m, "ppi", 0, w->handle); set(m, "ppi", 1, w->id); set(m, "ppi", 2, (u32)(why && !wide ? code + 1 : code));
  if (why && c->edit) { ((i32 *)(m + hdr))[0] = c->changed; ((i32 *)(m + hdr))[1] = -1; field_text(c->edit, m + hdr + 8, 260, wide); *(i32 *)(m + hdr + 8 + (wide ? 520 : 260)) = why; }
  tell(p, 0x4E, w->id, (u64)m); mem_free(m);
}
static int combo_key(Window *w, u64 key) { char *n = dup8(w->cls->name); int ex = !strcasecmp(n, "ComboBoxEx32") && w->data; free(n); if (ex) combo_note(w, -806, key == 13 ? 2 : 3); return ex; }
static u64 combo_put(Window *w, const u8 *p, int wide, int insert) {
  Combo *c = w->data; List *l = c->list->data; u32 mask = (u32)get(p, ITEMEX, 0); int i = (int)get(p, ITEMEX, 1), indent = mask & 0x10 ? (int)get(p, ITEMEX, 7) : 0; u64 from = get(p, ITEMEX, 2);
  int has = mask & 1 && from && (i64)from != -1 && from != 0xFFFFFFFF; indent = indent < 0 ? 0 : indent > 16 ? 16 : indent;
  u16 *own = has && !wide ? dup16((const char *)from) : NULL; const u16 *t = !has ? (const u16[]){0} : wide ? (const u16 *)from : own; size_t n = wlen(t), in = 2 * (size_t)indent;
  u16 *text = need(mem_alloc((n + in + 1) * 2, 0)); for (size_t k = 0; k < in; k++) text[k] = ' '; memcpy(text + in, t, (n + 1) * 2); free(own); u64 r = 1;
  if (!insert && i == -1) { if (has && c->edit) { tell(c->edit, WM_SETTEXT, 0, (u64)text); c->changed = 0; } } // the field itself
  else if (insert || (i >= 0 && i < l->n)) {
    int at = l->at; u64 number = !insert ? l->v[i].data : 0; if (mask & 0x20) number = get(p, ITEMEX, 8);
    if (!insert && has) tell(c->list, 0x182, (u64)i, 0);
    if (insert || has) r = tell(c->list, LB_INSERTSTRING, (u64)(i64)i, (u64)text);
    if ((i64)(i32)r >= 0) tell(c->list, 0x19A, insert ? r : (u64)i, number);
    if (!insert) { l->at = at; r = 1; }
  } else r = 0;
  mem_free(text); return r;
}
static u64 combo_get(Window *w, u8 *p, int wide) {
  Combo *c = w->data; List *l = c->list->data; u32 mask = (u32)get(p, ITEMEX, 0); int i = (int)get(p, ITEMEX, 1), room = (int)get(p, ITEMEX, 3); void *out = (void *)get(p, ITEMEX, 2);
  if (i == -1) { if (mask & 1 && c->edit && out) field_text(c->edit, out, room, wide); return 1; }
  if (i < 0 || i >= l->n) return 0; const u16 *t = l->v[i].text ? l->v[i].text : (const u16[]){0}; int spaces = 0; while (t[spaces] == ' ') spaces++;
  if (mask & 1 && out && room > 0) { if (wide) { size_t n = wlen(t + spaces); if (n >= (size_t)room) n = (size_t)room - 1; memcpy(out, t + spaces, n * 2); ((u16 *)out)[n] = 0; } else { char *a = dup8(t + spaces); snprintf(out, (size_t)room, "%s", a); free(a); } }
  if (mask & 0x10) set(p, ITEMEX, 7, (u64)spaces / 2); if (mask & 0x20) set(p, ITEMEX, 8, l->v[i].data); return 1;
}
static u64 combo_ex(Window *w, u32 msg, u64 wp, u64 lp) {
  Combo *c = w->data; u64 old;
  switch (msg) {
    case 0x401: case 0x40B: return combo_put(w, (const u8 *)lp, msg == 0x40B, 1);
    case 0x405: case 0x40C: return combo_put(w, (const u8 *)lp, msg == 0x40C, 0);
    case 0x404: case 0x40D: return combo_get(w, (u8 *)lp, msg == 0x40D);
    case 0x402: old = c->images; c->images = lp; return old; case 0x403: return c->images;
    case 0x406: return w->handle; case 0x407: return c->edit ? c->edit->handle : 0;
    case 0x408: old = c->styles; c->styles = wp ? (c->styles & ~(u32)wp) | ((u32)lp & (u32)wp) : (u32)lp; return old; case 0x409: return c->styles;
    case 0x40A: return (u64)c->changed;
  }
  return 0;
}
static u64 WIN combo_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); u64 r = 0; if (!w) return 0; Combo *c = w->data; int kind = w->style & 3; if (msg != WM_CREATE && !c) return DefWindowProcW_(h, msg, wp, lp); if (msg != WM_SETFONT && own_font(w, msg, wp, lp, &r)) return r; List *l = c && c->list ? c->list->data : NULL;
  static const struct { u16 cb, lb; } same[] = {{CB_ADDSTRING, LB_ADDSTRING}, {0x144, 0x182}, {0x146, 0x18B}, {0x147, 0x188}, {CB_GETLBTEXT, LB_GETTEXT}, {0x149, 0x18A}, {CB_INSERTSTRING, LB_INSERTSTRING}, {0x14B, 0x184}, {CB_FINDSTRING, LB_FINDSTRING}, {CB_SELECTSTRING, LB_SELECTSTRING}, {0x14E, 0x186}, {0x150, 0x199}, {0x151, 0x19A}, {CB_FINDSTRINGEXACT, LB_FINDSTRINGEXACT}};
  for (size_t i = 0; l && i < sizeof same / sizeof *same; i++) if (msg == same[i].cb) { r = tell(c->list, same[i].lb, wp, lp); if (msg == 0x14B && c->edit) { u16 *t = give16(""); tell(c->edit, WM_SETTEXT, 0, (u64)t); mem_free(t); } if (msg == 0x14B || msg == 0x14E || msg == CB_SELECTSTRING) combo_changed(w); return r; }
  if (c && c->ex && msg >= 0x401 && msg <= 0x40D) return combo_ex(w, msg, wp, lp);
  switch (msg) {
    case WM_CREATE: {
      c = w->data = need(calloc(1, sizeof *c)); { char *name = dup8(w->cls->name); c->ex = !strcasecmp(name, "ComboBoxEx32"); free(name); } c->drop = w->r.b - w->r.t; w->style &= ~0x200000u; w->ex &= ~0x200u; c->list = create_window(0x08000080, u"ComboLBox", NULL, 0x80800041u | (w->style & 0x100 ? 2 : 0), 0, 0, 10, 10, w->handle, 0, 0, 0, 1); if (!c->list) return ~0ull; ((List *)c->list->data)->combo = w;
      if (kind != 3) { Box b = client(w); c->edit = create_window(0, u"Edit", w->text ? w->text : u"", 0x40000080 | VISIBLE, 1, 3, b.r - 20, combo_high(w) - 6, w->handle, 1001, 0, 0, 1); } move_window(w, w->r.l, w->r.t, w->r.r - w->r.l, combo_high(w)); return 0;
    }
    case WM_NCDESTROY: if (c->list && !c->list->dead) destroy(c->list); free(c); w->data = NULL; return 0; case WM_SETFONT: w->font = (u32)wp; tell(c->list, msg, wp, lp); if (c->edit) tell(c->edit, msg, wp, lp); move_window(w, w->r.l, w->r.t, w->r.r - w->r.l, combo_high(w)); invalidate(w, NULL, 1); return 0;
    case WM_SIZE: { int high = w->r.b - w->r.t; if (high != combo_high(w)) { c->drop = high; move_window(w, w->r.l, w->r.t, w->r.r - w->r.l, combo_high(w)); } if (c->edit) move_window(c->edit, 1, 3, client(w).r - 20, combo_high(w) - 6); return 0; }
    case WM_GETDLGCODE: return 0x81; case WM_ENABLE: if (c->edit) { if (wp) c->edit->style &= ~DISABLED; else c->edit->style |= DISABLED; } invalidate(w, NULL, 1); return 0; case WM_SETFOCUS: if (c->edit) SetFocus_(ME(c->edit)); invalidate(w, NULL, 1); notify_parent(w, 3); return 0; case WM_KILLFOCUS: if (c->open) close_combo(c->list, 0); invalidate(w, NULL, 1); notify_parent(w, 4); return 0;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC: if (w->parent) return tell(w->parent, msg, wp, lp); break; // of the field inside it
    case WM_COMMAND: if (c->edit && (u32)lp == c->edit->handle) { u32 code = wp >> 16 & 0xFFFF; if (code == 0x300) { c->changed = 1; notify_parent(w, 5); } else if (c->ex && code == 0x100) { c->changed = 0; combo_note(w, -804, 0); } else if (c->ex && code == 0x200) combo_note(w, -806, 1); } return 0;
    case WM_GETTEXT: case WM_GETTEXTLENGTH: if (c->edit) return tell(c->edit, msg, wp, lp); { const u16 *t = l->at >= 0 && l->v[l->at].text ? l->v[l->at].text : u""; size_t n = wlen(t); if (msg == WM_GETTEXTLENGTH) return n; if (!wp) return 0; if (n >= wp) n = wp - 1; memcpy((void *)lp, t, n * 2); ((u16 *)lp)[n] = 0; return n; } case WM_SETTEXT: if (c->edit) return tell(c->edit, msg, wp, lp); return ~0ull;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: SetFocus_(h); if (w->dead) return 0; if (c->open) close_combo(c->list, 0); else open_combo(w); return 0; case WM_MOUSEWHEEL: return 0;
    case WM_KEYDOWN: if (c->open && (wp == 13 || wp == 27)) { close_combo(c->list, wp == 13); return 0; } if (wp == 115) { if (c->open) close_combo(c->list, 1); else open_combo(w); return 0; } { int was = l->at; tell(c->list, msg, wp, lp); if (l->at != was && !c->open) { combo_changed(w); notify_parent(w, 1); } return 0; } case WM_CHAR: { int was = l->at; tell(c->list, msg, wp, lp); if (l->at != was && !c->open) { combo_changed(w); notify_parent(w, 1); } return 0; }
    case 0x140: return c->edit ? tell(c->edit, 0xB0, wp, lp) : 0; case 0x142: if (!c->edit) return ~0ull; tell(c->edit, 0xB1, (u64)(i64)(i16)lp, (u64)(i64)(i16)(lp >> 16)); return 1;
    case 0x14F: if (wp) open_combo(w); else if (c->open) close_combo(c->list, 0); return 1; case 0x157: return (u64)c->open; case 0x152: *(Box *)lp = screen_box(w); ((Box *)lp)->b += c->drop; return 1; case 0x154: return (u64)((i32)wp == -1 ? combo_high(w) - 6 : l->high); case 0x153: if ((i32)wp != -1) l->high = (int)lp; return 0; case 0x141: if (c->edit) tell(c->edit, 0xC5, wp, 0); return 1;
    case WM_PAINT: {
      u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w); int off = !!(w->style & DISABLED), focus = (u32)(u64)GetFocus_() == w->handle, d = is_dark(w); SelectObject_(dc, (H)(u64)letters_of(w)); fill(dc, &b, d ? off ? 0x2B2B2B : 0x383838 : off ? 0xCCCCCC : kind == 3 ? 0xE1E1E1 : 0xFFFFFF); frame(dc, &b, focus || c->open ? BLUE : d ? 0x9B9B9B : 0xADADAD); draw_arrow(dc, b.r - 14, b.b / 2 - 2, off ? GRAY : d ? 0xE0E0E0 : 0x404040); SetTextColor_(dc, d ? 0xE0E0E0 : 0);
      if (kind == 3) { Box t = {5, 1, b.r - 18, b.b - 1}; SetBkMode_(dc, 1); if (l->at >= 0) { if (w->style & 0x30 && !(w->style & 0x200)) owner_draws(w, 3, (u32)l->at, 0x1000, dc, &t, l->v[l->at].data); else label(dc, l->v[l->at].text, t, ONE_LINE | VCENTER | NO_PREFIX, off); } } EndPaint_(h, ps); return 0;
    }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

static u32 WIN GetComboBoxInfo_(H h, u8 *p) {
  static const char k[] = "iiiiiiiiiippp"; Window *w = window((u64)h); char *name = w ? dup8(w->cls->name) : NULL; int good = name && (!strcasecmp(name, "ComboBox") || !strcasecmp(name, "ComboBoxEx32")) && w->data; free(name); if (!good) return fail(1400); // size, place of the text, place of the button, its state, the field, its text, its list
  Combo *c = w->data; int high = combo_high(w), r = client(w).r; Box v[2] = {{3, 3, r - 19, high - 3}, {r - 18, 1, r - 1, high - 1}}; for (int i = 0; i < 8; i++) set(p, k, 1 + i, (u32)((i32 *)v)[i]); set(p, k, 9, c->open ? 8 : 0); set(p, k, 10, w->handle); set(p, k, 11, c->edit ? c->edit->handle : w->handle); set(p, k, 12, c->list->handle); return 1;
}

// ---------- progress bars ----------
typedef struct { i32 low, high, at, step; u32 color, back; int endless; } Progress;
static u64 WIN progress_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); u64 r = 0; if (!w) return 0; Progress *p = w->data; if (msg == WM_CREATE) { p = w->data = need(calloc(1, sizeof *p)); p->high = 100; p->step = 10; p->color = 0x25B006; p->back = 0xE6E6E6; return 0; } if (!p) return DefWindowProcW_(h, msg, wp, lp); if (own_font(w, msg, wp, lp, &r)) return r; i32 old = p->at;
  switch (msg) {
    case WM_NCDESTROY: free(p); w->data = NULL; return 0; case 0x401: p->low = (u16)lp; p->high = (u16)(lp >> 16); break; case 0x406: p->low = (i32)wp; p->high = (i32)lp; break; case 0x402: p->at = (i32)wp; break; case 0x403: p->at += (i32)wp; break; case 0x404: r = (u64)p->step; p->step = (i32)wp; return r; case 0x405: p->at += p->step; if (p->at > p->high) p->at = p->low; break;
    case 0x407: if (lp) { ((i32 *)lp)[0] = p->low; ((i32 *)lp)[1] = p->high; } return (u64)(i64)(wp ? p->low : p->high); case 0x408: return (u64)(i64)p->at; case 0x409: p->color = (u32)lp & 0xFFFFFF; break; case 0x2001: p->back = (u32)lp & 0xFFFFFF; break; case 0x40A: p->endless = wp != 0; break; case 0x410: case 0x411: return 1;
    case WM_PAINT: { u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w); fill(dc, &b, p->back); frame(dc, &b, 0xBCBCBC); i64 all = (i64)p->high - p->low, part = p->at - (i64)p->low; if (part < 0) part = 0; if (part > all) part = all; Box f = {1, 1, all > 0 ? 1 + (int)((b.r - 2) * part / all) : 1, b.b - 1}; if (p->endless) f = (Box){b.r / 3, 1, b.r * 2 / 3, b.b - 1}; fill(dc, &f, p->color); EndPaint_(h, ps); return 0; }
    default: return DefWindowProcW_(h, msg, wp, lp);
  }
  if (p->at > p->high) p->at = p->high; if (p->at < p->low) p->at = p->low; invalidate(w, NULL, 0); return (u64)(i64)old;
}

// ---------- sliders ----------
typedef struct { i32 low, high, at, line, page; int held; } Slider;
static Box thumb(Window *w, Slider *s) { Box b = client(w); i64 all = (i64)s->high - s->low; int x = 6 + (all > 0 ? (int)((i64)(b.r - 21) * ((i64)s->at - s->low) / all) : 0), y = b.b / 2; return (Box){x, y - 9 < 0 ? 0 : y - 9, x + 9, y + 9}; }
static void slide(Window *w, i64 to, u32 why) { Slider *s = w->data; s->at = (i32)(to > s->high ? s->high : to < s->low ? s->low : to); invalidate(w, NULL, 0); if (w->parent) tell(w->parent, WM_HSCROLL, why | (why == 4 || why == 5 ? (u32)(u16)s->at << 16 : 0), w->handle); }
static u64 WIN slider_proc(H h, u32 msg, u64 wp, u64 lp) { // shortcut: always lying down, and without its small lines
  Window *w = window((u64)h); if (!w) return 0; Slider *s = w->data; if (msg == WM_CREATE) { s = w->data = need(calloc(1, sizeof *s)); s->high = 100; s->line = 1; s->page = 20; return 0; } if (!s) return DefWindowProcW_(h, msg, wp, lp); i32 old; int x = (i16)lp;
  switch (msg) {
    case WM_NCDESTROY: free(s); w->data = NULL; return 0; case WM_GETDLGCODE: return 1; case WM_ERASEBKGND: return 1; case WM_ENABLE: case WM_SETFOCUS: case WM_KILLFOCUS: invalidate(w, NULL, 0); return 0;
    case 0x400: return (u64)(i64)s->at; case 0x401: return (u64)(i64)s->low; case 0x402: return (u64)(i64)s->high; case 0x405: s->at = (i32)lp; break; case 0x406: s->low = (i16)lp; s->high = (i16)(lp >> 16); break; case 0x407: s->low = (i32)lp; break; case 0x408: s->high = (i32)lp; break;
    case 0x415: old = s->page; s->page = (i32)lp; return (u64)(i64)old; case 0x416: return (u64)(i64)s->page; case 0x417: old = s->line; s->line = (i32)lp; return (u64)(i64)old; case 0x418: return (u64)(i64)s->line; case 0x419: *(Box *)lp = thumb(w, s); return 0;
    case WM_KEYDOWN: { int up = wp == 37 || wp == 38, down = wp == 39 || wp == 40; if (up || down) slide(w, (i64)s->at + (down ? s->line : -(i64)s->line), (u32)down); else if (wp == 33 || wp == 34) slide(w, (i64)s->at + (wp == 34 ? s->page : -(i64)s->page), wp == 34 ? 3 : 2); else if (wp == 36 || wp == 35) slide(w, wp == 36 ? s->low : s->high, wp == 36 ? 6 : 7); else return 0; if (!w->dead && w->parent) tell(w->parent, WM_HSCROLL, 8, w->handle); return 0; }
    case WM_LBUTTONDOWN: { SetFocus_(h); if (w->dead) return 0; s->held = 1; SetCapture_(h); } // the thumb jumps to the mouse
    case WM_MOUSEMOVE: { if (!s->held) return 0; int room = client(w).r - 21; i64 all = (i64)s->high - s->low; if (room > 0 && all > 0) slide(w, s->low + ((x - 10) * all + (x > 10 ? room / 2 : 0)) / room, 5); return 0; }
    case WM_LBUTTONUP: if (s->held) { s->held = 0; ReleaseCapture_(); slide(w, s->at, 4); if (!w->dead && w->parent) tell(w->parent, WM_HSCROLL, 8, w->handle); } return 0;
    case WM_PAINT: { u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w), line = {6, b.b / 2 - 2, b.r - 6, b.b / 2 + 2}, t = thumb(w, s); background(w, WM_CTLCOLORSTATIC, dc, &b); fill(dc, &line, 0xE6E6E6); frame(dc, &line, 0xBCBCBC); fill(dc, &t, w->style & DISABLED ? 0xC0C0C0 : 0xD77800); if (GetFocus_() == h) focus_box(dc, &b); EndPaint_(h, ps); return 0; }
    default: return msg >= 0x400 && msg < 0x424 ? 0 : DefWindowProcW_(h, msg, wp, lp);
  }
  if (s->at > s->high) s->at = s->high; if (s->at < s->low) s->at = s->low; invalidate(w, NULL, 0); return 0;
}

// ---------- the pair of arrows beside a number ----------
typedef struct { i32 low, high, at; int base, down; u32 buddy; } Spin; // the lower arrow goes toward low, which may be the greater number
static i32 spin_within(const Spin *s, i64 v) { i64 lo = s->low < s->high ? s->low : s->high, hi = s->low < s->high ? s->high : s->low; return (i32)(v < lo ? lo : v > hi ? hi : v); }
static void spin_show(Window *w) { // the number into the field beside it
  Spin *s = w->data; Window *b = window(s->buddy); if (!b || !(w->style & 2)) return; char raw[16], t[24]; int n = snprintf(raw, sizeof raw, "%d", s->at), o = 0;
  if (s->base == 16) snprintf(t, sizeof t, "0x%04X", (u32)s->at); else { for (int i = 0; i < n; i++) { if (i && raw[i - 1] != '-' && (n - i) % 3 == 0 && !(w->style & 0x80)) t[o++] = ','; t[o++] = raw[i]; } t[o] = 0; }
  u16 *text = give16(t); tell(b, WM_SETTEXT, 0, (u64)text); mem_free(text);
}
static int spin_read(Window *w) { // what the field says becomes the number. 0: it is no number in the range
  Spin *s = w->data; Window *b = window(s->buddy); if (!b || !(w->style & 2)) return 1; u16 *t = window_text(b); char *a = dup8(t), *o = a; free(t); for (char *c = a; *c; c++) if (*c != ',' && *c != ' ') *o++ = *c; *o = 0;
  char *end; long long v = strtoll(a, &end, s->base); int good = end != a && !*end && spin_within(s, v) == v; free(a); if (good) s->at = (i32)v; return good;
}
static void spin_step(Window *w, int up) {
  Spin *s = w->data; spin_read(w); i32 by = (up ? 1 : -1) * (s->high < s->low ? -1 : 1);
  if (w->parent) { int hdr = is32 ? 12 : 24; u8 *m = need(mem_alloc((size_t)hdr + 8, 1)); set(m, "ppi", 0, w->handle); set(m, "ppi", 1, w->id); set(m, "ppi", 2, (u32)-722); ((i32 *)(m + hdr))[0] = s->at; ((i32 *)(m + hdr))[1] = by;
    u32 no = (u32)tell(w->parent, 0x4E, w->id, (u64)m); by = ((i32 *)(m + hdr))[1]; mem_free(m); if (w->dead || no) return; } // UDN_DELTAPOS: the program may refuse, or change the step
  i64 to = (i64)s->at + by, lo = spin_within(s, INT32_MIN), hi = spin_within(s, INT32_MAX); if (w->style & 1) to = to > hi ? lo : to < lo ? hi : to; s->at = spin_within(s, to); spin_show(w);
  u32 msg = w->style & 0x40 ? WM_HSCROLL : WM_VSCROLL; if (!w->dead && w->parent) tell(w->parent, msg, 4 | (u64)(u16)s->at << 16, w->handle); if (!w->dead && w->parent) tell(w->parent, msg, 8 | (u64)(u16)s->at << 16, w->handle);
}
static void spin_join(Window *w, Window *b) { // it takes its place at an end of the field
  Spin *s = w->data; s->buddy = b ? b->handle : 0; if (!b || !(w->style & 12)) return; int wide = w->r.r - w->r.l, x = b->r.l, y = b->r.t, cx = b->r.r - b->r.l, cy = b->r.b - b->r.t; if (cx <= wide) return;
  int right = (w->style & 4) != 0; move_window(b, right ? x : x + wide, y, cx - wide, cy); if (!w->dead) move_window(w, right ? x + cx - wide : x, y, wide, cy);
}
static u64 WIN spin_proc(H h, u32 msg, u64 wp, u64 lp) { // shortcut: the arrow keys in the field do not move it
  Window *w = window((u64)h); if (!w) return 0; Spin *s = w->data;
  if (msg == WM_CREATE) { s = w->data = need(calloc(1, sizeof *s)); s->low = 100; s->base = 10; if (w->style & 0x10 && w->parent) { Window *b = w->parent->child; while (b && b->next != w) b = b->next; spin_join(w, b); } return 0; }
  if (!s) return DefWindowProcW_(h, msg, wp, lp); i32 old = s->at;
  switch (msg) {
    case WM_NCDESTROY: free(s); w->data = NULL; return 0; case WM_ERASEBKGND: return 1; case WM_ENABLE: invalidate(w, NULL, 0); return 0;
    case 0x465: s->low = (i16)(lp >> 16); s->high = (i16)lp; s->at = spin_within(s, s->at); return 0; case 0x466: return (u16)s->high | (u32)(u16)s->low << 16;
    case 0x46F: s->low = (i32)wp; s->high = (i32)lp; s->at = spin_within(s, s->at); return 0; case 0x470: if (wp) *(i32 *)wp = s->low; if (lp) *(i32 *)lp = s->high; return 0;
    case 0x467: spin_read(w); old = s->at; s->at = spin_within(s, (i16)lp); spin_show(w); return (u16)old; case 0x468: { int good = spin_read(w); return (u16)s->at | (u32)!good << 16; }
    case 0x471: spin_read(w); old = s->at; s->at = spin_within(s, (i32)lp); spin_show(w); return (u64)(i64)old; case 0x472: { int good = spin_read(w); if (lp) *(i32 *)lp = !good; return (u64)(i64)s->at; }
    case 0x469: { u32 before = s->buddy; spin_join(w, window(wp)); return before; } case 0x46A: return s->buddy;
    case 0x46D: if (wp != 10 && wp != 16) return 0; { int before = s->base; s->base = (int)wp; spin_show(w); return (u64)before; } case 0x46E: return (u64)s->base;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: { Box b = client(w); int up = w->style & 0x40 ? (i16)lp >= b.r / 2 : (i16)(lp >> 16) < b.b / 2; s->down = up ? 1 : 2; SetCapture_(h); SetTimer_(h, 1, 400, NULL); invalidate(w, NULL, 0); spin_step(w, up); return 0; }
    case WM_TIMER: if (s->down) { SetTimer_(h, 1, 60, NULL); spin_step(w, s->down == 1); } return 0;
    case WM_LBUTTONUP: if (s->down) { s->down = 0; KillTimer_(h, 1); ReleaseCapture_(); invalidate(w, NULL, 0); } return 0;
    case WM_PAINT: {
      u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w); int across = (w->style & 0x40) != 0, off = !!(w->style & DISABLED), dark = is_dark(w); u32 ink = off ? GRAY : dark ? 0xE0E0E0 : 0x404040;
      for (int k = 0; k < 2; k++) { int up = k == 0; Box half = across ? (Box){up ? b.r / 2 : 0, 0, up ? b.r : b.r / 2, b.b} : (Box){0, up ? 0 : b.b / 2, b.r, up ? b.b / 2 : b.b};
        fill(dc, &half, s->down == k + 1 ? 0xF7E4CC : dark ? 0x383838 : 0xE1E1E1); frame(dc, &half, dark ? 0x9B9B9B : 0xADADAD); int x = (half.l + half.r) / 2, y = (half.t + half.b) / 2;
        for (int i = 0; i < 3; i++) { int n = across ? (up ? 2 - i : i) : (up ? i : 2 - i); Box line = across ? (Box){x - 1 + i, y - n, x + i, y + n + 1} : (Box){x - n, y - 1 + i, x + n + 1, y + i}; fill(dc, &line, ink); } }
      EndPaint_(h, ps); return 0;
    }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

// ---------- text with a link in it ----------
typedef struct { u16 *before, *link, *after; } Parts; // "see <a href="x">this</a> page". shortcut: one link, on one line
static void parts_free(Parts *p) { free(p->before); free(p->link); free(p->after); *p = (Parts){0}; }
static u16 *piece(const u16 *from, const u16 *to) { size_t n = (size_t)(to - from); u16 *r = need(calloc(n + 1, 2)); memcpy(r, from, n * 2); return r; }
static void parts_of(const u16 *t, Parts *p) {
  const u16 *end = t + wlen(t), *open = t; while (*open && !(open[0] == '<' && (open[1] | 32) == 'a' && (open[2] == '>' || open[2] == ' '))) open++;
  const u16 *in = open; while (*in && *in != '>') in++; if (*in) in++; const u16 *close = in; while (*close && !(close[0] == '<' && close[1] == '/' && (close[2] | 32) == 'a')) close++;
  const u16 *rest = close; while (*rest && *rest != '>') rest++; if (*rest) rest++;
  p->before = piece(t, open); p->link = piece(in, *open ? close : in); p->after = piece(rest, end);
}
static u64 WIN link_proc(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); u64 r = 0; if (!w) return 0; if (msg != WM_SETFONT && own_font(w, msg, wp, lp, &r)) return r;
  switch (msg) {
    case WM_SETFONT: w->font = (u32)wp; invalidate(w, NULL, 1); return 0;
    case WM_SETTEXT: r = DefWindowProcW_(h, msg, wp, lp); invalidate(w, NULL, 1); return r;
    case 0x701: { u16 *t = window_text(w); Parts p; parts_of(t, &p); free(t); u32 f = letters_of(w); int high = font_height(f); if (lp) { ((i32 *)lp)[0] = text_width(f, p.before, (int)wlen(p.before)) + text_width(f, p.link, (int)wlen(p.link)) + text_width(f, p.after, (int)wlen(p.after)); ((i32 *)lp)[1] = high; } parts_free(&p); return (u64)high; } // LM_GETIDEALSIZE
    case WM_LBUTTONDOWN: return 0;
    case WM_LBUTTONUP: case WM_KEYDOWN: {
      if (msg == WM_KEYDOWN && wp != 13 && wp != 32) return 0; u16 *t = window_text(w); Parts p; parts_of(t, &p); free(t); u32 f = letters_of(w); int from = text_width(f, p.before, (int)wlen(p.before)), to = from + text_width(f, p.link, (int)wlen(p.link)), x = (i16)lp, hit = to > from && (msg == WM_KEYDOWN || (x >= from && x < to && (i16)(lp >> 16) < font_height(f))); parts_free(&p);
      if (hit && w->parent) { int hdr = is32 ? 12 : 24; u8 *m = need(mem_alloc((size_t)hdr + 4280, 1)); set(m, "ppi", 0, w->handle); set(m, "ppi", 1, w->id); set(m, "ppi", 2, (u32)-2); ((i32 *)(m + hdr))[0] = 1; tell(w->parent, 0x4E, w->id, (u64)m); mem_free(m); } return 0; // NM_CLICK, of the first link
    }
    case WM_PAINT: {
      u8 ps[80]; H dc = BeginPaint_(h, ps); Box b = client(w); u16 *t = window_text(w); Parts p; parts_of(t, &p); free(t); SelectObject_(dc, (H)(u64)letters_of(w)); background(w, WM_CTLCOLORSTATIC, dc, &b); SetBkMode_(dc, 1); u32 f = letters_of(w); int x = 0; const u16 *v[3] = {p.before, p.link, p.after};
      for (int k = 0; k < 3; k++) { int wide = text_width(f, v[k], (int)wlen(v[k])); Box at = {x, 0, b.r, b.b}; SetTextColor_(dc, k == 1 ? 0xCC6600 : is_dark(w) ? 0xE0E0E0 : 0); if (wide) draw_text(dc, v[k], -1, &at, ONE_LINE | NO_PREFIX); if (k == 1 && wide) { Box under = {x, font_height(f) - 1, x + wide, font_height(f)}; fill(dc, &under, 0xCC6600); } x += wide; }
      parts_free(&p); EndPaint_(h, ps); return 0;
    }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}

void controls_init(void) {
  static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER; static int made; pthread_mutex_lock(&once); if (made) { pthread_mutex_unlock(&once); return; } own_proc("DefWindowProcW"); own_proc("DefWindowProcA"); own_proc("DefDlgProcW");
  WinClass *c = builtin_class("#32770", "DefDlgProcW", 8, is32 ? 30 : 48); c->brush = 16; builtin_class("Button", "-button", 0, 0)->pass_mouse = group_box; builtin_class("Static", "-static", 8, 0)->pass_mouse = quiet_label; builtin_class("ListBox", "-listbox", 8, 0); builtin_class("ComboLBox", "-listbox", 0, 0); builtin_class("ComboBox", "-combobox", 8, 0); builtin_class("ComboBoxEx32", "-combobox", 8, 0); builtin_class("msctls_progress32", "-progress", 0, 0); builtin_class("msctls_trackbar32", "-slider", 0, 0); builtin_class("msctls_updown32", "-spin", 0, 0); builtin_class("SysLink", "-link", 0, 0); bars_init(); trees_init(); listview_init();
  static const char *const fields[] = {"Edit", "RichEdit", "RichEdit20A", "RichEdit20W", "RichEdit50W"}; for (int i = 0; i < 5; i++) builtin_class(fields[i], "-edit", 8, 0)->cursor = 0x09007F01;
  made = 1; pthread_mutex_unlock(&once);
}
static void WIN InitCommonControls_(void) { controls_init(); } static u32 WIN InitCommonControlsEx_(const void *p) { controls_init(); return 1; }
const Export control_exports[] = {{"-button", (void *)button_proc, "button_proc"}, {"-static", (void *)static_proc, "static_proc"}, {"-edit", (void *)edit_proc, "edit_proc"}, {"-listbox", (void *)listbox_proc, "listbox_proc"}, {"-combobox", (void *)combo_proc, "combo_proc"}, {"-progress", (void *)progress_proc, "progress_proc"}, {"-slider", (void *)slider_proc, "slider_proc"}, {"-spin", (void *)spin_proc, "spin_proc"}, {"-link", (void *)link_proc, "link_proc"},
  {"GetComboBoxInfo", (void *)GetComboBoxInfo_, "GetComboBoxInfo_"}, {"InitCommonControls", (void *)InitCommonControls_, "InitCommonControls_"}, {"InitCommonControlsEx", (void *)InitCommonControlsEx_, "InitCommonControlsEx_"}, {NULL, NULL, NULL}};
