// Tabs, toolbars, their holder, status bars, menus, keyboard shortcuts, scroll bars and procedures put on top of others. test.sh presses them: see bars.robot.
#include "check.h"
typedef uz (CB *Proc)(H, u32, uz, uz); typedef uz (CB *Sub)(H, u32, uz, uz, uz, uz);
typedef struct { u32 style; Proc proc; int extra, wextra; H inst, icon, cursor, brush; const u16 *menu, *name; } Class;
typedef struct { H h; u32 msg; uz wp, lp; u32 time; int x, y; } Msg; typedef struct { int l, t, r, b; } Box; typedef struct { H from; uz id; int code; } Note;
typedef struct { u32 what, state, mask; const u16 *text; int cap, image; uz data; } TabItem; typedef struct { int image, id; unsigned char state, style; uz data; const u16 *text; } Button;
typedef struct { u32 size, what, style, front, back; u16 *text; u32 cap; int image; H child; u32 least_x, least_y, wide; H picture; u32 id, high, most, step, ideal; uz data; u32 head; } Band;
typedef struct { u32 size, what; int lo, hi; u32 page; int at, drag; } Scroll; typedef struct { unsigned char how; u16 key, id; } Shortcut;
API u16 RegisterClassW(const Class *); API H CreateWindowExW(u32, const u16 *, const u16 *, u32, int, int, int, int, H, H, H, void *); API uz DefWindowProcW(H, u32, uz, uz); API int GetMessageW(Msg *, H, u32, u32); API int TranslateMessage(const Msg *); API uz DispatchMessageW(const Msg *);
API void PostQuitMessage(int); API uz SendMessageW(H, u32, uz, uz); API int ShowWindow(H, int); API int UpdateWindow(H); API int DestroyWindow(H); API int GetClientRect(H, Box *); API int GetWindowRect(H, Box *); API int SetWindowTextW(H, const u16 *); API H SetFocus(H);
API int SetWindowSubclass(H, Sub, uz, uz); API int RemoveWindowSubclass(H, Sub, uz); API uz DefSubclassProc(H, u32, uz, uz); API int SetScrollInfo(H, int, const Scroll *, int); API int GetScrollInfo(H, int, Scroll *);
API H CreateMenu(void); API H CreatePopupMenu(void); API int AppendMenuW(H, u32, uz, const u16 *); API int SetMenu(H, H); API int GetMenuItemCount(H); API u32 CheckMenuItem(H, u32, u32); API u32 GetMenuState(H, u32, u32); API int GetMenuStringW(H, u32, u16 *, int, u32); API H GetSubMenu(H, int); API int DeleteMenu(H, u32, u32);
API H CreateAcceleratorTableW(const Shortcut *, int); API int TranslateAcceleratorW(H, H, Msg *); API int DestroyAcceleratorTable(H); API H CreateBitmap(int, int, u32, u32, const void *); API int DeleteObject(H);
API int PathCanonicalizeW(u16 *, const u16 *); API int PathMatchSpecW(const u16 *, const u16 *); API int WinVerifyTrust(H, const void *, void *);
API u32 BCryptOpenAlgorithmProvider(H *, const u16 *, const u16 *, u32); API u32 BCryptCreateHash(H, H *, void *, u32, void *, u32, u32); API u32 BCryptHashData(H, const void *, u32, u32); API u32 BCryptFinishHash(H, void *, u32, u32); API u32 BCryptDestroyHash(H);
#define CHILD 0x50000000
API H CreateToolbarEx(H, u32, u32, int, H, uz, const void *, int, int, int, int, int, u32);
API int ImageList_GetImageCount(H);
static H top, tabs, tools, bands, status; static int sizes, order, picked, changed, went, keyed; static u16 text[64];

