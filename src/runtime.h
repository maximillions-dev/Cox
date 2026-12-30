#ifndef COX_RUNTIME_H
#define COX_RUNTIME_H
#include <stdint.h>
#include <stddef.h>

typedef uint64_t Value;
_Static_assert(sizeof(double) == sizeof(Value) && __DBL_MANT_DIG__ == 53 &&
               __DBL_MAX_EXP__ == 1024, "Cox requires binary64");
static inline Value cx_bits(double x) {
    union { double f; Value u; } v = { .f = x };
    return v.u;
}
static inline double cx_real(Value x) {
    union { double f; Value u; } v = { .u = x };
    return v.f;
}
static inline int cx_finite(Value x) { return (x >> 52 & 2047) != 2047; }
#define CX_STACK_SLOTS 262144
// A smaller checked stack for short calls from a host language (64 KiB).
#define CX_EMBED_SLOTS 8192
#define CX_MAX_DEPTH 2048
#define CX_MAX_FIELDS 63

// The platform layer uses negative numbers for errors, NULL for failed allocation.
// Offsets consumed by x86-64 code generation and checked in runtime.c.
enum { CX_OFF_OWNERS=0, CX_OFF_MASK=8, CX_OFF_LEN=16, CX_OFF_ITEMS=24 };
int os_stdout_isatty(void);
void cx_flush(void);
Value cx_peek(uint32_t op, Value container, Value index, uint32_t line);
void *os_alloc(size_t bytes);
void os_free(void *p, size_t bytes);
int64_t os_write(int fd, const void *data, size_t size);
int64_t os_read(int fd, void *data, size_t size);
int os_open(const char *path); // read-only
void os_close(int fd);
_Noreturn void os_exit(int status);

enum Fault { FAULT_OVERFLOW, FAULT_ZERO, FAULT_STACK, FAULT_BOUNDS,
             FAULT_MEMORY, FAULT_ASSERT, FAULT_IO, FAULT_KEY, FAULT_FLOAT, FAULT_CAST, FAULT_DOMAIN, FAULT_INVALID };
_Noreturn void cx_fail(int code, uint32_t line);
void cx_init(int argc, char **argv); // Includes argv[0] (executable)

// All arguments are consumed, one owned result (0 for unit) is returned.
// First argument at args[0]. For CX_STR, imm is a pointer to
// [8 byte unsigned length][raw bytes], never a C string. All lengths in bytes.
enum Primitive {
    CX_STR,
    CX_RETAIN, // retain a reference and return that same word
    CX_RELEASE, // release a reference, including null, return 0
    CX_PRINT_INT, CX_PRINT_BOOL, CX_PRINT_STR, // no newline
    CX_NEWLINE, CX_ASSERT,
    CX_STREQ, CX_CONCAT, CX_LEN_STR, CX_BYTE, CX_SLICE, // str[i] -> int, slice(s,start,end) -> str
    CX_TEXT_INT, CX_TEXT_BOOL,
    CX_ARRAY, // array literal, imm = whether elements are references
    CX_REPEAT, // repeat(element, count), same imm
    CX_LEN_ARRAY, CX_INDEX, CX_SET, CX_PUSH, // set(list,i,value) & push(list,value) return list
    CX_RECORD, // imm = bitmask of reference fields
    CX_FIELD, // imm = field index
    CX_SOME, // imm = whether payload is a reference. None = 0
    CX_UNWRAP, // safe after nonzero test
    CX_GET, // get(list,i) -> element?
    CX_PARSE_INT, // parse_int(str) -> int?
    CX_READ, // read(path) -> str?
    CX_LINE, // line() -> str? (stdin)
    CX_ARGS, // args() -> [str], excludes argv[0]
    CX_SPLIT, // split(s, sep) -> [str]
    CX_TRIM, // trim(s) -> str
    CX_CONTAINS, // contains(s, sub) -> bool
    CX_JOIN, // join([str], sep) -> str
    CX_CHAR, // chr(i) -> str, one byte
    CX_RANGE, // range(start,end) -> [int]
    CX_UPDATE, // record, new value -> record, imm field index
    CX_FLUSH,
    CX_MAP_NEW, CX_MAP_SET, CX_MAP_INDEX, CX_MAP_GET, CX_MAP_HAS,
    CX_MAP_LEN, CX_MAP_KEYS, CX_MAP_VALUES, CX_MAP_REMOVE, CX_FLOAT,
    CX_INT, CX_FADD, CX_FSUB, CX_FMUL, CX_FDIV,
    CX_FEQ, CX_FNE, CX_FLT, CX_FLE, CX_FGT,
    CX_FGE, CX_FNEG, CX_PRINT_FLOAT, CX_TEXT_FLOAT, CX_PARSE_FLOAT,
    CX_LIBRARY,
    CX_PRIMITIVE_COUNT
};
Value cx_op(uint32_t op, int64_t imm, Value *args, uint32_t argc, uint32_t line);

#endif
