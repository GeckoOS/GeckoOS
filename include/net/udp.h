#pragma once

#include <sys/types.h>

#define IP_PROTO_UDP 17
#define UDP_MAX_PAYLOAD 1472
#define UDP_REPLY_PAYLOAD_MAX 1472

// Transport definitions

typedef struct {
    u16 src_port;
    u16 dst_port;
    u16 length;
    u16 checksum;
} __attribute__((packed)) udp_header_t;

typedef void (*udp_receive_handler_t)(
    u32 src_ip, u16 src_port,
    const u8 *payload, u16 payload_len
);

// A captured reply delivered to udp_request(). All fields are populated only
// when `received` is non-zero.
typedef struct {
    int      received;                       // 1 if a reply arrived before timeout
    u32 src_ip;                         // sender of the reply
    u16 src_port;                       // sender port of the reply
    u16 payload_len;                    // bytes copied into `payload`
    u8  payload[UDP_REPLY_PAYLOAD_MAX]; // reply payload (truncated if larger)
} udp_reply_t;

// UDP Functions

int udp_bind(u16 port, udp_receive_handler_t handler);

// Removes the binding installed on `port` (if any). Safe to call when no
// handler is registered on the port.
void udp_unbind(u16 port);

void udp_handle(u32 src_ip, u32 dst_ip,
                const u8 *packet, u16 packet_len);

int udp_send(u32 dst_ip, u16 src_port, u16 dst_port,
            const void *payload, u16 payload_len);

// Sends a UDP datagram and registers a one-shot reply capture on src_port.
// After this returns 0, the caller should pump inbound packets (e.g. via
// e1000_receive()) and periodically poll udp_request_try_reply() until it
// returns 0 (got a reply) or the desired timeout elapses. The capture is
// cleared by udp_request_finish().
int udp_request_start(u32 dst_ip, u16 src_port, u16 dst_port,
                      const void *payload, u16 payload_len);

// Polls for a reply matching the outstanding udp_request_start(). If a reply
// is available, populates `out` (if non-NULL) and returns 0. Returns -1 if
// no reply has arrived yet. Returns -2 if there is no outstanding request.
int udp_request_try_reply(udp_reply_t *out);

// Clears any outstanding request state and unbinds the capture handler.
void udp_request_finish(void);