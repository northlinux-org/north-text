#include "base/nt_fixed.h"
#include "font/nt_cff_data.h"
#include "outline/nt_outline_internal.h"

#include <string.h>

#define TYPE2_STACK 513u
#define TYPE2_NESTING 10u
#define TYPE2_ONE 65536

typedef struct NtType2 {
    NtOutlineEmitter *emitter;
    const NtCffFont *font;
    const NtCffProgram *program;
    NtCffIndex global_subrs;
    NtCffIndex local_subrs;
    nt_font_table_view store;
    int32_t stack[TYPE2_STACK];
    int32_t registers[32];
    size_t count;
    uint32_t vsindex;
    uint32_t random;
    uint32_t remaining;
    uint32_t stems;
    int64_t x;
    int64_t y;
    bool cff2;
    bool width_seen;
    bool contour;
    bool ended;
    bool blended;
    bool component;
} NtType2;

static size_t stack_limit(const NtType2 *vm) { return vm->cff2 ? TYPE2_STACK : 48; }

static bool push(NtType2 *vm, int64_t number)
{
    if (vm->count >= stack_limit(vm) || number < INT32_MIN || number > INT32_MAX) {
        return false;
    }
    vm->stack[vm->count++] = (int32_t)number;
    return true;
}

static bool integer_operand(int32_t value, int32_t *out)
{
    *out = value / TYPE2_ONE;
    return value % TYPE2_ONE == 0;
}

static nt_status close_contour(NtType2 *vm)
{
    if (!vm->contour) {
        return NT_OK;
    }
    vm->contour = false;
    return nt_outline_emit(vm->emitter, NT_PATH_CLOSE, NULL);
}

static bool offset_point(NtType2 *vm, int32_t dx, int32_t dy, nt_point_26d6 *out)
{
    vm->x += dx;
    vm->y += dy;
    if (vm->program->has_matrix) {
        const double *m = vm->program->matrix;
        double scale = vm->emitter->instance->face->metrics.units_per_em / 1024.0;
        double x = (m[0] * (double)vm->x + m[2] * (double)vm->y + m[4] * TYPE2_ONE) * scale;
        double y = (m[1] * (double)vm->x + m[3] * (double)vm->y + m[5] * TYPE2_ONE) * scale;
        x += x < 0 ? -0.5 : 0.5;
        y += y < 0 ? -0.5 : 0.5;
        if (!(x > (double)INT32_MIN - 1 && x < (double)INT32_MAX + 1 && y > (double)INT32_MIN - 1 &&
              y < (double)INT32_MAX + 1))
            return false;
        *out = (nt_point_26d6){(int32_t)x, (int32_t)y};
        return true;
    }
    int64_t fx = (vm->x + (vm->x < 0 ? -512 : 512)) / 1024;
    int64_t fy = (vm->y + (vm->y < 0 ? -512 : 512)) / 1024;
    if (fx < INT32_MIN || fx > INT32_MAX || fy < INT32_MIN || fy > INT32_MAX) {
        return false;
    }
    *out = (nt_point_26d6){(int32_t)fx, (int32_t)fy};
    return true;
}

static nt_status type2_move(NtType2 *vm, int32_t dx, int32_t dy)
{
    nt_status status = close_contour(vm);
    if (status != NT_OK)
        return status;
    nt_point_26d6 p;
    if (!offset_point(vm, dx, dy, &p))
        return NT_ERR_OVERFLOW;
    vm->contour = true;
    return nt_outline_emit(vm->emitter, NT_PATH_MOVE, &p);
}

static nt_status type2_line(NtType2 *vm, int32_t dx, int32_t dy)
{
    if (!vm->contour)
        return NT_ERR_INVALID_FONT;
    nt_point_26d6 p;
    if (!offset_point(vm, dx, dy, &p))
        return NT_ERR_OVERFLOW;
    return nt_outline_emit(vm->emitter, NT_PATH_LINE, &p);
}

static nt_status type2_curve(NtType2 *vm, const int32_t *relative)
{
    if (!vm->contour)
        return NT_ERR_INVALID_FONT;
    nt_point_26d6 p[3];
    for (size_t i = 0; i < 3; ++i) {
        if (!offset_point(vm, relative[i * 2], relative[i * 2 + 1], &p[i])) {
            return NT_ERR_OVERFLOW;
        }
    }
    return nt_outline_emit(vm->emitter, NT_PATH_CUBIC, p);
}

