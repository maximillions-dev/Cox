// Cox front end. Resolve declarations first, then lower expressions and
// statements directly to typed stack instructions. No generated C is involved.
#include "front.h"
#include <stdlib.h>

typedef struct Type Type;
typedef struct Field Field;
typedef struct Symbol Symbol;
typedef struct Decl Decl;
typedef struct Local Local;
typedef struct Loop Loop;
typedef struct Stack Stack;

enum Kind { UNIT, INT, BOOL, FLOAT, STR, ARRAY, MAP, OPTIONAL, RECORD, ENUM };
struct Field {
    Token *name;
    Type *type;
};
struct Type {
    enum Kind kind;
    const char *name;
    Type *element, *next;
    Field *fields;
    int count, height;
};
struct Decl {
    Token *name, *body;
    const char *label;
    Type *result;
    int id, arity, test, exported;
    Field *args;
};
struct Symbol {
    Token *name;
    Type *record;
    Decl *fn;
    Type *constant;
    int64_t value;
    int defined;
    Symbol *next;
};
struct Local {
    Token *name; // NULL for an internal temporary
    Type *type;
    int slot, mut;
    Local *prev;
};
struct Loop {
    Local *base;
    int breaks, continues;
    Loop *prev;
    Stack *saved;
};
struct Stack {
    Type *type;
    Stack *prev;
};

static Type unit_type = {.kind=UNIT, .name="unit"};
static Type float_type = {.kind=FLOAT, .name="float"};
static Type int_type = {.kind=INT, .name="int"};
static Type bool_type = {.kind=BOOL, .name="bool"};
static Type str_type = {.kind=STR, .name="str"};
#define TUNIT (&unit_type)
#define TFLOAT (&float_type)
#define TINT (&int_type)
#define TBOOL (&bool_type)
#define TSTR (&str_type)
#define SYMBOL_BUCKETS 1024
#define MAX_ARGS 255
#define MAX_NEST 192

static struct {
    Token *at;
    int nesting, litcap;
    Type *types;
    Symbol *symbols[SYMBOL_BUCKETS];
    Decl **decls;
    int count, capacity, tests;
    Program p;
    // State local to the current function
    Decl *decl;
    Function *fn;
    int codecap;
    Local *locals, *scope;
    Loop *loop;
    Stack *stack;
} c;

static Token *peek(void) { return c.at; }
static int at(const char *s) { return matches(c.at, s); }
static Token *take(void) {
    if (c.at->kind == T_EOF) error_at(c.at, "unexpected end of file");
    return c.at++;
}
static int eat(const char *s) {
    if (!at(s)) return 0;
    take();
    return 1;
}
static void need(const char *s) {
    if (!eat(s)) error_at(peek(), "expected '%s'", s);
}
static void enter(void) {
    if (++c.nesting > MAX_NEST) error_at(peek(), "nesting limit exceeded");
}
static void leave(void) { c.nesting--; }
static int newline(void) { return c.at->line > c.at[-1].line; }
static void end_stmt(void) {
    if (eat(";") || at("}") || peek()->kind == T_EOF || newline()) return;
    error_at(peek(), "expected a newline or ';' between statements");
}
static int same(Token *a, Token *b) {
    return a && b && a->len == b->len && !memcmp(a->at, b->at, a->len);
}
static const char *const keywords[] = {
    "fn","struct","enum","match","test","use","const","let","var","if","else","for","in","while",
    "continue","break","return","true","false","none","or","int","float","map","bool","str","unit",NULL
};
static const char *const builtins[] = {
    "print","println","assert","len","slice","text","repeat","push","get","some",
    "float","int","parse_float","has","remove","keys","values",
    "parse_int","read","line","args","split","trim","contains","join","chr","range","flush",NULL
};
static int listed(Token *t, const char *const *names) {
    for (; *names; names++) if (matches(t, *names)) return 1;
    return 0;
}
// Only suggest a unique, close spelling from the relevant namespace. Bound
// the work per candidate and avoid guessing about single-letter variables.
typedef struct {
    Token *key;
    int distance, tied;
    char word[49];
} Hint;

static void consider(Hint *h, const char *word, int len) {
    Token *key = h->key;
    if (len > 48 || abs(key->len - len) > h->distance) return;
    int row[49];
    for (int j = 0; j <= len; j++) row[j] = j;
    for (int i = 1; i <= key->len; i++) {
        int left = i;
        for (int j = 1; j <= len; j++) {
            int cost = row[j-1] + (key->at[i-1] != word[j-1]);
            int skip = (left < row[j] ? left : row[j]) + 1;
            row[j-1] = left;
            left = cost < skip ? cost : skip;
        }
        row[len] = left;
    }
    if (row[len] > h->distance) return;
    if (row[len] == h->distance && *h->word) {
        if (strncmp(h->word, word, len) || h->word[len]) h->tied = 1;
    } else {
        memcpy(h->word, word, len);
        h->word[len] = 0;
        h->tied = 0;
        h->distance = row[len];
    }
}

static _Noreturn void unknown(Token *t, const char *kind, int call) {
    Hint h = {t, t->len < 5 ? 1 : 2, 0, {0}};
    if (t->len >= 3 && t->len <= 48) {
        if (call) {
            for (const char *const *p = builtins; *p; ++p) consider(&h, *p, (int)strlen(*p));
        } else {
            for (Local *v = c.locals; v; v = v->prev)
                if (v->name) consider(&h, v->name->at, v->name->len);
        }
        for (int i = 0; i < SYMBOL_BUCKETS; i++) {
            for (Symbol *s = c.symbols[i]; s; s = s->next) {
                if (call ? (s->fn || (s->record && s->record->kind == RECORD)) : s->constant != NULL)
                    consider(&h, s->name->at, s->name->len);
            }
        }
    }
    if (*h.word && !h.tied)
        error_at(t, "unknown %s '%s'. Did you mean '%s'?", kind, spelling(t), h.word);
    error_at(t, "unknown %s '%s'", kind, spelling(t));
}


