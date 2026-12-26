# Multi-stage headless build for Liberty City VR Dedicated Server & LC-XXXX WAN Broker.
# Zero GTA III game files, zero Vulkan/OpenXR/SDL3/GPU dependencies required.

FROM debian:bookworm-slim AS builder

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    ninja-build \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY version.properties ./version.properties
COPY overlay/cmake ./overlay/cmake
COPY overlay/server ./overlay/server
COPY overlay/src/net ./overlay/src/net
COPY overlay/src/vr/QuestTrafficVisibility.h ./overlay/src/vr/QuestTrafficVisibility.h
COPY overlay/vendor/enet-1.3.18 ./overlay/vendor/enet-1.3.18
COPY overlay/vendor/monocypher-4.0.2 ./overlay/vendor/monocypher-4.0.2

RUN cmake -S overlay/server -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build --target libertyvr-server -j \
    && /build/libertyvr-server --self-test

FROM debian:bookworm-slim AS runtime

RUN useradd --system --uid 10001 --home-dir /var/lib/libertyvr --create-home libertyvr

COPY --from=builder /build/libertyvr-server /usr/local/bin/libertyvr-server

USER libertyvr
WORKDIR /var/lib/libertyvr

# Default UDP game port (23314), LAN discovery (23315), and optional LC-XXXX STUN/Relay broker (23316)
EXPOSE 23314/udp 23315/udp 23316/udp

ENTRYPOINT ["/usr/local/bin/libertyvr-server"]
CMD ["--port", "23314", "--broker-port", "23316", "--mode", "coop", "--arena", "liberty-city", "--max-players", "16", "--status-interval", "60"]
