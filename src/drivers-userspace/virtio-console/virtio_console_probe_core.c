/*
 * virtio-console PCI discovery probe -- portable scan core (userspace).
 * See virtio_console_probe_core.h for the rationale and contract.
 *
 * The scan and the log strings are a faithful port of the in-kernel
 * probe in patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch
 * (src/drivers/virtio/console_probe.c). Device-type numbering follows
 * ../lfs-on-sel4/src/virtio/virtio_pci.h (legacy: 0x1000 + type,
 * modern: 0x1040 + type; console is type 3).
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "virtio_console_probe_core.h"

#include <stdarg.h>

/* ------------------------------------------------------------------ */
/* Tiny formatter (no libc printf available in a Microkit PD).         */
/* Supports: %x  %0<width>x  %u  %s  %%   -- all this probe needs.      */
/* All numeric arguments are passed as unsigned int.                   */
/* ------------------------------------------------------------------ */

static size_t vc_fmt_into(char *buf, size_t cap, const char *fmt, va_list ap)
{
    size_t n = 0;

    while (*fmt != '\0') {
        if (*fmt != '%') {
            if (n + 1 < cap) {
                buf[n++] = *fmt;
            }
            fmt++;
            continue;
        }
        fmt++; /* consume '%' */
        if (*fmt == '%') {
            if (n + 1 < cap) {
                buf[n++] = '%';
            }
            fmt++;
            continue;
        }

        /* Optional zero-pad flag and field width, e.g. %04x, %08x, %02x. */
        int zero_pad = 0;
        unsigned width = 0;
        if (*fmt == '0') {
            zero_pad = 1;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10u + (unsigned)(*fmt - '0');
            fmt++;
        }

        if (*fmt == 's') {
            const char *s = va_arg(ap, const char *);
            if (s == NULL) {
                s = "(null)";
            }
            while (*s != '\0') {
                if (n + 1 < cap) {
                    buf[n++] = *s;
                }
                s++;
            }
            fmt++;
        } else if (*fmt == 'u' || *fmt == 'x') {
            unsigned value = va_arg(ap, unsigned int);
            char conv = *fmt;
            fmt++;
            /* Render the number into a small scratch buffer reversed. */
            char tmp[11];
            unsigned tlen = 0;
            if (value == 0u) {
                tmp[tlen++] = '0';
            }
            while (value != 0u) {
                unsigned digit = (conv == 'u') ? (value % 10u) : (value & 0xfu);
                tmp[tlen++] = (char)(digit < 10u ? ('0' + digit)
                                                 : ('a' + (digit - 10u)));
                value = (conv == 'u') ? (value / 10u) : (value >> 4);
            }
            while (zero_pad && width > tlen) {
                if (n + 1 < cap) {
                    buf[n++] = '0';
                }
                width--;
            }
            while (tlen > 0u) {
                tlen--;
                if (n + 1 < cap) {
                    buf[n++] = tmp[tlen];
                }
            }
        } else {
            /* Unknown conversion: emit it literally and move on. */
            if (*fmt != '\0' && n + 1 < cap) {
                buf[n++] = *fmt;
            }
            if (*fmt != '\0') {
                fmt++;
            }
        }
    }

    if (cap > 0u) {
        buf[n < cap ? n : cap - 1] = '\0';
    }
    return n;
}