static void skip_width(NtType2 *vm, bool optional)
{
    if (!vm->width_seen && !vm->cff2 && optional) {
        --vm->count;
        memmove(vm->stack, vm->stack + 1, vm->count * sizeof(vm->stack[0]));
    }
    vm->width_seen = true;
}

static nt_status stems(NtType2 *vm, NtReader *reader, bool mask)
{
    skip_width(vm, vm->count % 2 != 0);
    if (vm->count % 2 != 0 || vm->count / 2 > 96u - vm->stems) {
        return NT_ERR_INVALID_FONT;
    }
    vm->stems += (uint32_t)(vm->count / 2);
    vm->count = 0;
    return mask && !nt_read_bytes(reader, (vm->stems + 7u) / 8u) ? NT_ERR_INVALID_FONT : NT_OK;
}

static nt_status draw_lines(NtType2 *vm, uint32_t op)
{
    size_t width = op == 5 ? 2 : 1;
    if (!vm->count || vm->count % width)
        return NT_ERR_INVALID_FONT;
    bool horizontal = op == 6;
    for (size_t i = 0; i < vm->count; i += width) {
        int32_t dx = (width == 2 || horizontal) ? vm->stack[i] : 0;
        int32_t dy = width == 2 ? vm->stack[i + 1] : (horizontal ? 0 : vm->stack[i]);
        nt_status status = type2_line(vm, dx, dy);
        if (status != NT_OK)
            return status;
        horizontal = !horizontal;
    }
    return NT_OK;
}

static nt_status draw_curves(NtType2 *vm, uint32_t op)
{
    size_t count = vm->count;
    const int32_t *v = vm->stack;
    if (op == 8 || op == 24 || op == 25) {
        size_t tail = op == 8 ? 0 : (op == 24 ? 2 : 6);
        size_t width = op == 25 ? 2 : 6;
        if (count < width + tail || (count - tail) % width)
            return NT_ERR_INVALID_FONT;
        for (size_t i = 0; i < count - tail; i += width) {
            nt_status status = op == 25 ? type2_line(vm, v[i], v[i + 1]) : type2_curve(vm, v + i);
            if (status != NT_OK)
                return status;
        }
        if (op == 24)
            return type2_line(vm, v[count - 2], v[count - 1]);
        if (op == 25)
            return type2_curve(vm, v + count - 6);
        return NT_OK;
    }
    if (count < 4 || count % 4 > 1)
        return NT_ERR_INVALID_FONT;
    bool horizontal = op == 27 || op == 31;
    bool same = op == 26 || op == 27;
    int32_t initial = 0;
    if (same && count % 4) {
        initial = *v++;
        --count;
    }
    while (count >= 4) {
        int32_t last = !same && count == 5 ? v[4] : 0;
        int32_t curve[6];
        if (horizontal) {
            const int32_t tuple[] = {v[0],           initial, v[1], v[2], same ? v[3] : last,
                                     same ? 0 : v[3]};
            memcpy(curve, tuple, sizeof(curve));
        } else {
            const int32_t tuple[] = {initial,           v[0], v[1], v[2], same ? 0 : v[3],
                                     same ? v[3] : last};
            memcpy(curve, tuple, sizeof(curve));
        }
        nt_status status = type2_curve(vm, curve);
        if (status != NT_OK)
            return status;
        v += 4;
        count -= 4;
        initial = 0;
        if (!same)
            horizontal = !horizontal;
    }
    return NT_OK;
}

static bool negate_sum(int64_t value, int32_t *out)
{
    if (-value < INT32_MIN || -value > INT32_MAX)
        return false;
    *out = (int32_t)-value;
    return true;
}

