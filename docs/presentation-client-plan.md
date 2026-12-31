# A universal presentation client

**Architecture review against `main` at `a8d39381`.** The [original plan] proposed six steps.
The first five have experimental evidence. Step six has recorded crowd results and
automated rendered matches. A human playtest remains open. Keep the playable game as the control. Extract useful behavior
and tests from [the experiments] individually. That branch also contains unrelated changes
to the server, simulation and worker scheduling.

**Step six progress.** The [Deathmatch control](deathmatch-baseline.md) now has explicit
score checkpoints, replay checks, controlled traffic measurements and 24 recorded crowd runs.
The [opt-in integer table shadow](deathmatch-shadow.md) matches the control in the
measured runs. The [slot reuse regression](deathmatch-shadow.md#participant-identity-on-departure)
checks that a replacement starts at zero while the original team keeps its credit.
[Replicated results and shared operations](deathmatch-results.md) are selectable with
`deathmatch.score_results=1` and `deathmatch.score_shared=1`. The original scoreboard
remains the default. All three pass the scripted checkpoints, loss, reconnect and replay
checks. On the possession tick the control briefly lacks a binding while both table modes
retain the score. [Independent verification and repair](deathmatch-results.md#independent-value-verification-and-repair)
correct deliberately wrong totals in either table mode during quiet play. The [three-way benchmark](deathmatch-benchmarks.md)
covers dense recorded crowds and bulk roster awards. Keep legacy as the default.
The [simultaneous join fix](deathmatch-results.md#simultaneous-joins) preserves
gameplay command order when the queue fills. The [rendered client comparison](deathmatch-rendered.md)
covers 16-player replays and local hybrid matches. [Rendered delivery tests](score-delivery.md)
showed all 360 scripted awards and recovered from 36 injected errors under four link
conditions. Live traces reproduced a temporary split between local deaths and remote
kills in all three original modes. [Atomic presentation](atomic-scoreboard.md)
groups the counters at the server's scoring tick with `deathmatch.score_atomic=1`.
The client uses the existing integer view. [Single-copy delivery](single-scoreboard.md)
optionally filters the two combat counters out of hybrid character updates.
[Selective repair](selective-repair.md) can correct individual public rows
without resending the whole table. Legacy scoring and full repair remain the
defaults. Spread-out crowds and a human playtest remain open.

## What we agreed

The goal is a simpler engine that can run different games with the same installed client.
For a given game and hardware target, we want the client to reach its rendering or simulation
limit before server networking limits player count. That remains a measurement goal.

- The server runs the entire game headlessly, including shared calculations. It decides
  damage, death, permissions, hidden inputs and the order of confirmed changes.
- Authors work in Godot. Luau runs on the server. Explicit library calls generate typed
  definitions automatically. Authors need neither a separate sheet language nor a compiler
  that infers intent from arbitrary code. Client asset packs contain data such as meshes,
  materials, geometry, clips, sockets and layout. Gameplay bindings come from the server.
- The client validates definitions, evaluates deterministic math and bindings and runs
  supported native primitives. Start with small operations such as creating a body. Add
  conveniences such as a projectile when multiple uses establish the right interface.
- Authors choose semantics and an execution policy per feature. The engine owns encoding,
  batching, scheduling, delivery, recovery, replay and cost reporting.

| Independent decision | Example |
|---|---|
| What must survive a join or repair? | A sword clash is hot. Its effect on durability is durable. A join restores current condition without replaying the sound. Saving across restarts is separate. |
| Who computes? | Keep a value server-only, replicate its result or run an operation on the server and eligible clients. A local material binding can use either public result. |
| Who may see it? | Public, group, owner or relevant observers. If durability is private, send only the permitted appearance. Shared execution requires all inputs to be available and allowed. |
| When may it run? | Confirmed by default. Prediction needs explicit rollback and reconciliation support. |
| What if delivery fails? | A cosmetic cue may expire. Apply a state change once in order or recover from a baseline that includes its effect. |

For a rocket, a confirmed launch can drive local motion and a blast only where the collision
inputs agree. Otherwise send the confirmed impact. The server decides who died. Define the
order of ragdoll creation and blast impulse so the new body receives the intended impulse once.
That full sequence still needs a game test.

## What the evidence supports

| Area | What we learned | Production gap |
|---|---|---|
| [Scoreboard] | A fixed cumulative award exercised the hybrid server, clients and replay. Selective awards used a separate ENet stream with roster versions, deduplication and repair. | No selective stream through the game's join, packet budgets, HUD and replay together. A roster can be correct while its totals are wrong. |
| [Materials] | Public shared contacts saved two bytes per pair versus both resulting values. Private condition needed only two appearance changes over 100 contacts. Godot applied different materials to instances sharing a mesh. | Move binding and visibility checks into the actual game. Verify every delivery path, including repair, for hidden inputs. |
| [Luau declarations] | A trusted local build produced validated binary definitions for a native observer without Luau. The [test format] still names awards, condition and a specific thruster. | A general declaration API, asset resolution, versioning and a production server host with bounded compilation and execution remain open. |
| [Thruster] | Generated motions matched 240 free and welded ticks through the existing physics runner. Both paths already sent key transitions. Frame bytes saved were zero. | Reuse native motions. Test prediction, correction and replay in a match before retiring a sheet. |
| [Farming] and [factory] | Reusable integer operations expressed farming and a countdown. For 10,000 independent machines, on-demand calculation saved total work and scheduling could reduce peak work. [Live delivery] matched in 20 runs. | Polling, scheduling and calculation are execution strategies independent of who computes. One observer does not establish multiplayer capacity. |
| [Connected chains] and [recovery] | Errors propagated beyond the originally faulty machine. Replacing the affected block used the least repair CPU. Eight seconds of history saved 42.3% of repair bytes but 9.6% of total application bytes in the changing-view test. | Define the smallest complete recovery unit. Start with replacement. Keep bounded history optional until entry traffic, memory and repair cost justify it with many observers. |

**The strongest reason to support both policies is the [selective award measurement].**
With 1,023 known rows, awarding one player cost 23 bytes for results versus 18 shared per
observer. Applying it took 0.043 versus 0.384 µs because the shared implementation scanned
the roster. For 512 recipients the figures were 4,111 versus 18 bytes and 1.315 versus
0.448 µs. These are isolated application payloads and timings. One logical broadcast still
travels to each observer. A direct single-player change should address a row in constant time.

## Production infrastructure to build first

Use one opt-in feature to drive these changes. Keep each part in the existing engine where possible.

1. **Definition and policy.** Extend the [server schema](../src/server/game_server.cpp) with
   a versioned public definition and a stable identity. Validate types, references, permissions,
   dependencies and work limits before accepting it. Feed the same typed builder from native code
   and a server Luau adapter. Check compatibility in [welcome](../src/client/game_client.cpp)
   and [replay](../src/net/replay.cpp). Reject unsupported definitions or negotiate a supported
   results path before play. Never distribute the private server plan.
2. **One state transition.** Start with exact integers, explicit overflow behavior and a
   deterministic order for membership, changes and resets. Give participants an identity that
   survives body changes and distinguishes slot reuse. Keep the roster independent of
   [character visibility](../src/sim/puppets.cpp). The authoritative game applies a decision
   once. Publish either the changed values or the confirmed operation to each permitted view.
3. **Recovery and replay.** Tie each baseline to a definition, visibility period, tick, roster
   revision and last included sequence. Apply newer changes in order. Detect gaps and compare
   a digest of the authorized state at the same confirmed tick. [PhysicsHash](../src/sim/physics_inputs.cpp)
   cannot detect a wrong score. Replace the whole affected view on mismatch or missing history.
   Discard obsolete state and reject late repairs after exit. Record enough for offline playback
   without a live server or duplicate cues.
4. **Presentation and cost.** Expose one view to [field reads](../src/godot/cinderbox_client_values.cpp),
   [HUD lists](../src/godot/cinderbox_hud.cpp) and replay. Check row membership, formatting,
   sorting and bindings together. Account for recipients, bytes, unchanged writes, execution
   work, queued data and repair cost. Bound work and memory even when a tiny message affects
   many rows. Fail consistently on invalid work and resynchronize on recoverable divergence.

## First integration proposal

[Deathmatch](../server_mods/deathmatch/deathmatch.cpp) already tracks player and team totals,
writes player scores to entity boards and team scores to globals, and copies scores on possession.
The [HUD](../server_mods/deathmatch/client/scenes/ui/hud_deathmatch.tscn) sorts and formats
those fields. A qualifying kill changes one player and possibly one team. This differs from
the group award experiment. Keep combat, scoring eligibility, winner and round decisions on
the server.

For the first definition, support a public table of integer values with keyed changes and
reset. Deathmatch supplies the keys, signed changes and display bindings. The engine should
never need to know what counts as a kill. With results, publish the changed rows together.
With shared execution, publish the confirmed changes together. A group award may reference
a known roster revision. Neither path should depend on clients seeing the kill event.

1. **Capture the control.** Extend the [network tests](../tests/net_test.cpp) with independent
   expected player and team totals at confirmed ticks. Include friendly fire, falls, possession,
   joins, leaves, slot reuse, team changes, intermission and reset. Record actual score traffic.
2. **Run in shadow.** Feed accepted score changes into the new table alongside current play.
   Compare independent expected values, server totals, client view and replay.
   Start with replicated results and full score baselines. Keep the original HUD active until
   parity holds. A shadow run measures overhead and correctness only.
3. **Use each path alone.** Route the real HUD through the new view. Compare legacy, replicated
   results and shared confirmed operations on identical inputs. Suppress duplicate score delivery
   in each candidate. Keep a separate bulk-award scenario to test group semantics. Check a late
   join, reconnect, loss, duplication, reordering, stale repairs and deliberately wrong totals
   with a valid sequence. Verify no hidden fields or repeated celebrations. Play a real match.
4. **Measure before choosing defaults.** Keep the [recorded-input benchmark](../scripts/bench_crowd.ps1)
   strict for equivalent builds. Add a separate comparison for different wire formats using
   identical outcomes at confirmed ticks and unchanged physics. Compare traffic as a measured
   result. Run isolated, order-balanced pairs at 16, 255 and 1,023 players on default and P-core
   schedules, crowded and spread out. Include idle periods and bursts. Measure server mean and
   tail tick time, client frame time, peak memory, join and repair latency, total egress and
   bytes per observer. Check actual delivery with live clients under impairment.

The [previous combined build](scaling.md#gameplay-and-inventory-index-experiment) recorded
medians of run averages of 13.855 ms at 255 players and 75.175 ms at 1,023 on the default schedule.
At 255 the median p99 was 18.27 ms against 16.67 ms at 60 Hz. Playback omitted live transport
and bot decisions. Rebaseline on current code before attributing any change to the new path.

**Decision gate.** Require exact semantic parity, bounded repair, compatibility tests and a
playtest. Set performance thresholds before collecting comparison runs. Keep the current default
if the replacement regresses the agreed budgets or only improves synthetic group awards.
Then test a second use, sword condition and material binding, without adding a sword message
to the engine. Defer a general VM, global scheduler, automatic policy selection, history by
default and removal of sheets until concrete workloads justify them. [M336](step6e-plan.md)
remains assigned to bots on big maps.

## Evidence

The linked experiments are pinned to `9c397e00` on `perf/crowd-main-thread`. To inspect them
locally without changing branches, run `git show 9c397e00:docs/presentation-client-plan.md`
or substitute the relevant document or test path.

[original plan]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/presentation-client-plan.md
[the experiments]: https://github.com/erihyta/cinderbox/tree/9c397e000a671520d2cbf6cc350ed3457c3479fd/tests/rules
[Scoreboard]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/scoreboard.md
[Materials]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/material-bindings.md
[Luau declarations]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/server-declarations.md
[test format]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/tests/rules/rules.h
[Thruster]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/thruster.md
[Farming]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/scheduled-rules.md
[factory]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/factory.md
[Live delivery]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/factory-live.md
[Connected chains]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/chains.md
[recovery]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/recovery.md
[selective award measurement]: https://github.com/erihyta/cinderbox/blob/9c397e000a671520d2cbf6cc350ed3457c3479fd/docs/scoreboard.md#cost-by-group-size
