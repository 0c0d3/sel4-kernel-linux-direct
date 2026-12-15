/*
 * virtio-console PCI discovery probe -- Microkit protection domain.
 *
 * Userspace counterpart of the in-kernel probe in
 * patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch.
 * The kernel is NOT patched: this PD runs on a stock seL4/Microkit
 * system and obtains exactly the capabilities it needs from the
 * system description (virtio_console_probe.system):
 *
 *   ioport id=0  0xCF8-0xCFF  PCI config mechanism #1 (CONFIG_ADDRESS/DATA)
 *   ioport id=1  0x3F8-0x3FF  COM1 16550, for the serial log lines
 *
 * On x86 those <ioport> elements make the Microkit tool build an
 * seL4_X86_IOPort cap for this PD (issued from the rootserver's
 * IOPortControl cap at boot, like sel4test does via RPC in
 * ../sel4-linux-integration/src/tests/pci_personality.c). Access is
 * then microkit_x86_ioport_write_32/read_32, i.e. the seL4_X86_IOPort
 * Out32/In32 syscalls -- the userspace equivalent of the kernel's
 * out32()/in32() the in-kernel probe used.
 *
 * No MMIO and no IRQ are needed (or granted) for discovery-only:
 * BAR0/BAR1 are only *read* from config space and printed, never
 * mapped. Mapping a BAR and taking interrupts would be the next step
 * for a real virtio-console driver and is deliberately out of scope,
 * exactly as in the in-kernel version it replaces.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <microkit.h>

#include <stdint.h>

#include "virtio_console_probe_core.h"

/* Set by the Microkit tool from the <ioport> elements in the .system. */
uint64_t pci_ioport_id;
uint64_t pci_ioport_addr;
uint64_t serial_ioport_id;
uint64_t serial_ioport_addr;

/*
 * Set to 0 to send the log lines through microkit_dbg_puts() (seL4
 * debug console) instead of polling COM1 directly. Default 1: the
 * probe lines then go to the real serial port, independent of the
 * kernel's printing configuration -- which is the point of moving
 * this probe out of the kernel.
 */
#ifndef VC_USE_COM1_SERIAL
#define VC_USE_COM1_SERIAL 1
#endif

/* COM1 (16550) register offsets from the UART base. */
#define UART_THR 0u /* transmitter holding register (write) */
#define UART_LSR 5u /* line status register (read) */
#define UART_LSR_THRE 0x20u /* THR empty */

/* ------------------------------------------------------------------ */
/* PCI config read via the IOPort capability (mechanism #1).           */
/* ------------------------------------------------------------------ */

static uint32_t vc_pci_read32(void *ctx, uint32_t bus, uint32_t dev,
                              uint32_t fun, uint32_t reg)
{
    uint32_t address;

    (void)ctx;
    address = 0x80000000u | ((bus & 0xffu) << 16) | ((dev & 0x1fu) << 11) |
              ((fun & 0x7u) << 8) | (reg & 0xfcu);
    /* pci_ioport_addr is 0xCF8; CONFIG_DATA is at +4 (0xCFC). */
    microkit_x86_ioport_write_32((microkit_ioport)pci_ioport_id,
                                 (seL4_Word)pci_ioport_addr, address);
    return (uint32_t)microkit_x86_ioport_read_32(
        (microkit_ioport)pci_ioport_id, (seL4_Word)(pci_ioport_addr + 4u));
}

/* ------------------------------------------------------------------ */
/* Serial log (COM1 polling through the serial IOPort capability).     */
/* ------------------------------------------------------------------ */

static void vc_serial_putc(char ch)
{
    uint32_t spins = 0;

#if VC_USE_COM1_SERIAL
    /* Bounded wait for THR-empty so a missing UART cannot hang the PD. */
    while (spins < 100000u) {
        uint8_t lsr = (uint8_t)microkit_x86_ioport_read_8(
            (microkit_ioport)serial_ioport_id,
            (seL4_Word)(serial_ioport_addr + UART_LSR));
        if ((lsr & UART_LSR_THRE) != 0u) {
            break;
        }
        spins++;
    }
    microkit_x86_ioport_write_8((microkit_ioport)serial_ioport_id,
                                (seL4_Word)(serial_ioport_addr + UART_THR),
                                (seL4_Word)(unsigned char)ch);
#else
    (void)spins;
    microkit_dbg_putc((int)ch);
#endif
}

static void vc_log_line(void *ctx, const char *line)
{
    (void)ctx;
    while (*line != '\0') {
        if (*line == '\n') {
            vc_serial_putc('\r'); /* serial convention, as upstream example */
        }
        vc_serial_putc(*line);
        line++;
    }
}

/* ------------------------------------------------------------------ */
/* Microkit PD entry points.                                           */
/* ------------------------------------------------------------------ */

void init(void)
{
    vc_probe_result_t result;

    virtio_console_probe_scan(vc_pci_read32, NULL, vc_log_line, NULL,
                              &result);
    /* One-shot discovery probe: stay alive (no channels are configured,
     * so notified() below never fires with work to do). */
}

void notified(microkit_channel ch)
{
    (void)ch;
}
