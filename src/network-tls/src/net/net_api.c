/*
 * net_api.c - see net_api.h. SPDX-License-Identifier: MIT
 * Reuses tcpip_min unchanged for all wire behaviour; this file only adds
 * connect/send/recv pumping loops built on its frame callbacks.
 */
#include "net_api.h"
#include <string.h>
#include <stdio.h>

static void set_err(net_conn_t *c, const char *m)
{
    if (c) snprintf(c->last_error, sizeof(c->last_error), "%s", m ? m : "error");
}

void net_conn_init(net_conn_t *c, tcpip_stack_t *st, tcpip_tx_fn tx, tcpip_rx_fn rx, void *io_ctx)
{
    memset(c, 0, sizeof(*c));
    c->st = st; c->tx = tx; c->rx = rx; c->io_ctx = io_ctx;
    c->idle_rounds = 400;
    set_err(c, "ok");
}

const char *net_conn_error(const net_conn_t *c) { return c ? c->last_error : "null"; }

int net_pump_once(net_conn_t *c)
{
    uint8_t frame[TCPIP_FRAME_MAX];
    uint8_t reply[TCPIP_FRAME_MAX];
    int r = c->rx(frame, sizeof(frame), c->io_ctx);
    if (r <= 0) return 0;
    size_t rep = tcpip_handle_frame(c->st, frame, (size_t)r, reply, sizeof(reply));
    if (rep > 0) c->tx(reply, rep, c->io_ctx);
    return r;
}

static uint32_t route_nhop(const tcpip_stack_t *st, uint32_t dst)
{
    uint32_t mask = st->cfg.netmask ? st->cfg.netmask : 0xFFFFFF00u;
    return ((dst & mask) == (st->cfg.ip & mask)) ? dst : st->cfg.gateway;
}

int net_connect_tcp(net_conn_t *c, uint32_t remote_ip, uint16_t remote_port)
{
    tcpip_stack_t *st = c->st;
    uint8_t frame[TCPIP_FRAME_MAX];
    uint32_t nhop = route_nhop(st, remote_ip);
    bool need_mac = (nhop == remote_ip)
        ? !(st->arp_reply_ready && st->arp_reply_ip == nhop)
        : !st->gateway_mac_known;
    c->remote_ip = remote_ip; c->remote_port = remote_port; c->connected = false;

    if (need_mac) {
        size_t flen = tcpip_build_arp_request(st, nhop, frame, sizeof(frame));
        if (!flen) { set_err(c, "arp build"); return -1; }
        st->arp_pending = true; st->arp_pending_ip = nhop;
        c->tx(frame, flen, c->io_ctx);
        for (long i = 0; i < c->idle_rounds; i++) {
            net_pump_once(c);
            bool ok = (nhop == remote_ip)
                ? (st->arp_reply_ready && st->arp_reply_ip == nhop)
                : st->gateway_mac_known;
            if (ok) break;
            if (i + 1 == c->idle_rounds) { set_err(c, "arp timeout"); return -2; }
        }
    }
    size_t flen = tcpip_tcp_connect(st, remote_ip, remote_port, 0, frame, sizeof(frame));
    if (!flen) { set_err(c, tcpip_last_error(st)); return -1; }
    c->tx(frame, flen, c->io_ctx);
    for (long i = 0; i < c->idle_rounds; i++) {
        net_pump_once(c);
        if (tcpip_tcp_is_established(st)) { c->connected = true; set_err(c, "ok"); return 0; }
        if (st->sock.rst_received) { set_err(c, "connect rst"); return -1; }
    }
    set_err(c, "syn timeout");
    return -2;
}

int net_recv(net_conn_t *c, uint8_t *buf, size_t cap)
{
    if (!c->connected && !tcpip_tcp_is_established(c->st)) { /* allow recv after FIN */ }
    size_t got = 0;
    long idle = 0;
    while (got < cap) {
        size_t n = tcpip_tcp_recv(c->st, buf + got, cap - got);
        if (n > 0) { got += n; idle = 0; continue; }
        if (c->st->sock.fin_received && tcpip_tcp_recv(c->st, buf, 0) == 0 &&
            !tcpip_tcp_has_data(c->st)) {
            return (int)got; /* 0 == EOF when got==0 */
        }
        if (c->st->sock.rst_received) { set_err(c, "recv rst"); return got ? (int)got : -1; }
        if (++idle > c->idle_rounds) { set_err(c, "recv idle timeout"); return got ? (int)got : -2; }
        int r = net_pump_once(c);
        (void)r;
        if (got > 0) {
            /* return short read promptly; caller (BIO/HTTP) loops */
            size_t n2 = tcpip_tcp_recv(c->st, buf + got, cap - got);
            if (n2 > 0) got += n2;
            if (got > 0) return (int)got;
        }
    }
    return (int)got;
}

int net_send_all(net_conn_t *c, const uint8_t *buf, size_t len)
{
    size_t off = 0;
    uint8_t frame[TCPIP_FRAME_MAX];
    while (off < len) {
        size_t chunk = len - off; if (chunk > 1000) chunk = 1000;
        size_t q = tcpip_tcp_queue_send(c->st, buf + off, chunk);
        if (q == 0) { set_err(c, "queue_send 0 (not established?)"); return -1; }
        size_t flen = tcpip_tcp_build_next(c->st, frame, sizeof(frame));
        if (!flen) { set_err(c, "build_next 0"); return -1; }
        c->tx(frame, flen, c->io_ctx);
        off += q;
        /* pump until ACK clears the tx buffer (or idle timeout) */
        long idle = 0;
        while (c->st->sock.tx_len > 0 && c->st->sock.tx_sent > 0) {
            if (++idle > c->idle_rounds) { set_err(c, "send ack timeout"); return -2; }
            net_pump_once(c);
            /* drain any early reply data is harmless: stays in rx_buf */
            tcpip_tcp_state_t s = c->st->sock.state;
            if (s == TCPIP_TCP_CLOSE_WAIT) break; /* peer half-closed; continue */
            if (c->st->sock.rst_received) { set_err(c, "send rst"); return -1; }
        }
        /* if peer sent FIN before ACK seen, tx may remain; proceed anyway */
        if (c->st->sock.state == TCPIP_TCP_CLOSE_WAIT) { /* fallthrough */ }
    }
    return (int)len;
}

int net_close(net_conn_t *c)
{
    uint8_t frame[TCPIP_FRAME_MAX];
    size_t flen = tcpip_tcp_close(c->st, frame, sizeof(frame));
    if (flen > 0) c->tx(frame, flen, c->io_ctx);
    for (long i = 0; i < 50; i++) {
        net_pump_once(c);
        if (tcpip_tcp_is_closed(c->st)) break;
    }
    c->connected = false;
    return 0;
}

bool net_poll_readable(const net_conn_t *c)
{
    return c && c->st && (tcpip_tcp_has_data(c->st) || c->st->sock.fin_received);
}
