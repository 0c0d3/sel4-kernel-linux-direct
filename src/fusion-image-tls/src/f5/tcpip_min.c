/*
 * tcpip_min.c - Minimal real TCP/IP stack for LFS-on-seL4.
 * SPDX-License-Identifier: MIT
 */
#include "tcpip_min.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static void set_err(tcpip_stack_t *st, const char *msg)
{
    if (!st) return;
    snprintf(st->last_error, sizeof(st->last_error), "%s", msg ? msg : "error");
}

const char *tcpip_last_error(const tcpip_stack_t *st)
{
    return (st && st->last_error[0]) ? st->last_error : "ok";
}

const char *tcpip_tcp_state_name(tcpip_tcp_state_t st)
{
    switch (st) {
    case TCPIP_TCP_CLOSED: return "CLOSED";
    case TCPIP_TCP_SYN_SENT: return "SYN_SENT";
    case TCPIP_TCP_ESTABLISHED: return "ESTABLISHED";
    case TCPIP_TCP_FIN_WAIT: return "FIN_WAIT";
    case TCPIP_TCP_CLOSE_WAIT: return "CLOSE_WAIT";
    case TCPIP_TCP_LAST_ACK: return "LAST_ACK";
    case TCPIP_TCP_TIME_WAIT: return "TIME_WAIT";
    default: return "?";
    }
}

