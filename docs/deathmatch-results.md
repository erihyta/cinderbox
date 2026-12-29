# Deathmatch replicated results

Use `--mod-option deathmatch.score_results=1` on the server. The default is still
the [original scoreboard](deathmatch-baseline.md). Add `--mod-option deathmatch.score_shadow=1`
to check the [independent totals](deathmatch-shadow.md) every server tick with either delivery path.

## Authority and presentation

[Deathmatch](../server_mods/deathmatch/deathmatch.cpp) owns player and team integer tables.
The server applies accepted changes, checks limits and chooses winners from those tables.
Combat, round decisions, timers and the HUD scene keep their existing roles. No client
infers scores from kills. The result path omits score and team score SetField commands.
The named fields remain in the schema for the HUD. Their raw simulation values stay zero.
Other mods that read those simulation slots directly would see zero in this mode.

1. The mod publishes absolute values with `Context::PublishInteger`. A shared entity
   integer binds to a participant and a global integer binds to the whole match.
   Player rows carry a generation and the currently possessed body ID. Private and
   owner-only fields are ineligible.
2. A reliable welcome includes all current rows at the simulation snapshot tick.
   After each step the server resolves body changes and departures, coalesces writes
   and includes only changed rows in that tick's frame. A zero body retires a row.
   The first frame after the snapshot covers the tick starting at that snapshot.
3. Clients replace the view on welcome and apply changes in confirmed frame order.
   Retransmissions and gaps use the existing acknowledgement and frame history.
   [CaptureFrame](../src/present/capture.cpp) projects these values into the normal
   HUD fields on the matching bodies and global board. Prediction cannot award points.
4. Replays start empty at tick zero and record the same changes. Seeking restores
   the table with each simulation keyframe. Recorded views contain projected values.

The [view](../src/sim/integer_results.h) and each batch are bounded to 2,048 rows.
An empty batch adds no row data. The count costs two bytes, a player costs 16 and a
global costs eight. A kill changing one player and one team adds 26 bytes. A baseline
with 1,023 players and four teams adds 16,402 bytes. These are codec sizes. Transport,
repeat sends, compression elsewhere and unchanged board slots affect actual traffic.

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
history. It answers at most once per client per second. A reliable request costs
five bytes. The reliable reply carries the request checkpoint, the current tick,
a digest and all public rows. It costs 83 bytes for two players and four teams,
or 16,419 bytes for 1,023 players and four teams, before transport overhead.
A repair never runs scoring logic or resets the world.

[ResultRepair](../src/client/result_repair.h) accepts a complete, validated baseline
only for the outstanding checkpoint. An early reply waits for its tick. For a late
reply, the client reapplies confirmed changes newer than the baseline before swapping
in the repaired view. While waiting, it retains at most 4,096 changed rows. Overflow
discards that attempt and the next mismatch starts a fresh one. A persistent mismatch
retries after three simulated seconds. A fresh welcome or matching checkpoint cancels
pending work. The live stats expose `result_checks`, `result_mismatches` and
`result_repairs`. Replays keep the original authoritative changes and omit live
verification traffic.

## Checks

Run the following against a release build with the network tests.

```sh
ctest --test-dir <build> -R '^net_(integer_results|result_repair|deathmatch.*|protocol)$' --output-on-failure
```

- `net_deathmatch_results` compares ten scripted checkpoints in the original hybrid
  game, the result-only hybrid game and the inputs game with results and shadow enabled.
  It compares the server and live client presentation fields, checks each replay tick
  against its recorded server view and seeks backwards through the checkpoints.
  It also checks same-tick and delayed replacement on both a kill and a fall.
- `net_deathmatch_recovery` drops all traffic during two awards, duplicates packets
  during recovery and reconnects a player who missed a penalty. The returning player
  keeps the same body and receives the new player and team totals.
- `net_deathmatch_repair` changes an actual client's player score from 1 to 777
  and another client's team score from 1 to -99 while keeping the correct row
  identities and frame sequence. In both network models it checks the visible
  error, the affected client's repair, the next successful checkpoint, the other
  client's unchanged view and the absence of new scoring or world snapshots.
- `net_result_repair` covers invalid digests, stale replies, early and delayed
  delivery, subsequent awards, slot replacement, bounded history and an empty view.
- `net_integer_results` checks sizes, truncated and malformed data, invalid bindings,
  stale generations and atomic rejection of a bad batch.

In ten consecutive release runs, all 40 injected values returned to 1 in 59 to 62
server ticks at 60 Hz. Each injection followed a good checkpoint on a local connection,
so this covers nearly the full verification interval. The next digest also matched.
The packet blackout and reconnect test runs separately from these timing observations.

These are headless checks at the presentation boundary. Hybrid character snapshots
and confirmed frames can arrive at different times. The tests wait for both to catch
up. They do not establish identical visual timing or measure full-match bandwidth.
A wrong value may be visible until a checkpoint and the repair round trip complete.
Shared operations and isolated crowd measurements are still open.
