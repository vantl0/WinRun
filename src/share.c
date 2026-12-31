// What goes between a program and the rest of the Mac: the clipboard, dropped files, dragging, and the windows that ask for a color, a printer or an answer.
#include "ui.h"

// ---------- the clipboard ----------
// Texts go to the Mac's clipboard and come from there, and pictures go to it. Everything else that a program puts there stays here, until something newer
// is copied. shortcut: pictures do not come from other Mac programs, and one that is only promised does not reach them
static struct { u32 kind; void *p; } kept[64]; static int kept_n, kept_at = -1, clip_changed; static u32 opened_by, clip_owner, first_viewer, listeners[32]; static pthread_mutex_t clip = PTHREAD_RECURSIVE_MUTEX_INITIALIZER; // held while we ask the Mac side, so the Mac side (ui_clipboard) must never take it
static void let_go(u32 kind, void *p) { if (kind == 2) DeleteObject_((H)p); else if (kind != 9 && kind != 14) mem_free(p); } // bitmaps, palettes and metafiles are not memory
static void forget(void) { for (int i = 0; i < kept_n; i++) if (kept[i].p) let_go(kept[i].kind, kept[i].p); kept_n = 0; clip_owner = 0; }
static int find_kept(u32 kind) { for (int i = 0; i < kept_n; i++) if (kept[i].kind == kind) return i; return -1; }
static void look_again(void) { int now = mac_clip_count(); if (now != kept_at) { forget(); kept_at = now; } } // another program copied something
void ui_clipboard(void) { LOCK(); for (int i = 0; i < 33; i++) { u32 v = i < 32 ? listeners[i] : first_viewer; Window *w = v ? window(v) : NULL; if (w) post(w, i < 32 ? 0x31D : 0x308, 0, 0); } UNLOCK(); }
static u32 WIN OpenClipboard_(H h) { pthread_mutex_lock(&clip); opened_by = (u32)(u64)h; look_again(); pthread_mutex_unlock(&clip); return 1; }
static u32 WIN CloseClipboard_(void) { int tell_them = clip_changed; clip_changed = 0; opened_by = 0; if (tell_them) ui_clipboard(); return 1; }
static u32 WIN EmptyClipboard_(void) { pthread_mutex_lock(&clip); forget(); mac_set_clipboard(""); kept_at = mac_clip_count(); clip_owner = opened_by; clip_changed = 1; pthread_mutex_unlock(&clip); return 1; }
static void *WIN SetClipboardData_(u32 kind, void *p) { // from now on the memory is ours
  pthread_mutex_lock(&clip); look_again(); char *t = !p ? NULL : kind == 13 ? dup8(p) : kind == 1 && find_kept(13) < 0 ? need(strdup(p)) : NULL; if (t) { mac_add_text(t); kept_at = mac_clip_count(); } free(t);
  Surface *s = p && (kind == 2 || kind == 8 || kind == 17) ? copied_picture(kind, p) : NULL; if (s) { mac_add_picture(s->px, s->w, s->h); surface_free(s); kept_at = mac_clip_count(); }
  int i = find_kept(kind); if (i < 0 && kept_n < 64) kept[i = kept_n++].p = NULL; if (i >= 0) { if (kept[i].p && kept[i].p != p) let_go(kept[i].kind, kept[i].p); kept[i].kind = kind; kept[i].p = p; } clip_changed = 1; pthread_mutex_unlock(&clip); return p;
}
static void *WIN GetClipboardData_(u32 kind) {
  static void *last; pthread_mutex_lock(&clip); look_again(); int i = find_kept(kind); u32 from = clip_owner; if (i >= 0 && !kept[i].p && from) { pthread_mutex_unlock(&clip); send_to(from, 0x305, kind, 0); pthread_mutex_lock(&clip); i = find_kept(kind); } // the program promised it, and makes it now
  void *r = i >= 0 ? kept[i].p : NULL; if (i < 0 && (kind == 13 || kind == 1)) { char *t = mac_clipboard(); if (t) { if (last) mem_free(last); r = last = kind == 13 ? (void *)give16(t) : (void *)give8(t); free(t); } } pthread_mutex_unlock(&clip); return r;
}
static u32 WIN IsClipboardFormatAvailable_(u32 kind) { pthread_mutex_lock(&clip); look_again(); u32 r = find_kept(kind) >= 0; pthread_mutex_unlock(&clip); if (r || (kind != 13 && kind != 1)) return r; char *t = mac_clipboard(); r = t && *t; free(t); return r; }
static H WIN GetClipboardOwner_(void) { return window(clip_owner) ? (H)(u64)clip_owner : NULL; }
static u32 listen(H h, int on) { u32 v = (u32)(u64)h, r = 0; if (!window(v)) return fail(1400); LOCK(); for (int i = 0; i < 32 && !r; i++) if (on ? !window(listeners[i]) || listeners[i] == v : listeners[i] == v) { listeners[i] = on ? v : 0; r = 1; } UNLOCK(); return r ? r : fail(87); }
static u32 WIN AddClipboardFormatListener_(H h) { return listen(h, 1); } static u32 WIN RemoveClipboardFormatListener_(H h) { return listen(h, 0); }
static H WIN SetClipboardViewer_(H h) { Window *w = window((u64)h); if (!w) return NULL; u32 old = window(first_viewer) ? first_viewer : 0; first_viewer = w->handle; tell(w, 0x308, 0, 0); return (H)(u64)old; }
static u32 WIN ChangeClipboardChain_(H h, H next) { if (first_viewer == (u32)(u64)h) first_viewer = (u32)(u64)next; else if (window(first_viewer)) send_to(first_viewer, 0x30D, (u64)h, (u64)next); return 0; }

