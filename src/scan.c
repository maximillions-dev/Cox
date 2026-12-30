#define _XOPEN_SOURCE 700
#include "front.h"
#include "decimal.h"
#include "csv_source.h"
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/stat.h>

// One zero-initialized arena per compilation. The command-line driver registers
// the same teardown for diagnostics, successful runs, and failed builds.
typedef struct Chunk {
    struct Chunk *prev;
    size_t used, cap;
    max_align_t data[];
} Chunk;
static Chunk *pool;
static size_t allocated;
static Source *sources;

static _Noreturn void fatal(const char *why) {
    fprintf(stderr, "cox: %s\n", why);
    exit(1);
}

void *alloc_bytes(size_t n) {
    const size_t align = _Alignof(max_align_t);
    n = (n + align - 1) / align * align;
    if (!pool || pool->cap - pool->used < n) {
        size_t cap = n < 65536 ? 65536 : n;
        if (cap > 512u * 1024 * 1024 - allocated)
            fatal("compiler memory limit exceeded");
        Chunk *c = calloc(1, sizeof(Chunk) + cap);
        if (!c) fatal("out of memory");
        c->prev = pool;
        c->cap = cap;
        pool = c;
        allocated += cap;
    }
    void *ptr = (char *)pool->data + pool->used;
    pool->used += n;
    return ptr;
}

void *grow(void *ptr, int *cap, size_t size) {
    int old = *cap;
    *cap = old ? 2 * old : 8;
    void *out = alloc_bytes(*cap * size);
    if (ptr) memcpy(out, ptr, old * size);
    return out;
}

void compiler_free(void) {
    while (pool) {
        Chunk *prev = pool->prev;
        free(pool);
        pool = prev;
    }
    sources = NULL;
    allocated = 0;
}

char *copy_text(const char *s, size_t n) {
    char *p = alloc_bytes(n + 1);
    memcpy(p, s, n);
    return p;
}
char *spelling(Token *t) { return copy_text(t->at, t->len); }
int matches(Token *t, const char *s) {
    return t->len == (int)strlen(s) && !memcmp(t->at, s, t->len);
}

static int is_newline(char ch) { return ch == '\n' || ch == '\r'; }

// Consume CRLF as one newline without rewriting the source bytes.
static const char *after_newline(const char *p) {
    return p + ((*p == '\r' && p[1] == '\n') ? 2 : 1);
}

_Noreturn void error_at(Token *t, const char *fmt, ...) {
    const char *begin = t->at, *end = t->at;
    while (begin > t->file->text && !is_newline(begin[-1])) begin--;
    while (*end && !is_newline(*end)) end++;
    fprintf(stderr, "%s:%u:%td: error: ", t->file->name, t->line, t->at - begin + 1);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    const char *start = t->at - begin > 90 ? t->at - 90 : begin;
    if (end - start > 170) end = start + 170;
    fprintf(stderr, "  %.*s\n  ", (int)(end - start), start);
    for (const char *p = start; p < t->at; ++p) fputc(*p == '\t' ? '\t' : ' ', stderr);
    fputc('^', stderr);
    for (int i = 1; i < t->len && i < end - t->at; i++) fputc('~', stderr);
    fputc('\n', stderr);
    exit(1);
}

