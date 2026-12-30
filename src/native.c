/* A direct x86-64 emitter for the verified Cox instruction stream.
 *
 * r15 points to this frame (arguments, other locals, expression slots).
 * r13 is the end of the value stack and r12d counts remaining calls. A
 * generated function receives its frame in rdi and call-site line in esi,
 * saves its caller's r15, and returns a value in rax. Native rsp stays
 * 16-byte aligned at call sites, including calls to the SysV C runtime.
 *
 * Slot displacements follow from the verifier's exact stack heights. Straight
 * line code can keep the top word in rax. At each branch and merge all
 * live expression slots are in memory. Hot locals can stay in rbx, rbp and r14
 * across branches and calls. Unreachable instructions emit no bytes.
 */
#include "ir.h"
#include "x86_rt.h"
#include "x86_core_rt.h"
#include "object.h"
#include <elf.h>
#include <limits.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t address, pending;
    bool target;
    int lhs, index; // Delayed OP_LOAD sources, encoded as slot + 1.
} Label;

enum { INIT, ALLOC, EXIT, FAIL, PRIMITIVE, NHELPERS };
static const uint32_t core_offsets[NHELPERS] = {
    CORE_cx_init, CORE_os_alloc, CORE_os_exit, CORE_cx_fail, CORE_cx_op
};
static const uint32_t helper_offsets[NHELPERS] = {
    [INIT] = RT_cx_init, [ALLOC] = RT_os_alloc, [EXIT] = RT_os_exit,
    [FAIL] = RT_cx_fail, [PRIMITIVE] = RT_cx_op
};

typedef struct {
    unsigned char *data;
    uint32_t size, capacity;
    Label *functions, *pc, helpers[NHELPERS];
    uint32_t *literals;
    uint32_t entry, overflow, zero, stack, bounds, floating;
    bool extended;
    int hot_bx, hot_bp, hot_r14;
    jmp_buf failed;
} Image;

static _Noreturn void abort_image(Image *im, const char *why) {
    fprintf(stderr, "cox: cannot emit executable: %s\n", why);
    longjmp(im->failed, 1);
}

static void *reserve(Image *im, size_t length) {
    /* All references are signed 32-bit, relative to the next instruction. */
    if (length > INT32_MAX - im->size) abort_image(im, "image exceeds 2 GiB");
    uint32_t end = im->size + (uint32_t)length;
    if (end > im->capacity) {
        size_t cap = im->capacity ? im->capacity : 16384;
        while (cap < end) cap *= 2;
        unsigned char *p = realloc(im->data, cap);
        if (!p) abort_image(im, "out of memory");
        im->data = p;
        im->capacity = (uint32_t)cap;
    }
    im->size = end;
    return im->data + end - length;
}

static void append(Image *im, const void *p, size_t n) {
    memcpy(reserve(im, n), p, n);
}

#define emit(...) append(im, (const unsigned char[]){__VA_ARGS__}, \
                         sizeof((const unsigned char[]){__VA_ARGS__}))
static void word(Image *im, uint32_t u) { append(im, &u, 4); }
static void relative(Image *im, uint32_t address) {
    word(im, address - (im->size + 4));
}

/* Forward references form a linked list in the not-yet-patched fields. */
static void refer(Image *im, Label *l) {
    if (l->address) {
        relative(im, l->address);
    } else {
        uint32_t off = im->size;
        word(im, l->pending);
        l->pending = off;
    }
}

static void define(Image *im, Label *l, uint32_t address) {
    l->address = address;
    while (l->pending) {
        uint32_t off = l->pending;
        uint32_t distance = l->address - (off + 4);
        memcpy(&l->pending, im->data + off, 4);
        memcpy(im->data + off, &distance, 4);
    }
}

static void call_rt(Image *im, int helper) {
    emit(0xe8);
    refer(im, &im->helpers[helper]);
}

static void trap_if(Image *im, unsigned char condition, uint32_t address) {
    emit(0x0f, condition);
    relative(im, address);
}

static void line_no(Image *im, uint32_t line) {
    emit(0xbe); word(im, line);                  /* mov esi, line */
}

static uint32_t trap(Image *im, int code) {
    uint32_t start = im->size;
    emit(0xbf); word(im, code);                 /* mov edi, code */
    call_rt(im, FAIL);                    /* noreturn */
    return start;
}

