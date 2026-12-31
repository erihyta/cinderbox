# Selective authoritative repair

Enable `--selective-repair` on a server using public integer results.
It works independently of the scoring mode. The comparisons here use
`--mod-option deathmatch.score_single=1` as the [control](single-scoreboard.md)
and change only the repair flag. Full repair remains the default.
Use matching [protocol 133](versions.md) binaries for all modes. The
replay format, normal frames, digest cadence and HUD are unchanged.

**Recommendation.** Keep selective repair opt-in for large public tables
where most corruption affects a few values. It substantially reduces
recovery bandwidth. It did not improve normal update traffic or establish
a higher player limit. Investigate the slower 1,023-player ticks and
rendered tail latency before promoting it.

## What the peers do

1. The [server](../src/server/game_server.cpp) signals the option in the
   welcome and keeps the two latest verification checkpoints for all
   clients combined. At 1,023 players that is 3,073 rows × 16 bytes × 2,
   or 98,336 bytes of row data, excluding allocator capacity. There is no
   per-client checkpoint copy on the server. A client saves its failed
   view only when asking for a patch.
2. On a digest mismatch the [client](../src/client/game_client.cpp) sends
   the checkpoint, row count, its own digest and [a summary](../src/net/result_patch.h).
   It divides the ordered rows into up to eight interleaved groups. Each
   group contains the sum of values and the sum of each value multiplied
   by its one-based row position. For a single wrong value the difference
   in weighted sums divided by the difference in sums identifies the row.
   Adjacent fields can be repaired together. There is no additional network
   round trip to locate a row.
3. Only the server's saved values may go in a reply. It checks the proposed
   differences on a scratch copy against the reported client digest.
   If any group is ambiguous, the roster or bindings differ, or the saved
   view has expired, the server sends the usual current baseline. Requests
   must still name a checkpoint sent on this welcome, be in frame history
   and pass the existing rate limit. Hints cannot mutate server state.
4. [ResultRepair](../src/client/result_repair.h) applies a patch to a copy
   of the **failed checkpoint** and verifies the entire result against the
   original authoritative digest. It then replays all subsequently confirmed
   changes and operations before replacing the live view. A stale or invalid
   patch cannot partially change the HUD. A matching checkpoint or new
   welcome cancels the pending repair. The existing 8,192-entry journal
   limit applies. A pending request that still disagrees after three
   simulated seconds retries with a full request. Tables under four rows
   use the full request directly.

These summaries locate value errors. They do not establish that the
gameplay logic on the server was correct. A client that fails the full
digest check never gets to treat a guessed position as authoritative.

## Rendered Deathmatch

