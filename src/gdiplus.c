// GDI+ (gdiplus.dll): colors that let what lies below show through, paths, turned coordinates, pictures and text.
// Core Graphics and Core Text draw into the same pixel memory that GDI uses (draw.c).
#include "ui.h"
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>

enum { OK, FAILED, BAD, NO_MEMORY, BUSY, TOO_SMALL, NOT_YET, SYSTEM_ERROR, WRONG_STATE, UNKNOWN_FORMAT = 13, NO_FAMILY = 14, BAD_VERSION = 17, NO_PROPERTY = 19, NOT_THIS_PROPERTY = 20 };
enum { GRAPHICS = 1, BRUSH, PEN, PATH, MATRIX, REGION, IMAGE, ATTRIBUTES, FAMILY, FONT, FORMAT };
enum { RGB24 = 0x21808, RGB32 = 0x22009, PARGB32 = 0xE200B, ARGB32 = 0x26200A }; // pixel formats

typedef struct { i32 first, length; } Range;
typedef struct Gp { // any GDI+ object
  int type, fixed; // fixed: a shared one, which the program cannot delete
  u32 color, back; int hatch; float width; int unit;                                   // brush, pen. hatch: -1 is plain
  u64 hdc, image, lent; int smoothing, compositing, interpolation, hint; float page;  // graphics: draws into a DC or into a picture. lent: the DC that GetDC made
  CGAffineTransform m;                                                                // graphics, matrix
  CGMutablePathRef path; int winding, infinite;                                       // path, region
  Surface *s; int format, frame; float dpi_x, dpi_y; u8 *user; i32 stride; CFDataRef file; // picture. user: its pixels also live in the program's own memory
  u8 *locked; int lock_mode, lock_format, lock_own; Box lock; i32 lock_stride;
  u16 face[32]; float em; int style;                                                  // family, font
  int flags, align, line_align, trimming, typographic, ranges; Range range[32];       // string format
} Gp;

#define MAX_GP 65536
#define BASE_GP 0x47000000u
static Gp *table[MAX_GP]; static u32 next_gp;
static Gp *gp(H h, int type) { u64 i = ((u64)h - BASE_GP) / 4; Gp *o = (u64)h >= BASE_GP && i < MAX_GP ? table[i] : NULL; return o && o->type == type ? o : NULL; }
static Gp *make(int type, H *out) {
  LOCK(); u32 i = next_gp, tries = 0; while (table[i] && ++tries < MAX_GP) i = (i + 1) % MAX_GP; if (table[i]) { UNLOCK(); return NULL; }
  Gp *o = table[i] = need(calloc(1, sizeof *o)); next_gp = (i + 1) % MAX_GP; o->type = type; o->hatch = -1; o->page = 1; o->m = CGAffineTransformIdentity; UNLOCK(); *out = (H)(u64)(BASE_GP + i * 4); return o;
}
static u32 drop_gp(H h, int type) {
  LOCK(); Gp *o = gp(h, type); if (!o || o->fixed) { UNLOCK(); return o ? OK : BAD; }
  table[((u64)h - BASE_GP) / 4] = NULL; UNLOCK();
  if (o->path) CGPathRelease(o->path); surface_free(o->s); if (o->file) CFRelease(o->file); if (o->locked && o->lock_own) mem_free(o->locked); if (o->lent && o->type == GRAPHICS) { Gp *i = gp((H)o->image, IMAGE); if (i) i->lent = 0; surface_dc_free((H)o->lent); } free(o); return OK;
}

// ---------- start and memory ----------
static u32 WIN GdiplusNotificationHook_(H *token) { if (!token) return BAD; *token = (H)1; return OK; }
static u32 WIN GdiplusNotificationUnhook_(H token) { return OK; }
static u32 WIN GdiplusStartup_(H *token, const u8 *input, u8 *output) {
  if (!token || !input) return BAD; u32 version = (u32)get(input, "ipii", 0); if (version != 1 && version != 2) return BAD_VERSION;
  if (get(input, "ipii", 2)) { if (!output) return BAD; putp(output, 0, (u64)find_builtin("GdiplusNotificationHook")); putp(output, 1, (u64)find_builtin("GdiplusNotificationUnhook")); } // the program runs its own message loop for us
  *token = (H)1; return OK;
}
static u32 WIN GdiplusShutdown_(H token) { return OK; }
static u64 WIN GdipAlloc_(u64 n) { return (u64)mem_alloc(n, 0); }
static u32 WIN GdipFree_(void *p) { if (p) mem_free(p); return OK; }

// ---------- pixels ----------
static int bytes_of(int format) { return format == RGB24 ? 3 : format == RGB32 || format == ARGB32 || format == PARGB32 ? 4 : 0; }
static int has_alpha(int format) { return format == ARGB32 || format == PARGB32; }
// Our pixel memory holds colors already multiplied by how solid they are. GDI+ programs mostly see them unmultiplied.
static u32 multiplied(u32 v) { u32 a = v >> 24, r = a << 24; for (int i = 0; i < 24; i += 8) r |= ((v >> i & 255) * a + 127) / 255 << i; return r; }
static u32 divided(u32 v) { u32 a = v >> 24, r = a << 24; if (!a) return 0; for (int i = 0; i < 24; i += 8) { u32 c = ((v >> i & 255) * 255 + a / 2) / a; r |= (c > 255 ? 255 : c) << i; } return r; }
static u32 read_pixel(const u8 *p, int format) { if (format == RGB24) return 0xFF000000 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0]; u32 v; memcpy(&v, p, 4); return format == ARGB32 ? multiplied(v) : format == RGB32 ? v | 0xFF000000 : v; }
static void write_pixel(u8 *p, int format, u32 v) { if (format == RGB24) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); return; } v = format == ARGB32 ? divided(v) : format == RGB32 ? v | 0xFF000000 : v; memcpy(p, &v, 4); }
static void pixels_in(Surface *s, Box r, const u8 *from, i32 stride, int format) { int n = bytes_of(format); for (int y = r.t; y < r.b; y++) for (int x = r.l; x < r.r; x++) s->px[y * s->w + x] = read_pixel(from + (ptrdiff_t)(y - r.t) * stride + (ptrdiff_t)(x - r.l) * n, format); }
static void pixels_out(const Surface *s, Box r, u8 *to, i32 stride, int format) { int n = bytes_of(format); for (int y = r.t; y < r.b; y++) for (int x = r.l; x < r.r; x++) write_pixel(to + (ptrdiff_t)(y - r.t) * stride + (ptrdiff_t)(x - r.l) * n, format, s->px[y * s->w + x]); }
static Box whole(const Surface *s) { return (Box){0, 0, s->w, s->h}; }
// shortcut: a picture on the program's own pixels is copied before and after each use, so half clear colors can change by one step
static void reload(Gp *i) { if (i->user) pixels_in(i->s, whole(i->s), i->user, i->stride, i->format); }
static void store(Gp *i) { if (!has_alpha(i->format)) for (int k = 0; k < i->s->w * i->s->h; k++) i->s->px[k] |= 0xFF000000; if (i->user) pixels_out(i->s, whole(i->s), i->user, i->stride, i->format); }

