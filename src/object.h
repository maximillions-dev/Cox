#ifndef COX_OBJECT_H
#define COX_OBJECT_H
#include <stdint.h>
#include <stdio.h>

// Object-mode entry: Value cox_entry(Value *stack). The embedding host
// owns the stack, argument setup and final flush. Only two runtime symbols
// are needed by the machine code. All intra-program calls are resolved.
enum { COX_HEADER = 256 };
int object_write(FILE *out, int arm, const char *symbol, const unsigned char *data, uint32_t end,
                 uint32_t entry, uint32_t fail_jump, uint32_t op_jump);
#endif
