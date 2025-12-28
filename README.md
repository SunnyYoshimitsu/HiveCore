# ESP32 Cluster Mesh (QuickESPNow-based)

This project builds a small application-layer mesh network on top of ESP-NOW using the QuickESPNow library.
It targets ESP32 (ESP32-S3 tested) devices and provides a CLI for discovery, diagnostics, and lightweight routing features.

## Goals
- Provide a simple multi-hop mesh over ESP-NOW without modifying lower-level radio code
- Keep airtime efficient (unicast forwarding to neighbors, adaptive TTL)
- Provide CLI tools for discovery, diagnostics, and self-healing
- Allow easy extension and experimentation with mesh behaviors

## What we implemented
- Application-layer `MeshPacket` protocol with fields: `type`, `targetMac`, `sourceMac`, `msgId`, `ttl`, `hop_count`, `payload`.
- Deduplication table (last N msgIds) to prevent flooding loops.
- Neighbor table with RSSI and last seen timestamps for unicast forwarding.
- Known nodes table populated by a `scan`/`scan_reply` exchange (hop distance tracking).
- Unicast forwarding to direct neighbors and broadcast otherwise.
- Adaptive TTL for ping/trace using discovered distances.
- CLI with commands: `nodes`, `scan`, `ping`, `trace`, `sniff`, `stats`, `map`, `sysstats`, `sysstats <mac>`, `sysstats-a`, `mymac`, `help`.
- Software watchdog: reboots if no scan activity for a configurable interval (self-healing).
- Aggregated stats (`sysstats-a`) that collects responses from all reachable nodes and prints summed totals.
- ASCII topology `map` visualizer (hop-level tree).

## Architecture overview

- Entry: `src/main.cpp` implements mesh logic and CLI.
- Radio layer: QuickESPNow library used for ESP-NOW peer-management and send/recv.
- Core data structures:
  - `Neighbor` table (array)
  - `KnownNode` table (scan-derived distances)
  - Deduplication circular table
  - Fixed-size array for collected system stats in `sysstats-a`

ASCII diagram — packet flow (simplified)

GATEWAY (you)
   |
   +-- broadcast scan ---> neighbors
   |                      |
   |                      +-- unicast scan_reply ---> gateway
   |
   +-- ping ---> neighbor (unicast)
                 |
                 +-- pong ---> gateway (unicast)

Packet lifecycle
1. Node creates `MeshPacket` (fills source/target, msgId, ttl, payload).
2. Packet sent via QuickEspNow `send()` to either a single neighbor or broadcast address.
3. Receiving nodes run `dataReceived()`:
   - Update neighbor table
   - Deduplicate via `alreadyProcessed(msgId)`
   - If `targetMac == myMac` process locally (ping/pong, scan_reply, stats_response)
   - Else forward (decrement TTL and either unicast to direct neighbor or broadcast)

## CLI Usage
Open serial monitor at `115200` baud. Type commands and press Enter.

Primary commands
- `help` — show available commands
- `nodes` — show neighbor table with RSSI and last seen
- `scan` — broadcast a network scan; nodes reply with `scan_reply` and populate the known nodes table
- `map` — show ASCII hop-level topology (root is the running node)
- `ping <MAC>` — send a ping to a node (e.g. `ping 24:58:7c:e2:cf:6c`)
- `trace <MAC>` — trace a route to a node (collect hop info)
- `sniff` — toggle packet sniffing (verbose packet logs)
- `stats` — local mesh stats (packets rx/tx/forwarded/dropped)
- `sysstats` — request system stats from all nodes (broadcast); local stats printed immediately
- `sysstats <MAC>` — request system stats from a specific node (unicast)
- `sysstats-a` — aggregated system stats: collects responses for ~3s and prints summed totals (Nodes, Free Heap total, Uptime total, etc.)
- `mymac` — print this node's MAC address

Examples
```
> scan
Sending scan packet to broadcast
> map
[GATEWAY] 24:58:7C:E2:CF:6C
  |
  +-- [HOP 1]
      |-- EC:DA:3B:54:B0:BC
      |-- 24:EC:4A:01:4E:54

> ping EC:DA:3B:54:B0:BC
Ping sent to EC:DA:3B:54:B0:BC
Pong received from EC:DA:3B:54:B0:BC RTT: 6 ms

> sysstats-a
Sending stats request to FF:FF:FF:FF:FF:FF
Received packet type 7 from EC:DA:3B:54:B0:BC
Processing stats request, sending response
Sending stats response to 24:58:7C:E2:CF:6C
Nodes: 3
Total Free Heap: 820000 bytes
Total Min Free Heap: 815000 bytes
Total Flash Size: 50331648 bytes
Total Free Sketch Space: 10000000 bytes
Total CPU Freq: 720 MHz
Total Uptime: 900000 ms
Total Packets RX: 50
Total Packets Forwarded: 2
Total Packets Dropped: 1
```