static void startup(Image *im, int entry, int object, int slots) {
    im->entry = im->size;
    if (object) {
        /* SysV entry receives the stack in rdi. Keep call sites aligned. */
        emit(0x41,0x54,0x41,0x55,0x50);   /* push r12, r13, rax */
        emit(0x31,0xf6);                   /* xor esi,esi */
    } else {
        emit(0x8b,0x3c,0x24);                       /* mov edi, [rsp] */
        emit(0x48,0x8d,0x74,0x24,8);                /* lea rsi, [rsp+8] */
        call_rt(im, INIT);
        emit(0xbf); word(im, CX_STACK_SLOTS * 8);
        call_rt(im, ALLOC);
        emit(0x48,0x85,0xc0);                       /* test rax, rax */
        line_no(im, 0);
        emit(0x75,10);                             /* jnz allocated */
        trap(im, FAULT_MEMORY);
        emit(0x48,0x89,0xc7);                      /* mov rdi, rax */
    }
    emit(0x4c,0x8d,0xaf); word(im, slots * 8); /* lea r13,[rdi+...] */
    emit(0x41,0xbc); word(im, CX_MAX_DEPTH);    /* mov r12d, depth */
    emit(0xe8); refer(im, &im->functions[entry]);
    if (object) {
        emit(0x59,0x41,0x5d,0x41,0x5c,0xc3); /* pop rcx, r13, r12, ret */
    } else {
        emit(0x89,0xc7);
        call_rt(im, EXIT);
    }
    im->overflow = trap(im, FAULT_OVERFLOW);
    im->zero = trap(im, FAULT_ZERO);
    im->stack = trap(im, FAULT_STACK);
    im->bounds = trap(im, FAULT_BOUNDS);
    if (im->extended) im->floating = trap(im, FAULT_FLOAT);
}

/* Address [r15 + slot * 8], choosing no displacement, disp8 or disp32. */
enum { AX = 0, CX = 1, DX = 2, BX = 3, BP = 5, DI = 7 };
_Static_assert(CX_OFF_OWNERS == 0, "inline retain uses the first word");
static void location(Image *im, int reg, int slot) {
    unsigned char base = (unsigned char)(7 + 8 * reg);
    if (slot == 0) emit(base);
    else if (slot < 16) emit(0x40 + base, 8 * slot);
    else { emit(0x80 + base); word(im, 8u * slot); }
}

static int reg_at(const Image *im, int slot) {
    if (slot == im->hot_bx) return BX;
    if (slot == im->hot_bp) return BP;
    if (slot == im->hot_r14) return 14;
    return -1;
}

/* A register or a frame slot acts as operand alongside rax. */
static void operand(Image *im, unsigned char op, int slot) {
    int r = reg_at(im, slot);
    emit(r < 0 || r >= 8 ? 0x49 : 0x48);
    if (op == 0xaf) emit(0x0f);                 /* imul is a two-byte opcode */
    emit(op);
    if (r < 0) location(im, AX, slot);
    else emit(0xc0 + (r & 7));
}

static void load(Image *im, int slot) { operand(im, 0x8b, slot); }
static void store(Image *im, int slot) { operand(im, 0x89, slot); }

/* Like load, but without disturbing the cached expression in rax. */
static void load_into(Image *im, int reg, int slot) {
    int r = reg_at(im, slot);
    if (r < 0) {
        emit(0x49,0x8b);
        location(im, reg, slot);
    } else emit(r >= 8 ? 0x49 : 0x48,0x8b,0xc0 + 8 * reg + (r & 7));
}

static void address(Image *im, int reg, int slot) {
    emit(0x49,0x8d); location(im, reg, slot);  /* lea reg, [slot] */
}

static void prologue(Image *im, const Function *f) {
    emit(0x41,0x57);                            /* push r15 */
    if (im->hot_bx >= 0) emit(0x53,0x55);      /* push rbx ; push rbp */
    if (im->hot_r14 >= 0) emit(0x41,0x56,0x50); /* push r14 ; align */
    emit(0x49,0x89,0xff);                       /* mov r15, rdi */
    emit(0x41,0xff,0xcc);                       /* dec r12d */
    trap_if(im, 0x88, im->stack);               /* js */
    address(im, AX, f->nlocals + f->max_stack);
    emit(0x4c,0x39,0xe8);                       /* cmp rax, r13 */
    trap_if(im, 0x87, im->stack);               /* ja */
    if (im->hot_bx >= 0) {
        if (im->hot_bx < f->nargs) { emit(0x49,0x8b); location(im, BX, im->hot_bx); }
        else emit(0x31,0xdb);                   /* xor ebx, ebx */
        if (im->hot_bp >= 0 && im->hot_bp < f->nargs) {
            emit(0x49,0x8b); location(im, BP, im->hot_bp);
        } else emit(0x31,0xed);                /* xor ebp, ebp */
    }
    if (im->hot_r14 >= 0) {
        if (im->hot_r14 < f->nargs) {
            emit(0x4d,0x8b); location(im, 6, im->hot_r14);
        } else emit(0x45,0x31,0xf6);           /* xor r14d,r14d */
    }
    if (f->nlocals > f->nargs) {
        emit(0x31,0xc0);                        /* xor eax, eax */
        if (f->nlocals - f->nargs <= 3) {
            for (int i = f->nargs; i < f->nlocals; i++)
                if (reg_at(im, i) < 0) store(im, i);
        } else {
            address(im, DI, f->nargs);
            emit(0xb9); word(im, f->nlocals - f->nargs);
            emit(0xf3,0x48,0xab);               /* rep stosq */
        }
    }
}

