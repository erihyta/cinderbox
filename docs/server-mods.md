# Server mods

The game's rules: C++ mods compiled into `cb_server`, and the packages that carry their looks. Part of the [manual](../README.md#the-manual).

## Writing a server mod

The game's rules live in C++ mods compiled into `cb_server` (`server_mods/<name>/<name>.cpp`). They run
**only on the server**. Clients never run gameplay code and never learn what a pistol is.

| What a mod does | How |
|---|---|
| Reads the world | the state before this tick: players, positions, board values, ray casts |
| Reads input | this tick's inputs; `Pressed()` / `Held()` on actions it declared |
| Changes the world | **commands** added to the tick's authoritative frame |
| Keeps its own state | a flecs world shared by all mods (never rolled back, never sent) |
| Talks to presentation | board fields and mod events, by name |

Every client applies the frame's commands exactly like inputs, so the world stays deterministic
and mods need no determinism of their own.

| Command | Effect |
|---|---|
| `Set` | writes a board field of an entity, or of the game (global) |
| `Emit` | announces a mod event (`"item.use"`): two entities, a value, a point, a vector |
| `SpawnShape` / `SpawnKind` / `PlaceKind` | makes an entity: a plain shape, or one of the map's kinds, with its middle at a point or (`PlaceKind`) standing on a face; a player's (its caps, the server's lifetime unless given) or the level's. `SpawnedByPlayers` lists what players made |
| `Destroy` | removes an entity (never a player) |
| `Undo` / `Cleanup` | what a player made taken away on every machine: the newest one thing (a body it spawned, a joint it made), or all of it. Items aside (picked up and thrown, they are a game's) |
| `Push` | an impulse or a velocity change; knockback for characters |
| `Kill` | a player dies, optionally leaving a ragdoll (lifetime and cap chosen by the mod) |
| `Respawn` / `RespawnAt` | brings a dead player back |
| `Toss` | throws a living player as its ragdoll (its velocity and more), struck where `Kill`'s ragdoll is (the part nearest the hit's point takes its velocity, the joints pass it on: M275): down, not dead, its fields and items its own, until the ragdoll lies still a moment (or the most seconds given are up); then it stands where the ragdoll lies. Flying, it breaks the breakables it hits at a speed the mod gives, a hole as a thrown item's. Killed while down, the ragdoll is the dead player's and takes the killing hit; respawned, it goes. `IsDown` says whether a player is down (M249) |
| `Freeze` | stops a player moving and acting (it still looks around), or releases it |
| `Aim` | turns the player's aim chain (its character's arm, by default) toward where it looks, or lets it go |
| `Facing` | the body faces where the camera looks, or turns toward where it walks (freelook, the default) |
| `Stance` | plays a stance on one of the player's animation layers, or clears it |
| `SpawnCharacter` | a body of one of the server's characters that nobody drives, its feet at a point, facing a yaw: drawn as its character standing, a physics body (it falls, is pushed, settles); with a slot, that slot drives it at once |
| `FindPath` | the corners of a way from one point to another (feet heights) on the server's navigation mesh: where its own character can walk, made from everything static when the game starts (the level, hulls, meshes, terrain, static template bodies); the last corner is the goal, or the nearest point to it there is a way to. `NearestWalkable` snaps a point to it; `WalkToward( body, point )` is the input that walks a body there (for `Drive`). Server only: what an NPC does with it is its input, which every simulation runs |
| `Drive` | the mod drives a body (a character's nobody drives, or a loose prop) with an input, as a player's keys would: its motions, state machine and hit tests are a player's, every simulation predicts it with its last input; only a change is sent, so call it every tick or when it changes. **An NPC is a body a mod drives.** Its input selects slots and uses items as a player's does: `GiveItem( npc, kind )`, then its slot's key in `slotKeys` and `BtnUse` (an item kind's sheets run for it; the C++ melee and gun kits still read players' slots only). `StopDriving` gives it back (it stands nobody's); `DrivenByMod` says whether, and with what |
| `AddBot` | a bot (M281): a player the mod plays, in a slot of its own like anyone's (teams, scores, items, the names list), joining on the next tick; never connected (nothing is sent to it, it never times out). `BotInput( slot, input )` is what it presses from the next tick until said again: a player's keys (moving, the camera, buttons, actions, slots' keys, intents), so every simulation runs it as a player. `RemoveBot` lets it go; `IsBot` says whether a slot is one. The `bots` mod is the one there is |
| `CanPossess` | whether a slot may drive a body: a character's body nobody drives, or a loose prop (not an item, a ragdoll, a container or anything static) |
| `Possess` | the player of a slot drives a body nobody drives (`IdleBodies` lists them) from the next tick; the body it drove stands where it is, nobody's, what it held put away; a dead one goes. The slot verbs (`Pressed( slot )`, `SlotTarget( slot )`) then mean the new body |
| `SetCharacter` | the player is one of the server's characters from the next tick (`declare.Character`: a `CbCharacter` scene of the mod's look): its capsule, state machine, hitboxes and movement ([characters.md](characters.md#characters-per-body)) |
| `SetMove` | sets one of a player's [movement parameters](#movement-parameters) (walk speed, jump, gravity, ...), or gives it back |

```cpp
// server_mods/jumper/jumper.cpp: a jump boost on Q, the whole mod.
class JumperMod final : public cb::mods::ServerMod {
	cb::mods::ActionHandle m_boost;
	cb::mods::EventHandle m_boosted;
public:
	const char* Name() const override { return "jumper"; }
	void Declare( cb::mods::Declarations& d ) override {
		m_boost = d.Action( "boost", "Q" );       // clients bind Q to it
		m_boosted = d.Event( "jumper.boosted" );  // reactions can play something on it
	}
	void Tick( cb::mods::Context& ctx ) override {
		for ( int i = 0; i < cb::kMaxPlayers; ++i )
			if ( ctx.InWorld( i ) && ctx.Pressed( i, m_boost ) ) {
				ctx.Push( cb::SlotTarget( i ), {}, { 0, 9, 0 }, cb::ImpulseVelocity );
				ctx.Emit( m_boosted, cb::SlotTarget( i ) );
			}
	}
};
std::unique_ptr<cb::mods::ServerMod> CreateMod_jumper() { return std::make_unique<JumperMod>(); }
```

Add the folder, re-run CMake, and the mod is in `cb_server --list-mods`. A file named `disabled` in
the folder keeps the mod compiled in but off ([Switched off by default](#switched-off-by-default)). The server sends every client
a **schema** on join: field names and types, event names, and action names with suggested keys. The
Godot client binds those keys (InputMap actions `cb_<name>`), and reactions refer to fields and events
by name.

The mods that ship:

| Mod | Declares | Rules |
|---|---|---|
| `combat` | `combat.health`, `.max_health`, `.dead`, `.kills`, `.deaths`; hears `combat.damage`, `combat.heal`, `game.round_start`; says `combat.hurt`, `combat.killed`, `combat.respawned` | the one place health lives: applies any mod's damage, credits the kill, leaves a ragdoll, brings the player back. NPCs (bodies a mod drives) are hurt and killed and can kill too, their health on their own board; bringing one back is its mod's (`Respawn`: full health again). See [The combat mod](#the-combat-mod) |
| `inventory` | `declare.Slots( columns x rows )` (8 x 4 by default: the options `inventory.columns`, `inventory.rows`, read with `declare.Option` while declaring); the field `inventory.columns` | the rules of [the inventory](items.md#the-inventory): a grid whose first row is the hotbar (the slots themselves, and selecting, moving and dropping, are the engine's); what a life starts with (the server's starter pack, then the player's starter gear: [items.md](items.md#what-a-life-starts-with)) and what a death takes back and drops. Its look: the hotbar, and the inventory screen on I (drag and drop, icons) |
| `melee` | the item `melee.bat` (its look: slot 3, each life starts with one, on the back put away, the pack `melee.hold`); the timer `melee.hot_left` (the bat's own, shared: its sheet sets it on a hit, M287); events `melee.swing`, `melee.hit`, the clip's markers `melee.strike`, `melee.done`; `combat.damage` | the bat, a sheet since M282 (step 5): the swing is `bat.cbsheet`, predicted: left mouse, `melee.swing` (the pack's Swing state starts on it), and at the clip's strike a box 1.9 m ahead where the player looks, pitch and all, finds the nearest player (nudged) and two loose bodies (knocked away): `melee.hit`; the next swing waits for `melee.done` (1.1 s: the clip alone says how long a swing is). The mod: out, the holder faces the camera; a hit on a player is 40 damage through `combat.damage`, and heats the bat for 2 s (`melee.hot`, its glow). In first person the same swing is seen from the eye (the item's `view_offset` and `view_rotation`; one arm drawn). Until M282 the swing was C++ (a fan of rays against posed hitboxes) and the look guessed it; a sheet's find meets capsules |
| `props` | action `spawn_prop` (F); its kinds `props.crate`, `props.beach_ball`, `props.plank`, `props.thruster` (its sheet: pushes while its owner holds Y), `props.balloon` (lifts), `props.button` (its prompt: E on it presses its owner's Y, the next lets go) (its look's: any map's to spawn) | F with empty hands throws a prop: the map's spawnable kind, else one of its plain kinds (crate, beach ball, plank), else (no package) a random box or sphere |
| `pickup` | actions `pickup` (E), `drop` (G); fields `pickup.target`, `pickup.prompt`, `pickup.hold`, `pickup.since`; event `pickup.used`; options `pickup.spawn_each`, `pickup.hold_seconds` | items lying in the world: near one, its prompt ("[E] Pick up Bat"); E takes it, G throws what the hand holds; an item property `pickup.hold_seconds` makes E a hold. Things with a [prompt](maps.md#a-prompt): E uses them (`pickup.prompt` 1 while one is the target). An item property `pickup.blocks` keeps E for the item in the hand |
| `expire` | option `expire.seconds` (60) | an item someone held and then left lying is removed after that long (0: never); picking it up stops the clock |
| `sneak` (off) | action `crouch` (C); field `sneak.sneaking`; option `sneak.speed` | the crouch: a pose and a slower walk ([below](#movement-parameters)) |
| `item` | events `item.use`, `item.use_failed`, `item.use2`, `item.hit`, `item.reload`; actions `use2` (right mouse), `reload` (R) | what using an item is called, whatever the item: the cues an item's own scene answers, which do not name it. For an item nothing rules it says `item.use` and `item.use2` on the press, so an item with no rules still has its look; a kind whose sheet has motions is ruled (`item.ruled`, which the server derives since M296; a mod may declare it too), and the cues are said by the item's sheet or its mod (the gun's: its sheet says `item.use`, `item.use_failed`, `item.reload`; the mod `item.reach` and `item.hit`) |
| `gun` | the guns' own fields `gun.rounds`, `gun.magazine`, `gun.reloading`, `gun.reload_left` (their sheets fire, reload and fill again, M287; this mod fills them on a new life or round); aims the holder (`ctx.Aim`); the item mod's cues, and `item.reach` (where a shot ended: the tracer); `combat.damage` | the rules of anything that shoots. **Which guns there are is not in the code**: every item of its look whose scene says `gun.damage` is one (`declare.ItemsOfLook()`), with `gun.magazine`, `gun.reload_time`, `gun.range`, `gun.kill_push`, `gun.prop_push`; its animation pack, holster and slot are the scene's too. **The trigger is the gun's sheet** (M282, step 5; `pistol.cbsheet`), predicted: `Fire` (a round off `gun.ammo`, `item.use`; its `cooldown` the time between shots; the item's `use` once a press, or while held for an automatic), `Dry` (empty: the click and a reload), `Reload` (R). The mod hears `item.use` and shoots: along the camera the player had when the sheet fired (`CastAim`'s `pressed`), against posed hitboxes, `item.reach` and `item.hit`; it keeps the gun's rounds and ends the reload, and says the gun's count to the holder wherever the board differs (a shot it refused is put right). A magazine is the gun's own: its rounds are the gun's field `gun.rounds`, which its scene declares with the full count (`CbItem.fields`). Shipped: the pistol (25 damage, 12 rounds, a press a shot). The rifle (14, 30 rounds, held) is a second scene whose files are local (licensed animations) |
| `mark` | `mark.found`; the item mod's `use2` and `item.use2` | a second use for an item that says `mark.range` (the pistol): a ray that harms nothing and names the player it finds. The example of a use added to items made in the editor |
| `secret` | `secret.number`, a private field; option `secret.numbers` | the example of a private field: off unless `--mod-option secret.numbers=1`; then each player is told a number from 1 to 99 that nobody else is sent |
| `dash` | `dash.charges`, `dash.max`; events `dash.started`, `dash.double_jump`; the item `dash.boots` and the motion set `dash.moves` | the example of [motions](motions.md), and of [a motion an item brings](motions.md#what-an-item-does): the dash is the boots' (every life starts with a pair, with the inventory mod), the double jump everyone's. a dash along where you walk and a second jump in the air, both run by every simulation from the player's input, so your own are predicted. The mod only keeps the charges: 2, one back every 2 s (`dash.charges`, `dash.recharge_seconds`). The second jump is off unless `--mod-option dash.double_jump=1` |
| `waves` (off) | fields `waves.wave`, `waves.left` (global); events `waves.started`, `waves.cleared`; options `waves.first` (3), `waves.grow` (2), `waves.most` (24), `waves.pause_seconds` (4), `waves.ring` (14), `waves.reach` (1.6), `waves.slot` (1) | NPCs in waves that grow: each stands up on a ring around the spawn with the brawl fist (run it with `brawl`), finds its way to the nearest living player on the navigation mesh and jabs it twice a second once within reach; the next wave comes once the last is down. Its dead are cleared after 2 s; combat hurts them and credits the kills |
| `possess` (off) | action `possess.nearest` (P) | a test of driving bodies: the key makes the player drive the nearest other body it may (a crate, a ball, a character's body nobody drives), within 15 m; the body it leaves stands where it is, nobody's |
| `cannon` (off) | the items `cannon.cannon` (key N) and `cannon.ball` from its look; events `cannon.fired`, `cannon.ball.smash`; option `cannon.damage` | walls broken by what hits them, with no blast. The cannon launches a 40 kg ball (0.75 m across) at 36 m/s (its sheet: a `launch` in the item's use); what a ball does to a wall is its scene's too (its CbItem's **Breaks walls**: 12 m/s, a 1.2 m hole at 30 m/s, on through with 0.6 of its speed), done by the simulation, so it is predicted; the mod's C++ only hurts a player a ball hits (`combat.damage`, by speed) |
| `flight` (off) | `flight.on`, `flight.fuel`; action `fly` (T); events `flight.started`, `flight.stopped`, `flight.thrust`; the motion set `flight.moves` | the example of [motions that hold](motions.md#motions-that-hold-the-flight-mod): T switches flight on and off, Space held in the air is a jetpack with a tank, Shift held while falling glides. All of it is the motion set; the mod only gives the first tank (`flight.fuel`). The jetpack is off unless `--mod-option flight.jetpack=1`. The whole mod is [switched off by default](#switched-off-by-default) |
| `grapple` | events `grapple.hook.used`, `grapple.fired`, `grapple.hooked`; `declare.Slots( 4 )`; the item `grapple.hook` from its look | the example of a probe, a force and a link; it holds anything but moves only its own player (its rope and pull do not react): all of it in the hook's scene and sheet (`client/scenes/prefabs/hook.tscn` and `hook.cbsheet`: the item, its `Throw` motion, a `cast` with a rope and a pull); used by its slot's key, where it is. The mod declares the two events |
| `brawl` | six skills from its look (`brawl.fist`, `.dash_strike`, `.uppercut`, `.slam`, `.guard`, `.telekinesis`); fields `brawl.combo` and the timer `brawl.combo_left` (the fist's sheet declares and sets them; the skills' cooldowns are their motions' own, M297); hit events | a brawler's kit, step 5's measure: what a skill does to bodies is its scene's (predicted); this mod turns the probes' hit events into `combat.damage` (a quarter on a guard), tosses whom the fist's finisher hits (`Toss`: a ragdoll at the sheet's shove, struck where the fist landed, breaking walls at `brawl.toss_break` m/s, up where it lands; not one guarding) and hurts whom a slam's shockwave finds (`brawl.slam.hit`: the slam's sheet waits for the ground, finds who is in its `Shockwave` region and throws them, on every machine). Telekinesis (M290): what it throws strikes someone (`brawl.tk.struck`, its sheet's mark): damage by its speed, `brawl.telekinesis` (20) at 30 m/s. A hit that kills strikes the ragdoll as hard as its sheet shoves (M275). With the fist out its holder faces the camera and the fist's box turns with the look (M279): a punch reaches up and down. `--mods inventory,combat,brawl` |
| `shop` | intent `shop.buy`; `shop.coins`, a private field; events `shop.bought`, `shop.refused`; option `shop.start` | the example of an [intent a mod declares](#intents-a-mod-declares): a screen on B with three buttons (a frag grenade 1 coin, a bat 1, a rifle 2); a player starts with `shop.start` coins (3) and gets one per kill |
| `chat` | the text channel `chat`; options `chat.max_length`, `chat.burst`, `chat.burst_seconds` | the example of [typed text](#typed-text): what a player types (T, Enter) is said to everyone with its name; a line is cut to 120 characters, and more than 4 lines in 8 s gets only the sender a "slow down". Off: start the server without it, or a `disabled` file |
| `chest` | the template `chest` (`declare.ContainerTemplate`: a static box with `chest.slots` slots, its look `scenes/prefabs/chest.tscn`); options `chest.count`, `chest.radius`, `chest.slots`, `chest.items` | the example of a [container](items.md#containers-chests): places chests on the ground around the spawn point (`ctx.FindTemplate`, `ctx.SpawnTemplate`, `ctx.CastRay` for the ground) and fills each (`ctx.Containers`, `ctx.PutInContainer`) |
| `frag` | the item `frag.grenade` from its look (slot 6, key H); events `frag.release`, `frag.thrown`, `frag.grenade.expired`, `frag.blast`; `declare.Slots( 6 )`; options `frag.damage`, `frag.radius`, `frag.push`, `frag.refill_seconds`, `frag.carry`, `frag.break_radius` (the hole: a wall's pieces whose centre is this close go; default half of `frag.radius`; 0: nothing breaks), `frag.rubble_seconds` (pieces go after this long; 0 keeps them); the global fields `frag.radius`, `frag.push`, `frag.break_radius`, `frag.rubble_seconds` (those options, for its sheet) | the fused grenade, the example of [an item's time being up](motions.md#things-that-fly-the-grenades), of [an item's own motion](sheets.md#examples-the-shipped-sheets) and of a [stack](items.md#stacks): three to a slot, thrown one at a time from the hand; it bounces, and when its time is up its sheet sets it off on every machine (the blast, the hole, what is loose thrown); the mod hurts who is near and gives them back one at a time while a player has fewer than three |
| `physgun` (off) | the item `physgun.gun` from its look (slot 9); `declare.Slots( 9 )` | the physics gun: hold the use button at a loose body to grab it, the wheel moves it nearer or further, E and the mouse turn it, the right button freezes it in place, R unfreezes the one looked at, R twice every one you froze. All of it is its sheet (`client/rules/physgun.cbsheet`): every simulation runs it, and what it does to bodies reaches every machine as the server's physics events, on the same tick. The mod declares only the item and its slot; every player starts with one (the default starter pack) when the mod runs |
| `vehicles` | its kinds `vehicles.buggy` (several bodies: a chassis, four `CbWheel`s, the front ones steering, a driver's seat and a passenger's), `vehicles.wheel` (driven from a seat), `vehicles.seat` (its `CbSeat`: E sits you down, W A S D drive what is joined to it, jump stands you up), `vehicles.passenger_seat` (you only ride) | no rules: how they drive is the engine's, from their nodes ([a mod's kinds](maps.md#a-mods-kinds)). `/spawn buggy` makes one; the tool gun puts the wheel and the seat on anything |
| `arena`, `test_ground`, `night`, `island` (each when its map is played) | a [map](maps.md#ours) each; no code | the slice's city block, the playtests' ground, a yard at night, an island of [terrain](maps.md#terrain) |
| `spawn` | the command `/spawn`; options `spawn.burst` (5), `spawn.burst_seconds` (5), `spawn.max_items` (100) | `/spawn NAME` in the chat puts an item or an entity in front of who typed it, the closest name there is (`/spawn crate`, `/spawn beach ball`, `/spawn pistl`); `/spawn` alone says what there is. An entity stands where its player looks, theirs (the caps count it, the tool gun's Z undoes it), and stays; an item lies there until E. A game that names its mods (the `tdm` preset) leaves it out. The example of [a command](#commands-players-type) |
| `toolgun` (off) | the item `toolgun.gun` from its look (slot 8); `declare.Slots( 8 )` | the tool gun: [E] the next tool, held the wheel of tools (the mouse points, letting go takes it) (weld, rope, elastic, axis, ball socket, no-collide, inflator, remover, duplicator: [RMB] copies, [LMB] a copy where you look; thruster, balloon and button: the props mod's, welded where you look; wheel: on an axle where you look; seat: welded, upright, facing your way, both the vehicles mod's); [Z], gun in hand or not, undoes the newest thing you made (`ctx.Undo`); [LMB] uses it on what is under the crosshair (a joint takes two clicks: the first thing, then the second or the level); [RMB] forgets the first click (the inflator: smaller); [R] lets go of every joint of what is under the crosshair. All of it is its sheet (`client/rules/toolgun.cbsheet`, which lists the tools a sandbox's tool gun has that a sheet cannot say yet); every player starts with one (the default starter pack) when the mod runs |
| `grenade` (off) | the item `grenade.shell` from its look (slot 7); events `grenade.release`, `grenade.thrown`, `grenade.blast`; `declare.Slots( 7 )`; option `grenade.refill_seconds` | the impact grenade, switched off (its `disabled` file; start it by name): thrown from the hand, it goes off on the first hard hit (`ctx.Hits`) |
| `deathmatch` | `deathmatch.score` per player; `deathmatch.phase`, `.seconds`, `.round`, `.winner`, `.kill_limit` for the game; `deathmatch.ending`, how the last round ended, a number the look has [the words](looks.md#saying-things) for; in teams `deathmatch.team_score_1` to `_4`, `.winning_team`, `.team_kill_limit`; events `deathmatch.round_end`, `game.round_start` | rounds: first to 10 kills, or the best score after 300 s; falling costs a point; everyone is frozen for a 6 s intermission, then the world is cleared, everyone respawns and scores reset. In teams (M276): a kill of another team's player scores for the killer's team too, and a team's 25 (`deathmatch.team_kills`) ends the round |
| `teams` (off) | `team.id` per player (shared); `teams.chosen` (private); `teams.count` for the game; the intent `teams.join` (a = the team); event `teams.joined`; option `teams.count` (2, up to 4) | players in teams (M276): each joining goes to the team with the fewest players, and picks its own on the team screen (M; M277: `scenes/ui/hud_teams.tscn`, team 1 Red, team 2 Blue). A team spawns within the map's place tagged `team1`, `team2` (a `CbSpawn`'s tag), on joining, on changing team and on coming back (heard from `combat.respawned`, so a tick after the respawn). What a team means is the others' (they declare `team.id` too): `combat` spares teammates unless `combat.friendly_fire` is 1, the brawl's finisher does not toss one, `deathmatch` scores teams, and its scoreboard lists the players by team (the only place teams are seen). Run by the `tdm` preset ([presets](#server-presets)) |
| `bots` (off) | nothing of its own: it plays with what the others declare, by name (the items `brawl.fist`, `brawl.dash_strike`, `brawl.uppercut`, `brawl.slam`, `brawl.guard`, `sword.blade`; the field `team.id`; the skills' motions, whether one is ready (`Context::PlayerMotion`, M297); the action `use2`; the intent `teams.join`); options `bots.fill` (0: none; the players a game is filled up to), `bots.skill` (0 to 1, 0.5) | bots that fight (M281; `Context::AddBot`): named "Bot 1", "Bot 2" ...; one joins a second apart while the game has fewer than `bots.fill` players, one leaves (from the bigger team) when a person joins and there are more; a bot in a team two bigger than another moves over. Each goes for the nearest player of another team who is up, along the navigation mesh, running while far, jumping when stuck. Each life it fights with the fist (jabs in reach, the dash strike from 4 to 7.5 m, now and then the uppercut, the slam from the air onto someone below, the guard when someone close starts an attack) or, one life in three, the sword (swings in reach, blocks when someone close starts a swing: in time, a parry). A reaction time and aim error by `bots.skill`. Run by the `tdm` preset (`bots.fill` 6) |
| `sword` (off) | the item `sword.blade` (its look: slot 6, each life starts with one, on the back put away, the pack `sword.hold`); the status `stunned` (a parry's, M288); events `sword.swing`, `sword.hit`, `sword.strike`, `sword.done` (its clip's markers), `sword.blocked`, `sword.parried`; options `sword.damage` (30), `sword.block_share` (0.2), `sword.parry_seconds` (0.2), `sword.stun_seconds` (0.8) | a sword (M279): the swing (left button) and the block (right button held) are its sheet's, predicted: at the clip's strike marker a box where the player looks, pitch and all, finds whom it meets. Out, its holder faces the camera, so the upper body bends with the pitch. The mod turns `sword.hit` into `combat.damage`: a fifth on someone blocking with a sword, facing the swing; nothing on a parry (the block up within 0.2 s of the hit), and the swinger reels (pushed back, slowed, no swing for 0.8 s) |

Mods cooperate through the board and through item properties (an item's `slot` tells `inventory` which slot
it lives in). They also cooperate through events: `gun`, `melee` and `brawl` say `combat.damage`,
`combat` answers with `combat.hurt` and `combat.killed`, `deathmatch` scores the kills, and its
`game.round_start` gives everyone full health (`combat`) and a full magazine (`gun`).

### Fields others see (the hybrid)

On a hybrid server (the default) a player's game is sent another player's character with only
the entity fields that are **shared** (M255); its own character and what it holds come with all of
them. So a field is its player's alone unless the mod shares it:

```cpp
m_score = declare.Field( "deathmatch.score", BoardType::Int, BoardScope::Entity, true ); // shared
m_health = declare.Field( "combat.health", BoardType::Int );                             // its player's
```

| | Shared | Not (the default) |
|---|---|---|
| Who is sent it | every client that gets the character | its player alone (the character's, or what it holds) |
| A look on another player reads | its value | 0 |
| Use it for | what looks show on others: a score in a list, a glow, a health bar over heads | the rest: cooldowns, ammo, what only its HUD shows |

- **A field any state machine reads is shared by itself**: every client runs the others' animation
  (M254), with their fields.
- Declared by two mods, a field is shared if either says so.
- **Shared in the shipped mods**: `combat.kills`, `combat.deaths`, `deathmatch.score` (the scores
  lists), `melee.hot` (the bat glows), and `brawl.combo` (the fist's state machine reads it).
- The inputs model (every client simulates every player) has every field everywhere: this is the
  hybrid's alone. A field that must stay secret even there is a [private field](#private-fields).

### Events others hear (the hybrid)

On a hybrid server an event goes where the entity it is at (`Emit`'s first entity) goes (M257):

```cpp
m_hurt = declare.Event( "combat.hurt" );          // with the character: those near it
m_killed = declare.Event( "combat.killed", true ); // everyone (the kill feed)
```

| An event | Who hears it | When |
|---|---|---|
| at a character, or at what one holds | the players whose games are sent that character | with its next update: at once when it is near, later when it is far |
| declared for everyone, or at nothing (0), or at the world's things (a crate, an item lying about) | everyone | in the frames, at its tick |

- **Old ones are dropped**: an event is sent with its character for half a second (30 ticks). A
  far character is sent a few times a second, so a player far from it may not hear all of it.
- **Something everyone must hear** (a kill feed, a round's end said at its winner) is declared for
  everyone: either mod declaring it so is enough. What everyone must keep (a score) is a
  [shared field](#fields-others-see-the-hybrid), not an event. Shipped: `combat.killed`,
  `game.round_start`, `deathmatch.round_end`.
- **What a character does itself** (its motions, its clip markers, using its slot's item) is heard
  by the others too: a player's own game says these itself (it predicts its own character) and is
  only sent what mods say at it.
- The inputs model has every event everywhere.

### Private fields

Every client that simulates has the whole world: it could not predict otherwise. So what one
player must not know about another cannot be a board field. A **private field** is told to its
owner alone:

```cpp
m_role = declare.Field( "cards.role", BoardType::Int, BoardScope::Private );
...
ctx.Set( SlotTarget( slot ), m_role, 3 );     // that player is told; nobody else is
```

| | An entity field | A private field |
|---|---|---|
| Lives in | the simulation's state (hashed, rolled back, recorded) | the server, per player slot |
| Sent to | every client (the hybrid: a character's to its player, and to others if [shared](#fields-others-see-the-hybrid)) | its owner only: a reliable message |
| A look reads it | for any entity | for the viewer's own player (`{cards.role}`, `cards.role == 3`); for anyone else it reads 0 |
| Predictions | `changes` apply | `changes` apply |
| State machines | can read it | cannot (the simulation does not have it; the bake and the server say so) |
| Recordings, view files | have it | do not: a recording watched later shows 0 |

- Per player, not per entity: the target of `Set` is a player (`SlotTarget`, or its NetId).
- A slot that is given up is cleared; a reconnecting player gets its values again with the welcome.
- As many private names as the mods declare, counted apart from entity and global fields.
- What happens in the world (where someone is, what they hold) is the simulation's and is not
  secret: every client simulates the whole world, so entities cannot be hidden from one.
- The `secret` mod is the example, and `net_private_fields` the check.

### Intents a mod declares

A screen's button can ask something of a mod ("buy offer 2", "vote for map 3") with no client
code: the mod declares the intent, a `CbClick` sends it, the mod answers.

```cpp
m_buy = declare.Intent( "shop.buy" );
...
for ( const IntentSent& asked : ctx.Intents( m_buy ) )   // who, and its numbers a and b
{
	ctx.GiveItem( SlotTarget( asked.slot ), ... );
}
```

| | What |
|---|---|
| Sent | in the player's own input: the code `kFirstModIntent` (32) + the intent's place in the schema, with two numbers (0 to 255) |
| Heard | `ctx.Intents( handle )`: each player who sent it, once, on the tick it arrives (a late or guessed input does not repeat it) |
| Answered | by the mod, on the server; not predicted: the screen shows the answer when the server's state arrives |
| A screen | `CbClick` `mod_intent = "shop.buy"`, `intent_a = "2"` (an expression: `slot.number` in a row); GDScript: `client.send_mod_intent( "shop.buy", 2, 0 )` |

- As many as 223 intents across the mods; the same name from two mods is one intent.
- The `shop` mod is the example, and `net_shop` the check.

### Typed text

Words a player types (chat, a team name, a vote) are text nobody authored, so they cannot be in a
look. The engine only carries them; what is said to whom is a mod's.

```cpp
declare.TextChannel( "chat" );
...
for ( const TypedText& typed : ctx.Typed() )            // who, which channel, the words
{
	ctx.Say( "chat", typed.text, typed.slot );           // to everyone, from that player
}
ctx.Say( "chat", "Slow down.", kNoSlot, typed.slot );    // the server's own words, to one player
```

| | What |
|---|---|
| Sent | a reliable message (`Text`), not the input: at most 200 bytes, printable, cut on a character |
| Heard | `ctx.Typed()`: everything typed since the last tick, into a channel some mod declared; at most 4 a tick from one player. Text for a channel nobody declared goes nowhere |
| Said | `ctx.Say( channel, text, from, to )`: from a player or from nobody (`kNoSlot`), to everyone or one player |
| Shown | the mod's look: a [`CbTextLog` and a `CbTextEntry`](looks.md#hud-nodes). No such mod, no box |
| Not | in the simulation, its hash, recordings or view files |

- The `chat` mod is the example, and `net_chat` the check.

#### Commands players type

A line that starts with `/`, on any channel, is a command: the server takes it out of what the mods hear,
so no chat says it.

```cpp
declare.ChatCommand( "spawn" );
...
for ( const ChatCommandTyped& typed : ctx.ChatCommands() )  // who, which channel, the command, the words after it
	if ( typed.name == "spawn" ) ctx.Say( typed.channel, "Spawned " + Make( typed.words ) + ".", kNoSlot, typed.slot );
```

- A command no mod declared is answered by the server, to whoever typed it, with those there are.
- One mod a command; every mod sees them all and answers its own. The `spawn` mod is the example, and `net_spawn_command` the check.

### Rows for a list

What a mod has to offer (a shop's offers, a vote's choices) is rows a HUD lists (M292): the mod
publishes them once, the look says how a row looks. Nothing is written twice.

```cpp
declare.Rows( "shop.offers", { "shop.name", "shop.price", "shop.cost" } ); // (the editor's names)
...
ctx.SetRows( "shop.offers", { { { "shop.name", "Bat" }, { "shop.price", "1" }, { "shop.cost", "1 coin" } }, ... } );
```

| | What |
|---|---|
| Sent | a reliable message (`Rows`): a list's rows, whole, to everyone when a mod publishes it again, every list to whoever joins. At most 32 lists, 64 rows of 16 fields; names 32 bytes, values 200 |
| Shown | a [`CbList` of rows](looks.md#lists) (`of` Rows a mod published, `rows` the list): a row's fields are its names, `{shop.name}` in a format, `shop.price` in a condition; `row.index` (from 0) and `row.number` (from 1). A `CbClick` in a row asks with `intent_a = "row.index"` |
| Not | in the simulation or its hash (view files keep them) |

- The `shop` mod is the example (its offers: those whose item a mod declares), and `net_shop` the check.

### The combat mod

Health, death and the next life, for every mod that hurts. A weapon does not own health and does
not know the other weapons: it declares the names it uses (the same name is the same event) and
talks to `combat` through them.

| A mod | Event | Carries |
|---|---|---|
| emits | `combat.damage` | a = attacker (0: nobody), b = who is hurt, value = damage, point = where, vector = the push the body gets if it dies |
| emits | `combat.heal` | b = who, value = health given back |
| emits | `game.round_start` | everyone alive, full health |
| hears | `combat.hurt` | a = the victim (said at it, so its state machine can flinch: M242), b = attacker (0: nobody), value = health actually lost, point |
| hears | `combat.killed` | a = killer (0: the world, a fall), b = who died |
| hears | `combat.respawned` | a = who is back (after dying, or with a new round) |

```cpp
// A weapon, in full: declare the name, say what you did.
m_damage = declare.Event( "combat.damage" );
...
ctx.Emit( m_damage, SlotTarget( slot ), hit.netId, 40, hit.point, push );
```

| Option (`--mod-option`) | Default | Meaning |
|---|---|---|
| `combat.max_health` | 100 | health at the start of a life |
| `combat.respawn_seconds` | 3 | from death to the next life |
| `combat.ragdoll_seconds`, `combat.ragdoll_cap` | 10, 16 | how long a body lies, and how many at once |
| `combat.fall_counts` | 1 | falling out of the world is a death (0: it is not) |
| `combat.friendly_fire` | 0 | teammates (the same `team.id`, not 0: the `teams` mod's) hurt each other (0: they do not; M276) |

- Events are heard a tick after they are sent: damage lands the tick after the hit.
- Without the mod (`--mods gun,inventory`) weapons fire and report hits, and nobody dies.
- Its look is its own package: the health bar, YOU DIED, the kill feed and the scoreboard
  (`scenes/ui/hud_combat.tscn`), and the red flash when you are hurt or die (`scenes/vfx/reactions_combat.tscn`),
  whatever weapon did it. A weapon's look keeps what is the weapon's (the hit puff, the hit marker).

Server operators tune mods with `--mod-option NAME=VALUE` (repeatable); a mod reads them with
`ctx.Option( "deathmatch.kills", 10 )`.

| Option | Default |
|---|---|
| `deathmatch.kills` | 10 kills to win a round |
| `deathmatch.round_seconds` | 300 |
| `deathmatch.pause_seconds` | 6 (the intermission) |
| `deathmatch.fall_penalty` | 1 point lost for falling out of the world |
| `gun.zone.<zone>` | damage multiplier for a hit zone of the character hit: `head` 2, anything else 1 |
| `pickup.spawn_each` | 0; N drops N of every item kind the mods declared around the spawn point at start |
| `pickup.hold_seconds` | 0 (a tap); how long E must be held to pick up an item whose mod does not say (see item properties) |
| `expire.seconds` | 60; an item that was held and then left lying is removed after this long (0: never) |

```bash
cb_server --port 7777 --mod-option deathmatch.kills=5 --mod-option deathmatch.round_seconds=120
```

## Breaking a wall

A map's [breakable walls](maps.md#walls-that-break) break only when a mod says so.

| Call | Does |
|---|---|
| `ctx.BreakablesNear( point, radius )` | the walls (whole, or what stands of them) with a piece's centre within `radius` of `point`, nearest first: one each, to give `Break` |
| `ctx.Break( wall, blast, speed, seconds, radius )` | a hole: the wall's pieces within `radius` of `blast` (0: all of them) fly away from it (and a little up) at `speed / (1 + their distance)`; the rest stand, static, and any that nothing holds up any more falls. `seconds` > 0: what goes is removed after that long |

| `ctx.IsBreakable( netId )` | whether it is a wall that breaks (whole, or a piece of one left standing): for a mod that hears what something hit |

- **By a blast**: the frag grenade blows a hole `frag.break_radius` across (2.5 m by default) in
  every wall near where it goes off, at `frag.push`: its sheet's `break` (every machine, the tick
  its time is up), the numbers the mod's options.
- **By what hits it**: an item whose scene says it breaks walls ([its CbItem's **Breaks
  walls**](items.md): the cannon ball's) knocks a hole where it meets one, in the simulation's own
  step. So the player who fired it sees the hole on the tick the ball arrives, as the server does.
  A mod could do the same from `ctx.Hits` (what its items ran into) and `ctx.Break`, but that runs on
  the server only: the player would see the ball bounce off whole for as long as its lead (a few
  ticks even at no ping), then the correction. A wall is still never broken by a bump: only by what
  a mod's item says breaks it.

## A push that turns

`ctx.Push( target, point, vector, mode )` acts at `point`. Through a body's centre it only moves it;
off the centre it turns it too, as a real hit would. No marker in the body is needed: the centre
is the body's own (`EntityTransform`, or a `NearBody`'s `position`), and the mod picks the point.

| To | Give as `point` |
|---|---|
| Move it without turning it | its centre |
| Make it tumble away from a blast | its centre, moved a share of its size (`NearBody::radius`) toward the blast and down |
| Spin it where a shot hit | the hit point (the pistol does) |
| Throw a fallen body, all of it | any point, with the mode `ImpulseThrow`: every part of the ragdoll gets the change of speed. (The other modes hit the part nearest the point, as a shot does: the rest only follows by its joints) |

- A small share for small things: the same offset turns a light, small body much faster.
- Players are not bodies the solver turns: a push on a living player only changes its velocity.
- **A body that a hit kills does not exist yet when the hit is dealt**: the combat mod hears of the damage on the next tick, and the ragdoll is made then. A mod that wants to throw it remembers the blast for a few ticks and throws the bodies that fall inside it (`NearBody::ragdollSince`), as the grenade does.

## How much a server may have

A mod's own code may do as much work as the host's machine allows: it runs on the server only,
and nothing measures it. What its mods *declare* is state that every client keeps, hashes and
rolls back, so that is what has a size, and the size is the mods' to choose.

| What | How many | What one costs |
|---|---|---|
| Fields (an entity's, the game's, a player's private ones) | as many as the mods declare, per scope | 4 bytes on every entity that has any field set; the game's and private ones, 4 bytes once |
| Motions | as many as the mods' sets have | 28 bytes on every player |
| Animation layers | as many as the character's state machine and the mods name | 40 bytes on every player, and a state machine sampled and blended per player per tick |
| Actions (keys of the mods' own) | 64 | a bit in every input; a packet carries only the bytes in use |
| Events | 65,535 names | nothing until one happens |
| Commands a tick | 1,024 (more wait for the next tick) | they travel in the frame everyone gets |
| Players | 1,023 (slots 0 to 1022) | a slot is two bytes wherever it is sent |
| Slots a player | 36 | |
| Item kinds, stances, sockets, animation packs, motion sets | about 255 each | an id of one byte |

- The server says what its mods asked for when it starts: `state the mods asked for: 41 fields an entity (164 bytes for one that has any), ...`.
- The numbers are part of what a session is (`SimConfig::fields`, `globalFields`, `motions`, `layers`): they go out in the welcome and in a replay's header, and every simulation sizes its state by them.
- What is left with a number is what a packet or a file writes it in (a field's number is 16 bits, an item kind's 8), and actions: an input is a record of one size, copied for every player every tick.

## Server presets

A server game the project ships is a preset (M276): `presets/NAME.cfg`, the server's arguments one
a line, and `cb_server --preset NAME` reads them as if written where `--preset` stands, so what
comes after it wins (`cb_server --preset tdm --map test_ground`). `#` starts a comment; a preset
names no other preset. The server looks next to itself (the build copies `presets/` there), in the
working folder, then in the checkout. In a playtest: `tools\playtest.ps1 -ServerPreset tdm`; in the
game: `--host-local --preset=tdm`.

| Preset | What |
|---|---|
| `tdm` | team deathmatch, the slice ([ROADMAP step 4](../ROADMAP.md#4-the-slice)): `inventory`, `item`, `pickup`, `expire`, `chat`, `combat`, `brawl`, `melee`, `sword`, `deathmatch`, `teams`, `bots` on `arena` (M278), two teams to 25, bots filling it up to six players (M281) |

## Switched off by default

These ship but do not run unless a server asks for them. Nothing was deleted.

| What | Switched off by | Switch it on |
|---|---|---|
| The `sneak` mod (the crouch, C) | the file `server_mods/sneak/disabled`: the mod is compiled in, and `cb_server` leaves it out of its default mods | name it: `cb_server --mods combat,dash,...,sneak`, or delete the file and re-run CMake |
| The double jump (a motion of the `dash` mod) | the server option `dash.double_jump`, 0 by default: the motion's condition reads `dash.double_jump_on`, which the mod publishes | `cb_server --mod-option dash.double_jump=1` |
| The `flight` mod (T flies, Shift glides) | the file `server_mods/flight/disabled`, like `sneak` | name it: `cb_server --mods combat,dash,...,flight`, or delete the file and re-run CMake |
| The jetpack (motions of the `flight` mod) | the server option `flight.jetpack`, 0 by default: the motions' conditions read `flight.jetpack_on`, and the fuel gauge hides without it | run the `flight` mod, with `--mod-option flight.jetpack=1` |
| The `grenade` (the impact grenade, J), `cannon` (N), `possess` (P takes over the nearest body) and `waves` (NPCs in waves; run it with `brawl`) mods | their `disabled` files, like `sneak` | name them in `--mods`; in the game, `--host-local=...` or `tools\test_mod.ps1 -Mod waves` |
| The `teams`, `sword` and `bots` mods | their `disabled` files, like `sneak` (`bots` adds none until `bots.fill` is given) | the `tdm` preset, or name them in `--mods` |

- **A whole mod**: the `disabled` file. `cb_server --list-mods` marks it, and `--mods` can still name it. Net tests run it only when they name it (`test.mods`); they leave out the `brawl` kit too, which runs by default but takes the hotbar's first slots.
- **A part of a mod**: a server option the mod publishes as a field, and a condition on it. That is the pattern for any motion a server should be able to switch: the rule is the server's, the motion asks.

## Movement parameters

How players move is a set of values, not constants in the engine (`src/sim/move_params.h`).

| Parameter | Default | Meaning |
|---|---|---|
| `walk_speed`, `sprint_speed` | 3, 6.5 m/s | speed on the ground, without and with sprint |
| `accelerate` | 12 | how fast the speed is reached: per second, times the speed asked for |
| `friction`, `stop_speed` | 6, 1 | how fast a grounded character slows down; below `stop_speed` it stops |
| `air_control` | 0.3 | the share of `accelerate` a character has in the air |
| `gravity`, `jump_speed` | 18 m/s², 6.5 m/s | the fall, and the speed a jump starts with |
| `turn_rate` | 12 rad/s | how fast the body turns toward where it walks (freelook) |
| `max_fall` | 0 | the fastest a character falls, in m/s; 0: no limit |
| `air_friction` | 0 | how fast a character in the air slows down, per second, in every direction; 0: not at all |
| `move_frame` | 0 | 0: the movement input moves along the ground. 1: along the camera, pitch included (flight) |
| `airborne` | 0 | 1: the character is in the air whatever is under it (on a hook): no ground friction, no jump, the in-air animation. The ground still carries it, so it does not sink; it lands when the parameter is gone |
| `mass` | 80 kg | what the character weighs: against the props it walks into (the two trade momentum), under a motion's force in newtons, and on a rope ([Weight](motions.md#weight)). 1 to 10,000 |
| `max_slope` | 50 | the steepest ground that holds the character up, in degrees: on steeper ground (a ramp, the side of a ball) it slides down and cannot walk or jump up it. 90: any (as before M190). Unity starts at 45, Unreal at 44.8 |

| Who sets it | How | Wins over |
|---|---|---|
| The engine | the defaults above | |
| The server | `cb_server --move walk_speed=4` (repeatable) | the engine |
| The character | `movement` on its `CbCharacter`, baked into `anim.cfg` ([Making a character](characters.md#making-a-character)) | the server |
| A mod | `ctx.SetMove( target, MoveParam::WalkSpeed, 1.5f )`, back with `ctx.ResetMove( target, MoveParam::WalkSpeed )` | the character, for that player |

```cpp
// server_mods/sneak/sneak.cpp: a crouch is slow, and does not run.
ctx.SetMove( target, MoveParam::WalkSpeed, speed );
ctx.SetMove( target, MoveParam::SprintSpeed, speed );
...
ctx.ResetMove( target, MoveParam::WalkSpeed );
ctx.ResetMove( target, MoveParam::SprintSpeed );
```

- **The first three are one set**, the server's (`SimConfig::move`): it goes to every client in the welcome and into recordings, and the server prints what differs from the engine's when it starts (`movement: walk_speed = 4`).
- **A mod's value is the player's own**: simulation state, hashed and rolled back, so every client moves that player the same way. A respawn keeps it; only the mod gives it back.
- **Values are clamped** to the parameter's range (`MoveParamInfoOf`); what is not a number is ignored.
- **Reading**: `ctx.Move( slot, MoveParam::WalkSpeed )` is what the player moves with now.
- **Not predicted**: `SetMove` is a command, so the change reaches the player's own simulation with the frame. That suits a change that lasts (a crouch, a slow, a heavy item). Movement that must answer a press at once is a [motion](motions.md), which can also set parameters for as long as it lasts.
- **Not a parameter**: the capsule's size (hitboxes, the camera and the hover all go by it).
- The `sneak` mod's speed is the server option `sneak.speed` (1.5 m/s; 0 leaves the speeds alone). The mod is [switched off by default](#switched-off-by-default).

## Hit zones

Shooting at the crosshair is `ctx.CastAim( slot, range, hit, origin, direction )`, two rays:

| Step | Ray | Why |
|---|---|---|
| What is aimed at | from where the player's line of sight starts (`ViewPosition`), along the camera's direction | the camera's choice: the character's eye height above its feet in first person (only for a character with a first-person camera), the pivot above the body behind it, 0.45 m to a side over a shoulder (`PlayerInput::view`) |
| What is hit | from the posed eye (`HeadPosition`: the character's first-person camera or Eye marker as posed; else its head; else the top of its capsule) to that point | the body's: whatever is between the eye and the target stops the shot, even where the camera sees past it |

The client sends only which view it uses and where it looks; both origins are computed by the
server from the simulation, so a shot cannot start anywhere the player is not.

Gameplay mods cast rays with `ctx.CastRay`. Players are hit by their character's hitboxes, posed
from the simulation's animation state at that tick, and `hit.zone` names the zone. Only the server
does this (mods run there), so hit tests cost clients nothing and never enter the rolled-back
simulation. The `gun` mod multiplies its damage by `gun.zone.<zone>`.

## A mod's project

Each mod's look is a Godot project of its own, `server_mods/<mod>/client/` (a character's
`characters/<name>/client/`, a player's own mod `mods_src/<name>/`), all laid out the same:

| Folder | Holds |
|---|---|
| `rules/` | the [rules sheets](sheets.md) (`.cbsheet`) and their tests (`.cbtest`, which Godot's file list does not show) |
| `scenes/` | what is made in Godot: items, kinds, [maps](maps.md#a-map-of-your-own), HUDs, effects, animation packs, motion sets, characters |
| `assets/` | what is brought in: sounds (`assets/sfx/`), clips (`assets/clips/`), models |
| `addons/cinderbox/` | the SDK's: the extension and the placeholder skeleton. Never part of the mod |
| `.cinderbox/` | everything baked (`items/`, `kinds/`, `maps/`, `motions/`, `anim/`, `characters/`) and the names the server's mods declare. Godot hides it; nobody edits it; commit it |

**What a scene is, its root says**, so folders under `scenes/` are the modder's own (ours are
`prefabs/`, `ui/`, `vfx/`, `animations/`, `motions/`). Three things go by name:

| Name | Means |
|---|---|
| `hud_*.tscn` | a HUD shown all the time, over the game's (any other HUD is an item's, which names it) |
| `reactions*.tscn` | world reactions |
| `scenes/vfx/NAME.tscn`, `assets/sfx/NAME.wav` | what a sheet's `effect NAME` and `sound NAME` mean; another file by its full `res://` path |

**In the game** a mod's files are under `res://mods/<mod>/`, so two mods may name their files alike.
What a file names (`res://rules/fist.cbsheet`, `sound hit`) is its own mod's when the mod has it, else
the game's. To draw something in the place of the game's or another mod's, put it in `restyles/`
([client mods](looks.md#client-mods)).

**In the editor**, nodes the game takes have orange icons; one whose icon is still Godot's own colour
is left out of the mod (publishing says so).

### A mod without code

A mod needs no C++: a folder with a `client/` project alone is a mod, and its package is all of it. Its
items (with their sheets, fields and poses), its kinds, what its sheets declare, its HUDs and its maps run.
`vehicles` and the maps (`arena`, `test_ground`, `night`, `island`) are such mods.

- **It runs** when the server is built with its folder there, as a mod with code does; or by name, from its
  package alone: `cb_server --mods vehicles,combat`.
- **One with a map** runs only when its map is played (`--map night`), or when `--mods` names it.
- **What still needs code**: rules that are no item's, kind's or HUD's (a round, a shop, a chat command).

## Packages

A mod's **look** (reactions, HUD, meshes, sounds) is a package, like a Steam Workshop or
Counter-Strike mod. **Game servers never send it**: a server only announces which package each of its
mods needs (a name and a SHA-256), and players get that exact package from the workshop: subscribed
beforehand, or fetched when they connect.

| Piece | Where |
|---|---|
| The package's source | `server_mods/<mod>/client/`, a Godot project next to the mod's code ([its layout](#a-mods-project)) |
| Publishing | `tools\publish_mod.ps1 -Mod <mod>`: imports and bakes the project, cooks it (step 6b: a `.cbpackage` of the simulation's files and sheets, which the server reads, and the looks, HUDs and sounds, which the game builds with our code; no Godot pack since M305: what cannot be cooked stops the publish, said), names it by the cooked file's SHA-256, installs it into the local workshop, writes `server_mods/<mod>/package.cfg` (commit it) |
| Subscribed packages | kept: `user://workshop/<mod>/<sha256>.cbpackage` (`%APPDATA%\Godot\app_userdata\Cinderbox\workshop`, or `--workshop=DIR`) |
| Cached packages | fetched on connect: `user://cache/<mod>/<sha256>.cbpackage` (or `--cache=DIR`); at start, what was not used for 30 days goes, then the least recently used past 2 GB (and the packs packages carried until M305, once unpacked to `user://cache/packs/`) |
| The workshop store | where missing packages come from: for now a folder of the same layout (`--store=DIR`, or Settings > Workshop store). `godot/workshop.gd` is the one place a real store plugs in: Cinderbox's own, not Steam ([ROADMAP.md](../ROADMAP.md#6b-cooked-packages)) |
| Into a store | only through its check (M305.2): `cb_store add STORE FILE.cbpackage` (or `publish_mod.ps1 -Store DIR`) reads it with the package reader and holds it to the store's limits (16 MB, 100,000 triangles, 200,000 vertices, 32 MB of textures, 2 minutes of sound, 4096 parts; one with a map 128 MB, 2 million triangles and vertices, 256 MB of textures, 40,000 parts; `--max-...` to set the first), then writes it at `<mod>/<sha256>.cbpackage`; what it refuses never reaches the store. `cb_store check STORE` checks every file there again |
| What the server announces | the hash from `bin/packages/<mod>.package` (the build copies `package.cfg` there; `--packages DIR` to use another folder) |

Joining a server from the menu:
1. **Asked first** (an `InfoRequest` on the game port: the asker never becomes a player). The server
   answers with its map, its players and the packages it needs.
2. **The server panel** lists each package: Subscribed, In the cache, Downloads on connect (its size),
   or Not available (not in the store: Connect is off). Subscribe on a row keeps a package.
3. **Connect** (bottom right) fetches what is missing from the store into the cache, checks every
   file against its hash, then joins.
4. Packages load after the base game and **before your own mods**, which load again last, so you can
   still restyle what a package ships. Their `hud_*.tscn` are laid over the game's HUD.
   Each is read by the package reader (everything checked before anything is used) and used from what
   it holds: our code builds its looks and HUDs, Godot gets its sounds' samples (M305: no Godot
   loader or parser sees a package's bytes; it carries no pack). Your own mods are packages
   too (M305.1), read the same way by `boot.gd`.

Joining without the menu (`--host`, a link later) fetches from the store the same way; a package the
store has not got ends the attempt, naming it.

After changing a mod's client project, publish it again and rebuild: the new hash is what servers
announce, and older copies stay in the workshop for servers that still announce them.

## The SDK

A mod's look is made in a Godot project of its own, made from the **SDK project** (`sdk/`):

```sh
cmake --build --preset godot-export
powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Setup         # fill sdk\ itself
powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New mymod     # server_mods\mymod\client
```

| It gives the project | For |
|---|---|
| the extension | the `Cb*` nodes, the bakers, the Cue Preview panel |
| the placeholder (`addons/cinderbox/placeholder/`) | a placeholder skeleton (no model: the editor draws its bones) and its locomotion clips, to author animations and state machines on |
| starter scenes and sheets named after the mod | an item, world reactions, a HUD, a motion set, and an animation pack: the default tree in full, replacing the upper body |

None of the SDK's parts are packed into the mod. [sdk/README.md](../sdk/README.md) has the steps, what
is shipped, and what the SDK does not do yet. The rifle's (local) project is one.
