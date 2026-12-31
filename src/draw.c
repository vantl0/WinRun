// GDI: colors, fonts, pictures, and drawing them. Everything is drawn into plain pixel memory, one "surface" per window on the Mac.
#include "ui.h"
#include <CoreText/CoreText.h>
#include <CoreText/CTFontManager.h>
#include <ImageIO/ImageIO.h>

enum { PEN = 1, BRUSH, DC, FONT = 6, BITMAP, REGION, ICON, IMAGES };
typedef struct { i32 height, width, turn, orient, weight; u8 italic, underline, strike, charset, out, clip, quality, pitch; u16 face[32]; } LogFont;
// a DIB section with fewer than 32 bits: the program writes its own format, and GDI draws in 32 bits
typedef struct { u8 *mem; u32 depth, stride, colors, palette[256], mask[3]; } Deep;
typedef struct Object {
  Deep *deep;
  int type, stock; u32 color; int style, width; // pen, brush
  LogFont lf; CTFontRef ct; int ascent, high, average; float wide[256]; // font. wide: known widths, 0 is unknown
  Surface *s; u32 bits; int depth; // bitmap, icon. bits: the memory a program draws into itself
  Box r; Surface **images; int count, cx, cy; // region, image list
  Window *w; int ox, oy, holes, mode, align, saved; Box clip, *hole; u32 font, brush, pen, bmp, text, back; Spot at; struct Object *older; // DC
  Spot win, view, tile; Box full; int base, clipped, rop, paper; u32 own_brush, own_pen; struct Job *job; Surface *up; // DC: where its coordinates begin, where patterns begin, the clip and the number of holes it was born with, whether the program set a clip, how pens mix, whether it is a sheet of paper. up: a bitmap's rows from the top
} Object;
#define MAX_OBJECTS 65536
static Object *objects[MAX_OBJECTS]; static u32 next_object = 64;
#define BASE_HANDLE 0x08000000u
static Object *object(u64 h, int type) { u32 i = ((u32)h - BASE_HANDLE) / 4; Object *o = (u32)h >= BASE_HANDLE && i < MAX_OBJECTS ? objects[i] : NULL; return o && (!type || o->type == type) ? o : NULL; }
static u32 add(Object *from) { // ui is held or not needed
  LOCK(); u32 i = next_object, tries = 0; while (objects[i] && tries++ < MAX_OBJECTS) i = i + 1 < MAX_OBJECTS ? i + 1 : 64; if (objects[i]) die("the program uses too many drawing objects");
  next_object = i + 1 < MAX_OBJECTS ? i + 1 : 64; Object *o = objects[i] = need(malloc(sizeof *o)); *o = *from; UNLOCK(); return BASE_HANDLE + i * 4;
}
static void end_job(Object *d);
static u32 drop(u64 h) {
  LOCK(); Object *o = object(h, 0); if (!o || o->stock) { UNLOCK(); return o != NULL; }
  objects[((u32)h - BASE_HANDLE) / 4] = NULL; if (o->ct) CFRelease(o->ct); if (o->type == BITMAP || o->type == ICON || o->type == BRUSH) surface_free(o->s); surface_free(o->up); if (o->paper) { end_job(o); drop(o->bmp); } if (o->deep) { if (!is32) free(o->deep->mem); free(o->deep); } if (o->bits) low_free((void *)(u64)o->bits);
  for (int i = 0; i < o->count; i++) surface_free(o->images[i]); free(o->images); free(o->hole); while (o->older) { Object *n = o->older; o->older = n->older; free(n->hole); free(n); } free(o); UNLOCK(); return 1;
}

// ---------- surfaces and colors ----------
static CGColorSpaceRef rgb(void) { static CGColorSpaceRef c; if (!c) c = CGColorSpaceCreateDeviceRGB(); return c; }
Surface *surface(int w, int h) {
  if (w < 1) w = 1; if (h < 1) h = 1; if ((u64)w * (u64)h > 1u << 28) return NULL; Surface *s = need(calloc(1, sizeof *s)); s->w = w; s->h = h; s->own = 1; s->px = need(calloc((size_t)w * (size_t)h, 4));
  s->cg = CGBitmapContextCreate(s->px, (size_t)w, (size_t)h, 8, (size_t)w * 4, rgb(), kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little); need(s->cg); CGContextTranslateCTM(s->cg, 0, h); CGContextScaleCTM(s->cg, 1, -1); return s;
}
void surface_free(Surface *s) { if (!s) return; if (s->cg) CGContextRelease(s->cg); if (s->own) free(s->px); free(s); }
static u32 pixel(u32 c) { return 0xFF000000 | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF); } // a Windows color, which has red in the lowest byte
u32 sys_color(int i) {
  static const u32 c[] = {0xC8C8C8, 0, 0xD1B499, 0xDBCDBF, 0xF0F0F0, 0xFFFFFF, 0x646464, 0, 0, 0, 0xB4B4B4, 0xFCF7F4, 0xABABAB, 0xD77800, 0xFFFFFF, 0xF0F0F0, 0xA0A0A0, 0x6D6D6D, 0, 0, 0xFFFFFF, 0x696969, 0xE3E3E3, 0, 0xE1FFFF, 0, 0xCC6600, 0xEAD1B9, 0xF2E4D7, 0xD77800, 0xF0F0F0};
  return i >= 0 && i < 31 ? c[i] : 0;
}
int brush_color(u64 brush, u32 *color) { // 0: nothing to fill with
  if (brush && brush < 64) { *color = sys_color((int)brush - 1); return 1; } Object *o = object(brush, BRUSH); if (!o || o->style == 1) return 0; *color = o->color; return 1;
}

// ---------- objects ----------
static Object *stock_of(int i, u32 *handle) {
  static u32 made[24]; static const u32 gray[] = {0xFFFFFF, 0xC0C0C0, 0x808080, 0x404040, 0}; if (i < 0 || i > 19) return NULL; LOCK();
  if (!made[i]) {
    Object o = {0}; if (i < 6) o.type = BRUSH, o.color = i < 5 ? gray[i] : 0, o.style = i == 5; else if (i < 9) o.type = PEN, o.color = i == 6 ? 0xFFFFFF : 0, o.style = i == 8 ? 5 : 0; else if (i == 18) o.type = BRUSH, o.style = 18; else if (i == 19) o.type = PEN, o.style = 19; else { o.type = FONT; o.lf.height = -11; o.lf.weight = 400; u16 *n = dup16(i == 17 ? "Tahoma" : i == 10 || i == 11 || i == 16 ? "Courier New" : "MS Sans Serif"); memcpy(o.lf.face, n, (wlen(n) + 1) * 2); free(n); }
    made[i] = add(&o); object(made[i], 0)->stock = 1;
  }
  *handle = made[i]; UNLOCK(); return object(*handle, 0);
}
H WIN GetStockObject_(i32 i) { u32 h = 0; stock_of(i, &h); return (H)(u64)h; }
u32 default_font(void) { return (u32)(u64)GetStockObject_(17); }
static H WIN CreateSolidBrush_(u32 c) { Object o = {.type = BRUSH, .color = c & 0xFFFFFF}; return (H)(u64)add(&o); }
static Surface *copy_of(const Surface *s) { Surface *r = surface(s->w, s->h); if (r) memcpy(r->px, s->px, (size_t)s->w * (size_t)s->h * 4); return r; }
static H WIN CreatePatternBrush_(H bmp) { Surface *s = picture((u64)bmp); if (!s) return NULL; Object o = {.type = BRUSH, .color = pixel(s->px[0]) & 0xFFFFFF, .s = copy_of(s)}; return (H)(u64)add(&o); }
static H WIN CreateHatchBrush_(i32 how, u32 c) { // 0 lying, 1 standing, 2 falling, 3 rising, 4 cross, 5 slanted cross. What lies between the lines stays clear
  Object o = {.type = BRUSH, .color = c & 0xFFFFFF, .s = surface(8, 8)}; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { int lying = y == 4, standing = x == 4, falling = x == y, rising = x == 7 - y; if (how == 0 ? lying : how == 1 ? standing : how == 2 ? falling : how == 3 ? rising : how == 4 ? lying || standing : falling || rising) o.s->px[y * 8 + x] = pixel(c); } return (H)(u64)add(&o);
}
static H WIN CreateBrushIndirect_(const u8 *b) { u32 style = *(u32 *)b, c = *(u32 *)(b + 4); u64 more = getp(b + 8, 0); if (style == 2) return CreateHatchBrush_((i32)more, c); if (style == 3) return CreatePatternBrush_((H)more); Object o = {.type = BRUSH, .style = style == 1, .color = c & 0xFFFFFF}; return (H)(u64)add(&o); } // style, color, kind of lines or bitmap
static H WIN CreatePen_(i32 style, i32 width, u32 c) { Object o = {.type = PEN, .style = style, .width = width, .color = c & 0xFFFFFF}; return (H)(u64)add(&o); }
static H WIN ExtCreatePen_(u32 style, u32 width, const u32 *brush, u32 n, const u32 *lengths) { return CreatePen_((i32)(style & 15), (i32)width, brush[1]); }
H WIN GetSysColorBrush_(i32 i) { static u32 made[31]; if (i < 0 || i > 30) return NULL; LOCK(); if (!made[i]) { Object o = {.type = BRUSH, .color = sys_color(i)}; made[i] = add(&o); object(made[i], 0)->stock = 1; } UNLOCK(); return (H)(u64)made[i]; }
static u32 WIN GetSysColor_(i32 i) { return sys_color(i); }
static H WIN CreateFontIndirectW_(const LogFont *f) { Object o = {.type = FONT, .lf = *f}; o.lf.face[31] = 0; return (H)(u64)add(&o); }
static H WIN CreateFontIndirectA_(const u8 *f) { Object o = {.type = FONT}; memcpy(&o.lf, f, 28); char t[33] = {0}; memcpy(t, f + 28, 32); u16 *w = dup16(t); size_t n = wlen(w); memcpy(o.lf.face, w, (n > 31 ? 31 : n) * 2); free(w); return (H)(u64)add(&o); }
static H WIN CreateFontW_(i32 h, i32 w, i32 e, i32 o, i32 weight, u32 it, u32 un, u32 st, u32 cs, u32 op, u32 cp, u32 q, u32 pf, const u16 *face) { LogFont f = {h, w, e, o, weight, (u8)it, (u8)un, (u8)st, (u8)cs, (u8)op, (u8)cp, (u8)q, (u8)pf, {0}}; if (face) { size_t n = wlen(face); memcpy(f.face, face, (n > 31 ? 31 : n) * 2); } return CreateFontIndirectW_(&f); }
u32 WIN DeleteObject_(H o) { return drop((u64)o); }
static H WIN CreateRectRgn_(i32 l, i32 t, i32 r, i32 b) { Object o = {.type = REGION, .r = {l, t, r, b}}; return (H)(u64)add(&o); }
static H WIN CreateRectRgnIndirect_(const Box *b) { return CreateRectRgn_(b->l, b->t, b->r, b->b); } void region_box(H rgn, Box b) { Object *o = object((u64)rgn, REGION); if (o) { o->r = b; o->holes = 0; } }
static void add_hole(Object *o, Box b) { o->hole = need(realloc(o->hole, (size_t)(o->holes + 1) * sizeof(Box))); o->hole[o->holes++] = b; }
static Box shifted(Box b, int x, int y) { return (Box){b.l + x, b.t + y, b.r + x, b.b + y}; }
static u32 WIN CombineRgn_(H to, H ha, H hb, i32 how) { // 1 and, 2 or, 3 xor, 4 without, 5 copy. shortcut: a region is one box with holes, so two that are added may come out too big
  Object *o = object((u64)to, REGION), *pa = object((u64)ha, REGION), *pb = object((u64)hb, REGION); if (!o || !pa || (!pb && how != 5)) return 0; Box a = pa->r, b = pb ? pb->r : a; int no_a = a.r <= a.l || a.b <= a.t, no_b = b.r <= b.l || b.b <= b.t;
  Box in = {a.l > b.l ? a.l : b.l, a.t > b.t ? a.t : b.t, a.r < b.r ? a.r : b.r, a.b < b.b ? a.b : b.b}, all = no_a ? b : no_b ? a : (Box){a.l < b.l ? a.l : b.l, a.t < b.t ? a.t : b.t, a.r > b.r ? a.r : b.r, a.b > b.b ? a.b : b.b};
  Box r = how == 1 ? in : how == 2 || how == 3 ? all : how == 4 && !memcmp(&in, &a, sizeof a) ? (Box){0} : a; int none = r.r <= r.l || r.b <= r.t; if (none) r = (Box){0};
  Object t = {0}; if (!none && how != 2 && how != 3) for (int i = 0; i < pa->holes; i++) add_hole(&t, pa->hole[i]); if (!none && how == 1) for (int i = 0; i < pb->holes; i++) add_hole(&t, pb->hole[i]); if (!none && how == 4 && in.r > in.l && in.b > in.t) add_hole(&t, in);
  free(o->hole); o->hole = t.hole; o->holes = t.holes; o->r = r; return none ? 1 : o->holes ? 3 : 2;
}
static u32 WIN GetObjectW_(H h, i32 cap, void *out) {
  Object *o = object((u64)h, 0); if (!o) return 0;
  if (o->type == FONT) { if (out) memcpy(out, &o->lf, cap < 92 ? (size_t)cap : 92); return 92; }
  if (o->type == BITMAP) { u8 b[32] = {0}; u32 n = is32 ? 24 : 32; u32 v[4] = {0, (u32)o->s->w, (u32)o->s->h, o->deep ? o->deep->stride : (u32)o->s->w * (u32)(o->depth ? o->depth : 32) / 8}; memcpy(b, v, 16); *(u16 *)(b + 16) = 1; *(u16 *)(b + 18) = (u16)(o->depth ? o->depth : 32); putp(b + (is32 ? 20 : 24), 0, o->bits ? o->bits : o->deep ? (u64)o->deep->mem : o->depth ? (u64)o->s->px : 0); if (out) memcpy(out, b, (u32)cap < n ? (size_t)cap : n); return n; }
  if (o->type == PEN) { u32 v[4] = {(u32)o->style, (u32)o->width, 0, o->color}; if (out) memcpy(out, v, cap < 16 ? (size_t)cap : 16); return 16; }
  if (o->type == BRUSH) { u8 b[16] = {0}; u32 v[2] = {o->s ? 3 : (u32)(o->style == 1), o->color}, n = is32 ? 12 : 16; memcpy(b, v, 8); if (out) memcpy(out, b, (u32)cap < n ? (size_t)cap : n); return n; }
  return 0;
}

