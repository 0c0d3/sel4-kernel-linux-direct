/*
 * dns_min.c - Minimal DNS A-record resolver.
 * SPDX-License-Identifier: MIT
 */
#include "dns_min.h"
#include "tcpip_min.h"

#include <string.h>
#include <stdio.h>

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|(uint32_t)p[3]; }

static uint16_t csum16(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    size_t i = 0;
    while (i + 1 < len) { sum += (uint32_t)((uint16_t)p[i] << 8 | p[i+1]); i += 2; }
    if (i < len) sum += (uint32_t)((uint16_t)p[i] << 8);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

const char *dns_rcode_name(uint16_t rcode)
{
    switch (rcode) {
    case 0: return "NOERROR";
    case 1: return "FORMERR";
    case 2: return "SERVFAIL";
    case 3: return "NXDOMAIN";
    case 4: return "NOTIMP";
    case 5: return "REFUSED";
    default: return "RCODE?";
    }
}

static bool dns_label_char_ok(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_';
}

size_t dns_build_a_query(uint16_t id, const char *hostname,
                         uint8_t *out, size_t out_cap)
{
    size_t pos = 0;
    const char *p;
    const char *label;
    size_t name_len;
    if (!hostname || !out || out_cap < 12) return 0;
    while (*hostname == '.') hostname++;
    name_len = strlen(hostname);
    while (name_len > 0 && hostname[name_len - 1] == '.') name_len--;
    if (name_len == 0 || name_len > DNS_MAX_NAME) return 0;

    /* Header */
    wr16(out + 0, id);
    wr16(out + 2, 0x0100); /* RD */
    wr16(out + 4, 1); /* QDCOUNT */
    wr16(out + 6, 0);
    wr16(out + 8, 0);
    wr16(out + 10, 0);
    pos = 12;

    /* QNAME */
    label = hostname;
    for (p = hostname; ; p++) {
        char ch = *p;
        bool at_end = ((size_t)(p - hostname) >= name_len);
        if (at_end || ch == '.') {
            size_t llen = (size_t)(p - label);
            if (llen == 0 || llen > 63) return 0;
            if (pos + 1 + llen > out_cap) return 0;
            out[pos++] = (uint8_t)llen;
            for (size_t k = 0; k < llen; k++) {
                char lc = label[k];
                if (!dns_label_char_ok(lc)) return 0;
                out[pos++] = (uint8_t)lc;
            }
            if (at_end) break;
            label = p + 1;
            if ((size_t)(label - hostname) >= name_len) break;
            continue;
        } else {
            if (!dns_label_char_ok(ch)) return 0;
        }
        if (at_end) break;
    }
    if (pos + 5 > out_cap) return 0;
    out[pos++] = 0;
    wr16(out + pos, 1); pos += 2; /* QTYPE A */
    wr16(out + pos, 1); pos += 2; /* QCLASS IN */
    return pos;
}

static size_t dns_skip_name(const uint8_t *pkt, size_t len, size_t off)
{
    size_t i = off;
    unsigned jumps = 0;
    bool jumped = false;
    size_t ret = 0;
    while (i < len) {
        uint8_t c = pkt[i];
        if (c == 0) {
            if (!jumped) ret = i + 1;
            return ret ? ret : (i + 1);
        }
        if ((c & 0xC0u) == 0xC0u) {
            if (i + 1 >= len) return 0;
            if (!jumped) ret = i + 2;
            i = ((size_t)(c & 0x3Fu) << 8) | pkt[i + 1];
            if (++jumps > 16) return 0;
            jumped = true;
            continue;
        }
        if ((c & 0xC0u) != 0) return 0;
        if (i + 1 + c > len) return 0;
        i += 1 + c;
        if (!jumped) ret = i;
    }
    return 0;
}

static void dns_read_name(const uint8_t *pkt, size_t len, size_t off, char *out, size_t out_cap)
{
    size_t i = off;
    size_t o = 0;
    unsigned jumps = 0;
    if (!out || out_cap == 0) return;
    out[0] = '\0';
    while (i < len) {
        uint8_t c = pkt[i];
        if (c == 0) { out[o < out_cap ? o : out_cap - 1] = '\0'; return; }
        if ((c & 0xC0u) == 0xC0u) {
            if (i + 1 >= len) return;
            i = ((size_t)(c & 0x3Fu) << 8) | pkt[i + 1];
            if (++jumps > 16) return;
            continue;
        }
        if (c > 63) return;
        if (i + 1 + c > len) return;
        if (o != 0) { if (o + 1 < out_cap) out[o++] = '.'; }
        for (size_t k = 0; k < c && o + 1 < out_cap; k++) out[o++] = (char)pkt[i + 1 + k];
        out[o] = '\0';
        i += 1 + c;
    }
}

bool dns_parse_a_response(const uint8_t *packet, size_t len, dns_a_result_t *out)
{
    uint16_t flags, qd, an, rcode;
    size_t off;
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!packet || len < 12) { snprintf(out->error, sizeof(out->error), "short packet"); return false; }
    out->id = rd16(packet + 0);
    flags = rd16(packet + 2);
    qd = rd16(packet + 4);
    an = rd16(packet + 6);
    out->ancount = an;
    out->rcode = (uint16_t)(flags & 0x000Fu);
    rcode = out->rcode;
    if ((flags & 0x8000u) == 0) { snprintf(out->error, sizeof(out->error), "not a response"); return false; }
    if (rcode != 0) { snprintf(out->error, sizeof(out->error), "dns rcode %u (%s)", (unsigned)rcode, dns_rcode_name(rcode)); return false; }

    off = 12;
    for (uint16_t i = 0; i < qd; i++) {
        size_t n = dns_skip_name(packet, len, off);
        if (n == 0 || n + 4 > len) { snprintf(out->error, sizeof(out->error), "bad qname"); return false; }
        if (i == 0) dns_read_name(packet, len, off, out->name, sizeof(out->name));
        off = n + 4; /* type+class */
    }
    for (uint16_t i = 0; i < an; i++) {
        size_t n = dns_skip_name(packet, len, off);
        uint16_t type, cls, rdlen;
        uint32_t ttl;
        if (n == 0 || n + 10 > len) { snprintf(out->error, sizeof(out->error), "bad rr"); return false; }
        type = rd16(packet + n + 0);
        cls = rd16(packet + n + 2);
        ttl = rd32(packet + n + 4);
        rdlen = rd16(packet + n + 8);
        off = n + 10;
        if (off + rdlen > len) { snprintf(out->error, sizeof(out->error), "bad rdlen"); return false; }
        if (type == 1 && cls == 1 && rdlen == 4) {
            out->ok = true;
            out->ttl = ttl;
            out->addr = rd32(packet + off);
            if (out->name[0] == '\0') dns_read_name(packet, len, 12, out->name, sizeof(out->name));
            return true;
        }
        off += rdlen;
    }
    snprintf(out->error, sizeof(out->error), "no A record");
    return false;
}

