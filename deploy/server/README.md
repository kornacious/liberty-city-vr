# Liberty City VR — Headless Dedicated Server & WAN Room Broker

`libertyvr-server` is a **100% data-free** authoritative multiplayer coordinator and optional `LC-XXXX` STUN/NAT-punch/encrypted-relay room broker. It requires **zero GTA III game files** and **zero GPU/Vulkan/OpenXR/SDL libraries**.

## Quick Standalone Linux Build

```bash
cmake -S overlay/server -B out/headless-server -DCMAKE_BUILD_TYPE=Release
cmake --build out/headless-server -j
./out/headless-server/libertyvr-server --self-test
```

## Docker

```bash
docker build -f deploy/server/Dockerfile -t libertyvr-server .

# Co-op Sandbox server + co-hosted LC-XXXX WAN broker on UDP 23314 / 23316:
docker run -d --name lcvr-server --restart unless-stopped \
  -p 23314:23314/udp -p 23316:23316/udp \
  libertyvr-server \
  --port 23314 --broker-port 23316 --mode coop --arena liberty-city \
  --max-players 16 --password "MYSECRET" --idle-timeout 900 --rate-limit 240

# Standalone LC-XXXX WAN STUN + NAT hole-punch + zero-trust encrypted relay broker only:
docker run -d --name lcvr-broker --restart unless-stopped \
  -p 23316:23316/udp \
  libertyvr-server --broker-only --port 23316
```

## systemd (Linux VPS)

```bash
sudo install -m 0755 out/headless-server/libertyvr-server /usr/local/bin/libertyvr-server
sudo install -m 0644 deploy/server/libertyvr-server.service /etc/systemd/system/libertyvr-server.service
sudo systemctl daemon-reload
sudo systemctl enable --now libertyvr-server
sudo journalctl -u libertyvr-server -f
```

## Firewall & Ports
- `UDP 23314`: Encrypted ENet game session (`--port`)
- `UDP 23315`: Optional LAN broadcast discovery (disabled automatically with `--invite-only`)
- `UDP 23316`: Optional `LC-XXXX` STUN, NAT hole-punch hints & zero-trust AEAD relay broker (`--broker-port` / `--broker-only`)

## Production Ops Flags
- `--password <pw>`: Require AEAD-encrypted lobby password in `ClientAuth`
- `--invite-only`: Hide from LAN discovery beacons (join by room code or direct IP only)
- `--idle-timeout <sec>`: Automatically disconnect inactive peers after `N` seconds (`0` = off)
- `--rate-limit <pps>`: Per-peer packet flood cap (`240` default; drops abusive peers at 2x cap or 20 malformed packets)
- `--ban-ip <ipv4>`: Pre-ban IPv4 address (repeatable)
- `--log-file <path>`: Append structured JSONL events (`START`, `JOIN`, `REJECT`, `LEAVE`, `KICK`, `BAN`, `RATE_LIMIT`, `IDLE_KICK`, `HOT_RELOAD`, `STOP`)
- `--config <ini>`: Load `libertyvr_server.ini` before applying CLI overrides
