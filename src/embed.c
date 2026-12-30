/* C11 host boundary for AOT Cox objects. Compile with runtime.c and
 * -DCOX_EMBED. No generated machine frame owns a host resource. */
#ifndef COX_EMBED
#error "Compile embed.c and runtime.c with -DCOX_EMBED"
#endif

#define COX_EMBED_INTERNAL
#include "embed.h"
#include "runtime.h"
#include <inttypes.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

union CxBlock {
    struct { union CxBlock *prev, *next; } link;
    max_align_t alignment;
};
typedef union CxBlock Block;
typedef struct {
    CxResult *result;
    jmp_buf return_to_host;
} Invocation;

static _Thread_local Invocation *active;

/* Reference counting still frees objects promptly. This independent
 * intrusive list lets us recover even if a trap interrupts construction
 * of an object graph, when walking that graph would be unsafe. */
void *cx_embed_alloc(size_t size) {
    if (size > SIZE_MAX - sizeof(Block)) return NULL;
    Block *b = malloc(sizeof(Block) + size);
    if (!b) return NULL;
    CxResult *owner = active->result;
    b->link.prev = NULL;
    b->link.next = owner->blocks;
    if (owner->blocks) owner->blocks->link.prev = b;
    owner->blocks = b;
    return b + 1;
}

void cx_embed_free(void *address, size_t size) {
    (void)size;
    Block *b = (Block *)address - 1;
    if (b->link.prev) b->link.prev->link.next = b->link.next;
    else active->result->blocks = b->link.next;
    if (b->link.next) b->link.next->link.prev = b->link.prev;
    free(b);
}

void cx_dispose(CxResult *result) {
    if (!result) return;
    while (result->blocks) {
        Block *block = result->blocks;
        result->blocks = block->link.next;
        free(block);
    }
    result->value = 0;
}

_Noreturn void cx_embed_raise(const char *message, uint32_t line) {
    CxResult *result = active->result;
    snprintf(result->error, sizeof result->error, "cox: runtime error at line %" PRIu32 ": %s",
             line, message);
    longjmp(active->return_to_host, 1);
}

CxArg cx_float_arg(double number) {
    CxArg arg = {CX_ABI_FLOAT, 0, NULL, 0};
    memcpy(&arg.number, &number, sizeof number);
    return arg;
}

double cx_float_value(Value value) {
    return cx_real(value);
}

static Value argument(const CxArg *arg) {
    switch (arg->kind) {
    case CX_ABI_INT:
        return (Value)arg->number;
    case CX_ABI_FLOAT:
        if (!cx_finite((Value)arg->number)) cx_embed_raise("non-finite float argument", 0);
        return (Value)arg->number;
    case CX_ABI_BOOL:
        if (arg->number == 0 || arg->number == 1) return (Value)arg->number;
        cx_embed_raise("invalid boolean argument", 0);
    case CX_ABI_STR:
        if (arg->size && !arg->bytes) cx_embed_raise("missing string bytes", 0);
        return cx_embed_string(arg->bytes, arg->size);
    default:
        cx_embed_raise("invalid argument kind", 0);
    }
}

int cx_invoke(Value (*entry)(Value *), int argc, const CxArg *argv, CxResult *result) {
    if (!result) return 0;
    *result = (CxResult){0};
    if (active) {
        strcpy(result->error, "cox: nested calls are unsupported");
        return 0;
    }
    if (!entry || argc < 0 || argc > CX_EMBED_SLOTS || (argc && !argv)) {
        strcpy(result->error, "cox: invalid invocation");
        return 0;
    }

    /* Allocate before setjmp. The pointer itself is never modified after
     * setjmp. All mutable ownership state lives in the caller's result,
     * so recovery never reads a clobbered automatic variable. */
    Value *stack = calloc(CX_EMBED_SLOTS, sizeof *stack);
    if (!stack) {
        strcpy(result->error, "cox: cannot allocate value stack");
        return 0;
    }
    Invocation call;
    call.result = result;
    active = &call;
    cx_embed_reset();
    if (setjmp(call.return_to_host)) {
        active = NULL;
        free(stack);
        cx_dispose(result);
        return 0;
    }
    for (int i = 0; i < argc; ++i) stack[i] = argument(&argv[i]);
    result->value = entry(stack);
    active = NULL;
    free(stack);
    return 1;
}
