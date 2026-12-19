#include <assert.h>
#include <string.h>

#include "linc/array.h"
#include "map.h"
#include "utils.h"

/* Buckets size must always be a power of 2! */
#define MAP_INIT_CAP 16
#define MAP_LOAD_MAX 0.75

/* FNV-1a */
static size_t hash(const void *key, size_t klen) {
    const unsigned char *bytes = key;
    uint64_t out = 0xcbf29ce484222325ULL;

    for (size_t i = 0; i < klen; i++) {
        out ^= bytes[i];
        out *= 0x100000001b3ULL;
    }

    return (size_t)out;
}

static bool key_equal(const void *k1, size_t l1, const void *k2, size_t l2) {
    if (l1 != l2)
        return false;

    return (memcmp(k1, k2, l1) == 0);
}

static mpair *bucket_find(map_t *m, const void *key, size_t klen,
        size_t *b_ind, size_t *p_ind) {
    assert(m && key && b_ind && p_ind);
    assert(m->buckets.size > 0);

    size_t h = hash(key, klen);
    *b_ind = h & (m->buckets.size - 1);
    mbucket *bucket = &m->buckets.data[*b_ind];

    for (size_t i = 0; i < bucket->pairs.size; ++i) {
        mpair *pair = &bucket->pairs.data[i];

        if (key_equal(key, klen, pair->key, pair->klen)) {
            *p_ind = i;
            return pair;
        }
    }

    return nullptr;
}

static void bucket_double(map_t *m) {
    da_bucket new_buckets = {0};

    memset(
        linc_array_insert(&new_buckets, 0, m->buckets.size * 2),
        0, sizeof(mbucket) * m->buckets.size * 2
    );

    for (size_t i = 0; i < m->buckets.size; ++i) {
        mbucket *b = &m->buckets.data[i];

        for (size_t y = 0; y < b->pairs.size; ++y) {
            mpair p = b->pairs.data[y];

            size_t b_ind = hash(p.key, p.klen) & (new_buckets.size - 1);
            *linc_array_push(&new_buckets.data[b_ind].pairs) = p;
        }

        linc_array_free(&b->pairs);
    }

    linc_array_free(&m->buckets);
    m->buckets = new_buckets;
}

bool mp_lookup(map_t *m, const void *key, size_t klen, void **val) {
    assert(m && key);

    if (val)
        *val = nullptr;

    if (m->ent_n == 0)
        return false;

    mpair *pair = bucket_find(m, key, klen, &(size_t){0}, &(size_t){0});
    if (!pair)
        return false;

    if (val)
        *val = pair->val;

    return true;
}

void mp_add(map_t *m, const void *key, size_t klen, void *val, bool free_val) {
    assert(m && key && val);

    if (m->buckets.size == 0) {
        memset(linc_array_insert(&m->buckets, 0, MAP_INIT_CAP),
                0, sizeof(mbucket) * MAP_INIT_CAP);
    }

    size_t p_ind;
    mpair *pair = bucket_find(m, key, klen, &p_ind, &(size_t){0});

    if (!pair) {
        *linc_array_push(&m->buckets.data[p_ind].pairs) = (mpair){
            .key = memdup(key, klen),
            .klen = klen,
            .val = val,
        };

        ++m->ent_n;
    } else {
        if (free_val)
            free(pair->val);

        pair->val = val;
    }

    if ((double)m->ent_n / m->buckets.size >= MAP_LOAD_MAX)
        bucket_double(m);
}

void mp_delete(map_t *m, const void *key, size_t klen, bool free_val) {
    assert(m && key);

    if (m->ent_n == 0)
        return;

    size_t b_ind, p_ind;
    mpair *pair = bucket_find(m, key, klen, &b_ind, &p_ind);
    if (!pair)
        return;

    if (free_val)
        free(pair->val);
    free(pair->key);

    linc_array_delete(&m->buckets.data[b_ind].pairs, p_ind, 1);
    --m->ent_n;
}

void mp_free(map_t *m, bool free_val) {
    assert(m);

    for (size_t i = 0; i < m->buckets.size; ++i) {
        mbucket *b = &m->buckets.data[i];

        for (size_t y = 0; y < b->pairs.size; ++y) {
            mpair *p = &b->pairs.data[y];
            free(p->key);

            if (free_val)
                free(p->val);
        }

        linc_array_free(&b->pairs);
    }

    linc_array_free(&m->buckets);
    *m = (map_t){0};
}
