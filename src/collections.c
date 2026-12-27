#include "collections.h"
#include "ir4.h"

void *vec_grow(void *data, size_t *cap, size_t elem_size, size_t need) {
    size_t new_cap = *cap ? (*cap >= 256 ? *cap + (*cap >> 1) : *cap * 2) : 4;
    void *p;
    while (new_cap < need)
        new_cap = (new_cap >= 256) ? new_cap + (new_cap >> 1) : new_cap * 2;
    p = realloc(data, new_cap * elem_size);
    if (!p)
        ir4_die("out of memory");
    *cap = new_cap;
    return p;
}

void *vec_grow_i(void *data, int *cap, unsigned int elem_size, int need) {
    int new_cap = *cap ? *cap : 4;
    void *p;
    if (need < 0)
        ir4_die("vector capacity overflow");
    while (new_cap < need) {
        int step = (new_cap >= 256) ? (new_cap >> 1) : new_cap;
        if (new_cap > INT_MAX - step) {
            new_cap = need;
            break;
        }
        new_cap += step;
    }
    p = realloc(data, (size_t)new_cap * (size_t)elem_size);
    if (!p)
        ir4_die("out of memory");
    *cap = new_cap;
    return p;
}

void *vec_calloc(size_t n, size_t elem_size) {
    void *p = calloc(n, elem_size);
    if (!p)
        ir4_die("out of memory");
    return p;
}

/* String interning pool */
static char **ht_slots = NULL;
static unsigned int ht_cap = 0;
static unsigned int ht_len = 0;

#define STR_ARENA_CHUNK 2048

typedef struct StrArenaChunk {
    struct StrArenaChunk *next;
    int used;
    char data[STR_ARENA_CHUNK];
} StrArenaChunk;

static StrArenaChunk *str_arena_head = NULL;

static char *arena_alloc_str(int need) {
    StrArenaChunk *c = str_arena_head;
    if (need > STR_ARENA_CHUNK) {
        c = (StrArenaChunk *)malloc(sizeof(StrArenaChunk) - STR_ARENA_CHUNK + (size_t)need);
        if (!c)
            ir4_die("out of memory in string intern table");
        c->used = STR_ARENA_CHUNK;
        c->next = str_arena_head;
        str_arena_head = c;
        return c->data;
    }
    if (!c || c->used + need > STR_ARENA_CHUNK) {
        c = (StrArenaChunk *)malloc(sizeof(StrArenaChunk));
        if (!c)
            ir4_die("out of memory in string intern table");
        c->used = 0;
        c->next = str_arena_head;
        str_arena_head = c;
    }
    {
        char *p = c->data + c->used;
        c->used += need;
        return p;
    }
}

static unsigned int hash_str_n(const char *s, int len) {
    unsigned int h = 5381U;
    int i;
    for (i = 0; i < len; i++) {
        h = ((h << 5) + h) ^ (unsigned char)s[i];
    }
    return h;
}

static void ht_grow(unsigned int new_cap) {
    char **new_slots;
    unsigned int i, mask;
    new_slots = (char **)vec_calloc((size_t)new_cap, sizeof(char *));
    mask = new_cap - 1U;
    for (i = 0; i < ht_cap; i++) {
        char *p = ht_slots[i];
        if (p) {
            unsigned int slot = hash_str_n(p, (int)strlen(p)) & mask;
            while (new_slots[slot])
                slot = (slot + 1U) & mask;
            new_slots[slot] = p;
        }
    }
    free(ht_slots);
    ht_slots = new_slots;
    ht_cap = new_cap;
}

const char *intern_find_n(const char *s, int len) {
    unsigned int mask, slot;
    if (ht_len == 0)
        return NULL;
    mask = ht_cap - 1U;
    slot = hash_str_n(s, len) & mask;
    while (ht_slots[slot]) {
        const char *p = ht_slots[slot];
        if (memcmp(p, s, (size_t)len) == 0 && p[len] == '\0')
            return p;
        slot = (slot + 1U) & mask;
    }
    return NULL;
}

const char *intern_find(const char *s) { return intern_find_n(s, (int)strlen(s)); }

const char *intern_str_n(const char *s, int len) {
    unsigned int mask, slot;
    char *copy;
    if (ht_len >= ht_cap - (ht_cap >> 2)) {
        if (ht_cap >= (UINT_MAX >> 1) + 1U)
            ir4_die("string intern table exceeds UINT_MAX");
        ht_grow(ht_cap ? (ht_cap << 1) : 512U);
    }
    mask = ht_cap - 1U;
    slot = hash_str_n(s, len) & mask;
    while (ht_slots[slot]) {
        const char *p = ht_slots[slot];
        if (memcmp(p, s, (size_t)len) == 0 && p[len] == '\0')
            return p;
        slot = (slot + 1U) & mask;
    }
    copy = arena_alloc_str(len + 1);
    if (len > 0)
        memcpy(copy, s, (size_t)len);
    copy[len] = '\0';
    ht_slots[slot] = copy;
    ht_len++;
    return copy;
}

