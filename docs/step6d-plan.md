# Step 6d: the sandbox

Added 2026-12-06 (the owner): a physics sandbox as the default hybrid game, before steps 7 and 8 and
before 4c and 4b. The physics gun and the tool gun (6c) are its start. GMod's and s&box's sandboxes are
the checklist of what players expect, not the design: they send objects' state, Cinderbox sends events
and every machine runs the same physics. Its look and names are Cinderbox's own.

## 1. The words (decided 2026-12-06)

| Word | Means | Examples |
|---|---|---|
| **entity** | what is made, owned and removed together | a character, a crate, a corpse, an item lying there, a chest |
| **body** | one rigid body of an entity | a crate's one; a corpse's forearm (one of eleven) |
| **kind** | what an entity is made from: a scene with a `CbEntity` root, cooked in a package | crate, critter, `toolgun.gun` |
| **package** | a published file, `.cbpackage` (was a "cooked item", `.cbitem`) | a mod's looks and sheets, a character; later an avatar, a map |

- Spawn takes a kind, despawn an entity; the physics gun, joints, `.static` and `.scale` take a body.
- "Prop" goes. The `Prop` component (its owner, when it goes) becomes any spawned entity's.
- A contraption built from separate spawns is many entities joined (the remover takes one piece). A
  breakable is one entity until it breaks; its pieces are then entities of their own, as today.

## 2. Authoring (decided 2026-12-06)

| Node | Is |
|---|---|
| `CbEntity` | the root of a kind's scene; in a map, an entity defined in place, or a kind placed by name |
| `CbBody` | one rigid body: mass, friction, bounce, `static`; its `CollisionShape3D` children are its shapes, its meshes its look |
| `CbJoint` | weld, rope, spring, hinge, pivot or no-collide between two of a map's bodies: the sheet's words (M321.1) |
| `CbItem` | a kind of `CbEntity` (M322): its body its `CbBody` child |
| `CbCharacter` | a kind a `CbEntity` places by name (M322); not a C++ `CbEntity` (animation packs share its class) |

`CbProp`, `CbTemplate`, `CbComponent` and `CbCharacterBody` are folded in (a map places the critter
with a `CbEntity`, M322); `CbBreakable` becomes a setting of an entity, `CbStatic` a static `CbBody`. The maps
are converted by a script. A character's ragdoll is its bodies and joints, so any skeleton can have one.

## 3. Driving an entity (decided 2026-12-06)

Who drives and what is driven are already apart (M220): a player is a slot (its keys, its name, its
camera), and the body keeps its fields, items and character when the player leaves; a mod drives one
the same way (`Drive`: an NPC). **The driver gives input only; what the input does is the entity's,
from what it is made of.** No setting says it.

| The entity has | Driven, it | Its animations | Its camera |
|---|---|---|---|
| a character (a `CbCharacter` kind: capsule, skeleton, state machine, movement, eyes) | walks: the mover moves its capsule | its state machine's: locomotion from how it moves, its items' packs | first person if it has eyes |
| one body and no character (a crate) | is walked as a body: kinematic, by a capsule fitted to it (M221) | none: drawn as itself | from behind, as far back as it is big |
| a sheet that reads its driver (later in 6d: a car, a turret) | does what its sheet does with the driver's keys; nothing walks it | its sheet's reactions | from behind |

- Locomotion is a character's alone: an entity made to walk is one with a character. Nobody driving
  it, it stands in its rest pose, as a body nobody drives does today.
- Several bodies and no character or sheet (a corpse, a contraption): not driven (which body would walk?).
- An item lying about: not driven (it is picked up).
- **Whether** a player may drive one is a mod's rule (`CanPossess`, the `possess` mod), as now; the
  engine says only how.