// ---------- graphics: where to draw ----------
static float per_unit(int unit) { return unit == 3 ? 96 / 72.f : unit == 4 ? 96 : unit == 5 ? 96 / 300.f : unit == 6 ? 96 / 25.4f : 1; } // pixels in one unit
static u32 WIN GdipCreateFromHDC_(H hdc, H *out) { u8 any[92]; if (!out || !dc_logfont(hdc, any)) return BAD; Gp *g = make(GRAPHICS, out); if (!g) return NO_MEMORY; g->hdc = (u64)hdc; return OK; }
static u32 WIN GdipGetImageGraphicsContext_(H image, H *out) { if (!gp(image, IMAGE) || !out) return BAD; Gp *g = make(GRAPHICS, out); if (!g) return NO_MEMORY; g->image = (u64)image; return OK; }
static u32 WIN GdipDeleteGraphics_(H g) { return drop_gp(g, GRAPHICS); }
static u32 WIN GdipGetDC_(H graphics, H *hdc) {
  Gp *g = gp(graphics, GRAPHICS), *i; if (!g || !hdc) return BAD; if (!g->image) { *hdc = (H)g->hdc; return OK; }
  if (!(i = gp((H)g->image, IMAGE))) return BAD; if (g->lent || i->lent) return WRONG_STATE; reload(i); *hdc = surface_dc(i->s); g->lent = (u64)*hdc; i->lent = 1; return OK;
}
static u32 WIN GdipReleaseDC_(H graphics, H hdc) {
  Gp *g = gp(graphics, GRAPHICS), *i; if (!g) return BAD; if (!g->image) return OK; if (!g->lent || (u64)hdc != g->lent) return BAD;
  surface_dc_free(hdc); g->lent = 0; if ((i = gp((H)g->image, IMAGE))) { i->lent = 0; store(i); } return OK;
}
#define SETTING(name, type, field, kind) static u32 WIN name##_(H h, kind v) { Gp *o = gp(h, type); if (!o) return BAD; o->field = v; return OK; }
SETTING(GdipSetCompositingMode, GRAPHICS, compositing, i32) SETTING(GdipSetSmoothingMode, GRAPHICS, smoothing, i32)
SETTING(GdipSetInterpolationMode, GRAPHICS, interpolation, i32) SETTING(GdipSetTextRenderingHint, GRAPHICS, hint, i32)
static u32 WIN GdipSetCompositingQuality_(H g, i32 v) { return gp(g, GRAPHICS) ? OK : BAD; } // Core Graphics has one way to mix colors
static u32 WIN GdipSetPageUnit_(H graphics, i32 unit) { Gp *g = gp(graphics, GRAPHICS); if (!g || unit < 1 || unit > 6) return BAD; g->page = per_unit(unit); return OK; }

// The canvas of a graphics: its pixels, with the clip and the coordinates that the program set. NULL: there are no pixels to draw into.
static Surface *open_canvas(Gp *g, int stroke) { // stroke: whole coordinates are the middles of pixels, so that a thin line fills one row
  Surface *s; Gp *i = NULL;
  if (g->image) { if (!(i = gp((H)g->image, IMAGE))) return NULL; reload(i); LOCK(); s = i->s; CGContextSaveGState(s->cg); }
  else if (!(s = dc_open((H)g->hdc))) return NULL;
  CGContextRef c = s->cg; if (stroke) CGContextTranslateCTM(c, 0.5, 0.5); CGContextScaleCTM(c, g->page, g->page); CGContextConcatCTM(c, g->m);
  CGContextSetShouldAntialias(c, g->smoothing == 2 || g->smoothing >= 4); if (g->compositing == 1 && i) CGContextSetBlendMode(c, kCGBlendModeCopy);
  return s;
}
static void close_canvas(Gp *g, Surface *s) { Gp *i = g->image ? gp((H)g->image, IMAGE) : NULL; if (i) store(i); dc_close(s); }

// ---------- matrices and the world of a graphics ----------
static CGAffineTransform joined(CGAffineTransform m, CGAffineTransform more, int order) { return order ? CGAffineTransformConcat(m, more) : CGAffineTransformConcat(more, m); } // order 0: more comes first
static u32 turn(H h, int type, CGAffineTransform more, int order) { Gp *o = gp(h, type); if (!o) return BAD; o->m = joined(o->m, more, order); return OK; }
static CGAffineTransform rotation(float degrees) { return CGAffineTransformMakeRotation(degrees * M_PI / 180); }
static u32 WIN GdipCreateMatrix_(H *out) { if (!out) return BAD; return make(MATRIX, out) ? OK : NO_MEMORY; }
static u32 WIN GdipDeleteMatrix_(H m) { return drop_gp(m, MATRIX); }
static u32 WIN GdipRotateMatrix_(H m, float angle, i32 order) { return turn(m, MATRIX, rotation(angle), order); }
static u32 WIN GdipScaleMatrix_(H m, float x, float y, i32 order) { return turn(m, MATRIX, CGAffineTransformMakeScale(x, y), order); }
static u32 WIN GdipTranslateMatrix_(H m, float x, float y, i32 order) { return turn(m, MATRIX, CGAffineTransformMakeTranslation(x, y), order); }
static u32 WIN GdipInvertMatrix_(H matrix) { Gp *m = gp(matrix, MATRIX); if (!m || m->m.a * m->m.d - m->m.b * m->m.c == 0) return BAD; m->m = CGAffineTransformInvert(m->m); return OK; }
static u32 WIN GdipTransformMatrixPoints_(H matrix, float *p, i32 n) {
  Gp *m = gp(matrix, MATRIX); if (!m || !p || n <= 0) return BAD; for (i32 i = 0; i < n; i++) { CGPoint q = CGPointApplyAffineTransform(CGPointMake(p[2 * i], p[2 * i + 1]), m->m); p[2 * i] = (float)q.x; p[2 * i + 1] = (float)q.y; } return OK;
}
static u32 WIN GdipSetWorldTransform_(H graphics, H matrix) { Gp *g = gp(graphics, GRAPHICS), *m = gp(matrix, MATRIX); if (!g || !m) return BAD; g->m = m->m; return OK; }
static u32 WIN GdipResetWorldTransform_(H graphics) { Gp *g = gp(graphics, GRAPHICS); if (!g) return BAD; g->m = CGAffineTransformIdentity; return OK; }
static u32 WIN GdipRotateWorldTransform_(H g, float angle, i32 order) { return turn(g, GRAPHICS, rotation(angle), order); }
static u32 WIN GdipScaleWorldTransform_(H g, float x, float y, i32 order) { return turn(g, GRAPHICS, CGAffineTransformMakeScale(x, y), order); }
static u32 WIN GdipTranslateWorldTransform_(H g, float x, float y, i32 order) { return turn(g, GRAPHICS, CGAffineTransformMakeTranslation(x, y), order); }

// ---------- brushes and pens ----------
static u32 WIN GdipCreateSolidFill_(u32 color, H *out) { if (!out) return BAD; Gp *b = make(BRUSH, out); if (!b) return NO_MEMORY; b->color = color; return OK; }
static u32 WIN GdipSetSolidFillColor_(H brush, u32 color) { Gp *b = gp(brush, BRUSH); if (!b || b->hatch >= 0) return BAD; b->color = color; return OK; }
static u32 WIN GdipCreateHatchBrush_(i32 how, u32 fore, u32 back, H *out) {
  if (!out || how < 0 || how > 52) return BAD; if (how > 5 && how != 49 && how != 50) return NOT_YET; // shortcut: lines, crosses and checkerboards; add others when a program uses them
  Gp *b = make(BRUSH, out); if (!b) return NO_MEMORY; b->hatch = how; b->color = fore; b->back = back; return OK;
}
static u32 WIN GdipDeleteBrush_(H b) { return drop_gp(b, BRUSH); }
static u32 WIN GdipCreatePen1_(u32 color, float width, i32 unit, H *out) { if (!out) return BAD; Gp *p = make(PEN, out); if (!p) return NO_MEMORY; p->color = color; p->width = width; p->unit = unit; return OK; }
static u32 WIN GdipCreatePen2_(H brush, float width, i32 unit, H *out) { Gp *b = gp(brush, BRUSH); return b ? GdipCreatePen1_(b->color, width, unit, out) : BAD; } // shortcut: a hatched pen draws in the front color
static u32 WIN GdipSetPenWidth_(H pen, float width) { Gp *p = gp(pen, PEN); if (!p) return BAD; p->width = width; return OK; }
static u32 WIN GdipDeletePen_(H p) { return drop_gp(p, PEN); }
static u32 clone(H from_h, int type, H *out) {
  Gp *from = gp(from_h, type), *o; if (!from || !out) return BAD; if (!(o = make(type, out))) return NO_MEMORY;
  if (from->s) reload(from); *o = *from; o->fixed = 0; o->locked = NULL; o->user = NULL; o->lent = 0;
  if (from->path) o->path = CGPathCreateMutableCopy(from->path); if (from->file) CFRetain(from->file);
  if (from->s) { o->s = surface(from->s->w, from->s->h); if (!o->s) { drop_gp(*out, type); return NO_MEMORY; } memcpy(o->s->px, from->s->px, (size_t)o->s->w * (size_t)o->s->h * 4); }
  return OK;
}
static u32 WIN GdipCloneBrush_(H b, H *out) { return clone(b, BRUSH, out); }

