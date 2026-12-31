// A program that talks to the person in front of it. test.py answers through a pseudo-terminal.
#include "check.h"
CRT int printf(const char *, ...); CRT int scanf(const char *, ...); CRT int _getch(void); CRT int system(const char *); API int SetConsoleTextAttribute(H, u16); API int GetConsoleScreenBufferInfo(H, void *); API int SetConsoleCtrlHandler(int (CB *)(u32), int); API void Sleep(u32); API int GetConsoleMode(H, u32 *); API int SetConsoleMode(H, u32); API int WriteConsoleW(H, const u16 *, u32, u32 *, void *); API int ReadConsoleW(H, u16 *, u32, u32 *, void *);
typedef struct { u16 type, pad; u32 down; u16 repeat, key, scan, ch; u32 ctrl; } Key; API int ReadConsoleInputW(H, Key *, u32, u32 *); API int PeekConsoleInputW(H, Key *, u32, u32 *); API int GetNumberOfConsoleInputEvents(H, u32 *); API int FlushConsoleInputBuffer(H);
static volatile int stop; static int CB on_ctrl(u32 e) { stop = e + 1; return 1; }
void start(void) {
  char name[50]; int age; u32 n, mode; u16 w[50]; H out = GetStdHandle(-11), in = GetStdHandle(-10);
  printf("Name: "); scanf("%49s", name); printf("Age: "); scanf("%d", &age); printf("%s is %d\n", name, age);
  SetConsoleTextAttribute(out, 12); printf("red"); SetConsoleTextAttribute(out, 7); u16 info[11]; CHECK(GetConsoleScreenBufferInfo(out, info) && info[0] == 80); WriteConsoleW(out, u" é€\n", 4, &n, 0);
  printf("Key? "); int k = _getch(); printf("[%c]\n", k); CHECK(GetConsoleMode(in, &mode) && mode & 4); SetConsoleMode(in, mode & ~4u); printf("Secret: "); ReadConsoleW(in, w, 49, &n, 0); SetConsoleMode(in, mode); CHECK(n == 5 && w[0] == u'é' && w[3] == '\r' && w[4] == '\n'); system("pause");
  // keys one by one, as a full-screen program reads them
  H keys = CreateFileW(u"CONIN$", 0xC0000000, 3, 0, 3, 0, 0); u32 was; CHECK(keys != (H)-1 && GetConsoleMode(keys, &was) && SetConsoleMode(keys, was & ~7u) && GetConsoleMode(out, &mode) && mode != (was & ~7u)); FlushConsoleInputBuffer(keys);
  printf("Keys: "); Key r[8]; int got = 0; while (got < 6 && !WaitForSingleObject(keys, 5000) && ReadConsoleInputW(keys, r + got, 6 - got, &n) && n) got += n;
  CHECK(got == 6 && r[0].type == 1 && r[0].down && r[0].ch == 'a' && r[0].key == 'A' && !r[1].down && r[2].key == 38 && !r[2].ch && r[4].key == 13 && r[4].ch == 13); CHECK(GetNumberOfConsoleInputEvents(keys, &n) && !n && WaitForSingleObject(keys, 0) == 258);
  printf("More: "); CHECK(!WaitForSingleObject(keys, 5000) && PeekConsoleInputW(keys, r, 8, &n) && n == 2 && r[0].ch == 0xE9 && ReadConsoleInputW(keys, r + 2, 6, &n) && n == 2 && r[2].ch == 0xE9);
  printf("Long: "); int downs = 0, last = 0; while (downs < 33 && !WaitForSingleObject(keys, 5000) && ReadConsoleInputW(keys, r, 8, &n) && n) for (u32 i = 0; i < n; i++) if (r[i].down) { downs++; last = r[i].key; if (downs == 32) CHECK(r[i].ch == 0xE9); }
  CHECK(downs == 33 && last == 116); // 31 letters, a two-byte character across the edge of a read, then F5 (116)
  SetConsoleMode(keys, was); char typed[8] = {0}; printf("Line: "); CHECK(!WaitForSingleObject(in, 5000) && ReadFile(in, typed, 7, &n, 0) && n == 4 && typed[0] == 'h' && typed[2] == '\r'); // waiting must not eat what ReadFile is to get
  SetConsoleCtrlHandler(on_ctrl, 1); printf("waiting\n"); for (int i = 0; i < 300 && !stop; i++) Sleep(10); printf("stop %d\n", stop); done("console");
}
