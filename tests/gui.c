// Windows, controls, drawing, dialogs and messages. test.sh presses the buttons: see gui.robot.
#include "check.h"
typedef uz (CB *Proc)(H, u32, uz, uz);
typedef struct { u32 style; Proc proc; int extra, wextra; H inst, icon, cursor, brush; const u16 *menu, *name; } Class;
typedef struct { H h; u32 msg; uz wp, lp; u32 time; int x, y; } Msg; typedef struct { int l, t, r, b; } Box; typedef struct { H dc; int erase; Box box; int a, b; char more[32]; } Paint;
API u16 RegisterClassW(const Class *); API H CreateWindowExW(u32, const u16 *, const u16 *, u32, int, int, int, int, H, H, H, void *); API H CreateWindowExA(u32, const char *, const char *, u32, int, int, int, int, H, H, H, void *);
API uz DefWindowProcW(H, u32, uz, uz); API int GetMessageW(Msg *, H, u32, u32); API int TranslateMessage(const Msg *); API uz DispatchMessageW(const Msg *); API void PostQuitMessage(int); API int PostMessageW(H, u32, uz, uz);
API uz SendMessageW(H, u32, uz, uz); API uz SendMessageA(H, u32, uz, uz); API int ShowWindow(H, int); API int UpdateWindow(H); API int DestroyWindow(H); API int IsWindow(H); API int GetClientRect(H, Box *); API int SetWindowTextW(H, const u16 *); API int GetWindowTextA(H, char *, int); API int GetWindowTextW(H, u16 *, int);
API H BeginPaint(H, Paint *); API int EndPaint(H, const Paint *); API int FillRect(H, const Box *, H); API H CreateSolidBrush(u32); API int DeleteObject(H); API H GetDC(H); API int ReleaseDC(H, H); API u32 GetPixel(H, int, int); API u32 SetTextColor(H, u32); API int TextOutW(H, int, int, const u16 *, int);
API uz SetTimer(H, uz, u32, void *); API int KillTimer(H, uz); API H GetFocus(void); API H SetFocus(H); API int IsDialogMessageW(H, Msg *); API int EnableWindow(H, int); API int IsWindowEnabled(H); API H GetDlgItem(H, int); API u32 GetDlgItemTextW(H, int, u16 *, int); API int EndDialog(H, uz);
API uz DialogBoxIndirectParamW(H, const void *, H, uz (CB *)(H, u32, uz, uz), uz); API H CreateThread(void *, uz, u32 (CB *)(void *), void *, u32, u32 *); API int SetPropW(H, const u16 *, H); API H GetPropW(H, const u16 *); API H GetModuleHandleW(const u16 *); API H LoadLibraryA(const char *); API void *GetProcAddress(H, const char *); API u16 **CommandLineToArgvW(const u16 *, int *); API int InitializeCriticalSectionAndSpinCount(void *, u32); API int IsValidLocale(u32, u32);
#define CHILD 0x50010000
static H top, button, edit, list, combo, tick, from_thread; static int presses, timers, paints, dialogs, closed; static u16 text[64];

