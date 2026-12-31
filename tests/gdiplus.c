// GDI+: shapes, mixing of colors, turned coordinates, pictures and text, checked pixel by pixel.
#include "check.h"
typedef unsigned char u8;
typedef struct { u32 version; void *callback; int no_thread, no_codecs; } Input;
typedef struct { void *hook, *unhook; } Output;
typedef struct { u32 size; int w, h; u16 planes, bits; u32 compression, image; int x_dots, y_dots; u32 used, important; } BmpInfo;
typedef struct { float x, y, w, h; } RectF;
typedef struct { u32 w, h; int stride, format; void *first; uz reserved; } Data;
typedef struct { const void *const *methods; const u8 *data; u32 size, at; } Stream;
enum { ARGB = 0x26200A, PARGB = 0xE200B, READ = 1, WRITE = 2 };

API H CreateCompatibleDC(H); API H CreateDIBSection(H, const void *, u32, void *, H, u32); API H SelectObject(H, H); API u32 GetPixel(H, int, int); API u32 SetPixel(H, int, int, u32); API int DeleteDC(H); API int DeleteObject(H);
API int GdiplusStartup(uz *, const void *, void *); API void GdiplusShutdown(uz);
API int GdipCreateFromHDC(H, H *); API int GdipDeleteGraphics(H); API int GdipGetImageGraphicsContext(H, H *); API int GdipGetDC(H, H *); API int GdipReleaseDC(H, H);
API int GdipSetInterpolationMode(H, int); API int GdipSetSmoothingMode(H, int); API int GdipScaleWorldTransform(H, float, float, int); API int GdipTranslateWorldTransform(H, float, float, int); API int GdipResetWorldTransform(H);
API int GdipCreateSolidFill(u32, H *); API int GdipSetSolidFillColor(H, u32); API int GdipDeleteBrush(H); API int GdipCreateHatchBrush(int, u32, u32, H *); API int GdipCreatePen1(u32, float, int, H *); API int GdipDeletePen(H);
API int GdipFillRectangleI(H, H, int, int, int, int); API int GdipFillEllipseI(H, H, int, int, int, int); API int GdipDrawLineI(H, H, int, int, int, int); API int GdipDrawRectangleI(H, H, int, int, int, int);
API int GdipCreatePath(int, H *); API int GdipAddPathRectangleI(H, int, int, int, int); API int GdipFillPath(H, H, H); API int GdipDrawPath(H, H, H); API int GdipWindingModeOutline(H, H, float); API int GdipDeletePath(H);
API int GdipCreateRegion(H *); API int GdipGetClip(H, H); API int GdipGetRegionHRgn(H, H, H *); API int GdipGetRegionBounds(H, H, RectF *); API int GdipDeleteRegion(H);
API int GdipCreateBitmapFromScan0(int, int, int, int, void *, H *); API int GdipCreateBitmapFromStream(void *, H *); API int GdipCreateBitmapFromGdiDib(const void *, void *, H *); API int GdipCreateHBITMAPFromBitmap(H, H *, u32); API int GdipCreateBitmapFromHBITMAP(H, H, H *);
API int GdipCloneBitmapAreaI(int, int, int, int, int, H, H *); API int GdipImageRotateFlip(H, int); API int GdipDisposeImage(H); API int GdipGetImageWidth(H, u32 *); API int GdipGetImageHeight(H, u32 *);
API int GdipBitmapLockBits(H, const int *, u32, int, Data *); API int GdipBitmapUnlockBits(H, Data *); API int GdipDrawImageI(H, H, int, int); API int GdipDrawImageRectRectI(H, H, int, int, int, int, int, int, int, int, int, H, void *, void *);
API int GdipGetImageEncodersSize(u32 *, u32 *); API int GdipGetImageEncoders(u32, u32, void *); API int GdipSaveImageToFile(H, const u16 *, const void *, const void *); API int GdipGetPropertyItemSize(H, u32, u32 *);
API int GdipCreateMatrix(H *); API int GdipTranslateMatrix(H, float, float, int); API int GdipScaleMatrix(H, float, float, int); API int GdipInvertMatrix(H); API int GdipTransformMatrixPoints(H, float *, int); API int GdipDeleteMatrix(H);
API int GdipCreateFontFamilyFromName(const u16 *, H, H *); API int GdipCreateFont(H, float, int, int, H *); API int GdipGetFontHeight(H, H, float *); API int GdipGetLogFontW(H, H, void *); API int GdipDeleteFont(H); API int GdipDeleteFontFamily(H);
API int GdipStringFormatGetGenericTypographic(H *); API int GdipCreateStringFormat(int, u16, H *); API int GdipSetStringFormatAlign(H, int); API int GdipSetStringFormatMeasurableCharacterRanges(H, int, const int *); API int GdipDeleteStringFormat(H);
API int GdipMeasureString(H, const u16 *, int, H, const RectF *, H, RectF *, int *, int *); API int GdipDrawString(H, const u16 *, int, H, const RectF *, H, H); API int GdipMeasureCharacterRanges(H, const u16 *, int, H, const RectF *, H, int, H *);

