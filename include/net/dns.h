#pragma once

#include <sys/types.h>

#pragma pack(push, 1)
typedef struct {
    u16 id;
    u16 flags;
    u16 qdCount;
    u16 anCount;
    u16 nsCount;
    u16 arCount;
} DnsHeader;
#pragma pack(pop)

#define DNS_FLAG_RECURSION_DESIRED 0x0100
#define DNS_TYPE_A  0x0001
#define DNS_CLASS_IN 0x0001
#define DNS_PORT 53

u16 hostToNetShort(u16 val);
void send_dns(const char *name);
int dns_parse_reply(const u8 *reply, u16 len, u32 *out_ip);
int dns_reply_rcode(const u8 *reply, u16 len);