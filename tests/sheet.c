// Property sheets: tabbed settings windows and wizards. test.sh looks at them and presses their last button: see sheet.robot.
#include "check.h"
typedef uz (CB *Proc)(H, u32, uz, uz);
typedef struct { u32 size, flags; H inst; const void *tpl; H icon; const u16 *title; Proc proc; uz param; void *callback; u32 *count; } Page;
typedef struct { u32 size, flags; H parent, inst, icon; const u16 *caption; u32 n; union { u32 first; const u16 *name; } start; const void *pages; void *callback; } Head;
typedef struct { H from; uz id; int code; } Note;
typedef struct { int l, t, r, b; } Box;
#pragma pack(push, 2)
typedef struct { u32 style, ex; u16 count; short x, y, cx, cy; u16 menu, cls, title[4], pad; u32 istyle, iex; short ix, iy, icx, icy; u16 id, kind[2], text, extra; } Template; // one text field
#pragma pack(pop)
API uz SendMessageW(H, u32, uz, uz); API int PostMessageW(H, u32, uz, uz); API H GetParent(H); API H GetDlgItem(H, int); API int SetDlgItemTextW(H, int, const u16 *); API u32 GetDlgItemTextW(H, int, u16 *, int);
API int IsWindowVisible(H); API int IsWindowEnabled(H); API int DestroyWindow(H); API int GetMessageW(void *, H, u32, u32); API int DispatchMessageW(const void *); API uz PropertySheetW(const Head *);
API H CreatePropertySheetPageW(const Page *); API int DestroyPropertySheetPage(H); API void Sleep(u32);
enum { INIT = 0x110, NOTIFY = 0x4E, LATER = 0x8001 };
enum { SETACTIVE = -200, KILLACTIVE = -201, APPLY = -202, RESET = -203, WIZNEXT = -207, WIZFINISH = -208 };

static const Template one = {0x48C00000, 0, 1, 0, 0, 180, 70, 0, 0, L"One", 0, 0x50810000, 0, 5, 5, 80, 12, 100, {0xFFFF, 0x81}, 0, 0};
static const Template two = {0x48C00000, 0, 1, 0, 0, 180, 70, 0, 0, L"Two", 0, 0x50810000, 0, 5, 30, 80, 12, 100, {0xFFFF, 0x81}, 0, 0};
static int how, seen[2], inits, applied, left, reset, nexted, finished; static H shown[2];

static void later(H h) { // on a page, once it is up
  H sheet = GetParent(h);
  if (how == 1 && h == shown[0]) {
    H apply = GetDlgItem(sheet, 0x3021), tabs = (H)SendMessageW(sheet, 0x474, 0, 0); CHECK(apply && tabs && !IsWindowEnabled(apply)); CHECK((H)SendMessageW(sheet, 0x476, 0, 0) == h && IsWindowVisible(h));
    SendMessageW(sheet, 0x468, (uz)h, 0); CHECK(IsWindowEnabled(apply)); SendMessageW(apply, 0xF5, 0, 0); CHECK(applied == 1 && !IsWindowEnabled(apply));
    Box r; CHECK(SendMessageW(tabs, 0x1304, 0, 0) == 2 && SendMessageW(tabs, 0x130A, 1, (uz)&r)); uz at = (uz)((r.l + r.r) / 2 | (r.t + r.b) / 2 << 16); SendMessageW(tabs, 0x201, 1, at); SendMessageW(tabs, 0x202, 0, at);
    CHECK(seen[1] == 1 && left == 2 && !IsWindowVisible(h) && IsWindowVisible(shown[1]) && SendMessageW(tabs, 0x130B, 0, 0) == 1); SetDlgItemTextW(shown[1], 100, L"Look");
  } else if (how == 2 && h == shown[0]) SendMessageW(GetDlgItem(sheet, 0x3024), 0xF5, 0, 0);
  else if (how == 2) { SendMessageW(sheet, 0x470, 0, 1 | 4); CHECK(IsWindowVisible(GetDlgItem(sheet, 0x3025))); SetDlgItemTextW(h, 100, L"Second"); } // Back and Finish
  else if (how == 3) SendMessageW(sheet, 0x471, 5, 0); // PSM_PRESSBUTTON: Cancel
}
static uz CB page(H h, u32 msg, uz wp, uz lp) {
  if (msg == INIT) { const Page *p = (const Page *)lp; shown[p->param] = h; inits++; SetDlgItemTextW(h, 100, p->param ? L"second" : L"first"); return 1; }
  if (msg == LATER) { later(h); return 1; }
  if (msg == NOTIFY) {
    const Note *n = (const Note *)lp; int i = h == shown[1];
    if (n->code == SETACTIVE) { seen[i]++; if (seen[i] == 1) PostMessageW(h, LATER, 0, 0); }
    if (n->code == KILLACTIVE) left++; if (n->code == RESET) reset++; if (n->code == WIZNEXT) nexted++; if (n->code == WIZFINISH) finished++;
    if (n->code == APPLY) { u16 text[16]; applied++; CHECK(GetDlgItemTextW(h, 100, text, 16) && wsame(text, i ? L"Look" : L"first")); }
    return 0;
  }
  return 0;
}
static void clear(int to) { how = to; seen[0] = seen[1] = inits = applied = left = reset = nexted = finished = 0; shown[0] = shown[1] = 0; }

void start(void) {
  Page pages[2] = {{sizeof(Page), 1, 0, &one, 0, 0, page, 0, 0, 0}, {sizeof(Page), 1, 0, &two, 0, 0, page, 1, 0, 0}};
  Head head = {sizeof head, 1 | 8, 0, 0, 0, L"Things", 2, {0}, pages, 0};
  clear(1); CHECK(PropertySheetW(&head) == 1); CHECK(inits == 2 && seen[0] == 2 && applied == 3 && !reset); // Apply once for the first page, then OK tells both

  H made[2] = {CreatePropertySheetPageW(&pages[0]), CreatePropertySheetPageW(&pages[1])}; CHECK(made[0] && made[1]);
  Head wizard = {sizeof wizard, 0x20, 0, 0, 0, L"Wizard", 2, {0}, made, 0};
  clear(2); CHECK(PropertySheetW(&wizard) == 1); CHECK(inits == 2 && nexted == 1 && finished == 1 && !applied);

  clear(3); CHECK(PropertySheetW(&head) == 0); CHECK(inits == 1 && reset == 1 && !applied);

  head.flags |= 0x400; clear(0); H sheet = (H)PropertySheetW(&head); CHECK(sheet && (H)SendMessageW(sheet, 0x476, 0, 0) == shown[0] && IsWindowVisible(sheet));
  SendMessageW(sheet, 0x471, 3, 0); char msg[64]; for (int i = 0; i < 20 && SendMessageW(sheet, 0x476, 0, 0) && GetMessageW(msg, 0, 0, 0); i++) DispatchMessageW(msg);
  CHECK(!SendMessageW(sheet, 0x476, 0, 0) && applied == 1); CHECK(DestroyWindow(sheet));
  H unused = CreatePropertySheetPageW(&pages[0]); CHECK(unused && DestroyPropertySheetPage(unused));
  done("sheet");
}
