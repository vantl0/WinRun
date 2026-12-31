// What programs ask the system about: services, the event log, other users' rights, memory use, window stations, OpenGL.
// What cannot be done here fails with the number that Windows gives for it, and never says that it worked.
#include "engine.h"
#include <mach/mach.h>
#include <mach/mach_vm.h>

// ---------- services: there is no service manager, and nobody is an administrator ----------
static H WIN OpenSCManagerW_(const u16 *machine, const u16 *db, u32 access) { last_error = 5; return NULL; }
static H WIN OpenServiceW_(H manager, const u16 *name, u32 access) { last_error = 6; return NULL; }
static H WIN CreateServiceW_(H manager, const u16 *name, const u16 *shown, u32 access, u32 type, u32 start, u32 errors, const u16 *path, const u16 *group, u32 *tag, const u16 *needs, const u16 *user, const u16 *password) { last_error = 5; return NULL; }
static u32 WIN DeleteService_(H s) { return fail(6); }
static u32 WIN CloseServiceHandle_(H s) { return fail(6); }
static u32 WIN ControlService_(H s, u32 control, void *status) { return fail(6); }
static u32 WIN StartServiceW_(H s, u32 n, void *args) { return fail(6); }
static u32 WIN QueryServiceStatus_(H s, void *status) { return fail(6); }
static u32 WIN QueryServiceStatusEx_(H s, u32 level, void *out, u32 n, u32 *needed) { return fail(6); }
static u32 WIN ChangeServiceConfigW_(H s, u32 type, u32 start, u32 errors, const u16 *path, const u16 *group, u32 *tag, const u16 *needs, const u16 *user, const u16 *password, const u16 *shown) { return fail(6); }
static u32 WIN ChangeServiceConfig2W_(H s, u32 level, void *info) { return fail(6); }
static u32 WIN QueryServiceObjectSecurity_(H s, u32 what, void *sd, u32 n, u32 *needed) { return fail(6); }
static u32 WIN SetServiceObjectSecurity_(H s, u32 what, void *sd) { return fail(6); }
static u32 WIN StartServiceCtrlDispatcherW_(const void *table) { return fail(1063); } // what a program hears that was not started as a service
static H WIN RegisterServiceCtrlHandlerW_(const u16 *name, void *handler) { last_error = 1060; return NULL; }
static u32 WIN SetServiceStatus_(H s, void *status) { return fail(6); }

// ---------- rights: there are no access lists and no other users ----------
static u32 WIN SetEntriesInAclW_(u32 n, void *entries, void *old, void *out) { putp(out, 0, 0); return 50; } // these two return the error itself
static u32 WIN SetNamedSecurityInfoW_(u16 *name, u32 type, u32 what, void *owner, void *group, void *dacl, void *sacl) { return 50; }
static u32 WIN GetSecurityDescriptorDacl_(const void *sd, u32 *there, void *acl, u32 *usual) { *there = 0; putp(acl, 0, 0); *usual = 0; return 1; }
static u32 WIN SetTokenInformation_(H token, u32 what, void *info, u32 n) { return fail(5); }
static u32 WIN DuplicateTokenEx_(H token, u32 access, void *sa, u32 level, u32 type, void *out) { putp(out, 0, 0); return fail(5); }
static u32 WIN CreateProcessAsUserW_(H token, const u16 *app, u16 *line, void *psa, void *tsa, u32 inherit, u32 flags, void *env, const u16 *dir, void *startup, void *info) { return fail(1314); }
static u32 WIN ConvertStringSidToSidW_(const u16 *text, void *out) { // "S-1-5-32-544". shortcut: the two-letter names are not known
  char *t = dup8(text), *p = t; u64 part[17]; int n = 0; putp(out, 0, 0);
  if ((t[0] == 'S' || t[0] == 's') && t[1] == '-') for (p = t + 1; *p == '-' && n < 17; n++) { char *end; part[n] = strtoull(p + 1, &end, 10); if (end == p + 1) break; p = end; }
  int good = n >= 2 && !*p && part[0] == 1; free(t); if (!good) return fail(1337);
  u8 *sid = need(mem_alloc(8 + 4 * (u64)(n - 2), 1)); sid[0] = 1; sid[1] = (u8)(n - 2);
  for (int i = 0; i < 6; i++) sid[2 + i] = (u8)(part[1] >> (8 * (5 - i)));
  for (int i = 2; i < n; i++) { u32 v = (u32)part[i]; memcpy(sid + 8 + 4 * (i - 2), &v, 4); }
  putp(out, 0, (u64)sid); return 1;
}
static u32 WIN IsUserAnAdmin_(void) { return 0; }

