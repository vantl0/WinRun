// The windows for opening and saving files, called through their tables of functions, and the slider. test.sh chooses the files: see picker.robot.
#include "check.h"
typedef struct { u32 a; u16 b, c; unsigned char d[8]; } Id; typedef struct Thing { void **f; } Thing;
API int CoInitializeEx(void *, u32); API u32 CoCreateInstance(const Id *, void *, u32, const Id *, void *); API void CoTaskMemFree(void *); API u32 SHCreateItemFromParsingName(const u16 *, void *, const Id *, void *); API u32 GetTickCount(void); API void Sleep(u32);
API H CreateWindowExW(u32, const u16 *, const u16 *, u32, int, int, int, int, H, H, H, void *); API uz SendMessageW(H, u32, uz, uz); API int SetWindowTextW(H, const u16 *); API int DestroyWindow(H); API int GetComboBoxInfo(H, void *);
API H GetDC(H); API int ReleaseDC(H, H); API H CreateCompatibleDC(H); API H CreateBitmap(int, int, u32, u32, const void *); API H SelectObject(H, H); API u32 SetPixel(H, int, int, u32); API u32 GetPixel(H, int, int); API int GdiAlphaBlend(H, int, int, int, int, H, int, int, int, int, u32); API int DeleteDC(H); API int DeleteObject(H);
#define CALL0(t, i) ((u32 (CB *)(void *))(t)->f[i])(t)
#define CALL1(t, i, a) ((u32 (CB *)(void *, uz))(t)->f[i])(t, (uz)(a))
#define CALL2(t, i, a, b) ((u32 (CB *)(void *, uz, uz))(t)->f[i])(t, (uz)(a), (uz)(b))
#define CALL3(t, i, a, b, c) ((u32 (CB *)(void *, uz, uz, uz))(t)->f[i])(t, (uz)(a), (uz)(b), (uz)(c))
static const Id open_box = {0xDC1C5A9C, 0xE88A, 0x4DDE, {0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7}}, save_box = {0xC0B4E2F3, 0xBA21, 0x4773, {0x8D, 0xBA, 0x33, 0x5E, 0xC9, 0x46, 0xEB, 0x8B}}, dialog = {0x42F85136, 0xDB7E, 0x439C, {0x85, 0xF1, 0xE4, 0x07, 0x5D, 0x13, 0x5F, 0xC8}},
  open_only = {0xD57C7288, 0xD4AD, 0x4768, {0xBE, 0x02, 0x9D, 0x96, 0x95, 0x32, 0xD9, 0x60}}, custom = {0xE6FDD21A, 0x163F, 0x4975, {0x9C, 0x8C, 0xA6, 0x9F, 0x1B, 0xA3, 0x70, 0x34}}, item_id = {0x43826D1E, 0xE718, 0x42EE, {0xBC, 0x55, 0xA1, 0xE2, 0x61, 0xC3, 0x7B, 0xFE}};
static int refs, accepted, refuse;
static u32 CB query(void *t, const Id *id, void **out) { *out = 0; return 0x80004002; } static u32 CB add(void *t) { return ++refs; } static u32 CB release(void *t) { return --refs; } static u32 CB file_ok(void *t, Thing *box) { accepted++; return refuse-- > 0; }
static void *events_table[] = {query, add, release, file_ok}; static Thing events = {events_table};
static int ends(const u16 *s, const u16 *end) { int n = 0, k = 0; while (s[n]) n++; while (end[k]) k++; return n > k && wsame(s + n - k, end); }
static int named(Thing *item, const u16 *end) { u16 *s = 0; int good = CALL2(item, 5, 0x80058000, &s) == 0 && s && s[1] == ':' && ends(s, end); if (!good && s) { char b[2] = {0}; for (u16 *c = s; *c; c++) { *b = (char)*c; print(b); } print("\n"); } CoTaskMemFree(s); return good; }

