#ifndef COX_FRONT_H
#define COX_FRONT_H
#include "compiler.h"
#include <string.h>

typedef struct Source Source;
typedef struct Token Token;
enum TokenKind { T_EOF, T_IDENT, T_NUM, T_FLOAT, T_STRING, T_SYMBOL };
struct Token {
    Source *file;
    const char *at;
    int len;
    uint32_t line;
    enum TokenKind kind;
};
struct Source {
    const char *name, *path, *text;
    Token *tokens;
    Source *next;
};

void *alloc_bytes(size_t size);
void *grow(void *ptr, int *capacity, size_t elsize);
#define NEW(t) ((t *)alloc_bytes(sizeof(t)))
#define GROW(array, count, capacity) do { \
    if ((count) >= (capacity)) \
        (array) = grow((array), &(capacity), sizeof(*(array))); \
} while (0)
char *copy_text(const char *s, size_t n);
char *spelling(Token *t);
int matches(Token *t, const char *s);
_Noreturn void error_at(Token *t, const char *fmt, ...);
Source *source_text(const char *name, const char *text);
Source *load_source(const char *name, Token *from); // NULL if already loaded
uint64_t *decode(Token *t);
int64_t float_literal(Token *t, int negative);
int64_t number(Token *t, int negative);

#endif
