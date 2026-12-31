// The Mac side of windows: AppKit runs on the first thread, and shows the pixels that the other files draw. Programs run on other threads.
// For tests, WINRUN_ROBOT names a script. Then nothing shows on the screen, and the script presses the buttons.
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <AppKit/AppKit.h>
#import <PDFKit/PDFKit.h>
#import <QuartzCore/QuartzCore.h>
#include <fnmatch.h>
#include "ui.h"

int robot; static Box usable; static dispatch_semaphore_t begin_app, app_ready; static NSCursor *cursor; static Spot robot_mouse; static char *robot_clipboard;
__attribute__((constructor)) static void prepare(void) { robot = getenv("WINRUN_ROBOT") != NULL; begin_app = dispatch_semaphore_create(0); app_ready = dispatch_semaphore_create(0); }
// The script's first lines say what to answer. A program on a busy Mac can ask before they are read, so it waits for the first line that does something.
static int script_set_up;
static void answers_read(void) { for (int i = 0; i < 500 && !__atomic_load_n(&script_set_up, __ATOMIC_SEQ_CST); i++) usleep(10000); }
static void start_app(void) { static dispatch_once_t once; dispatch_once(&once, ^{ dispatch_semaphore_signal(begin_app); dispatch_semaphore_wait(app_ready, DISPATCH_TIME_FOREVER); }); }
#define ON_MAC(...) dispatch_async(dispatch_get_main_queue(), ^{ __VA_ARGS__ })
#define ASK_MAC(...) dispatch_sync(dispatch_get_main_queue(), ^{ __VA_ARGS__ })
// For Mac windows that wait for an answer: from the run loop and not from the queue, which would stand still until then, and all other windows with it.
static void wait_mac(void (^job)(void)) { dispatch_semaphore_t end = dispatch_semaphore_create(0); CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{ job(); dispatch_semaphore_signal(end); }); CFRunLoopWakeUp(CFRunLoopGetMain()); dispatch_semaphore_wait(end, DISPATCH_TIME_FOREVER); }
static double main_height(void) { return CGDisplayBounds(CGMainDisplayID()).size.height; } // the Mac counts from the bottom of the main screen
static NSString *text(const char *s) { return [NSString stringWithUTF8String:s ? s : ""] ?: @""; }

@interface Pane : NSView <NSTextInputClient>
@property u32 handle; @property int placing; @property (strong) NSWindow *window_; @property int flags;
@property (strong) NSString *marked, *typed; @property (strong) NSTextField *composing; @property BOOL reading, passed; // for input methods
@end
@interface Frame32 : NSWindow
@property BOOL asked; // the program said to minimize, so it is not asked again
@end
@implementation Frame32
- (BOOL)canBecomeKeyWindow { return !(((Pane *)self.contentView).flags & MAC_QUIET); }
- (BOOL)canBecomeMainWindow { return self.canBecomeKeyWindow; }
- (void)miniaturize:(id)s { if (self.asked) [super miniaturize:s]; else ui_minimize(((Pane *)self.contentView).handle); }
@end

static u32 windows_key(NSEvent *e) {
  static const u8 keys[128] = {[24] = 0xBB, [27] = 0xBD, [30] = 0xDD, [33] = 0xDB, [36] = 13, [39] = 0xDE, [41] = 0xBA, [42] = 0xDC, [43] = 0xBC, [44] = 0xBF, [47] = 0xBE, [48] = 9, [49] = 32, [50] = 0xC0, [51] = 8, [53] = 27, [65] = 0x6E, [67] = 0x6A, [69] = 0x6B, [75] = 0x6F, [76] = 13, [78] = 0x6D,
    [82] = 0x60, [83] = 0x61, [84] = 0x62, [85] = 0x63, [86] = 0x64, [87] = 0x65, [88] = 0x66, [89] = 0x67, [91] = 0x68, [92] = 0x69, [96] = 0x74, [97] = 0x75, [98] = 0x76, [99] = 0x72, [100] = 0x77, [101] = 0x78, [103] = 0x7A, [109] = 0x79, [111] = 0x7B, [115] = 36, [116] = 33, [117] = 46, [118] = 0x73, [119] = 35, [120] = 0x71, [121] = 34, [122] = 0x70, [123] = 37, [124] = 39, [125] = 40, [126] = 38};
  u32 k = e.keyCode < 128 ? keys[e.keyCode] : 0; if (k) return k; NSString *s = [e.charactersIgnoringModifiers uppercaseString]; unichar c = s.length ? [s characterAtIndex:0] : 0; return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : 0xE7;
}

