# Scoreboard experiments and M335 server baseline

## Incremental recovery

**2026-12-16 · [Recovery experiment](../tests/score_recovery.cpp), `af1ff278`.**
With 1,023 public rows, an observer that missed a team move and needed the
following shared award recovered with **64 application bytes** for the
request and reply combined. A full repair took **9,223 bytes**. Both took
about 62 ms on this link. The main benefit was bandwidth.

**Recommendation.** Keep a short history for public shared operations.
Send a complete baseline when a client joins, reports bad state, falls behind
the retained window, or would receive more bytes by replaying changes. For
replicated totals, measure the distribution of changed rows before paying
for a history. The cutoff depends on the workload.

### What the experiment does

The [selective scoreboard](#selective-awards) uses participant identities
and an ordered stream of team moves and awards. Each of 40 rounds moves a
participant to the other team, then gives red ten points on that same tick.
The observer starts from an earlier confirmed table. The gap counts all
changes it still needs, including the last award that exposed the gap.
For example, a gap of two means one move was withheld and the observer
could not safely apply the award that followed. The reply includes both.

The control requests a baseline with one byte. The alternative sends nine
bytes containing the request type, last applied award sequence and roster
version. Both counters matter because moves and awards advance independently.
The server has one circular history of 32 messages per public stream. It
finds the exact starting position, checks that history reaches the current
state and compares encoded reply sizes. A history reply contains a 15-byte
header and a two-byte length before each original message. A baseline costs
15 bytes plus nine per row. The server chooses the smaller reply and uses
the baseline on ties. Falling back after a history request costs eight extra
request bytes.

The observer applies a batch to a temporary table and commits only after
checking its final tick and both counters. Tests exercise gaps 1–34,
duplicate and stale replies, truncated data, a wrong target sequence, a
roster move arriving during recovery, and an unknown starting position.
An overlapping reply leaves the confirmed table unchanged. The test then
requests the remaining changes from the newer position. The counters
assume a single session and cannot detect corrupt totals at a matching
position. Such a client needs a separate integrity check and a forced baseline.

### Network measurements

One real ENet observer, 1,023 scoreboard rows, reliable ordered delivery
through the UDP simulator with 25 ms latency each way, up to 5 ms jitter
and seed 42. Median of ten sequential runs. Each pair is full repair →
bounded history. Bytes include both directions. UDP payload counts include
ENet framing and acknowledgements sent during the measurement window.
Time runs from gap detection to the verified table. Connection setup, the
triggering award and subsequent teardown are outside that window.

| Mode | Gap | Reply chosen | Application B | UDP payload B | Recovery ms |
|---|---:|---|---:|---:|---:|
| Shared | 2 | History | 9,223 → 64 | 9,501 → 104 | 62.30 → 62.21 |
| Shared | 6 | History | 9,223 → 144 | 9,501 → 184 | 63.08 → 62.58 |
| Shared | 34 | Expired, baseline | 9,223 → 9,231 | 9,501 → 9,509 | 63.24 → 62.60 |
| Totals | 2 | History | 9,223 → 4,157 | 9,501 → 4,327 | 61.45 → 61.25 |
| Totals | 6 | Smaller baseline | 9,223 → 9,231 | 9,501 → 9,509 | 61.18 → 61.93 |
| Totals | 34 | Expired, baseline | 9,223 → 9,231 | 9,501 → 9,509 | 61.29 → 61.27 |

The network test intentionally skips application messages before the
trigger. It does not use random packet loss or a bandwidth cap. This
isolates a missing dependency from transport retransmissions. It cannot
predict recovery time under congestion or simultaneous repair requests.

### CPU and retained memory

The size benchmark runs separately from the sockets. Windows x64, i9-14900HX,
Clang Release, 20 warmups and 200 measured repairs per case. The table gives
medians of ten run means in microseconds at 1,023 rows. Respond includes
building a reply from scratch. Apply includes validating it and installing
the result. The baseline is serialized on demand. Caching a serialized
baseline could reduce server work for simultaneous repairs.

| Mode | Gap | Full respond → chosen | Full apply → chosen |
|---|---:|---:|---:|
| Shared | 2 | 13.46 → 0.09 | 4.86 → 0.64 |
| Shared | 6 | 13.33 → 0.12 | 4.74 → 1.64 |
| Shared | 32 | 13.52 → 0.43 | 5.09 → 8.15 |
| Totals | 2 | 13.33 → 0.16 | 4.66 → 1.48 |
| Totals | 4 | 13.44 → 0.21 | 4.73 → 2.64 |
| Totals | 6 | 13.47 → 13.51 | 4.70 → 4.67 |

The byte-based decision can cost the client more CPU. At the 32-message
limit the shared reply used 655 bytes but required 16 team-wide additions.
The totals history was already larger than a baseline at six messages
(12,406 versus 9,222 reply bytes).

| Public rows | Baseline B | Shared history B | Totals history B |
|---:|---:|---:|---:|
| 16 | 159 | 1,640 | 2,616 |
| 255 | 2,310 | 1,640 | 17,912 |
| 1,023 | 9,222 | 1,640 | 67,064 |

History storage is the ring object plus the capacities of retained packet
buffers on this build. It excludes allocator overhead, the authoritative
board, transient work and test fixtures. The 32 shared messages contain
576 payload bytes at every size. The totals history holds 66,000 payload
bytes at 1,023 rows. A full-only implementation needs no history.

After [building the test executable](#reproduce), run
`cb_scoreboard --recovery` for the loopback CSV and
`cb_scoreboard --recovery-bench` for the size, CPU and memory CSV.
CTest registers them as `score_recovery` and `score_recovery_sizes`.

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
repair response costs 9,222 bytes per affected observer. The
[recovery comparison](#incremental-recovery) measures partial catch-up
against that full baseline under repeated changes.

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
