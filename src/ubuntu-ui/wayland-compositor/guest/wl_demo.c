/*
 * wl_demo.c -- minimal Wayland client for Track G (no libwayland, no GTK).
 *
 * Connects to the track compositor socket, binds the advertised globals
 * through wl_registry, creates an xdg_toplevel surface, draws a colour
 * pattern into a wl_shm pool backed by memfd_create() (MAP_SHARED), and
 * commits it.  Keyboard events delivered by the compositor are printed
 * and move/redraw the pattern so a screendump after `sendkey` differs.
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
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <linux/memfd.h>

#include "wl_proto.h"

#define SOCK_PATH "/tmp/wayland-0"
#define W 640
#define H 480

static int sock = -1;
static uint32_t next_id = 2;

static uint32_t display_id = 1;
static uint32_t registry_id, cb_id;
static uint32_t comp_id, shm_id, xdg_id, seat_id;
static uint32_t surf_id, xdgs_id, xdgt_id, kbd_id;
static uint32_t buffer_id;
static int pool_fd = -1;
static uint32_t *pool_map;
static size_t pool_size = (size_t)W * H * 4;
static int configured, sync_done, bound[8], nbglob;
static struct { uint32_t name; char iface[64]; uint32_t version; } globals[8];
static int key_count;

static uint32_t new_id(void) { return next_id++; }

static void send_req(uint32_t obj, uint16_t op, struct wl_enc *e, int fd)
{
    long r = wl_send(sock, e, fd);
    if (r < 0) printf("WLDEMO: send obj=%u op=%u err=%ld\n", obj, op, r);
}

static void draw_pattern(int k)
{
    if (!pool_map) return;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint32_t c;
            int q = (((x >= W / 2) ? 1 : 0) + ((y >= H / 2) ? 2 : 0) + k) & 3;
            uint32_t gx = (uint32_t)(x * 255 / (W - 1)), gy = (uint32_t)(y * 255 / (H - 1));
            switch (q) {
            case 0: c = 0xff000000u | (gy << 8); break;                 /* red-> */
            case 1: c = 0xff00ff00u | (gx << 16); break;
            case 2: c = 0xffff0000u | (gy << 8); break;
            default: c = 0xffffff00u | gx; break;
            }
            if (((x / 32) + (y / 32)) & 1) c ^= 0x00202020u;
            pool_map[(size_t)y * W + x] = c;
        }
    }
    /* moving white block: proves keyboard delivery through wl_keyboard */
    int bx = 16 + (k * 40) % (W - 96);
    int by = 16 + (k * 24) % (H - 96);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            pool_map[(size_t)(by + y) * W + (bx + x)] = 0xffffffff;
    /* black frame */
    for (int x = 0; x < W; x++) { pool_map[x] = 0xff000000; pool_map[(size_t)(H - 1) * W + x] = 0xff000000; }
    for (int y = 0; y < H; y++) { pool_map[(size_t)y * W] = 0xff000000; pool_map[(size_t)y * W + W - 1] = 0xff000000; }
    printf("WLDEMO: drew pattern k=%d block=(%d,%d)\n", k, bx, by);
}

static void commit_buffer(void)
{
    if (!buffer_id) { printf("WLDEMO: commit skipped (no buffer yet)\n"); return; }
    struct wl_enc e;
    enc_init(&e, surf_id, 1 /*attach*/);
    enc_u32(&e, buffer_id);
    enc_i32(&e, 0); enc_i32(&e, 0);
    send_req(surf_id, 1, &e, -1);
    enc_init(&e, surf_id, 6 /*commit*/);
    send_req(surf_id, 6, &e, -1);
}

