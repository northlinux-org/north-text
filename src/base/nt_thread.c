#include "base/nt_thread.h"

#if defined(_WIN32)

void nt_mutex_init(NtMutex *m) { InitializeCriticalSection(m); }

void nt_mutex_destroy(NtMutex *m) { DeleteCriticalSection(m); }

void nt_mutex_lock(NtMutex *m) { EnterCriticalSection(m); }

void nt_mutex_unlock(NtMutex *m) { LeaveCriticalSection(m); }

void nt_cond_init(NtCondVar *cv) { InitializeConditionVariable(cv); }

void nt_cond_destroy(NtCondVar *cv) { (void)cv; }

void nt_cond_wait(NtCondVar *cv, NtMutex *m) { SleepConditionVariableCS(cv, m, INFINITE); }

void nt_cond_signal(NtCondVar *cv) { WakeConditionVariable(cv); }

void nt_cond_broadcast(NtCondVar *cv) { WakeAllConditionVariable(cv); }

#else

void nt_mutex_init(NtMutex *m) { pthread_mutex_init(m, NULL); }

void nt_mutex_destroy(NtMutex *m) { pthread_mutex_destroy(m); }

void nt_mutex_lock(NtMutex *m) { pthread_mutex_lock(m); }

void nt_mutex_unlock(NtMutex *m) { pthread_mutex_unlock(m); }

void nt_cond_init(NtCondVar *cv) { pthread_cond_init(cv, NULL); }

void nt_cond_destroy(NtCondVar *cv) { pthread_cond_destroy(cv); }

void nt_cond_wait(NtCondVar *cv, NtMutex *m) { pthread_cond_wait(cv, m); }

void nt_cond_signal(NtCondVar *cv) { pthread_cond_signal(cv); }

void nt_cond_broadcast(NtCondVar *cv) { pthread_cond_broadcast(cv); }

#endif
