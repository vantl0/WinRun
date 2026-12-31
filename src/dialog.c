// USER32: resources, dialogs, menus, the clipboard, and functions that look at windows. Also COMDLG32, the file dialogs.
#include "ui.h"
#include <wctype.h>

// ---------- resources ----------
Module *module_of(u64 inst) { if (!inst) return modules; Module *m = module_at(inst); return m; }
static int same_id(const u8 *dir, const u8 *end, u32 id, u64 want) { // id: a number, or with the high bit set the place of a text
  if (!(id >> 31)) return want < 0x10000 && id == want; if (want < 0x10000) return 0; const u8 *t = dir + (id & 0x7FFFFFFF); if (t + 2 > end) return 0; u32 n = *(u16 *)t; const u16 *w = (const u16 *)want; if (t + 2 + 2 * n > end || wlen(w) != n) return 0;
  for (u32 i = 0; i < n; i++) { u16 a = ((u16 *)(t + 2))[i], b = w[i]; if (a >= 'a' && a <= 'z') a -= 32; if (b >= 'a' && b <= 'z') b -= 32; if (a != b) return 0; } return 1;
}
static u32 resource_entry(Module *m, u64 type, u64 name) { // the offset of its description, or 0. Folders: type, name, language
  if (!m || !m->base || !m->resources) return 0; const u8 *dir = m->base + m->resources, *end = m->base + m->size; u32 at = 0;
  if (name >= 0x10000 && *(u16 *)name == '#') { char *a = dup8((u16 *)name); name = (u64)atoi(a + 1); free(a); }
  for (int level = 0; level < 3; level++) {
    if (dir + at + 16 > end) return 0; u32 n = *(u16 *)(dir + at + 12) + *(u16 *)(dir + at + 14), next = 0; if (dir + at + 16 + 8ull * n > end) return 0;
    for (u32 i = 0; i < n && !next; i++) { u32 id = *(u32 *)(dir + at + 16 + 8 * i); if (level == 2 || same_id(dir, end, id, level ? name : type)) next = *(u32 *)(dir + at + 20 + 8 * i); } // shortcut: the first language
    if (!next || (level < 2) != (next >> 31)) return 0; at = next & 0x7FFFFFFF;
  }
  if (dir + at + 16 > end) return 0; u32 rva = *(u32 *)(dir + at), size = *(u32 *)(dir + at + 4); return (u64)rva + size <= m->size ? m->resources + at : 0;
}
const u8 *resource(Module *m, u64 type, u64 name, u32 *size) { u32 e = resource_entry(m, type, name); if (!e) { last_error = 1814; return NULL; } u32 *d = (u32 *)(m->base + e); *size = d[1]; return m->base + d[0]; }
static u64 number_or_text(const char *s, u16 **made) { if ((u64)s < 0x10000) return (u64)s; return (u64)(*made = dup16(s)); }
static H WIN FindResourceExW_(H inst, u64 type, u64 name, u32 lang) { Module *m = module_of((u64)inst); u32 e = resource_entry(m, type, name); if (!e) { last_error = 1814; return NULL; } return m->base + e; }
static H WIN FindResourceW_(H inst, u64 name, u64 type) { return FindResourceExW_(inst, type, name, 0); }
static H WIN FindResourceA_(H inst, const char *name, const char *type) { u16 *a = NULL, *b = NULL; u64 n = number_or_text(name, &a), t = number_or_text(type, &b); H r = FindResourceExW_(inst, t, n, 0); free(a); free(b); return r; }
static u32 WIN SizeofResource_(H inst, const u32 *e) { return e ? e[1] : 0; }
static void *WIN LoadResource_(H inst, const u32 *e) { Module *m = e ? module_at((u64)e) : NULL; return m ? m->base + e[0] : NULL; }
static void *WIN LockResource_(void *p) { return p; } static u32 WIN FreeResource_(void *p) { return 0; }
u16 *resource_text(u64 inst, u32 id) { // the caller frees it. Texts come in groups of 16
  u32 size = 0; const u8 *p = resource(module_of(inst), 6, id / 16 + 1, &size); if (!p) return NULL; const u16 *t = (const u16 *)p, *end = (const u16 *)(p + size); for (u32 i = 0; i < id % 16 && t < end; i++) t += *t + 1; if (t >= end || t + 1 + *t > end || !*t) return NULL;
  u16 *r = need(malloc((*t + 1u) * 2)); memcpy(r, t + 1, *t * 2u); r[*t] = 0; return r;
}
static i32 WIN LoadStringW_(H inst, u32 id, u16 *out, i32 cap) { u16 *t = resource_text((u64)inst, id); if (cap) *out = 0; if (!t) return 0; i32 n = (i32)wlen(t); if (n >= cap) n = cap - 1; if (n > 0) { memcpy(out, t, (size_t)n * 2); out[n] = 0; } free(t); return n; }
static i32 WIN LoadStringA_(H inst, u32 id, char *out, i32 cap) { u16 *t = resource_text((u64)inst, id); if (cap) *out = 0; if (!t || cap < 1) return 0; char *a = dup8(t); strlcpy(out, a, (size_t)cap); free(a); free(t); return (i32)strlen(out); }
// Cursors and the icons of Windows itself are only numbers here.
static H WIN LoadCursorW_(H inst, u64 name) { return (H)(0x09000000 + (inst || name >= 0x10000 ? 32512 : name)); }
static H cursor_now = (H)0x09007F00; H WIN SetCursor_(H c) { H old = cursor_now; if (c != old) { cursor_now = c; mac_cursor(c ? (int)((u64)c & 0xFFFF) : 0); } return old; }
static H WIN GetCursor_(void) { return cursor_now; } static i32 WIN ShowCursor_(u32 on) { return on ? 0 : -1; } static u32 WIN DestroyCursor_(H c) { return 1; }
static H WIN LoadImageW_(H inst, u64 name, u32 type, i32 w, i32 h, u32 fl) {
  if (type == 2) return LoadCursorW_(inst, name); char *file = fl & 0x10 && name >= 0x10000 ? dup8((u16 *)name) : NULL; if (type == 1 && !inst && !file) return (H)(0x09000000 + name); if (type == 1 && !w && fl & 0x40) w = h = 32;
  H r = (H)load_picture(file ? NULL : module_of((u64)inst), name, type == 1, w, h, file, type == 0 && !w && !h); free(file); return r;
}
static u32 WIN LoadIconWithScaleDown_(H inst, u64 name, i32 w, i32 h, void *out) { H i = LoadImageW_(inst, name, 1, w, h, 0); putp(out, 0, (u64)i); return i ? 0 : 0x80070715; }
static H WIN LoadImageA_(H inst, const char *name, u32 type, i32 w, i32 h, u32 fl) { u16 *t = NULL; u64 n = number_or_text(name, &t); H r = LoadImageW_(inst, n, type, w, h, fl); free(t); return r; }
static H WIN LoadBitmapW_(H inst, u64 name) { return LoadImageW_(inst, name, 0, 0, 0, 0); } static H WIN LoadIconW_(H inst, u64 name) { return LoadImageW_(inst, name, 1, 32, 32, 0); }
static H WIN LoadIconA_(H inst, const char *name) { return LoadImageA_(inst, name, 1, 32, 32, 0); } static u32 WIN DestroyIcon_(H i) { return DeleteObject_(i); }

