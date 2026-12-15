/*
 * tcpip_min.h - Minimal real TCP/IP stack for LFS-on-seL4 (no external deps).
 *
 * Honest scope:
 * - Ethernet II frames, ARP request/reply, IPv4, ICMP echo reply, TCP client.
 * - Single active TCP socket, basic seq/ack tracking, no retransmit, no window
 *   scaling, no congestion control, no fragmentation reassembly, no options
 *   beyond MSS ignored on receive.
 * - Designed for QEMU usernet (10.0.2.0/24, gateway 10.0.2.2, DNS 10.0.2.3).
 * - Works on raw Ethernet frames so it can be driven by virtio-net or by a
 *   simulated frame pair in host tests.
 * - TLS is NOT implemented (see tls_stub.h).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LFS_NET_TCPIP_MIN_H
#define LFS_NET_TCPIP_MIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define TCPIP_ETH_ALEN 6
#define TCPIP_MTU 1500
#define TCPIP_FRAME_MAX 1518
#define TCPIP_TCP_MAX_PAYLOAD 1460

#define TCPIP_ETHTYPE_ARP  0x0806u
#define TCPIP_ETHTYPE_IPV4 0x0800u

#define TCPIP_IP_PROTO_ICMP 1u
#define TCPIP_IP_PROTO_TCP  6u
#define TCPIP_IP_PROTO_UDP  17u

#define TCPIP_ARP_OP_REQUEST 1u
#define TCPIP_ARP_OP_REPLY   2u

#define TCPIP_ICMP_ECHO_REPLY   0u
#define TCPIP_ICMP_ECHO_REQUEST 8u

#define TCPIP_TCP_FIN 0x01u
#define TCPIP_TCP_SYN 0x02u
#define TCPIP_TCP_RST 0x04u
#define TCPIP_TCP_PSH 0x08u
#define TCPIP_TCP_ACK 0x10u

typedef enum tcpip_tcp_state {
    TCPIP_TCP_CLOSED = 0,
    TCPIP_TCP_SYN_SENT,
    TCPIP_TCP_ESTABLISHED,
    TCPIP_TCP_FIN_WAIT,
    TCPIP_TCP_CLOSE_WAIT,
    TCPIP_TCP_LAST_ACK,
    TCPIP_TCP_TIME_WAIT
} tcpip_tcp_state_t;

typedef struct tcpip_config {
    uint8_t mac[6];
    uint32_t ip;      /* host byte order */
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns;
} tcpip_config_t;

typedef struct tcpip_socket {
    bool in_use;
    tcpip_tcp_state_t state;
    uint32_t local_ip;
    uint32_t remote_ip;
    uint16_t local_port;
    uint16_t remote_port;
    uint32_t snd_una;   /* oldest unacked */
    uint32_t snd_nxt;   /* next seq to send */
    uint32_t iss;       /* initial send seq */
    uint32_t rcv_nxt;   /* next expected seq */
    uint32_t irs;       /* initial receive seq */
    bool rcv_nxt_valid;
    /* RX data buffer (payload delivered to app) */
    uint8_t rx_buf[8192];
    size_t rx_len;
    size_t rx_read;
    /* TX pending payload for retransmit-less single segment */
    uint8_t tx_buf[TCPIP_TCP_MAX_PAYLOAD];
    size_t tx_len;
    size_t tx_sent;     /* bytes already emitted (awaiting ack) */
    bool fin_received;
    bool fin_sent;
    bool rst_received;
    uint16_t last_window;
} tcpip_socket_t;

typedef struct tcpip_stack {
    tcpip_config_t cfg;
    uint8_t gateway_mac[6];
    bool gateway_mac_known;
    /* pending ARP */
    bool arp_pending;
    uint32_t arp_pending_ip;
    /* ARP reply captured */
    bool arp_reply_ready;
    uint32_t arp_reply_ip;
    uint8_t arp_reply_mac[6];
    /* single socket */
    tcpip_socket_t sock;
    uint16_t next_ephemeral;
    /* stats / debug */
    uint32_t rx_frames;
    uint32_t tx_frames;
    uint32_t rx_arp;
    uint32_t rx_icmp;
    uint32_t rx_tcp;
    uint32_t dropped;
    char last_error[96];
} tcpip_stack_t;

/* Utility */
uint16_t tcpip_checksum(const void *data, size_t len);
uint16_t tcpip_tcp_checksum_ipv4(uint32_t src, uint32_t dst,
                                 const uint8_t *tcp, size_t tcp_len);
