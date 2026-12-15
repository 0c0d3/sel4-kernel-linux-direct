/*
 * wl_proto.h -- minimal Wayland wire-format helpers (no libwayland).
 *
 * The Wayland protocol is a stream of messages:
 *   u32 object_id, u16 opcode, u16 size (size includes this 8-byte header),
 * followed by the arguments (u32/i32/string/array/object/new_id/fd).
 * Strings and arrays are u32 length + bytes padded to a 4-byte boundary.
 * File descriptors travel out-of-band as SCM_RIGHTS ancillary data on the
 * unix socket; the fd argument in the payload is only a placeholder.
 *
 * Used by both the compositor (server side) and wl_demo (client side) in
 * Track G so the two ends share one definition of the wire format.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WL_PROTO_H
#define WL_PROTO_H

#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>

#define WL_MSG_MAX 4096

struct wl_enc {
    unsigned char b[WL_MSG_MAX];
    size_t n;
};

static inline void enc_init(struct wl_enc *e, uint32_t obj, uint16_t op)
{
    e->n = 8;
    memset(e->b, 0, 8);
    memcpy(e->b, &obj, 4);
    memcpy(e->b + 4, &op, 2);
}

static inline void enc_u32(struct wl_enc *e, uint32_t v)
{
    if (e->n + 4 > sizeof(e->b)) return;
    memcpy(e->b + e->n, &v, 4);
    e->n += 4;
}

static inline void enc_i32(struct wl_enc *e, int32_t v) { enc_u32(e, (uint32_t)v); }

static inline void enc_str(struct wl_enc *e, const char *s)
{
    uint32_t len = (uint32_t)strlen(s) + 1;
    enc_u32(e, len);
    size_t pad = (4 - (len & 3)) & 3;
    if (e->n + len + pad > sizeof(e->b)) return;
    memcpy(e->b + e->n, s, len);
    memset(e->b + e->n + len, 0, pad);
    e->n += len + pad;
}

static inline void enc_fd(struct wl_enc *e, int fd) { enc_i32(e, fd); }

static inline void enc_finish(struct wl_enc *e)
{
    uint16_t size = (uint16_t)e->n;
    memcpy(e->b + 6, &size, 2);
}

/* Send one message; fd >= 0 is attached as SCM_RIGHTS. Returns bytes or -errno. */
static inline long wl_send(int sock, struct wl_enc *e, int fd)
{
    enc_finish(e);
    struct iovec iov = { e->b, e->n };
    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    unsigned char cbuf[CMSG_SPACE(sizeof(int))];
    if (fd >= 0) {
        memset(cbuf, 0, sizeof(cbuf));
        mh.msg_control = cbuf;
        mh.msg_controllen = sizeof(cbuf);
        struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type = SCM_RIGHTS;
        cm->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cm), &fd, sizeof(int));
    }
    long r = sendmsg(sock, &mh, MSG_NOSIGNAL);
    if (r < 0) return -errno;
    return r;
}

/* Receive one message (header + payload) and one optional fd. */
struct wl_msg {
    uint32_t obj;
    uint16_t op;
    uint16_t len;
    unsigned char payload[WL_MSG_MAX];
    size_t plen;
    int fd;
};

static inline long wl_recv(int sock, struct wl_msg *m)
{
    /* Single recvmsg per read: SCM_RIGHTS ancillary is tied to the first
       byte of its message, so a plain recv() of the header would discard a
       pending fd.  Messages are buffered so coalesced sends are split back
       into individual messages. */
    static unsigned char pend[8192];
    static size_t pend_len, pend_off;
    static int pend_fd = -1;
    for (;;) {
        if (pend_len - pend_off >= 8) {
            uint16_t len;
            memcpy(&len, pend + pend_off + 6, 2);
            if (len >= 8 && pend_len - pend_off >= len) {
                memcpy(&m->obj, pend + pend_off, 4);
                memcpy(&m->op, pend + pend_off + 4, 2);
                m->len = len;
                m->plen = len - 8;
                if (m->plen > sizeof(m->payload)) m->plen = sizeof(m->payload);
                memcpy(m->payload, pend + pend_off + 8, m->plen);
                m->fd = pend_fd;
                pend_fd = -1;
                pend_off += len;
                return (long)len;
            }
        }
        if (pend_off && pend_off == pend_len) { pend_off = pend_len = 0; }
        if (pend_len == sizeof(pend)) { pend_off = pend_len = 0; }
        struct iovec iov = { pend + pend_len, sizeof(pend) - pend_len };
        struct msghdr mh;
        memset(&mh, 0, sizeof(mh));
        mh.msg_iov = &iov;
        mh.msg_iovlen = 1;
        unsigned char cbuf[CMSG_SPACE(sizeof(int))];
        mh.msg_control = cbuf;
        mh.msg_controllen = sizeof(cbuf);
        ssize_t r = recvmsg(sock, &mh, MSG_DONTWAIT);
        if (r < 0) return -errno;
        if (r == 0) return 0;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm))
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS)
                memcpy(&pend_fd, CMSG_DATA(cm), sizeof(int));
        pend_len += (size_t)r;
    }
}

struct wl_dec {
    const unsigned char *p;
    size_t n, off;
};

static inline void dec_init(struct wl_dec *d, const struct wl_msg *m)
{
    d->p = m->payload;
    d->n = m->plen;
    d->off = 0;
}

static inline uint32_t dec_u32(struct wl_dec *d)
{
    uint32_t v = 0;
    if (d->off + 4 <= d->n) memcpy(&v, d->p + d->off, 4);
    d->off += 4;
    return v;
}
static inline int32_t dec_i32(struct wl_dec *d) { return (int32_t)dec_u32(d); }
static inline const char *dec_str(struct wl_dec *d)
{
    uint32_t len = dec_u32(d);
    const char *s = (const char *)(d->p + d->off);
    d->off += ((size_t)len + 3) & ~3u;
    if (d->off > d->n) return "";
    return s;
}

#endif /* WL_PROTO_H */
