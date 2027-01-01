// The co-op's room: it lets players in, gives each a number and passes their lines on to those they are for. The same code
// runs inside a hosting game, which is player 0 itself (its guests are 1 to 7), and as the server program (server/), where
// nobody is player 0 and which also keeps the world (coop_world.h). The lines and rules: docs/online-protocol.md.
//
// relay_run is one loop on the thread that calls it. It alone changes who is here and it calls the hooks, never holding the
// room's lock; the other functions may be called from any thread, also from the hooks.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define COOP_PROTO 14               // games and servers of one session have the same (docs/online-protocol.md, "Versions")
#define COOP_KX_LINE "~kx "         // ephemeral X25519 key exchange: "~kx x25519:<64-hex>"
#define COOP_PROTO_LINE "~proto "   // encrypted introduction: "~proto <version> m=<mods hash> p=<password proof>"
#define COOP_WORLD_LINE "~world "   // a server to a player let in: which world this is, so that a game knows an old one
#define COOP_HOST_LINE "~host "     // a hosting game to its guests: backup host for handover ("~host <id> <address> <port>")
#define COOP_RULES_LINE "~rules "   // to every player: how much stronger enemies get with each player ("~rules <health %> <damage %>")

typedef struct {
    void (*log)(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // one line, no newline
    // The hosting game's, NULL on a server: a player was let in; one left (remaining: how many are still here); a line for
    // the game, 0 at its end, which it may write in.
    void (*joined)(int id);
    void (*left)(int id, int remaining);
    void (*line)(int id, char *line, size_t len);
} RelayHooks;

typedef struct {
    RelayHooks hooks;
    int port, local_only;           // local_only: this computer alone can connect
    int first_id, players;          // the numbers given out: first_id .. first_id + players - 1
    int hosted;                     // a hosting game: player 0 is here for good, and its clock and weather count for all
    int initial_moons, initial_rests; // carried over when a guest takes over hosting after handover
    int most_damage;                // of one hit
    int enemy_health, enemy_damage; // percent more for each player after the first (coop_difficulty.h)
    int all_maps;                   // test: objects go to everyone, whatever map they are on
    const char *password, *mods;    // mods: the hash a player must have; NULL or "": as the first player's; "any"
    const char *areas;              // the single-player areas' file (coop_areas.h); NULL: none
    const char *state_dir;          // a server's world; NULL: only in memory
    int status_port, control_port;  // a server's window (docs/online-protocol.md); 0: none
    const char *broker;             // optional discovery/relay server ("host[:port]"); NULL or "": direct IP only
    const char *room_code;          // optional requested room code when broker is set; NULL or "": auto-assigned
    const char *mod_list;           // optional public Companion export for the status port, encoded as base64
} RelayOptions;

int relay_run(const RelayOptions *o);   // 0: it cannot listen on the port; 1: relay_stop ended it, the world is saved
void relay_stop(void);                  // from any thread or signal handler

// Whole lines to every player but except (-1: to all), to one.
void relay_broadcast(const char *s, size_t n, int except);
void relay_to(int id, const char *s, size_t n);
void relay_say(char *s, size_t n);   // the hosting game's own lines, to all, and what is private only to that player; changes s

void relay_rules(int enemy_health, int enemy_damage);   // the hosting game's settings now: told to all when they changed

int relay_live(int id);      // is this player here?
int relay_count(void);       // how many are, without a hosting game
int relay_players(void);     // and with it
int relay_room_code(char *out, size_t cap);   // active broker-registered room code ("HYRULE-4829"); 0 if none
struct CoopFlow_;
int relay_flow(int id, struct CoopFlow_ *out);   // a player's traffic; 0: not here
