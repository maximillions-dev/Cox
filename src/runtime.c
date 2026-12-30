/* The VM and native image share operations, allocation policy and diagnostics.
 * The only platform calls are os_* and the standard byte/string routines. */
#include "runtime.h"

#include <stdbool.h>
#include <string.h>

enum { HEAP_LIMIT = 256 * 1024 * 1024 };
#ifdef COX_EMBED
#ifdef COX_NATIVE_RT
#error "Choose COX_EMBED or COX_NATIVE_RT, not both"
#endif
#define COX_EMBED_INTERNAL
#include "embed.h"
static _Thread_local size_t live_bytes;
static _Thread_local uint32_t source_line;
void cx_embed_reset(void) {
    live_bytes = 0;
    source_line = 0;
}
#else
static size_t live_bytes;
static uint32_t source_line;
static int arg_count;
static char **arg_values;

enum { INPUT_SIZE = 4096, OUTPUT_SIZE = 8192 };
static char pending[OUTPUT_SIZE];
static size_t pending_size;
static uint32_t pending_line;
static int interactive;
static char input[INPUT_SIZE];
static size_t next_byte, input_size;

void cx_init(int argc, char **argv) {
    arg_count = argc;
    arg_values = argv;
    next_byte = input_size = pending_size = 0;
    interactive = os_stdout_isatty();
}
#endif

/* The temporary provided by the caller can hold a signed 64-bit decimal
   number and a terminator. Unsigned negation also handles INT64_MIN. */
