/*
 * net_api.h - Stream/socket-like API over tcpip_min (single active connection).
 *
 * This is the userspace-server-facing layer demanded by F5 point 3: the
 * personality (F2) will expose socket/connect/sendmsg/recvmsg/poll/epoll
 * syscalls that ultimately drive THIS API. Where F2 does not exist yet,
 * INTERFACE.md pins the exact syscall semantics F2 must provide so this
 * code can be re-homed behind them without API change.
 *
 * Blocking semantics (documented in INTERFACE.md):
 *  - net_connect_tcp(): ARP (if needed) + TCP SYN/SYN-ACK/ACK, pumping the
 *    frame callbacks until established, RST, or idle-rounds exhausted.
 *  - net_send_all(): queues <=1000B chunks, emits the segment, pumps until
 *    ACKed (tcpip_min has no retransmit; the peer/engine is reliable local
 *    link + usernet in practice), then next chunk.
 *  - net_recv(): pumps frames, replies ACKs via handle_frame, copies stack
 *    RX data out. Returns >0 bytes, 0 on orderly EOF (peer FIN drained),
 *    -1 on RST/error, -2 on idle timeout.
 *  - net_poll_readable(): true if RX data buffered or FIN seen.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef F5_NET_API_H
#define F5_NET_API_H

#include "tcpip_min.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct net_conn {
    tcpip_stack_t *st;
    tcpip_tx_fn tx;
    tcpip_rx_fn rx;
    void *io_ctx;
    uint32_t remote_ip;
    uint16_t remote_port;
    bool connected;
    long idle_rounds; /* rx-poll rounds before timeout in recv/connect */
    char last_error[96];
} net_conn_t;

void net_conn_init(net_conn_t *c, tcpip_stack_t *st, tcpip_tx_fn tx, tcpip_rx_fn rx, void *io_ctx);

int net_connect_tcp(net_conn_t *c, uint32_t remote_ip, uint16_t remote_port);
/* Read up to cap bytes. >0 ok, 0 EOF, -1 rst/error, -2 idle timeout. */
int net_recv(net_conn_t *c, uint8_t *buf, size_t cap);
int net_send_all(net_conn_t *c, const uint8_t *buf, size_t len);
int net_close(net_conn_t *c);
bool net_poll_readable(const net_conn_t *c);
const char *net_conn_error(const net_conn_t *c);

/* Pump at most one RX frame (handling + TX of any reply). Returns frame len or 0. */
int net_pump_once(net_conn_t *c);

#endif
