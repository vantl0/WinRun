// C++ exceptions as Microsoft's compiler lays them out: the program brings its tables, WinRun throws, searches and unwinds.
extern "C" {
#include "check.h"
}
__asm__(".globl \"??_7type_info@@6B@\"\n\"??_7type_info@@6B@\": .quad 0"); // the class of the type names, which the compiler's library would bring

static int made, gone, order[64], steps;
struct A { int v; A(int v); A(const A &o); ~A(); };
A::A(int v) : v(v) { made++; }
A::A(const A &o) : v(o.v + 100) { made++; } // a copy shows that it is one
A::~A() { gone++; if (steps < 64) order[steps++] = v; }
struct B : A { int w; B(int v); };
B::B(int v) : A(v), w(v * 2) {}
struct X { int x; }; struct Y { int y; }; struct Z : X, Y {}; // Y is not at the start of Z
struct P { int p; }; struct Q : virtual P { int q; };
static B *kept; // thrown by pointer

__declspec(noinline) static void thrower(int what) {
  A local(9);
  if (what == 1) throw 5;
  if (what == 2) throw "text";
  if (what == 3) throw A(3);
  if (what == 4) throw B(4);
  if (what == 5) { Z z; z.x = 1; z.y = 2; throw z; }
  if (what == 6) { Q q; q.p = 6; q.q = 7; throw q; }
  if (what == 7) throw kept;
  if (what == 8) throw 2.5;
}
__declspec(noinline) static void middle(int what) { A local(8); thrower(what); }
__declspec(noinline) static void outer(int what) { A local(7); middle(what); }
__declspec(noinline) static void passes(int what) { try { thrower(what); } catch (...) { throw; } }

static void kinds() {
  int got = 0; try { thrower(1); got = -1; } catch (int v) { got = v; } CHECK(got == 5);
  try { thrower(2); got = -1; } catch (int) { got = -2; } catch (const char *s) { got = same(s, "text"); } CHECK(got == 1);
  try { thrower(8); got = -1; } catch (int) { got = -2; } catch (double v) { got = (int)(v * 2); } CHECK(got == 5);
  try { thrower(3); } catch (A a) { got = a.v; } CHECK(got == 103);
  try { thrower(3); } catch (A &a) { got = a.v; } CHECK(got == 3);
  try { thrower(4); } catch (const A &a) { got = a.v; } CHECK(got == 4);
  try { thrower(4); } catch (A a) { got = a.v; } CHECK(got == 104);
  try { thrower(5); } catch (Y &y) { got = y.y; } CHECK(got == 2);
  try { thrower(6); } catch (P &p) { got = p.p; } CHECK(got == 6);
  { B b(70); kept = &b; try { thrower(7); } catch (A *a) { got = a->v; } CHECK(got == 70); }
  try { thrower(2); } catch (int) { got = -1; } catch (...) { got = 7; } CHECK(got == 7);
  try { thrower(0); got = 8; } catch (...) { got = -1; } CHECK(got == 8);
}
static void unwinding() {
  steps = 0; int got = 0; try { A here(6); outer(3); } catch (A &a) { got = a.v; CHECK(steps == 4 && order[0] == 9 && order[1] == 8 && order[2] == 7 && order[3] == 6); } // inner first, then the block runs
  CHECK(got == 3 && steps == 5 && order[4] == 3); // the exception dies when its block ends
}
static void passing_on() {
  int got = 0; steps = 0;
  try { try { thrower(3); } catch (A &a) { a.v = 30; throw; } } catch (A &a) { got = a.v; CHECK(steps == 1); } CHECK(got == 30 && steps == 2 && order[1] == 30);
  steps = 0; try { passes(3); } catch (A &a) { got = a.v; } CHECK(got == 3 && steps == 2);
  steps = 0; try { thrower(3); } catch (A &a) { try { throw; } catch (A &b) { b.v = 31; } CHECK(steps == 1); got = a.v; } CHECK(got == 31 && steps == 2); // still alive for the outer block
}
static void inside_blocks() {
  int got = 0; steps = 0;
  try { try { thrower(3); } catch (A &) { A inside(11); throw 6; } } catch (int v) { got = v; CHECK(steps == 3 && order[1] == 11 && order[2] == 3); } CHECK(got == 6); // the block's variable, then its exception
  try { thrower(1); } catch (int first) { try { thrower(2); } catch (const char *) { got = first + 1; } got += 1; } CHECK(got == 7);
  try { thrower(1); } catch (int) { A keep(12); try { thrower(3); } catch (A &a) { got = a.v + keep.v; } } CHECK(got == 15);
  for (int i = 0; i < 100; i++) { try { try { outer(1); } catch (int v) { if (i & 1) throw; got = v; } } catch (int v) { got = v + 1; } CHECK(got == (i & 1 ? 6 : 5)); if (got != (i & 1 ? 6 : 5)) break; }
}
extern "C" void start(void) {
  kinds(); unwinding(); passing_on(); inside_blocks();
  CHECK(made == gone); // every object died
  done("cxx");
}
