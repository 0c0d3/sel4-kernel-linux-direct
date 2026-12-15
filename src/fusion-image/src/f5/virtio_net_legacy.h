/*
 * virtio_net_legacy.h - Minimal virtio-net LEGACY PCI (transitional,
 * device 1AF4:1000) polling driver for userspace (seL4 PD / host test).
 *
 * Built on the concepts in ../../lfs-on-sel4/src/virtio/virtio_net.{c,h}
 * and virtio_pci_legacy.h (register offsets, split virtqueues, 10-byte
 * virtio_net_hdr) but implemented fresh for the legacy BAR0-I/O transport:
 * the skeleton assumed MMIO-style ops + pre-bound queues and has no
 * queue-PFN programming, so it cannot drive a transitional device as-is.
 *
 * Polling only (no IRQ cap needed): RX buffers are primed, completions are
 * harvested from the used ring. DMA memory is caller-supplied together
 * with its guest-physical base (Microkit memory_region region_paddr, or a
 * host allocation in tests); descriptors carry guest-physical addresses.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef F5_VIRTIO_NET_LEGACY_H
#define F5_VIRTIO_NET_LEGACY_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define VNL_QN          32u     /* max in-flight buffers used per queue */
#define VNL_QNUM_MAX    256u    /* layout sized for device QUEUE_NUM up to this */
#define VNL_BUF_SIZE    2048u   /* per-frame DMA buffer (incl. 10B hdr) */
#define VNL_HDR_LEN     10u
#define VNL_FRAME_MAX   (VNL_BUF_SIZE - VNL_HDR_LEN)

/* Legacy virtio PCI BAR0 offsets */
#define VNL_HOST_FEATURES   0x00u
#define VNL_GUEST_FEATURES  0x04u
#define VNL_QUEUE_PFN       0x08u
#define VNL_QUEUE_NUM       0x0cu
#define VNL_QUEUE_SEL       0x0eu
#define VNL_QUEUE_NOTIFY    0x10u
#define VNL_STATUS          0x12u
#define VNL_ISR             0x13u
#define VNL_DEVICE_CFG      0x14u

#define VNL_F_MAC     (1u << 5)
#define VNL_F_STATUS  (1u << 16)

typedef struct vnl_io_ops {
    void *ctx;
    uint32_t (*in32)(void *ctx, uint32_t off);
    uint16_t (*in16)(void *ctx, uint32_t off);
    uint8_t  (*in8)(void *ctx, uint32_t off);
    void (*out32)(void *ctx, uint32_t off, uint32_t v);
    void (*out16)(void *ctx, uint32_t off, uint16_t v);
    void (*out8)(void *ctx, uint32_t off, uint8_t v);
} vnl_io_ops_t;

typedef void (*vnl_rx_cb)(void *ctx, const uint8_t *frame, size_t len);

typedef struct vnl_queue {
    uint16_t num;           /* device QUEUE_NUM: layout descriptor count */
    uint8_t *base;          /* vaddr in DMA region */
    uint64_t paddr;
    size_t size;            /* page-aligned footprint */
    /* sub-structures (pointers into base) */
    uint8_t *desc;          /* 16B each */
    uint8_t *avail;
    uint8_t *used;
    uint16_t avail_idx;     /* next avail index to publish */
    uint16_t last_used;     /* next used index to harvest */
} vnl_queue_t;

typedef struct vnl_dev {
    vnl_io_ops_t io;
    vnl_queue_t rxq, txq;
    uint8_t *dma_vaddr;
    uint64_t dma_paddr;
    size_t dma_size;
    uint8_t *rx_buf_base;   /* VNL_QN * VNL_BUF_SIZE */
    uint8_t *tx_buf_base;
    bool tx_in_use[VNL_QN];
    uint8_t mac[6];
    uint32_t host_features;
    uint16_t qnum_rx, qnum_tx;
    uint64_t dbg_desc_addr; uint32_t dbg_desc_len; int dbg_slot; /* readback pre-notify */
    bool ready;
    void (*logf)(void *ctx, const char *line);
    void *log_ctx;
} vnl_dev_t;

/* DMA bytes needed for queues+buffers. */
size_t vnl_dma_size_needed(void);

/* Full init: feature negotiation, queue PFNs, RX priming, DRIVER_OK.
 * dma_* must point to zeroed, coherent RAM (size >= vnl_dma_size_needed()).
 * Returns 0 on success. mac_out filled from device config. */
int vnl_init(vnl_dev_t *dev, const vnl_io_ops_t *io,
             uint8_t *dma_vaddr, uint64_t dma_paddr, size_t dma_size,
             uint8_t mac_out[6]);

/* Send one Ethernet frame. Spins (bounded) polling TX completions. 0 ok. */
int vnl_send_frame(vnl_dev_t *dev, const uint8_t *frame, size_t len);

/* Harvest RX completions, invoking cb per frame and reposting buffers.
 * Returns frames delivered. */
int vnl_poll_rx(vnl_dev_t *dev, vnl_rx_cb cb, void *cb_ctx);

/* Harvest TX completions. Returns completions seen. */
int vnl_poll_tx(vnl_dev_t *dev);

#endif