static void color_of(CGContextRef c, u32 v, int stroke) { (stroke ? CGContextSetRGBStrokeColor : CGContextSetRGBFillColor)(c, (v >> 16 & 255) / 255.0, (v >> 8 & 255) / 255.0, (v & 255) / 255.0, (v >> 24) / 255.0); }
static void hatch(CGContextRef c, const Gp *b) { // fills the clip with 8 by 8 tiles. A tile's first row is at its bottom here, because y counts downward
  u32 px[64]; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { int h = b->hatch, on = h == 0 ? y == 0 : h == 1 ? x == 0 : h == 2 ? x == y : h == 3 ? x == 7 - y : h == 4 ? !x || !y : h == 5 ? x == y || x == 7 - y : h == 49 ? (x / 2 + y / 2) % 2 == 0 : (x / 4 + y / 4) % 2 == 0; px[(7 - y) * 8 + x] = multiplied(on ? b->color : b->back); }
  CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB(); CGContextRef tile = CGBitmapContextCreate(px, 8, 8, 8, 32, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little); CGImageRef i = CGBitmapContextCreateImage(tile);
  CGContextDrawTiledImage(c, CGRectMake(0, 0, 8, 8), i); CGImageRelease(i); CGContextRelease(tile); CGColorSpaceRelease(space);
}
static u32 fill_shape(H graphics, H brush, CGPathRef shape, int winding) {
  Gp *g = gp(graphics, GRAPHICS), *b = gp(brush, BRUSH); if (!g || !b) return BAD; if (CGPathIsEmpty(shape)) return OK; Surface *s = open_canvas(g, 0); if (!s) return OK; CGContextRef c = s->cg;
  CGContextAddPath(c, shape);
  if (b->hatch >= 0) { if (winding) CGContextClip(c); else CGContextEOClip(c); hatch(c, b); }
  else { color_of(c, b->color, 0); if (winding) CGContextFillPath(c); else CGContextEOFillPath(c); }
  close_canvas(g, s); return OK;
}
static u32 stroke_shape(H graphics, H pen, CGPathRef shape) {
  Gp *g = gp(graphics, GRAPHICS), *p = gp(pen, PEN); if (!g || !p) return BAD; if (CGPathIsEmpty(shape)) return OK; Surface *s = open_canvas(g, 1); if (!s) return OK; CGContextRef c = s->cg;
  double scale = g->page * hypot(g->m.a, g->m.b), one = scale > 0 ? 1 / scale : 1, w = p->unit ? p->width * per_unit(p->unit) / g->page : p->width; if (!(w > one)) w = one; // never thinner than one pixel
  CGContextSetLineWidth(c, w); CGContextSetLineCap(c, w <= one ? kCGLineCapSquare : kCGLineCapButt); color_of(c, p->color, 1); CGContextAddPath(c, shape); CGContextStrokePath(c);
  close_canvas(g, s); return OK;
}
static u32 line(H g, H pen, double x1, double y1, double x2, double y2) { CGMutablePathRef p = CGPathCreateMutable(); CGPathMoveToPoint(p, NULL, x1, y1); CGPathAddLineToPoint(p, NULL, x2, y2); u32 r = stroke_shape(g, pen, p); CGPathRelease(p); return r; }
static u32 WIN GdipDrawLine_(H g, H pen, float x1, float y1, float x2, float y2) { return line(g, pen, x1, y1, x2, y2); }
static u32 WIN GdipDrawLineI_(H g, H pen, i32 x1, i32 y1, i32 x2, i32 y2) { return line(g, pen, x1, y1, x2, y2); }
static CGPathRef box_path(double x, double y, double w, double h, int round) { CGMutablePathRef p = CGPathCreateMutable(); if (w > 0 && h > 0) (round ? CGPathAddEllipseInRect : CGPathAddRect)(p, NULL, CGRectMake(x, y, w, h)); return p; }
static u32 WIN GdipDrawRectangleI_(H g, H pen, i32 x, i32 y, i32 w, i32 h) { CGPathRef p = box_path(x, y, w, h, 0); u32 r = stroke_shape(g, pen, p); CGPathRelease(p); return r; }
static u32 WIN GdipFillRectangleI_(H g, H brush, i32 x, i32 y, i32 w, i32 h) { CGPathRef p = box_path(x, y, w, h, 0); u32 r = fill_shape(g, brush, p, 1); CGPathRelease(p); return r; }
static u32 WIN GdipFillEllipseI_(H g, H brush, i32 x, i32 y, i32 w, i32 h) { CGPathRef p = box_path(x, y, w, h, 1); u32 r = fill_shape(g, brush, p, 1); CGPathRelease(p); return r; }

// ---------- paths and regions ----------
static u32 WIN GdipCreatePath_(i32 mode, H *out) { if (!out) return BAD; Gp *p = make(PATH, out); if (!p) return NO_MEMORY; p->path = CGPathCreateMutable(); p->winding = mode == 1; return OK; }
static u32 WIN GdipDeletePath_(H p) { return drop_gp(p, PATH); }
static u32 WIN GdipAddPathRectangleI_(H path, i32 x, i32 y, i32 w, i32 h) { Gp *p = gp(path, PATH); if (!p) return BAD; if (w > 0 && h > 0) CGPathAddRect(p->path, NULL, CGRectMake(x, y, w, h)); return OK; }
static u32 WIN GdipDrawPath_(H g, H pen, H path) { Gp *p = gp(path, PATH); return p ? stroke_shape(g, pen, p->path) : BAD; }
static u32 WIN GdipFillPath_(H g, H brush, H path) { Gp *p = gp(path, PATH); return p ? fill_shape(g, brush, p->path, p->winding) : BAD; }
static u32 WIN GdipWindingModeOutline_(H path, H matrix, float flatness) { // only the outline of what a winding fill would cover
  Gp *p = gp(path, PATH), *m = gp(matrix, MATRIX); if (!p || (matrix && !m)) return BAD;
  CGPathRef outline = CGPathCreateCopyByNormalizing(p->path, false); if (!outline) return FAILED; CGMutablePathRef n = CGPathCreateMutable(); CGPathAddPath(n, m ? &m->m : NULL, outline); CGPathRelease(outline); CGPathRelease(p->path); p->path = n; return OK;
}
static u32 WIN GdipCreateRegion_(H *out) { if (!out) return BAD; Gp *r = make(REGION, out); if (!r) return NO_MEMORY; r->infinite = 1; r->path = CGPathCreateMutable(); return OK; }
static u32 WIN GdipDeleteRegion_(H r) { return drop_gp(r, REGION); }
static u32 WIN GdipGetClip_(H graphics, H region) { // no function that we have sets a clip, so it is the whole world
  Gp *r = gp(region, REGION); if (!gp(graphics, GRAPHICS) || !r) return BAD; r->infinite = 1; return OK;
}
static u32 WIN GdipGetRegionBounds_(H region, H graphics, float *out) {
  Gp *r = gp(region, REGION); if (!r || !gp(graphics, GRAPHICS) || !out) return BAD;
  CGRect b = r->infinite ? CGRectMake(-4194304, -4194304, 8388608, 8388608) : CGPathIsEmpty(r->path) ? CGRectZero : CGPathGetBoundingBox(r->path);
  out[0] = (float)b.origin.x; out[1] = (float)b.origin.y; out[2] = (float)b.size.width; out[3] = (float)b.size.height; return OK;
}
static u32 WIN GdipGetRegionHRgn_(H region, H graphics, H *hrgn) { // shortcut: GDI gets the box around the region. NULL stands for the whole world
  Gp *r = gp(region, REGION), *g = gp(graphics, GRAPHICS); if (!r || !g || !hrgn) return BAD; if (r->infinite) { *hrgn = NULL; return OK; }
  CGRect b = CGPathIsEmpty(r->path) ? CGRectZero : CGRectApplyAffineTransform(CGPathGetBoundingBox(r->path), CGAffineTransformConcat(g->m, CGAffineTransformMakeScale(g->page, g->page)));
  *hrgn = rect_region((Box){(int)floor(b.origin.x), (int)floor(b.origin.y), (int)ceil(b.origin.x + b.size.width), (int)ceil(b.origin.y + b.size.height)}); return OK;
}

