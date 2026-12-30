// Compiler-side names and type rules. A library call lowers to a single
// operation. Runtime code never parses a name or allocates type objects.
#include "standard.h"
static const struct StandardSpec {
    const char *group, *name;
    int arity;
    const char *signature, *example;
} library[] = {
#define COX_STD(id, ns, name, count, sig, example) {#ns, #name, count, sig, example},
#include "standard.def"
#undef COX_STD
};
_Static_assert(sizeof library / sizeof *library == STD_COUNT, "incomplete standard library");

int show_standard(const char *filter) {
    int count = 0;
    for (int k = 0; k < STD_COUNT; k++) {
        const struct StandardSpec *s = &library[k];
        char full[64];
        snprintf(full, sizeof full, "%s.%s", s->group, s->name);
        if (filter && strcmp(filter, s->group) && strcmp(filter, full)) continue;
        printf("%s%s\n", full, s->signature);
        if (filter) printf("    cox eval '%s'\n", s->example);
        count++;
    }
    if (!filter || !strcmp(filter, "maps")) {
        puts("maps  (str keys, V is the value type)\n"
             "    len(m) -> int      has(m, key) -> bool    get(m, key) -> V?\n"
             "    keys(m) -> [str]   values(m) -> [V]       remove(m, key) -> map[V]");
        if (filter) puts("    cox eval 'get({\"plays\": 3}, \"plays\") or 0'");
        count++;
    }
    if (!filter || !strcmp(filter, "io")) {
        puts("io\n    args() -> [str]    read(path) -> str?     line() -> str?\n"
             "    print(...)         println(...)           flush()");
        if (filter) puts("    cox eval 'println(\"hello\")'");
        count++;
    }
    if (!filter || !strcmp(filter, "convert")) {
        puts("convert\n    int(x) -> int      float(n) -> float      text(x) -> str\n"
             "    parse_int(s) -> int?      parse_float(s) -> float?");
        if (filter) puts("    cox eval 'parse_float(\"1.25\") or 0.0'");
        count++;
    }
    if (!filter || !strcmp(filter, "csv")) {
        puts("use \"std/csv\"\ncsv_parse(input: str) -> [[str]]?\n"
             "csv_next(input: str, offset: int) -> CsvRow?\ncsv_encode(rows: [[str]]) -> str");
        count += 3;
    }
    if (!count) {
        fprintf(stderr, "cox: no library entry '%s'. Try 'cox std'.\n", filter);
        return 1;
    }
    if (!filter) puts("N is int or float. T is a list element. Use 'cox std math' for examples.");
    return 0;
}

// A missing or wrong qualifier is more likely than a typo when the function
// name is exact. Only suggest a qualifier if there's one possible match.
static const char *unique_library_group(Token *name) {
    if (listed(name, builtins)) return NULL;
    const char *group = NULL;
    for (int k = 0; k < STD_COUNT; k++) {
        if (!matches(name, library[k].name)) continue;
        if (group) return NULL;
        group = library[k].group;
    }
    return group;
}

static int library_id(Token *group, Token *name) {
    Hint h = {name, 2, 0, {0}};
    int known = 0;
    for (int k = 0; k < STD_COUNT; k++) {
        if (!matches(group, library[k].group)) continue;
        if (matches(name, library[k].name)) return k;
        known = 1;
        if (name->len <= 48) consider(&h, library[k].name, (int)strlen(library[k].name));
    }
    const char *other = unique_library_group(name);
    if (other && !known)
        error_at(group, "unknown library '%s'. Did you mean '%s.%s'?",
                 spelling(group), other, spelling(name));
    if (other)
        error_at(group, "unknown function '%s.%s'. Did you mean '%s.%s'?",
                 spelling(group), spelling(name), other, spelling(name));
    if (!known) error_at(group, "unknown library '%s'. Try 'cox std'", spelling(group));
    if (*h.word && !h.tied)
        error_at(name, "unknown function '%s.%s'. Did you mean '%s.%s'?",
                 spelling(group), spelling(name), spelling(group), h.word);
    error_at(name, "unknown function '%s.%s'. Try 'cox std %s'",
             spelling(group), spelling(name), spelling(group));
}

static Type *library_call(Token *name, enum Standard id, Type **a, int n) {
    const struct StandardSpec *s = &library[id];
    if (n != s->arity)
        error_at(name, "%s.%s expects %d argument%s, got %d", s->group, s->name,
                 s->arity, s->arity == 1 ? "" : "s", n);
    Type *type = a[0], *elem = type->element, *out = TSTR;
    int flavor = STD_NUMBER;
    switch (id) {
    case STD_MATH_ABS: case STD_MATH_MIN: case STD_MATH_MAX: case STD_MATH_CLAMP:
        if (type != TINT && type != TFLOAT) error_at(name, "expected int or float, found %s", type->name);
        for (int i = 1; i < n; i++) require_type(name, a[i], type);
        flavor = type == TFLOAT ? STD_REAL : STD_NUMBER;
        out = type;
        break;
    case STD_MATH_FLOOR: case STD_MATH_CEIL: case STD_MATH_ROUND:
    case STD_MATH_SQRT: case STD_MATH_POW:
        require_type(name, type, TFLOAT);
        if (id == STD_MATH_POW) require_type(name, a[1], TINT);
        out = TFLOAT;
        break;
    case STD_STATS_SUM: case STD_STATS_MEAN: case STD_STATS_MEDIAN:
        if (type->kind != ARRAY || (elem != TINT && elem != TFLOAT))
            error_at(name, "expected [int] or [float], found %s", type->name);
        flavor = elem == TFLOAT ? STD_REAL : STD_NUMBER;
        out = id == STD_STATS_SUM ? elem : compound(OPTIONAL, TFLOAT);
        break;
    case STD_LISTS_FIRST: case STD_LISTS_LAST: case STD_LISTS_REVERSE:
    case STD_LISTS_SORTED: case STD_LISTS_SLICE: case STD_LISTS_CONCAT:
        if (type->kind != ARRAY) error_at(name, "expected a list, found %s", type->name);
        if (id == STD_LISTS_SORTED) {
            if (elem != TINT && elem != TFLOAT && elem != TSTR)
                error_at(name, "sorted expects a list of int, float or str");
            flavor = elem == TFLOAT ? STD_REAL : elem == TSTR ? STD_STRING : STD_NUMBER;
        }
        if (id == STD_LISTS_SLICE) {
            require_type(name, a[1], TINT);
            require_type(name, a[2], TINT);
        }
        if (id == STD_LISTS_CONCAT) require_type(name, a[1], type);
        out = id == STD_LISTS_FIRST || id == STD_LISTS_LAST ? compound(OPTIONAL, elem) : type;
        break;
    default:
        for (int i = 0; i < n; i++) require_type(name, a[i], TSTR);
        switch (id) {
        case STD_STRINGS_STARTS_WITH: case STD_STRINGS_ENDS_WITH: case STD_UTF8_VALID:
            out = TBOOL; break;
        case STD_STRINGS_FIND: case STD_UTF8_LEN: out = compound(OPTIONAL, TINT); break;
        case STD_STRINGS_WORDS: case STD_STRINGS_LINES: out = compound(ARRAY, TSTR); break;
        case STD_UTF8_CHARS: out = compound(OPTIONAL, compound(ARRAY, TSTR)); break;
        default: break;
        }
    }
    return rt(name, CX_LIBRARY, id * STD_SCALE + flavor, n, out);
}
