/*
 * desktop_compositor.c -- generic Wayland compositor for the seL4 ff-desktop
 * track.  No libwayland: the wire format is implemented here.
 *
 * Server side of the core protocol plus xdg-shell, enough for GDK/GTK3's
 * Wayland backend to map a real toplevel window:
 *   wl_display, wl_registry, wl_callback, wl_compositor, wl_surface,
 *   wl_region, wl_shm, wl_shm_pool, wl_buffer, wl_output, wl_seat,
 *   wl_keyboard, xdg_wm_base, xdg_positioner, xdg_surface, xdg_toplevel.
 *
 * Presentation: /dev/fb0 (virtio-gpu userspace driver in the root task) in
 * the guest; a PPM shadow buffer on the host (WL_HOSTTEST=1) so the protocol
 * can be debugged without burning boots.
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
#include <sys/un.h>
#include <linux/fb.h>

#include "wl_proto.h"

#define FB_PATH "/dev/fb0"
#ifndef SOCK_PATH
#define SOCK_PATH "/tmp/wayland-0"
#endif

#define MAX_OBJ 1024
#define MAX_POOLS 8
#define MAX_BUFS 32
#define MAX_SURF 8

/* interface object types */
enum {
    T_NONE = 0, T_REGISTRY, T_COMPOSITOR, T_SURFACE, T_REGION, T_SHM, T_POOL,
    T_BUFFER, T_CALLBACK, T_OUTPUT, T_SEAT, T_POINTER, T_KEYBOARD,
    T_XDG_BASE, T_XDG_POS, T_XDG_SURF, T_XDG_TOP, T_XDG_POPUP,
    T_DATA_MGR, T_DATA_SOURCE, T_DATA_DEVICE
};

struct obj { int type; int idx; };

static struct obj objs[MAX_OBJ];

/* ---- globals ---- */
struct output { uint32_t id; int sent; };
static struct output outputs[MAX_SURF];
static int noutputs;
static uint32_t seat_id, keyboard_id, pointer_id;
static uint32_t xdg_base_id;
static int kb_entered_surface = -1;

/* ---- shm ---- */
static struct pool { int fd; int32_t size; void *map; } pools[MAX_POOLS];
static int npools;
static struct buffer {
    int pool; int32_t offset, w, h, stride; uint32_t format; int busy; int surface;
} bufs[MAX_BUFS];
static int nbufs;

/* ---- surfaces ---- */
static struct surface {
    uint32_t id;
    int pending_buf;      /* buffer index or -1 */
    int cur_buf;
    int configured, acked, mapped;
    uint32_t xdg_surf, xdg_top;
    uint32_t frame_cb;    /* callback requested for the next frame */
    int32_t x, y, w, h;
    char title[128], app_id[128];
} surfs[MAX_SURF];
static int nsurfs;
static int focused = -1;   /* surface index */

/* ---- framebuffer ---- */
static int fb_fd = -1;
static uint32_t *fbmem;
static size_t fb_len, fb_stride;
static uint32_t FBW, FBH;
static int hosttest;
static uint32_t *scene;    /* ARGB shadow, fb_stride/4 per row */
static uint32_t serial = 1;
static int pan_warned;
static int client_fd = -1;
static int verbose = 1;

/* fds received via SCM_RIGHTS, in stream order (libwayland attaches them to
   the first byte of a sendmsg batch, not necessarily to the message that
   declares the fd argument, so they are consumed in order by take_fd()). */