static void immediate(Image *im, int reg, uint64_t n) {
    if (n <= UINT32_MAX) {
        emit(0xb8 + reg); word(im, (uint32_t)n);
    } else {
        emit(0x48,0xb8 + reg); append(im, &n, 8);
    }
}

/* A load or small literal immediately consumed by a binary operator can
 * become its x86 operand. Keep the left value in rax and skip a spill/reload.
 * The arithmetic and comparison forms below all leave the same flags as
 * their general counterparts. */
static bool can_fold(Insn rhs, Opcode op) {
    if (op == OP_DIV || op == OP_MOD) return rhs.op == OP_CONST && rhs.imm > 0;
    bool fits = rhs.op == OP_LOAD ||
        (rhs.op == OP_CONST && rhs.imm >= INT32_MIN && rhs.imm <= INT32_MAX);
    return fits && (op == OP_ADD || op == OP_SUB || op == OP_MUL ||
                    (op >= OP_EQ && op <= OP_GE));
}

static void folded(Image *im, Opcode op, Insn rhs) {
    if (rhs.op == OP_LOAD) {
        unsigned char code = op == OP_ADD ? 0x03 : op == OP_SUB ? 0x2b :
                             op == OP_MUL ? 0xaf : 0x3b;
        operand(im, code, rhs.a);
    } else {
        bool small = rhs.imm >= INT8_MIN && rhs.imm <= INT8_MAX;
        if (op == OP_MUL) {
            emit(0x48,small ? 0x6b : 0x69,0xc0);         /* imul rax, rax, imm */
        } else if (small) {
            emit(0x48,0x83,op == OP_ADD ? 0xc0 : op == OP_SUB ? 0xe8 : 0xf8);
        } else {
            emit(0x48,op == OP_ADD ? 0x05 : op == OP_SUB ? 0x2d : 0x3d);
        }
        if (small) emit((uint8_t)rhs.imm);
        else word(im, (uint32_t)rhs.imm);
    }
}

/* Compile signed truncating division x/d for a positive constant d, with x
 * in rax. For non-powers of two let s=floor(log2 d), m=ceil(2^(64+s)/d).
 * Replacing 1/d by m/2^(64+s) gives an error strictly below 1/d even for
 * |x|=2^63. Integer truncation is therefore exact. A negative multiple
 * rounds one step down with an arithmetic shift, so add x's sign bit for
 * every negative input to get truncation towards zero. */
