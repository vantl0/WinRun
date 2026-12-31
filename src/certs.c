// Certificates. Whether one is to be trusted is the Mac's answer (Security framework), asked without the network, so nothing
// here looks up whether a certificate was taken back. Certificates that a program brings along help to build the chain; they
// are never what trust starts from. Stores are in memory only.
#include "engine.h"
#ifndef SIGNATURES
#include <Security/Security.h>
#endif

#define STORE 0x53747265u
typedef struct { u32 magic, n; u8 **v; } Store;
static pthread_mutex_t stores = PTHREAD_MUTEX_INITIALIZER;
static Store *store(H h) { Store *s = (Store *)h; return (u64)h > 0x10000 && s->magic == STORE ? s : NULL; }

// CERT_CONTEXT: encoding, bytes, length, decoded fields, store. shortcut: the decoded fields are all empty
static u8 *context(const u8 *der, u32 n, H in) {
  u8 *c = need(mem_alloc(5 * PSIZE + 256 + (u64)n, 1)), *info = c + 5 * PSIZE, *copy = info + 256; memcpy(copy, der, n);
  putp(c, 0, 1); putp(c, 1, (u64)copy); putp(c, 2, n); putp(c, 3, (u64)info); putp(c, 4, (u64)in); return c;
}
static SecCertificateRef certificate(const u8 *der, u32 n) { // NULL when the bytes are not one
  CFDataRef d = CFDataCreate(NULL, der, n); SecCertificateRef c = SecCertificateCreateWithData(NULL, d); CFRelease(d); return c;
}
static const u8 *bytes_of(const u8 *c) { return (const u8 *)getp(c, 1); }
static u32 length_of(const u8 *c) { return (u32)getp(c, 2); }

static u8 *WIN CertCreateCertificateContext_(u32 encoding, const u8 *der, u32 n) {
  SecCertificateRef c = der && n && n < 1u << 20 ? certificate(der, n) : NULL; if (!c) { last_error = 0x8009310B; return NULL; } // bad encoding
  CFRelease(c); return context(der, n, NULL);
}
static u32 WIN CertFreeCertificateContext_(void *c) { if (c) mem_free(c); return 1; }
static H WIN CertOpenStore_(const char *provider, u32 encoding, H crypt, u32 flags, const void *para) {
  if ((u64)provider != 2 && ((u64)provider <= 0xFFFF || strcmp(provider, "Memory"))) { last_error = 50; return NULL; }
  Store *s = need(mem_alloc(sizeof *s, 1)); s->magic = STORE; return s;
}
static u32 WIN CertCloseStore_(H h, u32 flags) {
  Store *s = store(h); if (!s) return 1;
  for (u32 i = 0; i < s->n; i++) mem_free(s->v[i]);
  free(s->v); s->magic = 0; mem_free(s); return 1;
}
static u32 WIN CertAddCertificateContextToStore_(H h, const u8 *c, u32 how, u8 **out) {
  if (out) *out = NULL;
  if (!c || (h && !store(h))) return fail(87);
  Store *s = h ? store(h) : NULL; u8 *kept = NULL; pthread_mutex_lock(&stores);
  for (u32 i = 0; s && how != 4 && i < s->n; i++) if (length_of(s->v[i]) == length_of(c) && !memcmp(bytes_of(s->v[i]), bytes_of(c), length_of(c))) { // 4: add even if there
    if (how == 1) { pthread_mutex_unlock(&stores); return fail(0x80092005); }
    kept = s->v[i]; break;
  }
  if (s && !kept) { s->v = need(realloc(s->v, (s->n + 1) * sizeof *s->v)); kept = s->v[s->n++] = context(bytes_of(c), length_of(c), h); }
  if (out) *out = context(bytes_of(c), length_of(c), h);
  pthread_mutex_unlock(&stores); return 1;
}