@implementation Pane
- (BOOL)isFlipped { return YES; } - (BOOL)acceptsFirstResponder { return YES; } - (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; } - (BOOL)wantsUpdateLayer { return YES; }
- (void)mouse:(NSEvent *)e message:(u32)m wheel:(int)w { NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; ui_mouse(self.handle, m, (int)floor(p.x), (int)floor(p.y), w); }
- (void)mouseDown:(NSEvent *)e { [self mouse:e message:WM_LBUTTONDOWN wheel:0]; } - (void)mouseUp:(NSEvent *)e { [self mouse:e message:WM_LBUTTONUP wheel:0]; } - (void)mouseMoved:(NSEvent *)e { [self mouse:e message:WM_MOUSEMOVE wheel:0]; } - (void)mouseExited:(NSEvent *)e { ui_mouse_gone(); } - (void)mouseDragged:(NSEvent *)e { [self mouse:e message:WM_MOUSEMOVE wheel:0]; }
- (void)rightMouseDown:(NSEvent *)e { [self mouse:e message:0x204 wheel:0]; } - (void)rightMouseUp:(NSEvent *)e { [self mouse:e message:0x205 wheel:0]; } - (void)rightMouseDragged:(NSEvent *)e { [self mouse:e message:WM_MOUSEMOVE wheel:0]; }
- (void)scrollWheel:(NSEvent *)e { static double rest; rest += e.scrollingDeltaY * (e.hasPreciseScrollingDeltas ? 4 : 40); int d = (int)rest; if (abs(d) >= 40) { rest -= d; [self mouse:e message:WM_MOUSEWHEEL wheel:d]; } }
- (void)updateTrackingAreas { for (NSTrackingArea *a in self.trackingAreas.copy) [self removeTrackingArea:a]; [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingCursorUpdate | NSTrackingActiveAlways | NSTrackingInVisibleRect owner:self userInfo:nil]]; [super updateTrackingAreas]; }
- (void)cursorUpdate:(NSEvent *)e { [cursor ?: NSCursor.arrowCursor set]; }
- (void)keys:(NSEvent *)e { NSEventModifierFlags f = e.modifierFlags; struct { u32 key; NSEventModifierFlags mask; } m[] = {{16, NSEventModifierFlagShift}, {17, NSEventModifierFlagControl | NSEventModifierFlagCommand}, {18, NSEventModifierFlagOption}}; for (int i = 0; i < 3; i++) if (!!(f & m[i].mask) != ui_keys[m[i].key]) ui_key(self.handle, !!(f & m[i].mask), m[i].key, 0); } // Command works as Ctrl
- (void)flagsChanged:(NSEvent *)e { [self keys:e]; }
- (void)keyDown:(NSEvent *)e {
  [self keys:e]; u32 k = windows_key(e); NSString *s = e.characters; unichar c = s.length ? [s characterAtIndex:0] : 0; if (c >= 0xF700 && c < 0xF900) c = 0; if (k == 8) c = 8; if (k == 9) c = 9; if (k == 13) c = 13; if (k == 46) c = 0;
  if (e.modifierFlags & NSEventModifierFlagCommand) { if (k == 'Q' || k == 'W') { ui_close(self.handle); return; } c = k >= 'A' && k <= 'Z' ? (unichar)(k - 64) : 0; }
  else if (self.hasMarkedText || !(e.modifierFlags & (NSEventModifierFlagControl | NSEventModifierFlagOption))) { // past the input method, which may keep the key
    BOOL was = self.hasMarkedText; self.typed = nil; self.passed = NO; self.reading = YES; [self interpretKeyEvents:@[e]]; self.reading = NO;
    if (self.typed) { if (was || ![self.typed isEqualToString:s]) { [self give:self.typed]; if (!self.passed) return; } /* then the key itself, such as Enter */ } // made by the input method, or else an ordinary key
    else if (was || self.hasMarkedText) return;
  }
  ui_key(self.handle, 1, k, c);
}
- (BOOL)performKeyEquivalent:(NSEvent *)e { if (e.type == NSEventTypeKeyDown && e.modifierFlags & NSEventModifierFlagCommand && self.window.isKeyWindow) { [self keyDown:e]; [self keyUp:e]; return YES; } return NO; }
- (void)keyUp:(NSEvent *)e { [self keys:e]; ui_key(self.handle, 0, windows_key(e), 0); }
// Input methods, for Chinese, Japanese, Korean and keys that wait for the next one. The text in the making stands at the caret; the program gets the finished characters
- (void)give:(NSString *)s { for (NSUInteger i = 0; i < s.length; i++) ui_char(self.handle, [s characterAtIndex:i]); }
- (NSRect)caretRect { Box b; if (!ui_caret(self.handle, &b)) { int y = (int)self.bounds.size.height; b = (Box){4, y - 22, 5, y - 4}; } return NSMakeRect(b.l, b.t, b.r - b.l, b.b - b.t); }
- (void)compose {
  if (!self.marked.length) { [self.composing removeFromSuperview]; self.composing = nil; return; }
  if (!self.composing) { NSTextField *f = [NSTextField labelWithString:@""]; f.drawsBackground = YES; f.backgroundColor = NSColor.whiteColor; /* as the program's fields are, also when the Mac is dark */ self.composing = f; [self addSubview:f]; }
  self.composing.attributedStringValue = [[NSAttributedString alloc] initWithString:self.marked attributes:@{NSUnderlineStyleAttributeName: @(NSUnderlineStyleSingle), NSFontAttributeName: [NSFont systemFontOfSize:14], NSForegroundColorAttributeName: NSColor.blackColor}];
  [self.composing sizeToFit]; [self.composing setFrameOrigin:self.caretRect.origin];
}
static NSString *bare(id s) { return [s isKindOfClass:NSAttributedString.class] ? [s string] : s; }
- (void)setMarkedText:(id)s selectedRange:(NSRange)chosen replacementRange:(NSRange)old { self.marked = bare(s); [self compose]; }
- (void)insertText:(id)s replacementRange:(NSRange)old { self.marked = nil; [self compose]; if (!self.reading) [self give:bare(s)]; else self.typed = [self.typed ?: @"" stringByAppendingString:bare(s)]; }
- (void)unmarkText { NSString *m = self.marked; self.marked = nil; [self compose]; if (m.length) [self give:m]; }
- (BOOL)hasMarkedText { return self.marked.length > 0; }
- (NSRange)markedRange { return self.hasMarkedText ? NSMakeRange(0, self.marked.length) : NSMakeRange(NSNotFound, 0); }
- (NSRange)selectedRange { return NSMakeRange(self.marked.length, 0); }
- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText { return @[]; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)a { return nil; }
- (NSUInteger)characterIndexForPoint:(NSPoint)p { return NSNotFound; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a { return [self.window convertRectToScreen:[self convertRect:self.caretRect toView:nil]]; } // where its list of words may go
- (void)doCommandBySelector:(SEL)s { self.passed = YES; }
- (void)tell { if (self.placing || !self.window) return; NSRect r = [self.window contentRectForFrameRect:self.window.frame]; int top = (int)(main_height() - NSMaxY(r)); ui_moved(self.handle, (Box){(int)r.origin.x, top, (int)NSMaxX(r), top + (int)r.size.height}); }
- (void)windowDidMove:(NSNotification *)n { [self tell]; } - (void)windowDidResize:(NSNotification *)n { [self tell]; }
- (BOOL)windowShouldClose:(NSWindow *)w { ui_close(self.handle); return NO; }
- (void)windowDidDeminiaturize:(NSNotification *)n { ui_restored(self.handle); }
- (void)windowDidBecomeKey:(NSNotification *)n { static NSInteger seen = -1; NSInteger now = NSPasteboard.generalPasteboard.changeCount; if (now != seen) { seen = now; ui_clipboard(); } ui_active(self.handle, 1); }
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)i { return NSDragOperationCopy; } - (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)i { return NSDragOperationCopy; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)i {
  NSArray<NSURL *> *v = [i.draggingPasteboard readObjectsForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}]; if (!v.count) return NO; NSMutableData *all = [NSMutableData new]; for (NSURL *u in v) [all appendBytes:u.fileSystemRepresentation length:strlen(u.fileSystemRepresentation) + 1]; [all appendBytes:"" length:1]; NSPoint p = [self convertPoint:i.draggingLocation fromView:nil]; u32 h = self.handle;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{ ui_drop(h, (int)p.x, (int)p.y, all.bytes); }); return YES;
}
 - (void)windowDidResignKey:(NSNotification *)n { for (int i = 0; i < 256; i++) ui_keys[i] = 0; ui_active(self.handle, 0); }
@end

