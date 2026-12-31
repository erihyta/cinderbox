# Deathmatch with one copy of combat counters

**Keep this opt-in.** Single-copy delivery keeps score, kills and deaths
together and removes duplicate counter changes from hybrid snapshots.
In dense fights this saved just 0.02–0.03% of total estimated traffic.
The public rows still reach every observer and a correction still sends
the entire table. The [follow-up comparison](selective-repair.md) measures selective
repairs with this mode as the control.

## Complete scoreboard latency

[Rendered measurements](single-scoreboard.csv) from the December 31, 2026
rerun. Each cell is the median / p95 in milliseconds from the authoritative
award to the first draw matching all 16 players. The last row counts awards
where related counters appeared on different draws.

| Link | Legacy | Results | Shared | Atomic | Single copy |
|---|---:|---:|---:|---:|---:|
| Clean | 109.4 / 127.8 | 86.5 / 120.2 | 92.3 / 109.7 | 32.7 / 41.0 | 35.2 / 58.2 |
| Delay | 195.6 / 225.3 | 174.1 / 200.8 | 180.8 / 212.5 | 116.3 / 128.5 | 113.3 / 130.9 |
| Loss | 114.9 / 141.6 | 91.4 / 124.6 | 90.6 / 107.7 | 35.3 / 64.9 | 36.5 / 78.7 |
| Combined | 214.1 / 237.9 | 208.0 / 241.0 | 207.5 / 235.8 | 139.5 / 173.3 | 138.8 / 182.9 |
| Split awards out of 120 | 50 | 118 | 119 | 0 | 0 |

All 600 awards reached the HUD in order. The grouped modes each had the
lower median on two links. Single copy had a higher p95 in all four cells.
Three sessions per cell are insufficient to establish a tail latency cost.

## Live traffic and CPU

Median outbound kbit/s to the real observer. Inbound medians across
cells were 23.23–24.67 kbit/s. Single copy used slightly less outbound
traffic on the loss-only link and more on the other three. The small
deterministic saving in recorded fights did not translate into a reliable
drop in live rates.

| Link | Legacy | Results | Shared | Atomic | Single copy |
|---|---:|---:|---:|---:|---:|
| Clean | 72.46 | 73.25 | 72.86 | 73.49 | 74.06 |
| Delay | 101.56 | 99.51 | 101.87 | 100.53 | 100.78 |
| Loss | 73.31 | 73.69 | 73.90 | 74.80 | 74.32 |
| Combined | 107.60 | 103.12 | 108.41 | 103.74 | 107.87 |

Process CPU ms per second, median (range) across 12 sessions per mode.
One fully occupied logical processor accounts for 1,000 ms/s.

| Mode | Server | Viewer |
|---|---:|---:|
| Legacy | 611 (524–773) | 697 (662–788) |
| Results | 598 (435–800) | 712 (598–842) |
| Shared | 642 (463–797) | 705 (615–986) |
| Atomic | 516 (378–781) | 661 (558–835) |
| Single copy | 608 (376–740) | 685 (591–878) |

Single copy used more server CPU in nine of twelve matched sessions.
The median paired increase was 74 CPU ms/s. These are whole-process
measurements with substantial overlap. They do not isolate the cost
of looking up the public bindings.

## Verification and recovery

The [test peer](../tests/score_delivery_peer.h) read the attacker's kills
and first victim's deaths directly from the simulation board before the
fault. All 12 single-copy sessions reported zero for both. The other 48
reported six kills and one death. The projected HUD showed the
correct counters in both grouped modes.

The table gives median time in ms that the incorrect score of 777 was
visible. Every session recovered before the seventh award. Each of the
48 table sessions detected one mismatch and completed one repair. Legacy
uses ordinary character state. Its quick refresh here depends on receiving
or reapplying that state in a nearby crowd.

| Link | Legacy | Results | Shared | Atomic | Single copy |
|---|---:|---:|---:|---:|---:|
| Clean | 17 | 933 | 902 | 901 | 916 |
| Delay | 17 | 1,041 | 1,024 | 1,023 | 1,042 |
| Loss | 16 | 901 | 934 | 908 | 884 |
| Combined | 16 | 1,025 | 1,058 | 1,065 | 1,067 |

The digest cadence and repair packet are unchanged. Both grouped modes
sent **819 encoded bytes** per 16-player repair. The score-only tables
sent 307. A full grouped repair at 1,023 players still costs 49,155
encoded bytes before transport headers. The rendered repair measurements
use one real observer in the 16-player session.

## Live fights and the earlier discrepancy

Each mode joined at tick 27 in a separate live fight. At the previously
observed discrepancy, legacy briefly showed 49 points, 49 kills and
50 deaths. Results and shared showed 50, 49 and 50. Both grouped modes
moved directly from 49 in all three columns to 50 in all three. The draws
reported confirmed ticks 1,182 for atomic and 1,183 for single copy.

| Temporary gaps between total kills and deaths | Legacy | Results | Shared | Atomic | Single copy |
|---|---:|---:|---:|---:|---:|
| Fixed join | 4 | 4 | 5 | 0 | 0 |
| Combined impairment, seed 42 | 4 | 5 | 5 | 0 | 0 |

