// What WinRun does not have: printer drivers, talk between programs by DDE, screen readers, wininet, the newer print window,
// pages of a property sheet and a look into other threads. Each call fails the way Windows reports it, so a program can say so
// or go on without.
#include "engine.h"

#define NOT_DONE 0x80004001u
static u32 no(u32 error) { last_error = error; return 0; }
enum { NO_FILE = 2, BAD_HANDLE = 6, NOT_SUPPORTED = 50, NOT_HERE = 120, BAD_PRINTER = 1801, NO_CONNECTION = 12029, DDE_SYSTEM = 0x400F };

// ---------- printers: the list of them is empty ----------
static u32 WIN ClosePrinter_(H p) { return no(BAD_HANDLE); }
static i32 WIN DeviceCapabilitiesW_(const u16 *device, const u16 *port, u32 what, void *out, const void *mode) { last_error = BAD_PRINTER; return -1; }
static i32 WIN DocumentPropertiesW_(H window, H printer, const u16 *device, void *out, const void *in, u32 mode) { last_error = BAD_HANDLE; return -1; }
static u32 WIN EnumPrintersW_(u32 flags, const u16 *name, u32 level, void *out, u32 cap, u32 *needed, u32 *count) { if (needed) *needed = 0; if (count) *count = 0; return 1; }
static u32 WIN GetDefaultPrinterW_(u16 *out, u32 *n) { return no(NO_FILE); }
static u32 WIN GetPrinterW_(H p, u32 level, void *out, u32 cap, u32 *needed) { if (needed) *needed = 0; return no(BAD_HANDLE); }
static u32 WIN OpenPrinterW_(const u16 *name, void *out, const void *defaults) { if (out) putp(out, 0, 0); return no(BAD_PRINTER); }
static u32 WIN PrintDlgExW_(void *p) { return NOT_DONE; } // shortcut: only the older PrintDlg window prints

// ---------- DDE: there is nobody to talk to ----------
static u32 WIN DdeInitializeW_(u32 *id, void *call, u32 kind, u32 reserved) { return DDE_SYSTEM; }
static H WIN DdeConnect_(u32 id, H service, H topic, void *context) { return NULL; }
static H WIN DdeClientTransaction_(void *data, u32 n, H talk, H item, u32 format, u32 type, u32 wait, u32 *result) { if (result) *result = 0; return NULL; }
static H WIN DdeCreateStringHandleW_(u32 id, const u16 *s, i32 page) { return NULL; }
static u32 WIN DdeDisconnect_(H talk) { return 0; }
static u32 WIN DdeFreeDataHandle_(H data) { return 0; }
static u32 WIN DdeFreeStringHandle_(u32 id, H s) { return 0; }
static u32 WIN DdeUninitialize_(u32 id) { return 0; }
static u32 WIN UnpackDDElParam_(u32 message, u64 l, u64 *low, u64 *high) { if (low) putp(low, 0, 0); if (high) putp(high, 0, 0); return 0; }
static u64 WIN ReuseDDElParam_(u64 l, u32 from, u32 to, u64 low, u64 high) { return 0; }

// ---------- screen readers: none is listening, so what is told to them goes nowhere ----------
static u32 WIN UiaGetReservedNotSupportedValue_(void *out) { if (out) putp(out, 0, 0); return NOT_DONE; }
static u32 WIN UiaHostProviderFromHwnd_(H window, void *out) { if (out) putp(out, 0, 0); return NOT_DONE; }
static u32 WIN UiaRaiseAutomationEvent_(void *provider, i32 event) { return 0; }
static u32 WIN UiaRaiseStructureChangedEvent_(void *provider, u32 kind, i32 *id, i32 n) { return 0; }
static u64 WIN UiaReturnRawElementProvider_(H window, u64 w, u64 l, void *provider) { return 0; }

// ---------- wininet and urlmon: no connection ----------
static H WIN InternetOpenW_(const u16 *agent, u32 kind, const u16 *proxy, const u16 *bypass, u32 flags) { last_error = NO_CONNECTION; return NULL; }
static H WIN InternetOpenUrlW_(H net, const u16 *url, const u16 *headers, u32 n, u32 flags, u64 context) { last_error = NO_CONNECTION; return NULL; }
static H WIN InternetConnectW_(H net, const u16 *server, u32 port, const u16 *user, const u16 *password, u32 service, u32 flags, u64 context) { last_error = NO_CONNECTION; return NULL; }
static H WIN HttpOpenRequestW_(H link, const u16 *verb, const u16 *object, const u16 *version, const u16 *referrer, void *accept, u32 flags, u64 context) { last_error = BAD_HANDLE; return NULL; }
static u32 WIN HttpSendRequestA_(H request, const char *headers, u32 n, void *body, u32 size) { return no(BAD_HANDLE); }
static u32 WIN HttpQueryInfoW_(H request, u32 what, void *out, u32 *n, u32 *index) { return no(BAD_HANDLE); }
static u32 WIN InternetReadFile_(H file, void *out, u32 cap, u32 *got) { if (got) *got = 0; return no(BAD_HANDLE); }
static u32 WIN InternetSetOptionW_(H h, u32 option, void *value, u32 n) { return no(BAD_HANDLE); }
static u32 WIN InternetCloseHandle_(H h) { return no(BAD_HANDLE); }
static u32 WIN InternetGetLastResponseInfoA_(u32 *error, char *out, u32 *n) { if (error) *error = 0; if (n) { if (out && *n) *out = 0; *n = 0; } return 1; }
static u32 WIN CoInternetGetSession_(u32 mode, void *out, u32 reserved) { if (out) putp(out, 0, 0); return NOT_DONE; }