static NSRect mac_rect(Box c) { return NSMakeRect(c.l, main_height() - c.b, c.r - c.l, c.b - c.t); }
void *mac_window(u32 handle, const char *title, Box client, int flags) {
  if (robot) return (void *)1; start_app(); NSString *t = text(title); __block Pane *p = nil;
  ASK_MAC(static int first = 1; if (first) { first = 0; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular]; }
    p = [[Pane alloc] initWithFrame:NSMakeRect(0, 0, client.r - client.l, client.b - client.t)]; p.handle = handle; p.flags = flags; p.placing = 1; p.wantsLayer = YES; p.layer.contentsGravity = kCAGravityResize; p.layer.magnificationFilter = kCAFilterNearest; /* one Windows pixel is 2 by 2 on a Retina screen */
    NSWindowStyleMask m = !(flags & MAC_TITLE) ? NSWindowStyleMaskBorderless : NSWindowStyleMaskTitled | (flags & MAC_CLOSE ? NSWindowStyleMaskClosable : 0) | (flags & MAC_SIZE ? NSWindowStyleMaskResizable : 0) | (flags & MAC_MINI ? NSWindowStyleMaskMiniaturizable : 0);
    Frame32 *w = [[Frame32 alloc] initWithContentRect:mac_rect(client) styleMask:m backing:NSBackingStoreBuffered defer:NO]; w.releasedWhenClosed = NO; w.title = t; w.contentView = p; w.delegate = (id)p; w.hasShadow = YES; w.animationBehavior = NSWindowAnimationBehaviorNone; if (flags & (MAC_TOP | MAC_QUIET)) w.level = NSFloatingWindowLevel; if (flags & MAC_QUIET) w.level = NSPopUpMenuWindowLevel; [w makeFirstResponder:p]; [p registerForDraggedTypes:@[NSPasteboardTypeFileURL]]; p.window_ = w; p.placing = 0;);
  return (void *)CFBridgingRetain(p);
}
#define PANE Pane *p = (__bridge Pane *)w
void mac_mini(void *w, int on) { if (robot) return; PANE; ON_MAC(Frame32 *f = (Frame32 *)p.window_; if (on) { f.styleMask |= NSWindowStyleMaskMiniaturizable; f.asked = YES; [f miniaturize:nil]; f.asked = NO; } else [f deminiaturize:nil];); }
void mac_show(void *w, int on, int front) { if (robot) return; PANE; ON_MAC(if (!on) [p.window_ orderOut:nil]; else if (p.window_.miniaturized) {} else if (front) { if (p.flags & MAC_QUIET) { p.flags &= ~MAC_QUIET; p.window_.level = p.flags & MAC_TOP ? NSFloatingWindowLevel : NSNormalWindowLevel; } /* made active after all: from now on it takes the keyboard */ [NSApp activateIgnoringOtherApps:YES]; [p.window_ makeKeyAndOrderFront:nil]; } else [p.window_ orderFront:nil];); }
void mac_title(void *w, const char *t) { if (robot) return; PANE; NSString *s = text(t); ON_MAC(p.window_.title = s;); }
void mac_place(void *w, Box c) { if (robot) return; PANE; ON_MAC(p.placing = 1; [p.window_ setFrame:[p.window_ frameRectForContentRect:mac_rect(c)] display:YES]; p.placing = 0;); }
int mac_is_dark(void) { @autoreleasepool { return [[NSUserDefaults.standardUserDefaults stringForKey:@"AppleInterfaceStyle"] isEqual:@"Dark"]; } }
void mac_dark(void *w, int on) { if (robot) return; PANE; ON_MAC(p.window_.appearance = on ? [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua] : nil;); }
void mac_alpha(void *w, int a) { if (robot) return; PANE; ON_MAC(p.window_.alphaValue = a / 255.0;); }
void mac_close(void *w) { if (robot) return; Pane *p = CFBridgingRelease(w); ON_MAC(p.window_.delegate = nil; [p.window_ close]; p.window_ = nil;); }
void mac_closable(void *w, int on) { if (robot) return; PANE; ON_MAC([p.window_ standardWindowButton:NSWindowCloseButton].enabled = on;); }
static CGImageRef image_of(const u32 *px, int cx, int cy) {
  CFDataRef d = CFDataCreate(NULL, (const u8 *)px, (CFIndex)cx * cy * 4); CGDataProviderRef p = CGDataProviderCreateWithCFData(d); CGColorSpaceRef c = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGImageRef i = CGImageCreate((size_t)cx, (size_t)cy, 8, 32, (size_t)cx * 4, c, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, p, NULL, 0, kCGRenderingIntentDefault); CGColorSpaceRelease(c); CGDataProviderRelease(p); CFRelease(d); return i;
}
// A program's icons in the menu bar. Unlike window pictures these have see-through parts.
@interface TrayClick : NSObject @end
@implementation TrayClick
- (void)clicked:(NSStatusBarButton *)b { NSEvent *e = NSApp.currentEvent; ui_tray((int)b.tag, e.type == NSEventTypeRightMouseUp || e.modifierFlags & NSEventModifierFlagControl); }
@end
static NSStatusItem *items[16];
void mac_tray(int slot, const u32 *px, int w, int h, const char *tip, int remove) {
  static TrayClick *click; if (robot) return; start_app();
  CGImageRef picture_ = NULL;
  if (px) {
    CFDataRef d = CFDataCreate(NULL, (const u8 *)px, (CFIndex)w * h * 4); CGDataProviderRef p = CGDataProviderCreateWithCFData(d); CGColorSpaceRef c = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    picture_ = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)w * 4, c, kCGImageAlphaFirst | kCGBitmapByteOrder32Little, p, NULL, 0, kCGRenderingIntentDefault); CGColorSpaceRelease(c); CGDataProviderRelease(p); CFRelease(d);
  }
  id picture = CFBridgingRelease(picture_); NSString *t = tip ? text(tip) : nil;
  ON_MAC(
    if (remove) { if (items[slot]) [NSStatusBar.systemStatusBar removeStatusItem:items[slot]]; items[slot] = nil; return; }
    NSStatusItem *i = items[slot];
    if (!i) { i = items[slot] = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength]; if (!click) click = [TrayClick new]; i.button.target = click; i.button.action = @selector(clicked:); i.button.tag = slot; [i.button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp]; }
    if (picture) i.button.image = [[NSImage alloc] initWithCGImage:(__bridge CGImageRef)picture size:NSMakeSize(18, 18)];
    i.button.toolTip = t;
  );
}
int mac_tray_place(int slot, Box *out) { // where the icon is, counted from the top as Windows does
  if (robot) { *out = (Box){1400 - 24 * slot, 0, 1422 - 24 * slot, 22}; return 1; }
  start_app(); __block NSRect f = NSZeroRect; ASK_MAC(f = items[slot].button.window.frame;);
  if (!f.size.width) return 0; *out = (Box){(int)f.origin.x, (int)(main_height() - NSMaxY(f)), (int)NSMaxX(f), (int)(main_height() - f.origin.y)}; return 1;
}
void mac_picture(void *w, const u32 *px, int cx, int cy) { if (robot) return; PANE; id i = CFBridgingRelease(image_of(px, cx, cy)); ON_MAC([CATransaction begin]; [CATransaction setDisableActions:YES]; p.layer.contents = i; [CATransaction commit];); }

