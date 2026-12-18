#ifndef NT_BASE_NT_DIAG_H
#define NT_BASE_NT_DIAG_H

#include "base/nt_thread.h"
#include "nt_base.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct NtDiag {
    nt_diag_fn callback;
    void *user;
    nt_diag_level min_level;
    nt_allocator allocator;
    NtMutex lock;
    bool lock_init;
    char *ring;
    size_t ring_capacity;
    size_t ring_head;
    size_t ring_count;
} NtDiag;

void nt_diag_init(NtDiag *diag, const nt_allocator *alloc, nt_diag_fn callback, void *user,
                  nt_diag_level min_level, size_t ring_capacity);
void nt_diag_destroy(NtDiag *diag);

void nt_diag_emitv(NtDiag *diag, nt_diag_level level, const char *subsystem, const char *fmt,
                   va_list args);
void nt_diag_emit(NtDiag *diag, nt_diag_level level, const char *subsystem, const char *fmt, ...);
nt_status nt_diag_dump(NtDiag *diag, char *buf, size_t buf_size, size_t *out_written);

#endif