// ---------- pictures ----------
static Gp *new_picture(i64 w, i64 h, int format, H *out) {
  if (w <= 0 || h <= 0 || w > 20000 || h > 20000) return NULL; Surface *s = surface((int)w, (int)h); if (!s) return NULL; Gp *o = make(IMAGE, out); if (!o) { surface_free(s); return NULL; }
  o->s = s; o->format = format; o->dpi_x = o->dpi_y = 96; if (!has_alpha(format)) store(o); return o;
}
static u32 WIN GdipCreateBitmapFromScan0_(i32 w, i32 h, i32 stride, i32 format, u8 *scan0, H *out) {
  int n = bytes_of(format); if (!out || w <= 0 || h <= 0 || w > 20000 || h > 20000) return BAD; if (!n) return NOT_YET;
  if (scan0 && (stride % 4 || llabs((i64)stride) < (i64)w * n)) return BAD;
  Gp *o = new_picture(w, h, format, out); if (!o) return NO_MEMORY; if (scan0) { o->user = scan0; o->stride = stride; memset(o->s->px, 0, (size_t)w * (size_t)h * 4); reload(o); } return OK;
}
static u32 WIN GdipCreateBitmapFromGraphics_(i32 w, i32 h, H graphics, H *out) { if (!gp(graphics, GRAPHICS) || !out || w <= 0 || h <= 0) return BAD; return new_picture(w, h, PARGB32, out) ? OK : NO_MEMORY; }
static u32 copied(const Surface *from, H *out) { // a picture without clear parts, as GDI knows them
  Gp *o = new_picture(from->w, from->h, RGB32, out); if (!o) return NO_MEMORY; memcpy(o->s->px, from->px, (size_t)from->w * (size_t)from->h * 4); store(o); return OK;
}
static u32 WIN GdipCreateBitmapFromHBITMAP_(H bitmap, H palette, H *out) { Surface *from = picture((u64)bitmap); return from && out ? copied(from, out) : BAD; }
static u32 WIN GdipCreateBitmapFromGdiDib_(const u8 *info, const void *bits, H *out) {
  if (!info || !bits || !out) return BAD; Surface *from = dib(info, bits, 0); if (!from) return BAD; u32 r = copied(from, out); surface_free(from); return r;
}
static double property(CFDataRef file, int frame, CFStringRef key, double otherwise) {
  CGImageSourceRef from = file ? CGImageSourceCreateWithData(file, NULL) : NULL; CFDictionaryRef p = from ? CGImageSourceCopyPropertiesAtIndex(from, (size_t)frame, NULL) : NULL;
  CFNumberRef n = p ? CFDictionaryGetValue(p, key) : NULL; double v; if (!n || !CFNumberGetValue(n, kCFNumberDoubleType, &v)) v = otherwise; if (p) CFRelease(p); if (from) CFRelease(from); return v;
}
static size_t frames(CFDataRef file) { CGImageSourceRef from = file ? CGImageSourceCreateWithData(file, NULL) : NULL; size_t n = from ? CGImageSourceGetCount(from) : 1; if (from) CFRelease(from); return n; }
static Surface *decode(CFDataRef file, int frame, int *alpha) { // PNG, JPEG, GIF, TIFF, BMP, WebP and what else the Mac knows
  CGImageSourceRef from = CGImageSourceCreateWithData(file, NULL); if (!from) return NULL; CGImageRef i = CGImageSourceCreateImageAtIndex(from, (size_t)frame, NULL); Surface *s = NULL;
  if (i) {
    size_t w = CGImageGetWidth(i), h = CGImageGetHeight(i); if (w <= 20000 && h <= 20000) s = surface((int)w, (int)h);
    if (s) { CGContextSaveGState(s->cg); CGContextTranslateCTM(s->cg, 0, h); CGContextScaleCTM(s->cg, 1, -1); CGContextSetBlendMode(s->cg, kCGBlendModeCopy); CGContextDrawImage(s->cg, CGRectMake(0, 0, w, h), i); CGContextRestoreGState(s->cg); }
    CGImageAlphaInfo a = CGImageGetAlphaInfo(i); *alpha = a != kCGImageAlphaNone && a != kCGImageAlphaNoneSkipFirst && a != kCGImageAlphaNoneSkipLast; CGImageRelease(i);
  }
  CFRelease(from); return s;
}
static CFMutableDataRef stream_bytes(H stream) { // reads the program's IStream to its end. Read is the fourth function of its table
  u64 read = getp((void *)getp(stream, 0), 3); u8 *buf = mem_alloc(65536 + 4, 0); CFMutableDataRef all = CFDataCreateMutable(NULL, 0); if (!buf) return all;
  while (CFDataGetLength(all) < 1 << 28) { memset(buf + 65536, 0, 4); i32 hr = (i32)CALL(read, (u64)stream, (u64)buf, 65536, (u64)(buf + 65536)); u32 got; memcpy(&got, buf + 65536, 4); if (hr < 0 || !got || got > 65536) break; CFDataAppendBytes(all, buf, got); }
  mem_free(buf); return all;
}
static u32 WIN GdipCreateBitmapFromStream_(H stream, H *out) {
  if (!stream || !out) return BAD; CFDataRef file = stream_bytes(stream); int alpha = 0; Surface *s = decode(file, 0, &alpha); if (!s) { CFRelease(file); return UNKNOWN_FORMAT; }
  Gp *o = make(IMAGE, out); if (!o) { surface_free(s); CFRelease(file); return NO_MEMORY; }
  o->s = s; o->format = alpha ? ARGB32 : RGB24; o->file = file; o->dpi_x = (float)property(file, 0, kCGImagePropertyDPIWidth, 96); o->dpi_y = (float)property(file, 0, kCGImagePropertyDPIHeight, 96); return OK;
}
static u32 WIN GdipCreateHBITMAPFromBitmap_(H bitmap, H *out, u32 background) {
  Gp *i = gp(bitmap, IMAGE); if (!i || !out) return BAD; reload(i); Surface *s = surface(i->s->w, i->s->h); if (!s) return NO_MEMORY; u32 under = multiplied(background);
  for (int k = 0; k < s->w * s->h; k++) { u32 v = i->s->px[k], left = 255 - (v >> 24), r = 0; for (int j = 0; j < 32; j += 8) r |= ((v >> j & 255) + ((under >> j & 255) * left + 127) / 255) << j; s->px[k] = r; }
  *out = gdi_bitmap(s); return OK;
}
static u32 WIN GdipCloneBitmapAreaI_(i32 x, i32 y, i32 w, i32 h, i32 format, H bitmap, H *out) {
  Gp *from = gp(bitmap, IMAGE), *o; if (!from || !out || x < 0 || y < 0 || w <= 0 || h <= 0 || w > from->s->w - x || h > from->s->h - y) return BAD; if (!bytes_of(format)) return NOT_YET;
  reload(from); if (!(o = new_picture(w, h, format, out))) return NO_MEMORY; for (int r = 0; r < h; r++) memcpy(o->s->px + r * w, from->s->px + (y + r) * from->s->w + x, (size_t)w * 4);
  o->dpi_x = from->dpi_x; o->dpi_y = from->dpi_y; store(o); return OK;
}
static u32 WIN GdipCloneImage_(H image, H *out) { return clone(image, IMAGE, out); }
static u32 WIN GdipDisposeImage_(H image) { Gp *i = gp(image, IMAGE); return i && i->lent ? BUSY : drop_gp(image, IMAGE); }
static const char LOCKED[] = "iiiipp"; // BitmapData: width, height, stride, format, first row, reserved
static u32 WIN GdipBitmapLockBits_(H bitmap, const i32 *rect, u32 mode, i32 format, u8 *data) { // rect: x, y, width, height
  Gp *i = gp(bitmap, IMAGE); if (!i || !data || !(mode & 3)) return BAD; if (i->locked) return WRONG_STATE; int n = bytes_of(format); if (!n) return NOT_YET;
  i32 x = rect ? rect[0] : 0, y = rect ? rect[1] : 0, w = rect ? rect[2] : i->s->w, h = rect ? rect[3] : i->s->h; if (x < 0 || y < 0 || w <= 0 || h <= 0 || w > i->s->w - x || h > i->s->h - y) return BAD;
  if (mode & 4) { i->locked = (u8 *)get(data, LOCKED, 4); i->lock_stride = (i32)get(data, LOCKED, 2); i->lock_own = 0; if (!i->locked) return BAD; } // into the program's own buffer
  else { i->lock_stride = (w * n + 3) & ~3; i->locked = mem_alloc((u64)i->lock_stride * (u64)h, 1); i->lock_own = 1; if (!i->locked) return NO_MEMORY; }
  i->lock = (Box){x, y, x + w, y + h}; i->lock_mode = (int)mode; i->lock_format = format; reload(i); if (mode & 1 || i->lock_own) pixels_out(i->s, i->lock, i->locked, i->lock_stride, format);
  u64 v[6] = {(u64)w, (u64)h, (u32)i->lock_stride, (u64)format, (u64)i->locked, i->lock_own ? (u64)i->locked : 0}; for (int k = 0; k < 6; k++) set(data, LOCKED, k, v[k]); return OK;
}
static u32 WIN GdipBitmapUnlockBits_(H bitmap, u8 *data) {
  Gp *i = gp(bitmap, IMAGE); if (!i || !data) return BAD; if (!i->locked) return WRONG_STATE;
  if (i->lock_mode & 2) { pixels_in(i->s, i->lock, i->locked, i->lock_stride, i->lock_format); store(i); } if (i->lock_own) mem_free(i->locked); i->locked = NULL; return OK;
}
static u32 WIN GdipBitmapSetResolution_(H bitmap, float x, float y) { Gp *i = gp(bitmap, IMAGE); if (!i || !(x > 0) || !(y > 0)) return BAD; i->dpi_x = x; i->dpi_y = y; return OK; }
#define GETTING(name, type, value) static u32 WIN name##_(H h, type *out) { Gp *i = gp(h, IMAGE); if (!i || !out) return BAD; *out = value; return OK; }
GETTING(GdipGetImageWidth, u32, (u32)i->s->w) GETTING(GdipGetImageHeight, u32, (u32)i->s->h)
GETTING(GdipGetImageHorizontalResolution, float, i->dpi_x) GETTING(GdipGetImagePixelFormat, i32, i->format)
static u32 WIN GdipImageGetFrameCount_(H image, const u8 *kind, u32 *count) { Gp *i = gp(image, IMAGE); if (!i || !count) return BAD; *count = (u32)frames(i->file); return OK; }
static u32 WIN GdipImageSelectActiveFrame_(H image, const u8 *kind, u32 frame) {
  Gp *i = gp(image, IMAGE); if (!i || frame >= frames(i->file)) return BAD; if (i->locked || i->lent) return WRONG_STATE; if ((int)frame == i->frame) return OK; int alpha = 0; Surface *s = decode(i->file, (int)frame, &alpha); if (!s) return FAILED;
  surface_free(i->s); i->s = s; i->frame = (int)frame; return OK;
}
static u32 WIN GdipImageRotateFlip_(H image, i32 how) { // the low two bits: quarter turns to the right. Then 4: mirrored left to right
  Gp *i = gp(image, IMAGE); if (!i || how < 0 || how > 7) return BAD; if (i->locked || i->lent) return WRONG_STATE; if (!how) return OK; reload(i);
  Surface *from = i->s; int w = how & 1 ? from->h : from->w, h = how & 1 ? from->w : from->h; Surface *to = surface(w, h); if (!to) return NO_MEMORY;
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int u = how & 4 ? w - 1 - x : x, a, b; switch (how & 3) { case 0: a = u; b = y; break; case 1: a = y; b = from->h - 1 - u; break; case 2: a = from->w - 1 - u; b = from->h - 1 - y; break; default: a = from->w - 1 - y; b = u; } to->px[y * w + x] = from->px[b * from->w + a]; }
  if (how & 1) { float t = i->dpi_x; i->dpi_x = i->dpi_y; i->dpi_y = t; i->user = NULL; } // turned pictures no longer fit in the program's memory
  surface_free(from); i->s = to; store(i); return OK;
}
// Of the facts that a picture file carries, only which way up it was taken (0x112) is passed on.
static const char ITEM[] = "iiwp"; // PropertyItem: id, length of the value, kind, value
static u32 item_size(void) { return place_of(ITEM, 3) + (is32 ? 4 : 8); }
static int upright(const Gp *i, u32 id) { return id == 0x112 ? (int)property(i->file, i->frame, kCGImagePropertyOrientation, 0) : 0; }
static u32 WIN GdipGetPropertyItemSize_(H image, u32 id, u32 *size) { Gp *i = gp(image, IMAGE); if (!i || !size) return BAD; if (!upright(i, id)) return NO_PROPERTY; *size = item_size() + 2; return OK; }
static u32 WIN GdipGetPropertyItem_(H image, u32 id, u32 size, u8 *out) {
  Gp *i = gp(image, IMAGE); if (!i || !out) return BAD; int v = upright(i, id); if (!v) return NO_PROPERTY; if (size != item_size() + 2) return BAD;
  u16 value = (u16)v; u8 *at = out + item_size(); memcpy(at, &value, 2); set(out, ITEM, 0, id); set(out, ITEM, 1, 2); set(out, ITEM, 2, 3); set(out, ITEM, 3, (u64)at); return OK;
}
static u32 WIN GdipSetPropertyItem_(H image, const u8 *item) { return gp(image, IMAGE) ? NOT_THIS_PROPERTY : BAD; }

