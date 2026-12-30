/* POSIX launcher for a single Cox ELF object.
 * Link with runtime.c and the .o emitted by cox build --object. */
#include "posix.h"

extern Value cox_entry(Value *stack);

int main(int argc, char **argv) {
    cx_init(argc, argv);
    Value *stack = calloc(CX_STACK_SLOTS, sizeof(Value));
    if (!stack) cx_fail(FAULT_MEMORY, 0);
    Value status = cox_entry(stack);
    cx_flush();
    free(stack);
    return (int)(status & 255);
}
