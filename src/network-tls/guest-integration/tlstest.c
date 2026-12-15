/* tlstest.c -- guest test for the W2 private TLS syscall (9999).
 * The dispatcher (F5 bridge in root task) runs tls_client/OpenSSL:
 * syscall(9999, ip_hostorder, port, "localhost", "/", buf, cap) -> HTTP status.
 * Usage: tlstest <ip> <port>   e.g. tlstest 10.0.2.2 18443
 * Prints status + body head + marker verdict. DEMO ENTROPY (see bridge). */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    const char *ip = argc > 1 ? argv[1] : "10.0.2.2";
    int port = argc > 2 ? atoi(argv[2]) : 18443;
    unsigned int ip_ho = 0;
    unsigned int a, b, c, d;
    if (sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) == 4)
        ip_ho = (a << 24) | (b << 16) | (c << 8) | d;
    static char buf[8192];
    buf[0] = 0;
    printf("TLSTEST start ip=%s port=%d ip_ho=0x%x\n", ip, port, ip_ho);
    fflush(stdout);
    long r = syscall(9999, (long)ip_ho, (long)port, "localhost", "/", buf, (long)sizeof(buf));
    int e = errno;
    printf("TLSTEST syscall9999=%ld errno=%d\n", r, e);
    if (r > 0) {
        printf("TLSTEST body[:200]=%.200s\n", buf);
        int marker = strstr(buf, "W2-TLS-MARKER") != NULL;
        printf("TLSTEST status=%ld marker=%d\n", r, marker);
        printf("TLSTEST %s\n", (r == 200 && marker) ? "PASS" : "FAIL");
        fflush(stdout);
        return (r == 200 && marker) ? 0 : 1;
    }
    printf("TLSTEST FAIL\n");
    fflush(stdout);
    return 1;
}
