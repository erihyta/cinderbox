# Bounded recovery with changing relevance

**Recommendation.** Start with connected-block replacement. It needed no
retained history and the least recovery CPU. Eight-second replay saved
42.3% of repair traffic and 9.6% of total application bytes compared with
block replacement. Its server history could be shared across observers
of the same public simulation. This experiment measured one observer.

## Workload

The [Luau graph](../tests/rules/dynamic.luau) defines 2,000 five-machine
lines arranged in 20 blocks of 100 lines. Power, connecting or disconnecting
the hopper, adding a resource and shipping products are confirmed inputs.
The graph accepts `rules.on` alongside ordered `rules.stage` jobs. At a
coincident tick, periodic stages run first. A dispatch applies two ordered
operations to the same shipped count. The client receives a 718-byte
definition. It never receives the random seed.

The [driver](../tests/rules/test_recovery.cpp) generates the same trace for
each policy using a server-only seeded generator. At 60 Hz it chooses 80
operations per simulated second with random ticks, lines and actions. One
extra random action targets the disputed line every second. One burst of
33 extra inputs per 128 seconds tests overflow. The server advances all
10,000 machines. The client receives only inputs for continuously visible
blocks and advances its own state from the last confirmed values.

Five blocks are visible at a time, covering 2,500 machines. Four rotate
through the map, shifting one block every 16 seconds. An entering block
gets current values and per-line sequences, including the effects of
hidden inputs. On exit the observer discards the block and clears any
associated replay state. Entry time identifies the new visibility period.
The server checks this identity before sending repair data. An obsolete
report gets a retirement acknowledgment without any state.

Every 16 seconds the harness offsets one observer production clock by
nine seconds. The server receives the resulting report after a controlled
delay. During the delay the same ordered stream continues. Each set of
eight scenarios covers delays of one, two, four, eight and twelve seconds,
then a four-second delay with log overflow, then two four-second delays
where the affected block leaves. It returns before delivery in one case
and after delivery in the other. Delays are simulated independently of
network latency. One report can be outstanding.

## Recovery policies

All rows use the same definition and layout. The fault changes a field
in the extractor group, which covers the 100 extractors in one block.

* **Full** replaces all 500 visible lines at the current checkpoint.
* **Original** compares the report's five node hashes against retained
  hashes and returns current values for the mismatched group. It retains
  13 checkpoints of node hashes covering the maximum 12-second delay.
  Recomputing all group hashes each second was expensive.
* **Block** returns all current fields and event sequences for 100 lines.
* **Replay 2 and Replay 8** retain a fixed ring of three or nine full
  server checkpoints spaced one second apart. A client retains one
  disputed block and room for 32 confirmed inputs per second of history.
  It patches the divergent checkpoint, verifies it and replays the ordered
  inputs, checking per-line sequence numbers and the final block hash.

Expired reports receive current block data directly. An invalid replay or
a current-group patch that misses propagated damage triggers a second
request for a block. All replacements are staged before committing. Tests
also reject duplicate and skipped input sequences, a stale reply, a short
patch and a journal with the last input missing. The test oracle compares
complete visible rows against the server outside the disputed interval.
It checks that hidden rows have been discarded. No oracle comparison
decides what bytes to send.

## Isolated comparison

The [50 timing runs](recovery-runs.csv) used ten traces, seeds 1001–1010.
Each run covers 1,280 simulated seconds, 104,010 external inputs and 80
reports. Twenty reports per run became obsolete. All policies converged
and matched the same trace and visibility digests for each seed. The
median observer received 26,545.5 individual inputs. Newly visible areas
received snapshots instead of historical inputs.

### Memory and CPU

Values are medians per run. History bytes count reserved backing storage,
excluding the ordinary simulated world, allocator bookkeeping and
temporary patch buffers. The server ring stores 136-byte runtime states,
including unused field capacity. The client reserves one 13,600-byte
block plus 12 bytes per input slot. Peak working set includes both sides,
the warm-up and the test harness in the same process.

| Policy | Server history B | Client history B | Peak KiB | Process CPU ms | Server recovery M cycles | Client recovery M cycles |
|---|---:|---:|---:|---:|---:|---:|
| Full | 0 | 0 | 6,604 | 265.625 | 2.30 | 5.59 |
| Original | 10,400 | 0 | 6,536 | 328.125 | 197.98 | 1.56 |
| Block | 0 | 0 | 6,512 | 250.000 | 0.40 | 0.80 |
| Replay 2 | 816,000 | 14,368 | 7,332 | 265.625 | 12.93 | 2.30 |
| Replay 8 | 2,448,000 | 16,672 | 8,944 | 265.625 | 19.74 | 4.15 |

