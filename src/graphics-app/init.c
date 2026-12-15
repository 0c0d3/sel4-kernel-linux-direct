/*
 * init.c -- PID 1 for the F6 graphics test rootfs (static, x86_64).
 * Mounts proc/sys/devtmpfs, loads the DRM framebuffer modules shipped in
 * /modules (virtio_dma_buf + virtio-gpu, or bochs as fallback) with
 * finit_module(2), waits for /dev/fb0, then execs /bin/gfx-app and
 * respawns it if it exits. Never exits itself (PID 1).
 *
 * SPDX-License-Identifier: MIT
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
#include <sys/syscall.h>

#ifndef SYS_finit_module
#define SYS_finit_module 313
#endif

extern char **environ;

static void ensure_dev_node(const char *path, mode_t mode, unsigned maj, unsigned min)
{
    struct stat st;
    if (stat(path, &st) == 0) return;
    mknod(path, mode, makedev(maj, min)); /* best effort */
}

static int load_module(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { printf("[init] open %s: %s\n", path, strerror(errno)); fflush(stdout); return -1; }
    int r = syscall(SYS_finit_module, fd, "", 0);
    printf("[init] finit_module %s -> %d %s\n", path, r, r ? strerror(errno) : "ok");
    fflush(stdout);
    close(fd);
    return r;
}

static int fb_exists(void)
{
    struct stat st;
    return stat("/dev/fb0", &st) == 0;
}

static void wait_fb(int seconds)
{
    for (int i = 0; i < seconds * 5; i++) {
        if (fb_exists()) return;
        usleep(200 * 1000);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    ensure_dev_node("/dev/console", S_IFCHR | 0600, 5, 1);
    ensure_dev_node("/dev/null", S_IFCHR | 0666, 1, 3);
    ensure_dev_node("/dev/zero", S_IFCHR | 0666, 1, 5);
    ensure_dev_node("/dev/tty", S_IFCHR | 0666, 5, 0);
    ensure_dev_node("/dev/ttyS0", S_IFCHR | 0600, 4, 64);

    int fd = open("/dev/console", O_RDWR);
    if (fd >= 0) {
        dup2(fd, STDIN_FILENO); dup2(fd, STDOUT_FILENO); dup2(fd, STDERR_FILENO);
        if (fd > 2) close(fd);
    }

    struct utsname u;
    printf("\nF6 gfx init (static x86_64 userspace, test-harness VM)\n");
    if (uname(&u) == 0)
        printf("[init] kernel: %s %s %s %s\n", u.sysname, u.nodename, u.release, u.machine);
    fflush(stdout);

    setenv("PATH", "/bin:/sbin", 1);

    /* Framebuffer drivers are modules in the host kernel (=m): load them.
     * virtio-gpu first (task preference), Bochs VGA as fallback. */
    if (!fb_exists()) {
        load_module("/modules/virtio_dma_buf.ko");
        load_module("/modules/virtio-gpu.ko");
        wait_fb(3);
    }
    if (!fb_exists()) {
        printf("[init] no /dev/fb0 after virtio-gpu, trying bochs\n"); fflush(stdout);
        load_module("/modules/bochs.ko");
        wait_fb(3);
    }
    printf("[init] /dev/fb0 present: %s\n", fb_exists() ? "yes" : "NO"); fflush(stdout);

    char *argv[] = { "gfx-app", NULL };
    for (;;) {
        pid_t pid = fork();
        if (pid == 0) {
            execve("/bin/gfx-app", argv, environ);
            perror("exec /bin/gfx-app");
            _exit(127);
        }
        if (pid < 0) { perror("fork"); sleep(1); continue; }
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        if (WIFEXITED(st))
            printf("[init] gfx-app exited %d; respawning in 1s\n", WEXITSTATUS(st));
        else if (WIFSIGNALED(st))
            printf("[init] gfx-app killed by signal %d; respawning in 1s\n", WTERMSIG(st));
        fflush(stdout);
        sleep(1);
    }
    return 0;
}