static int alpha(char c) {
    return c == '_' || ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z');
}
static int digit(char c) { return '0' <= c && c <= '9'; }
static int hex(char c) {
    if (digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

int64_t float_literal(Token *t, int negative) {
    char *s = alloc_bytes((size_t)t->len + 2);
    size_t n = 0;
    if (negative) s[n++] = '-';
    for (int i = 0; i < t->len; ++i) {
        if (t->at[i] == '_') {
            if (!i || i+1 == t->len || !digit(t->at[i-1]) || !digit(t->at[i+1]))
                error_at(t, "expected digits on both sides of '_'");
        } else s[n++] = t->at[i];
    }
    double v;
    if (!cx_parse_decimal(s, n, &v)) error_at(t, "invalid or out-of-range float literal");
    return (int64_t)cx_bits(v);
}

int64_t number(Token *t, int neg) {
    int base = 10, i = 0, prev = 0;
    uint64_t v = 0, max = (uint64_t)INT64_MAX + neg;
    if (t->len >= 2 && t->at[0] == '0' && (t->at[1] == 'x' || t->at[1] == 'X')) {
        base = 16;
        i = 2;
    }
    for (; i < t->len; i++) {
        char c = t->at[i];
        if (c == '_' && prev) { prev = 0; continue; }
        int d = hex(c);
        if (d < 0 || d >= base) error_at(t, "invalid base-%d integer", base);
        if (v > (max - d) / base) error_at(t, "integer exceeds signed 64-bit range");
        v = v * base + d;
        prev = 1;
    }
    if (!prev) error_at(t, "expected a digit at the end of this integer");
    if (v > INT64_MAX) return INT64_MIN;
    return neg ? -(int64_t)v : (int64_t)v;
}

// Literals use a length prefix, so a zero byte is ordinary data.
uint64_t *decode(Token *t) {
    uint64_t *lit = alloc_bytes(sizeof(uint64_t) + (size_t)t->len);
    char *out = (char *)(lit + 1);
    for (int i = 1; i < t->len - 1; ++i) {
        char c = t->at[i];
        if (c == '\\') {
            switch (c = t->at[++i]) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case '0': c = 0; break;
            case '"': case '\\': break;
            case 'x': {
                if (i + 2 >= t->len - 1 || hex(t->at[i+1]) < 0 || hex(t->at[i+2]) < 0)
                    error_at(t, "expected two hex digits after \\x");
                c = (char)(hex(t->at[i+1]) * 16 + hex(t->at[i+2]));
                i += 2;
                break;
            }
            default: error_at(t, "unknown escape '\\%c'", c);
            }
        }
        out[(*lit)++] = c;
    }
    return lit;
}

static void lex(Source *file) {
    // Exclude one UTF-8 byte order mark from both tokens and diagnostic columns.
    if (!strncmp(file->text, "\xef\xbb\xbf", 3)) file->text += 3;
    const char *p = file->text;
    int n = 0, cap = 0;
    uint32_t line = 1;
    for (;;) {
        if (*p == ' ' || *p == '\t') { p++; continue; }
        if (is_newline(*p)) { line++; p = after_newline(p); continue; }
        if (*p == '/' && p[1] == '/') {
            while (*p && !is_newline(*p)) p++;
            continue;
        }
        Token t = {file, p, 1, line, T_SYMBOL};
        if (*p == '/' && p[1] == '*') {
            int depth = 1;
            p += 2;
            while (depth) {
                if (!*p) error_at(&t, "unterminated block comment");
                if (*p == '/' && p[1] == '*') { depth++; p += 2; }
                else if (*p == '*' && p[1] == '/') { depth--; p += 2; }
                else if (is_newline(*p)) { line++; p = after_newline(p); }
                else p++;
            }
            continue;
        }
        if (!*p) t.kind = T_EOF;
        else if (digit(*p)) {
            t.kind = T_NUM;
            if (!(p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))) {
                do p++; while (digit(*p) || *p == '_');
                // Leave both dots of a half-open range to the operator scanner.
                if (p[0] == '.' && digit(p[1])) {
                    t.kind = T_FLOAT;
                    do p++; while (digit(*p) || *p == '_');
                }
                if (*p == 'e' || *p == 'E') {
                    t.kind = T_FLOAT;
                    p++;
                    if (*p == '+' || *p == '-') p++;
                }
            }
            while (alpha(*p) || digit(*p)) p++;
        } else if (alpha(*p)) {
            t.kind = T_IDENT;
            do p++; while (alpha(*p) || digit(*p));
            if (p - t.at > 128)
                error_at(&t, "identifier exceeds 128 bytes");
        } else if (*p == '"') {
            t.kind = T_STRING;
            p++;
            while (*p != '"') {
                if (!*p || is_newline(*p)) error_at(&t, "unterminated string");
                if (*p == '\\') {
                    p++;
                    if (!*p || is_newline(*p)) error_at(&t, "unterminated escape");
                }
                p++;
            }
            p++;
        } else {
            if ((p[1] == '=' && strchr("=!<>+-*/%", *p))
                || ((*p == '-' || *p == '=') && p[1] == '>') || (*p == '|' && p[1] == '>')
                || (*p == p[1] && strchr(".&|", *p))) p += 2;
            else if (strchr("(){}[],;:.?=+-*/%!<>", *p)) p++;
            else error_at(&t, "unexpected character (byte 0x%02x)", (unsigned char)*p);
        }
        t.len = (int)(p - t.at);
        GROW(file->tokens, n, cap);
        file->tokens[n++] = t;
        if (t.kind == T_EOF) return;
    }
}

