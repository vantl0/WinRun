// Shared by the parts that show windows: window.c (windows, messages, dialogs), controls.c (buttons, lists...), draw.c (GDI) and mac.m (the Mac side).
#pragma once
#include "engine.h"
#include <ApplicationServices/ApplicationServices.h>

typedef struct { i32 l, t, r, b; } Box; // RECT
typedef struct { i32 x, y; } Spot;      // POINT
typedef struct { int w, h; u32 *px; CGContextRef cg; int own; } Surface; // pixels from the top, blue in the lowest byte

// Structures have other places for their fields in 32-bit programs. A text describes them: p pointer, i 4 bytes, w 2 bytes, b 1 byte.
static inline u32 place_of(const char *kinds, int i) { u32 at = 0; for (int k = 0;; k++) { u32 n = kinds[k] == 'p' ? is32 ? 4 : 8 : kinds[k] == 'i' ? 4 : kinds[k] == 'w' ? 2 : 1; at = (at + n - 1) & ~(n - 1); if (k == i) return at; at += n; } }
static inline u64 get(const void *p, const char *kinds, int i) { u64 v = 0; memcpy(&v, (const u8 *)p + place_of(kinds, i), kinds[i] == 'p' ? is32 ? 4 : 8 : kinds[i] == 'i' ? 4 : kinds[i] == 'w' ? 2 : 1); return v; }
static inline void set(void *p, const char *kinds, int i, u64 v) { memcpy((u8 *)p + place_of(kinds, i), &v, kinds[i] == 'p' ? is32 ? 4 : 8 : kinds[i] == 'i' ? 4 : kinds[i] == 'w' ? 2 : 1); }

enum { WM_CREATE = 1, WM_DESTROY, WM_MOVE, WM_SIZE = 5, WM_ACTIVATE, WM_SETFOCUS, WM_KILLFOCUS, WM_ENABLE = 10, WM_SETREDRAW, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_PAINT, WM_CLOSE, WM_QUERYENDSESSION, WM_QUIT, WM_ERASEBKGND = 0x14, WM_SHOWWINDOW = 0x18, WM_SETCURSOR = 0x20, WM_MOUSEACTIVATE, WM_NEXTDLGCTL = 0x28, WM_DRAWITEM = 0x2B, WM_MEASUREITEM, WM_SETFONT = 0x30, WM_GETFONT, WM_WINDOWPOSCHANGED = 0x47, WM_NOTIFY = 0x4E, WM_CONTEXTMENU = 0x7B, WM_GETICON = 0x7F, WM_SETICON,
  WM_NCCREATE = 0x81, WM_NCDESTROY, WM_NCCALCSIZE, WM_NCHITTEST, WM_NCACTIVATE = 0x86, WM_GETDLGCODE, WM_KEYDOWN = 0x100, WM_KEYUP, WM_CHAR, WM_SYSKEYDOWN = 0x104, WM_SYSCHAR = 0x106, WM_INITDIALOG = 0x110, WM_COMMAND, WM_SYSCOMMAND, WM_TIMER, WM_HSCROLL, WM_VSCROLL, WM_CTLCOLOREDIT = 0x133, WM_CTLCOLORLISTBOX, WM_CTLCOLORBTN, WM_CTLCOLORDLG, WM_CTLCOLORSTATIC = 0x138,
  WM_MOUSEMOVE = 0x200, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK, WM_MOUSEWHEEL = 0x20A, WM_PARENTNOTIFY = 0x210, WM_CAPTURECHANGED = 0x215, WM_CUT = 0x300, WM_COPY, WM_PASTE, WM_CLEAR, WM_USER = 0x400,
  EM_REPLACESEL = 0xC2, LB_ADDSTRING = 0x180, LB_INSERTSTRING, LB_GETTEXT = 0x189, LB_SELECTSTRING = 0x18C, LB_FINDSTRING = 0x18F, LB_FINDSTRINGEXACT = 0x1A2, CB_ADDSTRING = 0x143, CB_GETLBTEXT = 0x148, CB_INSERTSTRING = 0x14A, CB_FINDSTRING = 0x14C, CB_SELECTSTRING, CB_FINDSTRINGEXACT = 0x158 };
