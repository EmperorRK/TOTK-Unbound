// Room-code discovery, RFC 5389 STUN reflexive address probing, UDP hole punching, and encrypted broker signaling/relay.
// Used by both coop_relay.c (host/server publishing a room code) and coop_session.c (guest joining a room code).
#pragma once
#include "coop_crypto.h"
#include "coop_net.h"
#include "coop_roomcode.h"
#include <stddef.h>
#include <stdint.h>

enum {
    COOP_BROKER_PORT = 5580,
    COOP_BROKER_TAG = 0xB0,      // HKDF tag_byte for broker control channel (distinct from player ids 1..8)
    COOP_STUN_REQ_SIZE = 20,
    COOP_STUN_RESP_SIZE = 32,
};

// Parse "host:port" or "host" (fills *port with default_port when omitted). Returns 1 on valid input.
int coop_parse_host_port(const char *spec, char *host, size_t host_cap, int *port, int default_port);

// RFC 5389 STUN Binding Request / Response (IPv4 XOR-MAPPED-ADDRESS).
void coop_stun_build_request(uint8_t out[COOP_STUN_REQ_SIZE], uint8_t txid[12]);
int coop_stun_is_request(const uint8_t *pkt, size_t len);
size_t coop_stun_build_response(const uint8_t req[COOP_STUN_REQ_SIZE], const struct sockaddr_in *from, uint8_t out[COOP_STUN_RESP_SIZE]);
int coop_stun_parse_response(const uint8_t *pkt, size_t len, const uint8_t txid[12], struct sockaddr_in *mapped);

// The room loop owns UDP. The discovery worker only hands it address updates and connected tunnels.
typedef struct {
    coop_mutex lock;
    struct sockaddr_in stun, punch[8];
    double next_probe, next_punch, punch_until[8];
    uint8_t txid[12];
    int mapped, stopped;
    coop_sock incoming[8];
    int count;
    char endpoint[160], requested[COOP_ROOM_CODE_CAP], active[COOP_ROOM_CODE_CAP];
    int port;
    void (*log)(const char *fmt, ...);
} CoopHostBroker;

int coop_broker_start(CoopHostBroker *b, const char *endpoint, const char *code, int port, void (*log)(const char *, ...));
void coop_broker_close(CoopHostBroker *b);
coop_sock coop_broker_step(CoopHostBroker *b, coop_sock udp, double now, char code[COOP_ROOM_CODE_CAP]);
void coop_broker_mapped(CoopHostBroker *b, const char *packet, size_t n, const struct sockaddr_in *from);

typedef enum {
    COOP_DISC_OK = 0,
    COOP_DISC_NO_BROKER,
    COOP_DISC_BROKER_UNREACHABLE,
    COOP_DISC_NOT_FOUND,
    COOP_DISC_CONNECT_FAILED,
} CoopDiscResult;

typedef struct {
    coop_sock tcp_sock;           // ready for end-to-end v13 co-op handshake
    int relayed;                  // 1: TCP goes through broker blind relay; 0: direct TCP
    struct sockaddr_in udp_peer;  // host's direct UDP address (for hole-punched/direct fast path)
} CoopDiscJoined;

// Resolve room code through broker_spec, run STUN + simultaneous UDP hole punching on udp_sock,
// try direct TCP (public address), and fall back to an end-to-end encrypted blind relay tunnel if needed.
CoopDiscResult coop_discover_join(const char *broker_spec, const char *room_code, coop_sock udp_sock, CoopDiscJoined *out);