// ---------- the event log: the events go where the engine writes its own messages ----------
static H WIN RegisterEventSourceW_(const u16 *server, const u16 *source) { return (H)0x5E5E0001; } // odd, so no file or object has it
static u32 WIN DeregisterEventSource_(H h) { return 1; }
static u32 WIN ReportEventW_(H h, u32 type, u32 category, u32 id, void *sid, u32 n, u32 size, const void *texts, void *data) {
  fprintf(stderr, "event %u, type %u:", id, type & 0xFFFF);
  for (u32 i = 0; texts && i < (n & 0xFFFF); i++) { const u16 *w = (const u16 *)getp(texts, (int)i); if (!w) continue; char *s = dup8(w); fprintf(stderr, " %s", s); free(s); }
  fprintf(stderr, "\n"); return 1;
}

// ---------- heaps, processors, sessions ----------
static u32 WIN GetProcessHeaps_(u32 n, void *out) { if (n) putp(out, 0, 0x10000); return 1; } // the one that GetProcessHeap gives
static u32 WIN HeapLock_(H h) { return fail(50); } static u32 WIN HeapUnlock_(H h) { return fail(50); } static u32 WIN HeapWalk_(H h, void *entry) { return fail(120); }
static u32 WIN HeapQueryInformation_(H h, u32 what, u32 *out, u64 n, void *got) {
  if (what) return fail(87);
  if (got) putp(got, 0, 4);
  if (!out || n < 4) return fail(122);
  *out = 0; return 1; // an ordinary heap
}
static u32 WIN IsBadWritePtr_(const void *p, u64 n) {
  for (mach_vm_address_t at = (u64)p, end = (u64)p + n; at < end;) {
    mach_vm_address_t from = at; mach_vm_size_t size; vm_region_basic_info_data_64_t info; mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64; mach_port_t object;
    if (mach_vm_region(mach_task_self(), &from, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object) || from > at || !(info.protection & VM_PROT_WRITE)) return 1;
    at = from + size;
  }
  return 0;
}
static u32 WIN SetProcessAffinityMask_(H process, u64 mask) { // macOS decides where a program runs: only "anywhere" can be had
  long n = sysconf(_SC_NPROCESSORS_ONLN); u64 all = n >= 64 ? ~0ull : (1ull << n) - 1; if (is32) all = (u32)all;
  return mask == all ? 1 : fail(50);
}
static u32 WIN ProcessIdToSessionId_(u32 id, u32 *session) { if (id != (u32)self->teb.pid) return fail(87); *session = 1; return 1; }
static u32 WIN WTSGetActiveConsoleSessionId_(void) { return 1; }
static void WIN DebugBreak_(void) { finish(0x80000003); } // shortcut: the program's own handlers are not asked

// ---------- this process and its parts (psapi) ----------
static u32 WIN GetModuleFileNameExW_(H process, H module, u16 *out, u32 cap) { return process != INVALID ? fail(6) : GetModuleFileNameW_(module, out, cap); }
static u32 WIN GetModuleInformation_(H process, H module, void *out, u32 n) {
  if (process != INVALID) return fail(6);
  if (n < 3 * PSIZE) return fail(122);
  Module *m = module ? module_at((u64)module) : &modules[0]; u32 size = m ? m->size : 0x1000; // our own DLLs are a header only
  if (!m && ((u64)module < 0x20000 || (u64)module >= 0x20800)) return fail(126);
  memset(out, 0, 3 * PSIZE); putp(out, 0, (u64)(m ? (H)m->base : module)); memcpy((u8 *)out + PSIZE, &size, 4); putp(out, 2, m && m->entry ? (u64)m->base + m->entry : 0); return 1;
}
static u32 WIN GetProcessMemoryInfo_(H process, u8 *out, u32 n) { // PROCESS_MEMORY_COUNTERS: two numbers, then sizes of pointer width
  if (process != INVALID) return fail(6);
  if (!out || n < 8 + 8 * PSIZE) return fail(122);
  struct task_vm_info v = {0}; mach_msg_type_number_t count = TASK_VM_INFO_COUNT; if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&v, &count)) return fail(31);
  u32 size = n >= 8 + 9 * PSIZE ? 8 + 9 * PSIZE : 8 + 8 * PSIZE; memset(out, 0, size); memcpy(out, &size, 4);
  u64 value[9] = {v.resident_size_peak, v.resident_size, 0, 0, 0, 0, v.phys_footprint, v.ledger_phys_footprint_peak > 0 ? (u64)v.ledger_phys_footprint_peak : v.phys_footprint, v.phys_footprint};
  for (int i = 0; i < 9 && 8 + (u32)(i + 1) * PSIZE <= size; i++) putp(out + 8, i, is32 && value[i] > 0xFFFFFFFFu ? 0xFFFFFFFFu : value[i]);
  return 1;
}