Box mac_screen(int use) {
  if (robot) return use ? (Box){0, 0, 1440, 860} : (Box){0, 0, 1440, 900}; CGRect r = CGDisplayBounds(CGMainDisplayID()); if (!use) return (Box){0, 0, (int)r.size.width, (int)r.size.height}; start_app(); return usable;
}
Spot mac_mouse(void) { if (robot) return robot_mouse; CGEventRef e = CGEventCreate(NULL); CGPoint p = e ? CGEventGetLocation(e) : CGPointZero; if (e) CFRelease(e); return (Spot){(int)p.x, (int)p.y}; }
void mac_cursor(int kind) { if (robot) return; ON_MAC(cursor = kind == 32513 ? NSCursor.IBeamCursor : kind == 32649 ? NSCursor.pointingHandCursor : kind == 32644 ? NSCursor.resizeLeftRightCursor : kind == 32645 ? NSCursor.resizeUpDownCursor : kind == 32515 ? NSCursor.crosshairCursor : kind == 32648 ? NSCursor.operationNotAllowedCursor : NSCursor.arrowCursor; [cursor set];); }
// One of the Mac's own symbols as a small picture, premultiplied, rows from the top. 0: the Mac has no such symbol
int mac_symbol(const char *name, int size, u32 *px) {
  @autoreleasepool {
    NSImage *i = [NSImage imageWithSystemSymbolName:@(name) accessibilityDescription:nil]; if (!i) return 0;
    i = [i imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightBold]];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef g = CGBitmapContextCreate(px, (size_t)size, (size_t)size, 8, (size_t)size * 4, space, (uint32_t)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little); CGColorSpaceRelease(space); if (!g) return 0;
    NSSize s = i.size; double k = fmin(size / s.width, size / s.height); NSRect r = NSMakeRect((size - s.width * k) / 2, (size - s.height * k) / 2, s.width * k, s.height * k);
    [NSGraphicsContext saveGraphicsState]; NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:g flipped:NO];
    [i drawInRect:r]; [[NSColor colorWithSRGBRed:0.2 green:0.3 blue:0.45 alpha:1] set]; NSRectFillUsingOperation(NSMakeRect(0, 0, size, size), NSCompositingOperationSourceAtop);
    [NSGraphicsContext restoreGraphicsState]; CGContextRelease(g);
  }
  return 1;
}
void mac_file_icon(const char *ext, int size, u32 *px) { // the Mac's own icon of a kind of file, premultiplied, rows from the top. ext: NULL for a folder
  @autoreleasepool {
    NSString *end = ext ? @(ext) : nil; // nil too when the ending was cut inside a letter
    UTType *kind = !ext ? UTTypeFolder : (end.length ? [UTType typeWithFilenameExtension:end] : nil) ?: UTTypeData;
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef g = CGBitmapContextCreate(px, (size_t)size, (size_t)size, 8, (size_t)size * 4, space, (uint32_t)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little); CGColorSpaceRelease(space); if (!g) return;
    [NSGraphicsContext saveGraphicsState]; NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:g flipped:NO];
    [[NSWorkspace.sharedWorkspace iconForContentType:kind] drawInRect:NSMakeRect(0, 0, size, size)];
    [NSGraphicsContext restoreGraphicsState]; CGContextRelease(g);
  }
}
void mac_beep(void) { if (!robot) ON_MAC(NSBeep();); }
static int robot_copies; static char *robot_picture; // where the robot writes what a picture on the clipboard looks like
int mac_clip_count(void) { if (robot) return robot_copies; start_app(); __block int n = 0; ASK_MAC(n = (int)NSPasteboard.generalPasteboard.changeCount;); return n; }
char *mac_clipboard(void) { if (robot) return robot_clipboard ? strdup(robot_clipboard) : NULL; start_app(); __block char *r = NULL; ASK_MAC(NSString *s = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString]; if (s) r = strdup(s.UTF8String);); return r; }
void mac_set_clipboard(const char *t) { if (robot) { free(robot_clipboard); robot_clipboard = strdup(t); robot_copies++; return; } start_app(); NSString *s = text(t); ASK_MAC([NSPasteboard.generalPasteboard clearContents]; if (s.length) [NSPasteboard.generalPasteboard setString:s forType:NSPasteboardTypeString];); }
void mac_add_text(const char *t) { if (robot) { mac_set_clipboard(t); return; } start_app(); NSString *s = text(t); ASK_MAC([NSPasteboard.generalPasteboard setString:s forType:NSPasteboardTypeString];); } // beside what is there
void mac_add_picture(const u32 *px, int cx, int cy) { // px: the first row at the top. Other programs get it as PNG and TIFF
  CGImageRef i = image_of(px, cx, cy); NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithCGImage:i]; CGImageRelease(i); NSData *png = [r representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
  if (robot) { // the size and the first pixels, read back from what would have gone out
    answers_read(); if (!robot_picture) return; NSBitmapImageRep *back = [[NSBitmapImageRep alloc] initWithData:png]; NSMutableString *out = [NSMutableString stringWithFormat:@"%ldx%ld", (long)back.pixelsWide, (long)back.pixelsHigh];
    for (NSInteger k = 0; k < back.pixelsWide * back.pixelsHigh && k < 16; k++) { NSUInteger v[5] = {0}; [back getPixel:v atX:k % back.pixelsWide y:k / back.pixelsWide]; [out appendFormat:@" %02lx%02lx%02lx", (long)v[0], (long)v[1], (long)v[2]]; }
    [out writeToFile:text(robot_picture) atomically:NO encoding:NSASCIIStringEncoding error:nil]; return;
  }
  NSData *tiff = r.TIFFRepresentation; ASK_MAC(NSPasteboard *b = NSPasteboard.generalPasteboard; [b setData:png forType:NSPasteboardTypePNG]; [b setData:tiff forType:NSPasteboardTypeTIFF];);
}

