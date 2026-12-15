/*
 * net_pd.c - Microkit protection domain: userspace virtio-net + tcpip_min.
 *
 * Caps (see net_pd.system):
 *   ioport id=0 0xCF8/0xCFC  PCI config mechanism #1
 *   ioport id=1 0x3F8        COM1 serial log (polling)
 *   ioport id=2 0xC000       virtio-net legacy BAR0 I/O (QEMU pc assigns
 *                           0xC000 to the first/only virtio-net-pci; the PD
 *                           re-reads BAR0 from config space and logs it,
 *                           and aborts using the device if it differs)
 *   memory_region "dma"      DMA RAM for virtqueues/buffers; its physical
 *                           base is injected by the Microkit tool
 *                           (dma_paddr) and programmed into QUEUE_PFN.
 *
 * Flow: PCI scan -> enable IO/MEM/BUSMASTER -> vnl_init (legacy polling)
 * -> DNS resolve ("localhost" via 10.0.2.3 slirp) -> HTTP GET to
 * 10.0.2.2:F5_HTTP_PORT -> print title + first body bytes on COM1.
 * Optional TLS pass compiled only with -DF5_WITH_TLS=1 (see RESULT.md).
 *
 * SPDX-License-Identifier: BSD-2-Clause (Microkit pattern) / MIT (code)
 */
#include <microkit.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#include "../src/net/tcpip_min.h"
#include "../src/net/dns_min.h"
#include "../src/net/net_api.h"
#include "../src/driver/virtio_net_legacy.h"
#if defined(F5_WITH_TLS) && F5_WITH_TLS
#include "../src/tls/tls_client.h"
extern const char f5_tls_ca_pem[];
extern const unsigned int f5_tls_ca_pem_len;
#endif

uint64_t pci_ioport_id;
uint64_t pci_ioport_addr;
uint64_t serial_ioport_id;
uint64_t serial_ioport_addr;
uint64_t bar_ioport_id;
uint64_t bar_ioport_addr;

/* injected by Microkit tool from <memory_region name="dma"> */
uintptr_t dma_vaddr;
uintptr_t dma_paddr;

/* ---- COM1 log ---- */
static void ser_putc(char ch)
{
    uint32_t spins = 0;
    while (spins < 100000u) {
        uint8_t lsr = (uint8_t)microkit_x86_ioport_read_8(
            (microkit_ioport)serial_ioport_id, (seL4_Word)(serial_ioport_addr + 5u));
        if (lsr & 0x20u) break;
        spins++;
    }
    microkit_x86_ioport_write_8((microkit_ioport)serial_ioport_id,
                                (seL4_Word)(serial_ioport_addr), (uint8_t)ch);
}
static void log_str(const char *s)
{
    while (*s) { if (*s == '\n') ser_putc('\r'); ser_putc(*s++); }
}
static void pdlog(const char *fmt, ...)
{
    char buf[384];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    log_str(buf);
}

/* ---- PCI config via ioport cap id=0 ---- */
static uint32_t pci_read32(uint32_t dev, uint32_t fun, uint32_t reg)
{
    uint32_t address = 0x80000000u | ((dev & 0x1fu) << 11) | ((fun & 7u) << 8) | (reg & 0xfcu);
    microkit_x86_ioport_write_32((microkit_ioport)pci_ioport_id, (seL4_Word)pci_ioport_addr, address);
    return (uint32_t)microkit_x86_ioport_read_32((microkit_ioport)pci_ioport_id,
                                                 (seL4_Word)(pci_ioport_addr + 4u));
}
static void pci_write32(uint32_t dev, uint32_t fun, uint32_t reg, uint32_t v)
{
    uint32_t address = 0x80000000u | ((dev & 0x1fu) << 11) | ((fun & 7u) << 8) | (reg & 0xfcu);
    microkit_x86_ioport_write_32((microkit_ioport)pci_ioport_id, (seL4_Word)pci_ioport_addr, address);
    microkit_x86_ioport_write_32((microkit_ioport)pci_ioport_id, (seL4_Word)(pci_ioport_addr + 4u), v);
}

