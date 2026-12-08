#include <net/net.h>
#include <net/ethernet.h>
#include <net/arp.h>
#include <net/ip.h>
#include <drivers/e1000.h>
#include <sys/std.h>

u32 net_ip;
u32 net_gateway;
u32 net_subnet;
u8  net_mac[6];

static u8 tx_buf[2048];

void net_init(void) {
    net_ip      = IP(10, 0, 2, 15);
    net_gateway = IP(10, 0, 2, 2);
    net_subnet  = IP(255, 255, 255, 0);
    e1000_get_mac(net_mac);
}

void net_send_frame(u8 dst_mac[6], u16 ether_type, const void *payload, u16 len) {
    if (len > sizeof(tx_buf) - sizeof(eth_frame_t)) return;
    eth_frame_t *frame = (eth_frame_t *)tx_buf;
    for (int i = 0; i < 6; i++) {
        frame->dst[i] = dst_mac[i];
        frame->src[i] = net_mac[i];
    }
    frame->ether_type = __builtin_bswap16(ether_type);
    memcpy(frame->payload, payload, len);
    e1000_send(frame, sizeof(eth_frame_t) + len);
}

void net_handle_packet(u8 *data, u16 len) {
    if (len < sizeof(eth_frame_t)) return;

    eth_frame_t *frame = (eth_frame_t *)data;
    u16 type = __builtin_bswap16(frame->ether_type);

    // Either exactly our MAC or the broadcast address (the old per byte check accepted mixes of both)
    int ours = 1, broadcast = 1;
    for (int i = 0; i < 6; i++) {
        if (frame->dst[i] != net_mac[i]) ours = 0;
        if (frame->dst[i] != 0xFF) broadcast = 0;
    }
    if (!ours && !broadcast) return;

    switch (type) {
    case ETHER_TYPE_ARP:
        arp_handle(frame->payload, len - sizeof(eth_frame_t));
        break;
    case ETHER_TYPE_IPV4:
        ip_handle(frame->payload, len - sizeof(eth_frame_t));
        break;
    }
}