@interface Choice : NSObject
@property u32 picked, handle; // handle: the window of a menu bar, 0 for one that pops up
@end
@implementation Choice
- (void)pick:(NSMenuItem *)i { if (self.handle) ui_command(self.handle, (u32)i.tag); else self.picked = (u32)i.tag; }
@end
static NSString *menu_text(const char *t) { return [[[[text(t) stringByReplacingOccurrencesOfString:@"&&" withString:@"\x01"] stringByReplacingOccurrencesOfString:@"&" withString:@""] stringByReplacingOccurrencesOfString:@"\x01" withString:@"&"] stringByReplacingOccurrencesOfString:@"\t" withString:@"    "]; }
static void fill_menu(NSMenu *m, const MenuLine *v, int n, int *i, Choice *c) { // the lines that lie deeper than the one before *i
  m.autoenablesItems = NO; int deep = *i < n ? v[*i].deep : 0; while (*i < n && v[*i].deep == deep) {
    const MenuLine *k = &v[(*i)++]; if (k->flags & 0x800) { [m addItem:NSMenuItem.separatorItem]; continue; } NSMenuItem *o = [m addItemWithTitle:menu_text(k->text) action:@selector(pick:) keyEquivalent:@""]; o.target = c; o.tag = k->id; o.enabled = !(k->flags & 3); o.state = k->flags & 8 ? NSControlStateValueOn : NSControlStateValueOff;
    if (k->flags & 0x10) { o.submenu = [[NSMenu alloc] initWithTitle:o.title]; if (*i < n && v[*i].deep > deep) fill_menu(o.submenu, v, n, i, c); } }
}
static void free_lines(MenuLine *v, int n) { for (int i = 0; i < n; i++) free(v[i].text); free(v); }
static MenuLine *bar_lines; static int bar_count; static u32 bar_window; // for the robot
void mac_menu_bar(u32 handle, MenuLine *v, int n) { // at the top of the screen, behind the Mac's own menu
  if (robot) { LOCK(); free_lines(bar_lines, bar_count); bar_lines = v; bar_count = n; bar_window = handle; UNLOCK(); return; } start_app();
  CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopDefaultMode, ^{ // not while a menu is open
    static Choice *c; c = [Choice new]; c.handle = handle; NSMenu *all = [NSMenu new]; int i = 0; fill_menu(all, v, n, &i, c); free_lines(v, n); NSMenu *bar = NSApp.mainMenu; while (bar.numberOfItems > 1) [bar removeItemAtIndex:1];
    while (all.numberOfItems) { NSMenuItem *o = [all itemAtIndex:0]; [all removeItemAtIndex:0]; if (o.separatorItem) continue; if (!o.submenu) { NSMenuItem *top = [NSMenuItem new]; top.submenu = [[NSMenu alloc] initWithTitle:o.title]; top.title = o.title; top.submenu.autoenablesItems = NO; [top.submenu addItem:o]; o = top; } [bar addItem:o]; } });
  CFRunLoopWakeUp(CFRunLoopGetMain());
}
int mac_menu(MenuLine *v, int n) {
  if (robot) { free_lines(v, n); return 0; } start_app(); __block u32 r = 0;
  ASK_MAC(NSMenu *m = [NSMenu new]; Choice *c = [Choice new]; int i = 0; fill_menu(m, v, n, &i, c); free_lines(v, n);
    [m popUpMenuPositioningItem:nil atLocation:NSEvent.mouseLocation inView:nil]; r = c.picked;);
  return (int)r;
}
// The kinds of files that a program asks for: names and patterns, one after the other. A person picks one under the list of files.
static NSArray<NSArray<NSString *> *> *kinds_of(const char *v) { NSMutableArray *r = [NSMutableArray new]; while (v && *v) { const char *p = v + strlen(v) + 1; if (!*p) break; [r addObject:@[text(v), [text(p) stringByReplacingOccurrencesOfString:@" " withString:@""]]]; v = p + strlen(p) + 1; } return r; }
@interface Kinds : NSObject <NSOpenSavePanelDelegate>
@property (strong) NSArray<NSArray<NSString *> *> *all; @property (strong) NSPopUpButton *list; @property (weak) NSSavePanel *panel; @property int saves;
@end
@implementation Kinds
- (NSArray<NSString *> *)patterns { NSInteger i = self.list.indexOfSelectedItem; return i < 0 ? @[@"*"] : [self.all[(NSUInteger)i][1] componentsSeparatedByString:@";"]; }
- (BOOL)fits:(NSString *)name { for (NSString *p in self.patterns) if ([p isEqual:@"*.*"] || [p isEqual:@"*"] || !fnmatch(p.UTF8String, name.UTF8String, FNM_CASEFOLD)) return YES; return NO; }
- (BOOL)panel:(id)s shouldEnableURL:(NSURL *)u { NSNumber *dir = nil; [u getResourceValue:&dir forKey:NSURLIsDirectoryKey error:nil]; return self.saves || dir.boolValue || [self fits:u.lastPathComponent]; }
- (void)picked:(id)s { // a name that a file will get follows the kind
  NSString *p = self.patterns.firstObject, *e = p.pathExtension, *n = self.panel.nameFieldStringValue; if (!self.saves) { [self.panel validateVisibleColumns]; return; } if (![p hasPrefix:@"*."] || !e.length || [e rangeOfString:@"*"].length || !n.length || [self fits:n]) return; self.panel.nameFieldStringValue = [(n.pathExtension.length ? n.stringByDeletingPathExtension : n) stringByAppendingPathExtension:e];
}
@end
// The controls that a program added, below the choice of kinds. views: what to read the values from afterwards
static NSView *extra_row(Control *c, NSMutableArray *views) {
  int rows = c->kind == X_RADIO && c->items ? c->items : 1; NSView *r = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 420, 30 * rows)]; NSView *v = nil; BOOL usable = c->state & 1;
  if (c->kind == X_CHECK) { NSButton *b = [NSButton checkboxWithTitle:menu_text(c->label ? c->label : "") target:nil action:NULL]; b.state = c->value ? NSControlStateValueOn : NSControlStateValueOff; v = b; }
  else {
    if (c->label && c->kind != X_TEXT) { NSTextField *l = [NSTextField labelWithString:menu_text(c->label)]; l.frame = NSMakeRect(10, 30 * rows - 25, 120, 18); l.alignment = NSTextAlignmentRight; [r addSubview:l]; }
    if (c->kind == X_LIST) { NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO]; for (int i = 0; i < c->items; i++) { NSMenuItem *o = [[NSMenuItem alloc] initWithTitle:menu_text(c->name[i]) action:NULL keyEquivalent:@""]; o.tag = c->item[i]; [p.menu addItem:o]; } [p selectItemWithTag:c->value]; p.enabled = usable; v = p; }
    else if (c->kind == X_EDIT) { NSTextField *f = [NSTextField textFieldWithString:text(c->text ? c->text : "")]; f.editable = usable; v = f; }
    else if (c->kind == X_RADIO) { NSView *all = [[NSView alloc] initWithFrame:NSMakeRect(135, 0, 265, 30 * rows)]; for (int i = 0; i < c->items; i++) { NSButton *b = [NSButton radioButtonWithTitle:menu_text(c->name[i]) target:r action:@selector(self)]; b.tag = c->item[i]; b.frame = NSMakeRect(0, 30 * (rows - 1 - i) + 5, 265, 20); b.state = c->item[i] == c->value; b.enabled = usable; [all addSubview:b]; } [r addSubview:all]; [views addObject:all]; return r; }
    else v = [NSTextField labelWithString:menu_text(c->label ? c->label : "")];
  }
  v.frame = NSMakeRect(135, 2, 265, 25); if ([v isKindOfClass:NSControl.class]) ((NSControl *)v).enabled = usable; [r addSubview:v]; [views addObject:v]; return r;
}
static void extra_read(Control *c, NSView *v) {
  if (c->kind == X_CHECK) c->value = ((NSButton *)v).state == NSControlStateValueOn;
  else if (c->kind == X_LIST && ((NSPopUpButton *)v).selectedItem) c->value = (u32)((NSPopUpButton *)v).selectedItem.tag;
  else if (c->kind == X_RADIO) { for (NSButton *b in v.subviews) if (b.state == NSControlStateValueOn) c->value = (u32)b.tag; }
  else if (c->kind == X_EDIT) { free(c->text); c->text = need(strdup(((NSTextField *)v).stringValue.UTF8String)); }
}
static char *robot_file; static u32 robot_kind; static struct { u32 id; char *value; } robot_set[16]; static int robot_sets; // what the robot answers next
static char *choose(int what, const char *title, const char *start, const char *kinds, u32 *kind, Control *extra, int extras) {
  __block char *r = NULL; __block u32 k = kind ? *kind : 0; if (robot) { NSArray *all = kinds_of(kinds); answers_read(); LOCK(); r = robot_file; robot_file = NULL; if (robot_kind) k = robot_kind; robot_kind = 0; for (int i = 0; r && i < extras; i++) { Control *c = &extra[i]; for (int j = 0; j < robot_sets; j++) if (robot_set[j].id == c->id) { if (c->kind == X_EDIT) { free(c->text); c->text = need(strdup(robot_set[j].value)); } else c->value = (u32)atoi(robot_set[j].value); } } if (r) robot_sets = 0; UNLOCK();
    for (int i = 0; i < extras; i++) fprintf(stderr, "robot: control %u kind %d \"%s\" value %u items %d state %u\n", extra[i].id, extra[i].kind, extra[i].label ? extra[i].label : "", extra[i].value, extra[i].items, extra[i].state); if (all.count) fprintf(stderr, "robot: %d kinds of files, now %u: %s\n", (int)all.count, k, k && k <= all.count ? [all[k - 1][1] UTF8String] : "?"); if (r && kind) *kind = k; return r; } start_app();
  wait_mac(^{ [NSApp activateIgnoringOtherApps:YES]; NSSavePanel *p = what == 1 ? [NSSavePanel savePanel] : [NSOpenPanel openPanel]; p.message = text(title); p.showsHiddenFiles = NO; if (what == 2) { ((NSOpenPanel *)p).canChooseDirectories = YES; ((NSOpenPanel *)p).canChooseFiles = NO; p.canCreateDirectories = YES; } if (what == 3) ((NSOpenPanel *)p).allowsMultipleSelection = YES;
    if (start) { NSString *s = text(start); BOOL dir = NO; if ([NSFileManager.defaultManager fileExistsAtPath:s isDirectory:&dir] && dir) p.directoryURL = [NSURL fileURLWithPath:s]; else { p.directoryURL = [NSURL fileURLWithPath:s.stringByDeletingLastPathComponent]; if (what == 1) p.nameFieldStringValue = s.lastPathComponent; } }
    Kinds *own = [Kinds new]; own.all = kinds_of(kinds); own.panel = p; own.saves = what == 1; NSMutableArray *rows = [NSMutableArray new], *views = [NSMutableArray new]; CGFloat high = 0;
    if (own.all.count && what != 2) {
      NSPopUpButton *l = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(20, 8, 380, 26) pullsDown:NO]; for (NSArray<NSString *> *a in own.all) [l.menu addItem:[[NSMenuItem alloc] initWithTitle:a[0] action:NULL keyEquivalent:@""]]; [l selectItemAtIndex:k && k <= own.all.count ? (NSInteger)k - 1 : 0]; l.target = own; l.action = @selector(picked:); own.list = l;
      NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 420, 34)]; [box addSubview:l]; [rows addObject:box]; p.delegate = own; }
    for (int i = 0; i < extras; i++) if (extra[i].kind && extra[i].state & 2) [rows addObject:extra_row(&extra[i], views)]; else [views addObject:NSNull.null];
    for (NSView *row in rows) high += row.frame.size.height;
    if (rows.count) { NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 420, high + 8)]; CGFloat y = high + 4; for (NSView *row in rows) { y -= row.frame.size.height; [row setFrameOrigin:NSMakePoint(0, y)]; [box addSubview:row]; } p.accessoryView = box; if (what != 1) ((NSOpenPanel *)p).accessoryViewDisclosed = YES; }
    if ([p runModal] == NSModalResponseOK) { NSMutableData *all = [NSMutableData new]; for (NSURL *u in what == 3 ? ((NSOpenPanel *)p).URLs : @[p.URL]) [all appendBytes:u.fileSystemRepresentation length:strlen(u.fileSystemRepresentation) + 1]; [all appendBytes:"" length:1]; r = need(malloc(all.length)); memcpy(r, all.bytes, all.length); if (own.list) k = (u32)own.list.indexOfSelectedItem + 1; for (int i = 0; i < extras; i++) if (extra[i].kind && extra[i].state & 2) extra_read(&extra[i], views[(NSUInteger)i]); } p.delegate = nil; });
  if (r && kind) *kind = k; return r;
}
char *mac_choose(int what, const char *title, const char *start, const char *ext, const char *kinds, u32 *kind, Control *extra, int extras) { // what: 0 a file to open, 1 a file to save, 2 a folder, 3 several files. Gives the paths one after the other, then an empty one. The caller frees them. ext: what a file to save gets when it has none
  char *r = choose(what, title, start, kinds, kind, extra, extras); if (ext && *ext == '.') ext++;
  while (r && what == 1 && ext && *ext) {
    char *cut = strrchr(r, '/'), *full; if (strchr(cut ? cut : r, '.')) break; int n = asprintf(&full, "%s.%s%c", r, ext, 0); need(n < 0 ? NULL : full); free(r); r = full; if (access(full, F_OK)) break;
    r = choose(what, title, full, kinds, kind, extra, extras); free(full); // the Mac asked about the name without its ending. Now it can ask whether to replace this file
  }
  return r;
}