// The kinds of file that GDI+ can save. n: the last byte of the number that names the encoder, f: of the number that names the format.
static const struct { u8 n, f; const char *name, *ext, *mime; CFStringRef uti; } codecs[] = {
  {0, 0xAB, "BMP", "*.BMP;*.DIB;*.RLE", "image/bmp", CFSTR("com.microsoft.bmp")}, {1, 0xAE, "JPEG", "*.JPG;*.JPEG;*.JPE;*.JFIF", "image/jpeg", CFSTR("public.jpeg")},
  {2, 0xB0, "GIF", "*.GIF", "image/gif", CFSTR("com.compuserve.gif")}, {5, 0xB1, "TIFF", "*.TIF;*.TIFF", "image/tiff", CFSTR("public.tiff")}, {6, 0xAF, "PNG", "*.PNG", "image/png", CFSTR("public.png")}};
#define CODECS ((int)(sizeof codecs / sizeof *codecs))
static void encoder_id(int k, u8 *id) { memcpy(id, "\x00\xF4\x7C\x55\x04\x1A\xD3\x11\x9A\x73\x00\x00\xF8\x1E\xF3\x2E", 16); id[0] = codecs[k].n; }
static u32 encoder_size(void) { return is32 ? 76 : 104; }
static u32 WIN GdipGetImageEncodersSize_(u32 *count, u32 *size) {
  if (!count || !size) return BAD; u32 n = encoder_size() * CODECS; for (int k = 0; k < CODECS; k++) n += 2 * (u32)(2 * strlen(codecs[k].name) + 2 + strlen(codecs[k].ext) + 1 + strlen(codecs[k].mime) + 1);
  *count = CODECS; *size = n; return OK;
}
static u32 WIN GdipGetImageEncoders_(u32 count, u32 size, u8 *out) {
  u32 n, total; GdipGetImageEncodersSize_(&n, &total); if (!out || count != n || size < total) return BAD; u32 each = encoder_size(); memset(out, 0, total); u16 *text = (u16 *)(out + each * n);
  for (int k = 0; k < CODECS; k++) {
    u8 *o = out + each * (u32)k, *p = o + 32; encoder_id(k, o); memcpy(o + 16, "\x00\x3C\x6B\xB9\x28\x07\xD3\x11\x9D\x7B\x00\x00\xF8\x1E\xF3\x2E", 16); o[16] = codecs[k].f;
    const char *names[5] = {codecs[k].name, NULL, codecs[k].name, codecs[k].ext, codecs[k].mime}; // codec, DLL, format, file names, MIME type
    for (int j = 0; j < 5; j++) if (names[j]) { putp(p, j, (u64)text); for (const char *c = names[j]; *c; c++) *text++ = (u8)*c; *text++ = 0; }
    u32 flags[2] = {0x10007, 1}; memcpy(p + 5 * (is32 ? 4 : 8), flags, 8); // built in, reads and writes bitmaps. Version 1
  }
  return OK;
}
static CGImageRef image_of(const Surface *s, int alpha) { // a copy, so that a picture can be drawn onto itself
  CFDataRef d = CFDataCreate(NULL, (const u8 *)s->px, (CFIndex)s->w * s->h * 4); CGDataProviderRef from = CGDataProviderCreateWithCFData(d); CFRelease(d); CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
  CGImageRef i = CGImageCreate((size_t)s->w, (size_t)s->h, 8, 32, (size_t)s->w * 4, space, (alpha ? kCGImageAlphaPremultipliedFirst : kCGImageAlphaNoneSkipFirst) | kCGBitmapByteOrder32Little, from, NULL, false, kCGRenderingIntentDefault);
  CGDataProviderRelease(from); CGColorSpaceRelease(space); return i;
}
static u32 WIN GdipSaveImageToFile_(H image, const u16 *path, const u8 *encoder, const u8 *params) {
  Gp *i = gp(image, IMAGE); if (!i || !path || !encoder) return BAD; int k = 0; u8 id[16]; for (; k < CODECS; k++) { encoder_id(k, id); if (!memcmp(id, encoder, 16)) break; } if (k == CODECS) return UNKNOWN_FORMAT;
  CFMutableDictionaryRef how = CFDictionaryCreateMutable(NULL, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (params && *(const u32 *)params) { // the first setting: its name, how many values, their type, where they are. Only the JPEG quality is known
    const u8 *p = params + (is32 ? 4 : 8); if (!memcmp(p, "\xB5\xE4\x5B\x1D\x4A\xFA\x2D\x45\x9C\xDD\x5D\xB3\x51\x05\xE7\xEB", 16)) { const u32 *value = (const u32 *)getp(p + 24, 0); if (value) { double q = *value / 100.0; CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &q); CFDictionarySetValue(how, kCGImageDestinationLossyCompressionQuality, n); CFRelease(n); } }
  }
  reload(i); char *win = dup8(path), *mac = mac_path(win); CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const u8 *)mac, (CFIndex)strlen(mac), false); free(win); free(mac);
  CGImageDestinationRef to = url ? CGImageDestinationCreateWithURL(url, codecs[k].uti, 1, NULL) : NULL; u32 r = SYSTEM_ERROR;
  if (to) { CGImageRef picture_ = image_of(i->s, has_alpha(i->format)); CGImageDestinationAddImage(to, picture_, how); if (CGImageDestinationFinalize(to)) r = OK; CGImageRelease(picture_); CFRelease(to); }
  if (url) CFRelease(url); CFRelease(how); return r;
}
static u32 draw_picture(H graphics, H image, double dx, double dy, double dw, double dh, double sx, double sy, double sw, double sh) {
  Gp *g = gp(graphics, GRAPHICS), *i = gp(image, IMAGE); if (!g || !i) return BAD; if (!(sw > 0 && sh > 0 && dw != 0 && dh != 0)) return OK;
  double l = fmax(sx, 0), t = fmax(sy, 0), r = fmin(sx + sw, i->s->w), b = fmin(sy + sh, i->s->h); if (r <= l || b <= t) return OK; // what lies outside the picture is not drawn
  dx += (l - sx) * dw / sw; dy += (t - sy) * dh / sh; dw *= (r - l) / sw; dh *= (b - t) / sh;
  reload(i); CGImageRef all = image_of(i->s, has_alpha(i->format)), part = CGImageCreateWithImageInRect(all, CGRectMake(l, t, r - l, b - t)); CGImageRelease(all); if (!part) return OK;
  Surface *s = open_canvas(g, 0); if (s) {
    CGContextSetInterpolationQuality(s->cg, g->interpolation == 5 || (dw == r - l && dh == b - t) ? kCGInterpolationNone : kCGInterpolationHigh); // 5: the nearest pixel
    CGContextTranslateCTM(s->cg, dx, dy + dh); CGContextScaleCTM(s->cg, 1, -1); CGContextDrawImage(s->cg, CGRectMake(0, 0, dw, dh), part); close_canvas(g, s);
  }
  CGImageRelease(part); return OK;
}
static u32 WIN GdipDrawImageI_(H graphics, H image, i32 x, i32 y) { // at its size on paper: 96 of its dots per inch are one pixel each
  Gp *g = gp(graphics, GRAPHICS), *i = gp(image, IMAGE); if (!g || !i) return BAD;
  return draw_picture(graphics, image, x, y, i->s->w * 96.0 / i->dpi_x / g->page, i->s->h * 96.0 / i->dpi_y / g->page, 0, 0, i->s->w, i->s->h);
}
// shortcut: the source is given in pixels. attributes only says how edges wrap, and we never read past them
static u32 WIN GdipDrawImageRectRect_(H g, H image, float dx, float dy, float dw, float dh, float sx, float sy, float sw, float sh, i32 unit, H attributes, void *stop, void *data) { return unit == 2 ? draw_picture(g, image, dx, dy, dw, dh, sx, sy, sw, sh) : NOT_YET; }
static u32 WIN GdipDrawImageRectRectI_(H g, H image, i32 dx, i32 dy, i32 dw, i32 dh, i32 sx, i32 sy, i32 sw, i32 sh, i32 unit, H attributes, void *stop, void *data) { return unit == 2 ? draw_picture(g, image, dx, dy, dw, dh, sx, sy, sw, sh) : NOT_YET; }
static u32 WIN GdipCreateImageAttributes_(H *out) { if (!out) return BAD; return make(ATTRIBUTES, out) ? OK : NO_MEMORY; }
static u32 WIN GdipSetImageAttributesWrapMode_(H a, i32 wrap, u32 color, i32 clamp) { return gp(a, ATTRIBUTES) ? OK : BAD; }
static u32 WIN GdipDisposeImageAttributes_(H a) { return drop_gp(a, ATTRIBUTES); }

