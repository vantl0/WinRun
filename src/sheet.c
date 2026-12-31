// Property sheets: the tabbed windows of settings, and wizards. The sheet is a dialog made here, with a tab control and the
// buttons in it; each page is a child dialog of the program's own, told what happens by WM_NOTIFY.
// shortcut: no help button, no header pictures of the newer wizards, and pages cannot be added or removed while it is open
#include "ui.h"

#define PAGES 100
enum { PSH_TITLE = 1, PSH_PAGES_GIVEN = 8, PSH_WIZARDS = 0x20 | 0x4000 | 0x400000 | 0x1000000, PSH_NO_APPLY = 0x80, PSH_CALLBACK = 0x100, PSH_MODELESS = 0x400 };
enum { PSP_INDIRECT = 1, PSP_USETITLE = 8, PSP_CALLBACK = 0x80 };
enum { SETACTIVE = -200, KILLACTIVE = -201, APPLY = -202, RESET = -203, WIZBACK = -206, WIZNEXT = -207, WIZFINISH = -208, QUERYCANCEL = -209 };
enum { TABS = 0x3020, APPLY_NOW = 0x3021, BACK = 0x3023, NEXT = 0x3024, FINISH = 0x3025 };
static const char HEADER[] = "iippppippp"; // size, flags, parent, instance, icon, caption, pages, first page, the pages, callback
static const char PAGE_[] = "iipppppppp";  // size, flags, instance, template, icon, title, procedure, number, callback, count

typedef struct { u32 magic; int wide; u8 *psp; } Given; // what CreatePropertySheetPage hands out
typedef struct { u8 *psp; int wide; u32 window; } Page;
typedef struct Sheet {
  struct Sheet *next; u32 window, tabs, flags; int n, at, modeless, wide, px, py, pw, ph; u64 inst, callback; u16 *caption; i64 result; Page page[PAGES];
} Sheet;
static Sheet *sheets; static _Thread_local Sheet *starting; static pthread_mutex_t sheet_lock = PTHREAD_MUTEX_INITIALIZER;

static u16 *text_in(u64 s, u64 inst, int wide) { // a text, or a number that stands for one among the program's strings. In memory the program can read
  if (!s) return give16_of((const u16[]){0});
  if (s < 0x10000) { u16 *t = resource_text(inst, (u32)s); return give16_of(t ? t : (const u16[]){0}); }
  if (wide) return give16_of((const u16 *)s);
  u16 *t = dup16((const char *)s), *r = give16_of(t); free(t); return r;
}
static const u8 *page_template(const Page *p, u32 *size) {
  u64 inst = get(p->psp, PAGE_, 2), t = get(p->psp, PAGE_, 3); *size = 1 << 16;
  if (get(p->psp, PAGE_, 1) & PSP_INDIRECT) return (const u8 *)t;
  Module *m = module_of(inst); return m ? resource(m, 5, t, size) : NULL;
}
// The size in dialog units, and the title the template has.
static const u16 *template_facts(const u8 *t, int *cx, int *cy) {
  int ex = *(const u16 *)t == 1 && *(const u16 *)(t + 2) == 0xFFFF; i16 v[2]; memcpy(v, t + (ex ? 22 : 14), 4); *cx = v[0]; *cy = v[1];
  const u16 *p = (const u16 *)(t + (ex ? 26 : 18));
  for (int i = 0; i < 2; i++) if (*p == 0xFFFF) p += 2; else while (*p++); // the menu and the class
  return p;
}

static void free_page(Page *p) { // the program may want to know that its page is gone
  if (!p->psp) return;
  if (get(p->psp, PAGE_, 1) & PSP_CALLBACK && get(p->psp, PAGE_, 8)) CALL(get(p->psp, PAGE_, 8), 0, 1, (u64)p->psp);
  mem_free(p->psp); p->psp = NULL;
}
static i32 ask(Sheet *s, int i, i32 code, u64 extra) { // WM_NOTIFY to a page that exists. Gives what it answered
  Window *w = window(s->page[i].window); if (!w) return 0;
  u8 *m = need(mem_alloc(64, 1)); static const char k[] = "pppp"; set(m, k, 0, s->window); set(m, k, 2, (u32)code); set(m, k, 3, extra);
  putp(LONG_AT(w, 0), 0, 0); i32 r = (i32)tell(w, 0x4E, 0, (u64)m); mem_free(m); return r;
}
static Window *item(Sheet *s, u32 id) { Window *d = window(s->window); return d ? control(d, id) : NULL; }
static void enable(Sheet *s, u32 id, int on) { Window *c = item(s, id); if (!c || (!(c->style & DISABLED)) == !!on) return; c->style ^= DISABLED; tell(c, WM_ENABLE, (u64)on, 0); if (!c->dead) invalidate(c, NULL, 1); }
static void visible_button(Sheet *s, u32 id, int on) { Window *c = item(s, id); if (c) show(c, on); }
static void text_of_item(Sheet *s, u32 id, const u16 *text) { Window *c = item(s, id); if (!c) return; u16 *t = give16_of(text); tell(c, 0x0C, 0, (u64)t); mem_free(t); }