static Token *ident(void) {
    if (peek()->kind != T_IDENT || listed(peek(), keywords))
        error_at(peek(), "expected an identifier");
    return take();
}
static int is_ref(Type *t) { return t->kind >= STR; }
static Type *require_type(Token *where, Type *actual, Type *expected) {
    if (expected == TFLOAT && actual == TINT)
        error_at(where, "expected float, found int. Use float(n) or a decimal literal like 1.0");
    if (expected == TINT && actual == TFLOAT)
        error_at(where, "expected int, found float. Use int(x) to truncate toward zero");
    if (expected && actual != expected)
        error_at(where, "expected %s, found %s", expected->name, actual->name);
    return actual;
}
static Type *value_type(Token *where, Type *t) {
    if (t == TUNIT) error_at(where, "this expression produces no value");
    return t;
}
static Type *compound(enum Kind kind, Type *elem) {
    for (Type *t = c.types; t; t = t->next)
        if (t->kind == kind && t->element == elem) return t;
    Type *t = NEW(Type);
    t->height = elem->height + 1;
    if (t->height > MAX_NEST) error_at(peek(), "type nesting limit exceeded");
    t->element = elem;
    t->kind = kind;
    char *name = alloc_bytes(strlen(elem->name) + 6);
    sprintf(name, kind == ARRAY ? "[%s]" : kind == MAP ? "map[%s]" : "%s?", elem->name);
    t->name = name;
    t->next = c.types;
    c.types = t;
    return t;
}
static Symbol *lookup(Token *key, int create) {
    uint32_t hash = 0;
    for (int i = 0; i < key->len; i++) hash = hash * 31 + (unsigned char)key->at[i];
    Symbol **head = &c.symbols[hash % SYMBOL_BUCKETS];
    for (Symbol *s = *head; s; s = s->next)
        if (same(key, s->name)) return s;
    if (!create) return NULL;
    Symbol *s = NEW(Symbol);
    s->name = key;
    s->next = *head;
    *head = s;
    return s;
}
static Type *record_type(Token *name) {
    Symbol *s = lookup(name, 1);
    if (s->fn || s->constant || listed(name, builtins))
        error_at(name, "'%s' is not a type", spelling(name));
    if (!s->record) {
        s->record = NEW(Type);
        s->record->kind = RECORD;
        s->record->name = spelling(name);
    }
    return s->record;
}
static Type *parse_type(void) {
    enter();
    Type *t;
    if (eat("int")) t = TINT;
    else if (eat("float")) t = TFLOAT;
    else if (eat("map")) { need("["); t = compound(MAP, parse_type()); need("]"); }
    else if (eat("bool")) t = TBOOL;
    else if (eat("str")) t = TSTR;
    else if (eat("[")) { t = compound(ARRAY, parse_type()); need("]"); }
    else t = record_type(ident());
    while (eat("?")) t = compound(OPTIONAL, t);
    leave();
    return t;
}
static int literal(const uint64_t *lit) {
    GROW(c.p.literals, c.p.nliterals, c.litcap);
    c.p.literals[c.p.nliterals] = lit;
    return c.p.nliterals++;
}
static int string_lit(const char *s) {
    size_t n = strlen(s);
    uint64_t *lit = alloc_bytes(sizeof(uint64_t) + n + 1);
    *lit = n;
    memcpy(lit + 1, s, n);
    return literal(lit);
}
static const char *plain_string(Token *t) {
    if (t->kind != T_STRING) error_at(t, "expected a string literal");
    uint64_t *lit = decode(t);
    const char *s = (char *)(lit + 1);
    if (memchr(s, 0, *lit)) error_at(t, "NUL byte in name");
    return s;
}
static Field *fields(int *count, const char *end, int max) {
    Field *items = NULL;
    int cap = 0;
    while (!eat(end)) {
        Token *name = ident();
        if (*count >= max) error_at(name, "at most %d entries allowed", max);
        for (int j = 0; j < *count; j++)
            if (same(name, items[j].name)) error_at(name, "duplicate name '%s'", spelling(name));
        need(":");
        Type *type = parse_type();
        GROW(items, *count, cap);
        items[(*count)++] = (Field){name, type};
        if (!eat(",")) { need(end); break; }
    }
    return items;
}
static void variants(Type *t) {
    t->kind = ENUM;
    int cap = 0;
    need("{");
    if (at("}")) error_at(peek(), "an enum requires at least one variant");
    while (!eat("}")) {
        Token *name = ident();
        if (matches(name, "_")) error_at(name, "'_' is a wildcard");
        if (t->count == CX_MAX_FIELDS) error_at(name, "too many variants");
        for (int i = 0; i < t->count; ++i)
            if (same(name, t->fields[i].name)) error_at(name, "duplicate enum variant");
        Type *payload = TUNIT;
        if (eat("(")) { payload = parse_type(); need(")"); }
        GROW(t->fields, t->count, cap);
        t->fields[t->count++] = (Field){name, payload};
        if (!eat(",")) { need("}"); break; }
    }
}

static void constant_decl(Symbol *s) {
    need("=");
    Token *t = peek();
    if (t->kind == T_STRING) {
        s->constant = TSTR;
        s->value = literal(decode(take()));
    } else if (at("true") || at("false")) {
        s->constant = TBOOL;
        s->value = matches(take(), "true");
    } else {
        int neg = eat("-");
        if (peek()->kind == T_FLOAT) {
            s->constant = TFLOAT;
            s->value = float_literal(take(), neg);
        } else {
            if (peek()->kind != T_NUM) error_at(peek(), "expected a literal constant");
            s->constant = TINT;
            s->value = number(take(), neg);
        }
    }
    end_stmt();
}
static Decl *add_decl(Token *name, const char *label) {
    Decl *d = NEW(Decl);
    d->name = name;
    d->label = label;
    d->result = TUNIT;
    d->id = c.count;
    GROW(c.decls, c.count, c.capacity);
    c.decls[c.count++] = d;
    return d;
}
static void declarations(Source *src) {
    if (!src) return;
    Token *saved = c.at;
    c.at = src->tokens;
    enter();
    while (peek()->kind != T_EOF) {
        if (eat("use")) {
            Token *path = take();
            const char *name = plain_string(path);
            end_stmt();
            declarations(load_source(name, path));
            continue;
        }
        Decl *d;
        if (eat("test")) {
            Token *t = take();
            d = add_decl(t, plain_string(t));
            d->test = 1;
            c.tests++;
        } else {
            int exporting = eat("export");
            Token *kw = take();
            if (exporting && !matches(kw, "fn")) error_at(kw, "expected fn after export");
            if (!matches(kw, "const") && !matches(kw, "struct") && !matches(kw, "enum") && !matches(kw, "fn"))
                error_at(kw, "expected fn, struct, enum, const, test or use");
            Token *name = ident();
            Symbol *s = lookup(name, 1);
            if (s->defined || listed(name, builtins))
                error_at(name, "'%s' is already defined", spelling(name));
            if (s->record && !matches(kw, "struct") && !matches(kw, "enum"))
                error_at(s->name, "'%s' is not a type", spelling(name));
            s->defined = 1;
            if (matches(kw, "const")) { constant_decl(s); continue; }
            if (matches(kw, "enum")) { variants(record_type(name)); continue; }
            if (matches(kw, "struct")) {
                Type *t = record_type(name);
                need("{");
                t->fields = fields(&t->count, "}", CX_MAX_FIELDS);
                continue;
            }
            s->fn = d = add_decl(name, spelling(name));
            d->exported = exporting;
            need("(");
            d->args = fields(&d->arity, ")", MAX_ARGS);
            if (eat("->")) d->result = parse_type();
        }
        d->body = peek();
        need("{");
        int depth = 1;
        while (depth) {
            if (peek()->kind == T_EOF) error_at(d->body, "missing closing '}'");
            if (eat("{")) depth++;
            else if (eat("}")) depth--;
            else take();
        }
    }
    leave();
    c.at = saved;
}