bool     tcpip_ip_checksum_valid(const uint8_t *ip_hdr, size_t ip_hdr_len);
uint32_t tcpip_parse_ipv4(const char *s); /* "10.0.2.15" -> host order, 0 on bad */
void     tcpip_format_ipv4(uint32_t ip, char *out, size_t out_cap);
void     tcpip_format_mac(const uint8_t mac[6], char *out, size_t out_cap);

void tcpip_stack_init(tcpip_stack_t *st, const tcpip_config_t *cfg);
const char *tcpip_tcp_state_name(tcpip_tcp_state_t st);
const char *tcpip_last_error(const tcpip_stack_t *st);

/* Build Ethernet+IPv4+TCP frame into out. Returns frame length or 0. */
size_t tcpip_build_tcp_frame(const tcpip_stack_t *st, uint32_t dst_ip,
                             const uint8_t dst_mac[6], uint16_t src_port,
                             uint16_t dst_port, uint32_t seq, uint32_t ack,
                             uint8_t flags, uint16_t window,
                             const uint8_t *payload, size_t payload_len,
                             uint8_t *out, size_t out_cap);

/* Build ARP request frame. */
size_t tcpip_build_arp_request(const tcpip_stack_t *st, uint32_t target_ip,
                               uint8_t *out, size_t out_cap);
/* Build ARP reply frame. */
size_t tcpip_build_arp_reply(const tcpip_stack_t *st, uint32_t target_ip,
                             const uint8_t target_mac[6], uint8_t *out, size_t out_cap);

/* Build ICMP echo reply for an incoming request frame. Returns 0 if not applicable. */
size_t tcpip_build_icmp_echo_reply(const tcpip_stack_t *st,
                                   const uint8_t *in_frame, size_t in_len,
                                   uint8_t *out, size_t out_cap);

/* Process an incoming Ethernet frame. May update stack/socket/ARP state.
 * If an immediate reply frame should be sent (ARP reply / ICMP echo reply),
 * it is written to reply_out and return value is its length (>0). */
size_t tcpip_handle_frame(tcpip_stack_t *st, const uint8_t *frame, size_t len,
                          uint8_t *reply_out, size_t reply_cap);

/* --- Minimal TCP client API (single socket) --- */
/* Begin connect: creates SYN frame into out_frame. Returns frame len or 0. */
size_t tcpip_tcp_connect(tcpip_stack_t *st, uint32_t remote_ip, uint16_t remote_port,
                         uint16_t local_port, uint8_t *out_frame, size_t out_cap);

/* Queue payload to send (copies into socket tx buffer). Returns bytes queued. */
size_t tcpip_tcp_queue_send(tcpip_stack_t *st, const uint8_t *data, size_t len);

/* Build next outgoing data/ack/fin frame if needed. Returns frame len or 0. */
size_t tcpip_tcp_build_next(tcpip_stack_t *st, uint8_t *out_frame, size_t out_cap);

/* Read received payload. Returns bytes copied. */
size_t tcpip_tcp_recv(tcpip_stack_t *st, uint8_t *out, size_t out_cap);

/* Initiate close (FIN). Returns FIN frame len or 0. */
size_t tcpip_tcp_close(tcpip_stack_t *st, uint8_t *out_frame, size_t out_cap);

bool tcpip_tcp_is_established(const tcpip_stack_t *st);
bool tcpip_tcp_is_closed(const tcpip_stack_t *st);
bool tcpip_tcp_has_data(const tcpip_stack_t *st);

/* High-level: perform HTTP GET over raw frame exchange.
 * The caller provides a frame I/O callback:
 *   tx(frame,len,ctx) sends a frame; rx(frame,cap,ctx) returns received frame len or 0.
 * This allows TAP-less simulated frame pair tests (no external deps).
 * Returns HTTP status code or negative on error. Body is written to body_out (NUL-terminated). */
typedef int (*tcpip_tx_fn)(const uint8_t *frame, size_t len, void *ctx);
typedef int (*tcpip_rx_fn)(uint8_t *frame, size_t cap, void *ctx);

int tcpip_http_get(tcpip_stack_t *st, uint32_t remote_ip, uint16_t port,
                   const char *host, const char *path,
                   tcpip_tx_fn tx, tcpip_rx_fn rx, void *io_ctx,
                   char *body_out, size_t body_cap, size_t *body_len_out,
                   int max_rounds);

#endif /* LFS_NET_TCPIP_MIN_H */