// ---------- looking at windows ----------
#define WINDOW(h) Window *w = window((u64)(h)); if (!w) { last_error = 1400; return 0; }
#define HANDLE(w) ((H)(u64)((w) ? (w)->handle : 0))
static u32 WIN IsWindow_(H h) { return window((u64)h) != NULL; } static u32 WIN IsWindowVisible_(H h) { WINDOW(h) return (u32)visible(w); } static u32 WIN IsWindowEnabled_(H h) { WINDOW(h) return !(w->style & DISABLED); } static u32 WIN IsWindowUnicode_(H h) { WINDOW(h) return (u32)w->wide; }
static u32 WIN IsIconic_(H h) { WINDOW(h) return !!(w->style & MINIMIZED); } static u32 WIN IsZoomed_(H h) { return 0; } static u32 WIN IsChild_(H a, H b) { Window *p = window((u64)a), *c = window((u64)b); return p && c && p != c && is_child(p, c); }
static u32 WIN GetClientRect_(H h, Box *b) { WINDOW(h) *b = w == desktop ? w->r : client(w); return 1; } static u32 WIN GetWindowRect_(H h, Box *b) { WINDOW(h) *b = screen_box(w); return 1; }
static Spot work_area(Window *w) { Box s = mac_screen(1); return w->parent || w->ex & 0x80 ? (Spot){0} : (Spot){s.l, s.t}; } // places in WINDOWPLACEMENT count from here
static u32 WIN GetWindowPlacement_(H h, i32 *p) { WINDOW(h) Spot o = work_area(w); i32 v[11] = {44, 0, w->style & MINIMIZED ? 2 : w->style & VISIBLE ? 1 : 0, -1, -1, -1, -1, w->r.l - o.x, w->r.t - o.y, w->r.r - o.x, w->r.b - o.y}; memcpy(p, v, 44); return 1; }
static u32 WIN SetWindowPlacement_(H h, const i32 *p) { WINDOW(h) Spot o = work_area(w); set_position(w, 0, p[7] + o.x, p[8] + o.y, p[9] - p[7], p[10] - p[8], 4 | 0x10); if (!w->dead) show(w, p[2] != 0); if (!w->dead && p[2]) minimize(w, p[2] == 2 || p[2] == 6 || p[2] == 7); return 1; } // shortcut: not full size
static H WIN GetDesktopWindow_(void) { return HANDLE(desktop); } static H WIN GetParent_(H h) { WINDOW(h) return HANDLE(w->parent ? w->parent : w->style & 0x80000000 ? w->owner : NULL); }
static H WIN GetAncestor_(H h, u32 how) { WINDOW(h) if (how == 1) return HANDLE(w->parent ? w->parent : desktop); w = top_of(w); if (how == 3) while (w->owner) w = w->owner; return HANDLE(w); }
static H WIN GetWindow_(H h, u32 how) {
  WINDOW(h) LOCK(); Window *r = NULL, *k = w == desktop ? w : *siblings(w); switch (how) { case 0: r = k; break; case 1: for (r = k; r && r->next; r = r->next); break; case 2: r = w->next; break; case 3: for (; k && k != w; k = k->next) r = k; break; case 4: r = w->owner; break; case 5: r = w->child; break; } UNLOCK(); return HANDLE(r);
}
static H WIN GetTopWindow_(H h) { return GetWindow_(h ? h : HANDLE(desktop), 5); } static H WIN GetLastActivePopup_(H h) { return h; } static H WIN GetShellWindow_(void) { return NULL; }
void set_parent(Window *w, Window *p) { int on = !!(w->style & VISIBLE); if (on) show(w, 0); LOCK(); for (Window **k = siblings(w); *k; k = &(*k)->next) if (*k == w) { *k = w->next; break; } w->parent = p; w->next = *siblings(w); *siblings(w) = w; UNLOCK(); if (on) show(w, 1); }
static H WIN SetParent_(H h, H to) { WINDOW(h) Window *p = to ? window((u64)to) : NULL, *old = w->parent; if (p == desktop) p = NULL; if (p && is_child(w, p)) return NULL; set_parent(w, p); return HANDLE(old ? old : desktop); }
static u32 WIN GetWindowThreadProcessId_(H h, u32 *pid) { WINDOW(h) if (pid) *pid = (u32)getpid(); return w->q ? queue_thread(w->q) : 0; }
static int names_window(Window *w, const u16 *cls, const u16 *text) { // both may be NULL
  if ((u64)cls >= 0x10000) { char *a = dup8(cls), *b = dup8(w->cls->name); int same = !strcasecmp(a, b); free(a); free(b); if (!same) return 0; } else if (cls && w->cls->atom != (u32)(u64)cls) return 0;
  if (!text) return 1; size_t n = wlen(text); return w->text ? wlen(w->text) == n && !memcmp(w->text, text, n * 2) : !n;
}
static H WIN FindWindowExW_(H in, H after, const u16 *cls, const u16 *text) { Window *p = in ? window((u64)in) : desktop, *a = after ? window((u64)after) : NULL; if (!p) return NULL; LOCK(); Window *w = a ? a->next : p->child; while (w && !names_window(w, cls, text)) w = w->next; UNLOCK(); if (!w) last_error = 0; return HANDLE(w); }
static H WIN FindWindowExA_(H in, H after, const char *cls, const char *text) { u16 *a = NULL, *b = NULL; H r = FindWindowExW_(in, after, (u16 *)number_or_text(cls, &a), (u16 *)number_or_text(text, &b)); free(a); free(b); return r; }
static H WIN FindWindowW_(const u16 *cls, const u16 *text) { return FindWindowExW_(NULL, NULL, cls, text); } static H WIN FindWindowA_(const char *cls, const char *text) { return FindWindowExA_(NULL, NULL, cls, text); }
static int collect(Window *w, u32 *v, int n, int deep) { for (Window *k = w->child; k && n < 2000; k = k->next) { v[n++] = k->handle; if (deep) n = collect(k, v, n, 1); } return n; }
static u32 each(Window *in, u64 fn, u64 lp, int deep, u32 tid) { u32 *v = need(malloc(2000 * 4)); LOCK(); int n = collect(in, v, 0, deep); UNLOCK(); u32 go = 1; for (int i = 0; i < n && go; i++) { Window *w = window(v[i]); if (w && (!tid || GetWindowThreadProcessId_(HANDLE(w), NULL) == tid)) go = (u32)CALL(fn, v[i], lp); } free(v); return go; }
static u32 WIN EnumWindows_(void *fn, u64 lp) { return each(desktop, (u64)fn, lp, 0, 0); } static u32 WIN EnumThreadWindows_(u32 tid, void *fn, u64 lp) { return each(desktop, (u64)fn, lp, 0, tid); } static u32 WIN EnumChildWindows_(H h, void *fn, u64 lp) { Window *w = h ? window((u64)h) : desktop; return w ? each(w, (u64)fn, lp, 1, 0) : 0; }
static i32 WIN GetClassNameW_(H h, u16 *out, i32 cap) { WINDOW(h) if (cap < 1) return 0; i32 n = (i32)wlen(w->cls->name); if (n >= cap) n = cap - 1; memcpy(out, w->cls->name, (size_t)n * 2); out[n] = 0; return n; } static i32 WIN GetClassNameA_(H h, char *out, i32 cap) { WINDOW(h) if (cap < 1) return 0; char *a = dup8(w->cls->name); strlcpy(out, a, (size_t)cap); free(a); return (i32)strlen(out); }
static u32 WIN ClientToScreen_(H h, Spot *p) { WINDOW(h) if (w == desktop) return 1; Spot s = on_screen(w); p->x += s.x; p->y += s.y; return 1; } static u32 WIN ScreenToClient_(H h, Spot *p) { WINDOW(h) if (w == desktop) return 1; Spot s = on_screen(w); p->x -= s.x; p->y -= s.y; return 1; }
static i32 WIN MapWindowPoints_(H from, H to, Spot *p, u32 n) { Window *a = from ? window((u64)from) : desktop, *b = to ? window((u64)to) : desktop; if (!a || !b) return 0; Spot s = a == desktop ? (Spot){0} : on_screen(a), t = b == desktop ? (Spot){0} : on_screen(b); i32 dx = s.x - t.x, dy = s.y - t.y; for (u32 i = 0; i < n; i++) { p[i].x += dx; p[i].y += dy; } return (dx & 0xFFFF) | dy << 16; }
static u32 WIN GetCursorPos_(Spot *p) { *p = mac_mouse(); return 1; } static u32 WIN SetCursorPos_(i32 x, i32 y) { return 1; }

// Numbers kept with a window. Negative places have a meaning, others are the program's own bytes.
static u64 get_long(H h, i32 i, int wide_value) {
  Window *w = window((u64)h); if (!w) { last_error = 1400; return 0; }
  switch (i) { case -4: return w->proc; case -6: return w->instance; case -8: return (u64)GetParent_(h); case -12: return w->id; case -16: return w->style; case -20: return w->ex; case -21: return w->user; }
  int n = wide_value && !is32 ? 8 : 4; if (i < 0 || !w->extra || i + n > w->cls->extra + 8) { last_error = 1413; return 0; } u64 v = 0; memcpy(&v, w->extra + i, (size_t)n); return v;
}
static u64 set_long(H h, i32 i, u64 v, int wide_value, int wide_text) {
  Window *w = window((u64)h); if (!w || w == desktop) { last_error = 1400; return 0; } u64 old = get_long(h, i, wide_value);
  switch (i) {
    case -4: w->proc = v; w->wide = wide_text; return old; case -6: w->instance = v; return old; case -8: w->owner = window(v); return old; case -12: w->id = v; return old; case -21: w->user = v; return old;
    case -16: { u32 s = (u32)v, was = w->style; w->style = (s & ~VISIBLE) | (was & VISIBLE); if ((s ^ was) & 0xFFFF) invalidate(w, NULL, 1); if ((s ^ was) & VISIBLE) show(w, !!(s & VISIBLE)); return old; } case -20: w->ex = (u32)v; return old;
  }
  int n = wide_value && !is32 ? 8 : 4; if (i < 0 || !w->extra || i + n > w->cls->extra + 8) { last_error = 1413; return 0; } memcpy(w->extra + i, &v, (size_t)n); return old;
}
static u32 WIN GetWindowWord_(H h, i32 i) { Window *w = window((u64)h); u16 v = 0; if (!w || i < 0 || !w->extra || i + 2 > w->cls->extra + 8) return fail(1413); memcpy(&v, w->extra + i, 2); return v; }
static u32 WIN SetWindowWord_(H h, i32 i, u16 v) { u32 old = GetWindowWord_(h, i); Window *w = window((u64)h); if (w && i >= 0 && w->extra && i + 2 <= w->cls->extra + 8) memcpy(w->extra + i, &v, 2); return old; }
static u32 WIN GetWindowLongW_(H h, i32 i) { return (u32)get_long(h, i, 0); } static u64 WIN GetWindowLongPtrW_(H h, i32 i) { return get_long(h, i, 1); } static u32 WIN SetWindowLongW_(H h, i32 i, u32 v) { return (u32)set_long(h, i, i == -16 || i == -20 || is32 ? v : (u64)(i64)(i32)v, 0, 1); } static u32 WIN SetWindowLongA_(H h, i32 i, u32 v) { return (u32)set_long(h, i, i == -16 || i == -20 || is32 ? v : (u64)(i64)(i32)v, 0, 0); }
static u64 WIN SetWindowLongPtrW_(H h, i32 i, u64 v) { return set_long(h, i, v, 1, 1); } static u64 WIN SetWindowLongPtrA_(H h, i32 i, u64 v) { return set_long(h, i, v, 1, 0); }
static u64 *class_field(WinClass *c, i32 i) { return i == -8 ? &c->menu : i == -10 ? &c->brush : i == -12 ? &c->cursor : i == -14 ? &c->icon : i == -16 ? &c->instance : i == -24 ? &c->proc : NULL; }
static u64 WIN GetClassLongPtrW_(H h, i32 i) { WINDOW(h) u64 *f = class_field(w->cls, i); return f ? *f : i == -26 ? w->cls->style & ~0x4000u : i == -18 ? (u64)w->cls->extra : i == -32 ? w->cls->atom : 0; } static u64 WIN SetClassLongPtrW_(H h, i32 i, u64 v) { WINDOW(h) u64 *f = class_field(w->cls, i), old = GetClassLongPtrW_(h, i); if (f) *f = v; else if (i == -26) w->cls->style = (u32)v | (w->cls->style & 0x4000); return old; }
static u32 WIN GetClassLongW_(H h, i32 i) { return (u32)GetClassLongPtrW_(h, i); } static u32 WIN SetClassLongW_(H h, i32 i, u32 v) { return (u32)SetClassLongPtrW_(h, i, v); }

static u32 WIN SetWindowTextW_(H h, const u16 *t) { WINDOW(h) u16 *p = give16_of(t); tell(w, WM_SETTEXT, 0, (u64)p); if (p) mem_free(p); return 1; }
static u32 WIN SetWindowTextA_(H h, const char *t) { u16 *s = t ? dup16(t) : NULL; u32 r = SetWindowTextW_(h, s); free(s); return r; }
static i32 WIN GetWindowTextLengthW_(H h) { WINDOW(h) return (i32)tell(w, WM_GETTEXTLENGTH, 0, 0); }
u16 *window_text(Window *w) { u32 n = (u32)tell(w, WM_GETTEXTLENGTH, 0, 0) + 1; u16 *p = need(mem_alloc(n * 2ull + 2, 1)), *r; tell(w, WM_GETTEXT, n, (u64)p); r = dup16_of(p); mem_free(p); return r; } // the caller frees it
static i32 WIN GetWindowTextW_(H h, u16 *out, i32 cap) { if (cap < 1) return 0; *out = 0; WINDOW(h) u16 *t = window_text(w); i32 n = (i32)wlen(t); if (n >= cap) n = cap - 1; memcpy(out, t, (size_t)n * 2); out[n] = 0; free(t); return n; }
static i32 WIN GetWindowTextA_(H h, char *out, i32 cap) { if (cap < 1) return 0; *out = 0; WINDOW(h) u16 *t = window_text(w); char *a = dup8(t); strlcpy(out, a, (size_t)cap); free(a); free(t); return (i32)strlen(out); }

