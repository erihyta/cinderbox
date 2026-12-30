# Deathmatch scoreboard comparison

**Keep the original scoreboard as the default.** The strongest case for shared
execution is a public change that affects many players at once. Ordinary fights
did not produce a consistent server speedup or reduce total traffic against legacy.

108 isolated server runs on December 29–30, 2026. All three modes agreed on the
score history and sampled physics for each recording after startup alignment.
Every traffic count repeated exactly within a mode. No shared operation fell back
to absolute delivery. See the [raw runs](deathmatch-benchmarks.csv) and
[comparability checks](#comparability-checks), including the [subsequent fix](deathmatch-results.md#simultaneous-joins).

## Findings

- In the 1,023-player fight, shared mode replaced 138 absolute values with 138
  personal operations. That saved 2.62 Mbit/s against results, about 0.17% of total
  egress. The original still used 1.23 Mbit/s less than shared. Even the fastest
  run averaged 53.47 ms per tick against a 16.67 ms budget. The Deathmatch callback
  itself took only tens of microseconds.
- In the 1,023-player bulk case, ten group additions replaced 10,230 absolute
  changes. Shared cut estimated egress by **48.19% against results** and **3.29%
  against legacy**. Compared with results, the frame payload fell from 347.25 MB
  to 12.38 MB with identical state traffic. Compared with legacy, the advantage
  came from smaller state payloads. Legacy actually sent slightly smaller frames.
- On the 255-player fight, shared p95 and p99 rose **6.13% and 7.47%** under
  default scheduling and fell 4.48% and 7.91% on P cores. The default result exceeds
  the [large-case regression screen](testing.md#recorded-crowd-benchmarks)
  (over 3% slower mean or over 5% slower p95 or p99). Results stayed within
  those limits in the four large fights. Neither candidate won consistently.
- Treat timing differences as provisional. Each comparison has only three blocks.
  For example, the 1,023-player P-core legacy fight went from 67.13 to 53.55 ms
  between the first and last blocks. Use the median of within-block percentage
  changes to limit drift. Dividing the medians of absolute times can give a different
  answer. The 16-player case is a sanity check. The bulk case tests a particular
  operation and does not determine the default.

## Measurements

### Recorded fights

Medians of three runs. All times are milliseconds except the Deathmatch callback in microseconds.

| Players | Schedule | Mode | Mean | p95 | p99 | Peak MiB | Callback µs |
|---:|---|---|---:|---:|---:|---:|---:|
| 16 | Default | Legacy | 1.05 | 1.466 | 1.620 | 122 | 4.67 |
| 16 | Default | Results | 1.06 | 1.467 | 1.731 | 122 | 5.83 |
| 16 | Default | Shared | 1.05 | 1.428 | 1.641 | 122 | 5.65 |
| 16 | P cores | Legacy | 1.12 | 1.538 | 1.725 | 120 | 5.80 |
| 16 | P cores | Results | 1.11 | 1.506 | 1.707 | 120 | 6.77 |
| 16 | P cores | Shared | 1.13 | 1.517 | 1.696 | 120 | 6.67 |
| 255 | Default | Legacy | 13.60 | 16.579 | 17.951 | 380 | 13.56 |
| 255 | Default | Results | 14.11 | 16.832 | 18.053 | 378 | 16.51 |
| 255 | Default | Shared | 13.86 | 16.738 | 18.891 | 378 | 16.56 |
| 255 | P cores | Legacy | 12.94 | 15.674 | 17.056 | 372 | 12.28 |
| 255 | P cores | Results | 12.57 | 14.656 | 15.697 | 371 | 13.88 |
| 255 | P cores | Shared | 12.66 | 14.968 | 15.689 | 370 | 14.09 |
| 1,023 | Default | Legacy | 70.97 | 91.283 | 108.455 | 2161 | 18.72 |
| 1,023 | Default | Results | 73.33 | 94.921 | 103.956 | 2163 | 23.37 |
| 1,023 | Default | Shared | 72.60 | 91.942 | 106.241 | 2165 | 22.14 |
| 1,023 | P cores | Legacy | 64.68 | 81.957 | 93.042 | 2158 | 17.47 |
| 1,023 | P cores | Results | 63.14 | 84.267 | 98.507 | 2160 | 19.77 |
| 1,023 | P cores | Shared | 61.73 | 80.680 | 95.344 | 2164 | 18.06 |

Median changes within each block against legacy. Lower is better. The last column counts blocks with a lower mean.

| Players | Schedule | Mode | Mean | p95 | p99 | Mean wins |
|---:|---|---|---:|---:|---:|---:|
| 16 | Default | Results | +0.95% | +1.09% | +6.85% | 1/3 |
| 16 | Default | Shared | -0.94% | -1.46% | +1.30% | 2/3 |
| 16 | P cores | Results | -0.89% | -2.08% | -2.26% | 2/3 |
| 16 | P cores | Shared | +0.88% | -1.37% | -1.68% | 1/3 |
| 255 | Default | Results | +1.90% | +3.77% | +3.51% | 0/3 |
| 255 | Default | Shared | +2.21% | +6.13% | +7.47% | 1/3 |
| 255 | P cores | Results | -2.86% | -3.55% | -2.16% | 3/3 |
| 255 | P cores | Shared | -0.89% | -4.48% | -7.91% | 3/3 |
| 1,023 | Default | Results | +1.73% | +2.41% | +1.02% | 1/3 |
| 1,023 | Default | Shared | -0.03% | -1.02% | +1.32% | 2/3 |
| 1,023 | P cores | Results | -0.15% | +0.22% | +1.51% | 2/3 |
| 1,023 | P cores | Shared | -0.91% | -0.96% | +2.47% | 2/3 |

Estimated outgoing traffic, identical across scheduling configurations. Frame and state payloads cover the 601 counted ticks, in decimal MB. Wire rates include estimated headers.

| Players | Mode | Frame MB | State MB | Total Mbit/s | kbit/s per player | vs legacy |
|---:|---|---:|---:|---:|---:|---:|
| 16 | Legacy | 0.287 | 1.581 | 1.675 | 104.7 | +0.000% |
| 16 | Results | 0.289 | 1.581 | 1.677 | 104.8 | +0.122% |
| 16 | Shared | 0.289 | 1.581 | 1.677 | 104.8 | +0.122% |
| 255 | Legacy | 56.178 | 92.727 | 125.319 | 491.4 | +0.000% |
| 255 | Results | 57.060 | 92.652 | 125.977 | 494.0 | +0.525% |
| 255 | Shared | 56.497 | 92.652 | 125.508 | 492.2 | +0.151% |
| 1,023 | Legacy | 1052.736 | 745.168 | 1507.602 | 1473.7 | +0.000% |
| 1,023 | Results | 1057.605 | 744.834 | 1511.452 | 1477.5 | +0.255% |
| 1,023 | Shared | 1054.439 | 744.834 | 1508.832 | 1474.9 | +0.082% |

### Roster-wide awards

Medians of three runs. All times are milliseconds except the Deathmatch callback in microseconds. Award ticks are the ten ticks that issued the group change, including other server work on those ticks.

| Players | Schedule | Mode | Mean | p95 | p99 | Peak MiB | Callback µs | Award ticks |
|---:|---|---|---:|---:|---:|---:|---:|---:|
| 16 | Default | Legacy | 0.41 | 0.574 | 0.739 | 106 | 4.70 | 0.427 |
| 16 | Default | Results | 0.43 | 0.619 | 0.751 | 106 | 6.74 | 0.472 |
| 16 | Default | Shared | 0.43 | 0.604 | 0.717 | 106 | 6.32 | 0.466 |
| 16 | P cores | Legacy | 0.48 | 0.727 | 0.884 | 105 | 5.98 | 0.487 |
| 16 | P cores | Results | 0.45 | 0.644 | 0.729 | 105 | 6.98 | 0.458 |
| 16 | P cores | Shared | 0.45 | 0.632 | 0.764 | 105 | 7.08 | 0.508 |
| 255 | Default | Legacy | 4.24 | 6.569 | 7.252 | 170 | 10.01 | 2.589 |
| 255 | Default | Results | 4.14 | 6.398 | 6.903 | 165 | 10.89 | 2.512 |
| 255 | Default | Shared | 4.20 | 6.618 | 7.217 | 165 | 11.03 | 2.558 |
| 255 | P cores | Legacy | 4.04 | 6.394 | 6.818 | 166 | 8.00 | 2.430 |
| 255 | P cores | Results | 4.09 | 6.470 | 6.859 | 165 | 9.47 | 2.323 |
| 255 | P cores | Shared | 3.99 | 6.359 | 6.722 | 165 | 9.44 | 2.239 |
| 1,023 | Default | Legacy | 13.95 | 23.440 | 24.724 | 443 | 7.90 | 6.059 |
| 1,023 | Default | Results | 13.52 | 22.634 | 23.731 | 443 | 10.10 | 6.266 |
| 1,023 | Default | Shared | 13.70 | 22.868 | 24.240 | 444 | 9.65 | 6.372 |
| 1,023 | P cores | Legacy | 11.55 | 19.412 | 20.384 | 441 | 4.75 | 4.959 |
| 1,023 | P cores | Results | 11.23 | 18.842 | 20.139 | 445 | 9.91 | 5.150 |
| 1,023 | P cores | Shared | 11.25 | 18.946 | 19.950 | 447 | 6.09 | 4.966 |

Median changes within each block against legacy. Lower is better. The last column counts blocks with a lower mean.

| Players | Schedule | Mode | Mean | p95 | p99 | Mean wins |
|---:|---|---|---:|---:|---:|---:|
| 16 | Default | Results | +2.38% | +3.34% | +1.21% | 1/3 |
| 16 | Default | Shared | +4.88% | +8.44% | +2.29% | 0/3 |
| 16 | P cores | Results | -2.08% | -5.91% | -6.67% | 2/3 |
| 16 | P cores | Shared | +0.00% | -3.44% | +3.19% | 1/3 |
| 255 | Default | Results | -2.36% | -3.89% | -4.81% | 3/3 |
| 255 | Default | Shared | -2.87% | -3.90% | -3.76% | 2/3 |
| 255 | P cores | Results | +1.69% | +2.42% | +1.31% | 1/3 |
| 255 | P cores | Shared | -1.24% | -0.55% | -2.17% | 2/3 |
| 1,023 | Default | Results | -0.95% | -1.98% | -2.90% | 2/3 |
| 1,023 | Default | Shared | +0.37% | +0.13% | +0.46% | 1/3 |
| 1,023 | P cores | Results | -2.77% | -2.94% | -2.85% | 3/3 |
| 1,023 | P cores | Shared | -2.60% | -1.90% | -2.13% | 3/3 |

Estimated outgoing traffic, identical across scheduling configurations. Frame and state payloads cover the 601 counted ticks, in decimal MB. Wire rates include estimated headers.

| Players | Mode | Frame MB | State MB | Total Mbit/s | kbit/s per player | vs legacy |
|---:|---|---:|---:|---:|---:|---:|
| 16 | Legacy | 0.190 | 1.584 | 1.601 | 100.0 | +0.000% |
| 16 | Results | 0.275 | 1.577 | 1.663 | 103.9 | +3.890% |
| 16 | Shared | 0.194 | 1.577 | 1.598 | 99.9 | -0.182% |
| 255 | Legacy | 3.029 | 93.752 | 80.353 | 315.1 | +0.000% |
| 255 | Results | 23.888 | 94.857 | 98.680 | 387.0 | +22.808% |
| 255 | Shared | 3.086 | 94.857 | 81.186 | 318.4 | +1.037% |
| 1,023 | Legacy | 12.153 | 361.746 | 310.457 | 303.5 | +0.000% |
| 1,023 | Results | 347.247 | 348.803 | 579.447 | 566.4 | +86.644% |
| 1,023 | Shared | 12.378 | 348.803 | 300.233 | 293.5 | -3.293% |

## How to read the measurements

- **Legacy** is the existing Deathmatch board. **Results** replicates changed absolute
  integers. **Shared** sends confirmed signed operations. In all three modes the server
  decides who earns points and computes the authoritative totals.
- **Recorded fights** use the normal gameplay mods, without teams. Across 600 timed ticks
  we observed 0, 94 and 138 individual score changes at 16, 255 and 1,023 players.
  The smallest fight measures idle scoreboard overhead. It cannot establish the cost of a kill.
- **Bulk awards** use a separate movement recording with only Deathmatch loaded, a fixed
  roster, no combat and a high score limit. Every player gets ten points once per simulated
  second at tick offset 15. Five warmup and ten measured awards leave everyone at 150.
  Compare modes **within** a workload. Subtracting the two workloads would also measure
  removal of the other mods, combat and changes in movement.
- To send one group award, this branch adds [`AddPlayers`](deathmatch-results.md#shared-execution)
  to the shared evaluator. Sending 255 or 1,023 personal operations would exceed the existing
  128-operation frame limit and trigger absolute fallback. The new operation visits the
  player bindings for a public field after confirmed membership updates. It saves network
  bytes while the server still computes and verifies every row. It requires protocol 131
  and replay format 67. Ordinary fights use individual operations.
- The server simulated acknowledgements at 100 ms RTT. Traffic covers **all** outgoing
  frames, states, other payloads and estimated headers, including resend overhead.
  It is a projection at 60 Hz even when the server ran slower. The existing counter
  includes the warmup boundary (601 ticks). Rates use `wire × 8 × 60 / 601`.
  Timing and score audits cover the 600 ticks after warmup.
- Legacy carries player scores in character state subject to update selection. Public table
  modes send confirmed changes to every observer and include a periodic digest. A lower
  legacy byte count need not mean equally prompt updates for distant players.
  The run measures neither live delivery nor client rendering, join or repair latency.

## Comparability checks

A preliminary 255-player run failed the score and physics checks. The same simultaneous
joins left 776 commands pending in legacy and 521 in the table modes. Omitting the
255 initial zero writes changed which equipment commands fit under the 1,024-command
cap, shifting combat. The table run had only six changes against 94. Comparing those
timings would have rewarded a different match.

For audited fixed-roster playback only, both table modes issue the legacy zero writes
at tick zero. This aligns startup before timing. No additional writes pad the measured
window. All reported runs use this build. This measured version could still diverge on live
mass joins. The [subsequent fix](deathmatch-results.md#simultaneous-joins) removes
the benchmark workaround and applies the same scheduling rule during normal play.

The [server audit](../src/server/main.cpp) runs outside the tick timer. It applies
each confirmed batch to a separate view, compares it with the server rows and rejects
any operation fallback. For each timed tick it hashes occupied body IDs, player scores,
team totals, round, phase, winner fields and timers. It also samples the physics hash once
per second and checks every bulk score against the expected sequence. Sampling cannot
rule out intermediate physics differences. These are server-side comparisons. The
[client possession exception](deathmatch-results.md#observed-parity) still applies.

The runner rejects fake restarts and bot computation. Within each workload and size,
scores, change counts and sampled physics must match. Each mode must repeat its plan,
simulation hash and exact byte counts on both schedules. The two table modes also agree
on plan, simulation and state bytes. Legacy uses different simulation storage and can
produce a different plan. Its fighting plan, simulation hash and byte counts match
the archived reference at all three sizes.

## Reproduction

The measured source is [518bb914](https://github.com/erihyta/cinderbox/commit/518bb914).
The subsequent replay format guard and benchmark option parsing check are outside
the timing matrix.

Windows, Core i9-14900HX, Clang Release. Each process inherited normal scheduling
or used mask `0xFFFF` (the eight performance cores on this host). The runner checks
affinity, AC power and competing builds, tests and servers. One process ran at a time.
This does not control background OS work, clock speed or thermals.

The [runner](../scripts/bench_scoreboard.ps1) uses one binary, eight state workers,
three physics workers, mannequin players, seed 42 and spawn radius 15 m (25 m for
1,023). It reuses recorded inputs for all modes. Each process warms up for 300
ticks. Three matched blocks place each mode first, second and third once per
size, workload and schedule. Schedule order alternates. No timing outliers were removed.

From the repository root in PowerShell 7, set `$bin` to the release binary directory.
Use a fresh run directory for each new comparison. The runner records missing inputs
and resumes completed cases with matching hashes.

```powershell
$settings = @{
    Server = "$bin/cb_server.exe"
    Packages = "$bin/packages"
    Run = "build/score-three-aligned"
    AffinityMasks = @(0,65535)
}
./scripts/bench_scoreboard.ps1 @settings -Players 255,1023,16 -Workloads match -Blocks 1
./scripts/bench_scoreboard.ps1 @settings -Players 16,255,1023 -Blocks 3
```

This run used the existing `build/selection/inputs-N.cbr` files and also supplied
`-ExpectedRun build/selection/20261229-183154-702` for historical checks. Recordings
and individual logs are local. The [raw CSV](deathmatch-benchmarks.csv) includes
binary and recording hashes, order, timings, observed peak working set, exact traffic
counters and audit digests. Peak working set is polled every 250 ms and rounded to MiB.
The callback column covers Deathmatch mod work. It excludes later table processing,
networking and client work.
