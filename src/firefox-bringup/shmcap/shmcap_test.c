/* ff-shmcap: MAP_SHARED alias and lifetime test.
 * Exercises: RW+RO aliases of one file page, unmap of the "owner" view,
 * remap after unmap (page-cache persistence), write-through between views,
 * cross-process visibility after fork+open, and a 1 MiB (256 page) mapping. */
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

static int fails;
static void chk(const char *what, int ok, const char *got)
{
    printf("%s %s got=%s\n", ok ? "PASS" : "FAIL", what, got ? got : "(null)");
    if (!ok) fails++;
}

int main(void)
{
    const char *n = "/shmcap.test";
    shm_unlink(n);
    errno = 0;
    int fd = shm_open(n, O_RDWR | O_CREAT | O_EXCL, 0600);
    printf("open fd=%d errno=%d\n", fd, errno);
    if (fd < 0) { printf("SHMCAP_TEST_DONE fails=1\n"); return 1; }
    printf("ftruncate=%d\n", ftruncate(fd, 2 * 1024 * 1024));

    errno = 0;
    char *a = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    char *b = mmap(0, 8192, PROT_READ, MAP_SHARED, fd, 0);
    printf("a=%p b=%p errno=%d\n", a, b, errno);
    if (a == (void *)-1 || b == (void *)-1) { printf("SHMCAP_TEST_DONE fails=1\n"); return 1; }

    memset(a, 0, 8192);
    strcpy(a, "MAGIC-A"); strcpy(a + 4096, "PAGE2-A");
    chk("alias-rw-to-ro", !strcmp(b, "MAGIC-A") && !strcmp(b + 4096, "PAGE2-A"), b);

    munmap(a, 8192);
    chk("survives-unmap-owner", !strcmp(b, "MAGIC-A"), b);

    char *c = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    chk("remap-sees-data", c != (void *)-1 && !strcmp(c, "MAGIC-A"),
        c == (void *)-1 ? "(mmap failed)" : c);
    if (c != (void *)-1) {
        strcpy(c, "MAGIC-C");
        chk("write-through", !strcmp(b, "MAGIC-C"), b);
        munmap(c, 8192);
    }
    munmap(b, 8192);

    char *d = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    chk("persists-after-all-unmap", d != (void *)-1 && !strcmp(d, "MAGIC-C"),
        d == (void *)-1 ? "(mmap failed)" : d);
    if (d != (void *)-1) strcpy(d, "PARENT-WROTE");

    pid_t pid = fork();
    if (pid == 0) {
        int fd2 = open(n, O_RDWR);
        char *m2 = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd2, 0);
        printf("child fd2=%d m2=%p content=%s\n", fd2, m2, m2 == (void *)-1 ? "(fail)" : m2);
        int ok = m2 != (void *)-1 && !strcmp(m2, "PARENT-WROTE");
        if (ok) strcpy(m2, "CHILD-WROTE");
        printf("%s child-sees-parent ok=%d\n", ok ? "PASS" : "FAIL", ok);
        _exit(ok ? 0 : 1);
    }
    int seen = 0;
    for (int i = 0; i < 2000 && !seen; i++) { usleep(2000); seen = !strcmp(d, "CHILD-WROTE"); }
    chk("parent-sees-child", seen, d);
    int st = 0; waitpid(pid, &st, 0);

    char *big = mmap(0, 1024 * 1024, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (big == (void *)-1) { chk("big-1MiB", 0, "(mmap failed)"); }
    else {
        for (int i = 0; i < 256; i++) big[i * 4096] = (char)(i + 1);
        int ok = 1;
        for (int i = 0; i < 256; i++) if (big[i * 4096] != (char)(i + 1)) ok = 0;
        chk("big-1MiB-256pages", ok, ok ? "ok" : "pattern mismatch");
        munmap(big, 1024 * 1024);
    }
    printf("SHMCAP_TEST_DONE fails=%d\n", fails);
    return fails ? 1 : 0;
}
