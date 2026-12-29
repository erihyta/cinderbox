# Deathmatch scoreboard control

**Baseline for [presentation integration](presentation-client-plan.md#first-integration-proposal).**
Production code at `a8d39381`. Keep the native [Deathmatch mod](../server_mods/deathmatch/deathmatch.cpp),
game protocol, packages and [HUD](../server_mods/deathmatch/client/scenes/ui/hud_deathmatch.tscn)
unchanged for this comparison. All new code is in [the network tests](../tests/net_test.cpp).

## What must agree

The mod owns player scores by slot and four team totals. A player can drive a new body.
The HUD reads `deathmatch.score` on that body, and reads team totals and round fields on
the global board. In hybrid play, character commands targeting a slot are filtered from
physics frames. Character state carries the shared score. Global fields can also travel in
frames. A count of replay commands alone cannot establish delivery cost or HUD correctness.

`net_deathmatch_scores` runs the existing mod with Teams, a hybrid server, real loopback
clients and a recorded game. A test driver supplies confirmed `combat.killed` events at
the boundary the mod reads. The existing `net_deathmatch` and `net_teams` tests separately
cover combat producing those events. No expected score comes from a combat counter.

| Checkpoint | Player 0 | Player 1 | Team 1 | Team 2 | Expected behavior |
|---|---:|---:|---:|---:|---|
| Two players join | 0 | 0 | 0 | 0 | One player per team |
| Enemy kill | 1 | 0 | 1 | 0 | Credit player and team |
| World kill | 1 | −2 | 1 | −2 | Configured fall penalty |
| Player 0 possesses a new body | 1 | −2 | 1 | −2 | Score follows the player |
| New participant reuses slot 1 | 1 | 0 | 1 | −2 | Only the individual score resets |
| Replacement switches to team 1 and is killed by player 0 | 1 | 0 | 1 | −2 | Friendly kill earns nothing |
| Late observer joins team 2 | 1 | 0 | 1 | −2 | Existing scores are visible |
| Player 0 kills the new opponent | 2 | 0 | 2 | −2 | Limit reached, player 0 and team 1 win |
| Kill during intermission | 2 | 0 | 2 | −2 | No further credit |
| Round 2 begins | 0 | 0 | 0 | 0 | Winner and ending clear |

The test waits for the same expected values on the server and every connected client
after each change. It checks those values again at the recorded server ticks in offline
replay. This checks eventual agreement at ten checkpoints. It does not measure render
latency, execute Godot or guarantee equality on every intermediate tick.

## Controlled traffic

`net_deathmatch_traffic` isolates the server with Deathmatch, Teams and a test event
source. It runs 16 moving fake players, seed 42, hybrid state every two ticks, 100 ms
simulated RTT, no state workers, 300 ticks with a one-second warmup. First run without
falls. Then supply 32 falls, two per player, singly every six ticks or in bursts of 16.
For each cadence compare the same events with a zero penalty and a one-point penalty.
Verify the event count, all 16 player totals and both team totals.

Traffic covers all observers together. Frame and state counts are serialized payload
bytes including repeats. Estimated wire bytes include modeled datagram headers.
The zero-penalty run still sends the events and issues score writes. Subtracting it
isolates the effect of changing values, including compression and packetization.
Subtracting idle also includes the cost of announcing the falls.

| Events per batch | Penalty | Frames B | States B | Estimated wire B | Extra B vs same events with zero penalty |
|---:|---:|---:|---:|---:|---:|
| 0 | 0 | 76,032 | 610,387 | 778,579 | — |
| 1 | 0 | 86,272 | 610,387 | 788,819 | — |
| 1 | 1 | 90,368 | 625,875 | 808,403 | 19,584 |
| 16 | 0 | 86,272 | 610,387 | 788,819 | — |
| 16 | 1 | 90,368 | 613,016 | 795,544 | 6,725 |

Each of ten consecutive runs returned these counts. The same 32 score changes
added 4,096 frame bytes in either case, plus 15,488 state bytes when spaced
apart or 2,629 when grouped. That averages 38.25 or 13.13 extra bytes per
observer per fall in this workload. Preserve both patterns for comparison. A
single byte price per score would obscure the effect of update cadence.

## Recorded crowd

[Individual runs](deathmatch-baseline.csv) use the unchanged release server in both
positions of the existing [paired runner](../scripts/bench_crowd.ps1). Four samples per
size and schedule, no discarded runs. Each column below is the median of four run
statistics. The last two columns estimate the entire game's outgoing traffic.

| Players | Schedule | Mean ms | p95 ms | p99 ms | Peak MiB | kbit/s per player | Mbit/s total |
|---:|---|---:|---:|---:|---:|---:|---:|
| 16 | Default | 0.720 | 0.986 | 1.104 | 119.5 | 105 | 1.7 |
| 16 | P cores | 0.695 | 1.003 | 1.134 | 119 | 105 | 1.7 |
| 255 | Default | 8.905 | 10.907 | 12.287 | 370 | 491 | 125.3 |
| 255 | P cores | 7.025 | 8.404 | 10.212 | 369 | 491 | 125.3 |
| 1,023 | Default | 42.475 | 53.126 | 62.250 | 2,170 | 1,474 | 1,507.6 |
| 1,023 | P cores | 38.595 | 48.142 | 53.365 | 2,176 | 1,474 | 1,507.6 |

All 24 runs had zero fake restarts. For each size, the final simulation hash,
plan digest and non-timing traffic report agreed across runs. Hashes and plan
digests also match the [earlier combined build](inventory-runs.csv). At 1,023
players the Deathmatch callback averaged about 0.01 ms per tick. Whole-server
time exceeded the 16.67 ms budget on both schedules.

Windows x64, i9-14900HX, Clang RelWithDebInfo, default mods including Deathmatch,
mannequin, built-in sandbox, 60 Hz, 100 ms simulated RTT, eight state workers and three
physics workers. The recordings use the [standard fighting crowd](testing.md#recorded-crowd-benchmarks).
Each process warms up for 300 ticks and measures 600. Playback omits bot decisions,
live transport and rendering. The deathmatch timer in the server log rounds to 0.01 ms
and covers the mod callback only. Its zeroes are below reporting precision.

The timing experiment tests today's crowded game. It cannot attribute the total bandwidth
to the scoreboard. The 16-player log does not establish how many points were scored. Keep the
controlled traffic cases even if the whole-server timings look good. Absolute timings
can drift substantially across sessions. Compare any candidate against the same control
again in interleaved runs before claiming an improvement.

## Reproduce

Use the same published packages for all runs. Set `$build` to the configured release
build directory. On this machine `0xFFFF` selects the performance cores. Verify topology
before reusing the mask on a different host.

```powershell
cmake --build $build --target cb_server cb_net_tests --parallel 10
ctest --test-dir $build -R '^net_(deathmatch.*|teams|teams_chosen|possession|crowd_playback|crowd_bench|late_join|reconnect|hybrid_own_fields|private_fields)$' --output-on-failure
ctest --test-dir $build -R '^net_deathmatch_(scores|traffic)$' --repeat until-fail:10 -V
& "$build/bin/cb_net_tests.exe" deathmatch_traffic
$exe = "$build/bin/cb_server.exe"
./scripts/bench_crowd.ps1 -Reference $exe -Candidate $exe -Packages "$build/bin/packages" -AffinityMasks 0,0xFFFF -Pairs 2 -CheckIsolation
```

All 12 selected release tests passed. Both new tests also passed ten repeats apiece and
one run with `CB_NO_TIMING_CHECKS=1`.

Session `20261229-180020-933`. The runner reuses local recordings in `build/selection`
or generates missing ones. Check hashes before treating another run as matched.

| File | SHA-256 |
|---|---|
| cb_server.exe | `F1A5D0424B676EE217344F38F1B1384DC02A241463888716F2B6BDD89E72A234` |
| inputs-16.cbr | `1A205260E231BE1996BD5B8A248A6C03E1A7B796233E5D922C16AA6579EAE0F6` |
| inputs-255.cbr | `86318E784940F800E5086FB91747584F25D997973B8AAC44E71023EDCAE51CCD` |
| inputs-1023.cbr | `3B2B2B39DFF098A5C944A1E127FBC61D5654F96CD8713050C4FC6C728874D3E6` |

## Next decision

Keep the control available. First mirror confirmed score changes into a generic integer
table in tests and compare it with the hand-written checkpoints. The server continues
to own eligibility, falls, winners and resets. No client needs the kill feed to rebuild
a score. Require the same results through the actual HUD, replay, joins and correction
before considering a default change. Set the performance criteria before comparing the
two wire policies. Retain strict traffic equality for equivalent builds. For a deliberate
protocol change, compare the same gameplay outcomes and treat traffic as a measurement.