static int fdq[64];
static int fdq_n, fdq_head;
static int take_fd(void)
{
    if (fdq_head >= fdq_n) return -1;
    return fdq[fdq_head++];
}

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* ================= framebuffer / presentation ================= */
static int fb_open(void)
{
    hosttest = getenv("WL_HOSTTEST") != 0;
    if (hosttest) {
        FBW = 1024; FBH = 768; fb_stride = 4096; fb_len = fb_stride * FBH;
        scene = calloc(1, fb_len);
        fbmem = scene;
        printf("COMPOSITOR: host mode (PPM shadow), %ux%u\n", FBW, FBH);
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
                    uint32_t p = scene[(size_t)y * (fb_stride / 4) + x];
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

static void draw_desktop_bg(void)
{
    for (uint32_t y = 0; y < FBH; y++) {
        uint32_t t = y * 0x40u / FBH;
        uint32_t c = 0x00101820u + (t << 8) + t;
        for (uint32_t x = 0; x < FBW; x++)
            fbmem[(size_t)y * (fb_stride / 4) + x] = c;
    }
}

static void composite_surface(struct surface *s)
{
    if (s->cur_buf < 0) return;
    struct buffer *b = &bufs[s->cur_buf];
    struct pool *pl = &pools[b->pool];
    if (!pl->map || pl->map == MAP_FAILED) return;
    if ((int64_t)b->offset + (int64_t)b->stride * b->h > (int64_t)pl->size) {
        printf("COMPOSITOR: buffer %dx%d exceeds pool size %d, skipped\n", b->w, b->h, pl->size);
        return;
    }
    const uint8_t *src = (const uint8_t *)pl->map + b->offset;
    for (int y = 0; y < b->h; y++) {
        const uint32_t *row = (const uint32_t *)(src + (size_t)y * b->stride);
        for (int x = 0; x < b->w; x++) {
            uint32_t p = row[x];
            uint32_t a = (b->format == 0) ? (p >> 24) & 0xff : 0xff;
            int dx = s->x + x, dy = s->y + y;
            if (a == 0xff) put_px(dx, dy, p & 0xffffff);
            else if (a) {
                if (dx < 0 || dy < 0 || (uint32_t)dx >= FBW || (uint32_t)dy >= FBH) continue;
                uint32_t d = fbmem[(size_t)dy * (fb_stride / 4) + (size_t)dx];
                uint32_t r = (((p >> 16) & 0xff) * a + ((d >> 16) & 0xff) * (255 - a)) / 255;
                uint32_t g = (((p >> 8) & 0xff) * a + ((d >> 8) & 0xff) * (255 - a)) / 255;
                uint32_t bb = ((p & 0xff) * a + (d & 0xff) * (255 - a)) / 255;
                put_px(dx, dy, (r << 16) | (g << 8) | bb);
            }
        }
    }
}

static void present_all(void)
{
    draw_desktop_bg();
    for (int i = 0; i < nsurfs; i++) {
        if (verbose > 1) printf("PRESENT surf=%d mapped=%d cur=%d\n", i, surfs[i].mapped, surfs[i].cur_buf);
        if (surfs[i].mapped) composite_surface(&surfs[i]);
    }
    fb_present();
}

/* ================= wire helpers ================= */
static void send_msg(uint32_t obj, uint16_t op, struct wl_enc *e, int fd)
{
    if (client_fd < 0) return;
    long r = wl_send(client_fd, e, fd);
    if (r < 0) printf("COMPOSITOR: send obj=%u op=%u failed %ld\n", obj, op, r);
}

static void send_delete_id(uint32_t id)
{
    struct wl_enc e;
    enc_init(&e, 1, 1 /* delete_id */);
    enc_u32(&e, id);
    send_msg(1, 1, &e, -1);
}

static void send_error(uint32_t obj, uint32_t code, const char *msg)
{
    struct wl_enc e;
    enc_init(&e, 1, 0 /* error */);
    enc_u32(&e, obj); enc_u32(&e, code); enc_str(&e, msg);
    send_msg(1, 0, &e, -1);
}

/* ================= globals ================= */
struct global { const char *iface; uint32_t version; uint32_t name; };
static struct global globals[16];
static int nglobals;

static uint32_t add_global(const char *iface, uint32_t version)
{
    globals[nglobals].iface = iface;
    globals[nglobals].version = version;
    globals[nglobals].name = (uint32_t)(nglobals + 1);
    return (uint32_t)(nglobals++);
}

static void send_globals(uint32_t registry_id)
{
    for (int i = 0; i < nglobals; i++) {
        struct wl_enc e;
        enc_init(&e, registry_id, 0 /* global */);
        enc_u32(&e, globals[i].name);
        enc_str(&e, globals[i].iface);
        enc_u32(&e, globals[i].version);
        send_msg(registry_id, 0, &e, -1);
    }
}

/* ================= object helpers ================= */
static struct surface *surf_by_id(uint32_t id)
{
    for (int i = 0; i < nsurfs; i++) if (surfs[i].id == id) return &surfs[i];
    return NULL;
}

static void obj_destroy(uint32_t id)
{
    if (id == 0 || id >= MAX_OBJ) return;
    int type = objs[id].type;
    if (type == T_SURFACE) {
        for (int i = 0; i < nsurfs; i++)
            if (surfs[i].id == id) {
                if (focused == i) focused = -1;
                surfs[i].mapped = 0;
            }
    }
    objs[id].type = T_NONE;
    objs[id].idx = 0;
    send_delete_id(id);
}

/* ================= events ================= */
static void send_output_events(uint32_t id)
{
    struct wl_enc e;
    enc_init(&e, id, 0 /* geometry */);
    enc_i32(&e, 0); enc_i32(&e, 0);
    enc_i32(&e, 300); enc_i32(&e, 220);
    enc_i32(&e, 0 /* unknown subpixel */);
    enc_str(&e, "seL4"); enc_str(&e, "ff-desktop");
    enc_i32(&e, 0 /* normal transform */);
    send_msg(id, 0, &e, -1);
    enc_init(&e, id, 1 /* mode */);
    enc_u32(&e, 1 /* current */); enc_i32(&e, (int32_t)FBW); enc_i32(&e, (int32_t)FBH); enc_i32(&e, 60000);
    send_msg(id, 1, &e, -1);
    enc_init(&e, id, 2 /* done */);
    send_msg(id, 2, &e, -1);
    enc_init(&e, id, 3 /* scale */);
    enc_i32(&e, 1);
    send_msg(id, 3, &e, -1);
}

static void send_seat_caps(uint32_t id, uint32_t caps)
{
    struct wl_enc e;
    enc_init(&e, id, 0 /* capabilities */);
    enc_u32(&e, caps);
    send_msg(id, 0, &e, -1);
}

static void send_seat_name(uint32_t id, const char *name)
{
    struct wl_enc e;
    enc_init(&e, id, 1 /* name */);
    enc_str(&e, name);
    send_msg(id, 1, &e, -1);
}

static void send_keyboard_keymap(uint32_t id)
{
    /* keymap text shipped in the rootfs (generated on the host with xkbcomp) */
    const char *path = getenv("WL_KEYMAP");
    if (!path) path = "/usr/share/xkb/keymap.xkb";
    int fd = open(path, O_RDONLY);
    if (fd < 0) { printf("COMPOSITOR: no keymap at %s\n", path); return; }
    static char buf[262144];
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n <= 0) return;
    int mfd = memfd_create("keymap", 0);
    if (mfd < 0) { perror("memfd keymap"); return; }
    if (write(mfd, buf, (size_t)n) != n) { perror("write keymap"); close(mfd); return; }
    struct wl_enc e;
    enc_init(&e, id, 0 /* keymap */);
    enc_u32(&e, 1 /* XKB_V1 */);
    enc_u32(&e, (uint32_t)n);
    send_msg(id, 0, &e, mfd);
    close(mfd);
    printf("COMPOSITOR: keyboard keymap sent (%zd bytes)\n", n);
}

static void send_keyboard_enter(struct surface *s)
{
    if (!keyboard_id || !s) return;
    struct wl_enc e;
    enc_init(&e, keyboard_id, 1 /* enter */);
    enc_u32(&e, serial++);
    enc_u32(&e, s->id);
    enc_u32(&e, 0); /* keys array: empty */
    send_msg(keyboard_id, 1, &e, -1);
    kb_entered_surface = (int)s->id;
}

static void send_keyboard_leave(struct surface *s)
{
    if (!keyboard_id || !s) return;
    struct wl_enc e;
    enc_init(&e, keyboard_id, 2 /* leave */);
    enc_u32(&e, serial++);
    enc_u32(&e, s->id);
    send_msg(keyboard_id, 2, &e, -1);
    kb_entered_surface = -1;
}

static void send_key_event(uint32_t keycode, uint32_t state, int shift)
{
    if (!keyboard_id || kb_entered_surface < 0) return;
    struct wl_enc e;
    enc_init(&e, keyboard_id, 3 /* key */);
    enc_u32(&e, serial++);
    enc_u32(&e, now_ms());
    enc_u32(&e, keycode);
    enc_u32(&e, state);
    send_msg(keyboard_id, 3, &e, -1);
    if (state == 0) return;
    if (keycode == 42 || keycode == 54) shift = 1;
    enc_init(&e, keyboard_id, 4 /* modifiers */);
    enc_u32(&e, serial++);
    enc_u32(&e, shift ? 1 : 0); /* depressed */
    enc_u32(&e, 0); enc_u32(&e, 0); enc_u32(&e, 0);
    send_msg(keyboard_id, 4, &e, -1);
}

static void send_configure(struct surface *s)
{
    if (!s->xdg_top || !s->xdg_surf) return;
    struct wl_enc e;
    enc_init(&e, s->xdg_top, 0 /* configure */);
    enc_i32(&e, 0); /* width: let the client choose */
    enc_i32(&e, 0); /* height */
    enc_u32(&e, 0); /* states: empty array */
    send_msg(s->xdg_top, 0, &e, -1);
    enc_init(&e, s->xdg_surf, 0 /* configure */);
    enc_u32(&e, serial++);
    send_msg(s->xdg_surf, 0, &e, -1);
    printf("COMPOSITOR: configure sent (xdg_surface=%u toplevel=%u)\n", s->xdg_surf, s->xdg_top);
}

static void send_buffer_release(int bidx)
{
    if (bidx < 0) return;
    struct wl_enc e;
    enc_init(&e, bufs[bidx].surface >= 0 ? (uint32_t)bufs[bidx].surface : 0, 0 /* release */);
    /* the release event must be sent on the wl_buffer object id; we need it */
    (void)e;
}

/* ================= requests ================= */
static void handle_commit(struct surface *s)
{
    if (s->pending_buf >= 0) {
        if (s->cur_buf >= 0 && s->cur_buf != s->pending_buf) bufs[s->cur_buf].busy = 0;
        s->cur_buf = s->pending_buf;
        s->pending_buf = -1;
        bufs[s->cur_buf].busy = 1;
        struct buffer *b = &bufs[s->cur_buf];
        s->w = b->w; s->h = b->h;
        if (s->x < 0 && s->y < 0) { s->x = 32; s->y = 32; }
    }
    if (!s->configured) {
        s->configured = 1;
        send_configure(s);
        return;
    }
    if (s->acked && s->cur_buf >= 0) {
        if (!s->mapped) {
            s->mapped = 1;
            focused = (int)(s - surfs);
            send_keyboard_enter(s);
        }
        present_all();
        printf("COMPOSITOR: presented surface=%u buf=%d (%dx%d at %d,%d)\n",
               s->id, s->cur_buf, s->w, s->h, s->x, s->y);
        /* release the buffer back to the client */
        int bid = -1;
        for (int i = 0; i < MAX_OBJ; i++)
            if (objs[i].type == T_BUFFER && objs[i].idx == s->cur_buf) { bid = i; break; }
        if (bid > 0) {
            struct wl_enc e;
            enc_init(&e, (uint32_t)bid, 0 /* release */);
            send_msg((uint32_t)bid, 0, &e, -1);
        }
    }
    if (s->frame_cb) {
        struct wl_enc e;
        enc_init(&e, s->frame_cb, 0 /* done */);
        enc_u32(&e, serial++);
        send_msg(s->frame_cb, 0, &e, -1);
        s->frame_cb = 0;
    }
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
        int shift = 0;
        if (b[i] == 0x1b && i + 2 < n && b[i + 1] == '[') {
            switch (b[i + 2]) {
            case 'A': code = 103; break;
            case 'B': code = 108; break;
            case 'C': code = 106; break;
            case 'D': code = 105; break;
            case 'Z': code = 15; shift = 1; break; /* shift-tab */
            }
            if (code > 0) { send_key_event((uint32_t)code, 1, shift); send_key_event((uint32_t)code, 0, shift); i += 2; continue; }
        }
        if (b[i] >= 'A' && b[i] <= 'Z') shift = 1;
        code = evdev_for_char(b[i]);
        if (code < 0) continue;
        send_key_event((uint32_t)code, 1, shift);
        send_key_event((uint32_t)code, 0, shift);
        printf("COMPOSITOR: key byte=0x%02x evdev=%d\n", b[i], code);
    }
}