static void divide_const(Image *im, uint64_t d, bool remainder) {
    if (d == 1) {
        if (remainder) emit(0x31,0xc0);                 /* xor eax,eax */
        return;
    }
    int shift = 63 - __builtin_clzll(d);
    if (!(d & (d - 1))) {
        emit(0x48,0x99);                              /* cqo */
        emit(0x48,0xc1,0xea,64-shift);                /* shr rdx,64-s */
        emit(0x48,0x01,0xd0);                         /* add rax,rdx */
        if (!remainder) emit(0x48,0xc1,0xf8,shift);   /* sar rax,s */
        else {
            if (d - 1 <= INT32_MAX) {
                emit(0x48,0x25); word(im, (uint32_t)(d-1));
            } else {
                emit(0x48,0xc1,0xe0,64-shift);         /* shl rax,64-s */
                emit(0x48,0xc1,0xe8,64-shift);         /* shr rax,64-s */
            }
            emit(0x48,0x29,0xd0);                     /* sub rax,rdx */
        }
        return;
    }
    __uint128_t scale = ((__uint128_t)1) << (64 + shift);
    uint64_t m = (uint64_t)(scale / d) + 1;
    while (shift && !(m & 1)) { m >>= 1; shift--; }
    emit(0x48,0x89,0xc1);                             /* mov rcx,rax (save x) */
    immediate(im, DX, m);
    emit(0x48,0xf7,0xea);                             /* imul rdx */
    if (m > INT64_MAX) emit(0x48,0x01,0xca);          /* signed m represents m-2^64 */
    emit(0x48,0x89,0xc8,0x48,0xc1,0xe8,63);           /* rax = x < 0 */
    if (shift) emit(0x48,0xc1,0xfa,shift);            /* sar rdx,s */
    emit(0x48,0x01,0xd0);                             /* add rax,rdx */
    if (!remainder) return;
    /* x - q*d. For d = 2^k-1, x+q and q<<k can run in parallel. */
    if (!(d & (d+1))) {
        int k = __builtin_ctzll(d+1);
        emit(0x48,0x89,0xc2,0x48,0xc1,0xe2,k);        /* rdx = q << k */
        emit(0x48,0x01,0xc8,0x48,0x29,0xd0);          /* rax += x - rdx */
    } else {
        if (d <= INT32_MAX) {
            emit(0x48,0x69,0xc0); word(im, (uint32_t)d);
        } else {
            immediate(im, DX, d);
            emit(0x48,0x0f,0xaf,0xc2);                /* imul rax,rdx */
        }
        emit(0x48,0x29,0xc1,0x48,0x89,0xc8);          /* rax = x - q*d */
    }
}

static void checked(Image *im, uint32_t line) {
    line_no(im, line);                          /* mov preserves OF */
    trap_if(im, 0x80, im->overflow);            /* jo */
}

/* Binary arithmetic starts with the right operand in rax. */
static void arithmetic(Image *im, Insn in, int lhs) {
    switch (in.op) {
    case OP_NEG: emit(0x48,0xf7,0xd8); break;
    case OP_ADD: operand(im, 0x03, lhs); break;
    case OP_MUL: operand(im, 0xaf, lhs); break;
    default:
        emit(0x48,0x89,0xc1);                  /* mov rcx, rax */
        load(im, lhs);
        if (in.op == OP_SUB) {
            emit(0x48,0x29,0xc8);              /* sub rax, rcx */
            break;
        }
        line_no(im, in.line);
        emit(0x48,0x85,0xc9);                  /* test rcx, rcx */
        trap_if(im, 0x84, im->zero);
        emit(0x48,0x83,0xf9,0xff);             /* cmp rcx, -1 */
        emit(0x75,10);                         /* jne divide */
        /* Comparing MIN with 1 sets OF, just as subtracting 1 would.
         * Check this case for remainder as well as quotient before idiv. */
        emit(0x48,0x83,0xf8,1);                /* cmp rax, 1 */
        trap_if(im, 0x80, im->overflow);
        emit(0x48,0x99,0x48,0xf7,0xf9);        /* cqo ; idiv rcx */
        if (in.op == OP_MOD) emit(0x48,0x89,0xd0); /* mov rax, rdx */
        return;
    }
    checked(im, in.line);
}

static void primitive(Image *im, Insn in, int args) {
    emit(0xbf); word(im, in.a);
    if (in.a == CX_STR) {
        emit(0x48,0x8d,0x35);                   /* lea rsi, [rip+literal] */
        relative(im, im->literals[in.imm]);
    } else {
        immediate(im, 6, (uint64_t)in.imm);    /* mov rsi, imm */
    }
    address(im, DX, args);
    emit(0xb9); word(im, in.b);                 /* mov ecx, argc */
    emit(0x41,0xb8); word(im, in.line);         /* mov r8d, line */
    call_rt(im, PRIMITIVE);
}

/* A borrowed local remains owned by the enclosing scope. The compiler
 * distinguishes scalar indexing from reads that must retain a reference.
 * One unsigned comparison rejects both negative and past-the-end indexes. */
static void peek_local(Image *im, Insn in) {
    load_into(im, CX, in.a);
    if (in.b == CX_LEN_STR || in.b == CX_LEN_ARRAY) {
        emit(0x8b,0x41,CX_OFF_LEN);                   /* mov eax,[rcx+len] */
        return;
    }
    line_no(im, in.line);
    emit(0x8b,0x51,CX_OFF_LEN,0x48,0x39,0xd0);       /* cmp rax,len */
    trap_if(im, 0x83, im->bounds);                    /* jae */
    if (in.b == CX_BYTE) {
        emit(0x0f,0xb6,0x44,0x01,CX_OFF_ITEMS);       /* movzx eax,byte [rcx+rax+items] */
    } else {
        emit(0x48,0x8b,0x44,0xc1,CX_OFF_ITEMS);       /* mov rax,[rcx+rax*8+items] */
    }
}

