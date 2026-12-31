// Trees, lists with columns, the clipboard, dropped files, colors, printing, quiet pop-ups and windows inside labels. test.sh presses them: see panels.robot.
#include "check.h"
typedef uz (CB *Proc)(H, u32, uz, uz); typedef struct { u32 style; Proc proc; int extra, wextra; H inst, icon, cursor, brush; const u16 *menu, *name; } Class;
typedef struct { H h; u32 msg; uz wp, lp; u32 time; int x, y; } Msg; typedef struct { int l, t, r, b; } Box; typedef struct { int x, y; } Spot; typedef struct { H from; uz id; int code; } Note;
typedef struct { u32 what; int how, wide; const u16 *text; int cap, sub, image, order; } Column; typedef struct { u32 what; int row, sub; u32 state, mask; u16 *text; int cap, image; uz data; int indent, group; u32 many; uz a, b; int c; } Item;
typedef struct { u32 what; H item; u32 state, mask; u16 *text; int cap, image, chosen, kids; uz data; } Leaf; typedef struct { H up, after; Leaf leaf; } NewLeaf; typedef struct { u32 what; const u16 *text; uz data; Spot at; u32 way; } Find;
typedef struct { u32 size, what; int lo, hi; u32 page; int at, drag; } Scroll; typedef struct { int image, id; unsigned char state, style; uz data; const u16 *text; } Button; typedef struct { u32 kind, id, item, wide, high; uz data; } Measure;
typedef struct { u32 size; H owner, inst; u32 color; u32 *own; u32 how; uz data; H hook; const u16 *shape; } Colors; typedef struct { int size; const u16 *name, *out, *kind; u32 how; } Doc;
#pragma pack(push, 1)
typedef struct { u32 size; H owner, mode, names, dc; u32 how; u16 from, to, least, most, copies; H inst; uz data; H hook, hook2; const u16 *shape, *shape2; H tpl, tpl2; } Print32; // packed only in 32-bit programs
typedef struct { u32 size; H owner, inst; u32 how, common; const u16 *title; H icon; const u16 *big, *small; u32 n; const void *list; int usual; u32 radios; const void *radio; int usual_radio; const u16 *check, *more, *open, *closed; H foot_icon; const u16 *foot; H call; uz data; u32 wide; } Ask;
#pragma pack(pop)
typedef struct { u32 size; H owner, mode, names, dc; u32 how; u16 from, to, least, most, copies; H inst; uz data; H hook, hook2; const u16 *shape, *shape2; H tpl, tpl2; } Print64;
API u16 RegisterClassW(const Class *); API H CreateWindowExW(u32, const u16 *, const u16 *, u32, int, int, int, int, H, H, H, void *); API uz DefWindowProcW(H, u32, uz, uz); API int GetMessageW(Msg *, H, u32, u32); API int TranslateMessage(const Msg *); API uz DispatchMessageW(const Msg *); API void PostQuitMessage(int);
API uz SendMessageW(H, u32, uz, uz); API int PostMessageW(H, u32, uz, uz); API int ShowWindow(H, int); API int UpdateWindow(H); API int DestroyWindow(H); API int GetClientRect(H, Box *); API int SetWindowTextW(H, const u16 *); API H GetActiveWindow(void); API H GetMenu(H); API int SetScrollInfo(H, int, const Scroll *, int);
API int SetWindowPos(H, H, int, int, int, int, u32); API int SetLayeredWindowAttributes(H, u32, unsigned char, u32); API u32 RegisterClipboardFormatW(const u16 *); API int OpenClipboard(H); API int CloseClipboard(void); API int EmptyClipboard(void); API H SetClipboardData(u32, H); API H GetClipboardData(u32); API int IsClipboardFormatAvailable(u32); API H GetClipboardOwner(void);
API H GlobalAlloc(u32, uz); API void *GlobalLock(H); API int GlobalUnlock(H); API void DragAcceptFiles(H, int); API u32 DragQueryFileW(H, u32, u16 *, u32); API void DragFinish(H); API int ChooseColorW(Colors *); API int PrintDlgW(void *); API int StartDocW(H, const Doc *); API int StartPage(H); API int EndPage(H); API int EndDoc(H); API int DeleteDC(H); API int TextOutW(H, int, int, const u16 *, int);
API int TaskDialogIndirect(const Ask *, int *, int *, int *); API int BringWindowToTop(H); API H ChildWindowFromPoint(H, Spot); API H GetDC(H); API int ReleaseDC(H, H); API u32 GetPixel(H, int, int); API H CreateSolidBrush(u32); API H GetStockObject(int);
#define CHILD 0x50000000
API int GetWindowTextW(H, u16 *, int);
typedef struct { u32 what; uz at; u16 *text; int room, picture, chosen, overlay, indent; uz number; } Entry; // of a ComboBoxEx32
static int entered, escaped, scrolled, deltas, followed; static u16 typed[64];
static H top, list, tree, label, inner, bar, tools, rows, quiet, one, two; static int clicks, wide, picked, opened, chosen, drawn, dropped, active, colored, copied; static u16 text[64];

