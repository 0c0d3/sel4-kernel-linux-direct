/*
 * virtio_net_legacy.c - see header. SPDX-License-Identifier: MIT
 * Legacy split-virtqueue layout (virtio legacy PCI):
 *   queue = align4096( desc[num] (16B) | avail | used )
 *   avail = flags u16 | idx u16 | ring[num] u16 | used_event u16
 *   used  = flags u16 | idx u16 | {id u32,len u32}[num] | avail_event u16
 * The layout MUST be sized by the device QUEUE_NUM (iter-6d bug: sizing
 * it with our in-flight subset (32) while QEMU virtio-net advertises 256
 * shifts every ring offset as far as the device is concerned).
 * We prime/use at most VNL_QN descriptors but allocate the full layout.
 */
#include "virtio_net_legacy.h"
#include <string.h>

struct vring_desc { uint64_t addr; uint32_t len; uint16_t flags; uint16_t next; } __attribute__((packed));
struct vring_avail { uint16_t flags; uint16_t idx; uint16_t ring[]; } __attribute__((packed));
struct vring_used { uint16_t flags; uint16_t idx; struct { uint32_t id; uint32_t len; } ring[]; } __attribute__((packed));

#define DESC_F_WRITE 2u
#define ST_ACK 1u
#define ST_DRIVER 2u
#define ST_DRIVER_OK 4u

static size_t align_up(size_t v, size_t a){ return (v + a - 1) & ~(a - 1); }

/* Legacy layout as implemented by QEMU virtio-pci (empirically verified
 * iter-6n: used-ring idx appears at queue_base+8192 for num=256, i.e.
 * used is page-aligned after avail, NOT packed right after avail):
 *   desc  @ 0
 *   avail @ desc_size
 *   used  @ align4096(avail_end)
 * Sizing 'used' packed after avail (first version) made the device write
 * completions 4KiB into our next queue/buffer region. */
static size_t avail_size_calc(uint16_t num){ return 2 + 2 + 2 * (size_t)num + 2; }
static size_t used_offset_calc(uint16_t num)
{
    size_t desc = (size_t)num * sizeof(struct vring_desc);
    return align_up(desc + avail_size_calc(num), 4096);
}
static size_t queue_footprint(uint16_t num)
{
    size_t used = 2 + 2 + 8 * (size_t)num + 2;
    return align_up(used_offset_calc(num) + used, 4096);
}

size_t vnl_dma_size_needed(void)
{
    return align_up(2 * queue_footprint(VNL_QNUM_MAX), 4096) + 2 * VNL_QN * VNL_BUF_SIZE;
}

static void setup_queue_ptrs(vnl_queue_t *q, uint16_t num, uint8_t *base, uint64_t paddr, size_t fp)
{
    size_t desc_sz = (size_t)num * sizeof(struct vring_desc);
    size_t avail_sz = avail_size_calc(num);
    q->num = num;
    q->base = base; q->paddr = paddr; q->size = fp;
    q->desc = base;
    q->avail = base + desc_sz;
    q->used = base + used_offset_calc(num); (void)avail_sz;
    q->avail_idx = 0; q->last_used = 0;
}

static void notify(vnl_dev_t *d, uint16_t q)
{
    __asm__ __volatile__("" ::: "memory");
    d->io.out16(d->io.ctx, VNL_QUEUE_NOTIFY, q);
}

static void push_avail(vnl_queue_t *q, uint16_t desc_id)
{
    struct vring_avail *av = (struct vring_avail *)q->avail;
    av->ring[q->avail_idx % q->num] = desc_id;
    __asm__ __volatile__("" ::: "memory");
    av->idx = (uint16_t)(q->avail_idx + 1);
    q->avail_idx = (uint16_t)(q->avail_idx + 1);
}

