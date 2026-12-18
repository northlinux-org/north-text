#ifndef NT_BASE_NT_THREAD_H
#define NT_BASE_NT_THREAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#if !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef CRITICAL_SECTION NtMutex;
typedef CONDITION_VARIABLE NtCondVar;
typedef HANDLE NtThreadHandle;
#else
#include <pthread.h>
typedef pthread_mutex_t NtMutex;
typedef pthread_cond_t NtCondVar;
typedef pthread_t NtThreadHandle;
#endif

void nt_mutex_init(NtMutex *m);
void nt_mutex_destroy(NtMutex *m);
void nt_mutex_lock(NtMutex *m);
void nt_mutex_unlock(NtMutex *m);

void nt_cond_init(NtCondVar *cv);
void nt_cond_destroy(NtCondVar *cv);
void nt_cond_wait(NtCondVar *cv, NtMutex *m);
void nt_cond_signal(NtCondVar *cv);
void nt_cond_broadcast(NtCondVar *cv);

#endif