// ---------- fonts that a program brings ----------
static CGFontRef brought[64]; static u32 brought_n; // shortcut: 64 in the life of a program
static H WIN AddFontMemResourceEx_(const u8 *data, u32 n, void *reserved, u32 *count) {
  if (!data || !n || brought_n >= 64) { last_error = 87; return NULL; }
  CFDataRef bytes = CFDataCreate(NULL, data, n); CGDataProviderRef from = CGDataProviderCreateWithCFData(bytes); CFRelease(bytes);
  CGFontRef f = CGFontCreateWithDataProvider(from); CGDataProviderRelease(from); if (!f) { last_error = 87; return NULL; }
  CFErrorRef why = NULL; int added = CTFontManagerRegisterGraphicsFont(f, &why); long code = why ? (long)CFErrorGetCode(why) : 0; if (why) CFRelease(why);
  if (!added && code != kCTFontManagerErrorAlreadyRegistered && code != kCTFontManagerErrorDuplicatedName) { CGFontRelease(f); last_error = 87; return NULL; }
  if (count) *count = 1;
  u32 i = __atomic_fetch_add(&brought_n, 1, __ATOMIC_SEQ_CST); brought[i] = f; return (H)(u64)(0x5F000001u + 2 * i);
}
static u32 WIN RemoveFontMemResourceEx_(H h) {
  u32 i = ((u32)(u64)h - 0x5F000001u) / 2; if (((u64)h & 1) == 0 || i >= brought_n || !brought[i]) return fail(87);
  CTFontManagerUnregisterGraphicsFont(brought[i], NULL); CGFontRelease(brought[i]); brought[i] = NULL; return 1;
}
// ---------- fonts ----------
static const char *mac_face(const char *face) { // the Mac font that stands for a Windows one
  static const char *const same[][2] = {{"MS Shell Dlg", "Tahoma"}, {"MS Shell Dlg 2", "Tahoma"}, {"MS Sans Serif", "Tahoma"}, {"Microsoft Sans Serif", "Tahoma"}, {"System", "Tahoma"}, {"Segoe UI", "Tahoma"}, {"Segoe UI Semibold", "Tahoma"}, {"", "Tahoma"}, {"Courier", "Courier New"}, {"Consolas", "Menlo"}, {"Lucida Console", "Menlo"}, {"Fixedsys", "Menlo"}, {"Calibri", "Helvetica"}, {"MS Serif", "Times New Roman"}, {"Marlett", "Tahoma"}};
  for (size_t i = 0; i < sizeof same / sizeof *same; i++) if (!strcasecmp(face, same[i][0])) return same[i][1]; return face;
}
static CTFontRef styled(CTFontRef f, int bold, int italic) { // takes f over
  CTFontSymbolicTraits t = (bold ? kCTFontBoldTrait : 0) | (italic ? kCTFontItalicTrait : 0); if (t) { CTFontRef g = CTFontCreateCopyWithSymbolicTraits(f, 0, NULL, t, t); if (g) { CFRelease(f); f = g; } }
  return f;
}
CTFontRef named_font(const char *face, double size, int bold, int italic) {
  CFStringRef n = CFStringCreateWithCString(NULL, mac_face(face), kCFStringEncodingUTF8); CTFontRef f = CTFontCreateWithName(n, size, NULL); CFRelease(n); return styled(f, bold, italic);
}
int has_face(const char *face) { // whether the Mac has it, and does not just give another one
  CTFontRef f = named_font(face, 12, 0, 0); CFStringRef n = CTFontCopyFamilyName(f); char got[200] = ""; CFStringGetCString(n, got, sizeof got, kCFStringEncodingUTF8); CFRelease(n); CFRelease(f);
  return !strcasecmp(got, mac_face(face)) || !strcasecmp(got, face);
}
static Object *font(u32 h) { // makes the Mac font at first use
  Object *o = object(h, FONT); if (!o) { u32 d; o = stock_of(17, &d); } if (o->ct) return o; LOCK();
  char *face = dup8(o->lf.face); double size = o->lf.height < 0 ? -o->lf.height : o->lf.height ? o->lf.height : 13; CTFontRef f = named_font(face, size, 0, 0);
  if (o->lf.height > 0) { double cell = CTFontGetAscent(f) + CTFontGetDescent(f); CTFontRef g = CTFontCreateCopyWithAttributes(f, size * size / cell, NULL, NULL); CFRelease(f); f = g; } // the height of a line, not of the letters
  f = styled(f, o->lf.weight >= 600, o->lf.italic);
  o->ascent = (int)lround(CTFontGetAscent(f)); o->high = o->ascent + (int)lround(CTFontGetDescent(f)); o->ct = f; free(face); u16 abc[52]; for (int i = 0; i < 26; i++) { abc[i] = (u16)('A' + i); abc[26 + i] = (u16)('a' + i); }
  o->average = (text_width(h, abc, 52) + 26) / 52; UNLOCK(); return o;
}
int font_height(u32 h) { return font(h)->high; } int font_average(u32 h) { return font(h)->average; }
// Letters stand at whole pixels, as in Windows. Those the font does not have come from another one.
static float letter(Object *f, const u16 *s, int n, int *used, CTFontRef *from, CGGlyph *g) { // *from must be released when it is not f->ct
  *used = n > 1 && s[0] >> 10 == 0x36 && s[1] >> 10 == 0x37 ? 2 : 1; CGGlyph two[2] = {0}; *from = f->ct; if (*used == 1 && s[0] < 256 && f->wide[s[0]] && !g) return f->wide[s[0]];
  if (!CTFontGetGlyphsForCharacters(f->ct, s, two, *used)) { CFStringRef t = CFStringCreateWithCharacters(NULL, s, *used); CTFontRef other = CTFontCreateForString(f->ct, t, CFRangeMake(0, *used)); CFRelease(t); if (other) { if (CTFontGetGlyphsForCharacters(other, s, two, *used)) *from = other; else CFRelease(other); } }
  CGSize a; CTFontGetAdvancesForGlyphs(*from, kCTFontOrientationHorizontal, two, &a, 1); if (g) *g = two[0]; float w = s[0] < 32 ? 0 : (float)lround(a.width); if (*used == 1 && s[0] < 256) f->wide[s[0]] = w; return w;
}
int text_width(u32 h, const u16 *s, int n) { LOCK(); Object *f = font(h); float x = 0; for (int i = 0; i < n;) { int k; CTFontRef c; x += letter(f, s + i, n - i, &k, &c, NULL); if (c != f->ct) CFRelease(c); i += k; } UNLOCK(); return (int)x; }

// ---------- drawing ----------
static void rgba(CGContextRef c, u32 color) { CGContextSetRGBFillColor(c, (color & 0xFF) / 255.0, (color >> 8 & 0xFF) / 255.0, (color >> 16 & 0xFF) / 255.0, 1); }
static u32 deep_get(const Deep *p, const u8 *row, int x) { // the color of one pixel in the program's memory
  if (p->depth == 24) return row[3 * x] | row[3 * x + 1] << 8 | (u32)row[3 * x + 2] << 16;
  if (p->depth == 16) { u32 w = row[2 * x] | row[2 * x + 1] << 8, v = 0; for (int c = 0; c < 3; c++) { u32 m = p->mask[c]; v = v << 8 | (m ? ((w & m) >> __builtin_ctz(m)) * 255 / (m >> __builtin_ctz(m)) : 0); } return v; }
  u32 per = 8 / p->depth; return p->palette[row[x / per] >> (8 - p->depth * (x % per + 1)) & ((1u << p->depth) - 1)];
}
// shortcut: the whole bitmap is carried over around each GDI call, which is slow for many single pixels in a big one
static void deep_in(Object *b) { // from the program's memory into the surface. Rows stay in their order
  Deep *p = b ? b->deep : NULL; if (!p) return;
  for (int y = 0; y < b->s->h; y++) { const u8 *from = p->mem + (size_t)y * p->stride; u32 *to = b->s->px + (size_t)y * b->s->w; for (int x = 0; x < b->s->w; x++) to[x] = 0xFF000000 | deep_get(p, from, x); }
}
static u32 nearest(const Deep *p, u32 v) { // the number of the closest color
  u32 best = 0; long far = 1 << 30; for (u32 i = 0; i < p->colors && far; i++) { long d = 0; for (int c = 0; c < 24; c += 8) { long a = (long)(v >> c & 255) - (long)(p->palette[i] >> c & 255); d += a * a; } if (d < far) { far = d; best = i; } } return best;
}
static void deep_out(Object *b) { // from the surface back into the program's memory
  Deep *p = b ? b->deep : NULL; if (!p) return; u32 seen = ~0u, index = 0;
  for (int y = 0; y < b->s->h; y++) { u8 *to = p->mem + (size_t)y * p->stride; const u32 *from = b->s->px + (size_t)y * b->s->w;
    for (int x = 0; x < b->s->w; x++) { u32 v = from[x] & 0xFFFFFF;
      if (deep_get(p, to, x) == v) continue; // only what was drawn: two palette entries may have one color, and 16 bits do not convert back exactly
      if (p->depth == 24) { to[3 * x] = (u8)v; to[3 * x + 1] = (u8)(v >> 8); to[3 * x + 2] = (u8)(v >> 16); }
      else if (p->depth == 16) { u32 w = 0; for (int c = 0; c < 3; c++) { u32 m = p->mask[c]; if (m) w |= ((v >> (16 - 8 * c) & 255) * (m >> __builtin_ctz(m)) + 127) / 255 << __builtin_ctz(m); } to[2 * x] = (u8)w; to[2 * x + 1] = (u8)(w >> 8); }
      else { if (v != seen) { seen = v; index = nearest(p, v); } u32 per = 8 / p->depth, shift = 8 - p->depth * (x % per + 1), m = (1u << p->depth) - 1; to[x / per] = (u8)((to[x / per] & ~(m << shift)) | index << shift); }
    } }
}
static Object *drawn_into; // a bitmap of that kind that is being drawn into. ui is held
static Surface *target(Object *d) { if (d->type != DC) return NULL; if (d->w) return surface_of(d->w); Object *b = object(d->bmp, BITMAP); deep_in(b); return b ? b->s : NULL; }
H new_dc(Window *w, const Box *clip, int whole) { // clip: in the window's client area. whole: do not leave out the children
  LOCK(); u32 h; Object o = {.type = DC, .w = w, .back = 0xFFFFFF, .own_brush = 0xFFFFFF, .mode = 2, .rop = 13}; stock_of(0, &h); o.brush = h; stock_of(7, &h); o.pen = h; stock_of(13, &h); o.font = h; Spot at = origin(w); o.ox = at.x; o.oy = at.y; Surface *s = surface_of(w);
  Box c = client(w); c = (Box){at.x, at.y, at.x + c.r, at.y + c.b}; if (clip) { if (clip->l + at.x > c.l) c.l = clip->l + at.x; if (clip->t + at.y > c.t) c.t = clip->t + at.y; if (clip->r + at.x < c.r) c.r = clip->r + at.x; if (clip->b + at.y < c.b) c.b = clip->b + at.y; }
  for (Window *p = w->parent; p; p = p->parent) { Spot q = origin(p); Box i = client(p); if (q.x > c.l) c.l = q.x; if (q.y > c.t) c.t = q.y; if (q.x + i.r < c.r) c.r = q.x + i.r; if (q.y + i.b < c.b) c.b = q.y + i.b; }
  if (s) { if (c.r > s->w) c.r = s->w; if (c.b > s->h) c.b = s->h; } if (c.r < c.l) c.r = c.l; if (c.b < c.t) c.b = c.t; o.clip = c;
  if (!whole && w->style & 0x02000000) for (Window *k = w->child; k; k = k->next) if (k->style & 0x10000000 && !see_through(k)) { o.hole = need(realloc(o.hole, (size_t)(o.holes + 1) * sizeof(Box))); o.hole[o.holes++] = (Box){k->r.l + at.x, k->r.t + at.y, k->r.r + at.x, k->r.b + at.y}; }
  if (!whole && w->style & 0x04000000 && w->parent) { Spot q = origin(w->parent); for (Window *k = w->parent->child; k && k != w; k = k->next) if (k->style & 0x10000000 && !see_through(k)) { o.hole = need(realloc(o.hole, (size_t)(o.holes + 1) * sizeof(Box))); o.hole[o.holes++] = (Box){k->r.l + q.x, k->r.t + q.y, k->r.r + q.x, k->r.b + q.y}; } } // the windows above it
  o.full = o.clip; o.base = o.holes; h = add(&o); UNLOCK(); return (H)(u64)h;
}
H WIN CreateCompatibleDC_(H like) { u32 h; Object o = {.type = DC, .back = 0xFFFFFF, .own_brush = 0xFFFFFF, .mode = 2, .rop = 13}; stock_of(0, &h); o.brush = h; stock_of(7, &h); o.pen = h; stock_of(13, &h); o.font = h; return (H)(u64)add(&o); }
static H WIN CreateDCW_(const u16 *driver, const u16 *device, const u16 *port, const void *mode) { return CreateCompatibleDC_(NULL); } // shortcut: nobody can draw on the screen itself
static H WIN CreateICW_(const u16 *driver, const u16 *device, const u16 *port, const void *mode) { return CreateCompatibleDC_(NULL); } // for asking about a device
u32 WIN DeleteDC_(H dc) { return object((u64)dc, DC) ? drop((u64)dc) : 0; }
static void changed(Object *d) { if (d->w) top_of(d->w)->changed = 1; }
static int inside(const Object *d, int x, int y) { if (x < d->clip.l || x >= d->clip.r || y < d->clip.t || y >= d->clip.b) return 0; for (int i = 0; i < d->holes; i++) if (x >= d->hole[i].l && x < d->hole[i].r && y >= d->hole[i].t && y < d->hole[i].b) return 0; return 1; }
static Spot corner(const Object *d) { return d->w ? origin(d->w) : (Spot){0, 0}; } static void place(Object *d) { Spot o = corner(d); d->ox = o.x + d->view.x - d->win.x; d->oy = o.y + d->view.y - d->win.y; }
static void narrow(Object *d, Box b) { // the clip, in the surface. An empty one must not look like one that nobody has set
  Surface *s = target(d); if (!d->w && !d->clip.r) d->clip = s ? (Box){0, 0, s->w, s->h} : b; Box *c = &d->clip; if (b.l > c->l) c->l = b.l; if (b.t > c->t) c->t = b.t; if (b.r < c->r) c->r = b.r; if (b.b < c->b) c->b = b.b; if (c->r <= c->l || c->b <= c->t) *c = (Box){1, 1, 1, 1}; d->clipped = 1;
}
static u32 *spot(const Object *d, Surface *s, int x, int y) { Object *b = d->w ? NULL : object(d->bmp, BITMAP); return s->px + (b && b->style ? s->h - 1 - y : y) * s->w + x; } // the pixels of some bitmaps begin with the last row
static int paint_of(const Object *d, u64 brush, u32 *color) { Object *o = object(brush, BRUSH); if (!o || o->style != 18) return brush_color(brush, color); *color = d->own_brush; return 1; } static u32 pen_color(const Object *d, const Object *p) { return p->style == 19 ? d->own_pen : p->color; }
static Surface *begin(H dc, Object **out) { // ui stays held until done(). The CGContext then draws in the DC's own coordinates and clip
  LOCK(); Object *d = object((u64)dc, DC); Surface *s = d ? target(d) : NULL; if (!s) { UNLOCK(); return NULL; } if (!d->w && d->clip.r == 0) d->clip = (Box){0, 0, s->w, s->h}; *out = d; changed(d);
  CGContextSaveGState(s->cg); CGContextClipToRect(s->cg, CGRectMake(d->clip.l, d->clip.t, d->clip.r - d->clip.l, d->clip.b - d->clip.t));
  if (d->holes) { CGContextBeginPath(s->cg); CGContextAddRect(s->cg, CGRectMake(-10, -10, s->w + 20, s->h + 20)); for (int i = 0; i < d->holes; i++) { CGContextClipToRect(s->cg, CGRectMake(-10, -10, s->w + 20, s->h + 20)); CGContextBeginPath(s->cg); CGContextAddRect(s->cg, CGRectMake(-10, -10, s->w + 20, s->h + 20)); CGContextAddRect(s->cg, CGRectMake(d->hole[i].l, d->hole[i].t, d->hole[i].r - d->hole[i].l, d->hole[i].b - d->hole[i].t)); CGContextEOClip(s->cg); } }
  CGContextTranslateCTM(s->cg, d->ox, d->oy); if (!d->w) { Object *b = object(d->bmp, BITMAP); if (b && b->deep) drawn_into = b; } return s;
}
static void done(Surface *s) { CGContextRestoreGState(s->cg); if (drawn_into && drawn_into->s == s) { deep_out(drawn_into); drawn_into = NULL; } UNLOCK(); }
static u32 mixed(u32 rop, u32 p, u32 s, u32 d) { if (rop == 0xCC) return s; u32 r = 0; for (int i = 0; i < 8; i++) if (rop >> i & 1) r |= (i & 4 ? p : ~p) & (i & 2 ? s : ~s) & (i & 1 ? d : ~d); return r; } // Windows has one bit in its code for each case of pen, source and what is there
static u32 brush_at(const Object *d, const Object *b, u32 plain, int x, int y, u32 there) { // x, y: in the surface
  if (!b || !b->s) return plain; Spot o = corner(d); int i = (x - o.x - d->tile.x) % b->s->w, j = (y - o.y - d->tile.y) % b->s->h; if (i < 0) i += b->s->w; if (j < 0) j += b->s->h; u32 v = b->s->px[j * b->s->w + i]; return v >> 24 ? v : d->mode == 2 ? pixel(d->back) : there;
}
u32 fill(H dc, const Box *b, u32 color) { Object *d; Surface *s = begin(dc, &d); if (!s) return 0; CGContextSetShouldAntialias(s->cg, 0); rgba(s->cg, color); if (b->r > b->l && b->b > b->t) CGContextFillRect(s->cg, CGRectMake(b->l, b->t, b->r - b->l, b->b - b->t)); done(s); return 1; }
void hline(H dc, int x, int y, int n, u32 c) { Box b = {x, y, x + n, y + 1}; fill(dc, &b, c); } void vline(H dc, int x, int y, int n, u32 c) { Box b = {x, y, x + 1, y + n}; fill(dc, &b, c); }
void frame(H dc, const Box *b, u32 c) { int w = b->r - b->l, h = b->b - b->t; hline(dc, b->l, b->t, w, c); hline(dc, b->l, b->b - 1, w, c); vline(dc, b->l, b->t, h, c); vline(dc, b->r - 1, b->t, h, c); }
void focus_box(H dc, const Box *b) { Object *d; Surface *s = begin(dc, &d); if (!s) return; for (int x = b->l; x < b->r; x++) for (int k = 0; k < 2; k++) { int y = k ? b->b - 1 : b->t, X = x + d->ox, Y = y + d->oy; if ((x + y) % 2 == 0 && inside(d, X, Y) && X >= 0 && Y >= 0 && X < s->w && Y < s->h) *spot(d, s, X, Y) ^= 0xFFFFFF; } for (int y = b->t + 1; y < b->b - 1; y++) for (int k = 0; k < 2; k++) { int x = k ? b->r - 1 : b->l, X = x + d->ox, Y = y + d->oy; if ((x + y) % 2 == 0 && inside(d, X, Y) && X >= 0 && Y >= 0 && X < s->w && Y < s->h) *spot(d, s, X, Y) ^= 0xFFFFFF; } done(s); } // drawn twice, it is gone again
void draw_check(H dc, int x, int y, int round, int on, int gray) { // 13 by 13
  Object *d; Surface *s = begin(dc, &d); if (!s) return; CGRect r = CGRectMake(x + 0.5, y + 0.5, 12, 12); double g = gray ? 0.75 : 0.35; CGContextSetRGBFillColor(s->cg, 1, 1, 1, 1); CGContextSetRGBStrokeColor(s->cg, g, g, g, 1);
  if (round) { CGContextFillEllipseInRect(s->cg, r); CGContextStrokeEllipseInRect(s->cg, r); if (on) { CGContextSetRGBFillColor(s->cg, g, g, g, 1); CGContextFillEllipseInRect(s->cg, CGRectMake(x + 3.5, y + 3.5, 6, 6)); } }
  else { CGContextFillRect(s->cg, r); CGContextStrokeRect(s->cg, r); if (on == 2) { CGContextSetRGBFillColor(s->cg, g, g, g, 1); CGContextFillRect(s->cg, CGRectMake(x + 3, y + 3, 7, 7)); } else if (on) { CGContextSetLineWidth(s->cg, 1.8); CGContextMoveToPoint(s->cg, x + 3, y + 6.5); CGContextAddLineToPoint(s->cg, x + 5.5, y + 9.2); CGContextAddLineToPoint(s->cg, x + 10.2, y + 3.4); CGContextStrokePath(s->cg); } }
  done(s);
}
void draw_arrow(H dc, int x, int y, u32 color) { for (int i = 0; i < 4; i++) hline(dc, x + i, y + i, 7 - 2 * i, color); } // points down
void text_at(H dc, int x, int y, const u16 *t, int n) { // the top left corner of the text
  Object *d; Surface *s = begin(dc, &d); if (!s) return; Object *f = font(d->font); int width = 0;
  if (d->mode == 2 || f->lf.underline) width = text_width(d->font, t, n); if (d->mode == 2) { rgba(s->cg, d->back); CGContextFillRect(s->cg, CGRectMake(x, y, width, f->high)); }
  rgba(s->cg, d->text); CGContextSetTextMatrix(s->cg, CGAffineTransformMakeScale(1, -1)); CGContextSetShouldSmoothFonts(s->cg, 0); double at = x;
  for (int i = 0; i < n;) { int k; CTFontRef c; CGGlyph g; double w = letter(f, t + i, n - i, &k, &c, &g); CGPoint p = CGPointMake(at, -(y + f->ascent)); /* the text matrix turns places upside down as well */ if (g) CTFontDrawGlyphs(c, &g, &p, 1, s->cg); if (c != f->ct) CFRelease(c); at += w; i += k; }
  if (f->lf.underline) CGContextFillRect(s->cg, CGRectMake(x, y + f->ascent + 1, width, 1)); if (f->lf.strike) CGContextFillRect(s->cg, CGRectMake(x, y + f->ascent - f->ascent / 3, width, 1)); done(s);
}