#define VISIBLE 0x10000000u
#define MINIMIZED 0x20000000u
#define DISABLED 0x08000000u
typedef struct Window Window; typedef struct Queue Queue; typedef u64 WIN (*Proc)(H, u32, u64, u64);

typedef struct WinClass { struct WinClass *next; u16 *name; u64 proc, instance, icon, cursor, brush, menu; u32 style, atom; int extra, wide; int (*pass_mouse)(Window *); } WinClass; // pass_mouse: whether the mouse goes to what lies behind
typedef struct Prop { struct Prop *next; u16 *name; u64 v; } Prop;
struct Window {
  u32 handle; struct Window *parent, *owner, *child, *next; WinClass *cls; u64 proc, id, user, instance, icon; u32 style, ex; u16 *text; Box r; // r: in the parent's client area, or on the screen
  Queue *q; Surface *s; void *mac; Box dirty; int is_dirty, erase, border, wide, dead, changed, no_redraw, message_only, dialog, ended; u64 result; u8 *extra; Prop *props; void *data; u32 font, menu, picture, focus_child; int base_x, base_y, user_drag; struct Sub *subs; u64 under; struct Scroll *scroll; int under_wide, hold, grab, track, size_later, clear, dark; Spot told; /* dark: the program chose dark colors for it (top windows). told: the size that it last heard of. clear: how much one sees through it, up to 255 */ // dialog, ended, result, focus_child, base: dialogs only. user_drag: the mouse is held down, 1 in the text or list, 2 in the scroll bar. subs, under: subclassing. scroll, hold, grab: scroll bars, and the one that the mouse holds. track: it wants to hear that the mouse left. size_later: a normal window hears its first size when it shows
};

// window.c
extern pthread_mutex_t ui; // guards windows, queues and drawing. Never held while program code runs, or while we wait for the Mac side
#define LOCK() pthread_mutex_lock(&ui)
#define UNLOCK() pthread_mutex_unlock(&ui)
u32 WIN GetPixel_(H dc, i32 x, i32 y); int is_dark(Window *w); void go_dark(Window *w, int on); void raise_owned(Window *w); extern Window *const desktop; extern const char MSG[]; extern int ui_keys[256]; Window *window(u64 handle); Window *top_of(Window *w); int is_child(Window *of, Window *w); Window **siblings(Window *w); int visible(Window *w); Queue *mine(void); u32 queue_thread(Queue *q);
Box edges(u32 style, u32 ex, int top); Box client(Window *w); Spot origin(Window *w); Spot on_screen(Window *w); Box screen_box(Window *w); // origin: of the client area in the surface of the top window
u64 tell(Window *w, u32 msg, u64 wp, u64 lp); u64 send_to(u32 handle, u32 msg, u64 wp, u64 lp); void post(Window *w, u32 msg, u64 wp, u64 lp); u64 call_proc(Window *w, u64 proc, u32 msg, u64 wp, u64 lp, int from, int to); u64 own_proc(const char *name);
void invalidate(Window *w, const Box *b, int erase); Surface *surface_of(Window *w); int see_through(Window *w); u32 *with_layers(Window *top); void flush_windows(void); void fit_surface(Window *w); void set_text(Window *w, const u16 *s); u64 notify_parent(Window *w, u32 code); // notify_parent: WM_COMMAND
Window *create_window(u32 ex, const u16 *cls, const u16 *text, u32 style, int x, int y, int cx, int cy, u64 parent, u64 menu, u64 instance, u64 param, int wide); void destroy(Window *w); void show(Window *w, int on); void activate(Window *w); void minimize(Window *w, int on);
void set_position(Window *w, u64 after, int x, int y, int cx, int cy, u32 fl); void move_window(Window *w, int x, int y, int cx, int cy); WinClass *builtin_class(const char *name, const char *proc, u32 style, int extra);
u64 WIN DefWindowProcW_(H h, u32 msg, u64 wp, u64 lp); H WIN BeginPaint_(H h, void *ps); u32 WIN EndPaint_(H h, const void *ps); H WIN GetDC_(H h); u32 WIN ReleaseDC_(H h, H dc); u32 WIN GetMessageW_(void *p, H h, u32 lo, u32 hi); u32 WIN TranslateMessage_(const void *p); u64 WIN DispatchMessageW_(const void *p); void WIN PostQuitMessage_(u32 code);
void flip_caret(Window *top); void note_caret(Window *w, int x, int y, int high); void set_parent(Window *w, Window *p); H WIN SetFocus_(H h); H WIN GetFocus_(void); H WIN SetCapture_(H h); u32 WIN ReleaseCapture_(void); u64 WIN SetTimer_(H h, u64 id, u32 ms, void *fn); u32 WIN KillTimer_(H h, u64 id); Window *window_at(Window *in, int x, int y); H WIN WindowFromPoint_(i64 p);

