/* marclient.c - minimal Marionette client running inside the seL4 guest.
 *
 * Speaks the Marionette v3 wire protocol ("<len>:<json>", command packets
 * [0,id,name,params], responses [1,id,error,result]) over a TCP connection to
 * Firefox's LoopbackOnly server socket, drives one session
 * (NewSession -> Navigate -> TakeScreenshot) and prints the PNG as base64
 * between markers so the serial log carries it out of the guest.
 *
 * Build (host): gcc -O2 -static -o marclient marclient.c
 * Run  (guest): marclient [url]
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#define MAXPKT (16 * 1024 * 1024)

static int g_sock;

static int send_all(const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(g_sock, buf + off, len - off);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            perror("write");
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

static int send_packet(const char *json)
{
    char hdr[32];
    size_t n = strlen(json);
    snprintf(hdr, sizeof(hdr), "%zu:", n);
    if (send_all(hdr, strlen(hdr))) return -1;
    return send_all(json, n);
}

/* Read one "<len>:<json>" packet into buf. Returns length or -1. */
static long recv_packet(char *buf, size_t cap)
{
    size_t got = 0;
    long len = -1;
    while (1) {
        if (len < 0) {
            char *colon = memchr(buf, ':', got);
            if (colon) {
                *colon = 0;
                len = atol(buf);
                if (len <= 0 || (size_t)len >= cap) {
                    fprintf(stderr, "marclient: bad packet length %ld\n", len);
                    return -1;
                }
                size_t head = (size_t)(colon - buf) + 1;
                memmove(buf, buf + head, got - head);
                got -= head;
            }
        }
        if (len >= 0 && got >= (size_t)len) {
            buf[len] = 0;
            return len;
        }
        if (got >= cap - 1) {
            fprintf(stderr, "marclient: packet overflow\n");
            return -1;
        }
        ssize_t n = read(g_sock, buf + got, cap - 1 - got);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            fprintf(stderr, "marclient: read %zd errno=%d\n", n, errno);
            return -1;
        }
        got += (size_t)n;
    }
}

static const char *skip_value(const char *p);

/* Send command [0,id,name,params] and wait for the matching response.
 * On success the raw response is in resp; *is_error is set when the error
 * element is not null. */
static int command(int id, const char *name, const char *params, char *resp,
                   size_t cap, int *is_error)
{
    char pkt[4096];
    snprintf(pkt, sizeof(pkt), "[0,%d,\"%s\",%s]", id, name, params);
    printf("marclient> %s\n", pkt);
    fflush(stdout);
    if (send_packet(pkt)) return -1;
    for (;;) {
        long n = recv_packet(resp, cap);
        if (n < 0) return -1;
        printf("marclient< %ld head=%.160s\n", n, resp);
        fflush(stdout);
        /* response: [1,<id>,<error>,<result>] */
        int type = -1, rid = -1;
        if (sscanf(resp, "[%d,%d", &type, &rid) != 2) continue;
        if (type != 1 || rid != id) continue;
        const char *p = resp + 1;
        p = skip_value(p); if (*p != ',') continue; p++;  /* type */
        p = skip_value(p); if (*p != ',') continue; p++;  /* id   */
        while (*p == ' ') p++;
        *is_error = strncmp(p, "null", 4) != 0;
        return 0;
    }
}

/* Parse a JSON string value starting at p ('"'), unescaping into out. */
static const char *result_str(const char *p, char *out, size_t cap)
{
    if (*p != '"') return NULL;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 2 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': out[o++] = '\n'; break;
            case 't': out[o++] = '\t'; break;
            case 'r': out[o++] = '\r'; break;
            case 'u': {
                unsigned v = (unsigned)strtoul(p + 1, NULL, 16);
                p += 4;
                out[o++] = (char)(v < 0x80 ? v : '?');
                break;
            }
            default: out[o++] = *p;
            }
            p++;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    return out;
}

/* Skip a JSON value starting at *pp (string, number, object, array, literal). */
static const char *skip_value(const char *p)
{
    while (*p == ' ') p++;
    if (*p == '"') {
        p++;
        while (*p) {
            if (*p == '\\' && p[1]) { p += 2; continue; }
            if (*p == '"') return p + 1;
            p++;
        }
        return p;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = open == '{' ? '}' : ']';
        int depth = 0;
        do {
            if (*p == '\\' && p[1]) { p += 2; continue; }
            if (*p == '"') { p = skip_value(p); continue; }
            if (*p == open) depth++;
            else if (*p == close) depth--;
            if (!*p) break;
            p++;
        } while (depth > 0 && *p);
        return p;
    }
    while (*p && *p != ',' && *p != ']' && *p != '}') p++;
    return p;
}

/* Return pointer to the result element of [1,id,error,result] (or NULL). */
static const char *result_elem(const char *resp)
{
    const char *p = resp;
    if (*p++ != '[') return NULL;
    p = skip_value(p);            /* type */
    if (*p != ',') return NULL;
    p = skip_value(p + 1);        /* id */
    if (*p != ',') return NULL;
    p = skip_value(p + 1);        /* error */
    if (*p != ',') return NULL;
    return p + 1;                /* result */
}

static int wait_port(int secs)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(2828);
    sa.sin_addr.s_addr = htonl(0x7f000001);
    for (int i = 0; i < secs * 4; i++) {
        int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0) { usleep(250000); continue; }
        if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) == 0) return s;
        close(s);
        usleep(250000);
    }
    return -1;
}

int main(int argc, char **argv)
{
    const char *url = "file:///tmp/page.html";
    int windowless = 0, no_nav = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--windowless")) windowless = 1;
        else if (!strcmp(argv[i], "--no-navigate")) no_nav = 1;
        else url = argv[i];
    }
    static char resp[MAXPKT];
    static char png[MAXPKT];
    int is_err = 0;

    printf("marclient: waiting for Firefox Marionette on 127.0.0.1:2828\n");
    fflush(stdout);
    g_sock = wait_port(900);
    if (g_sock < 0) { printf("marclient: connect timeout\n"); return 1; }

    if (recv_packet(resp, sizeof(resp)) < 0) return 1;
    printf("marclient: hello %s\n", resp);

    const char *ns = windowless ? "{\"moz:windowless\":true}" : "{}";
    if (command(1, "WebDriver:NewSession", ns, resp, sizeof(resp), &is_err)) return 1;
    if (is_err) { printf("marclient: NewSession error: %s\n", resp); return 1; }

    if (!no_nav) {
        char params[2048];
        snprintf(params, sizeof(params), "{\"url\":\"%s\"}", url);
        if (command(2, "WebDriver:Navigate", params, resp, sizeof(resp), &is_err)) return 1;
        if (is_err) printf("marclient: Navigate error (continuing)\n");
    }

    if (command(3, "WebDriver:TakeScreenshot", "{\"full\":false}", resp, sizeof(resp), &is_err)) return 1;
    if (is_err) {
        printf("marclient: TakeScreenshot error: %.400s\n", resp);
    } else {
        const char *r = result_elem(resp);
        const char *b64 = r ? result_str(r, png, sizeof(png)) : NULL;
        if (!b64) { printf("marclient: no base64 result: %.160s\n", r ? r : resp); }
        else {
            printf("MAR_PNG_B64_LEN %zu\n", strlen(b64));
            printf("MAR_PNG_BEGIN\n%s\nMAR_PNG_END\n", b64);
        }
        fflush(stdout);
    }

    command(4, "Marionette:Quit", "{\"flags\":[\"eForceQuit\"]}", resp, sizeof(resp), &is_err);
    printf("marclient: done quit_err=%d\n", is_err);
    return 0;
}