uint16_t tcpip_checksum(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    size_t i = 0;
    while (i + 1 < len) {
        sum += (uint32_t)((uint16_t)p[i] << 8 | (uint16_t)p[i + 1]);
        i += 2;
    }
    if (i < len) sum += (uint32_t)((uint16_t)p[i] << 8);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

uint32_t tcpip_parse_ipv4(const char *s)
{
    unsigned a=0,b=0,c=0,d=0;
    char tail = 0;
    if (!s) return 0;
    /* Exactly four numbers: a captured 5th conversion means trailing junk
     * ("10.0.2.15junk", "10.0.2.15.1", "10.0.2.15 "). */
    if (sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4) return 0;
    if (a > 255 || b > 255 || c > 255 || d > 255) return 0;
    return (a << 24) | (b << 16) | (c << 8) | d;
}

void tcpip_format_ipv4(uint32_t ip, char *out, size_t out_cap)
{
    if (!out || out_cap == 0) return;
    snprintf(out, out_cap, "%u.%u.%u.%u",
             (unsigned)((ip >> 24) & 0xFF), (unsigned)((ip >> 16) & 0xFF),
             (unsigned)((ip >> 8) & 0xFF), (unsigned)(ip & 0xFF));
}

void tcpip_format_mac(const uint8_t mac[6], char *out, size_t out_cap)
{
    if (!out || out_cap == 0) return;
    if (!mac) { out[0] = '\0'; return; }
    snprintf(out, out_cap, "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3]; }

void tcpip_stack_init(tcpip_stack_t *st, const tcpip_config_t *cfg)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    if (cfg) st->cfg = *cfg;
    st->next_ephemeral = 49152;
    st->sock.state = TCPIP_TCP_CLOSED;
    set_err(st, "ok");
}

static bool ip_is_local_subnet(const tcpip_stack_t *st, uint32_t ip)
{
    uint32_t mask = st->cfg.netmask ? st->cfg.netmask : 0xFFFFFF00u;
    return (ip & mask) == (st->cfg.ip & mask);
}

static uint32_t route_next_hop(const tcpip_stack_t *st, uint32_t dst_ip)
{
    if (ip_is_local_subnet(st, dst_ip)) return dst_ip;
    return st->cfg.gateway;
}

size_t tcpip_build_arp_request(const tcpip_stack_t *st, uint32_t target_ip,
                               uint8_t *out, size_t out_cap)
{
    uint8_t *p;
    if (!st || !out || out_cap < 42) return 0;
    memset(out, 0, 42);
    /* eth */
    memset(out, 0xff, 6);
    memcpy(out + 6, st->cfg.mac, 6);
    wr16(out + 12, TCPIP_ETHTYPE_ARP);
    p = out + 14;
    wr16(p + 0, 1); /* htype ethernet */
    wr16(p + 2, TCPIP_ETHTYPE_IPV4);
    p[4] = 6; p[5] = 4;
    wr16(p + 6, TCPIP_ARP_OP_REQUEST);
    memcpy(p + 8, st->cfg.mac, 6);
    wr32(p + 14, st->cfg.ip);
    memset(p + 18, 0, 6);
    wr32(p + 24, target_ip);
    return 42;
}

size_t tcpip_build_arp_reply(const tcpip_stack_t *st, uint32_t target_ip,
                             const uint8_t target_mac[6], uint8_t *out, size_t out_cap)
{
    uint8_t *p;
    if (!st || !target_mac || !out || out_cap < 42) return 0;
    memset(out, 0, 42);
    memcpy(out, target_mac, 6);
    memcpy(out + 6, st->cfg.mac, 6);
    wr16(out + 12, TCPIP_ETHTYPE_ARP);
    p = out + 14;
    wr16(p + 0, 1); wr16(p + 2, TCPIP_ETHTYPE_IPV4);
    p[4] = 6; p[5] = 4;
    wr16(p + 6, TCPIP_ARP_OP_REPLY);
    memcpy(p + 8, st->cfg.mac, 6);
    wr32(p + 14, st->cfg.ip);
    memcpy(p + 18, target_mac, 6);
    wr32(p + 24, target_ip);
    return 42;
}

static size_t build_ipv4_packet(const tcpip_stack_t *st, uint32_t dst_ip, uint8_t proto,
                                 const uint8_t *payload, size_t payload_len,
                                 uint8_t *out, size_t out_cap)
{
    size_t total;
    uint16_t csum;
    if (!st || !out) return 0;
    total = 20 + payload_len;
    if (out_cap < total) return 0;
    memset(out, 0, 20);
    out[0] = 0x45; /* v4, ihl=5 */
    wr16(out + 2, (uint16_t)total);
    wr16(out + 4, 0x1234); /* id (static ok for demo) */
    wr16(out + 6, 0); /* flags/frag */
    out[8] = 64; /* ttl */
    out[9] = proto;
    wr32(out + 12, st->cfg.ip);
    wr32(out + 16, dst_ip);
    wr16(out + 10, 0);
    csum = tcpip_checksum(out, 20);
    wr16(out + 10, csum);
    if (payload_len > 0 && payload) memcpy(out + 20, payload, payload_len);
    return total;
}

static uint16_t tcp_checksum_ipv4_internal(uint32_t src, uint32_t dst, const uint8_t *tcp, size_t tcp_len)
{
    uint8_t pseudo[12];
    uint32_t sum = 0;
    const uint8_t *p;
    size_t i;
    wr32(pseudo + 0, src);
    wr32(pseudo + 4, dst);
    pseudo[8] = 0;
    pseudo[9] = TCPIP_IP_PROTO_TCP;
    wr16(pseudo + 10, (uint16_t)tcp_len);
    /* sum pseudo */
    p = pseudo;
    for (i = 0; i + 1 < 12; i += 2) sum += (uint32_t)((uint16_t)p[i] << 8 | p[i+1]);
    p = tcp;
    i = 0;
    while (i + 1 < tcp_len) { sum += (uint32_t)((uint16_t)p[i] << 8 | p[i+1]); i += 2; }
    if (i < tcp_len) sum += (uint32_t)((uint16_t)p[i] << 8);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

uint16_t tcpip_tcp_checksum_ipv4(uint32_t src, uint32_t dst, const uint8_t *tcp, size_t tcp_len)
{
    return tcp_checksum_ipv4_internal(src, dst, tcp, tcp_len);
}

bool tcpip_ip_checksum_valid(const uint8_t *ip_hdr, size_t ip_hdr_len)
{
    if (!ip_hdr || ip_hdr_len < 20) return false;
    return tcpip_checksum(ip_hdr, ip_hdr_len) == 0;
}

size_t tcpip_build_tcp_frame(const tcpip_stack_t *st, uint32_t dst_ip,
                             const uint8_t dst_mac[6], uint16_t src_port,
                             uint16_t dst_port, uint32_t seq, uint32_t ack,
                             uint8_t flags, uint16_t window,
                             const uint8_t *payload, size_t payload_len,
                             uint8_t *out, size_t out_cap)
{
    uint8_t ip_pkt[20 + 20 + TCPIP_TCP_MAX_PAYLOAD];
    uint8_t tcp_seg[20 + TCPIP_TCP_MAX_PAYLOAD];
    size_t ip_len;
    size_t tcp_len;
    uint16_t csum;
    if (!st || !dst_mac || !out) return 0;
    if (payload_len > TCPIP_TCP_MAX_PAYLOAD) return 0;
    if (out_cap < 14 + 20 + 20 + payload_len) return 0;

    /* TCP header */
    memset(tcp_seg, 0, 20);
    wr16(tcp_seg + 0, src_port);
    wr16(tcp_seg + 2, dst_port);
    wr32(tcp_seg + 4, seq);
    wr32(tcp_seg + 8, ack);
    tcp_seg[12] = (5u << 4); /* data offset 5 */
    tcp_seg[13] = flags;
    wr16(tcp_seg + 14, window);
    wr16(tcp_seg + 16, 0); /* checksum */
    wr16(tcp_seg + 18, 0); /* urgent */
    if (payload_len > 0 && payload) memcpy(tcp_seg + 20, payload, payload_len);
    tcp_len = 20 + payload_len;
    csum = tcp_checksum_ipv4_internal(st->cfg.ip, dst_ip, tcp_seg, tcp_len);
    wr16(tcp_seg + 16, csum);

    ip_len = build_ipv4_packet(st, dst_ip, TCPIP_IP_PROTO_TCP, tcp_seg, tcp_len, ip_pkt, sizeof(ip_pkt));
    if (ip_len == 0) return 0;
    if (14 + ip_len > out_cap) return 0;

    /* Ethernet */
    memcpy(out, dst_mac, 6);
    memcpy(out + 6, st->cfg.mac, 6);
    wr16(out + 12, TCPIP_ETHTYPE_IPV4);
    memcpy(out + 14, ip_pkt, ip_len);
    return 14 + ip_len;
}

size_t tcpip_build_icmp_echo_reply(const tcpip_stack_t *st,
                                   const uint8_t *in_frame, size_t in_len,
                                   uint8_t *out, size_t out_cap)
{
    const uint8_t *ip;
    const uint8_t *icmp;
    size_t ip_hdr_len;
    size_t icmp_len;
    size_t ip_total;
    uint8_t icmp_out[1500];
    uint8_t ip_pkt[1500];
    size_t ip_len;
    uint32_t src_ip, dst_ip;
    if (!st || !in_frame || !out) return 0;
    if (in_len < 14 + 20 + 8) return 0;
    if (rd16(in_frame + 12) != TCPIP_ETHTYPE_IPV4) return 0;
    ip = in_frame + 14;
    if ((ip[0] >> 4) != 4) return 0;
    ip_hdr_len = (size_t)(ip[0] & 0x0Fu) * 4u;
    if (ip_hdr_len < 20 || 14 + ip_hdr_len + 8 > in_len) return 0;
    if (ip[9] != TCPIP_IP_PROTO_ICMP) return 0;
    ip_total = rd16(ip + 2);
    if (ip_total < ip_hdr_len + 8 || 14 + ip_total > in_len) return 0;
    icmp = ip + ip_hdr_len;
    icmp_len = ip_total - ip_hdr_len;
    if (icmp[0] != TCPIP_ICMP_ECHO_REQUEST) return 0;
    if (icmp_len > sizeof(icmp_out)) return 0;

    src_ip = rd32(ip + 12);
    dst_ip = rd32(ip + 16);
    if (dst_ip != st->cfg.ip) return 0;

    memcpy(icmp_out, icmp, icmp_len);
    icmp_out[0] = TCPIP_ICMP_ECHO_REPLY;
    icmp_out[1] = 0;
    wr16(icmp_out + 2, 0);
    wr16(icmp_out + 2, tcpip_checksum(icmp_out, icmp_len));

    ip_len = build_ipv4_packet(st, src_ip, TCPIP_IP_PROTO_ICMP, icmp_out, icmp_len, ip_pkt, sizeof(ip_pkt));
    if (ip_len == 0 || 14 + ip_len > out_cap) return 0;
    /* eth */
    memcpy(out, in_frame + 6, 6); /* dst = sender */
    memcpy(out + 6, st->cfg.mac, 6);
    wr16(out + 12, TCPIP_ETHTYPE_IPV4);
    memcpy(out + 14, ip_pkt, ip_len);
    return 14 + ip_len;
}

size_t tcpip_handle_frame(tcpip_stack_t *st, const uint8_t *frame, size_t len,
                          uint8_t *reply_out, size_t reply_cap)
{
    uint16_t etype;
    if (!st || !frame) return 0;
    if (len < 14) { st->dropped++; return 0; }
    st->rx_frames++;
    etype = rd16(frame + 12);

    if (etype == TCPIP_ETHTYPE_ARP) {
        const uint8_t *arp = frame + 14;
        uint16_t op;
        uint32_t spa, tpa;
        if (len < 42) { st->dropped++; return 0; }
        st->rx_arp++;
        op = rd16(arp + 6);
        spa = rd32(arp + 14);
        tpa = rd32(arp + 24);
        if (op == TCPIP_ARP_OP_REQUEST && tpa == st->cfg.ip) {
            return tcpip_build_arp_reply(st, spa, frame + 6, reply_out, reply_cap);
        }
        if (op == TCPIP_ARP_OP_REPLY) {
            st->arp_reply_ready = true;
            st->arp_reply_ip = spa;
            memcpy(st->arp_reply_mac, arp + 8, 6);
            if (st->arp_pending && spa == st->arp_pending_ip) {
                memcpy(st->gateway_mac, arp + 8, 6);
                st->gateway_mac_known = true;
                st->arp_pending = false;
            }
            /* also accept gateway mac learned */
            if (spa == st->cfg.gateway) {
                memcpy(st->gateway_mac, arp + 8, 6);
                st->gateway_mac_known = true;
            }
            return 0;
        }
        return 0;
    }

    if (etype == TCPIP_ETHTYPE_IPV4) {
        const uint8_t *ip = frame + 14;
        size_t ip_hdr_len;
        size_t ip_total;
        uint32_t src_ip, dst_ip;
        uint8_t proto;
        if (len < 34) { st->dropped++; return 0; }
        if ((ip[0] >> 4) != 4) { st->dropped++; return 0; }
        ip_hdr_len = (size_t)(ip[0] & 0x0Fu) * 4u;
        if (ip_hdr_len < 20 || 14 + ip_hdr_len > len) { st->dropped++; return 0; }
        ip_total = rd16(ip + 2);
        if (ip_total < ip_hdr_len || 14 + ip_total > len) { st->dropped++; return 0; }
        proto = ip[9];
        src_ip = rd32(ip + 12);
        dst_ip = rd32(ip + 16);
        if (dst_ip != st->cfg.ip) return 0;
        /* Validate IPv4 header checksum */
        if (tcpip_checksum(ip, ip_hdr_len) != 0) { st->dropped++; set_err(st, "bad ip csum"); return 0; }

        if (proto == TCPIP_IP_PROTO_ICMP) {
            st->rx_icmp++;
            return tcpip_build_icmp_echo_reply(st, frame, len, reply_out, reply_cap);
        }

        if (proto == TCPIP_IP_PROTO_TCP) {
            const uint8_t *tcp = ip + ip_hdr_len;
            size_t tcp_total = ip_total - ip_hdr_len;
            size_t tcp_hdr_len;
            uint16_t src_port, dst_port;
            uint32_t seq, ack;
            uint8_t flags;
            uint16_t window;
            const uint8_t *payload;
            size_t payload_len;
            tcpip_socket_t *s = &st->sock;
            if (tcp_total < 20) { st->dropped++; return 0; }
            st->rx_tcp++;
            src_port = rd16(tcp + 0);
            dst_port = rd16(tcp + 2);
            seq = rd32(tcp + 4);
            ack = rd32(tcp + 8);
            tcp_hdr_len = (size_t)((tcp[12] >> 4) & 0x0Fu) * 4u;
            if (tcp_hdr_len < 20 || tcp_hdr_len > tcp_total) { st->dropped++; return 0; }
            flags = tcp[13];
            window = rd16(tcp + 14);
            payload = tcp + tcp_hdr_len;
            payload_len = tcp_total - tcp_hdr_len;
            s->last_window = window;
            (void)window;
            /* Validate TCP checksum (mandatory for TCP) */
            if (tcp_checksum_ipv4_internal(src_ip, dst_ip, tcp, tcp_total) != 0) {
                st->dropped++;
                set_err(st, "bad tcp csum");
                return 0;
            }

            if (!s->in_use || dst_port != s->local_port || src_ip != s->remote_ip || src_port != s->remote_port) {
                return 0;
            }

            if (flags & TCPIP_TCP_RST) {
                s->rst_received = true;
                s->state = TCPIP_TCP_CLOSED;
                set_err(st, "tcp rst");
                return 0;
            }

            if (s->state == TCPIP_TCP_SYN_SENT) {
                /* Expect SYN|ACK; ack must acknowledge our SYN */
                if ((flags & (TCPIP_TCP_SYN | TCPIP_TCP_ACK)) == (TCPIP_TCP_SYN | TCPIP_TCP_ACK)) {
                    if (ack != s->snd_nxt) { set_err(st, "synack bad ack"); return 0; }
                    s->irs = seq;
                    s->rcv_nxt = seq + 1;
                    s->rcv_nxt_valid = true;
                    s->snd_una = ack;
                    s->state = TCPIP_TCP_ESTABLISHED;
                    /* ACK the SYN */
                    {
                        const uint8_t *dst_mac = frame + 6;
                        return tcpip_build_tcp_frame(st, s->remote_ip, dst_mac, s->local_port, s->remote_port,
                                                     s->snd_nxt, s->rcv_nxt, TCPIP_TCP_ACK, 4096, NULL, 0,
                                                     reply_out, reply_cap);
                    }
                }
                /* Simultaneous SYN not supported */
                return 0;
            }

            if (s->state == TCPIP_TCP_ESTABLISHED || s->state == TCPIP_TCP_FIN_WAIT ||
                s->state == TCPIP_TCP_CLOSE_WAIT || s->state == TCPIP_TCP_LAST_ACK) {
                bool need_ack = false;
                const uint8_t *dst_mac = frame + 6;

                /* Accept ACK progress */
                if ((flags & TCPIP_TCP_ACK) && s->snd_una != 0) {
                    /* basic sanity: ack should not be ahead of snd_nxt.
                     * Signed differences: plain <=/>= break at seq wrap. */
                    if ((int32_t)(ack - s->snd_una) >= 0 &&
                        (int32_t)(ack - s->snd_nxt) <= 0) {
                        s->snd_una = ack;
                    }
                    /* If our FIN was acked */
                    if (s->state == TCPIP_TCP_LAST_ACK && ack == s->snd_nxt) {
                        s->state = TCPIP_TCP_CLOSED;
                        s->in_use = false;
                        return 0;
                    }
                    if (s->state == TCPIP_TCP_FIN_WAIT && s->fin_sent && ack == s->snd_nxt) {
                        /* FIN acknowledged; peer may still send data/FIN */
                        /* remain in FIN_WAIT until peer FIN arrives */
                    }
                    /* Clear TX buffer when fully acked (single-flight model) */
                    if (s->tx_len > 0 && s->tx_sent > 0 && s->snd_una >= s->snd_nxt) {
                        s->tx_len = 0;
                        s->tx_sent = 0;
                    }
                }

                /* In-order data */
                if (payload_len > 0) {
                    if (s->rcv_nxt_valid && seq == s->rcv_nxt) {
                        size_t space = sizeof(s->rx_buf) - s->rx_len;
                        size_t take = payload_len < space ? payload_len : space;
                        if (take > 0) {
                            memcpy(s->rx_buf + s->rx_len, payload, take);
                            s->rx_len += take;
                        }
                        /* Advance only over accepted bytes: if the buffer was
                         * full the sender must retransmit the rest instead of
                         * believing it was delivered. */
                        s->rcv_nxt = seq + (uint32_t)take;
                        need_ack = true;
                    } else {
                        /* out-of-order or duplicate: ACK what we expect */
                        need_ack = true;
                    }
                }

                /* FIN from peer */
                if (flags & TCPIP_TCP_FIN) {
                    /* FIN sits after the segment's payload. */
                    uint32_t fin_seq = seq + (uint32_t)payload_len;
                    /* FIN occupies one seq; ACK it if in order */
                    if (!s->rcv_nxt_valid) { s->rcv_nxt = fin_seq; s->rcv_nxt_valid = true; }
                    if (fin_seq == s->rcv_nxt) {
                        s->rcv_nxt = s->rcv_nxt + 1;
                        s->fin_received = true;
                    } else if ((uint32_t)(fin_seq + 1) == s->rcv_nxt) {
                        /* retransmitted FIN we already accounted for */
                        s->fin_received = true;
                    }
                    /* ACK FIN (and any piggybacked data already handled) */
                    {
                        size_t rplen = tcpip_build_tcp_frame(st, s->remote_ip, dst_mac, s->local_port, s->remote_port,
                                                             s->snd_nxt, s->rcv_nxt, TCPIP_TCP_ACK, 4096, NULL, 0,
                                                             reply_out, reply_cap);
                        if (s->state == TCPIP_TCP_FIN_WAIT && s->fin_sent && s->snd_una == s->snd_nxt) {
                            /* Both sides FINed and ours acked -> TIME_WAIT (simplified) */
                            s->state = TCPIP_TCP_TIME_WAIT;
                        } else if (s->state == TCPIP_TCP_FIN_WAIT) {
                            /* peer FINed but our FIN not fully acked yet; wait */
                            s->state = TCPIP_TCP_CLOSE_WAIT; /* simplified: we have peer FIN */
                            /* if our FIN already acked, go TIME_WAIT */
                            if (s->fin_sent && s->snd_una == s->snd_nxt) s->state = TCPIP_TCP_TIME_WAIT;
                        } else if (s->state == TCPIP_TCP_ESTABLISHED) {
                            s->state = TCPIP_TCP_CLOSE_WAIT;
                        }
                        return rplen;
                    }
                }

                if (need_ack) {
                    return tcpip_build_tcp_frame(st, s->remote_ip, dst_mac, s->local_port, s->remote_port,
                                                 s->snd_nxt, s->rcv_nxt, TCPIP_TCP_ACK, 4096, NULL, 0,
                                                 reply_out, reply_cap);
                }
            }
            return 0;
        }
        return 0;
    }

    return 0;
}

/* --- TCP client API --- */

size_t tcpip_tcp_connect(tcpip_stack_t *st, uint32_t remote_ip, uint16_t remote_port,
                         uint16_t local_port, uint8_t *out_frame, size_t out_cap)
{
    tcpip_socket_t *s;
    uint32_t nhop;
    const uint8_t *mac;
    static const uint8_t bcast[6] = {0xff,0xff,0xff,0xff,0xff,0xff};
    if (!st || !out_frame) return 0;
    s = &st->sock;
    memset(s, 0, sizeof(*s));
    s->in_use = true;
    s->state = TCPIP_TCP_SYN_SENT;
    s->local_ip = st->cfg.ip;
    s->remote_ip = remote_ip;
    s->local_port = local_port ? local_port : st->next_ephemeral++;
    s->remote_port = remote_port;
    /* pick a non-zero ISS (deterministic-ish; fine for demo) */
    s->iss = 0x1000u + (uint32_t)s->local_port;
    s->snd_una = s->iss;
    s->snd_nxt = s->snd_una + 1; /* SYN consumes 1 seq */
    s->rcv_nxt = 0;
    s->rcv_nxt_valid = false;
    s->last_window = 4096;

    nhop = route_next_hop(st, remote_ip);
    if (nhop == remote_ip) {
        /* on-link: need peer MAC; if unknown, ARP first (caller handles) */
        if (st->arp_reply_ready && st->arp_reply_ip == nhop) mac = st->arp_reply_mac;
        else { st->arp_pending = true; st->arp_pending_ip = nhop; set_err(st, "arp needed"); return 0; }
    } else {
        if (st->gateway_mac_known) mac = st->gateway_mac;
        else if (st->arp_reply_ready && st->arp_reply_ip == nhop) { mac = st->arp_reply_mac; st->gateway_mac_known = true; memcpy(st->gateway_mac, st->arp_reply_mac, 6); }
        else { st->arp_pending = true; st->arp_pending_ip = nhop; set_err(st, "arp needed for gw"); return 0; }
    }
    (void)bcast;
    return tcpip_build_tcp_frame(st, remote_ip, mac, s->local_port, s->remote_port,
                                 s->snd_una, 0, TCPIP_TCP_SYN, 4096, NULL, 0, out_frame, out_cap);
}

size_t tcpip_tcp_queue_send(tcpip_stack_t *st, const uint8_t *data, size_t len)
{
    tcpip_socket_t *s;
    size_t space;
    if (!st || !data || len == 0) return 0;
    s = &st->sock;
    if (!s->in_use || s->state != TCPIP_TCP_ESTABLISHED) return 0;
    space = sizeof(s->tx_buf) - s->tx_len;
    if (len > space) len = space;
    memcpy(s->tx_buf + s->tx_len, data, len);
    s->tx_len += len;
    return len;
}

size_t tcpip_tcp_build_next(tcpip_stack_t *st, uint8_t *out_frame, size_t out_cap)
{
    tcpip_socket_t *s;
    const uint8_t *mac;
    uint32_t nhop;
    size_t n;
    if (!st || !out_frame) return 0;
    s = &st->sock;
    if (!s->in_use) return 0;
    if (s->state != TCPIP_TCP_ESTABLISHED) return 0;
    if (s->tx_len == 0 || s->tx_sent >= s->tx_len) return 0;

    nhop = route_next_hop(st, s->remote_ip);
    mac = (nhop == s->remote_ip) ?
          ((st->arp_reply_ready && st->arp_reply_ip == nhop) ? st->arp_reply_mac : NULL) :
          (st->gateway_mac_known ? st->gateway_mac : NULL);
    if (!mac) { set_err(st, "no mac for send"); return 0; }

    /* send one segment (no retransmit) */
    n = s->tx_len - s->tx_sent;
    if (n > TCPIP_TCP_MAX_PAYLOAD) n = TCPIP_TCP_MAX_PAYLOAD;
    {
        size_t flen = tcpip_build_tcp_frame(st, s->remote_ip, mac, s->local_port, s->remote_port,
                                             s->snd_nxt, s->rcv_nxt, (uint8_t)(TCPIP_TCP_ACK | TCPIP_TCP_PSH),
                                             4096, s->tx_buf + s->tx_sent, n, out_frame, out_cap);
        if (flen > 0) {
            s->snd_nxt += (uint32_t)n;
            s->tx_sent += n;
            /* tx_buf cleared when ACK advances snd_una past snd_nxt in handler */
        }
        return flen;
    }
}

size_t tcpip_tcp_recv(tcpip_stack_t *st, uint8_t *out, size_t out_cap)
{
    tcpip_socket_t *s;
    size_t avail;
    if (!st || !out) return 0;
    s = &st->sock;
    avail = s->rx_len - s->rx_read;
    if (avail == 0) return 0;
    if (avail > out_cap) avail = out_cap;
    memcpy(out, s->rx_buf + s->rx_read, avail);
    s->rx_read += avail;
    /* compact */
    if (s->rx_read == s->rx_len) { s->rx_read = 0; s->rx_len = 0; }
    return avail;
}

size_t tcpip_tcp_close(tcpip_stack_t *st, uint8_t *out_frame, size_t out_cap)
{
    tcpip_socket_t *s;
    const uint8_t *mac;
    uint32_t nhop;
    if (!st || !out_frame) return 0;
    s = &st->sock;
    if (!s->in_use) return 0;
    if (s->state != TCPIP_TCP_ESTABLISHED && s->state != TCPIP_TCP_CLOSE_WAIT) return 0;
    nhop = route_next_hop(st, s->remote_ip);
    mac = (nhop == s->remote_ip) ?
          ((st->arp_reply_ready && st->arp_reply_ip == nhop) ? st->arp_reply_mac : NULL) :
          (st->gateway_mac_known ? st->gateway_mac : NULL);
    if (!mac) { set_err(st, "no mac for fin"); return 0; }
    {
        size_t flen = tcpip_build_tcp_frame(st, s->remote_ip, mac, s->local_port, s->remote_port,
                                            s->snd_nxt, s->rcv_nxt, (uint8_t)(TCPIP_TCP_FIN | TCPIP_TCP_ACK),
                                            4096, NULL, 0, out_frame, out_cap);
        if (flen > 0) {
            s->snd_nxt += 1; /* FIN consumes 1 seq */
            s->fin_sent = true;
            if (s->state == TCPIP_TCP_ESTABLISHED) s->state = TCPIP_TCP_FIN_WAIT;
            else if (s->state == TCPIP_TCP_CLOSE_WAIT) s->state = TCPIP_TCP_LAST_ACK;
        }
        return flen;
    }
}

bool tcpip_tcp_is_established(const tcpip_stack_t *st)
{
    return st && st->sock.in_use && st->sock.state == TCPIP_TCP_ESTABLISHED;
}
bool tcpip_tcp_is_closed(const tcpip_stack_t *st)
{
    return !st || !st->sock.in_use || st->sock.state == TCPIP_TCP_CLOSED || st->sock.state == TCPIP_TCP_TIME_WAIT;
}
bool tcpip_tcp_has_data(const tcpip_stack_t *st)
{
    return st && st->sock.rx_len > st->sock.rx_read;
}

/* --- Minimal HTTP GET over frame I/O callbacks --- */

static int find_header_end(const char *buf, size_t len)
{
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i]=='\r' && buf[i+1]=='\n' && buf[i+2]=='\r' && buf[i+3]=='\n') return (int)(i+4);
    }
    for (size_t i = 0; i + 1 < len; i++) {
        if (buf[i]=='\n' && buf[i+1]=='\n') return (int)(i+2);
    }
    return -1;
}