// DrawText: lines, words that wrap, alignment, and & in front of the letter for the keyboard.
enum { CENTER = 1, RIGHT = 2, VCENTER = 4, BOTTOM = 8, WRAP = 0x10, ONE_LINE = 0x20, TABS = 0x40, NO_CLIP = 0x100, MEASURE = 0x400, NO_PREFIX = 0x800, ELLIPSIS = 0x8000 | 0x4000 | 0x40000 };
int draw_text(H dc, const u16 *s, int n, Box *b, u32 flags) {
  LOCK(); Object *d = object((u64)dc, DC); if (!d) { UNLOCK(); return 0; } u32 f = d->font; int high = font_height(f), room = b->r - b->l, most = 0; if (n < 0) n = (int)wlen(s);
  u16 *t = need(malloc(((size_t)n + 4) * 2)); int len = 0; int *under = need(calloc((size_t)n + 4, sizeof(int))); // the text without the & signs
  for (int i = 0; i < n; i++) { if (s[i] == '&' && !(flags & NO_PREFIX)) { if (i + 1 < n && s[i + 1] == '&') i++; else { under[len] = 1; continue; } } if (s[i] == '\r' && (flags & ONE_LINE || (i + 1 < n && s[i + 1] == '\n'))) continue; t[len++] = s[i] == '\t' || (flags & ONE_LINE && s[i] == '\n') ? ' ' : s[i]; } // shortcut: a tab is one space
  struct { int at, n, w; } *line = NULL; int lines = 0;
  for (int i = 0; i <= len;) {
    int e = i; while (e < len && t[e] != '\n' && t[e] != '\r') e++; int end = e, next = e + 1;
    if (flags & ONE_LINE) end = len, next = len + 1;
    else if (flags & WRAP && text_width(f, t + i, e - i) > room) { int cut = 0; for (int k = i; k <= e; k++) if ((k == e || t[k] == ' ') && k > i) { if (text_width(f, t + i, k - i) <= room) cut = k; else break; } if (cut) { end = cut; next = cut; while (next < e && t[next] == ' ') next++; } else { end = i + 1; while (end < e && t[end] != ' ' && text_width(f, t + i, end + 1 - i) <= room) end++; next = end; while (next < e && t[next] == ' ') next++; } if (next >= e && e >= len) next = len + 1; }
    line = need(realloc(line, (size_t)(lines + 1) * sizeof *line)); int w = text_width(f, t + i, end - i); line[lines].at = i; line[lines].n = end - i; line[lines++].w = w; if (w > most) most = w; i = next;
    if (i == len && len && !(t[len - 1] == '\n')) break;
  }
  int total = lines * high, y = b->t; if (flags & ONE_LINE) { if (flags & VCENTER) y = b->t + (b->b - b->t - high) / 2; else if (flags & BOTTOM) y = b->b - high; }
  if (flags & MEASURE) { b->r = b->l + most; b->b = b->t + total; }
  else {
    Box keep = d->clip; int holes = d->holes; if (!(flags & NO_CLIP)) { Box c = {b->l + d->ox, b->t + d->oy, b->r + d->ox, b->b + d->oy}; Surface *su = target(d); if (!d->w && !d->clip.r && su) d->clip = (Box){0, 0, su->w, su->h}; if (c.l > d->clip.l) d->clip.l = c.l; if (c.t > d->clip.t) d->clip.t = c.t; if (c.r < d->clip.r) d->clip.r = c.r; if (c.b < d->clip.b) d->clip.b = c.b; if (d->clip.r < d->clip.l) d->clip.r = d->clip.l; if (d->clip.b < d->clip.t) d->clip.b = d->clip.t; } (void)holes;
    for (int i = 0; i < lines; i++, y += high) {
      int m = line[i].n, w = line[i].w; u16 *cut = NULL; if (flags & ELLIPSIS && w > room && lines == 1) { cut = need(malloc(((size_t)m + 4) * 2)); while (m > 0) { memcpy(cut, t + line[i].at, (size_t)m * 2); cut[m] = cut[m + 1] = cut[m + 2] = '.'; w = text_width(f, cut, m + 3); if (w <= room) break; m--; } m += 3; }
      int x = flags & CENTER ? b->l + (room - w) / 2 : flags & RIGHT ? b->r - w : b->l; const u16 *p = cut ? cut : t + line[i].at; text_at(dc, x, y, p, m);
      if (!(flags & 0x100000) && !cut) for (int k = 0; k < m; k++) if (under[line[i].at + k]) hline(dc, x + text_width(f, p, k), y + font(f)->ascent + 1, text_width(f, p + k, 1), d->text);
      free(cut);
    }
    d->clip = keep;
  }
  free(line); free(under); free(t); UNLOCK(); return total;
}

