// Small functions of many DLLs that bigger programs call while they start: looks, checksums, signatures, dates, paths, colors, keyboard tables.
#include "ui.h"
#include <CommonCrypto/CommonDigest.h>
#include <ctype.h>
#include <math.h>
#include <wctype.h>

// ---------- things that are not there. The answers say so, and programs go on without them ----------
static H WIN OpenThemeData_(H h, const u16 *list) { return NULL; } static u32 WIN CloseThemeData_(H t) { return 0; } static u32 WIN SetWindowTheme_(H h, const u16 *app, const u16 *ids) { return 0; } static u32 WIN EnableThemeDialogTexture_(H h, u32 fl) { return 0; } static u32 WIN IsThemeActive_(void) { return 0; } static u32 WIN BufferedPaintStopAllAnimations_(H h) { return 0; }
// uxtheme's dark mode functions have numbers and no names (see by_number). The title bar itself follows DwmSetWindowAttribute.
static u32 WIN ShouldAppsUseDarkMode_(void) { return (u32)mac_is_dark(); }
static u32 WIN AllowDarkModeForWindow_(H h, u32 on) { return 1; }
static u32 WIN IsDarkModeAllowedForWindow_(H h) { return 1; }
static u32 WIN SetPreferredAppMode_(u32 mode) { return 0; }
static void WIN FlushMenuThemes_(void) {}
static void WIN RefreshImmersiveColorPolicyState_(void) {}
static u32 WIN DwmGetColorizationColor_(u32 *c, u32 *solid) { return 0x80263001; } static u32 WIN DwmSetWindowAttribute_(H h, u32 what, const void *p, u32 n) { if ((what == 20 || what == 19) && p && n >= 4) go_dark(window((u64)h), !!*(const u32 *)p); return 0; }
static u32 WIN SetWindowCompositionAttribute_(H h, const void *d) { u64 p = get(d, "ipp", 1); if (get(d, "ipp", 0) == 26 && p) go_dark(window((u64)h), !!*(const u32 *)p); return 1; } // the older way to say it
static u32 WIN DwmIsCompositionEnabled_(u32 *on) { *on = 0; return 0; }
enum { NO_THEME = 0x80070006 }; // "this handle is not valid": OpenThemeData gives none
static u32 WIN DrawThemeBackground_(H t, H dc, i32 part, i32 state, const Box *b, const Box *clip) { return NO_THEME; } static u32 WIN DrawThemeParentBackground_(H h, H dc, const Box *b) { return NO_THEME; } static u32 WIN DrawThemeTextEx_(H t, H dc, i32 part, i32 state, const u16 *s, i32 n, u32 fl, Box *b, const void *how) { return NO_THEME; }
static u32 WIN GetThemeBackgroundContentRect_(H t, H dc, i32 part, i32 state, const Box *b, Box *out) { *out = *b; return NO_THEME; } static u32 WIN GetThemeColor_(H t, i32 part, i32 state, i32 what, u32 *c) { *c = 0; return NO_THEME; } static u32 WIN GetThemeFont_(H t, H dc, i32 part, i32 state, i32 what, void *lf) { memset(lf, 0, 92); return NO_THEME; }
static u32 WIN GetThemePartSize_(H t, H dc, i32 part, i32 state, const Box *b, i32 how, Spot *out) { *out = (Spot){0, 0}; return NO_THEME; } static u32 WIN GetThemeTransitionDuration_(H t, i32 part, i32 from, i32 to, i32 what, u32 *ms) { *ms = 0; return NO_THEME; }
static H WIN BeginBufferedAnimation_(H h, H dc, const Box *b, u32 format, void *p, void *q, void *from, void *to) { putp(from, 0, 0); putp(to, 0, 0); return NULL; } static u32 WIN EndBufferedAnimation_(H a, u32 paint) { return NO_THEME; } static u32 WIN BufferedPaintRenderAnimation_(H h, H dc) { return 0; }
static u32 WIN ImmEscapeW_(H layout, H c, u32 what, void *p) { return 0; } static u32 WIN ImmGetCompositionStringW_(H c, u32 what, void *out, u32 n) { return 0; } static u32 WIN ImmSetCompositionStringW_(H c, u32 what, const void *a, u32 n, const void *b, u32 k) { return 0; }
static u32 WIN ImmSetCandidateWindow_(H c, const void *p) { return 0; } static u32 WIN ImmSetCompositionFontW_(H c, const void *p) { return 0; } static u32 WIN ImmSetCompositionWindow_(H c, const void *p) { return 0; }
static H WIN ImmGetContext_(H h) { return NULL; } static u32 WIN ImmReleaseContext_(H h, H c) { return 1; } static u32 WIN ImmNotifyIME_(H c, u32 a, u32 b, u32 v) { return 0; } // shortcut: no input of Chinese, Japanese and Korean
static u32 WIN WinVerifyTrust_(H h, const void *what, void *data) { return 0x800B0001; } // we cannot check signatures, so nothing counts as signed
static u32 WIN CryptQueryObject_(u32 type, const void *p, u32 content, u32 format, u32 fl, u32 *a, u32 *b, u32 *c, void *store, void *msg, void *ctx) { return fail(0x80092009); }
static u32 WIN AllocateAndInitializeSid_(const void *authority, u32 n, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, void *sid) { return fail(5); } static H WIN FreeSid_(H sid) { return NULL; }
// "D:(A;;FA;;;S-1-5-21-...)": a list that lets in only the user, the system and administrators. That is all we can honor: see CreateDirectory.
static int only_the_user(const u16 *s) {
  char *t = dup8(s), *c = t, me[80]; u32 v[5]; user_numbers(v); snprintf(me, sizeof me, "%s%u-%u-%u-%u-%u)", "S-1-5-", v[0], v[1], v[2], v[3], v[4]); int ok = 0;
  if (!strncmp(c, "D:", 2)) {
    for (c += 2; *c == 'P' || *c == 'A' || *c == 'I'; c++) {}
    for (ok = *c == '('; ok && *c == '(';) {
      char *end = strchr(c, ')'), *who = end; if (!end) { ok = 0; break; } while (who > c && who[-1] != ';') who--;
      ok = c[1] == 'A' && (!strncmp(who, me, strlen(me)) || !strncmp(who, "SY)", 3) || !strncmp(who, "BA)", 3) || !strncmp(who, "OW)", 3) || !strncmp(who, "CO)", 3)); c = end + 1;
    }
    ok = ok && !*c;
  }
  free(t); return ok;
}
static u32 WIN CheckTokenMembership_(H token, H sid, u32 *is) { *is = 0; return fail(6); } static u32 WIN ConvertStringSecurityDescriptorToSecurityDescriptorW_(const u16 *s, u32 version, void *out, u32 *n) {
  putp(out, 0, 0); if (n) *n = 0; if (!only_the_user(s)) return fail(1336); // there are no other access lists
  u8 *d = need(mem_alloc(20, 1)); d[0] = 1; d[3] = 0x80; putp(out, 0, (u64)d); if (n) *n = 20; return 1; // an empty self-relative descriptor
}
static u32 *WIN GetSidSubAuthority_(u8 *sid, u32 i) { return (u32 *)(sid + 8 + 4 * i); } static u8 *WIN GetSidSubAuthorityCount_(u8 *sid) { return sid + 1; }
static H WIN CertFindCertificateInStore_(H store, u32 type, u32 fl, u32 what, const void *p, const void *last) { last_error = 0x80092004; return NULL; } static u32 WIN CertGetCertificateContextProperty_(const void *c, u32 what, void *out, u32 *n) { *n = 0; return fail(0x80092004); }
static u32 no_text(u16 *out, u32 cap) { if (out && cap) *out = 0; return 1; } static u32 WIN CertGetNameStringW_(const void *c, u32 type, u32 fl, void *more, u16 *out, u32 cap) { return no_text(out, cap); } static u32 WIN CertNameToStrW_(u32 type, const void *name, u32 how, u16 *out, u32 cap) { return no_text(out, cap); }
static u32 WIN CryptMsgClose_(H m) { return 1; } static u32 WIN CryptMsgGetParam_(H m, u32 what, u32 i, void *out, u32 *n) { *n = 0; return fail(0x80091004); }
static u32 WIN IsNetworkAlive_(u32 *how) { *how = 0; last_error = 0; return 0; } static u32 WIN IsDestinationReachableW_(const u16 *name, void *quality) { return fail(53); } // we do not look, and say that we reached nobody
static struct { u32 window, id, message, version; int used; Surface *icon; char tip[400]; } trays[16];
// A click on an icon in the Mac's menu bar arrives at the program's window the way Windows sends it. slot -1: the first icon there is.
int ui_tray(int slot, int right) {
  for (int i = 0; slot < 0 && i < 16; i++) if (trays[i].used) slot = i;
  if (slot < 0 || !trays[slot].used || !trays[slot].message) return 0;
  u32 left_[] = {0x201, 0x202, 0x400}, right_[] = {0x204, 0x205, 0x7B}, *e = right ? right_ : left_, n = trays[slot].version >= 4 ? 3 : 2; Spot at = mac_mouse();
  for (u32 i = 0; i < n; i++) if (trays[slot].version >= 4) ui_post(trays[slot].window, trays[slot].message, (u16)at.x | (u32)(u16)at.y << 16, e[i] | trays[slot].id << 16); else ui_post(trays[slot].window, trays[slot].message, trays[slot].id, e[i]);
  return 1;
}
// NOTIFYICONIDENTIFIER: size, window, number. Tray libraries ignore a click when they cannot learn where their icon is.
static u32 WIN Shell_NotifyIconGetRect_(const u8 *which, Box *out) {
  u32 window = (u32)getp(which, 1), id = *(const u32 *)(which + (is32 ? 8 : 16));
  for (int i = 0; i < 16; i++) if (trays[i].used && trays[i].window == window && trays[i].id == id) return mac_tray_place(i, out) ? 0 : 0x80004005;
  return 0x80004005;
}
// NOTIFYICONDATAW. what: 0 add, 1 change, 2 delete, 4 which version of the messages. shortcut: balloon notes are not shown
static u32 WIN Shell_NotifyIconW_(u32 what, const u8 *p) {
  if (!p) return fail(87);
  u32 size = *(const u32 *)p, window = (u32)getp(p, 1), id = *(const u32 *)(p + (is32 ? 8 : 16)), flags = *(const u32 *)(p + (is32 ? 12 : 20)), tip = is32 ? 24 : 40, slot = 16, spare = 16;
  if (!size) size = tip + 932; // Rust's tray library leaves the size 0, which Windows takes
  for (u32 i = 0; i < 16; i++) if (!trays[i].used) { if (spare == 16) spare = i; } else if (trays[i].window == window && trays[i].id == id) slot = i;
  if (what == 2) { if (slot == 16) return 0; trays[slot].used = 0; mac_tray((int)slot, NULL, 0, 0, NULL, 1); return 1; }
  if (what == 4) { if (slot == 16 || size < tip + 780) return 0; trays[slot].version = *(const u32 *)(p + tip + 776); return 1; }
  if (what == 3) return slot != 16;
  if (what == 0 ? slot != 16 || spare == 16 : what != 1 || slot == 16) return 0;
  if (what == 0) { slot = spare; trays[slot].window = window; trays[slot].id = id; trays[slot].message = trays[slot].version = 0; trays[slot].tip[0] = 0; trays[slot].used = 1; trays[slot].icon = NULL; }
  if (flags & 1) trays[slot].message = *(const u32 *)(p + (is32 ? 16 : 24));
  if (flags & 2) trays[slot].icon = picture(getp(p, is32 ? 5 : 4));
  if (flags & 4 && size > tip) { u16 w[128] = {0}; u32 room = (size - tip) / 2; memcpy(w, p + tip, (room > 127 ? 127 : room) * 2); char *t = dup8(w); strlcpy(trays[slot].tip, t, sizeof trays[slot].tip); free(t); }
  Surface *s = trays[slot].icon; mac_tray((int)slot, s ? s->px : NULL, s ? s->w : 0, s ? s->h : 0, trays[slot].tip, 0); return 1;
} static u32 WIN ChangeWindowMessageFilterEx_(H h, u32 msg, u32 how, void *p) { return 1; } static void WIN mouse_event_(u32 fl, u32 x, u32 y, u32 data, u64 extra) {} // no icons beside the clock. Programs may not move the mouse
static u32 WIN CLSIDFromProgID_(const u16 *name, void *out) { memset(out, 0, 16); return 0x800401F3; }
static u32 WIN RegisterApplicationRestart_(const u16 *cmd, u32 fl) { return 0; } static u32 WIN UnregisterApplicationRestart_(void) { return 0; } static u32 WIN GetApplicationRestartSettings_(H p, u16 *cmd, u32 *n, u32 *fl) { return 0x80070490; }
static u32 WIN GetProductInfo_(u32 a, u32 b, u32 c, u32 d, u32 *kind) { *kind = 0x30; return 1; }
static H WIN FindFirstStreamW_(const u16 *path, u32 level, void *out, u32 fl) { last_error = 38; return INVALID; } // Mac files have no other streams
static u32 WIN AssocQueryStringW_(u32 fl, u32 what, const u16 *name, const u16 *extra, u16 *out, u32 *n) { return 0x80070483; } // no program belongs to any kind of file
static u8 *WIN ImageNtHeader_(u8 *base) { return base && !memcmp(base, "MZ", 2) && *(u32 *)(base + 60) < 0x100000 && !memcmp(base + *(u32 *)(base + 60), "PE\0", 4) ? base + *(u32 *)(base + 60) : NULL; }