static uz CB first(H h, u32 msg, uz wp, uz lp, uz id, uz data) { if (msg == 0x8001) { CHECK(id == 1 && data == 100); order = order * 10 + 1; } return DefSubclassProc(h, msg, wp, lp); }
static uz CB second(H h, u32 msg, uz wp, uz lp, uz id, uz data) { if (msg == 0x8001) { CHECK(id == 2 && data == 200); order = order * 10 + 2; } return DefSubclassProc(h, msg, wp, lp) + (msg == 0x8001 ? 1000 : 0); }
static uz CB proc(H h, u32 msg, uz wp, uz lp) {
  switch (msg) {
    case 5: sizes++; if (status) { SendMessageW(status, 5, 0, 0); SendMessageW(bands, 5, 0, 0); } return 0;
    case 0x111: if ((H)lp == tools && (u16)wp == 11) picked++; if (!lp && wp == 21) went++; if (!lp && wp == (0x10000 | 22)) keyed++; return 0;
    case 0x4E: { const Note *n = (const Note *)lp; if (n->from == tabs && n->code == -551) { CHECK(wp == n->id && n->id == 7); changed++; } return 0; }
    case 0x8001: order = order * 10 + 3; return wp + lp;
    case 0x10: DestroyWindow(h); return 0; case 2: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

void start(void) {
  static Class c; c.proc = proc; c.name = L"BarWindow"; c.brush = (H)16; CHECK(RegisterClassW(&c)); Box b, o;
  top = CreateWindowExW(0, L"BarWindow", L"Bars", 0xEF0000, 100, 100, 500, 400, 0, 0, 0, 0); CHECK(top); CHECK(sizes == 0); // the first size comes when it shows
  // procedures on top of others: the newest hears first
  CHECK(SetWindowSubclass(top, first, 1, 100)); CHECK(SetWindowSubclass(top, second, 2, 200)); CHECK(SendMessageW(top, 0x8001, 5, 6) == 1011); CHECK(order == 213);
  order = 0; CHECK(RemoveWindowSubclass(top, second, 2)); CHECK(!RemoveWindowSubclass(top, second, 2)); CHECK(SendMessageW(top, 0x8001, 5, 6) == 11); CHECK(order == 13);
  // scroll bars: the place stops where the last page begins
  Scroll s = {sizeof s, 7, 0, 99, 10, 95, 0}; CHECK(SetScrollInfo(top, 1, &s, 1) == 90); Scroll g = {sizeof g, 0x17, 0, 0, 0, 0, 0}; CHECK(GetScrollInfo(top, 1, &g)); CHECK(g.lo == 0 && g.hi == 99 && g.page == 10 && g.at == 90);
  // the holder with a toolbar in it
  bands = CreateWindowExW(0, L"ReBarWindow32", 0, CHILD, 0, 0, 0, 0, top, (H)5, 0, 0); tools = CreateWindowExW(0, L"ToolbarWindow32", 0, CHILD | 0x4C, 0, 0, 0, 0, bands, (H)6, 0, 0); CHECK(bands && tools);
  SendMessageW(tools, 0x41E, sizeof(Button), 0); static const u32 pixels[256]; H picture = CreateBitmap(16, 16, 1, 32, pixels); struct { H inst; uz id; } add = {0, (uz)picture}; CHECK(SendMessageW(tools, 0x413, 1, (uz)&add) == 0); CHECK(SendMessageW(tools, 0x413, 1, (uz)&add) == 1); DeleteObject(picture);
  static const Button v[3] = {{0, 11, 4, 0, 5, 0}, {0, 0, 4, 1, 0, 0}, {1, 12, 0, 2, 0, 0}}; CHECK(SendMessageW(tools, 0x444, 3, (uz)v)); CHECK(SendMessageW(tools, 0x418, 0, 0) == 3); CHECK(SendMessageW(tools, 0x419, 12, 0) == 2);
  CHECK(SendMessageW(tools, 0x41D, 0, (uz)&b)); CHECK(SendMessageW(tools, 0x41D, 2, (uz)&o)); CHECK(b.r - b.l >= 16 && o.l >= b.r + 6 && o.t == b.t); CHECK(SendMessageW(tools, 0x409, 11, 0)); CHECK(!SendMessageW(tools, 0x409, 12, 0)); CHECK(SendMessageW(tools, 0x401, 12, 1)); CHECK(SendMessageW(tools, 0x409, 12, 0));
  Button got = {0}; CHECK(SendMessageW(tools, 0x417, 0, (uz)&got)); CHECK(got.id == 11 && got.data == 5 && got.state == 4); CHECK(SendMessageW(tools, 0x402, 12, 1)); CHECK(SendMessageW(tools, 0x40A, 12, 0)); CHECK(!SendMessageW(tools, 0x416, 9, 0));
  Band d = {sizeof d}; d.what = 0x170; d.child = tools; d.least_x = 50; d.least_y = 26; d.wide = 200; d.id = 9; CHECK(SendMessageW(bands, 0x40A, (uz)-1, (uz)&d)); CHECK(SendMessageW(bands, 0x40C, 0, 0) == 1); CHECK(SendMessageW(bands, 0x410, 9, 0) == 0); CHECK((int)SendMessageW(bands, 0x410, 8, 0) == -1); CHECK(SendMessageW(bands, 0x41B, 0, 0) >= 26);
  // with mixed buttons only BTNS_SHOWTEXT ones show their text, and a separator takes the width that is set by its number
  H built = CreateWindowExW(0, L"ToolbarWindow32", 0, CHILD, 0, 0, 200, 30, top, (H)23, 0, 0); uz standard[2] = {(uz)-1, 4}; // the view pictures that Windows has built in
  CHECK(SendMessageW(built, 0x413, 0, (uz)standard) == 0); CHECK(SendMessageW(built, 0x413, 0, (uz)standard) == 12); CHECK(SendMessageW(built, 0x431, 0, 0)); CHECK(ImageList_GetImageCount((H)SendMessageW(built, 0x431, 0, 0)) == 24); DestroyWindow(built);
  H whole = CreateToolbarEx(top, CHILD, 24, 0, (H)-1, 4, 0, 0, 0, 0, 0, 0, sizeof(Button)); CHECK(whole && ImageList_GetImageCount((H)SendMessageW(whole, 0x431, 0, 0)) == 12); DestroyWindow(whole);
  H mixed = CreateWindowExW(0, L"ToolbarWindow32", 0, CHILD | 0x4C, 0, 0, 0, 0, top, (H)8, 0, 0); SendMessageW(mixed, 0x41E, sizeof(Button), 0); SendMessageW(mixed, 0x454, 0, 8);
  static const Button w[3] = {{-2, 21, 4, 0, 0, L"a long tooltip text"}, {-2, 22, 4, 0x40, 0, L"a long label text"}, {0, 23, 4, 1, 0, 0}}; CHECK(SendMessageW(mixed, 0x444, 3, (uz)w));
  CHECK(SendMessageW(mixed, 0x41D, 0, (uz)&b) && SendMessageW(mixed, 0x41D, 1, (uz)&o)); CHECK(b.r - b.l < 40 && o.r - o.l > 60);
  struct { u32 size, what; int id, image; unsigned char state, style; u16 cx; uz data; u16 *text; int cap; } info = {sizeof info, 0x40, 0, 0, 0, 0, 150, 0, 0, 0}; CHECK(SendMessageW(mixed, 0x440, 23, (uz)&info) && SendMessageW(mixed, 0x41D, 2, (uz)&b) && b.r - b.l == 150); DestroyWindow(mixed);
  // tabs
  tabs = CreateWindowExW(0, L"SysTabControl32", 0, CHILD | 0x400, 0, 60, 400, 100, top, (H)7, 0, 0); CHECK(tabs); CHECK((int)SendMessageW(tabs, 0x130B, 0, 0) == -1); SendMessageW(tabs, 0x1329, 0, 80 | 20 << 16);
  static const u16 *names[] = {L"one", L"two", L"three"}; for (int i = 0; i < 3; i++) { TabItem t = {9, 0, 0, names[i], 0, 0, 40 + i}; CHECK(SendMessageW(tabs, 0x133E, i, (uz)&t) == (uz)i); } CHECK(SendMessageW(tabs, 0x1304, 0, 0) == 3); CHECK(SendMessageW(tabs, 0x130B, 0, 0) == 0);
  TabItem t = {9, 0, 0, text, 64, 0, 0}; CHECK(SendMessageW(tabs, 0x133C, 2, (uz)&t)); CHECK(wsame(text, L"three") && t.data == 42); CHECK(SendMessageW(tabs, 0x130A, 1, (uz)&b)); CHECK(b.r - b.l == 80); struct { int x, y; u32 how; } at = {b.l + 5, b.t + 5, 0}; CHECK(SendMessageW(tabs, 0x130D, 0, (uz)&at) == 1); at.y = 90; CHECK((int)SendMessageW(tabs, 0x130D, 0, (uz)&at) == -1);
  Box in = {0, 0, 400, 100}; SendMessageW(tabs, 0x1328, 0, (uz)&in); CHECK(in.l > 0 && in.t >= 22 && in.r < 400 && in.b < 100); CHECK(SendMessageW(tabs, 0x1308, 0, 0)); CHECK(SendMessageW(tabs, 0x1304, 0, 0) == 2); CHECK((int)SendMessageW(tabs, 0x130B, 0, 0) == -1); SendMessageW(tabs, 0x130C, 0, 0);
  // the status bar stays at the bottom
  status = CreateWindowExW(0, L"msctls_statusbar32", L"start", CHILD, 0, 0, 0, 0, top, (H)8, 0, 0); CHECK(status); static const int ends[] = {100, 200, -1}; CHECK(SendMessageW(status, 0x404, 3, (uz)ends)); CHECK(SendMessageW(status, 0x40B, 1, (uz)L"middle")); CHECK((u16)SendMessageW(status, 0x40D, 1, (uz)text) == 6 && wsame(text, L"middle")); CHECK((u16)SendMessageW(status, 0x40D, 0, (uz)text) == 5 && wsame(text, L"start"));
  CHECK(!SendMessageW(status, 0x40B, 7, (uz)L"no such part")); CHECK(SendMessageW(status, 0x40A, 1, (uz)&b)); CHECK(b.l == 100 && b.r <= 200);
  // menus
  H bar = CreateMenu(), file = CreatePopupMenu(); CHECK(bar && file); CHECK(AppendMenuW(file, 0, 21, L"&Go\tCtrl+O")); CHECK(AppendMenuW(file, 0x800, 0, 0)); CHECK(AppendMenuW(file, 1, 23, L"Gray")); CHECK(AppendMenuW(bar, 0x10, (uz)file, L"&File")); CHECK(SetMenu(top, bar)); CHECK(GetMenuItemCount(file) == 3); CHECK(GetSubMenu(bar, 0) == file);
  CHECK(CheckMenuItem(bar, 21, 8) == 0); CHECK(GetMenuState(bar, 21, 0) == 8); CHECK(GetMenuState(bar, 23, 0) == 1); CHECK(GetMenuState(bar, 99, 0) == 0xFFFFFFFF); CHECK(GetMenuStringW(bar, 21, text, 64, 0) == 10 && wsame(text, L"&Go\tCtrl+O")); CHECK(DeleteMenu(file, 1, 0x400)); CHECK(GetMenuItemCount(file) == 2);
  // paths. A signature that nobody checked must never count as good
  CHECK(PathCanonicalizeW(text, L"C:\\a\\.\\b\\..\\c.txt") && wsame(text, L"C:\\a\\c.txt")); CHECK(PathCanonicalizeW(text, L"C:\\..\\..\\x") && wsame(text, L"C:\\x")); CHECK(PathMatchSpecW(L"C:\\a.TXT", L"*.c;*.txt")); CHECK(!PathMatchSpecW(L"a.txt", L"*.c")); CHECK(WinVerifyTrust(0, 0, 0) != 0);
  H kind, sum; static unsigned char out[32]; CHECK(BCryptOpenAlgorithmProvider(&kind, L"SHA256", 0, 0) == 0); CHECK(BCryptCreateHash(kind, &sum, 0, 0, 0, 0, 0) == 0); CHECK(BCryptHashData(sum, "abc", 3, 0) == 0); CHECK(BCryptFinishHash(sum, out, 31, 0) != 0); CHECK(BCryptFinishHash(sum, out, 32, 0) == 0); CHECK(out[0] == 0xBA && out[1] == 0x78 && out[31] == 0xAD); BCryptDestroyHash(sum);
  ShowWindow(top, 1); UpdateWindow(top); CHECK(sizes == 1); Box all, low; GetClientRect(top, &all); GetWindowRect(status, &low); GetWindowRect(top, &o); CHECK(low.r - low.l == all.r); CHECK(low.b <= o.b && low.b >= o.b - 12); GetWindowRect(bands, &low); CHECK(low.r - low.l == all.r);
  static const Shortcut keys[] = {{9, 'G', 22}}; H table = CreateAcceleratorTableW(keys, 1); CHECK(table); SetFocus(top);
  SetWindowTextW(top, L"Ready"); Msg m; while (GetMessageW(&m, 0, 0, 0) > 0) if (!TranslateAcceleratorW(top, table, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
  CHECK(DestroyAcceleratorTable(table)); CHECK(picked == 1); CHECK(changed == 1); CHECK(went == 1); CHECK(keyed == 1); CHECK(sizes == 2); done("bars");
}
