// winmm: the finer clock and its timers, which games use. There are no sound or game devices: a program is told so and
// runs without them. shortcut: no sound yet; playing needs waveOut and PlaySound on the Mac's audio
#include "engine.h"

static u32 WIN timeGetTime_(void) { return (u32)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000); }
static u32 WIN timeBeginPeriod_(u32 ms) { return ms ? 0 : 97; } // the Mac's clock is fine enough already
static u32 WIN timeEndPeriod_(u32 ms) { return ms ? 0 : 97; }
static u32 WIN timeGetDevCaps_(u32 *out, u32 n) { if (!out || n < 8) return 97; out[0] = 1; out[1] = 1000000; return 0; }

// Timers of their own thread: what to call, or the event to set, and how often.
#define TIMERS 16
static struct { u32 ms, how, turn; void *what; u64 data; } timers[TIMERS]; static pthread_mutex_t timer_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 WIN run_timer_(void *p) { // the thread. The number it is given holds the slot and which use of the slot this is
  u32 id = (u32)(u64)p, i = (id & 0xFF) - 1;
  for (u64 due = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);;) {
    pthread_mutex_lock(&timer_lock); __typeof__(timers[0]) t = timers[i]; pthread_mutex_unlock(&timer_lock); if (t.turn != id >> 8 || !t.ms) return 0;
    due += (u64)t.ms * 1000000; u64 now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW); if (due > now) usleep((useconds_t)((due - now) / 1000));
    pthread_mutex_lock(&timer_lock); int still = timers[i].turn == id >> 8 && timers[i].ms; if (still && !(t.how & 1)) timers[i].ms = 0; pthread_mutex_unlock(&timer_lock); if (!still) return 0;
    if (t.how & 0x30) { void *set = find_builtin(t.how & 0x20 ? "PulseEvent" : "SetEvent"); CALL(set, (u64)t.what); }
    else CALL(t.what, id, 0, t.data, 0, 0);
    if (!(t.how & 1)) return 0;
  }
}
static u32 WIN timeSetEvent_(u32 ms, u32 accuracy, void *what, u64 data, u32 how) { // how: 1 again and again, 0x10 or 0x20 an event
  if (!ms || !what) return 0; u32 id = 0; pthread_mutex_lock(&timer_lock);
  for (u32 i = 0; i < TIMERS && !id; i++) if (!timers[i].ms) { timers[i] = (__typeof__(timers[0])){ms, how, (timers[i].turn + 1) & 0xFFFFFF, what, data}; id = timers[i].turn << 8 | (i + 1); }
  pthread_mutex_unlock(&timer_lock); if (!id) return 0;
  H thread = start_thread(find_builtin("-timer"), (void *)(u64)id, 0, 0, NULL); if (!thread) return 0;
  CloseHandle_(thread); return id;
}
static u32 WIN timeKillEvent_(u32 id) {
  u32 i = (id & 0xFF) - 1, r = 97; pthread_mutex_lock(&timer_lock); if (i < TIMERS && timers[i].turn == id >> 8 && timers[i].ms) { timers[i].ms = 0; r = 0; } pthread_mutex_unlock(&timer_lock); return r;
}

// no devices
static u32 WIN waveOutGetNumDevs_(void) { return 0; } static u32 WIN waveInGetNumDevs_(void) { return 0; }
static u32 WIN midiOutGetNumDevs_(void) { return 0; } static u32 WIN midiInGetNumDevs_(void) { return 0; }
static u32 WIN mixerGetNumDevs_(void) { return 0; } static u32 WIN auxGetNumDevs_(void) { return 0; } static u32 WIN joyGetNumDevs_(void) { return 0; }
static u32 WIN waveOutOpen_(H *out, u32 which, const void *format, u64 cb, u64 data, u32 flags) { return 2; } // no such device
static u32 WIN joyGetPos_(u32 which, void *out) { return 167; } static u32 WIN joyGetPosEx_(u32 which, void *out) { return 167; } // not plugged in
static u32 WIN joyGetDevCapsW_(u64 which, void *out, u32 n) { return 167; } static u32 WIN joyGetDevCapsA_(u64 which, void *out, u32 n) { return 167; }
static u32 WIN PlaySoundW_(const u16 *what, H module, u32 flags) { return 0; } static u32 WIN PlaySoundA_(const char *what, H module, u32 flags) { return 0; }
static u32 WIN sndPlaySoundW_(const u16 *what, u32 flags) { return 0; } static u32 WIN sndPlaySoundA_(const char *what, u32 flags) { return 0; }
static u32 WIN mciSendStringW_(const u16 *command, u16 *out, u32 cap, H window) { if (out && cap) *out = 0; return 263; } // no such device
static u32 WIN mciSendStringA_(const char *command, char *out, u32 cap, H window) { if (out && cap) *out = 0; return 263; }

#define F(n) {#n, (void *)n##_, #n "_"}
const Export media_exports[] = {F(timeGetTime), F(timeBeginPeriod), F(timeEndPeriod), F(timeGetDevCaps), F(timeSetEvent), F(timeKillEvent), {"-timer", (void *)run_timer_, "run_timer_"},
  F(waveOutGetNumDevs), F(waveInGetNumDevs), F(midiOutGetNumDevs), F(midiInGetNumDevs), F(mixerGetNumDevs), F(auxGetNumDevs), F(joyGetNumDevs), F(waveOutOpen), F(joyGetPos), F(joyGetPosEx), F(joyGetDevCapsW), F(joyGetDevCapsA),
  F(PlaySoundW), F(PlaySoundA), F(sndPlaySoundW), F(sndPlaySoundA), F(mciSendStringW), F(mciSendStringA), {0}};