static u32 *bits;
static u32 at(int x, int y) { return bits[y * 64 + x]; }
static int near(u32 a, u32 b) { for (int i = 0; i < 32; i += 8) { int d = (int)(a >> i & 255) - (int)(b >> i & 255); if (d < -2 || d > 2) return 0; } return 1; }
static int dark(int l, int t, int r, int b) { int n = 0; for (int y = t; y < b; y++) for (int x = l; x < r; x++) n += (at(x, y) & 0xFF) < 128; return n; }
static u32 pixel_of(H image, int x, int y) { Data d; int all[4] = {x, y, 1, 1}; if (GdipBitmapLockBits(image, all, READ, ARGB, &d)) return 0xDEAD; u32 v = *(u32 *)d.first; GdipBitmapUnlockBits(image, &d); return v; }
static int CB stream_read(Stream *s, void *out, u32 n, u32 *got) { if (n > s->size - s->at) n = s->size - s->at; for (u32 i = 0; i < n; i++) ((u8 *)out)[i] = s->data[s->at + i]; s->at += n; if (got) *got = n; return 0; }
static const void *const methods[] = {0, 0, 0, (const void *)stream_read};
static const u8 bmp[70] = {'B', 'M', 70, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24, 0, 0, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  255, 0, 0, 0, 255, 0, 0, 0, /* bottom row: blue, green */ 0, 0, 255, 255, 255, 255, 0, 0}; /* top row: red, white */