static nt_status flex_curves(NtType2 *vm, uint32_t op)
{
    const int32_t *p = vm->stack;
    int32_t delta[12] = {0};
    size_t count = op == 34 ? 7 : (op == 35 ? 13 : (op == 36 ? 9 : 11));
    if (vm->count != count)
        return NT_ERR_INVALID_FONT;
    if (op == 34) {
        const int32_t args[] = {p[0], 0, p[1], p[2], p[3], 0, p[4], 0, p[5], 0, p[6], 0};
        memcpy(delta, args, sizeof(delta));
        if (!negate_sum(p[2], &delta[9]))
            return NT_ERR_OVERFLOW;
    } else if (op == 36) {
        const int32_t args[] = {p[0], p[1], p[2], p[3], p[4], 0, p[5], 0, p[6], p[7], p[8], 0};
        memcpy(delta, args, sizeof(delta));
        if (!negate_sum((int64_t)p[1] + p[3] + p[7], &delta[11]))
            return NT_ERR_OVERFLOW;
    } else {
        memcpy(delta, p, (op == 35 ? 12u : 10u) * sizeof(*p));
        if (op == 37) {
            int64_t dx = 0;
            int64_t dy = 0;
            for (size_t i = 0; i < 10; i += 2) {
                dx += p[i];
                dy += p[i + 1];
            }
            if ((dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy)) {
                delta[10] = p[10];
                if (!negate_sum(dy, &delta[11]))
                    return NT_ERR_OVERFLOW;
            } else {
                if (!negate_sum(dx, &delta[10]))
                    return NT_ERR_OVERFLOW;
                delta[11] = p[10];
            }
        }
    }
    nt_status status = type2_curve(vm, delta);
    return status == NT_OK ? type2_curve(vm, delta + 6) : status;
}

static nt_status blend(NtType2 *vm)
{
    int32_t number;
    if (!vm->count || !integer_operand(vm->stack[vm->count - 1], &number) || number <= 0) {
        return NT_ERR_INVALID_FONT;
    }
    int32_t scalars[TYPE2_STACK];
    size_t regions;
    nt_status status = nt_variation_scalars(vm->emitter->instance, vm->store, vm->vsindex, scalars,
                                            TYPE2_STACK, &regions);
    if (status != NT_OK || (size_t)number > (vm->count - 1) / (regions + 1)) {
        return NT_ERR_INVALID_FONT;
    }
    size_t first = vm->count - 1 - (size_t)number * (regions + 1);
    for (size_t i = 0; i < (size_t)number; ++i) {
        int64_t value = (int64_t)vm->stack[first + i] * TYPE2_ONE;
        for (size_t j = 0; j < regions; ++j) {
            value += (int64_t)vm->stack[first + (size_t)number + i * regions + j] * scalars[j];
        }
        value = (value + (value < 0 ? -32768 : 32768)) / TYPE2_ONE;
        if (value < INT32_MIN || value > INT32_MAX)
            return NT_ERR_OVERFLOW;
        vm->stack[first + i] = (int32_t)value;
    }
    vm->count = first + (size_t)number;
    vm->blended = true;
    return NT_OK;
}

static bool type2_number(NtType2 *vm, NtReader *reader, uint32_t op)
{
    if (op == 255) {
        const uint8_t *bytes = nt_read_bytes(reader, 4);
        return bytes && push(vm, nt_signed32(nt_be32(bytes)));
    }
    int32_t value;
    return nt_cff_small_integer(reader, op, &value) && push(vm, (int64_t)value * TYPE2_ONE);
}

static nt_status run_type2(NtType2 *vm, nt_font_table_view program, unsigned depth);

static nt_status call_subroutine(NtType2 *vm, const NtCffIndex *index, unsigned depth)
{
    int32_t subr;
    if (!vm->count || depth >= TYPE2_NESTING) {
        return NT_ERR_INVALID_FONT;
    }
    --vm->count;
    if (!integer_operand(vm->stack[vm->count], &subr)) {
        return NT_ERR_INVALID_FONT;
    }
    int64_t biased =
        (int64_t)subr + (index->count < 1240 ? 107 : (index->count < 33900 ? 1131 : 32768));
    nt_font_table_view program =
        biased >= 0 ? nt_cff_object(index, (uint32_t)biased) : (nt_font_table_view){0};
    return program.data ? run_type2(vm, program, depth + 1) : NT_ERR_INVALID_FONT;
}

static nt_status seac(NtType2 *vm)
{
    int32_t base_code, accent_code;
    if (vm->component || !integer_operand(vm->stack[2], &base_code) ||
        !integer_operand(vm->stack[3], &accent_code) || base_code < 0 || accent_code < 0)
        return NT_ERR_INVALID_FONT;
    uint32_t ids[2];
    nt_status status = nt_cff_seac_glyph(vm->font, (uint32_t)base_code, &ids[0]);
    if (status == NT_OK)
        status = nt_cff_seac_glyph(vm->font, (uint32_t)accent_code, &ids[1]);
    if (status != NT_OK)
        return NT_ERR_INVALID_FONT;
    status = close_contour(vm);
    for (size_t i = 0; status == NT_OK && i < 2; ++i) {
        NtCffProgram prog;
        status = nt_cff_program(vm->font, ids[i], &prog);
        if (status == NT_OK) {
            NtType2 component = {.emitter = vm->emitter,
                                 .font = vm->font,
                                 .program = &prog,
                                 .global_subrs = vm->global_subrs,
                                 .local_subrs = prog.locals,
                                 .x = i ? vm->stack[0] : 0,
                                 .y = i ? vm->stack[1] : 0,
                                 .remaining = vm->remaining,
                                 .random = vm->random,
                                 .component = true};
            status = run_type2(&component, prog.code, 0);
            vm->remaining = component.remaining;
        }
    }
    return status;
}

