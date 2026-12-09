#include <net/dns.h>
#include <net/ip.h>
#include <net/udp.h>

#include <net/net.h>
#include <sys/std.h>
#include <sys/types.h>

u16 hostToNetShort(u16 val) {
    return (u16)((val << 8) | (val >> 8));
}

void encode_dns_name(const char *name, u8 *out, u16 *out_len) {
      u16 pos = 0;
      const char *label = name;

      while (*label != '\0') {
          u16 label_len = 0;
          while (label[label_len] != '.' && label[label_len] != '\0')
              label_len++;

          if (label_len == 0 || label_len > 63)
              return;  // invalid name

          out[pos++] = (u8)label_len;

          for (u16 i = 0; i < label_len; i++)
              out[pos++] = (u8)label[i];

          label += label_len;
          if (*label == '.')
              label++;
      }

      out[pos++] = 0;  // root-label terminator
      *out_len = pos;
  }


void send_dns(const char *name) {
    u8 query[512];
    u16 pos = 0;

    DnsHeader header = {0};
    header.id      = hostToNetShort(0x1234);
    header.flags   = hostToNetShort(DNS_FLAG_RECURSION_DESIRED);
    header.qdCount = hostToNetShort(1);

    memcpy(query + pos, &header, sizeof(header));
    pos += sizeof(header);

    u16 nameLen;
    encode_dns_name(name, query + pos, &nameLen);
    pos += nameLen;

    u16 qtype = hostToNetShort(DNS_TYPE_A);
    u16 qclass = hostToNetShort(DNS_CLASS_IN);
    memcpy(query + pos, &qtype, sizeof(qtype));
    pos += sizeof(qtype);
    memcpy(query + pos, &qclass, sizeof(qclass));
    pos += sizeof(qclass);

    udp_request_start(IP(8, 8, 4, 4), 49152, 53, query, pos);
}

static u16 dns_read16(const u8 *p) {
    return (u16)((p[0] << 8) | p[1]);
}

/*
* Skips one name inside a DNS message, handling length-prefixed labels and
* compression pointers (RFC 1035 4.1.4). Advances *pos past the name.
*/
static int dns_skip_name(const u8 *msg, u16 len, u16 *pos) {
    u16 p = *pos;

    for (;;) {
        if (p >= len)
            return -1;
        u8 label = msg[p];

        if (label == 0) {
            p++;
            break;
        }
        if ((label & 0xC0) == 0xC0) {
            p += 2;
            break;
        }
        if ((label & 0xC0) != 0)
            return -1;

        p += 1 + label;
        if (p > len)
            return -1;
    }

    *pos = p;
    return 0;
}

/*
* Returns the response code (rcode) from a DNS reply, or -1 if the message
* is too short to contain a header.
*/
int dns_reply_rcode(const u8 *reply, u16 len) {
    if (len < sizeof(DnsHeader))
        return -1;
    return dns_read16(reply + 2) & 0x000F;
}

/*
* Parses a DNS reply message and returns the first A record address in host
* byte order. Returns 0 on success, -1 if the message is malformed or
* contains no usable A record.
*/
int dns_parse_reply(const u8 *reply, u16 len, u32 *out_ip) {
    if (len < sizeof(DnsHeader))
        return -1;

    u16 flags   = dns_read16(reply + 2);
    u16 qdCount = dns_read16(reply + 4);
    u16 anCount = dns_read16(reply + 6);

    if ((flags & 0x8000) == 0)      // must be a response
        return -1;
    if ((flags & 0x000F) != 0)      // rcode must be NOERROR
        return -1;

    u16 pos = sizeof(DnsHeader);

    // Skip the question section (the name, plus qtype/qclass).
    for (u16 q = 0; q < qdCount; q++) {
        if (dns_skip_name(reply, len, &pos) != 0)
            return -1;
        pos += 4;
        if (pos > len)
            return -1;
    }

    // Walk the answer records; names here can also be compressed.
    for (u16 a = 0; a < anCount; a++) {
        if (dns_skip_name(reply, len, &pos) != 0)
            return -1;
        if (pos + 10 > len)
            return -1;

        u16 type     = dns_read16(reply + pos);
        u16 rdlength = dns_read16(reply + pos + 8);
        pos += 10;

        if (type == DNS_TYPE_A && rdlength == 4) {
            if (pos + 4 > len)
                return -1;
            *out_ip = ((u32)reply[pos] << 24) |
                      ((u32)reply[pos + 1] << 16) |
                      ((u32)reply[pos + 2] << 8) |
                      reply[pos + 3];
            return 0;
        }

        pos += rdlength;
        if (pos > len)
            return -1;
    }

    return -1;
}