// The persistent stack models ownership while lowering control flow. A fork
// can share its prefix, clean up temporaries on one exit and resume the other.
static int pc(void) { return c.fn->count; }
static int emit(Token *t, Opcode op, int a, int b, int64_t imm, int n, Type *result) {
    GROW(c.fn->code, c.fn->count, c.codecap);
    int id = c.fn->count++;
    c.fn->code[id] = (Insn){op, a, b, t->line, imm, -1};
    while (n--) {
        if (!c.stack) error_at(t, "internal stack underflow");
        c.stack = c.stack->prev;
    }
    if (result) {
        Stack *s = NEW(Stack);
        *s = (Stack){result, c.stack};
        c.stack = s;
    }
    return id;
}
static Type *rt(Token *t, int op, int64_t imm, int n, Type *result) {
    if (op == CX_INDEX) imm = is_ref(result);
    emit(t, OP_RT, op, n, imm, n, result);
    return result;
}
static Type *imm(Token *t, Type *type, int64_t v) {
    emit(t, OP_CONST, 0, 0, v, 0, type);
    return type;
}
static int jump(Token *t, Opcode op, int dest) {
    return emit(t, op, dest, 0, 0, op != OP_JMP, NULL);
}
static void patch(int j) { c.fn->code[j].a = pc(); }
static void patch_chain(int head) {
    while (head >= 0) {
        int next = c.fn->code[head].a;
        patch(head);
        head = next;
    }
}
static void discard(Token *t) {
    if (is_ref(c.stack->type)) rt(t, CX_RELEASE, 0, 1, TUNIT);
    emit(t, OP_DROP, 0, 0, 0, 1, NULL);
}
static void clear_stack(Token *t) {
    while (c.stack) discard(t);
}
static Local *local(Token *t) {
    for (Local *v = c.locals; v; v = v->prev) if (same(t, v->name)) return v;
    return NULL;
}
static Local *bind(Token *t, Type *type, int mut) {
    for (Local *v = c.locals; v != c.scope; v = v->prev)
        if (same(t, v->name)) error_at(t, "duplicate local '%s'", spelling(t));
    Local *v = NEW(Local);
    *v = (Local){t, type, c.fn->nlocals++, mut, c.locals};
    c.locals = v;
    return v;
}
static Type *load(Token *t, Local *v) {
    emit(t, OP_LOAD, v->slot, 0, 0, 0, v->type);
    if (is_ref(v->type)) rt(t, CX_RETAIN, 0, 1, v->type);
    return v->type;
}
static void store(Token *t, Local *v) {
    emit(t, OP_STORE, v->slot, 0, 0, 1, NULL);
}
static void release(Token *t, Local *v) {
    if (is_ref(v->type)) {
        emit(t, OP_LOAD, v->slot, 0, 0, 0, v->type);
        discard(t);
    }
}
static void cleanup(Token *t, Local *base) {
    for (Local *v = c.locals; v != base; v = v->prev) release(t, v);
}
static void finish_return(Token *t) {
    cleanup(t, NULL);
    emit(t, OP_RET, 0, 0, 0, 1, NULL);
}
static int field_index(Type *type, Token *key) {
    if (type->kind != RECORD) error_at(key, "%s has no fields", type->name);
    for (int k = 0; k < type->count; k++)
        if (same(key, type->fields[k].name)) return k;
    error_at(key, "no field '%s' in %s", spelling(key), type->name);
}

static Type *expr(Type *hint, int min);
static Type *checked(Type *expected) {
    Token *start = peek();
    return require_type(start, expr(expected, 1), expected);
}
static void do_return(Token *t) {
    // Evaluate the value before discarding outer temporaries. A fallback in
    // the value can still break or continue a surrounding comprehension.
    Type *result = c.decl->result;
    if (result == TUNIT) {
        if (peek()->kind != T_EOF && !newline() && !at(";") && !at("}") && !at(")") && !at("]") &&
            !at(",") && !at(":") && !at("{") && !at("..") && !at("=>") && !at("if"))
            error_at(peek(), "a unit function returns no value");
        clear_stack(t);
        imm(t, TUNIT, 0);
    } else {
        if (at(";") || at("}")) error_at(t, "return requires a %s", result->name);
        checked(result);
        if (c.stack->prev) {
            int slot = c.fn->nlocals++;
            emit(t, OP_STORE, slot, 0, 0, 1, NULL);
            clear_stack(t);
            emit(t, OP_LOAD, slot, 0, 0, 0, result);
        }
    }
    finish_return(t);
}
static void loop_exit(Token *t) {
    if (!c.loop) error_at(t, "'%s' outside a loop", spelling(t));
    while (c.stack != c.loop->saved) {
        if (!c.stack) error_at(t, "internal loop stack mismatch");
        discard(t);
    }
    cleanup(t, c.loop->base);
    int *head = matches(t, "break") ? &c.loop->breaks : &c.loop->continues;
    *head = jump(t, OP_JMP, *head);
}
static Type *fallback(Token *t, Type *opt, int propagate) {
    if (opt->kind != OPTIONAL) error_at(t, "expected an optional value, found %s", opt->name);
    emit(t, OP_DUP, 0, 0, 0, 0, opt);
    int absent = jump(t, OP_JZ, -1);
    Stack *missing = c.stack;
    rt(t, CX_UNWRAP, 0, 1, opt->element);
    Stack *present = c.stack;
    int done = jump(t, OP_JMP, -1);
    patch(absent);
    c.stack = missing;
    emit(t, OP_DROP, 0, 0, 0, 1, NULL); // none is a null word
    if (propagate) {
        if (c.decl->result->kind != OPTIONAL)
            error_at(t, "'?' requires an optional return type; use 'or' to provide a fallback");
        clear_stack(t);
        imm(t, c.decl->result, 0);
        finish_return(t);
    } else if (at("break") || at("continue")) loop_exit(take());
    else if (at("return")) do_return(take());
    else checked(opt->element);
    patch(done);
    c.stack = present;
    return opt->element;
}
static void count_args(Token *t, int n, int want) {
    if (n != want) error_at(t, "'%s' expects %d argument%s, got %d",
                            spelling(t), want, want == 1 ? "" : "s", n);
}
static void print_arg(Token *t, Type *type) {
    int op;
    if (type == TINT) op = CX_PRINT_INT;
    else if (type == TFLOAT) op = CX_PRINT_FLOAT;
    else if (type == TBOOL) op = CX_PRINT_BOOL;
    else if (type == TSTR) op = CX_PRINT_STR;
    else error_at(t, "cannot print %s directly", type->name);
    rt(t, op, 0, 1, TUNIT);
    discard(t);
}
static Type *builtin(Token *t, Type **a, int n) {
    // All value-consuming primitives return one word, including unit.
    #define IS(name) matches(t, name)
    #define WANT(k) count_args(t, n, (k))
    #define ARG(i, type) require_type(t, a[i], (type))
    if (IS("flush")) { WANT(0); return rt(t, CX_FLUSH, 0, n, TUNIT); }
    if (IS("args")) { WANT(0); return rt(t, CX_ARGS, 0, n, compound(ARRAY, TSTR)); }
    if (IS("line")) { WANT(0); return rt(t, CX_LINE, 0, n, compound(OPTIONAL, TSTR)); }
    if (IS("assert")) { WANT(1); ARG(0, TBOOL); return rt(t, CX_ASSERT, 0, n, TUNIT); }
    if (IS("some")) {
        WANT(1);
        return rt(t, CX_SOME, is_ref(a[0]), n, compound(OPTIONAL, a[0]));
    }
    if (IS("parse_int") || IS("read")) {
        WANT(1); ARG(0, TSTR);
        int parse = IS("parse_int");
        return rt(t, parse ? CX_PARSE_INT : CX_READ, 0, n, compound(OPTIONAL, parse ? TINT : TSTR));
    }
    if (IS("parse_float")) {
        WANT(1); ARG(0, TSTR);
        return rt(t, CX_PARSE_FLOAT, 0, n, compound(OPTIONAL, TFLOAT));
    }
    if (IS("float") || IS("int")) {
        WANT(1);
        Type *type = IS("float") ? TFLOAT : TINT;
        if (a[0] == type) return type;
        if (a[0] == TSTR)
            error_at(t, "use parse_%s(s) or a fallback to handle invalid text", spelling(t));
        ARG(0, type == TFLOAT ? TINT : TFLOAT);
        return rt(t, type == TFLOAT ? CX_FLOAT : CX_INT, 0, n, type);
    }
    if (IS("keys") || IS("values") || IS("has") || IS("remove") ||
        (IS("get") && n && a[0]->kind == MAP)) {
        WANT(IS("keys") || IS("values") ? 1 : 2);
        if (a[0]->kind != MAP) error_at(t, "first argument must be a map");
        Type *v = a[0]->element;
        if (n == 2) ARG(1, TSTR);
        if (IS("keys")) return rt(t, CX_MAP_KEYS, 0, n, compound(ARRAY,TSTR));
        if (IS("values")) return rt(t, CX_MAP_VALUES, 0, n, compound(ARRAY,v));
        if (IS("has")) return rt(t, CX_MAP_HAS, 0, n, TBOOL);
        if (IS("get")) return rt(t, CX_MAP_GET, 0, n, compound(OPTIONAL,v));
        return rt(t, CX_MAP_REMOVE, 0, n, a[0]);
    }
    if (IS("text")) {
        WANT(1);
        if (a[0] == TSTR) return TSTR;
        if (a[0] == TFLOAT) return rt(t, CX_TEXT_FLOAT, 0, n, TSTR);
        if (a[0] != TINT && a[0] != TBOOL) error_at(t, "text expects int, float, bool or str");
        return rt(t, a[0] == TINT ? CX_TEXT_INT : CX_TEXT_BOOL, 0, n, TSTR);
    }
    if (IS("len")) {
        WANT(1);
        if (a[0]->kind == MAP) return rt(t, CX_MAP_LEN, 0, n, TINT);
        if (a[0] != TSTR && a[0]->kind != ARRAY) error_at(t, "len expects a list, map or str");
        return rt(t, a[0] == TSTR ? CX_LEN_STR : CX_LEN_ARRAY, 0, n, TINT);
    }
    if (IS("chr")) { WANT(1); ARG(0, TINT); return rt(t, CX_CHAR, 0, n, TSTR); }
    if (IS("trim")) { WANT(1); ARG(0, TSTR); return rt(t, CX_TRIM, 0, n, TSTR); }
    if (IS("slice")) {
        WANT(3); ARG(0, TSTR); ARG(1, TINT); ARG(2, TINT);
        return rt(t, CX_SLICE, 0, n, TSTR);
    }
    WANT(2);
    if (IS("push") || IS("get")) {
        if (a[0]->kind != ARRAY) error_at(t, "first argument must be a list");
        if (IS("push")) {
            ARG(1, a[0]->element);
            return rt(t, CX_PUSH, 0, n, a[0]);
        }
        ARG(1, TINT);
        return rt(t, CX_GET, 0, n, compound(OPTIONAL, a[0]->element));
    }
    if (IS("repeat")) {
        ARG(1, TINT);
        return rt(t, CX_REPEAT, is_ref(a[0]), n, compound(ARRAY, a[0]));
    }
    if (IS("range")) {
        ARG(0, TINT); ARG(1, TINT);
        return rt(t, CX_RANGE, 0, n, compound(ARRAY, TINT));
    }
    if (IS("join")) {
        ARG(0, compound(ARRAY, TSTR)); ARG(1, TSTR);
        return rt(t, CX_JOIN, 0, n, TSTR);
    }
    ARG(0, TSTR); ARG(1, TSTR);
    if (IS("split")) return rt(t, CX_SPLIT, 0, n, compound(ARRAY, TSTR));
    if (IS("contains")) return rt(t, CX_CONTAINS, 0, n, TBOOL);
    error_at(t, "unknown builtin");
    #undef IS
    #undef WANT
    #undef ARG
}
#include "library.inc"

