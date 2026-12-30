#ifndef COX_STANDARD_H
#define COX_STANDARD_H
enum Standard {
#define COX_STD(id, ns, name, count, signature, example) STD_##id,
#include "standard.def"
#undef COX_STD
    STD_COUNT
};
// Encode the overload alongside the function number in CX_LIBRARY's immediate.
enum { STD_NUMBER = 0, STD_REAL = 1, STD_STRING = 2, STD_SCALE = 4 };
#endif
