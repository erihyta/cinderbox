# Rendered Deathmatch score delivery

**Keep legacy as the default.** Both table modes displayed points earlier. Most of
that lead vanished once we required the kill and death columns to agree with the
same server state. All three modes briefly mixed different simulation ticks in
one list. The [previous live discrepancy](deathmatch-rendered.md#what-the-client-saw)
was reproducible down to the displayed rows and their order.

## Time from server award to drawn HUD

Windows Clang Release, Godot 4.8 stable, Vulkan Forward+, RTX 4070 Laptop GPU,
December 30, 2026. [Individual runs and all award timings](score-delivery.csv).
Each cell gives **median / p95** in ms for the first draw showing the new score.
There are 30 awards per cell, ten per session across three relay seeds. The p95
is the 29th sorted value. Awards within one session share network conditions.

| Impairment per direction | Legacy | Replicated results | Shared operations |
|---|---:|---:|---:|
| Clean relay | 125 / 148 | 65 / 86 | 48 / 85 |
| 75 ms | 228 / 267 | 140 / 195 | 141 / 161 |
| 5% loss | 127 / 174 | 60 / 94 | 52 / 78 |
| 75 ms + 0–10 ms jitter + 5% loss | 246 / 276 | 145 / 220 | 146 / 184 |

All 360 awards appeared in order. In 119 of 120 awards in **each** table mode
the point appeared before the corresponding kill. This happened zero times in
legacy. Here are the median ms until the first draw matching **all 16 players'
scores, kills and deaths** at the award tick, matched by player identity.

| Link | Legacy | Replicated results | Shared operations |
|---|---:|---:|---:|
| Clean relay | 125 | 110 | 98 |
| Delay | 228 | 204 | 212 |
| Loss | 127 | 112 | 109 |
| Combined | 246 | 239 | 233 |

Under combined impairment the point arrived about 100 ms earlier through either
table path. The complete board gained only 7–14 ms. Three runs per cell give
little basis to rank the table modes. These are 16-player delivery measurements.
See the [crowd benchmarks](deathmatch-benchmarks.md) for server capacity costs.

## Authoritative correction

After point six we changed the real client's stored score from 6 to 777, leaving
all other fields and the server untouched. The test targets five physics ticks
after the next multiple of 60 to put the fault near the start of a verification
interval. The next award is 4.5 seconds after point six. In all
36 sessions the actual label showed **6 → 777 → 6** before the server awarded
point seven. Every final board matched all authoritative rows.

Time the wrong number was drawn, in ms, **minimum–maximum** of three injections
per cell, measured from the first bad draw to the first correct draw.

| Link | Legacy | Replicated results | Shared operations |
|---|---:|---:|---:|
| Clean relay | 27–40 | 892–906 | 875–921 |
| Delay | 14–46 | 1,054–1,105 | 996–1,072 |
| Loss | 12–18 | 875–908 | 886–930 |
| Combined | 12–60 | 1,035–1,069 | 1,051–1,077 |

- **Legacy** re-applied authoritative character state to the remote scorer's
  blackboard. Frequent state updates make this quick here. No digest check or
  repair request ran. A cached state can be re-applied even before a new packet
  arrives. These times do not promise similar recovery for distant players.
- **Table modes** had one independent digest mismatch and one successful
  authoritative repair per injection, including under loss. Each shared client
  applied all ten operations. The [one-second verification cadence](deathmatch-results.md#independent-value-verification-and-repair)
  accounts for much of the delay. Fault timing was deliberately unfavorable.
  The observed ranges are neither average random-fault times nor upper bounds.

Across all 57 sessions there was one welcome each, 1,805 physics checksum
comparisons, zero desyncs, zero operation failures and no unplanned repairs.

## The archived live snapshot

The [original live block 1 legacy sample](deathmatch-rendered.csv) had 49 points,
49 kills and 50 deaths at confirmed tick 1182. Its log recorded a welcome at
tick 27. Three new hosted starts joined at tick 28. Holding the welcome at tick
27 reproduced the exact archived labels, sort order, viewport flags and
confirmed tick in legacy. The following is the trace from that reproduction.
Ticks on the HUD side are the reported confirmed physics tick.

| Source | Tick | Points | Kills | Deaths | Change |
|---|---:|---:|---:|---:|---|
| Server | 1174 | 49 | 49 | 49 | Before the encounter |
| Server | 1185 | 49 | 50 | 50 | fake 7 kills 4 → 5 and Observer deaths 2 → 3 |
| Server | 1186 | 50 | 50 | 50 | fake 7 score 4 → 5 |
| Legacy HUD | 1182 | 49 | 49 | 50 | Only Observer updated, exact archived rows |
| Legacy HUD | 1186 | 50 | 50 | 50 | fake 7 caught up 62.188 ms later |

The server trace for that encounter matched in all three modes. Results showed
50/49/50 at confirmed tick 1182 and shared showed it at 1183. Both had 50/50/50
at 1186, after 58.070 and 50.764 ms respectively. Moving the welcome to tick 28
changed the fight. In that fight fake 12 killed Observer at tick 1155. A fixed wall-time
screenshot from a fresh match is a poor test of equality between modes.

[Combat](../server_mods/combat/combat.cpp) records both sides of this kill in
one tick. [Deathmatch](../server_mods/deathmatch/deathmatch.cpp) consumes
`combat.killed` on the next tick. This explains a one-tick lead for **kills
over points on the server**. The separate **death ahead of kill on the HUD**
comes from [hybrid presentation](../src/sim/hybrid_session.cpp). `Reconcile`
takes the newest state for the local character. `PlaceOthers` waits until
physics reaches the state for remote characters. [Frame capture](../src/present/capture.cpp)
also overlays accepted table values independently. A single HUD draw can
therefore combine three different times without losing an award.

We observed 81 temporary kill/death total differences in 21 live fights,
including at least one in every session. All closed before capture ended.
The 12 relay fights had 23 episodes on clean links (longest 86 ms) and 26
on combined links (longest 159 ms). The nine direct startup tests had 32.
Authoritative kills and deaths matched at every changed tick in these traces.
Falls and self-kills can legitimately break that equality in other matches.

**[Follow-up experiment](atomic-scoreboard.md).** Publish related public counters at a common confirmed
tick, independent of character prediction. Compare the complete-board time,
repair latency and bytes against these controls before adopting it. Keep game
rules and grouping on the server. A generic client should never infer that a
death implies a kill or a point.

## Reproduction

From the repository root on Windows, use an existing Release build with tests,
Godot enabled, matching installed template_debug extensions, the imported Godot
project and published packages. Set `$build` to the build directory and
`$godot` to the engine executable. Use fresh run directories and Python 3.11+.

```powershell
cmake --build $build --target cb_score_server cb_score_peer cb_netsim
$bin = "$build/bin"
python scripts/score_delivery.py --bin $bin --godot $godot --run build/delivery-matrix --modes legacy results shared
python scripts/score_delivery.py --bin $bin --godot $godot --run build/delivery-fight --scenarios fight --profiles clean combined --seeds 42 43 --modes legacy results shared
python scripts/score_delivery.py --bin $bin --godot $godot --run build/delivery-host --scenarios host --profiles clean --modes legacy --seeds 1 2 3
python scripts/score_delivery.py --bin $bin --godot $godot --run build/delivery-join --scenarios join --profiles clean --seeds 27 28 --modes legacy results shared
python -B scripts/summarize_score_delivery.py build/delivery-matrix build/delivery-fight build/delivery-host build/delivery-join --out build/delivery.csv
```

- The [runner](../scripts/score_delivery.py) uses a private copy of the viewer,
  a [test server](../tests/score_delivery_server.h) and a [test peer](../tests/score_delivery_peer.h).
  Both native targets are excluded from regular builds. The tests run one at a
  time with mode order rotated per seed. The real observer is stationary with
  the list open at 1600 × 900, VSync off and dummy audio. All runs use 15
  mannequins, seed 42, 3 m radius, 100 ms artificial player RTT, 20 health and
  a 100-kill limit.
- Scripted runs enable combat and Deathmatch. The driver sends lethal
  `combat.damage` from fake 1 to fake 2 through 11, beginning two seconds
  after join and spaced 30 ticks apart except for the quiet interval. Live
  fights use the normal mods and `--fake-fight` without injection.
- The relay runs cap rendering at 120 FPS. Seeds 42–44 control the UDP relay.
  Loss and uniform extra jitter apply independently in each direction.
  `dropsAtLastReport` is the last periodic count. All loss sessions dropped
  packets. Final reported scripted RTTs were 27–37 ms clean, 192–196 ms with
  delay, 28–38 ms under loss and 201–213 ms combined. Direct runs are uncapped.
  For host runs the seed identifies a repetition. For join runs it sets the
  requested welcome tick by holding simulation time during the handshake.
- The tick observer timestamps the committed server values before frame and
  state transmission. The [Godot probe](../godot/autoplay.gd) reads visible
  labels at `frame_post_draw` and logs changes. Both use the same host wall
  clock for delivery times, with roughly millisecond resolution. Durations
  between draws use Godot's monotonic clock. This includes scheduling and
  rendering through that callback, excluding monitor scanout. Instrumentation
  adds overhead. Use the [untraced runs](deathmatch-rendered.md) for frame cost.
- The [reducer](../scripts/summarize_score_delivery.py) checks the award order,
  displayed correction, final rows, counters and server changes. It records
  full-list matches against the archived snapshot and counts closed and open
  live gaps separately. The precise frames and gap lengths can vary on reruns.
  Logs and final screenshots stay in the run directories.