// ---------- fonts ----------
static u32 new_font(int type, const char *face, float em, int style, int unit, H *out) {
  if (!out) return BAD; Gp *f = make(type, out); if (!f) return NO_MEMORY; u16 *w = dup16(face); size_t n = wlen(w); memcpy(f->face, w, (n > 31 ? 31 : n) * 2); free(w); f->em = em; f->style = style; f->unit = unit; return OK;
}
static u32 WIN GdipCreateFontFamilyFromName_(const u16 *name, H collection, H *out) {
  if (!name || !out) return BAD; char *face = dup8(name); u32 r = has_face(face) ? new_font(FAMILY, face, 0, 0, 0, out) : NO_FAMILY; free(face); return r;
}
static u32 WIN GdipGetGenericFontFamilySansSerif_(H *out) { // one for the whole program, as in Windows
  static H made; if (!out) return BAD; if (!made) { u32 r = new_font(FAMILY, "Microsoft Sans Serif", 0, 0, 0, &made); if (r) return r; gp(made, FAMILY)->fixed = 1; } *out = made; return OK;
}
static u32 WIN GdipDeleteFontFamily_(H f) { return drop_gp(f, FAMILY); }
static u32 WIN GdipGetFamily_(H font, H *out) { Gp *f = gp(font, FONT), *o; if (!f || !out) return BAD; if (!(o = make(FAMILY, out))) return NO_MEMORY; memcpy(o->face, f->face, sizeof f->face); return OK; }
static u32 WIN GdipGetFamilyName_(H family, u16 *name, u32 language) { Gp *f = gp(family, FAMILY); if (!f || !name) return BAD; memcpy(name, f->face, sizeof f->face); return OK; }
static u32 WIN GdipCreateFont_(H family, float em, i32 style, i32 unit, H *out) {
  Gp *f = gp(family, FAMILY), *o; if (!f || !out || !(em > 0) || unit < 0 || unit == 1 || unit > 6) return BAD; if (!(o = make(FONT, out))) return NO_MEMORY; memcpy(o->face, f->face, sizeof f->face); o->em = em; o->style = style; o->unit = unit; return OK;
}
static CTFontRef mac_font(const u16 *face, double size, int style) { char *n = dup8(face); CTFontRef f = named_font(n, size, style & 1, style & 2); free(n); return f; }
static u32 from_logfont(const u8 *lf, const char *face, H *out) { // lf: the numbers in front of a LOGFONT's name. A positive height is that of a line
  i32 height, weight; memcpy(&height, lf, 4); memcpy(&weight, lf + 16, 4); int style = (weight >= 600) | (lf[20] ? 2 : 0) | (lf[21] ? 4 : 0) | (lf[22] ? 8 : 0);
  double em = height < 0 ? -(double)height : height ? height : 13;
  if (height > 0) { CTFontRef f = named_font(face, em, style & 1, style & 2); em = em * em / (CTFontGetAscent(f) + CTFontGetDescent(f)); CFRelease(f); }
  return new_font(FONT, *face ? face : "Tahoma", (float)em, style, 0, out);
}
static u32 WIN GdipCreateFontFromDC_(H hdc, H *out) { u8 lf[92]; if (!out || !dc_logfont(hdc, lf)) return BAD; char *face = dup8((const u16 *)(lf + 28)); u32 r = from_logfont(lf, face, out); free(face); return r; }
static u32 WIN GdipCreateFontFromLogfontA_(H hdc, const u8 *lf, H *out) { if (!lf || !out) return BAD; char face[33] = {0}; memcpy(face, lf + 28, 32); return from_logfont(lf, face, out); }
static double size_in(const Gp *f, const Gp *g) { return f->unit ? f->em * per_unit(f->unit) / (g ? g->page : 1) : f->em; } // the letters, in the coordinates of the graphics
static u32 WIN GdipGetLogFontW_(H font, H graphics, u8 *lf) {
  Gp *f = gp(font, FONT), *g = gp(graphics, GRAPHICS); if (!f || !g || !lf) return BAD; memset(lf, 0, 92); i32 height = -(i32)lround(size_in(f, g) * g->page), weight = f->style & 1 ? 700 : 400;
  memcpy(lf, &height, 4); memcpy(lf + 16, &weight, 4); lf[20] = !!(f->style & 2); lf[21] = !!(f->style & 4); lf[22] = !!(f->style & 8); lf[23] = 1; memcpy(lf + 28, f->face, sizeof f->face); return OK;
}
static double line_height(CTFontRef f) { return CTFontGetAscent(f) + CTFontGetDescent(f) + CTFontGetLeading(f); }
static u32 WIN GdipGetFontHeight_(H font, H graphics, float *out) {
  Gp *f = gp(font, FONT), *g = gp(graphics, GRAPHICS); if (!f || (graphics && !g) || !out) return BAD; CTFontRef t = mac_font(f->face, size_in(f, g), f->style); *out = (float)line_height(t); CFRelease(t); return OK;
}
static u32 WIN GdipDeleteFont_(H f) { return drop_gp(f, FONT); }