const char *intern_str(const char *s) { return intern_str_n(s, (int)strlen(s)); }

/* Growable string buffer */
void sb_reset(StrBuf *sb) {
    sb->len = 0;
    if (sb->data)
        sb->data[0] = '\0';
}

void sb_reserve(StrBuf *sb, int need) {
    if (need > sb->cap)
        sb->data = (char *)vec_grow_i(sb->data, &sb->cap, 1, need);
}

void sb_putc(StrBuf *sb, char c) {
    sb_reserve(sb, sb->len + 2);
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

void sb_append_n(StrBuf *sb, const char *s, int n) {
    if (n <= 0)
        return;
    sb_reserve(sb, sb->len + n + 1);
    memcpy(sb->data + sb->len, s, (size_t)n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void sb_append(StrBuf *sb, const char *s) { sb_append_n(sb, s, (int)strlen(s)); }

const char *sb_intern(StrBuf *sb) { return intern_str_n(sb->data ? sb->data : "", sb->len); }

/* Pointer-keyed symbol hash table */
static unsigned int sym_ptr_hash(const char *p) {
    size_t addr = (size_t)p;
    /* Fold upper bank bits (>15) so 24-bit SuperRAM pointers on 16-bit hosts don't collide. */
    unsigned int v = (unsigned int)addr ^ (unsigned int)(addr >> 16);
    return (v >> 2) ^ (v >> 9);
}

static void sym_ht_grow(SymHt *ht, unsigned int new_cap) {
    const char **nkeys;
    int *nvals;
    unsigned int i, mask;
    nkeys = (const char **)vec_calloc((size_t)new_cap, sizeof(const char *));
    nvals = (int *)vec_calloc((size_t)new_cap, sizeof(int));
    mask = new_cap - 1U;
    for (i = 0; i < ht->cap; i++) {
        if (ht->keys[i]) {
            unsigned int slot = sym_ptr_hash(ht->keys[i]) & mask;
            while (nkeys[slot])
                slot = (slot + 1U) & mask;
            nkeys[slot] = ht->keys[i];
            nvals[slot] = ht->vals[i];
        }
    }
    free(ht->keys);
    free(ht->vals);
    ht->keys = nkeys;
    ht->vals = nvals;
    ht->cap = new_cap;
}

int sym_ht_find(const SymHt *ht, const char *p) {
    unsigned int mask, slot;
    if (ht->len == 0)
        return -1;
    mask = ht->cap - 1U;
    slot = sym_ptr_hash(p) & mask;
    while (ht->keys[slot]) {
        if (ht->keys[slot] == p)
            return ht->vals[slot];
        slot = (slot + 1U) & mask;
    }
    return -1;
}

void sym_ht_put(SymHt *ht, const char *p, int val) {
    unsigned int mask, slot;
    if ((unsigned int)ht->len >= ht->cap - (ht->cap >> 2)) {
        if (ht->cap >= (UINT_MAX >> 1) + 1U)
            ir4_die("symbol hash table exceeds UINT_MAX");
        sym_ht_grow(ht, ht->cap ? (ht->cap << 1) : 128U);
    }
    mask = ht->cap - 1U;
    slot = sym_ptr_hash(p) & mask;
    while (ht->keys[slot]) {
        if (ht->keys[slot] == p) {
            ht->vals[slot] = val;
            return;
        }
        slot = (slot + 1U) & mask;
    }
    ht->keys[slot] = p;
    ht->vals[slot] = val;
    ht->len++;
}

void sym_ht_clear(SymHt *ht) {
    if (ht->keys && ht->cap > 0)
        memset(ht->keys, 0, (size_t)ht->cap * sizeof(const char *));
    ht->len = 0;
}

void sym_ht_free(SymHt *ht) {
    free(ht->keys);
    free(ht->vals);
    ht->keys = NULL;
    ht->vals = NULL;
    ht->cap = 0;
    ht->len = 0;
}

void intern_drop_table(void) {
    StrArenaChunk *c = str_arena_head;
    while (c) {
        StrArenaChunk *next = c->next;
        free(c);
        c = next;
    }
    str_arena_head = NULL;
    free(ht_slots);
    ht_slots = NULL;
    ht_cap = 0;
    ht_len = 0;
}

u32 ir4_hash_u8(u32 h, u8 b) {
    return (((h << 5) + h) ^ (u32)b) & 0xFFFFFFFFUL;
}

u32 ir4_hash_u32(u32 h, u32 v) {
    h = ir4_hash_u8(h, (u8)(v & 0xFFU));
    h = ir4_hash_u8(h, (u8)((v >> 8) & 0xFFU));
    h = ir4_hash_u8(h, (u8)((v >> 16) & 0xFFU));
    return ir4_hash_u8(h, (u8)((v >> 24) & 0xFFU));
}

u32 ir4_hash_bytes(u32 h, const void *buf, size_t n) {
    const u8 *p = (const u8 *)buf;
    const u8 *end = p + n;
    while (p < end)
        h = ir4_hash_u8(h, *p++);
    return h;
}