static char *prop_key(const u16 *n) { if ((u64)n >= 0x10000) return dup8(n); char *t; asprintf(&t, "#%u", (u32)(u64)n); return need(t); }
static u64 prop(H h, const u16 *name, int what, u64 v) { // 0 reads, 1 writes, 2 removes
  WINDOW(h) char *k = prop_key(name); u64 r = 0; LOCK(); Prop **p = &w->props; for (; *p; p = &(*p)->next) { char *a = dup8((*p)->name); int same = !strcasecmp(a, k); free(a); if (same) break; }
  if (*p) { r = (*p)->v; if (what == 1) { (*p)->v = v; r = 1; } if (what == 2) { Prop *d = *p; *p = d->next; free(d->name); free(d); } } else if (what == 1) { Prop *n = need(calloc(1, sizeof *n)); n->name = dup16(k); n->v = v; n->next = w->props; w->props = n; r = 1; } UNLOCK(); free(k); return r;
}
static u64 WIN GetPropW_(H h, const u16 *n) { return prop(h, n, 0, 0); } static u32 WIN SetPropW_(H h, const u16 *n, u64 v) { return (u32)prop(h, n, 1, v); } static u64 WIN RemovePropW_(H h, const u16 *n) { return prop(h, n, 2, 0); }
static u64 WIN GetPropA_(H h, const char *n) { u16 *t = NULL; u64 r = prop(h, (u16 *)number_or_text(n, &t), 0, 0); free(t); return r; } static u32 WIN SetPropA_(H h, const char *n, u64 v) { u16 *t = NULL; u32 r = (u32)prop(h, (u16 *)number_or_text(n, &t), 1, v); free(t); return r; } static u64 WIN RemovePropA_(H h, const char *n) { u16 *t = NULL; u64 r = prop(h, (u16 *)number_or_text(n, &t), 2, 0); free(t); return r; }

// ---------- dialogs ----------
Window *control(Window *w, u32 id) { for (Window *k = w->child; k; k = k->next) if ((u32)k->id == id) return k; return NULL; }
static H WIN GetDlgItem_(H h, u32 id) { WINDOW(h) Window *c = control(w, id); if (!c) last_error = 1421; return HANDLE(c); } static i32 WIN GetDlgCtrlID_(H h) { WINDOW(h) return (i32)w->id; }
static u64 WIN SendDlgItemMessageW_(H h, u32 id, u32 msg, u64 wp, u64 lp) { WINDOW(h) Window *c = control(w, id); return c ? tell(c, msg, wp, lp) : 0; } static u64 WIN SendDlgItemMessageA_(H h, u32 id, u32 msg, u64 wp, u64 lp) { WINDOW(h) Window *c = control(w, id); return c ? call_proc(c, c->proc, msg, wp, lp, 0, c->wide) : 0; }
static u32 WIN SetDlgItemTextW_(H h, u32 id, const u16 *t) { return SetWindowTextW_(GetDlgItem_(h, id), t); } static u32 WIN SetDlgItemTextA_(H h, u32 id, const char *t) { return SetWindowTextA_(GetDlgItem_(h, id), t); }
static u32 WIN GetDlgItemTextW_(H h, u32 id, u16 *out, i32 cap) { return (u32)GetWindowTextW_(GetDlgItem_(h, id), out, cap); } static u32 WIN GetDlgItemTextA_(H h, u32 id, char *out, i32 cap) { return (u32)GetWindowTextA_(GetDlgItem_(h, id), out, cap); }
static u32 WIN SetDlgItemInt_(H h, u32 id, u32 v, u32 sign) { char t[16]; snprintf(t, sizeof t, sign ? "%d" : "%u", v); return SetDlgItemTextA_(h, id, t); } static u32 WIN GetDlgItemInt_(H h, u32 id, u32 *good, u32 sign) { char t[32], *end; GetDlgItemTextA_(h, id, t, 32); u32 v = (u32)strtoll(t, &end, 10); if (good) *good = end != t; return v; }
static u32 WIN CheckDlgButton_(H h, u32 id, u32 on) { SendDlgItemMessageW_(h, id, 0xF1, on, 0); return 1; } static u32 WIN IsDlgButtonChecked_(H h, u32 id) { return (u32)SendDlgItemMessageW_(h, id, 0xF0, 0, 0); } static u32 WIN CheckRadioButton_(H h, u32 a, u32 b, u32 id) { for (u32 i = a; i <= b; i++) CheckDlgButton_(h, i, i == id); return 1; }
static u32 WIN MapDialogRect_(H h, Box *b) { WINDOW(h) b->l = b->l * w->base_x / 4; b->r = b->r * w->base_x / 4; b->t = b->t * w->base_y / 8; b->b = b->b * w->base_y / 8; return 1; } static u32 WIN GetDialogBaseUnits_(void) { return 16 << 16 | 8; }

typedef struct { const u8 *at, *end, *start; } Reader;
static u32 take(Reader *r, int n) { u32 v = 0; if (r->at + n <= r->end) memcpy(&v, r->at, (size_t)n); r->at += n; return v; }
static const u16 *take_text(Reader *r, u32 *id) { *id = 0; u32 c = take(r, 2); if (!c) return NULL; if (c == 0xFFFF) { *id = take(r, 2); return NULL; } const u16 *t = (const u16 *)(r->at - 2); while (r->at + 2 <= r->end && take(r, 2)) ; return r->at <= r->end ? t : NULL; }
static void align4(Reader *r) { r->at = r->start + ((r->at - r->start + 3) & ~3); }
static int tab_stop(Window *w) { return (w->style & (VISIBLE | DISABLED | 0x10000)) == (VISIBLE | 0x10000); }
static int tab_list(Window *d, Window **v, int n) { for (Window *k = d->child; k && n < 500; k = k->next) { if (k->ex & 0x10000 && k->style & VISIBLE && !(k->style & DISABLED)) n = tab_list(k, v, n); else if (tab_stop(k)) v[n++] = k; } return n; }
static Window *next_tab(Window *d, Window *from, int back) { Window *v[500]; int n = tab_list(d, v, 0), i = 0; if (!n) return NULL; while (i < n && v[i] != from) i++; if (i == n) return v[back ? n - 1 : 0]; return v[(i + (back ? n - 1 : 1)) % n]; }
static void focus_control(Window *w) { SetFocus_(HANDLE(w)); if (w && !w->dead && tell(w, WM_GETDLGCODE, 0, 0) & 8) tell(w, 0xB1, 0, (u64)(is32 ? 0xFFFFFFFF : ~0ull)); } // text fields select everything

Window *make_dialog(u64 inst, const u8 *t, u32 size, u64 parent, u64 proc, u64 param, int wide, int modal, int page) { // page: of a property sheet
  Reader r = {t, t + size, t}; int ex = size > 4 && *(u16 *)t == 1 && *(u16 *)(t + 2) == 0xFFFF; u32 style, exstyle; if (ex) { r.at += 8; exstyle = take(&r, 4); style = take(&r, 4); } else { style = take(&r, 4); exstyle = take(&r, 4); }
  u32 n = take(&r, 2), id; i16 v[4]; for (int i = 0; i < 4; i++) v[i] = (i16)take(&r, 2); take_text(&r, &id); u32 menu = id, cls_id; const u16 *cls = take_text(&r, &cls_id), *title = take_text(&r, &id); int bx = 8, by = 16; u32 f = 0;
  if (style & 0x40) { i32 points = (i32)take(&r, 2); u32 weight = ex ? take(&r, 2) : 400, italic = ex ? take(&r, 1) : 0; if (ex) take(&r, 1); const u16 *face = take_text(&r, &id); int c; f = (u32)(u64)((H WIN (*)(i32, i32, i32, i32, i32, u32, u32, u32, u32, u32, u32, u32, u32, const u16 *))find_entry("CreateFontW", &c)->fn)(points == 0x7FFF ? -11 : -(points * 96 + 36) / 72, 0, 0, 0, (i32)weight, italic & 1, 0, 0, 1, 0, 0, 0, 0, face); bx = font_average(f); by = font_height(f); }
  if (page) style = (style & ~0x98CC0080u) | 0x40000400; // a page is a part of its sheet, whatever its template says
  Box e; if (style & 0x400) { style = (style | 0x40000000) & ~(0xC00000u | 0x80000u); exstyle |= 0x10000; } int child = (style & 0xC0000000) == 0x40000000; e = edges(style, exstyle, !child);
  int w = v[2] * bx / 4 + e.l + e.r, h = v[3] * by / 8 + e.t + e.b, x = v[0] * bx / 4, y = v[1] * by / 8; Box s = mac_screen(1); Window *p = window(parent); if (p && !child) p = top_of(p);
  if (!child) { if (style & 0x800 || (p && !v[0] && !v[1]) || !p) { Box a = p && visible(p) ? screen_box(p) : s; x = a.l + (a.r - a.l - w) / 2; y = a.t + (a.b - a.t - h) / 2; } else { Spot o = on_screen(p); x += o.x; y += o.y; } if (x + w > s.r) x = s.r - w; if (y + h > s.b) y = s.b - h; if (x < s.l) x = s.l; if (y < s.t) y = s.t; }
  int show_it = modal || style & VISIBLE; static const u16 dialog_class[] = u"#32770"; if (cls_id) die("this dialog has a class by number, which is not supported"); Window *d = create_window(exstyle, cls ? cls : dialog_class, title, style & ~VISIBLE, x, y, w, h, parent, menu, inst, 0, 1); if (!d) return NULL;
  d->base_x = bx; d->base_y = by; d->font = f; d->dialog = 1; putp(LONG_AT(d, 1), 0, proc); d->ended = 0; if (f && !d->dead) tell(d, WM_SETFONT, f, 0);
  static const char *const names[] = {"Button", "Edit", "Static", "ListBox", "ScrollBar", "ComboBox"};
  for (u32 i = 0; i < n && r.at < r.end && !d->dead; i++) {
    align4(&r); u32 cs, cx; if (ex) { take(&r, 4); cx = take(&r, 4); cs = take(&r, 4); } else { cs = take(&r, 4); cx = take(&r, 4); } i16 q[4]; for (int k = 0; k < 4; k++) q[k] = (i16)take(&r, 2); u32 cid = take(&r, ex ? 4 : 2), text_id; if (!ex && cid == 0xFFFF) cid = ~0u; const u16 *cc = take_text(&r, &id), *ct = take_text(&r, &text_id); u32 more = take(&r, 2); u64 data = more ? (u64)r.at : 0; r.at += more;
    u16 *made = NULL; if (id >= 0x80 && id <= 0x85) cc = made = dup16(names[id - 0x80]); if (!cc) die("this dialog has an unknown control (%u)", id); if ((id == 0x81 || id == 0x83 || id == 0x85) && cs & 0x800000) { cs &= ~0x800000u; cx |= 0x200; } // the usual look for fields
    static const u16 none[1]; Window *c = create_window(cx | 4, cc, ct ? ct : text_id ? (u16 *)(u64)text_id : none, cs | 0x40000000, q[0] * bx / 4, q[1] * by / 8, q[2] * bx / 4, q[3] * by / 8, d->handle, cid, inst, data, 1); if (!c) { char *a = dup8(cc); fprintf(stderr, "WinRun: this dialog uses the control %s, which WinRun does not have yet\n", a); free(a); free(made); if (style & 0x10) continue; destroy(d); return NULL; } // 0x10: go on without it
    free(made); if (f) tell(c, WM_SETFONT, f, 0);
  }
  if (d->dead) return NULL; Window *first = next_tab(d, NULL, 0); if (tell(d, WM_INITDIALOG, first ? first->handle : 0, param) && !d->dead && !d->ended) { first = first && !first->dead && tab_stop(first) ? first : next_tab(d, NULL, 0); if (first && !child) { d->focus_child = first->handle; if (tell(first, WM_GETDLGCODE, 0, 0) & 8) tell(first, 0xB1, 0, is32 ? 0xFFFFFFFF : ~0ull); } else if (first) focus_control(first); }
  else if (!d->dead && !child) { Window *now = window((u64)GetFocus_()); if (now && is_child(d, now)) d->focus_child = now->handle; }
  if (d->dead) return NULL; if (show_it && !d->ended) show(d, 1); return d;
}
i64 run_modal(u64 inst, const u8 *t, u32 size, u64 parent, u64 proc, u64 param, int wide) { // until EndDialog(). Gives its result
  Window *p = window(parent), *owner = p ? top_of(p) : NULL; if (owner && owner->style & DISABLED) owner = NULL; if (owner) { owner->style |= DISABLED; tell(owner, WM_ENABLE, 0, 0); } // programs see it disabled in WM_INITDIALOG
  Window *d = make_dialog(inst, t, size, parent, proc, param, wide, 1, 0); if (!d) { if (owner && !owner->dead) { owner->style &= ~DISABLED; tell(owner, WM_ENABLE, 1, 0); } return -1; }
  u8 *m = need(mem_alloc(64, 1)); u32 h = d->handle;
  while (!d->ended && !d->dead) { u32 go = GetMessageW_(m, NULL, 0, 0); if (!go) { PostQuitMessage_((u32)get(m, MSG, 2)); break; } if (!is_dialog_message(d, m)) { TranslateMessage_(m); DispatchMessageW_(m); } }
  i64 r = d->ended ? (i64)d->result : 0; if (owner && !owner->dead) { owner->style &= ~DISABLED; tell(owner, WM_ENABLE, 1, 0); } if (window(h)) destroy(d); if (owner && !owner->dead && visible(owner)) activate(owner); mem_free(m); return r;
}
static i64 dialog(H inst, u64 name, H parent, void *proc, u64 param, int wide, int modal) {
  u32 size = 0; const u8 *t = resource(module_of((u64)inst), 5, name, &size); if (!t) return modal ? -1 : 0; if (modal) return run_modal((u64)inst, t, size, (u64)parent, (u64)proc, param, wide); Window *d = make_dialog((u64)inst, t, size, (u64)parent, (u64)proc, param, wide, 0, 0); return d ? d->handle : 0;
}
static i64 WIN DialogBoxParamW_(H inst, u64 name, H parent, void *proc, u64 param) { return dialog(inst, name, parent, proc, param, 1, 1); }
static i64 WIN DialogBoxParamA_(H inst, const char *name, H parent, void *proc, u64 param) { u16 *t = NULL; i64 r = dialog(inst, number_or_text(name, &t), parent, proc, param, 0, 1); free(t); return r; }
static H WIN CreateDialogParamW_(H inst, u64 name, H parent, void *proc, u64 param) { return (H)dialog(inst, name, parent, proc, param, 1, 0); }
static H WIN CreateDialogParamA_(H inst, const char *name, H parent, void *proc, u64 param) { u16 *t = NULL; H r = (H)dialog(inst, number_or_text(name, &t), parent, proc, param, 0, 0); free(t); return r; }
static H WIN CreateDialogIndirectParamW_(H inst, const u8 *t, H parent, void *proc, u64 param) { Window *d = make_dialog((u64)inst, t, 1 << 16, (u64)parent, (u64)proc, param, 1, 0, 0); return HANDLE(d); }
static i64 WIN DialogBoxIndirectParamW_(H inst, const u8 *t, H parent, void *proc, u64 param) { return run_modal((u64)inst, t, 1 << 16, (u64)parent, (u64)proc, param, 1); }
static u32 WIN EndDialog_(H h, H r) { WINDOW(h) w->result = (u64)r; w->ended = 1; if (w->parent == NULL) show(w, 0); post(w, 0, 0, 0); return 1; }