static Type *call(Token *name, Type *first, Type *hint) {
    int id = -1;
    if (eat(".")) {
        Token *group = name;
        name = ident();
        id = library_id(group, name);
    }
    need("(");
    Symbol *s = id < 0 ? lookup(name, 0) : NULL;
    int printing = id < 0 && (matches(name, "print") || matches(name, "println"));
    if (id < 0 && (!s || s->constant) && !listed(name, builtins)) {
        const char *group = unique_library_group(name);
        if (group)
            error_at(name, "unknown function '%s'. Did you mean '%s.%s'?",
                     spelling(name), group, spelling(name));
        unknown(name, "function", 1);
    }
    Type *record = s ? s->record : NULL;
    if (record && record->kind == ENUM)
        error_at(name, "select a variant of %s with '.'", record->name);
    Decl *d = s ? s->fn : NULL;
    Field *params = d ? d->args : record ? record->fields : NULL;
    int arity = d ? d->arity : record ? record->count : -1;
    Type *a[MAX_ARGS];
    int n = 0;
    if (first) {
        a[n++] = value_type(name, first);
        if (arity > 0) require_type(name, first, params[0].type);
    }
    while (!eat(")")) {
        Token *start = peek();
        if (n == MAX_ARGS) error_at(start, "too many arguments");
        Type *wanted = n < arity ? params[n].type : NULL;
        if (n == 1 && matches(name, "push") && a[0]->kind == ARRAY) wanted = a[0]->element;
        if (!n && hint && matches(name, "some") && hint->kind == OPTIONAL) wanted = hint->element;
        if (!n && hint && matches(name, "repeat") && hint->kind == ARRAY) wanted = hint->element;
        if (!n && hint && matches(name, "push") && hint->kind == ARRAY) wanted = hint;
        if (n == 1 && id == STD_LISTS_CONCAT) wanted = a[0];
        if (!n && hint && hint->kind == ARRAY &&
            (id == STD_LISTS_REVERSE || id == STD_LISTS_SORTED || id == STD_LISTS_SLICE ||
             id == STD_LISTS_CONCAT)) wanted = hint;
        Type *arg = value_type(start, expr(wanted, 1));
        if (n < arity) require_type(start, arg, wanted);
        a[n++] = arg;
        if (!eat(",")) { need(")"); break; }
    }
    if (id >= 0) return library_call(name, (enum Standard)id, a, n);
    if (printing) {
        // An early return in a later argument must not print a partial line.
        // Arguments remain owned stack temporaries until all have succeeded.
        if (n == 1) print_arg(name, a[0]);
        else if (n) {
            int first_slot = c.fn->nlocals;
            c.fn->nlocals += n;
            for (int i = n - 1; i >= 0; i--)
                emit(name, OP_STORE, first_slot + i, 0, 0, 1, NULL);
            for (int i = 0; i < n; i++) {
                emit(name, OP_LOAD, first_slot + i, 0, 0, 0, a[i]);
                print_arg(name, a[i]);
            }
        }
        return matches(name, "println") ? rt(name, CX_NEWLINE, 0, 0, TUNIT) : imm(name, TUNIT, 0);
    }
    if (arity >= 0) count_args(name, n, arity);
    if (d) {
        emit(name, OP_CALL, d->id, 0, 0, n, d->result);
        return d->result;
    }
    if (record) {
        int64_t mask = 0;
        for (int i = 0; i < n; i++) if (is_ref(a[i])) mask |= INT64_C(1) << i;
        return rt(name, CX_RECORD, mask, n, record);
    }
    return builtin(name, a, n);
}
static Type *for_loop(Token *kw, int collect, Type *hint);
// Tagged sums use the existing record ABI. The first slot is a tag, the
// optional second slot is owned according to the selected variant.
static int variant(Type *t, Token *name) {
    for (int i = 0; i < t->count; i++)
        if (same(t->fields[i].name, name)) return i;
    error_at(name, "unknown variant '%s' in %s", spelling(name), t->name);
}

static Type *construct(Type *t) {
    need(".");
    Token *tag = ident();
    int which = variant(t, tag);
    Type *payload = t->fields[which].type;
    imm(tag, TINT, which);
    if (payload == TUNIT) {
        if (at("(")) error_at(tag, "%s.%s has no payload", t->name, spelling(tag));
        return rt(tag, CX_RECORD, 0, 1, t);
    }
    need("(");
    checked(payload);
    need(")");
    return rt(tag, CX_RECORD, is_ref(payload) ? 2 : 0, 2, t);
}

typedef struct Pattern Pattern;
struct Pattern {
    int64_t value;
    uint64_t *text;
    Pattern *prev;
};

