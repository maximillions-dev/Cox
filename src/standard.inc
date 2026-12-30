/* Implementation of the typed operations listed in standard.def. Included
 * once by runtime.c so collection helpers and ownership stay private. */
#include "standard.h"

static bool less(Value x, Value y, int kind) {
    if (kind == STD_REAL) return cx_real(x) < cx_real(y);
    if (kind == STD_STRING) {
        Object *a = obj(x), *b = obj(y);
        int cmp = memcmp(bytes(a), bytes(b), a->len < b->len ? a->len : b->len);
        return cmp ? cmp < 0 : a->len < b->len;
    }
    return (int64_t)x < (int64_t)y;
}

static double root(double x) {
    if (x < 0) cx_fail(FAULT_DOMAIN, source_line);
#if defined(__x86_64__)
    __asm__("sqrtsd %1,%0" : "=x"(x) : "x"(x));
    return x;
#elif defined(__aarch64__)
    __asm__("fsqrt %d0,%d1" : "=w"(x) : "w"(x));
    return x;
#elif defined(__wasm__)
    return __builtin_sqrt(x);
#else
    if (x == 0) return x;
    // Normalize subnormals before seeding Newton's method.
    if (x < 0x1p-1022) return root(x * 0x1p54) * 0x1p-27;
    double y = cx_real((cx_bits(x) >> 1) + UINT64_C(0x1ff8000000000000));
    for (int i = 0; i < 7; i++) y = 0.5 * (y + x/y);
    return y;
#endif
}

static Value math_op(enum Standard id, int kind, Value *args) {
    Value x = args[0];
    double f = cx_real(x);
    switch (id) {
    case STD_MATH_ABS:
        if (kind == STD_REAL) return x & INT64_MAX;
        if (x == (Value)INT64_MIN) cx_fail(FAULT_OVERFLOW, source_line);
        return (int64_t)x < 0 ? 0 - x : x;
    case STD_MATH_MIN: return less(x, args[1], kind) ? x : args[1];
    case STD_MATH_MAX: return less(x, args[1], kind) ? args[1] : x;
    case STD_MATH_CLAMP:
        if (less(args[2], args[1], kind)) cx_fail(FAULT_DOMAIN, source_line);
        if (less(x, args[1], kind)) return args[1];
        return less(args[2], x, kind) ? args[2] : x;
    case STD_MATH_FLOOR: case STD_MATH_CEIL: case STD_MATH_ROUND: {
        if (f >= 0x1p52 || f <= -0x1p52 || f == 0) return x;
        double whole = (double)(int64_t)f;
        if (id == STD_MATH_FLOOR && f < whole) --whole;
        if (id == STD_MATH_CEIL && f > whole) ++whole;
        if (id == STD_MATH_ROUND) {
            if (f - whole >= 0.5) ++whole;
            else if (whole - f >= 0.5) --whole;
        }
        return whole == 0 && f < 0 ? cx_bits(-0.0) : cx_bits(whole);
    }
    case STD_MATH_SQRT: return cx_bits(root(f));
    case STD_MATH_POW: {
        uint64_t exponent = args[1];
        if ((int64_t)exponent < 0) {
            if (f == 0) cx_fail(FAULT_ZERO, source_line);
            exponent = 0 - exponent;
            f = 1.0 / f;
        }
        double out = 1;
        while (exponent) {
            if (exponent & 1) out *= f;
            exponent >>= 1;
            if (exponent) f *= f;
        }
        return checked_real(out);
    }
    default: cx_fail(FAULT_INVALID, source_line);
    }
}

static void swap_items(Value *a, Value *b) {
    Value tmp = *a;
    *a = *b;
    *b = tmp;
}

// In-place heapsort on a private array. No recursion or element ownership changes.
static void sink(Value *v, uint32_t i, uint32_t n, int kind) {
    while (2*i + 1 < n) {
        uint32_t child = 2*i + 1;
        if (child+1 < n && less(v[child], v[child+1], kind)) child++;
        if (!less(v[i], v[child], kind)) return;
        swap_items(&v[i], &v[child]);
        i = child;
    }
}

static Object *sorted(Object *a, int kind) {
    a = writable(a, a->len);
    Value *v = a->items;
    for (uint32_t i = a->len/2; i > 0; i--) sink(v, i-1, a->len, kind);
    for (uint32_t n = a->len; n > 1; n--) {
        swap_items(v, v+n-1);
        sink(v, 0, n-1, kind);
    }
    return a;
}

static double numeric(Value v, int kind) {
    return kind == STD_REAL ? cx_real(v) : (double)(int64_t)v;
}

// Add coefficient * 2^shift to a nonnegative integer. Splitting each
// coefficient into 32-bit parts keeps all intermediates within 64 bits.
static void accumulate(CxDecimalInt *a, uint64_t coefficient, unsigned shift) {
    unsigned pos = shift / 32, bits = shift % 32;
    uint64_t carry = 0;
    while (coefficient || carry) {
        carry += a->limb[pos] + ((uint64_t)(uint32_t)coefficient << bits);
        a->limb[pos++] = (uint32_t)carry;
        carry >>= 32;
        coefficient >>= 32;
    }
    if (a->used < (int)pos) a->used = (int)pos;
}

