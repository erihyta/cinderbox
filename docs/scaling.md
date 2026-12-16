# Many players: how Cinderbox scales, and what was measured

How many players a server holds, what limits it, and every measurement behind those answers.
[ROADMAP.md](../ROADMAP.md) says what comes next ([step 3](../ROADMAP.md#3-two-network-models) and
[step 3b](../ROADMAP.md#3b-many-players) are this work); [DESIGN.md](../DESIGN.md#netcode) says how
the netcode works; [docs/HISTORY.md](HISTORY.md) has each milestone in full. Moved here from the
roadmap on 2026-11-17 (M261.6); the measurements are as they were taken, each with its milestone.

The [10,000-machine factory](factory.md) measures an isolated presentation
client experiment. The [live recovery comparison](factory-live.md) adds
UDP traffic for one observer. [Connected lines](chains.md) compare cycle
skipping and scheduling when production stages share inputs. These tests
are separate from the full-server crowd measurements below. The
[bounded replay comparison](recovery.md) measures recovery CPU, retained
memory and both application and UDP traffic for a changing view.

## Gameplay and motion reassessment

**2026-12-16 · Keep gameplay for review and hold motions.** On the restored
scheduler, gameplay reduced mean tick time in 28 of 32 large-crowd comparisons.
Motions reduced their own time in 30 of 32, but improved the full tick in
only 19. Both changes are still in `7eff8ee5`. These results guide selection
for a later merge.

Each row shows the median percentage change within matched runs, with the
other optimization held fixed. Negative is faster. Wins count faster mean
ticks. The gameplay phase sums inventory, frag and expire.

| Change | Players | Schedule | Phase | Mean tick | Wins | Tick p95 | Tick p99 |
|---|---:|---|---:|---:|---:|---:|---:|
| Gameplay | 255 | Default | −78.3% | −6.8% | 7/8 | −1.6% | −3.0% |
| Gameplay | 255 | P cores | −78.9% | −9.1% | 7/8 | −13.0% | −9.7% |
| Gameplay | 1,023 | Default | −77.2% | −8.8% | 7/8 | −10.7% | −17.6% |
| Gameplay | 1,023 | P cores | −77.7% | −6.4% | 7/8 | −4.1% | −8.9% |
| Motions | 255 | Default | −20.2% | −3.1% | 5/8 | +1.2% | +6.6% |
| Motions | 255 | P cores | −16.7% | −3.7% | 5/8 | −1.1% | −3.0% |
| Motions | 1,023 | Default | −16.3% | −3.4% | 5/8 | −7.7% | −1.7% |
| Motions | 1,023 | P cores | −17.8% | +0.6% | 4/8 | −2.0% | +4.0% |

**Which combination to keep?** Gameplay alone beat the build with neither change
on mean tick in 15 of 16 large-crowd pairs. Adding motions to gameplay won
7 of 16. With default scheduling that addition raised paired median p99
by 23.2% at 255 and 13.9% at 1,023. Those comparisons have just four pairs
each. Even the unchanged 255-player default baseline ranged from 22.48 to
57.38 ms p95. These results justify caution about the combination. They
cannot establish the cause of the slower ticks or a player capacity.

<details>
<summary>Decision criteria and reproduction</summary>

We set the criteria before timing. Each phase had to improve by at least
5% and win six of eight comparisons in every large case. Mean tick had to
fall by at least 3% with six wins in eight in at least three cases. A rise
over 3% in mean tick or 5% in either tail in any case rules out a change.
These are engineering thresholds. Each of four blocks contributes two contrasts sharing the
same operating conditions. The 16-player runs were a sanity check.

Build `cb_server` from `7eff8ee5` with both changes (D), then omit the
production diffs of `8e96f923` for gameplay only (C), `a396e7ec` for
motions only (B), or both for neither (A). Keep all other code identical.
Use the [recorded workload](testing.md#comparing-selectors), 300 warmup
and 600 measured ticks, eight state and three physics workers, 100 ms RTT,
tracing off. Windows x64, i9-14900HX on AC, Clang 22.1.5 RelWithDebInfo.

Run four rounds in size order 16, 255, 1,023. Use ABDC, BCAD, CDBA, DACB
respectively for default scheduling and the reverse round order for mask
`0xFFFF`. At each size run default first in odd rounds and P cores first
in even rounds. Run one process at a time without local builds or tests.
Keep every measured run. Clocks, thermals and unrelated activity varied.
All 96 runs matched the archived `19df4a53` simulation hash, plan digest
and non-timing traffic summary with zero restarts. The restored build passed
31 focused tests and matched 3,062 reference tick hashes locally. This workload
uses simulated clients with fixed acknowledgements. It cannot validate live
network behavior or resolve the separate [rollback race](https://github.com/erihyta/cinderbox/actions/runs/49868264131/job/153671470486).

</details>

## Network worker synchronization

**2026-12-16. Restored the previous scheduling.** The server starts and joins
a coordinator for each state batch. The main thread waits for the result.
It resolves event recipients before dispatch, and a resized worker pool
waits for a fresh job. Recorded-input timing remains available.

At 1,023 players the experimental scheduler (`c4931ffa`) reduced time at the
join by **21%** under each scheduling configuration. Full-tick p95 and p99
rose in all four pairs against `19df4a53`. Mean tick improved in two pairs
and worsened in two. The tables below describe that historical comparison.

| Scheduling | Players | Pairs | Time at join | Mean tick | Tick p95 | Tick p99 | Peak MiB |
|---|---:|---:|---:|---:|---:|---:|---:|
| Default | 16 | 2 | 0.000 → 0.000 | 0.765 → 0.745 | 1.04 → 0.99 | 1.17 → 1.09 | 119.00 → 119.00 |
| Default | 255 | 4 | 0.015 → 0.013 | 11.450 → 12.128 | 21.65 → 24.37 | 28.34 → 33.43 | 330.00 → 316.00 |
| Default | 1,023 | 2 | 3.810 → 2.995 | 62.090 → 66.670 | 97.72 → 114.26 | 124.89 → 138.10 | 1293.00 → 1307.00 |
| P cores | 16 | 2 | 0.000 → 0.000 | 0.700 → 0.685 | 0.97 → 0.89 | 1.10 → 1.01 | 117.50 → 118.50 |
| P cores | 255 | 4 | 0.013 → 0.000 | 8.195 → 8.468 | 12.38 → 13.38 | 16.96 → 19.63 | 323.00 → 325.00 |
| P cores | 1,023 | 2 | 1.410 → 1.110 | 38.565 → 38.235 | 60.16 → 63.15 | 74.69 → 81.35 | 1305.00 → 1307.00 |

Arrows give baseline → candidate. Timings are ms per tick, averaged over
the runs, including the percentiles. The join includes any main-thread work
on the batch. A zero can mean a time below the report's 0.01 ms resolution.
The last column averages the sampled peak process working set in MiB.

At 1,023 on the default schedule, sending saved 0.74 ms per tick. Simulation
took 3.11 ms longer and mods took 2.11 ms longer on average. On performance
cores, mean ticks improved by 0.33 ms while p95 increased by 2.99 ms. At
255, the baseline join cost at most 0.02 ms per tick in any run. Default
p95 improved in three pairs, but rose from 15.91 to 33.22 ms in the other
one. Removing the whole join cost would barely affect that gap. These runs
cannot isolate the cause of the changes in other phases.

### What the server was waiting for

In the [recorded-input trace](testing.md#tracing-the-main-thread), dispatch
is the delay until the coordinator starts, work covers planning and encoding,
and the window runs from submission until the main thread needs the state.
Each trace covers **300 completed state jobs in 600 measured ticks**.
Values are mean ms per job, including jobs with no delay.

| Build | Players | Dispatch | Work | Window | Late jobs | Time past window | Time at join |
|---|---:|---:|---:|---:|---:|---:|---:|
| Reference | 255 | 0.163 | 3.499 | 5.036 | 2 | 0.006 | 0.011 |
| Candidate | 255 | 0.103 | 7.724 | 11.602 | 2 | 0.007 | 0.007 |
| Reference | 1,023 | 0.725 | 59.606 | 53.732 | 257 | 7.115 | 7.293 |
| Candidate | 1,023 | 0.079 | 59.928 | 56.567 | 223 | 4.413 | 4.468 |

In the 1,023-player reference trace, **97.6% of join time** occurred before
the worker finished. Planning had ended by the time the main thread needed
each of the 300 results. This points to the encoding phase, which includes
grouping messages. The trace cannot establish whether earlier gameplay
optimizations caused the stalls. The traces were taken at different times
with different amounts of simulation work overlapping the jobs. Use the
paired untraced runs above to judge performance.

The candidate kept one coordinator alive across states and permitted only
one outstanding batch. When the main thread needed the result, it took
unclaimed work from the pool using its own scratch slot. It waited for the
complete result before sending in the original order. A nonblocking poll
never took work. The configured worker count, state cadence and
acknowledgement rules stayed the same. At 1,023 the main thread completed
5,581 tasks across 210 batches in the candidate trace.

### Buffer lifetime

An earlier candidate (`53e4ad46`) also kept each message's byte and size
buffers between states. At 1,023 players the sampled peak working set rose
by 84 and 111 MiB in the two default pairs and by 92 MiB in one performance-core
pair. Its comparison was interrupted after 22 runs. We restored the previous
buffer lifetime and ran the final comparison from scratch. The earlier runs
are excluded from the tables. Both variants ran against the same reference
at different times, so the memory comparison between them is indirect.

### Reproducing the worker comparison

Use the [comparison runner](testing.md#comparing-selectors). The baseline was
`19df4a53` (server SHA-256 prefix `4a26c322b149`), the instrumented baseline
was `f6769537` and the final candidate was `c4931ffa` (`2c428d3f2988`).
The candidate collects job timestamps on recorded inputs. Only the diagnostic
runs used `--bench-trace`. The untraced reference predates the new timers.

Windows x64, i9-14900HX, Clang Release, eight state workers, three physics
workers. The same mannequin sandbox recordings as the [gameplay comparison](#gameplay-mods)
used simulated 100 ms RTT, 300 warmup and 600 measured ticks. The order was
reference, candidate, candidate, reference at each size. Run all sizes under
normal scheduling, repeat with `-ProcessorAffinity 0xFFFF` (the eight
performance cores on this machine), then repeat 255 with that mask and
again without it. Each process ran alone. Local builds and tests ran outside
the measurements. CPU clocks, thermals and unrelated activity were
uncontrolled. Scheduling conditions were measured at different times.
Simulated clients and a fixed acknowledgement schedule cannot establish
real network latency, packet byte equality or client rendering performance.

All 32 untraced runs matched the previous gameplay build's simulation hash,
update plan digest and non-timing traffic summary. No simulated client
restarted. Both final traces matched the corresponding reference on every
tick's command counts by type, motion counts, impacts, events and completed
batches. All 21 focused tests passed locally. The worker and crowd playback
tests each passed ten additional repetitions. All 3,062 reference tick hashes
and 48 replay checksums matched.

<details>
<summary>Individual worker comparisons in ms per tick</summary>

| Scheduling | Players | Pair | Time at join | Mean tick | Tick p95 | Tick p99 |
|---|---:|---:|---:|---:|---:|---:|
| Default | 16 | 1 | 0.00 → 0.00 | 0.78 → 0.72 | 1.07 → 0.95 | 1.18 → 1.06 |
| Default | 16 | 2 | 0.00 → 0.00 | 0.75 → 0.77 | 1.02 → 1.03 | 1.15 → 1.13 |
| Default | 255 | 1 | 0.02 → 0.01 | 11.07 → 10.73 | 16.83 → 14.96 | 19.92 → 17.81 |
| Default | 255 | 2 | 0.02 → 0.01 | 10.21 → 10.01 | 16.72 → 15.02 | 22.45 → 19.54 |
| Default | 255 | 3 | 0.01 → 0.01 | 9.76 → 13.72 | 15.91 → 33.22 | 22.58 → 43.74 |
| Default | 255 | 4 | 0.01 → 0.02 | 14.76 → 14.05 | 37.16 → 34.28 | 48.42 → 52.63 |
| Default | 1,023 | 1 | 3.74 → 3.16 | 55.92 → 66.31 | 91.92 → 108.84 | 119.75 → 135.52 |
| Default | 1,023 | 2 | 3.88 → 2.83 | 68.26 → 67.03 | 103.52 → 119.67 | 130.02 → 140.67 |
| P cores | 16 | 1 | 0.00 → 0.00 | 0.68 → 0.69 | 0.93 → 0.92 | 1.08 → 1.02 |
| P cores | 16 | 2 | 0.00 → 0.00 | 0.72 → 0.68 | 1.01 → 0.87 | 1.13 → 1.01 |
| P cores | 255 | 1 | 0.02 → 0.00 | 8.23 → 8.59 | 12.19 → 13.28 | 16.56 → 20.43 |
| P cores | 255 | 2 | 0.01 → 0.00 | 8.09 → 8.03 | 11.66 → 11.57 | 15.67 → 17.40 |
| P cores | 255 | 3 | 0.01 → 0.00 | 9.19 → 8.77 | 15.94 → 14.03 | 23.27 → 19.81 |
| P cores | 255 | 4 | 0.01 → 0.00 | 7.27 → 8.48 | 9.75 → 14.64 | 12.33 → 20.88 |
| P cores | 1,023 | 1 | 1.43 → 1.07 | 41.13 → 38.99 | 65.99 → 68.06 | 80.08 → 88.98 |
| P cores | 1,023 | 2 | 1.39 → 1.15 | 36.00 → 37.48 | 54.34 → 58.23 | 69.31 → 73.72 |

</details>

## Gameplay mods

**2026-12-15.** Inventory, frag and expire together took less time in
all 12 pairs at 255 and 1,023 players. At 1,023 the reduction was **75%
with default scheduling and 78% on performance cores**. The improvement
in the full server tick was smaller and less consistent.

| Scheduling | Players | Pairs | Three mods | All mods | Mean tick | Tick p95 | Tick p99 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Default | 16 | 2 | 0.055 → 0.020 | 0.165 → 0.125 | 0.685 → 0.635 | 0.94 → 0.88 | 1.07 → 1.00 |
| Default | 255 | 4 | 2.765 → 0.625 | 5.518 → 3.790 | 16.800 → 16.295 | 39.76 → 39.66 | 56.03 → 59.20 |
| Default | 1,023 | 2 | 9.300 → 2.295 | 18.080 → 12.525 | 63.885 → 62.795 | 114.31 → 117.09 | 155.80 → 155.96 |
| P cores | 16 | 2 | 0.070 → 0.025 | 0.180 → 0.130 | 0.695 → 0.645 | 0.90 → 0.87 | 1.00 → 0.99 |
| P cores | 255 | 4 | 1.553 → 0.340 | 3.305 → 2.068 | 10.148 → 9.068 | 17.93 → 16.10 | 27.44 → 25.52 |
| P cores | 1,023 | 2 | 5.445 → 1.190 | 11.355 → 7.470 | 40.935 → 37.630 | 63.21 → 55.97 | 86.22 → 73.94 |

Values are baseline → candidate in ms per tick, averaged across runs.
Percentiles are means of per-run percentiles. Individual mod means are
printed to 0.01 ms, so small differences at 16 players are hard to resolve.
The three-mod column sums the printed values. The all-mods column includes the rest of
the gameplay pass.

| Scheduling | Players | Pairs | Inventory | Frag | Expire | Wait for state workers |
|---|---:|---:|---:|---:|---:|---:|
| Default | 16 | 2 | 0.025 → 0.010 | 0.020 → 0.010 | 0.010 → 0.000 | 0.000 → 0.000 |
| Default | 255 | 4 | 1.168 → 0.223 | 1.063 → 0.228 | 0.535 → 0.175 | 0.018 → 0.023 |
| Default | 1,023 | 2 | 3.690 → 0.885 | 3.600 → 0.815 | 2.010 → 0.595 | 1.350 → 2.920 |
| P cores | 16 | 2 | 0.030 → 0.010 | 0.025 → 0.010 | 0.015 → 0.005 | 0.000 → 0.000 |
| P cores | 255 | 4 | 0.645 → 0.120 | 0.555 → 0.120 | 0.353 → 0.100 | 0.005 → 0.015 |
| P cores | 1,023 | 2 | 2.265 → 0.425 | 2.005 → 0.425 | 1.175 → 0.340 | 0.575 → 1.405 |

### Where the savings went

At 1,023 with default scheduling, the two mean tick changes were **8.44 ms
faster** and **6.26 ms slower**. The whole mod pass saved 5.56 ms on average.
Simulation took 2.77 ms longer and sending took 1.62 ms longer, including
1.57 ms more waiting for the state workers. Both performance-core pairs
improved mean and p95 despite an extra 0.83 ms of waiting on average.

The [server](../src/server/game_server.cpp) overlaps state preparation with
the next tick and joins the worker before sending. At 1,023, wait time went
up in every pair. Shorter gameplay work may leave less time for workers to
finish before the join. The timings cannot separate that from changes in
worker speed or scheduling. Measure when each job starts, finishes and is
needed before changing worker counts or update cadence.

At 255, default p95 rose in three pairs. One 8.65 ms improvement left the
average almost flat. On performance cores the mean tick improved in all four
pairs, but one pair accounts for 3.91 ms of the 4.32 ms sum of differences.
Average p95 fell below the 16.67 ms budget for 60 Hz. Two of four candidate
runs still exceeded it. At this size the wait for network workers was tiny
in both configurations. Investigate the slowest simulation ticks separately
before making a player capacity claim.

### What changed in the mods

[Inventory](../server_mods/inventory/inventory.cpp) and [frag](../server_mods/frag/frag.cpp)
were building the same list of carried items every tick. Each query copied
IDs from the holder index, looked each ID up again and read its component a
second time. The [mod context](../src/server/mod_api.cpp) now reads the
indexed entity handles directly and builds one read-only list per requested
slot. The first reader pays for building it, so use the combined time when
comparing mods. The existing `CarriedItems` API still returns an owned copy.
The list expires with the context before the simulation applies the commands.

Inventory skips repeated reads for dead bodies and stops looking for starter
gear once it has found everything. [Expire](../server_mods/expire/expire.cpp)
still checks every tick in NetId order. It reads each ID and holder in a
single scan, so a pickup lasting one tick still resets the timer. The new
`net_item_views` test checks that case, simultaneous expiry order, never-held
items, stack counts, empty bags and the visibility of queued commands.

### Repeating the gameplay comparison

The [comparison runner](testing.md#comparing-selectors) used the same three
mannequin sandbox recordings as the motion comparison. The reference was
`7e459ba7` (server SHA-256 prefix `5217e1202233`) and the candidate was
`a396e7ec` (`4a26c322b149`). Windows x64, i9-14900HX, Clang Release,
eight state workers, three physics workers, simulated 100 ms RTT, tracing
off. Every process ran alone for 300 warmup and 600 measured ticks. There
were no concurrent local builds or tests. Bot decisions came from the
recording. The server recomputed gameplay, physics and network updates.

Run `scripts/bench_selection.ps1` with the two executables and then repeat
with `-ProcessorAffinity 0xFFFF`. Windows reported logical processors 0–15
as the eight performance cores here. The runner sets and checks the mask
on each server. No system settings changed. The scheduling runs happened
at different times. CPU clocks, thermals and other background activity were
uncontrolled. Compare builds within a scheduling configuration. Simulated
clients give no direct measure of real network or rendering costs.

Each size ran reference, candidate, candidate, reference under default
scheduling and then on performance cores. After inspecting the first
255-player p95 results, we repeated that size with `-Players 255` on
performance cores and then with default scheduling. All 32 runs matched
the previous motion build on final simulation hash, update plan digest and
non-timing traffic summary. No simulated clients restarted. Locally, 50
focused tests, 3,062 reference tick hashes and 48 replay checksums passed.

<details>
<summary>Individual gameplay comparisons in ms per tick</summary>

| Scheduling | Players | Pair | Three mods | Mean tick | Tick p95 | Tick p99 |
|---|---:|---:|---:|---:|---:|---:|
| Default | 16 | 1 | 0.05 → 0.02 | 0.68 → 0.61 | 0.94 → 0.86 | 1.03 → 0.98 |
| Default | 16 | 2 | 0.06 → 0.02 | 0.69 → 0.66 | 0.94 → 0.89 | 1.10 → 1.03 |
| Default | 255 | 1 | 2.91 → 0.69 | 17.78 → 17.12 | 40.83 → 42.19 | 60.49 → 54.94 |
| Default | 255 | 2 | 2.76 → 0.60 | 16.19 → 15.59 | 36.48 → 41.08 | 50.17 → 56.13 |
| Default | 255 | 3 | 2.68 → 0.56 | 17.38 → 16.35 | 46.11 → 37.46 | 61.55 → 60.91 |
| Default | 255 | 4 | 2.71 → 0.65 | 15.85 → 16.12 | 35.64 → 37.88 | 51.89 → 64.82 |
| Default | 1,023 | 1 | 10.02 → 2.24 | 68.49 → 60.05 | 124.62 → 110.46 | 167.55 → 142.36 |
| Default | 1,023 | 2 | 8.58 → 2.35 | 59.28 → 65.54 | 104.01 → 123.73 | 144.05 → 169.57 |
| P cores | 16 | 1 | 0.08 → 0.03 | 0.73 → 0.65 | 0.94 → 0.86 | 1.08 → 0.94 |
| P cores | 16 | 2 | 0.06 → 0.02 | 0.66 → 0.64 | 0.87 → 0.88 | 0.91 → 1.05 |
| P cores | 255 | 1 | 1.50 → 0.36 | 9.72 → 9.68 | 16.94 → 18.73 | 27.64 → 24.75 |
| P cores | 255 | 2 | 1.83 → 0.29 | 11.91 → 8.00 | 23.26 → 15.47 | 36.95 → 26.03 |
| P cores | 255 | 3 | 1.41 → 0.33 | 9.20 → 8.85 | 14.40 → 13.15 | 19.46 → 21.72 |
| P cores | 255 | 4 | 1.47 → 0.38 | 9.76 → 9.74 | 17.14 → 17.05 | 25.74 → 29.60 |
| P cores | 1,023 | 1 | 5.02 → 1.12 | 38.06 → 35.89 | 58.35 → 57.11 | 78.62 → 78.62 |
| P cores | 1,023 | 2 | 5.87 → 1.26 | 43.81 → 39.37 | 68.06 → 54.83 | 93.82 → 69.26 |

</details>

## Character motions

**2026-12-15.** Motion time fell in **all 12 paired comparisons** at 255
and 1,023 players. The server showed no reliable gain in throughput. At 1,023
players, full-tick p95 rose in all four pairs across both scheduling conditions.
Keep the change under evaluation before merging.

| CPU scheduling | Players | Pairs | Motions, ms | Mean tick, ms | Tick p95, ms | Tick p99, ms |
|---|---:|---:|---:|---:|---:|---:|
| Default | 16 | 2 | 0.035 → 0.030 | 0.68 → 0.66 | 0.93 → 0.91 | 1.07 → 1.01 |
| Default | 255 | 4 | 1.480 → 1.335 | 14.74 → 15.89 | 31.52 → 37.21 | 51.95 → 55.42 |
| Default | 1,023 | 2 | 5.375 → 4.765 | 57.37 → 57.27 | 103.00 → 107.64 | 166.52 → 154.46 |
| Performance cores | 255 | 4 | 0.963 → 0.853 | 10.05 → 10.03 | 18.21 → 17.81 | 27.94 → 28.63 |
| Performance cores | 1,023 | 2 | 4.315 → 3.645 | 42.87 → 44.02 | 71.74 → 75.28 | 97.50 → 96.95 |

Arrows compare the previous build with the candidate. Columns average each
run's reported means or percentiles, with tracing off. The server prints motion
means to 0.01 ms, too coarse to claim a meaningful improvement at 16 players.

**Interpreting slower ticks.** With default scheduling, 255-player mean ticks
were faster in two pairs and slower in two. The largest slowdown was pair 3.
Motions saved 0.02 ms while mods took 1.69 ms longer and physics took 0.49 ms
longer. On performance cores at 1,023, physics took 0.34 and 0.56 ms longer
in the two pairs. The measurements cannot establish why the other phases
changed. The [gameplay mod comparison](#gameplay-mods) follows up on these timings.
Even with a mean below 16.67 ms at 255, the p95 exceeds the 60 Hz budget.

### What changed

The [motion evaluator](../src/sim/motions.cpp) now prepares the character's
expression inputs once per driver. It checks input and event triggers before
searching carried items. An idle motion still runs when it needs to refill,
finish, process an order or check a stop condition. Edge and continuous
conditions still run every tick. Starting a motion only scans its peers when
it can cancel one or share a cooldown.

The [simulation](../src/sim/simulation.cpp) reuses storage for carried-item
fields. An item without fields reads as zero and allocates space on its first
write. A downed character's motion state is read once. When no effects are
active, the simulation still releases expired grabs before skipping effect
setup. Tests cover idle actions and two players carrying the same item kinds
with different field values.

### Where the time went

These [detailed traces](testing.md#tracing-the-main-thread) have extra timer
overhead. They compare the instrumented reference (`05a2d068`) and candidate
(`8e96f923`) once per size. All figures below are mean ms per tick.

| Players | Item preparation | Rule evaluation | Effects | Full motion pass |
|---:|---:|---:|---:|---:|
| 255 | 0.285 → 0.183 | 0.536 → 0.405 | 0.316 → 0.324 | 1.652 → 1.419 |
| 1,023 | 0.933 → 0.623 | 1.791 → 1.409 | 1.325 → 1.305 | 5.809 → 5.043 |

The full motion pass also includes per-character setup, writeback, deferred
pushes and thrown-object checks. At 1,023 players the server evaluated 790
drivers and prepared 9,482 items per tick on average. The two traces at each
size matched tick by tick on driver, item and active-motion counts, command
counts by type, impacts, events and inventory rebuilds. Whole ticks in the
instrumented pairs rose from 15.70 to 16.23 ms and 59.04 to 61.81 ms. Use
the untraced pairs above to compare speed.

### Reproducing the comparison

[Use the comparison runner](testing.md#comparing-selectors) with the same
mannequin sandbox recordings as the inventory test. The untraced reference
was `57b9d983` (executable SHA-256 prefix `1a118d1d9ded`), the candidate
`8e96f923` (`5217e1202233`). Windows x64, i9-14900HX, Clang release, eight
state workers, three physics workers, simulated 100 ms RTT, 300 warmup and
600 measured ticks. Each process ran alone with no simultaneous builds or
tests. The order was reference, candidate, candidate, reference, repeated
at 255. The extra two default pairs at 255 followed the 1,023-player runs.

The separate performance-core experiment used the same binaries, inputs
and worker counts. Windows CPU set information on this machine identified
group 0 logical processors 0–15 as the eight higher-performance cores, two
logical processors each. For this experiment only, the PowerShell process
running the comparison set an affinity mask of `0xffff` and
each server child was checked for that mask at startup. The original process
mask was restored afterwards. Verify processor numbering on the target machine
before repeating this experiment. No power plan or server default changed.

The two scheduling conditions ran at different times. CPU frequency, thermal
conditions and unrelated background activity were uncontrolled. Avoid inferring
a causal speedup from the difference between them. Estimated traffic is for
simulated clients. These tests do not measure actual network or client costs.

All 28 untraced runs and four profiles matched the previous recorded-input
results for simulation hash, completed plan digest and non-timing traffic
summary. No clients restarted. All 42 focused tests, 3,062 reference tick
hashes and 48 replay checksums passed locally.

<details>
<summary>Individual untraced pairs, in run order (milliseconds)</summary>

| CPU | Players | Pair | Motions | Mean tick | p50 | p95 | p99 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Default | 16 | 1 | 0.04 → 0.03 | 0.69 → 0.64 | 0.676 → 0.625 | 0.973 → 0.887 | 1.099 → 0.958 |
| Default | 16 | 2 | 0.03 → 0.03 | 0.66 → 0.67 | 0.643 → 0.644 | 0.888 → 0.939 | 1.044 → 1.061 |
| Default | 255 | 1 | 1.44 → 1.26 | 15.18 → 15.00 | 12.194 → 11.207 | 32.504 → 35.994 | 51.895 → 55.362 |
| Default | 255 | 2 | 1.41 → 1.29 | 14.91 → 16.28 | 12.843 → 12.091 | 30.490 → 38.484 | 48.529 → 65.709 |
| Default | 1023 | 1 | 5.52 → 4.98 | 58.60 → 58.61 | 51.350 → 49.782 | 110.547 → 113.764 | 172.508 → 165.944 |
| Default | 1023 | 2 | 5.23 → 4.55 | 56.14 → 55.92 | 49.819 → 49.583 | 95.455 → 101.522 | 160.541 → 142.968 |
| Default | 255 | 3 | 1.58 → 1.56 | 13.84 → 17.41 | 10.699 → 12.088 | 31.827 → 43.332 | 57.369 → 58.729 |
| Default | 255 | 4 | 1.49 → 1.23 | 15.01 → 14.86 | 12.462 → 12.585 | 31.253 → 31.044 | 50.024 → 41.881 |
| P cores | 255 | 1 | 0.88 → 0.87 | 9.47 → 9.99 | 8.195 → 8.873 | 17.235 → 16.805 | 24.304 → 25.369 |
| P cores | 255 | 2 | 0.99 → 0.84 | 10.44 → 10.03 | 9.065 → 8.566 | 19.518 → 19.504 | 31.947 → 27.688 |
| P cores | 255 | 3 | 1.00 → 0.83 | 10.42 → 9.27 | 9.332 → 8.228 | 18.541 → 14.764 | 29.319 → 27.897 |
| P cores | 255 | 4 | 0.98 → 0.87 | 9.88 → 10.81 | 8.873 → 9.221 | 17.539 → 20.171 | 26.185 → 33.581 |
| P cores | 1023 | 1 | 4.13 → 3.49 | 42.16 → 43.07 | 38.642 → 39.499 | 69.762 → 71.952 | 95.096 → 95.707 |
| P cores | 1023 | 2 | 4.50 → 3.80 | 43.57 → 44.97 | 40.258 → 40.554 | 73.713 → 78.598 | 99.905 → 98.186 |

</details>

## Inventory index

**2026-12-15.** The server now keeps each holder's items in NetId order as
items are added, transferred and removed. This eliminated all full inventory
scans during the timed part of the three recorded crowds. The 1,023-player
recording still missed all 600 deadlines in the instrumented run.

| Players | Full rebuilds in 600 ticks | Ticks granting 12+ items | Mean time in SpawnItem on those ticks, ms | Ticks over 16.67 ms |
|---:|---:|---:|---:|---:|
| 16 | 610 → 0 | 0 | — | 0 → 0 |
| 255 | 1,328 → 0 | 17 | 11.274 → 0.082 | 245 → 130 |
| 1,023 | 1,080 → 0 | 4 | 78.311 → 0.050 | 600 → 600 |

Each arrow compares the previous server (`3ba94d8c`) with the incremental
index (`064860a4`, including two compiler warning fixes). Both ran the
[same recordings](testing.md#tracing-the-main-thread) sequentially on the
Windows Clang release build used for the main thread investigation. Each run
warmed up for 300 ticks. At 1,023 players the four [starter gear batches](#why-respawning-can-be-expensive)
were exactly 12 items each. The slowest of those batches took 123.97 ms before
and 0.059 ms after. The timer covers applying the commands and their immediate
physics events. It excludes the rest of the respawn and tick.

**How the index stays correct.** [Simulation](../src/sim/simulation.cpp) keeps
the previous holder and NetId for each indexed entity. A Flecs notification
removes the old entry and inserts into the new holder's sorted list, including
holder zero for loose items. Changing only a slot, socket or stack count leaves
the list alone. Loading a snapshot or applying a network state defers one
rebuild until the next lookup. The index is derived and never serialized.
The `holder_index` test checks ordered transfers, removals, re-grants and
snapshot recovery. The existing slot and carried-item checks compare answers
against full scans in the test runners.

**Whole ticks.** The first pass ran the previous build first with detailed
timing enabled. The second reversed build order and player counts with tracing
off. Both builds used eight state workers and three physics workers. Only one
server ran at a time, with builds and tests outside the measurements.

| Players | Traced mean, ms | Untraced mean, ms | Untraced p95, ms | Untraced p99, ms |
|---:|---:|---:|---:|---:|
| 16 | 0.74 → 0.68 | 0.66 → 0.65 | 0.92 → 0.85 | 1.00 → 0.91 |
| 255 | 18.52 → 14.11 | 21.15 → 17.15 | 48.64 → 38.72 | 75.86 → 57.52 |
| 1,023 | 72.61 → 61.81 | 68.83 → 63.00 | 136.86 → 127.00 | 195.01 → 198.23 |

The direct cost of granting items fell in both large crowds. Whole ticks
improved on average in each pair, but the 1,023-player p99 rose slightly
without tracing. With one pair per mode and [large run-to-run variation](#server-main-thread),
these numbers give limited evidence about capacity. Both large untraced
means still exceeded the 60 Hz budget.

All 12 runs matched the [selector comparison](#network-update-selection) on
simulation hash, plan digest and non-timing traffic summary, with zero restarts.
The traces also agreed tick by tick on command counts by type, impacts and
event counts. Replay verification passed all 48 checksums. The separate
owner-event concurrency fix in `cdbb358f` came after the paired measurements.
It resolves whether to send events to their owner while saving the state,
before workers start and the live simulation advances. A further traced run
at each size matched the original simulation, plans, traffic and per-tick
counts with zero timed rebuilds. All 33 focused tests and 3,062 reference
hashes passed on that build.

## Server main thread

**2026-12-15.** At 1,023 players, running the mods and stepping the simulation
together took longer than 16.67 ms on **every one of 1,200 measured ticks**.
Waiting for network state workers averaged only 0.48 and 0.64 ms. Even eliminating
that wait would leave the server far beyond its 60 Hz budget.

| Players | Pass | Mean tick, ms | p95, ms | Over budget / 600 | Mods, ms | Step, ms | Save, ms | Send, ms |
|---:|:---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | C | 0.69 | 0.93 | 0 | 0.16 | 0.34 | 0.11 | 0.05 |
| 16 | D | 0.66 | 0.86 | 0 | 0.16 | 0.33 | 0.10 | 0.05 |
| 255 | C | 6.91 | 8.27 | 0 | 1.89 | 3.53 | 0.91 | 0.40 |
| 255 | D | 19.01 | 40.36 | 240 | 6.02 | 9.07 | 2.47 | 0.99 |
| 1,023 | C | 38.76 | 71.37 | 600 | 10.16 | 18.85 | 5.09 | 3.75 |
| 1,023 | D | 65.26 | 132.92 | 600 | 17.54 | 29.58 | 10.91 | 5.69 |

[Per-run results](main-thread.csv) and [how to trace](testing.md#tracing-the-main-thread).
Times are elapsed milliseconds on the main thread. Phase columns are means over
all measured ticks, including ticks without a save. Other work accounts for
the remainder. Sending includes waiting for and finishing the previous update.
These measurements exclude state sampling. Full update times including benchmark
overhead are in `update_ms`.

**Recurring costs.** At 1,023 players, characters took 9.58 and 14.84 ms
inside the step, including 3.78 and 5.85 ms in motions. Physics took 4.98 and
8.58 ms. The inventory and frag mods together took 3.61 and 6.27 ms. For
sustained throughput, profile the motion pass and those two mods first.
State preparation still matters. Of the 30 slowest ticks, 19 in C and 29 in D
saved a state. Worker wait averaged under 0.02 ms in each of those groups.

**Variation.** These are two runs of the same release executable, in ascending
(C) and descending (D) player order, one process at a time. The machine, worker
counts, warmup and recordings match the [selector comparison](#network-update-selection).
Each CSV had 600 sequential ticks and reproduced the printed timing percentiles.
Each run matched the previous simulation hash, plan digest and non-timing crowd
report, with zero restarts. No gameplay or scheduling change was tested.

In C, the first five blocks of 100 ticks at 1,023 players averaged 31.7–34.0 ms
each. The last averaged 68.5 ms. Several phases slowed together, even on ticks
without item grants. The reason is unresolved. These runs establish neither a
speedup nor a reliable 255-player capacity. Repeat with CPU frequency, scheduling
and thermal measurements before attributing differences between runs to code.

### Why respawning can be expensive

In the 1,023-player recording, four respawns led to four batches of 12
`SpawnItem` commands at state ticks 870, 883, 896 and 899. Each of those ticks
rebuilt the holder index 24–26 times. At 255 players, 17 of the first pass's
30 slowest ticks created at least 12 items each.

[Inventory](../server_mods/inventory/inventory.cpp) hands out starter gear at
the start of a life. Before the [inventory index change](#inventory-index),
creating an item invalidated the index. `GiveSlot` looked up a free slot,
so `ItemsOf` rebuilt the index by visiting every entity. Assigning the holder
invalidated it again just before `SettleSlots` needed it. A dozen ordinary grants
could therefore trigger two dozen full scans. Other changes in the same tick
could add more. The rebuild timer spans all callers and overlaps command time.

## Network update selection

**2026-12-15.** At 1,023 players the server used about **828 MiB less peak memory**
and spent **18% less time planning updates**. Whole ticks averaged 68.91 ms before and
68.15 ms after. One pair was faster and the other slower. The measurements support a
memory and planning improvement. They provide little evidence of higher server capacity.

| Players | Pairs | Mean tick, ms | Mean of tick p95s, ms | Planning, ms | Selecting, summed worker ms | Peak working set, MiB |
|---:|---:|---:|---:|---:|---:|---:|
| 16 | 2 | 0.68 → 0.67 | 0.96 → 0.93 | 0.03 → 0.03 | 0.03 → 0.03 | 117 → 118 |
| 255 | 4 | 18.50 → 19.10 | 40.37 → 42.34 | 2.52 → 2.09 | 7.44 → 5.49 | 372 → 326 |
| 1,023 | 2 | 68.91 → 68.15 | 140.23 → 140.11 | 14.30 → 11.69 | 37.66 → 28.47 | 2,135 → 1,307 |

Every arrow compares the previous selector with the optimized selector. Values are
averages of the [individual runs](selection.csv), rounded for display. The runner
samples the process peak working set every 250 ms, including startup and preloaded
recordings. The p95 column averages each run's 95th percentile. It is sensitive to
the alternating state and non-state ticks and occasional long stalls.

**Why planning improved.** [GameServer](../src/server/game_server.cpp) now keeps
temporary entity and group data per worker. With eight worker threads and the
coordinator, nine sets of scratch storage replace up to 1,023. Each client still has
its own acknowledgement history. Workers share the visible group membership and
retained delta-base ticks. They skip base lookups for unchanged records and retain
chosen members directly instead of scanning all groups again. A single integer heap
key preserves the exact positive float priority and breaks ties by state order.

**Why ticks changed less.** Workers plan and encode while the main thread simulates.
At 1,023 players, waiting for state workers fell from 1.76 to 0.64 ms per tick.
Encoding averaged 10.80 → 11.24 ms. Selection totals add elapsed time across workers.
The new selection timer includes sorting the chosen updates, previously counted
in `nextSum`. Use elapsed planning time to compare the whole planning stage.

At 255, all four pairs improved planning but three had slower full ticks. The mean
tick increased 3.2%. Both builds spent about 0.02 ms per tick waiting on workers.
This workload still misses the 16.67 ms budget. With just two to four pairs and
other phases varying, the full-tick differences are too small to establish a
capacity gain or pin the slowdown on a single cause.

**Comparison controls.** See [how to run it](testing.md#comparing-selectors).
Windows x64, Core i9-14900HX, Clang 22.1.5, `clang-release`, unchanged desktop
settings. Each process ran alone, without parallel builds or tests. The order at
each size was reference, optimized, optimized, reference. We repeated that sequence
at 255 because the first pairs were close to the 16.67 ms budget. Both builds ran
the same 300 warmup ticks and 600 timed ticks. The reference used the previous
character and state changes plus the new measurement harness. Its executable SHA-256
starts with `a1a867b44c6c`, the candidate's with `43400b89a345`.

Both builds read recorded player inputs in memory. Simulating the game, selecting
and encoding updates, sending to simulated clients and handling their acknowledgements
all remain in the workload. Fake-player decisions and recording are outside it.
The benchmark fixes when completed states affect acknowledgements. Compare these
columns with each other. The earlier measurements below include bot decisions
and use normal worker completion timing.

All runs matched on the final simulation hash, the digest of completed client
plans and the non-timing crowd summary at each size. No fake client restarted.
The plan digests were `294ab58530d6bae7`, `dcc7b98ab37b2c19` and `89da051947736025`
at 16, 255 and 1,023 respectively. Estimated outbound rates stayed at 1.7, 125.3
and 1,507.6 Mbit/s per simulated second. Real network and client costs remain
outside the test. Independent replay verification passed 16 checksums over
900 ticks for each recording. The final simulation hash in every timed run
also matched the corresponding verified replay.

## Character simulation and network states

**2026-12-15.** The median server tick fell by 2.06 ms at 255 players. At 1,023 players
the median tick took 3.03 ms longer despite cheaper character simulation and state saving.
Neither crowd fits the 16.67 ms budget for 60 Hz.

| Players | Whole tick before, ms (range) | Whole tick after, ms (range) | Characters, ms | Saving states, ms | Planning updates, ms |
|---:|---:|---:|---:|---:|---:|
| 16 | 0.76 (0.75–0.80) | 0.70 (0.70–0.80) | 0.18 → 0.15 | 0.14 → 0.11 | 0.03 → 0.03 |
| 255 | 22.01 (19.52–27.37) | 19.95 (18.70–21.62) | 5.41 → 4.26 | 3.29 → 2.34 | 2.48 → 2.59 |
| 1,023 | 93.89 (67.13–98.58) | 96.92 (94.38–99.84) | 19.83 → 18.73 | 15.81 → 13.32 | 15.64 → 15.20 |

Each value is the median of three run averages. The ranges cover those averages. Whole
tick includes sending. Planning and encoding overlap simulation on worker threads, so
adding those times to the whole tick would double-count work.

### What changed

* [Character simulation](../src/sim/simulation.cpp) reads the existing item index in
  NetId order after slots settle. Both movement passes use the same held and carried
  kinds. [Motions](../src/sim/motions.cpp) copy item field values on the first write so
  every condition still reads the original values. At 255 players the motion pass
  went from 2.55 to 1.62 ms, at 1,023 from 9.70 to 7.56 ms.
* [State serialization](../src/sim/stand_ins.cpp) determines the component mask once
  per Flecs table per save. The [server](../src/server/game_server.cpp) reuses the
  expired history buffer after readers finish, walks the sorted entity list alongside
  the state and allocates puppet records only for eligible characters. Serialization
  alone fell from 1.57 to 0.82 ms at 255 and from 8.07 to 5.29 ms at 1,023.
* The planner splits shared and stowed items once per state. Each client merges its own
  items into the shared list in NetId order. At 1,023 the walk summed over workers fell
  from 88.03 to 72.61 ms per tick. Choosing updates rose from 37.17 to 41.84 ms summed
  over workers. Elapsed planning time changed little at either crowd size.

### How to interpret the comparison

The baseline includes the [pickup fix](#pickup-before-and-after). Both builds used the
same machine, compiler, command, warmup and radii given below. Each series ran 16, 255
and 1,023 simulated players in that order. The six series ran sequentially in the order
`before`, `before2`, `after`, `before3`, `after2`, `after3`. No builds, other benchmarks
or tests ran concurrently. [All 18 runs](character-state.csv) give milliseconds per
tick except for the player count and wall seconds, which include warmup. The two
`Sum` columns add work across threads.

At 1,023 the 15 simulated seconds took a median 128.6 s before and 151.1 s after,
including mass joins. Physics rose from 8.06 to 9.60 ms per measured tick and fake
input from 19.51 to 20.68 ms. The latter includes a nearest-player search by the
benchmark's simulated clients. Those timings varied even on the unchanged build.
These runs establish no overall speedup at 1,023. Measure the input generator separately
before using these totals to estimate capacity for real clients.

For each player count all six runs matched on the non-timing crowd summary and command
deferrals. No fake client restarted. The 32-player replay check described below produced
byte-identical recordings and passed all 11 checksums. The tests cover reading an item's
fields before and after a write and stowing and re-equipping an acknowledged item over
a lossy connection.

## Pickup before and after

On 2026-12-15 the 1,023-player server tick dropped from **699.96 to 98.59 ms**.
The [pickup mod](../server_mods/pickup/pickup.cpp) asks for prompts near each eligible
player. On M335 (`ae60d45e`), every query walked the entire world, about 15,000 entities
at this size. Even a world with no prompts paid that cost for each player.

[PromptsNear](../src/server/mod_api.cpp) now gathers transformed prompts once on the first
query of the tick, while mods share a read-only view of the simulation. Each player checks
only those prompts. Results are ordered by distance, then NetId. The next tick gathers
fresh positions and membership. Maps with many actual prompts still pay for a scan of
those prompts per player.

| Players | Radius | Pickup ms/tick, before → after | Whole tick ms including sending, before → after | Tick speedup | Wall seconds for 15 s of play, before → after |
|---:|---:|---:|---:|---:|---:|
| 16 | 15 m | 0.11 → 0.01 | 0.85 → 0.76 | 1.12× | 0.8 → 0.8 |
| 255 | 15 m | 41.18 → 0.22 | 62.53 → 21.34 | 2.93× | 63.2 → 22.2 |
| 1,023 | 25 m | 615.55 → 0.69 | 699.96 → 98.59 | 7.10× | 694.7 → 161.6 |

**What still limits 60 Hz.** At 255 players the mean tick still exceeds 16.67 ms by
4.67 ms. Simulation took 9.33 ms, including 4.91 ms for characters. At 1,023 players
simulation took 36.27 ms, including 20.91 ms for characters. Saving states took 18.58 ms
and planning updates 15.84 ms. Encoding runs on worker threads and overlaps other work.
The server also deferred commands during mass joins and again at tick 689 at 1,023 players.

**How to repeat.** Windows x64, Core i9-14900HX, Clang 22.1.5, `clang-release`
(RelWithDebInfo), built-in sandbox, default mods and hybrid networking. Run each row
once in order, rebuild with the fix, then repeat. Run one server at a time with no
concurrent builds, tests or other benchmarks. Substitute the player count and radius
in metres from the table.

```text
cb_server --character mannequin --fake-players N --fake-radius R --fake-seed 42 --fake-rtt 100 --fake-fight --bench 15
```

The server runs as fast as possible. Tick means cover the last 10 simulated seconds
after 5 seconds of warmup. Wall time includes warmup. These are single runs, so small
timing differences carry little weight. Both columns were measured here. The
[original scoreboard baseline](scoreboard.md#existing-game) overlapped other work.

All three pairs had identical non-timing benchmark summaries, no fake client restarts
and matching command deferrals. Estimated outbound traffic stayed at 1.7, 125.3 and
1,507.6 Mbit/s respectively per simulated second. This benchmark measures server work
and estimates traffic. Client frame rates and real network throughput require separate tests.
In a separate 32-player check (15 m, same flags, `--bench 10 --record <file>`), the two
recordings were byte-identical. `cb_replay verify` passed all 11 checksums over 600 ticks.
The [prompt test](../tests/net_test.cpp) covers ties, radius, offsets, prompt settings
and changes between ticks.

## Historical results through M261

| | At the time of measurement |
|---|---|
| Players a server takes | 1023 (`kMaxPlayers`; a slot is two bytes since M252) |
| Players fighting in one crowd at 60 Hz | **255**: the server's thread 15 to 17.5 ms a tick of its 16.7 (M258); each player 0.51 Mbit/s down (M257), 34 kbit/s up (M261) |
| The game in front of that crowd | 47 frames a second with 255 fighting in view (a recording, this laptop, M260); 139 with 96 live |
| 1023 in one crowd | joins and plays, below 60 Hz: the server's thread 55 ms a tick (M258), each player 1.7 to 1.9 Mbit/s down (M257, M260), the game 5 frames a second with all of them in view (M260) |
| The network model | the **hybrid** (`cb_server`'s default since 2026-11-01); the inputs model is kept for small servers |
| What each player is not sent | others' fields that are not shared (M255), others' items put away out of sight (M260), others' inputs (M253) |
| What each player is sent | every other character: near ones and those in view often, far ones about every 12th state (M257, M258's fix). **No fog of war**: a client knows where everyone is |

**The targets set for 1000 players in one area** (planned 2026-11-03), against what was reached:

| Target | Reached at 1023 | Met |
|---|---|---|
| Another character ≤ 10 B a state moving, ≤ 2 B still | 15.4 B at 255, 36.9 B at 1023, on the wire with what it holds (M260's bench); one standing still: nothing | no (moving) |
| ≤ 0.5 Mbit/s to each player | 1.67 to 1.91 Mbit/s (0.51 at 255) | no |
| ≤ 500 Mbit/s out of the server | 1.7 to 1.96 Gbit/s (130 Mbit/s at 255) | no |
| The server's work ≤ 16.7 ms a tick | 55 ms (15 to 17.5 at 255) | no |
| ≤ 6 ms a frame for 1000 characters' animation and drawing | 184 ms a frame, all of them in view (21.5 at 255) | no |

255 fighting players fit; 1000 in one fight is not reached, and what is left is listed in the
roadmap ([Later](../ROADMAP.md#a-thousand-in-one-crowd)).

## The two network models

| | Inputs | Hybrid (the default) |
|---|---|---|
| Physics (props, debris, ragdolls, items lying about, projectiles) | every client simulates it, rolled back with everything | every client simulates it once a tick from the server's events, a little in the past; never sent as states |
| Characters (players, NPCs, a driven prop) | every client simulates all of them from inputs, rolled back | the server's: a client predicts its own, and draws the rest from the server's states, interpolated, a little in the past |
| What crosses | every player's input, every tick | the physics events (a spawn, an impulse, a blast, a break, a body tossed), pushers' places, and the characters' states by priority (near ones and those in view more often) |
| A client's work grows with | the players and the rollback window | the physics bodies awake (sleeping ones cost little) |
| Your own effect on a body (a punch at a crate, a cannonball) | at once | a round trip and the buffer late (about 0.2 to 0.25 s at a 150 ms ping); the flash and the sound at once |
| Others' effect on you (a shove) | predicted from their last input | a round trip late |
| Fog of war | impossible | possible for characters (what is not sent cannot be seen; the physics world is everyone's), **not done**: every character is sent, far ones about every 12th state |
| For | fighting games, 10 to 30 players | the default; many players and big physics |

**How the hybrid works** is in [DESIGN.md](../DESIGN.md#netcode): the physics world a function of
its events and its pushers, run by each client a little in the past, each tick once; the
characters the server's, your own predicted.

### The hybrid's limitations, accepted

| Limitation | What it means |
|---|---|
| Your own physical effects are late | a round trip and the buffer: the muzzle flash and the sound at once, the crate flies later; your own throw is drawn at once (M249). A ball game played by bumping (Rocket League) belongs to the inputs model |
| Hooked to something that moves | your prediction reads it in the past: 0.4 m off on average while hooked to a shoved ball or a running player, corrected by each state (M249); on still things exact |
| A body is pushable or solid, not both | **pushed by characters** (a ball): a character walks through it and its pusher shoves it, in both models (a ball pit works, the balls scattering a round trip after you wade in). **Solid** (a crate, a wall piece, debris): it stops a character, who can stand on it; only events move it. Stood on from above when it weighs 1/16 of the character or more and is not too steep there (since 2026-11-01). Pushables are for ball pits and clutter; a game about pushing boxes is a mod's (2026-11-03). Lost from today: a heavy body slowing you (a pusher shoves anything pushable at full strength; a pusher with the player's mass, chasing the player, is possible later, but you would pass through what it fails to move: heavy things are better solid). Why: a walker that bumped into what it pushes would move by where the body is, and in the hybrid a client's predicted walker reads a world drawn in the past, so it would be corrected every tick of pushing. A grapple pulling a prop, a probe holding one, driving a crate and carrying change (M249) |
| You stand in the present on a world drawn in the past | settled debris is exact; on moving or collapsing debris the server corrects you. Later, if it matters: the server checks a player's move against the physics as that player saw it |
| The whole map's physics runs on every client | there is no interest management for physics: the weakest client's processor is the world's physics budget |
| Determinism stays absolute | CI's six builds check it; a desync costs a physics snapshot |
| Debris passes through characters | a falling crate pushes the player out; the player does not stop it |

**Decided with it (2026-10-28)**

- **One meaning in both models**: whether characters push a body is the body's own (`CbBody`'s
  flag), and it means the same on every server: no model switches it off, and a map plays the same
  whichever model a server runs. (A single rule, nothing pushable, was considered: it breaks ball
  pits.)
- **The flag's default**: solid. Walking through a crate looks wrong and loses standing on it;
  light things that should scatter (balls, cans) are marked.
- **Pushers' bandwidth**: accepted as above; it only costs while characters touch pushable things.
- **The model's name**: `hybrid`. M245's `state` model is gone (M248).

### Why the inputs model does not scale

In the inputs model every client steps the whole world, and steps it again for the whole rollback window whenever a remote player's input was not
what it guessed: nearly every tick, since mice turn every tick.

| | 64 players (M139) | 200 or more (an estimate) |
|---|---|---|
| One step | about 0.8 ms | about 2.5 ms or more |
| At a 200 ms round trip | about 16 steps again each tick: 87% of a core | about 40 ms of work in a 16.7 ms tick |
| The server | fine (it never rolls back) | still fine |
| Bandwidth | every input to every client | grows with the players squared, at the server |

In the hybrid a client steps the physics once a tick: 0.3 to 0.4 ms with 300 props in the air
(M140), whatever the players.

### Where the numbers come from

How many players in one place, and what other games do for them (the source of the targets):

| Players in one place | What works | Examples |
|---|---|---|
| up to about 32 | everyone simulating the whole world from inputs (the inputs model) | fighting games; For Honor's 4v4 |
| about 50 to 200 | the server's characters, sent by what is near, one server | Fortnite, PUBG, Apex |
| hundreds in one fight | the same, with far players sent rarely and coarsely, fewer collisions | PlanetSide 2 |
| thousands in one world | many servers per world: zones, copies of a zone, meshing | WoW, EVE (time dilation), Star Citizen |

- **What MMOs add for their numbers** is not a better prediction: sending only what is near,
  cheaper players (no collision between players, movement checked rather than simulated, 10 to 20
  ticks a second), hits decided by the server with lag compensation, and the world split across
  servers.
- **Physics is what makes Cinderbox different at scale**: MMOs mostly have no props or destruction.
  In the hybrid it costs processor time on every client, not bandwidth.
- **The cheap way to many players** is many servers of 50 to 100 per game (how Roblox scales a
  game), not one server of 1,000. One world across servers is [later](../ROADMAP.md#one-world-across-servers).
- **The inputs model, tuned** for small servers: `reconcile_every 2`; a better guess of a remote
  player's input (keep its mouse turning, rather than repeating the last input).

## The plan for many players (step 3b, 2026-11-03)

The most players a hybrid server can hold. Bandwidth first: at M250 every client was sent every
nearby character as the simulation's own record, so a crowd cost players squared.

**Decided (2026-11-03)**:

| Decision | Taken |
|---|---|
| The rates | the simulation stays at 60 Hz; a client gets one packet every 2 ticks (30 a second) |
| Mod fields | to their owner only; fields a character's state machine reads are shared by themselves; fields a look shows on others (a health bar over heads) are marked shared |
| The cap | 1023 players (a slot becomes two bytes) |
| The scope | the hybrid model only; the inputs model is kept as it is, for small servers |
| Pushers (2026-11-06) | stay exact: a place every tick (not sent every other tick and filled in: that changes how they push) |
| Drawing characters (2026-11-06; built in M260) | one way for every character, the own one too: a look made from its Godot scene (meshes skinned or on a bone, materials, layers, shadows, how the pose drives the bones, sockets), once per character, by the code the bake warns with; drawn through RenderingServer, no scene per player. Only what the look takes is drawn (scripts, other nodes, Godot animation on the skeleton, modifiers are not: the bake says so). Particles, lights and sounds a character has are nodes of its entity at their bones, for its animations' tracks; another player's item that only looks is its meshes, one that reacts keeps its scene. Shadows within 40 m. ozz stays on server and clients (the state machine is the simulation's; one sampler keeps hits where players are drawn) |
| How it is measured | the crowd bench (M251): fake players inside the server, sent what a player would be, counted; a seed plays the same session however slow the machine |

## Measured

The crowd bench (`cb_server --fake-players N --bench SEC`, M251) puts fake players in the server
and counts what each would be sent; `tools\crowd_client.ps1` (M259) puts the game in front of a
crowd; `cb_bot` through `cb_netsim` measures live players. Each section is as it was measured, on
this laptop unless it says otherwise.

### M4 and M5: the inputs model, 64 bots

Moved here from DESIGN.md (M261.8). Clang Release, a 32-thread desktop, everything on one machine.

"Client work" is reconcile plus the predicted ticks, per rendered frame, for a full bot. There are two kinds of bot:
- **Realistic bots** hold directions and sprint, turn the camera smoothly now and then, and jump and spawn props occasionally.
- **Chaotic bots** (`--chaotic`) change every input field every tick. They are the worst case for mispredictions and bandwidth.

**M5** (unreliable frame batches, automatic window), 64 bots, 4 of them full:

| Link | Bots | Window | Server tick | Client work avg / max | Stalled | Late inputs | Down / up per client | Server out |
|---|---|---|---|---|---|---|---|---|
| loopback | realistic | 8 | 0.80 ms | 0.86 / 8.9 ms | 0% | 0% | 42 / 45 kbit/s | 2.6 Mbit/s |
| 25±5 ms each way, 1% loss (RTT 61 ms) | realistic | 10 | 0.88 ms | 0.93 / 8.8 ms | 0% | 0% | 162 / 45 kbit/s | 10.5 Mbit/s |
| 45±10 ms, 2% loss (RTT 106 ms) | realistic | 13 | 0.94 ms | 2.48 / 16.4 ms | 0% | 0.01% | 254 / 44 kbit/s | 17 Mbit/s |
| 45±10 ms, 2% loss (RTT 106 ms) | chaotic | 13 | 1.08 ms | 1.17 / 24.2 ms | 0% | 0% | 1.4 Mbit / 44 kbit/s | 90 Mbit/s |
| loopback | chaotic | 8 | 0.81 ms | 1.18 / 10.7 ms | 0% | 0% | 196 / 45 kbit/s | 12.5 Mbit/s |

- **Bandwidth**: download grows with round trip, because each batch repeats the frames still in flight (about RTT × rate + 1 of them).
- **Integration test** (3% loss and 1% duplication each way, RTT about 74 ms): 0% late inputs once settled, with windows of 13–16. Before M5 it was about 80%. (The test steps its four clients on a thread each: one after another they take longer than a tick, since each resimulates its window for every frame, at about 0.6 ms a tick with every mod running.)
- **Mixed build**: MSVC server, GCC network simulator and bots, and a Clang client over a lossy link. No desyncs, and the GCC build verified the MSVC server's recording.

**M4** (reliable ordered frames, fixed window, chaotic bots), for comparison:

| Link | Window | Server tick | Client work avg / max | Stalled | Late inputs | Down per client |
|---|---|---|---|---|---|---|
| loopback, 64 bots | 8 | 0.72 ms | 0.94 / 6.7 ms | 0% | ~0% | 118 kbit/s |
| RTT 106 ms, 2% loss | 8 | 0.75 ms | 1.98 / 17.1 ms | 7.9% | 4.5% | 115 kbit/s |
| RTT 106 ms, 2% loss | 16 | 0.78 ms | 1.63 / 15.5 ms | 1.1% | 0.17% | 120 kbit/s |

- **Join**: one portable snapshot per join, about 80–250 KB.
- **Replay**: `cb_replay verify` re-simulates at 0.15–0.4 ms per tick.

**Findings**:
- **Window vs latency**: with a fixed 8-tick window at 60 Hz, a round trip above about 75 ms pins the client to the window: every input it sends arrives late, and that player's own actions get corrected constantly. The automatic window fixes this, at the cost of deeper re-simulation when latency is high (client work up to about 16–24 ms in the worst frames at 106 ms with 64 very active players).
- **Head-of-line blocking** (M4): with reliable ordered frames, one lost frame stalled confirmation until it was retransmitted. The M5 unreliable batches removed it.
- **Test harness pitfalls**: a full bot sharing a thread with lite bots made their inputs late (each full bot now runs on its own thread); debug builds cannot keep real time with a server and four simulating clients on one thread, so the late-input thresholds are only checked in optimized builds.
- **Rare reconnect**: an occasional client reconnect (about one per several minutes of 64 bots at 2% loss) was seen with the 1–3 s ENet timeout. The timeout is now 2–6 s; no reconnects occurred in the M5 runs.

### M250: states by distance, 255 players on a server

Measured on the hybrid (one machine, bots in four processes): the server's tick 0.6 ms at 16
players, 1.8 at 64, 3.5 at 128, 9 at 255 (of 16.7); each client downloads 0.55, 2.05, 4.1 and 3.9
Mbit/s (flat past 128: queuing), the server sends 0.13, 0.5 and 1 Gbit/s at 64, 128 and 255.
Bandwidth was the wall: every client got every character, about 130 bytes a character a state.
States by distance (each client its own character every state, the others as they come due):
43% smaller states with players 30 to 250 m apart; 64 bots in a crowd 82 Mbit/s out of the server
against 122. Lag compensation: 50 ms each way, a target strafing 8 m off, 14 of 14 shots hit (4 of
14 without).

### M251: the yardstick

**Measured by M251** (`cb_server --character mannequin --fake-players N --fake-radius 15
--fake-fight --bench 25`: the default mods, the players fighting with the brawl kit's fist in a
crowd 30 m across, a 100 ms round trip; 20 s counted after 5 s of joining; everything a player
would get, on the wire):

| | 32 players | 64 players | 255 players | 1023 players (M252; 50 m across) |
|---|---|---|---|---|
| To each player | 0.96 Mbit/s | 1.84 Mbit/s | 2.93 Mbit/s | 7.5 Mbit/s |
| Out of the server | 31 Mbit/s | 118 Mbit/s | 747 Mbit/s | 7.7 Gbit/s |
| Another character, on the wire (with what it holds and its input) | 96 B a state | 95 B | 112 B | 174 B |
| Characters and held items updated in a state (at most 512 entities) | 29 and 261 | 56 and 443 | of 2556 entities | 51 and 461, of 10236 |
| The head of every state (the globals: the event rings, the player list) | 572 B | 1007 B | (not kept) | 1043 B |
| Frames, to each player a tick (each sent three times) | 136 B | 448 B | 1966 B | 9968 B (pushers 3.9 KB a frame) |
| Server's work a tick (the tick, then sending; noisy on one machine) | 6.7 ms | 7.5 to 12.7 ms | 44 ms (27 + 17) | 567 ms (164 + 404) |

- **Where another character's bytes go** (changed, before packing, an update): its animation
  state 41 to 46 (every clock in it moves on every tick), the mover's internals 12 to 13, its place
  7, its velocity 3, its fields and motions 4 to 6; and each of the ~9 items it holds, its place
  again (7 each: `FollowHolders` copies the holder's onto every carried item). Packing squeezes the
  copies: held items are ~10% of the others' part, their inputs ~5%.
- **The head grows with what happens**: the event rings are in every state, so a fight's events
  (hurt, damage, a strike, a marker) cost every player ~1 KB a state at 64.
- **Frames are a third of the bytes at 255**: 798 B a tick alone, half of it pushers (23 a tick in
  a crowd near the sandbox's balls), the rest commands (10 events a tick) and physics events; then
  sent three times.
- **At 1023 (M252) frames are two thirds**: 4.7 KB a frame, 3.9 KB of it 215 pushers' places a
  tick, then sent about twice: pushers are M256's first target, not a maybe.
- **At 1023 the 512-entity budget starves**: 51 characters a state, so a character waits ~20
  states for its turn, its base ages out (24 states) and goes whole: 154 records whole a state.
  M257's byte budget, and records small enough that many fit (M253), are what fix it.
- **The server at 1023**: 567 ms a tick (34 times its budget): encoding states 346, planning 58,
  characters 43, mods 36, physics 23 (the bench's own fake inputs another 36).
- **Found and fixed** (M251): what a player was thought to have went out of NetId order once
  anything was gone (M250's states by distance: the gone ones were put first), and from then on
  every record went whole in every state and the list grew without end: 171 B per other character
  at 64 fighting players, 95 after the fix. And a frame holds 1024 commands: the rest were dropped
  without a word, so 255 players joining at once lost most of their start items; the rest waits
  for the next tick now, and the server says so.
- **Found and fixed** (M252): a character that fell below the kill plane was put back, and what it
  carried was destroyed with everything else below it (falling off the map emptied your hands and
  bag, and no mod was told); it follows its holder back now.
- **Found and fixed** (M252's review): two counts were still a byte, a frame's joins and leaves
  (256 at once broke the frame for everyone) and the names message (past 255 players, the wrong
  number of names); the map's bodies went past a full first frame. Protocol 86, replay 61.
- **Names go whole**: every join sends every player's name to every player, ~13 KB each at 1023
  (M255 sends the change only).

### After M253 and M254: puppets

**Measured after M253 and M254** (the same, `--bench 10`: 5 s counted):

| | 32 players | 64 players | 255 players | 1023 players (50 m across) |
|---|---|---|---|---|
| To each player | 0.35 Mbit/s (0.96) | 0.68 Mbit/s (1.84) | 2.0 Mbit/s (2.93) | 7.0 Mbit/s (7.5) |
| Out of the server | 11 Mbit/s (31) | 44 Mbit/s (118) | 509 Mbit/s (747) | 7.2 Gbit/s (7.7) |
| Another character, on the wire | 13.6 B a state (96) | 13.7 B (95) | 12.7 B (112) | 12.4 B (174) |
| Of a state, the head | 570 of 1095 B | 989 of 1931 B | 1061 of 4107 B | 1042 of 7491 B |
| Frames, of a player's bytes | 19% | 27% | 48% | 73% |
| Server's work a tick (the tick, then sending) | 1.1 ms | 2.2 ms | 10.5 ms (7.3 + 3.3) | 134 ms (39 + 95) |

- **A puppet's change is 11 B** before packing (a player standing still sends none): where it
  is (60% of changes), its facing and look (about half), its flags (16%), and a layer's new state
  (30%, 1.7 layers each: the fights). Its record's view changes by its fields alone (0.4 to 2 B);
  its held items are not sent at all while they stay as they were.
- **Found on the way**: a layer's start tick, as a OneShot that is not playing or a character
  dead or down has it (its clock stands), moved every tick, and three of them went in every
  update (26 B a change, 11 after).
- **What is left**: at 255 frames are half the bytes, at 1023 three quarters (4 KB of pushers a
  frame: M256); the head is half a state at 64 (M255); at 1023 the 512-entity budget still decides
  how many characters a state brings (M257); the server spends 95 ms a tick sending (planning 29,
  encoding 67: M257, M258).

### After M256: frames carry the physics only

**Measured after M256** (the same):

| | 32 players | 64 players | 255 players | 1023 players |
|---|---|---|---|---|
| To each player | 0.18 Mbit/s (0.35) | 0.33 Mbit/s (0.68) | 1.14 Mbit/s (2.0) | 3.35 Mbit/s (7.0) |
| Out of the server | 5.9 Mbit/s | 21 Mbit/s | 290 Mbit/s | 3.4 Gbit/s |
| A state | 592 B (head 39) | 1005 B | 3094 B | 6473 B |
| Frames, of a player's bytes | 17% | 24% | 31% | 51% |
| A frame alone (pushers of it) | 35 B (7) | 83 B (30) | 358 B (165) | 1713 B (1110) |

- **What went**: the event rings out of every state's head (~1 KB, half a state at 64); the
  commands clients skip (a third of a frame's, at 255); every pusher's place whole at the start of
  each packet; each frame's third packet, and half the packets.
- **What is left at 1023**: frames are half (224 pushers' places a tick, 5 B each: fighters in a
  crowd change direction all the time, so going on as they went predicts little); the states the
  other half, as many characters as the 512-entity budget lets (M257).
- **Server times**: not compared here. While this was measured the machine was busy (88% of its
  processor taken by other programs): main's own server took 76 ms a tick at 255, as this one did.

### After M255: only what others see

**Measured after M255** (the same): each player 0.16, 0.29, 0.99 and 3.05 Mbit/s at 32, 64, 255
and 1023; another character 10 B on the wire (others' cooldown timers no longer reach them). At
1023 the frames are 56% (pushers 65% of a frame, the mods' events 22%), the states 44%.

- **Far puppets are an interval late**: one sent less often than every other state is drawn from
  the one before to the last over the time between them, so it moves without jumps but up to 16
  ticks late; a shot at it 100 m off is tested as the shooter saw it, behind. M257 sends what is
  aimed at more often.

### After M257: a byte budget per client

**Measured after M257** (the same; the default budget, 256 kbit/s of others a player):

| | 32 players | 64 players | 255 players | 1023 players |
|---|---|---|---|---|
| To each player | 0.16 Mbit/s (0.16) | 0.26 Mbit/s (0.29) | 0.51 Mbit/s (0.99) | 1.91 Mbit/s (3.05) |
| Out of the server | 5.0 Mbit/s | 17 Mbit/s | 130 Mbit/s | 1.96 Gbit/s |
| Others updated a state, of | 27 of 31 | 51 of 63 | 41 of 254 | 42 of 1022 |
| Another character, on the wire | 11.2 B | 11.1 B | 15.6 B | 32.3 B |
| Events at characters a state (bytes) | 3.6 (36 B) | 8.5 (79 B) | 39 (334 B) | 92 (770 B) |
| Frames, of a player's bytes | 14% | 19% | 43% | 70% |

- **The budget decides from 255 on**: each other character is sent about 5 times a second at 255
  (near ones and those in view more), 1.2 at 1023. A character that waited longer than a base is
  kept goes against the record the player has (carried: 14.5 a state at 1023, where 3.2 still go
  whole: one whose last update was not acknowledged).
- **Events now reach the others**: what a character does itself (its motions, clip markers, using
  its slot's item) never reached another player's game in the hybrid; with its character now,
  once each. A mod's event at a character no longer goes to everyone in every frame twice.
- **What is left at 1023**: frames are 70%, 1110 B of a 1327 B frame its 224 pushers'
  places, each frame in two packets (pushers stay exact: your call); the server plans states for
  68 ms a tick, every client walking every entity (M258).

### After M258: the server's processor

**Measured after M258** (the server's own thread a tick, the bench's fake players' inputs left
out; this laptop's figures move by 10 to 20% from run to run):

| | 64 players | 255 players | 512 players | 1023 players |
|---|---|---|---|---|
| The server's thread a tick (M257) | 1.8 ms | 15 to 17.5 ms (22) | 28 ms | 55 ms (178) |
| Of it: the mods | 0.5 | 3.5 to 5.4 | 9 | 12.6 |
| The characters, the physics | 0.3, 0.4 | 2.7 to 3.2, 3.0 | 6.7, 3.4 | 10.2, 6.5 |
| Keeping a state | 0.3 | 2.0 | 4.0 | 9.6 |
| Planning and encoding the states (on the state threads, while the next tick runs) | 0.4 | 5.7 | 14.5 | 31.5 |

- **255 fighting players fit 60 Hz, just**: the server's thread 15 to 17.5 ms of the 16.7.
- **What went**: a state's updates on the server's thread (they are made while the next tick
  runs); a client's walk of ten thousand entities copying its records each state (in place now, by
  group); a third of a megabyte made for each message's compression; each player looking up its
  held items in every item's list; the expire mod making a map of every item each tick.
- **Found**: mods read the last tick's events from the ring of 32. At 1023 fighting players a tick
  says 114, so most hits hurt no one: mods read all the step said now (`RecentEvents`).
- **What is left at 1023**: the mods (inventory, frag and the layers each look at every player
  every tick: about 2 µs a player each), the motions' pass and the slots (one thread), keeping a
  state (its serialization), the physics; on the state threads, a client's walk of every entity (an
  interest grid would cut it where players are spread out; in a crowd every one is near).

### M259: the game in front of a crowd

**The game in front of a crowd** (M259, `tools\crowd_client.ps1`: a fight recorded with
`--record-view` and played by the game, 1280x720, this laptop; live, the game joined to a server of
fake players, which keeps up beside it to about 100):

| | 96 players, live | 255 players, a recording | 1023 players, a recording |
|---|---|---|---|
| A frame | 19 ms (53 a second) | 58 ms (17) | 840 ms (1) |
| The game's own thread | 7.3 ms | 26 ms | 600 ms |
| Of it: poses (characters posed of all) | 0.9 (56 of 97) | 2.0 (134 of 255) | 6.6 (446 of 1023) |
| The nodes (characters, items) | 3.3 | 9.2 | 31 |
| The events (a visual made or freed, a reaction) | 1.7 | 8.8 | 467 (530 visuals made a frame) |
| The skeletons (the pose put on each) | 1.5 | 3.9 | 14 |
| Nodes in the scene | 9,200 | 19,400 | 80,000 |

- **What went** (at 255, the same recording before and after): 170 ms a frame to 115 before the
  recording was made again: poses 7.8 ms to 4.0 (by distance and view), the HUD's labels 17 to 4
  and lists 11 to 7 (a scoreboard's rows, five labels a player, worked every frame while hidden; a
  slot asked every visual for its item); a live game's source hands it its frame swapped, not copied.
- **What is left is the drawing** (M260): every character a scene, every item it holds a node (at
  1023, a few hundred made and freed a frame, ~1 ms each), a skeleton each with its modifier, Godot's
  own work for 80,000 nodes. One baked look drawn through RenderingServer, with what a character
  holds as kinds in its puppet, is what removes them. The mods' reactions to events (sounds,
  effects) cost about 0.3 ms an event.

### After M260: one look for every character

**Measured after M260** (the same recordings and the same live crowd; in brackets, M259's):

| | 96 players, live | 255 players, a recording | 1023 players, a recording |
|---|---|---|---|
| A frame | 7.2 ms, 139 a second (19 ms, 53) | 21.5 ms, 47 (58 ms, 17) | 184 ms, 5 (840 ms, 1) |
| The game's own thread | 2.8 ms (7.3) | 11.2 ms (26) | 110 ms (600) |
| The events (a visual made or freed, a reaction) | | 2.8 (8.8) | 68 (467) |
| Nodes in the scene | 3,700 (9,200) | 7,900 (19,400) | 28,800 (80,000) |

| The crowd bench (`--bench 10`) | 255 players | 1023 players |
|---|---|---|
| What a client has of a state's entities | 778 of 2,556 (all of them) | 3,082 of 10,236 (all) |
| Planning a state, a tick | 2.0 ms (3.5) | 12.6 ms (20.6) |
| To each player | 512 kbit/s (the same) | 1.67 Mbit/s (the same) |

- **The drawing**: every body is its look's (one skeleton and one instance for the mannequin), not
  a scene of 40 nodes with a skeleton, a modifier and bone attachments; the shots of the same
  moments differ from M259's by a few pixels (poses timed by the clock). In first person the body's
  shadow now shows (the old body's did not, though it was meant to).
- **Items**: of nine a fighter carries, eight are put away out of sight: no longer sent to the
  others, nor drawn. Bytes are the same (unchanged items cost nothing since M253): what a client
  keeps and walks is a third, and the server plans each state in two thirds of the time.
- **What is left**: at 1023 recorded, the held bats made as they come into sight (a recording's
  frames a second apart: far more than in play), the HUD's and the mirror's work for the others'
  states; Godot's own drawing of a few hundred skinned characters. Pooling item scenes, and the far
  characters as a GPU crowd, if a measured target needs them. (Decided 2026-11-17: nodes never grow
  with players; held items, effects, lists and the map are to be drawn from packages through the
  RenderingServer: [ROADMAP.md](../ROADMAP.md#6b-cooked-items).)

### After M261: the uplink

**Measured after M261** (the uplink, live: 32 `cb_bot` players, 2 of them full clients, through
`cb_netsim` at 75 ms and 1% loss each way; what each sends, from `cb_bot`'s report, and what the
server takes, from its status line's new `in`):

| | Before (M260: 12 repeats) | After (by the loss) |
|---|---|---|
| Up, per player | 33 kbit/s (46 with UDP/IP) | 20 kbit/s (34 with UDP/IP) |
| Into the server, 32 players | 977 kbit/s | 645 kbit/s |
| Into the server, 1023 players (each the same) | ~47 Mbit/s | ~35 Mbit/s |
| Late inputs | 0.02% | 0.02% |

| Loss each way (`cb_netsim --loss`) | 1% | 5% | 12% |
|---|---|---|---|
| Counted by the server | 1% | 5% | 11 to 12% |
| Each input in | 4 packets | 5 | 7 to 8 |
| Late inputs (12 repeats at the same loss) | 0.00% | 0.1% | 0.3 to 0.5% (0.3 to 3.5%) |

- **ENet's loss figure** counts its own reliable packets: at 12% each way it said 0, and the
  repeats stayed at 4. The server counts the input packets that do not come (a sequence byte in
  each) and tells the client every two seconds.
- **Late inputs at heavy loss** are the same with 12 repeats: they come from elsewhere (the clock
  following lost frames), not from fewer repeats.
- **What is left**: a packet's headers (UDP and IPv4 28 bytes, ENet 12, of about 71) at 60 packets
  a second. An input packet every other tick would take a player's uplink to about 20 kbit/s and
  delay inputs by 8 ms on average: a choice, not taken.

## The milestones

Each in full in [docs/HISTORY.md](HISTORY.md#in-detail).

| Milestone | What |
|---|---|
| M244, M245 | the server-state model: measured, built and dropped (it streamed the physics world) |
| M246 | characters read the physics world and never write it: pushers, physics events |
| M247 | the physics world stands alone: two Box3D worlds, two NetId counters |
| M248 | the hybrid on the wire; `cb_server`'s default since 2026-11-01 |
| M249 | a player tossed; your own throws drawn at once |
| M250 | states by distance, 255 players, lag compensation (mods' casts and motions) |
| M251 | the crowd bench |
| M252 | 1023 players (a slot is two bytes) |
| M253, M254 | other characters as puppets; their animation run by each client |
| M255 | only what others see: unshared fields, names as changes |
| M256 | frames carry the physics only |
| M257 | a byte budget per client; events with their characters |
| M258 | the server's processor: states made while the next tick runs, characters on threads |
| M259 | the game in front of a crowd: measured, poses by distance and view |
| M260 | one look for every character, through the RenderingServer; others' items put away not sent |
| M261 | the uplink: repeats by the loss the server counts |
