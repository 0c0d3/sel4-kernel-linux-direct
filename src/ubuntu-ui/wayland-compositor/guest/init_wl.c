/*
 * init_wl.c -- PID 1 guest for Track G (Wayland compositor + demo client).
 *
 * Same shape as the W3 gfx init: on pristine seL4 via the F2 dispatcher,
 * fork+exec the compositor and the demo client, then reap/respawn.  The
 * compositor owns stdin (PS/2 keyboard bytes merged by the dispatcher)
 * and forwards them as wl_keyboard events; the client connects to
 * /tmp/wayland-0 over the dispatcher's AF_UNIX implementation.
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sched.h>
#include <sys/wait.h>
#include <signal.h>

extern char **environ;

static pid_t spawn(const char *path)
{
    pid_t pid = fork();
    if (pid == 0) {
        char *argv[] = { (char *)path, NULL };
        execve(path, argv, environ);
        perror(path);
        _exit(127);
    }
    if (pid < 0) perror("fork");
    return pid;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("\nWL-G init (static x86_64 guest on seL4+F2, PID1)\n");
    setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
    printf("[WL-init] launching /bin/wl-compositor\n");
    pid_t c = spawn("/bin/wl-compositor");
    printf("[WL-init] launching /bin/wl-demo\n");
    pid_t d = spawn("/bin/wl-demo");
    for (;;) {
        int st = 0;
        pid_t r = wait4(-1, &st, WNOHANG, NULL);
        if (r == c && c > 0) { printf("[WL-init] compositor exited; restarting\n"); c = spawn("/bin/wl-compositor"); }
        if (r == d && d > 0) { printf("[WL-init] wl-demo exited; restarting\n"); d = spawn("/bin/wl-demo"); }
        sched_yield();
    }
    return 0;
}