Process CPU includes both simulations, serialization, the input generator
and validation. Windows process times were quantized to 15.625 ms here.
Small differences in that column are inconclusive. Windows thread cycle
counters isolate history maintenance, report generation, reply selection,
patch construction, validation, replay and fallback. These include timer
overhead. Normal frame generation, routine block hashes, visibility checks
and socket waits are outside those sections. The CSV also records elapsed
times within the recovery sections in `server_ms` and `client_ms`.
Cycle counts are machine-specific and recorded as zero outside Windows.

### Application traffic

Medians in bytes per run include retries and retirement acknowledgments.
Total includes both directions, the definition and all ordinary frames.
The ordinary stream cost a median 909,278.5 bytes, including 550,000 bytes
of entry snapshots alone. Each median uses its own per-run totals.

| Policy | Repair up B | Repair down B | Repair total B | All traffic B |
|---|---:|---:|---:|---:|
| Full | 720 | 1,321,120 | 1,321,840 | 2,231,118.5 |
| Original | 4,082 | 152,632 | 156,714 | 1,066,152 |
| Block | 720 | 265,120 | 265,840 | 1,175,118.5 |
| Replay 2 | 3,920 | 201,140 | 205,060 | 1,114,338.5 |
| Replay 8 | 4,010 | 149,310 | 153,320 | 1,062,598.5 |

Across the 600 still-relevant reports per policy, original-group
correction required 187 additional requests. Block and full replacements
always succeeded directly. Two-second replay completed 200 historical
repairs and served 400 expired reports with current blocks. Eight-second
replay completed 400 historical repairs, served 100 expired reports with
blocks and retried 100 after journal overflow. Those same 100 bursts
also overflowed the short log but had already aged out by delivery.
The short and long windows replayed medians of 148 and 751.5 inputs per
run respectively.

## Live ENet comparison

The [30 socket runs](recovery-net-runs.csv) used the same driver and
serialized messages over the [loopback relay](../tests/rules/chain_link.h).
Each session covered one 128-second scenario set. Each policy used three
clean and three impaired traces, seeds 1001–1003. The impaired relay added
5 ms one way, 0–2 ms jitter, 5% loss and 3% duplication with reordering
allowed. It dropped 255 and duplicated 158 datagrams in aggregate.
All sessions converged. The table gives median total UDP payload bytes
in both directions, including ENet overhead, handshake and retransmission,
up to convergence. Relay-created copies and IP/UDP headers are excluded.

| Policy | Clean B | Impaired B |
|---|---:|---:|
| Full | 252,330 | 285,026 |
| Original | 133,338 | 144,029 |
| Block | 143,922 | 158,324 |
| Replay 2 | 137,592 | 146,254 |
| Replay 8 | 132,206 | 142,061 |

These are small, matched samples. Socket runs use reliable ordered
delivery with scripted progression in one process. The timing comparison
uses the same serialized data in memory. The 128- and 1,280-second totals
cover different durations. The test applies frequent injected faults,
visibility changes at whole-block granularity and a fixed line layout.
It establishes neither a player limit nor a default history duration for
the shipped game. With fewer faults, maintaining history continuously
would buy fewer saved bytes. Measure entry traffic in a multiplayer scene
before optimizing another repair path.

## Reproduce

Windows, Core i9-14900HX, Clang 22.1.5, optimized `clang-release`. The
[runner](../tools/recovery_bench.ps1) starts one foreground process per
trace and policy, checks for competing builds or test processes, rotates
policy order, verifies matching traces and waits 350 ms between processes.
Each offline process warms up for 128 simulated seconds on a disposable
world. Both matrices used logical CPU 4, mask 16. Adjust for the host.
Use fresh output paths after [opt-in setup](server-declarations.md#reproduce)
and reserve UDP ports 18728–18731.

```powershell
$build = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release"
ctest --test-dir $build -R '^rule_recovery' --output-on-failure
./tools/recovery_bench.ps1 -Build $build -Output build/factory/recovery.csv -Affinity 16 -Rounds 10
./tools/recovery_bench.ps1 -Build $build -Output build/factory/recovery-net.csv -Affinity 16 -Rounds 3 -Network
```
