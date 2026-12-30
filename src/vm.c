// The portable executor uses the exact same instructions and value ABI as AOT.
#include "ir.h"
#include "posix.h"

typedef struct {
    const Function *fn;
    const Insn *ip;
    Value *base;
} Frame;

static Value *enter(const Function *fn, Frame *frame, Value *base,
                    Value *limit, uint32_t line) {
    if (limit - base < fn->nlocals + fn->max_stack) cx_fail(FAULT_STACK, line);
    frame->fn = fn;
    frame->ip = fn->code;
    frame->base = base;
    memset(base + fn->nargs, 0, (size_t)(fn->nlocals - fn->nargs) * sizeof(Value));
    return base + fn->nlocals;
}

int vm_run(const Program *p, int argc, char **argv) {
    cx_init(argc, argv);
    Value *data = calloc(CX_STACK_SLOTS, sizeof(Value));
    Frame *frames = calloc(CX_MAX_DEPTH, sizeof(Frame));
    if (!data || !frames) cx_fail(FAULT_MEMORY, 0);
    Frame *f = frames;
    Value *end = data + CX_STACK_SLOTS;
    Value *sp = enter(&p->funcs[p->entry], f, data, end, 0);
    for (;;) {
        const Insn *i = f->ip++;
        int64_t x, y, z;
        switch (i->op) {
        case OP_CONST: *sp++ = (Value)i->imm; break;
        case OP_LOAD: *sp++ = f->base[i->a]; break;
        case OP_STORE: f->base[i->a] = *--sp; break;
        case OP_DROP: sp--; break;
        case OP_DUP: sp[0] = sp[-1]; sp++; break;
        case OP_ADD:
            if (__builtin_add_overflow((int64_t)sp[-2], (int64_t)sp[-1], &z))
                cx_fail(FAULT_OVERFLOW, i->line);
            sp[-2] = (Value)z; sp--; break;
        case OP_SUB:
            if (__builtin_sub_overflow((int64_t)sp[-2], (int64_t)sp[-1], &z))
                cx_fail(FAULT_OVERFLOW, i->line);
            sp[-2] = (Value)z; sp--; break;
        case OP_MUL:
            if (__builtin_mul_overflow((int64_t)sp[-2], (int64_t)sp[-1], &z))
                cx_fail(FAULT_OVERFLOW, i->line);
            sp[-2] = (Value)z; sp--; break;
        case OP_DIV: case OP_MOD:
            y = (int64_t)*--sp;
            x = (int64_t)sp[-1];
            if (!y) cx_fail(FAULT_ZERO, i->line);
            if (x == INT64_MIN && y == -1) cx_fail(FAULT_OVERFLOW, i->line);
            sp[-1] = (Value)(i->op == OP_DIV ? x / y : x % y);
            break;
        case OP_NEG:
            if (sp[-1] == (Value)INT64_MIN) cx_fail(FAULT_OVERFLOW, i->line);
            sp[-1] = 0 - sp[-1]; break;
        case OP_EQ: sp[-2] = sp[-2] == sp[-1]; sp--; break;
        case OP_NE: sp[-2] = sp[-2] != sp[-1]; sp--; break;
        case OP_LT: sp[-2] = (int64_t)sp[-2] < (int64_t)sp[-1]; sp--; break;
        case OP_LE: sp[-2] = (int64_t)sp[-2] <= (int64_t)sp[-1]; sp--; break;
        case OP_GT: sp[-2] = (int64_t)sp[-2] > (int64_t)sp[-1]; sp--; break;
        case OP_GE: sp[-2] = (int64_t)sp[-2] >= (int64_t)sp[-1]; sp--; break;
        case OP_NOT: sp[-1] = !sp[-1]; break;
        case OP_JMP: f->ip = f->fn->code + i->a; break;
        case OP_JZ: if (!*--sp) f->ip = f->fn->code + i->a; break;
        case OP_JNZ: if (*--sp) f->ip = f->fn->code + i->a; break;
        case OP_CALL: {
            if (f + 1 == frames + CX_MAX_DEPTH) cx_fail(FAULT_STACK, i->line);
            const Function *callee = &p->funcs[i->a];
            sp = enter(callee, ++f, sp - callee->nargs, end, i->line);
            break;
        }
        case OP_RET: {
            Value v = sp[-1];
            if (f == frames) {
                cx_flush();
                free(frames); free(data);
                return (int)(v & 255);
            }
            sp = f->base;
            *sp++ = v;
            f--;
            break;
        }
        case OP_PEEK: {
            Value idx = i->b == CX_BYTE || i->b == CX_INDEX ? *--sp : 0;
            *sp++ = cx_peek(i->b, f->base[i->a], idx, i->line);
            break;
        }
        case OP_RT: {
            int64_t imm = i->a == CX_STR ? (int64_t)(intptr_t)p->literals[i->imm] : i->imm;
            sp -= i->b;
            Value v = cx_op((uint32_t)i->a, imm, sp, (uint32_t)i->b, i->line);
            *sp++ = v;
            break;
        }
        default: cx_fail(FAULT_INVALID, i->line);
        }
    }
}