static void dispatch(struct wl_msg *m)
{
    struct wl_dec d;
    dec_init(&d, m);
    if (m->obj == 1) { /* wl_display */
        if (m->op == 0) { /* sync */
            uint32_t id = dec_u32(&d);
            objs[id].type = T_CALLBACK;
            struct wl_enc e;
            enc_init(&e, id, 0 /* done */);
            enc_u32(&e, serial++);
            send_msg(id, 0, &e, -1);
        } else if (m->op == 1) { /* get_registry */
            uint32_t id = dec_u32(&d);
            objs[id].type = T_REGISTRY;
            send_globals(id);
        }
        return;
    }
    if (m->obj >= MAX_OBJ) return;
    int type = objs[m->obj].type;
    int idx = objs[m->obj].idx;
    if (verbose > 1) printf("REQ obj=%u type=%d op=%u\n", m->obj, type, m->op);
    switch (type) {
    case T_REGISTRY:
        if (m->op == 0) { /* bind */
            uint32_t name = dec_u32(&d);
            const char *iface = dec_str(&d);
            uint32_t ver = dec_u32(&d);
            uint32_t nid = dec_u32(&d);
            printf("COMPOSITOR: bind name=%u iface=%s ver=%u -> id=%u\n", name, iface, ver, nid);
            if (!strcmp(iface, "wl_compositor")) {
                objs[nid].type = T_COMPOSITOR;
            } else if (!strcmp(iface, "wl_shm")) {
                objs[nid].type = T_SHM;
                struct wl_enc e;
                enc_init(&e, nid, 0 /* format */);
                enc_u32(&e, 0); /* ARGB8888 */
                send_msg(nid, 0, &e, -1);
                enc_init(&e, nid, 0);
                enc_u32(&e, 1); /* XRGB8888 */
                send_msg(nid, 0, &e, -1);
            } else if (!strcmp(iface, "xdg_wm_base")) {
                objs[nid].type = T_XDG_BASE;
                xdg_base_id = nid;
            } else if (!strcmp(iface, "wl_seat")) {
                objs[nid].type = T_SEAT;
                seat_id = nid;
                send_seat_caps(nid, 2 /* keyboard */);
                send_seat_name(nid, "seat0");
            } else if (!strcmp(iface, "wl_output")) {
                objs[nid].type = T_OUTPUT;
                outputs[noutputs].id = nid;
                outputs[noutputs].sent = 0;
                noutputs++;
                send_output_events(nid);
            } else if (!strcmp(iface, "wl_data_device_manager")) {
                objs[nid].type = T_DATA_MGR;
            } else {
                printf("COMPOSITOR: unhandled global %s\n", iface);
            }
        }
        break;
    case T_COMPOSITOR:
        if (m->op == 0) { /* create_surface */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_SURFACE;
            objs[nid].idx = nsurfs;
            memset(&surfs[nsurfs], 0, sizeof(surfs[0]));
            surfs[nsurfs].id = nid;
            surfs[nsurfs].pending_buf = -1;
            surfs[nsurfs].cur_buf = -1;
            surfs[nsurfs].x = surfs[nsurfs].y = -1;
            nsurfs++;
            printf("COMPOSITOR: wl_surface id=%u created\n", nid);
        } else if (m->op == 1) { /* create_region */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_REGION;
        }
        break;
    case T_REGION:
        if (m->op == 2) obj_destroy(m->obj);
        break;
    case T_SURFACE: {
        struct surface *s = surf_by_id(m->obj);
        if (!s) break;
        if (m->op == 0) { /* destroy */
            obj_destroy(m->obj);
        } else if (m->op == 1) { /* attach */
            uint32_t bid = dec_u32(&d);
            dec_i32(&d); dec_i32(&d);
            if (bid == 0) s->pending_buf = -1;
            else if (objs[bid].type == T_BUFFER) s->pending_buf = objs[bid].idx;
        } else if (m->op == 2) { /* damage */
            dec_i32(&d); dec_i32(&d); dec_i32(&d); dec_i32(&d);
        } else if (m->op == 3) { /* frame */
            uint32_t cid = dec_u32(&d);
            objs[cid].type = T_CALLBACK;
            s->frame_cb = cid;
        } else if (m->op == 4 || m->op == 5) { /* set_opaque/input_region */
            dec_u32(&d);
        } else if (m->op == 6) { /* commit */
            handle_commit(s);
        } else if (m->op == 7 || m->op == 8) { /* transform / scale */
            dec_i32(&d);
        } else if (m->op == 9) { /* damage_buffer */
            dec_i32(&d); dec_i32(&d); dec_i32(&d); dec_i32(&d);
        }
        break;
    }
    case T_SHM:
        if (m->op == 0) { /* create_pool(fd, size) */
            uint32_t nid = dec_u32(&d);
            int32_t size = dec_i32(&d);
            int fd = take_fd();
            if (npools < MAX_POOLS && fd >= 0) {
                pools[npools].fd = fd;
                pools[npools].size = size;
                pools[npools].map = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
                printf("COMPOSITOR: shm pool id=%u fd=%d size=%d map=%p\n", nid, fd, size, pools[npools].map);
                objs[nid].type = T_POOL;
                objs[nid].idx = npools++;
            } else {
                printf("COMPOSITOR: create_pool failed fd=%d npools=%d\n", fd, npools);
                if (fd >= 0) close(fd);
            }
        }
        break;
    case T_POOL:
        if (m->op == 0) { /* create_buffer */
            uint32_t nid = dec_u32(&d);
            int32_t off = dec_i32(&d), w = dec_i32(&d), h = dec_i32(&d), stride = dec_i32(&d);
            uint32_t fmt = dec_u32(&d);
            if (nbufs < MAX_BUFS) {
                bufs[nbufs].pool = idx;
                bufs[nbufs].offset = off; bufs[nbufs].w = w; bufs[nbufs].h = h;
                bufs[nbufs].stride = stride; bufs[nbufs].format = fmt;
                bufs[nbufs].busy = 0; bufs[nbufs].surface = -1;
                objs[nid].type = T_BUFFER;
                objs[nid].idx = nbufs;
                printf("COMPOSITOR: wl_buffer id=%u %dx%d stride=%d fmt=%u\n", nid, w, h, stride, fmt);
                nbufs++;
            }
        } else if (m->op == 1) { /* destroy pool */
            if (idx >= 0 && idx < npools && pools[idx].map && pools[idx].map != MAP_FAILED)
                munmap(pools[idx].map, (size_t)pools[idx].size);
            obj_destroy(m->obj);
        } else if (m->op == 2) { /* resize */
            int32_t nsize = dec_i32(&d);
            if (idx >= 0 && idx < npools && nsize > pools[idx].size && pools[idx].fd >= 0) {
                if (pools[idx].map && pools[idx].map != MAP_FAILED)
                    munmap(pools[idx].map, (size_t)pools[idx].size);
                pools[idx].size = nsize;
                pools[idx].map = mmap(NULL, (size_t)nsize, PROT_READ | PROT_WRITE,
                                      MAP_SHARED, pools[idx].fd, 0);
                printf("COMPOSITOR: pool %u resized to %d map=%p\n", m->obj, nsize, pools[idx].map);
            }
        }
        break;
    case T_BUFFER:
        if (m->op == 0) {
            if (idx >= 0 && idx < nbufs) bufs[idx].busy = 0;
            obj_destroy(m->obj);
        }
        break;
    case T_CALLBACK:
        obj_destroy(m->obj);
        break;
    case T_OUTPUT:
        if (m->op == 0) obj_destroy(m->obj); /* release (v3+) */
        break;
    case T_SEAT:
        if (m->op == 0) { /* get_pointer */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_POINTER;
            pointer_id = nid;
            printf("COMPOSITOR: wl_pointer id=%u\n", nid);
        } else if (m->op == 1) { /* get_keyboard */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_KEYBOARD;
            keyboard_id = nid;
            printf("COMPOSITOR: wl_keyboard id=%u\n", nid);
            send_keyboard_keymap(nid);
            struct wl_enc e;
            enc_init(&e, nid, 5 /* repeat_info */);
            enc_i32(&e, 25); enc_i32(&e, 250);
            send_msg(nid, 5, &e, -1);
        } else if (m->op == 2) { /* get_touch */
            uint32_t nid = dec_u32(&d);
            (void)nid;
        } else if (m->op == 3) { /* release (v5) */
            obj_destroy(m->obj);
        }
        break;
    case T_KEYBOARD:
        if (m->op == 0) { /* release */
            keyboard_id = 0;
            obj_destroy(m->obj);
        }
        break;
    case T_POINTER:
        if (m->op == 1) { /* release */
            pointer_id = 0;
            obj_destroy(m->obj);
        } else if (m->op == 0) { /* set_cursor */
            dec_u32(&d); dec_u32(&d); dec_i32(&d); dec_i32(&d);
        }
        break;
    case T_XDG_BASE:
        if (m->op == 0) { /* destroy */
            obj_destroy(m->obj);
        } else if (m->op == 1) { /* create_positioner */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_XDG_POS;
        } else if (m->op == 2) { /* get_xdg_surface */
            uint32_t nid = dec_u32(&d);
            uint32_t sid = dec_u32(&d);
            objs[nid].type = T_XDG_SURF;
            struct surface *s = surf_by_id(sid);
            if (s) s->xdg_surf = nid;
            printf("COMPOSITOR: xdg_surface id=%u for surface %u\n", nid, sid);
        } else if (m->op == 3) { /* pong */
            dec_u32(&d);
        }
        break;
    case T_XDG_POS:
        if (m->op == 0) obj_destroy(m->obj);
        else { dec_i32(&d); }
        break;
    case T_XDG_SURF: {
        struct surface *s = NULL;
        for (int i = 0; i < nsurfs; i++) if (surfs[i].xdg_surf == m->obj) s = &surfs[i];
        if (m->op == 0) { /* destroy */
            obj_destroy(m->obj);
        } else if (m->op == 1) { /* get_toplevel */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_XDG_TOP;
            if (s) s->xdg_top = nid;
            printf("COMPOSITOR: xdg_toplevel id=%u\n", nid);
        } else if (m->op == 2) { /* get_popup */
            uint32_t nid = dec_u32(&d); dec_u32(&d); dec_u32(&d);
            objs[nid].type = T_XDG_POPUP;
        } else if (m->op == 3) { /* set_window_geometry */
            dec_i32(&d); dec_i32(&d); dec_i32(&d); dec_i32(&d);
        } else if (m->op == 4) { /* ack_configure */
            uint32_t ser = dec_u32(&d);
            if (s) s->acked = 1;
            printf("COMPOSITOR: ack_configure serial=%u\n", ser);
        }
        break;
    }
    case T_XDG_TOP: {
        struct surface *s = NULL;
        for (int i = 0; i < nsurfs; i++) if (surfs[i].xdg_top == m->obj) s = &surfs[i];
        if (m->op == 0) { /* destroy */
            obj_destroy(m->obj);
        } else if (m->op == 1) { /* set_parent */
            dec_u32(&d);
        } else if (m->op == 2) { /* set_title */
            const char *t = dec_str(&d);
            if (s) snprintf(s->title, sizeof(s->title), "%s", t);
            printf("COMPOSITOR: toplevel title=\"%s\"\n", t);
        } else if (m->op == 3) { /* set_app_id */
            const char *t = dec_str(&d);
            if (s) snprintf(s->app_id, sizeof(s->app_id), "%s", t);
            printf("COMPOSITOR: toplevel app_id=\"%s\"\n", t);
        } else if (m->op == 4) { /* show_window_menu */
            dec_u32(&d); dec_u32(&d); dec_i32(&d); dec_i32(&d);
        } else if (m->op == 5 || m->op == 6) { /* move / resize */
            dec_u32(&d); dec_u32(&d); if (m->op == 6) dec_u32(&d);
        } else if (m->op == 7 || m->op == 8) { /* max/min size */
            dec_i32(&d); dec_i32(&d);
        } else if (m->op == 9 || m->op == 10 || m->op == 12 || m->op == 13) {
            /* maximized / unmaximized / unfullscreen / minimized: no-op */
        } else if (m->op == 11) { /* fullscreen */
            dec_u32(&d);
        }
        break;
    }
    case T_DATA_MGR:
        if (m->op == 0) { /* create_data_source */
            uint32_t nid = dec_u32(&d);
            objs[nid].type = T_DATA_SOURCE;
        } else if (m->op == 1) { /* get_data_device */
            uint32_t nid = dec_u32(&d);
            dec_u32(&d); /* seat */
            objs[nid].type = T_DATA_DEVICE;
        }
        break;
    case T_DATA_SOURCE:
        if (m->op == 1) obj_destroy(m->obj);
        else if (m->op == 0) { const char *s = dec_str(&d); (void)s; }
        else if (m->op == 2) { dec_u32(&d); }
        break;
    case T_DATA_DEVICE:
        if (m->op == 0) { dec_u32(&d); dec_u32(&d); dec_u32(&d); dec_u32(&d); }
        else if (m->op == 1) { dec_u32(&d); dec_u32(&d); }
        else if (m->op == 2) obj_destroy(m->obj);
        break;
    case T_XDG_POPUP:
        if (m->op == 0) obj_destroy(m->obj);
        else if (m->op == 1) { dec_u32(&d); dec_u32(&d); }
        else if (m->op == 2) { dec_u32(&d); }
        break;
    default:
        break;
    }
}

