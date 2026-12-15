/* hello.c - programa estatico minimo de prueba para ubuntu-direct. */
#include <stdio.h>
#include <unistd.h>
#include <sys/utsname.h>

int main(int argc, char **argv)
{
    struct utsname u;
    (void)argc;
    (void)argv;
    printf("hello from ubuntu-direct userspace\n");
    if (uname(&u) == 0) {
        printf("sysname=%s nodename=%s release=%s version=%s machine=%s\n",
               u.sysname, u.nodename, u.release, u.version, u.machine);
    }
    printf("static x86_64 userspace running as PID %d\n", (int)getpid());
    return 0;
}