// ---------- pictures ----------
Surface *picture(u64 h) { // with the first row at the top
  Object *o = object(h, 0); if (!o || (o->type != BITMAP && o->type != ICON)) return NULL; if (o->deep) { LOCK(); deep_in(o); UNLOCK(); } if (!o->style || o->type == ICON) return o->s; LOCK(); surface_free(o->up); o->up = surface(o->s->w, o->s->h); for (int y = 0; o->up && y < o->s->h; y++) memcpy(o->up->px + y * o->s->w, o->s->px + (o->s->h - 1 - y) * o->s->w, (size_t)o->s->w * 4); UNLOCK(); return o->up;
}
void draw_surface(H dc, const Surface *p, int x, int y, int w, int h, int alpha) {
  Object *d; Surface *s = begin(dc, &d); if (!s) return; CGDataProviderRef data = CGDataProviderCreateWithData(NULL, p->px, (size_t)p->w * (size_t)p->h * 4, NULL);
  CGImageRef i = CGImageCreate((size_t)p->w, (size_t)p->h, 8, 32, (size_t)p->w * 4, rgb(), (alpha ? kCGImageAlphaPremultipliedFirst : kCGImageAlphaNoneSkipFirst) | kCGBitmapByteOrder32Little, data, NULL, 0, kCGRenderingIntentDefault);
  CGContextTranslateCTM(s->cg, x, y + h); CGContextScaleCTM(s->cg, 1, -1); CGContextSetInterpolationQuality(s->cg, p->w == w && p->h == h ? kCGInterpolationNone : kCGInterpolationHigh); CGContextDrawImage(s->cg, CGRectMake(0, 0, w, h), i); CGImageRelease(i); CGDataProviderRelease(data); done(s);
}
// A Windows bitmap in memory: header, colors, pixels from the bottom row up. Untrusted, so every read is checked. half: an icon, whose second half is its mask.
static Surface *read_dib(const u8 *p, size_t n, size_t pixels, int half) {
  if (n < 40) return NULL; u32 head = *(u32 *)p; i32 w, h; int depth, packed = 0; u32 used = 0; if (head == 12) { w = *(u16 *)(p + 4); h = *(u16 *)(p + 6); depth = *(u16 *)(p + 10); } else { if (head < 40) return NULL; w = *(i32 *)(p + 4); h = *(i32 *)(p + 8); depth = *(u16 *)(p + 14); packed = *(i32 *)(p + 16); used = *(u32 *)(p + 32); }
  int down = h < 0; if (down) h = -h; if (half) h /= 2; if (w <= 0 || h <= 0 || w > 20000 || h > 20000 || (packed && packed != 3 && !(packed == 1 && depth == 8) && !(packed == 2 && depth == 4))) return NULL;
  u32 colors = depth <= 8 ? used && used <= 256 ? used : 1u << depth : 0, each = head == 12 ? 3 : 4; size_t table = head + (packed == 3 && head == 40 ? 12 : 0); if (!pixels) pixels = table + (size_t)colors * each; if (table + (size_t)colors * each > n || pixels > n) return NULL;
  u32 mask[3] = {depth == 16 ? 0x7C00 : 0xFF0000, depth == 16 ? 0x3E0 : 0xFF00, depth == 16 ? 0x1F : 0xFF}; if (packed == 3) { if (n < 52) return NULL; memcpy(mask, p + 40, 12); }
  Surface *s = surface(w, h); if (!s) return NULL; size_t row = ((size_t)w * (size_t)depth + 31) / 32 * 4, avail = n - pixels; const u8 *q = p + pixels; int seen_alpha = 0;
  #define COLOR(k) ({ u32 k_ = (k); const u8 *c_ = p + table + (size_t)k_ * each; k_ < colors ? 0xFF000000u | (u32)c_[2] << 16 | (u32)c_[1] << 8 | c_[0] : 0xFF000000u; })
  #define PART(v, m) ((m) ? (u32)((u64)((v) & (m)) * 255 / (m)) : 0)
  if (packed == 1 || packed == 2) { // run lengths
    int x = 0, y = h - 1; for (size_t i = 0; i + 1 < avail;) { u8 c = q[i], v = q[i + 1]; i += 2;
      if (c) { for (int k = 0; k < c; k++, x++) if (x < w && y >= 0) s->px[y * w + x] = COLOR(packed == 1 ? v : k & 1 ? v & 15 : v >> 4); } else if (v == 0) { x = 0; y--; } else if (v == 1) break; else if (v == 2) { if (i + 1 < avail) { x += q[i]; y -= q[i + 1]; } i += 2; }
      else { for (int k = 0; k < v; k++, x++) { size_t at = i + (size_t)(packed == 1 ? k : k / 2); if (at < avail && x < w && y >= 0) s->px[y * w + x] = COLOR(packed == 1 ? q[at] : k & 1 ? q[at] & 15 : q[at] >> 4); } i += packed == 1 ? (v + 1u) & ~1u : ((v + 1u) / 2 + 1) & ~1u; } }
  } else for (int y = 0; y < h; y++) {
    size_t at = (size_t)(down ? y : h - 1 - y) * row; if (at + row > avail) continue; const u8 *r = q + at; u32 *o = s->px + y * w;
    for (int x = 0; x < w; x++) switch (depth) {
      case 1: o[x] = COLOR(r[x / 8] >> (7 - x % 8) & 1u); break; case 4: o[x] = COLOR(r[x / 2] >> (x & 1 ? 0 : 4) & 15u); break; case 8: o[x] = COLOR(r[x]); break;
      case 16: { u32 v = *(const u16 *)(r + 2 * x); o[x] = 0xFF000000 | PART(v, mask[0]) << 16 | PART(v, mask[1]) << 8 | PART(v, mask[2]); break; } case 24: o[x] = 0xFF000000 | (u32)r[3 * x + 2] << 16 | (u32)r[3 * x + 1] << 8 | r[3 * x]; break;
      case 32: { u32 v = *(const u32 *)(r + 4 * x); if (packed == 3) v = (v & 0xFF000000) | PART(v, mask[0]) << 16 | PART(v, mask[1]) << 8 | PART(v, mask[2]); if (v >> 24) seen_alpha = 1; o[x] = v; break; } default: surface_free(s); return NULL; }
  }
  if (half) {
    size_t from = row * (size_t)h, mrow = ((size_t)w + 31) / 32 * 4;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { u32 *o = s->px + y * w + x; if (depth == 32 && seen_alpha) { u32 a = *o >> 24; *o = a << 24 | ((*o >> 16 & 255) * a / 255) << 16 | ((*o >> 8 & 255) * a / 255) << 8 | (*o & 255) * a / 255; continue; } size_t at = from + (size_t)(h - 1 - y) * mrow + (size_t)x / 8; int clear = at < avail && q[at] >> (7 - x % 8) & 1; *o = clear ? 0 : *o | 0xFF000000; }
  } else for (int i = 0; i < w * h; i++) s->px[i] |= 0xFF000000;
  return s;
}
static Surface *read_png(const u8 *p, size_t n) {
  CFDataRef d = CFDataCreate(NULL, p, (CFIndex)n); CGImageSourceRef src = CGImageSourceCreateWithData(d, NULL); CGImageRef i = src ? CGImageSourceCreateImageAtIndex(src, 0, NULL) : NULL; Surface *s = NULL; if (i && CGImageGetWidth(i) <= 4096 && CGImageGetHeight(i) <= 4096) { s = surface((int)CGImageGetWidth(i), (int)CGImageGetHeight(i)); CGContextSaveGState(s->cg); CGContextTranslateCTM(s->cg, 0, s->h); CGContextScaleCTM(s->cg, 1, -1); CGContextDrawImage(s->cg, CGRectMake(0, 0, s->w, s->h), i); CGContextRestoreGState(s->cg); }
  if (i) CGImageRelease(i); if (src) CFRelease(src); CFRelease(d); return s;
}
Surface *copied_picture(u32 kind, void *p) { // a picture that a program puts on the clipboard, the first row at the top. The caller frees it
  if (kind == 2) { Surface *s = picture((u64)p), *r = s ? surface(s->w, s->h) : NULL; if (r) memcpy(r->px, s->px, (size_t)s->w * (size_t)s->h * 4); return r; }
  u64 n = mem_size(p); return n >= 40 && n < 1u << 30 ? read_dib(p, n, 0, 0) : NULL; // the kinds of memory that hold a whole bitmap
}
static Surface *scaled(Surface *s, int w, int h) { if (!s || (s->w == w && s->h == h) || w <= 0 || h <= 0) return s; Surface *r = surface(w, h); CGImageRef i = CGBitmapContextCreateImage(s->cg); CGContextSaveGState(r->cg); CGContextTranslateCTM(r->cg, 0, h); CGContextScaleCTM(r->cg, 1, -1); CGContextSetInterpolationQuality(r->cg, kCGInterpolationHigh); CGContextDrawImage(r->cg, CGRectMake(0, 0, w, h), i); CGContextRestoreGState(r->cg); CGImageRelease(i); surface_free(s); return r; }
static Surface *read_icon(const u8 *p, size_t n) { return n > 8 && !memcmp(p, "\x89PNG", 4) ? read_png(p, n) : read_dib(p, n, 0, 1); }
static int better(int have, int now, int want) { return !have || (have < want ? now > have : now >= want && now < have); }
u64 load_picture(Module *m, u64 name, int icon, int w, int h, const char *file, int own_size) { // from a file, or from the program's resources
  u8 *f = NULL; size_t n = 0; if (file) { char *p = mac_path(file); int fd = open(p, O_RDONLY | O_CLOEXEC); struct stat st; free(p); if (fd < 0 || fstat(fd, &st) || st.st_size > 1 << 28) { if (fd >= 0) close(fd); last_error = 2; return 0; } n = (size_t)st.st_size; f = need(malloc(n + 1)); if (read(fd, f, n) != st.st_size) n = 0; close(fd); }
  Surface *s = NULL; Object o = {.type = icon ? ICON : BITMAP};
  if (!icon) { u32 size = 0; const u8 *r = file ? NULL : resource(m, 2, name, &size); if (file && n > 14 && !memcmp(f, "BM", 2)) s = read_dib(f + 14, n - 14, *(u32 *)(f + 10) > 14 ? *(u32 *)(f + 10) - 14 : 0, 0); else if (r) s = read_dib(r, size, 0, 0); if (!own_size) s = scaled(s, w, h); }
  else { // the best size: the smallest that is not too small
    int want = w > 0 ? w : 32, have = 0; const u8 *best = NULL; size_t len = 0; u32 size = 0; const u8 *g = file ? f : resource(m, 14, name, &size); size_t gn = file ? n : size, step = file ? 16 : 14; int count = g && gn >= 6 ? *(u16 *)(g + 4) : 0;
    for (int i = 0; i < count && 6 + step * (size_t)(i + 1) <= gn; i++) { const u8 *e = g + 6 + step * (size_t)i; int size1 = e[0] ? e[0] : 256; if (!better(have, size1, want)) continue; if (file) { u32 at = *(u32 *)(e + 12), k = *(u32 *)(e + 8); if (at > n || k > n - at) continue; best = f + at; len = k; } else { u32 k = 0; const u8 *r = resource(m, 3, *(u16 *)(e + 12), &k); if (!r) continue; best = r; len = k; } have = size1; }
    if (best) s = read_icon(best, len); s = scaled(s, want, h > 0 ? h : want);
  }
  free(f); if (!s) { last_error = 1812; return 0; } o.s = s; return add(&o);
}
static H WIN CreateCompatibleBitmap_(H dc, i32 w, i32 h) { Object o = {.type = BITMAP, .s = surface(w, h)}; if (!o.s) return NULL; for (int i = 0; i < o.s->w * o.s->h; i++) o.s->px[i] = 0xFF000000; return (H)(u64)add(&o); }
static H WIN CreateBitmap_(i32 w, i32 h, u32 planes, u32 depth, const u8 *bits) { Object o = {.type = BITMAP, .s = surface(w, h)}; if (!o.s) return NULL; size_t row = ((size_t)w * depth + 15) / 16 * 2; for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { const u8 *r = bits ? bits + row * (size_t)y : NULL; o.s->px[y * w + x] = !r ? 0xFF000000 : depth == 1 ? r[x / 8] >> (7 - x % 8) & 1 ? 0xFFFFFFFF : 0xFF000000 : depth == 32 ? *(u32 *)(r + 4 * x) | 0xFF000000 : 0xFF000000; } return (H)(u64)add(&o); }
static H WIN CreateDIBSection_(H dc, const u8 *info, u32 use, void *bits, H map, u32 off) { // the program writes the pixels itself. shortcut: not in a file mapping, and no compressed rows
  u32 head = *(u32 *)info; i32 w = *(i32 *)(info + 4), h = *(i32 *)(info + 8); int depth = *(u16 *)(info + 14), down = h < 0; if (down) h = -h; if (bits) putp(bits, 0, 0);
  u32 packed = head >= 40 ? *(u32 *)(info + 16) : ~0u;
  if ((depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 && depth != 32) || (packed != 0 && packed != 3) || (depth <= 8 && use) || w <= 0 || h <= 0 || w > 20000 || h > 20000) { last_error = 87; return NULL; }
  Object o = {.type = BITMAP, .depth = depth}; Surface *s = need(calloc(1, sizeof *s)); s->w = w; s->h = h; size_t stride = ((size_t)w * (size_t)depth + 31) / 32 * 4; u8 *mem = NULL;
  if (depth != 32 || is32) { mem = is32 ? low_alloc(stride * (size_t)h, 1) : calloc(stride, (size_t)h); if (!mem) { free(s); last_error = 8; return NULL; } if (is32) o.bits = (u32)(u64)mem; }
  if (depth == 32 && is32) s->px = (u32 *)mem; else { s->own = 1; s->px = need(calloc((size_t)w * (size_t)h, 4)); }
  if (depth != 32) {
    Deep *p = o.deep = need(calloc(1, sizeof *p)); p->mem = mem; p->depth = (u32)depth; p->stride = (u32)stride;
    if (depth <= 8) { u32 used = *(u32 *)(info + 32); p->colors = used && used < 1u << depth ? used : 1u << depth; memcpy(p->palette, info + head, p->colors * 4ul); for (u32 i = 0; i < p->colors; i++) p->palette[i] &= 0xFFFFFF; }
    if (depth == 16) { static const u32 usual[3] = {0x7C00, 0x03E0, 0x001F}; memcpy(p->mask, packed == 3 ? (const u32 *)(info + 40) : usual, 12); }
  }
  s->cg = CGBitmapContextCreate(s->px, (size_t)w, (size_t)h, 8, (size_t)w * 4, rgb(), kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little); if (down) { CGContextTranslateCTM(s->cg, 0, h); CGContextScaleCTM(s->cg, 1, -1); } o.s = s; o.style = !down; deep_in(&o);
  if (bits) putp(bits, 0, depth == 32 ? (u64)s->px : (u64)mem); return (H)(u64)add(&o);
}
static u32 WIN StretchBlt_(H dc, i32 x, i32 y, i32 w, i32 h, H from, i32 sx, i32 sy, i32 sw, i32 sh, u32 rop) {
  Object *d; LOCK(); rop = rop >> 16 & 0xFF; Object *f = object((u64)from, DC); Surface *q = f ? target(f) : NULL; int plain = (rop >> 2 & 0x33) == (rop & 0x33); /* no source in it */ Surface *s = !plain && !q ? NULL : begin(dc, &d); if (!s) { UNLOCK(); return 0; }
  if (rop == 0xCC && sw == w && sh == h && !d->holes) { // a plain copy, also inside one picture: row by row, and in the order that does not overwrite what is still needed
    int x0 = x + d->ox, y0 = y + d->oy, x1 = x0 + w, y1 = y0 + h, dx = sx + f->ox - x0, dy = sy + f->oy - y0; Box c = d->clip; if (x0 < c.l) x0 = c.l; if (y0 < c.t) y0 = c.t; if (x1 > c.r) x1 = c.r; if (y1 > c.b) y1 = c.b; if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > s->w) x1 = s->w; if (y1 > s->h) y1 = s->h; if (x0 + dx < 0) x0 = -dx; if (y0 + dy < 0) y0 = -dy; if (x1 + dx > q->w) x1 = q->w - dx; if (y1 + dy > q->h) y1 = q->h - dy;
    for (int k = 0; x1 > x0 && k < y1 - y0; k++) { int j = dy < 0 ? y1 - 1 - k : y0 + k; u32 *o = spot(d, s, x0, j); memmove(o, spot(f, q, x0 + dx, j + dy), (size_t)(x1 - x0) * 4); for (int i = 0; i < x1 - x0; i++) o[i] |= 0xFF000000; } done(s); UNLOCK(); return 1;
  }
  u32 color = 0; paint_of(d, d->brush, &color); color = pixel(color); Object *b = object(d->brush, BRUSH);
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { // shortcut: one pixel at a time, without smoothing
    int X = x + i + d->ox, Y = y + j + d->oy; if (X < 0 || Y < 0 || X >= s->w || Y >= s->h || !inside(d, X, Y)) continue; u32 v = 0;
    if (!plain) { int sX = sx + (sw == w ? i : (int)((i64)i * sw / w)) + f->ox, sY = sy + (sh == h ? j : (int)((i64)j * sh / h)) + f->oy; if (sX < 0 || sY < 0 || sX >= q->w || sY >= q->h) continue; v = *spot(f, q, sX, sY); }
    u32 *o = spot(d, s, X, Y); *o = mixed(rop, brush_at(d, b, color, X, Y, *o), v, *o) | 0xFF000000; }
  done(s); UNLOCK(); return 1;
}
static u32 WIN GdiAlphaBlend_(H dc, i32 x, i32 y, i32 w, i32 h, H from, i32 sx, i32 sy, i32 sw, i32 sh, u32 how) { // how: 0, 0, strength of the whole, 1 when each pixel has its own strength too
  Object *d; LOCK(); Object *f = object((u64)from, DC); Surface *q = f ? target(f) : NULL; Surface *s = q && w > 0 && h > 0 && sw > 0 && sh > 0 ? begin(dc, &d) : NULL; if (!s) { UNLOCK(); return 0; }
  u32 all = how >> 16 & 0xFF, own = how >> 24 & 1;
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
    int X = x + i + d->ox, Y = y + j + d->oy, a = sx + (int)((i64)i * sw / w) + f->ox, b = sy + (int)((i64)j * sh / h) + f->oy; if (X < 0 || Y < 0 || X >= s->w || Y >= s->h || a < 0 || b < 0 || a >= q->w || b >= q->h || !inside(d, X, Y)) continue;
    u32 *o = spot(d, s, X, Y), v = *spot(f, q, a, b), left = 255 - (own ? (v >> 24) * all / 255 : all), r = 0; for (int k = 0; k < 24; k += 8) { u32 c = ((v >> k & 0xFF) * all + (*o >> k & 0xFF) * left) / 255; r |= (c > 255 ? 255 : c) << k; } *o = r | 0xFF000000; }
  done(s); UNLOCK(); return 1;
}
static u32 WIN BitBlt_(H dc, i32 x, i32 y, i32 w, i32 h, H from, i32 sx, i32 sy, u32 rop) { return StretchBlt_(dc, x, y, w, h, from, sx, sy, w, h, rop); }
static u32 WIN PatBlt_(H dc, i32 x, i32 y, i32 w, i32 h, u32 rop) { return StretchBlt_(dc, x, y, w, h, NULL, 0, 0, w, h, rop); }
// Pixels in the program's own memory, which "info" describes: a header, and the colors when there are few.
Surface *dib(const u8 *info, const void *bits, i32 rows) { // rows: how many there are, when it is not the whole picture
  u32 head = *(u32 *)info; int old = head == 12; i32 w = old ? *(u16 *)(info + 4) : *(i32 *)(info + 4), h = rows ? rows : old ? *(u16 *)(info + 6) : abs(*(i32 *)(info + 8)); u32 depth = *(u16 *)(info + (old ? 10 : 14)), packed = old ? 0 : *(u32 *)(info + 16), used = old ? 0 : *(u32 *)(info + 32); if ((!old && head < 40) || head > 200 || w <= 0 || h <= 0 || w > 20000 || h > 20000 || used > 256) return NULL;
  size_t n = head + (packed == 3 && head == 40 ? 12 : 0) + (depth <= 8 ? used ? used : 1u << depth : 0) * (old ? 3 : 4), k = packed == 1 || packed == 2 ? *(u32 *)(info + 20) : ((size_t)w * depth + 31) / 32 * 4 * (size_t)h; u8 *all = need(malloc(n + k)); memcpy(all, info, n); memcpy(all + n, bits, k); if (rows && !old) *(i32 *)(all + 8) = *(i32 *)(info + 8) < 0 ? -rows : rows; Surface *s = read_dib(all, n + k, n, 0); free(all); return s;
}
static i32 WIN StretchDIBits_(H dc, i32 x, i32 y, i32 w, i32 h, i32 sx, i32 sy, i32 sw, i32 sh, const void *bits, const u8 *info, u32 use, u32 rop) {
  Object o = {.type = BITMAP, .s = bits && info ? dib(info, bits, 0) : NULL}; if (!o.s) return 0; int rows = o.s->h; if (*(u32 *)info == 12 || *(i32 *)(info + 8) > 0) sy = rows - sy - sh; /* they count from the bottom */ u32 b = add(&o); H from = CreateCompatibleDC_(NULL); SelectObject_(from, (H)(u64)b); u32 good = StretchBlt_(dc, x, y, w, h, from, sx, sy, sw, sh, rop); DeleteDC_(from); drop(b); return good ? rows : 0;
}
static i32 WIN SetDIBits_(H dc, H bmp, u32 start, u32 rows, const void *bits, const u8 *info, u32 use) {
  LOCK(); Object *b = object((u64)bmp, BITMAP); deep_in(b); Surface *s = b && bits && info && rows && rows <= 20000 ? dib(info, bits, (i32)rows) : NULL; if (!s) { UNLOCK(); return 0; } int down = *(u32 *)info != 12 && *(i32 *)(info + 8) < 0, first = down ? (int)start : b->s->h - (int)start - (int)rows;
  for (int y = 0; y < s->h; y++) { int to = first + y; if (to >= 0 && to < b->s->h) memcpy(b->s->px + (b->style ? b->s->h - 1 - to : to) * b->s->w, s->px + y * s->w, (size_t)(s->w < b->s->w ? s->w : b->s->w) * 4); } surface_free(s); deep_out(b); UNLOCK(); return (i32)rows;
}
static i32 WIN GetDIBits_(H dc, H bmp, u32 start, u32 rows, u8 *bits, u8 *info, u32 use) { // info: what the program wants to have. Without a number of colors it only asks for the size
  LOCK(); Object *b = object((u64)bmp, BITMAP); if (!b || !info || *(u32 *)info < 40) { UNLOCK(); return 0; } deep_in(b); Surface *s = b->s; u32 depth = *(u16 *)(info + 14); i32 w = *(i32 *)(info + 4), h = *(i32 *)(info + 8), high = abs(h);
  if (!depth) { u32 v[] = {(u32)s->w, (u32)s->h, 1 | 32 << 16, 0, (u32)(s->w * s->h * 4), 0, 0, 0, 0}; memcpy(info + 4, v, 36); UNLOCK(); return s->h; }
  if ((depth != 32 && depth != 24 && depth != 1) || *(u32 *)(info + 16) || w <= 0 || w > 20000) { UNLOCK(); return (i32)fail(87); } // shortcut: only these three depths
  size_t row = ((size_t)w * depth + 31) / 32 * 4; *(u32 *)(info + 20) = (u32)(row * (size_t)high); if (depth == 1) { u32 two[] = {0, 0xFFFFFF}; memcpy(info + *(u32 *)info, two, 8); } i32 n = 0;
  for (; bits && n < (i32)rows && (i32)start + n < high; n++) { int y = h < 0 ? (int)start + n : s->h - 1 - (int)start - n; u8 *o = bits + row * (size_t)n; memset(o, 0, row); if (y < 0 || y >= s->h) continue; const u32 *p = s->px + (b->style ? s->h - 1 - y : y) * s->w; for (int x = 0; x < w && x < s->w; x++) if (depth == 32) ((u32 *)o)[x] = p[x]; else if (depth == 24) memcpy(o + 3 * x, p + x, 3); else if ((p[x] >> 16 & 255) + (p[x] >> 8 & 255) + (p[x] & 255) > 382) o[x / 8] |= (u8)(128 >> x % 8); }
  UNLOCK(); return bits ? n : high;
}