// ---------- files dropped from the Finder ----------
// HDROP: where the names begin, place of the mouse, whether that is outside, whether they are UTF-16, then the names
void ui_drop(u32 h, int x, int y, const char *files) { // files: Mac paths one after the other, then an empty one. x, y: in the client area of the window
  LOCK(); Window *t = window(h), *w = t ? window_at(t, x, y) : NULL; Spot a = {0, 0}, b = {0, 0}; while (w && !(w->ex & 0x10)) w = w->parent; if (w) { a = on_screen(t); b = on_screen(w); } u32 to = w ? w->handle : 0; UNLOCK(); if (!to) { mac_beep(); return; }
  size_t n = 0, room = 2; for (const char *f = files; *f; f += strlen(f) + 1) room += PATH_MAX * 2; u8 *d = need(mem_alloc(20 + room, 1)); u16 *o = (u16 *)(d + 20); for (const char *f = files; *f; f += strlen(f) + 1) { char *p = win_path(f); u16 *u = dup16(p); size_t k = wlen(u) + 1; if (k < PATH_MAX) { memcpy(o + n, u, k * 2); n += k; } free(u); free(p); }
  *(u32 *)d = 20; *(Spot *)(d + 4) = (Spot){x + a.x - b.x, y + a.y - b.y}; *(u32 *)(d + 16) = 1; LOCK(); w = window(to); if (w) post(w, 0x233, (u64)d, 0); else mem_free(d); UNLOCK();
}
static void WIN DragAcceptFiles_(H h, u32 on) { Window *w = window((u64)h); if (w) w->ex = on ? w->ex | 0x10 : w->ex & ~0x10u; }
static u32 WIN DragQueryFileW_(const u8 *d, u32 i, u16 *out, u32 cap) {
  if (!d || mem_size((void *)d) < 22) return 0; const u8 *p = d + *(u32 *)d; int wide = *(i32 *)(d + 16); u32 n = 0; for (;; n++) { size_t k = wide ? wlen((u16 *)p) : strlen((char *)p); if (!k) return i == ~0u ? n : 0; if (n == i) break; p += (k + 1) * (wide ? 2 : 1); }
  u16 *t = wide ? dup16_of((u16 *)p) : dup16((char *)p); u32 k = (u32)wlen(t); if (out && cap) { if (k >= cap) k = cap - 1; memcpy(out, t, k * 2); out[k] = 0; } free(t); return k;
}
static u32 WIN DragQueryPoint_(const u8 *d, Spot *p) { *p = *(Spot *)(d + 4); return !*(u32 *)(d + 12); } static void WIN DragFinish_(void *d) { if (d) mem_free(d); }

