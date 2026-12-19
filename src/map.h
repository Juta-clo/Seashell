#ifndef MAP_H
#define MAP_H

#include "linc/array.h"

typedef struct {
    void *key;
    size_t klen;
    void *val;
} mpair;
LINC_ARRAY_TYPE(da_mpair, mpair);

typedef struct {
    da_mpair pairs;
} mbucket;
LINC_ARRAY_TYPE(da_bucket, mbucket);

typedef struct {
    da_bucket buckets;
    size_t ent_n;
} map_t;

void mp_add(map_t *m, const void *key, size_t klen, void *val, bool free_val);
bool mp_lookup(map_t *m, const void *key, size_t klen, void **val);
void mp_delete(map_t *m, const void *key, size_t klen, bool free_val);
void mp_free(map_t *map, bool free_val);

#endif
