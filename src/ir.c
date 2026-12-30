#include "compiler.h"
#include "standard.h"
#include <inttypes.h>
#include <stdlib.h>

static const char *const library_names[] = {
#define COX_STD(id, ns, name, count, sig, example) #ns "." #name,
#include "standard.def"
#undef COX_STD
};
static const char *const op_names[] = {
    "const", "load", "store", "drop", "dup", "add", "sub", "mul", "div", "mod",
    "neg", "eq", "ne", "lt", "le", "gt", "ge", "not", "jmp", "jz", "jnz",
    "call", "ret", "rt", "peek"
};
static const char *const prim_names[] = {
    "str", "retain", "release", "print_int", "print_bool", "print_str",
    "newline", "assert", "streq", "concat", "len_str", "byte", "slice", "text_int",
    "text_bool", "array", "repeat", "len_array", "index", "set", "push", "record",
    "field", "some", "unwrap", "get", "parse_int", "read", "line", "args", "split",
    "trim", "contains", "join", "chr", "range", "update", "flush",
    "map_new", "map_set", "map_index", "map_get", "map_has",
    "map_len", "map_keys", "map_values", "map_remove", "float",
    "int", "fadd", "fsub", "fmul", "fdiv",
    "feq", "fne", "flt", "fle", "fgt",
    "fge", "fneg", "print_float", "text_float", "parse_float",
    "library",
};
_Static_assert(sizeof(op_names)/sizeof(*op_names) == OP_COUNT, "missing opcode");
_Static_assert(sizeof(prim_names)/sizeof(*prim_names) == CX_PRIMITIVE_COUNT, "missing primitive");

static void require(int ok, const Function *f, int pc) {
    if (!ok) {
        fprintf(stderr, "cox: invalid internal IR in %s at %d\n", f->name, pc);
        exit(2);
    }
}

// A merge must have the same stack height along every incoming edge.
// Each instruction is enqueued at most once.
static void edge(Function *f, int pc, int d, int *queue, int *n) {
    require(pc >= 0 && pc < f->count, f, pc);
    Insn *i = &f->code[pc];
    if (i->depth == -1) {
        i->depth = d;
        queue[(*n)++] = pc;
    } else require(i->depth == d, f, pc);
}

void verify(Program *p) {
    for (int k = 0; k < p->count; ++k) {
        Function *f = &p->funcs[k];
        f->max_stack = 0;
        int *queue = malloc((size_t)f->count * sizeof(int));
        if (!queue) { perror("cox"); exit(2); }
        for (int j = 0; j < f->count; ++j) f->code[j].depth = -1;
        int n = 0;
        edge(f, 0, 0, queue, &n);
        while (n) {
            int pc = queue[--n];
            Insn *i = &f->code[pc];
            int take = 0, give = 1;
            switch (i->op) {
            case OP_LOAD: case OP_STORE:
                require(i->a >= 0 && i->a < f->nlocals, f, pc);
                if (i->op == OP_STORE) { take = 1; give = 0; }
                break;
            case OP_PEEK:
                require(i->a >= 0 && i->a < f->nlocals, f, pc);
                require(i->b == CX_LEN_ARRAY || i->b == CX_LEN_STR ||
                        i->b == CX_BYTE || i->b == CX_INDEX, f, pc);
                take = i->b == CX_INDEX || i->b == CX_BYTE;
                break;
            case OP_CONST: break;
            case OP_DUP: take = 1; give = 2; break;
            case OP_DROP: case OP_JZ: case OP_JNZ: take = 1; give = 0; break;
            case OP_JMP: give = 0; break;
            case OP_NEG: case OP_NOT: take = 1; break;
            case OP_RET: require(i->depth == 1, f, pc); continue;
            case OP_CALL:
                require(i->a >= 0 && i->a < p->count, f, pc);
                take = p->funcs[i->a].nargs;
                break;
            case OP_RT:
                require(i->a >= 0 && i->a < CX_PRIMITIVE_COUNT && i->b >= 0, f, pc);
                if (i->a == CX_STR) require(i->imm >= 0 && i->imm < p->nliterals, f, pc);
                if (i->a == CX_LIBRARY)
                    require(i->imm >= 0 && i->imm < STD_COUNT * STD_SCALE, f, pc);
                take = i->b;
                break;
            default: require(i->op >= OP_ADD && i->op <= OP_GE, f, pc); take = 2;
            }
            require(i->depth >= take, f, pc);
            int d = i->depth - take + give;
            if (d > f->max_stack) f->max_stack = d;
            if (i->op == OP_JMP || i->op == OP_JZ || i->op == OP_JNZ)
                edge(f, i->a, d, queue, &n);
            if (i->op != OP_JMP) edge(f, pc + 1, d, queue, &n);
        }
        free(queue);
        if (f->nlocals + f->max_stack > CX_STACK_SLOTS) {
            fprintf(stderr, "cox: function %s exceeds the stack limit\n", f->name);
            exit(1);
        }
    }
}