static Thing *extras(Thing *box) { Thing *c = 0; CHECK(CALL2(box, 0, &custom, &c) == 0 && c); return c; }
static void controls(Thing *box) { // IFileDialogCustomize: a check box, a list, radio buttons under a name, and a text field
  Thing *c = extras(box); CHECK(CALL3(c, 8, 1, L"Keep a &copy", 1) == 0); CHECK(CALL1(c, 6, 2) == 0 && CALL3(c, 19, 2, 10, L"Unicode") == 0 && CALL3(c, 19, 2, 11, L"ANSI") == 0 && CALL3(c, 19, 2, 11, L"again") != 0 && CALL2(c, 25, 2, 10) == 0);
  CHECK(CALL2(c, 26, 100, L"Line ends") == 0 && CALL1(c, 7, 3) == 0 && CALL3(c, 19, 3, 20, L"Windows") == 0 && CALL3(c, 19, 3, 21, L"Unix") == 0 && CALL0(c, 27) == 0 && CALL2(c, 25, 3, 20) == 0); CHECK(CALL2(c, 9, 4, L"note") == 0);
  CHECK(CALL1(c, 3, 50) == 0 && CALL3(c, 19, 50, 1, L"Open") == 0 && CALL3(c, 19, 50, 2, L"Open a copy") == 0 && CALL3(c, 29, 50, 1, L"Open it") == 0 && CALL2(c, 25, 50, 2) == 0); CHECK(CALL2(c, 4, 51, L"More") == 0 && CALL2(c, 5, 52, L"Help") == 0 && CALL2(c, 12, 52, L"Help me") == 0 && CALL2(c, 12, 999, L"nobody") == 0); // what does not show is kept all the same
  u32 v = 9; CHECK(CALL2(c, 24, 50, &v) == 0 && v == 2); CHECK(CALL2(c, 17, 1, &v) == 0 && v == 1); CHECK(CALL2(c, 24, 2, &v) == 0 && v == 10); CHECK(CALL2(c, 17, 99, &v) != 0); CALL0(c, 2);
}
static void chosen_controls(Thing *box) { // what the person, here the robot, left them at
  Thing *c = extras(box); u32 v = 9; CHECK(CALL2(c, 17, 1, &v) == 0 && v == 0); CHECK(CALL2(c, 24, 2, &v) == 0 && v == 11); CHECK(CALL2(c, 24, 3, &v) == 0 && v == 21); u16 *s = 0; CHECK(CALL2(c, 15, 4, &s) == 0 && s && wsame(s, L"changed")); CoTaskMemFree(s); CALL0(c, 2);
}
void start(void) {
  Thing *box = 0, *more = 0, *item = 0, *up = 0; u32 v = 0, n; u16 *s; CoInitializeEx(0, 2);
  CHECK(CoCreateInstance(&dialog, 0, 1, &dialog, &box) == 0x80040154 && !box); CHECK(CoCreateInstance(&open_box, 0, 1, &item_id, &box) == 0x80004002 && !box); CHECK(CoCreateInstance(&open_box, 0, 1, &open_only, &box) == 0 && box);
  // extra controls, which are a second face of the same thing
  CHECK(CALL2(box, 0, &custom, &more) == 0 && more && more != box); CHECK(CALL3(more, 8, 5, L"Tick", 1) == 0); CHECK(CALL2(more, 17, 5, &v) == 0 && v == 1); CHECK(CALL2(more, 18, 5, 0) == 0 && CALL2(more, 17, 5, &v) == 0 && v == 0); CHECK(CALL2(more, 0, &dialog, &up) == 0 && up == box); CALL0(up, 2); CHECK(CALL0(more, 2) == 1);
  CHECK(CALL1(box, 20, &item) == 0x8000FFFF && !item); CHECK(CALL2(box, 4, 0, 0) == 0); CHECK(CALL1(box, 5, 2) == 0 && CALL1(box, 6, &v) == 0 && v == 2); CHECK(CALL1(box, 9, 0x1040) == 0 && CALL1(box, 10, &v) == 0 && v == 0x1040); CHECK(CALL2(box, 7, &events, &v) == 0 && refs == 1);
  // the robot chooses two files. The program refuses the first one, and the window comes back
  H top = CreateWindowExW(0, L"STATIC", L"Choose", 0x90000000, 0, 0, 10, 10, 0, 0, 0, 0); refuse = 1; CHECK(top);
  u32 r; while ((r = CALL1(box, 3, 0)) == 0x800704C7) {} CHECK(r == 0 && accepted == 2); CHECK(CALL1(box, 20, &item) == 0 && named(item, L"\\picker.exe")); CHECK(CALL2(item, 5, 0, &s) == 0 && wsame(s, L"picker.exe")); CoTaskMemFree(s); CHECK(CALL2(item, 6, 0x60000000, &v) == 1 && v == 0x40000000); CHECK(CALL1(item, 4, &up) == 0 && CALL2(up, 6, 0x20000000, &v) == 0); CALL0(up, 2); CHECK(CALL0(item, 2) == 0);
  CHECK(CALL1(box, 27, &up) == 0 && CALL1(up, 7, &n) == 0 && n == 1 && CALL2(up, 8, 0, &item) == 0 && named(item, L"\\picker.exe") && CALL2(up, 8, 1, &more) != 0 && !more); CALL0(item, 2); CALL0(up, 2); CHECK(CALL1(box, 8, 1) == 0 && refs == 0); CHECK(CALL0(box, 2) == 0);
  // saving adds the usual ending
  SetWindowTextW(top, L"Save"); CHECK(CoCreateInstance(&save_box, 0, 1, &dialog, &box) == 0); controls(box); CHECK(CALL1(box, 22, L"txt") == 0 && CALL1(box, 15, L"start") == 0 && CALL1(box, 16, &s) == 0 && wsame(s, L"start")); CoTaskMemFree(s); while ((r = CALL1(box, 3, 0)) == 0x800704C7) {} CHECK(r == 0 && CALL1(box, 20, &item) == 0 && named(item, L"\\new name.txt")); CALL0(item, 2); chosen_controls(box);
  // a name that gets the ending of a file which is there already: the window asks again, so nothing gets lost without a question. The robot then says nothing, which means no
  SetWindowTextW(top, L"Again"); n = 0; H f = CreateFileW(L"there.txt", 0x40000000, 0, 0, 2, 0, 0); CloseHandle(f); u32 end = 0; for (u32 t = GetTickCount(); GetTickCount() - t < 1200; Sleep(5)) { end = CALL1(box, 3, 0); if (end != 0x800704C7) n++; } CHECK(n == 0); CHECK(CALL0(box, 2) == 0);
  CHECK(SHCreateItemFromParsingName(L"no such file", 0, &item_id, &item) == 0x80070002 && !item); CHECK(SHCreateItemFromParsingName(L"there.txt", 0, &item_id, &item) == 0 && named(item, L"\\there.txt")); CALL0(item, 2);
  CHECK(SHCreateItemFromParsingName(L"C:\\", 0, &item_id, &item) == 0 && CALL1(item, 4, &up) == 0x800401E5 && !up); CALL0(item, 2);
  // the slider, and the text field of a drop-down list
  H bar = CreateWindowExW(0, L"msctls_trackbar32", 0, 0x50000000, 0, 0, 100, 20, top, (H)1, 0, 0); CHECK(bar); SendMessageW(bar, 0x406, 1, 20 | 200 << 16); CHECK(SendMessageW(bar, 0x401, 0, 0) == 20 && SendMessageW(bar, 0x402, 0, 0) == 200); SendMessageW(bar, 0x405, 1, 150); CHECK(SendMessageW(bar, 0x400, 0, 0) == 150); SendMessageW(bar, 0x405, 1, 900); CHECK(SendMessageW(bar, 0x400, 0, 0) == 200); SendMessageW(bar, 0x100, 37, 0); CHECK(SendMessageW(bar, 0x400, 0, 0) == 199);
  H combo = CreateWindowExW(0, L"COMBOBOX", 0, 0x50000002, 0, 0, 100, 100, top, (H)2, 0, 0); SetWindowTextW(combo, L"abcdef"); CHECK(SendMessageW(combo, 0x142, 0, 0xFFFF0000u) == 1); CHECK(SendMessageW(combo, 0x140, 0, 0) == (6 << 16)); SendMessageW(combo, 0x142, 0, 1 | 3 << 16); CHECK(SendMessageW(combo, 0x140, 0, 0) == (1 | 3 << 16));
  struct { u32 size; int text[4], button[4]; u32 state; H combo, item, list; } info = {sizeof info}; CHECK(GetComboBoxInfo(combo, &info) && info.combo == combo && info.item && info.item != combo && info.list); CHECK(!GetComboBoxInfo(bar, &info));
  // mixing pictures: half red over white
  H dc = GetDC(top), a = CreateCompatibleDC(dc), b = CreateCompatibleDC(dc); static const u32 red[4] = {0xFFFF0000, 0xFFFF0000, 0xFFFF0000, 0xFFFF0000}, white[4] = {~0u, ~0u, ~0u, ~0u}; H p = CreateBitmap(2, 2, 1, 32, red), q = CreateBitmap(2, 2, 1, 32, white); SelectObject(a, p); SelectObject(b, q); CHECK(GdiAlphaBlend(b, 0, 0, 1, 1, a, 0, 0, 2, 2, 128 << 16)); v = GetPixel(b, 0, 0); CHECK((v & 0xFF) == 255 && (v >> 8 & 0xFF) > 120 && (v >> 8 & 0xFF) < 135); CHECK(GetPixel(b, 1, 1) == 0xFFFFFF); DeleteDC(a); DeleteDC(b); DeleteObject(p); DeleteObject(q); ReleaseDC(top, dc);
  DestroyWindow(top); done("picker");
}