/* The slot being assigned is still an owned argument. Only a unique scalar
 * list permits a raw store. Let the shared runtime handle copy-on-write
 * and the lifetime of any reference-valued elements. */
static void set_item(Image *im, Insn in, int args, const Label *pc) {
    Label slow = {0}, done = {0};
    load_into(im, CX, pc->lhs ? pc->lhs-1 : args);
    load_into(im, DX, pc->index ? pc->index-1 : args+1);
    emit(0x48,0x83,0x79,CX_OFF_MASK,0,0x0f,0x85);    /* cmp [rcx+mask],0 ; jne */
    refer(im, &slow);
    emit(0x48,0x83,0x79,CX_OFF_OWNERS,1,0x0f,0x85);  /* cmp [rcx+owners],1 ; jne */
    refer(im, &slow);
    line_no(im, in.line);
    emit(0x8b,0x79,CX_OFF_LEN,0x48,0x39,0xfa);       /* cmp rdx,len */
    trap_if(im, 0x83, im->bounds);
    emit(0x48,0x89,0x44,0xd1,CX_OFF_ITEMS);           /* mov [rcx+rdx*8+items],rax */
    if (!pc->lhs) emit(0x48,0x89,0xc8);              /* return rcx */
    emit(0xe9);
    refer(im, &done);
    define(im, &slow, im->size);
    if (pc->lhs) { emit(0x49,0x89); location(im, CX, args); }
    if (pc->index) { emit(0x49,0x89); location(im, DX, args + 1); }
    store(im, args + 2);
    primitive(im, in, args);
    if (pc->lhs) store(im, pc->lhs-1);
    define(im, &done, im->size);
}

static void *table(Image *im, int n, size_t width) {
    void *p = calloc(n ? (size_t)n : 1, width);
    if (!p) abort_image(im, "out of memory");
    return p;
}

/* Cox locals have no observable addresses. Use three callee-saved registers
 * for the most frequently referenced locals inside backward branch spans.
 * Calls and branch merges therefore need no local spill or reload. */
static void promote(Image *im, const Function *f) {
    im->hot_bx = im->hot_bp = im->hot_r14 = -1;
    int *uses = NULL;
    int start = f->count;
    for (int i = f->count - 1; i >= 0; --i) {
        Insn in = f->code[i];
        if (in.depth < 0) continue;
        if ((in.op == OP_JMP || in.op == OP_JZ || in.op == OP_JNZ) &&
            in.a < i && in.a < start) start = in.a;
        if (i >= start && (in.op == OP_LOAD || in.op == OP_STORE || in.op == OP_PEEK)) {
            if (!uses) uses = table(im, f->nlocals, sizeof(int));
            ++uses[in.a];
            /* Favor a loop-carried arithmetic result. A spill here adds
             * a serial dependency between consecutive iterations. */
            if (in.op == OP_STORE && i > 0 && f->code[i-1].op >= OP_ADD &&
                f->code[i-1].op <= OP_MOD) uses[in.a] += 2;
        }
    }
    if (!uses) return;
    for (int i = 0; i < f->nlocals; ++i) {
        if (!uses[i]) continue;
        if (im->hot_bx < 0 || uses[i] > uses[im->hot_bx]) {
            im->hot_r14 = im->hot_bp;
            im->hot_bp = im->hot_bx;
            im->hot_bx = i;
        } else if (im->hot_bp < 0 || uses[i] > uses[im->hot_bp]) {
            im->hot_r14 = im->hot_bp;
            im->hot_bp = i;
        } else if (im->hot_r14 < 0 || uses[i] > uses[im->hot_r14]) {
            im->hot_r14 = i;
        }
    }
    free(uses);
}

/* A pure expression does not change any locals. Delay loading the left
 * operand of x + expr or a[i] = expr until the instruction that needs it.
 * Stop at every write, call, branch, merge and unsupported instruction.
 * Stack heights identify the unique consumer. The window bounds build cost.
 * This avoids a store/load dependency chain on each loop iteration. */
