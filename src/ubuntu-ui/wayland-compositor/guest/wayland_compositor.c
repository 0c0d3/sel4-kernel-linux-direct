/*
 * wayland_compositor.c -- minimal Wayland compositor for Track G.
 *
 * Runs as a normal static Linux guest process on pristine seL4 via the
 * F2 dispatcher personality (the dispatcher is the seL4 root task).  It
 * speaks a documented subset of the Wayland protocol over an AF_UNIX
 * stream socket implemented by the dispatcher, and presents client
 * buffers on the emulated /dev/fb0 (virtio-gpu, framebuffer 1024x768x32)
 * through the existing FBIOPAN_DISPLAY flush path.
 *
 * Protocol subset (server side):
 *   wl_display: sync (wl_callback.done), get_registry
 *   wl_registry: bind -> wl_compositor, wl_shm, xdg_wm_base, wl_seat
 *   wl_compositor: create_surface
 *   wl_surface: attach, commit, frame (immediate done), damage (ignored)
 *   wl_shm: create_pool; wl_shm_pool: create_buffer; wl_buffer: destroy
 *   xdg_wm_base: get_xdg_surface, pong; xdg_surface: get_toplevel,
 *     ack_configure; xdg_toplevel: set_title (logged)
 *   wl_seat: get_keyboard; wl_keyboard: release
 *
 * Keymap: no xkb keymap is sent (the guest has no xkb data); the key
 * events carry evdev keycodes derived from the dispatcher's PS/2-to-ASCII
 * translation on stdin.  wl_demo tolerates the missing keymap; a real
 * toolkit would not (documented in RESULT.md).
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <sched.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <linux/fb.h>

#include "wl_proto.h"

#define FB_PATH "/dev/fb0"
#define SOCK_PATH "/tmp/wayland-0"
#define MAX_OBJ 256
#define MAX_BUFS 8
#define MAX_POOLS 2
#define WIN_X 192
#define WIN_Y 144

enum obj_type {
    OBJ_NONE = 0, OBJ_REGISTRY, OBJ_COMPOSITOR, OBJ_SURFACE, OBJ_SHM, OBJ_POOL,
    OBJ_BUFFER, OBJ_XDG_WM_BASE, OBJ_XDG_SURFACE, OBJ_XDG_TOPLEVEL, OBJ_SEAT,
    OBJ_KEYBOARD, OBJ_CALLBACK
};

static struct { int type; int idx; } objs[MAX_OBJ];
static uint32_t serial = 1;

static struct pool { int fd; int32_t size; void *map; } pools[MAX_POOLS];
static int npools;
static struct buffer { int pool; int32_t offset, w, h, stride; uint32_t format; int used; } bufs[MAX_BUFS];
static int nbufs;

static struct surface {
    int id;
    int pending_buf;     /* buffer index or -1 */
    int cur_buf;
    int configured, acked, mapped;
} surf;
static int keyboard_id, seat_id;
static int have_client;
static int client_fd = -1;

static int fb_fd = -1;
static uint32_t *fbmem;
static size_t fb_len, fb_stride;
static uint32_t FBW, FBH;
static int pan_warned;
static int hosttest; /* WL_HOSTTEST=1: no /dev/fb0 (development on the host) */
static uint32_t *hostshad;

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* ---------------- framebuffer ---------------- */
static int fb_open(void)
{
    hosttest = getenv("WL_HOSTTEST") != 0;
    if (hosttest) {
        FBW = 1024; FBH = 768; fb_stride = 4096; fb_len = fb_stride * FBH;
        hostshad = calloc(1, fb_len);
        fbmem = hostshad;
        printf("COMPOSITOR: host test mode (no fb0), %ux%u\n", FBW, FBH);
        return 0;
    }
    fb_fd = open(FB_PATH, O_RDWR);
    if (fb_fd < 0) { perror("open " FB_PATH); return -1; }
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) < 0) { perror("FBIOGET_VSCREENINFO"); return -1; }
    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) < 0) { perror("FBIOGET_FSCREENINFO"); return -1; }
    FBW = var.xres; FBH = var.yres;
    fb_stride = fix.line_length;
    fb_len = (size_t)fix.line_length * var.yres;
    fbmem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fbmem == MAP_FAILED) { perror("mmap fb0"); return -1; }
    printf("COMPOSITOR: fb0 %ux%u bpp=%u stride=%zu\n", FBW, FBH, var.bits_per_pixel, fb_stride);
    return 0;
}