Notes for `sysstats-a`:
- The command sends a stats request broadcast and collects `stats_response` packets for ~3 seconds.
- Local stats are included in the aggregation automatically.
- Verbose per-node parsing/debug only prints if `sniff` mode is enabled; aggregated runs are concise by default.

## Build / Upload (PlatformIO)
Prerequisites: PlatformIO installed (VS Code extension or CLI), ESP32 toolchain.

From project root:
```
# Build for ESP32-S3 example
pio run -e esp32s3_basic_espnow

# Upload to device (replace COM port)
pio run -e esp32s3_basic_espnow -t upload --upload-port COM27

# Monitor serial
pio device monitor --port COM27 --baud 115200
```

## Files of interest
- `src/main.cpp` — full mesh logic, CLI, packet handling
- `platformio.ini` — build environments and example mappings
- `src/QuickEspNow_esp32.cpp` — QuickEspNow platform glue (if present in repo)

## Troubleshooting
- If `scan` finds no nodes, ensure other devices are powered and running the same channel.
- If `sysstats-a` shows fewer nodes than expected: ensure `sniff` is off for concise output; re-run `scan` to refresh known node distances; ensure nodes are within radio range and not blocked by WiFi mode changes.
- COM port errors during upload: make sure no other serial monitor is connected and correct port is chosen.

## Diagrams

Network topology (example):

  [Gateway]
     /   \
  [A]    [B]
   |      |
  [C]    [D]

Packet forwarding example (A wants to reach D):
A -> Gateway -> B -> D  (example via unicast to Gateway then neighbor)

## Next steps and TODOs
- Improve adaptive routing (store best next-hop instead of always forwarding to gateway)
- Add a periodic heartbeat and UI visualization (websocket or BLE)
- Persist known nodes across reboots
- Add unit tests for deduplication and neighbor table (Unity framework included in repo)

## Edge compute, job distribution and remote control

This mesh is designed to be extended into a lightweight edge-compute and remote-control platform. The codebase provides the messaging, discovery, addressing and reliable delivery primitives you'll need to:

- Assign a remote job to a single node or a group of nodes. Jobs can be expressed as:
  - Small compiled units (pre-compiled object/binary slices built for the target) sent as a payload and executed by a simple application loader on the node.
  - High-level task descriptions (JSON) that the firmware interprets to run local functions (sensor read, actuate GPIO, run filter, etc.).
  - Bytecode or scripting payloads (Lua, TinyVM) when a small interpreter is included on the node.

- Control local hardware: the CLI and `MeshPacket` payload can carry commands to toggle GPIO, read ADC, control PWM, etc. The firmware can map a `type` or command code to hardware drivers and perform safe operations.

- Job allocation patterns:
  - Master assigns tasks by sending a `type=0` data packet targeted to a node or broadcast to a worker group. The worker acknowledges and optionally reports results back via `data` or `stats_response` messages.
  - Master can reserve a node by marking it in a simple `reservation` table (application-level), then send compute inputs and request a result message.
  - For larger compute, split work across multiple nodes and collect partial results using `sysstats-a`-style collection or custom aggregation messages.

Security & safety notes:
- Running arbitrary code on remote hardware has security risks. Only accept signed or pre-approved binaries or run constrained bytecode interpreters.
- Ensure payload size limits are respected (ESP-NOW max payload) and use chunking with sequence numbers for larger binaries.

## Multiple masters and roles

The mesh is peer-to-peer and can support multiple masters (controllers) operating concurrently:

- Role definitions:
  - Worker: executes tasks and replies with results
  - Master: issues tasks, collects results, may coordinate other masters
  - Gateway: a master with a persistent connection to an external network (optional)

- Conflict resolution: when multiple masters attempt to allocate the same node, implement an application-level lock/lease protocol: a master sends a `reserve` request, worker replies `reserved` with lease timeout; other masters respect the lease until it expires.

- Discovery & coordination: masters can discover each other via `scan` replies and agree on leader election or task partitioning using lightweight consensus (e.g., randomized back-off or simple token passing).

## General communication and extensibility

- The `MeshPacket` payload is intentionally generic. Use `type` codes and small JSON or TLV framing inside `payload` to represent commands, results, telemetry, or software update chunks.
- Extend the CLI and examples to provide higher-level commands for job submission, node reservation, and result retrieval.

## Possible usage scenarios

- Sensor aggregation: deploy multiple sensor nodes; masters request periodic readings and compute aggregate statistics at the gateway.
- Distributed inference: partition a small ML model across nodes or run parallel inference on batches of data (use `sysstats-a` to discover compute resources).
- Actuation orchestration: a master coordinates actuators across nodes for synchronized actions (lighting, valves, motors).
- Over-the-air task push: push pre-built firmware modules or task binaries to authorized nodes for scheduled execution.


---
For quick help about commands, run `help` on the device's serial CLI.

If you'd like, I can also update this README with screenshots, an SVG topology diagram file, or a short tutorial video steps.