static nt_status escaped_op(NtType2 *vm, uint32_t op)
{
    if (op >= 34 && op <= 37) {
        nt_status status = flex_curves(vm, op);
        vm->count = 0;
        return status;
    }
    if (vm->cff2)
        return NT_ERR_INVALID_FONT;
    if (op == 0)
        return NT_OK;
    if (op == 23) {
        vm->random ^= vm->random << 13u;
        vm->random ^= vm->random >> 17u;
        vm->random ^= vm->random << 5u;
        return push(vm, 1u + (vm->random & 65535u)) ? NT_OK : NT_ERR_INVALID_FONT;
    }
    if (!vm->count)
        return NT_ERR_INVALID_FONT;
    size_t n = vm->count;
    int32_t b = vm->stack[n - 1];
    int32_t a = n > 1 ? vm->stack[n - 2] : 0;
    int64_t result;
    size_t pop = 2;
    if (op == 18) {
        --vm->count;
        return NT_OK;
    }
    switch (op) {
    case 3:
        result = a && b ? TYPE2_ONE : 0;
        break;
    case 4:
        result = a || b ? TYPE2_ONE : 0;
        break;
    case 5:
        result = b ? 0 : TYPE2_ONE;
        pop = 1;
        break;
    case 9:
        result = b < 0 ? -(int64_t)b : b;
        pop = 1;
        break;
    case 10:
        result = (int64_t)a + b;
        break;
    case 11:
        result = (int64_t)a - b;
        break;
    case 12:
        if (!b)
            return NT_ERR_INVALID_FONT;
        result = (int64_t)a * TYPE2_ONE / b;
        break;
    case 14:
        result = -(int64_t)b;
        pop = 1;
        break;
    case 15:
        result = a == b ? TYPE2_ONE : 0;
        break;
    case 20:
    case 21: {
        int32_t index;
        if (!integer_operand(b, &index) || index < 0 || index >= 32 || (op == 20 && n < 2)) {
            return NT_ERR_INVALID_FONT;
        }
        if (op == 20) {
            vm->registers[index] = a;
            vm->count -= 2;
            return NT_OK;
        }
        result = vm->registers[index];
        pop = 1;
        break;
    }
    case 22:
        if (n < 4)
            return NT_ERR_INVALID_FONT;
        result = a <= b ? vm->stack[n - 4] : vm->stack[n - 3];
        pop = 4;
        break;
    case 24:
        result = (int64_t)a * b / TYPE2_ONE;
        break;
    case 26: {
        if (b < 0)
            return NT_ERR_INVALID_FONT;
        uint64_t radicand = (uint64_t)b * TYPE2_ONE;
        uint64_t low = 0;
        uint64_t high = UINT64_C(1) << 24u;
        while (low + 1 < high) {
            uint64_t m = (low + high) / 2;
            if (m * m <= radicand)
                low = m;
            else
                high = m;
        }
        result = (int64_t)low;
        pop = 1;
        break;
    }
    case 27:
        result = b;
        pop = 0;
        break;
    case 28:
        if (n < 2)
            return NT_ERR_INVALID_FONT;
        vm->stack[n - 2] = b;
        vm->stack[n - 1] = a;
        return NT_OK;
    case 29: {
        int32_t index;
        if (n < 2 || !integer_operand(b, &index))
            return NT_ERR_INVALID_FONT;
        size_t i = index <= 0 ? 0 : (size_t)index;
        if (i > n - 2)
            i = n - 2;
        result = vm->stack[n - 2 - i];
        pop = 1;
        break;
    }
    case 30: {
        int32_t num;
        int32_t shift;
        if (n < 2 || !integer_operand(a, &num) || !integer_operand(b, &shift) || num < 0 ||
            (size_t)num > n - 2)
            return NT_ERR_INVALID_FONT;
        vm->count -= 2;
        if (num) {
            shift %= num;
            if (shift < 0)
                shift += num;
            int32_t rotated[48];
            size_t first = vm->count - (size_t)num;
            for (size_t i = 0; i < (size_t)num; ++i) {
                rotated[(i + (size_t)shift) % (size_t)num] = vm->stack[first + i];
            }
            memcpy(vm->stack + first, rotated, (size_t)num * sizeof(*rotated));
        }
        return NT_OK;
    }
    default:
        return NT_ERR_INVALID_FONT;
    }
    if (pop > n)
        return NT_ERR_INVALID_FONT;
    vm->count -= pop;
    return push(vm, result) ? NT_OK : NT_ERR_OVERFLOW;
}