// An icon as two bitmaps, and back: a mask that is white where the icon is clear, and the colors.
static const char ICONINFO[] = "iiipp"; // whether it is an icon or a cursor, its hot spot, mask, colors
static u32 WIN GetIconInfo_(H icon, void *out) {
  LOCK(); Object *i = object((u64)icon, ICON); if (!i) { UNLOCK(); return fail(1402); } Surface *s = i->s; Object m = {.type = BITMAP, .s = surface(s->w, s->h)}, c = {.type = BITMAP, .s = surface(s->w, s->h)};
  for (int k = 0; k < s->w * s->h; k++) { u32 v = s->px[k], a = v >> 24; m.s->px[k] = a ? 0xFF000000 : 0xFFFFFFFF; if (a) { c.s->px[k] = a << 24; for (int j = 0; j < 24; j += 8) { u32 x = (v >> j & 255) * 255 / a; c.s->px[k] |= (x > 255 ? 255 : x) << j; } } } u64 v[] = {(u64)(i->style != 2), (u32)i->at.x, (u32)i->at.y, add(&m), add(&c)}; for (int k = 0; k < 5; k++) set(out, ICONINFO, k, v[k]); UNLOCK(); return 1;
}
static H WIN CreateIcon_(H module, i32 w, i32 h, u32 planes, u32 depth, const u8 *mask, const u8 *color);
static H WIN CreateIconIndirect_(const void *p) {
  LOCK(); Surface *m = picture(get(p, ICONINFO, 3)), *c = picture(get(p, ICONINFO, 4)); if (!m && !c) { UNLOCK(); fail(87); return NULL; } int w = c ? c->w : m->w, h = c ? c->h : m->h / 2, some = 0, all = 1; for (int k = 0; c && k < w * h; k++) { if (c->px[k] >> 24) some = 1; if (c->px[k] >> 24 != 255) all = 0; } int own = some && !all; // own: the colors know how clear they are
  Object o = {.type = ICON, .style = get(p, ICONINFO, 0) ? 0 : 2, .at = {(i32)get(p, ICONINFO, 1), (i32)get(p, ICONINFO, 2)}, .s = surface(w, h)};
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { u32 v = c ? c->px[y * w + x] : m->px[(y + h) * w + x], a = own ? v >> 24 : m && x < m->w && y < m->h && m->px[y * m->w + x] & 0xFFFFFF ? 0 : 255, r = a << 24; for (int j = 0; j < 24; j += 8) r |= (v >> j & 255) * a / 255 << j; o.s->px[y * w + x] = r; } UNLOCK(); return (H)(u64)add(&o);
}
static u32 WIN DrawIconEx_(H dc, i32 x, i32 y, H icon, i32 w, i32 h, u32 step, H brush, u32 fl) { Surface *s = picture((u64)icon); if (!s) return 0; draw_surface(dc, s, x, y, w ? w : s->w, h ? h : s->h, 1); return 1; }
static u32 WIN DrawIcon_(H dc, i32 x, i32 y, H icon) { return DrawIconEx_(dc, x, y, icon, 32, 32, 0, NULL, 3); }

// ---------- the state of a DC ----------
#define WITH(dc) LOCK(); Object *d = object((u64)dc, DC); if (!d) { UNLOCK(); return 0; }
#define SWAP(field, v) ({ __typeof__(d->field) old_ = d->field; d->field = (v); UNLOCK(); old_; })
static u32 WIN SelectClipRgn_(H dc, H rgn) { // its places count from the corner of the window
  WITH(dc) Object *n = object((u64)rgn, REGION); if (rgn && !n) { UNLOCK(); return 0; } d->holes = d->base; d->clip = d->full; d->clipped = 0; if (n) { Spot o = corner(d); narrow(d, shifted(n->r, o.x, o.y)); for (int i = 0; i < n->holes; i++) add_hole(d, shifted(n->hole[i], o.x, o.y)); } u32 r = !n ? 2 : d->clip.r <= d->clip.l ? 1 : n->holes ? 3 : 2; UNLOCK(); return r;
}
static u32 blank_bitmap(void) { // what a new memory DC holds. Programs take a zero here for a failure
  static u32 h; LOCK(); if (!h) { Object o = {.type = BITMAP, .s = surface(1, 1)}; h = add(&o); object(h, 0)->stock = 1; } UNLOCK(); return h;
}
u64 WIN SelectObject_(H dc, H o) {
  WITH(dc) Object *n = object((u64)o, 0); if (!n) { UNLOCK(); return 0; }
  switch (n->type) { case FONT: return SWAP(font, (u32)(u64)o); case BRUSH: return SWAP(brush, (u32)(u64)o); case PEN: return SWAP(pen, (u32)(u64)o); case BITMAP: { d->clip = (Box){0}; u32 was = SWAP(bmp, (u32)(u64)o); return was ? was : blank_bitmap(); } case REGION: UNLOCK(); return SelectClipRgn_(dc, o); default: UNLOCK(); return 0; }
}
u32 WIN SetTextColor_(H dc, u32 c) { WITH(dc) return SWAP(text, c & 0xFFFFFF); } u32 WIN SetBkColor_(H dc, u32 c) { WITH(dc) return SWAP(back, c & 0xFFFFFF); } u32 WIN SetBkMode_(H dc, u32 m) { WITH(dc) return (u32)SWAP(mode, (int)m); }
u32 WIN GetTextColor_(H dc) { WITH(dc) u32 v = d->text; UNLOCK(); return v; } u32 WIN GetBkColor_(H dc) { WITH(dc) u32 v = d->back; UNLOCK(); return v; } static u32 WIN GetBkMode_(H dc) { WITH(dc) u32 v = (u32)d->mode; UNLOCK(); return v; }
static u32 WIN SetTextAlign_(H dc, u32 a) { WITH(dc) return (u32)SWAP(align, (int)a); } static u32 WIN GetTextAlign_(H dc) { WITH(dc) u32 v = (u32)d->align; UNLOCK(); return v; } static u32 WIN SetStretchBltMode_(H dc, i32 m) { return 1; }
static u64 WIN GetCurrentObject_(H dc, u32 type) { WITH(dc) u64 v = type == 1 ? d->pen : type == 2 ? d->brush : type == 6 ? d->font : type == 7 ? d->bmp : 0; int none = type == 7 && !v && !d->w; UNLOCK(); return none ? blank_bitmap() : v; }
static u32 WIN SaveDC_(H dc) { WITH(dc) Object *c = need(malloc(sizeof *c)); *c = *d; c->hole = NULL; c->holes = 0; for (int i = 0; i < d->holes; i++) add_hole(c, d->hole[i]); d->older = c; u32 v = (u32)++d->saved; UNLOCK(); return v; }
static u32 WIN RestoreDC_(H dc, i32 n) { WITH(dc) int k = n < 0 ? -n : d->saved - n + 1; u32 good = k > 0 && k <= d->saved; while (good && k-- > 0) { Object *c = d->older; struct Job *job = d->job; free(d->hole); *d = *c; d->job = job; free(c); } UNLOCK(); return good; }
static u32 WIN SetViewportOrgEx_(H dc, i32 x, i32 y, Spot *old) { WITH(dc) if (old) *old = d->view; d->view = (Spot){x, y}; place(d); UNLOCK(); return 1; }
static u32 WIN SetWindowOrgEx_(H dc, i32 x, i32 y, Spot *old) { WITH(dc) if (old) *old = d->win; d->win = (Spot){x, y}; place(d); UNLOCK(); return 1; } static u32 WIN OffsetWindowOrgEx_(H dc, i32 x, i32 y, Spot *old) { WITH(dc) if (old) *old = d->win; d->win.x += x; d->win.y += y; place(d); UNLOCK(); return 1; }
static u32 WIN SetBrushOrgEx_(H dc, i32 x, i32 y, Spot *old) { WITH(dc) if (old) *old = d->tile; d->tile = (Spot){x, y}; UNLOCK(); return 1; }
static u32 move_spots(H dc, Spot *p, i32 n, int way) { WITH(dc) int x = way * (d->view.x - d->win.x), y = way * (d->view.y - d->win.y); for (i32 i = 0; i < n; i++) { p[i].x += x; p[i].y += y; } UNLOCK(); return 1; } static u32 WIN DPtoLP_(H dc, Spot *p, i32 n) { return move_spots(dc, p, n, -1); } static u32 WIN LPtoDP_(H dc, Spot *p, i32 n) { return move_spots(dc, p, n, 1); }
static u32 WIN SetROP2_(H dc, i32 how) { WITH(dc) if (how < 1 || how > 16) { UNLOCK(); return 0; } return (u32)SWAP(rop, how); } static u32 WIN GetROP2_(H dc) { WITH(dc) u32 v = (u32)d->rop; UNLOCK(); return v; }
static u32 WIN SetDCBrushColor_(H dc, u32 c) { WITH(dc) return SWAP(own_brush, c & 0xFFFFFF); } static u32 WIN SetDCPenColor_(H dc, u32 c) { WITH(dc) return SWAP(own_pen, c & 0xFFFFFF); }
static u32 WIN IntersectClipRect_(H dc, i32 l, i32 t, i32 r, i32 b) { WITH(dc) narrow(d, (Box){l + d->ox, t + d->oy, r + d->ox, b + d->oy}); u32 v = d->clip.r > d->clip.l ? 2 : 1; UNLOCK(); return v; }
static u32 WIN GetClipBox_(H dc, Box *b) { WITH(dc) Surface *s = target(d); Box c = !d->w && !d->clip.r && s ? (Box){0, 0, s->w, s->h} : d->clip; *b = (Box){c.l - d->ox, c.t - d->oy, c.r - d->ox, c.b - d->oy}; UNLOCK(); return 2; }
static u32 WIN ExcludeClipRect_(H dc, i32 l, i32 t, i32 r, i32 b) { WITH(dc) if (r > l && b > t) add_hole(d, (Box){l + d->ox, t + d->oy, r + d->ox, b + d->oy}); d->clipped = 1; UNLOCK(); return 3; }
static i32 WIN GetClipRgn_(H dc, H rgn) { LOCK(); Object *d = object((u64)dc, DC), *n = object((u64)rgn, REGION); i32 r = d && n ? d->clipped : -1; if (r == 1) { Spot o = corner(d); n->r = shifted(d->clip, -o.x, -o.y); n->holes = 0; for (int i = d->base; i < d->holes; i++) add_hole(n, shifted(d->hole[i], -o.x, -o.y)); } UNLOCK(); return r; } // 0: the program has not set one
static u32 WIN RectVisible_(H dc, const Box *b) { Box c; return GetClipBox_(dc, &c) && b->l < c.r && b->r > c.l && b->t < c.b && b->b > c.t; }

