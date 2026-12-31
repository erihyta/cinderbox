# Atomic Deathmatch scoreboard

With `--mod-option deathmatch.score_atomic=1`, the client draws a point, its
kill and the victim's death together. This is a fourth, opt-in configuration.
The server chooses which counters travel together. The universal client
already commits a whole integer update at a confirmed frame boundary.

## Complete scoreboard latency

December 30, 2026. Windows, Clang Release, Godot 4.8 stable, Vulkan Forward+,
RTX 4070 Laptop GPU, Core i9-14900HX. [Per-run measurements](atomic-scoreboard.csv).
The four modes ran separately on the same machine. Each cell is **median / p95**
in milliseconds from the authoritative award to the first drawn list matching
all 16 players' scores, kills and deaths. Lower is better.

| Link | Legacy | Results | Shared | Atomic |
|---|---:|---:|---:|---:|
| Clean | 124.7 / 146.1 | 98.5 / 128.9 | 86.0 / 110.2 | **36.3 / 65.3** |
| Delay | 232.0 / 252.9 | 193.2 / 231.9 | 204.5 / 257.8 | **151.8 / 172.9** |
| Loss | 107.5 / 133.6 | 97.2 / 128.7 | 85.1 / 116.3 | **37.1 / 62.4** |
| Combined | 260.7 / 313.2 | 229.5 / 257.9 | 221.5 / 265.4 | **162.6 / 199.8** |
| Awards split across draws, out of 120 | 87 | 118 | 117 | **0** |

All 480 scripted awards appeared in order. On the combined link shared mode
showed the point at a median 152.9 ms, then reached a consistent board at
221.5 ms. Atomic showed the point and the complete board at 162.6 ms. The
benefit came from bringing the combat columns forward with the score.

## Traffic and CPU

Median outbound kbit/s from the real server to the one rendered client over
the 11-second window, including the repair. The live network carries the
whole game. Relative differences include the effect of packet timing and
retransmission. See the recorded-input measurements below for repeatable
workloads.

| Link | Legacy | Results | Shared | Atomic |
|---|---:|---:|---:|---:|
| Clean | 74.14 | 74.74 | 75.49 | 75.45 |
| Delay | 99.82 | 100.89 | 100.82 | 101.03 |
| Loss | 73.67 | 75.02 | 74.92 | 75.49 |
| Combined | 102.35 | 103.20 | 103.44 | 109.23 |

On the combined link atomic cost 6.7% more outbound than legacy. Median
inbound rates across all cells were between 23.6 and 26.1 kbit/s.

Total process CPU ms per second, median and range over 12 sessions per mode.
A fully occupied logical processor costs 1,000 CPU ms per second. These numbers
include all process work. No consistent CPU advantage emerged from these runs.

| Mode | Server | Godot viewer |
|---|---:|---:|
| Legacy | 384 (220–487) | 745 (602–1,236) |
| Results | 380 (283–473) | 758 (578–950) |
| Shared | 388 (232–470) | 695 (558–956) |
| Atomic | 317 (209–545) | 751 (582–1,058) |

## Recovery

After the sixth award the test peer replaced the stored score with 777.
During the 4.5-second scoring pause all 36 table-mode faults produced exactly
one mismatch and one repair each. Every subsequent score started from the
correct value. Legacy refreshed the remote character board on its usual path.
Eleven legacy faults were visible. In loss seed 43 the injected value never
reached a draw, so its duration is blank.

Median ms that the wrong score remained visible, measured on the Godot clock.
The fault was timed soon after a verification interval began. Legacy medians
use visible faults only. Its behavior depends on character updates.

| Link | Legacy | Results | Shared | Atomic |
|---|---:|---:|---:|---:|
| Clean | 17 | 906 | 917 | 923 |
| Delay | 28 | 1,034 | 1,055 | 1,046 |
| Loss | 17 | 917 | 892 | 901 |
| Combined | 20 | 1,044 | 1,057 | 1,042 |

An atomic batch protects normal presentation from mixed ticks. It does
not detect silent local corruption. The existing once-per-second digest and
targeted repair still do that. All 12 atomic errors were visible for
875–1,101 ms. Each 16-player reply grew from 307 to 819 encoded bytes.
At 1,023 players the same codec requires 16,419 versus 49,155 bytes before
transport overhead. These sizes include the repair header and four team rows.
An absolute score-only change costs 18 encoded bytes for one player, while a changed
score, kill and death together cost 50. Combat counters still travel in
character state too.

## The original live discrepancy