The impaired fights used normal startup and differed in join tick.
Equal totals are specific to this fixture. Across all 70 sessions the
clients recorded 70 welcomes, 2,000 physics checks, zero desyncs and
zero operation failures. Neither grouped mode showed a split in the
live fights.

## Recorded server fights

[Recorded-input results](single-crowds.csv) use 300 warmup ticks, 600 timed
ticks, eight state workers, three physics workers and default Windows
scheduling. The [runner](../scripts/bench_scoreboard.ps1) replays identical
dense fights and checks score history and sampled physics across modes.
All 55 runs also reproduced their mode's earlier byte counts, simulation
and selection digests with matching binary and input hashes.

Mean and p99 are server wall time per tick. Deathmatch measures just the
mod callback, excluding later snapshot preparation. The aggregate outbound
estimate uses the existing [601-tick counter](deathmatch-benchmarks.md#how-to-read-the-measurements)
at a nominal 60 Hz. It includes retransmitted frames and estimated headers.
Fake clients do not download a welcome or request repairs. At 16 and 255
players each cell is the median of five blocks with each mode in each
position once. The 1,023-player table uses one full block.

| Players | Mode | Mean ms | p99 ms | Deathmatch µs | Mbit/s |
|---:|---|---:|---:|---:|---:|
| 16 | Legacy | 0.710 | 1.071 | 2.47 | 1.675 |
| 16 | Results | 0.720 | 1.096 | 3.12 | 1.677 |
| 16 | Shared | 0.720 | 1.086 | 3.23 | 1.677 |
| 16 | Atomic | 0.710 | 1.110 | 3.25 | 1.677 |
| 16 | Single copy | 0.710 | 1.060 | 3.13 | 1.677 |
| 255 | Legacy | 11.540 | 28.271 | 10.68 | 125.319 |
| 255 | Results | 11.920 | 34.989 | 12.04 | 125.977 |
| 255 | Shared | 10.980 | 25.258 | 11.83 | 125.508 |
| 255 | Atomic | 11.070 | 27.078 | 10.97 | 127.256 |
| 255 | Single copy | 11.610 | 27.447 | 12.30 | 127.214 |
| 1,023 | Legacy | 67.510 | 138.557 | 18.44 | 1,507.602 |
| 1,023 | Results | 59.500 | 114.396 | 16.65 | 1,511.422 |
| 1,023 | Shared | 60.710 | 112.204 | 16.94 | 1,508.801 |
| 1,023 | Atomic | 61.640 | 105.275 | 18.00 | 1,518.566 |
| 1,023 | Single copy | 69.080 | 140.935 | 23.30 | 1,518.244 |

The 16-player recording had no timed awards. The larger fights had 94 and
138 score changes. The two grouped modes sent identical frame byte counts
and the same 280 and 410 changed public rows. Filtering reduced character
state by 46,723 and 383,254 bytes. This also changes which records fit in
a packet. Including estimated headers, the total saving was **52,203 bytes
(0.033%)** at 255 and **403,046 bytes (0.021%)** at 1,023. Single copy
still cost 1.51% and 0.71% more than legacy respectively.

At 255 single copy was slower in three of five pairs. The median paired
difference in mean tick time was +0.16 ms. The difference of the two
medians was +0.54 ms. The state serialization step that includes the
filter took a median 0.96 ms versus 0.91 ms. All modes exceeded the 16.67 ms
tick budget at p99. At 1,023 every mode exceeded it even on average.

As a follow-up we replayed just the 1,023-player pair in reverse order.
Single copy took 63.38 ms (p99 185.118) then atomic took 73.79 ms (p99
222.460). Their state serialization times were 7.39 and 10.19 ms. Both
reproduced the original score, physics, simulation, selection and byte
checks for their respective modes. The mean tick ranking reversed. Neither
pair establishes a causal CPU effect.

## How single-copy delivery works

Use `--mod-option deathmatch.score_single=1`. This implies grouped absolute
results and takes precedence over the other score flags. Legacy remains
the default. [Original atomic delivery](atomic-scoreboard.md) still sends
both copies.

1. [Deathmatch](../server_mods/deathmatch/deathmatch.cpp) calls
   [PreferIntegerResult](../src/server/mod_api.cpp) for `combat.kills` and
   `combat.deaths`. Only shared entity integers qualify. Combat still owns
   both counters. The schema, packet layout and client code stay the same.
2. [The server](../src/server/game_server.cpp) enables the filter only in
   hybrid mode. If any loaded animation graph reads the slot or any motion
   text mentions the field, the character copy stays. The text check can
   retain fields mentioned only in comments. Authors should opt in only
   when every other client reader can use the projected public value.
3. The [welcome image](../src/sim/simulation.cpp) and [compact snapshot](../src/sim/stand_ins.cpp)
   use a constant zero in the copied slot when the character is the
   participant's current body and its public row matches that body. This
   happens before delta encoding, record comparison and puppet projection.
   Missing and stale bindings keep the original bytes. Fixed slots still
   occupy space in an uncompressed record.
4. [HUD projection](../src/present/capture.cpp) reads all three counters
   from the same confirmed frame. A raw board read on a filtered hybrid
   client returns zero for these counters. Authoritative state, input-model
   clients, rollback, hashing and replay recordings retain the real values.

The [network tests](../tests/net_test.cpp) check both snapshot formats,
the server hash, owner and observer boards, late joins, input-model delivery,
replacement players, replay, real combat, self-kills and silent corruption.
The server already excludes character commands from hybrid input frames.
This change leaves public row broadcasts and full-table repairs intact.

## Measurement details

The [rendered runner](../scripts/score_delivery.py) follows the
[atomic experiment](atomic-scoreboard.md#measurement-details) with one
Godot 4.8 observer, 15 mannequins and a loopback UDP relay. Scripted sessions
run at 1600 × 900 with a 120 FPS cap. For each link the relay uses seeds
42, 43 and 44, rotating mode order and reversing the second rotation.
Delay adds 75 ms each way. Loss drops 5% each way. Combined applies both
plus 0–10 ms jitter per direction. The clean relay adds neither.

The [reducer](../scripts/summarize_score_delivery.py) compares all 16
players' scores, kills and deaths to the server at each award. Latency
starts after scoring, before transmission, and ends on the first matching
Godot `frame_post_draw` on the same machine. This excludes display scanout.
Each cell pools 30 awards from three sessions. The p95 uses nearest rank.
A split means a related value appeared on an earlier draw.

The server samples ENet UDP bytes, including ENet headers and unrelated
gameplay, over 660 ticks (11 seconds) after startup. Windows process CPU
time sums kernel and user time across threads for the same window. Rates
use the nominal duration. The CSV includes the sampled wall duration.
These include tracing and one deliberate error per scripted session.

## Run isolation

The initial December 30 run may have overlapped other games. Its 70
completed sessions passed 2,013 physics checks with zero desyncs and
48 deliberate repairs. We retained the correctness checks and deterministic
byte counts. All performance tables here use fresh December 31 runs.

In an additional December 30 delay-only block, the shared client applied
all ten operations but drew seven then nine with a 904 ms interval between
recorded changes. The relay reported no drops. The reducer rejected the
missing eighth draw. The [original five traces](single-delay-initial.csv)
preserve the incident. The whole block passed on repeat, and the fresh
matrix passed without exclusions. The cause of the missed draw is unknown.

We ran one workload at a time, without concurrent builds or tests.
The GPU read 0% immediately before the viewer suite. A five-second CPU
sampler recorded 441 samples around the reruns. Other processes observed
across consecutive polls used a median 1.39% of total CPU and peaked at
5.94%. Browser activity was visible. Short processes, GPU activity between
checks, scheduling and thermals remain possible sources of variation.

## How to reproduce

Use Windows, PowerShell 7, Clang Release, Godot 4.8, an imported viewer with
matching template_debug extensions and published packages. From the repo
root, set `$build` to the build folder and `$godot` to the engine executable.
Use fresh output directories. Finish each command before starting the next.

```powershell
cmake --build $build --target cb_score_server cb_score_peer cb_netsim cb_net_tests cb_tests cb_server cb_replay cinderbox_peer_gd cinderbox_gd --parallel 10
$bin = "$build/bin"
./scripts/bench_scoreboard.ps1 -Server "$bin/cb_server.exe" -Packages "$bin/packages" -Run build/single-idle-crowds -IncludeSingle -Workloads match -AffinityMasks 0 -Players 16,255,1023 -Blocks 1
./scripts/bench_scoreboard.ps1 -Server "$bin/cb_server.exe" -Packages "$bin/packages" -Run build/single-idle-crowds -IncludeSingle -Workloads match -AffinityMasks 0 -Players 16,255 -Blocks 5
foreach ($mode in 'single','atomic') {
    & "$bin/cb_server.exe" --character mannequin --fake-players 1023 --fake-rtt 100 --bench 15 --state-threads 8 --physics-threads 3 --packages "$bin/packages" --bench-inputs build/selection/inputs-1023.cbr --mod-option deathmatch.bench_audit=1 --mod-option "deathmatch.score_$mode=1" *> "build/single-idle-crowds/reverse-$mode.log"
    if ($LASTEXITCODE) { throw "Reverse run failed for $mode" }
}
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/single-idle-matrix --profiles clean combined delay loss --seeds 42 43 44 --modes legacy results shared atomic single
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/single-idle-join --scenarios join --profiles clean --seeds 27
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/single-idle-fight --scenarios fight --profiles combined --seeds 42
python -B scripts/summarize_score_delivery.py build/single-idle-matrix build/single-idle-join build/single-idle-fight --out build/single-scoreboard.csv
ctest --test-dir $build -R '^(integer_table|snapshot_roundtrip|portable_.*|hybrid_model|net_(state_codec|hybrid_.*|physics_alone|reconnect|lossy_session|own_shots|command_reservation|integer_operations|integer_results|operation_fallback|result_repair|protocol|crowd_playback|crowd_bench|deathmatch.*)|replay_joins.*)$' --no-tests=error --output-on-failure
```
