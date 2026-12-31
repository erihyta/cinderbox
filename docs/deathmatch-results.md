# Deathmatch score delivery

Choose one mode on the server. All use the same HUD.

| Mode | Server option | Score delivery |
|---|---|---|
| [Original](deathmatch-baseline.md) | Default | Simulation board writes |
| Replicated results | `--mod-option deathmatch.score_results=1` | Absolute values for changed rows |
| Shared operations | `--mod-option deathmatch.score_shared=1` | Confirmed signed additions and field resets |
| [Atomic presentation](atomic-scoreboard.md) | `--mod-option deathmatch.score_atomic=1` | Absolute scores, kills and deaths in one confirmed frame |
| [Single copy](single-scoreboard.md) | `--mod-option deathmatch.score_single=1` | Atomic delivery without duplicate hybrid combat counter updates |

Single takes precedence over atomic, then shared and results. Add
`--mod-option deathmatch.score_shadow=1` to check the [independent totals](deathmatch-shadow.md)
every server tick in any mode.

## Authority and presentation

In the four table modes, [Deathmatch](../server_mods/deathmatch/deathmatch.cpp) owns player and team integer tables.
The server applies accepted changes, checks limits and chooses winners from those tables.
Combat, round decisions, timers and the HUD scene keep their existing roles. No client
infers scores from kills. All four table modes omit score and team score SetField commands.
The named fields remain in the schema for the HUD. Their raw simulation values stay zero.
Other mods that read those simulation slots directly would see zero in these modes.

1. The mod publishes absolute values with `Context::PublishInteger`. A shared entity
   integer binds to a participant and a global integer binds to the whole match.
   Player rows carry a generation and the currently possessed body ID. Private and
   owner-only fields are ineligible.
2. A reliable welcome includes all current rows at the simulation snapshot tick.
   After each step the server resolves body changes and departures, coalesces writes
   and sends changed rows or confirmed operations in that tick's frame. A zero body retires a row.
   The first frame after the snapshot covers the tick starting at that snapshot.
3. Clients replace the view on welcome and apply changes in confirmed frame order.
   Retransmissions and gaps use the existing acknowledgement and frame history.
   [CaptureFrame](../src/present/capture.cpp) projects these values into the normal
   HUD fields on the matching bodies and global board. Prediction cannot award points.
4. Replays start empty at tick zero and record the same changes. Seeking restores
   the table with each simulation keyframe. Recorded views contain projected values.

The [view](../src/sim/integer_results.h) and each batch are bounded to 4,096 rows since protocol 132.
An empty batch adds no row data. The count costs two bytes, a player costs 16 and a
global costs eight. A kill changing one player and one team adds 26 bytes. A baseline
with 1,023 players and four teams adds 16,402 bytes for scores alone or 49,138 bytes with the two combat columns. These are codec sizes. Transport,
repeat sends, compression elsewhere and unchanged board slots affect actual traffic.

## Simultaneous joins

The server schedules up to 1,024 simulation commands per frame. During a burst
of joins, the original scoreboard consumes one position for each new player's
zero score. Removing those writes freed slots for other mods. At 255 simultaneous
joins it moved equipment into earlier ticks and changed the outcome of the fight.

Deathmatch now calls `ReserveBoardWrite` at each point where a table publication
or automatic possession binding replaces a legacy board command. The [server
queue](../src/server/mod_api.cpp) charges the same position, including when it
must carry over to another tick. A reservation never becomes a simulation
command, packet or replay entry. It preserves the old throughput limit during
bursts. New tables with no legacy write need no reservation. Initial team
baselines, for example, consume none. The audit no longer inserts zero writes.

`net_deathmatch_mass_join` ran 255 simultaneous joins through the ordinary server
path without playback or audit options. The test failed on physics before the
fix. Afterward, all 12 initial ticks matched for physics and for every non-score
command in order. Legacy recorded 255 score writes and each table mode recorded
zero. `net_command_reservation` checks that a queued reservation still occupies
the correct position when a burst spans multiple frames.

A default-schedule rerun of the [recorded fights](deathmatch-benchmarks.md)
confirmed the same score history and sampled physics in all three modes.
At 255 players they left 776 commands pending after the first tick and recorded
94 timed score changes. At 1,023 players they left 6,152 pending and recorded
138 changes. Legacy still matched the archived reference. At 1,023 the table
modes each used 38,593 fewer estimated bytes than in the original benchmark,
with a changed state selection plan. This was a correctness rerun, one run
per mode and size. The original timing tables remain historical.

## Shared execution

The mod calls `ShareIntegerAdd` for each accepted personal or team change and
`ShareIntegerReset` once for the player field and once for each of the four global
team fields on round reset. It still publishes authoritative totals on the server.
The engine runs the [same evaluator](../src/sim/integer_results.h) used by the client
and replay, then compares every row with those totals. A disagreement or more than 128
operations in one tick falls back to the authoritative absolute changes for that tick.
The server counts these fallbacks in `operationFallbacks`.

Bindings apply first, then operations in server order. A personal addition names
the slot, generation and field. A global addition names its field. The evaluator
checks membership and uses the same signed 32-bit checked addition as the server table.
A player reset clears only the specified shared field across the current roster.
The [bulk benchmark](deathmatch-benchmarks.md) also uses `ShareIntegerAddPlayers`.
One signed addition applies to all current player bindings for a public integer
field after that frame's membership changes. It excludes globals and other fields.
The server still publishes and verifies each resulting total. Ordinary Deathmatch
continues to award individual points.

