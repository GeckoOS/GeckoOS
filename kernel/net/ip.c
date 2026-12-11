#include <net/ip.h>
#include <net/net.h>
#include <net/arp.h>
#include <net/ethernet.h>
#include <net/icmp.h>
#include <net/udp.h>
#include <drivers/e1000.h>
#include <drivers/clock/pit.h>
#include <sys/std.h>

u16 ip_checksum(void *data, u16 len) {
    u32 sum = 0;
    u16 *buf = (u16 *)data;

    while (len > 1) {
        sum += *buf++;
        len -= 2;
    }
    if (len == 1)
        sum += *(u8 *)buf;

    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);

    return ~sum;
}

void ip_send(u32 dst_ip, u8 protocol, const void *payload, u16 payload_len) {
    static u8 tx_buf[1514];
    static u16 id = 0; // Was a local, so every packet had id 0

    if (payload_len > sizeof(tx_buf) - sizeof(ip_header_t)) return;

    ip_header_t *ip = (ip_header_t *)tx_buf;
    ip->version         = 4;
    ip->ihl             = 5;
    ip->dscp            = 0;
    ip->ecn             = 0;
    ip->total_length    = __builtin_bswap16(sizeof(ip_header_t) + payload_len);
    ip->identification  = __builtin_bswap16(id++);
    ip->flags_fragment  = __builtin_bswap16(IP_DF);
    ip->ttl             = 64;
    ip->protocol        = protocol;
    ip->checksum        = 0;
    ip->src_ip          = __builtin_bswap32(net_ip);
    ip->dst_ip          = __builtin_bswap32(dst_ip);

    memcpy(ip->payload, payload, payload_len);
    ip->checksum = ip_checksum(ip, sizeof(ip_header_t));

    // ARP resolves the Ethernet next hop: hosts outside our subnet are reached through the gateway
    u32 next_hop = ((dst_ip & net_subnet) == (net_ip & net_subnet)) ? dst_ip : net_gateway;

    u8 dst_mac[6];
    for (int attempt = 0; attempt < 3; attempt++) {
        if (arp_resolve(next_hop, dst_mac)) {
            net_send_frame(dst_mac, ETHER_TYPE_IPV4, tx_buf, sizeof(ip_header_t) + payload_len);
            return;
        }

        arp_request(next_hop);

        // Pump inbound frames for up to ~400ms waiting for the ARP reply
        u64 start = pit_timer;
        while (pit_timer - start < 400 * PITHZ / 1000) {
            u8 rx_buf[2048];
            u16 rx_len;
            while (e1000_receive(rx_buf, &rx_len) == 0)
                net_handle_packet(rx_buf, rx_len);
            if (arp_resolve(next_hop, dst_mac)) {
                net_send_frame(dst_mac, ETHER_TYPE_IPV4, tx_buf, sizeof(ip_header_t) + payload_len);
                return;
            }
            pit_timer_wait_ms(10);
        }
    }
}

void ip_handle(u8 *data, u16 len) {
    ip_header_t *ip = (ip_header_t *)data;

    if (len < sizeof(ip_header_t)) return;
    if (ip->version != 4 || ip->ihl < 5) return;

    u32 dst_ip = __builtin_bswap32(ip->dst_ip);
    u32 src_ip = __builtin_bswap32(ip->src_ip);

    if (dst_ip != net_ip) return;

    u16 total_len = __builtin_bswap16(ip->total_length);
    u16 hdr_len   = ip->ihl * 4;
    if (total_len < hdr_len || total_len > len) return; // Malformed, avoid underflows / over-reads
    u16 payload_len = total_len - hdr_len;

    switch (ip->protocol) {
    case IP_PROTO_ICMP:
        icmp_handle(src_ip, data + hdr_len, payload_len); // Skip IP options too
        break;
    case IP_PROTO_UDP:
        udp_handle(src_ip, dst_ip, data + hdr_len, payload_len); // Skip IP options too
        break;
    }
}
