/*
 * init_sel4.c -- PID 1 guest for the W3 seL4 graphics boot.
 *
 * Replaces the B1/F2 /init (which execs the minish shell) in the W3
 * ramfs: prints a banner, then fork+execve("/bin/gfx-app") and
 * respawns it if it exits (same shape as F6's init.c, minus the Linux
 * module loading / mounts, which do not exist in the F2 personality).
 * Runs as a normal Linux guest process on pristine seL4 via the F2
 * dispatcher -- it never touches hardware itself.
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/wait.h>

extern char **environ;

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("\nW3 gfx init (static x86_64 guest on seL4+F2, PID1)\n");
    printf("[W3-init] launching /bin/gfx-app (respawn on exit)\n");
    fflush(stdout);
    setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);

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
            printf("[W3-init] gfx-app exited %d; respawning in 1s\n", WEXITSTATUS(st));
        else if (WIFSIGNALED(st))
            printf("[W3-init] gfx-app killed by signal %d; respawning in 1s\n", WTERMSIG(st));
        fflush(stdout);
        sleep(1);
    }
    return 0;
}