// ---------- checksums ----------
typedef struct { u32 magic; int kind; union { CC_MD5_CTX md5; CC_SHA1_CTX sha1; CC_SHA256_CTX sha256; CC_SHA512_CTX sha512; }; } Sum;
static const struct { const char *name; u32 size; } sums[] = {{"MD5", 16}, {"SHA1", 20}, {"SHA256", 32}, {"SHA384", 48}, {"SHA512", 64}};
static Sum *sum(H h) { return h && mem_size(h) >= sizeof(Sum) && ((Sum *)h)->magic == 0x53554D21 ? h : NULL; }
static u32 WIN BCryptOpenAlgorithmProvider_(void *alg, const u16 *id, const u16 *who, u32 fl) { char *n = dup8(id); u32 r = 0xC0000225; if (!fl) for (int i = 0; i < 5; i++) if (!strcasecmp(n, sums[i].name)) { putp(alg, 0, (u64)i + 1); r = 0; } free(n); return r; } // shortcut: only these five, without a key
static u32 WIN BCryptCloseAlgorithmProvider_(H alg, u32 fl) { return 0; }
static u32 WIN BCryptGenRandom_(H alg, u8 *out, u32 n, u32 fl) { if (!alg && !(fl & 2)) return 0xC0000008; if (!out && n) return 0xC000000D; arc4random_buf(out, n); return 0; } // 2: the system's own source
static u32 WIN BCryptGetProperty_(H alg, const u16 *name, u8 *out, u32 cap, u32 *got, u32 fl) { u64 i = (u64)alg - 1; if (i > 4) return 0xC0000008; char *n = dup8(name); u32 v = !strcmp(n, "ObjectLength") ? 64 : !strcmp(n, "HashDigestLength") ? sums[i].size : 0; free(n); if (!v) return 0xC00000BB; *got = 4; if (!out) return 0; if (cap < 4) return 0xC0000023; memcpy(out, &v, 4); return 0; }
static u32 WIN BCryptCreateHash_(H alg, void *out, void *room, u32 nroom, const void *key, u32 nkey, u32 fl) {
  u64 i = (u64)alg - 1; if (i > 4) return 0xC0000008; if (nkey) return 0xC00000BB; Sum *s = need(mem_alloc(sizeof *s, 1)); s->magic = 0x53554D21; s->kind = (int)i;
  switch (i) { case 0: CC_MD5_Init(&s->md5); break; case 1: CC_SHA1_Init(&s->sha1); break; case 2: CC_SHA256_Init(&s->sha256); break; case 3: CC_SHA384_Init(&s->sha512); break; case 4: CC_SHA512_Init(&s->sha512); break; } putp(out, 0, (u64)s); return 0;
}
static u32 WIN BCryptHashData_(H h, const void *p, u32 n, u32 fl) { Sum *s = sum(h); if (!s) return 0xC0000008; switch (s->kind) { case 0: CC_MD5_Update(&s->md5, p, n); break; case 1: CC_SHA1_Update(&s->sha1, p, n); break; case 2: CC_SHA256_Update(&s->sha256, p, n); break; case 3: CC_SHA384_Update(&s->sha512, p, n); break; case 4: CC_SHA512_Update(&s->sha512, p, n); break; } return 0; }
static u32 WIN BCryptFinishHash_(H h, u8 *out, u32 n, u32 fl) { Sum *s = sum(h); if (!s) return 0xC0000008; if (n != sums[s->kind].size) return 0xC000000D; switch (s->kind) { case 0: CC_MD5_Final(out, &s->md5); break; case 1: CC_SHA1_Final(out, &s->sha1); break; case 2: CC_SHA256_Final(out, &s->sha256); break; case 3: CC_SHA384_Final(out, &s->sha512); break; case 4: CC_SHA512_Final(out, &s->sha512); break; } return 0; }
static u32 WIN BCryptDestroyHash_(H h) { Sum *s = sum(h); if (!s) return 0xC0000008; s->magic = 0; mem_free(s); return 0; }