static int make_page(Sheet *s, int i) {
  Page *p = &s->page[i]; if (window(p->window)) return 1;
  if (get(p->psp, PAGE_, 1) & PSP_CALLBACK && get(p->psp, PAGE_, 8) && !(u32)CALL(get(p->psp, PAGE_, 8), 0, 2, (u64)p->psp)) return 0;
  u32 size; const u8 *t = page_template(p, &size); if (!t) return 0;
  Window *w = make_dialog(get(p->psp, PAGE_, 2), t, size, s->window, get(p->psp, PAGE_, 6), (u64)p->psp, p->wide, 0, 1); if (!w) return 0;
  p->window = w->handle; move_window(w, s->px, s->py, s->pw, s->ph); return 1;
}
static int with_template(Sheet *s, u64 id) { for (int i = 0; i < s->n; i++) if (!(get(s->page[i].psp, PAGE_, 1) & PSP_INDIRECT) && get(s->page[i].psp, PAGE_, 3) == id) return i; return -1; }
static int go_to(Sheet *s, int i) {
  for (int tries = 0; tries < PAGES; tries++) {
    if (i < 0 || i >= s->n) return 0;
    int was = s->at; if (was >= 0 && was != i && ask(s, was, KILLACTIVE, 0)) return 0; // it keeps the user there
    if (!make_page(s, i)) return 0;
    if (s->flags & PSH_WIZARDS) { enable(s, BACK, i > 0); visible_button(s, NEXT, 1); visible_button(s, FINISH, 0); }
    s->at = i; Window *old = was >= 0 && was != i ? window(s->page[was].window) : NULL; if (old) show(old, 0);
    i32 r = ask(s, i, SETACTIVE, 0);
    if (r) { int to = r == -1 ? i + (i < was ? -1 : 1) : with_template(s, (u64)(u32)r); if (to >= 0 && to < s->n && to != i) { Window *w = window(s->page[i].window); if (w) show(w, 0); s->at = -1; i = to; continue; } } // it sends the user on
    Window *w = window(s->page[i].window); if (!w) return 0; show(w, 1);
    Window *tabs = window(s->tabs); if (tabs) tell(tabs, 0x130C, (u64)i, 0);
    return 1;
  }
  return 0;
}
static void end(Sheet *s, i64 result) {
  Window *d = window(s->window); if (!d) return; s->result = result;
  if (s->modeless) { Window *w = s->at >= 0 ? window(s->page[s->at].window) : NULL; if (w) show(w, 0); s->at = -1; return; } // the program destroys it
  d->result = (u64)result; d->ended = 1; post(d, 0, 0, 0);
}
static int apply(Sheet *s, int closing) {
  if (s->at >= 0 && ask(s, s->at, KILLACTIVE, 0)) return 0;
  for (int i = 0; i < s->n; i++) { i32 r = ask(s, i, APPLY, (u64)closing); if (r == 1) { go_to(s, i); return 0; } if (r == 2) return 0; }
  if (!closing) { enable(s, APPLY_NOW, 0); if (s->at >= 0) ask(s, s->at, SETACTIVE, 0); }
  return 1;
}
static void cancel(Sheet *s) {
  if (s->at >= 0 && ask(s, s->at, QUERYCANCEL, 0)) return;
  for (int i = 0; i < s->n; i++) ask(s, i, RESET, 0);
  end(s, 0);
}
static void step(Sheet *s, i32 code) { // a wizard's Back and Next
  i32 r = s->at >= 0 ? ask(s, s->at, code, 0) : 0; if (r == -1) return;
  int to = r ? with_template(s, (u64)(u32)r) : s->at + (code == WIZBACK ? -1 : 1); if (to >= 0) go_to(s, to);
}
static void press(Sheet *s, u32 id) {
  if (id == 1) { if (apply(s, 1)) end(s, 1); }
  else if (id == 2) cancel(s);
  else if (id == APPLY_NOW) apply(s, 0);
  else if (id == BACK) step(s, WIZBACK);
  else if (id == NEXT) step(s, WIZNEXT);
  else if (id == FINISH) { if (!(s->at >= 0 && ask(s, s->at, WIZFINISH, 0))) end(s, 1); }
}