size_t dns_build_udp_frame(const uint8_t src_mac[6], uint32_t src_ip, uint16_t src_port,
                           const uint8_t dst_mac[6], uint32_t dst_ip, uint16_t dst_port,
                           const uint8_t *payload, size_t payload_len,
                           uint8_t *out, size_t out_cap)
{
    size_t ip_len;
    size_t udp_len;
    size_t frame_len;
    uint8_t *ip;
    uint8_t *udp;
    uint16_t sum;
    uint8_t pseudo[12];
    uint32_t ssum = 0;
    const uint8_t *p;
    size_t i;

    if (!src_mac || !dst_mac || !payload || !out) return 0;
    udp_len = 8 + payload_len;
    ip_len = 20 + udp_len;
    frame_len = 14 + ip_len;
    if (frame_len > out_cap) return 0;
    memset(out, 0, frame_len);

    /* Ethernet */
    memcpy(out, dst_mac, 6);
    memcpy(out + 6, src_mac, 6);
    wr16(out + 12, TCPIP_ETHTYPE_IPV4);

    /* IP */
    ip = out + 14;
    ip[0] = 0x45;
    wr16(ip + 2, (uint16_t)ip_len);
    wr16(ip + 4, 0x2222);
    wr16(ip + 6, 0);
    ip[8] = 64;
    ip[9] = TCPIP_IP_PROTO_UDP;
    wr32(ip + 12, src_ip);
    wr32(ip + 16, dst_ip);
    wr16(ip + 10, 0);
    wr16(ip + 10, csum16(ip, 20));

    /* UDP */
    udp = ip + 20;
    wr16(udp + 0, src_port);
    wr16(udp + 2, dst_port);
    wr16(udp + 4, (uint16_t)udp_len);
    wr16(udp + 6, 0);
    memcpy(udp + 8, payload, payload_len);

    /* UDP checksum (optional for IPv4, but compute it) */
    wr32(pseudo + 0, src_ip);
    wr32(pseudo + 4, dst_ip);
    pseudo[8] = 0;
    pseudo[9] = TCPIP_IP_PROTO_UDP;
    wr16(pseudo + 10, (uint16_t)udp_len);
    p = pseudo;
    for (i = 0; i + 1 < 12; i += 2) ssum += (uint32_t)((uint16_t)p[i] << 8 | p[i+1]);
    p = udp;
    i = 0;
    while (i + 1 < udp_len) { ssum += (uint32_t)((uint16_t)p[i] << 8 | p[i+1]); i += 2; }
    if (i < udp_len) ssum += (uint32_t)((uint16_t)p[i] << 8);
    while (ssum >> 16) ssum = (ssum & 0xFFFFu) + (ssum >> 16);
    sum = (uint16_t)(~ssum & 0xFFFFu);
    if (sum == 0) sum = 0xFFFFu;
    wr16(udp + 6, sum);

    return frame_len;
}