static bool delay_load(Image *im, const Function *f, int i) {
    Insn load_op = f->code[i];
    int source = load_op.a + 1;
    for (int j = i+1; j < f->count && j <= i+32; ++j) {
        Insn op = f->code[j];
        Label *pc = &im->pc[j];
        if (pc->target) return false;
        int above = op.depth - load_op.depth - 1;
        switch (op.op) {
        case OP_LOAD: case OP_CONST: break;
        case OP_PEEK:
            if (op.b == CX_LEN_STR || op.b == CX_LEN_ARRAY) break;
            if (above < 1) return false;
            break;
        case OP_NEG: case OP_NOT:
            if (above < 1) return false;
            break;
        case OP_ADD: case OP_MUL:
            if (above == 1 && !can_fold(f->code[j-1], op.op)) {
                pc->lhs = source;
                return true;
            }
            if (above < 2) return false;
            break;
        case OP_SUB: case OP_DIV: case OP_MOD: case OP_EQ: case OP_NE:
        case OP_LT: case OP_LE: case OP_GT: case OP_GE:
            if (above < 2) return false;
            break;
        case OP_RT:
            if (op.a != CX_SET) return false;
            if (above == 1) {
                pc->index = source;
                return true;
            }
            if (above == 2 && j+1 < f->count && !im->pc[j+1].target &&
                f->code[j+1].op == OP_STORE && f->code[j+1].a == load_op.a) {
                pc->lhs = source;
                return true;
            }
            return false;
        default: return false;
        }
    }
    return false;
}

// The stack and integer register cache carry unboxed binary64 bits. SSE2
// registers are scratch. Reject non-finite results before they can escape.
static void floating(Image *im, Insn in, int top) {
    if (in.a == CX_FNEG) {
        emit(0x48,0x0f,0xba,0xf8,63);                  /* btc rax,63 */
        return;
    }
    if (in.a == CX_FLOAT) {
        emit(0xf2,0x48,0x0f,0x2a,0xc0);               /* cvtsi2sd xmm0,rax */
    } else {
        load_into(im, CX, top-1);
        emit(0x66,0x48,0x0f,0x6e,0xc1);               /* movq xmm0,rcx */
        emit(0x66,0x48,0x0f,0x6e,0xc8);               /* movq xmm1,rax */
        if (in.a >= CX_FEQ) {
            static const unsigned char cc[] = {4,5,2,6,7,3};
            emit(0x66,0x0f,0x2e,0xc1);                /* ucomisd xmm0,xmm1 */
            emit(0x0f,0x90+cc[in.a-CX_FEQ],0xc0);
            emit(0x0f,0xb6,0xc0);
            return;
        }
        line_no(im, in.line);
        if (in.a == CX_FDIV) {
            emit(0x48,0x01,0xc0);                     /* shift away sign */
            trap_if(im, 0x84, im->zero);
        }
        static const unsigned char codes[] = {0x58,0x5c,0x59,0x5e};
        emit(0xf2,0x0f,codes[in.a-CX_FADD],0xc1);
    }
    emit(0x66,0x48,0x0f,0x7e,0xc0);                   /* movq rax,xmm0 */
    if (in.a == CX_FLOAT) return;
    emit(0x48,0x89,0xc1,0x48,0x01,0xc9);             /* rcx = bits << 1 */
    emit(0x48,0xc1,0xe9,53,0x81,0xf9); word(im,2047);
    trap_if(im, 0x84, im->floating);
}