Source *source_text(const char *name, const char *text) {
    Source *s = NEW(Source);
    s->name = s->path = name;
    s->text = text;
    s->next = sources;
    sources = s;
    lex(s);
    return s;
}

static Source *from_stdin(void) {
    const size_t max = 8 * 1024 * 1024;
    size_t n = 0, size = 4096;
    char *buf = alloc_bytes(size+1);
    for (;;) {
        size_t len = fread(buf+n, 1, size-n, stdin);
        if (ferror(stdin)) fatal("cannot read standard input");
        if (memchr(buf+n, 0, len)) fatal("unexpected NUL byte in source");
        n += len;
        if (n > max) fatal("expected source text up to 8 MiB");
        if (feof(stdin)) break;
        if (n == size) {
            size = size < max ? size * 2 : max+1;
            char *more = alloc_bytes(size+1);
            memcpy(more, buf, n);
            buf = more;
        }
    }
    return source_text("<stdin>", buf);
}

Source *load_source(const char *name, Token *from) {
    if (!from && !strcmp(name, "-")) return from_stdin();
    if (from && !strncmp(name, "std/", 4) && !strchr(name+4, '.')) {
        if (strcmp(name, "std/csv")) error_at(from, "unknown standard module '%s'. Try 'cox std'", name);
        for (Source *s = sources; s; s = s->next)
            if (s->text == csv_source) return NULL;
        return source_text("std/csv", csv_source);
    }
    if (from && name[0] != '/') {
        const char *parent = from->file->path;
        const char *slash = strrchr(parent, '/');
        if (slash) {
            size_t len = (size_t)(slash - parent + 1);
            char *path = alloc_bytes(len + strlen(name) + 1);
            memcpy(path, parent, len);
            strcpy(path + len, name);
            name = path;
        }
    }
    char *canonical = realpath(name, NULL);
    if (!canonical) {
        if (from) error_at(from, "cannot open %s: %s", name, strerror(errno));
        perror(name); exit(1);
    }
    for (Source *s = sources; s; s = s->next) {
        if (!strcmp(s->path, canonical)) { free(canonical); return NULL; }
    }
    Source *s = NEW(Source);
    s->name = name;
    s->path = copy_text(canonical, strlen(canonical));
    free(canonical);
    FILE *fp = fopen(s->path, "rb");
    if (!fp) { perror(name); exit(1); }
    if (fseek(fp, 0, SEEK_END)) fatal("cannot seek source file");
    long length = ftell(fp);
    if (length < 0 || length > 8 * 1024 * 1024) fatal("expected a source file up to 8 MiB");
    rewind(fp);
    char *data = alloc_bytes((size_t)length + 2);
    if (fread(data, 1, (size_t)length, fp) != (size_t)length) fatal("cannot read source file");
    fclose(fp);
    if (memchr(data, 0, (size_t)length)) fatal("unexpected NUL byte in source");
    s->text = data;
    s->next = sources;
    sources = s;
    lex(s);
    return s;
}

int is_source(dev_t dev, ino_t ino) {
    for (Source *s = sources; s; s = s->next) {
        struct stat st;
        if (!stat(s->path, &st) && st.st_dev == dev && st.st_ino == ino) return 1;
    }
    return 0;
}