static void handle_event(struct wl_msg *m)
{
    struct wl_dec d;
    dec_init(&d, m);
    if (m->obj == cb_id && m->op == 0) { sync_done = 1; return; }
    if (m->obj == registry_id && m->op == 0) {
        uint32_t name = dec_u32(&d);
        const char *iface = dec_str(&d);
        uint32_t ver = dec_u32(&d);
        if (nbglob < 8) {
            globals[nbglob].name = name;
            strncpy(globals[nbglob].iface, iface, sizeof(globals[nbglob].iface) - 1);
            globals[nbglob].version = ver;
            nbglob++;
        }
        printf("WLDEMO: global name=%u iface=%s version=%u\n", name, iface, ver);
        return;
    }
    if (m->obj == xdgs_id && m->op == 0) { /* configure */
        uint32_t ser = dec_u32(&d);
        struct wl_enc e;
        enc_init(&e, xdgs_id, 4 /*ack_configure*/);
        enc_u32(&e, ser);
        send_req(xdgs_id, 4, &e, -1);
        configured = 1;
        printf("WLDEMO: xdg_surface.configure serial=%u -> ack\n", ser);
        return;
    }
    if (m->obj == xdgt_id && m->op == 0) {
        int32_t w = dec_i32(&d), h = dec_i32(&d);
        printf("WLDEMO: xdg_toplevel.configure %dx%d\n", w, h);
        return;
    }
    if (m->obj == kbd_id) {
        if (m->op == 3) { /* key */
            dec_u32(&d); dec_u32(&d);
            uint32_t key = dec_u32(&d), state = dec_u32(&d);
            if (state == 1) {
                key_count++;
                printf("WLDEMO: KEY evdev=%u pressed (count=%d)\n", key, key_count);
                draw_pattern(key_count);
                commit_buffer();
            } else {
                printf("WLDEMO: KEY evdev=%u released\n", key);
            }
        } else if (m->op == 1) {
            printf("WLDEMO: keyboard enter\n");
        } else if (m->op == 0) {
            printf("WLDEMO: keyboard keymap fmt=%d\n", dec_i32(&d));
        }
        return;
    }
    if (m->obj == buffer_id && m->op == 0) {
        printf("WLDEMO: wl_buffer.release\n");
        return;
    }
    if (m->obj == shm_id && m->op == 0) { dec_u32(&d); return; }
}

static void pump_once(void)
{
    struct pollfd p = { sock, POLLIN, 0 };
    int r = poll(&p, 1, 0);
    if (r <= 0) return;
    for (;;) {
        struct wl_msg m;
        long n = wl_recv(sock, &m);
        if (n == -EAGAIN) break;
        if (n <= 0) { printf("WLDEMO: server closed\n"); exit(1); }
        handle_event(&m);
    }
}