A separate uncapped run pinned the welcome to tick 27. All four server traces
matched at each of 103 changes through tick 1,280. At the encounter from the
[archived snapshot](score-delivery.md#the-archived-live-snapshot), legacy again
showed 49 points, 49 kills and 50 deaths with identical archived rows. Results
and shared showed 50/49/50. Atomic went from 49/49/49 directly to 50/50/50.
At that draw the reported physics tick was 1,182. The combat simulation
remained unchanged, with the kill at 1,185 and the award at 1,186.

| Live match | Legacy | Results | Shared | Atomic |
|---|---:|---:|---:|---:|
| Fixed join, kill/death gaps | 5 | 5 | 5 | 0 |
| Combined impairment, kill/death gaps | 4 | 5 | 4 | 0 |

The second row uses a fresh live fight per mode, relay seed 42 and normal
startup. Those fights differ in join time. Each control had a temporary gap
of at least 99 ms. The atomic list also had no per-player score/kill splits.
These fixtures are free-for-all fights with no falls or resets. Equal totals
are a test observation here, never a rule for a generic client.

Across the 48 scripted sessions and eight live fights, each client had
one welcome. There were 1,601 physics checks, zero desyncs, zero operation
failures and no unexpected repairs.

## Recorded server fights

[Recorded-input results](atomic-crowds.csv) use the original dense fights
with 300 warmup ticks, 600 timed ticks, eight state workers, three physics
workers and default Windows scheduling. One process ran at a time. The
[runner](../scripts/bench_scoreboard.ps1) reuses the same input file across
the four modes at each size. Mean and p99 are server wall time per tick in ms.
The Deathmatch column measures just the mod callback in microseconds. It
excludes later integer table processing and networking. Estimated aggregate
outbound traffic uses the existing [601-tick counter](deathmatch-benchmarks.md#how-to-read-the-measurements)
at 60 Hz, even where the server missed that rate. This includes repeated
frame delivery and estimated headers. Fake clients do not download a welcome
or request repairs.

At 16 and 255 players the numbers are the medians of four blocks with
every mode in every position once. At 1,023 there was one block. The CSV
records the order, memory, digests, source recording and executable hashes.
The build used for these runs predates the final check that rejects oversized
tables in older replay versions. That check runs while loading a recording,
outside the timed window. The 48 scripted runs also preceded the explicit
priority rule for conflicting mode options. All runs set at most one mode.

| Players | Mode | Mean ms | p99 ms | Deathmatch µs | Mbit/s |
|---:|---|---:|---:|---:|---:|
| 16 | Legacy | 0.685 | 1.02 | 2.42 | 1.675 |
| 16 | Results | 0.675 | 1.02 | 3.01 | 1.677 |
| 16 | Shared | 0.685 | 1.04 | 3.02 | 1.677 |
| 16 | Atomic | 0.685 | 1.02 | 3.09 | 1.677 |
| 255 | Legacy | 16.65 | 68.57 | 18.79 | 125.32 |
| 255 | Results | 17.03 | 69.52 | 27.34 | 125.98 |
| 255 | Shared | 17.46 | 64.17 | 23.06 | 125.51 |
| 255 | Atomic | 18.01 | 72.42 | 23.37 | 127.26 |
| 1,023 | Legacy | 71.48 | 194.79 | 40.87 | 1,507.60 |
| 1,023 | Results | 70.53 | 190.11 | 21.49 | 1,511.42 |
| 1,023 | Shared | 67.45 | 164.72 | 22.01 | 1,508.80 |
| 1,023 | Atomic | 67.27 | 218.78 | 21.33 | 1,518.57 |

The 36 runs agreed on score history and sampled physics within each recording.
The 16-player recorded fight had no timed score changes. The 255- and
1,023-player fights had 94 and 138. The atomic audit checked the bindings and
compared kills and deaths with the previous simulation tick throughout the
timed fight. The table modes produced identical state traffic. Atomic sent
280 and 410 changed rows respectively, raising total estimated outbound
traffic by **1.55% and 0.73% against legacy**.

At 255, the median of atomic's run means was 1.36 ms above legacy and exceeded
the 16.67 ms budget. Atomic was slower in two paired blocks and faster in two.
Legacy means ranged from 13.15 to 20.15 ms. All four modes had large p99 spikes.
At 1,023 every mode was far over budget. The single block does not establish
a performance ranking.

**Recommendation.** Keep atomic available for scoreboards where showing one
coherent change matters. Retain the original default. Before switching a
large server, review the [single-copy experiment](single-scoreboard.md)
and measure repair of just the affected rows. Any such change must preserve the
server's simulation counters and existing readers.

## How the grouping works

Enable `--mod-option deathmatch.score_atomic=1`. Legacy remains the default.
This option uses absolute values and takes precedence over `score_shared`. A
failed local arithmetic operation can otherwise leave the client with valid
absolute changes but a missing score operation until repair.

- On join, [Deathmatch](../server_mods/deathmatch/deathmatch.cpp) binds score,
  kills and deaths to the same participant generation. Ownership changes move
  all bindings together. A replacement starts at zero.
- [Combat](../server_mods/combat/combat.cpp) still owns its simulation counters.
  Deathmatch samples those committed counters on the tick it consumes
  `combat.killed`. That is one tick after combat handles the damage. It also
  samples during intermission when scoring is paused. A death can occur without
  a point, and round reset need only reset scores.
- The existing [public integer API](../src/server/mod_api.h) groups changes by
  confirmed frame. [The server](../src/server/game_server.cpp) coalesces repeated
  writes and sends only changed rows. [IntegerResults](../src/sim/integer_results.h)
  validates a whole batch before swapping it into view. [CaptureFrame](../src/present/capture.cpp)
  projects the three values on the current bodies. No client game rules,
  extra acknowledgement or display timer were added.
- The guarantee covers the bound fields at that confirmed boundary. Other UI,
  positions, health, round timers and the kill feed still have their own timing.
  Game code must publish all related changes together. In particular, another
  source writing a combat counter without the corresponding combat event would
  need to participate in this publication scheme.
- Three counters for 1,023 players plus four team rows require 3,073 rows.
  [Protocol 132 and replay 68](versions.md) raise the maximum from 2,048 to
  4,096 rows, retaining the row encoding. Use matching server and client builds.
  The replay reader still accepts versions 64 through 67. Repair history now
  permits up to 8,192 combined row changes and operations while waiting.

## Measurement details

The [rendered runner](../scripts/score_delivery.py) launches one isolated Godot
viewer, a test server and UDP relay at a time. As in the [first experiment](score-delivery.md),
the stationary observer sees 15 mannequins at 1600 × 900 with a 120 FPS cap,
VSync off and dummy audio. The driver emits ten lethal damage events across
ten distinct victims. Each mode gets three sessions per link, with relay seeds
42, 43 and 44, rotating mode order by one position per seed. Clean uses a relay
without added impairment. Delay adds 75 ms per direction, loss drops 5% each
way and combined uses both with an extra uniform 0–10 ms per direction.

The [reducer](../scripts/summarize_score_delivery.py) compares all 16 visible
rows against the authoritative snapshot at each award. Time starts at the
server tick observer, after the award and before transmission, and ends at the
first matching Godot `frame_post_draw` callback on the same machine. It excludes
display scanout. A split occurs when any of the three fields changes on an
earlier draw. The atomic check also rejects any unexpected intermediate row.
The known 777 fault is checked separately. Percentiles use nearest rank.
Thirty awards per cell share three network sessions.

The server samples cumulative ENet UDP payload bytes (including ENet headers)
at ticks 60 and 720 after Observer enters. This window includes all ten awards
and the injected fault, excluding startup and the initial welcome. Only the real
observer uses the UDP transport. Windows process CPU time sums kernel and user
time across threads over the same window, sampled when the runner reads each
marker. It includes gameplay and instrumentation on the server, plus rendering
and HUD tracing in Godot. Background scheduling, render throughput and thermals
can move these totals. The CSV retains the actual sampled wall duration.

## Reproduction

Use a Windows Release build with tests, imported Godot project, matching
template_debug extensions and published packages. From the repository root
in PowerShell 7, set `$build` to the build directory and `$godot` to the Godot
executable. Use fresh rendered output directories. Each command must finish
before the next. The test server and peer are separate opt-in targets.

```powershell
cmake --build $build --target cb_score_server cb_score_peer cb_netsim cb_server cb_net_tests cb_tests cb_replay cinderbox_peer_gd cinderbox_gd
$bin = "$build/bin"
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/atomic-matrix --profiles clean combined delay loss --seeds 42 43 44 --modes legacy results shared atomic
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/atomic-join --scenarios join --profiles clean --seeds 27 --modes legacy results shared atomic
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/atomic-fight --scenarios fight --profiles combined --seeds 42 --modes legacy results shared atomic
python -B scripts/summarize_score_delivery.py build/atomic-matrix build/atomic-join build/atomic-fight --out build/atomic-scoreboard.csv
./scripts/bench_scoreboard.ps1 -Server "$bin/cb_server.exe" -Packages "$bin/packages" -Run build/atomic-crowds -IncludeAtomic -Workloads match -AffinityMasks 0 -Players 16,255,1023 -Blocks 1
./scripts/bench_scoreboard.ps1 -Server "$bin/cb_server.exe" -Packages "$bin/packages" -Run build/atomic-crowds -IncludeAtomic -Workloads match -AffinityMasks 0 -Players 16,255 -Blocks 4
ctest --test-dir $build -R '^(integer_table|net_(command_reservation|integer_operations|integer_results|operation_fallback|result_repair|protocol|crowd_playback|crowd_bench|deathmatch.*)|replay_joins.*)$' --no-tests=error --output-on-failure
```

The [network tests](../tests/net_test.cpp) cover the full-size welcome, multiple
victims in a single award frame, self-kill penalty, corrupted counters across
players, late join, replacement, possession, reconnect, packet loss and replay
seeking. The audit also checks the 255-player simultaneous join against the
original gameplay command order and physics.