static void fb_present(void)
{
    if (hosttest) {
        const char *out = getenv("WL_HOSTTEST_FRAME");
        if (!out) out = "/tmp/wl-frame.ppm";
        FILE *f = fopen(out, "wb");
        if (f) {
            fprintf(f, "P6\n%u %u\n255\n", FBW, FBH);
            for (uint32_t y = 0; y < FBH; y++)
                for (uint32_t x = 0; x < FBW; x++) {
                    uint32_t p = hostshad[(size_t)y * (fb_stride / 4) + x];
                    unsigned char rgb[3] = { (unsigned char)(p >> 16), (unsigned char)(p >> 8), (unsigned char)p };
                    fwrite(rgb, 1, 3, f);
                }
            fclose(f);
        }
        return;
    }
    struct fb_var_screeninfo v;
    memset(&v, 0, sizeof(v));
    v.xres = FBW; v.yres = FBH; v.xoffset = 0; v.yoffset = 0;
    if (ioctl(fb_fd, FBIOPAN_DISPLAY, &v) != 0 && !pan_warned) {
        pan_warned = 1;
        perror("FBIOPAN_DISPLAY");
    }
}

static void put_px(int x, int y, uint32_t rgb)
{
    if (x < 0 || y < 0 || (uint32_t)x >= FBW || (uint32_t)y >= FBH) return;
    fbmem[(size_t)y * (fb_stride / 4) + (size_t)x] = rgb;
}

static void draw_desktop(void)
{
    for (uint32_t y = 0; y < FBH; y++) {
        uint32_t t = y * 0x30u / FBH;
        uint32_t c = 0x00101820u + (t << 8) + t;
        for (uint32_t x = 0; x < FBW; x++) put_px((int)x, (int)y, c);
    }
    /* window frame around the client area */
    for (int y = WIN_Y - 24; y < WIN_Y; y++)
        for (int x = WIN_X - 4; x < WIN_X + 644; x++) put_px(x, y, 0x00204060);
    for (int y = WIN_Y - 24; y < WIN_Y + 484; y++) {
        put_px(WIN_X - 4, y, 0x00204060); put_px(WIN_X - 3, y, 0x00204060);
        put_px(WIN_X + 642, y, 0x00204060); put_px(WIN_X + 643, y, 0x00204060);
    }
    for (int y = WIN_Y + 480; y < WIN_Y + 484; y++)
        for (int x = WIN_X - 4; x < WIN_X + 644; x++) put_px(x, y, 0x00204060);
    /* title bar accents */
    for (int x = WIN_X + 8; x < WIN_X + 632; x++) put_px(x, WIN_Y - 16, 0x00306090);
    fb_present();
}

static void composite(void)
{
    if (surf.cur_buf < 0) return;
    struct buffer *b = &bufs[surf.cur_buf];
    struct pool *pl = &pools[b->pool];
    if (!pl->map || pl->map == MAP_FAILED) return;
    const uint8_t *src = (const uint8_t *)pl->map + b->offset;
    int ox = WIN_X, oy = WIN_Y;
    for (int y = 0; y < b->h; y++) {
        const uint32_t *row = (const uint32_t *)(src + (size_t)y * b->stride);
        for (int x = 0; x < b->w; x++) {
            uint32_t p = row[x];
            uint32_t a = (b->format == 0) ? (p >> 24) & 0xff : 0xff;
            int dx = ox + x, dy = oy + y;
            if (a == 0xff) { put_px(dx, dy, p & 0xffffff); }
            else if (a) {
                uint32_t d = fbmem[(size_t)dy * (fb_stride / 4) + (size_t)dx];
                uint32_t r = (((p >> 16) & 0xff) * a + ((d >> 16) & 0xff) * (255 - a)) / 255;
                uint32_t g = (((p >> 8) & 0xff) * a + ((d >> 8) & 0xff) * (255 - a)) / 255;
                uint32_t bb = ((p & 0xff) * a + (d & 0xff) * (255 - a)) / 255;
                put_px(dx, dy, (r << 16) | (g << 8) | bb);
            }
        }
    }
    fb_present();
    printf("COMPOSITOR: presented buffer %d (%dx%d)\n", surf.cur_buf, b->w, b->h);
}

/* ---------------- wayland server ---------------- */
static void send_msg(uint32_t obj, uint16_t op, struct wl_enc *e, int fd)
{
    if (client_fd < 0) return;
    long r = wl_send(client_fd, e, fd);
    if (r < 0) printf("COMPOSITOR: send obj=%u op=%u failed %ld\n", obj, op, r);
}

