#ifndef NT_BASE_NT_STATUS_INTERNAL_H
#define NT_BASE_NT_STATUS_INTERNAL_H

#include "nt_base.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NT_ERROR_MAX_FRAMES 16

typedef struct NtErrorFrame {
    const char *file;
    int line;
    const char *function;
    const char *context;
} NtErrorFrame;

typedef struct NtErrorTrace {
    nt_status status;
    uint32_t subsystem;
    uint32_t table_tag;
    uint64_t byte_offset;
    size_t depth;
    NtErrorFrame frames[NT_ERROR_MAX_FRAMES];
} NtErrorTrace;

static inline NtErrorTrace nt_err_create(nt_status status, uint32_t subsystem, uint32_t table_tag,
                                         uint64_t byte_offset, const char *file, int line,
                                         const char *func, const char *context)
{
    NtErrorTrace err = {0};
    err.status = status;
    err.subsystem = subsystem;
    err.table_tag = table_tag;
    err.byte_offset = byte_offset;
    err.depth = 1;
    err.frames[0].file = file;
    err.frames[0].line = line;
    err.frames[0].function = func;
    err.frames[0].context = context;
    return err;
}

static inline void nt_err_push(NtErrorTrace *err, const char *file, int line, const char *func,
                               const char *context)
{
    if (err && err->depth < NT_ERROR_MAX_FRAMES) {
        NtErrorFrame *frame = &err->frames[err->depth++];
        frame->file = file;
        frame->line = line;
        frame->function = func;
        frame->context = context;
    }
}

void nt_err_to_public(const NtErrorTrace *trace, nt_error *out_err);

#define NT_ERR_CREATE(status, subsys, context)                                                     \
    nt_err_create((status), (subsys), 0u, 0u, __FILE__, __LINE__, __func__, (context))

#define NT_ERR_CREATE_FONT(status, subsys, tag, off, context)                                      \
    nt_err_create((status), (subsys), (tag), (off), __FILE__, __LINE__, __func__, (context))

#define NT_ERR_PUSH(err_ptr, context)                                                              \
    nt_err_push((err_ptr), __FILE__, __LINE__, __func__, (context))

#define NT_DEFINE_RESULT(Type, Name)                                                               \
    typedef struct Name##Result {                                                                  \
        bool ok;                                                                                   \
        union {                                                                                    \
            Type value;                                                                            \
            NtErrorTrace err;                                                                      \
        };                                                                                         \
    } Name##Result;                                                                                \
    static inline Name##Result Name##_ok(Type val)                                                 \
    {                                                                                              \
        Name##Result res;                                                                          \
        res.ok = true;                                                                             \
        res.value = val;                                                                           \
        return res;                                                                                \
    }                                                                                              \
    static inline Name##Result Name##_err(NtErrorTrace err)                                        \
    {                                                                                              \
        Name##Result res;                                                                          \
        res.ok = false;                                                                            \
        res.err = err;                                                                             \
        return res;                                                                                \
    }

NT_DEFINE_RESULT(void *, NtPtr)
NT_DEFINE_RESULT(int, NtInt)
NT_DEFINE_RESULT(size_t, NtSize)
NT_DEFINE_RESULT(bool, NtBool)

#define NT_RESULT_OK(Name, val) Name##_ok(val)
#define NT_RESULT_ERR(Name, err) Name##_err(err)

#define NT_TRY_ASSIGN(ResultType, dest, expr, err_out, cleanup_label)                              \
    do {                                                                                           \
        ResultType nt_try_res_ = (expr);                                                           \
        if (!nt_try_res_.ok) {                                                                     \
            (err_out) = nt_try_res_.err;                                                           \
            NT_ERR_PUSH(&(err_out), #expr);                                                        \
            goto cleanup_label;                                                                    \
        }                                                                                          \
        (dest) = nt_try_res_.value;                                                                \
    } while (0)

#define NT_TRY_CHECK(expr, err_out, cleanup_label)                                                 \
    do {                                                                                           \
        NtBoolResult nt_try_res_ = (expr);                                                         \
        if (!nt_try_res_.ok) {                                                                     \
            (err_out) = nt_try_res_.err;                                                           \
            NT_ERR_PUSH(&(err_out), #expr);                                                        \
            goto cleanup_label;                                                                    \
        }                                                                                          \
    } while (0)

#define NT_TRY_RETURN(ResultType, ReturnName, dest, expr)                                          \
    do {                                                                                           \
        ResultType nt_try_res_ = (expr);                                                           \
        if (!nt_try_res_.ok) {                                                                     \
            NtErrorTrace nt_try_err_ = nt_try_res_.err;                                            \
            NT_ERR_PUSH(&nt_try_err_, #expr);                                                      \
            return NT_RESULT_ERR(ReturnName, nt_try_err_);                                         \
        }                                                                                          \
        (dest) = nt_try_res_.value;                                                                \
    } while (0)

#endif