u64 WIN DefDlgProcW_(H h, u32 msg, u64 wp, u64 lp) {
  Window *w = window((u64)h); if (!w) return 0; u64 proc = getp(LONG_AT(w, 1), 0); putp(LONG_AT(w, 0), 0, 0); if (proc) { u64 r = CALL(proc, w->handle, msg, wp, lp); if (is32) r = (u32)r; if (w->dead) return 0; if ((u32)r) return (msg >= 0x132 && msg <= 0x138) || msg == WM_INITDIALOG || msg == 0x39 || msg == 0x2E || msg == 0x2F ? r : geth(LONG_AT(w, 0), 0); }
  switch (msg) {
    case WM_INITDIALOG: return 1;
    case WM_ERASEBKGND: { u32 c = sys_color(15); u64 b = tell(w, WM_CTLCOLORDLG, wp, w->handle); brush_color(b, &c); Box r = client(w); fill((H)wp, &r, c); return 1; }
    case WM_CLOSE: { Window *c = control(w, 2); if (c && c->style & DISABLED) { mac_beep(); return 0; } post(w, WM_COMMAND, 2, c ? c->handle : 0); return 0; }
    case WM_ACTIVATE: if (wp & 0xFFFF) { Window *f = window(w->focus_child); if (!f || !is_child(w, f) || f->style & DISABLED) f = next_tab(w, NULL, 0); SetFocus_(f && f != w ? HANDLE(f) : h); } else { Window *f = window((u64)GetFocus_()); if (f && is_child(w, f) && f != w) w->focus_child = f->handle; } return 0;
    case WM_SETFOCUS: { Window *f = window(w->focus_child); if (!f || f == w || !is_child(w, f)) f = next_tab(w, NULL, 0); if (f) SetFocus_(HANDLE(f)); return 0; }
    case WM_NEXTDLGCTL: { Window *f = lp & 0xFFFF ? window(wp) : next_tab(w, window((u64)GetFocus_()), wp != 0); if (f) focus_control(f); return 0; }
    case 0x400: { for (Window *k = w->child; k; k = k->next) if (tell(k, WM_GETDLGCODE, 0, 0) & 0x10) return 0x534B0000 | (k->id & 0xFFFF); return 0; } // which button Enter presses
    case 0x401: { for (Window *k = w->child; k; k = k->next) { u64 c = tell(k, WM_GETDLGCODE, 0, 0); if (c & 0x10 && k->id != wp) tell(k, 0xF4, 0, 1); else if (c & 0x20 && k->id == wp) tell(k, 0xF4, 1, 1); } return 1; }
  }
  return DefWindowProcW_(h, msg, wp, lp);
}
static int mnemonic(Window *d, u16 c) { // the letter after & in a text
  if (c >= 'a' && c <= 'z') c -= 32; for (Window *k = d->child; k; k = k->next) {
    if (!(k->style & VISIBLE) || k->style & DISABLED) continue; if (k->ex & 0x10000 && mnemonic(k, c)) return 1; if (!k->text) continue; u16 has = 0; for (const u16 *t = k->text; *t; t++) if (*t == '&') { if (t[1] == '&') t++; else { has = t[1]; break; } } if (has >= 'a' && has <= 'z') has -= 32; if (!has || has != c) continue;
    u64 code = tell(k, WM_GETDLGCODE, 0, 0); if (code & 0x2000) { focus_control(k); if (!k->dead) tell(k, 0xF5, 0, 0); return 1; } if (code & 0x100) { Window *n = k->next; while (n && !tab_stop(n)) n = n->next; if (n) { focus_control(n); return 1; } }
  }
  return 0;
}
int is_dialog_message(Window *d, const u8 *m) { // handles keys that move around in a dialog
  u32 msg = (u32)get(m, MSG, 1), key = (u32)get(m, MSG, 2); Window *w = window(get(m, MSG, 0)); if (!w || !is_child(d, w)) return 0; u64 code = w != d && (msg == WM_KEYDOWN || msg == WM_CHAR || msg == WM_SYSCHAR) ? tell(w, WM_GETDLGCODE, key, 0) : 0;
  if (msg == WM_KEYDOWN && !(code & 4)) {
    if (key == 9 && !(code & 2)) { Window *n = next_tab(d, w, ui_keys[16]); if (n) focus_control(n); return 1; }
    if (key == 27) { Window *c = control(d, 2); if (!c || !(c->style & DISABLED)) tell(d, WM_COMMAND, 2, c ? c->handle : 0); return 1; }
    if (key == 13) { u32 id = 1; if (code & 0x30) id = (u32)w->id; else { u64 r = tell(d, 0x400, 0, 0); if (r >> 16 == 0x534B) id = (u32)r & 0xFFFF; } Window *c = code & 0x30 ? w : control(d, id); if (!c || !(c->style & DISABLED)) { if (c && w != c && c->style & DISABLED) return 1; tell(c && c->parent ? c->parent : d, WM_COMMAND, id, c ? c->handle : 0); } return 1; }
    if (key >= 37 && key <= 40 && !(code & 1)) { // to the next one of a group
      int back = key < 39; Window *v[200], *k = w->parent ? w->parent->child : NULL; int n = 0, i = 0; for (; k && n < 200; k = k->next) { if (k->style & 0x20000) { if (i || (n && v[n - 1] == w)) break; int has = 0; for (int j = 0; j < n; j++) if (v[j] == w) has = 1; if (has) break; n = 0; } if (k->style & VISIBLE && !(k->style & DISABLED)) v[n++] = k; }
      for (i = 0; i < n && v[i] != w; i++); if (i < n && n > 1) { Window *t = v[(i + (back ? n - 1 : 1)) % n]; if (tell(t, WM_GETDLGCODE, 0, 0) & 0x40) { SetFocus_(HANDLE(t)); if (!t->dead) tell(t, 0xF5, 0, 0); } else focus_control(t); } return 1;
    }
  }
  if ((msg == WM_CHAR && !(code & 0x80)) || msg == WM_SYSCHAR) { if (mnemonic(d, (u16)key) || msg == WM_CHAR) return 1; }
  TranslateMessage_(m); DispatchMessageW_(m); return 1;
}
static u32 WIN IsDialogMessageW_(H h, const u8 *m) { Window *w = window((u64)h); return w ? (u32)is_dialog_message(w, m) : 0; }
static H WIN GetNextDlgTabItem_(H h, H c, u32 back) { WINDOW(h) return HANDLE(next_tab(w, window((u64)c), (int)back)); }