static void add(Sheet *s, Window *d, const char *cls, const u16 *text, u32 style, u32 id, int x, int y, int cx, int cy) {
  u16 *c = dup16(cls), *k = give16_of(c), *t = give16_of(text); free(c);
  Window *w = create_window(4, k, t, style | 0x40000000, x, y, cx, cy, d->handle, id, s->inst, 0, 1);
  if (w) { if (d->font) tell(w, WM_SETFONT, d->font, 0); if (id == TABS) s->tabs = w->handle; }
  mem_free(k); mem_free(t);
}
static void build(Sheet *s, Window *d) { // the controls, in pixels
  Box c = client(d); int bx = d->base_x, by = d->base_y, high = 14 * by / 8, wide = 50 * bx / 4, gap = 4 * bx / 4, y = c.b - high - 4 * by / 8, x = c.r - 4 * bx / 4 - wide, wizard = (s->flags & PSH_WIZARDS) != 0;
  if (!wizard) {
    add(s, d, "SysTabControl32", u"", 0x14010000, TABS, 4 * bx / 4, 4 * by / 8, c.r - 8 * bx / 4, y - 8 * by / 8);
    Window *tabs = window(s->tabs);
    for (int i = 0; tabs && i < s->n; i++) {
      u8 *item_ = need(mem_alloc(64, 1)); static const char k[] = "iiipiip"; const u8 *p = s->page[i].psp; u16 *title;
      if (get(p, PAGE_, 1) & PSP_USETITLE) title = text_in(get(p, PAGE_, 5), get(p, PAGE_, 2), s->page[i].wide);
      else { u32 size; const u8 *t = page_template(&s->page[i], &size); int cx, cy; title = give16_of(t ? template_facts(t, &cx, &cy) : (const u16[]){0}); }
      set(item_, k, 0, 1); set(item_, k, 3, (u64)title); tell(tabs, 0x133E, (u64)i, (u64)item_); mem_free(title); mem_free(item_);
    }
    if (!(s->flags & PSH_NO_APPLY)) { add(s, d, "Button", u"&Apply", 0x18010000, APPLY_NOW, x, y, wide, high); x -= wide + gap; }
    add(s, d, "Button", u"Cancel", 0x10010000, 2, x, y, wide, high); x -= wide + gap;
    add(s, d, "Button", u"OK", 0x10010001, 1, x, y, wide, high);
  } else {
    add(s, d, "Button", u"Cancel", 0x10010000, 2, x, y, wide, high); x -= wide + 2 * gap;
    add(s, d, "Button", u"&Finish", 0x00010000, FINISH, x, y, wide, high);
    add(s, d, "Button", u"&Next >", 0x10010001, NEXT, x, y, wide, high); x -= wide;
    add(s, d, "Button", u"< &Back", 0x10010000, BACK, x, y, wide, high);
  }
}

