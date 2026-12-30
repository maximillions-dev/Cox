#ifndef COX_IR_H
#define COX_IR_H
#include "runtime.h"
#include <stdio.h>
typedef enum {
    OP_CONST, // push imm
    OP_LOAD, OP_STORE, // raw local slot a, no RC. STORE pops
    OP_DROP, OP_DUP, // raw pop or duplicate top, no RC
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_NEG, // checked signed int64
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE, OP_NOT,
    OP_JMP, OP_JZ, OP_JNZ, // absolute insn index a in this function, condition popped
    OP_CALL, // function index a, consumes callee.nargs and returns one
    OP_RET, // top of stack becomes result. caller removes args + all locals
    OP_RT, // cx_op(a,imm,sp-b,b,line), consumes b values and returns one
           // for CX_STR only: imm = literal index in program
    OP_PEEK, // local a, operation b. Borrow length or scalar element.
    OP_COUNT
} Opcode;
typedef struct {
    Opcode op;
    int a, b;
    uint32_t line;
    int64_t imm;
    int depth; // filled by IR verifier, -1 if unreachable
} Insn;
typedef struct {
    const char *name;
    Insn *code;
    int count, nargs, nlocals, max_stack; // nlocals includes params, max_stack excludes locals
} Function;
typedef struct {
    Function *funcs;
    int count, entry; // ordinary entry is main, an export uses its checked signature
    const uint64_t **literals; // each points to [uint64_t length][raw bytes]
    int nliterals;
    const char *object_symbol; // NULL for the usual cox_entry
} Program;

// Return 1 on success, 0 on error (print diagnostic on stderr).
int native_emit(const Program *p, FILE *out, int object);
int arm64_emit(const Program *p, FILE *out, int object);
int vm_run(const Program *p, int argc, char **argv);
#endif