// ---------- paper: a program draws each page into a bitmap, all pages become one PDF, and the Mac's own window prints it ----------
enum { DOTS = 300 }; // for each inch
typedef struct Job { CGContextRef pdf; CFMutableDataRef data; char *title; } Job;
static void end_job(Object *d) { Job *j = d->job; d->job = NULL; if (!j) return; if (j->pdf) CGContextRelease(j->pdf); CFRelease(j->data); free(j->title); free(j); }
H paper_dc(void) { int w, h; mac_paper(&w, &h); Object b = {.type = BITMAP, .s = surface(w * DOTS / 72, h * DOTS / 72)}; if (!b.s) return NULL; memset(b.s->px, 255, (size_t)b.s->w * (size_t)b.s->h * 4); H dc = CreateCompatibleDC_(NULL); Object *d = object((u64)dc, DC); d->bmp = add(&b); d->paper = 1; return dc; }
static i32 WIN StartDocW_(H dc, const void *info) { // size, title, file, kind
  Object *d = object((u64)dc, DC); if (!d || !d->paper || d->job) return (i32)fail(6) - 1; Job *j = need(calloc(1, sizeof *j)); u64 t = info ? get(info, "ippp", 1) : 0; j->title = t ? dup8((u16 *)t) : need(strdup("WinRun")); j->data = CFDataCreateMutable(NULL, 0); CGDataConsumerRef to = CGDataConsumerCreateWithCFData(j->data); j->pdf = CGPDFContextCreate(to, NULL, NULL); CGDataConsumerRelease(to); d->job = need(j->pdf ? j : NULL); return 1;
}
static i32 WIN StartPage_(H dc) { Object *d = object((u64)dc, DC); if (!d || !d->job) return (i32)fail(6) - 1; Surface *s = target(d); memset(s->px, 255, (size_t)s->w * (size_t)s->h * 4); return 1; }
static i32 WIN EndPage_(H dc) { Object *d = object((u64)dc, DC); if (!d || !d->job) return (i32)fail(6) - 1; Surface *s = target(d); CGRect page = CGRectMake(0, 0, s->w * 72.0 / DOTS, s->h * 72.0 / DOTS); CGImageRef i = CGBitmapContextCreateImage(s->cg); CGContextBeginPage(d->job->pdf, &page); CGContextDrawImage(d->job->pdf, page, i); CGContextEndPage(d->job->pdf); CGImageRelease(i); return 1; }
static i32 WIN EndDoc_(H dc) { Object *d = object((u64)dc, DC); if (!d || !d->job) return (i32)fail(6) - 1; CGPDFContextClose(d->job->pdf); mac_print(CFDataGetBytePtr(d->job->data), (size_t)CFDataGetLength(d->job->data), d->job->title); end_job(d); return 1; }
static i32 WIN AbortDoc_(H dc) { Object *d = object((u64)dc, DC); if (!d || !d->job) return (i32)fail(6) - 1; end_job(d); return 1; }
static u32 WIN GetDeviceCaps_(H dc, i32 i) {
  Object *d = object((u64)dc, DC); if (d && d->paper) { Surface *p = target(d); u32 w = (u32)p->w, h = (u32)p->h; switch (i) { case 2: return 2; case 4: return w * 254 / 10 / DOTS; case 6: return h * 254 / 10 / DOTS; case 8: case 110: return w; case 10: case 111: return h; case 12: return 32; case 14: return 1; case 24: return ~0u; case 38: return 0x7E99; case 88: case 90: return DOTS; default: return 0; } }
  Box s; switch (i) { case 8: s = mac_screen(0); return (u32)(s.r - s.l); case 10: s = mac_screen(0); return (u32)(s.b - s.t); case 4: return 320; case 6: return 200; case 12: return 32; case 14: return 1; case 24: return ~0u; case 38: return 0x7E99; case 88: case 90: return 96; case 117: s = mac_screen(0); return (u32)(s.b - s.t); case 118: s = mac_screen(0); return (u32)(s.r - s.l); default: return 0; } }

// ---------- drawing functions ----------
static u32 WIN FillRect_(H dc, const Box *b, H brush) {
  LOCK(); Object *d = object((u64)dc, DC), *p = object((u64)brush, BRUSH); u32 c = 0; if (!d) { UNLOCK(); return 0; } if (!p || !p->s) { int any = paint_of(d, (u64)brush, &c); UNLOCK(); return any ? fill(dc, b, c) : 1; } Surface *s = begin(dc, &d); if (!s) { UNLOCK(); return 0; }
  int l = b->l + d->ox, t = b->t + d->oy, r = b->r + d->ox, e = b->b + d->oy; if (l < 0) l = 0; if (t < 0) t = 0; if (r > s->w) r = s->w; if (e > s->h) e = s->h; for (int y = t; y < e; y++) for (int x = l; x < r; x++) if (inside(d, x, y)) { u32 *o = spot(d, s, x, y); *o = brush_at(d, p, 0, x, y, *o) | 0xFF000000; } done(s); UNLOCK(); return 1;
}
static u32 ink(H dc, const Box *b, u32 color) { // like fill(), but the DC says how the color mixes with what is there
  LOCK(); Object *d = object((u64)dc, DC); u32 two = d ? (u32)d->rop - 1 : 12; if (two == 12) { UNLOCK(); return fill(dc, b, color); } Surface *s = begin(dc, &d); if (!s) { UNLOCK(); return 0; }
  for (int y = b->t + d->oy; y < b->b + d->oy; y++) for (int x = b->l + d->ox; x < b->r + d->ox; x++) if (x >= 0 && y >= 0 && x < s->w && y < s->h && inside(d, x, y)) { u32 *o = spot(d, s, x, y); *o = mixed((two & 3) * 5 | (two >> 2 & 3) * 0x50, pixel(color), 0, *o) | 0xFF000000; } done(s); UNLOCK(); return 1;
}
static void ink_frame(H dc, const Box *b, u32 c) { Box v[4] = {{b->l, b->t, b->r, b->t + 1}, {b->l, b->b - 1, b->r, b->b}, {b->l, b->t + 1, b->l + 1, b->b - 1}, {b->r - 1, b->t + 1, b->r, b->b - 1}}; for (int i = 0; i < 4; i++) ink(dc, &v[i], c); }
static u32 WIN FrameRect_(H dc, const Box *b, H brush) { Object *d = object((u64)dc, DC); u32 c; if (d && paint_of(d, (u64)brush, &c)) frame(dc, b, c); return 1; }
static u32 WIN DrawFocusRect_(H dc, const Box *b) { focus_box(dc, b); return 1; }
static u32 WIN Rectangle_(H dc, i32 l, i32 t, i32 r, i32 b) { Box x = {l, t, r, b}; Object *d = object((u64)dc, DC), *p = d ? object(d->pen, PEN) : NULL; if (!d) return 0; FillRect_(dc, &x, (H)(u64)d->brush); if (p && p->style != 5) ink_frame(dc, &x, pen_color(d, p)); return 1; }
static u32 shape(H dc, CGPathRef path, int closed) { // the brush fills it, and the pen goes around it. shortcut: patterns count as plain here
  Object *d; Surface *s = begin(dc, &d); if (!s) { CGPathRelease(path); return 0; } Object *p = object(d->pen, PEN); u32 c;
  if (closed && paint_of(d, d->brush, &c)) { rgba(s->cg, c); CGContextAddPath(s->cg, path); CGContextEOFillPath(s->cg); }
  if (p && p->style != 5) { c = pen_color(d, p); CGContextSetRGBStrokeColor(s->cg, (c & 255) / 255.0, (c >> 8 & 255) / 255.0, (c >> 16 & 255) / 255.0, 1); CGContextSetLineWidth(s->cg, p->width > 1 ? p->width : 1); CGFloat dash[2] = {p->style == 1 ? 6 : 2, 3}; if (p->style >= 1 && p->style <= 4) CGContextSetLineDash(s->cg, 0, dash, 2); CGContextAddPath(s->cg, path); CGContextStrokePath(s->cg); }
  CGPathRelease(path); done(s); return 1;
}
static u32 WIN Ellipse_(H dc, i32 l, i32 t, i32 r, i32 b) { return r <= l || b <= t ? 1 : shape(dc, CGPathCreateWithEllipseInRect(CGRectMake(l + 0.5, t + 0.5, r - l - 1, b - t - 1), NULL), 1); }
static u32 WIN RoundRect_(H dc, i32 l, i32 t, i32 r, i32 b, i32 w, i32 h) { if (r <= l || b <= t) return 1; double x = r - l - 1, y = b - t - 1; return shape(dc, CGPathCreateWithRoundedRect(CGRectMake(l + 0.5, t + 0.5, x, y), fmin(abs(w), x) / 2, fmin(abs(h), y) / 2, NULL), 1); }
static u32 poly(H dc, const Spot *p, i32 n, int closed) { if (!p || n < 2) return fail(87); CGMutablePathRef c = CGPathCreateMutable(); for (i32 i = 0; i < n; i++) if (i) CGPathAddLineToPoint(c, NULL, p[i].x + 0.5, p[i].y + 0.5); else CGPathMoveToPoint(c, NULL, p[i].x + 0.5, p[i].y + 0.5); if (closed) CGPathCloseSubpath(c); return shape(dc, c, closed); }
static u32 WIN Polygon_(H dc, const Spot *p, i32 n) { return poly(dc, p, n, 1); } static u32 WIN Polyline_(H dc, const Spot *p, i32 n) { return poly(dc, p, n, 0); }
static void arrow(H dc, int x, int y, u32 way, u32 color) { for (int i = 0; i < 4; i++) { int n = way & 1 ? 7 - 2 * i : 1 + 2 * i; if (way < 2) hline(dc, x - n / 2, y - 2 + i, n, color); else vline(dc, x - 2 + i, y - n / 2, n, color); } } // up, down, left, right. x, y: the middle
static u32 WIN DrawFrameControl_(H dc, const Box *b, u32 type, u32 state) { // parts of windows that programs draw themselves
  int x = (b->l + b->r) / 2, y = (b->t + b->b) / 2, off = !!(state & 0x100), down = !!(state & 0x200); u32 kind = state & 31, ink_ = off ? 0xA0A0A0 : 0x404040; Object *d = object((u64)dc, DC); if (!d) return 0;
  if (type == 4 && !(kind & 16)) { draw_check(dc, x - 6, y - 6, kind == 4, !!(state & 0x400), off); return 1; }
  fill(dc, b, type == 2 ? 0xFFFFFF : off ? 0xCCCCCC : down ? 0xF7E4CC : type == 4 ? 0xE1E1E1 : 0xF0F0F0); if (type == 4) { frame(dc, b, off ? 0xBFBFBF : 0xADADAD); return 1; }
  if (type == 3) { arrow(dc, x, y, kind == 5 ? 1 : kind & 3, ink_); return 1; } if (type == 2 && kind == 0) { arrow(dc, x, y, 3, ink_); return 1; }
  if (type == 2 && kind == 2) { Box r = {x - 2, y - 2, x + 3, y + 3}; fill(dc, &r, ink_); return 1; } if (type == 1 && kind == 1) { hline(dc, x - 5, y, 10, ink_); return 1; } if (type == 1 && kind != 0) { Box r = {x - 5, y - 5, x + 5, y + 5}; frame(dc, &r, ink_); return 1; }
  Object pen = {.type = PEN, .width = type == 2 ? 2 : 1, .color = ink_}; u32 old = d->pen; d->pen = add(&pen); Spot v[] = {{x - 4, y - 4}, {x + 4, y + 4}, {x - 4, y + 4}, {x + 4, y - 4}, {x - 4, y}, {x - 1, y + 3}, {x + 4, y - 4}}; if (type == 1) { poly(dc, v, 2, 0); poly(dc, v + 2, 2, 0); } else poly(dc, v + 4, 3, 0); u32 made = d->pen; d->pen = old; drop(made); return 1;
}
static u32 WIN MoveToEx_(H dc, i32 x, i32 y, Spot *old) { WITH(dc) if (old) *old = d->at; d->at = (Spot){x, y}; UNLOCK(); return 1; }
static u32 WIN LineTo_(H dc, i32 x, i32 y) {
  Object *d = object((u64)dc, DC), *p = d ? object(d->pen, PEN) : NULL; if (!d) return 0; Spot a = d->at, both[2] = {a, {x, y}}; d->at = both[1]; if (!p || p->style == 5) return 1; int w = p->width > 1 ? p->width : 1; if (a.x != x && a.y != y) return poly(dc, both, 2, 0);
  Box b = {a.x < x ? a.x : a.x == x ? x - w / 2 : x + 1, a.y < y ? a.y : a.y == y ? y - w / 2 : y + 1, 0, 0}; b.r = a.x == x ? b.l + w : a.x < x ? x : a.x + 1; b.b = a.y == y ? b.t + w : a.y < y ? y : a.y + 1; return ink(dc, &b, pen_color(d, p));
}
static u32 WIN SetPixel_(H dc, i32 x, i32 y, u32 c) { Box b = {x, y, x + 1, y + 1}; fill(dc, &b, c); return c; }
u32 WIN GetPixel_(H dc, i32 x, i32 y) { WITH(dc) Surface *s = target(d); x += d->ox; y += d->oy; u32 v = s && x >= 0 && y >= 0 && x < s->w && y < s->h ? pixel(*spot(d, s, x, y)) & 0xFFFFFF : ~0u; UNLOCK(); return v; }
static u32 WIN DrawTextW_(H dc, const u16 *s, i32 n, Box *b, u32 f) { return (u32)draw_text(dc, s, n, b, f); }
static u32 WIN DrawTextA_(H dc, const char *s, i32 n, Box *b, u32 f) { char *c = n < 0 ? strdup(s) : strndup(s, (size_t)n); u16 *w = dup16(need(c)); u32 r = (u32)draw_text(dc, w, -1, b, f); free(w); free(c); return r; }
static u32 WIN DrawTextExW_(H dc, u16 *s, i32 n, Box *b, u32 f, void *more) { return (u32)draw_text(dc, s, n, b, f); }
static u32 WIN GetTextExtentExPointW_(H dc, const u16 *s, i32 n, i32 most, i32 *fits, i32 *dx, i32 *out);
static u32 WIN ExtTextOutW_(H dc, i32 x, i32 y, u32 fl, const Box *b, const u16 *s, u32 n, const i32 *dx) {
  Object *d = object((u64)dc, DC); if (!d) return 0; if (fl & 2 && b) fill(dc, b, d->back); if (!s || !n) return 1; int w = 0; if (dx) for (u32 i = 0; i < n; i++) w += dx[i]; else w = text_width(d->font, s, (int)n); if (d->align & 1) { x = d->at.x; y = d->at.y; d->at.x += w; } if ((d->align & 6) == 6) x -= w / 2; else if (d->align & 2) x -= w; if ((d->align & 24) == 24) y -= font(d->font)->ascent; else if (d->align & 8) y -= font_height(d->font);
  Box keep = d->clip; if (fl & 4 && b) IntersectClipRect_(dc, b->l, b->t, b->r, b->b); int mode = d->mode; if (fl & 2) d->mode = 1; if (!dx) text_at(dc, x, y, s, (int)n); else for (u32 i = 0, k; i < n; i += k) { k = i + 1 < n && s[i] >> 10 == 0x36 ? 2 : 1; text_at(dc, x, y, s + i, (int)k); x += dx[i] + (k == 2 ? dx[i + 1] : 0); } d->mode = mode; d->clip = keep; return 1;
}
static u16 *letters(const char *s, i32 n, i32 **at) { // n bytes as UTF-16. at: the number of the letter that each byte begins or goes on with
  char *c = need(strndup(s, (size_t)n)); u16 *w = dup16(c); *at = need(calloc((size_t)n + 1, 4)); i32 k = -1; for (i32 i = 0; i < n; i++) { u8 b = (u8)c[i]; if ((b & 0xC0) != 0x80) k++; (*at)[i] = k < 0 ? 0 : k; if (b >= 0xF0) k++; } free(c); return w;
}
static u32 WIN ExtTextOutA_(H dc, i32 x, i32 y, u32 fl, const Box *b, const char *s, u32 n, const i32 *dx) { if (!s) return ExtTextOutW_(dc, x, y, fl, b, NULL, 0, NULL); i32 *at; u16 *w = letters(s, (i32)n, &at); u32 k = (u32)wlen(w); i32 *d = dx ? need(calloc(k + 1, 4)) : NULL; for (u32 i = 0; d && i < n; i++) if ((u32)at[i] < k) d[at[i]] += dx[i]; u32 r = ExtTextOutW_(dc, x, y, fl, b, w, k, d); free(w); free(at); free(d); return r; }
static u32 WIN GetTextExtentExPointA_(H dc, const char *s, i32 n, i32 most, i32 *fits, i32 *dx, i32 *out) { i32 *at, fit = 0; u16 *w = letters(s, n, &at); i32 k = (i32)wlen(w), *d = need(calloc((size_t)k + 1, 4)); u32 r = GetTextExtentExPointW_(dc, w, k, most, &fit, d, out); i32 all = 0; for (i32 i = 0; i < n && k; i++) { i32 j = at[i] < k ? at[i] : k - 1; if (j < fit) all = i + 1; if (dx) dx[i] = d[j]; } if (fits) *fits = all; free(w); free(at); free(d); return r; }
static u32 WIN TextOutW_(H dc, i32 x, i32 y, const u16 *s, i32 n) { return ExtTextOutW_(dc, x, y, 0, NULL, s, (u32)n, NULL); }
static u32 WIN TextOutA_(H dc, i32 x, i32 y, const char *s, i32 n) { char *c = need(strndup(s, (size_t)n)); u16 *w = dup16(c); u32 r = ExtTextOutW_(dc, x, y, 0, NULL, w, (u32)wlen(w), NULL); free(w); free(c); return r; }
static u32 WIN GetTextExtentPoint32W_(H dc, const u16 *s, i32 n, i32 *out) { Object *d = object((u64)dc, DC); if (!d) return 0; out[0] = text_width(d->font, s, n); out[1] = font_height(d->font); return 1; }
static u32 WIN GetTextExtentPoint32A_(H dc, const char *s, i32 n, i32 *out) { char *c = need(strndup(s, (size_t)n)); u16 *w = dup16(c); u32 r = GetTextExtentPoint32W_(dc, w, (i32)wlen(w), out); free(w); free(c); return r; }
static u32 WIN GetTextExtentExPointW_(H dc, const u16 *s, i32 n, i32 most, i32 *fits, i32 *dx, i32 *out) { // how far each letter reaches, with the same widths as when they are drawn
  LOCK(); Object *d = object((u64)dc, DC); if (!d) { UNLOCK(); return 0; } Object *f = font(d->font); float x = 0; int fit = 0; for (int i = 0; i < n;) { int k; CTFontRef c; x += letter(f, s + i, n - i, &k, &c, NULL); if (c != f->ct) CFRelease(c); for (int j = 0; j < k; j++, i++) { if (dx) dx[i] = (i32)x; if (x <= most) fit = i + 1; } } if (fits) *fits = fit; out[0] = (i32)x; out[1] = f->high; UNLOCK(); return 1;
}
static u32 WIN GetTextMetricsW_(H dc, i32 *m) { Object *d = object((u64)dc, DC); if (!d) return 0; Object *f = font(d->font); u16 big = 'W'; i32 v[11] = {f->high, f->ascent, f->high - f->ascent, f->high - abs(f->lf.height), 0, f->average, text_width(d->font, &big, 1), f->lf.weight ? f->lf.weight : 400, 0, 96, 96}; memset(m, 0, 60); memcpy(m, v, 44); u16 c[4] = {30, 255, 31, 32}; memcpy(m + 11, c, 8); u8 *b = (u8 *)(m + 13); b[0] = f->lf.italic; b[1] = f->lf.underline; b[3] = 0x27; return 1; }
static u32 WIN EnumFontFamiliesExW_(H dc, const LogFont *want, void *fn, u64 param, u32 fl) { // calls back with a font, its measures, its kind (4: TrueType) and param
  CFArrayRef all = CTFontManagerCopyAvailableFontFamilyNames(); u8 *f = need(mem_alloc(400, 1)), *m = need(mem_alloc(256, 1)); u32 r = 1; H d = CreateCompatibleDC_(NULL); char *only = want->face[0] ? dup8(want->face) : NULL;
  for (CFIndex i = 0; r && i < CFArrayGetCount(all); i++) { char n[200]; if (!CFStringGetCString(CFArrayGetValueAtIndex(all, i), n, sizeof n, kCFStringEncodingUTF8) || n[0] == '.' || (only && strcasecmp(only, n))) continue; LogFont l = {.height = -13, .weight = 400}; u16 *w = dup16(n); size_t k = wlen(w); if (k < 32) { memcpy(l.face, w, k * 2); memcpy(f, &l, 92); memset(f + 92, 0, 256); memcpy(f + 92, w, k * 2); H o = CreateFontIndirectW_(&l); SelectObject_(d, o); GetTextMetricsW_(d, (i32 *)m); r = (u32)CALL(fn, (u64)f, (u64)m, 4, param); DeleteObject_(o); } free(w); }
  free(only); DeleteDC_(d); mem_free(f); mem_free(m); CFRelease(all); return r;
}
static u32 WIN GetTextMetricsA_(H dc, i32 *m) { i32 w[15]; if (!GetTextMetricsW_(dc, w)) return 0; memcpy(m, w, 44); u8 *b = (u8 *)(m + 11); b[0] = 30; b[1] = 255; b[2] = 31; b[3] = 32; memcpy(b + 4, w + 13, 5); return 1; }
static u32 WIN DrawEdge_(H dc, Box *b, u32 edge, u32 fl) { int sunk = edge & 10; u32 a = sys_color(sunk ? 16 : 20), z = sys_color(sunk ? 20 : 16); int w = b->r - b->l, h = b->b - b->t; if (fl & 2) hline(dc, b->l, b->t, w, a); if (fl & 1) vline(dc, b->l, b->t, h, a); if (fl & 8) hline(dc, b->l, b->b - 1, w, z); if (fl & 4) vline(dc, b->r - 1, b->t, h, z); return 1; }