// ---------- menus ----------
typedef struct { u32 flags; u64 id, data; char *text; } Item; typedef struct { int n; Item *v; u32 owner; } Menu; // the bar of a window shows at the top of the Mac's screen, not in the window
int menu_changes; // grows with each change, so that the Mac's copy of a menu bar can be made again
static Menu *menus[4096]; static u32 menu_count; static Menu *menu(u64 h) { u32 i = ((u32)h - 0x0A000000) / 4; return (u32)h >= 0x0A000000 && i < menu_count ? menus[i] : NULL; }
static H WIN CreatePopupMenu_(void) { LOCK(); if (menu_count == 4096) { UNLOCK(); return NULL; } menus[menu_count] = need(calloc(1, sizeof(Menu))); H r = (H)(0x0A000000ull + 4 * menu_count++); UNLOCK(); return r; }
static u32 WIN DestroyMenu_(H h) { u32 i = ((u32)(u64)h - 0x0A000000) / 4; Menu *m = menu((u64)h); if (!m) return 0; LOCK(); menus[i] = NULL; menu_changes++; UNLOCK(); for (int k = 0; k < m->n; k++) { free(m->v[k].text); if (m->v[k].flags & 0x10) DestroyMenu_((H)m->v[k].id); } free(m->v); free(m); return 1; }
static u32 insert(H h, int at, u32 fl, u64 id, char *text) { Menu *m = menu((u64)h); if (!m) { free(text); return 0; } LOCK(); if (at < 0 || at > m->n) at = m->n; m->v = need(realloc(m->v, (size_t)(m->n + 1) * sizeof(Item))); memmove(m->v + at + 1, m->v + at, (size_t)(m->n - at) * sizeof(Item)); m->v[at] = (Item){fl, id, 0, text}; m->n++; menu_changes++; UNLOCK(); return 1; }
static Item *item(H h, u32 id, u32 by_place) { Menu *m = menu((u64)h); if (!m) return NULL; if (by_place & 0x400) return id < (u32)m->n ? &m->v[id] : NULL; for (int i = 0; i < m->n; i++) { if (m->v[i].flags & 0x10) { Item *r = item((H)m->v[i].id, id, 0); if (r) return r; } else if (m->v[i].id == id) return &m->v[i]; } return NULL; }
static u32 WIN AppendMenuW_(H h, u32 fl, u64 id, const u16 *t) { return insert(h, -1, fl, id, t && !(fl & 0x904) ? dup8(t) : NULL); } static u32 WIN AppendMenuA_(H h, u32 fl, u64 id, const char *t) { return insert(h, -1, fl, id, t && !(fl & 0x904) ? need(strdup(t)) : NULL); }
static u32 WIN InsertMenuW_(H h, u32 at, u32 fl, u64 id, const u16 *t) { Menu *m = menu((u64)h); int k = (int)at; if (m && !(fl & 0x400)) for (k = 0; k < m->n && m->v[k].id != at; k++); return insert(h, k, fl, id, t && !(fl & 0x904) ? dup8(t) : NULL); }
static Menu *menu_with(H h, u32 id, u32 by_place, Item **i) { *i = item(h, id, by_place); if (!*i) return NULL; Menu *m = menu((u64)h); if (*i >= m->v && *i < m->v + m->n) return m; for (int k = 0; k < m->n; k++) if (m->v[k].flags & 0x10) { Menu *r = menu_with((H)m->v[k].id, id, 0, i); if (r) return r; } return NULL; }
static u32 remove_item(H h, u32 id, u32 how, int all) { Item *i; Menu *m = menu_with(h, id, how, &i); if (!m) return 0; if (all && i->flags & 0x10) DestroyMenu_((H)i->id); LOCK(); free(i->text); memmove(i, i + 1, (size_t)(m->v + m->n - i - 1) * sizeof *i); m->n--; menu_changes++; UNLOCK(); return 1; }
static u32 WIN DeleteMenu_(H h, u32 id, u32 how) { return remove_item(h, id, how, 1); } static u32 WIN RemoveMenu_(H h, u32 id, u32 how) { return remove_item(h, id, how, 0); }
static u32 WIN ModifyMenuW_(H h, u32 at, u32 fl, u64 id, const u16 *t) { Item *i = item(h, at, fl); if (!i) return 0; LOCK(); free(i->text); i->text = t && !(fl & 0x904) ? dup8(t) : NULL; i->flags = fl & ~0x400u; i->id = id; menu_changes++; UNLOCK(); return 1; }
static u32 WIN GetMenuState_(H h, u32 id, u32 how) { Item *i = item(h, id, how); if (!i) return ~0u; Menu *s = i->flags & 0x10 ? menu(i->id) : NULL; return (i->flags & 0xFF) | (i->flags & 0x800) | (s ? (u32)s->n << 8 : 0); }
static i32 WIN GetMenuStringW_(H h, u32 id, u16 *out, i32 cap, u32 how) { Item *i = item(h, id, how); if (out && cap > 0) *out = 0; if (!i || !i->text) return 0; u16 *t = dup16(i->text); i32 n = (i32)wlen(t); if (out && cap > 0) { if (n >= cap) n = cap - 1; memcpy(out, t, (size_t)n * 2); out[n] = 0; } free(t); return n; }
// MENUITEMINFO: size, what counts, type, state, number, submenu, two pictures, data, text, its size, picture
static const char ITEMINFO[] = "iiiiippp" "ppip";
static u32 WIN GetMenuItemInfoW_(H h, u32 id, u32 by_place, u8 *p) {
  Item *i = item(h, id, by_place ? 0x400 : 0); if (!i) return fail(1456); u32 what = (u32)get(p, ITEMINFO, 1); int sub = i->flags & 0x10; if (what & 0x110) set(p, ITEMINFO, 2, i->flags & 0x900); if (what & 1) set(p, ITEMINFO, 3, i->flags & 0xB); if (what & 2) set(p, ITEMINFO, 4, i->id); if (what & 4) set(p, ITEMINFO, 5, sub ? i->id : 0); if (what & 0x20) set(p, ITEMINFO, 8, i->data);
  if (what & 0x50) { u16 *t = dup16(i->text ? i->text : ""), *out = (u16 *)get(p, ITEMINFO, 9); u32 cap = (u32)get(p, ITEMINFO, 10), n = (u32)wlen(t); if (out && cap) { if (n >= cap) n = cap - 1; memcpy(out, t, n * 2); out[n] = 0; } set(p, ITEMINFO, 10, n); free(t); } return 1;
}
static void take_info(Item *i, const u8 *p) { u32 what = (u32)get(p, ITEMINFO, 1); u64 sub = get(p, ITEMINFO, 5); if (what & 0x110) i->flags = (i->flags & 0x1B) | ((u32)get(p, ITEMINFO, 2) & 0x900); if (what & 1) i->flags = (i->flags & ~0xBu) | ((u32)get(p, ITEMINFO, 3) & 0xB); if (what & 2 && !(i->flags & 0x10)) i->id = get(p, ITEMINFO, 4); if (what & 4) { if (sub) { i->flags |= 0x10; i->id = sub; } else i->flags &= ~0x10u; } if (what & 0x20) i->data = get(p, ITEMINFO, 8); u16 *t = (u16 *)get(p, ITEMINFO, 9); if ((what & 0x40 || (what & 0x10 && !(i->flags & 0x900))) && t) { free(i->text); i->text = dup8(t); } menu_changes++; }
static u32 WIN SetMenuItemInfoW_(H h, u32 id, u32 by_place, const u8 *p) { Item *i = item(h, id, by_place ? 0x400 : 0); if (!i) return fail(1456); LOCK(); take_info(i, p); UNLOCK(); return 1; }
static u32 WIN InsertMenuItemW_(H h, u32 at, u32 by_place, const u8 *p) { Menu *m = menu((u64)h); int k = (int)at; if (m && !by_place) for (k = 0; k < m->n && m->v[k].id != at; k++); if (m && (k < 0 || k > m->n)) k = m->n; if (!insert(h, k, 0, 0, NULL)) return 0; LOCK(); take_info(&m->v[k], p); UNLOCK(); return 1; }
static u32 WIN SetMenuItemBitmaps_(H h, u32 id, u32 how, H off, H on) { return item(h, id, how) != NULL; } // shortcut: no pictures in menus
static u32 WIN EnableMenuItem_(H h, u32 id, u32 how) { Menu *m = menu((u64)h); if (m && m->owner && id == 0xF060) { Window *w = window(m->owner); if (w && w->mac) mac_closable(w->mac, !(how & 3)); return 0; } Item *i = item(h, id, how); if (!i) return ~0u; u32 old = i->flags & 3; if (old != (how & 3)) menu_changes++; i->flags = (i->flags & ~3u) | (how & 3); return old; }
static u32 WIN CheckMenuItem_(H h, u32 id, u32 how) { Item *i = item(h, id, how); if (!i) return ~0u; u32 old = i->flags & 8; if (old != (how & 8)) menu_changes++; i->flags = (i->flags & ~8u) | (how & 8); return old; }
static u32 WIN CheckMenuRadioItem_(H h, u32 first, u32 last, u32 id, u32 how) { Item *it; Menu *m = menu_with(h, id, how, &it); if (!m) return 0; for (int i = 0; i < m->n; i++) { u32 k = how & 0x400 ? (u32)i : (u32)m->v[i].id; if (k >= first && k <= last && !(m->v[i].flags & 0x10)) m->v[i].flags = (m->v[i].flags & ~8u) | (k == id ? 8 : 0); } menu_changes++; return 1; }
static H read_menu(const u8 *p, const u8 *end, const u8 **next, int newer, int deep) { // a menu from the program's resources. Untrusted, so every read is checked
  H m = CreatePopupMenu_(); if (!m) return NULL; const u8 *start = p;
  for (int more = 1; more && deep < 10;) {
    u32 fl, sub; u64 id = 0; if (newer) { p = start + ((size_t)(p - start) + 3) / 4 * 4; if (end - p < 16) break; u32 type = *(u32 *)p, state = *(u32 *)(p + 4); u16 last = *(u16 *)(p + 12); id = *(u32 *)(p + 8); fl = (type & 0x900) | (state & 0xB); sub = last & 1; more = !(last & 0x80); p += 14; }
    else { if (end - p < 4) break; u16 v = *(u16 *)p; p += 2; fl = v & 0x90B; sub = v & 0x10; more = !(v & 0x80); if (!sub) { id = *(u16 *)p; p += 2; } }
    const u16 *t = (const u16 *)p; while (p + 2 <= end && *(u16 *)p) p += 2; if (p + 2 > end) break; p += 2; char *text = *t ? dup8(t) : NULL; if (!text && !sub && !id) fl |= 0x800; // an empty line is a separator
    if (sub) { if (newer) p = start + ((size_t)(p - start) + 3) / 4 * 4 + 4; if (p >= end) { free(text); break; } H s = read_menu(p, end, &p, newer, deep + 1); insert(m, -1, fl | 0x10, (u64)s, text); } else insert(m, -1, fl, id, text);
  }
  *next = p; return m;
}
static H WIN LoadMenuIndirectW_(const u8 *p) { const u8 *next; return read_menu(p + 4 + *(u16 *)(p + 2), p + 0x100000, &next, *(u16 *)p == 1, 0); }
H WIN LoadMenuW_(H inst, u64 name) { u32 size = 0; const u8 *p = resource(module_of((u64)inst), 4, name, &size), *next; if (!p || size < 8 || 4u + *(u16 *)(p + 2) >= size) { last_error = 1813; return NULL; } return read_menu(p + 4 + *(u16 *)(p + 2), p + size, &next, *(u16 *)p == 1, 0); }
// The bar as a list of lines for the Mac, which gets its own copy.
static int menu_lines(u64 h, int deep, MenuLine **v, int n) { Menu *m = menu(h); for (int i = 0; m && i < m->n && n < 5000 && deep < 10; i++) { Item *k = &m->v[i]; if (n % 64 == 0) *v = need(realloc(*v, (size_t)(n + 64) * sizeof **v)); (*v)[n++] = (MenuLine){deep, k->flags, k->flags & 0x10 ? 0 : (u32)k->id, k->text ? need(strdup(k->text)) : NULL}; if (k->flags & 0x10) n = menu_lines(k->id, deep + 1, v, n); } return n; }
void show_menu_bar(void) { // when nothing else is to do
  static u32 owner; static int shown = -1; Window *w = window((u64)GetActiveWindow_()); if (!w || !w->menu || !(w->style & VISIBLE)) return; LOCK(); if (owner == w->handle && shown == menu_changes) { UNLOCK(); return; } owner = w->handle; shown = menu_changes; MenuLine *v = NULL; int n = menu_lines(w->menu, 0, &v, 0); UNLOCK(); mac_menu_bar(owner, v, n);
}
static H WIN GetSystemMenu_(H h, u32 again) { static struct { u32 w; H m; } made[64]; static int n; WINDOW(h) if (again) return NULL; for (int i = 0; i < n; i++) if (made[i].w == w->handle) return made[i].m; H m = CreatePopupMenu_(); if (m) menu((u64)m)->owner = w->handle; if (n < 64) { made[n].w = w->handle; made[n++].m = m; } return m; }
static u32 WIN GetMenuItemCount_(H h) { Menu *m = menu((u64)h); return m ? (u32)m->n : ~0u; } static u32 WIN GetMenuItemID_(H h, i32 i) { Item *k = item(h, (u32)i, 0x400); return k && !(k->flags & 0x10) ? (u32)k->id : ~0u; } static H WIN GetSubMenu_(H h, i32 i) { Item *k = item(h, (u32)i, 0x400); return k && k->flags & 0x10 ? (H)k->id : NULL; }
static H WIN GetMenu_(H h) { WINDOW(h) return (H)(w->parent ? w->id : w->menu); } // a child has a number in that place, and some programs look there for it
 static u32 WIN SetMenu_(H h, H m) { WINDOW(h) w->menu = (u32)(u64)m; menu_changes++; return 1; } static u32 WIN DrawMenuBar_(H h) { menu_changes++; return 1; }
