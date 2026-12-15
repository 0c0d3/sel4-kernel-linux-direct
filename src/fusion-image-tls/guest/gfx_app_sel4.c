/*
 * gfx_app_sel4.c -- W3: same window app as F6, now as a Linux guest
 * payload on pristine seL4 via the F2 personality dispatcher.
 *
 * Transport (W3 honest label):
 *   - /dev/fb0 is NOT a Linux kernel fbdev here: the F2 dispatcher
 *     (seL4 root task, userspace) emulates the fbdev ioctls, mmap()s
 *     plain guest RAM pages, and on FBIOPAN_DISPLAY copies them to the
 *     real display device driven by the root-task graphics driver
 *     (Bochs VBE std VGA; virtio-gpu probe results in RESULT.md).
 *     No Linux kernel is involved at any layer of the drawing path.
 *   - Input: stdin bytes. In this VM stdin is fed by the dispatcher's
 *     PS/2 keyboard queue (QEMU `sendkey`) merged ahead of COM1.
 *     F6's evdev path is gone (no Linux input layer on seL4).
 *   - Logs go to stdout (= serial console via the dispatcher).
 *
 * Key handling differences from F6 (documented adaptations):
 *   - a lone ESC byte at the end of a read chunk quits (arrows arrive
 *     as one ESC [ X chunk from the dispatcher's scancode translator).
 *
 * SPDX-License-Identifier: MIT (text_ui.c/h reused from lfs-on-sel4, MIT)
 */
#ifndef GFX_DRIVER_LABEL
#define GFX_DRIVER_LABEL "userspace virtio-gpu PCI (seL4 root task)"
#endif
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>

#include "text_ui.h"

#define FB_PATH "/dev/fb0"
#define WIN_W 660
#define WIN_H 350
#define MOVE_STEP 28

static int fb_fd = -1;
static uint32_t *shadow;        /* 0x00RRGGBB pixels, text_ui draws here */
static uint32_t *fbmem;         /* mmap of /dev/fb0 */
static bool direct_draw;       /* FUSION-TLS: draw straight into fbmem when the
                                * channel layout is the native 0x00RRGGBB order
                                * (B8G8R8X8 on LE). Avoids a 3MiB shadow heap,
                                * i.e. ~768 root-cnode frame slots. */
static size_t fb_len;
static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;
static uint32_t W, H, stride_px;
static bool pan_warned;

static text_ui_fb_t fb;

static int win_x, win_y;
static bool win_open = true;
static bool paused = false;
static unsigned long counter = 0;
static char last_key[32] = "none";

/* ---- blit shadow -> real fb respecting per-channel offsets --------- */
static void blit(void)
{
    if (direct_draw) {
        struct fb_var_screeninfo v2 = var;
        v2.xoffset = 0; v2.yoffset = 0;
        if (ioctl(fb_fd, FBIOPAN_DISPLAY, &v2) != 0 && !pan_warned) {
            pan_warned = true;
            fprintf(stderr, "GFXAPP: FBIOPAN_DISPLAY: %s (continuing)\n", strerror(errno));
        }
        return;
    }
    uint32_t ro = var.red.offset, go = var.green.offset, bo = var.blue.offset;
    uint32_t rb = var.red.length, gb = var.green.length, bb = var.blue.length;
    if (rb == 0) rb = 8;
    if (gb == 0) gb = 8;
    if (bb == 0) bb = 8;
    for (uint32_t y = 0; y < H; y++) {
        uint32_t *srow = shadow + (size_t)y * W;
        uint8_t *drow = (uint8_t *)fbmem + (size_t)y * fix.line_length;
        for (uint32_t x = 0; x < W; x++) {
            uint32_t px = srow[x];
            uint32_t r = (px >> 16) & 0xffu, g = (px >> 8) & 0xffu, b = px & 0xffu;
            if (rb < 8) r >>= (8 - rb);
            if (gb < 8) g >>= (8 - gb);
            if (bb < 8) b >>= (8 - bb);
            uint32_t v = (r << ro) | (g << go) | (b << bo);
            /* 32bpp pixel (checked in setup_fb): 4 bytes per pixel */
            memcpy(drow + (size_t)x * 4, &v, 4);
        }
    }
    msync(fbmem, fb_len, MS_SYNC);
    struct fb_var_screeninfo v2 = var;
    v2.xoffset = 0; v2.yoffset = 0;
    if (ioctl(fb_fd, FBIOPAN_DISPLAY, &v2) != 0 && !pan_warned) {
        pan_warned = true;
        fprintf(stderr, "GFXAPP: FBIOPAN_DISPLAY: %s (continuing)\n", strerror(errno));
    }
}

