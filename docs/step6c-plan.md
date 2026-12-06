# Step 6c: the sheet language, settled

Added 2026-12-02, right after 6b, from the owner's language review
([Rules sheet language review](https://claude.ai/artifact/4P4SrbH9AEfUTMLWF6Rwzf): 37 shipped sheets
read without the manual) and the chat it came from
([claude.ai/share/f9156712…](https://claude.ai/share/f9156712-61d7-43be-8370-a6bed9b9fdf8)), whose end
writes the gun, the rifle, the telekinesis and a physics gun in a language made up from scratch, told
not to keep ours ([§3](#3-the-chats-language)).

**Why now**: modders will copy the shipped sheets, and 4c writes the owner's weapons on them. A
spelling changed after that is a change for everyone; changed now, it is the 37 sheets and a
converter. Every change is reconsidered before it is made, and what was dropped is said here.

## 1. The review, checked against the manual and the code

The review read the sheets alone. Much of what it found unstated is in the manual (`docs/sheets.md`,
`docs/motions.md`); the manual is long, so the review's point stands: a modder reading a sheet does not
see these rules. Checked 2026-12-02:

| The review asks | What holds today | Where it is said |
|---|---|---|
| Does a `cast` decide whether its whole motion happens? | yes: no hold, no motion (`MotionInputs::attach`) | `sheets.md`, Finding, in passing ("or the motion does not happen") |
| Do conditions read a start-of-tick snapshot? | yes: fields and motions as the tick found them | `motions.md` ("Conditions read the fields as the tick found them") |
| `when`: once, or every tick? | once, on the tick it turns true | `sheets.md`, Triggers |
| A `while` motion's lines: once or every tick? | every tick it holds; no steps | `sheets.md`, Triggers |
| Does `react while` undo what it set and made? | yes: a property put back, a scene taken away, an animation stopped | `looks.md` |
| `every T`: its first step at once? | at once, then every T while the step lasts | `motions.md` |
| A bare `use`: once per press, or while held? | `motion Use on use`: starts on the press, on while held (a guard holds; the boots dash once) | `sheets.md`, Triggers |
| Whose `if local`? | the subject's (`as actor` + `if local`: the actor is the viewer) | `sheets.md`, Words in expressions |
| `look D` stops at the level? | yes, a little short of anything static | `sheets.md`, Finding |
| What `marks` does | the first other player the body strikes within S has the event said | `sheets.md`, Lines |
| Built-in actions and fields (`use`, `jump`, `grounded`, `linked`) | the engine's, never declared | partly (`motions.md`'s list) |
| A field's default owner | the player | `sheets.md`, Declarations |

Its suspected bugs, checked:

| Suspected | Checked |
|---|---|
| The hurt flash plays for the attacker | **no**: `combat.hurt` is said at the victim (`a` the victim), and the reaction is `as actor` |
| The rifle's first automatic shot comes one interval late | **no**: `every` acts when its step starts |
| The bat's glow stays on | **no**: a `react while` puts the property back |
| The boots dash again every 0.4 s while held | **no**: `on use` stays on while held; its lines run once |
| The fist's finisher works while grappled, the jab does not | **true** (`Finisher` has no `not linked`): intended or not is the owner's |
| Telekinesis Throw finds the bodies again; Hold may grab the thrown ones back | **true** as written: Throw does not end Hold or use what it held |
| A rifle hit is a player's or a surface's by `event.value` (damage) | **true**: a player hit for 0 would look like a surface |
| Uppercut's `until` cannot matter (`lasts 0.05 s`) | **true** |
| Uppercut and Pull on a miss start no cooldown | to check (a cast gating its motion: no start, no cooldown) |
| The sword's `# SparksOnHit` names the wrong block | **true** (reactions have no names) |

## 2. What the review proposes

From its "How to make it better". Each is a decision; the right column is my recommendation. With
[D1](#4-the-choice)'s B (the chat's language), nearly all of them come with its shape.

| # | Change | Kind | Recommendation |
|---|---|---|---|
| L1 | One trigger grammar: `on press X` / `on release X`, `on EVENT`, `while COND` (buttons as `down X`), `when COND`; `held.X`, `using.X` and `until` go | semantics | yes for one spelling of a button's state (`down X`, `pressed X`); keep `until` (a held motion with steps needs it) |
| L2 | One subject word, `as ROLE`, in motions and reactions; `on` only triggers, `for` only measures time | spelling | yes |
| L3 | One duration word, `for TIME`; `seconds` goes (`lasts` stays) | spelling | yes |
| L4 | Time is a step (`wait T`, `wait for X or T`, `every T`); `within` + `timeout` go, and the strike blocks written twice with them | spelling | yes |
| L5 | Units on every quantity, named axes for shapes (`box across 1.2 m up 1.6 m ahead 2.4 m`), `dB`, `kg`, `m/s²` | spelling | yes |
| L6 | Named results: `-> held` after a query, used by later lines and other motions (`release Hold.held`) | engine | yes, scoped: within a motion first; across motions needs the simulation to keep the set |
| L7 | Named reactions: `react HitPlayer on item.hit` | spelling | yes |
| L8 | Every outside name declared, a mod's published ones too (`from mod frag: param frag.radius`) | organization | with L19 |
| L9 | Typed event fields (`event.target is player`, `event.damage`) instead of `event.value` | engine | yes for the target's kind (cheap: the event names both entities); more fields later |
| L10 | Explicit overrides: `override param gun.capacity 30` | spelling | yes |
| L11 | `true` / `false` for bools; `tag` / `status` in `blocked by` | spelling | yes |
| L12 | A cast never gates its motion; a miss is an `else` | semantics | yes: one rule a reader can see; dash strike becomes one motion again |
| L13 | Every motion named, with a trigger (no bare `use`): `motion Guard while down use` | spelling | yes |
| L14 | One form per kind of name: input (`down use`), fields through their owner (`item.gun.reloading`) | spelling | yes |
| L15 | Shared headers: `uses brawl/common.cbsheet` for every brawl skill's `tag guard`, `status pulled` | organization | yes (several `uses`) |
| L16 | Templates: one sheet for near-identical ones (frag and grenade reactions, the skill HUDs), its names as params | organization | later: after L15, if copies remain |
| L17 | A declared animation state (`state Throwing for 0.45 s on press use`) instead of an empty motion | semantics | yes |
| L18 | `not` only; `!` goes | spelling | yes |
| L19 | A names sheet per mod: its fields, events and actions, wherever its files are packed | organization | yes |
| L20 | `uses` only imports; charges get `charges 1 refill on ground` | spelling | yes |
| L21 | Named participants: `if local is target` | spelling | yes |
| L22 | `else` in a HUD's text; a HUD template (slot, label, motion) | spelling | yes for `else`; the template with L16 |
| L23 | One path syntax per kind, listed: scene `/`, property `:`, an entity by field `@`, names `.` | spec | yes (it is so already; the spec says it) |
| L24 | A toggle in one motion: `change flight.on = not flight.on` | semantics | yes (a change's value an expression) |

Not language: **a physics gun** (freezing a body, turning it, the mouse while a key is held, the
wheel as actions) is four engine changes ([§3](#3-the-chats-language) writes one).

## 3. The chat's language

The owner asked for the gun and the telekinesis "without this language: do not stay loyal to it", then
a physics gun in the result. What came back (indentation restored from the chat's PDF; the physics gun
summarized):

```
item Gun                                   # Pistol and Rifle extend it
    tune                                   # a variant may change any of these
        capacity 10   fire_interval 0.2 s   damage 10 hp   range 80 m
        reload_time 1.5 s   kill_push 6 m/s   prop_push 4 m/s
    assets                                 # a variant may swap these
        flash          muzzle_flash  for 0.3 s
        shot_sound     gunshot       -5 dB   range 70 m
        tracer         tracer        for 0.06 s
        hit_player     body_hit -8 dB range 40 m,   hit_puff for 1 s
    state                                  # per copy: a half-empty gun put away stays so
        rounds     int  = capacity
        reloading  bool = false
    input
        fire    = primary
        reload  = key R
    events
        shot(from: point, to: point, hit: hit?)     # hit is none on a miss
        dry
        reload_started
    routine shoot
        rounds -= 1
        let hit = ray from camera along aim, up to range, hits players and props,
                  as the shooter saw it    # lag compensation, stated
        emit shot(muzzle, hit.point or aim at range, hit)
    ability Fire
        starts when fire pressed and rounds > 0 and not reloading
        cooldown fire_interval
        do shoot
    ability Reload
        starts when reload pressed and rounds < capacity and not reloading
        do
            reloading = true
            emit reload_started
            wait reload_time, also while put away
            rounds = capacity
            reloading = false
    server                                 # only the server's copy; the rest is predicted
        on shot where hit is player
            damage hit.player by damage
            if hit.player died: push hit.player along aim at kill_push
    look                                   # presentation only; cannot change state
        on shot
            at muzzle, attached:  flash
            at muzzle:            shot_sound
            beam tracer from shot.from to shot.to
        on shot where hit is player    at hit.point: hit_player
        on shot where hit is player, seen by shooter only: hit_marker

item Rifle extends Gun
    tune
        capacity 30   fire_interval 0.1 s   damage 14 hp   range 120 m
    replace ability Fire                   # automatic
        runs while fire held and rounds > 0 and not reloading
        every fire_interval, first one now
            do shoot

skill Telekinesis
    tune
        pull_range 18 m   pull_radius 0.4 m   pull_speed 14 m/s   pull_time 0.6 s
        pull_cooldown 4 s   reach 6 m   grab_radius 3 m   grab_max 8   hold_speed 12 m/s
        break_radius 2 m   throw_speed 30 m/s   strike_window 2 s   impact_damage 0.8 hp per m/s
    from brawl                             # declared once in the brawl kit, used here
        status pulled
        tag attack, guard
    input
        pull_or_throw = primary
        hold          = secondary
    state
        held  set of bodies = {}
    define anchor = point along aim at reach, stopped by level      # recomputed every tick
    events
        pulled(target: player)
        struck(target: player, by: body, speed: m/s)
    ability Pull
        tag attack
        starts when pull_or_throw pressed and held is empty
        blocked while owner has tag guard or status pulled
        cooldown pull_cooldown             # spent on a miss too
        do
            let target = sweep sphere pull_radius from eye along aim, up to pull_range, first player
            if target
                emit pulled(target)
                give target status pulled for pull_time
                move target toward owner at pull_speed for pull_time
    ability Hold
        runs while hold held
        blocked while owner has status pulled
        each tick
            break level within break_radius of anchor
            held += loose bodies within grab_radius of anchor, up to grab_max total
            move held toward anchor at hold_speed
        on end
            release held
    ability Throw
        tag attack
        starts when pull_or_throw pressed and held is not empty
        blocked while owner has tag guard or status pulled
        do
            for each body in held
                launch body along aim at throw_speed
                for strike_window, when body touches a player p
                    emit struck(p, body, body.speed)
            release held
            stop Hold until hold pressed again    # so it does not catch what it just threw
    server
        on struck: damage struck.target by struck.speed × impact_damage
    look
        while Hold   at anchor:  effect tk_orb
        on pulled    at target:  sound tk_pull  range 40 m
```

**The physics gun** (Garry's Mod's: hold to grab a prop, the wheel pushes or pulls it, E and the mouse
turn it, Shift snaps the angle, right button freezes it, R unfreezes, R twice unfreezes all of
yours): the same sections; `push = wheel` an axis (notches this tick); a status `held_by_physgun` (one
holder a body); `state on owner` (a player's list of frozen bodies, kept when the gun is dropped);
`define can_grab(b) = b is prop and b lacks status held_by_physgun and (b.creator is owner or owner is
admin)`; `Grab` (`on start` a ray, a grip in the body's frame; `each tick` `move target so grip
reaches goal, up to follow_speed, accel follow_accel` and `turn target toward goal_turn ..., up to
turn_speed`; `on end` its status taken: it keeps its velocity, so a flick throws it); `Rotate`
(`capture mouse, camera holds still`; `mouse.x`, `mouse.y`); `Freeze`, `Unfreeze`, `UnfreezeAll`
(`starts when unfreeze pressed twice within double_tap`); no server section (it is all physics every
simulation agrees on). Players cannot be grabbed (who controls one while held is its own question).

### Its rules

- **Fixed sections**: `tune`, `assets`, `state`, `input`, `events`, abilities, `server`, `look`. A
  reader knows where each kind of thing is, and a variant (`extends`) overrides a section by name.
- **Two ways to start an ability**: `starts when C` (once, on the tick C turns true; a press is
  `fire pressed`) and `runs while C`. No other.
- **Who decides is in the structure**: everything is predicted; only `server` is authoritative.
- **Every query result has a name** (`let target = …`, `held`); a query never decides whether its
  ability happens: a miss is `if target` being false.
- **Lifetimes written out**: `on end`, `release held`, `stop Hold until …`, `wait …, also while put
  away`.
- **Time is a step**: `wait`, `every`, `each tick`, `for TIME`; indentation only means "for each" or
  "if".
- **Units on every quantity**, damage (`hp`) and rates (`per m/s`) too; **events carry named fields**
  (`hit is player`, `struck.speed`); **shared names come from one place** (`from brawl`).

### Against today's language

| The chat's | Today | What it takes |
|---|---|---|
| sections (`tune`, `assets`, `state`, `input`, `events`) | declarations anywhere (`param`, `field`, `event`, `action`), assets inline in each reaction | the front end only: they lower to today's declarations and reactions |
| `item X extends Y`, `replace ability` | `uses res://…`, `replace motion`, a param silently overriding | the front end only |
| `ability`, `starts when` / `runs while`, `do`, `each tick` | `motion X on use / on press / when / while` | the front end, and `on end` (new: lines when an ability ends) |
| `let x = sweep …, first player` + `if x` | a `cast`, which decides whether the motion happens | the simulation: a query's result named, a miss an `if` (the review's L12) |
| `held set of bodies`, `held += …`, `for each body in held`, `release held` | `grab` holds what it finds while its motion is on | the simulation: a set kept in a player's state across abilities |
| `start Reload`, `stop Hold until hold pressed again` | `end` (its own), `cancels` (starting, it ends others); nothing starts another | the simulation: two lines |
| `routine shoot`, `define anchor`, `define can_grab(b)` | `let` (text put in place, without parameters) | the front end: routines and defines put in place, with parameters |
| events with named fields (`shot(from, to, hit)`) | an event says its two entities and one value (and, to the look, a point and an end) | the simulation and the wire: an event's fields by name, from a fixed set of kinds (point, entity, number) |
| `server` (`damage hit.player by damage`) | the mod's C++ hears the event | a choice (below): today's line between sheets and C++ moves |
| `ray …, as the shooter saw it` | lag compensation in the gun mod's C++ | the simulation's queries rewound on the server: large |
| `look`, `assets` | `react on …` with each asset written in it | the front end only |
| HUDs | `hud` blocks | not in the chat: a `hud` section, `text … else …` |
| a physics gun's freeze, turn, mouse, wheel | none | the engine: the review's four changes |

## 4. The choice (decided by the owner, 2026-12-02)

| # | Decision | Decided |
|---|---|---|
| D1 | The language | **the chat's, as version 2**, compiled to today's rules (not the review's fixes on today's spelling) |
| D2 | `server` in a sheet | **no**: a sheet has no server section; the line stays at events, which the mod's C++ hears |
| D3 | `as the shooter saw it` (lag compensation in a sheet's ray) | **no**: the gun's hit test stays the mod's C++ |
| D4 | The physics gun | **the last milestone of 6c** |
| D5 | Converting the sheets | **by hand**; version 1 goes once all are converted |
| D6 | The review's bugs (the throw, the rifle's hit by damage, the uppercut's `until`) | **fixed in the conversion** |

## 5. Milestones

Numbers follow M308. Each: the golden files and every check passing, the manual and the editor's
words (completions, colours, the VS Code grammar) with it.

| # | Milestone | What | Done when |
|---|---|---|---|
| M309 (**written** 2026-12-02: [sheets.md](sheets.md); the owner reads it) | **Version 2, specified** | the chat's language made whole: every construct of version 1 given its place (motion sets, world reactions, HUDs, a mod's names, statuses, tags, grabs, links, items' own motions), on one page with a table from version 1; the owner reads it before anything is built | every one of the 37 sheets can be written in it on paper |
| M310 (**done** 2026-12-03: [HISTORY](HISTORY.md)) | **The front end** | `cbsheet 2` read to today's rules: sections, abilities, `extends`, routines and defines, `look` and `hud`; `cb_sheet check`, the cook, the editor's marks and completions for it | a version 2 sheet beside its version 1 compiles to the same rules (the golden files) |
| M311 (**done** 2026-12-03: [HISTORY](HISTORY.md)) | **What it needs of the simulation** | a query's named result and a miss as `if`; a field that holds one entity or none (`body?`), and a set of them, kept across abilities; `on end`; `start` and `stop … until`; events with named fields (the wire too) | the telekinesis written as in §3 plays as it is meant to (the throw takes what Hold held) |
| M312 (**done** 2026-12-03: [HISTORY](HISTORY.md)) | **Every sheet in version 2** | the 37 sheets rewritten by hand, §1's bugs fixed on the way; version 1 removed | no version 1 sheet ships; the owner's playtest finds nothing changed that was not meant to |
| M313 (**done** 2026-12-04: [HISTORY](HISTORY.md)) | **The physics gun** | freezing a body (every simulation on the same tick), turning one (an angular `steer`), the mouse in the input stream while a key holds, the wheel as an axis; a `physgun` mod written in version 2 | the chat's physics gun, played by hand |

**Done when** no version 1 sheet ships, the one-page spec answers the review's questions, and the
physics gun is a mod.

## 6. The second review

The owner's second review ([Rules sheet language v2 review](https://claude.ai/artifact/D7ssFuXTtuxzYmiiuGEpZX),
2026-12-04) read the sword, the telekinesis, the bat, the rifle and the physics gun, without the
mods' `common` files. Checked against the code the same day; what is true and cheap is fixed in
M313.1, the rest is the owner's.

| The review says | What holds | Done |
|---|---|---|
| A miss still grabs: its sound plays; R at nothing plays the unfreeze sound | **true**; and the `if grabbed` it proposed would not work: an `if` is decided when its step starts, before the line above finds | M313.1: the press finds (`Pick`), `Grab` runs while the button is held and something is; R finds (`Spot`), `Unfreeze` starts when it found one; R twice with nothing frozen says nothing; an `if` reading what its own step changed is a mistake |
| The tip stays visible | no: a reaction's `while` puts back what it set | |
| `on end` when put away, dropped, dead | put away, dropped: at once (an item's abilities need it in the hand); dead: at the first tick alive (a dead player's abilities do not run; what it held falls) | the owner's: end them at death |
| The 17th freeze is lost from the list | **true** | M313.1: `is full`; a full list freezes no more |
| Two players can grab one body | **true** | the owner's: one holder per body |
| A freeze while held relies on `steer none` | stated (a line on none does nothing) | M313.1: the freeze lets go, so `Grab` ends |
| Events, tags, statuses undeclared; a typo makes a new event | no: they are in the mod's `common` file; `emit swnig` is refused ("did you mean sword.swing?") | |
| Bare and whole names mixed (`hit`, `sword.blocked`, `tk.`) | the spec's rule: whole when the bare name is a word (`blocked`, `held`); `tk.` is the telekinesis's part of the brawl mod's names (`tk.reach`, as `jab.hit`) | the owner's: rename `blocked`, `held` |
| Whose events an item hears; `react while` undoing a `set`; `marking` | in the spec (`reactions`, the line table) | |
| A variant's misspelt number (`capacty 30`) passes | **true** | M313.1: a mistake, with the closest name |
| `turn grabbed by mouse` belongs in Rotate; a degrees-per-pixel number is missing | no: with no mouse it holds the turning at 0 (in Rotate, a held body would tumble without E), and the mouse comes in degrees, as the view would have turned (the player's own sensitivity) | the sheet's comment says so |
| The limits conflict with the sheets (a sphere query, a beam to `end_point`, `emit hit(p)`, frag and slam) | no: the limit is a field filled by `first …, sphere R`, a sheet event's point, a field's entity in an `emit`, a `let` shaped by a region; the telekinesis's set, a C++ event's `end_point`, a `for each`'s `p` and a `for each … in Blast` are fine | the spec's "Not yet" said exactly |
| `looked` can be a `let` now | no: `unfreeze` and `SET -= X` take a field's, a set's or a `for each`'s, not a `let`'s | |
| `distance` clashes with a word | no: no word in version 2 (a query's is `b.distance`) | |
| `distance = 0` means not holding; `held_at` | **true** | M313.1: it starts at `grab_distance` and goes back to it |
| `grabbed_one`; `pin = use2` | true | M313.1: `holding`, `grabbed`; `pin = key MouseRight` |
| `declare.Slots( 9 )` reads as nine slots | it is nine (a count, at least); the slot is the scene's | a comment |

Decided by the owner (2026-12-04): my leaning on each, but R2. Built in M314 unless said.

| # | Decision | Decided |
|---|---|---|
| R1 | Abilities end at their player's death (`on end` at once) | **yes**: every ability that was on ends on the tick its player dies or goes down. Before, a dead player's abilities stood still and went on at the respawn: a sword swing waiting for its strike landed at the spawn point, and the physics gun let go only then |
| R2 | One holder per body (the physics gun) | **no**: two holders tug the body between their crosshairs (each pull capped), their turns fight, either one's freeze wins; nothing breaks |
| R3 | `after T` in reactions, or `wait T` as abilities have | **`wait T`**, on a line of its own: the lines after it happen later (`after` a mistake that says so) |
| R4 | `seen by holder only` or `if holder is local` | **`seen by`**; `X is local` a mistake |
| R5 | `x if c else y` in every expression, a built-in `clamp` | **yes**; `clamp` a word (no `min`, `max`: `max` is a cap) |
| R6 | Pin everywhere (`Pin`, `pinned`), `freeze` the verb only | **no** |
| R7 | Rename `held` (`tk.held` → `tk.kept`, `hold` → `grab`), `sword.blocked` | **no** |
| R8 | `fire_interval`, `reload_time` | **yes** |
| R9 | `release SET` or `SET = none`; `event` inside `events`; `and` in assets; quoted paths | **`event` dropped** inside `events` (a mistake that says so); the rest kept |
| R10 | A mod with no C++ (a manifest, or `slot 9` in the sheet) | **later**, with the workshop |
| R11 | Garry's Mod's: kept at its grab distance, held by the grip point, a beam, an owner check | **yes, later**: the distance (a pick that keeps how far it found), then the beam (an `emit` naming a field's entity) |

## 7. A body's authority (proposed and decided 2026-12-04, built in M315)

The owner: the physics gun is an admin tool, and a modder should be able to make a body static or
dynamic, and move, turn and resize it, fully.

**What is there**: `freeze` makes a body a real Box3D static body (its velocity zeroed, then
`b3_staticBody`), `unfreeze` dynamic again and awake; any sheet may, on any loose body (not a player,
not a ragdoll). Nothing moves, turns (but by the mouse) or resizes one.

**Why version 2 has no `set velocity`** (2026-12-02): the chat proposed `add velocity` / `set velocity`;
`by` adds and `to` sets said the same, shorter (`push p along facing by 4 m/s`, `push owner … to
18 m/s, horizontal`). And `set` is the reactions' word for the viewer's scene (`set Model/Tip:visible to
true`): in an ability it would change the simulation, a second meaning. An ability changes its own
fields with operators and the world with verbs; an expression holds numbers only, so a position or a
rotation has no value to be.

**Proposed**: a body's numbers and yes-or-no read and written as fields, through the body (as Luau's
`part.Anchored = true`); where it is and which way it faces with verbs, `to` setting and `by` adding.

| Line | Does |
|---|---|
| `b.static = true` / `false` | Box3D static, or dynamic again (today's `freeze b`, `unfreeze b`: they go) |
| `b.scale = 3 * b.scale` | its size, every shape and its drawing (1: as made); its mass with it |
| `move b to anchor`, `move b by up 1 m` | put there at once, its speed kept |
| `turn b to aim`, `turn b by 90° around up` | turned at once (`turn b by mouse` is the same verb) |
| `push b … by V` / `to V` | its speed, as today |

The other ways: every one a verb (`make b static`, `scale b to 3`: `scale b by 3` would add 3, by
the rule), or `set` in abilities too (`set b.scale to 3`), which gives `set` two meanings. A mod's
field (`target.health`) stays its C++'s. What it takes: a body's scale in its state, the wire, the view
file and its drawing; a move and a turn as physics events, like a freeze.

**Decided** (the owner, 2026-12-04): the proposed lines. Built in M315, with what building showed:

- `move b up by 1 m`, not `move b by up 1 m`: push's order (`push b up by 4 m/s`), so the directions
  are push's (`along aim`, `up`, `down`, `away`, `toward PLACE`).
- `b.static` and `b.scale` read back in an ability (`if aimed_at.static`), as the tick found them; a set's
  are not read (`for each b in frozen: b.scale`). Written with `=` only (`b.scale += 1` says how).
- Scale 0.1 to 10 times as made, about the body's origin. An item picked up and dropped is as made again.
- A turn by an angle is by the right hand's rule (Godot's `rotate`); `around across` is the owner's
  right, the one word version 2 had for it (`at ... across C`).
- A frozen body is a body to a `for each` now (before, one was never found, and `unfreeze` in a
  `for each` was refused by the motions compiler: nothing had used it).

## 8. The tool gun (the owner's, 2026-12-05)

The owner: the tool gun covers so much of a physics sandbox that it matters most. Built so far:
joints (M316), the `toolgun` mod (M317: weld, rope, elastic, axis, ball socket, no-collide, inflator).
What a sandbox's tool gun has that a sheet cannot say yet is listed in its sheet's comments
(`server_mods/toolgun/client/prefabs/toolgun.cbsheet`), in three kinds:

| Kind | What | Status |
|---|---|---|
| A body's look | colour, material (`BODY.colour`, `BODY.material`) | the owner: "definitely", but not for now (2026-12-05) |
| Removing, spawning | `despawn BODY` (M318, the tool gun's remover); `spawn`: [§9](#9-spawn-proposed-2026-12-05-the-owner-decides) | ability lines: they change the world, a reaction only shows |
| Behaviour on a body in the world | thruster, balloon, hoverball, wheel's motor, winch, button, dynamite, lamp, emitter, keep upright: what acts after the click, its owner away, until the body goes | later: Hytale's "sheets on things in the world" (ROADMAP, postponed) |

## 9. Spawn (proposed 2026-12-05, the owner decides)

**Moved to [the sandbox step](../ROADMAP.md#6d-the-sandbox)** (the owner, 2026-12-06): what is spawned
waits for the world's words (entity, body, kind). The table below is kept as it was proposed.

The owner: `spawn` and `despawn`, wanted. `despawn BODY` is built (M318). `spawn` is an ability's line
too (it changes the world on every machine, as a physics event), but it has questions to settle first.

| Question | Proposed |
|---|---|
| What is spawned | first a copy of a body (`spawn a copy of b at PLACE`): the engine already copies a body exactly (its shapes, mass, look), so the tool gun's duplicator and stacker need nothing new; then a thing of a kind (`spawn crate at anchor`), once kinds of props have a home: a shape and a look, cooked as an item's are (items are such kinds, but players pick them up) |
| Its owner, its budget | the spawning player's; counted against the engine's caps (props a player, props a server) and its lifetime (`lives T`), so a sheet cannot flood a server; past the cap, the oldest goes, as today |
| Who may remove what | `despawn` takes any loose body; prop protection (only one's own) is a server's rule, its C++; reading `b.owner` would let a tool keep to its own |
| When it appears | for its caster too, a round trip later (bodies are the server's); an effect at the place at once hides it, as a freeze's sound does |
| One way | `launch new KIND` already spawns an item thrown: with `spawn`, `launch` becomes `spawn …` moving at a speed, or stays as the one way to throw |
| A menu | choosing a prop from a list (a sandbox's spawn menu) is a screen: not without the owner's OK |