// ---------- colors and printing ----------
@interface Answer : NSObject
@end
@implementation Answer
- (void)yes:(id)s { [NSApp stopModalWithCode:1]; } - (void)no:(id)s { [NSApp stopModalWithCode:0]; }
@end
static int robot_color = -1, robot_answer;
int mac_ask(const char *body, const char *title, char *const *buttons, int n) { // a question with any number of buttons. Gives which was pressed, the first is the one for Enter
  if (robot) { fprintf(stderr, "robot: message \"%s\" (%s) %d buttons\n", body, title, n); answers_read(); LOCK(); int r = robot_answer; robot_answer = 0; UNLOCK(); return r; }
  start_app(); __block NSModalResponse r = 0;
  wait_mac(^{ [NSApp activateIgnoringOtherApps:YES]; NSAlert *a = [NSAlert new]; a.messageText = text(title); a.informativeText = text(body); for (int i = 0; i < n; i++) [a addButtonWithTitle:menu_text(buttons[i])]; r = [a runModal]; });
  return (int)(r - NSAlertFirstButtonReturn);
}
int mac_color(u32 *color) { // 0xBBGGRR. 0: the person changed their mind
  if (robot) { fprintf(stderr, "robot: color %06x\n", *color); answers_read(); if (robot_color < 0) return 0; *color = (u32)robot_color; robot_color = -1; return 1; } start_app(); __block u32 c = *color; __block NSModalResponse r = 0;
  wait_mac(^{ [NSApp activateIgnoringOtherApps:YES]; NSColorPanel *p = NSColorPanel.sharedColorPanel; Answer *a = [Answer new]; p.showsAlpha = NO; p.color = [NSColor colorWithSRGBRed:(c & 255) / 255.0 green:(c >> 8 & 255) / 255.0 blue:(c >> 16 & 255) / 255.0 alpha:1];
    NSButton *ok = [NSButton buttonWithTitle:@"OK" target:a action:@selector(yes:)], *no = [NSButton buttonWithTitle:@"Cancel" target:a action:@selector(no:)]; ok.keyEquivalent = @"\r"; no.keyEquivalent = @"\e"; no.frame = NSMakeRect(8, 6, 90, 30); ok.frame = NSMakeRect(104, 6, 90, 30); NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 204, 42)]; [box addSubview:no]; [box addSubview:ok]; p.accessoryView = box;
    id seen = [NSNotificationCenter.defaultCenter addObserverForName:NSWindowWillCloseNotification object:p queue:nil usingBlock:^(NSNotification *n) { [NSApp stopModalWithCode:0]; }]; r = [NSApp runModalForWindow:p]; [NSNotificationCenter.defaultCenter removeObserver:seen]; [p orderOut:nil]; p.accessoryView = nil;
    NSColor *got = [p.color colorUsingColorSpace:NSColorSpace.sRGBColorSpace]; if (got && r == 1) c = (u32)lround(got.redComponent * 255) | (u32)lround(got.greenComponent * 255) << 8 | (u32)lround(got.blueComponent * 255) << 16; });
  if (r != 1) return 0; *color = c; return 1;
}
void mac_paper(int *w, int *h) { if (robot) { *w = 595; *h = 842; return; } start_app(); __block NSSize s; ASK_MAC(s = NSPrintInfo.sharedPrintInfo.paperSize;); *w = (int)s.width; *h = (int)s.height; } // in points
void mac_print(const void *pdf, size_t n, const char *title) { // shows the Mac's print window with the pages in it. The robot only writes a file, or nothing
  NSData *d = [NSData dataWithBytes:pdf length:n]; if (robot) { answers_read(); LOCK(); char *to = robot_file; robot_file = NULL; UNLOCK(); fprintf(stderr, "robot: print \"%s\", %d pages\n", title ? title : "", (int)[[PDFDocument alloc] initWithData:d].pageCount); if (to) [d writeToFile:text(to) atomically:NO]; free(to); return; } start_app(); NSString *name = text(title);
  wait_mac(^{ PDFDocument *doc = [[PDFDocument alloc] initWithData:d]; if (!doc) return; [NSApp activateIgnoringOtherApps:YES]; NSPrintInfo *i = [NSPrintInfo.sharedPrintInfo copy]; i.leftMargin = i.rightMargin = i.topMargin = i.bottomMargin = 0; NSPrintOperation *o = [doc printOperationForPrintInfo:i scalingMode:kPDFPrintPageScaleNone autoRotate:YES]; if (name.length) o.jobTitle = name; o.showsPrintPanel = YES; o.showsProgressPanel = YES; o.printPanel.options |= NSPrintPanelShowsPreview | NSPrintPanelShowsPaperSize; [o runOperation]; });
}

