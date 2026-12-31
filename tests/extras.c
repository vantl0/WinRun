// What SumatraPDF and Steam needed: streams, lists, atoms, DIB sections with fewer than 32 bits, rounded clips and shading.
#include "check.h"
typedef unsigned char u8;
typedef struct { const void *const *v; } Object;
typedef struct { u32 size; int w, h; u16 planes, bits; u32 compression, image; int x_dots, y_dots; u32 used, important, colors[4]; } BmpInfo;
typedef struct { int x, y; u16 r, g, b, a; } Corner;
typedef struct { int l, t, r, b; } Box;

API int CreateStreamOnHGlobal(void *, int, Object **); API void *SHCreateMemStream(const void *, u32); API int CoGetMalloc(u32, Object **); API int GetHGlobalFromStream(void *, void **);
API void *SafeArrayCreateVector(u16, int, u32); API int SafeArrayPutElement(void *, const int *, const void *); API int SafeArrayGetElement(void *, const int *, void *);
API int SafeArrayGetLBound(void *, u32, int *); API int SafeArrayGetUBound(void *, u32, int *); API int SafeArrayDestroy(void *);
API u16 GlobalAddAtomW(const u16 *); API u16 GlobalFindAtomW(const u16 *); API u32 GlobalGetAtomNameW(u16, u16 *, int); API u16 GlobalDeleteAtom(u16);
API int SetEnvironmentVariableW(const u16 *, const u16 *); API u32 GetEnvironmentVariableW(const u16 *, u16 *, u32);
API int FileTimeToDosDateTime(const unsigned long long *, u16 *, u16 *); API int UrlEscapeW(const u16 *, u16 *, u32 *, u32);
API H CreateCompatibleDC(H); API H GetCurrentObject(H, u32);API H CreateDIBSection(H, const void *, u32, void *, H, u32); API H SelectObject(H, H); API int DeleteObject(H); API int DeleteDC(H);
API u32 SetPixel(H, int, int, u32); API u32 GetPixel(H, int, int); API u32 GetDIBColorTable(H, u32, u32, u32 *); API H CreateSolidBrush(u32); API int FillRect(H, const Box *, H);
API H CreateRoundRectRgn(int, int, int, int, int, int); API int SelectClipRgn(H, H); API int GradientFill(H, const Corner *, u32, const void *, u32, u32);

#define CALL(o, i, type) ((type)(o)->v[i])
typedef u32 (CB *Count)(void *); typedef int (CB *Move)(void *, void *, u32, u32 *); typedef int (CB *Seek)(void *, i64, u32, u64 *);

static H section(H dc, int w, int h, int bits, void **pixels) {
  static BmpInfo info; info.size = 40; info.w = w; info.h = -h; info.planes = 1; info.bits = (u16)bits; info.used = bits == 8 ? 4 : 0;
  info.colors[0] = 0; info.colors[1] = 0xFF0000; info.colors[2] = 0x00FF00; info.colors[3] = 0xFFFFFF; // red, green
  H bitmap = CreateDIBSection(dc, &info, 0, pixels, 0, 0); CHECK(bitmap && *pixels); return bitmap;
}