static void literal_pattern(Type *t, Token *key, Pattern **patterns) {
    Pattern *p = NEW(Pattern);
    if (t == TINT) {
        int neg = eat("-");
        if (peek()->kind != T_NUM) error_at(peek(), "expected an integer pattern or '_'");
        p->value = number(take(), neg);
        imm(key, TINT, p->value);
    } else {
        if (key->kind != T_STRING) error_at(key, "expected a string pattern or '_'");
        p->text = decode(take());
        rt(key, CX_STR, literal(p->text), 0, TSTR);
    }
    for (Pattern *q = *patterns; q; q = q->prev) {
        if (t == TINT ? p->value == q->value :
            *p->text == *q->text && !memcmp(p->text+1, q->text+1, *p->text))
            error_at(key, "duplicate match pattern");
    }
    p->prev = *patterns;
    *patterns = p;
}

// The subject is evaluated once. Each arm has a private scope and restores
// the same stack prefix, leaving exactly one value at the join.
static Type *match_expr(Token *kw, Type *hint) {
    Type *type = checked(NULL);
    const int opt = type->kind == OPTIONAL, tagged = type->kind == ENUM;
    int finite = tagged ? type->count : opt || type == TBOOL ? 2 : 0;
    if (!finite && type != TINT && type != TSTR)
        error_at(kw, "cannot match %s", type->name);
    need("{");
    Local *outer = c.locals, *saved = c.scope;
    Local *subject = bind(NULL, type, 0);
    store(kw, subject);
    c.scope = subject;
    Type *result = NULL;
    Stack *base = c.stack, *join = NULL;
    int done = -1, complete = 0, arms = 0;
    uint64_t seen = 0;
    Pattern *patterns = NULL;
    while (!at("}")) {
        Token *key = peek(), *capture = NULL;
        if (complete) error_at(key, "unreachable match arm");
        if (++arms > 256) error_at(key, "match supports up to 256 arms");
        int miss = -1;
        Type *payload = TUNIT;
        if (eat("_")) complete = 1;
        else if (!finite) {
            load(key, subject);
            literal_pattern(type, key, &patterns);
            if (type == TSTR) rt(key, CX_STREQ, 0, 2, TBOOL);
            else emit(key, OP_EQ, 0, 0, 0, 2, TBOOL);
            miss = jump(key, OP_JZ, -1);
        } else {
            int tag;
            if (tagged) {
                if (at(type->name) && matches(c.at+1,".")) { take(); take(); }
                tag = variant(type, ident());
                payload = type->fields[tag].type;
            } else if (opt) {
                if (eat("none")) tag = 0;
                else { need("some"); tag = 1; payload = type->element; }
            } else {
                if (eat("false")) tag = 0;
                else { need("true"); tag = 1; }
            }
            uint64_t bit = UINT64_C(1) << tag;
            if (seen & bit) error_at(key, "duplicate match pattern");
            seen |= bit;
            complete = seen == (UINT64_C(1) << finite) - 1;
            if (payload != TUNIT) { need("("); capture = ident(); need(")"); }
            if (!complete) {
                if (tagged) {
                    load(key, subject);
                    rt(key, CX_FIELD, 0, 1, TINT);
                    imm(key, TINT, tag);
                    emit(key, OP_EQ, 0, 0, 0, 2, TBOOL);
                    miss = jump(key, OP_JZ, -1);
                } else {
                    // Boolean or optional tag test. The local keeps its owner.
                    emit(key, OP_LOAD, subject->slot, 0, 0, 0, TBOOL);
                    miss = jump(key, tag ? OP_JZ : OP_JNZ, -1);
                }
            }
        }
        need("=>");
        if (capture && !matches(capture, "_")) {
            load(key, subject);
            rt(key, opt ? CX_UNWRAP : CX_FIELD, opt ? 0 : 1, 1, payload);
            store(key, bind(capture, payload, 0));
        }
        Token *rhs = peek();
        Type *actual = expr(result ? result : hint, 1);
        result = require_type(rhs, actual, result);
        cleanup(key, subject);
        c.locals = subject;
        join = c.stack;
        if (miss >= 0) {
            done = jump(key, OP_JMP, done);
            patch(miss);
        }
        c.stack = base;
        if (!eat(",") && !at("}") && !newline()) error_at(peek(), "expected ',' between match arms");
    }
    Token *end = take();
    if (!complete) {
        if (!finite) error_at(end, "non-exhaustive match, add a final '_ => value' arm");
        int missing = 0;
        while (seen & (UINT64_C(1) << missing)) missing++;
        const char *name = tagged ? spelling(type->fields[missing].name) :
                           opt ? (missing ? "some(value)" : "none") : (missing ? "true" : "false");
        error_at(end, "non-exhaustive match, missing '%s'", name);
    }
    patch_chain(done);
    c.stack = join;
    cleanup(end, outer);
    c.locals = outer;
    c.scope = saved;
    return result;
}

