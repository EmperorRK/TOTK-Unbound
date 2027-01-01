# The co-op server

A room for 2 to 8 players (4 by default) in which nobody has to host. It has no game and no game files. Every game joins it as it would join a host, and the server keeps the world: shared progress, beaten enemies and everything else a player who comes later needs.

- `totk_coop_server.c`: the program. The room itself is `runtime/coop_relay.c`, the same as in a hosting game; `--broker-server` runs the self-hostable room-code discovery, STUN, and blind relay broker (`server/coop_broker.c`).
- `coop_server_view.py`: a window that runs the program and shows who is on, what happened, and the world's backups.
- `Dockerfile` and `docker-compose.yml`: a non-root container for a NAS or home server.
- `install-linux.sh`: a one-command hardened systemd installer for a Linux server.
- What is said on the wire, and what the server keeps: [docs/online-protocol.md](../docs/online-protocol.md).

## Running it

    totk-coop-server --state-dir world

Players join TCP and UDP port 5578 of this computer; let both through its firewall (UDP carries movement and voice; without it everything falls back to TCP). Gameplay traffic is encrypted with X25519 + ChaCha20-Poly1305; set `--password` / `TOTK_COOP_PASSWORD` before exposing a room to the internet so clients mutually verify the room.

The status port (TCP 5579 by default) is public and unencrypted. When the host [shares a mod list from Companion](../docs/companion.md#sync-mods-for-a-co-op-room), anyone with access to this port can read it. Friends need access to it for automatic mod comparison. You can also send a `.totkmods` file privately.

| Option | |
| --- | --- |
| `--port N` | the players' port, 5578 (or 5580 with `--broker-server`; also `TOTK_COOP_SERVER_PORT`) |
| `--players 2-8` | how many players may join, 4 by default (also `TOTK_COOP_PLAYER_LIMIT`) |
| `--state-dir DIR` | where the world is kept; without it the world ends with the server (also `STATE_DIRECTORY`) |
| `--enemy-health N`, `--enemy-damage N` | how many percent more health enemies have, and how much more damage players take, for each player after the first: 0 to 200, 0 by default (also `TOTK_COOP_ENEMY_HEALTH`, `TOTK_COOP_ENEMY_DAMAGE`) |
| `--password PW` | what players must have entered (better as `TOTK_COOP_PASSWORD`, where other users of the computer cannot read it) |
| `--mods-hash HEX` | the mods players must have; `any`: not checked; otherwise as the first player's (also `TOTK_COOP_MODS_HASH`) |
| `--broker HOST[:PORT]` | publish this room under a `HYRULE-4829`-style room code on a broker (also `TOTK_COOP_BROKER`) |
| `--room-code CODE` | request a specific room code when `--broker` is set (also `TOTK_COOP_ROOM_CODE`) |
| `--broker-server` | run as a self-hosted room-code discovery, RFC 5389 STUN, and blind TCP relay broker (default port 5580) |
| `--no-relay` | with `--broker-server`: signaling and STUN only, no TCP relay forwarding |
| `--status-port N`, `--control-port N` | for the window: the port + 1 and + 2; 0 turns one off. Orders are taken from this computer only |
| `--local-only` | only this computer can join; no window |
| `--stdin-control` | a line `stop`, or the end of its input, ends it |

### Self-hosting a room-code broker

    totk-coop-server --broker-server --port 5580

Allow TCP and UDP port 5580 on the broker host. Players enter the broker's `host:5580` in **F1 › Online › Room › Room broker** (or `coop_broker` in `totk.ini`). The broker never decrypts game traffic: relayed sessions are spliced blindly so host and guest encrypt end-to-end. Add `--no-relay` to run a low-bandwidth signaling/STUN-only broker.

Ctrl-C ends it as well. It saves the world first.

`solo-areas.txt` in the state folder lists the areas where everyone plays alone (`runtime/coop_areas.c`). A change is used at once.

## Docker (NAS or home server)

From the repository root:

    docker compose -f server/docker-compose.yml up -d

The container runs as an unprivileged user (`10001:10001`) with a read-only root filesystem, all capabilities dropped, and world data persisted in a Docker volume.

## Rented Linux server (systemd)

From the repository root on Debian or Ubuntu:

    sudo bash server/install-linux.sh --port 5578 --players 4 --password "choose-a-password"

This compiles `totk-coop-server`, creates a locked `totk-coop` system user, keeps the password in `/etc/totk-coop/server.env` (`0640`), and starts a hardened `totk-coop-server.service`.

## The window

    python coop_server_view.py

It needs Python with Tk and the program beside it. **Settings** has the ports, password and folder. **Backups** goes back to an earlier world. **Empty the world** lets the next player start it afresh. Closing the window ends the server.

`--watch HOST` shows a server that runs elsewhere, `--status HOST` prints it once, and `--order list` manages the backups without a window.

## Building it

    clang -O2 -std=gnu2x -Iruntime server/totk_coop_server.c server/coop_broker.c \
      runtime/coop_relay.c runtime/coop_world.c runtime/coop_areas.c \
      runtime/coop_crypto.c runtime/coop_discovery.c runtime/sha256.c \
      runtime/third_party/monocypher/monocypher.c -o totk-coop-server

On Windows add `-lws2_32 -lbcrypt`, on Linux `-lpthread`.