int vnl_init(vnl_dev_t *dev, const vnl_io_ops_t *io,
             uint8_t *dma_vaddr, uint64_t dma_paddr, size_t dma_size,
             uint8_t mac_out[6])
{
    memset(dev, 0, sizeof(*dev));
    dev->io = *io;
    dev->dma_vaddr = dma_vaddr; dev->dma_paddr = dma_paddr; dev->dma_size = dma_size;
    if (dma_size < vnl_dma_size_needed()) return -1;
    for (size_t i = 0; i < dma_size; i++) dma_vaddr[i] = 0;

    for (int i = 0; i < 6; i++) dev->mac[i] = io->in8(io->ctx, VNL_DEVICE_CFG + (uint32_t)i);
    if (mac_out) memcpy(mac_out, dev->mac, 6);

    /* queue sizes from device, before layout */
    io->out16(io->ctx, VNL_QUEUE_SEL, 0);
    dev->qnum_rx = io->in16(io->ctx, VNL_QUEUE_NUM);
    io->out16(io->ctx, VNL_QUEUE_SEL, 1);
    dev->qnum_tx = io->in16(io->ctx, VNL_QUEUE_NUM);
    if (dev->qnum_rx < 8 || dev->qnum_tx < 8 ||
        dev->qnum_rx > VNL_QNUM_MAX || dev->qnum_tx > VNL_QNUM_MAX) return -2;

    size_t fp_rx = queue_footprint(dev->qnum_rx);
    size_t fp_tx = queue_footprint(dev->qnum_tx);
    setup_queue_ptrs(&dev->rxq, dev->qnum_rx, dma_vaddr, dma_paddr, fp_rx);
    setup_queue_ptrs(&dev->txq, dev->qnum_tx, dma_vaddr + fp_rx, dma_paddr + fp_rx, fp_tx);
    size_t bufs_off = align_up(fp_rx + fp_tx, 4096);
    dev->rx_buf_base = dma_vaddr + bufs_off;
    dev->tx_buf_base = dev->rx_buf_base + VNL_QN * VNL_BUF_SIZE;

    io->out8(io->ctx, VNL_STATUS, 0);
    for (volatile int i = 0; i < 10000; i++) { }
    io->out8(io->ctx, VNL_STATUS, ST_ACK);
    io->out8(io->ctx, VNL_STATUS, ST_ACK | ST_DRIVER);

    dev->host_features = io->in32(io->ctx, VNL_HOST_FEATURES);
    uint32_t guest = dev->host_features & (VNL_F_MAC | VNL_F_STATUS);
    io->out32(io->ctx, VNL_GUEST_FEATURES, guest);

    io->out16(io->ctx, VNL_QUEUE_SEL, 0);
    io->out32(io->ctx, VNL_QUEUE_PFN, (uint32_t)(dev->rxq.paddr >> 12));
    io->out16(io->ctx, VNL_QUEUE_SEL, 1);
    io->out32(io->ctx, VNL_QUEUE_PFN, (uint32_t)(dev->txq.paddr >> 12));

    ((struct vring_avail *)dev->rxq.avail)->flags = 1; /* NO_INTERRUPT */
    ((struct vring_avail *)dev->txq.avail)->flags = 1;

    uint32_t prime = dev->qnum_rx < VNL_QN ? dev->qnum_rx : VNL_QN;
    for (uint32_t i = 0; i < prime; i++) {
        struct vring_desc *desc = (struct vring_desc *)dev->rxq.desc;
        desc[i].addr = dma_paddr + bufs_off + i * VNL_BUF_SIZE;
        desc[i].len = VNL_BUF_SIZE;
        desc[i].flags = DESC_F_WRITE;
        desc[i].next = 0;
        push_avail(&dev->rxq, (uint16_t)i);
    }
    notify(dev, 0);

    io->out8(io->ctx, VNL_STATUS, ST_ACK | ST_DRIVER | ST_DRIVER_OK);
    dev->ready = true;
    return 0;
}

