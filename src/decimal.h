#ifndef COX_DECIMAL_H
#define COX_DECIMAL_H

/* Binary64 conversion shared by the scanner, VM and both freestanding
 * runtimes. All rounding decisions use integer arithmetic, independent of
 * the locale and host library. No tables, heap or extended precision. */
#include "runtime.h"

/* A midpoint between adjacent binary64 values has at most 768 significant
 * decimal digits. The worst case is (2^54 - 1) * 5^1075 after removing
 * the decimal point. Beyond that position only a sticky bit matters.
 * Parsing uses a ratio of integers of at most 2552 bits each before
 * normalization. The extra limbs cover shifts and the division remainder. */
typedef struct {
    uint32_t limb[82];  /* least significant first */
    int used;
} CxDecimalInt;

static inline void dec_init(CxDecimalInt *a, uint64_t x) {
    a->limb[0] = (uint32_t)x;
    a->limb[1] = (uint32_t)(x >> 32);
    a->used = a->limb[1] ? 2 : (x != 0);
}

static inline int dec_bits(const CxDecimalInt *a) {
    uint32_t hi = a->limb[a->used - 1];
    int n = (a->used - 1) * 32;
    for (; hi; hi >>= 1) n++;
    return n;
}

/* a = a * m + carry */
static inline void dec_mul(CxDecimalInt *a, uint32_t m, uint64_t carry) {
    for (int i = 0; i < a->used; i++) {
        carry += (uint64_t)a->limb[i] * m;
        a->limb[i] = (uint32_t)carry;
        carry >>= 32;
    }
    if (carry) a->limb[a->used++] = (uint32_t)carry;
}

/* The largest powers of 2 and 5 that fit in a 32-bit multiplier. */
static inline void dec_scale(CxDecimalInt *a, int twos, int fives) {
    for (; twos >= 31; twos -= 31) dec_mul(a, 1u << 31, 0);
    if (twos > 0) dec_mul(a, 1u << twos, 0);
    for (; fives >= 13; fives -= 13) dec_mul(a, 1220703125, 0);
    if (fives > 0) {
        uint32_t m = 1;
        while (fives--) m *= 5;
        dec_mul(a, m, 0);
    }
}

static inline int dec_cmp(const CxDecimalInt *a, const CxDecimalInt *b) {
    if (a->used != b->used) return a->used - b->used;
    for (int i = a->used - 1; i >= 0; i--)
        if (a->limb[i] != b->limb[i]) return a->limb[i] < b->limb[i] ? -1 : 1;
    return 0;
}

/* a -= b, with a >= b. */
static inline void dec_sub(CxDecimalInt *a, const CxDecimalInt *b) {
    uint64_t borrow = 0;
    for (int i = 0; i < a->used; i++) {
        uint64_t v = (uint64_t)a->limb[i] - borrow;
        if (i < b->used) v -= b->limb[i];
        a->limb[i] = (uint32_t)v;
        borrow = v >> 63;
    }
    while (a->used && !a->limb[a->used - 1]) a->used--;
}

/* Round the positive ratio p/q * 2^exponent once, then apply sign.
 * Both scratch integers are consumed. The optional sticky bit represents
 * discarded low digits during parsing. Statistics use the same conversion. */
static inline int dec_ratio(CxDecimalInt *p, CxDecimalInt *q, int exponent,
                            uint64_t sign, int tail, double *out) {
    if (!p->used) { *out = cx_real(sign); return 1; }
    int shift = dec_bits(p) - dec_bits(q);
    dec_scale(p, -shift, 0);
    dec_scale(q, shift, 0);
    int e = exponent + shift;
    if (dec_cmp(p, q) < 0) {
        dec_mul(p, 2, 0);
        e--;
    }
    if (e > 1023) return 0;
    if (e < -1075) { *out = cx_real(sign); return 1; }

    /* 1 <= p/q < 2. Subnormals retain fewer than 53 significant bits. */
    uint64_t m = 0;
    for (int j = e < -1022 ? e + 1075 : 53; j > 0; j--) {
        m <<= 1;
        if (dec_cmp(p, q) >= 0) {
            dec_sub(p, q);
            m++;
        }
        dec_mul(p, 2, 0);
    }
    int half = dec_cmp(p, q);
    if (half > 0 || (half == 0 && (tail || (m & 1)))) m++;
    /* The implicit leading bit is included in m. Addition propagates a
     * carry into the exponent, even at the subnormal/normal boundary. */
    if (e >= -1022) m += (uint64_t)(e + 1022) << 52;
    if (!cx_finite(m)) return 0;
    *out = cx_real(sign | m);
    return 1;
}

static inline int dec_digit(char c) { return c >= '0' && c <= '9'; }

/* [+-]?digits(.digits)?([eE][+-]?digits)?; no implicit trimming.
 * Invalid input and overflow fail. Underflow may round to signed zero. */
