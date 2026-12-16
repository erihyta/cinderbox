# Scoreboard experiments and M335 server baseline

## Selective awards

**2026-12-16 · [Headless prototype](../tests/selective_scores.cpp), `89b157ff`.**
When 512 of 1,023 players earned points, one public observer needed **18 bytes**
for the team operation or **4,111 bytes** for the changed totals. When one
player earned points, the difference shrank to five bytes. The team operation
depends on a public roster that both sides agree on. For individual changes,
replicating the result can also save work on the observer.

This is an experimental binary format inside `cb_scoreboard`. It uses the
engine's byte readers, ENet transport and network simulator. It runs separately
from game state updates, character relevance and movement budgets. The original
[counter experiment](#awards-to-everyone) still exercises the hybrid game paths.
There is no change to the shipped protocol or client.

### Team switch during delivery

Each row has a stable participant ID, team and unsigned integer total. The
server runs the same checked addition in both modes. Results carry the
changed IDs and their absolute totals. Shared awards carry a team and amount.
Both include a confirmed tick, award sequence and roster version.

| Tick | Confirmed change | Roster | ID 7 | ID 42 | ID 81 |
|---:|---|---:|---:|---:|---:|
| 99 | 7 and 42 on red, 81 on blue | 1 | 3 | 8 | 5 |
| 100 | Red earns 10 | 1 | 13 | 18 | 5 |
| 101 | 42 moves to blue before observers process award 1 | 2 | 13 | 18 | 5 |
| 101 | Blue earns 10 | 2 | 13 | 28 | 15 |
| 102 | After late join and duplicate awards, red earns 10 | 2 | 23 | 28 | 15 |

These ticks identify scripted boundaries. The sender queues the first two
awards and intervening change before polling observers. It deliberately
withholds the move from one observer above the reliable ordered transport.
That observer keeps its confirmed totals, detects the gap on award 2, and
requests a fresh roster and scores through sequence 2. Both modes require
the correct roster so the displayed team and scores agree. A fourth observer
joins after recovery. All four ignore delayed copies of awards 1 and 2 and
apply award 3 exactly once.

The test checks hand-written expected states and replays each received
message stream in memory. Separate checks reorder a team change and an
award, skip a sequence, inject a bad total, reload a baseline, and verify
that malformed updates, old baselines and overflowing additions cannot
partially change the table. The selective test uses a fixed set of scoring
identities. Its late observer does not add a participant.

### Observer measurements

Windows x64, i9-14900HX, Clang Release. Medians of ten sequential runs per
mode in ms, from issuing award 2 until the observer first holds the right
table. The relay adds 25 ms each way and up to 5 ms jitter with seed 42.

| Observer | Results | Shared |
|---|---:|---:|
| Direct loopback | 0.06 | 0.05 |
| Delayed loopback | 29.66 | 29.33 |
| Delayed, missed move | 88.92 | 90.46 |
| Late join, including time before connecting | 94.07 | 96.20 |

The missed move cost **43 application bytes** for a one-byte request and
a 42-byte baseline. Median time **from detecting the gap** to receiving
the baseline was 60.62 ms for results and 61.51 ms for shared. Normal
delivery resumed on award 3. Timings include polling and scheduling.

Across the full four-observer scenario, the server sent 772 application
bytes for results and 570 for shared. The server transport counted **1,328
versus 1,126 UDP payload bytes**, including ENet overhead, connections,
baselines, the two deliberately repeated awards and the repair response.
These counts exclude IP and UDP headers, client traffic and teardown.
They were identical across all ten runs of each mode.

### Cost by group size

Each run warms up for 100 awards and measures 1,000 more. The table gives
application bytes per observer for a single award with membership already
known. Time columns are medians of ten run means in microseconds. Each pair
is results → shared. Issue includes computing and serializing once. Apply
includes decoding and updating one observer. Validation runs outside timing.

| Players | Awarded | Baseline B | Award B | Issue µs | Apply µs |
|---:|---:|---:|---:|---:|---:|
| 16 | 1 | 159 | 23 → 18 | 0.069 → 0.057 | 0.048 → 0.021 |
| 16 | 8 | 159 | 79 → 18 | 0.133 → 0.055 | 0.064 → 0.021 |
| 255 | 1 | 2,310 | 23 → 18 | 0.265 → 0.154 | 0.044 → 0.121 |
| 255 | 128 | 2,310 | 1,039 → 18 | 1.349 → 0.168 | 0.411 → 0.133 |
| 1,023 | 1 | 9,222 | 23 → 18 | 0.860 → 0.426 | 0.043 → 0.384 |
| 1,023 | 512 | 9,222 | 4,111 → 18 | 5.113 → 0.480 | 1.315 → 0.448 |

The single recipient is the first sorted row, a favorable case for the
results decoder. Shared evaluation scans the roster. The larger group uses
alternating rows. These small timings are sensitive to hardware and load.
All observers see the public table regardless of who earns points.

At 1,023 observers and 512 recipients, multiplying the encoded length by
the observer count gives 4,205,553 versus 18,414 application bytes. This
projection excludes transport, compression, repairs and roster churn. A
team change costs 18 bytes per observer in either mode. A full 1,023-row
repair response costs 9,222 bytes per affected observer. The next comparison
should measure partial catch-up against a full baseline under repeated
changes before selecting a recovery strategy for the game.

After building `cb_scoreboard` as [below](#reproduce), run
`cb_scoreboard --selective` for the observer CSV and
`cb_scoreboard --selective-bench` for the size and CPU comparison. CTest
registers these as `selective_scores` and `selective_score_sizes`.

## Awards to everyone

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
The offset belongs to that body. Possession, changing eligibility and general
operations with automatic repair remain open on the hybrid game path. The
[selective experiment](#selective-awards) tests membership changes and repair
in a separate stream.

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
