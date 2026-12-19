#include <assert.h>
#include <stddef.h>

#include "linc/array.h"
#include "linc/xsys.h"
#include "arena.h"

#define ARENA_BLOCK_SIZE 8192

LINC_ARRAY_TYPE(blocks, void *);

struct Arena {
    blocks blocks;
    size_t block_n;
};

Arena *arena_create(void) {
    Arena *arena = xcalloc(1, sizeof(Arena));
    return arena;
}

void arena_destroy(Arena *arena) {
    assert(arena);

    for (size_t i = 0; i < arena->block_n; ++i)
        free(arena->blocks.data[i]);

    linc_array_free(&arena->blocks);
    free(arena);
}

void *arena_alloc(size_t size, void *ctx) {
    assert(ctx);
    Arena *arena = ctx;

    void *p = xmalloc(size);
    *linc_array_push(&arena->blocks) = p;

    arena->block_n++;

    return p;
}

void arena_free(void *ptr, size_t size, void *ctx) {
    (void)ptr;
    (void)size;
    (void)ctx;

    return;
}