// ---------- dragging inside a program ----------
// Programs give objects with tables of functions. shortcut: only inside one program, and nothing goes to or comes from other Mac programs this way
static struct { u32 h; u64 target; } targets[64];
static u64 method(u64 object, int i) { return getp((void *)getp((void *)object, 0), i); }
static int target_of(u32 h) { for (int i = 0; i < 64; i++) if (targets[i].h && targets[i].h == h) return i; return -1; }
static u32 WIN RegisterDragDrop_(H h, void *target) { u32 v = (u32)(u64)h; if (!window(v)) return 0x80040102; if (!target) return 0x80070057; if (target_of(v) >= 0) return 0x80040101; for (int i = 0; i < 64; i++) if (!window(targets[i].h)) { CALL(method((u64)target, 1), (u64)target); targets[i].h = v; targets[i].target = (u64)target; return 0; } return 0x8007000E; }
static u32 WIN RevokeDragDrop_(H h) { int i = target_of((u32)(u64)h); if (i < 0) return 0x80040100; u64 t = targets[i].target; targets[i].h = 0; CALL(method(t, 2), t); return 0; }
static u32 over(u64 target, int i, u64 data, u32 keys, Spot at, u32 *effect) { // DragEnter 3, DragOver 4 and Drop 6. The place is one value of 8 bytes, which takes two places in 32-bit programs
  u64 f = method(target, i); if (i == 4) return (u32)(is32 ? CALL(f, target, keys, (u32)at.x, (u32)at.y, (u64)effect) : CALL(f, target, keys, (u32)at.x | (u64)(u32)at.y << 32, (u64)effect)); return (u32)(is32 ? CALL(f, target, data, keys, (u32)at.x, (u32)at.y, (u64)effect) : CALL(f, target, data, keys, (u32)at.x | (u64)(u32)at.y << 32, (u64)effect));
}
static u32 WIN DoDragDrop_(void *data, void *source, u32 allowed, u32 *effect) {
  u8 *m = need(mem_alloc(64, 1)); u32 *e = need(mem_alloc(8, 1)), r = 0x40101; u64 now = 0; u32 now_h = 0; if (effect) *effect = 0; ReleaseCapture_();
  for (;;) {
    if (!GetMessageW_(m, NULL, 0, 0)) { PostQuitMessage_((u32)get(m, MSG, 2)); break; } u32 msg = (u32)get(m, MSG, 1); if ((msg < WM_MOUSEMOVE || msg > 0x20E) && (msg < WM_KEYDOWN || msg > WM_SYSKEYDOWN + 1)) { DispatchMessageW_(m); continue; }
    u32 keys = (ui_keys[1] ? 1 : 0) | (ui_keys[16] ? 4 : 0) | (ui_keys[17] ? 8 : 0) | (ui_keys[18] ? 32 : 0); r = (u32)CALL(method((u64)source, 3), (u64)source, (u64)(msg == WM_KEYDOWN && get(m, MSG, 2) == 27), keys); Spot at = mac_mouse(); Window *w = window((u64)WindowFromPoint_((i64)((u32)at.x | (u64)(u32)at.y << 32))); int i = -1; while (w && (i = target_of(w->handle)) < 0) w = w->parent; if (now && target_of(now_h) < 0) now = 0;
    u64 to = i < 0 ? 0 : targets[i].target; u32 h = i < 0 ? 0 : targets[i].h; if (h != now_h || !now) { if (now) CALL(method(now, 5), now); now = to; now_h = h; *e = allowed; if (now) over(now, 3, (u64)data, keys, at, e); else *e = 0; } else if (msg == WM_MOUSEMOVE) { *e = allowed; over(now, 4, 0, keys, at, e); }
    if (!r) { SetCursor_((H)(u64)(*e & allowed ? 0x09007F00 : 0x09007F88)); CALL(method((u64)source, 4), (u64)source, *e); continue; }
    if (r == 0x40100 && now && *e & allowed) { *e = allowed; over(now, 6, (u64)data, keys, at, e); if (effect) *effect = *e; now = 0; } break;
  }
  if (now && target_of(now_h) >= 0) CALL(method(now, 5), now); SetCursor_((H)0x09007F00); mem_free(m); mem_free(e); return r;
}
static void WIN ReleaseStgMedium_(void *m) { // kind of storage, the storage, its owner
  static const char k[] = "ipp"; if (!m) return; u32 kind = (u32)get(m, k, 0); u64 v = get(m, k, 1), owner = get(m, k, 2); if (owner) CALL(method(owner, 2), owner); else if (v && kind & 3) mem_free((void *)v); else if (v && kind & 12) CALL(method(v, 2), v); else if (v && kind == 16) DeleteObject_((H)v); set(m, k, 0, 0); set(m, k, 1, 0); set(m, k, 2, 0);
}

// ---------- windows that ask ----------
static const char COLORS[] = "ippipippp"; // CHOOSECOLOR: size, owner, instance, color, 16 own colors, flags, number, hook, template
static u32 WIN ChooseColorW_(u8 *p) { u32 c = (u32)get(p, COLORS, 5) & 1 ? (u32)get(p, COLORS, 3) : 0; if (!mac_color(&c)) return 0; set(p, COLORS, 3, c); return 1; } // shortcut: the 16 own colors stay as they are
static const char PRINT[] = "ippppiwwwww"; // PRINTDLG: size, owner, settings of the printer, its names, DC, flags, first and last page, least and most, copies
static u32 WIN PrintDlgW_(u8 *p) { if (get(p, PRINT, 5) & 0x300) { H dc = paper_dc(); if (!dc) return 0; set(p, PRINT, 4, (u64)dc); } set(p, PRINT, 10, 1); return 1; } // the Mac asks for the printer, the pages and the copies once the program has drawn them

