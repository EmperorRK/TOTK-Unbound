# Multi-stage, non-root container for totk-coop-server (no game files).
# Build from the repository root:
#   docker build -f server/Dockerfile -t totk-coop-server .
FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends clang libc6-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY server/totk_coop_server.c server/coop_broker.c server/coop_broker.h server/
COPY runtime/third_party/monocypher/ runtime/third_party/monocypher/
COPY runtime/coop_crypto.* runtime/coop_discovery.* runtime/coop_roomcode.h runtime/sha256.* runtime/
COPY runtime/coop_relay.c runtime/coop_relay.h runtime/coop_world.c runtime/coop_world.h \
     runtime/coop_areas.c runtime/coop_areas.h runtime/coop_fast.h runtime/coop_net.h \
     runtime/coop_outq.h runtime/coop_lists.h runtime/coop_reset.h runtime/
RUN clang -O2 -std=gnu2x -Wall -Wextra -Iruntime \
    server/coop_broker.c runtime/coop_crypto.c runtime/coop_discovery.c runtime/sha256.c runtime/third_party/monocypher/monocypher.c \
    server/totk_coop_server.c runtime/coop_relay.c runtime/coop_world.c runtime/coop_areas.c \
    -o /totk-coop-server -lpthread

FROM debian:bookworm-slim
RUN useradd -r -u 10001 -s /usr/sbin/nologin totkcoop && mkdir -p /data && chown totkcoop:totkcoop /data
COPY --from=build /totk-coop-server /usr/local/bin/totk-coop-server
USER 10001:10001
VOLUME ["/data"]
EXPOSE 5578/tcp 5578/udp 5579/tcp 5580/tcp 5580/udp
ENV STATE_DIRECTORY=/data \
    TOTK_COOP_SERVER_PORT=5578 \
    TOTK_COOP_PLAYER_LIMIT=4
ENTRYPOINT ["/usr/local/bin/totk-coop-server", "--control-port", "0"]