static Type *atom(Type *hint) {
    Token *t = peek();
    if (eat("match")) return match_expr(t, hint);
    if (eat("(")) { Type *res = expr(hint, 1); need(")"); return res; }
    if (eat("-")) {
        if (peek()->kind == T_NUM) return imm(t, TINT, number(take(), 1));
        if (peek()->kind == T_FLOAT) return imm(t, TFLOAT, float_literal(take(), 1));
        Type *operand = expr(hint, 9);
        if (operand == TFLOAT) return rt(t, CX_FNEG, 0, 1, TFLOAT);
        require_type(t, operand, TINT);
        emit(t, OP_NEG, 0, 0, 0, 1, TINT);
        return TINT;
    }
    if (eat("!")) {
        require_type(t, expr(TBOOL, 9), TBOOL);
        emit(t, OP_NOT, 0, 0, 0, 1, TBOOL);
        return TBOOL;
    }
    if (eat("true")) return imm(t, TBOOL, 1);
    if (eat("false")) return imm(t, TBOOL, 0);
    if (eat("none")) {
        if (!hint || hint->kind != OPTIONAL)
            error_at(t, "cannot infer the type of none; add a type like int?");
        return imm(t, hint, 0);
    }
    if (eat("[")) {
        if (at("for")) return for_loop(take(), 1, hint);
        Type *elem = hint && hint->kind == ARRAY ? hint->element : NULL;
        int n = 0;
        while (!eat("]")) {
            Token *start = peek();
            elem = value_type(start, n ? checked(elem) : expr(elem, 1));
            n++;
            if (!eat(",")) { need("]"); break; }
        }
        if (!elem) error_at(t, "cannot infer the element type of []; add a type like [int]");
        return rt(t, CX_ARRAY, is_ref(elem), n, compound(ARRAY, elem));
    }
    if (eat("{")) {
        Type *value = hint && hint->kind == MAP ? hint->element : NULL;
        // An unfinished map is already an owned reference, even when a later
        // key or value exits the enclosing expression early.
        int create = pc();
        rt(t, CX_MAP_NEW, 0, 0, compound(MAP, TINT));
        int count = 0;
        while (!eat("}")) {
            Token *key = peek();
            checked(TSTR);
            need(":");
            Token *start = peek();
            value = value_type(start, count ? checked(value) : expr(value, 1));
            rt(key, CX_MAP_SET, 0, 3, compound(MAP, value));
            ++count;
            if (!eat(",")) { need("}"); break; }
        }
        if (!value) error_at(t, "cannot infer the value type of {}. Add a type like map[int]");
        c.fn->code[create].imm = is_ref(value);
        Type *type = compound(MAP, value);
        if (!count) c.stack->type = type;
        return type;
    }
    if (t->kind == T_FLOAT) return imm(t, TFLOAT, float_literal(take(), 0));
    if (t->kind == T_NUM) return imm(t, TINT, number(take(), 0));
    if (t->kind == T_STRING) return rt(t, CX_STR, literal(decode(take())), 0, TSTR);
    if (t->kind != T_IDENT) error_at(t, "expected an expression");
    if ((at("int") || at("float")) && matches(t+1, "(")) take();
    else ident();
    if (!newline() && at("(")) return call(t, NULL, hint);
    if (!newline() && at(".") && peek()[1].kind == T_IDENT && matches(peek()+2, "(")) {
        Symbol *s = lookup(t, 0);
        if (!s || !s->record || s->record->kind != ENUM) return call(t, NULL, hint);
    }
    Local *v = local(t);
    if (v) return load(t, v);
    Symbol *s = lookup(t, 0);
    if (s && s->record && s->record->kind == ENUM) return construct(s->record);
    if (s && s->constant) {
        if (s->constant == TSTR) return rt(t, CX_STR, s->value, 0, TSTR);
        return imm(t, s->constant, s->value);
    }
    unknown(t, "variable", 0);
}
typedef struct { const char *token; int prec; Opcode op; } Operator;
static const Operator operators[] = {
    {"or",1,OP_COUNT}, {"|>",2,OP_COUNT}, {"||",3,OP_JNZ}, {"&&",4,OP_JZ},
    {"==",5,OP_EQ}, {"!=",5,OP_NE}, {"<",6,OP_LT}, {">",6,OP_GT},
    {"<=",6,OP_LE}, {">=",6,OP_GE}, {"+",7,OP_ADD}, {"-",7,OP_SUB},
    {"*",8,OP_MUL}, {"/",8,OP_DIV}, {"%",8,OP_MOD}, {NULL,0,OP_COUNT}
};
static Type *binary(Token *t, Opcode op, Type *a, Type *b) {
    require_type(t, b, a);
    int equality = op == OP_EQ || op == OP_NE;
    if (a == TFLOAT) {
        if (op == OP_MOD) error_at(t, "operator '%%' requires integer operands");
        int code = op >= OP_EQ ? CX_FEQ + (op - OP_EQ) : CX_FADD + (op - OP_ADD);
        return rt(t, code, 0, 2, op >= OP_EQ ? TBOOL : TFLOAT);
    }
    if (a == TSTR) {
        if (op == OP_ADD) return rt(t, CX_CONCAT, 0, 2, TSTR);
        if (equality) {
            rt(t, CX_STREQ, 0, 2, TBOOL);
            if (op == OP_NE) emit(t, OP_NOT, 0, 0, 0, 1, TBOOL);
            return TBOOL;
        }
    }
    if (a != TINT && !(a == TBOOL && equality))
        error_at(t, "operator '%s' does not accept %s", spelling(t), a->name);
    Type *result = op >= OP_EQ ? TBOOL : TINT;
    emit(t, op, 0, 0, 0, 2, result);
    return result;
}
static Type *expr(Type *hint, int min) {
    enter();
    Type *lhs = atom(hint);
    for (;;) {
        Token *t = peek();
        if (newline() && !at("|>") && !at("or")) break;
        if (eat("[")) {
            if (lhs->kind == MAP) {
                checked(TSTR);
                need("]");
                lhs = rt(t, CX_MAP_INDEX, 0, 2, lhs->element);
                continue;
            }
            if (lhs->kind != ARRAY && lhs != TSTR) error_at(t, "cannot index %s", lhs->name);
            checked(TINT);
            need("]");
            lhs = lhs == TSTR ? rt(t, CX_BYTE, 0, 2, TINT) : rt(t, CX_INDEX, 0, 2, lhs->element);
            continue;
        }
        if (eat(".")) {
            int k = field_index(lhs, ident());
            lhs = rt(t, CX_FIELD, k, 1, lhs->fields[k].type);
            continue;
        }
        if (eat("?")) { lhs = fallback(t, lhs, 1); continue; }
        const Operator *op = operators;
        while (op->token && !at(op->token)) ++op;
        if (op->prec < min) break;
        take();
        if (op->prec == 1) lhs = fallback(t, lhs, 0);
        else if (op->prec == 2) {
            Token *callee = at("int") || at("float") ? take() : ident();
            lhs = call(callee, lhs, hint);
        }
        else if (op->op == OP_JZ || op->op == OP_JNZ) {
            require_type(t, lhs, TBOOL);
            emit(t, OP_DUP, 0, 0, 0, 0, TBOOL);
            int skip = jump(t, op->op, -1);
            discard(t);
            require_type(t, expr(TBOOL, op->prec + 1), TBOOL);
            patch(skip);
        } else {
            Type *rhs = expr(lhs, op->prec + 1);
            lhs = binary(t, op->op, lhs, rhs);
        }
    }
    leave();
    return lhs;
}

static int assignment_op(Token *t) {
    return matches(t,"=") || matches(t,"+=") || matches(t,"-=") || matches(t,"*=")
        || matches(t,"/=") || matches(t,"%=");
}
static int is_assignment(void) {
    Token *p = peek();
    if (p->kind != T_IDENT) return 0;
    p++;
    if (matches(p, ".") && p[1].kind == T_IDENT) p += 2;
    else if (matches(p, "[")) {
        int depth = 1;
        p++;
        while (p->kind != T_EOF && depth) {
            if (matches(p, "[")) depth++;
            if (matches(p, "]")) depth--;
            p++;
        }
    }
    return assignment_op(p);
}

// A straight-line use such as xs = push(xs, item) can consume xs in place.
// No other read or early exit may see the moved local. Aliases still retain
// their own references and therefore trigger copy-on-write at runtime.
static int move_first_read(int start, Local *v) {
    Insn *code = c.fn->code;
    if (!is_ref(v->type) || pc() < start + 2 ||
        code[start].op != OP_LOAD || code[start].a != v->slot ||
        code[start+1].op != OP_RT || code[start+1].a != CX_RETAIN) return 0;
    for (int j = start + 2; j < pc(); j++) {
        Opcode op = code[j].op;
        if ((op == OP_LOAD && code[j].a == v->slot) || op == OP_STORE ||
            op == OP_JMP || op == OP_JZ || op == OP_JNZ || op == OP_RET) return 0;
    }
    memmove(code + start + 1, code + start + 2, (size_t)(pc() - start - 2) * sizeof(Insn));
    c.fn->count--;
    return 1;
}
static void assignment(void) {
    Token *name = ident();
    Local *v = local(name);
    if (!v) unknown(name, "local", 0);
    if (!v->mut) error_at(name, "cannot assign to immutable '%s'; declare it with var", spelling(name));
    Type *target = v->type;
    int field = -1;
    Local index = {0};
    int map_index = 0;
    if (eat(".")) {
        field = field_index(target, ident());
        target = target->fields[field].type;
        load(name, v);
    } else if (eat("[")) {
        map_index = target->kind == MAP;
        if (!map_index && target->kind != ARRAY)
            error_at(name, "only lists and maps support indexed assignment");
        target = target->element;
        load(name, v);
        Type *key = checked(map_index ? TSTR : TINT);
        need("]");
        if (!at("=")) {
            // Borrow the index from the stack for a single read before the RHS.
            // load() retains references. Only the stack owns the original.
            index.slot = c.fn->nlocals++;
            index.type = key;
            emit(name, OP_DUP, 0, 0, 0, 0, key);
            store(name, &index);
        }
    }
    int member = target != v->type || field >= 0;
    Token *op = take();
    int start = pc();
    if (!matches(op, "=")) {
        load(name, v);
        if (index.type) {
            load(op, &index);
            rt(op, map_index ? CX_MAP_INDEX : CX_INDEX, 0, 2, target);
        }
        if (field >= 0) rt(op, CX_FIELD, field, 1, target);
    }
    checked(target);
    if (!matches(op, "=")) {
        Opcode arithmetic = op->at[0] == '+' ? OP_ADD : op->at[0] == '-' ? OP_SUB :
            op->at[0] == '*' ? OP_MUL : op->at[0] == '/' ? OP_DIV : OP_MOD;
        binary(op, arithmetic, target, target);
    }
    if (member || !move_first_read(start, v)) release(name, v);
    if (member) rt(op, field >= 0 ? CX_UPDATE : map_index ? CX_MAP_SET : CX_SET, field >= 0 ? field : 0,
                   field >= 0 ? 2 : 3, v->type);
    store(name, v);
}