/* ---- frame composition ---------------------------------------------- */
static void draw_frame(void)
{
    /* desktop: simple vertical gradient, dark teal -> blue */
    for (uint32_t y = 0; y < H; y++) {
        uint32_t t = (H > 1) ? (y * 0x40u / H) : 0;
        uint32_t c = 0x00081828u + (t << 8) + t; /* subtle */
        text_ui_fill_rect(&fb, 0, y, W, 1, c);
    }
    text_ui_draw_text(&fb, 12, 12, "W3 gfx-app desktop (seL4 guest fb0)", TEXT_UI_COLOR_LTGRAY, 0x00081828u);

    if (!win_open) {
        int bw = 520, bh = 90;
        int bx = (int)W / 2 - bw / 2, by = (int)H / 2 - bh / 2;
        text_ui_fill_rect(&fb, (uint32_t)bx, (uint32_t)by, bw, bh, 0x00101820u);
        text_ui_draw_rect(&fb, (uint32_t)bx, (uint32_t)by, bw, bh, TEXT_UI_COLOR_AMBER);
        text_ui_draw_text(&fb, (uint32_t)bx + 14, (uint32_t)by + 14,
                          "window CLOSED -- press R to reopen, ESC to exit",
                          TEXT_UI_COLOR_WHITE, 0x00101820u);
        char buf[96];
        snprintf(buf, sizeof(buf), "counter=%lu paused=%s last=%s", counter,
                 paused ? "YES" : "no", last_key);
        text_ui_draw_text(&fb, (uint32_t)bx + 14, (uint32_t)by + 40, buf,
                          TEXT_UI_COLOR_CYAN, 0x00101820u);
        return;
    }

    int x = win_x, y = win_y;
    /* window body + border */
    text_ui_fill_rect(&fb, (uint32_t)x, (uint32_t)y, WIN_W, WIN_H, 0x00101820u);
    text_ui_draw_rect(&fb, (uint32_t)x, (uint32_t)y, WIN_W, WIN_H, TEXT_UI_COLOR_WHITE);
    text_ui_draw_rect(&fb, (uint32_t)x + 1, (uint32_t)y + 1, WIN_W - 2, WIN_H - 2, 0x00204040u);

    /* title bar */
    text_ui_fill_rect(&fb, (uint32_t)x + 2, (uint32_t)y + 2, WIN_W - 4, 30, 0x002060C0u);
    text_ui_draw_text(&fb, (uint32_t)x + 10, (uint32_t)y + 9,
                      "W3 gfx-app -- seL4 guest window [X]",
                      TEXT_UI_COLOR_WHITE, 0x002060C0u);

    char line[128];
    uint32_t tx = (uint32_t)x + 16, ty = (uint32_t)y + 48;
    uint32_t lh = TEXT_UI_FONT_H + 8;
    text_ui_draw_text(&fb, tx, ty + lh * 0,
                      "REAL guest framebuffer on pristine seL4",
                      TEXT_UI_COLOR_GREEN, 0x00101820u);
    snprintf(line, sizeof(line), "device: %s  mode: %ux%u", FB_PATH, W, H);
    text_ui_draw_text(&fb, tx, ty + lh * 1, line, TEXT_UI_COLOR_WHITE, 0x00101820u);
    snprintf(line, sizeof(line), "driver: %s", GFX_DRIVER_LABEL);
    text_ui_draw_text(&fb, tx, ty + lh * 2, line,
                      TEXT_UI_COLOR_AMBER, 0x00101820u);
    text_ui_draw_text(&fb, tx, ty + lh * 3,
                      "kernel: seL4 pristine + F2 guest (no Linux)",
                      TEXT_UI_COLOR_AMBER, 0x00101820u);
    snprintf(line, sizeof(line), "counter: %lu   paused: %s", counter, paused ? "YES" : "no");
    text_ui_draw_text(&fb, tx, ty + lh * 4, line, TEXT_UI_COLOR_CYAN, 0x00101820u);
    snprintf(line, sizeof(line), "window pos: x=%d y=%d  last key: %s", win_x, win_y, last_key);
    text_ui_draw_text(&fb, tx, ty + lh * 5, line, TEXT_UI_COLOR_WHITE, 0x00101820u);
    text_ui_draw_text(&fb, tx, ty + lh * 6,
                      "keys: ARROWS move  SPACE pause", TEXT_UI_COLOR_WHITE, 0x00101820u);
    text_ui_draw_text(&fb, tx, ty + lh * 7,
                      "      Q close  R reopen  ESC quit", TEXT_UI_COLOR_WHITE, 0x00101820u);
    /* a "clock" bar so even a still frame reads as alive */
    uint32_t cw = (uint32_t)((counter % 40) * (WIN_W - 64) / 40);
    text_ui_fill_rect(&fb, (uint32_t)x + 16, (uint32_t)y + WIN_H - 34, WIN_W - 32, 14, 0x00203030u);
    if (cw) text_ui_fill_rect(&fb, (uint32_t)x + 16, (uint32_t)y + WIN_H - 34, cw, 14, 0x0000FF66u);
}

