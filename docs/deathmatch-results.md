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
An empty update adds no bytes. The count costs two bytes, a player costs 16 and a
global costs eight. A kill changing one player and one team adds 26 bytes. A baseline
with 1,023 players and four teams adds 16,402 bytes. These are codec sizes. Transport,
repeat sends, compression elsewhere and unchanged board slots affect actual traffic.

## Checks

Run the following against a release build with the network tests.

```sh
ctest --test-dir <build> -R '^net_(integer_results|deathmatch.*|protocol)$' --output-on-failure
```

- `net_deathmatch_results` compares ten scripted checkpoints in the original hybrid
  game, the result-only hybrid game and the inputs game with results and shadow enabled.
  It compares the server and live client presentation fields, checks each replay tick
  against its recorded server view and seeks backwards through the checkpoints.
  It also checks same-tick and delayed replacement on both a kill and a fall.
- `net_deathmatch_recovery` drops all traffic during two awards, duplicates packets
  during recovery and reconnects a player who missed a penalty. The returning player
  keeps the same body and receives the new player and team totals.
- `net_integer_results` checks sizes, truncated and malformed data, invalid bindings,
  stale generations and atomic rejection of a bad batch.

These are headless checks at the presentation boundary. Hybrid character snapshots
and confirmed frames can arrive at different times. The tests wait for both to catch
up. They do not establish identical visual timing or measure full-match bandwidth.
A valid but incorrect value can persist until a new absolute write or a fresh baseline.
Simulation checksums exclude presentation results. Independent verification and repair,
shared operations and isolated crowd measurements are still open.