static void wait_until(int *flag, const char *what)
{
    int spins = 0;
    while (!*flag) {
        pump_once();
        sched_yield();
        if (++spins > 20000000) { printf("WLDEMO: timeout waiting %s\n", what); exit(1); }
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("WLDEMO: minimal wl_shm Wayland client on seL4+F2\n");
    for (int i = 0; i < 2000000 && sock < 0; i++) {
        sock = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
        if (sock < 0) { perror("socket"); return 1; }
        struct sockaddr_un sa;
        memset(&sa, 0, sizeof(sa));
        sa.sun_family = AF_UNIX;
        strcpy(sa.sun_path, SOCK_PATH);
        if (connect(sock, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
            close(sock); sock = -1; sched_yield();
        }
    }
    if (sock < 0) { printf("WLDEMO: cannot connect to %s\n", SOCK_PATH); return 1; }
    printf("WLDEMO: connected to %s\n", SOCK_PATH);

    registry_id = new_id();
    cb_id = new_id();
    struct wl_enc e;
    enc_init(&e, display_id, 1 /*get_registry*/);
    enc_u32(&e, registry_id);
    send_req(display_id, 1, &e, -1);
    enc_init(&e, display_id, 0 /*sync*/);
    enc_u32(&e, cb_id);
    send_req(display_id, 0, &e, -1);
    wait_until(&sync_done, "registry roundtrip");

    for (int i = 0; i < nbglob; i++) {
        if (!strcmp(globals[i].iface, "wl_compositor")) {
            comp_id = new_id();
            enc_init(&e, registry_id, 0);
            enc_u32(&e, globals[i].name); enc_str(&e, "wl_compositor"); enc_u32(&e, 4); enc_u32(&e, comp_id);
            send_req(registry_id, 0, &e, -1); bound[i] = 1;
        } else if (!strcmp(globals[i].iface, "wl_shm")) {
            shm_id = new_id();
            enc_init(&e, registry_id, 0);
            enc_u32(&e, globals[i].name); enc_str(&e, "wl_shm"); enc_u32(&e, 1); enc_u32(&e, shm_id);
            send_req(registry_id, 0, &e, -1); bound[i] = 1;
        } else if (!strcmp(globals[i].iface, "xdg_wm_base")) {
            xdg_id = new_id();
            enc_init(&e, registry_id, 0);
            enc_u32(&e, globals[i].name); enc_str(&e, "xdg_wm_base"); enc_u32(&e, 1); enc_u32(&e, xdg_id);
            send_req(registry_id, 0, &e, -1); bound[i] = 1;
        } else if (!strcmp(globals[i].iface, "wl_seat")) {
            seat_id = new_id();
            enc_init(&e, registry_id, 0);
            enc_u32(&e, globals[i].name); enc_str(&e, "wl_seat"); enc_u32(&e, 4); enc_u32(&e, seat_id);
            send_req(registry_id, 0, &e, -1); bound[i] = 1;
        }
    }
    if (!comp_id || !shm_id || !xdg_id || !seat_id) {
        printf("WLDEMO: missing globals comp=%u shm=%u xdg=%u seat=%u\n", comp_id, shm_id, xdg_id, seat_id);
        return 1;
    }

    kbd_id = new_id();
    enc_init(&e, seat_id, 1 /*get_keyboard*/);
    enc_u32(&e, kbd_id);
    send_req(seat_id, 1, &e, -1);

    surf_id = new_id();
    enc_init(&e, comp_id, 0 /*create_surface*/);
    enc_u32(&e, surf_id);
    send_req(comp_id, 0, &e, -1);

    xdgs_id = new_id();
    enc_init(&e, xdg_id, 2 /*get_xdg_surface*/);
    enc_u32(&e, xdgs_id); enc_u32(&e, surf_id);
    send_req(xdg_id, 2, &e, -1);

    xdgt_id = new_id();
    enc_init(&e, xdgs_id, 1 /*get_toplevel*/);
    enc_u32(&e, xdgt_id);
    send_req(xdgs_id, 1, &e, -1);

    enc_init(&e, xdgt_id, 2 /*set_title*/);
    enc_str(&e, "wl_demo");
    send_req(xdgt_id, 2, &e, -1);

    /* initial commit with no buffer triggers the configure handshake */
    enc_init(&e, surf_id, 6);
    send_req(surf_id, 6, &e, -1);
    wait_until(&configured, "xdg configure");

    pool_fd = (int)syscall(SYS_memfd_create, "wl_shm", MFD_CLOEXEC);
    if (pool_fd < 0) { perror("memfd_create"); return 1; }
    if (ftruncate(pool_fd, (off_t)pool_size) < 0) { perror("ftruncate"); return 1; }
    pool_map = mmap(NULL, pool_size, PROT_READ | PROT_WRITE, MAP_SHARED, pool_fd, 0);
    if (pool_map == MAP_FAILED) { perror("mmap pool"); return 1; }
    printf("WLDEMO: shm pool fd=%d size=%zu map=%p\n", pool_fd, pool_size, pool_map);

    draw_pattern(0);

    uint32_t pool_id = new_id();
    enc_init(&e, shm_id, 0 /*create_pool*/);
    enc_u32(&e, pool_id); enc_fd(&e, pool_fd); enc_i32(&e, (int32_t)pool_size);
    send_req(shm_id, 0, &e, pool_fd);

    buffer_id = new_id();
    enc_init(&e, pool_id, 0 /*create_buffer*/);
    enc_u32(&e, buffer_id); enc_i32(&e, 0); enc_i32(&e, W); enc_i32(&e, H);
    enc_i32(&e, W * 4); enc_u32(&e, 1 /*XRGB8888*/);
    send_req(pool_id, 0, &e, -1);

    commit_buffer();
    printf("WLDEMO_READY\n");

    for (;;) {
        pump_once();
        sched_yield();
    }
    return 0;
}