// ---------- image lists ----------
static H WIN ImageList_Create_(i32 cx, i32 cy, u32 fl, i32 n, i32 more) { Object o = {.type = IMAGES, .cx = cx, .cy = cy}; return (H)(u64)add(&o); }
static u32 WIN ImageList_Destroy_(H l) { return object((u64)l, IMAGES) ? drop((u64)l) : 0; }
static i32 put_images(H list, const Surface *s, int alpha, u32 mask, int masked) {
  LOCK(); Object *l = object((u64)list, IMAGES); if (!l || !s || l->cx < 1) { UNLOCK(); return -1; } int first = l->count; u32 clear = mask == 0xFF000000 ? s->px[0] : pixel(mask);
  for (int k = 0; k < (alpha ? 1 : s->w / l->cx); k++) { Surface *o = surface(l->cx, l->cy); for (int y = 0; y < l->cy && y < s->h; y++) for (int x = 0; x < l->cx && x < s->w; x++) { u32 v = s->px[y * s->w + k * l->cx + x]; o->px[y * o->w + x] = masked && v == clear ? 0 : v; } l->images = need(realloc(l->images, (size_t)(l->count + 1) * sizeof *l->images)); l->images[l->count++] = o; }
  UNLOCK(); return first;
}
// The pictures COMCTL32 has built in, numbered as programs know them. Drawn with the Mac's own symbols
int system_pictures(u32 *list, int set, int size) { // set: 0 the usual commands, 4 views, 8 history; one more for the large ones. Gives the number of the first
  static const char *const usual[] = {"scissors", "doc.on.doc", "doc.on.clipboard", "arrow.uturn.backward", "arrow.uturn.forward", "xmark", "doc", "folder", "square.and.arrow.down", "doc.text.magnifyingglass", "info.circle", "questionmark.circle", "magnifyingglass", "arrow.left.arrow.right", "printer"};
  static const char *const views[] = {"square.grid.2x2", "square.grid.3x3", "list.bullet", "list.dash", "textformat", "arrow.up.arrow.down", "calendar", "tag", "arrow.up", "network", "network.slash", "folder.badge.plus"};
  static const char *const history[] = {"arrow.backward", "arrow.forward", "star", "star.circle", "list.bullet.indent"};
  const char *const *names = set / 4 == 0 ? usual : set / 4 == 1 ? views : history; int n = set / 4 == 0 ? 15 : set / 4 == 1 ? 12 : 5, first = -1;
  if (!*list) *list = (u32)(u64)ImageList_Create_(size, size, 0, 0, 0); else { int cy; images_size(*list, &size, &cy); }
  for (int i = 0; i < n; i++) { Surface *s = surface(size, size); mac_symbol(names[i], size, s->px); int at = put_images((H)(u64)*list, s, 1, 0, 0); if (!i) first = at; surface_free(s); }
  return first;
}
// The icons of files, as programs ask the shell for them: a kind of file has the same place in the small list and in the large one
int file_picture(const char *ext, u64 *small, u64 *large) { // ext: NULL for a folder. Gives the place
  static char known[256][16]; static int n; static u32 lists[2]; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; char key[16] = "/";
  if (ext) { int i = 0; for (; i < 15 && ext[i]; i++) key[i] = ext[i] >= 'A' && ext[i] <= 'Z' ? ext[i] + 32 : ext[i]; key[i] = 0; }
  pthread_mutex_lock(&lock); int at = 0; while (at < n && strcmp(known[at], key)) at++;
  if (at == n && n < 256) {
    for (int k = 0; k < 2; k++) { int size = k ? 32 : 16; if (!lists[k]) lists[k] = (u32)(u64)ImageList_Create_(size, size, 0, 0, 0); Surface *s = surface(size, size); mac_file_icon(ext ? key : NULL, size, s->px); put_images((H)(u64)lists[k], s, 1, 0, 0); surface_free(s); }
    strcpy(known[n++], key);
  } else if (at == n) at = 0;
  *small = lists[0]; *large = lists[1]; pthread_mutex_unlock(&lock); return at;
}
int images_from(u32 *list, u64 bmp, int cx, int cy) { if (!*list) *list = (u32)(u64)ImageList_Create_(cx, cy, 0, 0, 0); return put_images((H)(u64)*list, picture(bmp), 0, 0xFF000000, 1); } // the color of the first corner becomes clear. Gives the number of the first new one
static i32 WIN ImageList_AddMasked_(H l, H bmp, u32 mask) { return put_images(l, picture((u64)bmp), 0, mask, 1); }
static i32 WIN ImageList_Add_(H l, H bmp, H mask) { return put_images(l, picture((u64)bmp), 0, 0, 0); }
static i32 WIN ImageList_ReplaceIcon_(H l, i32 i, H icon) { return put_images(l, picture((u64)icon), 1, 0, 0); }
static u32 WIN ImageList_Draw_(H l, i32 i, H dc, i32 x, i32 y, u32 fl) { Object *o = object((u64)l, IMAGES); if (!o || i < 0 || i >= o->count) return 0; draw_surface(dc, o->images[i], x, y, o->cx, o->cy, 1); return 1; }
static u32 WIN ImageList_Remove_(H l, i32 i) { LOCK(); Object *o = object((u64)l, IMAGES); u32 good = o && i >= -1 && i < o->count; if (good && i >= 0) { surface_free(o->images[i]); memmove(o->images + i, o->images + i + 1, (size_t)(o->count - i - 1) * sizeof *o->images); o->count--; } else if (good) while (o->count) surface_free(o->images[--o->count]); UNLOCK(); return good; }
static u32 WIN ImageList_SetIconSize_(H l, i32 cx, i32 cy) { if (!ImageList_Remove_(l, -1)) return 0; Object *o = object((u64)l, IMAGES); o->cx = cx; o->cy = cy; return 1; } static u32 WIN ImageList_GetIconSize_(H l, i32 *cx, i32 *cy) { return images_size((u64)l, cx, cy) >= 0; }
int images_size(u64 list, int *cx, int *cy) { Object *o = object(list, IMAGES); if (!o) return -1; *cx = o->cx; *cy = o->cy; return o->count; }
void draw_image(u64 list, int i, H dc, int x, int y, int gray) { // gray: for buttons that do not work now
  LOCK(); Object *o = object(list, IMAGES); if (o && i >= 0 && i < o->count) { Surface *s = o->images[i], *g = gray ? surface(s->w, s->h) : NULL; if (g) for (int k = 0; k < s->w * s->h; k++) { u32 v = s->px[k], c = ((v >> 16 & 255) * 3 + (v >> 8 & 255) * 6 + (v & 255)) / 10 * 2 / 5; g->px[k] = (v >> 24) * 2 / 5 << 24 | c << 16 | c << 8 | c; } draw_surface(dc, g ? g : s, x, y, o->cx, o->cy, 1); surface_free(g); } UNLOCK();
}
static u32 WIN ImageList_GetImageInfo_(H l, i32 i, u8 *p) { int cx, cy, n = images_size((u64)l, &cx, &cy); if (i < 0 || i >= n) return 0; memset(p, 0, is32 ? 32 : 40); Box b = {0, 0, cx, cy}; memcpy(p + (is32 ? 16 : 24), &b, 16); return 1; } // shortcut: the size only, without the bitmaps
static H WIN ImageList_GetIcon_(H l, i32 i, u32 fl);
u64 picture_icon(u64 list, int i) { return (u64)ImageList_GetIcon_((H)list, i, 0); }
static H WIN ImageList_GetIcon_(H l, i32 i, u32 fl) { LOCK(); Object *o = object((u64)l, IMAGES); Object n = {.type = ICON, .s = o && i >= 0 && i < o->count ? copy_of(o->images[i]) : NULL}; UNLOCK(); return n.s ? (H)(u64)add(&n) : NULL; }
static u32 WIN ImageList_BeginDrag_(H l, i32 i, i32 x, i32 y) { return 1; } static u32 WIN ImageList_DragEnter_(H h, i32 x, i32 y) { return 1; } static u32 WIN ImageList_DragMove_(i32 x, i32 y) { return 1; } static u32 WIN ImageList_DragShowNolock_(u32 on) { return 1; } static void WIN ImageList_EndDrag_(void) {} // shortcut: no picture follows the mouse
static i32 WIN ImageList_GetImageCount_(H l) { Object *o = object((u64)l, IMAGES); return o ? o->count : 0; }