/* ---- input ------------------------------------------------------------ */
static int evfds[16];
static int nevfds;

static void open_evdev(void)
{
    /* W3/seL4: no Linux evdev layer. Input arrives as stdin bytes from
     * the dispatcher's PS/2 queue (see header). Kept as a stub so the
     * poll loop below is unchanged from F6. */
    nevfds = 0;
    printf("GFXAPP: evdev fds=0 (seL4 guest: stdin/PS2 only)\n");
    fflush(stdout);
}

static bool handle_key(const char *name)
{
    snprintf(last_key, sizeof(last_key), "%s", name);
    printf("GFXAPP: key %s open=%d paused=%d pos=%d,%d counter=%lu\n",
           name, win_open, paused, win_x, win_y, counter);
    fflush(stdout);
    if (!strcmp(name, "LEFT"))  { win_x -= MOVE_STEP; if (win_x < 0) win_x = 0; }
    else if (!strcmp(name, "RIGHT")) { win_x += MOVE_STEP; }
    else if (!strcmp(name, "UP"))    { win_y -= MOVE_STEP; if (win_y < 0) win_y = 0; }
    else if (!strcmp(name, "DOWN"))  { win_y += MOVE_STEP; }
    else if (!strcmp(name, "SPACE")) { paused = !paused; }
    else if (!strcmp(name, "Q"))     { win_open = false; }
    else if (!strcmp(name, "R"))     { win_open = true; }
    else if (!strcmp(name, "ESC"))   { return true; }
    if (win_x > (int)W - 80) win_x = (int)W - 80;
    if (win_y > (int)H - 60) win_y = (int)H - 60;
    return false;
}

static const char *ev_name(int code)
{
    switch (code) {
    case KEY_UP: return "UP"; case KEY_DOWN: return "DOWN";
    case KEY_LEFT: return "LEFT"; case KEY_RIGHT: return "RIGHT";
    case KEY_SPACE: return "SPACE"; case KEY_Q: return "Q";
    case KEY_R: return "R"; case KEY_ESC: return "ESC";
    case KEY_C: return "Q";
    default: return NULL;
    }
}

/* stdin fallback: plain chars + CSI arrows, tiny state machine */
static int esc_state = 0;
static bool handle_stdin_byte(unsigned char c)
{
    if (esc_state == 1) { esc_state = (c == '[') ? 2 : 0; return false; }
    if (esc_state == 2) {
        esc_state = 0;
        switch (c) {
        case 'A': return handle_key("UP");
        case 'B': return handle_key("DOWN");
        case 'C': return handle_key("RIGHT");
        case 'D': return handle_key("LEFT");
        default: return false;
        }
    }
    switch (c) {
    case 0x1b: esc_state = 1; return false;
    case ' ': return handle_key("SPACE");
    case 'q': case 'Q': return handle_key("Q");
    case 'r': case 'R': return handle_key("R");
    default: return false;
    }
}

