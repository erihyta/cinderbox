# A universal presentation client

**Direction agreed on 2026-12-15.** The [server Luau prototype](server-declarations.md)
generates [scoreboard](scoreboard.md), [material binding](material-bindings.md),
[thruster](thruster.md) and [scheduled integer](scheduled-rules.md) definitions
separately from the game.
The starting point is M335, commit `ae60d45e`. [DESIGN.md](../DESIGN.md) describes the running
engine. [The roadmap](../ROADMAP.md) still has M336 assigned to bots on big maps.

**Start with one question.** Can the same game award ten points to every eligible player by
sending either the new scores or one shared operation, with identical results through a join,
packet loss and replay? The first test uses a cumulative count of fixed awards on the existing
hybrid model. A separate [team award test](scoreboard.md#selective-awards) uses explicit roster versions.

## What we decided

The primary goal is a simpler engine. A server author should be able to make a party game, an
RTS or a factory simulation with the same installed client. We want the highest practical player
count on one server. For a specified game and hardware target, aim for the client to reach its
rendering or simulation limit before server networking does. Measure where the limit actually is.

| Part | Responsibility |
|---|---|
| Server | Own the game and its authoritative state. Run the whole game headlessly, including every shared calculation. Decide what each client may know. |
| Godot and asset packs | Author and publish meshes, materials, clips, sounds, layouts, maps, collision geometry, sockets and other data. Keep gameplay logic out of packs. |
| Server modules | Author game code in Luau alongside assets in the editor. Deploy scripts only to the server. Use explicit library declarations for shared behavior. Retire handwritten sheet syntax as an authoring requirement. |
| Shared engine | Combine fast native mechanisms with a small, bounded instruction set for deterministic math, conditions and composition. Start with primitives. Add reusable conveniences when games demonstrate the need. |
| Presentation client | Load approved assets and validated definitions, follow authoritative operations and state, predict where allowed, evaluate bindings and present the world. No arbitrary server Luau runs here. |

The server library generates definitions from explicit declarations. It needn't infer intent
from ordinary Luau functions. A server and a client should consume the same definition for a
shared operation. An owner can choose result replication or shared computation where the game's
dependencies permit either. Keep that choice visible to people and coding agents.

### What crosses the network

Separate these decisions. A single label such as *hot* cannot determine all of them.

| Question | Choices and consequences |
|---|---|
| What lasts? | **Hot** means something happened. **Durable** means a current value or object must be recoverable. A hot operation can change durable state. Durability here covers joining and recovery. Saving across server restarts is a separate feature. |
| Who computes? | Server only, server with replicated results, or server and clients running a deterministic operation. A local presentation binding can read either kind of public result. |
| Who receives it? | Everyone, an explicit group, relevant clients or the owner. A client must have every required input and permission to see it. |
| When? | Confirmed tick or explicitly supported prediction with reconciliation. Shared execution alone grants no prediction. |
| Can it be missed? | A cosmetic cue may expire. A state-changing operation needs ordered application exactly once, or recovery from an authoritative baseline covering it. |

The game chooses semantics. The engine handles encoding, batching, scheduling, acknowledgements,
deduplication, recovery, snapshots and replay. Keep packet construction out of game code. Make
bytes, recipients, update rate and computation cost visible per operation.

### Examples the design must express

* **Sword condition.** The server confirms a clash between two item identities. With shared
  execution, both sides calculate new durability from the same starting values. With result
  replication, the server sends the new values. In either case a local binding selects rusty
  steel below 30. If condition is private, replicate only the allowed appearance to observers.
* **Scoreboard.** One award applies to a particular roster at a particular tick. Everyone
  eligible receives ten points. The score survives a join. An old celebration doesn't play again.
* **Thruster.** A start and a stop drive continuous native physics between them. Compare the
  existing [thruster](../server_mods/props/client/rules/thruster.cbsheet) against generated definitions.
* **Factory.** Given an initial snapshot, recipes, a start tick and all external inputs, clients
  should reproduce production locally. Use elapsed ticks for independent production, scheduled
  completions for interacting machines and per-tick work only where needed. A blocked output,
  external delivery or change of power must affect all participants at the same logical time.

## What we have and what is missing

| Existing evidence at M335 | Consequence for the prototype |
|---|---|
| [Server startup](../src/server/game_server.cpp) combines declarations, scene parts and sheets. The [client](../src/client/game_client.cpp) and [replay](../src/net/replay.cpp) compile motions from the schema. | Reuse the join and replay paths. Try producing a typed definition directly, without generating text for a new parser. |
| [Scene parts](../src/sheet/sheet_parts.h) are recorded from what sheets request. [HUD scenes](../server_mods/combat/client/scenes/ui/hud_combat.tscn) already contain expressions and field names. | Dropping sheet files alone would leave behavior in assets. Export named attachment points and layout elements. Move gameplay bindings into server declarations and check references before joining. |
| [Hybrid characters](../src/sim/puppets.cpp) receive selected fields. Other players' stowed items can disappear and distant character events can expire. | A visible character list cannot define the award roster. A transient cue cannot be the sole carrier of a durable change. |
| [The expression evaluator](../src/expr/expr.h) uses a bounded stack and float values. [Entity motions](../src/sim/physics_inputs.cpp) already run shared behavior. | Reuse what fits. Specify integer arithmetic, overflow, division, iteration order and scheduling before extending the instruction set. Keep scores and identities exact. |
| [PhysicsHash](../src/sim/physics_inputs.cpp) covers physical transforms, velocities and ragdoll poses. | Compare shared gameplay state separately. Matching physics can hide a wrong score, timer or inventory. |

## First experiment

**Status, 2026-12-16.** The [scoreboard prototype](scoreboard.md) compares
individual writes and a shared counter on the existing protocol. It covers
fixed awards to everyone, late joins, replay and a slot reuse test. The
[server benchmarks](scaling.md#network-worker-synchronization) give us a
repeatable comparison workload. Further server tuning can proceed independently.

**Selective awards.** The [second prototype](scoreboard.md#selective-awards)
compares public totals with a team operation on an isolated ENet stream.
Both modes produced the expected scores across a team switch, a missed
roster change, a late join and duplicate delivery. A missing change cost
one round trip and a full baseline. The shared operation saved five bytes
for one recipient and 4,093 bytes for 512 recipients per public observer.

**Recovery.** The [bounded history experiment](scoreboard.md#incremental-recovery)
repaired one team change and one shared award with 64 bytes versus 9,223
for a full repair at 1,023 rows. Both required one round trip. The server
can share a short history across observers of the same public stream and
choose the smaller complete reply. Keep a baseline path for late joins,
missing history and bad state. A long replay can use more observer CPU.
The experiment has yet to establish how this interacts with character
relevance, packet budgets or the game's replay format.

**Proposed scope.** A headless test with a public score table, one integer operation and two
execution modes. Start with a small C++ declaration in the test. Leave Luau integration, a general
VM, UI rewrites and package changes for later. Keep the existing game playable.

1. **Record the baseline.** Pin the build, seed, map, tick rate, player count and link conditions.
   Measure the existing shared score field path and a run with no awards. Keep the results for
   comparison. The [frame limit](../src/sim/types.h) is 1,024 commands. At 1,023 players a naive
   per-player write leaves space for just one more command. Measure spill into later ticks.
2. **Write the expected results first.** Use stable participant identities independent of
   reusable player slots. For this test, apply membership changes before awards at the same tick.
   Use a public roster version shared by all observers. Start with no prediction.
3. **Run both modes.** In result mode publish authoritative totals. In shared mode send one
   logical award with tick, sequence, roster version and amount to each participating client.
   The server executes it too. Avoid sending the resulting individual scores again through
   character deltas. Count actual bytes including repeats and corrections.
4. **Verify recovery.** A baseline contains the roster, totals and last included sequence.
   Apply subsequent operations in order. A missing roster version requires catch-up or a fresh
   baseline. Never guess membership. Compare sorted identity and score pairs at the same
   confirmed sequence. Record bytes and time to recover.
5. **Prove it on the network.** Extend the [simulation tests](../tests/test_main.cpp) and
   [network harness](../tests/net_test.cpp). Try clean links, latency, loss, duplicate delivery,
   late joins, reconnects and replay. Check that other character updates can lag independently.

### Test vector

| Tick | Input | Required result |
|---|---|---|
| 99 | A has 3 and B has 8 | A 3, B 8 |
| 100 | Award 1 gives everyone 10 | A 13, B 18 |
| 101 | B leaves. C reuses B's slot and starts at 0. Award 2 gives everyone 10. | A 23, C 10 |
| 102 | A duplicate of award 1 arrives. A new observer joins. | Both observers see A 23, C 10. No duplicate credit or historical cues. |
| 103 | An observer missing award 2 obtains a baseline through 2, then receives the delayed award | A 23, C 10. The baseline covers the delayed award. |

**Pass criteria.** Both modes match the expected totals at each confirmed boundary. A deliberately
wrong score is detected even with matching physics. The shared award payload per recipient stays
constant in size for a stable roster, apart from encoding widths. Report total server traffic,
roster costs and CPU separately. One logical broadcast still has many recipients. If total costs
rise or the implementation duplicates state management, explain why before expanding it.

## Condition and material bindings

The [two-prop experiment](material-bindings.md) matched all three views after
re-entry, correction and replay. For a pair, a shared contact saved only two
bytes over sending both values. A private observer needed just two material
changes in 100 contacts. When a shared input is hidden, send the permitted
result for the visible prop. The generated declarations also cover this fallback.

## Server declarations

The [isolated build host](server-declarations.md) runs a Luau module once.
It publishes 11 bytes for the two shared examples. An observer without Luau
reproduces the team changes and the entire material trace from recorded
messages. The fixed award amount and public binding move into the definition.
The [thruster comparison](thruster.md) adds continuous inputs, a join during
active thrust and rollback using the same immutable definition.

## Alignment check, 2026-12-16

| Original goal | Evidence and remaining work |
|---|---|
| Author gameplay on the server and keep client assets data-only | The build runs explicit Luau declarations. The native observer needs no Luau. The two material resources contain only data. Live server scripting and a general pack pipeline remain open. |
| Share deterministic work while retaining server authority | Score and condition tests compare shared and replicated modes. The thruster uses shared physics. A server-confirmed key edge changes a durable firing flag. A late join needs only the snapshot and subsequent frames. |
| One client can play new games | Farming and a countdown share one native runner with different Luau-defined schemas. The original examples still have specific C++ handlers. The [factory observer](factory-live.md) receives the definition at join and checks snapshot identity. General game integration remains open. |
| Keep networking from limiting player count | A team award can replace many writes. A pair saves little, and the thruster already sends only transitions. The prototypes have yet to demonstrate full-server capacity under a common workload. |

## Scheduled production

The [first production cycle](scheduled-rules.md) uses only integer fields,
conditions, arithmetic, periodic work and confirmed events. Both one-step
and scheduled execution matched at all 22 farm checkpoints. The same binary
ran a countdown with a different field layout.

The [10,000-machine comparison](factory.md) kept production active for a
simulated hour. Calculation took the least total time for independent
guarded increments. Scheduling had the lowest server p99 when all machines
were read once per second. Keep calculation conditional on the dependency
checks. The largest traffic cost here was a late join.

The [live factory experiment](factory-live.md) sent the definition and
snapshot over ENet. A short reconnect replayed retained events. A divergent
group could be repaired independently. Expired history or an incomplete
repair required a full baseline.

In [connected production](chains.md) a fault moved between groups before
the reply arrived. Repairing the originally reported group at the latest
tick missed the damage. Correcting the reported checkpoint and replaying
the affected simulation worked, as did replacing the whole connected block.

The [bounded replay comparison](recovery.md) added server-confirmed
inputs, transfer interruptions and a moving five-block view. A block
replacement took the least recovery CPU. An eight-second history saved
about 10% of all application bytes relative to block replacement in this
fault-heavy workload. Keep replay optional, invalidate history on exit
and measure entry traffic alongside repair traffic in multiplayer.

## Next experiments and migration

| Order proposed | Deliverable | Evidence needed to proceed |
|---|---|---|
| 1 | Score experiment above | Correct joins and replay in both modes, costs measured against the current build |
| 2 | [Condition and material bindings](material-bindings.md) | The isolated test covers missed changes, re-entry, appearance-only updates and per-instance material selection in Godot. |
| 3 | [Generate definitions from server Luau](server-declarations.md) | The test uses explicit calls, rejects invalid dependencies and resolves two data-only materials. No gameplay scripts run on the observer. |
| 4 | [Compare the generated thruster with the sheet](thruster.md) | Free and welded cases matched locally across 240 ticks. CI compares traces from the three Clang platforms. The shipped implementation stays in place. |
| 5 | [Farming](scheduled-rules.md) and a [10,000-machine factory](factory.md) | The independent factory passed 72 isolated and [20 live runs](factory-live.md). [Connected lines](chains.md) matched across 36 timing runs and 420 fault trials. [Bounded recovery](recovery.md) matched across 50 isolated and 30 live runs. |
| 6 | Deathmatch and crowd validation | Play a real match. Compare the existing and proposed paths under the same load before selecting defaults or retiring old paths. |

Use [the test tools](testing.md) and [scaling methodology](scaling.md). Compare a small party,
255 and 1,023 players in crowded and spread-out scenes. Use [recorded inputs](testing.md#comparing-selectors)
to compare server work and estimated traffic under identical inputs, live bots through `cb_netsim` for delivery, and
`tools/crowd_client.ps1` for client costs. Record median and tail tick times, client frame times,
outbound bytes by category, bytes per recipient, join size, resync frequency and peak memory.
Compare against the 16.67 ms tick budget at 60 Hz. M257's crowded run found that pusher positions
dominated frame bytes at 1,023 players. Keep those costs visible alongside gameplay savings.

Add cost reporting early. Flag per-player broadcasts inside player loops, repeated unchanged
values and large amounts of work triggered by a tiny input. Bound iteration and scheduling.
Reject shared declarations that depend on unavailable data. Define a consistent failure outcome
for an exceeded budget so peers cannot silently skip different work.

### Cleanup and open decisions

* Keep the current sheets, package reader, motion and reaction runners, test fixtures and
  benchmarks as references. Remove an old path when its replacement serves shipped content,
  passes the relevant checks and survives a playtest. Track dependencies before deleting tools.
* The destination changes the roadmap's assumption that predicted logic stays in handwritten
  sheets. Preserve the editor's ability to check asset references without a native server rebuild.
  Revisit steps 9 and 10, replay compatibility and package versioning after the first comparisons.
* Still open are the instruction format, whether to extend the evaluator, how to group dependent
  simulations for relevance and recovery, runtime limits, and which high-level helpers to ship.
  Record each choice with evidence. No wholesale cleanup, VM choice or migration date is implied.