int tcpip_http_get(tcpip_stack_t *st, uint32_t remote_ip, uint16_t port,
                   const char *host, const char *path,
                   tcpip_tx_fn tx, tcpip_rx_fn rx, void *io_ctx,
                   char *body_out, size_t body_cap, size_t *body_len_out,
                   int max_rounds)
{
    uint8_t frame[TCPIP_FRAME_MAX];
    uint8_t rxbuf[TCPIP_FRAME_MAX];
    uint8_t reply[TCPIP_FRAME_MAX];
    char req[512];
    int req_len;
    size_t flen;
    int status = -1;
    char http_buf[8192];
    size_t http_len = 0;
    bool req_sent = false;
    bool fin_sent = false;

    if (!st || !tx || !rx || !host || !path || !body_out || body_cap == 0) return -1;
    body_out[0] = '\0';
    if (body_len_out) *body_len_out = 0;

    /* Resolve gateway MAC via ARP if needed */
    {
        uint32_t nhop = route_next_hop(st, remote_ip);
        bool need_mac = (nhop == remote_ip) ? !(st->arp_reply_ready && st->arp_reply_ip == nhop) : !st->gateway_mac_known;
        if (need_mac) {
            flen = tcpip_build_arp_request(st, nhop, frame, sizeof(frame));
            if (flen == 0) { set_err(st, "arp build failed"); return -2; }
            tx(frame, flen, io_ctx);
            st->arp_pending = true; st->arp_pending_ip = nhop;
            /* wait for ARP reply */
            for (int i = 0; i < max_rounds; i++) {
                int r = rx(rxbuf, sizeof(rxbuf), io_ctx);
                if (r > 0) {
                    size_t rep = tcpip_handle_frame(st, rxbuf, (size_t)r, reply, sizeof(reply));
                    if (rep > 0) tx(reply, rep, io_ctx);
                    if ((nhop == st->cfg.gateway && st->gateway_mac_known) ||
                        (nhop != st->cfg.gateway && st->arp_reply_ready && st->arp_reply_ip == nhop)) break;
                }
            }
        }
    }

    /* TCP connect */
    flen = tcpip_tcp_connect(st, remote_ip, port, 0, frame, sizeof(frame));
    if (flen == 0) { set_err(st, "tcp connect build failed (no mac?)"); return -3; }
    tx(frame, flen, io_ctx);

    req_len = snprintf(req, sizeof(req),
                       "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: lfs-tcpip-min/0.1\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                       path, host);
    if (req_len <= 0 || (size_t)req_len >= sizeof(req)) return -4;

    for (int round = 0; round < max_rounds; round++) {
        int r = rx(rxbuf, sizeof(rxbuf), io_ctx);
        if (r > 0) {
            size_t rep = tcpip_handle_frame(st, rxbuf, (size_t)r, reply, sizeof(reply));
            if (rep > 0) tx(reply, rep, io_ctx);
        }

        /* if established, send request once */
        if (tcpip_tcp_is_established(st) && !req_sent) {
            tcpip_tcp_queue_send(st, (const uint8_t *)req, (size_t)req_len);
            flen = tcpip_tcp_build_next(st, frame, sizeof(frame));
            if (flen > 0) { tx(frame, flen, io_ctx); req_sent = true; }
        }

        /* drain received payload into http buffer */
        {
            uint8_t tmp[1024];
            size_t n;
            while ((n = tcpip_tcp_recv(st, tmp, sizeof(tmp))) > 0) {
                size_t take = n;
                if (http_len + take >= sizeof(http_buf)) take = sizeof(http_buf) - 1 - http_len;
                if (take > 0) { memcpy(http_buf + http_len, tmp, take); http_len += take; http_buf[http_len] = '\0'; }
            }
        }

        /* if server closed (FIN received) and we got headers+body, parse */
        if (st->sock.fin_received && http_len > 0) {
            break;
        }

        /* if established, request sent, and no more data after some rounds, send FIN */
        if (tcpip_tcp_is_established(st) && req_sent && !fin_sent && http_len > 0 && r <= 0) {
            /* wait a few idle rounds then close */
        }

        /* if connection closed abruptly */
        if (st->sock.rst_received) break;
        if (st->sock.state == TCPIP_TCP_CLOSED && req_sent) break;
        if (st->sock.state == TCPIP_TCP_TIME_WAIT) break;
    }

    /* if still established and we sent request, close politely */
    if (tcpip_tcp_is_established(st) && req_sent && !fin_sent) {
        flen = tcpip_tcp_close(st, frame, sizeof(frame));
        if (flen > 0) { tx(frame, flen, io_ctx); fin_sent = true; }
        /* drain a bit */
        for (int i = 0; i < 20; i++) {
            int r = rx(rxbuf, sizeof(rxbuf), io_ctx);
            if (r > 0) {
                size_t rep = tcpip_handle_frame(st, rxbuf, (size_t)r, reply, sizeof(reply));
                if (rep > 0) tx(reply, rep, io_ctx);
                uint8_t tmp[1024]; size_t n;
                while ((n = tcpip_tcp_recv(st, tmp, sizeof(tmp))) > 0) {
                    size_t take = n; if (http_len + take >= sizeof(http_buf)) take = sizeof(http_buf)-1-http_len;
                    if (take>0){ memcpy(http_buf+http_len,tmp,take); http_len+=take; http_buf[http_len]='\0'; }
                }
            }
            if (st->sock.fin_received || st->sock.state == TCPIP_TCP_TIME_WAIT || st->sock.state == TCPIP_TCP_CLOSED) break;
        }
    }

    if (http_len == 0) { set_err(st, "no http response"); return -5; }

    /* parse HTTP status and body */
    {
        int hdr_end = find_header_end(http_buf, http_len);
        const char *body = NULL;
        size_t blen = 0;
        /* parse status code */
        const char *p = http_buf;
        while (*p && *p != ' ') p++;
        while (*p == ' ') p++;
        status = atoi(p);
        if (hdr_end >= 0) { body = http_buf + hdr_end; blen = http_len - (size_t)hdr_end; }
        else { body = http_buf; blen = http_len; }
        if (blen >= body_cap) blen = body_cap - 1;
        memcpy(body_out, body, blen);
        body_out[blen] = '\0';
        if (body_len_out) *body_len_out = blen;
    }
    return status;
}