// dialog.c
const u8 *resource(Module *m, u64 type, u64 name, u32 *size); Module *module_of(u64 instance); u16 *resource_text(u64 instance, u32 id); H WIN SetCursor_(H c); Window *control(Window *w, u32 id); int is_dialog_message(Window *d, const u8 *msg); u64 WIN DefDlgProcW_(H h, u32 msg, u64 wp, u64 lp); u16 *window_text(Window *w);
#define LONG_AT(w, i) ((w)->extra + (i) * (is32 ? 4 : 8)) // the first bytes of a dialog: the answer to a message, its procedure, a number for the program
Window *make_dialog(u64 inst, const u8 *t, u32 size, u64 parent, u64 proc, u64 param, int wide, int modal, int page); i64 run_modal(u64 inst, const u8 *t, u32 size, u64 parent, u64 proc, u64 param, int wide);
 static inline u16 *dup16_of(const u16 *s) { size_t n = (wlen(s) + 1) * 2; return memcpy(need(malloc(n)), s, n); } static inline u16 *give16_of(const u16 *s) { if (!s) return NULL; size_t n = (wlen(s) + 1) * 2; return memcpy(need(mem_alloc(n, 0)), s, n); }

typedef struct { int deep; u32 flags, id; char *text; } MenuLine; extern int menu_changes; void show_menu_bar(void); H WIN LoadMenuW_(H inst, u64 name); H WIN GetActiveWindow_(void);

// draw.c
u32 sys_color(int i); H new_dc(Window *w, const Box *clip, int whole); u32 fill(H dc, const Box *b, u32 color); void frame(H dc, const Box *b, u32 color); void hline(H dc, int x, int y, int n, u32 color); void vline(H dc, int x, int y, int n, u32 color);
Surface *surface(int w, int h); void surface_free(Surface *s); int text_width(u32 font, const u16 *s, int n); int font_height(u32 font); int font_average(u32 font);
int draw_text(H dc, const u16 *s, int n, Box *b, u32 flags); void draw_surface(H dc, const Surface *s, int x, int y, int w, int h, int alpha); Surface *picture(u64 handle); Surface *copied_picture(u32 kind, void *p); void text_at(H dc, int x, int y, const u16 *s, int n);
Surface *dc_open(H dc); void dc_close(Surface *s); int dc_logfont(H dc, void *out); H gdi_bitmap(Surface *s); H surface_dc(const Surface *of); void surface_dc_free(H dc); H rect_region(Box b); // for gdiplus.c, as are the three below
Surface *dib(const u8 *info, const void *bits, i32 rows); int has_face(const char *face); CTFontRef named_font(const char *face, double size, int bold, int italic);
u64 load_picture(Module *m, u64 name, int icon, int w, int h, const char *file, int own_size); u32 default_font(void); int brush_color(u64 brush, u32 *color);
u32 WIN SetTextColor_(H dc, u32 c); u32 WIN SetBkColor_(H dc, u32 c); u32 WIN SetBkMode_(H dc, u32 m); u64 WIN SelectObject_(H dc, H o); H WIN CreateCompatibleDC_(H like); H WIN GetSysColorBrush_(i32 i); u32 WIN DeleteDC_(H dc); u32 WIN DeleteObject_(H o); H WIN GetStockObject_(i32 i); u32 WIN GetTextColor_(H dc); u32 WIN GetBkColor_(H dc);
void draw_check(H dc, int x, int y, int round, int on, int gray); void draw_arrow(H dc, int x, int y, u32 color); void focus_box(H dc, const Box *b); int images_size(u64 list, int *cx, int *cy); int images_from(u32 *list, u64 bitmap, int cx, int cy); void draw_image(u64 list, int i, H dc, int x, int y, int gray); void region_box(H rgn, Box b); H paper_dc(void);