// The same checksums under their older names.
static int older(u32 alg) { return alg == 0x8003 ? 0 : alg == 0x8004 ? 1 : alg >= 0x800C && alg <= 0x800E ? (int)alg - 0x800A : -1; }
static u32 WIN CryptAcquireContextW_(void *out, const u16 *box, const u16 *who, u32 type, u32 fl) { putp(out, 0, 1); return 1; } static u32 WIN CryptReleaseContext_(H p, u32 fl) { return 1; }
static u32 WIN CryptCreateHash_(H p, u32 alg, H key, u32 fl, void *out) { int i = older(alg); if (i < 0 || key) return fail(0x80090008); return !BCryptCreateHash_((H)(u64)(i + 1), out, NULL, 0, NULL, 0, 0); }
static u32 WIN CryptHashData_(H h, const void *p, u32 n, u32 fl) { return BCryptHashData_(h, p, n, 0) ? fail(6) : 1; } static u32 WIN CryptDestroyHash_(H h) { return BCryptDestroyHash_(h) ? fail(6) : 1; }
static u32 WIN CryptGetHashParam_(H h, u32 what, u8 *out, u32 *n, u32 fl) { // 1 kind, 2 the checksum, 4 its size
  Sum *s = sum(h); if (!s) return fail(6); u32 size = what == 2 ? sums[s->kind].size : 4, cap = *n, v = what == 1 ? s->kind < 2 ? 0x8003 + (u32)s->kind : 0x800A + (u32)s->kind : sums[s->kind].size; if (what != 1 && what != 2 && what != 4) return fail(0x8009000A); *n = size; if (!out) return 1; if (cap < size) return fail(234);
  if (what != 2) { memcpy(out, &v, 4); return 1; } Sum *c = need(mem_alloc(sizeof *c, 0)); memcpy(c, s, sizeof *c); BCryptFinishHash_(c, out, size, 0); mem_free(c); return 1; // from a copy, because programs may ask twice
}