static int self_issued(SecCertificateRef c) {
  CFDataRef a = SecCertificateCopyNormalizedSubjectSequence(c), b = SecCertificateCopyNormalizedIssuerSequence(c);
  int same = a && b && CFEqual(a, b); if (a) CFRelease(a); if (b) CFRelease(b); return same;
}
// The chain: CERT_CHAIN_CONTEXT, a table with its one CERT_SIMPLE_CHAIN, a table of elements and the elements, in one block.
static u32 WIN CertGetCertificateChain_(H engine, const u8 *leaf, const u64 *when, H more, const void *para, u32 flags, void *reserved, u8 **out) {
  if (!leaf || !out) return fail(87);
  *out = NULL;
  SecCertificateRef first = certificate(bytes_of(leaf), length_of(leaf)); if (!first) return fail(0x8009310B);
  CFMutableArrayRef given = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks); CFArrayAppendValue(given, first); CFRelease(first);
  pthread_mutex_lock(&stores);
  for (u32 i = 0; store(more) && i < store(more)->n; i++) { SecCertificateRef c = certificate(bytes_of(store(more)->v[i]), length_of(store(more)->v[i])); if (c) { CFArrayAppendValue(given, c); CFRelease(c); } }
  pthread_mutex_unlock(&stores);
  // The uses that the program asks the certificate to be good for. Only "a server's" can be checked here; any other is "not for that"
  u32 uses = 0, kind = 0, unmet = 0; const u8 *list = NULL; u32 size = 0; if (para) memcpy(&size, para, 4);
  if (size >= (is32 ? 16u : 32u)) { memcpy(&kind, (const u8 *)para + (is32 ? 4 : 8), 4); memcpy(&uses, (const u8 *)para + (is32 ? 8 : 16), 4); list = (const u8 *)getp((const u8 *)para + (is32 ? 12 : 24), 0); }
  u32 served = 0; for (u32 i = 0; list && i < uses; i++) served += !strcmp((const char *)getp(list, (int)i), "1.3.6.1.5.5.7.3.1");
  if (uses) unmet = kind == 1 ? !served : served != uses; // 1: any of them will do
  SecPolicyRef policy = uses && !unmet ? SecPolicyCreateSSL(true, NULL) : SecPolicyCreateBasicX509(); SecTrustRef trust = NULL; OSStatus made = SecTrustCreateWithCertificates(given, policy, &trust); CFRelease(policy); CFRelease(given);
  if (made || !trust || SecTrustSetNetworkFetchAllowed(trust, false)) { if (trust) CFRelease(trust); return fail(0x80092004); }
  if (when) { CFDateRef d = CFDateCreate(NULL, (double)*when / 1e7 - 11644473600.0 - kCFAbsoluteTimeIntervalSince1970); SecTrustSetVerifyDate(trust, d); CFRelease(d); }
  CFErrorRef why = NULL; int good = SecTrustEvaluateWithError(trust, &why);
  long code = why ? (long)CFErrorGetCode(why) : 0; if (why) CFRelease(why);
  // Anything that is not a plain yes is "untrusted root", with the reason added where Windows has a number for it
  u32 bad = good ? 0 : 0x20 | (code == errSecCertificateExpired || code == errSecCertificateNotValidYet ? 1 : 0) | (code == errSecCertificateRevoked ? 4 : 0);
  if (unmet) bad |= 0x10;
  u32 unchecked = flags & 0x70000000 ? 0x40 | 0x01000000 : 0; // asked whether it was taken back: not known, we are offline
  CFArrayRef chain = SecTrustCopyCertificateChain(trust); CFRelease(trust); CFIndex count = chain ? CFArrayGetCount(chain) : 0;
  if (!count) { if (chain) CFRelease(chain); return fail(0x80092004); }
  u32 n = (u32)count, head = is32 ? 56 : 72, simple = is32 ? 32 : 40, element = is32 ? 32 : 56;
  u8 *c = need(mem_alloc(head + PSIZE + simple + (u64)n * (PSIZE + element), 1)), *chains = c + head, *s = chains + PSIZE, *table = s + simple, *e = table + n * PSIZE;
  if (!good && !self_issued((SecCertificateRef)CFArrayGetValueAtIndex(chain, count - 1))) bad |= 0x10000; // the chain stops short
  u32 status[3] = {head, bad | unchecked, 0}; memcpy(c, status, 12); memcpy(c + 12, &(u32){1}, 4); putp(c + 16, 0, (u64)chains); putp(chains, 0, (u64)s);
  status[0] = simple; memcpy(s, status, 12); memcpy(s + 12, &n, 4); putp(s + 16, 0, (u64)table);
  for (u32 i = 0; i < n; i++, e += element) {
    SecCertificateRef one = (SecCertificateRef)CFArrayGetValueAtIndex(chain, i); CFDataRef der = SecCertificateCopyData(one);
    u32 size = element, own[2] = {(i == n - 1 ? bad & ~0x11u : 0) | (i == 0 ? bad & 0x11 : 0) | unchecked, self_issued(one) ? 8u : 0};
    memcpy(e, &size, 4); putp(e, 1, (u64)context(CFDataGetBytePtr(der), (u32)CFDataGetLength(der), NULL)); memcpy(e + 2 * PSIZE, own, 8); CFRelease(der);
    putp(table, (int)i, (u64)e);
  }
  CFRelease(chain); *out = c; return 1;
}
static void WIN CertFreeCertificateChain_(u8 *c) {
  if (!c) return;
  u8 *s = (u8 *)getp((const u8 *)getp(c + 16, 0), 0), *table = (u8 *)getp(s + 16, 0); u32 n; memcpy(&n, s + 12, 4);
  for (u32 i = 0; i < n; i++) mem_free((void *)getp((const u8 *)getp(table, (int)i), 1));
  mem_free(c);
}

#define F(n) {#n, (void *)n##_, #n "_"}
const Export cert_exports[] = {F(CertCreateCertificateContext), F(CertFreeCertificateContext), F(CertOpenStore), F(CertCloseStore), F(CertAddCertificateContextToStore),
  F(CertGetCertificateChain), F(CertFreeCertificateChain), {NULL, NULL, NULL}};