/* ---- virtio BAR0 I/O via ioport cap id=2 (offsets relative) ---- */
static uint16_t bar_base_for_ops;
typedef struct { uint16_t dummy; } bar_ctx_t;
static uint32_t bar_in32(void *c, uint32_t off){ (void)c; return (uint32_t)microkit_x86_ioport_read_32((microkit_ioport)bar_ioport_id,(seL4_Word)(bar_ioport_addr+off)); }
static uint16_t bar_in16(void *c, uint32_t off){ (void)c; return (uint16_t)microkit_x86_ioport_read_16((microkit_ioport)bar_ioport_id,(seL4_Word)(bar_ioport_addr+off)); }
static uint8_t  bar_in8(void *c, uint32_t off){ (void)c; return (uint8_t)microkit_x86_ioport_read_8((microkit_ioport)bar_ioport_id,(seL4_Word)(bar_ioport_addr+off)); }
static void bar_out32(void *c, uint32_t off, uint32_t v){ (void)c; microkit_x86_ioport_write_32((microkit_ioport)bar_ioport_id,(seL4_Word)(bar_ioport_addr+off),v); }
static void bar_out16(void *c, uint32_t off, uint16_t v){ (void)c; microkit_x86_ioport_write_16((microkit_ioport)bar_ioport_id,(seL4_Word)(bar_ioport_addr+off),v); }
static void bar_out8(void *c, uint32_t off, uint8_t v){ (void)c; microkit_x86_ioport_write_8((microkit_ioport)bar_ioport_id,(seL4_Word)(bar_ioport_addr+off),v); }

/* ---- frame glue between virtio driver and tcpip_min callbacks ---- */
#define SW_FRAMES 16
static uint8_t sw_frames[SW_FRAMES][1518];
static uint16_t sw_len[SW_FRAMES];
static unsigned sw_head, sw_tail, sw_count;
static vnl_dev_t vdev;
static unsigned dbg_tx_ok, dbg_rx_seen;
static uint16_t dbg_last_etype;

static void on_rx_frame(void *ctx, const uint8_t *f, size_t len)
{
    (void)ctx;
    dbg_rx_seen++;
    if (len >= 14) dbg_last_etype = (uint16_t)(((uint16_t)f[12] << 8) | f[13]);
    if (dbg_rx_seen <= 3) pdlog("F5PD RAW rx#%u len=%u etype=0x%x\n", dbg_rx_seen, (unsigned)len, dbg_last_etype);
    if (sw_count >= SW_FRAMES || len > 1518) return;
    memcpy(sw_frames[sw_tail], f, len);
    sw_len[sw_tail] = (uint16_t)len;
    sw_tail = (sw_tail + 1) % SW_FRAMES;
    sw_count++;
}
static int drv_tx(const uint8_t *f, size_t len, void *ctx)
{
    (void)ctx;
    int r = vnl_send_frame(&vdev, f, len);
    if (r == 0) dbg_tx_ok++;
    return r == 0 ? (int)len : -1;
}
static int drv_rx(uint8_t *f, size_t cap, void *ctx)
{
    (void)ctx;
    /* spin-poll briefly: slirp/QEMU is asynchronous vs. our rounds */
    for (long spin = 0; spin < 400000 && sw_count == 0; spin++) {
        vnl_poll_rx(&vdev, on_rx_frame, NULL);
        vnl_poll_tx(&vdev);
    }
    if (sw_count == 0) return 0;
    size_t len = sw_len[sw_head];
    if (len > cap) len = cap;
    memcpy(f, sw_frames[sw_head], len);
    sw_head = (sw_head + 1) % SW_FRAMES;
    sw_count--;
    return (int)len;
}

#ifndef F5_HTTP_PORT
#define F5_HTTP_PORT 18080
#endif
#ifndef F5_TLS_PORT
#define F5_TLS_PORT 18443
#endif

#if defined(F5_WITH_TLS) && F5_WITH_TLS
/* Ubuntu libcrypto.a objects are built with -fstack-protector: every
 * function reads its canary from %fs:0x28, and a few __thread variables
 * sit at small positive TP offsets (0x6e/0x74, measured). A Microkit PD
 * starts with fs_base=0, so the first OpenSSL call faults (iter-7d).
 * Install a minimal fake TCB: one zeroed page, self-pointer at +0,
 * canary at +0x28, then wrfsbase (QEMU cpu has +fsgsbase). */
static uint8_t f5_tls_block[4096] __attribute__((aligned(4096)));
static void f5_setup_fake_tls(void)
{
    uint64_t *tp = (uint64_t *)f5_tls_block;
    tp[0] = (uint64_t)f5_tls_block;
    tp[0x28/8] = 0x5f5f13579bdf2468ULL;
    __asm__ volatile("wrfsbase %0" :: "r"((uint64_t)f5_tls_block) : "memory");
}
#endif

