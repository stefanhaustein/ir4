/* collections.h - Dynamic vectors, string buffer, interning pool, and symbol map */
#ifndef IR4_COLLECTIONS_H
#define IR4_COLLECTIONS_H

#include <stdlib.h>
#include <string.h>

/* Dynamic typed vector (int len/cap for <= INT_MAX elements) */
#define VEC_OF(Name, T) \
    typedef struct {    \
        T *data;        \
        int len;        \
        int cap;        \
    } Name

/* Large dynamic vector (size_t len/cap for >32K byte/link buffers) */
#define VEC_OF_LARGE(Name, T) \
    typedef struct {          \
        T *data;              \
        size_t len;           \
        size_t cap;           \
    } Name

void *vec_grow(void *data, size_t *cap, size_t elem_size, size_t need);
void *vec_grow_i(void *data, int *cap, unsigned int elem_size, int need);
void *vec_calloc(size_t n, size_t elem_size);

#define NEW(T) ((T *)vec_calloc(1, sizeof(T)))

#define VEC_ENSURE(v, need)                                                                       \
    (((need) > (v).cap)                                                                           \
         ? ((v).data = vec_grow_i((v).data, &(v).cap, (unsigned int)sizeof(*(v).data), (need)))   \
         : (v).data)

#define VEC_ADD(v) (VEC_ENSURE((v), (v).len + 1), &(v).data[(v).len++])

#define VEC_PUSH(v, val) (*VEC_ADD(v) = (val))

#define VEC_ENSURE_L(v, need)                                                                     \
    (((need) > (v).cap) ? ((v).data = vec_grow((v).data, &(v).cap, sizeof(*(v).data), (need)))    \
                        : (v).data)

#define VEC_ADD_L(v) (VEC_ENSURE_L((v), (v).len + 1), &(v).data[(v).len++])

#define VEC_PUSH_L(v, val) (*VEC_ADD_L(v) = (val))

#define VEC_INSERT(v, idx, val)                                                                   \
    do {                                                                                          \
        int _i = (idx);                                                                           \
        VEC_ENSURE((v), (v).len + 1);                                                             \
        if (_i < (v).len) {                                                                       \
            memmove(&(v).data[_i + 1], &(v).data[_i],                                             \
                    (size_t)((v).len - _i) * sizeof(*(v).data));                                  \
        }                                                                                         \
        (v).data[_i] = (val);                                                                     \
        (v).len++;                                                                                \
    } while (0)

/* Growable string scratch buffer */
typedef struct {
    char *data;
    int len;
    int cap;
} StrBuf;

void sb_reset(StrBuf *sb);
void sb_reserve(StrBuf *sb, int need);
void sb_putc(StrBuf *sb, char c);
void sb_append_n(StrBuf *sb, const char *s, int n);
void sb_append(StrBuf *sb, const char *s);
const char *sb_intern(StrBuf *sb);

/* String interning pool (DJB2a open-addressing) */
const char *intern_find(const char *s);
const char *intern_find_n(const char *s, int len);
const char *intern_str(const char *s);
const char *intern_str_n(const char *s, int len);
void intern_drop_table(void);

/* Pointer-keyed open-addressing hash table (for interned symbol -> index) */
typedef struct {
    const char **keys;
    int *vals;
    unsigned int cap;
    int len;
} SymHt;

int sym_ht_find(const SymHt *ht, const char *p);
void sym_ht_put(SymHt *ht, const char *p, int val);
void sym_ht_clear(SymHt *ht);
void sym_ht_free(SymHt *ht);

#endif