/* ================= connection handling ================= */
static int read_message(int fd, struct wl_msg *m)
{
    /* read exactly one message at a time so that SCM_RIGHTS ancillary data
       is always delivered together with the message header it belongs to */
    unsigned char hdr[8];
    size_t got = 0;
    while (got < 8) {
        struct iovec iov = { hdr + got, 8 - got };
        struct msghdr mh;
        memset(&mh, 0, sizeof(mh));
        mh.msg_iov = &iov; mh.msg_iovlen = 1;
        unsigned char cbuf[CMSG_SPACE(sizeof(int))];
        mh.msg_control = cbuf; mh.msg_controllen = sizeof(cbuf);
        ssize_t r = recvmsg(fd, &mh, MSG_DONTWAIT);
        if (r < 0) return -errno;
        if (r == 0) return 0;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm))
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
                int nf = (int)((cm->cmsg_len - CMSG_LEN(0)) / sizeof(int));
                for (int i = 0; i < nf && fdq_n < 64; i++) {
                    int f = -1;
                    memcpy(&f, CMSG_DATA(cm) + i * sizeof(int), sizeof(int));
                    fdq[fdq_n++] = f;
                }
            }
        got += (size_t)r;
        if (got < 8) continue;
    }
    memcpy(&m->obj, hdr, 4);
    memcpy(&m->op, hdr + 4, 2);
    memcpy(&m->len, hdr + 6, 2);
    m->plen = m->len > 8 ? m->len - 8 : 0;
    if (m->plen > sizeof(m->payload)) m->plen = sizeof(m->payload);
    size_t need = m->plen, have = 0;
    while (have < need) {
        ssize_t r = recv(fd, m->payload + have, need - have, MSG_DONTWAIT);
        if (r < 0) return -errno;
        if (r == 0) return 0;
        have += (size_t)r;
    }
    return (int)m->len;
}

