/* ff-cnode: cross-process MAP_SHARED test. Parent creates a >1 MiB /dev/shm
 * file (the old 1 MiB dyn_pool could not hold it), maps part of it, forks;
 * the child opens the same file and maps the same pages. Both views must
 * alias the same physical frames (shared page cache). The parent polls the
 * second page instead of relying on waitpid, which returns before the child
 * runs in this dispatcher. */
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#define FILESZ (3u * 1024u * 1024u)
#define MAPLEN (256u * 1024u)
int main(void)
{
    const char *n = "/org.mozilla.ipc.xproc.1";
    shm_unlink(n);
    errno = 0;
    int fd = shm_open(n, O_RDWR | O_CREAT | O_EXCL, 0600);
    printf("parent shm_open=%d errno=%d\n", fd, errno);
    if (fd < 0) return 1;
    printf("parent ftruncate(%u)=%d\n", FILESZ, ftruncate(fd, FILESZ));
    char *m = mmap(0, MAPLEN, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    printf("parent map=%p errno=%d\n", m, errno);
    if (m == (void *)-1) return 1;
    strcpy(m, "PARENT-MAGIC");
    pid_t pid = fork();
    if (pid == 0) {
        errno = 0;
        int fd2 = open("/dev/shm/org.mozilla.ipc.xproc.1", O_RDWR);
        char *m2 = mmap(0, MAPLEN, PROT_READ | PROT_WRITE, MAP_SHARED, fd2, 0);
        printf("child fd2=%d map=%p errno=%d content=%s\n", fd2, m2, errno,
               m2 == (void *)-1 ? "(none)" : m2);
        if (m2 != (void *)-1) {
            strcpy(m2 + 4096, "CHILD-WROTE");
            printf("child reads parent view: %s\n", m);
        }
        _exit(0);
    }
    int seen = 0;
    for (int i = 0; i < 2000 && !seen; i++) { usleep(2000); seen = m[4096] != 0; }
    printf("parent reads child view: %s (seen=%d)\n", m + 4096, seen);
    int st = 0; waitpid(pid, &st, 0);
    return seen ? 0 : 1;
}