// ---------- web addresses ----------
static const char URL[] = "ipiipiwpipipipi"; // size, then text and length of: scheme (and its number), host (and port), user, password, path, the rest
static u32 WIN InternetCrackUrlW_(const u16 *url, u32 n, u32 fl, void *c) { // shortcut: it does not decode %20 and the like
  if (!n) n = (u32)wlen(url); u32 i = 0, at[6] = {0}, len[6] = {0}, port = 0, end = n; while (i < n && (iswalnum(url[i]) || url[i] == '+' || url[i] == '-' || url[i] == '.')) i++; if (!i || i >= n || url[i] != ':') return fail(12006);
  static const struct { const char *name; u32 kind, port, host; } known[] = {{"ftp", 1, 21, 1}, {"http", 3, 80, 1}, {"https", 4, 443, 1}, {"file", 5, 0, 1}, {"mailto", 7, 0, 0}}; u32 kind = ~0u, host = 0; char name[16] = ""; for (u32 k = 0; k < i && i < 16; k++) name[k] = (char)url[k]; for (int k = 0; k < 5; k++) if (!strcasecmp(name, known[k].name)) { kind = known[k].kind; port = known[k].port; host = known[k].host; }
  len[0] = i++; int slashes = i + 1 < n && url[i] == '/' && url[i + 1] == '/'; if (host && !slashes) return fail(12005);
  if (slashes) { // user:password@host:port
    i += 2; u32 e = i, a = 0; while (e < n && url[e] != '/' && url[e] != '?' && url[e] != '#') { if (url[e] == '@') a = e; e++; } if (a) { at[2] = i; len[2] = a - i; for (u32 k = i; k < a; k++) if (url[k] == ':') { len[2] = k - i; at[3] = k + 1; len[3] = a - k - 1; break; } i = a + 1; }
    at[1] = i; len[1] = e - i; u32 from = i; if (i < e && url[i] == '[') while (from < e && url[from] != ']') from++; for (u32 k = from; k < e; k++) if (url[k] == ':') { len[1] = k - i; if (k + 1 < e) port = 0; for (u32 j = k + 1; j < e; j++) { if (url[j] < '0' || url[j] > '9' || (port = port * 10 + url[j] - '0') > 65535) return fail(12005); } break; } if (host && kind != 5 && !len[1]) return fail(12005); i = e; }
  at[4] = i; int apart = get(c, URL, 13) || (u32)get(c, URL, 14); for (u32 k = i; apart && k < n; k++) if (url[k] == '?' || url[k] == '#') { end = k; break; } len[4] = end - i; at[5] = end; len[5] = n - end;
  static const u8 text[] = {1, 4, 7, 9, 11, 13}, size[] = {2, 5, 8, 10, 12, 14}; u32 good = 1;
  for (int k = 0; k < 6; k++) { u16 *to = (u16 *)get(c, URL, text[k]); u32 cap = (u32)get(c, URL, size[k]); if (!cap) continue; if (!to) set(c, URL, text[k], (u64)(url + at[k])); else if (cap <= len[k]) { good = 0; set(c, URL, size[k], len[k] + 1); continue; } else { memcpy(to, url + at[k], len[k] * 2); to[len[k]] = 0; } set(c, URL, size[k], len[k]); }
  set(c, URL, 3, kind); set(c, URL, 6, port); return good ? 1 : fail(122);
}
static u32 WIN PathCreateFromUrlW_(const u16 *url, u16 *out, u32 *n, u32 fl) { // file:///C:/a%20b
  char *a = dup8(url), *p = a, *o = a; if (strncasecmp(a, "file:", 5)) { free(a); return 0x80070057; } p += 5; if (p[0] == '/' && p[1] == '/') { p += 2; if (!strncasecmp(p, "localhost/", 10)) p += 9; if (*p != '/') p -= 2; } if (*p == '/' && p[1] && (p[2] == ':' || p[2] == '|')) p++;
  for (; *p; p++, o++) { u32 v; if (*p == '%' && isxdigit(p[1]) && isxdigit(p[2]) && sscanf(p + 1, "%2x", &v) == 1 && v) { *o = (char)v; p += 2; } else *o = *p == '/' ? '\\' : *p == '|' ? ':' : *p; } *o = 0; u16 *w = dup16(a); u32 k = (u32)wlen(w), cap = *n; free(a); *n = k < cap ? k : k + 1; if (k < cap) memcpy(out, w, k * 2 + 2); free(w); return k < cap ? 0 : 0x80004003;
}
static u32 WIN IsTextUnicode_(const u8 *p, i32 n, u32 *tests) { // whether it looks like UTF-16. shortcut: only a mark at the start and the zeros of plain letters count
  u32 r = 0; i32 zeros = 0, pairs = n / 2; if (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) r |= 8; if (n >= 2 && p[0] == 0xFE && p[1] == 0xFF) r |= 0x80; for (i32 i = 0; i + 1 < n; i += 2) if (p[i] && !p[i + 1]) zeros++; if (pairs && zeros == pairs) r |= 1; if (pairs && zeros * 2 > pairs) r |= 2; if (n & 1) r |= 0x200; if (zeros) r |= 0x1000;
  if (tests) { u32 want = *tests; *tests = r &= want; } return !(r & 0x200) && r & 0xB;
}