// Accumulate floats in units of the smallest subnormal. A finite double
// needs 2098 bits, and a 256 MiB heap permits fewer than 2^25 addends.
// Two fixed-size magnitudes suffice even when cancellation happens last.
static Value exact_total(const Value *items, uint32_t count, int kind, uint32_t divisor) {
    CxDecimalInt bins[2] = {0}, denominator;
    for (uint32_t i = 0; i < count; i++) {
        Value x = items[i];
        uint64_t sign = x >> 63;
        if (kind == STD_REAL) {
            unsigned exp = (unsigned)(x >> 52) & 2047;
            uint64_t coeff = x & ((UINT64_C(1) << 52) - 1);
            if (exp) coeff |= UINT64_C(1) << 52;
            accumulate(&bins[sign], coeff, exp ? exp-1 : 0);
        } else accumulate(&bins[sign], sign ? 0-x : x, 0);
    }
    int neg = dec_cmp(bins, bins+1) < 0;
    dec_sub(&bins[neg], &bins[!neg]);
    dec_init(&denominator, divisor);
    double answer;
    if (!dec_ratio(&bins[neg], &denominator, kind == STD_REAL ? -1074 : 0,
                   (uint64_t)neg << 63, 0, &answer))
        cx_fail(FAULT_FLOAT, source_line);
    return cx_bits(answer);
}

static Value aggregate(enum Standard id, int kind, Object *a) {
    uint32_t n = a->len;
    if (id == STD_STATS_SUM && kind == STD_NUMBER) {
        int64_t sum = 0;
        for (uint32_t i = 0; i < n; i++)
            if (__builtin_add_overflow(sum, (int64_t)a->items[i], &sum))
                cx_fail(FAULT_OVERFLOW, source_line);
        return (Value)sum;
    }
    if (!n) return 0; // empty mean is none, empty float sum is +0.0
    if (id == STD_STATS_MEAN) return some(exact_total(a->items, n, kind, n), false);
    return exact_total(a->items, n, kind, 1);
}

static Value list_op(enum Standard id, int kind, Value *args) {
    Value x = args[0], result = 0;
    Object *a = obj(x);
    uint32_t n = a->len;
    switch (id) {
    case STD_STATS_SUM: case STD_STATS_MEAN:
        result = aggregate(id, kind, a);
        break;
    case STD_STATS_MEDIAN:
        if (n) {
            a = sorted(a, kind);
            Value v = (n & 1) ? cx_bits(numeric(a->items[n/2], kind))
                              : exact_total(a->items + n/2 - 1, 2, kind, 2);
            result = some(v, false);
        }
        break;
    case STD_LISTS_FIRST: case STD_LISTS_LAST:
        if (n) {
            bool refs = a->mask == ALL_REFS;
            return some(get_field(a, id == STD_LISTS_FIRST ? 0 : n-1), refs);
        }
        break;
    case STD_LISTS_REVERSE:
        a = writable(a, n);
        for (uint32_t i = 0; i < n/2; i++) swap_items(a->items+i, a->items+n-1-i);
        return word(a);
    case STD_LISTS_SORTED: return word(sorted(a, kind));
    case STD_LISTS_SLICE: {
        if (args[1] > args[2] || args[2] > n) cx_fail(FAULT_BOUNDS, source_line);
        Object *out = create(a->mask, args[2] - args[1]);
        for (uint32_t i = (uint32_t)args[1]; i < args[2]; i++) {
            Value v = a->items[i];
            out->items[out->len++] = a->mask ? retain(v) : v;
        }
        result = word(out);
        break;
    }
    case STD_LISTS_CONCAT: {
        Object *b = obj(args[1]);
        a = writable(a, n + b->len);
        for (uint32_t i = 0; i < b->len; i++) {
            Value v = b->items[i];
            a->items[a->len++] = a->mask ? retain(v) : v;
        }
        release(args[1]);
        return word(a);
    }
    default: cx_fail(FAULT_INVALID, source_line);
    }
    release(word(a));
    return result;
}

// Return a Unicode scalar's byte width or zero for malformed input.
static unsigned width_utf8(const unsigned char *s, uint32_t n) {
    unsigned c = s[0];
    if (c < 128) return 1;
    if (c < 0xc2 || c > 0xf4) return 0;
    unsigned width = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    if (n < width) return 0;
    for (unsigned i = 1; i < width; i++) if ((s[i] & 0xc0) != 0x80) return 0;
    if ((c == 0xe0 && s[1] < 0xa0) || (c == 0xed && s[1] >= 0xa0) ||
        (c == 0xf0 && s[1] < 0x90) || (c == 0xf4 && s[1] >= 0x90)) return 0;
    return width;
}

