/* Das Wenige, was runtime/net/net_session.c von SDL braucht, auf libctru. */
#ifndef KH_SDL_SHIM_H
#define KH_SDL_SHIM_H
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#define SDLCALL
typedef RecursiveLock SDL_Mutex;
typedef struct Thread_tag SDL_Thread;
typedef int SDL_InitState;
static inline SDL_Mutex *SDL_CreateMutex(void)
{
    SDL_Mutex *m = (SDL_Mutex *)malloc(sizeof(*m));
    if (m != NULL) RecursiveLock_Init(m);
    return m;
}
static inline void SDL_LockMutex(SDL_Mutex *m) { RecursiveLock_Lock(m); }
static inline void SDL_UnlockMutex(SDL_Mutex *m) { RecursiveLock_Unlock(m); }
static inline int SDL_ShouldInit(SDL_InitState *s) { return *s == 0; }
static inline void SDL_SetInitialized(SDL_InitState *s, int done) { *s = done; }
static inline unsigned long long SDL_GetTicksNS(void) { return svcGetSystemTick() * 3730ull / 1000ull; }
#define SDL_strlcpy strlcpy
SDL_Thread *kh_net_thread(int (*run)(void *), void *arg); /* source/net3ds.c */
#define SDL_CreateThread(run, name, arg) kh_net_thread(run, arg)
static inline void SDL_WaitThread(SDL_Thread *t, int *result)
{
    (void)result;
    if (t == NULL) return;
    threadJoin((Thread)t, U64_MAX);
    threadFree((Thread)t);
}
#endif