bool dns_resolve_a(struct tcpip_stack *st, const char *hostname,
                   uint32_t dns_ip,
                   dns_tx_fn tx, dns_rx_fn rx, void *io_ctx,
                   uint32_t *out_addr, int max_rounds, dns_a_result_t *res_out)
{
    uint8_t q[DNS_MAX_PACKET];
    uint8_t frame[1518];
    uint8_t rxbuf[1518];
    uint8_t reply[1518];
    size_t qlen;
    dns_a_result_t res;
    uint16_t id = 0x1234;
    const uint8_t *dst_mac;
    uint32_t nhop;

    if (res_out) memset(res_out, 0, sizeof(*res_out));
    if (!st || !hostname || !tx || !rx || !out_addr) return false;

    qlen = dns_build_a_query(id, hostname, q, sizeof(q));
    if (qlen == 0) {
        if (res_out) snprintf(res_out->error, sizeof(res_out->error), "bad hostname");
        return false;
    }

    /* ensure gateway MAC known for DNS (usually off-link in usernet 10.0.2.3) */
    nhop = ((dns_ip & (st->cfg.netmask ? st->cfg.netmask : 0xFFFFFF00u)) == (st->cfg.ip & (st->cfg.netmask ? st->cfg.netmask : 0xFFFFFF00u))) ? dns_ip : st->cfg.gateway;
    if (nhop == dns_ip) {
        if (!(st->arp_reply_ready && st->arp_reply_ip == nhop)) {
            size_t flen = tcpip_build_arp_request(st, nhop, frame, sizeof(frame));
            if (flen) tx(frame, flen, io_ctx);
            for (int i = 0; i < max_rounds; i++) {
                int r = rx(rxbuf, sizeof(rxbuf), io_ctx);
                if (r > 0) { size_t rep = tcpip_handle_frame(st, rxbuf, (size_t)r, reply, sizeof(reply)); if (rep>0) tx(reply,rep,io_ctx); }
                if (st->arp_reply_ready && st->arp_reply_ip == nhop) break;
            }
        }
        dst_mac = (st->arp_reply_ready && st->arp_reply_ip == nhop) ? st->arp_reply_mac : NULL;
    } else {
        if (!st->gateway_mac_known) {
            size_t flen = tcpip_build_arp_request(st, nhop, frame, sizeof(frame));
            if (flen) tx(frame, flen, io_ctx);
            for (int i = 0; i < max_rounds; i++) {
                int r = rx(rxbuf, sizeof(rxbuf), io_ctx);
                if (r > 0) { size_t rep = tcpip_handle_frame(st, rxbuf, (size_t)r, reply, sizeof(reply)); if (rep>0) tx(reply,rep,io_ctx); }
                if (st->gateway_mac_known) break;
            }
        }
        dst_mac = st->gateway_mac_known ? st->gateway_mac : NULL;
    }
    if (!dst_mac) {
        if (res_out) snprintf(res_out->error, sizeof(res_out->error), "no mac for dns");
        return false;
    }

    {
        size_t flen = dns_build_udp_frame(st->cfg.mac, st->cfg.ip, 53000, dst_mac, dns_ip, DNS_PORT, q, qlen, frame, sizeof(frame));
        if (flen == 0) {
            if (res_out) snprintf(res_out->error, sizeof(res_out->error), "build udp failed");
            return false;
        }
        tx(frame, flen, io_ctx);
    }

    for (int i = 0; i < max_rounds; i++) {
        int r = rx(rxbuf, sizeof(rxbuf), io_ctx);
        if (r <= 0) continue;
        {
            size_t rep = tcpip_handle_frame(st, rxbuf, (size_t)r, reply, sizeof(reply));
            if (rep > 0) tx(reply, rep, io_ctx);
        }
        /* check if it's a UDP packet to our port 53000 */
        if ((size_t)r < 14 + 20 + 8) continue;
        if (rd16(rxbuf + 12) != TCPIP_ETHTYPE_IPV4) continue;
        {
            const uint8_t *ip = rxbuf + 14;
            size_t ihl = (size_t)(ip[0] & 0x0Fu) * 4u;
            uint16_t ip_total;
            if ((ip[0] >> 4) != 4 || ihl < 20) continue;
            ip_total = rd16(ip + 2);
            if ((size_t)14 + (size_t)ip_total > (size_t)r) continue;
            if (ip[9] != TCPIP_IP_PROTO_UDP) continue;
            /* Only trust answers from the resolver we asked. */
            if (rd32(ip + 12) != dns_ip) continue;
            /* The UDP header must fit in the IP payload before we read it. */
            if (ihl + 8u > (size_t)ip_total) continue;
            {
                const uint8_t *udp = ip + ihl;
                uint16_t sport = rd16(udp + 0);
                uint16_t dport = rd16(udp + 2);
                uint16_t ulen = rd16(udp + 4);
                if (dport != 53000 || sport != DNS_PORT) continue;
                if (ulen < 8 || (size_t)(udp - ip) + ulen > ip_total) continue;
                /* The transaction ID must echo the query (anti-spoofing). */
                if (rd16(udp + 8) != id) continue;
                if (dns_parse_a_response(udp + 8, (size_t)ulen - 8, &res)) {
                    if (res_out) *res_out = res;
                    if (res.ok) { *out_addr = res.addr; return true; }
                } else {
                    if (res_out) *res_out = res;
                    return false;
                }
            }
        }
    }
    if (res_out) snprintf(res_out->error, sizeof(res_out->error), "timeout");
    return false;
}