static u64 WIN sheet_proc_(H h, u32 msg, u64 wp, u64 lp) {
  Window *d = window((u64)h); if (!d) return 0;
  if (msg == WM_INITDIALOG && starting) {
    Sheet *s = starting; starting = NULL; s->window = d->handle;
    pthread_mutex_lock(&sheet_lock); s->next = sheets; sheets = s; pthread_mutex_unlock(&sheet_lock);
    s->px = s->px * d->base_x / 4; s->py = s->py * d->base_y / 8; s->pw = s->pw * d->base_x / 4; s->ph = s->ph * d->base_y / 8;
    build(s, d);
    if (s->flags & PSH_CALLBACK && s->callback) CALL(s->callback, d->handle, 1, 0);
    int first = s->at; s->at = -1; go_to(s, first >= 0 && first < s->n ? first : 0); return 1;
  }
  pthread_mutex_lock(&sheet_lock); Sheet *s = sheets; while (s && s->window != d->handle) s = s->next; pthread_mutex_unlock(&sheet_lock); if (!s) return 0;
  u64 answer = 0;
  switch (msg) {
    case WM_COMMAND: if (!(wp >> 16 & 0xFFFF)) press(s, (u32)wp & 0xFFFF); return 1;
    case WM_CLOSE: cancel(s); return 1;
    case 0x4E: { // WM_NOTIFY: the tab control says another tab was chosen
      u32 code; memcpy(&code, (const u8 *)lp + 2 * PSIZE, 4); Window *tabs = window(s->tabs);
      if ((i32)code == -551 && tabs) { int to = (int)tell(tabs, 0x130B, 0, 0); if (to != s->at && !go_to(s, to)) tell(tabs, 0x130C, (u64)s->at, 0); return 1; }
      return 0;
    }
    case 0x465: { int to = (int)wp; if (lp) for (int i = 0; i < s->n; i++) if (s->page[i].psp == ((Given *)lp)->psp) to = i; answer = (u64)go_to(s, to); break; } // PSM_SETCURSEL
    case 0x472: answer = (u64)go_to(s, with_template(s, lp)); break; // PSM_SETCURSELID
    case 0x468: enable(s, APPLY_NOW, 1); break;  // PSM_CHANGED
    case 0x46D: enable(s, APPLY_NOW, 0); break;
    case 0x46E: answer = (u64)apply(s, 0); break;
    case 0x46B: text_of_item(s, 1, u"Close"); enable(s, 2, 0); break; // PSM_CANCELTOCLOSE
    case 0x46F: case 0x478: { u16 *t = text_in(lp, s->inst, msg == 0x478); tell(d, 0x0C, 0, (u64)t); mem_free(t); break; } // PSM_SETTITLE
    case 0x470: // PSM_SETWIZBUTTONS
      enable(s, BACK, (lp & 1) != 0); visible_button(s, NEXT, !(lp & 0xC)); visible_button(s, FINISH, (lp & 0xC) != 0); enable(s, FINISH, (lp & 4) != 0); enable(s, NEXT, (lp & 2) != 0); break;
    case 0x473: case 0x479: { u16 *t = text_in(lp, s->inst, msg == 0x479); text_of_item(s, FINISH, t); mem_free(t); visible_button(s, NEXT, 0); visible_button(s, FINISH, 1); enable(s, FINISH, 1); break; } // PSM_SETFINISHTEXT
    case 0x471: { static const u16 ids[] = {BACK, NEXT, FINISH, 1, APPLY_NOW, 2}; if (wp < 6) post(d, WM_COMMAND, ids[wp], 0); break; } // PSM_PRESSBUTTON
    case 0x474: answer = s->tabs; break;
    case 0x476: answer = s->at >= 0 ? s->page[s->at].window : 0; break;
    case 0x475: answer = (u64)is_dialog_message(d, (const u8 *)lp); break;
    case 0x46C: for (int i = 0; i < s->n && !answer; i++) { Window *w = window(s->page[i].window); if (w) { putp(LONG_AT(w, 0), 0, 0); answer = tell(w, 0x46C, wp, lp); } } break; // PSM_QUERYSIBLINGS
    case 0x481: answer = ~0ull; for (int i = 0; i < s->n; i++) if (s->page[i].window == (u32)wp) answer = (u64)i; break; // PSM_HWNDTOINDEX
    case 0x482: answer = wp < (u64)s->n ? s->page[wp].window : 0; break;
    default: return 0;
  }
  putp(LONG_AT(d, 0), 0, answer); return 1;
}