// ---------- dates and times as text, the American way ----------
static i32 give_text(const char *t, u16 *out, i32 cap) { u16 *w = dup16(t); i32 n = (i32)wlen(w) + 1; if (cap && n > cap) { free(w); return (i32)fail(122); } if (cap) memcpy(out, w, (size_t)n * 2); free(w); return n; }
static i32 format_date(const u16 *st, const u16 *format, const char *usual, u16 *out, i32 cap) { // st: year, month, weekday, day, hour, minute, second, millisecond
  static const char *const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"}, *const months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
  u16 now[8]; if (!st) { time_t t = time(NULL); struct tm m; localtime_r(&t, &m); u16 v[] = {(u16)(m.tm_year + 1900), (u16)(m.tm_mon + 1), (u16)m.tm_wday, (u16)m.tm_mday, (u16)m.tm_hour, (u16)m.tm_min, (u16)m.tm_sec, 0}; memcpy(now, v, 16); st = now; }
  if (st[1] < 1 || st[1] > 12 || st[2] > 6 || st[3] < 1 || st[3] > 31 || st[4] > 23 || st[5] > 59 || st[6] > 59) return (i32)fail(87);
  char *f = format ? dup8(format) : strdup(usual), t[1024]; size_t n = 0; int quoted = 0;
  for (const char *c = f; *c && n < sizeof t - 32;) {
    if (*c == '\'') { if (c[1] == '\'') { t[n++] = '\''; c += 2; } else { quoted = !quoted; c++; } continue; } int k = 1; while (c[k] == c[0]) k++; int v = -1; const char *word = NULL; if (quoted || !strchr("dMyhHmst", *c)) { t[n++] = *c++; continue; }
    switch (*c) {
      case 'd': if (k > 2) word = days[st[2]]; else v = st[3]; break; case 'M': if (k > 2) word = months[st[1] - 1]; else v = st[1]; break; case 'y': if (k > 2) { n += (size_t)snprintf(t + n, 8, "%04u", st[0]); c += k; continue; } v = st[0] % 100; break;
      case 'h': v = st[4] % 12 ? st[4] % 12 : 12; break; case 'H': v = st[4]; break; case 'm': v = st[5]; break; case 's': v = st[6]; break; case 't': n += (size_t)snprintf(t + n, 4, "%.*s", k > 1 ? 2 : 1, st[4] < 12 ? "AM" : "PM"); break; }
    if (word) n += (size_t)snprintf(t + n, 12, "%.*s", k == 3 ? 3 : 20, word); else if (v >= 0) n += (size_t)snprintf(t + n, 12, k > 1 ? "%02d" : "%d", v); c += k;
  }
  t[n] = 0; free(f); return give_text(t, out, cap);
}
static i32 WIN GetDateFormatW_(u32 lang, u32 fl, const u16 *st, const u16 *f, u16 *out, i32 cap) { return format_date(st, f, fl & 2 ? "dddd, MMMM d, yyyy" : "M/d/yyyy", out, cap); }
static i32 WIN GetTimeFormatW_(u32 lang, u32 fl, const u16 *st, const u16 *f, u16 *out, i32 cap) { char t[24]; snprintf(t, sizeof t, "%s%s%s%s", fl & 8 ? "H" : "h", fl & 1 ? "" : ":mm", fl & 3 ? "" : ":ss", fl & 12 ? "" : " tt"); return format_date(st, f, t, out, cap); }
static i32 WIN GetDateFormatEx_(const u16 *lang, u32 fl, const u16 *st, const u16 *f, u16 *out, i32 cap, const u16 *cal) { return GetDateFormatW_(0, fl, st, f, out, cap); } static i32 WIN GetTimeFormatEx_(const u16 *lang, u32 fl, const u16 *st, const u16 *f, u16 *out, i32 cap) { return GetTimeFormatW_(0, fl, st, f, out, cap); }

