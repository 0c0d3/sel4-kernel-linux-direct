/*
 * dns_min.h - Minimal DNS A-record resolver (UDP query builder/parser).
 *
 * Honest scope:
 * - Builds a single-question DNS A query and parses a single A answer.
 * - No EDNS, no TCP fallback, no DNSSEC, no caching, no AAAA.
 * - Intended for QEMU usernet DNS (10.0.2.3) or known resolvers.
 * - No external deps.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LFS_NET_DNS_MIN_H
#define LFS_NET_DNS_MIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define DNS_PORT 53
#define DNS_MAX_NAME 255
#define DNS_MAX_PACKET 512

typedef struct dns_a_result {
    bool ok;
    uint16_t id;
    uint16_t rcode;
    uint16_t ancount;
    uint32_t ttl;
    uint32_t addr; /* IPv4, host order */
    char name[DNS_MAX_NAME];
    char error[64];
} dns_a_result_t;

/* Build a DNS A query packet. Returns packet length or 0 on error. */
size_t dns_build_a_query(uint16_t id, const char *hostname,
                         uint8_t *out, size_t out_cap);

/* Parse a DNS response packet for an A record. */
bool dns_parse_a_response(const uint8_t *packet, size_t len, dns_a_result_t *out);

/* Convenience: format rcode. */
const char *dns_rcode_name(uint16_t rcode);

/*
 * Build an Ethernet+IPv4+UDP frame carrying a DNS query.
 * src_ip/src_mac are local; dst_ip/dst_mac are resolver (or gateway mac).
 * Returns frame length or 0.
 */
size_t dns_build_udp_frame(const uint8_t src_mac[6], uint32_t src_ip, uint16_t src_port,
                           const uint8_t dst_mac[6], uint32_t dst_ip, uint16_t dst_port,
                           const uint8_t *payload, size_t payload_len,
                           uint8_t *out, size_t out_cap);

/*
 * Minimal DNS resolve over frame I/O (like tcpip_http_get). Sends UDP query to
 * dns_ip (usually 10.0.2.3) and waits for response. Uses ARP for gateway.
 * Returns true and fills out_addr (host order) on success.
 */
typedef int (*dns_tx_fn)(const uint8_t *frame, size_t len, void *ctx);
typedef int (*dns_rx_fn)(uint8_t *frame, size_t cap, void *ctx);

struct tcpip_stack; /* forward */
bool dns_resolve_a(struct tcpip_stack *st, const char *hostname,
                   uint32_t dns_ip,
                   dns_tx_fn tx, dns_rx_fn rx, void *io_ctx,
                   uint32_t *out_addr, int max_rounds, dns_a_result_t *res_out);

#endif /* LFS_NET_DNS_MIN_H */