static char *decimal(char buf[22], int64_t n) {
    uint64_t magnitude = n < 0 ? -(uint64_t)n : (uint64_t)n;
    char *end = buf + 21;
    *end = 0;
    do {
        *--end = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    if (n < 0) *--end = '-';
    return end;
}

#ifndef COX_EMBED
static bool write_all(int fd, const char *p, size_t n) {
    while (n) {
        int64_t wrote = os_write(fd, p, n);
        if (wrote <= 0) return false;
        n -= (size_t)wrote;
        p += wrote;
    }
    return true;
}

/* Clear the buffer before a write. If a write fails, neither the diagnostic
 * path nor the platform exit hook can retry a partially written buffer. */
static bool drain(void) {
    size_t n = pending_size;
    pending_size = 0;
    return !n || write_all(1, pending, n);
}

void cx_flush(void) {
    if (!drain()) cx_fail(FAULT_IO, pending_line);
}

static void diagnostic(const char *message) {
    (void)write_all(2, message, strlen(message));
}

#endif

_Noreturn void cx_fail(int code, uint32_t line) {
    const char *message;
#ifndef COX_EMBED
    char buf[22];
    (void)drain(); /* preserve any previous output and the original fault */
#endif
    switch (code) {
    case FAULT_OVERFLOW: message = "integer overflow"; break;
    case FAULT_ZERO:     message = "division by zero"; break;
    case FAULT_STACK:    message = "stack overflow"; break;
    case FAULT_BOUNDS:   message = "index out of bounds"; break;
    case FAULT_MEMORY:   message = "out of memory"; break;
    case FAULT_ASSERT:   message = "assertion failed"; break;
    case FAULT_IO:       message = "I/O error"; break;
#ifndef COX_CORE_ONLY
    case FAULT_KEY:      message = "missing map key"; break;
    case FAULT_FLOAT:    message = "float overflow"; break;
    case FAULT_CAST:     message = "float outside signed 64-bit range"; break;
    case FAULT_DOMAIN:   message = "argument outside function domain"; break;
#endif
    default:             message = "invalid operation"; break;
    }
#ifdef COX_EMBED
    cx_embed_raise(message, line);
#else
    diagnostic("cox: runtime error at line ");
    diagnostic(decimal(buf, line));
    diagnostic(": ");
    diagnostic(message);
    diagnostic("\n");
    os_exit(1);
#endif
}

#ifndef COX_EMBED
static void output(const char *p, size_t n) {
    if (!n) return;
    if (n > sizeof pending - pending_size) cx_flush();
    if (interactive || n >= sizeof pending) {
        if (!write_all(1, p, n)) cx_fail(FAULT_IO, source_line);
        return;
    }
    if (!pending_size) pending_line = source_line;
    if (n == 1) pending[pending_size] = *p;
    else memcpy(pending + pending_size, p, n);
    pending_size += n;
}
#endif

#ifdef COX_NATIVE_RT
/* os_alloc is mmap in the freestanding image. Subdivide slabs into fixed-size
 * cells so e.g. an integer option doesn't consume a page and two syscalls.
 * A cell header is a back-pointer while in use, a next pointer when free. */
typedef struct Slab Slab;
typedef union Cell Cell;
union Cell { Cell *next; Slab *owner; };
struct Slab { Slab *prev, *next; Cell *free; unsigned used, capacity; };
enum { BINS = 8, SLAB = 16384 };
static Slab *bins[BINS];

static unsigned size_class(size_t bytes) {
    if (bytes <= 32) return 0;
    if (bytes > (32u << (BINS - 1))) return BINS;
    return 32u - (unsigned)__builtin_clz((unsigned)(bytes - 1) >> 5);
}

static void link_slab(Slab *s, unsigned i) {
    s->prev = NULL;
    s->next = bins[i];
    if (s->next) s->next->prev = s;
    bins[i] = s;
}

static void unlink_slab(Slab *s, unsigned i) {
    if (s->next) s->next->prev = s->prev;
    if (s->prev) s->prev->next = s->next;
    else bins[i] = s->next;
}

static void *allocate(size_t bytes) {
    unsigned i = size_class(bytes);
    if (i == BINS) return os_alloc(bytes);
    Slab *s = bins[i];
    size_t step = sizeof(Cell) + (32u << i);
    if (!s) {
        s = os_alloc(SLAB);
        if (!s) return NULL;
        s->used = 0;
        s->free = NULL;
        s->capacity = (unsigned)((SLAB - sizeof(Slab)) / step);
        link_slab(s, i);
    }
    /* Reuse a returned cell before touching fresh storage. When no returned
     * cells remain, used is the first unallocated index in the slab. */
    Cell *p = s->free;
    if (p) s->free = p->next;
    else p = (Cell *)((char *)(s + 1) + (size_t)s->used * step);
    if (++s->used == s->capacity) unlink_slab(s, i);
    p->owner = s;
    return p + 1;
}

static void deallocate(void *p, size_t bytes) {
    unsigned i = size_class(bytes);
    if (i == BINS) {
        os_free(p, bytes);
        return;
    }
    Cell *cell = (Cell *)p - 1;
    Slab *s = cell->owner;
    if (s->used == s->capacity) link_slab(s, i);
    cell->next = s->free;
    s->free = cell;
    /* At most one completely empty slab per size class. */
    if (!--s->used && (s->prev || s->next)) {
        unlink_slab(s, i);
        os_free(s, SLAB);
    }
}
#elif defined(COX_EMBED)
#define allocate cx_embed_alloc
#define deallocate cx_embed_free
#else
#define allocate os_alloc
#define deallocate os_free
#endif

/* Strings hold bytes plus a trailing NUL for OS paths. Other objects hold
 * words. A field mask describes which words are owned references. Arrays use
 * either zero or ALL_REFS. An option is null or a one-field record. */
#define STRING_MASK (UINT64_C(1) << 63)
#define ALL_REFS UINT64_MAX
_Static_assert(CX_MAX_FIELDS < 64, "record masks reserve the high bit");
typedef struct Object Object;
struct Object {
    union { size_t owners; Object *next_dead; };
    uint64_t mask;
    uint32_t len, cap;
    Value items[];
};

static Object *obj(Value v) { return (Object *)(uintptr_t)v; }
static Value word(Object *o) { return (Value)(uintptr_t)o; }
static char *bytes(Object *o) { return (char *)o->items; }

#if defined(COX_NATIVE_RT) || defined(COX_EMBED)
_Static_assert(offsetof(Object, owners) == CX_OFF_OWNERS, "native owners offset");
_Static_assert(offsetof(Object, mask) == CX_OFF_MASK, "native mask offset");
_Static_assert(offsetof(Object, len) == CX_OFF_LEN, "native length offset");
_Static_assert(offsetof(Object, items) == CX_OFF_ITEMS, "native payload offset");
#else
/* Only compiler-proven primitive reads reach this path. The binding keeps
 * the container alive, and the returned scalar carries no ownership. */
Value cx_peek(uint32_t op, Value container, Value index, uint32_t line) {
    Object *a = obj(container);
    if (op == CX_LEN_ARRAY || op == CX_LEN_STR) return a->len;
    if (index >= a->len) cx_fail(FAULT_BOUNDS, line);
    if (op == CX_BYTE) return (unsigned char)bytes(a)[index];
    if (op == CX_INDEX && !a->mask) return a->items[index];
    cx_fail(FAULT_INVALID, line);
}
#endif

static size_t object_size(uint64_t mask, uint64_t cap) {
    if (cap > HEAP_LIMIT) cx_fail(FAULT_MEMORY, source_line);
    size_t payload = mask == STRING_MASK ? (size_t)cap + 1 : (size_t)cap * sizeof(Value);
    return sizeof(Object) + payload;
}

static Object *create(uint64_t mask, uint64_t cap) {
    size_t n = object_size(mask, cap);
    if (n > HEAP_LIMIT - live_bytes) cx_fail(FAULT_MEMORY, source_line);
    Object *o = allocate(n);
    if (!o) cx_fail(FAULT_MEMORY, source_line);
    live_bytes += n;
    o->owners = 1;
    o->mask = mask;
    o->cap = (uint32_t)cap;
    o->len = 0;
    return o;
}

static void destroy(Object *o) {
    size_t n = object_size(o->mask, o->cap);
    live_bytes -= n;
    deallocate(o, n);
}

static bool has_children(Object *o) { return o->mask && o->mask != STRING_MASK; }

static bool reference_at(Object *o, uint32_t i) {
    return o->mask == ALL_REFS || (o->mask && ((o->mask >> i) & 1));
}

static Value retain(Value v) {
    if (v) ++obj(v)->owners;
    return v;
}

/* Use dead objects themselves as the worklist. Last-owner release therefore
 * needs neither extra allocations nor a recursive descent on the C stack. */
static void release(Value v) {
    Object *dead = obj(v);
    if (!dead || --dead->owners) return;
    if (!has_children(dead)) { destroy(dead); return; }
    dead->next_dead = NULL;
    while (dead) {
        Object *o = dead;
        dead = o->next_dead;
        if (has_children(o)) {
            for (uint32_t i = 0; i < o->len; ++i) {
                if (!reference_at(o, i)) continue;
                Object *child = obj(o->items[i]);
                if (child && !--child->owners) {
                    child->next_dead = dead;
                    dead = child;
                }
            }
        }
        destroy(o);
    }
}

/* Consume one owner. Reuse unique storage, move when growing, or retain
 * children when a shared collection needs a private copy. */
static Object *writable(Object *o, uint32_t need) {
    if (o->owners == 1 && o->cap >= need) return o;
    uint32_t cap = need;
    uint32_t target = o->cap * 2;
    if (o->mask == STRING_MASK && target < 16) target = 16;
    if (need > o->cap && target > need) {
        /* When doubling would exceed the budget, grow as far as we can
         * before releasing the old buffer. Exact growth on every subsequent
         * push would turn a long append loop quadratic near the heap limit. */
        size_t required = object_size(o->mask, need);
        if (required > HEAP_LIMIT - live_bytes) cx_fail(FAULT_MEMORY, source_line);
        size_t unit = o->mask == STRING_MASK ? 1 : sizeof(Value);
        size_t room = (HEAP_LIMIT - live_bytes - required) / unit;
        uint32_t extra = target - need;
        if (extra <= room) cap += extra;
        else if (o->owners == 1) cap += (uint32_t)room;
    }
    Object *copy = create(o->mask, cap);
    copy->len = o->len;
    size_t n = o->mask == STRING_MASK ? o->len + 1 : o->len * sizeof(Value);
    memcpy(copy->items, o->items, n);
    if (!--o->owners) {
        destroy(o);
    } else if (has_children(o)) {
        for (uint32_t i = 0; i < o->len; ++i)
            if (reference_at(o, i)) retain(o->items[i]);
    }
    return copy;
}

static Object *string(const char *p, uint64_t n) {
    Object *s = create(STRING_MASK, n);
    s->len = (uint32_t)n;
    if (n) memcpy(bytes(s), p, s->len);
    bytes(s)[s->len] = 0;
    return s;
}

#ifdef COX_EMBED
Value cx_embed_string(const char *p, size_t n) { return word(string(p, n)); }

const char *cx_bytes(Value value, size_t *length) {
    Object *s = obj(value);
    if (!s || s->mask != STRING_MASK) {
        if (length) *length = 0;
        return NULL;
    }
    if (length) *length = s->len;
    return bytes(s);
}

Value cx_field(Value record, int index) {
    Object *o = obj(record);
    if (!o || o->mask == STRING_MASK || index < 0 || (uint32_t)index >= o->len) return 0;
    return o->items[index];
}
#endif

static Object *append(Object *s, const char *p, uint32_t n) {
    if (!n) return s;
    s = writable(s, s->len + n);
    memcpy(bytes(s) + s->len, p, n);
    s->len += n;
    bytes(s)[s->len] = 0;
    return s;
}

static Object *push(Object *a, Value v) {
    a = writable(a, a->len + 1);
    a->items[a->len++] = v;
    return a;
}

static Value some(Value v, bool is_ref) {
    Object *box = create(is_ref, 1);
    box->len = 1;
    box->items[0] = v;
    return word(box);
}

static Value get_field(Object *o, uint32_t i) {
    Value v = o->items[i];
    if (reference_at(o, i)) retain(v);
    release(word(o));
    return v;
}

static Value parse_int(Object *s) {
    const char *p = bytes(s);
    bool negative = p[0] == '-';
    uint32_t i = negative || p[0] == '+';
    uint64_t limit = (uint64_t)INT64_MAX + negative;
    if (i >= s->len) return 0;
    uint64_t n = 0;
    for (; i < s->len; i++) {
        unsigned digit = (unsigned)(p[i] - '0');
        if (digit > 9 || n > (limit - digit) / 10) return 0;
        n = n * 10 + digit;
    }
    return some(negative ? -n : n, false);
}

static bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* Maximal suffix under one of the two possible byte orders. */
static uint32_t suffix(const char *p, uint32_t n, bool reverse, uint32_t *period) {
    uint32_t best = 0, probe = 1, k = 0, step = 1;
    while (probe + k < n) {
        unsigned char a = (unsigned char)p[best + k];
        unsigned char b = (unsigned char)p[probe + k];
        if (a == b) {
            if (++k == step) {
                probe += step;
                k = 0;
            }
        } else if ((a > b) != reverse) {
            probe += k + 1;
            step = probe - best;
            k = 0;
        } else {
            best = probe++;
            step = 1;
            k = 0;
        }
    }
    *period = step;
    return best;
}

/* Return the byte index of a match, or s->len on failure. The two-way
 * algorithm keeps split and contains linear on repetitive input, without
 * allocating a search table. Check the right half before the left half. */
static uint32_t find(Object *s, Object *sub, uint32_t from) {
    uint32_t n = sub->len;
    if (!n) return from;
    if (n > s->len - from) return s->len;
    char *p = bytes(s), *q = bytes(sub);
    if (n == 1) {
        while (from < s->len && p[from] != q[0]) ++from;
        return from;
    }
    uint32_t step, other_step, overlap = 0, skip = 0;
    uint32_t cut = suffix(q, n, false, &step);
    uint32_t other = suffix(q, n, true, &other_step);
    if (other > cut) {
        cut = other;
        step = other_step;
    }
    if (!memcmp(q, q + step, cut)) overlap = n - step;
    else step = cut > n - cut ? cut : n - cut + 1;

    while (from <= s->len - n) {
        uint32_t i = cut > skip ? cut : skip;
        while (i < n && p[from + i] == q[i]) ++i;
        if (i < n) {
            from += i - cut + 1;
            skip = 0;
            continue;
        }
        i = cut;
        while (i > skip && p[from + i - 1] == q[i - 1]) --i;
        if (i <= skip) return from;
        from += step;
        skip = overlap;
    }
    return s->len;
}

static Object *split(Object *s, Object *sep) {
    Object *out = create(ALL_REFS, sep->len ? 2 : s->len);
    if (!sep->len) {
        /* There are only 256 distinct byte strings. The first occurrence
         * owns the lookup entry and subsequent elements share its storage. */
        Value seen[256] = {0};
        for (uint32_t i = 0; i < s->len; i++) {
            unsigned char c = (unsigned char)bytes(s)[i];
            if (seen[c]) retain(seen[c]);
            else seen[c] = word(string(bytes(s) + i, 1));
            out->items[out->len++] = seen[c];
        }
    } else {
        uint32_t pos = 0;
        for (;;) {
            uint32_t end = find(s, sep, pos);
            out = push(out, word(string(bytes(s) + pos, end - pos)));
            if (end == s->len) break;
            pos = end + sep->len;
        }
    }
    return out;
}

static Object *join(Object *a, Object *sep) {
    uint64_t n = a->len ? (uint64_t)(a->len - 1) * sep->len : 0;
    for (uint32_t i = 0; i < a->len; ++i) n += obj(a->items[i])->len;
    Object *out = create(STRING_MASK, n);
    char *dst = bytes(out);
    for (uint32_t i = 0; i < a->len; ++i) {
        Object *s = obj(a->items[i]);
        if (i && sep->len) {
            memcpy(dst, bytes(sep), sep->len);
            dst += sep->len;
        }
        memcpy(dst, bytes(s), s->len);
        dst += s->len;
    }
    *dst = 0;
    out->len = (uint32_t)n;
    return out;
}

#ifndef COX_EMBED
static Value read_file(Object *path) {
    /* Embedded NULs must never silently shorten a requested path. */
    if (strlen(bytes(path)) != path->len) return 0;
    int fd = os_open(bytes(path));
    if (fd < 0) return 0;
    Object *s = string("", 0);
    char buffer[8192];
    for (;;) {
        int64_t n = os_read(fd, buffer, sizeof buffer);
        if (n <= 0) {
            os_close(fd);
            if (!n) return some(word(s), true);
            release(word(s));
            return 0;
        }
        s = append(s, buffer, (uint32_t)n);
    }
}

static Value read_line(void) {
    Object *s = NULL;
    for (;;) {
        if (next_byte == input_size) {
            /* A prompt on a pipe must be visible before the next blocking
             * read. Already buffered lines can be processed as a batch. */
            cx_flush();
            int64_t n = os_read(0, input, sizeof input);
            if (n <= 0) {
                if (n == 0 && s) return some(word(s), true);
                release(word(s));
                return 0;
            }
            next_byte = 0;
            input_size = (size_t)n;
        }
        size_t start = next_byte;
        while (next_byte < input_size && input[next_byte] != '\n') ++next_byte;
        uint32_t n = (uint32_t)(next_byte - start);
        if (!s) s = string(input + start, n);
        else s = append(s, input + start, n);
        if (next_byte < input_size) {
            ++next_byte;
            if (s->len && bytes(s)[s->len - 1] == '\r') bytes(s)[--s->len] = 0;
            return some(word(s), true);
        }
    }
}

#endif

#ifndef COX_CORE_ONLY
#include "decimal.h"
#include "maps.inc"

static Value checked_real(double x) {
    Value v = cx_bits(x);
    if (!cx_finite(v)) cx_fail(FAULT_FLOAT, source_line);
    return v;
}
#include "standard.inc"
#endif

Value cx_op(uint32_t op, int64_t imm, Value *args, uint32_t argc, uint32_t line) {
    source_line = line;
    char buf[22];
    Value x = argc ? args[0] : 0, y = argc > 1 ? args[1] : 0;
    Object *a = obj(x), *b = obj(y);
    Value result = 0;

    switch (op) {
#ifndef COX_CORE_ONLY
    case CX_MAP_NEW: case CX_MAP_SET: case CX_MAP_INDEX: case CX_MAP_GET:
    case CX_MAP_HAS: case CX_MAP_LEN: case CX_MAP_KEYS: case CX_MAP_VALUES:
    case CX_MAP_REMOVE: return map_op(op, imm, args);
    case CX_LIBRARY: return standard_op(imm, args);
    case CX_FLOAT: return cx_bits((double)(int64_t)x);
    case CX_INT:
        if (cx_real(x) < -0x1p63 || cx_real(x) >= 0x1p63) cx_fail(FAULT_CAST, line);
        return (Value)(int64_t)cx_real(x);
    case CX_FADD: return checked_real(cx_real(x) + cx_real(y));
    case CX_FSUB: return checked_real(cx_real(x) - cx_real(y));
    case CX_FMUL: return checked_real(cx_real(x) * cx_real(y));
    case CX_FDIV:
        if (cx_real(y) == 0) cx_fail(FAULT_ZERO, line);
        return checked_real(cx_real(x) / cx_real(y));
    case CX_FNEG: return x ^ (UINT64_C(1) << 63);
    case CX_FEQ: return cx_real(x) == cx_real(y);
    case CX_FNE: return cx_real(x) != cx_real(y);
    case CX_FLT: return cx_real(x) < cx_real(y);
    case CX_FLE: return cx_real(x) <= cx_real(y);
    case CX_FGT: return cx_real(x) > cx_real(y);
    case CX_FGE: return cx_real(x) >= cx_real(y);
    case CX_PARSE_FLOAT: {
        double v;
        if (cx_parse_decimal(bytes(a), a->len, &v)) result = some(cx_bits(v), false);
        break;
    }
    case CX_TEXT_FLOAT: case CX_PRINT_FLOAT: {
        char tmp[64];
        int n = cx_format_decimal(cx_real(x), tmp);
        if (!n) cx_fail(FAULT_FLOAT, line);
        if (op == CX_TEXT_FLOAT) return word(string(tmp, (size_t)n));
#ifdef COX_EMBED
        cx_embed_raise("I/O is unavailable in embedded Cox", line);
#else
        output(tmp, (size_t)n);
        return 0;
#endif
    }
#endif
    case CX_STR: {
        const char *literal = (const char *)(uintptr_t)imm;
        uint64_t n;
        memcpy(&n, literal, sizeof n);
        return word(string(literal + sizeof n, n));
    }
    case CX_RETAIN: return retain(x);
    case CX_RELEASE: release(x); return 0;
#ifdef COX_EMBED
    case CX_PRINT_INT: case CX_PRINT_BOOL: case CX_PRINT_STR: case CX_NEWLINE:
    case CX_FLUSH: case CX_READ: case CX_LINE: case CX_ARGS:
        cx_embed_raise("I/O and process arguments are unavailable in embedded Cox", line);
#else
    case CX_PRINT_INT: {
        char *p = decimal(buf, (int64_t)x);
        output(p, (size_t)(buf + 21 - p));
        return 0;
    }
    case CX_PRINT_BOOL: output(x ? "true" : "false", x ? 4 : 5); return 0;
    case CX_PRINT_STR: output(bytes(a), a->len); break;
    case CX_FLUSH: cx_flush(); return 0;
    case CX_NEWLINE: output("\n", 1); return 0;
#endif
    case CX_ASSERT:
        if (!x) cx_fail(FAULT_ASSERT, line);
        return 0;
    case CX_STREQ:
        result = a->len == b->len && !memcmp(bytes(a), bytes(b), a->len);
        release(y);
        break;
    case CX_CONCAT:
        if (!a->len) { release(x); return y; }
        a = append(a, bytes(b), b->len);
        release(y);
        return word(a);
    case CX_LEN_STR:
    case CX_LEN_ARRAY: result = a->len; break;
    case CX_BYTE:
        if (y >= a->len) cx_fail(FAULT_BOUNDS, line);
        result = (unsigned char)bytes(a)[y];
        break;
    case CX_SLICE:
        if (y > args[2] || args[2] > a->len) cx_fail(FAULT_BOUNDS, line);
        result = word(string(bytes(a) + y, args[2] - y));
        break;
    case CX_TEXT_INT: {
        char *p = decimal(buf, (int64_t)x);
        return word(string(p, (size_t)(buf + 21 - p)));
    }
    case CX_TEXT_BOOL: return word(x ? string("true", 4) : string("false", 5));
    case CX_ARRAY:
    case CX_RECORD: {
        uint64_t mask = op == CX_RECORD ? (uint64_t)imm : (imm ? ALL_REFS : 0);
        Object *o = create(mask, argc);
        if (argc) memcpy(o->items, args, argc * sizeof(Value));
        o->len = argc;
        return word(o);
    }
    case CX_REPEAT: {
        if ((int64_t)y < 0) cx_fail(FAULT_BOUNDS, line);
        Object *o = create(imm ? ALL_REFS : 0, y);
        o->len = (uint32_t)y;
        if (!x) {
            size_t payload = o->len * sizeof(Value);
#ifdef COX_NATIVE_RT
            /* Large native objects come straight from Linux's zero-filled
             * anonymous mapping. Reused slab cells still need clearing. */
            if (size_class(sizeof(Object) + payload) == BINS) return word(o);
#endif
            memset(o->items, 0, payload);
        } else {
            for (uint32_t i = 0; i < o->len; i++) o->items[i] = x;
            if (imm) {
                if (o->len) obj(x)->owners += o->len - 1;
                else release(x);
            }
        }
        return word(o);
    }
    case CX_INDEX:
        if (y >= a->len) cx_fail(FAULT_BOUNDS, line);
        return get_field(a, (uint32_t)y);
    case CX_SET:
    case CX_UPDATE: {
        Value i = op == CX_SET ? y : (Value)imm;
        if (i >= a->len) cx_fail(FAULT_BOUNDS, line);
        a = writable(a, a->len);
        if (reference_at(a, (uint32_t)i)) release(a->items[i]);
        a->items[i] = args[argc - 1];
        return word(a);
    }
    case CX_PUSH: return word(push(a, y));
    case CX_FIELD: return get_field(a, (uint32_t)imm);
    case CX_SOME: return some(x, imm != 0);
    case CX_UNWRAP:
        if (!x) cx_fail(FAULT_INVALID, line);
        return get_field(a, 0);
    case CX_GET:
        if (y < a->len) {
            bool is_ref = a->mask == ALL_REFS;
            return some(get_field(a, (uint32_t)y), is_ref);
        }
        break;
    case CX_PARSE_INT: result = parse_int(a); break;
#ifndef COX_EMBED
    case CX_READ: cx_flush(); result = read_file(a); break;
    case CX_LINE: return read_line();
    case CX_ARGS: {
        Object *out = create(ALL_REFS, arg_count > 1 ? (uint32_t)arg_count - 1 : 0);
        for (int i = 1; i < arg_count; ++i) {
            char *arg = arg_values[i];
            out->items[out->len++] = word(string(arg, strlen(arg)));
        }
        return word(out);
    }
#endif
    case CX_SPLIT: result = word(split(a, b)); release(y); break;
    case CX_TRIM: {
        uint32_t start = 0, end = a->len;
        while (start < end && space(bytes(a)[start])) ++start;
        while (end > start && space(bytes(a)[end - 1])) --end;
        if (!start && end == a->len) return x;
        result = word(string(bytes(a) + start, end - start));
        break;
    }
    case CX_CONTAINS:
        result = !b->len || find(a, b, 0) < a->len;
        release(y);
        break;
    case CX_JOIN: result = word(join(a, b)); release(y); break;
    case CX_CHAR: {
        if (x > 255) cx_fail(FAULT_BOUNDS, line);
        unsigned char c = (unsigned char)x;
        return word(string((const char *)&c, 1));
    }
    case CX_RANGE: {
        uint64_t n = (int64_t)x < (int64_t)y ? y - x : 0;
        Object *out = create(0, n);
        for (uint32_t i = 0; i < n; ++i) out->items[i] = x + i;
        out->len = (uint32_t)n;
        return word(out);
    }
    default: cx_fail(FAULT_INVALID, line);
    }
    /* Cases that break leave ownership of operand zero here. */
    release(x);
    return result;
}
