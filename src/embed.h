#ifndef COX_EMBED_H
#define COX_EMBED_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The native Value ABI uses one 64-bit word for a scalar or a reference. */
typedef uint64_t Value;
enum { CX_ABI_INT = 1, CX_ABI_BOOL = 2, CX_ABI_STR = 3, CX_ABI_FLOAT = 4 };

typedef struct {
    int kind;
    int64_t number;
    const char *bytes;
    size_t size;
} CxArg;

/* Pass a Cox float as binary64 bits in the existing number slot.
 * cx_invoke rejects non-finite inputs. Use cx_float_value on a scalar
 * result or a record field whose declared type is float. */
CxArg cx_float_arg(double number);
double cx_float_value(Value value);

typedef struct {
    char error[256];
    Value value;
    union CxBlock *blocks;  /* Private. Do not copy an owning result. */
} CxResult;

/* Returns 1 on success and 0 with result->error on failure. Supply the
 * exact arguments and result type from the generated function signature.
 * The host may pass an uninitialized result. Dispose it before reuse.
 * Arguments are borrowed for the call. Strings may contain zero bytes. */
int cx_invoke(Value (*entry)(Value *), int argc, const CxArg *argv, CxResult *result);

/* Use only on a string or record respectively. All returned references
 * belong to the result and remain valid until cx_dispose. Fields use the
 * declaration order, starting at zero. cx_dispose is safe after failure. */
const char *cx_bytes(Value value, size_t *length);
Value cx_field(Value record, int index);
void cx_dispose(CxResult *result);

#ifdef COX_EMBED_INTERNAL
/* Shared by embed.c and runtime.c only. */
void cx_embed_reset(void);
void *cx_embed_alloc(size_t size);
void cx_embed_free(void *address, size_t size);
Value cx_embed_string(const char *bytes, size_t size);
_Noreturn void cx_embed_raise(const char *message, uint32_t line);
#endif

#ifdef __cplusplus
}
#endif
#endif