int vnl_poll_tx(vnl_dev_t *dev)
{
    struct vring_used *used = (struct vring_used *)dev->txq.used;
    __asm__ __volatile__("" ::: "memory");
    int done = 0;
    while (dev->txq.last_used != used->idx) {
        uint16_t pos = (uint16_t)(dev->txq.last_used % dev->txq.num);
        uint32_t id = used->ring[pos].id;
        if (id < VNL_QN) dev->tx_in_use[id] = false;
        dev->txq.last_used = (uint16_t)(dev->txq.last_used + 1);
        done++;
    }
    return done;
}

int vnl_send_frame(vnl_dev_t *dev, const uint8_t *frame, size_t len)
{
    if (!dev->ready || len == 0 || len > VNL_FRAME_MAX) return -1;
    int slot = -1;
    for (long spin = 0;; spin++) {
        vnl_poll_tx(dev);
        for (uint32_t i = 0; i < VNL_QN; i++)
            if (!dev->tx_in_use[i]) { slot = (int)i; break; }
        if (slot >= 0) break;
        if (spin > 200000) return -2;
    }
    uint8_t *buf = dev->tx_buf_base + (size_t)slot * VNL_BUF_SIZE;
    memset(buf, 0, VNL_HDR_LEN);
    memcpy(buf + VNL_HDR_LEN, frame, len);
    struct vring_desc *desc = (struct vring_desc *)dev->txq.desc;
    size_t bufs_off = (size_t)(dev->tx_buf_base - dev->dma_vaddr);
    desc[slot].addr = dev->dma_paddr + bufs_off + (size_t)slot * VNL_BUF_SIZE;
    desc[slot].len = (uint32_t)(VNL_HDR_LEN + len);
    desc[slot].flags = 0;
    desc[slot].next = 0;
    dev->tx_in_use[slot] = true;
    dev->dbg_desc_addr = desc[slot].addr; dev->dbg_desc_len = desc[slot].len; dev->dbg_slot = slot;
    __asm__ __volatile__("" ::: "memory");
    push_avail(&dev->txq, (uint16_t)slot);
    dev->dbg_desc_addr = desc[slot].addr; /* post-push_avail, pre-notify */
    notify(dev, 1);
    dev->dbg_desc_len = (uint32_t)desc[slot].addr; /* abuse field: post-notify addr_lo */
    return 0;
}

int vnl_poll_rx(vnl_dev_t *dev, vnl_rx_cb cb, void *cb_ctx)
{
    struct vring_used *used = (struct vring_used *)dev->rxq.used;
    __asm__ __volatile__("" ::: "memory");
    int seen = 0;
    int repost = 0;
    while (dev->rxq.last_used != used->idx) {
        uint16_t pos = (uint16_t)(dev->rxq.last_used % dev->rxq.num);
        uint32_t id = used->ring[pos].id;
        uint32_t ulen = used->ring[pos].len;
        dev->rxq.last_used = (uint16_t)(dev->rxq.last_used + 1);
        if (id >= VNL_QN || ulen <= VNL_HDR_LEN) { seen++; continue; }
        uint8_t *buf = dev->rx_buf_base + (size_t)id * VNL_BUF_SIZE;
        if (cb) cb(cb_ctx, buf + VNL_HDR_LEN, (size_t)ulen - VNL_HDR_LEN);
        struct vring_desc *desc = (struct vring_desc *)dev->rxq.desc;
        size_t bufs_off = (size_t)(dev->rx_buf_base - dev->dma_vaddr);
        desc[id].addr = dev->dma_paddr + bufs_off + (size_t)id * VNL_BUF_SIZE;
        desc[id].len = VNL_BUF_SIZE;
        desc[id].flags = DESC_F_WRITE;
        desc[id].next = 0;
        push_avail(&dev->rxq, (uint16_t)id);
        repost = 1;
        seen++;
    }
    if (repost) notify(dev, 0);
    return seen;
}
