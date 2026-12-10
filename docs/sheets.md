# Sheets

A **sheet** (a `.cbsheet` file, plain text, named by a `CbRules` node) is an item's, a player's, a
mod's world reactions' or a HUD's logic as lines of text. Its **abilities** are what the simulation
runs: every machine (the server, every client) runs the same lines on the same input, so a player's
own abilities (their cooldowns, fields and movement) are predicted on their own screen and corrected
like movement; what they do to bodies and to other players comes back with the server's events, a
round trip later (the hybrid model). Its
**reactions, predictions and HUD lines** are the viewer's: sounds, effects, a guess of what the
server will say, a label. A mod's C++ keeps only what the server alone should decide (damage,
score, rounds); nothing here moves that line.

```
a .cbsheet sheet ──the server compiles it──> the motions ──> every simulation runs them (server and clients)
    │   (the editor's bake records the parts of the scene they name: motions/<set>.cfg)
    │   └── names nodes by path: regions, markers, paths (drawn in the 3D view)
    └── reactions, predictions, HUD lines ──> the viewer's: reactions (no nodes), CbPrediction, CbFieldBinding

a server mod (C++) ──> damage, score, rounds, shops, who wins: the server's only, a lead late
```

**Built**: every sheet is version 2 (`cbsheet 2`), read wherever a sheet is (the server, the game,
the editor, the cook, `cb_sheet`) into the rules the simulation and the game run
(`src/sheet/sheet_v2.cpp`); a sheet of version 1 (the spelling before step 6c) or of none is not read,
and says so. **Not yet** (a mistake that says so): a `let` in a `runs while` ability; `X.static`,
`X.scale`, `move`, `turn` and `SET -= X` on what a `let` found (a field's, a set's or a `for each`'s only); an entity
field or a set of an item's own `state` (`state of owner` has them); a field filled by a `first …`
swept as a sphere (`, sphere R`: a line only; a set from `bodies in sphere …` is fine); an `emit` that
names a field's entity, a point or two numbers (it names what a `for each` or a `let` found, and one number: so
a sheet's event has no point for a beam; a C++ event's `end_point` is its own); a region drawn in the
scene as a `let`'s shape (a `for each` takes one: the frag's `Blast`). There is no `min` or `max`
(`max` is a cap): `clamp(v, lo, hi)` and `x if c else y` do it.