// ---------- the robot ----------
static char *plain(Window *w) { char *t = w->text ? dup8(w->text) : strdup(""), *o = t; for (char *c = t; *c; c++) if (*c != '&') *o++ = *c; *o = 0; return t; }
static Window *search(Window *in, const char *t, int whole, int press) { for (Window *k = in->child; k; k = k->next) { if (!(k->style & VISIBLE)) continue; char *s = plain(k); int hit = (whole ? !strcmp(s, t) : strstr(s, t) != NULL) && !(press && (k->style & DISABLED || !k->parent)); free(s); Window *r = hit ? k : search(k, t, whole, press); if (r) return r; } return NULL; }
static Window *seen(const char *t, int press) { Window *w = search(desktop, t, 1, press); return w ? w : search(desktop, t, 0, press); }
static void dump(Window *in, int deep) { for (Window *k = in->child; k; k = k->next) { if (!(k->style & VISIBLE)) continue; char *s = plain(k), *c = dup8(k->cls->name); Box b = screen_box(k); fprintf(stderr, "robot: %*s%s \"%.80s\" id %llu at %d,%d size %d,%d%s\n", deep * 2, "", c, s, k->id, b.l, b.t, b.r - b.l, b.b - b.t, k->style & DISABLED ? " disabled" : ""); free(s); free(c); dump(k, deep + 1); } }
static Window *top_window(void) { for (Window *k = desktop->child; k; k = k->next) if (k->style & VISIBLE && k->s && !(k->ex & 0x20)) return k; return NULL; }
static void robot_run(const char *path) { // lines: wait TEXT, click TEXT, key NUMBER, type TEXT, shot FILE, dump, close, sleep MILLISECONDS, menu TEXT, command NUMBER (of a line in the menu bar), move X,Y, press X,Y, size WIDTH,HEIGHT, down NUMBER, up NUMBER, file PATH (what to choose in the next window for files, or where the next print goes), kind NUMBER (of files, there), color NUMBER (the next one, 0xBBGGRR), drop PATH (a file onto the place of the mouse), right X,Y, drag X,Y (from the last place), end. After the last line the program goes on alone
  FILE *f = fopen(path, "r"); char line[1000]; if (!f) die("cannot open the robot's script");
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\n")] = 0; char *arg = strchr(line, ' '); if (arg) *arg++ = 0; else arg = line + strlen(line); if (!*line) continue;
    if (strcmp(line, "picture") && strcmp(line, "answer") && strcmp(line, "color") && strcmp(line, "file") && strcmp(line, "kind") && strcmp(line, "control")) __atomic_store_n(&script_set_up, 1, __ATOMIC_SEQ_CST);
    if (!strcmp(line, "wait") || !strcmp(line, "click")) {
      int press = *line == 'c'; Window *w = NULL; for (int i = 0; i < 1000 && !w; i++) { LOCK(); w = seen(arg, press); if (w && press) { Box b = screen_box(w); Window *t = top_of(w); Spot s = on_screen(t); int x = (b.l + b.r) / 2 - s.x, y = (b.t + b.b) / 2 - s.y; if ((w->style & 15) != 0 && w->r.r - w->r.l > 40) x = b.l + 6 - s.x; robot_mouse = (Spot){x + s.x, y + s.y}; ui_mouse(t->handle, WM_MOUSEMOVE, x, y, 0); ui_mouse(t->handle, WM_LBUTTONDOWN, x, y, 0); ui_mouse(t->handle, WM_LBUTTONUP, x, y, 0); } UNLOCK(); if (!w) usleep(20000); }
      if (!w) { LOCK(); fprintf(stderr, "robot: \"%s\" did not appear\n", arg); dump(desktop, 0); UNLOCK(); finish(99); } fprintf(stderr, "robot: %s %s\n", line, arg); usleep(press ? 100000 : 30000);
    } else if (!strcmp(line, "sleep")) usleep((u32)atoi(arg) * 1000);
    else if (!strcmp(line, "tray")) { int done_ = 0; for (int i = 0; i < 1000 && !done_; i++) { usleep(10000); done_ = ui_tray(-1, !strcmp(arg, "right")); } if (!done_) { fprintf(stderr, "robot: no icon in the menu bar\n"); finish(99); } } // a click on the program's icon there
    else if (!strcmp(line, "end")) finish(98);
    else if (!strcmp(line, "move") || !strcmp(line, "press") || !strcmp(line, "size")) { // in the client area of the first window
      int x = 0, y = 0; sscanf(arg, "%d,%d", &x, &y); LOCK(); Window *w = top_window(); if (w) { Spot s = on_screen(w); if (*line == 's') ui_moved(w->handle, (Box){s.x, s.y, s.x + x, s.y + y}); else { robot_mouse = (Spot){x + s.x, y + s.y}; ui_mouse(w->handle, WM_MOUSEMOVE, x, y, 0); if (*line == 'p') { ui_mouse(w->handle, WM_LBUTTONDOWN, x, y, 0); ui_mouse(w->handle, WM_LBUTTONUP, x, y, 0); } } } UNLOCK(); usleep(100000); }
    else if (!strcmp(line, "right") || !strcmp(line, "drag") || !strcmp(line, "twice")) { // the right button, the left one held on the way, or a double click
      int x = 0, y = 0; sscanf(arg, "%d,%d", &x, &y); LOCK(); Window *w = top_window(); u32 h = w ? w->handle : 0; Spot s = w ? on_screen(w) : (Spot){0, 0}; int ox = robot_mouse.x - s.x, oy = robot_mouse.y - s.y; UNLOCK(); if (!h) continue; int drag = *line == 'd', right = *line == 'r';
      if (drag) ui_mouse(h, WM_LBUTTONDOWN, ox, oy, 0); for (int i = 1; i <= 8; i++) { int nx = drag ? ox + (x - ox) * i / 8 : x, ny = drag ? oy + (y - oy) * i / 8 : y; robot_mouse = (Spot){nx + s.x, ny + s.y}; ui_mouse(h, WM_MOUSEMOVE, nx, ny, 0); if (!drag) break; usleep(30000); }
      if (drag) ui_mouse(h, WM_LBUTTONUP, x, y, 0); else for (int i = 0; i < (right ? 1 : 2); i++) { ui_mouse(h, right ? 0x204 : WM_LBUTTONDOWN, x, y, 0); ui_mouse(h, right ? 0x205 : WM_LBUTTONUP, x, y, 0); } usleep(100000); }
    else if (!strcmp(line, "kind")) robot_kind = (u32)atoi(arg); else if (!strcmp(line, "color")) robot_color = (int)strtol(arg, NULL, 0); else if (!strcmp(line, "compose") || !strcmp(line, "commit")) { // what an input method does, to the view it would do it to
      static Pane *view; LOCK(); Window *w = top_window(); u32 h = w ? w->handle : 0; UNLOCK(); if (!view) view = [[Pane alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)]; view.handle = h; NSString *t = text(arg);
      if (line[2] == 'm' && line[3] == 'p') [view setMarkedText:t selectedRange:NSMakeRange(t.length, 0) replacementRange:NSMakeRange(NSNotFound, 0)]; else [view insertText:t replacementRange:NSMakeRange(NSNotFound, 0)]; usleep(60000); }
    else if (!strcmp(line, "control")) { LOCK(); char *v = strchr(arg, ' '); if (v && robot_sets < 16) { robot_set[robot_sets].id = (u32)atoi(arg); free(robot_set[robot_sets].value); robot_set[robot_sets++].value = need(strdup(v + 1)); } UNLOCK(); } else if (!strcmp(line, "picture")) { free(robot_picture); robot_picture = strdup(arg); } else if (!strcmp(line, "answer")) robot_answer = atoi(arg); // which button of the next question
    else if (!strcmp(line, "drop")) { char *all = need(calloc(1, strlen(arg) + 2)); strcpy(all, arg); LOCK(); Window *w = top_window(); u32 h = w ? w->handle : 0; Spot s = w ? on_screen(w) : (Spot){0, 0}; UNLOCK(); ui_drop(h, robot_mouse.x - s.x, robot_mouse.y - s.y, all); free(all); usleep(100000); }
    else if (!strcmp(line, "down") || !strcmp(line, "up")) { LOCK(); Window *w = top_window(); if (w) ui_key(w->handle, *line == 'd', (u32)atoi(arg), 0); UNLOCK(); usleep(30000); }
    else if (!strcmp(line, "menu")) { // a line of the menu bar, without its shortcut
      int found = 0; for (int i = 0; i < 250 && !found; i++) { LOCK(); for (int k = 0; k < bar_count && !found; k++) if (bar_lines[k].text && bar_lines[k].id) { char *t = strdup(bar_lines[k].text), *o = t; for (char *c = t; *c && *c != '\t'; c++) if (*c != '&') *o++ = *c; *o = 0; if (!strcmp(t, arg)) { found = 1; if (bar_lines[k].flags & 3) fprintf(stderr, "robot: %s is off\n", arg); else ui_command(bar_window, bar_lines[k].id); } free(t); } UNLOCK(); if (!found) usleep(20000); }
      if (!found) { fprintf(stderr, "robot: no \"%s\" in the menu\n", arg); finish(99); } usleep(100000); }
    else if (!strcmp(line, "command")) { LOCK(); u32 h = bar_window; UNLOCK(); fprintf(stderr, "robot: command %s\n", arg); ui_command(h, (u32)atoi(arg)); usleep(100000); }
    else if (!strcmp(line, "file")) { char *dir = getcwd(NULL, 0), *full; int n = asprintf(&full, "%s%s%s%c", *arg == '/' ? "" : dir, *arg == '/' ? "" : "/", arg, 0); need(n < 0 ? NULL : full); free(dir); LOCK(); free(robot_file); robot_file = full; UNLOCK(); }
    else if (!strcmp(line, "dump")) { LOCK(); dump(desktop, 0); UNLOCK(); }
    else if (!strcmp(line, "close")) { LOCK(); Window *w = top_window(); if (w) ui_close(w->handle); UNLOCK(); }
    else if (!strcmp(line, "key") || !strcmp(line, "type")) { LOCK(); Window *w = top_window(); u16 *t = *line == 'k' ? NULL : dup16(arg); int n = t ? (int)wlen(t) : 1; for (int i = 0; w && i < n; i++) { u32 k = t ? 0xE7 : (u32)atoi(arg); u16 c = t ? t[i] : k == 13 || k == 8 || k == 9 || k == 27 || k == 32 ? (u16)k : 0; ui_key(w->handle, 1, k, c); if (t) { UNLOCK(); usleep(3000); LOCK(); } ui_key(w->handle, 0, k, 0); } free(t); UNLOCK(); usleep(60000); }
    else if (!strcmp(line, "shot")) {
      LOCK(); Window *w = top_window(); if (w) flip_caret(w); u32 *px = w ? with_layers(w) : NULL; CGImageRef i = w ? image_of(px ? px : w->s->px, w->s->w, w->s->h) : NULL; free(px); if (w) flip_caret(w); UNLOCK(); if (!i) { fprintf(stderr, "robot: no window for a picture\n"); continue; }
      CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (u8 *)arg, (CFIndex)strlen(arg), 0); CGImageDestinationRef d = CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, NULL); if (d) { CGImageDestinationAddImage(d, i, NULL); CGImageDestinationFinalize(d); CFRelease(d); } CFRelease(u); CGImageRelease(i);
    } else die("the robot does not know \"%s\"", line);
  }
  __atomic_store_n(&script_set_up, 1, __ATOMIC_SEQ_CST);
  fclose(f);
}

void mac_run(void) {
  if (robot) { robot_run(getenv("WINRUN_ROBOT")); for (;;) pause(); }
  dispatch_semaphore_wait(begin_app, DISPATCH_TIME_FOREVER);
  @autoreleasepool {
    [NSApplication sharedApplication]; [NSUserDefaults.standardUserDefaults registerDefaults:@{@"ApplePressAndHoldEnabled": @NO}]; /* a held key repeats, as games expect. Only for this program */ NSRect v = NSScreen.screens.firstObject.visibleFrame; int top = (int)(main_height() - NSMaxY(v)); usable = (Box){(int)v.origin.x, top, (int)NSMaxX(v), top + (int)v.size.height};
    NSMenu *bar = [NSMenu new], *app = [NSMenu new]; NSMenuItem *i = [bar addItemWithTitle:@"" action:NULL keyEquivalent:@""]; i.submenu = app; [app addItemWithTitle:@"Hide" action:@selector(hide:) keyEquivalent:@"h"]; NSApp.mainMenu = bar; [NSUserDefaults.standardUserDefaults registerDefaults:@{@"NSQuitAlwaysKeepsWindows": @NO}];
    dispatch_semaphore_signal(app_ready); [NSApp run];
  }
}