void disassemble(const Program *p, FILE *out) {
    for (int k = 0; k < p->count; k++) {
        const Function *f = &p->funcs[k];
        fprintf(out, "%s/%d  locals=%d stack=%d%s\n", f->name, f->nargs,
                f->nlocals, f->max_stack, k == p->entry ? "  [entry]" : "");
        for (int j = 0; j < f->count; j++) {
            Insn i = f->code[j];
            if (i.depth < 0) continue;
            fprintf(out, "  %04d  L%-4u %3d  %-7s", j, i.line, i.depth, op_names[i.op]);
            switch (i.op) {
            case OP_PEEK: fprintf(out, "%s local %d", prim_names[i.b], i.a); break;
            case OP_CONST: fprintf(out, "%" PRId64, i.imm); break;
            case OP_CALL: fprintf(out, "%s", p->funcs[i.a].name); break;
            case OP_LOAD: case OP_STORE: case OP_JMP: case OP_JZ: case OP_JNZ:
                fprintf(out, "%d", i.a); break;
            case OP_RT:
                if (i.a == CX_LIBRARY) fprintf(out, "%s/%d", library_names[i.imm / STD_SCALE], i.b);
                else fprintf(out, "%s/%d  %" PRId64, prim_names[i.a], i.b, i.imm);
                break;
            default: break;
            }
            fputc('\n', out);
        }
        fputc('\n', out);
    }
}

// The front end emits explicit ownership operations. Keep this pass small:
// an ownership change must be confined to a single straight-line region.
// Verification runs before and after rewriting, including in release builds.
static int branch(Opcode op) {
    return op == OP_JMP || op == OP_JZ || op == OP_JNZ;
}

static int primitive(Insn i, int op) {
    return i.op == OP_RT && i.a == op;
}

static void shorten_borrow(Function *f, int pos, const unsigned char *target,
                           unsigned char *removed) {
    Insn *v = f->code;
    int slot = v[pos].a, base = v[pos].depth;
    if (target[pos+1] || !primitive(v[pos+1], CX_RETAIN)) return;
    // Limit lookahead so malformed or very large expressions stay linear.
    for (int j = pos+2; j < f->count && j < pos+96; j++) {
        Insn *op = &v[j];
        if (target[j] || branch(op->op) || op->op == OP_RET ||
            op->op == OP_STORE || op->op == OP_CALL || op->op == OP_DUP) return;
        if (op->op == OP_RT && op->depth - op->b == base) {
            if (op->a == CX_LEN_ARRAY || op->a == CX_LEN_STR || op->a == CX_BYTE ||
                (op->a == CX_INDEX && !op->imm)) {
                // Only scalar elements can escape without retaining a child.
                removed[pos] = removed[pos+1] = 1;
                op->b = op->a;
                op->a = slot;
                op->op = OP_PEEK;
            } else if (op->a == CX_SET && j >= pos+7 && j+1 < f->count &&
                       v[j-3].op == OP_LOAD && v[j-3].a == slot &&
                       primitive(v[j-2], CX_RELEASE) && v[j-1].op == OP_DROP &&
                       v[j+1].op == OP_STORE && v[j+1].a == slot && !target[j+1]) {
                // Transfer the local's owner directly into the update. All
                // other reads of this slot finished before the old release.
                removed[pos+1] = 1;
                removed[j-3] = removed[j-2] = removed[j-1] = 1;
            }
            return;
        }
        // Never follow the borrowed word through another consuming operation.
        int take = op->op == OP_RT ? op->b :
                   op->op == OP_CONST || op->op == OP_LOAD ? 0 :
                   op->op == OP_DROP || op->op == OP_NEG || op->op == OP_NOT ? 1 : 2;
        if (op->depth - take <= base) return;
    }
}