// ---------- how text is laid out ----------
static u32 WIN GdipCreateStringFormat_(i32 flags, u32 language, H *out) { if (!out) return BAD; Gp *f = make(FORMAT, out); if (!f) return NO_MEMORY; f->flags = flags; f->trimming = 1; return OK; }
static u32 generic(int typographic, H *out) { // the two ready-made formats, one of each for the whole program
  static H made[2]; if (!out) return BAD;
  if (!made[typographic]) { u32 r = GdipCreateStringFormat_(typographic ? 0x6004 : 0, 0, &made[typographic]); if (r) return r; Gp *f = gp(made[typographic], FORMAT); f->fixed = 1; f->typographic = typographic; if (typographic) f->trimming = 0; }
  *out = made[typographic]; return OK;
}
static u32 WIN GdipStringFormatGetGenericDefault_(H *out) { return generic(0, out); }
static u32 WIN GdipStringFormatGetGenericTypographic_(H *out) { return generic(1, out); }
static u32 WIN GdipCloneStringFormat_(H f, H *out) { return clone(f, FORMAT, out); }
static u32 WIN GdipDeleteStringFormat_(H f) { return drop_gp(f, FORMAT); }
SETTING(GdipSetStringFormatAlign, FORMAT, align, i32) SETTING(GdipSetStringFormatLineAlign, FORMAT, line_align, i32)
SETTING(GdipSetStringFormatFlags, FORMAT, flags, i32) SETTING(GdipSetStringFormatTrimming, FORMAT, trimming, i32)
static u32 WIN GdipGetStringFormatFlags_(H format, i32 *out) { Gp *f = gp(format, FORMAT); if (!f || !out) return BAD; *out = f->flags; return OK; }
static u32 WIN GdipSetStringFormatMeasurableCharacterRanges_(H format, i32 count, const Range *r) {
  Gp *f = gp(format, FORMAT); if (!f || count < 0 || count > 32 || (count && !r)) return BAD; if (count) memcpy(f->range, r, (size_t)count * sizeof *r); f->ranges = count; return OK;
}
typedef struct { CTLineRef line; CFIndex start, count; double x, y, width; } Row;
typedef struct { Row *row; int rows; CFIndex fitted; double height, ascent; CGRect box; } Layout;
static CTLineRef line_of(CFStringRef text, CFDictionaryRef look) { CFAttributedStringRef a = CFAttributedStringCreate(NULL, text, look); CTLineRef l = CTLineCreateWithAttributedString(a); CFRelease(a); return l; }
static void free_layout(Layout *l) { for (int i = 0; i < l->rows; i++) CFRelease(l->row[i].line); free(l->row); }
// rect: x, y, width, height. A width or height of 0 sets no limit there, and the text is placed around the point.
static u32 lay_out(Layout *l, const u16 *text, i32 n, const Gp *font, const Gp *format, const Gp *g, const float *rect) {
  static const Gp plain_format = {.type = FORMAT, .trimming = 1}; if (!format) format = &plain_format; memset(l, 0, sizeof *l);
  if (format->flags & 2) return NOT_YET; // shortcut: no text that runs from top to bottom
  if (n < 0) n = (i32)wlen(text); if (n > 1 << 20) return BAD;
  double size = size_in(font, g), x = rect[0], y = rect[1], w = rect[2] > 0 ? rect[2] : 0, h = rect[3] > 0 ? rect[3] : 0, margin = format->typographic ? 0 : size / 6;
  CTFontRef f = mac_font(font->face, size, font->style); l->height = line_height(f); l->ascent = CTFontGetAscent(f);
  const void *keys[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName}, *values[] = {f, kCFBooleanTrue};
  CFDictionaryRef look = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFStringRef all = CFStringCreateWithCharacters(NULL, text, n); CFAttributedStringRef styled = CFAttributedStringCreate(NULL, all, look); CTTypesetterRef set_ = CTTypesetterCreateWithAttributedString(styled); CTLineRef dots = line_of(CFSTR("…"), look);
  double room = w ? fmax(w - 2 * margin, 0) : 1e7, widest = 0; int wrap = w && !(format->flags & 0x1000), limit = 1 << 16;
  if (h) limit = format->flags & 0x2000 ? (int)floor(h / l->height + 0.01) : (int)ceil(h / l->height - 0.01); // 0x2000: whole lines only
  for (CFIndex at = 0; at < n && l->rows < limit;) {
    CFIndex count = CTTypesetterSuggestLineBreak(set_, at, wrap ? room : 1e7); if (count <= 0) count = n - at;
    CTLineRef row = CTTypesetterCreateLine(set_, CFRangeMake(at, count)); double width = CTLineGetTypographicBounds(row, NULL, NULL, NULL) - (format->flags & 0x800 ? 0 : CTLineGetTrailingWhitespaceWidth(row));
    int more = l->rows == limit - 1 && at + count < n; // there is text that does not fit
    if (format->trimming >= 3 && w && (more || width > room + 0.01)) { // end with "…"
      CTLineRef rest = CTTypesetterCreateLine(set_, CFRangeMake(at, more ? n - at : count)), cut = CTLineCreateTruncatedLine(rest, room, format->trimming == 5 ? kCTLineTruncationMiddle : kCTLineTruncationEnd, dots); CFRelease(rest);
      if (cut) { CFRelease(row); row = cut; width = CTLineGetTypographicBounds(row, NULL, NULL, NULL); }
    }
    l->row = need(realloc(l->row, (size_t)(l->rows + 1) * sizeof *l->row)); l->row[l->rows++] = (Row){row, at, count, 0, 0, width}; if (width > widest) widest = width; at += count; l->fitted = at;
  }
  double total = l->rows * l->height, top = y + (format->line_align == 1 ? (h - total) / 2 : format->line_align == 2 ? h - total : 0);
  for (int i = 0; i < l->rows; i++) { Row *r = &l->row[i]; r->y = top + i * l->height; r->x = x + (format->align == 1 ? (w - r->width) / 2 : format->align == 2 ? w - margin - r->width : margin); }
  double wide = l->rows ? widest + 2 * margin : 0; if (w && wide > w) wide = w; if (h && total > h) total = h;
  l->box = CGRectMake(x + (format->align == 1 ? (w - wide) / 2 : format->align == 2 ? w - wide : 0), top, wide, total);
  CFRelease(dots); CFRelease(set_); CFRelease(styled); CFRelease(all); CFRelease(look); CFRelease(f); return OK;
}
static u32 WIN GdipDrawString_(H graphics, const u16 *text, i32 n, H font, const float *rect, H format, H brush) {
  Gp *g = gp(graphics, GRAPHICS), *f = gp(font, FONT), *how = gp(format, FORMAT), *b = gp(brush, BRUSH); if (!g || !f || !b || !text || !rect || (format && !how)) return BAD;
  Layout l; u32 bad = lay_out(&l, text, n, f, how, g, rect); if (bad) return bad; Surface *s = open_canvas(g, 0);
  if (s) {
    CGContextRef c = s->cg; if (!(how && how->flags & 0x4000) && rect[2] > 0 && rect[3] > 0) CGContextClipToRect(c, CGRectMake(rect[0], rect[1], rect[2], rect[3]));
    CGContextSetShouldAntialias(c, g->hint != 1 && g->hint != 2); CGContextSetShouldSmoothFonts(c, 0); color_of(c, b->color, 0);
    for (int i = 0; i < l.rows; i++) {
      Row *r = &l.row[i]; CGContextSetTextMatrix(c, CGAffineTransformMake(1, 0, 0, -1, r->x, r->y + l.ascent)); CTLineDraw(r->line, c);
      if (f->style & 4) CGContextFillRect(c, CGRectMake(r->x, r->y + l.ascent + 1, r->width, 1)); if (f->style & 8) CGContextFillRect(c, CGRectMake(r->x, r->y + l.ascent * 2 / 3, r->width, 1));
    }
    close_canvas(g, s);
  }
  free_layout(&l); return OK;
}
static u32 WIN GdipMeasureString_(H graphics, const u16 *text, i32 n, H font, const float *rect, H format, float *box, i32 *chars, i32 *lines) {
  Gp *g = gp(graphics, GRAPHICS), *f = gp(font, FONT), *how = gp(format, FORMAT); if (!g || !f || !text || !rect || !box || (format && !how)) return BAD;
  Layout l; u32 bad = lay_out(&l, text, n, f, how, g, rect); if (bad) return bad;
  box[0] = (float)l.box.origin.x; box[1] = (float)l.box.origin.y; box[2] = (float)l.box.size.width; box[3] = (float)l.box.size.height; if (chars) *chars = (i32)l.fitted; if (lines) *lines = l.rows; free_layout(&l); return OK;
}
static u32 WIN GdipMeasureCharacterRanges_(H graphics, const u16 *text, i32 n, H font, const float *rect, H format, i32 count, const void *regions) {
  Gp *g = gp(graphics, GRAPHICS), *f = gp(font, FONT), *how = gp(format, FORMAT); if (!g || !f || !how || !text || !rect || !regions || count < how->ranges) return BAD;
  for (int k = 0; k < how->ranges; k++) if (!gp((H)geth(regions, k), REGION)) return BAD;
  Layout l; u32 bad = lay_out(&l, text, n, f, how, g, rect); if (bad) return bad;
  for (int k = 0; k < how->ranges; k++) {
    Gp *r = gp((H)geth(regions, k), REGION); CGPathRelease(r->path); r->path = CGPathCreateMutable(); r->infinite = 0;
    i64 a = how->range[k].first, b = a + how->range[k].length; if (b < a) { i64 t = a; a = b; b = t; }
    for (int i = 0; i < l.rows; i++) {
      Row *row = &l.row[i]; i64 from = a > row->start ? a : row->start, to = b < row->start + row->count ? b : row->start + row->count; if (to <= from) continue;
      double x1 = CTLineGetOffsetForStringIndex(row->line, from, NULL), x2 = CTLineGetOffsetForStringIndex(row->line, to, NULL);
      CGPathAddRect(r->path, NULL, CGRectMake(row->x + fmin(x1, x2), row->y, fabs(x2 - x1), l.height));
    }
  }
  free_layout(&l); return OK;
}