void start(void) {
  // a stream in global memory
  Object *s = 0; char b[32] = {0}; u32 n = 0; CHECK(!CreateStreamOnHGlobal(0, 1, &s) && s);
  CHECK(!CALL(s, 4, Move)(s, "hello world", 11, &n) && n == 11); CHECK(!CALL(s, 5, Seek)(s, 0, 0, 0)); CHECK(!CALL(s, 3, Move)(s, b, 5, &n) && n == 5 && same(b, "hello"));
  u64 at = 0; CHECK(!CALL(s, 5, Seek)(s, -5, 2, &at) && at == 6); CHECK(!CALL(s, 3, Move)(s, b, 32, &n) && n == 5 && same(b, "world"));
  void *memory = 0; CHECK(!GetHGlobalFromStream(s, &memory) && *(char *)memory == 'h'); CHECK(CALL(s, 2, Count)(s) == 0);
  s = SHCreateMemStream("abc", 3); char c[8] = {0}; CHECK(s && !CALL(s, 3, Move)(s, c, 8, &n) && n == 3 && same(c, "abc")); CHECK(CALL(s, 2, Count)(s) == 0);

  // the task allocator and a list of numbers
  Object *m = 0; CHECK(!CoGetMalloc(1, &m)); void *p = CALL(m, 3, void *(CB *)(void *, uz))(m, 10); CHECK(p && CALL(m, 6, uz (CB *)(void *, void *))(m, p) == 10); CALL(m, 5, void (CB *)(void *, void *))(m, p);
  void *list = SafeArrayCreateVector(3, 5, 4); int i = 6, value = 42, got = 0, low = 0, high = 0; CHECK(list && !SafeArrayPutElement(list, &i, &value) && !SafeArrayGetElement(list, &i, &got) && got == 42);
  CHECK(!SafeArrayGetLBound(list, 1, &low) && !SafeArrayGetUBound(list, 1, &high) && low == 5 && high == 8); i = 9; CHECK(SafeArrayPutElement(list, &i, &value) == (int)0x8002000B); CHECK(!SafeArrayDestroy(list));

  // atoms, the folder of a drive as the C runtime notes it, and two helpers
  u16 atom = GlobalAddAtomW(L"WinRunAtom"), name[64]; CHECK(atom >= 0xC000 && GlobalFindAtomW(L"winrunatom") == atom && GlobalGetAtomNameW(atom, name, 64) == 10 && wsame(name, L"WinRunAtom")); GlobalDeleteAtom(atom); CHECK(!GlobalFindAtomW(L"WinRunAtom"));
  CHECK(SetEnvironmentVariableW(L"=Z:", L"Z:\\here") && GetEnvironmentVariableW(L"=Z:", name, 64) == 7 && wsame(name, L"Z:\\here"));
  unsigned long long when = 125911584000000000ull; u16 date = 0, clock = 9; CHECK(FileTimeToDosDateTime(&when, &date, &clock) && date == (20 << 9 | 1 << 5 | 1) && !clock); // 1 January 2000
  u32 room = 64; CHECK(!UrlEscapeW(L"a b", name, &room, 0) && wsame(name, L"a%20b") && room == 5);

  // DIB sections that the program reads and writes in their own form
  H dc = CreateCompatibleDC(0); CHECK(GetCurrentObject(dc, 7)); u8 *deep;H bitmap = section(dc, 3, 2, 24, (void **)&deep); H before = SelectObject(dc, bitmap); CHECK(before);
  SetPixel(dc, 1, 0, 0x0000FF); CHECK(deep[3] == 0 && deep[4] == 0 && deep[5] == 255); // blue, green, red
  deep[12] = 255; deep[13] = 0; deep[14] = 0; CHECK(GetPixel(dc, 0, 1) == 0xFF0000); // the second row begins after 12 bytes
  CHECK(SelectObject(dc, before) == bitmap); DeleteObject(bitmap);
  bitmap = section(dc, 4, 1, 8, (void **)&deep); SelectObject(dc, bitmap); SetPixel(dc, 0, 0, 0x0000FF); CHECK(deep[0] == 1); deep[1] = 2; CHECK(GetPixel(dc, 1, 0) == 0x00FF00);
  u32 table[4]; CHECK(GetDIBColorTable(dc, 0, 4, table) == 4 && table[1] == 0xFF0000); SelectObject(dc, before); DeleteObject(bitmap);
  bitmap = section(dc, 4, 1, 16, (void **)&deep); SelectObject(dc, bitmap); deep[0] = 0x21; deep[1] = 0x04; deep[2] = 0xFF; deep[3] = 0x7F; // 15 bits: 1 of each color, then white
  SetPixel(dc, 2, 0, 0x0000FF); CHECK(deep[4] == 0x00 && deep[5] == 0x7C && deep[0] == 0x21 && deep[1] == 0x04 && deep[2] == 0xFF && deep[3] == 0x7F); // red, and the others are as they were
  SelectObject(dc, before); DeleteObject(bitmap);

  // a rounded clip leaves the corners alone, and shading goes from one color to the other
  u32 *flat; bitmap = section(dc, 40, 40, 32, (void **)&flat); SelectObject(dc, bitmap); H white = CreateSolidBrush(0xFFFFFF); Box all = {0, 0, 40, 40};
  H round = CreateRoundRectRgn(0, 0, 40, 40, 20, 20); SelectClipRgn(dc, round); CHECK(FillRect(dc, &all, white)); SelectClipRgn(dc, 0); CHECK(GetPixel(dc, 0, 0) == 0 && GetPixel(dc, 39, 39) == 0 && GetPixel(dc, 20, 20) == 0xFFFFFF && GetPixel(dc, 20, 0) == 0xFFFFFF);
  Corner ends[2] = {{0, 0, 0xFF00, 0, 0, 0}, {40, 40, 0, 0, 0xFF00, 0}}; u32 both[2] = {0, 1}; CHECK(GradientFill(dc, ends, 2, both, 1, 0)); u32 left = GetPixel(dc, 0, 20), right = GetPixel(dc, 39, 20); CHECK((left & 255) > 240 && (left >> 16) < 15 && (right >> 16) > 240 && (right & 255) < 15);
  DeleteDC(dc); DeleteObject(bitmap); DeleteObject(white); DeleteObject(round);
  done("extras");
}
