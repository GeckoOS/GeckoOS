#include <net/arp.h>
#include <net/net.h>
#include <net/ethernet.h>
#include <sys/std.h>

#define ARP_CACHE_SIZE 16

typedef struct {
    u32 ip;
    u8  mac[6];
    int      valid;
} arp_entry_t;

static arp_entry_t arp_cache[ARP_CACHE_SIZE];

void arp_init(void) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
        arp_cache[i].valid = 0;
}

void arp_handle(u8 *data, u16 len) {
    if (len < sizeof(arp_packet_t)) return;
    arp_packet_t *arp = (arp_packet_t *)data;

    u16 op = __builtin_bswap16(arp->op);
    u32 target_ip = __builtin_bswap32(arp->target_ip);
    u32 sender_ip = __builtin_bswap32(arp->sender_ip);

    if (op == ARP_OP_REQUEST && target_ip == net_ip) {
        arp_packet_t reply;
        // Initialize all fields to zero first to avoid garbage
        __builtin_memset(&reply, 0, sizeof(arp_packet_t));

        reply.hw_type    = __builtin_bswap16(ARP_HWTYPE_ETHER);
        reply.proto_type = __builtin_bswap16(ARP_PROTYPE_IPV4);
        reply.hw_size    = 6;
        reply.proto_size = 4;
        reply.op         = __builtin_bswap16(ARP_OP_REPLY);

        for (int i = 0; i < 6; i++) {
            reply.sender_mac[i] = net_mac[i];
            reply.target_mac[i] = arp->sender_mac[i];
        }
        reply.sender_ip = __builtin_bswap32(net_ip);
        reply.target_ip = arp->sender_ip;

        net_send_frame(arp->sender_mac, ETHER_TYPE_ARP, &reply, sizeof(arp_packet_t));
    }

    // Update cache for both requests and replies (if it's a reply, it's the sender's info we want)
    if (op == ARP_OP_REQUEST || op == ARP_OP_REPLY) {
        int found = 0;
        for (int i = 0; i < ARP_CACHE_SIZE; i++) {
            if (arp_cache[i].valid && arp_cache[i].ip == sender_ip) {
                for(int j=0; j<6; j++) arp_cache[i].mac[j] = arp->sender_mac[j];
                found = 1;
                break;
            }
        }

        if (!found) {
            for (int i = 0; i < ARP_CACHE_SIZE; i++) {
                if (!arp_cache[i].valid) {
                    arp_cache[i].ip = sender_ip;
                    for(int j=0; j<6; j++) arp_cache[i].mac[j] = arp->sender_mac[j];
                    arp_cache[i].valid = 1;
                    break;
                }
            }
        }
    }
}

void arp_request(u32 target_ip) {
    arp_packet_t req;
    __builtin_memset(&req, 0, sizeof(arp_packet_t));

    req.hw_type    = __builtin_bswap16(ARP_HWTYPE_ETHER);
    req.proto_type = __builtin_bswap16(ARP_PROTYPE_IPV4);
    req.hw_size    = 6;
    req.proto_size = 4;
    req.op         = __builtin_bswap16(ARP_OP_REQUEST);

    for (int i = 0; i < 6; i++) {
        req.sender_mac[i] = net_mac[i];
        req.target_mac[i] = 0;
    }
    req.sender_ip = __builtin_bswap32(net_ip);
    req.target_ip = __builtin_bswap32(target_ip);

    net_send_frame(MAC_BROADCAST, ETHER_TYPE_ARP, &req, sizeof(arp_packet_t));
}

int arp_resolve(u32 ip, u8 out_mac[6]) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (arp_cache[i].valid && arp_cache[i].ip == ip) {
            for(int j=0; j<6; j++) out_mac[j] = arp_cache[i].mac[j];
            return 1;
        }
    }
    return 0;
}