static void function(Image *im, const Program *p, int index) {
    const Function *f = &p->funcs[index];
    im->pc = table(im, f->count, sizeof(Label));
    for (int i = 0; i < f->count; ++i) {
        Insn in = f->code[i];
        if (in.depth >= 0 && (in.op == OP_JMP || in.op == OP_JZ || in.op == OP_JNZ))
            im->pc[in.a].target = true;
    }

    define(im, &im->functions[index], im->size);
    promote(im, f);
    prologue(im, f);
    bool cached = false;
    for (int i = 0; i < f->count; ++i) {
        Insn in = f->code[i];
        if (in.depth < 0) continue;
        int top = f->nlocals + in.depth - 1;
        if (im->pc[i].target) {
            if (cached) store(im, top);
            cached = false;
            define(im, &im->pc[i], im->size);
        }
        if (in.op == OP_LOAD && delay_load(im, f, i)) {
            if (cached) store(im, top);
            cached = false;
            continue;
        }
        Insn rhs = in;
        bool fold = i+1 < f->count && !im->pc[i+1].target &&
                    can_fold(rhs, f->code[i+1].op);
        if (fold) in = f->code[++i];
        switch (in.op) {
        case OP_CONST: case OP_LOAD:
            if (cached) store(im, top);
            if (in.op == OP_CONST) immediate(im, AX, (uint64_t)in.imm);
            else load(im, in.a);
            cached = true;
            break;
        case OP_STORE:
            if (!cached) load(im, top);
            store(im, in.a);
            cached = false;
            break;
        case OP_DROP: cached = false; break;
        case OP_DUP:
            if (cached) store(im, top);
            else load(im, top);
            cached = true;
            break;
        case OP_NEG: case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
            if (!cached) load(im, top);
            if (fold && (in.op == OP_DIV || in.op == OP_MOD)) {
                divide_const(im, (uint64_t)rhs.imm, in.op == OP_MOD);
            } else if (fold) {
                folded(im, in.op, rhs);
                checked(im, in.line);
            } else arithmetic(im, in, im->pc[i].lhs ? im->pc[i].lhs - 1 : top - 1);
            cached = true;
            break;
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: case OP_NOT: {
            static const unsigned char cc[] = {4, 5, 12, 14, 15, 13, 4};
            unsigned char test = cc[in.op - OP_EQ];
            if (!cached) load(im, top);
            if (fold) folded(im, in.op, rhs);
            else if (in.op == OP_NOT) emit(0x48,0x85,0xc0);
            else { emit(0x49,0x39); location(im, AX, top-1); } /* cmp [lhs], rax */
            /* Fuse compare + conditional jump when the second op is private. */
            if (i+1 < f->count && !im->pc[i+1].target &&
                (f->code[i+1].op == OP_JZ || f->code[i+1].op == OP_JNZ)) {
                Insn j = f->code[++i];
                emit(0x0f,0x80 + (test ^ (j.op == OP_JZ)));
                refer(im, &im->pc[j.a]);
                cached = false;
            } else {
                emit(0x0f,0x90 + test,0xc0);    /* setcc al */
                emit(0x0f,0xb6,0xc0);           /* movzx eax, al */
                cached = true;
            }
            break;
        }
        case OP_JMP:
            if (cached) store(im, top);
            emit(0xe9); refer(im, &im->pc[in.a]);
            cached = false;
            break;
        case OP_JZ: case OP_JNZ:
            if (!cached) load(im, top);
            emit(0x48,0x85,0xc0);               /* test rax, rax */
            emit(0x0f,in.op == OP_JZ ? 0x84 : 0x85);
            refer(im, &im->pc[in.a]);
            cached = false;
            break;
        case OP_CALL:
            if (cached) store(im, top);
            address(im, DI, top + 1 - p->funcs[in.a].nargs);
            line_no(im, in.line);
            emit(0xe8); refer(im, &im->functions[in.a]);
            cached = true;
            break;
        case OP_RET:
            if (!cached) load(im, top);
            if (im->hot_r14 >= 0) emit(0x59,0x41,0x5e); /* drop pad ; pop r14 */
            if (im->hot_bx >= 0) emit(0x5d,0x5b);  /* pop rbp ; pop rbx */
            emit(0x41,0xff,0xc4,0x41,0x5f,0xc3); /* inc r12d ; pop r15 ; ret */
            cached = false;
            break;
        case OP_PEEK:
            if (in.b == CX_LEN_STR || in.b == CX_LEN_ARRAY) {
                if (cached) store(im, top);
            } else if (!cached) load(im, top);
            peek_local(im, in);
            cached = true;
            break;
        case OP_RT:
            if ((in.a >= CX_FADD && in.a <= CX_FNEG) || in.a == CX_FLOAT) {
                if (!cached) load(im, top);
                floating(im, in, top);
            } else if (in.a == CX_RETAIN) {
                if (!cached) load(im, top);
                emit(0x48,0x85,0xc0,0x74,0x03);       /* skip null option */
                emit(0x48,0xff,0x00);                 /* inc qword [rax] */
            } else if (in.a == CX_SET) {
                if (!cached) load(im, top);
                set_item(im, in, top - 2, &im->pc[i]);
                if (im->pc[i].lhs) {
                    /* Fast path kept the same object. Only copy-on-write
                     * needed to replace the local, done in the slow path. */
                    ++i;
                    cached = false;
                    break;
                }
            } else {
                if (cached) store(im, top);
                primitive(im, in, top + 1 - in.b);
            }
            cached = true;
            break;
        default: abort_image(im, "unknown instruction");
        }
    }
    free(im->pc);
    im->pc = NULL;
}

enum { PAGE = 4096, HEADER = 256, PHNUM = 3 };
_Static_assert(sizeof(Elf64_Ehdr) + PHNUM * sizeof(Elf64_Phdr) <= 232,
               "ELF headers must fit before the 8-byte compiler signature");