A failed operation discards the whole operation batch. On a client with a corrupt
operand, the next mismatch requests authoritative repair. Confirmed frames apply once
even if repeated on the network. Predictions never run score operations.

A pair of +1 additions with small field tags and a one-byte generation takes 10
bytes in the codec test. Encoded sizes depend on field numbers, generations and
amounts. The server also performs an extra evaluation and comparison. A smaller
payload alone does not establish a higher player limit.

## Independent value verification and repair

Sequence numbers alone miss an incorrect total stored under a valid key. Once the
server has published results, it includes an eight-byte digest in a confirmed frame
once per simulated second, even if no rows changed. Both peers recompute the digest
over the tick, row count and ordered keys, generations, body IDs and signed values.
This check is independent of physics and prediction. The digest detects divergence
from the server's public view. A scoring mistake already present on the server
needs separate checks such as the server-side shadow.

Only the affected client requests a fresh public integer view. The server checks
that the requested checkpoint was sent on the current connection and is still in
history. It answers at most once per client per second. By default a reliable request costs
five bytes. The reliable reply carries the request checkpoint, the current tick,
a digest and all public rows. It costs 83 bytes for two players and four teams,
or 16,419 bytes for 1,023 players and four teams in the score-only modes. Atomic repair at 1,023 players costs 49,155 bytes before transport overhead.
A repair never runs scoring logic or resets the world.

[Selective repair](selective-repair.md) is an independent server option for
any public integer mode. Add `--selective-repair` to try correcting individual
values at the failed checkpoint. Ambiguous requests fall back to the full
baseline. It requires matching protocol 133 binaries.

[ResultRepair](../src/client/result_repair.h) accepts a complete, validated baseline
only for the outstanding checkpoint. An early reply waits for its tick. For a late
reply, the client reapplies confirmed changes newer than the baseline before swapping
in the repaired view. While waiting, it retains at most 8,192 changed rows and operations combined. Overflow
discards that attempt and the next mismatch starts a fresh one. A persistent mismatch
retries after three simulated seconds. A fresh welcome or matching checkpoint cancels
pending work. The live stats expose `result_checks`, `result_mismatches` and
`result_repairs`. Replays keep the original authoritative changes and omit live
verification traffic.

## Checks

Run the following against a release build with the network tests.

```sh
ctest --test-dir <build> -R '^net_(integer_results|integer_operations|operation_fallback|result_repair|deathmatch.*|protocol)$' --output-on-failure
```

- `net_deathmatch_results` compares ten scripted checkpoints for all three modes
  over both hybrid and inputs networking. In shared mode the recorded changes
  include six additions and five resets. No absolute score rows accompany them
  in this match. The server reports zero operation fallbacks.
  It compares the server and live client presentation fields, checks each replay tick
  against its recorded server view and seeks backwards through the checkpoints.
  It also checks same-tick and delayed replacement on both a kill and a fall.
- `net_deathmatch_recovery` drops all traffic during two awards, duplicates packets
  during recovery and reconnects a player who missed a penalty. The returning player
  keeps the same body, replaces a deliberately corrupted team total and applies
  a subsequent penalty correctly in all three modes.
- `net_deathmatch_repair` changes an actual client's player score from 1 to 777
  and another client's team score from 1 to -99 while keeping the correct row
  identities and frame sequence. In both network models it checks the visible
  error, the affected client's repair, the next successful checkpoint, the other
  client's unchanged view and the absence of new scoring or world snapshots.
  Both table modes support this targeted repair. In a separate shared case it
  forces a client-side overflow, waits for repair and checks the next award.
- `net_result_repair` covers invalid digests, stale replies, early and delayed
  delivery, subsequent awards, slot replacement, bounded history and an empty view.
- `net_integer_operations` covers atomic application, overflow, stale generations,
  resets, malformed data and replaying a post-baseline addition exactly once.
  `net_operation_fallback` supplies a deliberately wrong server operation and
  verifies that only the correct absolute total reaches the client.
- `net_integer_results` checks sizes, truncated and malformed data, invalid bindings,
  stale generations and atomic rejection of a bad batch.

### Observed parity

In a fixed 120-tick run, both table modes agreed on every tick. All three agreed
on 119 ticks. At tick index 15 the legacy player changed bodies and the new body
lacked a score binding until the next tick. Both table modes retained the score of 2.
All other compared fields matched on that tick. The test explicitly checks this
exception. The control remains unchanged.

In local release tests, both table modes returned the deliberately wrong scores
to 1 in 59 to 62 server ticks at 60 Hz. Each injection followed a good checkpoint.
The packet blackout and reconnect test runs separately from these timing observations.

These are headless checks at the presentation boundary. Hybrid character snapshots
and confirmed frames can arrive at different times. The tests wait for both to catch
up. They do not establish identical visual timing or measure full-match bandwidth.
A wrong value may be visible until a checkpoint and the repair round trip complete.
The [isolated three-way comparison](deathmatch-benchmarks.md) covers server ticks
and estimated traffic for recorded fights and synthetic group awards. The
[rendered comparison](deathmatch-rendered.md) covers the actual Godot score list
in recorded fights and local hybrid sessions. [Rendered delivery traces](score-delivery.md)
measure how long a bad value stays visible under delay and loss, and how often the
point appears before the kill.
