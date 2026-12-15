/*
 * Minimal text/panel UI renderer for a B8G8R8X8 framebuffer.
 * Intended for the seL4 userspace image (virtio-gpu scanout), not the host.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LFS_GRAPHICS_TEXT_UI_H
#define LFS_GRAPHICS_TEXT_UI_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define TEXT_UI_FONT_W 8u
#define TEXT_UI_FONT_H 16u

/* Colors in 0x00RRGGBB (B8G8R8X8/X8R8G8B8 memory value). */
#define TEXT_UI_COLOR_BLACK   0x00000000u
#define TEXT_UI_COLOR_WHITE   0x00F0F0F0u
#define TEXT_UI_COLOR_GREEN   0x0000D060u
#define TEXT_UI_COLOR_AMBER   0x00FFBF00u
#define TEXT_UI_COLOR_BLUE    0x002070D0u
#define TEXT_UI_COLOR_GRAY    0x00303030u
#define TEXT_UI_COLOR_LTGRAY  0x00A0A0A0u
#define TEXT_UI_COLOR_CYAN    0x0030D0D0u

typedef struct text_ui_fb {
    uint32_t *pixels;    /* B8G8R8X8 */
    uint32_t width;
    uint32_t height;
    uint32_t stride_px;  /* pixels per scanline */
} text_ui_fb_t;

typedef struct text_ui_system_info {
    const char *kernel;      /* e.g. "seL4" */
    const char *build;       /* build/version string */
    const char *arch;        /* e.g. "x86_64/pc99" */
    const char *mode;        /* e.g. "no Linux kernel, no Linux guest VM" */
    const char *uptime;      /* placeholder string */
    const char *status;      /* e.g. "booting userspace" */
} text_ui_system_info_t;

typedef struct text_ui_browser_window {
    const char *title;       /* e.g. "linuxfoundation.org" */
    const char *url;
    const char *state;       /* factual state label */
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} text_ui_browser_window_t;

/* Primitive drawing. */
void text_ui_fill_rect(text_ui_fb_t *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void text_ui_draw_rect(text_ui_fb_t *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void text_ui_draw_char(text_ui_fb_t *fb, uint32_t x, uint32_t y, char ch, uint32_t fg, uint32_t bg);
void text_ui_draw_text(text_ui_fb_t *fb, uint32_t x, uint32_t y, const char *s, uint32_t fg, uint32_t bg);
void text_ui_draw_text_clipped(text_ui_fb_t *fb, uint32_t x, uint32_t y, uint32_t max_px,
                               const char *s, uint32_t fg, uint32_t bg);

/* Panels. */
void text_ui_draw_system_panel(text_ui_fb_t *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               const text_ui_system_info_t *info);
void text_ui_draw_browser_window(text_ui_fb_t *fb, const text_ui_browser_window_t *win);

/* Draw a complete demo screen (system panel + fake browser frame). */
void text_ui_draw_demo_screen(text_ui_fb_t *fb, const text_ui_system_info_t *info);

#endif /* LFS_GRAPHICS_TEXT_UI_H */