#define F(n) {#n, (void *)n##_, #n "_"}
const Export gdiplus_exports[] = {
  F(GdiplusStartup), F(GdiplusShutdown), F(GdiplusNotificationHook), F(GdiplusNotificationUnhook), F(GdipAlloc), F(GdipFree),
  F(GdipCreateFromHDC), F(GdipGetImageGraphicsContext), F(GdipDeleteGraphics), F(GdipGetDC), F(GdipReleaseDC), F(GdipSetCompositingMode), F(GdipSetCompositingQuality), F(GdipSetSmoothingMode),
  F(GdipSetInterpolationMode), F(GdipSetTextRenderingHint), F(GdipSetPageUnit), F(GdipSetWorldTransform), F(GdipResetWorldTransform), F(GdipRotateWorldTransform), F(GdipScaleWorldTransform), F(GdipTranslateWorldTransform), F(GdipGetClip),
  F(GdipCreateMatrix), F(GdipDeleteMatrix), F(GdipRotateMatrix), F(GdipScaleMatrix), F(GdipTranslateMatrix), F(GdipInvertMatrix), F(GdipTransformMatrixPoints),
  F(GdipCreateSolidFill), F(GdipSetSolidFillColor), F(GdipCreateHatchBrush), F(GdipCloneBrush), F(GdipDeleteBrush), F(GdipCreatePen1), F(GdipCreatePen2), F(GdipSetPenWidth), F(GdipDeletePen),
  F(GdipDrawLine), F(GdipDrawLineI), F(GdipDrawRectangleI), F(GdipDrawPath), F(GdipFillRectangleI), F(GdipFillEllipseI), F(GdipFillPath),
  F(GdipCreatePath), F(GdipDeletePath), F(GdipAddPathRectangleI), F(GdipWindingModeOutline), F(GdipCreateRegion), F(GdipDeleteRegion), F(GdipGetRegionBounds), F(GdipGetRegionHRgn),
  F(GdipCreateBitmapFromScan0), F(GdipCreateBitmapFromGraphics), F(GdipCreateBitmapFromHBITMAP), F(GdipCreateBitmapFromGdiDib), F(GdipCreateBitmapFromStream), F(GdipCreateHBITMAPFromBitmap), F(GdipCloneBitmapAreaI), F(GdipCloneImage), F(GdipDisposeImage),
  F(GdipBitmapLockBits), F(GdipBitmapUnlockBits), F(GdipBitmapSetResolution), F(GdipGetImageWidth), F(GdipGetImageHeight), F(GdipGetImageHorizontalResolution), F(GdipGetImagePixelFormat), F(GdipImageGetFrameCount), F(GdipImageSelectActiveFrame), F(GdipImageRotateFlip),
  F(GdipGetPropertyItemSize), F(GdipGetPropertyItem), F(GdipSetPropertyItem), F(GdipGetImageEncodersSize), F(GdipGetImageEncoders), F(GdipSaveImageToFile),
  F(GdipDrawImageI), F(GdipDrawImageRectRect), F(GdipDrawImageRectRectI), F(GdipCreateImageAttributes), F(GdipSetImageAttributesWrapMode), F(GdipDisposeImageAttributes),
  F(GdipCreateFontFamilyFromName), F(GdipGetGenericFontFamilySansSerif), F(GdipDeleteFontFamily), F(GdipGetFamily), F(GdipGetFamilyName), F(GdipCreateFont), F(GdipCreateFontFromDC), F(GdipCreateFontFromLogfontA), F(GdipGetLogFontW), F(GdipGetFontHeight), F(GdipDeleteFont),
  F(GdipCreateStringFormat), F(GdipStringFormatGetGenericDefault), F(GdipStringFormatGetGenericTypographic), F(GdipCloneStringFormat), F(GdipDeleteStringFormat),
  F(GdipSetStringFormatAlign), F(GdipSetStringFormatLineAlign), F(GdipSetStringFormatFlags), F(GdipGetStringFormatFlags), F(GdipSetStringFormatTrimming), F(GdipSetStringFormatMeasurableCharacterRanges),
  F(GdipDrawString), F(GdipMeasureString), F(GdipMeasureCharacterRanges),
  {NULL, NULL, NULL}};