static u32 WIN TrackPopupMenu_(H h, u32 fl, i32 x, i32 y, i32 z, H win, const Box *b) {
  Menu *m = menu((u64)h); Window *w = window((u64)win); if (!m || !m->n) return 0; if (w) tell(w, 0x117, (u64)h, 0); LOCK(); MenuLine *v = NULL; int n = menu_lines((u64)h, 0, &v, 0); UNLOCK(); u32 id = (u32)mac_menu(v, n); if (fl & 0x100) return id; if (id && w) post(w, WM_COMMAND, id, 0); return 1;
}
static u32 WIN GetMenuBarInfo_(H h, i32 what, i32 which, void *p) { return fail(1168); } // the bar is at the top of the Mac's screen, and not in the window
static u32 WIN TrackPopupMenuEx_(H h, u32 fl, i32 x, i32 y, H win, void *p) { return TrackPopupMenu_(h, fl, x, y, 0, win, NULL); }

// ---------- keyboard shortcuts of a program ----------
typedef struct { u32 magic; int n; u16 v[][3]; } Keys; // how (1 a key and not a letter, 4 Shift, 8 Ctrl, 16 Alt), key, command
static Keys *keys_of(H h) { Keys *k = h && mem_size(h) >= sizeof(Keys) ? h : NULL; return k && k->magic == 0x4B455953 ? k : NULL; }
static H make_keys(const u8 *p, int n, int step) { if (n < 1 || n > 32767) return NULL; Keys *k = need(mem_alloc(sizeof *k + (u64)n * 6, 1)); k->magic = 0x4B455953; k->n = n; for (int i = 0; i < n; i++, p += step) { k->v[i][0] = p[0] & 0x1D; k->v[i][1] = *(u16 *)(p + 2); k->v[i][2] = *(u16 *)(p + 4); } return k; }
static H WIN CreateAcceleratorTableW_(const u8 *p, i32 n) { return make_keys(p, n, 6); } static H WIN CreateAcceleratorTableA_(const u8 *p, i32 n) { return make_keys(p, n, 6); }
static H WIN LoadAcceleratorsW_(H inst, u64 name) { u32 size = 0; const u8 *p = resource(module_of((u64)inst), 9, name, &size); return p ? make_keys(p, (int)(size / 8), 8) : NULL; }
static u32 WIN DestroyAcceleratorTable_(H h) { Keys *k = keys_of(h); if (!k) return 0; k->magic = 0; mem_free(k); return 1; }
static u32 WIN TranslateAcceleratorW_(H h, H table, const void *m) {
  Keys *k = keys_of(table); Window *w = window((u64)h); u32 msg = (u32)get(m, MSG, 1), key = (u32)get(m, MSG, 2); int down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN; if (!k || !w || !(down || msg == WM_CHAR || msg == WM_SYSCHAR)) return 0; u32 held = (ui_keys[16] ? 4 : 0) | (ui_keys[17] ? 8 : 0) | (ui_keys[18] ? 16 : 0);
  for (int i = 0; i < k->n; i++) { u32 how = k->v[i][0]; if (k->v[i][1] != key || (how & 1) != (u32)down || (down ? (how & 28) != held : (how & 16) != (held & 16))) continue; Item *it = w->menu ? item((H)(u64)w->menu, k->v[i][2], 0) : NULL; if (!(it && it->flags & 3) && !(w->style & DISABLED)) tell(w, WM_COMMAND, k->v[i][2] | 0x10000, 0); return 1; } return 0;
}
// shortcut: a program may watch the messages of its own thread, but hears nothing. Watching other programs or the keyboard fails, and stays that way.
static H WIN SetWindowsHookExW_(i32 kind, void *fn, H inst, u32 thread) { if (thread && (kind == 4 || kind == 12)) return (H)0x0B000000; last_error = 5; return NULL; } static u32 WIN UnhookWindowsHookEx_(H h) { return h != NULL; } static u64 WIN CallNextHookEx_(H h, i32 code, u64 wp, u64 lp) { return 0; }

// ---------- file dialogs ----------
static const char OPENFILE[] = "ippppiipipippiwwp"; // size, owner, instance, filter, own filter, its size, filter number, file, its size, title, its size, folder, caption, flags, name's place, extension's place, usual extension
static u32 choose_file(u8 *o, int what) {
  char *kinds = NULL; size_t used = 0; u32 kind = (u32)get(o, OPENFILE, 6); for (const u16 *f = (u16 *)get(o, OPENFILE, 3); f && *f; f += wlen(f) + 1) { char *a = dup8(f); size_t n = strlen(a) + 1; kinds = need(realloc(kinds, used + n + 2)); memcpy(kinds + used, a, n); used += n; kinds[used] = kinds[used + 1] = 0; free(a); }
  u16 *file = (u16 *)get(o, OPENFILE, 7); u32 cap = (u32)get(o, OPENFILE, 8); u64 dir = get(o, OPENFILE, 11), title = get(o, OPENFILE, 12), ext = get(o, OPENFILE, 16); char *t = title ? dup8((u16 *)title) : NULL, *start = file && *file ? dup8(file) : dir ? dup8((u16 *)dir) : NULL, *m = start ? mac_path(start) : NULL, *e = ext ? dup8((u16 *)ext) : NULL, *got = mac_choose(what, t, m, e, kinds, &kind, NULL, 0), *w; free(kinds); free(e); free(t); free(start); free(m);
  if (!got) { last_error = 0; return 0; } if (kind) set(o, OPENFILE, 6, kind); w = win_path(got); free(got); char *name = strrchr(w, '\\'), *dot; name = name ? name + 1 : w; dot = strrchr(name, '.');
  u16 *u = dup16(w); size_t n = wlen(u); u32 good = file && n < cap; if (good) memcpy(file, u, n * 2 + 2); set(o, OPENFILE, 14, (u64)(name - w)); set(o, OPENFILE, 15, dot ? (u64)(dot + 1 - w) : 0); free(u); free(w); return good;
}
static u32 WIN GetOpenFileNameW_(u8 *o) { return choose_file(o, 0); } static u32 WIN GetSaveFileNameW_(u8 *o) { return choose_file(o, 1); } static u32 WIN CommDlgExtendedError_(void) { return 0; }