[Godot results](repair-delivery.csv) use fresh 16-player sessions with the
[same viewer and link settings](single-scoreboard.md#measurement-details)
and four seeds (42–45) per profile, reversing the order each seed. Each
session injects 777 after the sixth point and then pauses scoring. All
32 errors cleared before the seventh point, including all 16 selective
sessions with one patch and no fallback. Across policies the HUD showed
all 320 awards in order with zero split draws. Two fixed joins at tick 27
and two impaired live fights also showed no splits or unexpected repairs.
In total the clients recorded 36 welcomes, 1,010 physics checks, zero
desyncs and zero operation failures.

Complete latency is the median / nearest-rank p95 from the server award
to the first draw matching all 16 players in ms. Each cell pools 40
awards across four sessions. Recovery is the median time the corrupt
score was visible in ms, including the wait for verification.

| Link | Full latency | Selective latency | Full recovery | Selective recovery |
|---|---:|---:|---:|---:|
| Clean | 44.4 / 57.0 | 40.9 / 58.6 | 904 | 892 |
| Delay | 114.6 / 134.0 | 122.4 / 135.5 | 1,025 | 1,032 |
| Loss | 36.6 / 60.6 | 34.3 / 55.1 | 913 | 895 |
| Combined | 133.4 / 153.0 | 133.1 / 381.2 | 1,059 | 1,028 |

Median recovery across all scripted sessions was 971 ms for full and
966 ms for selective. The verification cadence dominates at this size.
The combined selective p95 includes three slow draws. Award 7 at seed
44 took 381 ms. Awards 1 and 10 at seed 45 took 543 and 420 ms. The
first preceded the fault. All three remain in the results. Their cause
is unresolved and the sample is too small to attribute them to repair.

Median server outbound / inbound kbit/s including unrelated traffic, ENet
headers and one repair over the 660-tick measurement window.

| Link | Full | Selective |
|---|---:|---:|
| Clean | 73.52 / 23.77 | 73.00 / 23.87 |
| Delay | 101.85 / 23.73 | 98.74 / 23.69 |
| Loss | 74.53 / 24.24 | 74.07 / 24.26 |
| Combined | 103.86 / 23.58 | 105.30 / 23.37 |

Total traffic varied by more than the saving on a single repair. Windows
process CPU medians in ms/s were 618 full and 638 selective for the server,
727 full and 722 selective for the viewer. The selective server used more
CPU in ten of 16 pairs. These whole-process samples include gameplay,
rendering and tracing. The isolated measurements below separate the repair
cost from that surrounding work.

## Encoded bytes and processing time

The [isolated benchmark](../tests/repair_bench.h) uses three fields per
participant and four team rows. [Raw timings](repair-cost.csv) give six
alternating blocks after warmup at 2,000, 250 and 80 repairs per block
respectively. Each iteration decodes actual messages and checks all rows
against authority. Times are medians of block means in microseconds on
one thread, measured by steady clock. They include request preparation,
server selection, encoding, decoding and client verification. They exclude
the common initial failed digest, checkpoint retention, sockets, rendering
and intervening gameplay.

One incorrect player score, with request + reply bytes before transport
headers. Savings count both directions.

| Players | Full bytes | Selective bytes | Saving | Full server / client µs | Selective server / client µs |
|---:|---:|---:|---:|---:|---:|
| 16 | 5 + 819 | 79 + 23 | 87.62% | 1.63 / 1.12 | 0.73 / 0.85 |
| 255 | 5 + 12,291 | 143 + 23 | 98.65% | 24.10 / 15.11 | 9.62 / 9.94 |
| 1,023 | 5 + 49,155 | 143 + 23 | 99.66% | 104.84 / 67.68 | 49.80 / 62.57 |

Three adjacent bad values produced a 55-byte reply at each size. At
1,023 players the request and reply totaled 198 bytes and took 43.59 µs
server and 52.70 µs client. Two bad values in the same group triggered
the full fallback in every collision trial. At 1,023 that cost 49,298
bytes round trip and 108.04 / 76.87 µs versus 49,160 bytes and
102.72 / 64.56 µs for a direct full repair.

## Reliable repair over UDP

[Loopback trials](repair-link.csv) use one real ENet connection and a
synthetic **1,023-player table**, with a single bad score. Each sample has
a fresh connection through the UDP relay. The timer runs from starting
the request after connection to installing and verifying the reply.
It excludes waiting for the digest, gameplay and drawing. The byte count
sums both peers' UDP payload counters over that interval, including ENet
overhead and any retries before installation. Later acknowledgements
are outside the window.

Each cell uses 20 sessions with seeds 42–61, alternating the first policy.
Combined adds 75 ms latency and uniform 0–10 ms jitter with 5% loss in
each direction. Outage uses the same latency and jitter with a 30 ms
blackout starting at the first reply and no other configured loss.

| Link | Full median / p95 ms | Selective median / p95 ms | Full median bytes | Selective median bytes |
|---|---:|---:|---:|---:|
| Clean | 6.4 / 7.5 | 4.2 / 5.5 | 50,526 | 216 |
| Combined | 825.5 / 845.2 | 211.4 / 236.0 | 51,973 | 216 |
| Outage | 779.8 / 857.5 | 811.7 / 843.4 | 100,788 | 476 |

All 120 trials restored the entire view. With random loss the relay
dropped datagrams during 16 full repairs and zero selective repairs.
The large reply fragments into many more datagrams. The same seeds do
not imply the same losses for different packet counts. With the first
reply deliberately lost in all 40 outage trials, selective repair used
less bandwidth but had no median latency advantage. Real gameplay
connections can have different RTT estimates and retransmission timers.

## Normal traffic and tick cost

[Recorded fights](repair-crowds.csv) ran one process at a time on the
same Clang Release build, reusing the [single-copy inputs](single-scoreboard.md#recorded-server-fights).
Default Windows scheduling, eight state workers, three physics workers,
300 warmup and 600 measured ticks. Order alternated within pairs. Each
entry is a median across blocks. Mean / p99 is wall time in ms per tick.
The last column is the estimated aggregate wire byte count for either mode.

| Players | Pairs | Full mean / p99 | Selective mean / p99 | Wire bytes |
|---:|---:|---:|---:|---:|
| 16 | 6 | 0.67 / 0.972 | 0.64 / 0.931 | 2,100,218 |
| 255 | 6 | 15.87 / 52.322 | 16.915 / 57.228 | 159,282,941 |
| 1,023 | 2 | 72.81 / 194.669 | 75.33 / 230.941 | 1,900,967,894 |

All 28 runs matched within each recording on score history, physics,
simulation, update selection and every byte counter. These clients never
request repairs. At 255 the median paired difference was +0.085 ms.
Three pairs were faster and three slower with the option, including a
+5.66 ms outlier. At 1,023 both pairs were slower (+2.75 and +2.29 ms).
Two pairs do not isolate the reason. Every 1,023-player run missed the
16.67 ms tick budget. This experiment provides no evidence of greater
sustained server capacity.

## Reproduction

Run on an idle machine. The December 31, 2026 measurements used Windows,
PowerShell 7, Clang Release, a Core i9-14900HX and Godot 4.8 with an
RTX 4070 Laptop GPU. Jobs ran serially without concurrent builds or
tests. The GPU read 0% before the viewer runs. In 251 five-second samples
during the timed jobs, other processes observed across consecutive polls
used a median 0.62% of total CPU, peaking at 4.53%. A brief background
update process was visible in the first viewer pair. We kept every run.
This check cannot rule out short processes, background GPU work or thermal
and scheduling variation.

Follow the [viewer prerequisites](single-scoreboard.md#how-to-reproduce)
and set `$build` and `$godot`. Use new output directories. The transport
test needs local UDP ports 48490 and 48491. The
[recorded runner](../scripts/bench_scoreboard.ps1) stores results under
`build/repair-crowds/results.csv`. In the rendered and recorded CSVs,
`single` is full repair and `selective` adds the flag.

```powershell
cmake --build $build --target cb_score_server cb_score_peer cb_netsim cb_net_tests cb_tests cb_server cb_replay cinderbox_peer_gd cinderbox_gd --parallel 10
$bin = "$build/bin"
./scripts/bench_scoreboard.ps1 -Server "$bin/cb_server.exe" -Packages "$bin/packages" -Run build/repair-crowds -CompareRepair -Workloads match -AffinityMasks 0 -Players 16,255,1023 -Blocks 2
./scripts/bench_scoreboard.ps1 -Server "$bin/cb_server.exe" -Packages "$bin/packages" -Run build/repair-crowds -CompareRepair -Workloads match -AffinityMasks 0 -Players 16,255 -Blocks 6
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/repair-matrix --profiles clean combined delay loss --seeds 42 43 44 45 --modes single selective
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/repair-join --scenarios join --profiles clean --seeds 27 --modes single selective
python -B scripts/score_delivery.py --bin $bin --godot $godot --run build/repair-fight --scenarios fight --profiles combined --seeds 42 --modes single selective
python -B scripts/summarize_score_delivery.py build/repair-matrix build/repair-join build/repair-fight --out build/repair-delivery.csv
& "$bin/cb_net_tests.exe" --bench-repair > build/repair-cost.csv
& "$bin/cb_net_tests.exe" --bench-repair-net > build/repair-link.csv
ctest --test-dir $build -R '^(integer_table|snapshot_roundtrip|portable_.*|hybrid_model|net_(state_codec|hybrid_.*|physics_alone|reconnect|lossy_session|own_shots|command_reservation|integer_operations|integer_results|operation_fallback|result_repair|selective_repair|protocol|crowd_playback|crowd_bench|deathmatch.*)|replay_joins.*)$' --no-tests=error --output-on-failure
```