See also: [motions.md](motions.md) (what motions are, what conditions read, the baked file),
[looks.md](looks.md#rules-sheets) (the editor's side: Godot's script editor).

## At a glance

```
cbsheet 2
item gun.pistol extends gun                 # what the file is: its name's first part is its mod

tuning                                      # numbers a variant or a mod may change
    capacity 12
    damage   25 hp

ability Fire                                # what a player does with it, every simulation
    starts when use pressed and rounds > 0 and not reloading
    cooldown fire_interval
    do
        rounds -= 1
        emit item.use                       # the gun mod's C++ hears it and shoots

reactions                                   # what the viewer sees and hears; changes nothing
    on item.hit if target is character
        at point: body_hit_sound, hit_puff
```

| Idea | Version 2 |
|---|---|
| What a file is | its first line after `cbsheet 2`: `item`, `player`, `common`, `reactions`, `hud`, and its name, whose first part is its mod (`item gun.pistol`) |
| Where each kind of thing is | one section each: `tuning`, `assets`, `state`, `inputs`, `events`, then `define`s and `routine`s, abilities, `reactions` |
| How an ability starts | `starts on EVENT`, `starts when CONDITION` (once, the tick it turns true), or `runs while CONDITION`. Nothing else |
| Time | a step: `wait T`, `wait until C or T`, `every T`, `every tick`, `for T` on a line. Indenting means only "for each", "if", and a block's lines |
| What a query finds | a name: `let target = first character along aim within 18 m`. A query never decides whether its ability happens; a miss is `if target` being false |
| Who a line acts on | named on the line: `push target along facing by 6 m/s`, `steer owner …`. No default subject |
| Numbers | a unit on every quantity: `m`, `m/s`, `m/s²`, `s`, `kg`, `°`, `°/s`, `dB`, `hp`; rates `per second`. Counts, fractions and multipliers have none |
| Words | one word, one meaning ([below](#words)): `at` is always a place, `by` adds, `to` sets |
| Names | a dot means "inside", as in Luau: `combat.hurt` (a mod's), `target.health` (an entity's field), `Hold.active` (an ability's), `shot.hit` (an event's). A bare name is this mod's or imported (`from combat: health, dead`) |
| Events | declared with named fields: `shot(hit: entity?, hit_point: point)` under `events`; a reaction reads `shot.hit`, `if hit is character` |
| Expressions | numbers, names, `+ - * /`, comparisons, `not`, `and`, `or`; `x if c else y`; `clamp(v, lo, hi)` |
| A variant | `item gun.rifle extends gun`: its `tuning` and `assets` lines replace the base's by name (a number its base lacks is a misspelling: a mistake); `replace ability Fire` replaces one whole |

## A file

```
cbsheet 2
KIND MOD.NAME [extends NAME]
SECTIONS
```

| Kind | What it is | Version 1 |
|---|---|---|
| `item MOD.KIND` | abilities that come with an item (a weapon, a skill in a slot, a throwable): the sheet of its scene's `CbRules`, named as the item kind is (`item gun.pistol`, `item frag.grenade`). A sheet that only others extend is an item too (`item gun`) | an item's sheet |
| `player MOD.NAME` | abilities every player has (dash, flight): a `CbMotionSet`'s sheet, named as the set is (`player flight.moves`) | a motion set's sheet |
| `entity MOD.KIND` | abilities of a thing in the world (a thruster, a balloon): the sheet of a mod's kind's scene (`entity props.thruster`), run by each entity of the kind ([An entity's sheet](#an-entitys-sheet)) | none |
| `common MOD` | what several of a mod's files share: its fields on players and the world, inputs, events, tags, statuses, assets, defines and routines. Never an ability, `tuning` or `reactions` (a mistake). One a mod | declarations repeated in each sheet, or in a reactions sheet |
| `reactions MOD[.NAME]` | the viewer's reactions to a mod's events, not about one item (the hurt flash, the blast's sound) | a `vfx/reactions_*.cbsheet` |
| `hud MOD.NAME` | a HUD scene's lines | a `ui/*_hud.cbsheet` |

**The name's first part is the file's mod**: whose a bare name is. The file says it, so it means the same
wherever it is read (the game holds every mod's sheets at once). `extends` names another file of the
same mod by its name (`extends gun`: the file whose kind line is `item gun`); a mod's other files see
its `common` file without naming it. Each is found among the project's sheets by its kind line.
Right after the kind line come the `from MOD: NAME, …` lines (what it reads of other mods), then its
sections in this order: `tuning`, `assets`, `state`, `inputs`, `events`, `tags`, `statuses`, `define`s
and `routine`s, abilities, `reactions`. A `reactions` file has its reactions alone, a `hud` file its
`control`s alone; a `common` file's sections are all its mod's files' too, without an import.

## Names

- **A dot means "inside"**, as in Luau: a mod's name (`combat.hurt`, `brawl.tk.struck`), an
  entity's field (`target.health`), an ability's state (`Hold.active`), an event's field
  (`shot.hit`), a value a query gives what it found (`b.distance`), how far a field's body is
  (`holding.distance`: from where the aim starts to where its line met it).
- A bare name is the file's mod's: in the gun mod `rounds` is `gun.rounds`, `capacity` is
  `gun.capacity`. What the mod's C++ reads is the same name. It may always be written whole
  (`flight.on`), and must be when its bare form is a word of the language (`on`, `push`, `release`,
  `blocked`: `frag.push`). Tags, statuses, inputs and abilities are named as they are (`guard`,
  `stunned`, `use2`, `Fire`): a player's, as in version 1.
- Another mod's name is written whole, `combat.health`, or imported once and then bare:
  `from combat: health, dead` (from the mod's `common` file, or what its C++ declares). Every name a
  file reads is then known when the file is checked alone.
- **The first word says what a dotted name is**: a mod, a name's first part (`tk` in `tk.pulled`), a
  local (`owner`, `item`, `holder`, `local`, a query's result, a loop's, an event's field), an
  ability or an event. A local or an ability named like a mod or a name's first part is a mistake, so
  `combat.health` and `target.health` never need guessing.
- The engine's own need no import: inputs `use`, `jump`, `sprint`, `crouch`; values `grounded`,
  `speed`, `vertical_speed`, `airborne_time`, `linked`, `link_distance`; the viewer's player `local`
  (`local.pickup.target`; whose screen a reaction plays on is its `seen by`); events `spawned`,
  `destroying`, `jumped`, `landed`, `footstep`, `impact`; items' `expired`.
- An ability is named by its file: `Hold` in its own file; `brawl.uppercut.Rise` elsewhere (a mod, a
  file, an ability). Its state: `Hold.active`, `Rise.ready`, `Rise.cooldown` (seconds left),
  `Rise.uses`, `Pull.lasts`.
- An entity's field: `target.health` (imported or the mod's own), or whole: `target.combat.health`.
  A field that names an entity is one too: `local.pickup.target` (the entity the local player's
  `pickup.target` names). Bare, a field is the file's own: an item's `state` in an item, its owner's
  `state of owner`. An entity's kind: `target is character`, `target is player`, `target is body`,
  `target is bouncy_ball` (a template).
- What a query finds or an event names: a `character` (anyone's: a player's, an NPC's, one nobody
  drives), a `player` (a character a person drives, as GMod's `IsPlayer`: bots too, NPCs not), a `body`
  (a loose body: a crate, an item lying about, a ragdoll's part), an `entity` (a character or a body:
  a ragdoll whole). There are no props: what was one is a body (`is prop` is a mistake that says so).
- Paths, one form for each kind: inside `.` (above), a part of a scene `/` (`holder/Head`,
  `Model/Barrel`), a property `:` (`modulate:r`), a key's label in a text `{key:slot3}`.

## Words

**One word, one meaning.** A keyword is not given a second meaning; before one is added, the spec is
searched for it (version 1's `on`, `for`, `replace` and `uses` each had two). The small words:

| Word | Always means | Not |
|---|---|---|
| `at` | a place: `at Muzzle`, `in sphere 3 m at anchor`, `at up 1 m ahead 1.3 m` | a speed (`speed V`), a distance (`point 6 m along aim`), a cap (`max V`) |
| `by` | an amount added: `push p along facing by 4 m/s`, `force owner up by 26 m/s²`; after a verb, who: `blocked by`, `seen by` | |
| `to` | a value set: `push … to 18 m/s, horizontal`, `set … to 4`, `bind … to …` | a place (`toward PLACE`, `between A and B`) |
| `max` | a cap: `max 2` (how many), `max 30 m/s`, `max fall 2.5 m/s` | |
| `for` | a time: `for 0.3 s`; and `for each` | a condition (`wait until C`), who (`as carrier`) |
| `every` | again and again: `every tick`, `every 0.1 s` | |
| `on` | when an event happens: `on item.hit`, `starts on landed`, `on start`, `on end` | where state lives (`state of owner`), a place |
| `of` | whose, or measured from what: `state of owner`, `within 2 m of anchor` | a field (`target.health`) |
| `if`, `when`, `while`, `until` | only if C; the tick C turns true; as long as C; up to the tick C holds | |
| `from` | another mod's names: `from combat: hurt` | a place (`between A and B`) |
| `?`, `none` | may hold nothing (`body?`); the nothing it holds (`holding = none`) | an empty set (`tk.held is empty`) |

**A physical line says whether it adds or sets.** `by` adds to what the body had; `to` sets it.
`launch` and `throw` set the speed it leaves with; `force` adds an acceleration every tick; `steer`
brings its velocity toward a speed, at most `accel` a second.

## Sections

### `tuning`

The numbers a variant or a mod changes, each with its unit: `capacity 10`, `fire_interval 0.2 s`,
`damage 10 hp`, `kill_push 6 m/s`. Several on a line are fine (`capacity 30   fire_interval 0.1 s`).
A mod's C++ reads them as the item's properties (`gun.capacity`). Another mod's property the item
sets is written whole: `pickup.hold_seconds 0.5 s`. In a variant (`extends`), a number of its own mod
that its base does not tune is a mistake (`capacty 30`: did you mean capacity?). *Version 1: `param`.*

### `assets`

What a reaction plays, named once, swapped by a variant by name:

```
assets
    flash        effect muzzle_flash for 0.3 s
    shot_sound   sound gunshot -5 dB, range 70 m
    hit_prop     sound ricochet -16 dB, jitter 0.3, range 30 m   and   effect bullet_spark for 1 s
```

A sound: its file (`assets/sfx/NAME.wav`), then `-5 dB`, `pitch 1.25`, `jitter 0.06`, `range 70 m`,
`bus SFX`. An effect: its scene (`vfx/NAME.tscn`) and `for T`. `and` plays both. A reaction may also
name a file in place (`sound tk_pull, range 40 m`). An asset is not named like a word of the language
(`flash`, `sound`).

### `state`

Fields, each with a type and a start: `rounds int = capacity`, `reloading bool = false`,
`reload_left timer`.

| Type | Holds | Starts |
|---|---|---|
| `int`, `float`, `bool` | a number, yes or no | `0`, `false`, or `= VALUE` |
| `timer` | a number that counts down to 0 by itself, a second a second | `0` |
| `character?`, `player?`, `body?`, `entity?` | **one, or none** (the C++'s `pickup.target` is one) | `none` |
| `characters`, `players`, `bodies`, `entities` `, max N` | **a set**: none or more, at most N (16) | empty |

An entity's field becomes `none` (and a set loses it) when the entity goes: a prop broken, a player
gone. A singular without `?` is a mistake: nothing can be in it at the start. Whose they are:

| Line | Whose | Version 1 |
|---|---|---|
| `state` | the item's, each copy its own (a half-empty gun put away stays half-empty) | `field … on item` |
| `state of owner` | the player's | `field …` (on player) |
| `state of world` | the game's | `field … on world` |

After the type: `shared` (every player is sent it: a glow others see), `private` (its player's alone).

### `inputs`

`reload = key R` (a key a player presses, named as it is), `fire = use`, `hold = use2` (another
input under a name of its own). `use` is the item's use: its own key, or the use button while it is
in the hand. A name used in a condition: `reload pressed` (the tick it goes down), `fire held`, `hold
released`. *Version 1: `action`, `pressed.X`, `held.X`, `using.KIND`.*

### `events`

`NAME(FIELD: KIND, …)`, one a line: no section repeats its word. An event is said at the one whose ability says it (its owner; for an
item lying in the world, the item) and carries at most one more entity, a whole number, a point and an
end point; its fields name them:

```
events
    pulled(target: character)                            # who was pulled
    struck(target: character)                            # who the thrown body struck
    shot(hit: entity?, muzzle: point, hit_point: point) # hit none on a miss
```

A field's kind: `player`, `body`, `entity`, `point`, a whole number with its unit (`hp`), and `?`
when it may be none. The compiler gives each field one of the event's places (the other entity, the
number, the point, the end), so nothing on the wire changes. An event a mod's C++ declares keeps the
places' own names, `actor` (who it is said at), `target`, `value`, `point`, `end_point`, as its C++ fills
them (`item.hit`: the shooter, what was hit, the damage, where). *Version 1: `event`, `event.value`,
`event.strength`.*

### `tags`, `statuses`

`tags attack, punch, guard` and `statuses pulled, stunned`: what abilities are (and are blocked by),
and the timed flags a player has. In a `common` file, for all the mod's files; in an item, for its own.
An event's field is never named like a word of the language (`end`, `at`, `on`): a reaction reads it bare.

### `define` and `routine`

```
define anchor = point reach along aim, stopped by level         # worked out where it is used
define falloff(b) = 1 - b.distance / radius                     # with its arguments
routine shoot
    rounds -= 1
    emit item.use
```

A `define` is an expression or a place, a `routine` lines; both are put in place where they are used,
with their arguments: a routine by its name as a line (`shoot`), or `do shoot` as an ability's whole
`do`. Neither is a value kept anywhere. A `common` file's are its mod's files' (a hitbox, a combo's
lines). *Version 1: `let`.*

## Abilities

```
ability NAME
    starts on EVENT [if C]  |  starts when C  |  runs while C
    as carrier | as item                          # who runs it (an item's: whoever has it out)
    tags attack, punch
    blocked by tag guard, status pulled, ability Hold
    cancels tag attack
    cooldown T [, group NAME]
    charges N [, refill when grounded | refill after T]
    lasts T
    ends when C
    captures mouse, wheel                         # while it is on (the physics gun's)
    do | every tick | on start | on end | every T  # its lines
```

| Line | Means | Version 1 |
|---|---|---|
| `starts on EVENT [if C]` | an event said at its owner this tick | `motion X on EVENT` |
| `starts when C` | once, on the tick C turns true (false the tick before). A press is a condition: `starts when use pressed and rounds > 0` | `on use`, `on press X`, `when C` |
| `runs while C` | on every tick C holds; it ends the tick C does not | `while C`, `on use` held (the guard), `when` + `until` (the rifle) |
| `as carrier` / `as item` | an item's ability run by whoever carries it, or by the item lying in the world | `for carrier`, `on item` |
| `tags`, `blocked by`, `cancels` | what kind of thing it is; what keeps it from starting (a tag, a status or an ability, said which); what it ends | the same, unmarked |
| `cooldown T [, group NAME]` | seconds between two starts; spent when it starts, whatever its lines find. Abilities of one group share it | `cooldown S shared NAME` |
| `charges N, refill when grounded` | uses | `uses N refill ground` |
| `lasts T` | it ends T after it starts | the same |
| `ends when C` | it ends the tick C holds | `until C` |
| `captures mouse`, `captures wheel` | while it is on, the player's mouse turns no camera (the wheel zooms nothing): what they do goes in the input, read as `mouse.x`, `mouse.y` (degrees this tick, right and up) and `wheel` (notches this tick, up positive); 0 otherwise | none |

Conditions read the world **as the tick found it**: fields, abilities, positions, before anyone's
abilities this tick change them. So `starts when fly pressed and not flight.on` and `starts when fly
pressed and flight.on` never both start on one press.

### Its lines

| Block | Its lines run |
|---|---|
| `do` | once, when it starts, in steps: each `wait` begins the next step |
| `every tick` | every tick it runs (a `runs while`'s): its lasting lines act, its other lines happen, each tick; an `if` there is decided when it starts |
| `on start`, `on end` | once, when it starts (a `runs while`'s; a `do`'s first lines are a `starts`'s); once, when it ends, whatever ended it: its condition, its item put away or dropped, its player's death (every ability ends on that tick: a swing waiting for its strike never lands) |
| `every T` | when its step starts, then every T while the step lasts |
| `while NAME` | while a line that flies holds what it met (`let hook = line …`): its lasting lines act, and the ability waits on it |

| Step | Means | Version 1 |
|---|---|---|
| `wait T` | the next step starts T later | `wait S` |
| `wait until C or T` | the next step starts when C holds, or after T without it; it goes on either way | `wait for C or S`; `wait for C within S` + `timeout` (whose strike blocks written twice go) |
| `wait until C` | until C holds | `wait for C` |
| `if C` … `else` | decided when its step starts: a field a line above it in the step changed is read as it was (a mistake) | the same |
| `for each X in SET` | its lines for each | a find's lines |
| `start ABILITY`, `stop ABILITY [until C]`, `end` | another ability started now (its cooldown and `blocked by` still hold; its own start is not asked), or stopped (and not started again until C); this one ended | `end` |

A line that lasts (`steer`, `force`, `movement`, `link`) acts while its step is the current one, or for
the `for T` it says.

### Queries

A query's result has a name, or is used where it is written (`for each p in characters in …`).

```
let target = first character along aim, sphere 0.4 m, within 18 m        # one or none
let hits   = characters in box across 1.2 m up 1.6 m ahead 2.4 m, at up 1 m ahead 1.3 m, turned to aim, max 2
let blast  = bodies in Blast, in sight                                     # a scene's Area3D
let hook   = line along aim within 40 m, speed 80 m/s, holds level         # flies; holds over time
tk.held += bodies in sphere grab_radius at anchor                          # a set kept
```

| Part | Means | Version 1 |
|---|---|---|
| `characters`, `players`, `bodies`, `entities` | what it finds: anyone's characters, players alone, bodies, characters and bodies | `players`, `bodies`, (both) |
| `in SHAPE [at PLACE] [turned to aim \| not turned]` | a sphere, a box with named axes (`across`, `up`, `ahead`), a capsule (`capsule 0.5 m 2 m`), or a scene's `Area3D` by name; turned as the body faces unless it says | `find SHAPE at (x, y, z) turned look` (axes only in comments) |
| `first … along aim\|facing, SHAPE, within D` | a line thrown at once: the first it meets | `cast … range D holds …` (speed 0) |
| `line along aim within D, speed V, holds level\|bodies\|characters\|players` | a line that flies; `while hook` lines act while it holds | `cast … speed V` |
| `in sight` | not behind the level | the same |
| `max N`, `characters first` | how many, nearest first; every character before any body | the same (`players first`) |

**A query never decides whether its ability happens.** The dash strike is one ability again; a miss
is the `else` of `if target`. Its cooldown is spent either way. A `let`'s lines are the `if` (or the
`while`) right after it, in its ability's first step.

**One, or none.** A query's `first` gives a `character?` (or `player?`, `body?`, `entity?`), like a field of that
type: `holding = first body along aim, within reach` keeps it. Both are tested the same way:
`if holding`, `if not holding`; `holding = none` empties it. A line acting on none does nothing, and a
field read through none is that field's start value: the simulation never stops on it.

**What a line finds, the next tick's conditions read.** The lines after it act on it, but an `if` of
the same step was decided when the step started (a mistake that says so). So the physics gun's press
finds (`ability Pick`, `starts when use pressed`), and its `Grab` `runs while use held and holding`:
a miss grabs nothing and says nothing.

A set kept across abilities (a field of a plural type: `tk.held bodies, max 8` in `state of owner`;
`held` alone is a word) takes what is added until it is full, and nothing its player threw while its
mark lasts; `tk.held -= b` takes one out; `release tk.held` empties it (what it held keeps the speed it
has); `tk.held is empty`, `is full` (or `is not`). `for each b in tk.held` goes through it as the tick found it, and `steer
tk.held …` acts on each. An entity or a set member that goes (broken, gone) is let go of.

### Places and directions

| Place | Means |
|---|---|
| `owner`, `item`, `target` (a name) | where it is |
| `anchor` (a define) | where the define says |
| `point D along aim, stopped by level` | D along the aim from the chest, short of anything static |
| `at up 1 m ahead 1.3 m` | in the owner's frame |

Directions: `along aim` (where the player looks), `along facing` (level, where the body faces), `up`,
`down`, `away` (from the owner, or the blast's middle), `toward PLACE`, `along move`.

### What a line does

Every line says whom it acts on.

| Line | Does | Version 1 |
|---|---|---|
| `NAME = V`, `NAME += V`, `NAME -= V [per second]` | a field changed | `change` |
| `emit EVENT(FIELDS)` | an event said at the owner (`emit jab.hit(p)`: p its target) | `emit EVENT value V` |
| `push WHO along DIR by V` | adds a velocity | `impulse V along DIR` |
| `push WHO along DIR to V, horizontal\|vertical` | sets that part of its velocity | `impulse … replace horizontal` |
| `push WHO away by momentum M, max V` | adds, as a blast pushes: a heavier body less | `impulse … kind momentum top V` |
| `force WHO along DIR by A [, max V] [, ramp T]` | adds A (m/s²) every tick while it lasts | `force` |
| `steer WHO toward PLACE, speed V, accel A [, for T]` | brings its velocity to V toward a place (a field's body: the point where its line met it, else its centre) | `steer … speed V strength A` |
| `movement WHAT V, … [, for T]` | its movement, while it lasts: `walk 7 m/s`, `sprint 12 m/s`, `jump 0 m/s`, `gravity 0 m/s²`, `air control 0.6`, `friction 0`, `max fall 2.5 m/s`, `airborne`, `along camera` | `move` |
| `launch carried\|new KIND along aim, speed V, lift V, ahead D, lives T` | an item thrown: sets the speed it leaves with | `launch` |
| `throw WHO along DIR, speed V, marking EVENT for T` | a body thrown (its speed set); the first other player it strikes within T has EVENT said at them | `throw … marks EVENT for S` |
| `break level within R of PLACE, speed V, gone after T` | breakable walls near a place lose their pieces, which fly off at V | `break radius R speed V seconds T` |
| `link with hook, reel V [, alone]` | a rope to what the line holds | `link reel V alone` |
| `give WHO status S for T` | a timed status | `apply S for T on WHO` |
| `release SET`, `X = none`, `despawn item` | a set emptied; one made none; the item takes itself away (an item's own ability) | `remove self` |
| `X = first WHAT along aim\|facing, within D` | what is first along a line from the player (`character`, `player`, `body`, `entity`), kept in the field `X` (`body?`); none when nothing is. At once, in the order of its lines: the lines after it act on it, the next tick's conditions read it | none |
| `SET += X`, `SET -= X` | the field `X`'s entity kept in the set (while it has room), or taken out (`X` what a for each found: as before) | none |
| `BODY.static = true\|false` | Box3D's static where it is (nothing moves it, not even gravity), or dynamic again, at rest | none |
| `BODY.scale = V` | V times as big as it was made (0.1 to 10): its shapes about its origin, its mass, its drawing (`b.scale = 2 * b.scale`) | none |
| `move BODY to PLACE`, `move BODY DIR by D` | its centre put at the owner's chest or a point along the aim, or moved D along a direction; at once, its speed kept | none |
| `turn BODY to aim\|facing`, `turn BODY by A around up\|aim\|facing\|across` | turned about its centre at once: as the owner looks (heading and pitch) or faces; or by A about the axis (`across`: the owner's right), by the right hand's rule, as Godot's `rotate` (about up: counterclockwise seen from above) | none |
| `turn BODY by mouse[, max V]` | the body's turning brought to the player's mouse while an ability `captures mouse` (yaw about up, pitch about the look's right), at up to V (`°/s`, 720 unless said); no mouse: no turning at all, so it keeps the way it faces | none |
| `weld BODY to B` | held to B as they are now, rigidly | none |
| `rope BODY to B[, length D]` | no further from B than D (as far as they are, unless said); slack, and they still meet | none |
| `spring BODY to B[, length D][, stiffness N]` | pulled back toward D apart, and pushed (N: cycles a second, 2 unless said) | none |
| `hinge BODY to B around up\|aim\|facing\|across` | their points brought together, turning about the axis only (a wheel, a door) | none |
| `pivot BODY to B` | their points brought together, turning every way | none |
| `nocollide BODY with B` | they pass through each other | none |
| `unjoin BODY` | every joint it has let go (a glued wall's welds too) | none |
| `despawn BODY` | gone (its joints with it; a field naming it is emptied) | none |
| `spawn KIND at aim, within D[, lives T][, welded \| , on axle][, upright]` | one of a kind where the aim meets something within D, resting on it (else D along the aim), turned as the owner looks: a word names one of the map's kinds (`crate`), `MOD.KIND` a mod's item (`melee.bat`: lying there) or a mod's kind (`props.crate`); `welded`: to what the aim met, where they touch, standing out of that face (its scene's +Z along the face's normal, so its forward, -Z, points into it: a thruster on a crate's back pushes it ahead, one on its top stands up; its weld goes with it); `on axle`: standing out of that face the same way, on an axle along the face's normal through its centre, free to turn (a wheel); `upright`: its up the world's and its front (-Z) toward where the player looks, welded or not (a seat) | none |
| `spawn copy of BODY at aim, within D[, lives T]` | a copy of a field's body there: its kind (else its plain shape), its size, frozen if it is, turned as it is | none |
| `follow PATH over T` | carried along a `Path3D` of the scene | the same |

A BODY is a loose body (a prop, an item lying about, a ragdoll's part; not a player): a field's, a set's
(each), or what a `for each` found (a frozen one too). Every machine changes it on the same tick (a
physics event). A ragdoll is one entity of eleven bodies: `first body along aim` finds the part it
meets (a forearm: held, frozen, welded by itself, the rest hanging from it), `first entity along aim`
the ragdoll; `despawn` of a part removes the ragdoll whole, `unjoin` keeps the joints between its
parts, and a part keeps its size. `BODY.static` and `BODY.scale` read back in an ability (`if aimed_at.static`; 0 for
none), as the tick found them: a line that changes one is read changed the next tick.

What a `spawn` makes is the owner's: it counts against the server's caps on what a player makes (the
oldest goes first) and lasts T, else as long as its kind says, else for ever (until undone or removed).
The server makes it and every machine gets it as a physics event, the spawner too, a round trip
later (a sound at once hides it, as the tool gun's). A kind no map nor running mod has spawns nothing
(the server says so when it starts). A mod's kinds join every map's ([maps](maps.md#a-mods-kinds)). A copy
is of a loose body of a kind or a plain shape: not an item (its fields), a ragdoll, a chest, a
wall's piece. The sheet is not told the new one's name (its NetId is made when the event is applied).
A player's spawns and the joints it made are undone newest first by a mod (`ctx.Undo`: the tool gun's Z).

A joint's B is a field's body, or `aim, within D`: what the player's aim meets now, a loose body or
the level (a rope from the ceiling). Each end is held where a line met it: a field that
`first … along aim` filled keeps where its line met the body, in the body's own frame (so it moves
with it); the aim, where it meets it; anything else at its centre. Two clicks, as a tool gun's:

```
state of owner
    first   body?
ability Pick
    starts when use pressed and not first
    do
        first = first body along aim, within reach       # and where the line met it
ability Tie
    starts when use pressed and first
    do
        rope first to aim, within reach, length 2 m      # from there to where the aim meets now
        first = none
```

A body that leaves the physics world (taken over, picked up as an item) lets go of its joints.

## An entity's sheet

A mod's kind (`props.thruster`, [maps](maps.md#a-mods-kinds)) may carry a sheet: `entity MOD.KIND`. Each
entity of the kind runs it, on every machine, in the physics world (as the grenade's `as item` blast):
it reads only what the physics world has, its own fields and its body, so nothing it does is sent.

```
cbsheet 2
entity props.thruster
tuning
    power 160 m/s²
state
    firing bool                  # its own (no "of": an entity's sheet has no other)
inputs
    thrust = key Y               # its owner's: who spawned it
ability Start
    starts when thrust pressed
    do
        firing = true
ability Thrust
    runs while firing
    every tick
        force self along facing by power
```

| | |
|---|---|
| `state` | its own fields, on its board; they start as said, the first time it runs |
| `inputs` | keys of its owner's (who spawned it): every one of a player's thrusters on Y. The server sends the press and the release to every machine as an event |
| `starts when KEY pressed`, `starts when KEY released` | once, on its owner's press or release |
| `starts on used` | once, when a player uses it: E on its prompt (a `CbPrompt` in its scene, [maps](maps.md#a-prompt)). Anyone may |
| `press KEY`, `release KEY` | its owner's key, for its owner's things that start on it: a button (`props.button`) presses Y, and its owner's thrusters fire until it lets go |
| `runs while C` | every tick C holds on its own fields (`runs while true`: always) |
| `self` | the entity itself: `force self along facing\|up\|down by A` (`facing`: its own forward, -Z of its scene: into the face it was welded to), `push self ...`; `NAME = V`, `emit EVENT` |
| `seat user` | in a `starts on used` ability: the player who used it sits in it, if nobody does (a seat; a kind's `CbSeat` does this with no sheet: [maps](maps.md#a-mods-kinds)). Sitting, the player is carried by it (its feet where its origin is, facing its front, -Z), pushes nothing, and its movement keys go to what is joined to it; jump stands it up, as do death and the seat going |
| `driven`, `drive_forward`, `drive_right` | someone sits in a seat it is joined to (by welds, axles, ropes: its contraption), and the keys they hold: -1, 0, 1 (S or W, A or D) |
| `wheel_ahead`, `wheel_side` | a wheel's: which way turning it about its +Z moves it along its seat's front (1, -1; 0: neither), and which side of the seat it is on (1 right, -1 left). A wheel of one's own on a hinge: `motor self at top * wheel_ahead * clamp(drive_forward - drive_right * wheel_side, -1, 1), torque power` (a `CbWheel` drives itself, no sheet) |
| `motor self at S, torque T` | its axle (the one it was put on: `spawn …, on axle`) driven at S (°/s) about its own +Z, relative to what it is on, with up to T (N·m), every tick the line acts; the ticks none does, it turns free |

Not yet: a key each, set as it is placed (skipped: [kept open](../ROADMAP.md#postponed-kept-open)),
`reactions` (it shows only its look), `starts when C` on its fields, other lines.

## `reactions`

What the viewer sees and hears. They change nothing.

```
reactions
    on item.use
        at Muzzle, attached:  muzzle_flash
        at Muzzle:            shot_sound
    on item.reach
        beam tracer between Muzzle and end_point
    on item.hit if target is character      at point: hit_player
    on item.hit if target is character, seen by holder only   at holder/Head: hit_marker
    while Hold.active                       at anchor: effect tk_orb
    while hot_left > 0
        set Model/Barrel:surface_material_override/0:emission_energy_multiplier to 4
    predict item.use2 when use2 pressed and not reloading, cooldown mark_time
```

| Part | Means | Version 1 |
|---|---|---|
| `on EVENT [if C]` | an event said at the item's holder (in an item), or anyone (in a `reactions` file) | `react on EVENT if C` |
| `while C` | while it holds; what it set is put back, what it made taken away, after | `react while C` |
| `seen by ROLE only` | only on the screen of the event's ROLE (`holder`, `actor`, `target`, a named field); the one way to say it (`if holder is local` is a mistake) | `if local` (its subject unsaid) |
| `at PLACE[, attached]` | where: a part of the item's scene (`Muzzle`), a part of a player (`holder/Head`), an event's point (`point`, `end_point`, a named field); `attached`: it rides along; `, up 0.1 m` (`across`, `up`, `ahead`): moved | `at …`, `offset X Y Z` |
| `beam ASSET between PLACE and PLACE` | stretched from the first to the second | `at beam from …` |
| `wait T` | on a line of its own: the lines after it happen T later, as an ability's steps do | `after T`, its lines under it |
| `chance P`, `cooldown T` | only so often | the same |
| `server only` | only on the event the server says, not on one predicted | the same |
| assets by name, or `sound F …`, `effect F for T` | played there | `sound`, `create` |
| `play PATH ANIMATION [else ANIMATION]` | an `AnimationPlayer` plays it (in a `while`: the other once it stops) | `play PATH ANIMATION off ANIMATION` |
| `set PATH:PROPERTY to V [blend T]` / `to EXPRESSION` | a property | `set` |
| `call PATH METHOD [ARGS]` | a listed method (`restart`, `show`, `hide`) | `call` |
| `shake S for T`, `flash COLOR for T` | the viewer's camera and screen | the same |
| `predict EVENT when C[, cooldown T]` | the press plays the event's reactions at once, before the server says it (the server's decision, its C++'s) | `predict ACTION as EVENT` |

Conditions in a reaction read the holder (in an item), or the entity the event is said at, and the
event's fields by name. An `on` or a `while` with one line may have it on the same line, after some
spaces.

## `hud`

```
cbsheet 2
hud brawl.uppercut_slot

control Line
    text "[{key:slot3}]  UPPERCUT  READY" if brawl.uppercut.Rise.ready
        else "[{key:slot3}]  UPPERCUT  {brawl.uppercut.Rise.cooldown}s"
    bind modulate:r to 1 - 0.45 * brawl.uppercut.Rise.ready
control Combo
    show if combo > 0
    text "COMBO {combo}"
```

`control PATH` (a control of the HUD scene), `show if C`, `text "…" [if C] [else "…"]`, `bind
PROPERTY to EXPRESSION`. A HUD reads the local player's fields and abilities. *Version 1: `hud PATH`,
two `text … if` lines for one choice.*

## Units

| Quantity | Unit |
|---|---|
| distance, size | `m` |
| speed | `m/s`; turning `°/s` |
| torque | `N·m` |
| acceleration, gravity | `m/s²` |
| time | `s` |
| mass, momentum | `kg`, `kg·m/s` |
| angle | `°` |
| loudness | `dB` (pitch, jitter: ratios) |
| damage | `hp` |
| a rate | `… per second` |
| counts, fractions, multipliers, a 0-to-1 share | none (`max 8`, `air control 0.6`, `friction 3`, `chance 0.3`, `shake 0.25`) |

A number that takes a unit without one is a mistake; one with the wrong unit too (`cooldown 0.4 m`).

## Examples

```
cbsheet 2
item gun                                    # gun.cbsheet: the pistol and the rifle extend it
from item: use, use_failed, reload, reach, hit   # the item mod's events (its C++ shoots)

tuning
    capacity 10   fire_interval 0.2 s   damage 10 hp   range 80 m
    reload_time 1.5 s   kill_push 6 m/s   prop_push 4 m/s

state
    rounds      int  = capacity
    magazine    int  = capacity
    reloading   bool = false
    reload_left timer

inputs
    fire   = use
    reload = key R

routine shoot
    rounds -= 1
    emit item.use

ability Fire
    starts when fire pressed and rounds > 0 and not reloading
    cooldown fire_interval
    do shoot

ability Dry
    starts when fire pressed and rounds == 0 and not reloading
    cooldown fire_interval
    do
        emit item.use_failed
        start Reload

ability Reload
    starts when reload pressed and rounds < magazine and not reloading
    do
        reloading = true
        reload_left = reload_time
        emit item.reload

ability Reloaded                            # whoever carries it: a gun put away still reloads
    starts when reloading and reload_left == 0
    as carrier
    do
        reloading = false
        rounds = magazine
```

The reload's time is a timer on the gun, not a `wait`: an ability waits only while its item is out,
and a gun put away mid-reload finishes it (the chat's `wait …, also while put away`).

```
cbsheet 2
item gun.rifle extends gun

tuning
    capacity 30   fire_interval 0.1 s   damage 14 hp   range 120 m
    reload_time 2 s   kill_push 5 m/s   prop_push 2.5 m/s

assets
    muzzle_flash effect rifle_flash for 0.2 s
    shot_sound   sound rifle_shot -7 dB, pitch 1.25, jitter 0.05, range 80 m
    tracer       effect rifle_tracer for 0.06 s
    hit_prop     sound rifle_ricochet -18 dB, jitter 0.3, range 30 m   and   effect rifle_spark for 1 s
    hit_player   sound rifle_body_hit -10 dB, jitter 0.15, range 40 m   and   effect rifle_puff for 1 s
    hit_marker   sound rifle_hit_marker -8 dB

replace ability Fire                        # automatic
    runs while fire held and rounds > 0 and not reloading
    cooldown fire_interval                  # (a press again soon after a let-go waits it out)
    every fire_interval
        shoot

replace ability Dry                         # empty while held: reload without letting go
    starts when fire held and rounds == 0 and not reloading
    do
        emit item.use_failed
        start Reload

reactions
    on item.use
        at Muzzle, attached:  muzzle_flash
        at Muzzle:            shot_sound
    on item.reach                                         beam tracer between Muzzle and end_point
    on item.hit if target is character                    at point: hit_player
    on item.hit if target is not character                at point: hit_prop
    on item.hit if target is character, seen by holder only  at holder/Head: hit_marker
```

The rifle tells a player hit from a surface by what it hit, not by the damage (the review's bug).

```
cbsheet 2
common brawl                                 # brawl/common.cbsheet: every brawl file sees these

state of owner
    combo       int
    combo_left  timer
tags      attack, punch, guard
statuses  pulled
```

```
cbsheet 2
item brawl.telekinesis                       # brawl/client/prefabs/telekinesis.cbsheet, as shipped (M311)

tuning
    tk.reach 6 m   tk.pull_speed 14 m/s   tk.throw_speed 30 m/s

state of owner
    tk.held  bodies, max 8                   # a set (held alone is a word)

inputs
    use2 = key MouseRight
    hold = use2

events
    tk.pulled(target: character)
    tk.struck(target: character)

tags      attack, guard
statuses  pulled

define anchor = point tk.reach along aim, stopped by level

ability Pull
    starts when use pressed and tk.held is empty
    tags attack
    blocked by tag guard, status pulled
    cooldown 4 s
    do
        let target = first character along aim, sphere 0.4 m, within 18 m
        if target
            emit tk.pulled(target)
            give target status pulled for 0.6 s
            steer target toward owner, speed tk.pull_speed, accel 60 m/s², for 0.6 s

ability Hold
    runs while hold held
    blocked by status pulled
    every tick
        break level within 2 m of anchor, speed 2 m/s
        tk.held += bodies in sphere 3 m at anchor
        steer tk.held toward anchor, speed 12 m/s, accel 40 m/s²
    on end
        release tk.held

ability Throw
    starts when use pressed and tk.held is not empty
    tags attack
    blocked by tag guard, status pulled
    do
        for each b in tk.held
            throw b along aim, speed tk.throw_speed, marking tk.struck for 2 s
        release tk.held
        stop Hold until hold pressed
```

Throw takes what Hold holds, and Hold does not take it back (the review's bug); the brawl mod's C++
hears `tk.struck` and hurts, as today.

One and a set side by side, as the physics gun keeps them (`server_mods/physgun/client/prefabs/physgun.cbsheet`, abridged):

```
state of owner
    holding     body?                       # what it holds: one, or none
    distance    float                       # how far out (0: as far as it was grabbed)
    frozen      bodies, max 16              # what its player froze: kept when the gun is dropped

define grabbed_at = holding.distance if holding.distance > 0 else grab_distance
define held_at = distance if distance > 0 else grabbed_at    # (the grab's first tick reads 0)
define anchor = point held_at along aim, stopped by level

ability Pick                                # the press finds; Grab carries it from the next tick
    starts when use pressed
    do
        holding = first body along aim, within reach

ability Grab
    runs while use held and holding         # a miss: never on (no sound, the wheel still zooms)
    captures wheel
    on start
        holding.static = false
        frozen -= holding
        emit grabbed
    every tick
        distance = clamp(held_at + wheel * notch, near, far)               # notches: no rate
        steer holding toward anchor, speed follow_speed, accel follow_accel   # by where it was grabbed
        turn holding by mouse, max turn_speed       # no mouse: no turning, it keeps the way it faces
    on end
        holding = none
        distance = 0 m

ability Rotate                              # E: the mouse turns what is held, the view holds still
    runs while rotate held and Grab.active
    captures mouse

ability Freeze
    starts when pin pressed and Grab.active and frozen is not full
    do
        holding.static = true
        frozen += holding
        holding = none                      # so Grab ends, until the button is pressed again
        emit froze
```

A `+=` in `every tick` says its rate (`per second`), but one that reads this tick's `wheel` or `mouse`
is a count of notches or degrees, not a rate. The game sends the mouse and the wheel only while an
ability of the player's captures them, and then turns no camera with them.

```
cbsheet 2
item brawl.fist

inputs
    punch = use

events
    fist.strike
    fist.ready
    jab.hit(target: character)
    finisher.hit(target: character)

define reach = characters in box across 0.8 m up 1.2 m ahead 2.6 m, at up 1 m ahead 1.4 m, turned to aim, max 1

ability Jab
    starts when punch pressed and not linked and combo < 2
    tags attack, punch
    blocked by tag punch, tag guard, status pulled
    cooldown 0.3 s
    do
        combo += 1
        combo_left = 1.5 s
        wait until fist.strike or 0.35 s
        for each p in reach
            emit jab.hit(p)
            push p along facing by 4 m/s
        wait until fist.ready or 0.7 s

ability Finisher
    starts when punch pressed and combo >= 2  # (no `not linked`, as today: the jab has one; the owner's)
    …

ability ComboOver
    starts when combo_left <= 0 and combo > 0
    as carrier
    do
        combo = 0
```

```
cbsheet 2
item frag.grenade

from frag: thrown, blast                     # what the frag mod's C++ says and publishes
from frag: radius, break_radius, rubble_seconds   # (release and push: words, written whole)

define falloff(b) = (b.distance < radius) * (1 - b.distance / radius)    # 1 at the middle, 0 from radius

ability Throwing
    starts when use pressed
    as carrier                                 # from wherever it is carried, with its own key
    cooldown 0.7 s
    lasts 0.7 s
    do
        wait until frag.release or 0.3 s       # the arm's clip's marker
        emit frag.thrown
        launch carried along aim, speed 15 m/s, lift 3 m/s, ahead 0.8 m, lives 2.5 s

ability Blast
    starts on expired
    as item                                    # the grenade lying in the world, on every machine
    do
        emit frag.blast
        break level within break_radius of item, speed frag.push, gone after rubble_seconds
        for each b in bodies in Blast, in sight
            push b away by momentum 6 kg * frag.push * falloff(b), max 30 m/s
            push b up by momentum 6 kg * 0.35 * frag.push * falloff(b), max 12 m/s
```

`b.distance` is how far b is from the query's middle (the item, here).

```
cbsheet 2
player flight.moves                          # every player's

state of owner
    flight.on  bool                          # (written whole: `on` is a word)
    fuel       float
state of world
    jetpack_on  bool

inputs
    fly = key T

events
    started
    stopped
    thrust

ability FlyOn                                # one press starts one of the two: both read
    starts when fly pressed and not flight.on    # flight.on as the tick found it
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
    every tick
        fuel -= 30 per second
        emit thrust
        force owner up by 26 m/s²
```

```
cbsheet 2
reactions combat                             # combat/vfx/combat.cbsheet

from combat: hurt, killed

on combat.hurt, seen by actor only         flash rgba(0.8, 0.05, 0.05, 0.24) for 0.3 s   # said at who is hurt
on combat.killed, seen by target only      flash rgba(0.6, 0, 0, 0.55) for 1.2 s         # said at the killer
```

## Tools

| Tool | |
|---|---|
| `cb_sheet check FILE...` | reads each sheet (with what it extends and its mod's common file, from the folder above it with a `project.godot`), its mistakes as `FILE:LINE: why`; exit code 1 if any. Every name an expression reads is checked against the project's `cinderbox_names.cfg` (what the editor marks and the cook refuses, with the closest name there is); its abilities are compiled as the server compiles them, against the parts its owner's bake recorded |
| `cb_sheet fmt [--check] FILE...` | writes each sheet in the one style: tabs, no spaces at the ends of lines, one blank line at most; what it means is checked to stay the same |
| `cb_sheet test FILE.cbtest...` | runs each [sheet test](#tests) on the real server, headless; what failed as `FILE:LINE: why`; exit code 1 if any did |
| Godot's script editor | colours, names offered, mistakes on their lines as you type; **Project > Tools > Format Sheet** (as `cb_sheet fmt`, one undo) ([looks.md](looks.md#rules-sheets)) |
| VS Code | `tools/vscode-cbsheet`: colours for `.cbsheet` and `.cbtest`, and the `$cb_sheet` problem matcher for `cb_sheet check` and `cb_sheet test` (its README says how to install it) |

`cb_sheet` is built with the tests (`bin/cb_sheet`). `cb_tests sheets_shipped` checks that every
shipped sheet is version 2, in the one style, with no mistake; `sheets_golden` and `motions_golden`
record what each becomes.

## Limits

| Limit | |
|---|---|
| what a `for each` finds | 16 |
| a set (`tk.held bodies, max 8`) | 16 |
| times an `every T` repeats | as often as its step lasts |
| a player's abilities others see on at once | 16 (its own simulation: all) |
| abilities a server runs | 65,535 |
| `if`s a step decides | 16 |
| brackets, nots and minus signs inside one another in an expression | 64, as written (an `if`'s too, said at its own line) |
| steps an ability has | 64 |
| a step's `movement` values from expressions | 16 |
| movements a player is given at once | 6 (the oldest goes) |
| `let`s of a line an ability has | 1 |

## Seeing what an ability does

The debug HUD (F1) lists your abilities: each that is on, its step and what it waits for, how long it
has been on and has left, what its line holds; and the last one you asked for that did not start, and
why (its cooldown, its charges, its condition as written, it is on already, you may not act). An item's
ability whose item you do not have out says nothing (its key may be another's). A recording shows the
followed player's.

## Tests

A sheet test (M291) is a `.cbtest` file beside the sheet: what a player does with the item and
what must happen. It runs on the **real server**, headless (the mods a `cb_server` runs by
default, the file's own among them, read from their folders; a bot plays the script), so it tests
what players get, the mods' C++ included. Every shipped item has one; CI runs them all
(`net_sheet_tests`), and `cb_sheet test` runs one.

```
test "a press fires, an empty magazine clicks and reloads"
	item gun.pistol in hand
	set gun.rounds of item = 1
	press use at 0
	expect event item.use at 0
	expect gun.rounds of item == 0 at 0.1
	press use at 0.5
	expect event item.use_failed at 0.5
	expect gun.rounds of item == 12 at 2.1
```

| Line | Does |
|---|---|
| `test "NAME"` | a test: the lines under it, on a fresh server |
| `mods NAME, NAME` / `option NAME VALUE` | mods beside the defaults (the brawler's kit, a switched-off one); a mod option |
| `item KIND in hand` | the tester holds one (given if it has none, its slot chosen) |
| `set FIELD [of item\|of world] = N` | a field when the script starts |
| `other ahead D [right R]` / `crate ahead D [right R] [up U] [size S]` | a second player facing the tester; a loose box |
| `look PITCH` | degrees up (down: negative); the tester faces ahead |
| `press ACTION at T` / `hold ACTION from T to T2` | `use`, `jump`, `sprint`, `forward`, `back`, `left`, `right`, a mod's action (`use2`, `reload`), or a carried item's kind (its slot's key: `brawl.slam`) |
| `mouse DX DY from T to T2` | the mouse moved DX right and DY up (degrees) every tick then: `mouse.x`, `mouse.y` of an ability that `captures mouse` |
| `expect event EVENT at T [within S]` | said between T and T + S (0.2) |
| `expect no event EVENT [from T to T2]` | never said (then) |
| `expect NAME [of item\|of other\|of world] OP N at T` | after the tick at T: a field, a status (1 or 0), `distance` (tester to other), `speed`, `seated` (1 while the tester sits in a seat), `spawned` (how many the tester made), `made_up`, `made_away`, `made_ahead` (where the newest of them is: above the tester's feet, along the ground, ahead); `==`, `!=`, `<`, `<=`, `>`, `>=` |

Times are seconds from when the script starts (everything placed, the item in hand, half a second
to settle).

## The nodes

A sheet is the one way to write a motion: the motion nodes (`CbMotion`, `CbImpulse`, `CbForce`,
`CbMove`, `CbLink`, `CbLaunch`, `CbProbe`) and `CbCurve` were deleted in M268 (no shipped mod used
them after M243). What a sheet names stays a node: `CollisionShape3D` and `Area3D` (shapes),
`Marker3D` (arrows and places), `Path3D` (paths).

## Planned

| What | |
|---|---|
| A `let` in a `runs while`; a field from a query along a sphere | today a field from a line (`holding = first … along aim`) |
| An `if` that sees what a line of its own step found | today the next tick's conditions (the physics gun's `Pick` and `Grab`) |
| An `emit` naming a field's entity (the physics gun's sounds at the body, its beam) | today what a `for each` or a `let` found |
| `at POINT` for an emit, an effect's place | today a `for each`'s query and a `break` |
| A `let` in a later step | today a line is thrown when its ability starts |
| A sheet test that drives the other player, or moves the tester by more than its keys | the other stands; the tester faces ahead |
| The player's body | `wall` (a condition and a direction), `teleport`, passing through, not hittable, the capsule's size, keep speed and steer, hidden from others ([ROADMAP.md](../ROADMAP.md#parked)) |

| Open question | Leaning |
|---|---|
| Two slows on one player: the stronger, the newer, or multiplied? | the newer wins per parameter (today's); a `multiply` to stack |
| May a sheet change another player's fields? | not at first: health is a mod's rule (`emit`, then the mod's C++) |
| `as item` for a map's prop (a mine, a door)? | later |
| A shape that follows a bone (a sword's arc)? | later: a line along a pose marker over the swing's ticks |

## From version 1

What each spelling of version 1 (no longer read) became:


| Version 1 | Version 2 |
|---|---|
| `cbsheet 1`, blocks of any kind in any order | `cbsheet 2`, the file's kind, sections in order |
| a motion set's sheet | `player NAME` |
| `param` | `tuning` |
| `field X int`, `on item`, `on world` | `state of owner`, `state`, `state of world` |
| `event` | `events` with named fields |
| `action X key K` | `inputs`: `X = key K` |
| `tag`, `status` (repeated in every brawl sheet) | the `common` file's `tags`, `statuses` |
| `let` | `define`, `routine` |
| `uses res://…`, `replace motion` | `extends NAME` (a file of the same mod, by its name), `replace ability` |
| `motion X on use` / bare `use` | `ability X` + `starts when use pressed` / `runs while use held` |
| `on press X`, `pressed.X`, `held.X`, `using.KIND` | `X pressed`, `X held` |
| `when C` / `while C` | `starts when C` / `runs while C` |
| `until C` | `ends when C` |
| `for carrier`, `on item` | `as carrier`, `as item` |
| `cooldown S shared NAME` | `cooldown T, group NAME` |
| `uses N refill ground` | `charges N, refill when grounded` |
| `wait for X within S` + `timeout`, `wait for X or S` | `wait until X or T` |
| `find …` (its lines further in), `turned look` | `let x = …` or `for each x in …`, `turned to aim` |
| `cast …` (deciding whether the motion happens) | `let x = first …` + `if x` |
| `grab` (holding while on) | `tk.held += …`, `release tk.held` (a set of the owner's) |
| `impulse`, `force`, `steer`, `move`, `apply`, `change` | `push`, `force`, `steer`, `movement`, `give … status`, `=` / `+=` |
| `speed S` / `strength A` / `top S` | `speed V` / `accel A` / `max V` |
| `active M`, `ready M`, `cooldown M` | `M.active`, `M.ready`, `M.cooldown` |
| `combat.health of target`, `local@pickup.target` | `target.combat.health` (or `target.health`, imported), `local.pickup.target` |
| `react on E if C` / `react while C`, a reactions sheet | `reactions`: `on E if C` / `while C`, a `reactions` file |
| `as actor`, `as target`, `if local` | the event's fields by name; `seen by ROLE only` |
| `event.value`, `event.strength` | the event's fields by name |
| `at beam from PATH`, `at end` | `beam ASSET between PATH and end_point`, `at end_point` |
| `play PATH A off B` | `play PATH A else B` |
| `server only`, `predict A as E` | `server only`, `predict E when C` |
| `hud PATH`, two `text … if` lines | `control PATH`, `text … if … else …` |
| `!` | `not` |
| `1` / `0` for a bool | `true` / `false` |
| a number without a unit (`force 160`, `volume -6`) | a unit, or a mistake |

## What the owner reads for

Choices made in writing this, any of which can go another way:

1. **A skill is an `item`** (the chat said `skill`): to the engine a skill is an item in a slot, and two
   words for one thing is what the review counted against version 1.
2. **`common NAME` files** hold what several of a mod's files share (fields, inputs, events, tags,
   statuses, assets, defines, routines; never abilities); its other files see them without an import.
   Another mod's names need `from MOD: …` or to be written whole.
3. **`starts on EVENT`** is a third way to start (the chat had two): the frag's blast starts on an
   event (its expiry), which a condition (`when`) would miss when it is said twice in a row.
4. **`wait until X or T` goes on either way**: version 1's `within` + `timeout` ended the motion after a
   missed strike; now the motion waits for its next step (the sword's `done`) as after a strike.
5. **`every T` acts at once**, then every T (as today; the chat wrote it out: `first one now`).
6. **Fields are dotted, `target.health`** (the owner's choice, 2026-12-02: Luau's way, and the chat's).
   A dot means "inside" everywhere (`Hold.active` and `shot.hit` already were); the first word says
   whether it is a mod, and nothing may be named like one.
7. **The events a mod's C++ declares keep their names and places** (`item.use`, `item.hit`'s
   `actor`, `target`, `value`): no mod's C++ changes in 6c. Named fields are for events a sheet
   declares; giving the C++'s names too is a later, small change to each declaration.
8. **The flight toggle stays two abilities**, on the tick snapshot, which the spec now states (the
   review's L24 wanted one: it would need a field read after its own change in the same step).
9. **The fist's finisher keeps working while grappled** until the owner says otherwise.
10. **The names** (revised 2026-12-02, after the owner's questions): `tuning` (not `parameters`: a
    define's inputs and a movement's walk, jump and gravity would be parameters too), `player` (not
    `moves`: in a Roblox fighting game the moves are the hotbar's skills, items here; not `abilities`:
    every kind of file holds abilities), `common` (not `mod`: every file is a mod's; not `shared`: a
    field's `shared` is taken), `reactions` (not `look`: the engine's look is an item's cooked
    drawing, and the aim was `look` too), `predict` and `server only` kept from version 1.
11. **One, or none, is `?`** (`grabbed body?`), as Luau writes an optional type (`Part?`), and as an
    event's field already was; the nothing is `none` (Luau says `nil`: `none` reads right to whoever
    does not know Luau). A set is a plural type and is empty, never none.
12. **The file's name says its mod** (M310: `item gun.pistol`, `player flight.moves`, `common brawl`):
    a bare name is its mod's, and the game holds every mod's sheets at once, so the file must say which
    without its host's help. An item's name is its kind (the name tests and HUDs use: `item gun.pistol in
    hand`, `brawl.uppercut.Rise.ready`); `extends gun` finds the file named `gun` of the same mod.
13. **Found building M311**: a `runs while` ability's once lines (an emit, a find, a break) happened
    once, when it started, in version 1: now they are `on start`'s, and `every tick`'s happen every tick
    (the telekinesis's hold breaks what its ball touches as it moves). `held` is a word (`hold held`): the
    set is `tk.held`. A `let` may be named `target` (an ability has no other).

## How it came to be

| Milestone | |
|---|---|
| M204 | blocks: steps, `if` / `else`, `end`, `when` |
| M205, M206 | `find`; `cast` (the grapple a sheet) |
| M207, M208 | curves, `time`, `distance`, `reach`; markers, `turn`, `follow` |
| M209, M210 | an item's motion, `break`, `remove self`; `kind momentum`, `every` |
| M211 | every mod's motions are sheets |
| M212 | effects on other players do not depend on the slots |
| M213 | made regular: where a line may stand, `target`, `along world (x, y, z)`, `turned`, `at`, shapes from the feet, `change` in a find, `use` a motion; a motion of one step on for its longest `move for` |
| M214 | every amount an expression |
| M215 | this reference, rewritten from what is built; the motion lines in the debug HUD |
| M283 to M285 | one compiler in plain C++ (`src/sheet`); a sheet a `.cbsheet` resource; version 1, one spelling for every block (`react`, `hud`, scopes, `wait for`, `create`, short names), every shipped sheet converted; this page moved from `sheets.md` |
| M286 | declarations in the sheet (`field`, `event`, `action`, `param`), read by the server from the mod's item; an item's numbers and own fields its sheet's (the `CbItem`'s `properties` and `fields` went); units |
| M309 to M311 | version 2: the spec ([step6c-plan.md](step6c-plan.md)), its reader into the same rules, what it asks of the simulation (a line that holds or misses, sets, `on end`, `start`, `stop … until`) |
| M312 | every sheet in version 2; version 1 no longer read; this page the language's (version 1's reference is in git history) |
| M313 | the physics gun: a field from a query, `freeze`, `unfreeze`, `turn … by mouse`, `captures mouse, wheel`, `SET += FIELD` |
| M313.1 | the second review ([step6c-plan.md](step6c-plan.md#6-the-second-review)): `is full`; a variant's misspelt number, and an `if` reading what its own step changed, are mistakes |
| M314 | the second review's choices: abilities end at death, `wait` in reactions, `seen by` alone, `x if c else y` and `clamp`, events named alone |
| M315 | a loose body's authority: `BODY.static` (for `freeze`, `unfreeze`), `BODY.scale`, `move`, `turn … to`, `turn … around` |
| M316 | joints: `weld`, `rope`, `spring`, `hinge`, `pivot`, `nocollide`, `unjoin`; a pick keeps where its line met the body |
| M318 | `despawn BODY`; `despawn item` for `remove item` |
| M320 | a ragdoll's part is a BODY (the ragdoll the entity) |
| M320.1 | `character` (anyone's) and `player` (a person's); `body` for `prop`; `characters first` |
| M323 | `spawn KIND at aim`, `spawn copy of BODY at aim` |
| M323.1 | `spawn MOD.KIND`: a mod's kind (`props.crate`) |
| M325 | `entity MOD.KIND` (an entity's sheet), `self`; `spawn …, welded` |
| M325.1 | an entity's `starts on used`, `press KEY`, `release KEY` |
| M325.1.1 | `FIELD.distance`: how far a field's body is; `steer FIELD` brings it by where its line met it |
| M325.2 | `spawn …, on axle`; an entity's `motor self at S, torque T`; the unit `N·m` |
| M325.3 | `seat user`; `driven`, `drive_forward`, `drive_right`, `wheel_ahead`, `wheel_side`; `spawn …, upright`; a field named as an engine value is refused |