static u32 WIN GetModuleBaseNameW_(H process, H module, u16 *out, u32 cap) { // the file's name without its folder
  u16 full[1024]; if (process != INVALID) return fail(6); u32 n = GetModuleFileNameW_(module, full, 1024), from = 0; if (!n || !cap) return 0;
  for (u32 i = 0; i < n; i++) if (full[i] == 92) from = i + 1;
  u32 len = n - from < cap ? n - from : cap - 1; memcpy(out, full + from, len * 2); out[len] = 0; return len;
}

// ---------- window stations ----------
static H WIN GetProcessWindowStation_(void) { return (H)0x5E5E0011; }
static u32 WIN GetUserObjectInformationW_(H h, i32 what, void *out, u32 n, u32 *needed) {
  if (h != (H)0x5E5E0011) return fail(6);
  static const u16 name[] = {'W', 'i', 'n', 'S', 't', 'a', '0', 0}; static const u32 flags[3] = {0, 0, 1}; // 1: it can be seen
  const void *from = what == 2 ? (const void *)name : what == 1 ? (const void *)flags : NULL; u32 size = what == 2 ? sizeof name : sizeof flags; if (!from) return fail(87);
  if (needed) *needed = size;
  if (!out || n < size) return fail(122);
  memcpy(out, from, size); return 1;
}

// ---------- OpenGL is not there ----------
static i32 WIN ChoosePixelFormat_(H dc, const void *format) { last_error = 2000; return 0; }
static u32 WIN SetPixelFormat_(H dc, i32 which, const void *format) { return fail(2000); }
static u32 WIN SwapBuffers_(H dc) { return fail(6); }

static u32 WIN EnumProcessModules_(H process, void *out, u32 cap, u32 *needed) {
  if (process != INVALID) return fail(6);
  for (int i = 0; i < module_count && (u32)(i + 1) * PSIZE <= cap; i++) putp(out, i, (u64)modules[i].base);
  if (needed) *needed = (u32)module_count * PSIZE; return 1;
}

#define F(n) {#n, (void *)n##_, #n "_"}
const Export system_exports[] = {F(OpenSCManagerW), F(OpenServiceW), F(CreateServiceW), F(DeleteService), F(CloseServiceHandle), F(ControlService), F(StartServiceW), F(QueryServiceStatus), F(QueryServiceStatusEx),
  F(ChangeServiceConfigW), F(ChangeServiceConfig2W), F(QueryServiceObjectSecurity), F(SetServiceObjectSecurity), F(StartServiceCtrlDispatcherW), F(RegisterServiceCtrlHandlerW), F(SetServiceStatus),
  F(SetEntriesInAclW), F(SetNamedSecurityInfoW), F(GetSecurityDescriptorDacl), F(SetTokenInformation), F(DuplicateTokenEx), F(CreateProcessAsUserW), F(ConvertStringSidToSidW), F(IsUserAnAdmin),
  F(RegisterEventSourceW), F(DeregisterEventSource), F(ReportEventW), F(GetProcessHeaps), F(HeapLock), F(HeapUnlock), F(HeapWalk), F(HeapQueryInformation), F(IsBadWritePtr), F(SetProcessAffinityMask),
  F(EnumProcessModules), F(GetModuleBaseNameW), {"K32GetModuleBaseNameW", (void *)GetModuleBaseNameW_, "GetModuleBaseNameW_"}, {"K32GetModuleInformation", (void *)GetModuleInformation_, "GetModuleInformation_"}, {"K32GetProcessMemoryInfo", (void *)GetProcessMemoryInfo_, "GetProcessMemoryInfo_"}, {"K32EnumProcessModules", (void *)EnumProcessModules_, "EnumProcessModules_"}, {"K32GetModuleFileNameExW", (void *)GetModuleFileNameExW_, "GetModuleFileNameExW_"}, F(ProcessIdToSessionId), F(WTSGetActiveConsoleSessionId), F(DebugBreak), F(GetModuleFileNameExW), F(GetModuleInformation), F(GetProcessMemoryInfo), F(GetProcessWindowStation), F(GetUserObjectInformationW),
  F(ChoosePixelFormat), F(SetPixelFormat), F(SwapBuffers), {NULL, NULL, NULL}};