/* ---- fb setup --------------------------------------------------------- */
static int setup_fb(void)
{
    for (int i = 0; i < 100; i++) {
        fb_fd = open(FB_PATH, O_RDWR);
        if (fb_fd >= 0) break;
        usleep(200 * 1000);
    }
    if (fb_fd < 0) { fprintf(stderr, "GFXAPP: cannot open %s: %s\n", FB_PATH, strerror(errno)); return -1; }

    /* Cycle-2/3 lesson: FBIOPUT_VSCREENINFO 1024x768 is silently not
     * honoured by the virtio-gpu fbdev while fbcon is bound, leaving a
     * 1280x800 scanout with black bands. Use the driver's default mode
     * instead and draw adaptively to whatever /dev/fb0 reports. */
    memset(&var, 0, sizeof(var));
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) != 0) { perror("FBIOGET_VSCREENINFO"); return -1; }
    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) != 0) { perror("FBIOGET_FSCREENINFO"); return -1; }
    W = var.xres; H = var.yres;
    stride_px = fix.line_length / 4;
    printf("GFXAPP: fb0 %ux%u bpp=%u line_length=%u smem_len=%lu offsets r%u g%u b%u lens r%u g%u b%u\n",
           W, H, var.bits_per_pixel, fix.line_length, (unsigned long)fix.smem_len,
           var.red.offset, var.green.offset, var.blue.offset,
           var.red.length, var.green.length, var.blue.length);
    fflush(stdout);
    if (var.bits_per_pixel != 32) {
        fprintf(stderr, "GFXAPP: expected 32bpp, got %u\n", var.bits_per_pixel);
        return -1;
    }
    fb_len = fix.smem_len;
    fbmem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fbmem == MAP_FAILED) { perror("mmap fb0"); return -1; }
    /* FUSION-TLS cnode budget: draw directly into the mapped fb when the
     * channel layout equals the native 0x00RRGGBB order (this driver is
     * B8G8R8X8 => r@16 g@8 b@0 on little-endian). Saves the 3MiB shadow.
     * Lengths are normalized like blit() does (driver may report 0). */
    uint32_t _rb = var.red.length ? var.red.length : 8;
    uint32_t _gb = var.green.length ? var.green.length : 8;
    uint32_t _bb = var.blue.length ? var.blue.length : 8;
    direct_draw = (var.red.offset == 16 && var.green.offset == 8 && var.blue.offset == 0 &&
                   _rb >= 8 && _gb >= 8 && _bb >= 8);
    if (direct_draw) {
        fb.pixels = fbmem; fb.width = W; fb.height = H; fb.stride_px = stride_px;
        printf("GFXAPP: direct-draw into fb0 (no shadow)\n");
        return 0;
    }
    shadow = calloc((size_t)W * H, sizeof(uint32_t));
    if (!shadow) {
        /* cnode-budget fallback: draw into the fb instead of dying */
        fprintf(stderr, "GFXAPP: shadow alloc failed; falling back to direct fb draw\n");
        fb.pixels = fbmem; fb.width = W; fb.height = H; fb.stride_px = stride_px;
        direct_draw = true;
        return 0;
    }
    fb.pixels = shadow; fb.width = W; fb.height = H; fb.stride_px = W;
    return 0;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("GFXAPP: starting (W3 seL4 guest framebuffer app)\n");
    if (setup_fb() != 0) return 1;

    win_x = (W > WIN_W) ? (int)((W - WIN_W) / 2) : 10;
    win_y = (H > WIN_H) ? (int)((H - WIN_H) / 2) : 10;

    /* stdin nonblocking for fallback keys */
    int fl = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (fl >= 0) fcntl(STDIN_FILENO, F_SETFL, fl | O_NONBLOCK);
    open_evdev();

    draw_frame(); blit();
    printf("GFXAPP_READY fb=%ux%u\n", W, H);

    struct timespec last_tick;
    clock_gettime(CLOCK_MONOTONIC, &last_tick);
    bool quit = false;
    while (!quit) {
        struct pollfd pfds[17];
        nfds_t n = 0;
        pfds[n].fd = STDIN_FILENO; pfds[n].events = POLLIN; n++;
        for (int i = 0; i < nevfds; i++) { pfds[n].fd = evfds[i]; pfds[n].events = POLLIN; n++; }
        int r = poll(pfds, n, 50);
        bool dirty = false;
        if (r > 0) {
            /* stdin */
            if (pfds[0].revents & POLLIN) {
                unsigned char buf[64];
                ssize_t k = read(STDIN_FILENO, buf, sizeof(buf));
                for (ssize_t i = 0; i < k && !quit; i++) {
                    if (handle_stdin_byte(buf[i])) quit = true;
                    dirty = true;
                }
                /* W3 adaptation: a lone ESC at chunk end is the ESC key
                 * (arrow keys arrive as complete ESC [ X chunks). */
                if (!quit && esc_state == 1) {
                    esc_state = 0;
                    if (handle_key("ESC")) quit = true;
                }
            }
            for (int i = 0; i < nevfds && !quit; i++) {
                if (!(pfds[1 + i].revents & POLLIN)) continue;
                struct input_event ev;
                ssize_t k;
                while ((k = read(evfds[i], &ev, sizeof(ev))) == (ssize_t)sizeof(ev)) {
                    if (ev.type == EV_KEY && (ev.value == 1)) {
                        const char *nm = ev_name(ev.code);
                        if (nm && handle_key(nm)) quit = true;
                        dirty = true;
                    }
                }
            }
        }
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long ms = (now.tv_sec - last_tick.tv_sec) * 1000L + (now.tv_nsec - last_tick.tv_nsec) / 1000000L;
        if (ms >= 250) {
            last_tick = now;
            if (!paused) { counter++; dirty = true; }
        }
        if (dirty && !quit) { draw_frame(); blit(); }
    }
    printf("GFXAPP: ESC received, exiting (counter=%lu)\n", counter);
    /* leave a final closed frame behind */
    win_open = false;
    snprintf(last_key, sizeof(last_key), "ESC-exit");
    draw_frame(); blit();
    return 0;
}
