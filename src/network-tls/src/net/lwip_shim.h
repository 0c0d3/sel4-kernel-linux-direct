/*
 * Minimal lwIP/virtio-net integration shim (host-runnable demo).
 *
 * This is NOT lwIP. It provides a tiny frame ring interface that mirrors the
 * shape an adapter would need: push RX frames, pop TX frames. Intended as an
 * integration-ready seam for seL4 + virtio-net; the real TCP/IP stack is
 * intentionally not claimed here.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LFS_NET_LWIP_SHIM_H
#define LFS_NET_LWIP_SHIM_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define LFS_NET_MTU 1514u
#define LFS_NET_RING 8u

typedef struct lfs_net_frame {
    uint8_t data[LFS_NET_MTU];
    size_t len;
} lfs_net_frame_t;

typedef struct lfs_net_shim {
    lfs_net_frame_t rx[LFS_NET_RING];
    unsigned rx_head;
    unsigned rx_tail;
    unsigned rx_count;
    lfs_net_frame_t tx[LFS_NET_RING];
    unsigned tx_head;
    unsigned tx_tail;
    unsigned tx_count;
    bool link_up;
    char last_error[96];
} lfs_net_shim_t;

void lfs_net_shim_init(lfs_net_shim_t *s);
void lfs_net_shim_set_link(lfs_net_shim_t *s, bool up);
bool lfs_net_shim_link_up(const lfs_net_shim_t *s);

/* Push an incoming ethernet frame (returns false if ring full/invalid). */
bool lfs_net_shim_rx_push(lfs_net_shim_t *s, const uint8_t *data, size_t len);
/* Pop next incoming frame. */
bool lfs_net_shim_rx_pop(lfs_net_shim_t *s, uint8_t *out, size_t out_cap, size_t *out_len);

/* Queue an outgoing frame (returns false if ring full/invalid). */
bool lfs_net_shim_tx_push(lfs_net_shim_t *s, const uint8_t *data, size_t len);
/* Pop next outgoing frame (driver side). */
bool lfs_net_shim_tx_pop(lfs_net_shim_t *s, uint8_t *out, size_t out_cap, size_t *out_len);

const char *lfs_net_shim_last_error(const lfs_net_shim_t *s);

#endif /* LFS_NET_LWIP_SHIM_H */