void start(void) {
  Input in = {1, 0, 1, 0}; Output out = {0, 0}; uz token = 0, t2 = 0; CHECK(!GdiplusStartup(&token, &in, &out) && token && out.hook && out.unhook);
  CHECK(!((int (CB *)(uz *))out.hook)(&t2) && t2); ((void (CB *)(uz))out.unhook)(t2);
  BmpInfo info = {40, 64, -64, 1, 32}; H dc = CreateCompatibleDC(0), dib = CreateDIBSection(dc, &info, 0, &bits, 0, 0); SelectObject(dc, dib);
  H g = 0, white = 0, red = 0, soft = 0, blue = 0, pen = 0; CHECK(!GdipCreateFromHDC(dc, &g));
  CHECK(!GdipCreateSolidFill(0xFFFFFFFF, &white) && !GdipCreateSolidFill(0xFFFF0000, &red) && !GdipCreateSolidFill(0x80000000, &soft) && !GdipCreateSolidFill(0xFF0000FF, &blue) && !GdipCreatePen1(0xFF0000FF, 1, 0, &pen));

  // shapes
  CHECK(!GdipFillRectangleI(g, white, 0, 0, 64, 64)); CHECK(at(0, 0) == 0xFFFFFFFF && at(63, 63) == 0xFFFFFFFF);
  CHECK(!GdipFillRectangleI(g, red, 2, 2, 4, 4)); CHECK(at(2, 2) == 0xFFFF0000 && at(5, 5) == 0xFFFF0000 && at(6, 6) == 0xFFFFFFFF && at(1, 2) == 0xFFFFFFFF);
  CHECK(!GdipDrawLineI(g, pen, 0, 10, 20, 10)); CHECK(at(0, 10) == 0xFF0000FF && at(20, 10) == 0xFF0000FF && at(10, 9) == 0xFFFFFFFF && at(10, 11) == 0xFFFFFFFF && at(21, 10) == 0xFFFFFFFF);
  CHECK(!GdipDrawRectangleI(g, pen, 30, 2, 10, 8)); CHECK(at(30, 2) == 0xFF0000FF && at(40, 10) == 0xFF0000FF && at(35, 5) == 0xFFFFFFFF && at(41, 5) == 0xFFFFFFFF);
  CHECK(!GdipFillRectangleI(g, soft, 0, 20, 4, 4)); CHECK(near(at(1, 21), 0xFF7F7F7F));
  CHECK(!GdipScaleWorldTransform(g, 2, 2, 0) && !GdipTranslateWorldTransform(g, 10, 0, 0) && !GdipFillRectangleI(g, red, 0, 15, 2, 2));
  CHECK(at(20, 30) == 0xFFFF0000 && at(23, 33) == 0xFFFF0000 && at(24, 30) == 0xFFFFFFFF && at(19, 30) == 0xFFFFFFFF); CHECK(!GdipResetWorldTransform(g));
  CHECK(!GdipFillEllipseI(g, red, 50, 2, 10, 10)); CHECK(at(55, 7) == 0xFFFF0000 && at(50, 2) == 0xFFFFFFFF);
  H path = 0, matrix = 0; CHECK(!GdipCreatePath(0, &path) && !GdipAddPathRectangleI(path, 50, 50, 8, 8) && !GdipAddPathRectangleI(path, 52, 52, 4, 4) && !GdipFillPath(g, red, path));
  CHECK(at(51, 51) == 0xFFFF0000 && at(53, 53) == 0xFFFFFFFF); // every other ring stays empty
  CHECK(!GdipWindingModeOutline(path, 0, 0.25f) && !GdipDrawPath(g, pen, path)); CHECK(at(50, 50) == 0xFF0000FF && at(52, 52) != 0xFF0000FF); // the inner ring is gone
  H hatch; CHECK(!GdipCreateHatchBrush(0, 0xFF000000, 0xFFFFFFFF, &hatch) && !GdipFillRectangleI(g, hatch, 0, 24, 8, 16)); CHECK(at(3, 24) == 0xFF000000 && at(3, 25) == 0xFFFFFFFF && at(3, 32) == 0xFF000000);
  CHECK(GdipCreateHatchBrush(20, 0, 0, &hatch) == 6); CHECK(GdipFillRectangleI(g, pen, 0, 0, 1, 1) == 2); CHECK(!GdipDeletePath(path));
  H region, hrgn = (H)1; RectF r; CHECK(!GdipCreateRegion(&region) && !GdipGetClip(g, region) && !GdipGetRegionHRgn(region, g, &hrgn) && !hrgn);

  // pictures
  H image = 0, part = 0, ig = 0; Data d; u32 w = 0, h = 0; int some[4] = {1, 1, 2, 2};
  CHECK(!GdipCreateBitmapFromScan0(4, 4, 0, ARGB, 0, &image) && !GdipGetImageWidth(image, &w) && !GdipGetImageHeight(image, &h) && w == 4 && h == 4);
  CHECK(!GdipBitmapLockBits(image, some, WRITE, ARGB, &d) && d.w == 2 && d.h == 2 && d.stride == 8 && d.format == ARGB); CHECK(GdipBitmapLockBits(image, some, READ, ARGB, &d) == 8 && GdipImageRotateFlip(image, 1) == 8);
  *(u32 *)d.first = 0x80FF0000; CHECK(!GdipBitmapUnlockBits(image, &d)); CHECK(pixel_of(image, 1, 1) == 0x80FF0000 && pixel_of(image, 0, 0) == 0);
  CHECK(!GdipDrawImageI(g, image, 0, 40)); CHECK(near(at(1, 41), 0xFFFF7F7F) && at(0, 40) == 0xFFFFFFFF);
  static u32 mine[16]; H own; CHECK(!GdipCreateBitmapFromScan0(4, 4, 16, PARGB, mine, &own) && !GdipGetImageGraphicsContext(own, &ig));
  H green; CHECK(!GdipCreateSolidFill(0xFF00FF00, &green) && !GdipFillRectangleI(ig, green, 0, 0, 2, 2)); CHECK(mine[0] == 0xFF00FF00 && mine[5] == 0xFF00FF00 && mine[2] == 0);
  H hdc; CHECK(!GdipGetDC(ig, &hdc)); CHECK(GdipImageRotateFlip(own, 1) == 8 && GdipDisposeImage(own) == 4); SetPixel(hdc, 3, 3, 0xFF0000 /* blue */); CHECK(!GdipReleaseDC(ig, hdc)); CHECK(mine[15] == 0xFF0000FF); CHECK(!GdipDeleteGraphics(ig));
  mine[10] = 0xFFFF00FF; CHECK(pixel_of(own, 2, 2) == 0xFFFF00FF); // what the program writes later counts too
  CHECK(!GdipSetInterpolationMode(g, 5) && !GdipDrawImageRectRectI(g, own, 8, 52, 8, 8, 0, 0, 2, 2, 2, 0, 0, 0)); CHECK(at(8, 52) == 0xFF00FF00 && at(15, 59) == 0xFF00FF00 && at(16, 59) == 0xFFFFFFFF);
  CHECK(!GdipCloneBitmapAreaI(0, 0, 3, 2, ARGB, own, &part) && !GdipImageRotateFlip(part, 1) && !GdipGetImageWidth(part, &w) && !GdipGetImageHeight(part, &h) && w == 2 && h == 3);
  CHECK(pixel_of(part, 1, 0) == 0xFF00FF00 && pixel_of(part, 0, 2) == 0); CHECK(!GdipDisposeImage(part));
  H hbitmap = 0, back = 0; CHECK(!GdipCreateHBITMAPFromBitmap(image, &hbitmap, 0xFF00FF00) && !GdipCreateBitmapFromHBITMAP(hbitmap, 0, &back)); CHECK(near(pixel_of(back, 1, 1), 0xFF807F00) && pixel_of(back, 0, 0) == 0xFF00FF00);
  DeleteObject(hbitmap); CHECK(!GdipDisposeImage(back));
  Stream stream = {methods, bmp, sizeof bmp, 0}; H loaded; CHECK(!GdipCreateBitmapFromStream(&stream, &loaded) && !GdipGetImageWidth(loaded, &w) && w == 2);
  CHECK(near(pixel_of(loaded, 0, 0), 0xFFFF0000) && near(pixel_of(loaded, 1, 0), 0xFFFFFFFF) && near(pixel_of(loaded, 0, 1), 0xFF0000FF) && near(pixel_of(loaded, 1, 1), 0xFF00FF00));
  CHECK(GdipGetPropertyItemSize(loaded, 0x112, &w) == 19);
  H dibbed; CHECK(!GdipCreateBitmapFromGdiDib(bmp + 14, (void *)(bmp + 54), &dibbed) && near(pixel_of(dibbed, 0, 0), 0xFFFF0000)); CHECK(!GdipDisposeImage(dibbed));

  // saved and read again
  u32 count = 0, size = 0; static u8 codecs[2048]; CHECK(!GdipGetImageEncodersSize(&count, &size) && count == 5 && size <= sizeof codecs && !GdipGetImageEncoders(count, size, codecs));
  u32 each = sizeof(void *) == 4 ? 76 : 104; u8 *png = 0; for (u32 i = 0; i < count; i++) { u8 *c = codecs + each * i; const u16 *mime = *(const u16 **)(c + 32 + 4 * sizeof(void *)); if (wsame(mime, u"image/png")) png = c; }
  CHECK(png && !GdipSaveImageToFile(image, u"out.png", png, 0));
  static u8 file[4096]; u32 got = 0; H f = CreateFileW(u"out.png", 0x80000000, 1, 0, 3, 0, 0); CHECK(ReadFile(f, file, sizeof file, &got, 0) && got > 8 && file[0] == 0x89 && file[1] == 'P'); CloseHandle(f);
  Stream again = {methods, file, got, 0}; H reread; CHECK(!GdipCreateBitmapFromStream(&again, &reread) && !GdipGetImageWidth(reread, &w) && w == 4 && near(pixel_of(reread, 1, 1), 0x80FF0000)); CHECK(!GdipDisposeImage(reread));
  CHECK(!GdipDisposeImage(image) && !GdipDisposeImage(own) && !GdipDisposeImage(loaded)); CHECK(GdipGetImageWidth(image, &w) == 2);

  // matrices
  float p[2] = {1, 1}; CHECK(!GdipCreateMatrix(&matrix) && !GdipTranslateMatrix(matrix, 10, 0, 0) && !GdipScaleMatrix(matrix, 2, 2, 0) && !GdipTransformMatrixPoints(matrix, p, 1) && p[0] == 12 && p[1] == 2);
  p[0] = p[1] = 1; CHECK(!GdipTranslateMatrix(matrix, 0, 5, 1) && !GdipTransformMatrixPoints(matrix, p, 1) && p[0] == 12 && p[1] == 7);
  CHECK(!GdipInvertMatrix(matrix) && !GdipTransformMatrixPoints(matrix, p, 1) && p[0] == 1 && p[1] == 1); CHECK(!GdipDeleteMatrix(matrix));

  // text
  H family = 0, font = 0, format = 0, centered = 0, black = 0; CHECK(GdipCreateFontFamilyFromName(u"No Such Font Anywhere", 0, &family) == 14);
  CHECK(!GdipCreateFontFamilyFromName(u"Arial", 0, &family) && !GdipCreateFont(family, 16, 0, 2, &font) && !GdipStringFormatGetGenericTypographic(&format) && !GdipCreateSolidFill(0xFF000000, &black));
  float high = 0; CHECK(!GdipGetFontHeight(font, g, &high) && high > 16 && high < 22);
  static struct { int height, width, turn, orient, weight; u8 style[8]; u16 face[32]; } lf; CHECK(!GdipGetLogFontW(font, g, &lf) && lf.height == -16 && wsame(lf.face, u"Arial"));
  RectF all = {2, 2, 60, 40}, box; int chars = 0, lines = 0; CHECK(!GdipMeasureString(g, u"Hello", -1, font, &all, format, &box, &chars, &lines));
  CHECK(chars == 5 && lines == 1 && box.x == 2 && box.y == 2 && box.w > 30 && box.w < 45 && box.h == high);
  CHECK(!GdipFillRectangleI(g, white, 0, 0, 64, 64) && !GdipDrawString(g, u"Hello", -1, font, &all, format, black));
  CHECK(dark(2, 2, 2 + (int)box.w + 1, 2 + (int)box.h + 1) > 40); CHECK(!dark(0, 2 + (int)box.h + 1, 64, 64) && !dark(2 + (int)box.w + 2, 0, 64, 64));
  CHECK(!GdipCreateStringFormat(0, 0, &centered) && !GdipSetStringFormatAlign(centered, 1)); RectF wide = {0, 0, 200, 40}; CHECK(!GdipMeasureString(g, u"Hello", -1, font, &wide, centered, &box, 0, 0) && box.x > 60 && box.x < 100 && box.x * 2 + box.w > 199 && box.x * 2 + box.w < 201);
  RectF narrow = {0, 0, 40, 100}; CHECK(!GdipMeasureString(g, u"aaaa bbbb cccc", -1, font, &narrow, format, &box, &chars, &lines) && lines == 3 && chars == 14);
  int range[2] = {6, 4}; H ranged[1] = {region}; CHECK(!GdipSetStringFormatMeasurableCharacterRanges(centered, 1, range) && !GdipMeasureCharacterRanges(g, u"Hello World", -1, font, &wide, centered, 1, ranged) && !GdipGetRegionBounds(region, g, &r));
  CHECK(r.x > 95 && r.x < 104 && r.w > 29 && r.w < 37 && r.h == high); // "Hello " is 41 wide and starts at 59 CHECK(!GdipGetRegionHRgn(region, g, &hrgn) && hrgn); DeleteObject(hrgn);
  CHECK(!GdipDeleteStringFormat(centered) && !GdipDeleteStringFormat(format) && !GdipDeleteFont(font) && !GdipDeleteFontFamily(family) && !GdipDeleteRegion(region));

  // a picture whose rows go from the bottom up
  BmpInfo up = {40, 8, 8, 1, 32}; u32 *rows; H dc2 = CreateCompatibleDC(0), dib2 = CreateDIBSection(dc2, &up, 0, &rows, 0, 0), g2; SelectObject(dc2, dib2);
  CHECK(!GdipCreateFromHDC(dc2, &g2) && !GdipFillRectangleI(g2, red, 0, 0, 3, 3)); CHECK(GetPixel(dc2, 1, 1) == 0xFF && rows[6 * 8 + 1] == 0xFFFF0000 && rows[1 * 8 + 1] == 0); CHECK(!GdipDeleteGraphics(g2)); DeleteDC(dc2); DeleteObject(dib2);
  CHECK(!GdipDeleteGraphics(g) && !GdipDeleteBrush(white) && !GdipDeletePen(pen)); CHECK(GdipDeleteBrush(white) == 2);
  DeleteDC(dc); DeleteObject(dib); GdiplusShutdown(token); done("gdiplus");
}
