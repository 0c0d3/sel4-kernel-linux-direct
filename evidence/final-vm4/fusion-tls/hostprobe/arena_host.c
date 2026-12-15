/* arena_host.c -- same bump-arena semantics as the freestanding OpenSSL
 * stubs, wired via -Wl,--wrap=malloc,calloc,realloc,free so ONLY the
 * OpenSSL static libs' allocations go through it. Measures peak. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ARENA_SIZE (3u*1024u*1024u)
static uint8_t arena[ARENA_SIZE];
static size_t arena_off, arena_hw_m;
static int arena_fails_n;

void *__wrap_malloc(size_t n)
{
    size_t tot = ((n + 16 + 15) & ~(size_t)15);
    if (arena_off + tot > ARENA_SIZE) { arena_fails_n++; return NULL; }
    uint8_t *p = arena + arena_off; arena_off += tot;
    if (arena_off > arena_hw_m) arena_hw_m = arena_off;
    *(uint64_t *)p = (uint64_t)n;
    return p + 16;
}
void *__wrap_calloc(size_t nm, size_t sz)
{
    if (sz && nm > (size_t)-1 / sz) return NULL;
    void *p = __wrap_malloc(nm * sz);
    if (p) memset(p, 0, nm * sz);
    return p;
}
void *__wrap_realloc(void *p, size_t n)
{
    if (!p) return __wrap_malloc(n);
    if (!n) return p;
    size_t old = *(uint64_t *)((uint8_t *)p - 16);
    if (n <= old) return p;
    void *q = __wrap_malloc(n);
    if (!q) return NULL;
    memcpy(q, p, old);
    return q;
}
void __wrap_free(void *p) { (void)p; }
size_t arena_hw(void) { return arena_hw_m; }
size_t arena_size(void) { return ARENA_SIZE; }
int arena_fails(void) { return arena_fails_n; }
