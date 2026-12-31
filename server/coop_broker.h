// Self-hostable room-code signaling, RFC 5389 STUN, UDP hole-punching coordinator, and optional blind TCP relay server.
// Runs via `totk-coop-server --broker-server`. Never inspects or decrypts game traffic: relayed connections carry
// end-to-end X25519 + ChaCha20-Poly1305 sessions directly between host and guest.
#pragma once
#include <stdarg.h>

typedef struct {
    void (*log)(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
    int port;           // TCP + UDP port (default 5580)
    int local_only;     // 1: bind 127.0.0.1 only
    int max_rooms;      // max concurrent registered rooms (default 256)
    int relay_enabled;  // 1: allow blind TCP relay fallback; 0: signaling + STUN only
    int status_port;    // optional read-only status port (aggregate counts only); 0: none
} BrokerOptions;

int coop_broker_run(const BrokerOptions *o);
void coop_broker_stop(void);