static void send_global(uint32_t name, const char *iface, uint32_t version)
{
    struct wl_enc e;
    enc_init(&e, 2 /*registry object id (client's)*/, 0 /*global*/);
    enc_u32(&e, name);
    enc_str(&e, iface);
    enc_u32(&e, version);
    send_msg(2, 0, &e, -1);
}

static void send_configure(void)
{
    if (objs[surf.id].type != OBJ_SURFACE) return;
    /* find xdg_surface / xdg_toplevel ids of this client */
    int xs = -1, xt = -1;
    for (int i = 2; i < MAX_OBJ; i++) {
        if (objs[i].type == OBJ_XDG_SURFACE) xs = i;
        if (objs[i].type == OBJ_XDG_TOPLEVEL) xt = i;
    }
    if (xt > 0) {
        struct wl_enc e;
        enc_init(&e, (uint32_t)xt, 0 /*configure*/);
        enc_i32(&e, 0);  /* width */
        enc_i32(&e, 0);  /* height */
        enc_u32(&e, 0);  /* states array: empty */
        send_msg((uint32_t)xt, 0, &e, -1);
    }
    if (xs > 0) {
        struct wl_enc e;
        enc_init(&e, (uint32_t)xs, 0 /*configure*/);
        enc_u32(&e, serial++);
        send_msg((uint32_t)xs, 0, &e, -1);
        printf("COMPOSITOR: xdg_surface.configure serial=%u\n", serial - 1);
    }
}

static void send_key(uint32_t keycode, uint32_t state)
{
    if (keyboard_id <= 0) return;
    struct wl_enc e;
    enc_init(&e, (uint32_t)keyboard_id, 3 /*key*/);
    enc_u32(&e, serial++);
    enc_u32(&e, now_ms());
    enc_u32(&e, keycode);
    enc_u32(&e, state);
    send_msg((uint32_t)keyboard_id, 3, &e, -1);
}

static void send_keyboard_enter(void)
{
    if (keyboard_id <= 0 || surf.id <= 0) return;
    struct wl_enc e;
    enc_init(&e, (uint32_t)keyboard_id, 1 /*enter*/);
    enc_u32(&e, serial++);
    enc_u32(&e, (uint32_t)surf.id);
    enc_u32(&e, 0); /* keys array: empty */
    send_msg((uint32_t)keyboard_id, 1, &e, -1);
}

static int evdev_for_char(unsigned char c)
{
    static const int letters[26] = {
        30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50,
        49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44 };
    if (c >= 'a' && c <= 'z') return letters[c - 'a'];
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '1' && c <= '9') return 2 + (c - '1');
    if (c == '0') return 11;
    if (c == ' ') return 57;
    if (c == '\n' || c == '\r') return 28;
    if (c == 0x1b) return 1;
    if (c == 0x7f || c == 8) return 14;
    if (c == '\t') return 15;
    return -1;
}

static void feed_keyboard_bytes(const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++) {
        int code = -1;
        if (b[i] == 0x1b && i + 2 < n && b[i + 1] == '[') {
            switch (b[i + 2]) {
            case 'A': code = 103; break; /* up */
            case 'B': code = 108; break; /* down */
            case 'C': code = 106; break; /* right */
            case 'D': code = 105; break; /* left */
            }
            if (code > 0) { send_key((uint32_t)code, 1); send_key((uint32_t)code, 0); i += 2; continue; }
        }
        code = evdev_for_char(b[i]);
        if (code < 0) continue;
        send_key((uint32_t)code, 1);
        send_key((uint32_t)code, 0);
        printf("COMPOSITOR: key byte=0x%02x evdev=%d\n", b[i], code);
    }
}

static int buffer_obj_id;
static uint32_t objs_buffer_id(void) { return (uint32_t)buffer_obj_id; }

static void handle_commit(void)
{
    if (surf.pending_buf >= 0) { surf.cur_buf = surf.pending_buf; surf.pending_buf = -1; }
    if (!surf.configured) {
        surf.configured = 1;
        send_configure();
        return;
    }
    if (surf.acked && surf.cur_buf >= 0) {
        composite();
        if (!surf.mapped) { surf.mapped = 1; send_keyboard_enter(); }
        /* release the buffer back to the client */
        struct wl_enc e;
        enc_init(&e, objs_buffer_id(), 0 /*release*/);
        send_msg(objs_buffer_id(), 0, &e, -1);
    }
}