// ---------- other threads, the shell's folder objects, COM security, made-up input ----------
static u32 WIN Module32FirstW_(H snapshot, void *out) { return no(BAD_HANDLE); }
static u32 WIN Module32NextW_(H snapshot, void *out) { return no(BAD_HANDLE); }
static u32 WIN Thread32First_(H snapshot, void *out) { return no(BAD_HANDLE); }
static u32 WIN Thread32Next_(H snapshot, void *out) { return no(BAD_HANDLE); }
static u32 WIN GetThreadContext_(H thread, void *context) { return no(NOT_SUPPORTED); }
static u32 WIN SetThreadContext_(H thread, const void *context) { return no(NOT_SUPPORTED); }
static u32 WIN SHGetDesktopFolder_(void *out) { if (out) putp(out, 0, 0); return NOT_DONE; }
static u32 WIN SHBindToParent_(const void *id, const void *iid, void *out, void *last) { if (out) putp(out, 0, 0); return NOT_DONE; }
static u32 WIN CoSetProxyBlanket_(void *proxy, u32 authn, u32 authz, const u16 *name, u32 level, u32 impersonation, void *info, u32 capabilities) { return NOT_DONE; }
static u32 WIN SendInput_(u32 n, void *input, i32 size) { return no(5); }
static u32 WIN RegSetKeySecurity_(H key, u32 what, void *descriptor) { return NOT_HERE; }

static u32 WIN PrintDlgA_(void *p) { return 0; } // as if the person pressed Cancel
static i32 WIN StartDocA_(H dc, const void *doc) { last_error = BAD_HANDLE; return -1; }

static u32 WIN WNetOpenEnumW_(u32 scope, u32 type, u32 usage, void *res, H *out) { return 1222; } // there is no Windows network
static u32 WIN WNetEnumResourceW_(H h, u32 *n, void *out, u32 *size) { return 1222; }
static u32 WIN WNetCloseEnum_(H h) { return 0; }
static u32 WIN WNetGetResourceInformationW_(void *res, void *out, u32 *size, u16 **rest) { return 1222; }
static u32 WIN WNetGetResourceParentW_(void *res, void *out, u32 *size) { return 1222; }
static u32 WIN WNetAddConnection2W_(void *res, const u16 *password, const u16 *user, u32 flags) { return 1222; }
static u32 WIN LookupAccountNameW_(const u16 *system, const u16 *name, void *sid, u32 *sid_size, u16 *domain, u32 *domain_size, u32 *use) { last_error = 1332; return 0; }
static u32 WIN LsaOpenPolicy_(void *system, void *attributes, u32 access, H *out) { return 0xC0000022; } // nobody here may change rights
static u32 WIN LsaAddAccountRights_(H policy, void *sid, void *rights, u32 n) { return 0xC0000022; }
static u32 WIN LsaClose_(H policy) { return 0; }
#define F(n) {#n, (void *)n##_, #n "_"}
const Export absent_exports[] = {F(WNetOpenEnumW), F(WNetEnumResourceW), F(WNetCloseEnum), F(WNetGetResourceInformationW), F(WNetGetResourceParentW), F(WNetAddConnection2W), F(LookupAccountNameW), F(LsaOpenPolicy), F(LsaAddAccountRights), F(LsaClose), F(PrintDlgA), F(StartDocA), F(ClosePrinter), F(DeviceCapabilitiesW), F(DocumentPropertiesW), F(EnumPrintersW), F(GetDefaultPrinterW), F(GetPrinterW), F(OpenPrinterW), F(PrintDlgExW),
  F(DdeInitializeW), F(DdeConnect), F(DdeClientTransaction), F(DdeCreateStringHandleW), F(DdeDisconnect), F(DdeFreeDataHandle), F(DdeFreeStringHandle), F(DdeUninitialize), F(UnpackDDElParam), F(ReuseDDElParam),
  F(UiaGetReservedNotSupportedValue), F(UiaHostProviderFromHwnd), F(UiaRaiseAutomationEvent), F(UiaRaiseStructureChangedEvent), F(UiaReturnRawElementProvider),
  F(InternetOpenW), F(InternetOpenUrlW), F(InternetConnectW), F(HttpOpenRequestW), F(HttpSendRequestA), F(HttpQueryInfoW), F(InternetReadFile), F(InternetSetOptionW), F(InternetCloseHandle), F(InternetGetLastResponseInfoA), F(CoInternetGetSession),
  F(Module32FirstW), F(Module32NextW), F(Thread32First), F(Thread32Next), F(GetThreadContext), F(SetThreadContext), F(SHGetDesktopFolder), F(SHBindToParent), F(CoSetProxyBlanket), F(SendInput), F(RegSetKeySecurity), {0}};