// ---------- the screen and small helpers ----------
static u32 WIN GetSystemMetrics_(i32 i) {
  static const u8 v[] = {[2] = 17, [3] = 17, [4] = 23, [5] = 1, [6] = 1, [7] = 3, [8] = 3, [9] = 17, [10] = 17, [11] = 32, [12] = 32, [13] = 32, [14] = 32, [15] = 20, [19] = 1, [20] = 17, [21] = 17, [28] = 136, [29] = 39, [30] = 36, [31] = 22, [32] = 8, [33] = 8, [34] = 136, [35] = 39, [36] = 4, [37] = 4, [38] = 75, [39] = 75, [43] = 3, [45] = 2, [46] = 2, [49] = 16, [50] = 16, [51] = 23, [52] = 22, [53] = 22, [54] = 19, [55] = 19, [68] = 4, [69] = 4, [71] = 15, [72] = 15, [75] = 1, [80] = 1, [81] = 1, [83] = 1, [84] = 1};
  Box s; switch (i) { case 0: case 78: s = mac_screen(0); return (u32)(s.r - s.l); case 1: case 79: s = mac_screen(0); return (u32)(s.b - s.t); case 16: case 61: s = mac_screen(1); return (u32)(s.r - s.l); case 17: s = mac_screen(1); return (u32)(s.b - s.t - 23); case 62: s = mac_screen(1); return (u32)(s.b - s.t); } return i >= 0 && i < (i32)sizeof v ? v[i] : 0;
}
static u32 WIN SystemParametersInfoW_(u32 what, u32 n, u8 *p, u32 fl) {
  static const struct { i32 v[5]; u8 b[8]; u16 face[32]; } font_data = {{-12, 0, 0, 0, 400}, {0, 0, 0, 1}, u"Segoe UI"};
  switch (what) {
    case 0x30: *(Box *)p = mac_screen(1); return 1; case 0x68: *(u32 *)p = 3; return 1; case 0x1F: memcpy(p, &font_data, 92); return 1;
    case 0x29: { u32 size = *(u32 *)p; i32 h[] = {1, 17, 17, 36, 22}; memset(p + 4, 0, size > 504 ? 500 : size - 4); if (size < 500) return 0; memcpy(p + 4, h, 20); memcpy(p + 24, &font_data, 92); i32 s[] = {22, 22}; memcpy(p + 116, s, 8); memcpy(p + 124, &font_data, 92); i32 m[] = {19, 19}; memcpy(p + 216, m, 8); for (int i = 0; i < 3; i++) memcpy(p + 224 + 92 * i, &font_data, 92); return 1; } // title, small title, menu, status and message fonts
    case 0x42: if (p) *(u32 *)(p + 4) = 0; return 1; case 0x10: case 0x26: case 0x1002: case 0x100E: case 0x1042: case 0x5E: if (p) *(u32 *)p = 0; return 1; case 0x4A: case 0x2A: case 0x31: case 0x11: case 0x4B: return 1;
  }
  return fail(1439);
}
// One screen with one mode, the Mac's. DEVMODE: the device's name, then numbers, then the name of a paper size and more numbers.
static u32 give_mode(u32 mode, u8 *m, int wide) {
  if (!m || (mode && mode < ~1u)) return 0; // the only mode, and "the current one" and "the one in the registry"
  Box s = mac_screen(0); u32 name = wide ? 64 : 32, dots = wide ? 166 : 102; memset(m, 0, dots + 22);
  u16 head[3] = {0x401, 0x401, (u16)(wide ? 220 : 156)}; memcpy(m + name, head, 6); u32 fields = 0x7C0000; memcpy(m + name + 8, &fields, 4);
  u16 log = 96; memcpy(m + dots, &log, 2); u32 v[5] = {32, (u32)(s.r - s.l), (u32)(s.b - s.t), 0, 60}; memcpy(m + dots + 2, v, 20); return 1;
}
static u32 WIN EnumDisplaySettingsW_(const u16 *device, u32 mode, u8 *m) { return give_mode(mode, m, 1); }
static u32 WIN EnumDisplaySettingsA_(const char *device, u32 mode, u8 *m) { return give_mode(mode, m, 0); }
static u32 WIN EnumDisplaySettingsExW_(const u16 *device, u32 mode, u8 *m, u32 flags) { return give_mode(mode, m, 1); }
static u32 WIN EnumDisplaySettingsExA_(const char *device, u32 mode, u8 *m, u32 flags) { return give_mode(mode, m, 0); }
static i32 change_mode(const u8 *m, int wide) { // the screen is not changed: only asking for what it already has succeeds
  if (!m) return 0; u32 at = wide ? 168 : 104, fields, w, h; memcpy(&fields, m + (wide ? 72 : 40), 4); memcpy(&w, m + at + 4, 4); memcpy(&h, m + at + 8, 4); Box s = mac_screen(0);
  return (fields & 0x80000 && w != (u32)(s.r - s.l)) || (fields & 0x100000 && h != (u32)(s.b - s.t)) ? -2 : 0;
}
static i32 WIN ChangeDisplaySettingsW_(const u8 *m, u32 flags) { return change_mode(m, 1); }
static i32 WIN ChangeDisplaySettingsA_(const u8 *m, u32 flags) { return change_mode(m, 0); }
static i32 WIN ChangeDisplaySettingsExW_(const u16 *device, const u8 *m, H window, u32 flags, void *p) { return change_mode(m, 1); }
static i32 WIN ChangeDisplaySettingsExA_(const char *device, const u8 *m, H window, u32 flags, void *p) { return change_mode(m, 0); }
static u32 display_device(int monitor, u32 i, u8 *out, int wide) { // DISPLAY_DEVICE
  u32 ch = wide ? 2 : 1, flags = 4 + 160 * ch; if (i || !out || *(u32 *)out < flags + 4) return 0;
  const char *name = monitor ? "\\\\.\\DISPLAY1\\Monitor0" : "\\\\.\\DISPLAY1", *what = monitor ? "Monitor" : "Display"; memset(out + 4, 0, flags);
  for (u32 k = 0; name[k]; k++) out[4 + k * ch] = (u8)name[k];
  for (u32 k = 0; what[k]; k++) out[4 + (32 + k) * ch] = (u8)what[k];
  u32 state = monitor ? 3 : 5; memcpy(out + flags, &state, 4); return 1; // in use, and the main one
}
static u32 WIN EnumDisplayDevicesW_(const u16 *device, u32 i, u8 *out, u32 fl) { return display_device(device != NULL, i, out, 1); }
static u32 WIN EnumDisplayDevicesA_(const char *device, u32 i, u8 *out, u32 fl) { return display_device(device != NULL, i, out, 0); }

// input that is only asked about
static u32 WIN RegisterHotKey_(H w, i32 id, u32 mods, u32 key) { return fail(1409); } // keys for the whole Mac are not taken, so it is as if another program had it
static u32 WIN UnregisterHotKey_(H w, i32 id) { return fail(1419); }
static u32 WIN RegisterRawInputDevices_(const void *v, u32 n, u32 size) { return fail(120); } // so that programs use the usual messages
static u32 WIN GetRawInputDeviceList_(void *list, u32 *n, u32 size) { if (!n) return ~0u; *n = 0; return 0; }
static u32 WIN GetLastInputInfo_(u32 *o) { if (!o) return fail(87); o[1] = (u32)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); return 1; } // shortcut: "just now"
static u32 WIN ClipCursor_(const Box *b) { return 1; } // shortcut: the mouse is not held in
static u32 WIN GetCursorInfo_(u8 *o) { if (!o) return fail(87); Spot at = mac_mouse(); u32 showing = 1; memcpy(o + 4, &showing, 4); putp(o + 8, 0, 0x10001); memcpy(o + 8 + PSIZE, &at, 8); return 1; }
static u32 WIN GetKeyboardLayoutList_(i32 n, void *list) { if (n > 0 && list) putp(list, 0, 0x04090409); return 1; }
static u32 WIN GetKeyboardLayoutNameW_(u16 *out) { memcpy(out, u"00000409", 18); return 1; }
static u32 WIN GetKeyboardLayoutNameA_(char *out) { memcpy(out, "00000409", 9); return 1; }

static H WIN MonitorFromWindow_(H h, u32 fl) { return (H)0x10001; } static H WIN MonitorFromPoint_(i64 p, u32 fl) { return (H)0x10001; } static H WIN MonitorFromRect_(const Box *b, u32 fl) { return (H)0x10001; }
static u32 WIN GetMonitorInfoW_(H m, u8 *p) { Box a = mac_screen(0), b = mac_screen(1); memcpy(p + 4, &a, 16); memcpy(p + 20, &b, 16); *(u32 *)(p + 36) = 1; if (*(u32 *)p >= 104) memcpy(p + 40, u"\\\\.\\DISPLAY1", 26); return 1; }
static u32 WIN EnumDisplayMonitors_(H dc, const Box *b, void *fn, u64 lp) { Box *s = need(mem_alloc(16, 1)); *s = mac_screen(0); CALL(fn, 0x10001, (u64)dc, (u64)s, lp); mem_free(s); return 1; }
static u32 WIN AdjustWindowRectEx_(Box *b, u32 style, u32 menu_, u32 ex) { Box e = edges(style, ex, 1); b->l -= e.l; b->t -= e.t; /* a menu takes no room: see Menu */ b->r += e.r; b->b += e.b; return 1; } static u32 WIN AdjustWindowRect_(Box *b, u32 style, u32 m) { return AdjustWindowRectEx_(b, style, m, 0); }
static u32 WIN SetRect_(Box *b, i32 l, i32 t, i32 r, i32 d) { *b = (Box){l, t, r, d}; return 1; } static u32 WIN SetRectEmpty_(Box *b) { *b = (Box){0}; return 1; } static u32 WIN CopyRect_(Box *a, const Box *b) { *a = *b; return 1; } static u32 WIN OffsetRect_(Box *b, i32 x, i32 y) { b->l += x; b->r += x; b->t += y; b->b += y; return 1; }
static u32 WIN InflateRect_(Box *b, i32 x, i32 y) { b->l -= x; b->r += x; b->t -= y; b->b += y; return 1; } static u32 WIN IsRectEmpty_(const Box *b) { return b->r <= b->l || b->b <= b->t; } static u32 WIN EqualRect_(const Box *a, const Box *b) { return !memcmp(a, b, 16); }
static u32 WIN IntersectRect_(Box *o, const Box *a, const Box *b) { Box r = {a->l > b->l ? a->l : b->l, a->t > b->t ? a->t : b->t, a->r < b->r ? a->r : b->r, a->b < b->b ? a->b : b->b}; if (r.r <= r.l || r.b <= r.t) { *o = (Box){0}; return 0; } *o = r; return 1; }
static u32 WIN UnionRect_(Box *o, const Box *a, const Box *b) { if (IsRectEmpty_(a)) { *o = *b; return !IsRectEmpty_(b); } if (!IsRectEmpty_(b)) *o = (Box){a->l < b->l ? a->l : b->l, a->t < b->t ? a->t : b->t, a->r > b->r ? a->r : b->r, a->b > b->b ? a->b : b->b}; else *o = *a; return 1; }
static u32 WIN ExitWindowsEx_(u32 fl, u32 why) { return fail(1314); } // a Windows program must not shut the Mac down
static u32 WIN MessageBeep_(u32 kind) { mac_beep(); return 1; } static u32 WIN FlashWindow_(H h, u32 on) { return 1; } static u32 WIN FlashWindowEx_(void *p) { return 1; } static u32 WIN SetWindowRgn_(H h, H r, u32 on) { return 1; } static u32 WIN SetLayeredWindowAttributes_(H h, u32 c, u32 a, u32 fl) { WINDOW(h) if (!(w->ex & 0x80000)) return fail(87); if (!(fl & 2)) return 1; w->clear = 255 - (int)(a & 255); if (w->parent) invalidate(w, NULL, 1); else if (w->mac) mac_alpha(w->mac, 255 - w->clear); return 1; } // shortcut: no color that one sees through

static u32 WIN GetDoubleClickTime_(void) { return 500; } static u32 WIN SetProcessDPIAware_(void) { return 1; } static u32 WIN GetDpiForWindow_(H h) { return 96; } static u32 WIN GetDpiForSystem_(void) { return 96; } static u32 WIN AttachThreadInput_(u32 a, u32 b, u32 on) { return 1; }
static u32 WIN RegisterWindowMessageW_(const u16 *n) { static char *names[1024]; static u32 count; char *a = dup8(n); LOCK(); u32 i = 0; while (i < count && strcasecmp(names[i], a)) i++; if (i == count) { if (count == 1024) die("too many registered messages"); names[count++] = a; } else free(a); UNLOCK(); return 0xC000 + i; }
static u32 WIN RegisterWindowMessageA_(const char *n) { u16 *t = dup16(n); u32 r = RegisterWindowMessageW_(t); free(t); return r; }
static u32 WIN MessageBoxIndirectW_(const u8 *p) { // size, owner, instance, text, title, style, icon
  static const char k[] = "ippppi"; u64 inst = get(p, k, 2), t = get(p, k, 3), c = get(p, k, 4); u16 *a = NULL, *b = NULL; if (t && t < 0x10000) t = (u64)(a = resource_text(inst, (u32)t)); if (c && c < 0x10000) c = (u64)(b = resource_text(inst, (u32)c)); char *x = t ? dup8((u16 *)t) : NULL, *y = c ? dup8((u16 *)c) : NULL; u32 r = (u32)message_box(x, y, (u32)get(p, k, 5)); free(a); free(b); free(x); free(y); return r ? r : fail(87);
}
static u32 WIN MessageBoxExW_(H w, const u16 *t, const u16 *c, u32 type, u32 lang) { char *x = t ? dup8(t) : NULL, *y = c ? dup8(c) : NULL; u32 r = (u32)message_box(x, y, type); free(x); free(y); return r; }