static u64 tight(const u8 *p, const char *kinds, int i, u32 *next) { u32 at = 0; for (int k = 0; k < i; k++) at += kinds[k] == 'p' ? PSIZE : 4; u64 v = 0; u32 n = kinds[i] == 'p' ? PSIZE : 4; memcpy(&v, p + at, n); if (next) *next = at + n; return v; } // structures without gaps
static char *some_text(u64 instance, u64 s) { if (!s) return NULL; if (s >= 0x10000) return dup8((u16 *)s); u16 *t = resource_text(instance, (u32)s); char *r = t ? dup8(t) : NULL; free(t); return r; }
static u32 WIN TaskDialogIndirect_(const u8 *p, i32 *button, i32 *radio, u32 *check) { // shortcut: at most 16 buttons, no radio buttons, no check box, and it calls nothing back
  static const char k[] = "ippiipppp" "ip" "i" "ipi" "pp", one[] = "ip"; enum { INSTANCE = 2, FLAGS, COMMON, TITLE, ICON, BIG, SMALL, COUNT, LIST, USUAL, RADIOS, RADIO_LIST, USUAL_RADIO, CHECK_TEXT, MORE };
  static const struct { u32 bit; int id; const char *text; } common[] = {{1, 1, "OK"}, {2, 6, "Yes"}, {4, 7, "No"}, {16, 4, "Retry"}, {8, 2, "Cancel"}, {32, 8, "Close"}}; u64 in = tight(p, k, INSTANCE, NULL); int id[16], n = 0; char *t[16] = {0}; u32 step; tight(p, one, 1, &step); u32 many = (u32)tight(p, k, COUNT, NULL); const u8 *list = (const u8 *)tight(p, k, LIST, NULL);
  for (u32 i = 0; list && i < many && n < 16; i++) { id[n] = (int)tight(list + i * step, one, 0, NULL); t[n] = some_text(in, tight(list + i * step, one, 1, NULL)); if (t[n]) t[n][strcspn(t[n], "\n")] = 0; n++; } for (int i = 0; i < 6 && n < 16; i++) if (tight(p, k, COMMON, NULL) & common[i].bit) { id[n] = common[i].id; t[n++] = strdup(common[i].text); } if (!n) { id[0] = 1; t[n++] = strdup("OK"); }
  int want = (int)tight(p, k, USUAL, NULL), first = 0; for (int i = 0; i < n; i++) if (id[i] == want) first = i; if (first) { int a = id[0]; id[0] = id[first]; id[first] = a; char *b = t[0]; t[0] = t[first]; t[first] = b; } // the Mac's first button is the usual one
  char *title = some_text(in, tight(p, k, TITLE, NULL)), *big = some_text(in, tight(p, k, BIG, NULL)), *small = some_text(in, tight(p, k, SMALL, NULL)), *all; if (asprintf(&all, "%s%s%s", big ? big : "", big && small ? "\n\n" : "", small ? small : "") < 0) all = NULL; int r = n > 3 ? mac_ask(need(all), title ? title : "", t, n) : ask_box(need(all), title ? title : "", (const char *const *)t, 0x40); // the Mac's small box holds 3
  if (button) *button = r >= 0 && r < n ? id[r] : 2; if (radio) *radio = (i32)tight(p, k, USUAL_RADIO, NULL); if (check) *check = (u32)tight(p, k, FLAGS, NULL) >> 8 & 1; free(title); free(big); free(small); free(all); for (int i = 0; i < n; i++) free(t[i]); return 0;
}

#define F(n) {#n, (void *)n##_, #n "_"}
const Export share_exports[] = {F(OpenClipboard), F(CloseClipboard), F(EmptyClipboard), F(SetClipboardData), F(GetClipboardData), F(IsClipboardFormatAvailable), F(GetClipboardOwner), F(AddClipboardFormatListener), F(RemoveClipboardFormatListener), F(SetClipboardViewer), F(ChangeClipboardChain), F(DragAcceptFiles), F(DragQueryFileW), F(DragQueryPoint), F(DragFinish),
  F(RegisterDragDrop), F(RevokeDragDrop), F(DoDragDrop), F(ReleaseStgMedium), F(ChooseColorW), F(PrintDlgW), F(TaskDialogIndirect), {NULL, NULL, NULL}};