static int write_image(const Image *im, FILE *out) {
    Elf64_Ehdr h = {
        .e_ident = { ELFMAG0, ELFMAG1, ELFMAG2, ELFMAG3, ELFCLASS64,
                     ELFDATA2LSB, EV_CURRENT },
        .e_type = ET_DYN, .e_machine = EM_X86_64, .e_version = EV_CURRENT,
        .e_entry = im->entry, .e_phoff = sizeof(Elf64_Ehdr),
        .e_ehsize = sizeof(Elf64_Ehdr), .e_phentsize = sizeof(Elf64_Phdr),
        .e_phnum = PHNUM
    };
    /* The runtime text is last. Map only zero-fill bytes in the RW segment,
     * aligning its start down to a page before the first runtime global. */
    size_t runtime = im->size - (im->extended ? sizeof rt_text : sizeof core_text);
    size_t rw = (runtime + (im->extended ? RT_cox_rw_start : CORE_cox_rw_start)) / PAGE * PAGE;
    Elf64_Phdr ph[PHNUM] = {
        { .p_type = PT_LOAD, .p_flags = PF_R | PF_X,
          .p_filesz = im->size, .p_memsz = im->size, .p_align = PAGE },
        { .p_type = PT_LOAD, .p_flags = PF_R | PF_W, .p_vaddr = rw, .p_paddr = rw,
          .p_memsz = runtime + (im->extended ? RT_cox_rw_end : CORE_cox_rw_end) - rw, .p_align = PAGE },
        { .p_type = PT_GNU_STACK, .p_flags = PF_R | PF_W, .p_align = 16 }
    };
    memcpy(im->data, &h, sizeof h);
    memcpy(im->data + sizeof h, ph, sizeof ph);
    memcpy(im->data + 232, "COX-ELF1", 8);
    return fwrite(im->data, 1, im->size, out) == im->size;
}

/* The current language has only direct calls. Mark from the selected entry
 * so unused helpers, tests and their strings do not ship in the executable. */
static void mark_live(Image *im, const Program *p) {
    int *work = table(im, p->count, sizeof(int));
    int n = 0;
    work[n++] = p->entry;
    im->functions[p->entry].target = true;
    while (n) {
        const Function *f = &p->funcs[work[--n]];
        for (int i = 0; i < f->count; ++i) {
            Insn in = f->code[i];
            if (in.depth < 0) continue;
            if (in.op == OP_CALL && !im->functions[in.a].target) {
                im->functions[in.a].target = true;
                work[n++] = in.a;
            }
            if (in.op == OP_RT && in.a >= CX_MAP_NEW) im->extended = true;
            if (in.op == OP_RT && in.a == CX_STR) im->literals[in.imm] = 1;
        }
    }
    free(work);
}

static int build_image(Image *im, const Program *p, FILE *out, int object) {
    if (setjmp(im->failed)) return 0;
    im->functions = table(im, p->count, sizeof(Label));
    im->literals = table(im, p->nliterals, sizeof(uint32_t));
    mark_live(im, p);
    memset(reserve(im, HEADER), 0, HEADER);
    for (int i = 0; i < p->nliterals; ++i) {
        if (!im->literals[i]) continue;
        while (im->size % 8 != 0) emit(0);
        im->literals[i] = im->size;
        const uint64_t *lit = p->literals[i];
        append(im, lit, 8 + *lit);
    }
    startup(im, p->entry, object, p->object_symbol ? CX_EMBED_SLOTS : CX_STACK_SLOTS);
    for (int i = 0; i < p->count; ++i)
        if (im->functions[i].target) function(im, p, i);
    if (object) {
        define(im, &im->helpers[FAIL], im->size);
        emit(0xe9);
        uint32_t fail = im->size;
        word(im, 0);
        define(im, &im->helpers[PRIMITIVE], im->size);
        emit(0xe9);
        uint32_t op = im->size;
        word(im, 0);
        if (!object_write(out, 0, p->object_symbol, im->data, im->size, im->entry, fail, op))
            abort_image(im, "object write failed");
        return 1;
    }
    while (im->size % 64 != 0) emit(0);
    uint32_t base = im->size;
    if (im->extended) append(im, rt_text, sizeof rt_text);
    else append(im, core_text, sizeof core_text);
    const uint32_t *offsets = im->extended ? helper_offsets : core_offsets;
    for (int j = 0; j < NHELPERS; ++j)
        define(im, &im->helpers[j], base + offsets[j]);
    if (!write_image(im, out)) abort_image(im, "write failed");
    return 1;
}

int native_emit(const Program *p, FILE *out, int object) {
    Image im = {0};
    int result = build_image(&im, p, out, object);
    free(im.functions);
    free(im.literals);
    free(im.pc);
    free(im.data);
    return result;
}
