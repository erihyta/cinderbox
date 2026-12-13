# Motions

What a mod adds to how players move (a dash, a double jump, flight, a jetpack, a grappling hook), predicted like walking is. Part of the [manual](../README.md#the-manual).

## Why they exist

| | A mod's command (`Push`, `SetMove`) | A motion |
|---|---|---|
| Decided by | the server mod's C++, each tick | data every simulation runs: the server's and each client's |
| Reaches your own screen | a round trip after the press | on the tick of the press |
| A wrong guess | does not happen: nothing is guessed | rolled back, like a mispredicted step |
| Good for | what lasts and need not be instant (a crouch's speed, knockback from a hit) | what must answer a key at once (a dash, a second jump) |

A motion is to movement what a [`CbReaction`](looks.md#reactions) is to the look: *on a press, on a
cue, or while conditions hold, do this to the player (and to what it reaches)*. It is authored in Godot, baked to text, sent in the schema
and run by the simulation, the way a character's [state machine](characters.md#state-machines) is.

**A motion is an ability of a sheet** (the language: [sheets.md](sheets.md#abilities); version 1's
motion blocks until M312). Until M268 it could also be a tree of nodes (`CbMotion`,
`CbProbe`, `CbImpulse`, `CbForce`, `CbLink`, `CbMove`, `CbLaunch`); no mod used them after M243, and
they were deleted.

```
a sheet's abilities ──the server compiles them──> the motions (M294: from the mod's sheets and
   (the editor's bake records the parts       the parts its bake recorded, .cinderbox/motions)
    of the scene they name)
                                                     │ the schema (welcome, recordings)
   your press ──> your simulation runs the motion ───┤
                  the server runs the same motion  ──┘   same input, same state, same result
```

**Hitting other players** (the hybrid network model, M250): a find or a probe meets the other
players where your game showed them when it ran, up to `cb_server --lag-compensation` ms back
(500 by default); the level and the props as they are. A punch that lands on your screen lands.

## The two halves

| Half | Where | What |
|---|---|---|
| The rules | `server_mods/<mod>/<mod>.cpp` | declares the action, the fields and the events the motions name, names the set (`declare.Motions( "dash.moves" )`), and decides who may: a field a condition reads |
| The motions | `server_mods/<mod>/client/scenes/motions/<name>.tscn` | a `CbMotionSet` with a `CbRules` sheet (a `player` file) under it; saving the scene bakes it (the parts of the scene its motions name: the server compiles the sheet, M294) |

```cpp
// server_mods/dash/dash.cpp: the names, and how many dashes a player has. Not the dash, not its key.
m_charges = declare.Field( "dash.charges", BoardType::Int );
m_started = declare.Event( "dash.started" );
m_moves = declare.Motions( "dash.moves" );
...
ctx.Set( SlotTarget( slot ), m_charges, charges + 1 );   // one back every 2 s
```

```
Moves        CbMotionSet   motion_set "dash.moves"              (scenes/motions/dash_moves.tscn)
└── Rules    CbRules       rules/dash_moves.cbsheet:

cbsheet 2
player dash.moves
from dash: double_jump_on, double_jump

ability DoubleJump
    starts when jump pressed and not grounded and double_jump_on
    charges 1, refill when grounded
    do
        emit double_jump
        push owner up to 6.5 m/s, vertical
```

## The parts

An ability says how it starts and its settings on its first lines (*when*, *for how long*), and
its lines under them (*what happens to whom*): [sheets.md](sheets.md#abilities).

| To make | In the block |
|---|---|
| A dash, a double jump, a shove | an `impulse` |
| A jetpack, a wind, a conveyor, a brake | a `force` (a `while` motion, or one that `lasts`) |
| A grappling hook | a `cast`, and under it a `force` toward what it holds and a `link` |
| A grenade, a thrown ball, a rocket | a `launch` ([Things that fly](#things-that-fly-the-grenades)) |
| A tractor beam on a prop, a winch | a `cast` that holds bodies, a `force` on what it holds |
| Two players bound together | a `link` on a field the server mod writes the partner into |
| Flight, a glide, a slide | nothing but `move` lines (movement parameters while it is on) |
| A shockwave, a punch that hits all in front | a `find` and what happens to each thing found |

## What an item does

Under a `CbItem`, a sheet's abilities that start on its use are what using the item does (its own
key, or the use button with it in the hand):

The boots' sheet (`server_mods/dash/client/rules/boots.cbsheet`, a `CbRules` under the item):

```
cbsheet 2
item dash.boots
from dash: started

ability Use
    starts when use pressed and dash.charges > 0
    cooldown 0.4 s
    do
        dash.charges -= 1
        emit started
        push owner along move to 11 m/s, horizontal
        movement friction 0, for 0.18 s
```

**An item's use** is what its abilities start on: `starts when use pressed`, or `runs while use held`
for an item used while its key is held (the guard). (Until M294 the `CbItem`'s **When used** fields
joined it; they went: a use is its sheet's.)

**An ability** (`ability NAME`) in a sheet under an item or a `CbMotionSet` is a whole motion as
text: steps that wait (`wait until grounded`, `wait 0.5 s`, `wait until X or T`), `if` / `else`,
`end`, and a start that happens once as its condition turns true (`starts when`). The language:
[sheets.md](sheets.md).

```
# rules/slam.cbsheet (abridged): a dive, and where it lands said on the tick after it touches the ground
ability Slam
	starts when use pressed and not grounded
	cooldown 5 s
	lasts 3 s
	do
		emit slam.started
		push owner down to 25 m/s, vertical
		wait until grounded
		emit slam.landed
```

```
# rules/boots.cbsheet (abridged)
ability Use
	starts when use pressed and dash.charges > 0
	cooldown 0.4 s
	do
		dash.charges -= 1
		emit started
		push owner along move to 11 m/s, horizontal
		movement friction 0, for 0.18 s
```

| Line | Is |
|---|---|
| `starts when use pressed [and CONDITION]` | what must hold for a use to do anything |
| `NAME -= V`, `cooldown`, `emit` | the fields a use changes, the seconds between two, the event it says |
| `push`, `force`, `movement`, `launch`, `let`, `for each` ... | what an ability's lines do ([effects](#effects-on-whom-in-which-direction), [sheets.md](sheets.md#what-a-line-does)) |

- **An item's abilities are its sheet's.** (The boots, the slam, the guard and the dash strike were nodes once;
  converted to sheets, their `.cinderbox/motions/*.cfg` came out the same.)

- **One motion**: the item's motion named `Use` (the server compiles it from the sheet): in a
  condition `motion.<kind>.Use`, in a sheet `active <kind>.Use` (the boots' pose weighs by `motion.dash.boots.Use`), for a
  `CbLinkLook` `<kind>/Use`.
- **When**: on `<kind>.used` (the press, or the use button's), or for an item used while held, for
  as long as it is (`using.<kind>`).
- **For who has it only**: the use is the holder's own, so nothing else is asked.
- **Other blocks of an item's sheet** are for whoever has it out (`for carrier`: whoever carries
  it); movement with no item is a motion set's, which everyone has (the double jump, flight).

## When, how long, what changes

| Group | In the block | Meaning |
|---|---|---|
| When | the trigger | **`on press ACTION`**: once, when the action goes down (a dash). **`while EXPRESSION`**: every tick it holds (flight, a glide, a jetpack). **`on EVENT`**: once, when the mod event is recorded at the player (a stun a server mod starts). **`when EXPRESSION`**: once, as it turns true |
| | `ACTION` | one a server mod declares (`dash`), or the engine's `jump` / `sprint`. Held, it is one press |
| | `EVENT` | a server mod emits it at the player, so the start is the server's and comes with the frame; from then on every simulation runs the motion |
| | `if EXPRESSION` | [expressions](looks.md#expressions) that must all hold on the player before this tick's movement. They read what a state machine reads (`grounded`, `airborne_time`, `speed`, `vertical_speed`, a field, an item kind held or `carried.<kind>`, a stance, another motion being on: `motion.<name>`), whether a key is down (`held.jump`, `held.dash`) or went down this tick (`pressed.dash`), `linked` (a probe of the player's is out), `link_distance` (metres from the player's chest to the point its probe holds; 0 with none) and, in a guard, `holding` (the motion's own probe holds something) |
| | `cooldown S` | seconds between two uses; for a `while`, between its end and its next start |
| Uses | `uses N` | how many before a refill. Not for a `while` |
| | `refill ground`, `refill after S` | back when the player stands, or that long after the last use |
| While it lasts | `lasts S` | how long the motion is on after it starts (with a cast: after it takes hold). A `while` is on while its expression holds |
| | `until EXPRESSION` | any of which ends it (`pressed.grapple`, `not held.grapple`). With one, or with a cast, and no `lasts`, the motion is on until something ends it. Not for a `while` |
| | `move PARAMETER VALUE` | [movement parameters](server-mods.md#movement-parameters) the player has while it is on (`friction 0`). They win over the server's, the character's and a mod's `SetMove` for that long |
| When it happens | `change` | fields of the player: `dash.charges -= 1` (`-=`, `+=`, `=`), written like a [prediction's](looks.md#predictions). In a `while`, `-=` and `+=` are per second, said in the line, and need a Float field (`flight.fuel -= 30 per second`), and `=` is set when it starts |
| | `emit EVENT` | a mod event at the player; under a cast, when it takes hold. A `while` emits it when it starts |

- **Order**: a tick runs the frame's commands, then each player's motions (in the schema's order), then the mover. So a `Set` from the mod and a `change` from a motion in the same tick both count.
- **Conditions read the fields as the tick found them**: a motion that changes a field does not start another until the next tick. That is what makes a toggle of two motions (`FlyOn` if not `flight.on`, `FlyOff` if `flight.on`) one switch a press.
- **A player's slot changes nothing** (M212): every player's motions run before anyone moves, so a `find` or a probe sees everyone where the tick found them, and a velocity read of another player is what it had then. What a motion does to another player (an impulse, a force, a rope's pull) lands after that player's own motions, on the same tick: a shove on a player who dashes this tick is added to the dash, not wiped out by it. Pushes from several players on one player add up, in slot order.
- **A frozen or dead player** does none; a key held through a freeze is not a press when it ends. A player that dies (or goes down) has every motion that was on end on that tick, with its `atend` lines; one waiting for its next step never takes it.
- **As many motions as the mods' sets have**, all together: a player carries 28 bytes for each.
- **In the editor**: the sheet editor marks a line that cannot run, with why, as it is typed; a set that cannot bake says so on its `CbMotionSet`, and the bake stops.
- **Names the editor cannot check**: the action, fields and events are the server mod's. One no mod declares makes that part do nothing (the motion never happens, the change is skipped, nothing is emitted), and the server says so when it starts.

## Effects: on whom, in which direction

Every `impulse`, `force` and `link` has the same two questions ([sheets.md](sheets.md#places-and-directions): a sheet's `push`, `force`, `link`).

| `on WHO` | Acts on |
|---|---|
| `self` | the player whose motion it is |
| `target` | what a cast holds (a prop or a player, at the point it holds; the world takes nothing), or what a find found |
| `FIELD` | the entity a field of the player names (`bind.partner`), which the server mod writes. Names nothing: the effect does nothing |

| `along DIRECTION` | The direction |
|---|---|
| `look` | where the camera looks, pitch included |
| `move` | WASD, relative to the camera; the facing when none is held (the default) |
| `facing`, `up` | where the body faces; straight up |
| `world (x, y, z)` | as given |
| `to` | from the player to the target; for an effect on the player itself, to what its cast holds. A pull |

The direction is always the acting player's own: "look" on another player pushes it where *you* look.

### `impulse`

Once, when its step starts (under a cast: when it takes hold).

| Word | Meaning |
|---|---|
| `impulse VALUE` | the change of velocity, m/s (up to 200), whatever the target weighs (`kind momentum`: N·s, shared out by weight) |
| `replace` | what of the target's velocity is cleared first: `nothing`, `vertical`, `horizontal`, `all` |

### `force`

Every tick its step is on.

| Word | Meaning |
|---|---|
| `kind` | `acceleration` (the default): m/s², the same for everything (a jetpack). `force`: newtons, divided by what the target weighs (a hook's pull). (A force toward a speed, a conveyor or a brake, is `steer ... speed S strength A` since M296: the speed it brings the target's velocity to, by at most A m/s per second.) |
| `force VALUE` | how hard |
| `top S` | a top speed along the direction, past which it pushes no more |
| `ramp S` | seconds over which it rises from nothing to its strength |
| `react` | the other end takes the same momentum the other way: the player, when the force is on something else; what the cast holds, when it is on the player. With velocity, `top` is then how fast the two close on each other, and each takes its share by weight |

- **A ramp hides latency.** Other players see your press a moment late; a force that takes 0.15 s to arrive is still weak when they catch up, so little has to be corrected. It is also what makes a pull feel heavy.
- **A pull upward wants the Velocity kind.** A force toward a point that is above and far off has only its upward part against all of gravity: 24 m/s² at 18 degrees is 7.5 m/s² up, gravity is 18, and the player is dragged along the floor until the line is steep (0.97 s for a hook 2.5 m up and 8 m away). Velocity brings the speed along the line to its target whatever gravity takes meanwhile: the same hook lifts after 0.25 s. Its `strength` has to be well above gravity over the sine of the shallowest angle (120 here). Gravity still acts across the line, so the player still swings.
- **A zip line turns gravity off.** With gravity on, the pull keeps the speed *along* the line and gravity keeps dragging the player *off* it: the line swings steeper before the climb is felt (a hook 6 m up and 8 m away: 0.5 m of rise after 0.68 s). `move gravity 0` makes the path the straight line to the point: the same hook lifts 0.5 m in 0.33 s, and the speed is the same at any angle. Gravity is back the tick the motion ends.
- **`react` is what makes weight count**: hooked to a crate, the crate comes to you; hooked to something ten times your weight, you go to it.

### `link`

A rope between the player and the target, every tick its step is on. Slack, it does nothing. Taut,
the two come back to its length, and what that takes is shared by what they weigh: the world gives
nothing (you swing), a light crate trails behind you, of two players the lighter is dragged more.

| Word | Meaning |
|---|---|
| `on` | what the cast holds (the default), or the entity a field names. Not the player itself |
| `length L` | metres. 0: as long as the two are apart when the cast takes hold (a motion without a cast has to give one) |
| `reel S` | with a length of 0: metres of rope taken in a second (never shorter than a metre) |
| `alone` | the rope moves the player only: what it holds is as the world |

## Weight

Players weigh something: `mass` is a [movement parameter](server-mods.md#movement-parameters) (80 kg).

| Where it counts | How |
|---|---|
| Walking into a prop | none since M246: a solid prop stops you, one [pushed by characters](maps.md#who-pushes-what) is shoved by your pusher; a falling body pushes you out by its share of the two weights |
| A `force` of kind `force` | newtons divided by the mass |
| A `react`, a `link` | shared by the two masses |
| A ragdoll | weighs what its player did |

- **Who sets it**: like any parameter. The server (`--move mass=120`), the character, a mod (`ctx.SetMove( target, MoveParam::Mass, 300.0f )` for a suit of armour), a motion's `move mass ...` (heavy while it is on).
- **The controller stays kinematic**: a player is still moved by the mover, not by the solver; the mass decides what its contacts and effects exchange. A player is not knocked over by a prop.
- **Props** weigh their shape's density times its volume (40 kg/m³ unless the map says otherwise: a 1 m crate is 40 kg).

## Probes, forces and links: the grapple mod

A probe is a line a motion throws at what the player looks at: a sheet's
[`let`](sheets.md#queries) (`first … along aim`, at once; `line … speed V`, flying), which can also sweep a ball.
`server_mods/grapple` is an item whose sheet has the hook's motion, its pose, and a look. Its C++
declares the two events; the scene and its sheet say the rest, a hook for every life among it.

The hook is an [item with its own key](items.md#using-an-item) (`scenes/prefabs/hook.tscn`, a `CbItem`
with `use` "Once a press" and `use_key` Q): the key uses it where it is, nothing comes into
the hand (or select it and press the use button), and the engine records `grapple.hook.used` on that tick in every simulation. The motion
starts on that event, and ends on the same event, so the throw is predicted like any press.

```
Hook          CbItem     kind "grapple.hook", use: once a press, use_key Q, slot 4   (scenes/prefabs/hook.tscn)
│                        animation_pack grapple.hook_arm: the left arm's throw, while motion.grapple.hook.Throwing
└── Rules     CbRules    rules/hook.cbsheet:

ability Throw
    starts when use pressed and not linked
    ends when use pressed or jump pressed              # using it again, or a jump, lets go
    lasts 2 s                                          # it holds 2 s at most
    do
        emit fired
        let hook = line along aim within 40 m, speed 80 m/s, holds level bodies characters   # flies at 80 m/s
        while hook                                     # while it holds what it met
            emit hooked                                # said where and when it takes hold
            link with hook, reel 4 m/s, alone          # a rope to it, reeled in; moves the player alone
            force owner toward hook by 160 m/s², max 15 m/s, ramp 0.1 s   # the pull
            movement air control 0.6, gravity 0 m/s², airborne             # how the player moves meanwhile

ability Throwing
    starts when use pressed and not linked
    lasts 0.45 s                                       # the arm's throw (its pose reads it)
```

(Until M206 these were nodes; the motion's name is `Throw` now, not `Use`.) A `let` of a line
compiles to the motion's probe (below: version 1 called it a `cast`).

| `cast` | Meaning |
|---|---|
| `range R` | how far the line reaches, in metres (`within D`). A sheet's line is optional (`probe_optional`): the ability happens either way, and its lines under `if X` (or `while X`) only while it holds |
| `speed V` | the speed it flies at: it takes hold after distance / speed. 0 (or none): at once |
| `holds level bodies characters` | what it may hold on to: the level (anything static: map pieces, a static entity, a wall that breaks), bodies (crates, items lying about, rubble, ragdolls), characters (anyone's), or players alone (`players`: characters a person drives). The level, bodies and characters by default. Anything else in its way **stops it, holding nothing**: one that flies is gone where it hit (as a miss: `link_missed`), one that does not fly is not thrown |

| Step | What happens |
|---|---|
| The throw | aimed at what is under the crosshair (along the camera's line from the point it orbits, or a shoulder), or as far as it reaches. **A line that flies (`speed`) is a projectile**: from the player toward that, each tick the stretch its tip covers is traced, and what it meets first it holds (something stepping into its way, not the wall behind); a body it holds it follows. At nothing, it flies out its whole range, holds nothing, moves nobody, and is gone when it gets there (its event and cooldown happen; looks see `link_missed`). **One that does not fly** holds at once on what is there (two traces: the crosshair's, then from the player), or nothing happens, not even the cooldown |
| `emit` under it | the event said where and when it takes hold, at the player, with what it holds as the other one: the grapple's puff where the hook lands (`grapple.hooked`) |
| What it finds | the world: a point. A prop: a point on that body, which moves with it. A player: a point on its capsule (not a limb: hitboxes are the server's) |
| Flying | until `distance / travel` has passed, the motion is not on yet: no parameters, no effects; the look draws the line growing |
| Holding | the motion is on. Its effects run every tick, before the mover: here the pull (up to 15 m/s along the line) and the rope. `react` shares the closing speed with what it holds, so a crate flies to the player. **The hook's pull and rope do not react**: it holds anything (a wall, a ball, a player) but moves only its own player, so what it holds is never pulled in; a winch or a claw is a motion of its own (its rope and pull reacting) |
| While it holds | the `move` lines under it hold. The grapple's `airborne` = 1 puts the player in the air from the moment the hook takes hold until it lets go: nothing rubs the pull off, the in-air animation plays, and the player falls back to the ground afterwards. `gravity` = 0 makes it a zip line: straight to the point at one speed |
| Its time | `lasts 2`: it lets go by itself two seconds after it took hold, and the player keeps its speed; gravity is back on that tick. (`link_distance < 1.8` in `until` would let go on arrival instead) |
| Letting go | `until` (the key again, or a jump: `pressed.jump`); `lasts`; what it held on to being destroyed; the player dying, or being put somewhere else (a respawn) |

- **Hold or toggle** is two lines of the motion:

  | | `if` | `until` |
  |---|---|---|
  | Use to throw, use again to let go (the grapple mod: an item) | `not linked` | `grapple.hook.used` |
  | A key of its own: press to throw, press again to let go | `not linked` | `pressed.grapple` |
  | A key of its own: hold to grapple | | `not held.grapple` |

  `not linked` keeps the second use from throwing a second line; the event (or `pressed.grapple`) is that use letting the first go. A hook that ends by itself (its prop destroyed, a death) leaves nothing behind: the next press throws.
- **One probe per player**: a second throw replaces the first.
- **It is state** (`MotionHold`, a component a player has once it threw one): hashed, rolled back, in snapshots.

### The rope: `CbLinkLook`

```
GrappleReactions            (scenes/vfx/reactions_grapple.tscn)
├── Rope    CbLinkLook      motion "grapple.hook/Use"   scene scenes/vfx/grapple_rope.tscn   from "RightHand"
└── Rules   CbRules         reactions_grapple.cbsheet: on grapple.fired the throw's sound at the
                            hand; on grapple.hooked a puff at the cue's point
```

| Field | Meaning |
|---|---|
| `motion` | whose line it draws: the set and the node (`grapple.hook/Use`). Empty: any line without a look of its own |
| `scene` | a scene one metre long along its -Z; the game stretches it from the player to the line's end, while it flies and while it holds |
| `from` | the player's socket it starts at (`RightHand`); empty, or a socket the character lacks: its chest |

In conditions (a reaction, a HUD node), `linked` is true for a player whose line is out,
`link_holds` once it has taken hold, and `link_missed` for one that found nothing and flies out its
range all the same (the grapple's hit puff waits for `not link_missed`).

**Why a probe, and not "the server says where it hit"**: every machine runs the simulation, so the
throwing player's own game flies the same line and meets the same thing on the same tick, and the
pull starts at once. A
round trip to the server would make every grapple wait one ping before it pulls. The server's run
is still the truth: a client that guessed wrong is corrected by rollback, like any move.

## Things that fly: the grenades

A cast is a line: it has no body, nobody sees it coming, nothing can step out of its way. A
`launch` throws a *thing*. Two grenade mods show it, each one item scene and a page of rules:

| Mod | The grenade | Goes off | Slot, key | |
|---|---|---|---|---|
| `frag` | `frag.grenade` (`scenes/prefabs/frag.tscn`) | when its fuse is out: 2.5 s after it left the hand, wherever it rolled | 6, H | on |
| `grenade` | `grenade.shell` (`scenes/prefabs/shell.tscn`) | on its first hard hit (`ctx.Hits`) | 7 | off (`disabled`): start it by name |

**Thrown from the hand**: the grenade is an item the player carries (out of sight). Its own key
(H), or the use button with it selected, plays the throw on the left arm; the throw clip's marker lets go; what leaves is the grenade that
was carried, not a new one.

```
Frag    CbItem   kind "frag.grenade"   use: once a press   slot 6   use_key H   (scenes/prefabs/frag.tscn)
│                animation_pack frag.throw_arm
│                mass 0.4   friction 0.8   bounce 0.45
├── Body  CollisionShape3D   a sphere, 9 cm
├── Ball, Band  MeshInstance3D
├── Blast       Area3D     a ball 8 m round: where its blast throws things (not its body)
└── Rules       CbRules    frag.cbsheet:

ability Throwing                       # the arm's throw (its pack reads it); its clip says frag.release
    starts when use pressed
    as carrier
    cooldown 0.7 s
    lasts 0.7 s
    do
        wait until frag.release or 0.3 s       # the clip's marker, or a moment later without it (a
        emit thrown                            # body the pack does not fit): the one carried leaves
        launch carried along aim, speed 15 m/s, lift 3 m/s, ahead 0.8 m, lives 2.5 s

ability Blast                          # the grenade's own (as item): see sheets.md
    starts on expired
    as item
    ...
```

The pack (`scenes/animations/throw_arm.tscn`) is an overlay on the left arm while `Throwing` is on;
its clip (`source/Throw.res`) carries the marker `frag.release` at 0.27 s. Every simulation plays
the clip, so the release is on the same tick everywhere (`net_frag`: 18 ticks after the press;
the client's throw is the server's). The mod gives a new grenade 1.2 s after a player has none
(`frag.refill_seconds`; 0: one a life). Its key does nothing while none is carried.

**An item's time is up**: a launch's `seconds` are how long the item lives. When they are out the
simulation removes it, and first says `<kind>.expired` (where a mod declares that event: the frag
mod declares `frag.grenade.expired`) at where it is, with the item as the first entity and who
threw it as the second. It is the simulation's, so the thrower's own game has it on the same tick
(`net_frag`: 240 ticks of flight, bounces and the fuse, the server's exactly). Before it goes, its
own motions that answer it run (a sheet's [`as item`](sheets.md#abilities)):
the grenade's `frag.cbsheet` says `frag.blast`, breaks the walls near it and throws what is loose, on
that tick on every machine. The frag mod hears the event (`ctx.RecentEvents()`) and hurts who was
near, and flings the bodies it killed.

| `launch` | Meaning |
|---|---|
| `new KIND`, `carried` | **a new one** of an item kind (one a server mod declares and a [`CbItem`](items.md) bakes: its [body](maps.md#a-body), weight, bounce and look are the item's), or **the one the player carries**: that copy, its own fields and all, out of its slot; in a hand first, else the lowest slot's. None carried: nothing is thrown |
| `speed S`, `along DIRECTION` | how fast (15 m/s) and where to: along the look (the default), the move input, the facing, up, or a world direction |
| `lift L` | metres per second upward added: an arc |
| `ahead M` | how far in front of where the look starts it begins (0.7 m): clear of the thrower's own body; `from NODE` starts it at a marker instead |
| `seconds S` | when it is removed again (5). 0: it stays, like anything dropped |

| Step | What happens |
|---|---|
| The press | every simulation throws it on the same tick, from the thrower's own input: the thrower sees it leave with no round trip (the grenade: at its clip's marker). It also has the thrower's own velocity: a throw on the run goes further |
| Hitting a player | it flies through them (characters touch no body in the physics step since M246) and hardly moves them: a body pushes a character out of itself by its share of the two weights (0.4 kg against 80) |
| Flying | it is an item lying in the world, moving: the physics is the simulation's, the same everywhere. `net_grenade`: behind 100 ms, 111 predicted ticks of its flight are exactly the server's |
| Who threw it | the item knows (`ctx.ThrownBy( item )`), until someone picks it up |
| What it hits | the server mod's to decide: `ctx.Hits( kind )` is what items of the kind ran into on the tick before (what, how fast, where). The impact grenade goes off on the first hard hit (the frag when its time is up): `combat.damage` to everyone within 4 m, less with distance; a push on everything loose near it (`ctx.BodiesNear( point, radius )`: props, items, ragdolls), given off each body's centre so it tumbles; and `ctx.Destroy( item )`. The living keep their feet; one it kills is thrown, as a ragdoll, all of it (the blast is remembered for a few ticks, until the body has fallen) |
| Its look | its own scene, wherever it is; what going off looks like is a reaction on the mod's event (`frag.blast`, `grenade.blast`: a burst, a bang, a shake) |
| Fast and small | the level's walls stop anything: Box3D moves bodies with continuous collision against the level. Against what moves too (a crate, a door) only a **bullet** does: a kind whose `CbItem` says `bullet`. Measured (`fast_launch`): at 120 m/s a 6 cm dart stops at a 5 cm wall, passes a 5 cm loose panel; a bullet stops at the panel |
| Every hit | the simulation keeps the hardest 8 impacts a tick, but an item's own first, all of them (up to the ring's 16): a grenade's hit is never crowded out by crates landing that tick (`fast_launch`: a dart dropped among a dozen crates; without that, its hit was lost). Softer than 1.5 m/s is not an impact at all |
| How many | a launched item counts against the server's caps on what a player may leave in the world (`--spawns-per-player`, `--spawns-global`: the oldest go first), and the motion's `cooldown` or `uses` say how often |

- **It is an item like any other**: it can be picked up and carried, unless its kind says no (the grenade's `pickup.never` property, which the pickup mod asks).
- **Other players' throws** are seen when their press arrives, like their dash: a moment into the flight, at the place the simulation has it by then.
- **Not for a While**: a launch happens when a motion starts.
- **On a marker**: a motion waiting for an event hears one said after the motions ran (a clip's
  marker, another motion's `emit`) the tick after: the release is a tick after the marker.
- **From the hand, not the hand's place**: the simulation has no pose (that is the look's), so a
  thrown item starts `ahead` of where the look starts, as any launch.

## A motion a server can switch off

A motion has no switch of its own: who may use one is a field its conditions read. For a part
of a mod that a server should be able to turn off, the mod publishes a server option as a field
and the motion asks for it:

```cpp
m_doubleJumpOn = declare.Field( "dash.double_jump_on", BoardType::Bool, BoardScope::Global );
...
ctx.Set( 0, m_doubleJumpOn, ctx.Option( "dash.double_jump", 0.0 ) != 0.0 ? 1 : 0 );
```

```
ability DoubleJump
    starts when jump pressed and not grounded and double_jump_on
```

The double jump and the jetpack ship this way, off by default
([Switched off by default](server-mods.md#switched-off-by-default)).

## Motions that hold: the flight mod

`server_mods/flight` is all three kinds of holding motion. The mod is
[switched off by default](server-mods.md#switched-off-by-default): start the server with it by name to try it. Its C++ declares the names and gives a
player its first tank; everything else is the set.

```
# rules/flight_moves.cbsheet (the sheet of flight_moves.tscn's CbMotionSet, "flight.moves"; its
# names are the mod's common file's)
ability FlyOn
    starts when fly pressed and not flight.on
    do
        flight.on = true
        emit started

ability FlyOff
    starts when fly pressed and flight.on
    do
        flight.on = false
        emit stopped

ability Flying
    runs while flight.on
    every tick
        movement walk 7 m/s, sprint 12 m/s, air control 1, gravity 0 m/s², air friction 3, along camera

ability Thrust
    runs while jetpack_on and jump held and not grounded and not flight.on and fuel > 0
    on start
        emit thrust
    every tick
        fuel -= 30 per second
        force owner up by 26 m/s²             # (gravity is 18)

ability Refuel
    runs while jetpack_on and grounded and fuel < 100
    every tick
        fuel += 40 per second

ability Glide
    runs while sprint held and not grounded and vertical_speed < 0 and not flight.on
    every tick
        movement air control 0.8, gravity 3 m/s², max fall 2.5 m/s
```

| Key | What happens |
|---|---|
| T | flight on and off. On: no gravity, WASD moves along the camera (look up and walk to rise), letting go stops |
| Space, held in the air | the jetpack: up, for as long as the tank lasts (a little over 3 s); it fills again on the ground. Off unless the server runs with `--mod-option flight.jetpack=1` |
| Shift, held while falling | a glide: the fall slows to 2.5 m/s |

- **`move_frame`** and **`air_friction`** are [movement parameters](server-mods.md#movement-parameters) made for this: the first turns the movement input toward where the camera looks, the second is what stops a body in the air.
- **The gauge is predicted**: the fuel is a field the motions count themselves, so the HUD's bar (`CbFieldBinding` on `flight.fuel`) moves as you thrust.
- **A While says so every tick**: between two ticks nothing of it is on, so `ctx.Move` in a server mod reads the parameters without it.

## The body of a motion

Two things a state machine (the character's own, or an item's pack) can take a transition on:

| | What | For |
|---|---|---|
| The motion's event (`emit`) | one moment: the tick it starts | a pose that ends by itself (a dash: a state with a timed way out) |
| `motion.<name>` | true for as long as the motion is on | a pose that lasts as long as it does (hanging on a line, flying): in, on `motion.Hook`; out, on `not motion.Hook`. Or the weight of [an item's overlay](characters.md#animation-packs): the pose is laid over the whole body while it is 1 (the boots' dash, the hook's hang) |

- **The name**: the node's alone (`motion.Hook`) when no other motion of the server has it, else the
  set's and the node's (`motion.grapple.hook.Use`; an item's set is named like its kind:
  `motion.dash.boots.Use`). One that is not found reads as 0 and is said when the server starts.
- **A state machine reads it as this tick's motions left it**, so the pose starts on the tick the
  motion does. **A motion's own condition reads it as the tick found it**, like the fields.
- **Looks read it too** (a reaction's or a HUD node's condition), of the player they are about.
- **Any motion** of a server can be asked for (M295; the first 64 before). Another player's body and the looks
  see up to 16 of a player's motions on at once (the lowest-numbered): a count of skills in use
  together, not of how many motions the mods have.

## The look of a motion

The event a motion emits is recorded in the simulation that ran it, the viewer's own included. So:

| | A server mod's event | A motion's event |
|---|---|---|
| Your own shows | when a [`CbPrediction`](looks.md#predictions) guesses it | at once, with no prediction node |
| A wrong guess | the reaction stays played | the rollback un-counts the event |

```
DashReactions                 (scenes/vfx/reactions_dash.tscn)
├── Dashed        on dash.started       subject $at   a puff at its feet + a whoosh
└── DoubleJumped  on dash.double_jump   subject $at   the jump's puff + its sound, higher
```

Fields a motion changes are state the viewer already has: the dash mod's HUD is a `CbFieldLabel`
with `"[{key:dash}]  DASH {dash.charges} / {dash.max}"`, and the count drops on the press.

## Baked file

**Since M294 the server compiles the motions** from the mod's sheets, and the item carries no
motion compiled elsewhere. What it carries as `.cinderbox/motions/<motion_set>.cfg` (or `<kind>.cfg` for
an item) is what the sheets' motions name of the scene, recorded by the editor's bake: its kind and
use (an item's), its sheets by path, and for each the markers, paths and shapes its lines name,
every number as the bake had it. Written on save and when the mod is published; never edited.

```
cinderbox_parts	1
# what made it
kind	frag.grenade
use	1
sheet	rules/frag.cbsheet
shapes	Blast	root	0	0	0	1
piece	8	0	0	0
```

| Line | Fields |
|---|---|
| `kind`, `use` | an item's kind and how it is used (its `CbItem`'s); none for a motion set |
| `sheet` | a sheet's path in the item; the parts after it are what its motions name |
| `marker` | a path, its forward axis (x y z) and its place (x y z), in the frame of what is baked |
| `path` | a path, then its 32 samples (x y z each) |
| `shapes` | a path, its frame (`root` or `own`), how far it is moved (x y z), how many pieces follow |
| `piece` | a radius, then its points (x y z each) |

The server reads it with the item's sheets and compiles each ability (`sheet_parts.h`:
`MotionsFromParts`, the editor's bake running the same function), into the text below: what it
sends to every client in the schema. A part a sheet names that is not in the file is a mistake
("not among the item's baked parts: bake it again"). `cb_tests motions_golden` checks that every
mod compiles to what its golden file says (`tests/golden/motions`, recorded from the motions the
editor baked before M294: the same, byte for byte).

The motions themselves, tab-separated (what the schema carries):

```
cinderbox_motions	2
motion	Dash
when	press	dash
if	( dash.charges > 0 )
cooldown	0.4
duration	0.18
param	friction	0
impulse	self	11	move	horizontal
change	dash.charges	-=	1
emit	dash.started
```

| Line | Fields |
|---|---|
| `probe` | range, travel |
| `holds` | what the probe may hold on to: `level`, `bodies`, `characters`, `players` (characters a person drives) (one or more; no line: the level, bodies and characters) |
| `impulse` | target, speed, frame, replace, and x y z for a world direction |
| `force` | target, frame, kind (`accel`, `force`, `velocity`), strength, speed, ramp, react (0 or 1), and x y z |
| `link` | target, length, reel, and 0 for a rope that acts on the player alone (no number: it reacts) |
| `launch` | item kind, speed, frame, lift, ahead, seconds, and x y z for a world direction |
| `param` | name, value, and seconds from when its step starts (none: while it is the step) |
| `when edge` | a condition: the motion starts on the tick it turns true |
| `step` | seconds after the step before, seconds its wait may take (0: any), and a condition to wait for: what follows is the next step |
| `timeout` | what follows runs when the step before gave up waiting; then the motion ends |
| `guard` | a condition (none: no guard): what follows counts only if it held when its step started |
| `end` | the motion ends after this tick |
| `impulse_momentum` | as `impulse`, its number momentum (N s) shared out by what the target weighs |
| `every` | seconds: what follows in its step happens when the step starts and that often after, for as long as the step lasts (M295) |
| `owner` | `item`: the item of the set's kind runs it, lying in the world, once, when its event is said at it |
| `item` | a kind and `hand` or `carried`: an item's ability (every one of an item's sheet has it): the player's while it has the item out (or carries it), its `item:FIELD` that copy's; one whose item is not out says no refusal (another item's may share its key) |
| `break` | a radius, a speed, seconds (each a number or an expression): walls near the owner broken |
| `remove` | the owner item leaves the world |
| `turn` | a heading and a pitch (degrees, right and up): the direction of the effect on the line before, turned |
| `from` | x y z: where the launch on the line before starts (a marker's place in the player's frame, turned with its heading) |
| `path` | a name, then points (x y z each, at even steps, from where it starts, forward +Z): what a `follow` carries the player along. Before what follows it |
| `follow` | a path's name and seconds: every tick its stretch of the path is the player's velocity, turned as it faces |
| `curve` | a name, where its domain starts and ends, then its values at even steps over it (2 to 252): what `curve(name, x)` reads in this motion's expressions. Before what reads it |
| `probe_shape` | a radius, then points (x y z each, around the line's tip, forward +Z): what the probe sweeps instead of a line, turned to the line so that what is level stays level |
| `find` | who (`characters`, `players`: characters a person drives, `bodies`, `all`: characters and bodies), whether the player itself counts (0 or 1), at most how many (1 to 16), how its shape is turned (`facing`, `look`, `world`). Then its `shape` lines, what happens to each thing found (`impulse` on `found`, along `away`; `param` with its seconds, given to a player found; `change`, of the owner's field; `emit`), and `endfind` |
| `shape` | a convex piece of a find's shape: a radius, then its points (x y z each, in the player's frame: its feet, forward +Z) |
| `probe_optional` | the motion happens whether its probe holds something or not: what acts on `hit` acts when it does, and `holding` in a guard says whether it does (a sheet's `let target = first …`, `if target`, `else`). A probe that does not fly |
| `entities` | fields of the player that hold entities (NetIds): one whose entity is gone is emptied before the motions run (an entity field, a set's fields) |
| `every tick` | as `every`: what follows in its step happens every tick |
| `for` | seconds: the force on the line before acts that long from when its step starts (and the step lasts as long) |
| `atend` | what follows is what the motion does when it ends, whatever ends it: once, its guards decided then. Last |
| `start`, `stop` | a motion of the set by its name: started now (as if it were asked: its cooldown and what blocks it still hold), or stopped now; a stop's condition after it: it does not start again until that holds |
| `findset` | a set's name (its fields NAME.1, NAME.2, ...): what follows happens to each entity the set holds, as the tick found it, in the order of its fields; then `endfind` |
| `keep`, `drop` | inside a find, a set's name: what it found kept in the set (while it has room; not a body the player threw while its mark lasts), or taken out of it |
| `takes` | `pointer`, `wheel`: while the motion is on, the player's mouse (wheel) is the motion's, not the camera's: the game sends it in the input (`PlayerInput::pointerX`, `pointerY`, `wheel`), and expressions read `mouse_x`, `mouse_y` (degrees this tick) and `wheel` (notches) |
| `pick` | a field (`@field`), a range, `look` or `facing`, what it may take (`level`, `bodies`, `characters`, `players`): what is first along a line from the player, its NetId in the field (0: nothing), when its step starts, before the lines after it read it; and where the line met it, in its frame, in the field's `.at.x`, `.y`, `.z` if a mod declares them (a sheet does, for a field of one body) |
| `freeze`, `unfreeze` | a target (`@field`, `@*set`, `hit`, or inside a find `found`): a body made still where it is (static: its shapes still a body's, so a line and a find take it as a body, one that weighs nothing) or let go again, at rest; a physics event (`Freeze`), so every machine does it on the same tick |
| `place` | a target (as `freeze`'s), then `to` and a point (`owner`: its chest; `look D`; `hit`): its centre put there; or `by`, metres (a number or an expression) and a frame (`look`, `move`, `facing`, `up`, `away`, `world x y z`, or `toward` and a point): moved that far. At once, its speed kept, when its step starts; a physics event (`Place`) |
| `orient` | a target, then `to look` or `to facing`: turned as the player looks (heading, pitch) or faces; or `by`, degrees and an axis (`up`, `look`, `facing`, `across`: the look's right, level), by the right hand's rule. At once, about its centre; a physics event (`Orient`) |
| `join` | how (`weld`, `rope`, `spring`, `hinge`, `pivot`, `nocollide`), a target (as `freeze`'s), and with what: `@field`, or `aim` and how far (what the aim meets: a loose body or the level). Then `length L`, `stiffness S`, `around up|look|facing|across`. Each end held where a line met it (a field's `.at.x`, `.y`, `.z`, which a `pick` writes, in the body's frame), the aim's where it meets it, else at its centre; a physics event (`Join`) |
| `unjoin` | a target: every joint it has let go; a physics event (`Unjoin`) |
| `despawn` | a target (as `freeze`'s): the loose body gone, when its step starts; a physics event (`Remove`) |
| `scale` | a target and how many times as big as made it is (0.1 to 10, a number or an expression): every shape about its origin, its mass, centre and inertia with them, its `Shape::scale` (what draws it multiplies); a physics event (`Scale`) |
| `spin` | a target and degrees a second: every tick, the body's turning set to the player's mouse this tick (yaw about up, pitch about the look's right; a physics event, `Spin`), at most that fast; no mouse: no turning |
| `setkeep`, `setdrop` | a set and a target (`@field`, `hit`): its entity kept in the set (while it has room), or taken out, when its step starts, in the order of its lines |

An impulse's speed, a force's strength and a launch's speed may be an expression instead of a
number (version 3: no tab, no #). A frame may be `marker` (with x y z, as `world`: a direction drawn
in the scene, turned as the look is). A target is `self`, `hit`, `@field`, `@*set` (every entity the set holds), or inside a find `found`. Version 3 of the file (a sheet's
abilities) has the last twenty; a file without them is written as version 2. Its expressions read a
loose body too: `scale:FIELD`, `static:FIELD` (how many times as big as made the body a field of the
player's names is, whether it is frozen; 0 for none), and inside a find `scale:found`, `static:found`.

| Step | Who |
|---|---|
| Bake | saving the scene, the **Bake motions** button, `tools\publish_mod.ps1` (`bake_mod.gd`): the parts file |
| Ship | the mod's package: the sheets and the baked parts; the set's scene stays the editor's |
| Compile | the server, from the item's sheets and parts (its SHA-256 checked); a set it cannot compile does nothing |
| Send | in the schema: the welcome, and a recording's header |
| Compile | every simulation, against the schema's names (`CompileMotions`) |

## What is measured

`net_dash` runs the dash mod behind 50 ms each way (a 100 ms round trip):

| | |
|---|---|
| The server | has the dash on the tick of the press: 3 m/s before, 11 m/s after, a charge taken |
| The client | predicted every tick of the two dashes and the double jump exactly as the server then had it: 384 ticks compared, none different |
| The recording | replays to the same checksums, motions included |

`net_flight` does the same for the flight mod: flight switched on, a flight into the sandbox's wall, off and down, the jetpack
held until its tank is empty, a glide, the landing and the refuel. 1,664 predicted ticks compared, none different: the
position, the fuel's exact bits, the events.

`net_grapple` does it for the hook: two throws at walls, the flight of the line, the pull along the rope and the letting
go. 505 predicted ticks compared, none different (the position and the line's end). Then two players put their hooks in
one ball: both hold on to it, it goes 8 m, and both clients have the server's state for every confirmed tick.

## Not yet

| Missing | Roadmap |
|---|---|
| No test hooks one player to another yet. In first person a line starts at the same point as in third person, not the eye | later |
| A lasting force as a server mod's command (C++), a knocked-down ragdoll a heavy hit puts a player in, carrying a player | later |
| A preview panel (`motion.<name>` in conditions and state machines, and names checked at publish, are in) | later |
| Another player's dash is seen when its input arrives: its press is guessed by repeating its last input, as a jump is | by design |
