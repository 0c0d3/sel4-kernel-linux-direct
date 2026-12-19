/* Emulate the seL4 personality: mmap of a >=16GiB sparse reservation fails
 * with ENOMEM (the guest mmap region is only ~15.25GiB). */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

static void *(*real_mmap)(void *, size_t, int, int, int, off_t);

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    if (!real_mmap) real_mmap = dlsym(RTLD_NEXT, "mmap");
    if (len >= 0x400000000ULL) {
        static int n; if (n < 20) { n++; fprintf(stderr, "[bigmmap] FAIL len=%zx prot=%x flags=%x\n", len, prot, flags); }
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return real_mmap(addr, len, prot, flags, fd, off);
}
void *mmap64(void *addr, size_t len, int prot, int flags, int fd, off_t off) __attribute__((alias("mmap")));