static nt_status run_type2(NtType2 *vm, nt_font_table_view program, unsigned depth)
{
    NtReader reader = {program, 0};
    while (reader.cursor < program.size && !vm->ended) {
        if (!vm->remaining)
            return NT_ERR_INVALID_FONT;
        --vm->remaining;
        uint32_t op = *nt_read_bytes(&reader, 1);
        if (op == 28 || op >= 32) {
            if (!type2_number(vm, &reader, op))
                return NT_ERR_INVALID_FONT;
            continue;
        }
        nt_status status;
        bool clear_stack = true;
        switch (op) {
        case 1:
        case 3:
        case 18:
        case 23:
        case 19:
        case 20:
            status = stems(vm, &reader, op == 19 || op == 20);
            break;
        case 4:
        case 21:
        case 22: {
            size_t needed = op == 21 ? 2 : 1;
            skip_width(vm, vm->count == needed + 1);
            if (vm->count != needed)
                return NT_ERR_INVALID_FONT;
            status =
                type2_move(vm, op == 4 ? 0 : vm->stack[0], op == 22 ? 0 : vm->stack[needed - 1]);
            break;
        }
        case 5:
        case 6:
        case 7:
            status = draw_lines(vm, op);
            break;
        case 8:
        case 24:
        case 25:
        case 26:
        case 27:
        case 30:
        case 31:
            status = draw_curves(vm, op);
            break;
        case 10:
        case 29:
            status = call_subroutine(vm, op == 10 ? &vm->local_subrs : &vm->global_subrs, depth);
            clear_stack = false;
            break;
        case 11:
            return depth ? NT_OK : NT_ERR_INVALID_FONT;
        case 12: {
            const uint8_t *escaped = nt_read_bytes(&reader, 1);
            if (!escaped)
                return NT_ERR_INVALID_FONT;
            status = escaped_op(vm, *escaped);
            clear_stack = false;
            break;
        }
        case 14:
            if (vm->cff2)
                return NT_ERR_INVALID_FONT;
            skip_width(vm, vm->count == 1 || vm->count == 5);
            vm->ended = true;
            if (vm->count)
                return vm->count == 4 ? seac(vm) : NT_ERR_INVALID_FONT;
            return close_contour(vm);
        case 15: {
            int32_t value;
            if (!vm->cff2 || vm->blended || vm->count != 1 ||
                !integer_operand(vm->stack[0], &value) || value < 0)
                return NT_ERR_INVALID_FONT;
            vm->vsindex = (uint32_t)value;
            status = NT_OK;
            break;
        }
        case 16:
            if (!vm->cff2)
                return NT_ERR_INVALID_FONT;
            status = blend(vm);
            clear_stack = false;
            break;
        default:
            return NT_ERR_INVALID_FONT;
        }
        if (status != NT_OK)
            return status;
        if (clear_stack)
            vm->count = 0;
    }
    if (vm->ended || (vm->cff2 && depth))
        return NT_OK;
    return vm->cff2 && !vm->count ? close_contour(vm) : NT_ERR_INVALID_FONT;
}

nt_status nt_cff_outline(NtOutlineEmitter *emitter, uint32_t glyph, bool cff2)
{
    NtCffFont font;
    nt_status status = nt_cff_font_init(emitter->instance->face, cff2, &font);
    if (status != NT_OK)
        return status;
    NtCffProgram program;
    status = nt_cff_program(&font, glyph, &program);
    if (status != NT_OK)
        return status;
    NtType2 vm = {.emitter = emitter,
                  .font = &font,
                  .program = &program,
                  .local_subrs = program.locals,
                  .global_subrs = font.globals,
                  .store = font.store,
                  .vsindex = program.vsindex,
                  .remaining = 1048576u,
                  .random = 0x9E3779B9u ^ glyph,
                  .cff2 = cff2};
    return run_type2(&vm, program.code, 0);
}
