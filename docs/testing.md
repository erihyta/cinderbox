# Testing

The tools, the determinism checks and CI. Part of the [manual](../README.md#the-manual).

## Testing tools

All tools are in `<build dir>/bin`.

| Tool | What it does |
|---|---|
| `cb_scoreboard` | [Headless scoreboard](scoreboard.md). Tests score totals, slot reuse, a snapshot, a late join, a reconnect, packet loss, duplication and replay. CTest name `scoreboard`. |
| `cb_scoreboard --selective` | [Team awards](scoreboard.md#selective-awards) over an isolated ENet stream. Prints score age and repair measurements for four observers. CTest name `selective_scores`. |
| `cb_scoreboard --selective-bench` | Compares award payloads and processing costs for one recipient and half the public roster at 16, 255 and 1,023 players. CTest name `selective_score_sizes`. |
| `cb_scoreboard --recovery` | [Incremental recovery](scoreboard.md#incremental-recovery) over ENet. Checks ordering, fallback and invalid batches, then measures one observer with 1,023 rows. CTest name `score_recovery`. |
| `cb_scoreboard --recovery-bench` | Compares repair bytes, processing time and retained history storage at 16, 255 and 1,023 rows. CTest name `score_recovery_sizes`. |
| `cb_scoreboard --bench N [--uncapped]` | Isolated no-award, per-player and shared comparisons for N fake players. The optional flag removes the byte limit and raises the entity budget. |
| `cb_materials [--trace FILE]` | [Condition and material bindings](material-bindings.md). CTest runs `net_material_bindings` and, with `CB_TEST_GODOT` set to the engine executable, `godot_material_bindings` on the resulting trace. |
| `cb_rulec INPUT.luau OUTPUT.cbrules` | [Generate client definitions](server-declarations.md) with `CB_BUILD_RULES_EXPERIMENT=ON`. CTest `-R '^rule_'` runs the declaration checks, native observer, trace comparison and optional Godot check. |
| `cb_thruster SHEET RULES [TRACE]` | [Thruster comparison](thruster.md). CTest `rule_thruster` checks the free and welded fixtures, portable join, hybrid prediction and inputs-model rollback. |
| `cb_schedule RULES CHECKPOINTS` | [Scheduled integer rules](scheduled-rules.md). CTest `rule_farming` and `rule_countdown` run the same binary against separate Luau-generated programs, including replay from every checkpoint. |
| `cb_factory RULES [STRATEGY ROLE READ_TICKS]` | [Factory comparison](factory.md). CTest `rule_factory` checks three strategies against single-step execution. Use `tools/factory_bench.ps1` for the isolated full-size runs. |
| `cb_factory_live RULES clean\|loss SEED` | [Live factory recovery](factory-live.md). CTest `rule_factory_clean` and `rule_factory_loss` use real ENet hosts, the UDP relay and 10,000 machines. Reserve UDP ports 18720–18723. |
| `cb_chains RULES [METHOD READ_TICKS]` | [Connected production](chains.md). Run `rule_chains` for single-step agreement or `tools/factory_bench.ps1 -Chains` for isolated comparisons. |
| `cb_chains_live RULES clean\|loss SEED` | [Propagated faults](chains.md#authoritative-recovery). CTest `rule_chains_clean` and `rule_chains_loss` compare three repair policies over ENet. Reserve UDP ports 18724–18727. |
| `cb_recovery RULES POLICY SEED [PROFILE]` | [Bounded replay](recovery.md). CTest `rule_recovery` compares five policies and `rule_recovery_live` tests impaired ENet delivery. Use `tools/recovery_bench.ps1` for isolated runs. Reserve UDP ports 18728–18731 for live runs. |
| `cb_server --map NAME` | Runs a mod's map instead of the built-in sandbox |
| `cb_server --record FILE` | Records the whole session (input frames plus checksums) |
| `cb_server --bench SEC --fake-players N --bench-inputs FILE` | Runs a fixed crowd using a preloaded recording. See [comparing selectors](#comparing-selectors) and the [timings](scaling.md#network-update-selection). |
| `cb_replay info\|verify FILE` | Summarizes a recording, or re-simulates it and checks every checksum |
| `cb_server --record-view FILE [--view-rate HZ] [--view-compact]` | Records the session as a view file: the frames a viewer is shown, playable without a simulation. `--view-rate 20` keeps 20 frames a second instead of one per tick; `--view-compact` writes them the way a stream would (positions and animation on a grid, a few millimetres off at most) |
| `CB_TEST_STALL_MS=150 cb_net_tests NAME` | The network tests' session frozen that many milliseconds every second or so, as a busy machine freezes a process (M271): for looking into what a hitch does |
| `cb_replay view FILE` | Summarizes a view file: frames, players, bytes per frame and where they go |
| `cb_replay hybrid FILE [--slot N] [--delay TICKS]` | Plays the hybrid network model against a recording: every tick the recorded server's physics events, pushers and checksum, every second tick its characters' state, each `--delay` ticks late (6), to a client of slot N (0) that predicts its body with the recorded inputs. Prints what frames and states cost on the wire (each decoded again and checked), whether the client's physics stays the server's (which bodies differ first, if not) and how close the predicted body stayed |
| `cb_replay joins FILE [--every TICKS] [--follow TICKS] [--state-lag TICKS] [--no-states 1]` | Hybrid clients join the recording every `--every` ticks (10), each from the snapshot a welcome has, and follow its physics `--follow` ticks (200), checked on every tick; the characters' states held back `--state-lag` ticks, or never sent. Says each join whose physics differs, and how (exit 2). A chaos session to try it on: `CB_CHAOS_REPLAY=FILE cb_net_tests chaos_hybrid` |
| `godot --path godot -- --replay=FILE` (or `--view=FILE`) | Watches a recording (or a view file) in the game, with the mods' looks and the followed player's HUD |
| `cb_netsim --listen P --target HOST:PORT --latency MS --jitter MS --loss % [--duplicate %]` | UDP relay that degrades traffic (latency is added in each direction) |
| `cb_bot --port P --count N --full M --duration S [--chaotic] [--shoot] [--melee] [--input-repeats N]` | Headless players (each report: down and up per bot, the input packets a second, in how many each input goes and the loss the server counted, M261; `--input-repeats` fixes the repeats); the M "full" bots run prediction and rollback and report its cost; `--chaotic` changes every input every tick; `--shoot` makes full bots take out the pistol and fire at the nearest player; `--melee` makes them close in with the bat and swing |
| `cb_server --fake-players N --bench SEC [--fake-radius M] [--fake-fight] [--fake-rtt MS] [--fake-seed N]` | **The crowd bench** (M251): the first N slots are played by bot brains inside the server, and each is a client that is sent what a player would be (frames, states, names) and acknowledges it `--fake-rtt` ms later (100); nothing goes on the network, it is counted. `--fake-radius 15` keeps them in a crowd around the spawn; `--fake-fight` has them use what is in their hands on whoever is near. `--bench SEC` runs SEC seconds of game on a clock of its own, as fast as the machine can (a seed plays the same session however slow the machine), then prints per player and per second: the wire (UDP, IP and ENet headers estimated), states and frames; a state's parts (the head, its own character, the others, their held items, their inputs: every 8th fake player's messages encoded again without each part); the bytes that changed in others' records, by component; their puppets' changes, by part (M253); the events sent with characters and the records carried (M257); a frame's parts and its commands; and the server tick's parts (M258: each mod's time, the characters' parts, a state's keeping and its planning by part). Without `--bench`, the status line says what the fake players get. `cb_net_tests crowd_bench` is the same as a ratchet: 24 within 10 m, its numbers must stay under the test's |
| `godot --path godot --script res://addons/cinderbox_maps/check_menu.gd -- --test-port=P --config=FILE [--shots=DIR]` | Drives the menus against a running server: bad address, unknown host, dead port, join, camera, Esc menu, settings, leave, rejoin from the recent list. With `--other-port=P2 --result=FILE` (a server running other mods) also the restart that joins it |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_keys.gd -- --config=FILE` | The Keys page of the settings, with no server: an action's key changed by a key press and by a mouse button, left alone with Esc, a wheel refused, a screen's own key (`CbKey`) listed and changed, the choices remembered by a new start and by joining a server again, and reset. Exit code 0 when everything held |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_guard.gd` | Checks the scene guard: the game's own scenes pass, and scenes with an `HTTPRequest`, a script, a wired signal, a climbing path or an animation that calls `queue_free` are refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_predictions.gd` | Checks predictions on a bare director: a press plays its cue at once, the server's cue then plays only what waited, another player's cue is never an echo, conditions and cooldown hold a press back |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_motion_blocks.gd` | Checks what a rules sheet's motion blocks bake to: steps, ifs as guards, a timeout, an end, an edge, a move's seconds, an item's use and who may run its others; finds (a region drawn in the scene, a box ahead turned to the simulation's forward, one written in the line); casts (a ball that flies, a blade drawn in the scene); expressions as an impulse's and a force's strength (a `curve()` refused since M268); a marker's forward and place (turned to +Z), a turn, a path of 32 points; an item's own motion on its expiry (owner item, break, remove); every and an impulse of momentum; the SDK's starter sheet; an Area3D under an item left out of its body; the sheet's reactions still made, its motions not; and what refuses the bake, with its file and line |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_item_cues.gd` | Checks that an item's own reactions answer a cue at its holder only while the item is in use: of two items of one player, the one in the hand plays and the one put away does not; a world reaction and a reaction about the item itself are not silenced |
| `godot --headless --path <project> --script <repo>/godot/addons/cinderbox_maps/check_names.gd` | Checks the names every scene of a project uses (events, fields in conditions and formats, actions, item kinds) against what the server's mods declare (`.cinderbox/names.cfg`, written by the server's build); exit code 1 with the node, the property and the closest name for each one nobody declares. Publishing a mod runs it |
| `cb_server --dump-names FILE` | Writes what every compiled mod declares; the server's build does it for every look project |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_movement.gd` | Checks what a character's `movement` bakes to, on the mannequin: `move.<name>` lines in the simulation's order, and what is refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_sheet_editor.gd` | What the editor says while a sheet is typed: its mistakes by line (a name in a rule's first line on that line), the names offered, each word's colour |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_rules.gd` | A rules sheet (`CbRules`): its rules become reactions that act (a while, a cue with a condition), its mistakes are said at their lines, the rest still works |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_grips.gd` | Checks what an item (its `CbItem`, body and grip markers) bakes to, on scenes built in code: carried at the origin, at a carrying marker, at a turned one, and what is refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_object_source.gd -- FILE.cbv` | Checks that the viewer draws from any object that hands it packets: a GDScript source reads a view file, with no peer extension involved |
| `godot --path godot -- --autoplay=S --screenshot=F.png --screenshot-every=S2` | Unattended client; also saves `F_1.png`, `F_2.png`, ... and prints the mod events it saw, and how long its frames took and where that went (`--measure-from=S`, 3: `CinderboxClient.get_frame_times()`, M259). `--spam-use=N`: slot N out, use pressed as fast as the game reads it, the own player's animation (each layer simulated and drawn, the lead) and its motions printed ten times a second (`get_local_animation()`) |
| `tools\crowd_client.ps1 [-Players N] [-Radius M] [-Seconds S] [-StarterPack NAME] [-Live] [-Headless] [-Again]` | **The game in front of a crowd** (M259): N fake players fighting (holding what `starter_packs/NAME.cfg` in the working folder gives, M303.2; the server's default otherwise) are recorded (`cb_server --fake-players --bench --record-view`, kept in `crowd_client\` beside the build and played again until `-Again`) and the game plays the recording by itself; `-Live` joins a server of N fake players instead (the server must keep up beside the game: on one machine about 100 players). It prints the game's frames (on average, at the 95th, at most), its own thread's parts (taking the frame, the mirror and the poses in it, how many characters were posed and kept, the nodes, the events, the states pushed), the HUD's nodes, the events a frame, the world's nodes (by class; items drawn as one node, stand-ins, voices), and live, its source's thread (the frames filled, the physics, the others placed, the prediction). A view file's playback decodes the file in "taking the frame" |
| `godot --path godot -- --view=FILE --look-shots=DIR [--look-shots-at=6,10,14]` | **The drawing, before and after a change** (M260): a view file sought to each moment and paused, and from each place a picture saved (`DIR/<seconds>_<place>.png`: the crowd from above, the player nearest its middle from the front and its side, the crowd from 40 m off). Take them before a change and after it, and compare (the same moments drawn the same way differ by a few pixels: poses timed by the clock). |
| `godot --path godot -- --host-local[=MODS] [--bots=N]` | The game starts a server of its own (`cb_server` on a port of its own, the mods it runs by default or the ones named), joins it, and stops it when it leaves; with `--bots`, `cb_bot` players too. The menu's **Test locally** button does the same. `--server-exe=PATH` picks the server (default: the one next to the game, else the newest build of the checkout); `--server-arg=...` passes it one more argument. With `--autoplay` it is an unattended run that needs no server started first |
| `cb_server --exit-when-empty SEC` | The server stops by itself once nobody has been connected for SEC seconds: a server the game started cannot be left running |
| `cb_server --physics-threads N` | Threads for the physics step besides the server's own (default: a quarter of the machine's, at most 3; 0: none). The same for the game: `--physics-threads=N`. What is simulated does not depend on it: `cb_tests physics_threads` compares every tick for several worker and thread counts, and `cb_tests stress` prints the physics part of a step on 1 and on 4 threads |
| `tools\playtest.ps1 [-Add MODS] [-Character NAME] [-Option NAME=VALUE] [-Latency MS] [-Loss %] [-Clients N] [-Bots N] [-Autoplay SEC]` | A playtest on one machine ([playtest.md](playtest.md)): the server on `test_ground`, `cb_netsim` in front of it (150 ms round trip, about 2% loss by default) and two games side by side joining through it. Closing them ends the session: the replay is verified, the logs searched for errors, the exit code non-zero on a desync or a game that did not exit cleanly. `-Autoplay` has the games play by themselves |
| `tools\test_mod.ps1 -Mod <mod> [-Bots N] [-Only] [-NoBuild] [-Autoplay SEC]` | One step from an edit to playing it: builds the server, publishes the mod's look, and starts the game hosting a server of its own with it. The editor's **Test mod** button (in a mod's client project) runs it. With `-Autoplay` it plays by itself and exits 0 when everything agreed |
| `tools\publish_mod.ps1 -Mod <mod>` while a server runs | The server takes the new look within a second when it changes nothing the simulation reads (`<mod> was published again: its look is ... now`), tells everyone connected, and their games load it over the old one and draw everything again. Otherwise it prints which baked files differ and keeps the look it started with |
| `godot --path godot --max-fps 60 -- --autoplay=22 --view-probe=N [--probe-frames=DIR] [--probe-use]` | The first-person view, measured (with `--probe-use` it uses what it holds once, a second into standing still, so that part's frames show the use; each part also prints where the hand is from the camera, which is what an item's `view_offset` is worked out from): the unattended player goes into first person with slot N out (0: empty hands) and stands, walks, sprints, strafes and turns by a plan; the run prints how far its hand moved against the camera in each part (it should not), and with `--probe-frames` keeps 48 drawn frames of each part to compare outside the game (what is drawn can differ from what the nodes say) |
| `godot --path server_mods/<mod>/client --script <repo>/godot/addons/cinderbox_maps/check_item_preview.gd -- --scene=res://scenes/prefabs/<item>.tscn --out=F.png [--aim] [--view] [--cue=NAME --after=SEC]` | Draws an item's in-hand preview (`CbItem.preview_hold`) outside the editor and saves the picture: the figure beside the item, or with `--view` what the holder sees in first person (the editor's panel); with `--cue` that cue is fired a second in and the picture taken `--after` seconds later (a swing, a shot). Exit code 1 when no figure appears, when what is in the hand is not one copy of the item or is not its cooked look (M303.4: what the game draws), or when the other hand is not at its marker |
| `scripts/stress_test.sh --bots N --full M --latency MS --jitter MS --loss % --rollback T [--reconcile-every N] [--spin 1] [--physics-threads N] [--server-physics-threads N]` | Starts a server, the simulator and the bots, and prints a summary. For each full bot: where a second went (steps, snapshots saved and loaded, hashes: how many and what one costs) what a step is made of (commands, characters, physics, the rest), what the physics step is made of (pairs, collide, solve, ...) and what the physics world holds (bodies, how many awake, contacts). `--spin 1`: the full bots' threads never sleep, as a game that draws does not; without it a processor saving power runs them at a third of its speed and every time is too high. Times still differ two to three times between runs on a laptop (heat): compare runs made one after another |


## Comparing selectors

Use [the PowerShell 7 runner](../scripts/bench_selection.ps1) from the repository root.
Save the reference executable next to its assets before rebuilding the candidate. Both
builds need the same recorded-input harness, release settings, mods and game assets.
Run on AC power under the same power profile, close other resource-intensive tasks
and finish builds and tests first. The script changes no machine settings.

```powershell
$bin = Join-Path $env:LOCALAPPDATA "cinderbox-build/$(Split-Path -Leaf $PWD.Path)/clang-release/bin"
./scripts/bench_selection.ps1 -Reference "$bin/cb_server_bench_reference.exe" -Candidate "$bin/cb_server.exe"
```

For each of 16, 255 and 1,023 players the script looks for `inputs-N.cbr` in
`build/selection`. If absent it runs the reference with `--record` once, outside
the measurements. Use a fresh `-Inputs` directory for a new workload. The capture
uses the mannequin on the built-in sandbox, seed 42, fighting within 15 m (25 m
at 1,023). The replay reader checks the configuration, build fingerprint, map,
duration and fixed roster. Keep game content and options consistent across runs.

Each timed process loads the recording before starting the clock. Only slot inputs
come from it. The server still computes the gameplay, physics and network updates,
including simulated acknowledgements at 100 ms RTT. In this mode asynchronous updates
skip the early completion poll. With the default two-tick cadence, `SendStates`
joins the previous job on the intervening tick, fixing the acknowledgement
schedule. The ordinary server polls for completed work at the start of each
update. A comparative run uses eight additional state workers, three physics workers,
300 warmup ticks and 600 measured ticks. The input copy is timed. The bot brains,
file loading and recording are outside the measurement.

On Windows, repeat the command with `-ProcessorAffinity 0xFFFF` to restrict each
server to logical processors 0–15. Check the host topology first. Those processors
are the eight performance cores on the measured i9-14900HX. The runner verifies
the requested mask at process startup and records it in `builds.txt`. Omitting the
option inherits normal scheduling. The CSV includes total mod time and separate
inventory, frag and expire means in ms per tick when those mods are present.

The default two pairs run reference, candidate, candidate, reference at each size.
Use `-Players 255 -Pairs 4` for more repetitions. Each run directory contains process
logs, SHA-256 hashes of the binaries and recordings, and `results.csv`. The runner
stops on a restart or a mismatch in the plan digest, final simulation hash or
non-timing crowd summary. The plan digest folds the server's existing per-client
plan hashes in client and state order, including warmup. It covers update IDs and
bases, removals, input slots and event serials. It cannot prove packet byte equality.
Use `ctest -R '^net_crowd_playback$'` to compare single-threaded and multi-worker
playback under a small update budget.

## Tracing the main thread

Use the same recordings and `$bin` as [the selector comparison](#comparing-selectors).
Choose a new output path each time. The server buffers the rows until playback ends.

```powershell
$n = 1023
$trace = "build/selection/ticks-$n.csv"
& "$bin/cb_server.exe" --character mannequin --fake-players $n --fake-rtt 100 --bench 15 `
    --state-threads 8 --physics-threads 3 --bench-inputs "build/selection/inputs-$n.cbr" --bench-trace $trace
Import-Csv $trace | Sort-Object { [double]$_.ms } -Descending | Select-Object -First 10 `
    tick,ms,mods,step,save,send,wait,count_SpawnItem,cmd_SpawnItem,holder_rebuild_count,holder_rebuild_ms | Format-Table
```

* `tick` is the resulting state, 301 through 900 here. Row 301 used input 300.
  `ms` matches the tick distribution, excluding the benchmark's state sampling.
  `update_ms` measures all of `GameServer::Update`, including sampling and fake
  acknowledgements. `thread_cycles` covers that entire call on Windows and is zero
  elsewhere. All time columns use milliseconds. Elapsed time includes stalls.
* In this workload, `mods`, `step`, `save` and `send` are separate portions of
  `ms`. The remainder includes input handling, pose history and frame bookkeeping.
  `wait` and `finish` are **inside** `send`. Planning and encoding overlap simulation.
  The mod columns measure each mod's Tick call. The simulation step contains
  `commands`, `characters`, `physics` and `after`. The character and save columns
  break their parent times down further.
* Filter to rows with `state_jobs` to study completed state batches. The row
  records completion on the main thread. At the default cadence, the previous
  tick submitted the job. `dispatch_ms` runs from submission to coordinator
  startup, `work_ms` covers state preparation including `plan_ms` and
  `encode_ms`, and `window_ms` runs from submission until the main thread
  needs the result. `late_ms` is the positive part of dispatch plus work minus
  that window. The difference between `wait` and `late_ms` includes thread
  shutdown, scheduling and timer overhead. Only the historical worker
  experiment (`c4931ffa`) reported `helped_count` for main-thread tasks. These
  intervals overlap. Divide by completed jobs for per-batch means or by all
  measured ticks for comparison with the untraced server report.
* `count_*` and `cmd_*` measure commands applied by the simulation, including
  any immediately resulting physics events in the duration. `frame_command_count`
  counts what remains for the network frame after filtering. Holder index rebuilds
  can occur in several phases. Their duration overlaps those phases.
* Within `motions`, the four `motion_*_ms` columns time carried-item preparation,
  rule evaluation, effect application and the final character writes, pushes and
  thrown-object checks. The remainder includes per-character setup and writeback.
  `motion_drivers` counts calls to `RunMotions`, `motion_items` counts carried
  items prepared and `motion_active` counts active entries including end actions.
  Compare those counts tick by tick before interpreting time differences.

Verify the simulation hash and plan digest before comparing traces. Detailed timers
add work, especially for command-heavy frames. Leave tracing off for speed comparisons.
The [comparison runner](#comparing-selectors) includes the mean first-pass time
in milliseconds per tick in the `motions` column of `results.csv`.

## The Godot checks

Each runs headless and exits 0 when everything held.

| Command | What it checks |
|---|---|
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_look.gd` | What the game takes from a character's scene to draw it (M260, `CbCharacter.describe_look`): a mesh on a bone drawn, a hidden one not; a light an effect; a track into the light by its name and one into a socket's item kept, one into a sprite not played and said; the sockets, with the hands and head; a script and a sprite said not drawn; the mannequin one skinned mesh with nothing left out. |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_anim_tree.gd` | What more of an AnimationTree bakes to (step 11): a `TimeScale`'s scale or its graph input as a state's speed, a stretched custom timeline, a crossfade curve's samples; `OneShot` and `Add2` layers in the tree's order; a nested state machine flattened (its states under its name, the ways in and out); and what is refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_item_parts.gd` | What an item's bake makes of its `CollisionShape3D` nodes: one box as before, a scaled box or a capsule as a part, several parts in the carried frame, a cylinder as a hull; a shape no body can have refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_map_shapes.gd` | What the map bake makes of a static `CbBody`'s shapes: a piece each, turned and sized as the node; cylinders and convex polygons as hulls; what a level cannot have said and skipped |
| `cb_tests --big-map MESH TERRAIN [FILE]` | What a level of MESH x MESH points of mesh and TERRAIN x TERRAIN of terrain costs (512 2049: the largest of each): its file, its surfaces, a tick with 128 props on them, a snapshot, the world's image. `CB_BIG_MAP="512 2049" cb_net_tests big_map` joins it over a poor link |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_map_surfaces.gd` | Level surfaces: a `ConcavePolygonShape3D` as a triangle mesh, a `HeightMapShape3D` as a height field (holes too); either under an entity's body or in an item refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_map_bodies.gd` | Entities and their bodies: one with shapes and a mesh as a template drawn by its node, a plain crate in the prop list, a kind defined and placed by name, a static body alone the level's, a moving one alone refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_map_breakable.gd` | A breakable `CbEntity`: a static template of its shapes and look, its `CbBody` children its pieces, which of them touch and which hold it up |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_terrain.gd` | A map's terrain (Terrain3D), its regions in a folder as a modder's are: the map's height fields the ground the plugin has at every point and triangle, its hole a hole; the package's terrain in the tree with no folder, its heights on the grid, what is painted to the bit, its colour and plants. With a window, the ground at its outer edges too |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_map_joints.gd` | A map's joints (`CbJoint`): a rope and a hinge baked; one naming nothing, a breakable's piece or one body twice skipped and said |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_fracture.gd` | The fracture tool (`CbEntity.fracture`, the editor's Fracture button): the chunks fill the wall, each goes through it, the same settings give the same chunks, crowding at the focus, faces outward, convex walls cut, each chunk baked as a hull |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_workshop.gd -- --workshop=DIR --cache=DIR --store=DIR` | Where packages come from: missing, then fetched from the store into the cache a piece at a time, subscribed and trimmed (three empty folders of its own); a package (the melee project) fetched, read by the package reader and used, with no pack (M305); one damaged, an old zip, or cooked as another mod refused |
| `godot --headless --path godot --script res://addons/cinderbox_maps/check_restyle.gd -- NEON.cbpackage DIR` | A player's own mod (M305.1): the example restyle (mods_src/example_neon, cooked) used as the game uses it (its reactions listed, its prop box and spawn effect built from its looks, its sound from its samples); a restyle of an item's sheet has the last word over the item; a Godot pack and a damaged item refused |

```sh
# a lossy 64-player session, recorded and verified afterwards
scripts/stress_test.sh --bots 64 --full 4 --latency 25 --jitter 5 --loss 1 --duration 60 --record session.cbr
```

## Determinism checks

```powershell
# Windows: builds with Clang, GCC and MSVC and cross-checks all of them
powershell -ExecutionPolicy Bypass -File scripts\check_determinism.ps1 -Reference tests\reference_hashes.txt
```

```sh
# Linux / macOS
scripts/check_determinism.sh tests/reference_hashes.txt
```

`tests/reference_hashes.txt` holds the per-tick state hashes of three runs, one after another:

| Ticks | Run | What it covers |
|---|---|---|
| 0 to 1199 | the reference scenario | movement, props, kills and ragdolls, fields, events, players coming and going |
| 1200 to 1799 | with [motions](motions.md) | dashes, forces, probes, links |
| 1800 to 2699 | with [slots](items.md#the-inventory) | items given, the slots' keys, moves, splits, drops, items' own keys, the use button, chests filled and one destroyed |

Any change to simulation code or tuning legitimately changes them. Regenerate the file with
`cb_tests --dump tests/reference_hashes.txt` and commit it together with the change.

- **A red CI is not optional.** CI was red from M136 to M161 (tests that assumed the local rifle,
  a reference not regenerated), so the cross-load job was skipped and no build was compared with
  another for 25 milestones. They all agreed (M162 checked the dumps), but nothing said so.
- **Tests run without the licensed assets** in CI: count what a life starts with, don't assume it.
- **A test is its line in its runner's table** (`const Test tests[]` in `tests/test_main.cpp` and
  `tests/net_test.cpp`): `tests/CMakeLists.txt` reads the tables and registers every line (the net
  ones as `net_<name>`), so nothing else is edited; a line not of the shape
  `{ "name", TestFunction },` stops the configure instead of going unregistered (M263).
- **Net tests run every mod that runs by default.** A disabled one (the impact grenade, flight,
  sneak) only when the test names it: the mod option `test.mods` (`grenade`). The brawler's kit runs by
  default but takes the hotbar's first slots, where the tests expect the weapons: named too.

### Continuous integration

Every push and pull request runs `.github/workflows/determinism.yml` on GitHub Actions, except one
that changes only Markdown (no test or build step reads a `.md` file; M264). It can also be run by
hand (Actions, determinism, Run workflow):

| Job | Runs |
|---|---|
| `windows-clang`, `windows-gcc`, `windows-msvc` | Windows x64: Clang 20, MinGW GCC 16, MSVC 19.44 |
| `linux-gcc`, `linux-clang` | Ubuntu 24.04 x64: GCC 13, Clang 18 |
| `macos-arm64-clang` | macOS 15 on Apple silicon: Apple Clang 17, ARM64 |
| `cross-load on windows / linux / macos` | after all builds: all hash dumps and portable snapshots are byte-identical, and every build of that OS continues every build's snapshot |

Each build job (`scripts/ci_check.sh <preset> <name> <out-dir>`, also usable locally):

- builds the simulation, server, mods and tests (no Godot), with our own code's warnings as errors
  (`CB_WARNINGS_AS_ERRORS`, M272; the dependencies' headers are system headers);
- runs every test (`ctest`, network sessions included);
- compares the per-tick hashes with `tests/reference_hashes.txt` and the pose hash with
  `tests/reference_anim_hash.txt`;
- uploads its hash dump, a portable snapshot and `cb_tests` for the cross-load jobs
  (`scripts/ci_cross.sh`), which also check that all dumps and snapshots are byte-identical.

**The Godot checks** run in a workflow of their own, `.github/workflows/godot.yml` (M269), on the
same pushes: Windows, the viewer extension built (`clang-release`, no tests) with the server, Godot
downloaded from its release (checked against its SHA-512), then `scripts/godot_checks.sh <godot>
<build dir>` (also usable locally): every check that needs no running game, in folders of its own
(the keys page, the workshop), the viewer reading a view file the server records, and the names of
every mod's and character's project; every mod's, character's and player mod's project cooked, and
the example player mod used (`check_restyle`). Not there: `check_menu` (a window and a server),
`check_item_preview` (a picture). A fresh checkout imports each project
first; Godot crashes as it quits after a project's first import with the extension loaded (found
in M269, older than it; not after a later import), so that step's exit code is not asked.

**Packages** (M298, M299): `cb_tests package_format` (a package of every chunk kind read back byte
for byte; 59 hand-made mistakes, each refused with what it says; 5,000 scenes with absurd values, read), `package_mutations` (20,000 damaged
packages: read and written back the same, or refused with why), `package_cook` (every client project of
the checkout cooked and read back). The Godot checks' `cook-*` (M300): every project cooked as
Publish cooks it, each look compared with its scene (a character's too, M301: bones, skins,
sockets); `check_look` cooks the game's own characters in memory and compares them; `check_drawn_look` (M303)
gives a look drawn through the RenderingServer and the same look built as nodes the same steps and
compares their parts after each; `check_hud_cook` bakes a HUD like the mods' and one with pictures,
builds them again and compares every property, and has what the game does not show said and the rest
shown (a kind not approved, a script, a path out of the scene, a number too large);
`check_look_bake` does the same for a look with pictures, the game's shaders, a model's mesh, particles,
lights, a decal, words and an animation, then draws it with no node and gives it and its nodes the same
steps (with a window it also compares the two pictures);
`check_map_bake` does it for a level (a sky, fog, a grid, many of one mesh, CSG, its entities' numbers), and
asks whose sky and sun are lit under which map;
`check_damaged_packages` builds 1,500 scenes (HUDs, looks, characters, maps, a terrain) of every approved kind, damaged as
somebody writing a package by hand could, draws the looks, plays their animations, poses the characters, and only asks that the game is still there; `check_sound_samples` (M305) gives a WAV of each kind the
reader takes to Godot as the game does, its samples and not the file, and refuses the rest;
`check_persons` has reactions act on persons out of the tree: what they create is drawn where a socket
is, or following the person or its socket as it moves, and the person stays out of the tree, a held
item's flash too; `check_drawn_effects`: an effect drawn with no node, where a cue happened or
following a node (moved, hidden, freed), a beam stretched, a scene not drawn whole built as nodes, 500
at once; `check_drawn_reactions` (M303.1, M303.2) has reactions act on a drawn
item's parts, then on stand-ins out of the tree (one kind's reactions for each: its own state, its own
cues, its holder's). The reader and what is inside an item under libFuzzer: **Fuzzing**, below. What
enters a store (M305.2): `cb_tests package_store` adds the sample package, refuses a damaged one and one past
each limit (nothing written), and checks a store with files put there by hand (another mod's folder,
a name that is not the hash, a damaged item, a stray file); `cb_store check STORE` does the same to a
real store.

**Fuzzing** (`tests/fuzz`; the sanitizers workflow's `fuzz-package` job: Linux clang, ASan and UBSan):

| Target | Fed broken | First corpus | CI |
|---|---|---|---|
| `cb_package_fuzz` | the package reader: a `.cbpackage`'s container and every chunk it decodes | `cb_package sample DIR`, and the inputs the runs before kept | 3 min |
| `cb_inside_fuzz` | what is inside an item (`inside.h`): expressions; sheets (read, formatted, names checked); a shipped motion set with one file replaced, compiled as the server does; motions files; state machines; a shipped character or animation pack with one file replaced, loaded and every clip sampled; item bodies; ozz archives | `cb_inside_seeds DIR` (what ships), and the inputs the runs before kept | 7 min |

- Each CI run starts where the last one ended: the corpora are kept in the Actions cache (`fuzz-corpora-*`), minimized after each run (`-merge=1`: the fewest inputs that reach all they reached).

- The same entries run short and fixed on every machine: `cb_tests package_mutations` (20,000 damaged packages) and `inside_mutations` (every seed, and 30 damaged copies of each).
- `ozz_check`: every shipped ozz archive passes `CheckOzz`; each way a made-up one could lead ozz astray is refused, with why. `sheet_names`: misspelled names, each at its line, and expressions that are not ones.
- Locally: `cmake -B DIR -DCB_FUZZ=ON -DCB_SANITIZE=address,undefined` (clang, Linux or macOS), then `cb_inside_seeds corpus` and `cb_inside_fuzz corpus`. On Windows (clang, no `CB_SANITIZE`): `-DCMAKE_CXX_FLAGS="-fsanitize=address -D_DISABLE_STRING_ANNOTATION -D_DISABLE_VECTOR_ANNOTATION"` (libFuzzer there is built without the STL's ASan annotations, and with the static CRT, which a fuzz build uses), and LLVM's `lib/clang/<version>/lib/windows` on `PATH` to run it.

**Sanitizers** (M270): `.github/workflows/sanitizers.yml`, Linux, Clang, on the same pushes: every
test built with AddressSanitizer and UndefinedBehaviorSanitizer (leaks found too; undefined
behaviour stops the test), and the network tests built with ThreadSanitizer. `-DCB_SANITIZE=address,undefined`
or `thread` builds any preset so (Clang or GCC, Linux or macOS). The TSan job fails on races,
failed assertions and timeouts. Both sanitizer jobs set `CB_NO_TIMING_CHECKS=1`. This disables
real-time thresholds and limits each update in the network test harness to one tick of session
time. Otherwise a slow update can force repeated catch-up before the next network poll, leaving
too few inputs or samples to exercise the test. ENet still measures real round trips and timeouts.
Explicit stalls still count in full. Use a normal optimized run for timing measurements.

Left out on purpose: ENet's undefined-behaviour checks (it takes a field's offset through a null
pointer), and ozz's and Box3D's copies of nothing from no buffer; flecs is built without its
allocation counters (plain globals that its worlds on several threads raced on).

Box3D is fetched with five local patches in `cmake/patches/` (each in DESIGN.md, Determinism):
three keep its snapshots free of padding, stack bytes and addresses (`box3d-snapshot-padding`,
`box3d-snapshot-free-contacts`, `box3d-mesh-cache-zero`), one makes ARM64's clamps return the zero
x64 does (`box3d-neon-minmax`), and one marks a snapshot's sections so a test can say which differs
(`box3d-snapshot-sections`).
