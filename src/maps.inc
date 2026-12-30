/* A map is a record of three ordinary arrays plus a scalar live count.
 * That keeps reference counting (including iterative destruction of nested
 * values) in one place. The aligned key and value arrays preserve insertion
 * order. A zero key marks a deleted row. A zero value is always valid.
 *
 * The index uses linear probing. Each nonempty slot holds a 32-bit hash
 * above a one-based row number. Deleted slots still participate in probes.
 * Even counting those slots, at least one quarter of the index stays empty.
 */
enum { MAP_KEYS, MAP_VALUES, MAP_INDEX, MAP_COUNT };

static Object *map_new(bool refs, uint32_t live) {
    uint32_t slots = 8;
    /* After a rebuild, reserve space for at least live/2 more insertions.
     * The runtime heap limit bounds live far below the uint32_t limit. */
    while (slots / 2 < live) slots *= 2;
    uint32_t rows = slots - slots / 4;
    Object *m = create(7, 4);
    m->len = 4;
    m->items[MAP_KEYS] = word(create(ALL_REFS, rows));
    m->items[MAP_VALUES] = word(create(refs ? ALL_REFS : 0, rows));
    Object *index = create(0, slots);
    index->len = slots;
    memset(index->items, 0, slots * sizeof(Value));
    m->items[MAP_INDEX] = word(index);
    m->items[MAP_COUNT] = 0;
    return m;
}

static uint32_t map_hash(Object *key) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < key->len; ++i)
        h = (h ^ (unsigned char)bytes(key)[i]) * 16777619u;
    return h ^ (h >> 16);
}

/* Return the matching slot, or the first empty one for an insertion. */
static uint32_t map_slot(Object *m, Object *key, uint32_t hash) {
    Object *keys = obj(m->items[MAP_KEYS]);
    Object *index = obj(m->items[MAP_INDEX]);
    uint32_t mask = index->len - 1;
    uint32_t slot = hash & mask;
    for (;;) {
        Value entry = index->items[slot];
        if (!entry) return slot;
        if (entry >> 32 == hash) {
            Object *other = obj(keys->items[(uint32_t)entry - 1]);
            if (other && other->len == key->len && !memcmp(bytes(other), bytes(key), key->len))
                return slot;
        }
        slot = (slot + 1) & mask;
    }
}

/* The caller owns the map record exclusively. The arrays may still be
 * shared with other maps or with results of keys() and values(). */
static Object *map_detach(Object *m, unsigned field) {
    Object *a = obj(m->items[field]);
    a = writable(a, a->cap);
    m->items[field] = word(a);
    return a;
}

static void map_insert(Object *m, Value key, Value value, uint32_t hash, uint32_t slot) {
    Object *keys = map_detach(m, MAP_KEYS);
    Object *vals = map_detach(m, MAP_VALUES);
    Object *index = map_detach(m, MAP_INDEX);
    keys->items[keys->len++] = key;
    vals->items[vals->len++] = value;
    index->items[slot] = ((uint64_t)hash << 32) | keys->len;
    ++m->items[MAP_COUNT];
}

/* Rebuild in insertion order to compact holes, grow or shrink. */
static Object *map_rebuild(Object *m, uint32_t live) {
    Object *keys = obj(m->items[MAP_KEYS]);
    Object *vals = obj(m->items[MAP_VALUES]);
    Object *copy = map_new(vals->mask != 0, live);
    for (uint32_t i = 0; i < keys->len; ++i) {
        Value key = keys->items[i];
        if (!key) continue;
        Value value = vals->items[i];
        uint32_t h = map_hash(obj(key));
        map_insert(copy, retain(key), vals->mask ? retain(value) : value,
                   h, map_slot(copy, obj(key), h));
    }
    release(word(m));
    return copy;
}

static Value map_list(Object *m, unsigned field) {
    Object *keys = obj(m->items[MAP_KEYS]);
    Object *src = obj(m->items[field]);
    if (keys->len == m->items[MAP_COUNT]) return retain(word(src));
    Object *out = create(src->mask, m->items[MAP_COUNT]);
    for (uint32_t i = 0; i < keys->len; ++i) {
        if (!keys->items[i]) continue;
        Value v = src->items[i];
        out->items[out->len++] = src->mask ? retain(v) : v;
    }
    return word(out);
}

static Value map_op(uint32_t op, int64_t imm, Value *args) {
    if (op == CX_MAP_NEW) return word(map_new(imm != 0, 0));
    Object *m = obj(args[0]);
    Value result;
    if (op == CX_MAP_LEN) result = m->items[MAP_COUNT];
    else if (op == CX_MAP_KEYS || op == CX_MAP_VALUES)
        result = map_list(m, op == CX_MAP_KEYS ? MAP_KEYS : MAP_VALUES);
    else {
        Value key = args[1];
        uint32_t hash = map_hash(obj(key));
        uint32_t slot = map_slot(m, obj(key), hash);
        uint32_t pos = (uint32_t)obj(m->items[MAP_INDEX])->items[slot];
        if (!pos && op == CX_MAP_SET) {
            Object *keys = obj(m->items[MAP_KEYS]);
            if (keys->len == keys->cap) {
                m = map_rebuild(m, (uint32_t)m->items[MAP_COUNT] + 1);
                slot = map_slot(m, obj(key), hash);
            } else m = writable(m, m->len);
            map_insert(m, key, args[2], hash, slot);
            return word(m);
        }
        release(key);
        if (op == CX_MAP_REMOVE && !pos) return word(m);
        if (op == CX_MAP_HAS) result = pos != 0;
        else if (!pos) {
            if (op == CX_MAP_INDEX) cx_fail(FAULT_KEY, source_line);
            result = 0; /* get() of a missing key */
        } else if (op == CX_MAP_SET || op == CX_MAP_REMOVE) {
            m = writable(m, m->len);
            Object *vals = map_detach(m, MAP_VALUES);
            if (vals->mask) release(vals->items[pos - 1]);
            if (op == CX_MAP_SET) vals->items[pos - 1] = args[2];
            else {
                Object *keys = map_detach(m, MAP_KEYS);
                release(keys->items[pos - 1]);
                keys->items[pos - 1] = vals->items[pos - 1] = 0;
                uint32_t live = (uint32_t)--m->items[MAP_COUNT];
                if (keys->len >= 8 && live * 2 < keys->len)
                    m = map_rebuild(m, live);
            }
            return word(m);
        } else {
            Object *vals = obj(m->items[MAP_VALUES]);
            result = vals->items[pos - 1];
            if (vals->mask) retain(result);
            if (op == CX_MAP_GET) result = some(result, vals->mask != 0);
        }
    }
    release(word(m));
    return result;
}
