#ifndef NORTH_TEXT_NT_BASE_H
#define NORTH_TEXT_NT_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

#if defined(NT_SHARED)
#if defined(_WIN32)
#if defined(NT_EXPORTS)
#define NT_API __declspec(dllexport)
#else
#define NT_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define NT_API __attribute__((visibility("default")))
#else
#define NT_API
#endif
#else
#define NT_API
#endif

typedef enum nt_status {
    NT_OK = 0,
    NT_ERR_INVALID_ARGUMENT = 1,
    NT_ERR_OUT_OF_MEMORY = 2,
    NT_ERR_SCRATCH_EXHAUSTED = 3,
    NT_ERR_MALFORMED_UTF8 = 4,
    NT_ERR_INVALID_FONT = 5,
    NT_ERR_UNSUPPORTED = 6,
    NT_ERR_NOT_FOUND = 7,
    NT_ERR_DEVICE_LOST = 8,
    NT_ERR_CANCELLED = 9,
    NT_ERR_IO = 10,
    NT_ERR_OVERFLOW = 11,
    NT_ERR_INTERNAL = 12,
    NT_ERR_BUFFER_TOO_SMALL = 13,
    NT_ERR_MALFORMED_UTF16 = 14,
    NT_ERR_MALFORMED_UTF32 = 15
} nt_status;

typedef enum nt_subsystem {
    NT_SUBSYSTEM_NONE = 0,
    NT_SUBSYSTEM_BASE = 1,
    NT_SUBSYSTEM_UNICODE = 2,
    NT_SUBSYSTEM_FONT = 3,
    NT_SUBSYSTEM_OUTLINE = 4,
    NT_SUBSYSTEM_RASTER = 5,
    NT_SUBSYSTEM_OPENTYPE = 6,
    NT_SUBSYSTEM_SHAPE = 7,
    NT_SUBSYSTEM_FONTDB = 8,
    NT_SUBSYSTEM_LAYOUT = 9,
    NT_SUBSYSTEM_COLOR = 10,
    NT_SUBSYSTEM_RENDER = 11,
    NT_SUBSYSTEM_GPU = 12
} nt_subsystem;

typedef enum nt_diag_level {
    NT_DIAG_TRACE = 0,
    NT_DIAG_DEBUG = 1,
    NT_DIAG_INFO = 2,
    NT_DIAG_WARN = 3,
    NT_DIAG_ERROR = 4,
    NT_DIAG_FATAL = 5
} nt_diag_level;

typedef struct nt_allocator {
    void *(*alloc)(void *user, size_t size, size_t align);
    void *(*realloc)(void *user, void *ptr, size_t old_size, size_t new_size, size_t align);
    void (*free)(void *user, void *ptr, size_t size);
    void *user;
} nt_allocator;

typedef struct nt_scratch {
    void *data;
    size_t size;
} nt_scratch;

typedef struct nt_error {
    nt_status status;
    uint32_t subsystem;
    uint32_t table_tag;
    uint64_t byte_offset;
    char message[160];
} nt_error;

typedef void (*nt_diag_fn)(void *user, nt_diag_level level, const char *subsystem,
                           const char *message);

typedef struct nt_context nt_context;
typedef struct nt_job nt_job;

typedef void (*nt_task_fn)(void *user);
typedef void (*nt_parallel_for_fn)(void *user, size_t index);

typedef struct nt_scheduler {
    size_t struct_size;
    void *user;
    nt_status (*submit)(void *user, nt_task_fn fn, void *task_user, nt_job **out_job);
    nt_status (*parallel_for)(void *user, size_t count, nt_parallel_for_fn fn, void *task_user);
    void (*wait_idle)(void *user);
} nt_scheduler;

#define NT_CONTEXT_FLAG_NONE 0u
#define NT_CONTEXT_FLAG_SCRATCH_FALLBACK (1u << 0u)
#define NT_CONTEXT_FLAG_DIAG_RING (1u << 1u)

typedef struct nt_context_desc {
    size_t struct_size;
    nt_allocator allocator;
    nt_diag_fn diag;
    void *diag_user;
    nt_diag_level diag_min_level;
    uint32_t worker_threads;
    uint32_t task_queue_capacity;
    const nt_scheduler *scheduler;
    uint32_t flags;
    size_t diag_ring_capacity;
} nt_context_desc;

static inline nt_context_desc nt_context_desc_default(void)
{
    nt_context_desc desc = {0};
    desc.struct_size = sizeof(nt_context_desc);
    desc.diag_min_level = NT_DIAG_WARN;
    desc.diag_ring_capacity = 4096;
    return desc;
}

NT_API const char *nt_status_to_string(nt_status status);

NT_API nt_status nt_context_create(const nt_context_desc *desc, nt_context **out_ctx,
                                   nt_error *out_err);
NT_API nt_context *nt_context_retain(nt_context *ctx);
NT_API void nt_context_release(nt_context *ctx);

NT_API nt_status nt_context_diag_dump(const nt_context *ctx, char *buf, size_t buf_size,
                                      size_t *out_written);

NT_API nt_job *nt_job_retain(nt_job *job);
NT_API void nt_job_release(nt_job *job);
NT_API nt_status nt_job_wait(nt_job *job);
NT_API bool nt_job_is_done(const nt_job *job);
NT_API void nt_job_cancel(nt_job *job);
NT_API bool nt_job_is_cancelled(const nt_job *job);
NT_API nt_status nt_job_status(const nt_job *job);

#if defined(__cplusplus)
}
#endif

#endif