static void vc_log_line(vc_log_fn log, void *log_ctx, const char *fmt, ...)
{
    char line[192];
    va_list ap;
    va_start(ap, fmt);
    (void)vc_fmt_into(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (log != NULL) {
        log(log_ctx, line);
    }
}

/* ------------------------------------------------------------------ */
/* PCI config-space helpers (transport supplied by the frontend).      */
/* ------------------------------------------------------------------ */

uint32_t virtio_console_pci_read16(vc_pci_cfg_read32_fn read32, void *ctx,
                                   uint32_t bus, uint32_t dev,
                                   uint32_t fun, uint32_t reg)
{
    /* Align to the containing dword here, so callbacks always receive
     * an aligned register offset (0x02 reads the dword at 0x00). */
    uint32_t value = read32(ctx, bus, dev, fun, reg & ~0x3u);
    return (value >> ((reg & 0x2u) * 8u)) & 0xffffu;
}

/* ------------------------------------------------------------------ */
/* Scan: same traversal and same messages as the in-kernel probe.      */
/* ------------------------------------------------------------------ */

void virtio_console_probe_scan(vc_pci_cfg_read32_fn read32, void *read_ctx,
                               vc_log_fn log, void *log_ctx,
                               vc_probe_result_t *out)
{
    vc_probe_result_t result;
    uint32_t bus, dev, fun;

    result.virtio_found = 0;
    result.consoles_found = 0;

    vc_log_line(log, log_ctx,
                "virtio-console probe: scanning PCI config space for "
                "vendor 0x%04x\n",
                VIRTIO_PCI_VENDOR_ID);

    for (bus = 0; bus < 256u; bus++) {
        uint32_t vendor0 = virtio_console_pci_read16(read32, read_ctx, bus, 0, 0, 0x00);
        uint32_t max_fun = 1;
        if (vendor0 == 0xffffu) {
            continue;
        }
        /* header type at config offset 0x0e; multifunction bit is bit 7 */
        if (((read32(read_ctx, bus, 0, 0, 0x0c) >> 16) & 0x80u) != 0) {
            max_fun = 8;
        }
        for (dev = 0; dev < 32u; dev++) {
            for (fun = 0; fun < max_fun; fun++) {
                uint32_t vendor = virtio_console_pci_read16(read32, read_ctx,
                                                            bus, dev, fun, 0x00);
                uint32_t device, class_code, bar0, bar1;
                if (vendor != VIRTIO_PCI_VENDOR_ID) {
                    continue;
                }
                device = virtio_console_pci_read16(read32, read_ctx,
                                                   bus, dev, fun, 0x02);
                class_code = (read32(read_ctx, bus, dev, fun, 0x08) >> 24) & 0xffu;
                bar0 = read32(read_ctx, bus, dev, fun, 0x10);
                bar1 = read32(read_ctx, bus, dev, fun, 0x14);
                result.virtio_found++;
                if (device == VIRTIO_CONSOLE_LEGACY_ID ||
                    device == VIRTIO_CONSOLE_MODERN_ID) {
                    result.consoles_found++;
                    vc_log_line(log, log_ctx,
                                "virtio-console probe: FOUND %02x:%02x.%x "
                                "vendor=0x%04x device_id=0x%04x class=0x%02x "
                                "BAR0=0x%08x BAR1=0x%08x "
                                "<- virtio-console (device type 3)\n",
                                bus, dev, fun, vendor, device, class_code,
                                bar0, bar1);
                } else {
                    vc_log_line(log, log_ctx,
                                "virtio-console probe: device %02x:%02x.%x "
                                "vendor=0x%04x device_id=0x%04x class=0x%02x "
                                "BAR0=0x%08x BAR1=0x%08x\n",
                                bus, dev, fun, vendor, device, class_code,
                                bar0, bar1);
                }
            }
        }
    }

    vc_log_line(log, log_ctx,
                "virtio-console probe: %u virtio PCI device(s), "
                "%u virtio-console device(s) found\n",
                result.virtio_found, result.consoles_found);
    if (result.consoles_found == 0) {
        vc_log_line(log, log_ctx,
                    "virtio-console probe: no virtio-console present "
                    "(QEMU: add -device virtio-serial-pci)\n");
    }

    if (out != NULL) {
        /* Field-wise (not struct assignment) so a freestanding link
         * never depends on a compiler-generated memset call. */
        out->virtio_found = result.virtio_found;
        out->consoles_found = result.consoles_found;
    }
}