static uz CB dialog(H h, u32 msg, uz wp, uz lp) {
  if (msg == 0x110) { CHECK(lp == 77); CHECK(!IsWindowEnabled(top)); CHECK(SendMessageW(GetDlgItem(h, 5), 0xE, 0, 0) == 5); return 1; }
  if (msg == 0x111 && (u16)wp == 1) { GetDlgItemTextW(h, 5, text, 64); CHECK(wsame(text, L"hello")); EndDialog(h, 42); return 1; }
  return 0;
}
static const u16 *template(void) { // a dialog with a text field and an OK button
  static u16 t[200]; int n = 0;
#define W(v) t[n++] = (u16)(v)
#define D(v) W(v), W((u32)(v) >> 16)
#define TEXT(s) for (const u16 *c = s;; c++) { W(*c); if (!*c) break; }
  D(0x90C80080); D(0); W(2); W(10); W(10); W(120); W(60); W(0); W(0); TEXT(L"Little dialog");
  if (n & 1) W(0); D(0x50810080); D(0); W(5); W(5); W(100); W(12); W(5); W(0xFFFF); W(0x81); TEXT(L"hello"); W(0);
  if (n & 1) W(0); D(0x50010001); D(0); W(5); W(30); W(50); W(14); W(1); W(0xFFFF); W(0x80); TEXT(L"Fine"); W(0);
  return t;
}
static u32 CB other_thread(void *p) { CHECK(SendMessageW(top, 0x8001, 5, 6) == 11); PostMessageW(top, 0x8002, 1, 2); return 0; }
static uz CB proc(H h, u32 msg, uz wp, uz lp) {
  switch (msg) {
    case 0xF: { Paint p; H dc = BeginPaint(h, &p), red = CreateSolidBrush(0x0000FF); Box b = {300, 10, 340, 50}; FillRect(dc, &b, red); DeleteObject(red); SetTextColor(dc, 0xFF0000); TextOutW(dc, 300, 60, L"MMMM", 4); EndPaint(h, &p); paints++; return 0; }
    case 0x111: if ((H)lp == button) presses++; if ((u16)wp == 102 && !dialogs) { dialogs++; CHECK(DialogBoxIndirectParamW(GetModuleHandleW(0), template(), h, dialog, 77) == 42); CHECK(IsWindowEnabled(top)); dialogs++; } return 0;
    case 0x113: CHECK(wp == 9); if (++timers == 3) KillTimer(h, 9); return 0;
    case 0x8001: return wp + lp; case 0x8002: from_thread = (H)(wp + lp); return 0;
    case 0x10: closed++; DestroyWindow(h); return 0; case 2: PostQuitMessage(33); return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

void start(void) {
  static Class c; c.proc = proc; c.name = L"TestWindow"; c.brush = (H)16; c.inst = GetModuleHandleW(0); CHECK(RegisterClassW(&c)); char a[64];
  top = CreateWindowExW(0, L"TestWindow", L"Test window", 0xCF0000, 100, 100, 400, 300, 0, 0, c.inst, 0); CHECK(top); H o;
  button = CreateWindowExW(0, L"BUTTON", L"Press me", CHILD, 10, 10, 100, 24, top, (H)101, c.inst, 0); o = CreateWindowExA(0, "Button", "Open dialog", CHILD, 120, 10, 100, 24, top, (H)102, c.inst, 0); CHECK(o);
  edit = CreateWindowExW(0x200, L"EDIT", L"", CHILD | 0x80, 10, 40, 200, 22, top, (H)103, c.inst, 0); list = CreateWindowExW(0, L"LISTBOX", 0, CHILD | 0x800003, 10, 70, 100, 80, top, (H)104, c.inst, 0);
  combo = CreateWindowExW(0, L"COMBOBOX", 0, CHILD | 0x200003, 120, 70, 100, 120, top, (H)105, c.inst, 0); tick = CreateWindowExW(0, L"BUTTON", L"Tick", CHILD | 3, 120, 110, 100, 20, top, (H)106, c.inst, 0); CHECK(edit && list && combo && tick);
  // controls by message
  CHECK(SendMessageW(list, 0x180, 0, (uz)L"pear") == 0); CHECK(SendMessageA(list, 0x180, 0, (uz)"apple") == 0); CHECK(SendMessageW(list, 0x18B, 0, 0) == 2); CHECK(SendMessageW(list, 0x189, 1, (uz)text) == 4 && wsame(text, L"pear")); CHECK(SendMessageA(list, 0x189, 0, (uz)a) == 5 && same(a, "apple"));
  for (int i = 0; i < 3; i++) { u16 t[2] = {'a' + i, 0}; CHECK(SendMessageW(combo, 0x143, 0, (uz)t) == (uz)i); } SendMessageW(combo, 0x14E, 1, 0); CHECK(GetWindowTextA(combo, a, 64) == 1 && same(a, "b"));
  SetWindowTextW(edit, L"one three"); SendMessageW(edit, 0xB1, 4, 4); SendMessageA(edit, 0xC2, 0, (uz)"two "); CHECK(GetWindowTextA(edit, a, 64) == 13 && same(a, "one two three")); SetWindowTextW(edit, L""); CHECK(GetWindowTextA(top, a, 64) == 11 && same(a, "Test window"));
  CHECK(SendMessageW(tick, 0xF0, 0, 0) == 0); SendMessageW(tick, 0xF5, 0, 0); CHECK(SendMessageW(tick, 0xF0, 0, 0) == 1); SetPropW(top, L"mine", (H)1234); CHECK(GetPropW(top, L"mine") == (H)1234); Box b; GetClientRect(top, &b); CHECK(b.l == 0 && b.r > 370 && b.r < 400 && b.b > 250);
  int n = 0; u16 **v = CommandLineToArgvW(L"a.exe \"b c\" d\\\"e", &n); CHECK(n == 3 && wsame(v[0], L"a.exe") && wsame(v[1], L"b c") && wsame(v[2], L"d\"e")); void (CB *init)(void) = GetProcAddress(LoadLibraryA("comctl32.dll"), (char *)17); CHECK(init); if (init) init();
  static char section[64]; for (int i = 0; i < 3; i++) CHECK(InitializeCriticalSectionAndSpinCount(section, 1) && IsValidLocale(1033, 1)); // each must take exactly its own arguments off the stack
  // drawing
  ShowWindow(top, 1); UpdateWindow(top); CHECK(paints == 1); H dc = GetDC(top); CHECK(GetPixel(dc, 320, 30) == 0xFF); CHECK(GetPixel(dc, 299, 30) == 0xF0F0F0); int blue = 0; for (int y = 60; y < 75; y++) for (int x = 300; x < 330; x++) { u32 c = GetPixel(dc, x, y); blue += (c >> 16) > (c & 0xFF) + 80; } CHECK(blue > 20); ReleaseDC(top, dc);
  SetFocus(edit); CHECK(GetFocus() == edit); SetTimer(top, 9, 20, 0); CloseHandle(CreateThread(0, 0, other_thread, 0, 0, 0));
  SetWindowTextW(top, L"Ready"); static Msg m; while (GetMessageW(&m, 0, 0, 0) > 0) if (!IsDialogMessageW(top, &m)) { TranslateMessage(&m); DispatchMessageW(&m); if (m.msg == 0x112) print("menu\n"); if (IsWindow(edit)) GetWindowTextW(edit, text, 64); }
  CHECK(m.wp == 33); CHECK(closed == 1); CHECK(presses == 1); CHECK(dialogs == 2); CHECK(timers == 3); CHECK(from_thread == (H)3); CHECK(!IsWindow(top)); done("gui");
}