static int block(int new_scope);
static int if_stmt(Token *kw) {
    enter();
    checked(TBOOL);
    int no = jump(kw, OP_JZ, -1);
    int yes_returns = block(1);
    if (!eat("else")) { patch(no); leave(); return 0; }
    int done = jump(kw, OP_JMP, -1);
    patch(no);
    int no_returns = at("if") ? if_stmt(take()) : block(1);
    patch(done);
    leave();
    return yes_returns && no_returns;
}
static void while_stmt(Token *kw) {
    Loop loop = {c.locals, -1, -1, c.loop, c.stack};
    c.loop = &loop;
    int begin = pc();
    checked(TBOOL);
    int stop = jump(kw, OP_JZ, -1);
    block(1);
    patch_chain(loop.continues);
    jump(kw, OP_JMP, begin);
    patch(stop);
    patch_chain(loop.breaks);
    c.loop = loop.prev;
}
static Local *save_top(Token *t, Token *name, Type *type) {
    Local *v = bind(name, type, 0);
    store(t, v);
    return v;
}
// A comprehension shares the loop machinery, including early exits. The
// accumulator is a hidden local. Only a completed iteration appends to it.
static Type *for_loop(Token *kw, int collect, Type *hint) {
    Token *first = ident(), *second = NULL;
    if (eat(",")) second = ident();
    need("in");
    Local *outer = c.locals, *old_scope = c.scope;
    c.scope = outer;
    Local *result = NULL;
    int create = pc();
    if (collect) {
        // The list's ownership flag is patched once its element type is known.
        Type *temp = compound(ARRAY, TINT);
        rt(kw, CX_ARRAY, 0, 0, temp);
        result = save_top(kw, NULL, temp);
    }
    Type *input = checked(NULL);
    Local *list = NULL, *map = NULL, *idx, *end;
    if (eat("..")) {
        if (second) error_at(second, "range loops have a single counter");
        require_type(kw, input, TINT);
        idx = save_top(kw, NULL, TINT);
        checked(TINT);
        end = save_top(kw, NULL, TINT);
        idx->name = first;
    } else {
        if (input->kind == MAP) {
            if (second) {
                map = save_top(kw, NULL, input);
                load(kw, map);
            }
            input = rt(kw, CX_MAP_KEYS, 0, 1, compound(ARRAY, TSTR));
        }
        if (input->kind != ARRAY) error_at(kw, "expected a list or a range like 0..n, or a map");
        list = save_top(kw, NULL, input);
        load(kw, list);
        rt(kw, CX_LEN_ARRAY, 0, 1, TINT);
        end = save_top(kw, NULL, TINT);
        imm(kw, TINT, 0);
        idx = save_top(kw, second && !map ? first : NULL, TINT);
    }
    Loop loop = {c.locals, -1, -1, c.loop, c.stack};
    c.loop = &loop;
    int begin = pc();
    load(kw, idx);
    load(kw, end);
    emit(kw, OP_LT, 0, 0, 0, 2, TBOOL);
    int stop = jump(kw, OP_JZ, -1);
    if (list) {
        load(kw, list);
        load(kw, idx);
        rt(kw, CX_INDEX, 0, 2, input->element);
        Local *item = save_top(kw, second && !map ? second : first, input->element);
        if (map) {
            load(kw, map);
            load(kw, item);
            Type *elem = rt(kw, CX_MAP_INDEX, 0, 2, map->type->element);
            save_top(kw, second, elem);
        }
    }
    if (collect) {
        int skip = -1;
        if (eat("if")) {
            checked(TBOOL);
            skip = jump(kw, OP_JZ, -1);
        }
        need("=>");
        Type *expected = hint && hint->kind == ARRAY ? hint->element : NULL;
        Type *elem = value_type(kw, expr(expected, 1));
        need("]");
        result->type = compound(ARRAY, elem);
        c.fn->code[create].imm = is_ref(elem);
        // The expression may have branched. Move both values only after it
        // finishes, so exits can release the accumulator normally.
        int tmp = c.fn->nlocals++;
        emit(kw, OP_STORE, tmp, 0, 0, 1, NULL);
        emit(kw, OP_LOAD, result->slot, 0, 0, 0, result->type);
        emit(kw, OP_LOAD, tmp, 0, 0, 0, elem);
        rt(kw, CX_PUSH, 0, 2, result->type);
        store(kw, result);
        if (skip >= 0) patch(skip);
    } else block(1);
    cleanup(kw, loop.base);
    c.locals = loop.base;
    patch_chain(loop.continues);
    load(kw, idx);
    imm(kw, TINT, 1);
    emit(kw, OP_ADD, 0, 0, 0, 2, TINT);
    store(kw, idx);
    jump(kw, OP_JMP, begin);
    patch(stop);
    patch_chain(loop.breaks);
    c.loop = loop.prev;
    cleanup(kw, collect ? result : outer);
    if (collect) emit(kw, OP_LOAD, result->slot, 0, 0, 0, result->type);
    c.locals = outer;
    c.scope = old_scope;
    return collect ? result->type : TUNIT;
}
static int statement(void) {
    Token *kw = peek();
    int exits = 0;
    if (eat("if")) return if_stmt(kw);
    if (eat("while")) { while_stmt(kw); return 0; }
    if (eat("for")) { for_loop(kw, 0, NULL); return 0; }
    if (eat("let") || eat("var")) {
        Token *name = ident();
        Type *type = eat(":") ? parse_type() : NULL;
        need("=");
        type = value_type(name, checked(type));
        store(name, bind(name, type, matches(kw, "var")));
    } else if (eat("return")) {
        do_return(kw);
        exits = 1;
    } else if (eat("break") || eat("continue")) {
        loop_exit(kw);
        exits = 1;
    } else if (is_assignment()) assignment();
    else {
        checked(NULL);
        discard(kw);
    }
    end_stmt();
    return exits;
}
static int block(int new_scope) {
    enter();
    need("{");
    Local *base = c.locals, *saved = c.scope;
    if (new_scope) c.scope = base;
    int exits = 0;
    while (!at("}")) {
        if (eat(";")) continue;
        if (exits) error_at(peek(), "unreachable statement");
        exits = statement();
        if (c.stack) error_at(peek(), "internal stack imbalance");
    }
    Token *end = take();
    if (!exits) cleanup(end, base);
    c.locals = base;
    c.scope = saved;
    leave();
    return exits;
}
static void start_fn(Decl *d) {
    c.decl = d;
    c.fn = &c.p.funcs[d->id];
    c.fn->name = d->label;
    c.fn->nargs = d->arity;
    c.codecap = 0;
    c.loop = NULL;
    c.stack = NULL;
    c.locals = c.scope = NULL;
    for (int j = 0; j < d->arity; j++) bind(d->args[j].name, d->args[j].type, 0);
}
static void compile_fn(Decl *d) {
    start_fn(d);
    c.at = d->body;
    if (!block(0)) {
        Token *end = c.at - 1;
        if (d->result != TUNIT)
            error_at(end, "function '%s' must return %s on every path", d->label, d->result->name);
        imm(end, TUNIT, 0);
        finish_return(end);
    }
}
static void test_runner(Decl *runner) {
    start_fn(runner);
    Token *t = runner->name;
    for (int i = 0; i < c.count; i++) {
        Decl *d = c.decls[i];
        if (!d->test) continue;
        rt(t, CX_STR, string_lit("test "), 0, TSTR);
        print_arg(t, TSTR);
        rt(t, CX_STR, string_lit(d->label), 0, TSTR);
        print_arg(t, TSTR);
        rt(t, CX_NEWLINE, 0, 0, TUNIT);
        discard(t);
        emit(t, OP_CALL, i, 0, 0, 0, TUNIT);
        discard(t);
    }
    char result[64];
    snprintf(result, sizeof(result), "%d test%s passed\n", c.tests, c.tests == 1 ? "" : "s");
    rt(t, CX_STR, string_lit(result), 0, TSTR);
    print_arg(t, TSTR);
    imm(t, TINT, 0);
    finish_return(t);
}
static void check_symbols(void) {
    for (int i = 0; i < SYMBOL_BUCKETS; i++)
        for (Symbol *s = c.symbols[i]; s; s = s->next)
            if (!s->defined) error_at(s->name, "unknown type '%s'", spelling(s->name));
}