// ---------- paths and colors ----------
static u32 WIN PathIsNetworkPathW_(const u16 *p) { return p && p[0] == '\\' && p[1] == '\\'; }
static u16 *last_part(u16 *p) { u16 *r = p; for (; *p; p++) if ((*p == '\\' || *p == '/' || *p == ':') && p[1] && p[1] != '\\' && p[1] != '/') r = p + 1; return r; }
static void WIN PathStripPathW_(u16 *p) { u16 *n = last_part(p); memmove(p, n, (wlen(n) + 1) * 2); }
static void WIN PathRemoveExtensionW_(u16 *p) { u16 *dot = NULL; for (; *p; p++) if (*p == '.') dot = p; else if (*p == '\\' || *p == ' ') dot = NULL; if (dot) *dot = 0; }
static u32 WIN PathIsRelativeW_(const u16 *p) { return !p || !*p || (*p != '\\' && p[1] != ':'); } static i32 WIN PathGetDriveNumberW_(const u16 *p) { u16 c = p && *p && p[1] == ':' ? *p | 32 : 0; return c >= 'a' && c <= 'z' ? c - 'a' : -1; }
static u32 WIN PathCanonicalizeW_(u16 *out, const u16 *p) { // takes "." and ".." out. The result has at most 259 letters
  u16 t[260]; u32 n = 0, root = 0; if (!out || !p) return fail(87); if (p[0] && p[1] == ':') { t[n++] = p[0]; t[n++] = ':'; p += 2; } if (*p == '\\') { t[n++] = '\\'; p++; if (*p == '\\') { t[n++] = '\\'; p++; } } root = n;
  while (*p) { u32 k = 0; while (p[k] && p[k] != '\\') k++; int more = p[k] != 0; if (k == 2 && p[0] == '.' && p[1] == '.') { if (n > root) n--; while (n > root && t[n - 1] != '\\') n--; } else if (!(k == 1 && *p == '.')) { if (n + k + 1 >= 260) return fail(206); memcpy(t + n, p, k * 2); n += k; if (more) t[n++] = '\\'; } p += k + (u32)more; if (!*p && n > root && t[n - 1] == '\\' && !more) n--; }
  if (!n) t[n++] = '\\'; memcpy(out, t, n * 2); out[n] = 0; return 1;
}
static u32 WIN PathCompactPathExW_(u16 *out, const u16 *p, u32 cap, u32 fl) { // the end of a path matters most, so the start becomes "..."
  u32 n = (u32)wlen(p); if (!cap) return 0; if (n < cap) { memcpy(out, p, (n + 1) * 2); return 1; } const u16 *name = last_part((u16 *)p); u32 k = (u32)wlen(name), dots = cap > 4 ? 3 : cap - 1; for (u32 i = 0; i < dots; i++) out[i] = '.'; if (k + 1 + dots < cap) { name--; k++; } u32 room = cap - 1 - dots; if (k > room) k = room; memcpy(out + dots, name, k * 2); out[dots + k] = 0; return 1;
}
static u16 small_letter(u16 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int matches(const u16 *t, const u16 *p, const u16 *end) { // * and ? stand for any letters. Going back only to the last * keeps it fast
  const u16 *star = NULL, *from = NULL; while (*t) { if (p < end && *p == '*') { star = ++p; from = t; } else if (p < end && (*p == '?' || small_letter(*p) == small_letter(*t))) { p++; t++; } else if (star) { p = star; t = ++from; } else return 0; } while (p < end && *p == '*') p++; return p == end;
}
static u32 WIN PathMatchSpecW_(const u16 *t, const u16 *p) { while (*p) { while (*p == ' ') p++; const u16 *e = p; while (*e && *e != ';') e++; if (matches(t, p, e)) return 1; p = *e ? e + 1 : e; } return 0; }
static void WIN ColorRGBToHLS_(u32 c, u16 *h, u16 *l, u16 *s) { // each from 0 to 240
  double r = (c & 255) / 255.0, g = (c >> 8 & 255) / 255.0, b = (c >> 16 & 255) / 255.0, hi = fmax(r, fmax(g, b)), lo = fmin(r, fmin(g, b)), d = hi - lo, L = (hi + lo) / 2; *l = (u16)lround(L * 240); if (d == 0) { *s = 0; *h = 160; return; }
  *s = (u16)lround(240 * d / (L <= 0.5 ? hi + lo : 2 - hi - lo)); double a = hi == r ? (g - b) / d : hi == g ? 2 + (b - r) / d : 4 + (r - g) / d; if (a < 0) a += 6; *h = (u16)(lround(a * 40) % 240);
}
static double part(double p, double q, double t) { if (t < 0) t += 1; if (t > 1) t -= 1; return t < 1 / 6.0 ? p + (q - p) * 6 * t : t < 0.5 ? q : t < 2 / 3.0 ? p + (q - p) * (2 / 3.0 - t) * 6 : p; }
static u32 WIN ColorHLSToRGB_(u16 h, u16 l, u16 s) { double L = l / 240.0, S = s / 240.0, A = h / 240.0, q = L <= 0.5 ? L * (1 + S) : L + S - L * S, p = 2 * L - q; if (!s) p = q = L; u32 r = (u32)lround(255 * part(p, q, A + 1 / 3.0)), g = (u32)lround(255 * part(p, q, A)), b = (u32)lround(255 * part(p, q, A - 1 / 3.0)); return (r > 255 ? 255 : r) | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b) << 16; }