void init(void)
{
#if defined(F5_WITH_TLS) && F5_WITH_TLS
    f5_setup_fake_tls();
#endif
    pdlog("F5PD net_pd start (virtio-net legacy polling, userspace)\n");
    pdlog("F5PD ioports pci=0x%x serial=0x%x bar=0x%x dma_vaddr=0x%x dma_paddr=0x%x dma_need=0x%x\n",
         (unsigned)pci_ioport_addr, (unsigned)serial_ioport_addr, (unsigned)bar_ioport_addr,
         (unsigned)dma_vaddr, (unsigned)dma_paddr, (unsigned)vnl_dma_size_needed());

    /* PCI scan for virtio-net */
    uint32_t found_dev = 0xffffffffu, found_fun = 0, bar0 = 0, cmd = 0;
    int found = 0;
    for (uint32_t dev = 0; dev < 32; dev++) {
        uint32_t id = pci_read32(dev, 0, 0);
        if ((id & 0xffffu) != 0x1af4u) continue;
        uint32_t device = (id >> 16) & 0xffffu;
        uint32_t bb0 = pci_read32(dev, 0, 0x10);
        uint32_t bb1 = pci_read32(dev, 0, 0x14);
        uint32_t cc = pci_read32(dev, 0, 0x08);
        pdlog("F5PD PCI %u:0 vendor=0x1af4 device=0x%x class=0x%x BAR0=0x%x BAR1=0x%x\n",
             dev, device, (cc >> 24) & 0xffu, bb0, bb1);
        if (device == 0x1000u && !found) {
            found = 1; found_dev = dev; found_fun = 0; bar0 = bb0;
            cmd = pci_read32(dev, 0, 0x04);
        }
    }
    if (!found) { pdlog("F5PD FAIL no virtio-net legacy (1af4:1000)\n"); return; }
    bar_base_for_ops = (uint16_t)(bar0 & ~3u);
    pdlog("F5PD virtio-net at %u:0 BAR0io=0x%x cmd=0x%x cap_ioport=0x%x\n",
         found_dev, bar_base_for_ops, cmd & 0xffffu, (unsigned)bar_ioport_addr);
    if (bar_base_for_ops != (uint16_t)bar_ioport_addr) {
        pdlog("F5PD FAIL BAR0 base != .system ioport addr (adjust net_pd.system)\n");
        return;
    }
    /* enable IO space + MEM space + BUS MASTER (DMA) */
    pci_write32(found_dev, found_fun, 0x04, cmd | 0x7u);
    pdlog("F5PD PCI command now 0x%x\n", pci_read32(found_dev, 0, 0x04) & 0xffffu);

    bar_ctx_t bctx; (void)bctx;
    vnl_io_ops_t io = { .ctx = NULL,
        .in32 = bar_in32, .in16 = bar_in16, .in8 = bar_in8,
        .out32 = bar_out32, .out16 = bar_out16, .out8 = bar_out8 };
    uint8_t mac[6];
    int vr = vnl_init(&vdev, &io, (uint8_t *)dma_vaddr, (uint64_t)dma_paddr,
                      vnl_dma_size_needed(), mac);
    pdlog("F5PD vnl_init=%d features=0x%x qnum_rx=%u qnum_tx=%u mac=%02x:%02x:%02x:%02x:%02x:%02x\n", vr,
         vdev.host_features, vdev.qnum_rx, vdev.qnum_tx, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    if (vr != 0) { pdlog("F5PD FAIL vnl_init\n"); return; }

    tcpip_stack_t st; tcpip_config_t cfg; memset(&cfg, 0, sizeof(cfg));
    cfg.ip = tcpip_parse_ipv4("10.0.2.15");
    cfg.netmask = tcpip_parse_ipv4("255.255.255.0");
    cfg.gateway = tcpip_parse_ipv4("10.0.2.2");
    cfg.dns = tcpip_parse_ipv4("10.0.2.3");
    memcpy(cfg.mac, mac, 6);
    tcpip_stack_init(&st, &cfg);

    /* RAW ARP probe (diagnostics iter-6f): send ARP for gateway, spin-poll. */
    {
        uint8_t arpfrm[64];
        size_t alen = tcpip_build_arp_request(&st, cfg.gateway, arpfrm, sizeof(arpfrm));
        int tr = drv_tx(arpfrm, alen, NULL);
        long spins = 0;
        while (sw_count == 0 && spins < 3000000L) {
            vnl_poll_rx(&vdev, on_rx_frame, NULL);
            vnl_poll_tx(&vdev);
            spins++;
        }
        uint16_t *used_idx_ptr = (uint16_t *)((uint8_t *)vdev.rxq.used + 2);
        pdlog("F5PD RAWARP tx_ret=%d alen=%u spins=%ld tx_ok=%u rx_seen=%u sw=%u last_etype=0x%x status=0x%x isr=0x%x rx_used_idx=%u rx_last=%u\n",
              tr, (unsigned)alen, spins, dbg_tx_ok, dbg_rx_seen, sw_count, dbg_last_etype,
              bar_in8(NULL, 0x12), bar_in8(NULL, 0x13), *used_idx_ptr, vdev.rxq.last_used);
    }

    /* 1) DNS over slirp 10.0.2.3 */
    uint32_t resolved = 0; dns_a_result_t dr;
    int dok = dns_resolve_a(&st, "localhost", cfg.dns, drv_tx, drv_rx, NULL, &resolved, 3000, &dr);
    char ipbuf[20]; tcpip_format_ipv4(resolved, ipbuf, sizeof(ipbuf));
    pdlog("F5PD DNS localhost -> %s ok=%d rcode=%u err=%s stack=%s\n",
         ipbuf, dok, dr.rcode, dr.error[0] ? dr.error : "-", tcpip_last_error(&st));

    /* 2) Plain HTTP GET to host http.server via 10.0.2.2 */
    char body[8192]; size_t blen = 0;
    int status = tcpip_http_get(&st, cfg.gateway, (uint16_t)F5_HTTP_PORT, "localhost", "/",
                                drv_tx, drv_rx, NULL, body, sizeof(body), &blen, 3000);
    pdlog("F5PD HTTP status=%d body_len=%u stack=%s\n", status, (unsigned)blen, tcpip_last_error(&st));
    if (status == 200) {
        const char *t = strstr(body, "<title>");
        if (t) {
            char title[128]; size_t i = 0;
            t += 7;
            while (*t && *t != '<' && i + 1 < sizeof(title)) title[i++] = *t++;
            title[i] = 0;
            pdlog("F5PD HTTP title=%s\n", title);
        }
        log_str("F5PD HTTP body[:200]=");
        for (size_t bi = 0; bi < blen && bi < 200; bi++) ser_putc(body[bi] == '\n' ? '\n' : body[bi]);
        log_str("\n");
    }

#if defined(F5_WITH_TLS) && F5_WITH_TLS
    /* 3) TLS pass (only when built with OpenSSL; see RESULT.md) */
    {
        tcpip_stack_t st2; tcpip_stack_init(&st2, &cfg);
        net_conn_t nc; net_conn_init(&nc, &st2, drv_tx, drv_rx, NULL);
        nc.idle_rounds = 3000;
        int cr = net_connect_tcp(&nc, cfg.gateway, (uint16_t)F5_TLS_PORT);
        pdlog("F5PD TLS tcp connect=%d err=%s\n", cr, net_conn_error(&nc));
        if (cr == 0) {
            char tbody[8192]; size_t tlen = 0; char terr[256];
            pdlog("F5PD TLS calling tls_http_get (handshake begin)\n");
            int ts = tls_http_get(&nc, "localhost", f5_tls_ca_pem, f5_tls_ca_pem_len,
                                  true, "localhost", "/", tbody, sizeof(tbody), &tlen,
                                  terr, sizeof(terr));
            pdlog("F5PD TLS status=%d body_len=%u err=%s\n", ts, (unsigned)tlen, terr);
            if (ts == 200) {
                const char *t = strstr(tbody, "<title>");
                if (t) {
                    char title[128]; size_t i = 0; t += 7;
                    while (*t && *t != '<' && i + 1 < sizeof(title)) title[i++] = *t++;
                    title[i] = 0;
                    pdlog("F5PD TLS title=%s\n", title);
                }
                log_str("F5PD TLS body[:200]=");
                for (size_t bi = 0; bi < tlen && bi < 200; bi++) ser_putc(tbody[bi]);
                log_str("\n");
            }
        }
    }
#endif
    pdlog("F5PD done (http_status=%d dns_ok=%d)\n", status, dok != 0);
}

void notified(microkit_channel ch) { (void)ch; }

#if defined(F5_WITH_TLS) && F5_WITH_TLS
void f5_tls_debug(const char *s) { pdlog("F5PD TLSDBG %s\n", s); }
#endif
