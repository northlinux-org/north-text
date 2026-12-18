#include "base/nt_diag.h"

#include "base/nt_alloc.h"
#include "base/nt_status_internal.h"

#include <stdio.h>
#include <string.h>

const char *nt_status_to_string(nt_status status)
{
    switch (status) {
    case NT_OK:
        return "NT_OK";
    case NT_ERR_INVALID_ARGUMENT:
        return "NT_ERR_INVALID_ARGUMENT";
    case NT_ERR_OUT_OF_MEMORY:
        return "NT_ERR_OUT_OF_MEMORY";
    case NT_ERR_SCRATCH_EXHAUSTED:
        return "NT_ERR_SCRATCH_EXHAUSTED";
    case NT_ERR_MALFORMED_UTF8:
        return "NT_ERR_MALFORMED_UTF8";
    case NT_ERR_INVALID_FONT:
        return "NT_ERR_INVALID_FONT";
    case NT_ERR_UNSUPPORTED:
        return "NT_ERR_UNSUPPORTED";
    case NT_ERR_NOT_FOUND:
        return "NT_ERR_NOT_FOUND";
    case NT_ERR_DEVICE_LOST:
        return "NT_ERR_DEVICE_LOST";
    case NT_ERR_CANCELLED:
        return "NT_ERR_CANCELLED";
    case NT_ERR_IO:
        return "NT_ERR_IO";
    case NT_ERR_OVERFLOW:
        return "NT_ERR_OVERFLOW";
    case NT_ERR_INTERNAL:
        return "NT_ERR_INTERNAL";
    case NT_ERR_BUFFER_TOO_SMALL:
        return "NT_ERR_BUFFER_TOO_SMALL";
    case NT_ERR_MALFORMED_UTF16:
        return "NT_ERR_MALFORMED_UTF16";
    case NT_ERR_MALFORMED_UTF32:
        return "NT_ERR_MALFORMED_UTF32";
    default:
        return "NT_ERR_UNKNOWN";
    }
}

void nt_err_to_public(const NtErrorTrace *trace, nt_error *out_err)
{
    if (!out_err) {
        return;
    }
    memset(out_err, 0, sizeof(*out_err));
    if (!trace) {
        out_err->status = NT_OK;
        return;
    }
    out_err->status = trace->status;
    out_err->subsystem = trace->subsystem;
    out_err->table_tag = trace->table_tag;
    out_err->byte_offset = trace->byte_offset;

    const char *msg = NULL;
    if (trace->depth > 0 && trace->frames[0].context) {
        msg = trace->frames[0].context;
    } else {
        msg = nt_status_to_string(trace->status);
    }
    if (msg) {
        int written = snprintf(out_err->message, sizeof(out_err->message), "%s", msg);
        (void)written;
    }
}

static const char *nt_diag_level_str(nt_diag_level level)
{
    switch (level) {
    case NT_DIAG_TRACE:
        return "TRACE";
    case NT_DIAG_DEBUG:
        return "DEBUG";
    case NT_DIAG_INFO:
        return "INFO";
    case NT_DIAG_WARN:
        return "WARN";
    case NT_DIAG_ERROR:
        return "ERROR";
    case NT_DIAG_FATAL:
        return "FATAL";
    default:
        return "UNKNOWN";
    }
}

void nt_diag_init(NtDiag *diag, const nt_allocator *alloc, nt_diag_fn callback, void *user,
                  nt_diag_level min_level, size_t ring_capacity)
{
    if (!diag) {
        return;
    }
    memset(diag, 0, sizeof(*diag));
    diag->allocator = nt_allocator_resolve(alloc);
    diag->callback = callback;
    diag->user = user;
    diag->min_level = min_level;
    nt_mutex_init(&diag->lock);
    diag->lock_init = true;

    if (ring_capacity > 0) {
        diag->ring = (char *)nt_alloc(&diag->allocator, ring_capacity, 1);
        if (diag->ring) {
            diag->ring_capacity = ring_capacity;
        }
    }
}

void nt_diag_destroy(NtDiag *diag)
{
    if (!diag) {
        return;
    }
    if (diag->ring) {
        nt_free(&diag->allocator, diag->ring, diag->ring_capacity);
    }
    if (diag->lock_init) {
        nt_mutex_destroy(&diag->lock);
    }
    memset(diag, 0, sizeof(*diag));
}

static void nt_diag_ring_append(NtDiag *diag, const char *line, size_t len)
{
    if (!diag->ring || diag->ring_capacity == 0 || len == 0) {
        return;
    }
    for (size_t i = 0; i < len; ++i) {
        diag->ring[diag->ring_head] = line[i];
        diag->ring_head = (diag->ring_head + 1) % diag->ring_capacity;
        if (diag->ring_count < diag->ring_capacity) {
            diag->ring_count++;
        }
    }
}

void nt_diag_emitv(NtDiag *diag, nt_diag_level level, const char *subsystem, const char *fmt,
                   va_list args)
{
    if (!diag || level < diag->min_level || !fmt) {
        return;
    }
    if (!diag->callback && !diag->ring) {
        return;
    }

    char msg_buf[1024];
    int n = vsnprintf(msg_buf, sizeof(msg_buf), fmt, args);
    if (n < 0) {
        return;
    }
    msg_buf[sizeof(msg_buf) - 1] = '\0';

    const char *sub = subsystem ? subsystem : "core";
    if (diag->callback) {
        diag->callback(diag->user, level, sub, msg_buf);
    }

    if (diag->ring && diag->lock_init) {
        char ring_line[1100];
        int line_len = snprintf(ring_line, sizeof(ring_line), "[%s][%s] %s\n",
                                nt_diag_level_str(level), sub, msg_buf);
        if (line_len > 0) {
            size_t len = (size_t)line_len;
            if (len >= sizeof(ring_line)) {
                len = sizeof(ring_line) - 1;
            }
            nt_mutex_lock(&diag->lock);
            nt_diag_ring_append(diag, ring_line, len);
            nt_mutex_unlock(&diag->lock);
        }
    }
}

void nt_diag_emit(NtDiag *diag, nt_diag_level level, const char *subsystem, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    nt_diag_emitv(diag, level, subsystem, fmt, args);
    va_end(args);
}

nt_status nt_diag_dump(NtDiag *diag, char *buf, size_t buf_size, size_t *out_written)
{
    if (!diag) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (out_written) {
        *out_written = 0;
    }
    if (!diag->ring || !diag->lock_init) {
        return NT_ERR_NOT_FOUND;
    }

    nt_mutex_lock(&diag->lock);
    size_t count = diag->ring_count;
    if (!buf || buf_size == 0) {
        if (out_written) {
            *out_written = count + 1;
        }
        nt_mutex_unlock(&diag->lock);
        return NT_OK;
    }

    size_t to_copy = count < (buf_size - 1) ? count : (buf_size - 1);
    size_t start = (diag->ring_head + diag->ring_capacity - count) % diag->ring_capacity;
    size_t skip = count - to_copy;
    start = (start + skip) % diag->ring_capacity;

    for (size_t i = 0; i < to_copy; ++i) {
        buf[i] = diag->ring[(start + i) % diag->ring_capacity];
    }
    buf[to_copy] = '\0';
    if (out_written) {
        *out_written = to_copy;
    }
    nt_mutex_unlock(&diag->lock);
    return NT_OK;
}
