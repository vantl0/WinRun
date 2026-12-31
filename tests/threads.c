// Threads, locks and waiting.
#include "check.h"
API H CreateThread(void *, uz, u32 (CB *)(void *), void *, u32, u32 *); API int GetExitCodeThread(H, u32 *); API u32 ResumeThread(H); API void Sleep(u32); API void ExitThread(u32); API u32 WaitForMultipleObjects(u32, H *, int, u32); API u32 GetCurrentThreadId(void); CRT uz _beginthreadex(void *, u32, u32 (CB *)(void *), void *, u32, u32 *);
API H CreateEventW(void *, int, int, const u16 *); API int SetEvent(H); API int ResetEvent(H); API H CreateMutexW(void *, int, const u16 *); API int ReleaseMutex(H); API H CreateSemaphoreW(void *, int, int, const u16 *); API int ReleaseSemaphore(H, int, int *);
API void InitializeCriticalSection(void *); API void EnterCriticalSection(void *); API void LeaveCriticalSection(void *); API int TryEnterCriticalSection(void *); API void DeleteCriticalSection(void *);
API void AcquireSRWLockExclusive(void *); API void ReleaseSRWLockExclusive(void *); API void AcquireSRWLockShared(void *); API void ReleaseSRWLockShared(void *); API int SleepConditionVariableCS(void *, void *, u32); API int SleepConditionVariableSRW(void *, void *, u32, u32); API void WakeConditionVariable(void *); API void WakeAllConditionVariable(void *);
API u32 TlsAlloc(void); API void *TlsGetValue(u32); API int TlsSetValue(u32, void *); API u32 FlsAlloc(void (CB *)(void *)); API int FlsSetValue(u32, void *); API int InitOnceExecuteOnce(void *, int (CB *)(void *, void *, void **), void *, void **); API u64 GetTickCount64(void); API int DuplicateHandle(H, H, H, H *, u32, int, u32); API H GetCurrentProcess(void); API H GetCurrentThread(void);
static _Alignas(8) char cs[40]; static void *srw, *cv, *once; static int by_cs, by_srw, by_mutex, inited, freed, shared; static H mutex, go; static __declspec(thread) int mine = 5; static u32 slot, fls;
static int CB init(void *o, void *p, void **c) { Sleep(20); inited++; return 1; }
static void CB on_free(void *p) { __atomic_add_fetch(&freed, 1, __ATOMIC_SEQ_CST); }
static u32 CB worker(void *p) {
  WaitForSingleObject(go, -1); InitOnceExecuteOnce(&once, init, 0, 0); if (inited != 1) failed++; if (mine != 5) failed++; mine = (int)(u64)p; TlsSetValue(slot, p); FlsSetValue(fls, p);
  for (int i = 0; i < 20000; i++) { EnterCriticalSection(cs); EnterCriticalSection(cs); by_cs++; LeaveCriticalSection(cs); LeaveCriticalSection(cs); AcquireSRWLockExclusive(&srw); by_srw++; ReleaseSRWLockExclusive(&srw); if (i % 20 == 0) { WaitForSingleObject(mutex, -1); by_mutex++; ReleaseMutex(mutex); AcquireSRWLockShared(&srw); shared += by_srw < 0; ReleaseSRWLockShared(&srw); } }
  if (mine != (int)(u64)p || TlsGetValue(slot) != p) failed++; return (u32)(u64)p + 100;
}
static int queue[4], count, eaten; static u32 CB consumer(void *p) { for (;;) { EnterCriticalSection(cs); while (!count) SleepConditionVariableCS(&cv, cs, -1); int v = queue[--count]; LeaveCriticalSection(cs); WakeAllConditionVariable(&cv); if (v < 0) return 0; __atomic_add_fetch(&eaten, v, __ATOMIC_SEQ_CST); } }
static void feed(int v) { EnterCriticalSection(cs); while (count == 4) SleepConditionVariableCS(&cv, cs, -1); queue[count++] = v; LeaveCriticalSection(cs); WakeAllConditionVariable(&cv); }
static u32 CB leaves(void *p) { WaitForSingleObject(mutex, -1); ExitThread(3); return 0; } static u32 CB busy(void *p) { return TryEnterCriticalSection(cs); }
void start(void) {
  H t[8]; u32 code, id; InitializeCriticalSection(cs); mutex = CreateMutexW(0, 0, 0); go = CreateEventW(0, 1, 0, 0); slot = TlsAlloc(); fls = FlsAlloc(on_free);
  for (u64 i = 0; i < 8; i++) t[i] = i % 2 ? CreateThread(0, 0, worker, (void *)(i + 1), 0, 0) : (H)_beginthreadex(0, 0, worker, (void *)(i + 1), 0, 0);
  CHECK(WaitForMultipleObjects(8, t, 0, 30) == 258); SetEvent(go); CHECK(WaitForMultipleObjects(8, t, 1, -1) == 0); for (int i = 0; i < 8; i++) { CHECK(GetExitCodeThread(t[i], &code) && code == i + 101); CloseHandle(t[i]); }
  CHECK(by_cs == 160000 && by_srw == 160000 && by_mutex == 8000 && freed == 8 && mine == 5 && !shared);
  for (int i = 0; i < 4; i++) t[i] = CreateThread(0, 0, consumer, 0, 0, 0); for (int i = 1; i <= 2000; i++) feed(1); while (__atomic_load_n(&eaten, __ATOMIC_SEQ_CST) < 2000) Sleep(1); for (int i = 0; i < 4; i++) feed(-1); CHECK(WaitForMultipleObjects(4, t, 1, 5000) == 0 && eaten == 2000);
  H e = CreateEventW(0, 0, 1, 0); CHECK(WaitForSingleObject(e, 0) == 0 && WaitForSingleObject(e, 0) == 258); SetEvent(e); H two[2] = {CreateEventW(0, 1, 0, 0), e}; CHECK(WaitForMultipleObjects(2, two, 0, 1000) == 1 && WaitForSingleObject(e, 0) == 258);
  H s = CreateSemaphoreW(0, 1, 2, 0); int was = -1; CHECK(WaitForSingleObject(s, 0) == 0 && WaitForSingleObject(s, 0) == 258 && ReleaseSemaphore(s, 2, &was) && was == 0 && !ReleaseSemaphore(s, 1, 0) && GetLastError() == 298);
  H l = CreateThread(0, 0, leaves, 0, 0, &id); CHECK(id && id != GetCurrentThreadId()); WaitForSingleObject(l, -1); GetExitCodeThread(l, &code); CHECK(code == 3 && WaitForSingleObject(mutex, 1000) == 0x80); ReleaseMutex(mutex); CHECK(!ReleaseMutex(mutex));
  EnterCriticalSection(cs); H b = CreateThread(0, 0, busy, 0, 4, 0); CHECK(WaitForSingleObject(b, 30) == 258 && GetExitCodeThread(b, &code) && code == 259); CHECK(ResumeThread(b) == 1); WaitForSingleObject(b, -1); GetExitCodeThread(b, &code); CHECK(code == 0); LeaveCriticalSection(cs);
  u64 before = GetTickCount64(); void *never = 0; AcquireSRWLockExclusive(&srw); CHECK(!SleepConditionVariableSRW(&never, &srw, 50, 0) && GetLastError() == 1460); ReleaseSRWLockExclusive(&srw); before = GetTickCount64() - before; CHECK(before >= 45 && before < 500);
  H d; CHECK(DuplicateHandle(GetCurrentProcess(), e, GetCurrentProcess(), &d, 0, 0, 2)); CloseHandle(e); CHECK(SetEvent(d) && WaitForSingleObject(d, 0) == 0); CloseHandle(d); CHECK(!SetEvent(d) && GetLastError() == 6);
  done("threads");
}