static void dispatch(struct wl_msg *m)
{
    struct wl_dec d;
    dec_init(&d, m);
    if (m->obj == 1) { /* wl_display */
        if (m->op == 0) { /* sync */
            uint32_t id = dec_u32(&d);
            objs[id].type = OBJ_CALLBACK;
            struct wl_enc e;
            enc_init(&e, id, 0 /*done*/);
            enc_u32(&e, serial++);
            send_msg(id, 0, &e, -1);
        } else if (m->op == 1) { /* get_registry */
            uint32_t id = dec_u32(&d);
            objs[id].type = OBJ_REGISTRY;
            send_global(1, "wl_compositor", 4);
            send_global(2, "wl_shm", 1);
            send_global(3, "xdg_wm_base", 1);
            send_global(4, "wl_seat", 4);
        }
        return;
    }
    if (m->obj >= MAX_OBJ) return;
    int type = objs[m->obj].type;
    switch (type) {
    case OBJ_REGISTRY: {
        if (m->op == 0) { /* bind */
            uint32_t name = dec_u32(&d);
            const char *iface = dec_str(&d);
            uint32_t ver = dec_u32(&d);
            uint32_t nid = dec_u32(&d);
            (void)ver;
            if (!strcmp(iface, "wl_compositor")) objs[nid].type = OBJ_COMPOSITOR;
            else if (!strcmp(iface, "wl_shm")) {
                objs[nid].type = OBJ_SHM;
                struct wl_enc e;
                enc_init(&e, nid, 0 /*format*/);
                enc_u32(&e, 0); /* ARGB8888 */
                send_msg(nid, 0, &e, -1);
                enc_init(&e, nid, 0);
                enc_u32(&e, 1); /* XRGB8888 */
                send_msg(nid, 0, &e, -1);
            } else if (!strcmp(iface, "xdg_wm_base")) objs[nid].type = OBJ_XDG_WM_BASE;
            else if (!strcmp(iface, "wl_seat")) {
                objs[nid].type = OBJ_SEAT;
                seat_id = (int)nid;
                struct wl_enc e;
                enc_init(&e, nid, 0 /*capabilities*/);
                enc_u32(&e, 2); /* WL_SEAT_CAPABILITY_KEYBOARD */
                send_msg(nid, 0, &e, -1);
                enc_init(&e, nid, 1 /*name*/);
                enc_str(&e, "seL4-ps2");
                send_msg(nid, 1, &e, -1);
            }
            printf("COMPOSITOR: bind name=%u iface=%s -> id=%u\n", name, iface, nid);
        }
        break;
    }
    case OBJ_COMPOSITOR:
        if (m->op == 0) { /* create_surface */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = OBJ_SURFACE;
            surf.id = (int)nid;
            printf("COMPOSITOR: wl_surface id=%u created\n", nid);
        }
        break;
    case OBJ_SURFACE:
        if (m->op == 1) { /* attach */
            uint32_t bid = dec_u32(&d);
            dec_i32(&d); dec_i32(&d);
            surf.pending_buf = bid ? (int)objs[bid].idx : -1;
        } else if (m->op == 3) { /* frame */
            uint32_t cid = dec_u32(&d);
            objs[cid].type = OBJ_CALLBACK;
            struct wl_enc e;
            enc_init(&e, cid, 0);
            enc_u32(&e, serial++);
            send_msg(cid, 0, &e, -1);
        } else if (m->op == 6) { /* commit */
            handle_commit();
        }
        break;
    case OBJ_SHM:
        if (m->op == 0) { /* create_pool(fd, size) */
            uint32_t nid = dec_u32(&d);
            dec_i32(&d); /* fd placeholder; the real fd is SCM_RIGHTS ancillary */
            int32_t size = dec_i32(&d);
            int fd = m->fd;
            if (npools < MAX_POOLS) {
                pools[npools].fd = fd;
                pools[npools].size = size;
                pools[npools].map = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
                printf("COMPOSITOR: shm pool id=%u fd=%d size=%d map=%p\n", nid, fd, size, pools[npools].map);
                objs[nid].type = OBJ_POOL;
                objs[nid].idx = npools++;
            }
        }
        break;
    case OBJ_POOL:
        if (m->op == 0) { /* create_buffer */
            uint32_t nid = dec_u32(&d);
            int32_t off = dec_i32(&d), w = dec_i32(&d), h = dec_i32(&d), stride = dec_i32(&d);
            uint32_t fmt = dec_u32(&d);
            if (nbufs < MAX_BUFS) {
                bufs[nbufs].pool = objs[m->obj].idx;
                bufs[nbufs].offset = off; bufs[nbufs].w = w; bufs[nbufs].h = h;
                bufs[nbufs].stride = stride; bufs[nbufs].format = fmt; bufs[nbufs].used = 1;
                objs[nid].type = OBJ_BUFFER;
                objs[nid].idx = nbufs;
                buffer_obj_id = (int)nid;
                printf("COMPOSITOR: wl_buffer id=%u %dx%d stride=%d fmt=%u\n", nid, w, h, stride, fmt);
                nbufs++;
            }
        }
        break;
    case OBJ_XDG_WM_BASE:
        if (m->op == 2) { /* get_xdg_surface */
            uint32_t nid = dec_u32(&d);
            dec_u32(&d); /* surface */
            objs[nid].type = OBJ_XDG_SURFACE;
        } else if (m->op == 3) { /* pong */
            dec_u32(&d);
        }
        break;
    case OBJ_XDG_SURFACE:
        if (m->op == 1) { /* get_toplevel */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = OBJ_XDG_TOPLEVEL;
        } else if (m->op == 4) { /* ack_configure */
            surf.acked = 1;
            printf("COMPOSITOR: ack_configure\n");
        }
        break;
    case OBJ_XDG_TOPLEVEL:
        if (m->op == 2) { /* set_title */
            const char *t = dec_str(&d);
            printf("COMPOSITOR: toplevel title=\"%s\"\n", t);
        }
        break;
    case OBJ_SEAT:
        if (m->op == 1) { /* get_keyboard */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = OBJ_KEYBOARD;
            keyboard_id = (int)nid;
            printf("COMPOSITOR: wl_keyboard id=%u\n", nid);
            if (surf.mapped) send_keyboard_enter();
        }
        break;
    case OBJ_KEYBOARD:
        if (m->op == 0) keyboard_id = 0;
        break;
    case OBJ_BUFFER:
        if (m->op == 0) {
            for (int i = 0; i < nbufs; i++) if (objs[m->obj].idx == i) bufs[i].used = 0;
        }
        break;
    default:
        break;
    }
}

