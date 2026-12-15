/* uname.c - uname(1) minimo estatico (syscall uname(2)). */
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>

int main(int argc, char **argv)
{
    struct utsname u;
    int all = 0, sysname = 0, nodename = 0, release = 0, version = 0, machine = 0, os = 0;
    int i;

    if (uname(&u) != 0) {
        perror("uname");
        return 1;
    }
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == '\0') {
            fprintf(stderr, "uname: unsupported argument: %s\n", a);
            return 1;
        }
        const char *p;
        for (p = a + 1; *p; p++) {
            switch (*p) {
            case 'a': all = 1; break;
            case 's': sysname = 1; break;
            case 'n': nodename = 1; break;
            case 'r': release = 1; break;
            case 'v': version = 1; break;
            case 'm': machine = 1; break;
            case 'o': os = 1; break;
            case 'p': machine = 1; break;
            default:
                fprintf(stderr, "uname: invalid option -- '%c'\n", *p);
                return 1;
            }
        }
    }
    if (!all && !sysname && !nodename && !release && !version && !machine && !os)
        sysname = 1;
    if (sysname || all) printf("%s ", u.sysname);
    if (nodename || all) printf("%s ", u.nodename);
    if (release || all) printf("%s ", u.release);
    if (version || all) printf("%s ", u.version);
    if (machine || all) printf("%s ", u.machine);
    if (os || all) printf("%s ", "GNU/Linux");
    printf("\n");
    return 0;
}