static int eval_const(Opcode op, int64_t a, int64_t b, int64_t *out) {
    switch (op) {
    case OP_ADD: return !__builtin_add_overflow(a, b, out);
    case OP_SUB: return !__builtin_sub_overflow(a, b, out);
    case OP_MUL: return !__builtin_mul_overflow(a, b, out);
    case OP_DIV: case OP_MOD:
        if (b == 0 || (a == INT64_MIN && b == -1)) return 0;
        *out = op == OP_DIV ? a / b : a % b;
        return 1;
    case OP_EQ: *out = a == b; return 1;
    case OP_NE: *out = a != b; return 1;
    case OP_LT: *out = a < b; return 1;
    case OP_GT: *out = a > b; return 1;
    case OP_LE: *out = a <= b; return 1;
    case OP_GE: *out = a >= b; return 1;
    default: return 0;
    }
}

static void *scratch(int n, size_t size) {
    void *p = calloc(n ? (size_t)n : 1, size);
    if (!p) { perror("cox"); exit(2); }
    return p;
}

void optimize(Program *p) {
    for (int k = 0; k < p->count; k++) {
        Function *f = &p->funcs[k];
        int n = f->count;
        Insn *v = f->code;
        unsigned char *target = scratch(n,1), *removed = scratch(n,1);
        int *pc = scratch(n, sizeof(int));
        int *initial = scratch(f->nlocals, sizeof(int));
        for (int i = 0; i < n; i++)
            if (v[i].depth >= 0 && branch(v[i].op)) target[v[i].a] = 1;
        for (int i = 0; i < n; i++) {
            if (v[i].depth < 0) { removed[i] = 1; continue; }
            if (v[i].op == OP_STORE) {
                int slot = v[i].a;
                initial[slot] = !initial[slot] && i && !target[i] &&
                    v[i-1].op == OP_CONST && v[i-1].depth >= 0 ? i : -1;
            }
            if (v[i].op == OP_LOAD && i+1 < n)
                shorten_borrow(f, i, target, removed);
        }
        // A source local is always initialized before use. Propagate only a
        // unique, unconditional literal store, never a loop-carried update.
        for (int i = 0; i < n; i++) {
            if (removed[i] || v[i].op != OP_LOAD || v[i].a < f->nargs) continue;
            int init = initial[v[i].a];
            if (init > 0 && init < i) {
                v[i].op = OP_CONST;
                v[i].imm = v[init-1].imm;
                v[i].a = 0;
            }
        }
        int dst = 0, block = 0;
        for (int i = 0; i < n; i++) {
            pc[i] = dst;
            if (target[i]) block = dst;
            if (removed[i]) continue;
            Insn in = v[i];
            int64_t folded;
            if (dst >= block+2 && v[dst-2].op == OP_CONST && v[dst-1].op == OP_CONST &&
                eval_const(in.op, v[dst-2].imm, v[dst-1].imm, &folded)) {
                // Trapping expressions remain in place with their line number.
                dst -= 2;
                in.op = OP_CONST;
                in.imm = folded;
            }
            v[dst++] = in;
            if (branch(in.op)) block = dst;
        }
        f->count = dst;
        for (int i = 0; i < dst; i++) if (branch(v[i].op)) v[i].a = pc[v[i].a];
        free(initial); free(removed); free(pc); free(target);
    }
}