- A death leaves a corpse, an entity of its own (the character's bodies and joints); the slot gets a
  new character, as now.

## 4. Milestones (proposed order)

| | |
|---|---|
| M319 | **Packages**: `.cbpackage`, the word "package" for "cooked item" and "workshop item", the tools and classes renamed, every package republished |
| M320 | **A ragdoll's parts are bodies**: each its own id (the NetIds after the ragdoll's), found, held, frozen, welded, let go of; the ragdoll the entity, despawned whole |
| M320.1 | **The words in the sheets** (§5): `character`, `player`, `is body`, `characters first`; the shipped sheets on them |
| M321 | **Authoring**: `CbEntity` and `CbBody`; the old nodes converted, the maps baked again |
| M321.1 | **`CbJoint`**: weld, rope, spring, hinge, pivot, no-collide between a map's bodies (the format's joints; split from M321: nothing ships with one yet) |
| M322 | **Characters and items as kinds**: `CbItem` a kind of `CbEntity` (its body a `CbBody` child); a map places a character with a `CbEntity`; driving as §3 says |
| M323 | **Spawn**: `spawn KIND at aim`, `spawn copy of BODY at aim`; owner, caps, lifetime (the C++'s `Prop` is `Spawned`, the options `--spawn-*`); the tool gun's duplicator |
| M323.1 | **A mod's own kinds**: a `CbEntity` scene in a mod's prefabs (`props.crate`), its body baked to `kinds/<kind>.cfg`, added to the map's kinds by the server, drawn as its scene; `spawn MOD.KIND` makes one; the `props` mod's crate, beach ball and plank |
| M324 | **Undo and cleanup**: what each player made (its spawned bodies, the joints it made), newest first; the tool gun mod's Z undoes; `ctx.Cleanup` takes all of a player's |
| M325 to M325.3 | **Sheets on entities** ([proposal 4](../ROADMAP.md#postponed-kept-open), [§6](#6-sheets-on-entities-decided-2026-12-07)): a thruster and a balloon (M325), a button (M325.1), a wheel (M325.2), driving by a sheet (M325.3) |
| Later | the spawn menu and a properties menu (screens: the owner's OK first), saves and dupes, prop protection as a server rule, colour and material |

## 5. A sheet's words for what it finds (decided 2026-12-06)

| Word | Means | Was |
|---|---|---|
| `character` | any living character: a player's, an NPC's, one nobody drives | `player` |
| `player` | a character a person drives (GMod's `IsPlayer`): bots too, NPCs not | (none) |
| `body` | a loose body: a crate, an item lying about, a ragdoll's part | `prop` (in `is prop`) |
| `entity` | any of them: a ragdoll whole | the same |

The shipped sheets say `character` where they mean any (a gun hits an NPC too).

## 6. Sheets on entities (decided 2026-12-07)

A thruster, a balloon, a wheel, a button: things in the world that act after their maker walks away.
[Proposal 4](../ROADMAP.md#postponed-kept-open) kept the way open: a sheet run per entity, not per
player slot; more triggers; "use what you look at" for more than a chest.

| Question | Proposed |
|---|---|
| Where its sheet is | the kind's scene: a mod's kind (`props.thruster`, M323.1) with a `CbRules`, its sheet `entity props.thruster` (as an item's is `item KIND`) |
| Where it runs | on every machine, in the physics world, as the grenade's `as item` blast does: it reads only what the physics world has (its body, its own fields, events said at it). What only the server knows (a player's key, a use) reaches it as a physics event. Nothing it does is sent each tick ("never stream physics") |
| What it says | its fields (`state of entity`), tuning; `starts on EVENT`, `starts when C`, `runs while C` on its own fields; lines on itself: `force self along up\|forward by A` (every tick), `push`, `NAME = V`, `emit`, `despawn self`; later a joint's motor (a wheel) |
| Whose keys | its owner's (who spawned it): its sheet names the key (`inputs thrust = key Y`); every one of a player's thrusters fires on Y. A key each, set when it is placed (GMod's numpad): skipped, 2026-12-08 ([kept open](../ROADMAP.md#postponed-kept-open)) |
| How it is placed | as a kind: the tool gun spawns it where you look, welded to what you clicked (`spawn props.thruster at aim, within reach, welded`), so undo takes it |

The owner chose the proposals as they stand: four steps, the sheet names the key, spawned and welded.

| Milestone | |
|---|---|
| M325 (done) | entity sheets on every machine; `props.balloon` (always lifts), `props.thruster` (its owner's key); the tool gun's thruster and balloon (`spawn … welded`) |
| M325.1 (done) | use: E on a `CbPrompt` (near, or near and looked at); `starts on used`; `press KEY` for its owner; `props.button` and the tool gun's button. Decided 2026-12-08: E is use (the tool gun keeps it while in the hand), anyone may use, a button is its owner's key |
| M325.1.1 (done) | fix: the physics gun holds a body where it grabbed it |
| M325.1.2 (done) | what the tool gun makes is kept (until undone or removed); F's props keep 20 s, the props mod's; caps raised to 100 a player, 512 a server |
| M325.1.3 (done) | fix: a body the physics gun holds no longer trembles |
| M325.2 (done) | a wheel: a kind on an axle (`spawn …, on axle`), put with the tool gun; an entity's `motor`; it turns free until a seat drives it (M325.3) |
| M325.3 (done) | a seat: E sits you down (your character rides along); W A S D drive what is joined to the seat (its wheels: W and S, A and D a tank's turn); jump stands you up. The sitting pose comes later |
| M326, M326.1 (done) | vehicles as nodes ([§7](#7-vehicles-as-nodes-decided-2026-12-10)) |

Decided by the owner (2026-12-08): what the tool gun makes stays; a car is driven from a **seat**,
not by possession (the character keeps its body and sits; the seat routes its keys to the
contraption: "the driver gives input only", §3). Possession stays for creatures and NPCs.
**Skipped** (the owner may take it up again): a wheel's own keys when nobody sits (GMod's numpad
keys, set as it is placed): see ROADMAP, Postponed, kept open.

## 7. Vehicles as nodes (decided 2026-12-10)

The owner: a modder should make a car in the editor, without a sheet, as Godot's VehicleBody3D and
VehicleWheel3D let one (Jolt's, which our simulation never sees: ours are nodes baked into it, as
`CbBody` and `CbJoint` are). Sheets stay for what is not a standard part (a button, a balloon).

| Milestone | |
|---|---|
| M326 (done) | kinds of several bodies: a kind's scene has other kinds' scenes under it (its parts) and `CbJoint` nodes between its bodies; spawned whole, undone and removed as one. The props mod's buggy (chassis, four wheels, a seat) and the tool gun's car tool |
| M326.1 (done) | `CbWheel` (Box3D's wheel joint: radius, suspension, grip; drives, steers, brakes) and `CbSeat` (driver or passenger, where the sitter sits), with driving built in (W and S throttle, A and D steering, a brake when let go), tuned on the nodes; a sheet may still take over |
| then | maps place mods' kinds, and a map's own entity has a sheet: skipped, 2026-12-13 ([kept open](../ROADMAP.md#postponed-kept-open)) |

**A vehicle body node** (Godot's VehicleBody3D): not needed now. Godot's exists because its wheels
are rays the body integrates; ours are bodies on Box3D's wheel joints, so the chassis is a `CbBody`.
What a vehicle body would hold goes elsewhere: how a wheel is (`CbWheel`), how it is driven (the
driver's `CbSeat`: top speed, acceleration, steering rate), where its weight is (a `CbBody` setting,
its centre of mass, if cars tip). It comes back if wheels on joints drive badly at speed (bumps on a
hull's sides, judder): then wheels cast as rays from a body that integrates them, as Godot's and
most games' cars are, and that body would be a node.