static u32 WIN ColorAdjustLuma_(u32 c, i32 by, u32 scale) { u16 h, l, s; ColorRGBToHLS_(c, &h, &l, &s); i32 v = l + (scale ? (by > 0 ? 240 - l : l) * by / 1000 : by * 240 / 1000); return ColorHLSToRGB_(h, (u16)(v < 0 ? 0 : v > 240 ? 240 : v), s); } // by: thousandths

// ---------- the keyboard ----------
static const u8 scan_keys[89] = {0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 0xBD, 0xBB, 8, 9, 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', 0xDB, 0xDD, 13, 17, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', 0xBA, 0xDE, 0xC0, 16, 0xDC, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', 0xBC, 0xBE, 0xBF, 0xA1, 0x6A, 18, 32, 20, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 0x90, 0x91, 36, 38, 33, 0x6D, 37, 12, 39, 0x6B, 35, 40, 34, 45, 46, 0, 0, 0, 122, 123};
static u32 WIN MapVirtualKeyW_(u32 k, u32 how) {
  if (how == 1 || how == 3) return k < 89 ? scan_keys[k] : 0; if (how == 0 || how == 4) { for (u32 i = 1; i < 89; i++) if (scan_keys[i] == k) return i; return 0; } if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z') || k == 8 || k == 9 || k == 13 || k == 27 || k == 32) return k;
  static const u8 marks[][2] = {{0xBA, ';'}, {0xBB, '='}, {0xBC, ','}, {0xBD, '-'}, {0xBE, '.'}, {0xBF, '/'}, {0xC0, '`'}, {0xDB, '['}, {0xDC, '\\'}, {0xDD, ']'}, {0xDE, '\''}, {0x6A, '*'}, {0x6B, '+'}, {0x6D, '-'}, {0x6E, '.'}, {0x6F, '/'}}; for (size_t i = 0; i < sizeof marks / 2; i++) if (marks[i][0] == k) return marks[i][1]; return k >= 0x60 && k <= 0x69 ? k - 0x30 : 0;
}
static u32 WIN ToAscii_(u32 k, u32 scan, const u8 *held, u16 *out, u32 fl) { // the letter that a key makes on an American keyboard
  int shift = held && held[16] & 128, ctrl = held && held[17] & 128, caps = held && held[20] & 1; u32 c = MapVirtualKeyW_(k, 2); if (!c) return 0; if (c >= 'A' && c <= 'Z') { *out = (u16)(ctrl ? c - 64 : shift != caps ? c : c + 32); return 1; } if (ctrl && c > 32) return 0;
  static const char from[] = "1234567890-=[]\\;',./`", to[] = "!@#$%^&*()_+{}|:\"<>?~"; const char *at = shift && k < 0x60 + (k > 0xB0) * 256 ? strchr(from, (int)c) : NULL; *out = (u16)(at ? to[at - from] : (char)c); return 1;
}
static u32 WIN IsCharAlphaW_(u16 c) { return iswalpha(c) != 0; } static u32 WIN IsCharAlphaNumericW_(u16 c) { return iswalnum(c) != 0; } static u32 WIN IsCharLowerW_(u16 c) { return iswlower(c) != 0; } static u32 WIN IsCharUpperW_(u16 c) { return iswupper(c) != 0; }
static u32 WIN MapVirtualKeyExW_(u32 k, u32 how, H layout) { return MapVirtualKeyW_(k, how); } static u64 WIN GetKeyboardLayout_(u32 thread) { return 0x04090409; }
static void WIN NotifyWinEvent_(u32 what, H h, i32 object, i32 child) { } // for screen readers. shortcut: nobody hears it
static u32 WIN PtInRect_(const Box *b, i64 point) { i32 x = (i32)point, y = (i32)(point >> 32); return x >= b->l && x < b->r && y >= b->t && y < b->b; }

static u32 sid_text(const u8 *sid, char *out) {
  u64 authority = 0; for (int i = 0; i < 6; i++) authority = authority << 8 | sid[2 + i];
  int n = sprintf(out, "S-%u-%llu", sid[0], (unsigned long long)authority); for (int i = 0; i < sid[1] && i < 15; i++) { u32 v; memcpy(&v, sid + 8 + 4 * i, 4); n += sprintf(out + n, "-%u", v); }
  return (u32)n + 1;
}
static u32 WIN ConvertSidToStringSidA_(const u8 *sid, void *out) { char t[200]; u32 n = sid_text(sid, t); char *a = need(mem_alloc(n, 0)); memcpy(a, t, n); putp(out, 0, (u64)a); return 1; }
static u32 WIN ConvertSidToStringSidW_(const u8 *sid, void *out) { char t[200]; u32 n = sid_text(sid, t); u16 *w = need(mem_alloc(n * 2ull, 0)); for (u32 i = 0; i < n; i++) w[i] = (u8)t[i]; putp(out, 0, (u64)w); return 1; }
static u32 WIN ProcessPrng_(void *out, u64 n) { arc4random_buf(out, n); return 1; }

static i32 WIN UuidCreate_(u8 *out) { arc4random_buf(out, 16); out[7] = (out[7] & 15) | 0x40; out[8] = (out[8] & 63) | 0x80; return 0; } // a random one, version 4
static void uuid_text(const u8 *u, char *t) { uint32_t a; uint16_t b, c; memcpy(&a, u, 4); memcpy(&b, u + 4, 2); memcpy(&c, u + 6, 2); snprintf(t, 37, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", a, b, c, u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]); }
static i32 WIN UuidToStringA_(const u8 *u, void *out) { char *t = need(mem_alloc(37, 1)); uuid_text(u, t); putp(out, 0, (u64)t); return 0; }
static i32 WIN UuidToStringW_(const u8 *u, void *out) { char t[37]; uuid_text(u, t); u16 *w = need(mem_alloc(74, 1)); for (int i = 0; i < 36; i++) w[i] = (u8)t[i]; putp(out, 0, (u64)w); return 0; }
static i32 WIN RpcStringFreeA_(void *held) { u64 p = getp(held, 0); if (p) mem_free((void *)p); putp(held, 0, 0); return 0; }
static i32 WIN RpcStringFreeW_(void *held) { return RpcStringFreeA_(held); }
#define F(n) {#n, (void *)n##_, #n "_"}
#define SAME(n) {#n "A", (void *)n##W_, #n "W_"}, {#n "W", (void *)n##W_, #n "W_"}
static u32 WIN SystemFunction036_(void *out, u32 n) { arc4random_buf(out, n); return 1; } // advapi32's RtlGenRandom
const Export small_exports[] = {
  F(ConvertSidToStringSidA), F(ConvertSidToStringSidW), F(ProcessPrng), F(UuidCreate), F(UuidToStringA), F(UuidToStringW), F(RpcStringFreeA), F(RpcStringFreeW), F(SystemFunction036),
  F(DrawThemeBackground), F(DrawThemeParentBackground), F(DrawThemeTextEx), F(GetThemeBackgroundContentRect), F(GetThemeColor), F(GetThemeFont), F(GetThemePartSize), F(GetThemeTransitionDuration), F(BeginBufferedAnimation), F(EndBufferedAnimation), F(BufferedPaintRenderAnimation),
  F(ImmEscapeW), F(ImmGetCompositionStringW), F(ImmSetCompositionStringW), F(ImmSetCandidateWindow), F(ImmSetCompositionFontW), F(ImmSetCompositionWindow), F(CheckTokenMembership), F(ConvertStringSecurityDescriptorToSecurityDescriptorW), F(GetSidSubAuthority), F(GetSidSubAuthorityCount),
  F(CertFindCertificateInStore), F(CertGetCertificateContextProperty), F(CertGetNameStringW), F(CertNameToStrW), F(CryptMsgClose), F(CryptMsgGetParam), F(IsNetworkAlive), F(IsDestinationReachableW), F(Shell_NotifyIconW), F(Shell_NotifyIconGetRect), F(ChangeWindowMessageFilterEx), F(mouse_event), F(CLSIDFromProgID),
  F(CryptAcquireContextW), F(CryptReleaseContext), F(CryptCreateHash), F(CryptHashData), F(CryptDestroyHash), F(CryptGetHashParam), F(InternetCrackUrlW), F(PathCreateFromUrlW), F(IsTextUnicode), F(ToAscii), F(IsCharAlphaW), F(IsCharAlphaNumericW), F(IsCharLowerW), F(IsCharUpperW),
  F(OpenThemeData), F(ShouldAppsUseDarkMode), F(AllowDarkModeForWindow), F(IsDarkModeAllowedForWindow), F(SetPreferredAppMode), F(FlushMenuThemes), F(RefreshImmersiveColorPolicyState), F(CloseThemeData), F(SetWindowTheme), F(EnableThemeDialogTexture), F(IsThemeActive), {"IsAppThemed", (void *)IsThemeActive_, "IsThemeActive_"}, F(BufferedPaintStopAllAnimations), F(DwmGetColorizationColor), F(DwmSetWindowAttribute), F(SetWindowCompositionAttribute), F(DwmIsCompositionEnabled), F(ImmGetContext), F(ImmReleaseContext), F(ImmNotifyIME),
  F(WinVerifyTrust), F(CryptQueryObject), F(AllocateAndInitializeSid), F(FreeSid), F(RegisterApplicationRestart), F(UnregisterApplicationRestart), F(GetApplicationRestartSettings), F(GetProductInfo), F(ImageNtHeader), F(FindFirstStreamW), F(AssocQueryStringW),
  F(BCryptOpenAlgorithmProvider), F(BCryptGenRandom), F(BCryptCloseAlgorithmProvider), F(BCryptGetProperty), F(BCryptCreateHash), F(BCryptHashData), F(BCryptFinishHash), F(BCryptDestroyHash), F(GetDateFormatW), F(GetTimeFormatW), F(GetDateFormatEx), F(GetTimeFormatEx),
  F(PathIsNetworkPathW), F(PathMatchSpecW), F(PathStripPathW), F(PathRemoveExtensionW), F(PathIsRelativeW), F(PathGetDriveNumberW), F(PathCompactPathExW), F(PathCanonicalizeW), F(ColorRGBToHLS), F(ColorHLSToRGB), F(ColorAdjustLuma), SAME(MapVirtualKey), F(MapVirtualKeyExW), F(GetKeyboardLayout), F(PtInRect), F(NotifyWinEvent), {NULL, NULL, NULL}};