// ---------- for GDI+ (gdiplus.c) ----------
Surface *dc_open(H dc) { Object *d; return begin(dc, &d); } void dc_close(Surface *s) { done(s); }
int dc_logfont(H dc, void *out) { LOCK(); Object *d = object((u64)dc, DC); if (d) memcpy(out, &font(d->font)->lf, sizeof(LogFont)); UNLOCK(); return d != NULL; } // 0: not a DC
H gdi_bitmap(Surface *s) { Object o = {.type = BITMAP, .s = s}; return (H)(u64)add(&o); } // takes the surface over
H surface_dc(const Surface *of) { // a DC that draws into the pixels of another picture, which keeps them
  Surface *s = need(calloc(1, sizeof *s)); *s = *of; s->own = 0; s->cg = need(CGBitmapContextCreate(s->px, (size_t)s->w, (size_t)s->h, 8, (size_t)s->w * 4, rgb(), kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little));
  CGContextTranslateCTM(s->cg, 0, s->h); CGContextScaleCTM(s->cg, 1, -1); H dc = CreateCompatibleDC_(NULL); SelectObject_(dc, gdi_bitmap(s)); return dc;
}
void surface_dc_free(H dc) { LOCK(); Object *d = object((u64)dc, DC); u32 bmp = d ? d->bmp : 0; UNLOCK(); DeleteDC_(dc); drop(bmp); }
H rect_region(Box b) { return CreateRectRgn_(b.l, b.t, b.r, b.b); }

static H WIN CreateIcon_(H module, i32 w, i32 h, u32 planes, u32 depth, const u8 *mask, const u8 *color) {
  H m = CreateBitmap_(w, h, 1, 1, mask), c = CreateBitmap_(w, h, planes & 255, depth & 255, color), icon = NULL;
  if (m && c) { u64 info[4] = {1, 0, (u64)m, (u64)c}; if (is32) { u32 *q = (u32 *)info; q[1] = q[2] = 0; q[3] = (u32)(u64)m; q[4] = (u32)(u64)c; } icon = CreateIconIndirect_(info); }
  if (m) DeleteObject_(m); if (c) DeleteObject_(c); return icon;
}

#define F(n) {#n, (void *)n##_, #n "_"}
#define AW(n) {#n "A", (void *)n##A_, #n "A_"}, {#n "W", (void *)n##W_, #n "W_"}
#define AS(n, f) {#n, (void *)f, #f}
// ---------- round regions, clipping by a region, color ramps, copies of pictures ----------
static H WIN CreateRoundRectRgn_(i32 l, i32 t, i32 r, i32 b, i32 ew, i32 eh) {
  if (l > r) { i32 v = l; l = r; r = v; } if (t > b) { i32 v = t; t = b; b = v; } Object o = {.type = REGION, .r = {l, t, r, b}};
  double rx = fmin(abs(ew), r - l) / 2.0, ry = fmin(abs(eh), b - t) / 2.0;
  for (int y = 0; rx > 0 && y < (int)ry; y++) {
    double dy = (ry - y - 0.5) / ry; int in = (int)lround(rx - rx * sqrt(fmax(0, 1 - dy * dy))); if (in <= 0) continue;
    add_hole(&o, (Box){l, t + y, l + in, t + y + 1}); add_hole(&o, (Box){r - in, t + y, r, t + y + 1}); add_hole(&o, (Box){l, b - 1 - y, l + in, b - y}); add_hole(&o, (Box){r - in, b - 1 - y, r, b - y});
  }
  return (H)(u64)add(&o);
}
static u32 WIN ExtSelectClipRgn_(H dc, H rgn, i32 how) { // 1 and, 4 without, 5 copy. shortcut: a clip is one box with holes, so "or" and "xor" are refused
  if (how == 5) return SelectClipRgn_(dc, rgn);
  WITH(dc) Object *n = object((u64)rgn, REGION); if (!n || (how != 1 && (how != 4 || n->holes))) { UNLOCK(); return 0; }
  Spot o = corner(d); if (how == 1) { narrow(d, shifted(n->r, o.x, o.y)); for (int i = 0; i < n->holes; i++) add_hole(d, shifted(n->hole[i], o.x, o.y)); } else add_hole(d, shifted(n->r, o.x, o.y));
  d->clipped = 1; u32 r = d->clip.r <= d->clip.l && d->clip.r ? 1 : d->holes > d->base ? 3 : 2; UNLOCK(); return r;
}
static Deep *table_of(H dc) { Object *d = object((u64)dc, DC), *b = d && !d->w ? object(d->bmp, BITMAP) : NULL; return b && b->deep && b->deep->depth <= 8 ? b->deep : NULL; } // ui is held
static u32 WIN GetDIBColorTable_(H dc, u32 first, u32 n, u32 *colors) {
  LOCK(); Deep *p = table_of(dc); u32 got = p && first < p->colors ? p->colors - first < n ? p->colors - first : n : 0; if (got) memcpy(colors, p->palette + first, got * 4ul); UNLOCK(); return got;
}
static u32 WIN SetDIBColorTable_(H dc, u32 first, u32 n, const u32 *colors) {
  LOCK(); Deep *p = table_of(dc); u32 got = p && first < p->colors ? p->colors - first < n ? p->colors - first : n : 0; for (u32 i = 0; i < got; i++) p->palette[first + i] = colors[i] & 0xFFFFFF; UNLOCK(); return got;
}
// shortcut: a DC cannot turn, shear or scale what is drawn. Asking for that fails; asking for the usual way is fine
static u32 WIN SetGraphicsMode_(H dc, i32 mode) { return mode == 1; }
static u32 WIN SetWorldTransform_(H dc, const float *m) { return m && m[0] == 1 && !m[1] && !m[2] && m[3] == 1 && !m[4] && !m[5]; }
static u32 WIN SetMapMode_(H dc, i32 mode) { return mode == 1; }
static u32 WIN SetLayout_(H dc, u32 layout) { return layout ? ~0u : 0; }
static H WIN WindowFromDC_(H dc) { LOCK(); Object *d = object((u64)dc, DC); H h = d && d->w ? (H)(u64)d->w->handle : NULL; UNLOCK(); return h; }
typedef struct { i32 x, y; u16 c[4]; } Corner; // TRIVERTEX
static u32 ramp(const Corner *a, const Corner *b, const Corner *c, double u, double v) { // the color at u of the way to b and v of the way to c
  u32 out = 0; for (int i = 0; i < 3; i++) { double x = a->c[i] + u * (b->c[i] - a->c[i]) + (c ? v * (c->c[i] - a->c[i]) : 0); out |= (u32)fmax(0, fmin(255, x / 256)) << 8 * i; } return out;
}
static u32 WIN GradientFill_(H dc, const Corner *v, u32 nv, const u32 *mesh, u32 n, u32 mode) {
  if (!v || !mesh || mode > 2) return 0; LOCK(); Object *d = object((u64)dc, DC); UNLOCK(); if (!d) return 0;
  for (u32 m = 0; m < n; m++) {
    u32 k = mode == 2 ? 3 : 2; const u32 *p = mesh + m * k; for (u32 i = 0; i < k; i++) if (p[i] >= nv) return 0;
    if (mode < 2) { // bands across (0) or down (1)
      Corner a = v[p[0]], b = v[p[1]]; int down = mode == 1; i32 from = down ? a.y : a.x, to = down ? b.y : b.x; if (from > to) { Corner t = a; a = b; b = t; i32 x = from; from = to; to = x; }
      i32 lo = down ? v[p[0]].x : v[p[0]].y, hi = down ? v[p[1]].x : v[p[1]].y; if (lo > hi) { i32 x = lo; lo = hi; hi = x; }
      for (i32 i = from; i < to; i++) { Box line = down ? (Box){lo, i, hi, i + 1} : (Box){i, lo, i + 1, hi}; fill(dc, &line, ramp(&a, &b, NULL, (i - from + 0.5) / (to - from), 0)); }
    } else {
      Corner a = v[p[0]], b = v[p[1]], c = v[p[2]]; double area = (double)(b.x - a.x) * (c.y - a.y) - (double)(c.x - a.x) * (b.y - a.y); if (!area) continue;
      i32 l = a.x, t = a.y, r = a.x, bottom = a.y; const Corner *all[2] = {&b, &c}; for (int i = 0; i < 2; i++) { if (all[i]->x < l) l = all[i]->x; if (all[i]->x > r) r = all[i]->x; if (all[i]->y < t) t = all[i]->y; if (all[i]->y > bottom) bottom = all[i]->y; }
      for (i32 y = t; y < bottom; y++) { i32 start = l; u32 color = 0; int in_run = 0;
        for (i32 x = l; x <= r; x++) {
          double px = x + 0.5, py = y + 0.5, u = ((px - a.x) * (c.y - a.y) - (c.x - a.x) * (py - a.y)) / area, w = ((b.x - a.x) * (py - a.y) - (px - a.x) * (b.y - a.y)) / area;
          int inside = x < r && u >= 0 && w >= 0 && u + w <= 1; u32 now = inside ? ramp(&a, &b, &c, u, w) : 0;
          if (in_run && (!inside || now != color)) { Box run = {start, y, x, y + 1}; fill(dc, &run, color); in_run = 0; }
          if (inside && !in_run) { start = x; color = now; in_run = 1; }
        }
      }
    }
  }
  return 1;
}
static H WIN CopyImage_(H h, u32 kind, i32 cx, i32 cy, u32 flags) {
  LOCK(); Object *o = object((u64)h, kind ? ICON : BITMAP); Surface *s = o ? picture((u64)h) : NULL; if (!s || cx < 0 || cy < 0 || cx > 20000 || cy > 20000) { UNLOCK(); last_error = 87; return NULL; }
  int w = cx ? cx : s->w, high = cy ? cy : s->h; if (flags & 4 && w == s->w && high == s->h) { UNLOCK(); return h; }
  Object n = *o; n.stock = 0; n.bits = 0; n.depth = 0; n.deep = NULL; n.style = kind ? o->style : 0; n.up = NULL; n.ct = NULL; n.s = surface(w, high);
  for (int y = 0; y < high; y++) for (int x = 0; x < w; x++) n.s->px[y * w + x] = s->px[(size_t)(y * (s->h) / high) * s->w + (size_t)x * s->w / w];
  H out = (H)(u64)add(&n); UNLOCK(); if (flags & 8) DeleteObject_(h); return out;
}

const Export draw_exports[] = {F(CreateRoundRectRgn), F(ExtSelectClipRgn), F(GetDIBColorTable), F(SetDIBColorTable), F(SetGraphicsMode), F(SetWorldTransform), F(SetMapMode), F(SetLayout), F(WindowFromDC), F(GradientFill), F(CopyImage),
  
  F(CreateIcon), F(CreateHatchBrush), F(CreateICW), F(AddFontMemResourceEx), F(RemoveFontMemResourceEx), F(ExtCreatePen), F(Ellipse), F(RoundRect), F(Polygon), F(Polyline), F(DrawFrameControl), F(StretchDIBits), F(SetDIBits), F(GetDIBits), F(GetIconInfo), F(CreateIconIndirect), F(ExcludeClipRect), F(GetClipRgn), F(RectVisible), F(SetWindowOrgEx), F(OffsetWindowOrgEx), F(SetBrushOrgEx), F(DPtoLP), F(LPtoDP), F(SetROP2), F(GetROP2), F(SetDCBrushColor), F(SetDCPenColor),
  F(StartDocW), F(StartPage), F(EndPage), F(EndDoc), F(AbortDoc), F(ExtTextOutA), F(GetTextExtentExPointA), F(ImageList_GetIcon), F(ImageList_BeginDrag), F(ImageList_DragEnter), F(ImageList_DragMove), F(ImageList_DragShowNolock), F(ImageList_EndDrag),
  F(GetStockObject), F(CreateSolidBrush), F(CreateBrushIndirect), F(CreatePatternBrush), F(CreatePen), F(GetSysColorBrush), F(GetSysColor), AW(CreateFontIndirect), F(CreateFontW), F(DeleteObject), F(CreateRectRgn), F(CreateRectRgnIndirect), F(CombineRgn), F(GetTextExtentExPointW), F(EnumFontFamiliesExW), F(ImageList_Remove), F(ImageList_SetIconSize), F(ImageList_GetIconSize), F(ImageList_GetImageInfo), F(GetObjectW), AS(GetObjectA, GetObjectW_), F(CreateCompatibleDC), F(DeleteDC), F(CreateDCW),
  F(CreateCompatibleBitmap), F(CreateBitmap), F(CreateDIBSection), F(StretchBlt), F(GdiAlphaBlend), {"AlphaBlend", (void *)GdiAlphaBlend_, "GdiAlphaBlend_"}, F(BitBlt), F(PatBlt), F(DrawIconEx), F(DrawIcon), F(SelectObject), F(SetTextColor), F(SetBkColor), F(SetBkMode), F(GetTextColor), F(GetBkColor), F(GetBkMode), F(SetTextAlign), F(GetTextAlign), F(SetStretchBltMode), F(GetCurrentObject), F(SaveDC), F(RestoreDC),
  F(SetViewportOrgEx), F(IntersectClipRect), F(SelectClipRgn), F(GetClipBox), F(GetDeviceCaps), F(FillRect), F(FrameRect), F(DrawFocusRect), F(Rectangle), F(MoveToEx), F(LineTo), F(SetPixel), F(GetPixel), AW(DrawText), F(DrawTextExW), F(ExtTextOutW), AW(TextOut), AW(GetTextExtentPoint32), AS(GetTextExtentPointW, GetTextExtentPoint32W_), AS(GetTextExtentPointA, GetTextExtentPoint32A_), AW(GetTextMetrics), F(DrawEdge),
  F(ImageList_Create), F(ImageList_Destroy), F(ImageList_AddMasked), F(ImageList_Add), F(ImageList_ReplaceIcon), F(ImageList_Draw), F(ImageList_GetImageCount), {NULL, NULL, NULL}};
