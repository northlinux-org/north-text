#ifndef NT_UNICODE_INTERNAL_H
#define NT_UNICODE_INTERNAL_H

#include "base/nt_context_internal.h"

static inline NtArena nt_unicode_scratch_arena(const nt_context *ctx, nt_scratch scratch)
{
    const nt_allocator *fallback =
        ctx && (ctx->flags & NT_CONTEXT_FLAG_SCRATCH_FALLBACK) ? &ctx->allocator : NULL;
    return nt_arena_from_scratch(scratch, fallback);
}

#endif
