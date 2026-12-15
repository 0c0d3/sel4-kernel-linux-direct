/*
 * init_desktop.c -- PID 1 of the ff-desktop guest.
 *
 * Spawns the Wayland compositor (owns stdin: PS/2 keyboard bytes) and the
 * apps listed in /etc/desktop.apps (one path per line, '#' comments), then
 * respawns anything that exits.  Environment for toolkit apps is set here
 * (GDK_BACKEND=wayland, XDG_RUNTIME_DIR, ...), since there is no shell.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sched.h>
#include <sys/wait.h>
#include <signal.h>
#include <fcntl.h>

extern char **environ;

/* Spawn "path arg arg ..." (whitespace separated). */
static pid_t spawn(const char *cmdline, int log_fd)
{
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", cmdline);
    char *argv[16];
    int argc = 0;
    for (char *t = strtok(buf, " \t"); t && argc < 15; t = strtok(NULL, " \t"))
        argv[argc++] = t;
    argv[argc] = NULL;
    if (argc == 0) return -1;
    char path[192];
    snprintf(path, sizeof(path), "%s", argv[0]);
    pid_t pid = fork();
    if (pid == 0) {
        if (log_fd >= 0) { dup2(log_fd, 1); dup2(log_fd, 2); }
        execve(path, argv, environ);
        perror(path);
        _exit(127);
    }
    if (pid < 0) perror("fork");
    return pid;
}

#define MAXAPPS 8
struct app { char path[128]; pid_t pid; };

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("\n[desktop-init] ff-desktop guest init (PID1, static)\n");
    setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
    setenv("HOME", "/root", 1);
    setenv("XDG_RUNTIME_DIR", "/tmp", 1);
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    setenv("GDK_BACKEND", "wayland", 1);
    setenv("LANG", "C", 1);
    setenv("LC_ALL", "C", 1);
    setenv("FONTCONFIG_PATH", "/etc/fonts", 1);
    setenv("FONTCONFIG_FILE", "/etc/fonts/fonts.conf", 1);
    setenv("GSETTINGS_BACKEND", "memory", 1);
    setenv("XDG_DATA_DIRS", "/usr/share", 1);
    setenv("GSETTINGS_SCHEMA_DIR", "/usr/share/glib-2.0/schemas", 1);
    setenv("GTK_THEME", "Adwaita", 1);
    setenv("NO_AT_BRIDGE", "1", 1);
    setenv("GDK_DEBUG", "no-dmabuf", 1);
    int log = open("/dev/console", O_WRONLY);
    if (log < 0) log = 1;

    printf("[desktop-init] launching /bin/wl-compositor\n");
    pid_t comp = spawn("/bin/wl-compositor", log);

    struct app apps[MAXAPPS]; int napps = 0;
    FILE *f = fopen("/etc/desktop.apps", "r");
    if (f) {
        char line[160];
        while (fgets(line, sizeof(line), f) && napps < MAXAPPS) {
            char *nl = strchr(line, '\n'); if (nl) *nl = 0;
            if (!line[0] || line[0] == '#') continue;
            snprintf(apps[napps].path, sizeof(apps[napps].path), "%s", line);
            printf("[desktop-init] launching %s\n", apps[napps].path);
            apps[napps].pid = spawn(apps[napps].path, log);
            napps++;
        }
        fclose(f);
    } else {
        printf("[desktop-init] no /etc/desktop.apps\n");
    }
    for (;;) {
        int st = 0;
        pid_t r = wait4(-1, &st, WNOHANG, NULL);
        if (r == comp && comp > 0) { printf("[desktop-init] compositor exited; restart\n"); comp = spawn("/bin/wl-compositor", log); }
        for (int i = 0; i < napps; i++)
            if (r == apps[i].pid && apps[i].pid > 0) {
                printf("[desktop-init] %s exited st=%d; restart\n", apps[i].path, st);
                apps[i].pid = spawn(apps[i].path, log);
            }
        usleep(20000);
    }
    return 0;
}