static void client_reset(void)
{
    for (int i = 0; i < npools; i++) {
        if (pools[i].map && pools[i].map != MAP_FAILED) munmap(pools[i].map, (size_t)pools[i].size);
        if (pools[i].fd >= 0) close(pools[i].fd);
    }
    npools = 0; nbufs = 0; nsurfs = 0; noutputs = 0;
    keyboard_id = 0; pointer_id = 0; seat_id = 0; xdg_base_id = 0; focused = -1;
    kb_entered_surface = -1;
    while (fdq_head < fdq_n) close(fdq[fdq_head++]);
    fdq_n = fdq_head = 0;
    memset(objs, 0, sizeof(objs));
    memset(surfs, 0, sizeof(surfs));
    memset(bufs, 0, sizeof(bufs));
    memset(pools, 0, sizeof(pools));
}

static int setup_socket(void)
{
    static char path[108];
    const char *wd = getenv("WAYLAND_DISPLAY");
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    if (hosttest && wd && xdg) snprintf(path, sizeof(path), "%s/%s", xdg, wd);
    else snprintf(path, sizeof(path), "%s", SOCK_PATH);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) { perror("socket"); return -1; }
    unlink(path);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, path, sizeof(sa.sun_path) - 1);
    if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) { perror("bind"); return -1; }
    if (listen(s, 4) < 0) { perror("listen"); return -1; }
    int fl = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, fl | O_NONBLOCK);
    printf("COMPOSITOR: listening on %s\n", path);
    return s;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (getenv("WL_VERBOSE")) verbose = atoi(getenv("WL_VERBOSE"));
    printf("COMPOSITOR: ff-desktop generic Wayland compositor (no libwayland)\n");
    if (fb_open() < 0) return 1;
    add_global("wl_compositor", 4);
    add_global("wl_shm", 1);
    add_global("wl_output", 2);
    add_global("wl_seat", getenv("WL_SEAT_VERSION") ? (uint32_t)atoi(getenv("WL_SEAT_VERSION")) : 7);
    add_global("xdg_wm_base", 1);
    add_global("wl_data_device_manager", 3);
    int ls = setup_socket();
    if (ls < 0) return 1;
    int fl = fcntl(0, F_GETFL, 0);
    fcntl(0, F_SETFL, fl | O_NONBLOCK);
    present_all();
    for (;;) {
        struct pollfd pfd[3];
        int n = 0;
        pfd[n].fd = ls; pfd[n].events = POLLIN; n++;
        if (client_fd >= 0) { pfd[n].fd = client_fd; pfd[n].events = POLLIN; n++; }
        pfd[n].fd = 0; pfd[n].events = POLLIN; n++;
        int pr = poll(pfd, (nfds_t)n, 16);
        if (pr < 0 && errno != EINTR) { perror("poll"); break; }
        if (pr <= 0) { sched_yield(); continue; }
        if (pfd[0].revents & POLLIN) {
            int c = accept(ls, NULL, NULL);
            if (c >= 0) {
                if (client_fd >= 0) close(client_fd);
                client_fd = c;
                int cf = fcntl(c, F_GETFL, 0);
                fcntl(c, F_SETFL, cf | O_NONBLOCK);
                client_reset();
                printf("COMPOSITOR: client connected fd=%d\n", c);
            }
        }
        int ci = (client_fd >= 0) ? 1 : -1;
        if (ci > 0 && (pfd[ci].revents & (POLLIN | POLLHUP | POLLERR))) {
            for (;;) {
                struct wl_msg m;
                memset(&m, 0, sizeof(m));
                m.fd = -1;
                int r = read_message(client_fd, &m);
                if (r == -EAGAIN) break;
                if (r <= 0) {
                    printf("COMPOSITOR: client disconnected (%d)\n", r);
                    close(client_fd);
                    client_fd = -1;
                    client_reset();
                    break;
                }
                dispatch(&m);
            }
        }
        int ki = n - 1;
        if (pfd[ki].revents & POLLIN) {
            unsigned char b[256];
            ssize_t r = read(0, b, sizeof(b));
            if (r > 0) feed_keyboard_bytes(b, (int)r);
        }
    }
    return 0;
}