// One letter instead of a pointer is allowed. In 8-bit texts only a to z change.
static u32 case_w(u16 *p, u32 n, int up) { for (u32 i = 0; i < n; i++) p[i] = (u16)(up ? towupper(p[i]) : towlower(p[i])); return n; } static u32 case_a(char *p, u32 n, int up) { for (u32 i = 0; i < n; i++) if (up ? p[i] >= 'a' && p[i] <= 'z' : p[i] >= 'A' && p[i] <= 'Z') p[i] ^= 32; return n; }
static u64 any_w(u64 p, int up) { if (p >> 16) { case_w((u16 *)p, (u32)wlen((u16 *)p), up); return p; } u16 c = (u16)p; case_w(&c, 1, up); return c; } static u64 any_a(u64 p, int up) { if (p >> 16) { case_a((char *)p, (u32)strlen((char *)p), up); return p; } char c = (char)p; case_a(&c, 1, up); return (u8)c; }
static u64 WIN CharUpperW_(u64 p) { return any_w(p, 1); } static u64 WIN CharLowerW_(u64 p) { return any_w(p, 0); } static u64 WIN CharUpperA_(u64 p) { return any_a(p, 1); } static u64 WIN CharLowerA_(u64 p) { return any_a(p, 0); }
static u32 WIN CharUpperBuffW_(u16 *p, u32 n) { return case_w(p, n, 1); } static u32 WIN CharLowerBuffW_(u16 *p, u32 n) { return case_w(p, n, 0); } static u32 WIN CharUpperBuffA_(char *p, u32 n) { return case_a(p, n, 1); } static u32 WIN CharLowerBuffA_(char *p, u32 n) { return case_a(p, n, 0); }
static u16 *WIN CharNextW_(const u16 *p) { return (u16 *)p + (*p != 0); } static u16 *WIN CharPrevW_(const u16 *start, const u16 *p) { return (u16 *)(p > start ? p - 1 : start); }
static char *WIN CharNextA_(const char *p) { if (*p) do p++; while ((*p & 0xC0) == 0x80); return (char *)p; } static char *WIN CharPrevA_(const char *start, const char *p) { if (p > start) do p--; while (p > start && (*p & 0xC0) == 0x80); return (char *)p; }
static i32 WIN wvsprintfW_(u16 *out, const u16 *f, char *args) { char *a = dup8(f), *t = text_format(a, args, 1); u16 *w = dup16(t); size_t n = wlen(w); if (n > 1023) n = 1023; memcpy(out, w, n * 2); out[n] = 0; free(a); free(t); free(w); return (i32)n; }
static i32 WIN wvsprintfA_(char *out, const char *f, char *args) { char *t = text_format(f, args, 0); strlcpy(out, t, 1024); free(t); return (i32)strlen(out); }
static i32 WIN wsprintfW_(u16 *out, const u16 *f, ...) { __builtin_ms_va_list a; __builtin_ms_va_start(a, f); i32 r = wvsprintfW_(out, f, (char *)a); __builtin_ms_va_end(a); return r; }
static i32 WIN wsprintfA_(char *out, const char *f, ...) { __builtin_ms_va_list a; __builtin_ms_va_start(a, f); i32 r = wvsprintfA_(out, f, (char *)a); __builtin_ms_va_end(a); return r; }

static u32 WIN IsProcessDPIAware_(void) { return 1; }
static i32 WIN SetProcessDpiAwareness_(i32 level) { return 0; } // everything is drawn at 96 dots per inch
static u32 WIN WaitForInputIdle_(H process, u32 ms) { return 0; }
static u32 WIN ShutdownBlockReasonCreate_(H window, const u16 *why) { return fail(120); } static u32 WIN ShutdownBlockReasonDestroy_(H window) { return fail(120); }

static u32 WIN GetMonitorInfoA_(H m, u8 *p) { u32 size = *(u32 *)p, w[10] = {40}; GetMonitorInfoW_(m, (u8 *)w); memcpy(p + 4, w + 1, 36); if (size >= 72) memcpy(p + 40, "\\\\.\\DISPLAY1", 13); return 1; }
#define F(n) {#n, (void *)n##_, #n "_"}
#define AW(n) {#n "A", (void *)n##A_, #n "A_"}, {#n "W", (void *)n##W_, #n "W_"}
#define SAME(n) {#n "A", (void *)n##W_, #n "W_"}, {#n "W", (void *)n##W_, #n "W_"} // both kinds of program can use the same function
// shortcut: the default line of a menu is not drawn bold
static u32 WIN SetMenuDefaultItem_(H menu, u32 item, u32 by_place) { return menu != NULL; }
static u32 WIN GetWindowInfo_(H h, u32 *info) { // WINDOWINFO: 60 bytes
  Box all, in; Spot at = {0, 0}; if (!info || !GetWindowRect_(h, &all) || !GetClientRect_(h, &in)) return 0; ClientToScreen_(h, &at); Box c = {at.x + in.l, at.y + in.t, at.x + in.r, at.y + in.b};
  memset(info, 0, 60); info[0] = 60; memcpy(info + 1, &all, 16); memcpy(info + 5, &c, 16); info[9] = GetWindowLongW_(h, -16); info[10] = GetWindowLongW_(h, -20); info[12] = (u32)(c.l - all.l); info[13] = (u32)(all.b - c.b); info[14] = 0x0600u << 16; return 1;
}

const Export dialog_exports[] = {F(EnumDisplaySettingsW), F(EnumDisplaySettingsA), F(EnumDisplaySettingsExW), F(EnumDisplaySettingsExA), F(ChangeDisplaySettingsW), F(ChangeDisplaySettingsA), F(ChangeDisplaySettingsExW), F(ChangeDisplaySettingsExA), F(EnumDisplayDevicesW), F(EnumDisplayDevicesA), F(RegisterHotKey), F(UnregisterHotKey), F(RegisterRawInputDevices), F(GetRawInputDeviceList), F(GetLastInputInfo), F(ClipCursor), F(GetCursorInfo), F(GetKeyboardLayoutList), F(GetKeyboardLayoutNameW), F(GetKeyboardLayoutNameA),
  
  F(GetWindowInfo), F(SetMenuDefaultItem),
  AW(FindResource), F(FindResourceExW), F(SizeofResource), F(LoadResource), F(LockResource), F(FreeResource), AW(LoadString), SAME(LoadCursor), F(SetCursor), F(GetCursor), F(ShowCursor), F(DestroyCursor), AW(LoadImage), F(LoadBitmapW), AW(LoadIcon), F(DestroyIcon), F(LoadIconWithScaleDown),
  F(IsWindow), F(IsWindowVisible), F(IsWindowEnabled), F(IsWindowUnicode), F(IsIconic), F(IsZoomed), F(IsChild), F(GetClientRect), F(GetWindowRect), F(GetWindowPlacement), F(SetWindowPlacement), F(GetDesktopWindow), F(GetParent), F(GetAncestor), F(GetWindow), F(GetTopWindow), F(GetLastActivePopup), F(GetShellWindow), F(SetParent), F(GetWindowThreadProcessId), AW(FindWindowEx), AW(FindWindow), F(EnumWindows), F(EnumThreadWindows), F(EnumChildWindows), AW(GetClassName), AW(CharUpper), AW(CharLower), AW(CharUpperBuff), AW(CharLowerBuff), F(GetWindowWord), F(SetWindowWord),
  F(ClientToScreen), F(ScreenToClient), F(MapWindowPoints), F(GetCursorPos), F(SetCursorPos), SAME(GetWindowLong), SAME(GetWindowLongPtr), AW(SetWindowLong), AW(SetWindowLongPtr), SAME(GetClassLongPtr), SAME(SetClassLongPtr), SAME(GetClassLong), SAME(SetClassLong), AW(SetWindowText), SAME(GetWindowTextLength), AW(GetWindowText), AW(GetProp), AW(SetProp), AW(RemoveProp),
  F(GetDlgItem), F(GetDlgCtrlID), AW(SendDlgItemMessage), AW(SetDlgItemText), AW(GetDlgItemText), F(SetDlgItemInt), F(GetDlgItemInt), F(CheckDlgButton), F(IsDlgButtonChecked), F(CheckRadioButton), F(MapDialogRect), F(GetDialogBaseUnits), AW(DialogBoxParam), AW(CreateDialogParam), SAME(CreateDialogIndirectParam), SAME(DialogBoxIndirectParam), F(EndDialog), SAME(DefDlgProc), SAME(IsDialogMessage), F(GetNextDlgTabItem),
  F(CreatePopupMenu), {"CreateMenu", (void *)CreatePopupMenu_, "CreatePopupMenu_"}, F(DestroyMenu), AW(AppendMenu), F(InsertMenuW), F(DeleteMenu), F(RemoveMenu), F(ModifyMenuW), F(GetMenuState), F(GetMenuStringW), F(GetMenuItemInfoW), F(SetMenuItemInfoW), F(InsertMenuItemW), F(SetMenuItemBitmaps), F(EnableMenuItem), F(CheckMenuItem), F(CheckMenuRadioItem), F(LoadMenuIndirectW), F(GetSystemMenu), F(GetMenuItemCount), F(GetMenuItemID), F(GetSubMenu), F(GetMenu), F(SetMenu), F(DrawMenuBar), SAME(LoadMenu), F(TrackPopupMenu), F(TrackPopupMenuEx), F(GetMenuBarInfo),
  F(GetOpenFileNameW), F(GetSaveFileNameW), F(CommDlgExtendedError), F(GetSystemMetrics), SAME(SystemParametersInfo), F(MonitorFromWindow), F(MonitorFromRect), F(GetMonitorInfoA), F(GetMonitorInfoW), F(EnumDisplayMonitors), F(AdjustWindowRectEx), F(AdjustWindowRect),
  F(IsProcessDPIAware), F(SetProcessDpiAwareness), F(WaitForInputIdle), F(ShutdownBlockReasonCreate), F(ShutdownBlockReasonDestroy), F(SetRect), F(SetRectEmpty), F(CopyRect), F(OffsetRect), F(InflateRect), F(IsRectEmpty), F(EqualRect), F(IntersectRect), F(UnionRect), F(ExitWindowsEx), F(MessageBeep), F(FlashWindow), F(FlashWindowEx), F(SetWindowRgn), F(SetLayeredWindowAttributes), F(GetDoubleClickTime), F(SetProcessDPIAware), F(GetDpiForWindow), F(GetDpiForSystem), F(AttachThreadInput), AW(RegisterWindowMessage), {"RegisterClipboardFormatA", (void *)RegisterWindowMessageA_, "RegisterWindowMessageA_"}, {"RegisterClipboardFormatW", (void *)RegisterWindowMessageW_, "RegisterWindowMessageW_"}, AW(CreateAcceleratorTable), F(DestroyAcceleratorTable), F(LoadAcceleratorsW), SAME(TranslateAccelerator), F(SetWindowsHookExW), F(UnhookWindowsHookEx), F(CallNextHookEx), F(MonitorFromPoint), F(MessageBoxIndirectW), F(MessageBoxExW),
  AW(CharNext), AW(CharPrev), AW(wvsprintf), AW(wsprintf), {NULL, NULL, NULL}};