static uz CB small(H h, u32 msg, uz wp, uz lp) { // the windows that count clicks and sizes
  if (msg == 5 && h == bar) wide = (u16)lp; if (msg == 0x21 && h == quiet) return 3; // MA_NOACTIVATE
  if (msg == 0x201) { clicks++; if (h == quiet) { active = GetActiveWindow() == top; PostMessageW(top, 0x8002, 0, 0); } return 0; } return DefWindowProcW(h, msg, wp, lp);
}
static int begun, ended, refuse; static u16 named_as[64]; // what the renaming list says
static uz CB proc(H h, u32 msg, uz wp, uz lp) {
  switch (msg) {
    case 0x115: if (lp) scrolled++; break;
    case 0x4E: { const Note *n = (const Note *)lp;
      if (n->code == -722 && n->id == 32) { deltas++; return 0; } if (n->code == -2 && n->id == 33) { followed++; return 0; }
      if (n->code == -806) { const int *p = (const int *)((const char *)lp + sizeof(Note)); const u16 *t = (const u16 *)(p + 2); int why = *(const int *)(t + 260); if (why == 2) { entered++; for (int k = 0; k < 63 && (typed[k] = t[k]); k++); } if (why == 3) escaped++; return 0; }
      if (n->code == -175) { begun++; return 0; } if (n->code == -176) { Item *i = (Item *)((char *)lp + sizeof(Note)); ended++; named_as[0] = 0; for (int k = 0; i->what & 1 && k < 63 && (named_as[k] = i->text[k]); k++) {} return !refuse; }
      if (n->from == list && n->code == -177) { Item *i = (Item *)((char *)lp + sizeof(Note)); if (i->what & 1) i->text = (u16 *)L"asked"; } if (n->from == list && n->code == -101) picked++; if (n->from == tree && n->code == -451) chosen++; if (n->from == tree && n->code == -454) opened++;
      if (n->from == tools && n->code == -12) { drawn++; return *(u32 *)((char *)lp + sizeof(Note)) == 1 ? 0x20 : 0; } return 0; }
    case 0x2C: { Measure *m = (Measure *)lp; CHECK(m->kind == 2 && wp == 9); m->high = 30; return 1; } case 0x133: if (wp == 77) { colored++; return 1234; } break;
    case 0x30D: copied++; return 0; case 0x31D: copied++; return 0;
    case 0x233: { u16 name[300]; CHECK(DragQueryFileW((H)wp, 0xFFFFFFFF, 0, 0) == 1); u32 n = DragQueryFileW((H)wp, 0, name, 300); CHECK(n > 5 && wsame(name + n - 5, L"hosts")); DragFinish((H)wp); dropped++; return 0; }
    case 0x8002: DestroyWindow(quiet); quiet = 0; SetWindowTextW(top, L"Second"); return 0;
    case 0x10: DestroyWindow(h); return 0; case 2: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}
static int CB upside(uz a, uz b, uz how) { return (int)(b - a) * (int)how; }
static H leaf(H up, H after, const u16 *t, int kids, uz data) { NewLeaf n = {up, after, {0}}; n.leaf.what = 1 | 4 | 0x40; n.leaf.text = (u16 *)t; n.leaf.kids = kids; n.leaf.data = data; return (H)SendMessageW(tree, 0x1132, 0, (uz)&n); }

static void pathbox(void) { // the box that file managers show the folder in
  H box = CreateWindowExW(0, L"ComboBoxEx32", 0, CHILD | 2, 0, 0, 200, 200, top, (H)21, 0, 0); CHECK(box);
  Entry e = {1 | 0x10 | 0x20, (uz)-1, (u16 *)L"Computer", 0, 0, 0, 0, 1, 7}; CHECK(SendMessageW(box, 0x40B, 0, (uz)&e) == 0 && SendMessageW(box, 0x146, 0, 0) == 1);
  u16 got[32] = {0}; Entry g = {1 | 0x10 | 0x20, 0, got, 32}; CHECK(SendMessageW(box, 0x40D, 0, (uz)&g) && wsame(got, L"Computer") && g.indent == 1 && g.number == 7);
  H field = (H)SendMessageW(box, 0x407, 0, 0); CHECK(field && (H)SendMessageW(box, 0x406, 0, 0) == box);
  Entry here = {1, (uz)-1, (u16 *)L"C:\\there"}; CHECK(SendMessageW(box, 0x40C, 0, (uz)&here)); GetWindowTextW(box, got, 32); CHECK(wsame(got, L"C:\\there"));
  SendMessageW(field, 0x100, 13, 0); CHECK(entered == 1 && wsame(typed, L"C:\\there")); SendMessageW(field, 0x100, 27, 0); CHECK(escaped == 1);
  DestroyWindow(box);
}
static void spinner(void) { // the pair of arrows beside a number, and a text with a link
  H field = CreateWindowExW(0, L"Edit", 0, CHILD, 0, 0, 80, 20, top, (H)31, 0, 0), spin = CreateWindowExW(0, L"msctls_updown32", 0, CHILD | 2 | 4 | 0x10, 0, 0, 16, 20, top, (H)32, 0, 0); u16 got[32] = {0};
  CHECK(spin && (H)SendMessageW(spin, 0x46A, 0, 0) == field); SendMessageW(spin, 0x46F, 0, 5000); SendMessageW(spin, 0x471, 0, 1999); GetWindowTextW(field, got, 32); CHECK(wsame(got, L"1,999"));
  SendMessageW(spin, 0x201, 1, 5 | 3 << 16); SendMessageW(spin, 0x202, 0, 5 | 3 << 16); GetWindowTextW(field, got, 32); CHECK(wsame(got, L"2,000") && scrolled == 2 && deltas == 1);
  SetWindowTextW(field, L"7"); CHECK(SendMessageW(spin, 0x472, 0, 0) == 7); DestroyWindow(spin); DestroyWindow(field);
  H link = CreateWindowExW(0, L"SysLink", L"<a href=\"x\">here</a> and there", CHILD, 0, 0, 150, 20, top, (H)33, 0, 0); CHECK(link); SendMessageW(link, 0x202, 0, 4 | 6 << 16); CHECK(followed == 1); SendMessageW(link, 0x202, 0, 140 | 6 << 16); CHECK(followed == 1); DestroyWindow(link);
}
static void columns_move(void) { // the columns are 80 and 90 wide
  int order[2] = {9, 9}; CHECK(SendMessageW(list, 0x103B, 2, (uz)order) && order[0] == 0 && order[1] == 1); order[0] = 1; order[1] = 1; CHECK(!SendMessageW(list, 0x103A, 2, (uz)order)); order[1] = 0; CHECK(SendMessageW(list, 0x103A, 2, (uz)order));
  Box r = {0, 0, 0, 0}; r.t = 1; CHECK(SendMessageW(list, 0x1038, 0, (uz)&r) && r.l == 0 && r.r == 90); struct { Spot at; u32 how; int row, sub; } hit = {{5, r.t + 2}}; CHECK(SendMessageW(list, 0x1039, 0, (uz)&hit) == 0 && hit.sub == 1); hit.at.x = 95; CHECK(SendMessageW(list, 0x1039, 0, (uz)&hit) == 0 && hit.sub == 0);
  Box whole = {0, 0, 0, 0}; CHECK(SendMessageW(list, 0x100E, 0, (uz)&whole) && whole.l == 0 && whole.r == 170); Column c = {0x20}; CHECK(SendMessageW(list, 0x105F, 0, (uz)&c) && c.order == 1);
  SendMessageW(list, 0x1036, 0x10, 0x10); SendMessageW(list, 0x201, 1, 20 | 5 << 16); SendMessageW(list, 0x200, 1, 150 | 5 << 16); SendMessageW(list, 0x202, 0, 150 | 5 << 16); // drag the first title past the second
  CHECK(SendMessageW(list, 0x103B, 2, (uz)order) && order[0] == 0 && order[1] == 1); SendMessageW(list, 0x1036, 0x10, 0);
}
API H GetFocus(void); API H SetFocus(H);
static void renaming(void) {
  H names = CreateWindowExW(0, L"SysListView32", 0, CHILD | 1 | 0x200, 0, 0, 200, 150, top, (H)19, 0, 0); CHECK(names); Column c = {7, 0, 150, L"Name", 0, 0}; SendMessageW(names, 0x1061, 0, (uz)&c); Item t = {1, 0}; t.text = (u16 *)L"old"; CHECK(SendMessageW(names, 0x104D, 0, (uz)&t) == 0); Item g = {1, 0, 0}; g.text = text; g.cap = 64;
  H box = (H)SendMessageW(names, 0x1076, 0, 0); CHECK(box && begun == 1 && GetFocus() == box && (H)SendMessageW(names, 0x1018, 0, 0) == box); SetWindowTextW(box, L"new"); SendMessageW(box, 0x100, 13, 0); CHECK(ended == 1 && wsame(named_as, L"new") && !SendMessageW(names, 0x1018, 0, 0) && GetFocus() == names);
  SendMessageW(names, 0x1073, 0, (uz)&g); CHECK(wsame(text, L"new"));
  box = (H)SendMessageW(names, 0x1076, 0, 0); SetWindowTextW(box, L"no"); SendMessageW(box, 0x100, 27, 0); CHECK(ended == 2 && !named_as[0]); SendMessageW(names, 0x1073, 0, (uz)&g); CHECK(wsame(text, L"new"));
  refuse = 1; box = (H)SendMessageW(names, 0x1076, 0, 0); SetWindowTextW(box, L"refused"); SetFocus(names); CHECK(ended == 3 && wsame(named_as, L"refused") && !SendMessageW(names, 0x1018, 0, 0)); SendMessageW(names, 0x1073, 0, (uz)&g); CHECK(wsame(text, L"new")); refuse = 0;
  Item on = {8}; on.state = on.mask = 3; SendMessageW(names, 0x102B, 0, (uz)&on); Box r = {0, 0, 0, 0}; SendMessageW(names, 0x100E, 0, (uz)&r); uz at = 10 | (uz)(r.t + 2) << 16; SendMessageW(names, 0x201, 1, at); SendMessageW(names, 0x202, 0, at); CHECK(!SendMessageW(names, 0x1018, 0, 0)); SendMessageW(names, 0x113, 0x4E41, 0); CHECK(SendMessageW(names, 0x1018, 0, 0) && begun == 4); // a click on the chosen row, and a moment
  DestroyWindow(names); CHECK(ended == 3); picked = 0;
}
typedef struct { u32 size, what; const u16 *head; int cap; const u16 *foot; int footcap, id; } Group;
static void grouping(void) {
  H l = CreateWindowExW(0, L"SysListView32", 0, CHILD | 1 | 8, 0, 0, 200, 150, top, (H)20, 0, 0); CHECK(l); Column c = {7, 0, 150, L"Name", 0, 0}; SendMessageW(l, 0x1061, 0, (uz)&c);
  Group g1 = {sizeof g1, 0x11, L"First", 0, 0, 0, 7}, g2 = {sizeof g2, 0x11, L"Second", 0, 0, 0, 9}; CHECK(SendMessageW(l, 0x1091, (uz)-1, (uz)&g1) == 0); CHECK(SendMessageW(l, 0x1091, (uz)-1, (uz)&g2) == 1); CHECK((int)SendMessageW(l, 0x1091, (uz)-1, (uz)&g2) == -1 && SendMessageW(l, 0x1098, 0, 0) == 2 && SendMessageW(l, 0x10A1, 9, 0) && !SendMessageW(l, 0x10A1, 8, 0));
  static const u16 *names[] = {L"a", L"b", L"c"}; static const int in[] = {9, 7, 7}; for (int i = 0; i < 3; i++) { Item t = {0x101, i}; t.text = (u16 *)names[i]; t.group = in[i]; CHECK(SendMessageW(l, 0x104D, 0, (uz)&t) == (uz)i); }
  Box plain = {0, 0, 0, 0}; SendMessageW(l, 0x100E, 0, (uz)&plain); int high = plain.b - plain.t; CHECK(SendMessageW(l, 0x109D, 1, 0) == 1 && SendMessageW(l, 0x109D, 1, 0) == 0 && SendMessageW(l, 0x10AF, 0, 0) == 1);
  Box r[3] = {{0}}; for (int i = 0; i < 3; i++) SendMessageW(l, 0x100E, i, (uz)&r[i]); CHECK(r[1].t == plain.t + high && r[2].t == r[1].t + high && r[0].t == r[2].t + 2 * high); // a line for each group: b, c, then a
  struct { Spot at; u32 how; int row, sub; } hit = {{4, plain.t + 2}}; CHECK((int)SendMessageW(l, 0x1012, 0, (uz)&hit) == -1); hit.at.y = r[2].t + 2; CHECK(SendMessageW(l, 0x1012, 0, (uz)&hit) == 2);
  Item on = {8}; on.state = on.mask = 3; SendMessageW(l, 0x102B, 2, (uz)&on); SendMessageW(l, 0x100, 40, 0); CHECK(SendMessageW(l, 0x100C, (uz)-1, 1) == 0); SendMessageW(l, 0x100, 38, 0); CHECK(SendMessageW(l, 0x100C, (uz)-1, 1) == 2); // the keys step over the name of a group
  Item q = {0x100, 0}; CHECK(SendMessageW(l, 0x104B, 0, (uz)&q) && q.group == 9);
  Group got = {sizeof got, 1, text, 64}; CHECK(SendMessageW(l, 0x1095, 9, (uz)&got) == 9 && wsame(text, L"Second"));
  CHECK(SendMessageW(l, 0x1096, 7, 0) == 0); SendMessageW(l, 0x100E, 0, (uz)&r[0]); CHECK(r[0].t == plain.t + high); CHECK(SendMessageW(l, 0x109D, 0, 0) == 1); SendMessageW(l, 0x100E, 1, (uz)&r[1]); CHECK(r[1].t == plain.t + high);
  SendMessageW(l, 0x10A0, 0, 0); CHECK(SendMessageW(l, 0x1098, 0, 0) == 0); DestroyWindow(l); picked = 0;
}
static void lists(void) {
  list = CreateWindowExW(0, L"SysListView32", 0, CHILD | 1 | 8, 0, 0, 200, 150, top, (H)11, 0, 0); CHECK(list); SendMessageW(list, 0x1036, 0x20, 0x20);
  static const u16 *heads[] = {L"Name", L"Size"}; for (int i = 0; i < 2; i++) { Column c = {7, i, 80, heads[i], 0, i}; CHECK(SendMessageW(list, 0x1061, i, (uz)&c) == (uz)i); } CHECK(SendMessageW(list, 0x101D, 1, 0) == 80); CHECK(SendMessageW(list, 0x101E, 1, 90)); CHECK(SendMessageW(list, 0x101D, 1, 0) == 90);
  static const u16 *names[] = {L"a", L"b", L"c"}; for (int i = 0; i < 3; i++) { Item t = {5, i}; t.text = (u16 *)names[i]; t.data = i + 1; CHECK(SendMessageW(list, 0x104D, 0, (uz)&t) == (uz)i); } CHECK(SendMessageW(list, 0x1004, 0, 0) == 3);
  Item t = {1, 1, 1}; t.text = (u16 *)L"12"; CHECK(SendMessageW(list, 0x1074, 1, (uz)&t)); Item g = {1, 1, 1}; g.text = text; g.cap = 64; CHECK(SendMessageW(list, 0x1073, 1, (uz)&g) == 2 && wsame(text, L"12"));
  CHECK(SendMessageW(list, 0x1073, 0, (uz)&g) == 5 && wsame(text, L"asked")); // a column never set is asked for too
  Item s = {1, 2, 1}; s.text = (u16 *)(uz)-1; CHECK(SendMessageW(list, 0x1074, 2, (uz)&s)); CHECK(SendMessageW(list, 0x1073, 2, (uz)&g) == 5 && wsame(text, L"asked")); // the program is asked for this one
  Find f = {2, L"c"}; CHECK(SendMessageW(list, 0x1053, (uz)-1, (uz)&f) == 2); f.text = L"zz"; CHECK((int)SendMessageW(list, 0x1053, (uz)-1, (uz)&f) == -1);
  CHECK(SendMessageW(list, 0x1030, 1, (uz)upside)); g.sub = 0; CHECK(SendMessageW(list, 0x1073, 0, (uz)&g) == 1 && wsame(text, L"c")); Item d = {4, 2}; CHECK(SendMessageW(list, 0x104B, 0, (uz)&d) && d.data == 1);
  Item on = {8}; on.state = on.mask = 3; CHECK(SendMessageW(list, 0x102B, 1, (uz)&on)); CHECK(picked == 1); CHECK(SendMessageW(list, 0x102C, 1, 3) == 3); CHECK(SendMessageW(list, 0x100C, (uz)-1, 2) == 1); CHECK((int)SendMessageW(list, 0x100C, 1, 2) == -1); CHECK(SendMessageW(list, 0x1032, 0, 0) == 1);
  columns_move(); Box r = {0, 0, 0, 0}; CHECK(SendMessageW(list, 0x100E, 2, (uz)&r)); struct { Spot at; u32 how; int row, sub; } hit = {{5, r.t + 2}}; CHECK(SendMessageW(list, 0x1012, 0, (uz)&hit) == 2 && hit.how & 14); CHECK(SendMessageW(list, 0x1008, 0, 0)); CHECK(SendMessageW(list, 0x1004, 0, 0) == 2); CHECK(SendMessageW(list, 0x102C, 0, 2) == 2); picked = 0;
}
static void trees(void) {
  tree = CreateWindowExW(0, L"SysTreeView32", 0, CHILD | 7 | 0x20, 210, 0, 200, 150, top, (H)12, 0, 0); CHECK(tree); H last = (H)(uz)0xFFFF0002; if (sizeof last == 8) last = (H)((uz)0xFFFFFFFF00000000 | (uz)last);
  one = leaf(0, last, L"one", 1, 100); two = leaf(0, last, L"two", 0, 200); H in = leaf(one, last, L"in", 0, 300); CHECK(one && two && in); CHECK(SendMessageW(tree, 0x1105, 0, 0) == 3); CHECK((H)SendMessageW(tree, 0x110A, 4, (uz)one) == in); CHECK((H)SendMessageW(tree, 0x110A, 3, (uz)in) == one); CHECK((H)SendMessageW(tree, 0x110A, 1, (uz)one) == two);
  Leaf g = {5, in}; g.text = text; g.cap = 64; CHECK(SendMessageW(tree, 0x113E, 0, (uz)&g) && wsame(text, L"in") && g.data == 300); Box r; *(H *)&r = in; CHECK(!SendMessageW(tree, 0x1104, 1, (uz)&r)); CHECK(SendMessageW(tree, 0x1102, 2, (uz)one)); *(H *)&r = in; CHECK(SendMessageW(tree, 0x1104, 1, (uz)&r)); CHECK(r.t > 0 && r.b > r.t);
  struct { Spot at; u32 how; H item; } hit = {{r.l + 2, r.t + 2}}; CHECK((H)SendMessageW(tree, 0x1111, 0, (uz)&hit) == in && hit.item == in); CHECK(SendMessageW(tree, 0x1102, 1, (uz)one)); CHECK(SendMessageW(tree, 0x110B, 9, (uz)one)); CHECK(chosen == 1); CHECK((H)SendMessageW(tree, 0x110A, 9, 0) == one); chosen = opened = 0;
}
static void others(void) {
  // a window inside a label gets the mouse. The menu of a child is its number
  label = CreateWindowExW(0, L"Static", 0, CHILD, 0, 160, 200, 60, top, (H)13, 0, 0); inner = CreateWindowExW(0, L"Small", 0, CHILD, 10, 10, 80, 30, label, (H)14, 0, 0); CHECK(label && inner); CHECK((uz)GetMenu(inner) == 14);
  // a scroll bar that goes away gives its room back, and says so
  bar = CreateWindowExW(0, L"Small", 0, CHILD | 0x200000, 210, 160, 100, 60, top, (H)15, 0, 0); CHECK(bar); Scroll s = {sizeof s, 7, 0, 99, 10, 0, 0}; SetScrollInfo(bar, 1, &s, 1); Box c; GetClientRect(bar, &c); CHECK(c.r < 100); wide = 0; s.page = 200; SetScrollInfo(bar, 1, &s, 1); GetClientRect(bar, &c); CHECK(c.r == 100); CHECK(wide == 100);
  // rows that the program draws itself are as high as it says, also with another font
  rows = CreateWindowExW(0, L"ListBox", 0, CHILD | 0x10, 320, 160, 90, 62, top, (H)9, 0, 0); CHECK(rows); for (int i = 0; i < 3; i++) SendMessageW(rows, 0x180, 0, i); CHECK(SendMessageW(rows, 0x1A1, 0, 0) == 30); SendMessageW(rows, 0x30, (uz)GetStockObject(17), 0); CHECK(SendMessageW(rows, 0x1A1, 0, 0) == 30); CHECK(SendMessageW(rows, 0x1A9, 0, 5 | 35 << 16) == 1); CHECK(SendMessageW(rows, 0x1A9, 0, 5 | 500 << 16) >> 16 == 1);
  H box = CreateWindowExW(0, L"ComboBox", 0, 0x40000002, 0, 230, 90, 100, top, (H)16, 0, 0); CHECK(SendMessageW(box, 0x133, 77, 0) == 1234); CHECK(colored == 1); DestroyWindow(box);
  tools = CreateWindowExW(0, L"ToolbarWindow32", 0, CHILD | 0x4C, 0, 240, 200, 30, top, (H)17, 0, 0); SendMessageW(tools, 0x41E, sizeof(Button), 0); static const Button b[] = {{-2, 31, 4, 0, 0, L"x"}, {-2, 32, 4, 8, 0, L"y"}}; CHECK(SendMessageW(tools, 0x444, 2, (uz)b)); Box all, arrow; CHECK(!SendMessageW(tools, 0x467, 0, (uz)&arrow)); CHECK(SendMessageW(tools, 0x467, 1, (uz)&arrow)); CHECK(SendMessageW(tools, 0x41D, 1, (uz)&all)); CHECK(arrow.r == all.r && arrow.l > all.l);
}
static void clipboard(void) { // the robot's own one, never the one of the Mac
  u32 kind = RegisterClipboardFormatW(L"Our kind"); CHECK(kind >= 0xC000); CHECK(OpenClipboard(top)); CHECK(EmptyClipboard()); H a = GlobalAlloc(2, 8), b = GlobalAlloc(2, 12); *(u32 *)GlobalLock(a) = 42; GlobalUnlock(a); u16 *w = GlobalLock(b); for (int i = 0; i < 6; i++) w[i] = L"hello"[i]; GlobalUnlock(b);
  CHECK(SetClipboardData(kind, a)); CHECK(SetClipboardData(13, b)); CHECK(CloseClipboard()); CHECK(GetClipboardOwner() == top); CHECK(IsClipboardFormatAvailable(kind) && IsClipboardFormatAvailable(13) && IsClipboardFormatAvailable(1) && !IsClipboardFormatAvailable(8));
  CHECK(OpenClipboard(top)); H g = GetClipboardData(kind); CHECK(g && *(u32 *)GlobalLock(g) == 42); g = GetClipboardData(13); CHECK(g && wsame(GlobalLock(g), L"hello")); g = GetClipboardData(1); CHECK(g && same(GlobalLock(g), "hello")); CHECK(EmptyClipboard()); CHECK(CloseClipboard()); CHECK(!IsClipboardFormatAvailable(kind));
}
#pragma pack(push, 1)
typedef struct { int id; const u16 *text; } Word; // one button of a question window
#pragma pack(pop)
API int IsIconic(H); API int GetWindowPlacement(H, void *); API int IsWindowVisible(H); API int SetForegroundWindow(H);
static int sizes, last_size; // WM_SIZE as the minimized window hears it
static uz CB small_one(H h, u32 msg, uz w, uz l) { if (msg == 5) sizes++, last_size = (int)w; return DefWindowProcW(h, msg, w, l); }
API H CreateCompatibleDC(H); API H CreateCompatibleBitmap(H, int, int); API u32 SetPixel(H, int, int, u32); API int DeleteDC(H); API H SelectObject(H, H);
static void clip_has(const char *want) { // what the robot found on the clipboard
  H f = CreateFileW(L"copied.txt", 0x80000000, 1, 0, 3, 0, 0); char got[200] = {0}; u32 n = 0; CHECK(f != (H)(uz)-1 && ReadFile(f, got, sizeof got - 1, &n, 0)); CloseHandle(f); CHECK(same(got, want)); if (!same(got, want)) { print(got); print("\n"); }
}
static void pictures(void) { // to other Mac programs
  H m = GlobalAlloc(2, 40 + 2 * 12); u32 *p = GlobalLock(m); for (int i = 0; i < 16; i++) p[i] = 0; p[0] = 40; p[1] = 3; p[2] = 2; ((u16 *)p)[6] = 1; ((u16 *)p)[7] = 32;
  static const u32 rows[6] = {0x000000, 0x808080, 0x102030, 0xFF0000, 0x00FF00, 0x0000FF}; for (int i = 0; i < 6; i++) p[10 + i] = rows[i]; GlobalUnlock(m); // from the bottom row up, without strength
  CHECK(OpenClipboard(top) && EmptyClipboard()); CHECK(SetClipboardData(8, m)); CHECK(CloseClipboard()); clip_has("3x2 ff0000 00ff00 0000ff 000000 808080 102030");
  H screen = GetDC(0), dc = CreateCompatibleDC(screen), bmp = CreateCompatibleBitmap(screen, 2, 1); SelectObject(dc, bmp); SetPixel(dc, 0, 0, 0x0000FF); SetPixel(dc, 1, 0, 0xFF8000); DeleteDC(dc); ReleaseDC(0, screen);
  CHECK(OpenClipboard(top) && EmptyClipboard()); CHECK(SetClipboardData(2, bmp)); CHECK(IsClipboardFormatAvailable(2)); CHECK(CloseClipboard()); clip_has("2x1 ff0000 0080ff");
  CHECK(OpenClipboard(top) && EmptyClipboard() && CloseClipboard()); // the bitmap, which is not memory, goes away without harm
}
static void minimizing(void) {
  static Class c; c.proc = small_one; c.name = L"Mini"; c.brush = (H)6; CHECK(RegisterClassW(&c)); H w = CreateWindowExW(0, L"Mini", L"Mini", 0xCF0000, 50, 50, 200, 150, 0, 0, 0, 0); CHECK(w); ShowWindow(w, 5); CHECK(!IsIconic(w) && GetActiveWindow() == w);
  u32 place[11] = {44}; sizes = 0; ShowWindow(w, 6); CHECK(IsIconic(w) && IsWindowVisible(w) && sizes == 1 && last_size == 1 && GetActiveWindow() != w);
  CHECK(GetWindowPlacement(w, place) && place[2] == 2); ShowWindow(w, 5); CHECK(IsIconic(w)); // showing it leaves it small
  ShowWindow(w, 9); CHECK(!IsIconic(w) && sizes == 2 && last_size == 0 && GetActiveWindow() == w);
  SendMessageW(w, 0x112, 0xF020, 0); CHECK(IsIconic(w)); SendMessageW(w, 0x112, 0xF120, 0); CHECK(!IsIconic(w) && sizes == 4);
  ShowWindow(w, 0); ShowWindow(w, 2); CHECK(IsIconic(w) && IsWindowVisible(w)); ShowWindow(w, 1); CHECK(!IsIconic(w)); DestroyWindow(w);
}
static void windows_of_the_mac(void) { // the robot answers them
  static u32 own[16]; Colors c = {sizeof c, top, 0, 0x112233, own, 1}; CHECK(ChooseColorW(&c)); CHECK(c.color == 0x2040C0); CHECK(!ChooseColorW(&c)); CHECK(c.color == 0x2040C0);
  H dc; if (sizeof(H) == 4) { static Print32 p; p.size = sizeof p; p.owner = top; p.how = 0x100; p.copies = 1; CHECK(PrintDlgW(&p)); dc = p.dc; } else { static Print64 p; p.size = sizeof p; p.owner = top; p.how = 0x100; p.copies = 1; CHECK(PrintDlgW(&p)); dc = p.dc; }
  CHECK(dc); static const Doc d = {sizeof d, L"Page"}; CHECK(StartDocW(dc, &d) > 0); CHECK(StartPage(dc) > 0); CHECK(TextOutW(dc, 100, 100, L"printed", 7)); CHECK(EndPage(dc) > 0); CHECK(EndDoc(dc) > 0); DeleteDC(dc);
  H f = CreateFileW(L"panels.pdf", 0x80000000, 1, 0, 3, 0, 0); char got[5] = {0}; u32 n = 0; CHECK(f != (H)(uz)-1 && ReadFile(f, got, 4, &n, 0) && same(got, "%PDF")); CloseHandle(f);
  Ask a = {sizeof a, top}; a.common = 2 | 4; a.title = L"Asking"; a.big = L"Really?"; a.usual = 7; int button = 0; CHECK(TaskDialogIndirect(&a, &button, 0, 0) == 0); CHECK(button == 7);
  static const Word words[5] = {{100, L"&One"}, {101, L"Two\nwith a second line"}, {102, L"Three"}, {103, L"Four"}, {104, L"Five"}}; a.common = 8; a.n = 5; a.list = words; a.usual = 102; // more than the Mac's small box holds
  CHECK(TaskDialogIndirect(&a, &button, 0, 0) == 0); CHECK(button == 104); // the robot presses the fifth: 102, 101, 100, 103, 104, Cancel
  CHECK(TaskDialogIndirect(&a, &button, 0, 0) == 0); CHECK(button == 102); // and then Enter
}

void start(void) {
  static Class c; c.proc = proc; c.name = L"Panels"; c.brush = (H)16; CHECK(RegisterClassW(&c)); static Class k; k.proc = small; k.name = L"Small"; k.brush = (H)6; CHECK(RegisterClassW(&k)); top = CreateWindowExW(0, L"Panels", L"Panels", 0xCF0000, 100, 100, 450, 330, 0, 0, 0, 0); CHECK(top);
  lists(); renaming(); pathbox(); spinner(); grouping(); trees(); others(); clipboard(); DragAcceptFiles(top, 1); ShowWindow(top, 5); UpdateWindow(top); CHECK(GetActiveWindow() == top); windows_of_the_mac(); pictures(); minimizing(); SetForegroundWindow(top);
  // a pop-up that shows without becoming active, and does not become active by a click
  H under = CreateWindowExW(0, L"Small", 0, CHILD, 100, 0, 20, 20, label, 0, 0, 0), over = CreateWindowExW(0, L"Small", 0, CHILD, 100, 0, 20, 20, label, 0, 0, 0); Spot at = {105, 5}; CHECK(ChildWindowFromPoint(label, at) == under); CHECK(BringWindowToTop(over) && ChildWindowFromPoint(label, at) == over); DestroyWindow(under); DestroyWindow(over);
  quiet = CreateWindowExW(0, L"Small", 0, 0x80000000, 300, 300, 80, 60, top, 0, 0, 0); CHECK(quiet); ShowWindow(quiet, 4); CHECK(GetActiveWindow() == top); ShowWindow(quiet, 0); SetWindowPos(quiet, 0, 0, 0, 0, 0, 0x53); CHECK(GetActiveWindow() == top); // SWP_SHOWWINDOW and SWP_NOACTIVATE
  H clear = CreateWindowExW(0x80000, L"Small", 0, 0x80000000, 0, 0, 10, 10, top, 0, 0, 0); CHECK(SetLayeredWindowAttributes(clear, 0, 128, 2)); DestroyWindow(clear);
  SetWindowTextW(top, L"Ready"); Msg m; while (GetMessageW(&m, 0, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
  CHECK(active == 1); CHECK(clicks == 2); CHECK(picked >= 1); CHECK(chosen == 1); CHECK(opened == 1); CHECK(drawn > 0); CHECK(dropped == 1); done("panels");
}