// controls.c
void controls_init(void); void owner_draws(Window *w, u32 kind, u32 item, u32 state, H dc, const Box *b, u64 data);

// bars.c
void bars_init(void); void scroll_draw(Window *w); int scroll_mouse(Window *w, u32 msg, int x, int y); i32 WIN SetScrollInfo_(H h, i32 v, const i32 *p, u32 paint); int scroll_track(Window *w, int v); int hint_of(Window *w, int x, int y, u64 *id, Box *b); // scroll_track: where the person holds the bar. hint_of: whether a toolbar or a tab wants a hint there

// tree.c, listview.c
void trees_init(void); void listview_init(void); u64 tell_parent(Window *w, i32 code, const void *more, u32 bytes); void hint_mouse(Window *w, u32 msg, int x, int y);

// mac.m
enum { MAC_TITLE = 1, MAC_CLOSE = 2, MAC_SIZE = 4, MAC_MINI = 8, MAC_TOP = 16, MAC_QUIET = 32 }; // quiet: showing it does not make it active
extern int robot; // tests: nothing shows on the screen, and a script moves the mouse
void mac_run(void); // the first thread waits here, and handles windows once a program makes one
void *mac_window(u32 handle, const char *title, Box client, int flags); void mac_show(void *w, int on, int front); void mac_title(void *w, const char *t); void mac_alpha(void *w, int a); void mac_place(void *w, Box client); void mac_close(void *w); void mac_picture(void *w, const u32 *px, int cx, int cy); void mac_closable(void *w, int on);
int mac_symbol(const char *name, int size, u32 *px); void mac_file_icon(const char *ext, int size, u32 *px); int file_picture(const char *ext, u64 *small, u64 *large); u64 picture_icon(u64 list, int i); int system_pictures(u32 *list, int set, int size); // the toolbar pictures that Windows has built in
Box mac_screen(int usable); Spot mac_mouse(void); void mac_cursor(int kind); char *mac_clipboard(void); void mac_set_clipboard(const char *t); void mac_add_text(const char *t); void mac_add_picture(const u32 *px, int cx, int cy); int mac_menu(MenuLine *v, int n); void mac_menu_bar(u32 handle, MenuLine *v, int n); /* both free the lines */ void mac_beep(void); int mac_ask(const char *body, const char *title, char *const *buttons, int n); int mac_clip_count(void); /* changes with every copy */ void mac_paper(int *w, int *h); /* in points */ void mac_print(const void *pdf, size_t n, const char *title); int mac_color(u32 *color);
// ...and what it reports. Keys: the Windows key number and the letter it makes.
int ui_tray(int slot, int right); int mac_tray_place(int slot, Box *out); void ui_post(u32 h, u32 msg, u64 wp, u64 lp); void mac_tray(int slot, const u32 *px, int w, int h, const char *tip, int remove);
void mac_dark(void *w, int on); void ui_mouse(u32 handle, u32 msg, int x, int y, int wheel); void ui_key(u32 handle, int down, u32 key, u16 letter); void ui_active(u32 handle, int on); void ui_command(u32 handle, u32 id); void ui_mouse_gone(void); void ui_close(u32 handle); void ui_char(u32 handle, u16 c); int ui_caret(u32 handle, Box *out); void ui_minimize(u32 handle); void ui_restored(u32 handle); void mac_mini(void *w, int on); void ui_moved(u32 handle, Box client); void ui_drop(u32 handle, int x, int y, const char *files); void ui_clipboard(void);