// The shell forms use the very same expression parser and optimizer as a
// normal program. No shell expansion or intermediate source file is used.
static void print_expression(Token *where) {
    Type *type = checked(NULL);
    eat(";");
    if (peek()->kind != T_EOF) error_at(peek(), "expected a single expression");
    if (type != TUNIT) {
        print_arg(where, type);
        rt(where, CX_NEWLINE, 0, 0, TUNIT);
    }
    discard(where);
}

static Token *implicit_name(Token *at, const char *s) {
    Token *t = NEW(Token);
    *t = (Token){at->file, s, (int)strlen(s), at->line, T_IDENT};
    return t;
}

static void shell_program(Source *src, int each) {
    Token *t = src->tokens;
    c.at = t;
    Decl *d = add_decl(t, "main");
    c.p.entry = 0;
    c.p.count = 1;
    c.p.funcs = NEW(Function);
    start_fn(d);
    if (each) {
        imm(t, TINT, 0);
        Local *nr = save_top(t, implicit_name(t, "nr"), TINT);
        Loop loop = {c.locals, -1, -1, NULL, NULL};
        c.loop = &loop;
        int begin = pc();
        rt(t, CX_LINE, 0, 0, compound(OPTIONAL, TSTR));
        emit(t, OP_DUP, 0, 0, 0, 0, TBOOL);
        int eof = jump(t, OP_JZ, -1);
        Stack *absent = c.stack;
        rt(t, CX_UNWRAP, 0, 1, TSTR);
        save_top(t, implicit_name(t, "it"), TSTR);
        load(t, nr);
        imm(t, TINT, 1);
        emit(t, OP_ADD, 0, 0, 0, 2, TINT);
        store(t, nr);
        print_expression(t);
        cleanup(t, loop.base);
        c.locals = loop.base;
        patch_chain(loop.continues);
        jump(t, OP_JMP, begin);
        patch(eof);
        c.stack = absent;
        emit(t, OP_DROP, 0, 0, 0, 1, NULL);
        patch_chain(loop.breaks);
        c.loop = NULL;
    } else print_expression(t);
    imm(t, TUNIT, 0);
    finish_return(t);
}

static Program *finish_program(void) {
    verify(&c.p);
    optimize(&c.p);
    verify(&c.p);
    return &c.p;
}

/* Public ABI v1 deliberately has no native pointers or recursive shapes.
 * Additional Cox types remain available in the function body. */
static int scalar(Type *t) { return t == TINT || t == TFLOAT || t == TBOOL || t == TSTR; }

static void check_export(Decl *d) {
    if (matches(d->name,"main")) error_at(d->name,"main cannot be exported");
    if (d->arity > 100) error_at(d->name,"exports support at most 100 arguments");
    for (int j=0;j<d->arity;j++)
        if (!scalar(d->args[j].type)) error_at(d->args[j].name,"export arguments must be int, float, bool or str");
    Type *t=d->result;
    if (scalar(t)) return;
    if (t->kind != RECORD || t->count == 0)
        error_at(d->name,"export must return int, float, bool, str or a nonempty flat struct");
    for (int j=0;j<t->count;j++)
        if (!scalar(t->fields[j].type))
            error_at(t->fields[j].name,"exported struct fields must be int, float, bool or str");
}

Program *compile(const char *path, int mode) {
    memset(&c, 0, sizeof(c));
    if (mode == MODE_EVAL || mode == MODE_EACH) {
        Source *src = source_text(mode == MODE_EACH ? "<each>" : "<eval>", path);
        shell_program(src, mode == MODE_EACH);
        return finish_program();
    }
    Source *root = load_source(path, NULL);
    declarations(root);
    check_symbols();
    Decl *main_fn = NULL, *runner = NULL;
    for (int j = 0; j < c.count; j++) {
        Decl *d = c.decls[j];
        if (d->exported) check_export(d);
        if (!d->test && matches(d->name, "main")) {
            main_fn = d;
            if (d->arity || (d->result != TUNIT && d->result != TINT))
                error_at(d->name, "expected fn main() or fn main() -> int");
        }
    }
    if (mode == MODE_TEST) {
        runner = add_decl(root->tokens, "<tests>");
        c.p.entry = runner->id;
    } else if (main_fn) c.p.entry = main_fn->id;
    else c.p.entry = -1;
    c.p.count = c.count;
    c.p.funcs = alloc_bytes((size_t)c.count * sizeof(Function));
    for (int j = 0; j < c.count; j++) if (c.decls[j] != runner) compile_fn(c.decls[j]);
    check_symbols();
    if (runner) test_runner(runner);
    if (mode == MODE_NORMAL && !main_fn) error_at(root->tokens, "missing fn main()");
    return finish_program();
}

/* Emit only lexer-validated ASCII identifiers. No user string literals,
 * source paths, or unescaped source text occur in the JSON interface. */
static void write_fields(FILE *out, Field *f, int n) {
    fputc('[',out);
    for (int i=0;i<n;i++) {
        Token *t=f[i].name;
        fprintf(out,"%s{\"name\":\"%.*s\",\"type\":\"%s\"}",
                i ? "," : "", t->len,t->at,f[i].type->name);
    }
    fputc(']',out);
}

int show_exports(FILE *out) {
    fputs("{\"abi\":1,\"functions\":[",out);
    int n=0;
    for (int i=0;i<c.count;i++) {
        Decl *d=c.decls[i];
        if (!d->exported) continue;
        fprintf(out,"%s{\"name\":\"%s\",\"args\":",n++ ? "," : "",d->label);
        write_fields(out,d->args,d->arity);
        fprintf(out,",\"result\":\"%s\",\"fields\":",d->result->name);
        write_fields(out,d->result->fields,d->result->count);
        fputc('}',out);
    }
    fputs("]}\n",out);
    return !ferror(out);
}

int select_export(Program *p,const char *name) {
    for (int i=0;i<c.count;i++) {
        Decl *d=c.decls[i];
        if (d->exported && !strcmp(name,d->label)) {
            size_t size=sizeof("cox_export_")+strlen(name);
            char *s=alloc_bytes(size);
            snprintf(s,size,"cox_export_%s",name);
            p->entry=d->id;
            p->object_symbol=s;
            return 1;
        }
    }
    fprintf(stderr,"cox: no exported function named '%s'\n",name);
    return 0;
}
