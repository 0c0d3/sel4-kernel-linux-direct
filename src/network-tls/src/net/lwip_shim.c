/*
 * Minimal lwIP/virtio-net integration shim (host-runnable demo).
 * SPDX-License-Identifier: MIT
 */
#include "lwip_shim.h"

#include <string.h>
#include <stdio.h>

static void set_err(lfs_net_shim_t *s, const char *msg)
{
    if (!s) return;
    snprintf(s->last_error, sizeof(s->last_error), "%s", msg ? msg : "error");
}

void lfs_net_shim_init(lfs_net_shim_t *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->link_up = true;
    set_err(s, "ok");
}

void lfs_net_shim_set_link(lfs_net_shim_t *s, bool up)
{
    if (!s) return;
    s->link_up = up;
}

bool lfs_net_shim_link_up(const lfs_net_shim_t *s)
{
    return s && s->link_up;
}

static bool ring_push(lfs_net_frame_t *ring, unsigned *head, unsigned *tail, unsigned *count,
                      const uint8_t *data, size_t len, lfs_net_shim_t *s, const char *full_msg)
{
    if (!ring || !head || !tail || !count || !data) { set_err(s, "bad arg"); return false; }
    if (len == 0 || len > LFS_NET_MTU) { set_err(s, "bad frame len"); return false; }
    if (*count >= LFS_NET_RING) { set_err(s, full_msg); return false; }
    lfs_net_frame_t *f = &ring[*tail];
    memcpy(f->data, data, len);
    f->len = len;
    *tail = (*tail + 1u) % LFS_NET_RING;
    (*count)++;
    set_err(s, "ok");
    return true;
}

static bool ring_pop(lfs_net_frame_t *ring, unsigned *head, unsigned *tail, unsigned *count,
                     uint8_t *out, size_t out_cap, size_t *out_len, lfs_net_shim_t *s)
{
    if (!ring || !head || !tail || !count || !out || !out_len) { set_err(s, "bad arg"); return false; }
    if (*count == 0) { set_err(s, "empty"); return false; }
    lfs_net_frame_t *f = &ring[*head];
    if (out_cap < f->len) { set_err(s, "out too small"); return false; }
    memcpy(out, f->data, f->len);
    *out_len = f->len;
    f->len = 0;
    *head = (*head + 1u) % LFS_NET_RING;
    (*count)--;
    set_err(s, "ok");
    return true;
}

bool lfs_net_shim_rx_push(lfs_net_shim_t *s, const uint8_t *data, size_t len)
{
    if (!s) return false;
    if (!s->link_up) { set_err(s, "link down"); return false; }
    return ring_push(s->rx, &s->rx_head, &s->rx_tail, &s->rx_count, data, len, s, "rx full");
}

bool lfs_net_shim_rx_pop(lfs_net_shim_t *s, uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (!s) return false;
    return ring_pop(s->rx, &s->rx_head, &s->rx_tail, &s->rx_count, out, out_cap, out_len, s);
}

bool lfs_net_shim_tx_push(lfs_net_shim_t *s, const uint8_t *data, size_t len)
{
    if (!s) return false;
    return ring_push(s->tx, &s->tx_head, &s->tx_tail, &s->tx_count, data, len, s, "tx full");
}

bool lfs_net_shim_tx_pop(lfs_net_shim_t *s, uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (!s) return false;
    return ring_pop(s->tx, &s->tx_head, &s->tx_tail, &s->tx_count, out, out_cap, out_len, s);
}

const char *lfs_net_shim_last_error(const lfs_net_shim_t *s)
{
    return (s && s->last_error[0]) ? s->last_error : "unknown";
}