static int setup_socket(void)
{
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) { perror("socket"); return -1; }
    unlink(SOCK_PATH); /* stale host socket file; the guest has no socket fs entry */
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, SOCK_PATH, sizeof(sa.sun_path) - 1);
    if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) { perror("bind"); return -1; }
    if (listen(s, 4) < 0) { perror("listen"); return -1; }
    int fl = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, fl | O_NONBLOCK);
    printf("COMPOSITOR: listening on %s\n", SOCK_PATH);
    return s;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("COMPOSITOR: minimal Wayland compositor on seL4+F2 (guest)\n");
    if (fb_open() < 0) return 1;
    draw_desktop();
    int ls = setup_socket();
    if (ls < 0) return 1;
    int fl = fcntl(0, F_GETFL, 0);
    fcntl(0, F_SETFL, fl | O_NONBLOCK);
    surf.pending_buf = -1;
    surf.cur_buf = -1;
    for (int i = 0; i < MAX_OBJ; i++) objs[i].type = OBJ_NONE;
    for (;;) {
        struct pollfd pfd[3];
        int n = 0;
        pfd[n].fd = ls; pfd[n].events = POLLIN; pfd[n].revents = 0; n++;
        if (client_fd >= 0) { pfd[n].fd = client_fd; pfd[n].events = POLLIN; pfd[n].revents = 0; n++; }
        pfd[n].fd = 0; pfd[n].events = POLLIN; pfd[n].revents = 0; n++;
        int pr = poll(pfd, (nfds_t)n, 0);
        if (pr > 0) {
            if (pfd[0].revents & POLLIN) {
                int c = accept(ls, NULL, NULL);
                if (c >= 0) { client_fd = c; have_client = 1; printf("COMPOSITOR: client connected fd=%d\n", c); }
            }
            if (client_fd >= 0 && (pfd[1].revents & POLLIN)) {
                for (;;) {
                    struct wl_msg m;
                    long r = wl_recv(client_fd, &m);
                    if (r == -EAGAIN) break;
                    if (r <= 0) { printf("COMPOSITOR: client disconnected\n"); close(client_fd); client_fd = -1; break; }
                    dispatch(&m);
                }
            }
            if (pfd[n - 1].revents & POLLIN) {
                unsigned char kb[64];
                ssize_t r = read(0, kb, sizeof(kb));
                if (r > 0) feed_keyboard_bytes(kb, (int)r);
            }
        }
        sched_yield();
    }
    return 0;
}
