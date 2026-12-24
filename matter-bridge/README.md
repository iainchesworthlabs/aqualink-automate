# aqualink-matter-bridge

A Matter bridge for [aqualink-automate](../README.md). It is a small Node.js/TypeScript
process that operates together with the C++ app. It reads the pool equipment through the HTTP
and WebSocket API, and shows it as a Matter **Aggregator (bridge)**. You scan a QR code to add
the pool to **Apple Home, Google Home, Alexa, or SmartThings**.

The bridge is **not** part of the C++ build. It uses only HTTP and WebSocket to communicate
with the app.

## How it fits together

```
 Matter controllers (Apple Home / Alexa / ...)
        │  Matter over IPv6 mDNS (UDP 5540/5353)
        ▼
 ┌──────────────────────┐    HTTP/WS     ┌─────────────────────────┐
 │  matter-bridge (node) │ ─────────────▶ │  aqualink-automate (C++) │
 │  @matter/main         │  /api/equipment │  RS-485 ⇄ pool hardware  │
 │  Aggregator + endpoints│  /ws/equipment  │                         │
 └──────────────────────┘                 └─────────────────────────┘
```

- `src/aqualink-client.ts` communicates with the app. It reads `GET /api/equipment` and
  `/api/equipment/devices` at the start, and then gets changes from `/ws/equipment`. It sends
  commands with `POST /api/equipment/buttons/{uuid}`, `/setpoints`, and `/chlorinator`. After a
  disconnect, it connects again, with more time between each attempt.
- `src/device-map.ts` converts the equipment JSON to Matter device types.
- `src/bridge.ts` contains the matter.js `ServerNode` and `Aggregator`, with one endpoint for
  each device. It converts Matter commands to API commands, and stores the pairing data.
- `src/status-server.ts` supplies the **QR code and the manual code** at `GET /matter/status`.
  The route `/api/diagnostics/matter` of the app gets them from there for the web UI.
- `src/index.ts` starts all the parts.

## Device mapping

| Aqualink device            | Matter device type        | Notes                                    |
| -------------------------- | ------------------------- | ---------------------------------------- |
| Pump                       | On/Off Plug-in Unit       | On and off only. No speed control yet.   |
| Aux / Cleaner / Spillover / Sprinkler | On/Off Plug-in Unit | On and off.                         |
| Light                      | On/Off Plug-in Unit (v1)  | No brightness or colour yet.             |
| Heater                     | Thermostat (heat)         | One setpoint for each body (pool, spa).  |
| Chlorinator (SWG)          | On/Off + Level Control    | The level is the output (%). Boost is 101. |
| Pool / Spa / Air temp      | Temperature Sensor        | Read-only.                               |

## Configuration (environment)

| Variable                     | Default                  | Function                                 |
| ---------------------------- | ------------------------ | ---------------------------------------- |
| `AQUALINK_API_URL`           | `http://127.0.0.1:80`    | URL of the app                           |
| `AQUALINK_API_TOKEN`         | _(unset)_                | Bearer token, if you use `--api-auth-token` |
| `MATTER_PASSCODE`            | _auto-generated_         | Pairing passcode (see below)             |
| `MATTER_DISCRIMINATOR`       | _auto-generated_         | Pairing discriminator (see below)        |
| `MATTER_UNIQUE_ID`           | _auto-generated_         | Id of the Matter node (see below)        |
| `MATTER_PORT`                | `5540`                   | Matter UDP port                          |
| `MATTER_STORAGE_PATH`        | `/data/matter`           | Folder for the pairing data (use a volume) |
| `MATTER_BRIDGE_STATUS_PORT`  | `8099`                   | HTTP port for the status and the QR code |
| `MATTER_ENABLED`             | `true`                   | The Docker entrypoint reads this. To disable the bridge, set `false`. |

### Commissioning credentials (passcode / discriminator / unique id)

At the first start, the bridge makes a random **passcode**, **discriminator**, and **unique
id** with the `crypto` module of Node.js. It stores them in `bridge-credentials.json` in
`MATTER_STORAGE_PATH`, and uses them again after each restart. The pairing thus stays valid.

**Security:** A device on your network that has the passcode can pair with the bridge and
control the pool. For this reason, there is no default passcode. Protect the
`MATTER_STORAGE_PATH` volume, because it contains the passcode.

- The passcode is a random number in the range that Matter permits (`1..99999998`). It is
  never one of the values that Matter does not permit, or the example `20202021`.
- The discriminator is a random 12-bit value (`0..4095`), and the unique id is a random UUID.
- To use your own values, set the `MATTER_*` variables. For example, do this to move an
  existing pairing. The bridge also stores these values. If the passcode is `20202021`, the
  bridge **does not start**.

## Networking requirement (important)

To pair, Matter needs **IPv6 mDNS** (UDP 5540 and 5353). The bridge network of Docker does not
permit this. Thus the container **must use `network_mode: host`** (see `docker-compose.yml` in
the repository). `MATTER_STORAGE_PATH` must be a persistent volume, so that the pairing stays
after a restart.

## Develop / test

```bash
npm ci
npm run build       # tsc -> dist/
npm test            # node:test over the pure logic (device-map + client)
npm run typecheck   # tsc --noEmit
npm start           # run dist/index.js
```

The tests for `device-map` and `aqualink-client` do not use matter.js. They are thus fast, and
CI does not need a Matter controller.
