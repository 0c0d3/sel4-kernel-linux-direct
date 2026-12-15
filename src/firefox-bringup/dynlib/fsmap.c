/* fsmap.c -- FF-FS file-backed mmap stress test for the seL4 dispatcher.
 *
 * Maps the whole file (libxul.so, 184 MiB) lazily, then compares a 64 KiB
 * window every 1 MiB between the mapping (page faults served from the
 * virtio-blk disk) and pread() from the same fd (the dispatcher's read
 * path, also disk-backed). Finally munmaps the range.
 *
 * Static build so it runs as a built-in ramfs binary; gen_ramfs.py patches
 * its syscall instructions to int 0xC8 like every other guest ELF.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

static uint64_t fnv1a(const unsigned char *p, size_t n)
{
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "/usr/lib/firefox/libxul.so";
    int fd = open(path, O_RDONLY);
    if (fd < 0) { perror("FSMAP open"); return 1; }
    struct stat st;
    if (fstat(fd, &st)) { perror("FSMAP fstat"); return 1; }
    size_t len = (size_t)st.st_size;
    unsigned char *m = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m == MAP_FAILED) { perror("FSMAP mmap"); return 1; }
    printf("FSMAP mmap %s len=%zu at=%p\n", path, len, (void *)m);
    if (memcmp(m, "\177ELF", 4)) { printf("FSMAP FAIL elf magic\n"); return 1; }
    static unsigned char buf[65536];
    int bad = 0, ns = 0;
    for (size_t off = 0; off + 4096 <= len; off += (1u << 20)) {
        size_t n = len - off;
        if (n > sizeof(buf)) n = sizeof(buf);
        ssize_t r = pread(fd, buf, n, (off_t)off);
        if (r <= 0) { printf("FSMAP FAIL pread off=%zu r=%zd\n", off, r); return 1; }
        uint64_t hm = fnv1a(m + off, (size_t)r);
        uint64_t hd = fnv1a(buf, (size_t)r);
        if (hm != hd) { printf("FSMAP MISMATCH off=%zu map=%llx disk=%llx\n", off,
                              (unsigned long long)hm, (unsigned long long)hd); bad = 1; break; }
        ns++;
    }
    printf("FSMAP sampled=%d bad=%d %s\n", ns, bad, bad ? "FAIL" : "PASS");
    munmap(m, len);
    close(fd);
    printf("FSMAP munmap done\n");
    return bad;
}
