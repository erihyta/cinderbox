# 10,000-machine production comparison

For live delivery, packet loss and correction see the [ENet follow-up](factory-live.md).

**Recommendation.** Calculate production on demand for independent counters
whose rules permit it. Schedule work when individual completions matter, or
when a large, synchronized read makes the worst ticks more important than
total time. Keep polling as a reference. All 72 isolated runs agreed on
27 million units, the mid-run join and the final state.

## Results

Windows, Intel Core i9-14900HX, Clang 22.1.5, `clang-release`
(`RelWithDebInfo`, optimized). Each row is the median of six separate
one-hour simulations at 60 Hz. The [raw CSV](factory-runs.csv) contains
both batches and all outliers. Server and observer are separate headless
processes run at different times.

**Time spent inside timed ticks for the whole simulated hour, in milliseconds.**
Each read asks for all 10,000 machines. Smaller is better.

| Read interval | Strategy | Server | Observer | Server speedup over polling |
|---|---|---:|---:|---:|
| 60 seconds | Poll every tick | 1,834.08 | 1,819.00 | 1.00× |
| 60 seconds | Scheduled | 817.43 | 795.75 | 2.24× |
| 60 seconds | Calculated | 56.58 | 54.81 | 32.42× |
| 1 second | Poll every tick | 1,804.56 | 1,820.10 | 1.00× |
| 1 second | Scheduled | 814.62 | 808.50 | 2.22× |
| 1 second | Calculated | 229.79 | 230.72 | 7.85× |

**Tick costs in microseconds.** Percentiles are computed within each run
before taking the median across runs. Sub-resolution samples can read zero.

| Read interval | Strategy | Server mean | Server p50 | Server p95 | Server p99 | Observer p99 |
|---|---|---:|---:|---:|---:|---:|
| 60 seconds | Poll | 8.49 | 7.90 | 10.90 | 11.85 | 11.80 |
| 60 seconds | Scheduled | 3.78 | 3.40 | 6.30 | 6.70 | 6.60 |
| 60 seconds | Calculated | 0.26 | 0.00 | 3.05 | 3.35 | 3.20 |
| 1 second | Poll | 8.35 | 7.65 | 10.65 | 19.15 | 19.45 |
| 1 second | Scheduled | 3.77 | 3.20 | 6.10 | 13.15 | 12.60 |
| 1 second | Calculated | 1.06 | 0.00 | 3.20 | 46.95 | 47.00 |

The frequent reads move the calculation cost onto one tick in 60.
Calculation used 28.2% of scheduling's total server time in this case,
but server p99 rose from 13.15 to 46.95 µs. With minute reads the periodic
work is too rare to show up at p99. The median of each run's slowest server
read was 87.55 µs calculated versus 25.35 µs scheduled at that cadence.

Nine of 72 runs had at least one tick above the 16.67 ms budget. The largest
was 97.38 ms in the second batch's first scheduled run. The first batch
also had a 96.61 ms polling tick. The data cannot separate OS scheduling,
clock changes and unrelated host activity. A percentile is no guarantee
about the worst tick. These are costs of an isolated system within a game,
with no physics, character simulation, rendering or sockets.

## Workload

The [Luau module](../tests/rules/factory.luau) declares one unit per second
while powered with a 40-unit output buffer. Dispatch transfers stored units
to a shipped counter. Count both for total production. Three groups exercise
different behavior over 216,000 ticks.

| Machines | Conditions | Units produced |
|---:|---|---:|
| 5,000 | Dispatch every 30 s, always powered | 18,000,000 |
| 2,500 | Dispatch every 120 s, stop when full | 3,000,000 |
| 2,500 | Dispatch every 30 s, power off for 10 s in every 30 | 6,000,000 |

Machines are independent. Production phases are staggered by ID modulo
60 ticks. The driver supplies confirmed events to groups of 100, offset by
six ticks per group. Production runs before events at the same tick.
Every run also reads the full population for a join at tick 108,017.

* **Polling** checks a contiguous array of 10,000 due ticks every tick,
  or 2.16 billion checks. Only due machines enter the interpreter.
* **Scheduled** uses 60 fixed buckets of IDs and calls the same interpreter
  for 36 million due machines, including blocked machines.
* **Calculated** evaluates elapsed periods at external events and reads.
  This takes 2,175,100 evaluations for minute reads and 37,575,100 for
  second reads. The [runtime](../tests/rules/schedule.cpp) accepts one
  periodic positive literal increment. Only strict upper bounds may read
  the changing field. Other conditions must stay constant between events.
  The runtime counts successful increments using the guard before each
  change, checks bounds with 64-bit arithmetic and rejects unsupported
  rules. It does not approximate dependencies between machines.

## Memory, traffic and recovery

| Strategy | Population bytes | Peak server KiB | Peak observer KiB | Encode join µs | Restore join µs |
|---|---:|---:|---:|---:|---:|
| Poll | 1,400,120 | 9,932 | 11,128 | 716.95 | 517.05 |
| Scheduled | 1,412,200 | 9,856 | 11,044 | 739.45 | 502.75 |
| Calculated | 1,360,120 | 9,840 | 11,032 | 695.55 | 505.55 |

Population bytes count the object, machine states and allocated vector
capacity. Peak working sets are maxima including the harness, samples,
replay data and temporary buffers. Join times are medians across both
cadences, measured separately from normal ticks.

All strategies used the same 152-byte public definition. The 15,651 group
events each carry tick, sequence, group and action in 10 bytes. That is
156,510 application bytes per full observer per simulated hour, about
43.5 B/s. One join costs 280,012 bytes before the definition, with a
12-byte header and a 28-byte snapshot per machine. Here a single join
costs more than an hour of updates.

The fixture assumes a known dense layout, group membership and a confirmed
clock. A server run encodes events. An observer run consumes the equivalent
pre-encoded stream and restores a snapshot generated locally at the join.
There is no packet delivery, clock synchronization, retransmission,
transport overhead or fan-out measurement. The test establishes no player
limit and makes no claim about a replicated-results implementation.

## Checks and reproduction

The [driver](../tests/rules/test_factory.cpp) checks all 200 machines on
every tick for 7,500 ticks against single-step interpretation, including a
fresh join and a truncated snapshot. Full runs hash every affected group
after an event and all states on reads. The two read cadences have different
observation histories. Within each cadence all digests matched. Across both
cadences the join hash was `431849237b4d39de` and the final hash was
`fd8e7b5c901af06d`.

The [runner](../tools/factory_bench.ps1) starts one process at a time,
checks for competing project builds and tests, rotates strategy order and
waits 350 ms between runs. Each process warms a disposable population for
1,200 ticks. Both batches used logical CPU 4 (mask 16), verified in every
child. The script restores the original mask. Check CPU numbering on
another machine or omit `-Affinity` for default scheduling.

After the [opt-in build setup](server-declarations.md#reproduce), use
PowerShell from the repository root with fresh output paths.

```powershell
cmake --build --preset clang-release --target cb_factory
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build -R '^rule_factory$' --output-on-failure
./tools/factory_bench.ps1 -Build $build -Output build/factory/full.csv -Rounds 3 -Affinity 16
./tools/factory_bench.ps1 -Build $build -Output build/factory/repeat.csv -Rounds 3 -Affinity 16
```

`work_ms` sums elapsed time inside tick updates, event handling and reads.
`cpu_ms` measures process CPU over the simulation loop, including the timer,
validation hashes and join work. The additional validation cost grows with
read frequency. Use `work_ms` for the strategy comparison. The CSV's
`visits` column counts polling checks, scheduled calls or calculated reads
respectively. These operations have different costs.
