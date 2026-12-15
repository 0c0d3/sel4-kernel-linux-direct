/* init.c - PID 1 minimo para initramfs ubuntu-direct.
 * Monta /proc /sys /dev(devtmpfs si hay), crea nodos si faltan,
 * enlaza consola y lanza /bin/sh (BusyBox) con fallback a /bin/minish.
 * Si la shell sale, la relanza: PID 1 nunca debe salir (kernel panic).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>

extern char **environ;

static void ensure_dev_node(const char *path, mode_t mode, unsigned maj, unsigned min)
{
    struct stat st;
    if (stat(path, &st) == 0) return;
    mknod(path, mode, makedev(maj, min)); /* ignorar error: best effort */
}

static void setup_console_and_dev(void)
{
    /* devtmpfs primero: si el kernel lo trae, /dev ya queda poblado. */
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    ensure_dev_node("/dev/console", S_IFCHR | 0600, 5, 1);
    ensure_dev_node("/dev/null",    S_IFCHR | 0666, 1, 3);
    ensure_dev_node("/dev/zero",    S_IFCHR | 0666, 1, 5);
    ensure_dev_node("/dev/tty",     S_IFCHR | 0666, 5, 0);
    ensure_dev_node("/dev/ttyS0",   S_IFCHR | 0600, 4, 64);
    int fd = open("/dev/console", O_RDWR);
    if (fd >= 0) {
        dup2(fd, STDIN_FILENO);
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        if (fd > 2) close(fd);
    }
}

static void banner(void)
{
    struct utsname u;
    printf("\nubuntu-direct init (static x86_64 userspace)\n");
    if (uname(&u) == 0)
        printf("kernel: %s %s %s %s\n", u.sysname, u.nodename, u.release, u.machine);
    printf("type 'help' (minish) or use BusyBox commands (ls, cat, uname, ...)\n");
    fflush(stdout);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    setup_console_and_dev();
    if (mount("tmpfs", "/tmp", "tmpfs", 0, NULL) != 0) { /* /tmp ya existe */ }
    setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
    setenv("HOME", "/root", 1);
    setenv("TERM", "linux", 1);
    banner();

    char *sh_argv[] = { "sh", NULL };
    char *minish_argv[] = { "minish", NULL };
    char *bb_argv[] = { "busybox", "sh", NULL };

    for (;;) {
        pid_t pid = fork();
        if (pid == 0) {
            execve("/bin/sh", sh_argv, environ);          /* BusyBox ash */
            execve("/bin/minish", minish_argv, environ);   /* shell propia */
            execve("/bin/busybox", bb_argv, environ);
            perror("exec shell");
            _exit(127);
        }
        if (pid < 0) {
            perror("fork");
            sleep(1);
            continue;
        }
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
        if (WIFEXITED(st))
            printf("\n[init] shell exited with %d; respawning in 1s\n", WEXITSTATUS(st));
        else if (WIFSIGNALED(st))
            printf("\n[init] shell killed by signal %d; respawning in 1s\n", WTERMSIG(st));
        fflush(stdout);
        sleep(1);
    }
    return 0;
}
