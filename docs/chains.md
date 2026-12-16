# Connected production and recovery

See [bounded recovery](recovery.md) for the follow-up with server inputs,
changes of relevance and measured history costs.

**2026-12-16.** Use scheduling for frequently observed lines. Consider
calculation when reads are sparse and the simulation can repeat. For
propagating faults, correct the original checkpoint and replay if both
sides still have the history. Otherwise replace the affected connected
block and verify the result against the full authoritative hash.

## What runs

[Luau](../tests/rules/chains.luau) defines 2,000 copies of a five-node
line. The extractor supplies a hopper. A press and cutter compete for
its contents and send finished units to a warehouse. The press takes
two seconds and gets first choice. The cutter takes one second.
The processors stop during the first two seconds of every twelve, and
the extractor stops during the last three. Storage and transfer are
bounded. The lines share no resources with other copies.

The opt-in [compiler](../tests/rules/server.cpp) emits a 495-byte public
definition. The [runtime](../tests/rules/schedule.cpp) adds two generic
declarations and an ownership field.

* `rules.graph { copies = 2000, ticks = 60 }` declares repeated instances
  of a fixed graph with one shared step interval. A copy packs all node
  fields into one state. Node fields have globally unique names within
  the graph. A field's `node` identifies its owner for grouping.
* `rules.stage { when = {...}, apply = {...} }` reads the outputs of
  earlier stages. All writes within a stage read the same pre-stage
  values. Guards and writes across node fields define the links.
  Declaration order resolves competition. An error discards the entire
  advance. The older simultaneous jobs retain their original semantics.

Version 4 accepts 1–65,535 copies, 1–32 fields and 1–16 stages. This
experiment supports static lines with no external events during a step
or replay. Only test assertions and fault injection refer to this
particular production recipe. There is no Luau interpreter on the observer.

## Isolated execution comparison

[All 36 runs](chains-runs.csv) ended at `ba19b5119c71cf15`. Hashes
across every read agreed within each cadence. Of 5,400,000 extracted units,
2,998,000 became plates, 2,400,000 became strips and 2,000 remained in
process. The [driver](../tests/rules/test_chains.cpp) checks conservation
per line and compares against single-tick interpretation. Additional tests
exercise perturbed starting states, atomic rollback, a non-repeating ramp,
overflow and malformed definitions.

Each row gives medians of six separate processes. Total time sums elapsed
time inside 216,000 tick updates over one simulated hour at 60 Hz.
The read column is the median of the six slowest read ticks, one maximum
from each run. Hashing and test assertions are outside the timed updates.

| Read interval | Strategy | Total ms | Tick p99 µs | Slowest read µs | Line steps skipped |
|---|---|---:|---:|---:|---:|
| 60 seconds | Poll | 755.16 | 4.10 | 6.95 | 0 |
| 60 seconds | Scheduled | 544.36 | 3.00 | 8.15 | 0 |
| 60 seconds | Calculated | 296.47 | 0.10 | 6,964.70 | 2,880,000 |
| 1 second | Poll | 741.36 | 6.30 | 141.70 | 0 |
| 1 second | Scheduled | 515.21 | 5.20 | 100.60 | 0 |
| 1 second | Calculated | 545.46 | 145.45 | 760.60 | 0 |

Polling scans 2,000 line deadlines every tick. Scheduling staggers lines
across 60 buckets. Both process 7.2 million line steps. Calculation waits
for each full read. With minute reads it skips 40% of those steps but
concentrates the remaining work into 60 ticks. Those ticks are too rare
to show at p99. The single worst observed tick was 32.47 ms in scheduled
run 2. It was the only run exceeding 16.67 ms and the cause is unknown.

The calculation uses Brent's cycle detection on the state that can
influence future work. It compares field values exactly. It excludes only
unread counters that can gain nonnegative amounts. On a repeated state it
checks the projected counter deltas against their bounds before skipping
whole cycles. One call can interpret at most 4,096 boundaries. It returns
a budget error without committing if more are needed. The [independent
counter shortcut](factory.md) remains separate.

## Authoritative recovery

The [live test](../tests/rules/test_chains_live.cpp) starts with a scheduled
server and a calculating observer on two ENet hosts in one process.
The observer gets the definition and snapshot over loopback at tick 7,200.
Each trial restarts from that join. The observer reports a mismatch and
100 group hashes. Each group covers one node in 100 consecutive lines.
After selecting groups from that report, the server advances a scripted
number of simulated seconds and sends the new checkpoint and a repair.
This controls how far the fault can spread independently of network delay.

| Injected observer fault | Simulated seconds later | Divergent nodes at repair |
|---|---:|---|
| One extra raw unit | 0 | Extractor |
| One extra raw unit | 1 | Hopper |
| One extra raw unit | 3 | Cutter |
| One extra raw unit | 4 or 12 | Warehouse |
| Power cycle advanced nine seconds | 4 | Extractor, hopper, press, cutter |
| Power cycle advanced nine seconds | 5 | Extractor, press, warehouse |

Each of seven cases ran with three policies across ten clean and ten
impaired connections. The [420 trials](chains-recovery.csv) all matched
the server after recovery and after another simulated minute. Every patch
was also tested with its final byte missing, with no partial commit.

| Policy | Patch bytes | First repair succeeded | Full fallbacks |
|---|---:|---:|---:|
| Original group at current tick | 1,222 | 20/140 | 120 |
| Connected block at current tick | 3,226 | 140/140 | 0 |
| Original group at reported tick plus replay | 1,222 | 140/140 | 0 |

The first policy fixes only the original 100 extractors. Once the error
moved, whole-state verification rejected that patch and requested a full
baseline. The block policy covers all five nodes in the affected 100
lines. Replay repairs the retained divergent observer state at the report
tick using historical authoritative values, verifies that checkpoint,
advances to the current tick and verifies again. The test retains a
whole population on each side and replays all lines. Its smaller patch
costs memory and computation. No CPU comparison of repair policies was
made. The experiment covers one outstanding report and one affected line.

Each report costs 821 application bytes. A fallback adds a 21-byte request
and a 96,025-byte baseline including the header. The join includes the
definition. Two 21-byte checkpoints confirm the current and follow-up ticks
per trial. The [20 session totals](chains-sessions.csv) include ENet headers
and retransmission. The relay dropped 421 and duplicated 260 datagrams on
impaired links with 5 ms one-way latency, 0–2 ms jitter, 5% loss and 3%
duplication. The live test uses reliable ordered messages, a controlled
clock and one fully informed observer. It establishes no player limit.
The shipped protocol is unchanged.

## Reproduce

Windows, Intel Core i9-14900HX, Clang 22.1.5, optimized `clang-release`.
The [timing runner](../tools/factory_bench.ps1) rotates order, runs one
process at a time, warms up 3,600 ticks and waits 350 ms between runs.
Affinity mask 16 selected logical CPU 4. Adjust it for another host.
After [opt-in setup](server-declarations.md#reproduce), use a fresh CSV
path and reserve UDP ports 18724–18727.

```powershell
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build -R '^rule_chains' --output-on-failure
./tools/factory_bench.ps1 -Build $build -Chains -Rounds 6 -Affinity 16 -Output build/factory/chains.csv
foreach ($seed in 1..10) {
    $profiles = if ($seed % 2) { 'clean','loss' } else { 'loss','clean' }
    foreach ($profile in $profiles) {
        & "$build/bin/cb_chains_live.exe" "$build/tests/rules/chains.cbrules" $profile $seed
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        Start-Sleep -Milliseconds 350
    }
}
```