static Value unicode_op(enum Standard id, Object *s) {
    const unsigned char *p = (const unsigned char *)bytes(s);
    uint32_t count = 0;
    for (uint32_t i = 0; i < s->len; count++) {
        unsigned w = width_utf8(p+i, s->len-i);
        if (!w) return 0; // false or none
        i += w;
    }
    if (id == STD_UTF8_VALID) return 1;
    if (id == STD_UTF8_LEN) return some(count, false);
    Object *a = create(ALL_REFS, count);
    for (uint32_t i = 0; i < s->len;) {
        unsigned w = width_utf8(p+i, s->len-i);
        a->items[a->len++] = word(string(bytes(s)+i, w));
        i += w;
    }
    return some(word(a), true);
}

static Object *parts(Object *s, bool lines) {
    Object *out = create(ALL_REFS, 4);
    const char *p = bytes(s);
    uint32_t start = 0;
    for (uint32_t i = 0; i < s->len; i++) {
        if (lines ? p[i] == '\n' || p[i] == '\r' : space(p[i])) {
            if (lines || start < i) out = push(out, word(string(p+start, i-start)));
            if (lines && p[i] == '\r' && p[i+1] == '\n') i++;
            start = i+1;
        }
    }
    if (start < s->len) out = push(out, word(string(p+start, s->len-start)));
    return out;
}

static Object *replace_all(Object *s, Object *needle, Object *with) {
    if (!needle->len) return s;
    uint32_t at = find(s, needle, 0);
    if (at == s->len) return s;
    // Write chunks directly, without a temporary list of matched fields.
    Object *out = string("", 0);
    uint32_t from = 0;
    while (at < s->len) {
        out = append(out, bytes(s)+from, at-from);
        out = append(out, bytes(with), with->len);
        from = at + needle->len;
        at = find(s, needle, from);
    }
    out = append(out, bytes(s)+from, s->len-from);
    release(word(s));
    return out;
}

static Object *path_part(enum Standard id, Object *s) {
    char *p = bytes(s);
    uint32_t end = s->len;
    while (end > 1 && p[end-1] == '/') end--;
    uint32_t start = end;
    while (start && p[start-1] != '/') start--;
    if (id == STD_PATH_PARENT) {
        if (!start) return string(".", 1);
        while (start > 1 && p[start-1] == '/') start--;
        return string(p, start);
    }
    if (id == STD_PATH_EXTENSION) {
        for (uint32_t i = end; i > start+1; i--)
            if (p[i-1] == '.') return string(p+i, end-i);
        return string("", 0);
    }
    if (end == 1 && p[0] == '/') return string("/", 1);
    return string(p+start, end-start);
}

static Value standard_op(int64_t op, Value *args) {
    enum Standard id = (enum Standard)(op / STD_SCALE);
    int kind = (int)(op % STD_SCALE);
    if (id <= STD_MATH_POW) return math_op(id, kind, args);
    if (id <= STD_LISTS_CONCAT) return list_op(id, kind, args);

    Value x = args[0], result;
    Object *s = obj(x);
    switch (id) {
    case STD_UTF8_VALID: case STD_UTF8_CHARS: case STD_UTF8_LEN:
        result = unicode_op(id, s);
        break;
    case STD_STRINGS_UPPER: case STD_STRINGS_LOWER: {
        s = writable(s, s->len);
        char base = id == STD_STRINGS_UPPER ? 'a' : 'A';
        for (uint32_t i = 0; i < s->len; i++) {
            char c = bytes(s)[i];
            if (c >= base && c < base+26) bytes(s)[i] ^= 32;
        }
        return word(s);
    }
    case STD_STRINGS_WORDS: case STD_STRINGS_LINES:
        result = word(parts(s, id == STD_STRINGS_LINES));
        break;
    case STD_STRINGS_ENDS_WITH: case STD_STRINGS_STARTS_WITH: case STD_STRINGS_FIND: {
        Object *sub = obj(args[1]);
        if (id == STD_STRINGS_FIND) {
            uint32_t index = find(s, sub, 0);
            result = !sub->len || index < s->len ? some(index, false) : 0;
        } else {
            uint32_t pos = id == STD_STRINGS_ENDS_WITH ? s->len-sub->len : 0;
            result = sub->len <= s->len && !memcmp(bytes(s)+pos, bytes(sub), sub->len);
        }
        release(args[1]);
        break;
    }
    case STD_STRINGS_REPLACE:
        s = replace_all(s, obj(args[1]), obj(args[2]));
        release(args[1]);
        release(args[2]);
        return word(s);
    case STD_PATH_NAME: case STD_PATH_PARENT: case STD_PATH_EXTENSION:
        result = word(path_part(id, s));
        break;
    case STD_PATH_JOIN: {
        Object *name = obj(args[1]);
        if (!s->len || bytes(name)[0] == '/') { release(x); return args[1]; }
        if (!name->len) { release(args[1]); return x; }
        uint32_t n = s->len;
        while (n && bytes(s)[n-1] == '/') n--;
        Object *out = string(bytes(s), n);
        out = append(out, "/", 1);
        out = append(out, bytes(name), name->len);
        result = word(out);
        release(args[1]);
        break;
    }
    default: cx_fail(FAULT_INVALID, source_line);
    }
    release(x);
    return result;
}
