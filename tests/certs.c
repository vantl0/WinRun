// Certificates and random numbers. test.sh puts self.der (a certificate that signed itself) and root.der (one that the Mac
// trusts) beside the program.
#include "check.h"
typedef struct { u32 type; unsigned char *der; u32 len; void *info; H store; } Cert;
typedef struct { u32 size; Cert *cert; u32 error, info; void *revoked, *issued, *use, *text; } Element;
typedef struct { u32 size, error, info, n; Element **element; void *list; int fresh; u32 time; } Simple;
typedef struct { u32 size, error, info, n; Simple **chain; u32 lower; void *lower_list; int fresh; u32 time, flags; unsigned char id[16]; } Chain;
typedef struct { u32 size; struct { u32 any; struct { u32 n; const char **ids; } use; } match; } Para; // what the certificate is to be used for
API H CertOpenStore(const char *, u32, H, u32, const void *); API int CertCloseStore(H, u32);
API Cert *CertCreateCertificateContext(u32, const unsigned char *, u32); API int CertFreeCertificateContext(Cert *); API int CertAddCertificateContextToStore(H, const Cert *, u32, Cert **);
API int CertGetCertificateChain(H, const Cert *, const void *, H, const void *, u32, void *, Chain **); API void CertFreeCertificateChain(Chain *);
API int BCryptGenRandom(H, unsigned char *, u32, u32); API unsigned char SystemFunction036(void *, u32);

static Cert *load(const u16 *name) {
  static unsigned char b[8192]; u32 n = 0; H f = CreateFileW(name, 0x80000000, 1, 0, 3, 0, 0); CHECK(f != (H)-1 && ReadFile(f, b, sizeof b, &n, 0) && n); CloseHandle(f);
  return CertCreateCertificateContext(1, b, n);
}
static u32 errors(const Cert *c, H more, const void *when, u32 flags) { // what the chain says is wrong
  Chain *chain = 0; CHECK(CertGetCertificateChain(0, c, when, more, 0, flags, 0, &chain) && chain); if (!chain) return 0;
  CHECK(chain->size == sizeof *chain && chain->n == 1 && chain->chain[0]->n >= 1 && chain->chain[0]->element[0]->cert->len == c->len);
  u32 error = chain->error; CertFreeCertificateChain(chain); return error;
}

void start(void) {
  unsigned char junk[64]; for (int i = 0; i < 64; i++) junk[i] = (unsigned char)(i * 7);
  CHECK(!CertCreateCertificateContext(1, junk, sizeof junk) && GetLastError() == 0x8009310B);
  Cert *self = load(u"self.der"), *root = load(u"root.der"); CHECK(self && root && self->len && self->der[0] == 0x30);
  CHECK(errors(self, 0, 0, 0) & 0x20); // nobody vouches for it
  H store = CertOpenStore((const char *)2, 0, 0, 0, 0); Cert *kept = 0;
  CHECK(store && CertAddCertificateContextToStore(store, self, 1, &kept) && kept && kept != self && kept->len == self->len && kept->store == store);
  CHECK(!CertAddCertificateContextToStore(store, self, 1, 0) && GetLastError() == 0x80092005);
  CHECK(errors(self, store, 0, 0) & 0x20); // bringing it along does not make it trusted
  CHECK(errors(root, 0, 0, 0) == 0); CHECK(errors(root, store, 0, 0) == 0);
  const char *signs = "1.3.6.1.5.5.7.3.3", *serves = "1.3.6.1.5.5.7.3.1", *both[2] = {serves, signs}; Para para = {sizeof para, {0, {1, &signs}}};
  Chain *chain = 0; CHECK(CertGetCertificateChain(0, root, 0, 0, &para, 0, 0, &chain) && chain->error == 0x10); CertFreeCertificateChain(chain); // signing code: not checked, so not good for it
  para.match.use.n = 2; para.match.use.ids = both; CHECK(CertGetCertificateChain(0, root, 0, 0, &para, 0, 0, &chain) && chain->error & 0x10); CertFreeCertificateChain(chain);
  para.match.use.n = 1; para.match.use.ids = &serves; CHECK(CertGetCertificateChain(0, self, 0, 0, &para, 0, 0, &chain) && chain->error & 0x20); CertFreeCertificateChain(chain);
  para.match.use.n = 0; CHECK(CertGetCertificateChain(0, root, 0, 0, &para, 0, 0, &chain) && !chain->error); CertFreeCertificateChain(chain);
  CHECK(CertGetCertificateChain(0, root, 0, 0, 0, 0, 0, &chain) && chain->chain[0]->element[0]->info & 8 && !chain->chain[0]->element[0]->error); CertFreeCertificateChain(chain);
  CHECK(errors(root, 0, 0, 0x20000000) == (0x40 | 0x01000000)); // asked whether it was taken back: we do not know
  unsigned long long far = 210000000000000000ull; CHECK(errors(root, 0, &far, 0) & 0x20); // in the year 2266 it has run out
  CHECK(!CertOpenStore((const char *)10, 0, 0, 0, u"ROOT") && GetLastError() == 50);
  CertFreeCertificateContext(kept); CertFreeCertificateContext(self); CertFreeCertificateContext(root); CHECK(CertCloseStore(store, 0));

  unsigned char a[32] = {0}, b[32] = {0}; int differ = 0; CHECK(!BCryptGenRandom(0, a, 32, 2) && !BCryptGenRandom(0, b, 32, 2)); for (int i = 0; i < 32; i++) differ += a[i] != b[i]; CHECK(differ > 16);
  CHECK(BCryptGenRandom(0, a, 32, 0) == (int)0xC0000008);
  unsigned char z[34] = {0}; int some = 0; CHECK(SystemFunction036(z + 1, 32) == 1 && !z[0] && !z[33]); for (int i = 1; i <= 32; i++) some |= z[i]; CHECK(some);
  done("certs");
}
