/*
 * virtio-console PCI discovery probe -- portable scan core (userspace).
 *
 * This is the exact userspace counterpart of the in-kernel probe in
 * patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch
 * (src/drivers/virtio/console_probe.c). The scan logic and every log line
 * are the same; only the transport changes:
 *
 *   in-kernel:  out32(0xCF8, addr) / in32(0xCFC)  (privilege ring 0)
 *   userspace:  seL4_X86_IOPort_Out32/In32 on an IOPort capability
 *               (Microkit: microkit_x86_ioport_write/read_32)
 *
 * The core itself knows nothing about seL4: the caller supplies a
 * config-space read callback and a log-line callback. That keeps this
 * file compilable with a plain host `gcc -fsyntax-only` and reusable by
 * both frontends delivered here (Microkit PD and sel4test test).
 *
 * Scope is identical to the in-kernel probe: read-only PCI config space
 * discovery. No BAR is mapped, no virtio register/virtqueue is touched,
 * no IRQ is handled and no characters are sent to the device.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef VIRTIO_CONSOLE_PROBE_CORE_H
#define VIRTIO_CONSOLE_PROBE_CORE_H

#include <stddef.h>
#include <stdint.h>

#define VIRTIO_PCI_VENDOR_ID     0x1af4u
#define VIRTIO_CONSOLE_LEGACY_ID 0x1003u /* 0x1000 + device type 3 (console) */
#define VIRTIO_CONSOLE_MODERN_ID 0x1043u /* 0x1040 + device type 3 (console) */
#define VIRTIO_DEVICE_TYPE_CONSOLE 3u

/* PCI configuration mechanism #1 ports (legacy x86 method). */
#define PCI_CONFIG_ADDRESS_PORT 0xcf8u
#define PCI_CONFIG_DATA_PORT    0xcfcu

/*
 * Read one aligned 32-bit word of PCI config space for (bus, dev, fun).
 * `reg` is always dword-aligned when the callback is invoked (the
 * 16-bit helper in the core aligns it before calling).
 * Contract: the callback must return the value read (0xffffffff for an
 * absent function) and must not fail silently; frontends that can detect
 * an IOPort invocation error (sel4test) abort before calling the scan.
 */
typedef uint32_t (*vc_pci_cfg_read32_fn)(void *ctx, uint32_t bus,
                                         uint32_t dev, uint32_t fun,
                                         uint32_t reg);

/* Emit one complete log line (including its trailing '\n'). */
typedef void (*vc_log_fn)(void *ctx, const char *line);

typedef struct {
    uint32_t virtio_found;   /* vendor 0x1af4 devices seen */
    uint32_t consoles_found; /* device_id 0x1003 / 0x1043 seen */
} vc_probe_result_t;

/* 16-bit config read built on top of a 32-bit callback (same as kernel). */
uint32_t virtio_console_pci_read16(vc_pci_cfg_read32_fn read32, void *ctx,
                                   uint32_t bus, uint32_t dev,
                                   uint32_t fun, uint32_t reg);

/*
 * Scan all buses/functions exactly like the in-kernel probe and report
 * through `log`. `out` may be NULL.
 */
void virtio_console_probe_scan(vc_pci_cfg_read32_fn read32, void *read_ctx,
                               vc_log_fn log, void *log_ctx,
                               vc_probe_result_t *out);

#endif /* VIRTIO_CONSOLE_PROBE_CORE_H */
