/* sh.c - minish: shell muy simple (sin pipeline/redireccion/globs).
 * Builtins: echo, ls, cat, help, clear, uname, hello, pwd, exit.
 * Lo desconocido se intenta ejecutar como /bin/<cmd> o /usr/bin/<cmd>.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <errno.h>

extern char **environ;

static void print_help(void)
{
    printf("minish builtins: echo ls cat help clear uname hello pwd exit quit\n");
    printf("Ejemplo:  echo hola   |   ls /   |   cat /etc/os-release   |   clear\n");
    printf("Tambien hay BusyBox en /bin/busybox (sh completo en /bin/sh).\n");
}

static int do_ls(const char *path)
{
    DIR *d = opendir(path ? path : ".");
    if (!d) { perror("ls"); return 1; }
    struct dirent *e;
    int first = 1;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' && (e->d_name[1] == '\0' ||
            (e->d_name[1] == '.' && e->d_name[2] == '\0')))
            continue;
        printf("%s%s", first ? "" : "  ", e->d_name);
        first = 0;
    }
    printf("\n");
    closedir(d);
    return 0;
}

static int do_cat(const char *path)
{
    FILE *f = (!path || strcmp(path, "-") == 0) ? stdin : fopen(path, "r");
    if (!f) { perror("cat"); return 1; }
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        if (fwrite(buf, 1, n, stdout) != n) break;
    }
    fflush(stdout);
    if (f != stdin) fclose(f);
    return 0;
}

static int run_external(char *argv[])
{
    char pathbuf[256];
    const char *candidates[2];
    snprintf(pathbuf, sizeof pathbuf, "/bin/%s", argv[0]);
    candidates[0] = pathbuf;
    candidates[1] = argv[0];
    pid_t pid = fork();
    if (pid == 0) {
        execve(candidates[0], argv, environ);
        char p2[256];
        snprintf(p2, sizeof p2, "/usr/bin/%s", argv[0]);
        execve(p2, argv, environ);
        _exit(127);
    }
    if (pid < 0) { perror("fork"); return 1; }
    int st;
    if (waitpid(pid, &st, 0) < 0) return 1;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
        fprintf(stderr, "%s: command not found (try 'help')\n", argv[0]);
        return 127;
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

int main(void)
{
    char line[512];
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("minish (ubuntu-direct) - type 'help'\n");
    for (;;) {
        if (isatty(STDIN_FILENO)) {
            char cwd[256];
            printf("%s$ ", getcwd(cwd, sizeof cwd) ? cwd : "?");
            fflush(stdout);
        }
        if (!fgets(line, sizeof line, stdin)) {
            printf("\n");
            return 0;
        }
        /* tokenizar por espacios */
        char *argv[32];
        int argc = 0;
        char *save = NULL;
        char *tok = strtok_r(line, " \t\r\n", &save);
        while (tok && argc < 31) {
            argv[argc++] = tok;
            tok = strtok_r(NULL, " \t\r\n", &save);
        }
        argv[argc] = NULL;
        if (argc == 0) continue;
        const char *cmd = argv[0];

        if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0) {
            return 0;
        } else if (strcmp(cmd, "help") == 0) {
            print_help();
        } else if (strcmp(cmd, "echo") == 0) {
            int newline = 1, start = 1;
            if (argc > 1 && strcmp(argv[1], "-n") == 0) { newline = 0; start = 2; }
            for (int i = start; i < argc; i++)
                printf("%s%s", i > start ? " " : "", argv[i]);
            if (newline) printf("\n");
        } else if (strcmp(cmd, "ls") == 0) {
            do_ls(argc > 1 ? argv[1] : ".");
        } else if (strcmp(cmd, "cat") == 0) {
            if (argc > 1) { for (int i = 1; i < argc; i++) do_cat(argv[i]); }
            else do_cat(NULL);
        } else if (strcmp(cmd, "clear") == 0) {
            printf("\033[H\033[J");
        } else if (strcmp(cmd, "pwd") == 0) {
            char cwd[256];
            printf("%s\n", getcwd(cwd, sizeof cwd) ? cwd : "?");
        } else if (strcmp(cmd, "hello") == 0 || strcmp(cmd, "uname") == 0) {
            run_external(argv);
        } else {
            run_external(argv);
        }
        fflush(stdout);
    }
}
