/*
 * ffread.c -- static guest test for the FF-FS virtio-blk disk on seL4.
 *
 * Runs as /init inside the seL4 personality dispatcher. It exercises the
 * file layer end to end (open/read/lseek/fstat/stat) against a 184 MiB
 * libxul.so and dependentlibs.list served from a read-only virtio-blk
 * disk, hashes the same byte ranges the host builder hashed, and compares
 * them with host truth compiled in from ffread_expected.h.
 *
 * It never reads all of libxul.so: ELF header (64 B), 1 MiB at offset
 * 100 MiB and 777 unaligned bytes at 100 MiB + 12345.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "sha256.h"
#include "ffread_expected.h"

#define LIBXUL "/usr/lib/firefox/libxul.so"
#define DEPLIST "/usr/lib/firefox/dependentlibs.list"

static int failures;
static unsigned char buf[1024 * 1024];

static void fail(const char *what)
{
    printf("FFFS CHECK FAIL: %s\n", what);
    failures++;
}

static void check_u64(const char *name, unsigned long long got, unsigned long long want)
{
    if (got == want) printf("FFFS OK   %-22s %llu\n", name, got);
    else { printf("FFFS BAD  %-22s got=%llu want=%llu\n", name, got, want); failures++; }
}

/* lseek + full read of exactly len bytes; returns 0 or -1 */
static int read_at(int fd, uint64_t off, void *dst, size_t len)
{
    if (lseek(fd, (off_t)off, SEEK_SET) != (off_t)off) return -1;
    unsigned char *p = dst;
    size_t done = 0;
    while (done < len) {
        ssize_t n = read(fd, p + done, len - done);
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        if (n == 0) return -1; /* short */
        done += (size_t)n;
    }
    return 0;
}

static void hash_range(int fd, const char *name, uint64_t off, size_t len,
                       const char *want_hex)
{
    struct sha256_ctx c;
    sha256_init(&c);
    uint64_t pos = off;
    size_t left = len;
    while (left) {
        size_t chunk = left > sizeof(buf) ? sizeof(buf) : left;
        if (read_at(fd, pos, buf, chunk)) { fail(name); return; }
        sha256_update(&c, buf, chunk);
        pos += chunk; left -= chunk;
    }
    unsigned char d[32]; char hex[65];
    sha256_final(&c, d); sha256_hex(d, hex);
    printf("FFFS %-10s off=%llu len=%zu sha256=%s\n", name,
           (unsigned long long)off, len, hex);
    if (strcmp(hex, want_hex)) {
        printf("FFFS BAD  %-10s sha256 mismatch want=%s\n", name, want_hex);
        failures++;
    } else {
        printf("FFFS OK   %-10s sha256 matches host truth\n", name);
    }
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("FFFS guest test start (static Linux ABI guest on seL4)\n");
    printf("FFFS expected image=%llu bytes entries=%u closure=%u\n",
           (unsigned long long)FF_EXP_IMAGE_SIZE, FF_EXP_ENTRY_COUNT,
           FF_EXP_CLOSURE_OBJECTS);

    /* ---- libxul.so: fstat ---- */
    int fd = open(LIBXUL, O_RDONLY);
    if (fd < 0) { printf("FFFS CHECK FAIL: open(%s) errno=%d\n", LIBXUL, errno); return 2; }
    printf("FFFS open  %s fd=%d\n", LIBXUL, fd);

    struct stat st;
    if (fstat(fd, &st)) { fail("fstat(libxul)"); return 2; }
    check_u64("libxul.fstat.size", (unsigned long long)st.st_size, FF_EXP_LIBXUL_SIZE);
    printf("FFFS libxul fstat mode=%o ino=%llu\n", (unsigned)st.st_mode,
           (unsigned long long)st.st_ino);

    /* ---- libxul.so: ELF header (64 B) ---- */
    unsigned char hdr[64];
    if (read_at(fd, 0, hdr, sizeof(hdr))) fail("read elf header");
    else {
        char hex[129];
        for (int i = 0; i < 64; i++) sprintf(hex + i * 2, "%02x", hdr[i]);
        printf("FFFS libxul.elfhdr %s\n", hex);
        if (strcmp(hex, FF_EXP_LIBXUL_HDR_HEX)) fail("elf header bytes");
        else printf("FFFS OK   libxul.elfhdr bytes match host truth\n");
        struct sha256_ctx c; unsigned char d[32]; char h[65];
        sha256_init(&c); sha256_update(&c, hdr, 64); sha256_final(&c, d); sha256_hex(d, h);
        printf("FFFS libxul.elfhdr.sha256 %s\n", h);
        if (strcmp(h, FF_EXP_LIBXUL_HDR_SHA256)) fail("elf header sha256");
        else printf("FFFS OK   libxul.elfhdr sha256 matches host truth\n");
    }

    /* ---- libxul.so: 1 MiB at 100 MiB ---- */
    hash_range(fd, "libxul.1M", FF_EXP_LIBXUL_1M_OFF, FF_EXP_LIBXUL_1M_LEN,
               FF_EXP_LIBXUL_1M_SHA256);
    /* ---- libxul.so: 777 unaligned bytes ---- */
    hash_range(fd, "libxul.unalign", FF_EXP_LIBXUL_UN_OFF, FF_EXP_LIBXUL_UN_LEN,
               FF_EXP_LIBXUL_UN_SHA256);

    /* ---- stat() by path (not fd) ---- */
    struct stat pst;
    if (stat(LIBXUL, &pst)) fail("stat(libxul)");
    else check_u64("libxul.stat.size", (unsigned long long)pst.st_size, FF_EXP_LIBXUL_SIZE);

    close(fd);

    /* ---- dependentlibs.list ---- */
    fd = open(DEPLIST, O_RDONLY);
    if (fd < 0) { printf("FFFS CHECK FAIL: open(%s) errno=%d\n", DEPLIST, errno); return 2; }
    printf("FFFS open  %s fd=%d\n", DEPLIST, fd);
    if (fstat(fd, &st)) fail("fstat(deplist)");
    else check_u64("deplist.size", (unsigned long long)st.st_size, FF_EXP_DEPLIST_SIZE);
    hash_range(fd, "deplist", 0, (size_t)FF_EXP_DEPLIST_SIZE, FF_EXP_DEPLIST_SHA256);
    if (lseek(fd, 0, SEEK_SET) == 0) {
        char line[64];
        ssize_t n = read(fd, line, sizeof(line) - 1);
        if (n > 0) {
            line[n] = 0;
            char *nl = strchr(line, '\n'); if (nl) *nl = 0;
            printf("FFFS deplist.firstline %s\n", line);
        }
    }
    close(fd);

    if (failures == 0) printf("FFFS PASS\n");
    else printf("FFFS FAIL (%d checks)\n", failures);
    return failures ? 1 : 0;
}