static void drop_sheet(Sheet *s) {
  pthread_mutex_lock(&sheet_lock); for (Sheet **p = &sheets; *p; p = &(*p)->next) if (*p == s) { *p = s->next; break; } pthread_mutex_unlock(&sheet_lock);
  for (int i = 0; i < s->n; i++) free_page(&s->page[i]); free(s->caption); free(s);
}
static i64 sheet(const u8 *head, int wide) {
  if (!head) { last_error = 87; return -1; }
  Sheet *s = need(calloc(1, sizeof *s)); s->flags = (u32)get(head, HEADER, 1); s->inst = get(head, HEADER, 3); s->wide = wide; s->modeless = (s->flags & PSH_MODELESS) != 0;
  s->at = s->flags & 0x40 ? 0 : (int)get(head, HEADER, 7); s->callback = s->flags & PSH_CALLBACK ? get(head, HEADER, 9) : 0;
  u32 n = (u32)get(head, HEADER, 6); const u8 *list = (const u8 *)get(head, HEADER, 8);
  for (u32 i = 0; i < n && s->n < PAGES && list; i++) {
    Page *p = &s->page[s->n];
    if (s->flags & PSH_PAGES_GIVEN) { u32 size; memcpy(&size, list, 4); if (size < 8 || size > 4096) break; p->psp = need(mem_alloc(size < 128 ? 128 : size, 1)); memcpy(p->psp, list, size); p->wide = wide; list += size; }
    else { Given *g = (Given *)getp(list, i); if (!g || g->magic != 0x50414745) continue; p->psp = g->psp; p->wide = g->wide; g->magic = 0; mem_free(g); } // the sheet has the page now
    s->n++;
  }
  int cx = 0, cy = 0; for (int i = 0; i < s->n; i++) { u32 size; const u8 *t = page_template(&s->page[i], &size); int w, h; if (!t) continue; template_facts(t, &w, &h); if (w > cx) cx = w; if (h > cy) cy = h; }
  if (!s->n || !cx) { drop_sheet(s); last_error = 87; return -1; }

  u16 *given = text_in(get(head, HEADER, 5), s->inst, wide), title[200]; size_t t = 0; for (const u16 *c = given; *c && t < 180; c++) title[t++] = *c; mem_free(given);
  if (s->flags & PSH_TITLE) { for (const char *c = " Properties"; *c; c++) title[t++] = (u8)*c; }
  title[t] = 0;
  int wizard = (s->flags & PSH_WIZARDS) != 0, width = wizard ? cx : cx + 14, height = wizard ? cy + 24 : cy + 44;
  u16 *m = need(calloc(400, 2)); u32 style = 0x90C808C0; memcpy(m, &style, 4); m[7] = (u16)width; m[8] = (u16)height; // a popup with a caption, centered, with a font of its own
  size_t k = 11; for (size_t i = 0; i <= t; i++) m[k++] = title[i]; m[k++] = 8; for (const char *c = "MS Shell Dlg"; ; c++) { m[k++] = (u8)*c; if (!*c) break; }

  s->px = wizard ? 0 : 7; s->py = wizard ? 0 : 20; s->pw = cx; s->ph = cy; // where the pages go: dialog units until the dialog has its font
  u64 proc = own_proc("-sheetproc"), parent = get(head, HEADER, 2); starting = s;
  if (s->modeless) {
    Window *d = make_dialog(s->inst, (const u8 *)m, 800, parent, proc, 0, 1, 0, 0); free(m); if (!d) { starting = NULL; drop_sheet(s); return -1; }
    return (i64)d->handle;
  }
  i64 r = run_modal(s->inst, (const u8 *)m, 800, parent, proc, 0, 1); free(m); starting = NULL;
  i64 result = r < 0 ? -1 : s->result; drop_sheet(s); return result;
}
static i64 WIN PropertySheetW_(const void *header) { return sheet(header, 1); }
static i64 WIN PropertySheetA_(const void *header) { return sheet(header, 0); }

static H new_page(const u8 *page, int wide) {
  u32 size; if (!page) return NULL; memcpy(&size, page, 4); if (size < 8 || size > 4096) { last_error = 87; return NULL; }
  Given *g = need(mem_alloc(sizeof *g, 1)); *g = (Given){0x50414745, wide, need(mem_alloc(size < 128 ? 128 : size, 1))}; memcpy(g->psp, page, size); return (H)g;
}
static H WIN CreatePropertySheetPageW_(const void *page) { return new_page(page, 1); }
static H WIN CreatePropertySheetPageA_(const void *page) { return new_page(page, 0); }
static u32 WIN DestroyPropertySheetPage_(H h) {
  Given *g = (Given *)h; if (!g || mem_size(g) < sizeof *g || g->magic != 0x50414745) return fail(6);
  Page p = {g->psp, g->wide, 0}; free_page(&p); g->magic = 0; mem_free(g); return 1;
}

#define F(n) {#n, (void *)n##_, #n "_"}
const Export sheet_exports[] = {F(PropertySheetW), F(PropertySheetA), F(CreatePropertySheetPageW), F(CreatePropertySheetPageA), F(DestroyPropertySheetPage), {"-sheetproc", (void *)sheet_proc_, "sheet_proc_"}, {0}};
