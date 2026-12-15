# Scoreboard experiment and M335 server baseline

Measured 2026-12-15 on Windows x64, Core i9-14900HX, Clang 22.1.5,
`clang-release` (RelWithDebInfo). The production reference is `ae60d45e`.
[The prototype](../tests/scoreboard.cpp) links the same server and client libraries in a
separate headless executable. No new packet type, production mod, HUD or asset is required.
See the [design decisions](presentation-client-plan.md) for the longer-term goal.

**Finding.** For fixed awards to all current players, a shared counter preserves the movement
update budget. With the byte limit lifted at 255 players, six awards added about 26 KB to
estimated traffic across the server, versus 2.38 MB for individual results. The pickup mod
dominated the original default game measurements. See the [recorded-input comparison](scaling.md#network-update-selection)
for the server timings after the pickup, character and network state changes.

## Existing game

These measurements predate the pickup fix. Use the paired runs in [scaling](scaling.md#pickup-before-and-after)
to measure the effect of the change.

Default mods, built-in sandbox, mannequin, 60 Hz hybrid, 100 ms simulated round trip, seed 42.
The server ran 15 seconds of game time as fast as possible and counted the last 10.
All three runs reported zero fake client restarts. The 60 Hz budget is 16.67 ms per tick.

| Players | Radius | Mean server tick including sending | Pickup per tick | Per player | Total outbound |
|---:|---:|---:|---:|---:|---:|
| 16 | 15 m | 0.92 ms | 0.11 ms | 105 kbit/s | 1.7 Mbit/s |
| 255 | 15 m | 74.49 ms | 50.35 ms | 491 kbit/s | 125.3 Mbit/s |
| 1,023 | 25 m | 585.06 ms | 511.60 ms | 1,474 kbit/s | 1,507.6 Mbit/s |

These are single-run observations. Other builds and tests overlapped parts of the long
1,023-player run. That run took 603.4 seconds of wall time. Rates estimate the bytes per
**game second** if the server could keep up. The fake clients acknowledge data and the
server estimates packet headers. This does not measure NIC throughput or client frame rate.
See [historical results](scaling.md) for the earlier workloads.

The default game exceeded its 1,024-command frame capacity during mass joins. At 1,023 players
it also deferred 308 commands at tick 689. Keep that separate from the scoreboard workload.
The [pickup loop](../server_mods/pickup/pickup.cpp) asks for nearby prompts per eligible
player. In this build each call to `PromptsNear` walked every entity.

## Isolated comparison

The only mod here is the experiment. Each run has the same two integer fields, the same
seed and moving fake players within 15 m. Warm up for 120 ticks, then measure 180 ticks.
Give everyone ten points every 30 ticks, starting on the first measured tick.

| Mode | Server writes | Client reads |
|---|---|---|
| Idle | No awards | Control for all unrelated traffic |
| Results | One shared entity field per player per award | The latest individual total |
| Shared | One global sequence number per award, plus a personal offset on join when needed | `base + 10 × sequence`, with the base adjusted for awards before joining |

The sequence is cumulative. Receiving the same value twice has no extra effect. A newer value
can cover intermediate awards. The existing protocol orders frames and provides snapshots.
The server and clients use the same score calculation. One global write still travels to every
client and can appear in both frames and states. The measured totals include that cost.

| Players and budget | Idle bytes | Results bytes | Shared bytes | Other characters per sampled state, idle / results / shared |
|---|---:|---:|---:|---:|
| 16 default | 600,339 | 602,794 | 601,992 | 15.00 / 14.30 / 15.00 |
| 255 default | 30,047,778 | 21,261,571 | 30,078,643 | 91.81 / 51.29 / 91.87 |
| 255 open | 60,911,760 | 63,288,584 | 60,937,429 | 233.23 / 233.23 / 233.23 |
| 1,023 default | 94,466,826 | 110,475,151 | 94,608,066 | 40.36 / 42.09 / 40.39 |

All byte counts are aggregate estimated wire bytes over the measured three seconds.
At 255 players the default scheduler delivered fewer other-character updates in results mode.
Reading the lower byte count as an efficiency win would miss that change. The open run removes
the 256 kbit/s per-client byte budget and raises the entity budget to 1,023. Other scheduling
rules still apply. At equal sampled coverage the differences from idle were **2,376,824 B**
and **25,669 B**. These differences include compression and packetization. They are workload
deltas. They give no measure of how quickly the network delivers a packet.

The [measurement rows](scoreboard.csv) include server update timings in milliseconds. They
cover the entire call to `GameServer::Update`, including fake input and sampling, so compare
them within the experiment only. The single-run timings are sensitive to machine load.
The sampled character count measures update volume. It cannot establish how quickly every
observer saw each individual score.

## What the checks establish

* In each mode two real loopback clients finish on 20 and 10. The first client uses a UDP
  proxy with 25 ms one-way latency and up to 5 ms jitter. After its join the proxy adds 5%
  loss and 10% duplication. The second client joins directly after award one. The first
  drops its connection before award two, reconnects and retains its identity.
* The test reads the recorded game back and checks totals on every applicable tick.
  A separate simulation replaces a player in the same slot on the award tick. Scores go
  from 3 and 8 to 13 and 18, then 23 and 10. A late observer loads a portable snapshot.
* Injecting a wrong score changes the observed total while the physics hash still matches.
  The test explicitly reloads a good snapshot. Production has no new divergence detector.
* The crowd benchmark checks all final server totals and write counts. At 1,023 players that
  is 6,138 individual writes versus six global writes. Fake clients do not render or verify totals.

**Limits.** This covers a fixed award for all current participants with one body per session.
The offset belongs to that body. Possession, selective awards, changing eligibility, general
operations with roster versions and automatic repair remain open. The next experiment should
measure per-observer score age and try an award whose recipients cannot be represented by a
single session-wide counter.

## Reproduce

From the repository root after configuring the [Clang preset](../README.md#building), use
PowerShell on Windows. Run the two workloads separately to avoid contention.

```powershell
cmake --build --preset clang-release --target cb_server cb_scoreboard cb_tests cb_net_tests
$bin = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release/bin"
ctest --test-dir (Split-Path $bin) --output-on-failure -R '^(scoreboard|entity_sheets|net_physics_alone|net_hybrid_own_throw)$'

foreach ($n in 16, 255, 1023) {
    $radius = if ($n -eq 1023) { 25 } else { 15 }
    & "$bin/cb_server.exe" --character mannequin --fake-players $n --fake-radius $radius --fake-seed 42 --fake-rtt 100 --fake-fight --bench 15
}

& "$bin/cb_scoreboard.exe" --bench 255 --uncapped
foreach ($n in 16, 255, 1023) {
    & "$bin/cb_scoreboard.exe" --bench $n
}
```
