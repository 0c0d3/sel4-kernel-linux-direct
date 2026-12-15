/* hostprobe main: run the guest TLS client stack on the host against a real
 * HTTPS server, with OpenSSL allocations served by the same bump arena the
 * freestanding guest uses. Prints HTTP status + arena high-water. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include "tls_client.h"

void host_net_set_fd(int fd);
size_t arena_hw(void);
size_t arena_size(void);
int arena_fails(void);

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 18443;
    const char *ca_path = argc > 2 ? argv[2] : "tls_cert.pem";
    FILE *f = fopen(ca_path, "rb");
    if (!f) { perror("ca"); return 2; }
    static char ca[65536];
    size_t calen = fread(ca, 1, sizeof(ca) - 1, f);
    fclose(f);
    ca[calen] = 0;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {0};
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    sa.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { perror("connect"); return 2; }
    struct timeval tv = {5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    host_net_set_fd(fd);

    net_conn_t c;
    memset(&c, 0, sizeof(c));
    static char body[8192], err[256];
    size_t blen = 0;
    int st = tls_http_get(&c, "localhost", ca, calen, true, "localhost", "/",
                          body, sizeof(body), &blen, err, sizeof(err));
    printf("HOSTPROBE status=%d blen=%zu err=%s\n", st, blen, err[0] ? err : "-");
    printf("HOSTPROBE body[:120]=%.120s\n", body);
    printf("HOSTPROBE arena hw=%zu size=%zu fails=%d\n", arena_hw(), arena_size(), arena_fails());
    close(fd);
    return st == 200 ? 0 : 1;
}
