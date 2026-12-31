#!/usr/bin/env bash
# One-command installer for totk-coop-server on a Linux server (Debian/Ubuntu, systemd).
# Builds the server binary from this checkout, creates a dedicated non-root system user,
# stores the world in /var/lib/totk-coop, and enables a hardened systemd service.
#
# Usage (from repository root):
#   sudo bash server/install-linux.sh [--port 5578] [--players 4] [--password SECRET] [--mods-hash HEX|any]
#                                     [--enemy-health 0-200] [--enemy-damage 0-200]
set -euo pipefail

# Run again (an update), it keeps the settings that are not given anew.
ENV_FILE=/etc/totk-coop/server.env
kept() { sed -n "s/^$1=\"\{0,1\}\([^\"]*\)\"\{0,1\}\$/\1/p" "$ENV_FILE" 2>/dev/null || true; }
PORT="$(kept TOTK_COOP_SERVER_PORT)"; PORT="${PORT:-5578}"
PLAYERS="$(kept TOTK_COOP_PLAYER_LIMIT)"; PLAYERS="${PLAYERS:-4}"
PASSWORD="$(kept TOTK_COOP_PASSWORD)"
ENEMY_HEALTH="$(kept TOTK_COOP_ENEMY_HEALTH)"
ENEMY_DAMAGE="$(kept TOTK_COOP_ENEMY_DAMAGE)"
MODS_HASH="$(kept TOTK_COOP_MODS_HASH)"

while [ $# -gt 0 ]; do
    case "$1" in
        --port) PORT="$2"; shift 2 ;;
        --players) PLAYERS="$2"; shift 2 ;;
        --enemy-health) ENEMY_HEALTH="$2"; shift 2 ;;
        --enemy-damage) ENEMY_DAMAGE="$2"; shift 2 ;;
        --password) PASSWORD="$2"; shift 2 ;;
        --mods-hash) MODS_HASH="$2"; shift 2 ;;
        -h|--help)
            sed -n '2,9p' "$0"
            exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

case "$PASSWORD" in *[\"\\]*|*$'\n'*) echo "The password may not have quotes, backslashes or line ends." >&2; exit 2 ;; esac
if [ "$(id -u)" -ne 0 ]; then
    echo "Run as root (e.g. sudo bash server/install-linux.sh ...)" >&2
    exit 1
fi

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CC="${CC:-clang}"
if ! command -v "$CC" >/dev/null 2>&1; then
    CC=gcc
fi
if ! command -v "$CC" >/dev/null 2>&1; then
    echo "Neither clang nor gcc found. Install one (e.g. apt install clang)." >&2
    exit 1
fi

echo "Building totk-coop-server with $CC..."
"$CC" -O2 -std=gnu2x -Wall -Wextra -I"$REPO_ROOT/runtime" \
    "$REPO_ROOT/server/totk_coop_server.c" \
    "$REPO_ROOT/server/coop_broker.c" "$REPO_ROOT/runtime/coop_discovery.c" \
    "$REPO_ROOT/runtime/coop_crypto.c" "$REPO_ROOT/runtime/sha256.c" "$REPO_ROOT/runtime/third_party/monocypher/monocypher.c" \
    "$REPO_ROOT/runtime/coop_relay.c" \
    "$REPO_ROOT/runtime/coop_world.c" \
    "$REPO_ROOT/runtime/coop_areas.c" \
    -o /usr/local/bin/totk-coop-server -lpthread
chmod 0755 /usr/local/bin/totk-coop-server

if ! id -u totk-coop >/dev/null 2>&1; then
    useradd --system --no-create-home --shell /usr/sbin/nologin totk-coop
fi

mkdir -p /etc/totk-coop /var/lib/totk-coop
chown totk-coop:totk-coop /var/lib/totk-coop
chmod 0750 /var/lib/totk-coop

umask 0077
cat > "$ENV_FILE" <<EOF
TOTK_COOP_SERVER_PORT=$PORT
TOTK_COOP_PLAYER_LIMIT=$PLAYERS
TOTK_COOP_PASSWORD="$PASSWORD"
TOTK_COOP_ENEMY_HEALTH=$ENEMY_HEALTH
TOTK_COOP_ENEMY_DAMAGE=$ENEMY_DAMAGE
TOTK_COOP_MODS_HASH=$MODS_HASH
EOF
chown root:totk-coop "$ENV_FILE"
chmod 0640 "$ENV_FILE"

cat > /etc/systemd/system/totk-coop-server.service <<'EOF'
[Unit]
Description=TotK Recomp Co-op Server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=totk-coop
Group=totk-coop
StateDirectory=totk-coop
EnvironmentFile=/etc/totk-coop/server.env
ExecStart=/usr/local/bin/totk-coop-server --control-port 0
Restart=on-failure
RestartSec=3
NoNewPrivileges=yes
PrivateTmp=yes
ProtectSystem=strict
ProtectHome=yes
ProtectKernelTunables=yes
ProtectKernelModules=yes
ProtectControlGroups=yes
RestrictNamespaces=yes
LockPersonality=yes
MemoryDenyWriteExecute=yes
CapabilityBoundingSet=

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable totk-coop-server.service
systemctl restart totk-coop-server.service

echo ""
echo "totk-coop-server is running on TCP+UDP port $PORT (up to $PLAYERS players)."
echo "Edit settings: $ENV_FILE (then: sudo systemctl restart totk-coop-server)"
echo "Logs:          journalctl -u totk-coop-server -f"
echo "Status:        systemctl status totk-coop-server"
echo "Reminder:      allow TCP and UDP port $PORT in your firewall (or use Tailscale)."