static inline int cx_parse_decimal(const char *s, size_t n, double *out) {
    if (!n || n > INT32_MAX) return 0;
    size_t i = s[0] == '-' || s[0] == '+';
    uint64_t sign = (uint64_t)(s[0] == '-') << 63;
    CxDecimalInt p, q;
    dec_init(&p, 0);
    int kept = 0, tail = 0;
    int64_t scale = 0;
    for (int fraction = 0; fraction <= 1; fraction++) {
        if (i == n || !dec_digit(s[i])) return 0;
        do {
            int digit = s[i++] - '0';
            scale -= fraction;
            if (kept == 768) {
                scale++;
                tail |= digit;
            } else if (kept || digit) {
                dec_mul(&p, 10, digit);
                kept++;
            }
        } while (i < n && dec_digit(s[i]));
        if (fraction || i == n || s[i] != '.') break;
        i++;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        int neg = i < n && s[i] == '-';
        if (neg || (i < n && s[i] == '+')) i++;
        if (i == n) return 0;
        int64_t exp = 0;
        for (; i < n && dec_digit(s[i]); i++)
            if (exp <= (int64_t)n + 400) exp = exp * 10 + s[i] - '0';
        scale += neg ? -exp : exp;
    }
    if (i != n) return 0;
    if (!kept || scale + kept < -323) { *out = cx_real(sign); return 1; }
    if (scale + kept > 309) return 0;

    /* Common measurements need only one rounded operation. Up to 15
     * digits and powers of ten through 10^22 are exact in binary64. */
    if (kept <= 15 && scale >= -22 && scale <= 22) {
        uint64_t coeff = p.limb[0];
        if (p.used == 2) coeff |= (uint64_t)p.limb[1] << 32;
        double factor = 1;
        for (int64_t k = scale < 0 ? -scale : scale; k > 0; k--) factor *= 10;
        double x = scale < 0 ? (double)coeff / factor : (double)coeff * factor;
        *out = sign ? -x : x;
        return 1;
    }

    /* Remove powers of two from the ratio before long division. */
    int ten = (int)scale;
    dec_init(&q, 1);
    dec_scale(&p, 0, ten);
    dec_scale(&q, 0, -ten);
    return dec_ratio(&p, &q, ten, sign, tail, out);
}

/* Shortest round-tripping decimal, nearest candidate with ties to even.
 * The output buffer must have room for 64 bytes, including the terminator.
 * Nonfinite arguments fail and yield the empty string. */
static inline int cx_format_decimal(double value, char *out) {
    uint64_t bits = cx_bits(value);
    int biased = (int)((bits >> 52) & 2047);
    if (!cx_finite(bits)) { *out = 0; return 0; }
    char *w = out;
    if (bits >> 63) *w++ = '-';
    uint64_t m = bits & ((UINT64_C(1) << 52) - 1);
    if (biased) m |= UINT64_C(1) << 52;
    if (!m) {
        *w++ = '0'; *w++ = '.'; *w++ = '0'; *w = 0;
        return (int)(w - out);
    }

    /* v = m * 2^e. Scale v and both rounding margins by four so that a
     * power of two can use the smaller half-interval below it. */
    int e = (biased ? biased : 1) - 1075;
    int narrow = biased > 1 && m == (UINT64_C(1) << 52);
    int even = !(m & 1);
    CxDecimalInt p, q, gap, other;
    dec_init(&p, m * 4);
    dec_init(&q, 1);
    dec_init(&gap, narrow ? 1 : 2);

    /* An underestimate of floor(log10(v)), using log10(2) > 0.30102. */
    int top = e + dec_bits(&p) - 3;
    int k = (top + 1074) * 30102 / 100000 - 324;
    dec_scale(&p, e - 2 - k, -k);
    dec_scale(&gap, e - 2 - k, -k);
    dec_scale(&q, k - e + 2, k);
    for (;;) {
        other = q;
        dec_mul(&other, 10, 0);
        if (dec_cmp(&p, &other) < 0) break;
        q = other;
        k++;
    }

    /* Generate decimal places until one endpoint of this decimal interval
     * lies inside the binary rounding interval. At most 17 digits suffice. */
    char digits[17];
    int count = 0;
    for (;;) {
        int d = 0;
        while (dec_cmp(&p, &q) >= 0) {
            dec_sub(&p, &q);
            d++;
        }
        digits[count++] = (char)('0' + d);
        int low = dec_cmp(&p, &gap) < even;
        other = q;
        dec_sub(&other, &p);
        if (narrow) dec_mul(&gap, 2, 0);
        int high = dec_cmp(&other, &gap) < even;
        if (low || high) {
            int nearer = dec_cmp(&p, &other);
            if (high && (!low || nearer > 0 || (nearer == 0 && (d & 1)))) {
                while (count && digits[count-1] == '9') count--;
                if (count) digits[count-1]++;
                else { digits[count++] = '1'; k++; }
            }
            break;
        }
        dec_mul(&p, 10, 0);
        dec_mul(&gap, narrow ? 5 : 10, 0);
    }

    int scientific = k < -4 || k >= 16;
    int point = scientific ? 1 : k + 1;
    if (point <= 0) *w++ = '0';
    for (int j = 0; j < point; j++) *w++ = j < count ? digits[j] : '0';
    if (point < count || !scientific) {
        *w++ = '.';
        for (int j = point; j < count; j++) *w++ = j < 0 ? '0' : digits[j];
        if (point >= count) *w++ = '0';
    }
    if (scientific) {
        *w++ = 'e';
        *w++ = k < 0 ? '-' : '+';
        if (k < 0) k = -k;
        if (k >= 100) *w++ = (char)('0' + k / 100);
        if (k >= 10) *w++ = (char)('0' + k / 10 % 10);
        *w++ = (char)('0' + k % 10);
    }
    *w = 0;
    return (int)(w - out);
}

#endif
