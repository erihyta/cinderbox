# Items

Held items, sockets, the inventory, grips, and items lying in the world. Part of the [manual](../README.md#the-manual).

## Held items and sockets

A weapon, a torch, a shield: a **held item** is a simulation entity of its own (NetId, board,
events), held by a player in a **socket**. One small command changes its state; everything it
looks like is authored in Godot.

| Piece | Where | What |
|---|---|---|
| socket | the character scene: a `CbSocket` under a `BoneAttachment3D` | where items go, in the item's frame (grip at the origin, pointing along -Z); `RightHand` and `LeftHand` exist on every character (made at the hands if the scene has none) |
| item kind | the mod: `declare.ItemKind( "melee.bat" )` | spawned with `ctx.SpawnItem( SlotTarget( slot ), kind, socket )`, addressed with `ItemTarget( slot, socket )` for `Set`, `Emit`, `Destroy` |
| the item | a scene whose root is a `CbItem` (`scenes/prefabs/bat.tscn`): the kind, the name, the body, the grips, the look ([Making an item](#making-an-item)) | drawn as the socket's child `Item` |
| item state and events | the item's sheet's reactions (`CbRules`; a `CbReaction` placed by hand is the editor's, M303.3) | flames on its holder's `melee.swing`, glow while `melee.hot`, sparks on its holder's `melee.hit` (see [Reactions](looks.md#reactions)) |

One attack, resolved by what is held, with no client code:

```
server:    Emit( attack, SlotTarget( slot ), value )          one small command
character: Idle -> Heavy      [attack == 2]                    priority 0
           Idle -> BatSwing   [attack and melee.bat]           priority 1
           Idle -> SwordSlash [attack and melee.sword]         priority 1
           Idle -> Punch      [attack]                         priority 2
item:      its own CbReaction on "attack" (subject: its holder), if it has one
```

The body's choice runs in the simulation, so the server's hit tests follow it; each item decides
what an attack looks like on it.

The bat: the melee mod spawns a `melee.bat` when the bat is taken out. Its look is its own, three
reactions in `scenes/prefabs/bat.tscn`:

| Reaction | On | Does |
|---|---|---|
| `FlamesOnSwing` | its holder's `melee.swing` (predicted for your own swing) | plays the bat's `slash` animation (flames along the barrel, on and off) |
| `GlowWhileHot` | while `melee.hot` (set by a hit) | the barrel glows |
| `SparksOnHit` | its holder's `melee.hit` | a burst of sparks |

Nothing in the character knows about the bat: any character swings any item, and an item with no
reaction on the swing is simply quiet. The pistol works the same way.

**What the others see of it** (M260): what a player carries is said by its character, by kind
(its puppet: the kinds, and which are in use), so `carried.<kind>`, `<kind>` and its state machine
work for every player. Its items themselves:

Every item is drawn from its package's scene with no node of its own for its parts
([what a look is made of](looks.md#what-a-look-is-made-of)). An item **only looks** when nothing in it
reacts, emits, lights, plays or says what E does.

| An item | Sent to you | Drawn, if it only looks | Drawn, if it does more |
|---|---|---|---|
| another player's, put away out of sight (in no socket) | no | no | no |
| another player's, in a socket | yes | its look, no node (`^^/RightHand/Item` finds nothing) | its scene, without the predictions (yours alone) |
| lying in the world | yes | its look, one node (`CbDrawnItem`: what a reaction or a pickup's prompt finds) | its scene |
| yours, in a hand or a holster | yes | its look, one node (in first person on the view's layer, its shadow from your body's hand) | its scene |

A mod taking its item away destroys the NetId `ctx.HeldItem( slot, socket )` gives, not
`ItemTarget`: another mod may put its item in that socket in the same tick (a weapon swap), and
`ItemTarget` would find that one. What is in the hand decides: the melee mod swings any `melee.bat`
in the right hand and the pistol fires any `gun.pistol`, wherever it came from. Looks follow the
same rule: the pistol's HUD and its predicted shot ask `gun.pistol` (true while the player has one
in use), never which slot is out, so a picked-up pistol shows its ammo and a holstered one does not.

## The inventory

What a player carries is in numbered **slots**. The slots are the engine's: they are simulation
state, and what a player does with them is in its own input, so every simulation carries it out
and the player's own screen does not wait for the server. What a life is given and loses is a mod's.

| | The engine (mechanism) | A mod (rules) |
|---|---|---|
| How many slots | up to 36 a player | `declare.Slots( 4 )` (the most any mod asks for) |
| Select, move, drop | from the player's input, predicted | |
| In the hand | the selected slot's item; the others are stowed in their holsters | |
| Where a kind goes | its `slot` if that is free, else the first free one | the item's `slot` and `holster` properties |
| What a life starts with, what a death drops | | the `inventory` mod |

| The player | What happens, on that tick |
|---|---|
| A number key (1 to 9, 0 for the tenth) | that slot is selected, whatever it holds: its item comes into the right hand, the one that was there goes to its holster. Nothing is made, destroyed or dropped |
| The selected slot's key again | empty hands |
| Moves one slot onto another (the inventory screen: a drag) | the two trade what they hold (either may be empty); onto a stack of the same kind, as many as fit go onto it. The selected slot stays selected, so the hand follows |
| Splits a slot onto another (a Shift-drag) | half of its stack (rounded up) goes there: an empty slot gets a stack of its own, with the stack's fields; a stack of the same kind takes what fits |
| Drops a slot | its item is thrown out in front; the slot is empty |

| The server | What happens |
|---|---|
| Gives an item (`ctx.GiveItem`) | onto a stack of its kind with room; else into its `slot` if free, else the first free one; with none free it lies on the floor |
| A player picks one up (`ctx.PickUpItem`) | the same, and it is selected: it comes out. With no room for it, it stays where it lies |

**A slot is a place, not a kind's** (as in Minecraft). Two of a kind are two items: each in a slot
of its own, each taken out by that slot's key, each used from the hand, each with its own state
(rounds, heat). Nothing ever pushes what a slot holds out of it.

- **Using an item** is the engine's too: see [Using an item](#using-an-item).
- **It is state**: an item knows its slot (`HeldItem::slot`), a player which slot is selected (`Slots`). Hashed, rolled back, in snapshots and recordings.
- **An intent is carried out once.** The input carries the intent and a count; a repeated or guessed input has the same count and does nothing again.
- **A dead player's** intents are ignored.
- **Without a mod that asks for slots** there are none, and a mod holds items in sockets itself (`ctx.HoldItem`, `ctx.StowItem`).

### Using an item

**Any item is used from the hand**: its slot's key takes it out (again: empty hands), the use
button (left mouse) uses it. An item may also have **its own key** (`use_key` on its `CbItem`):
it uses the first copy carried where it is, nothing changes hands.

| Way | What | Which copy |
|---|---|---|
| From the hand | select its slot, press the use button | the one in the hand |
| Its slot's key (`slot_key_uses`: the brawl kit's skills) | uses it where it is; the slot is never selected | the one in that slot |
| Its own key (`use_key`: the frag's H, the boots' V, the hook's Q) | uses it where it is | the selected one, else the lowest slot's |

`use` on its `CbItem` says how long a use lasts, either way:

| `use` | A use is | For |
|---|---|---|
| **While the button is down** | in use while the button is down (one press: one `Used`) | a tool, a weapon |
| **Once a press** | one use a press, however long it is held | an ability, a consumable: the grenade, the dash boots, the grappling hook |
| **A press, and while held** | the press, and in use for as long as it is down | a jetpack, a shield |

### Stacks

`stack` on its `CbItem`: how many of it one slot holds (the frag grenade: 3). A stack is one item
with a count, and one set of fields.

| When | What happens |
|---|---|
| one is given or picked up | it goes onto a stack of its kind with room (the lowest slot's first), as many as fit; the rest is an item of its own in another slot |
| one is thrown (a sheet's `launch carried`) | one is split off the stack, with the stack's fields; the rest stays in the slot |
| it is dropped, or its holder dies | the whole stack goes |

- **The HUD** reads it as `slot.count` (the inventory's hotbar and screen show `x3` above one);
  **server mods** as `CarriedItem::count`.
- **The count is the simulation's**: predicted, rolled back, in a joiner's snapshot.

### Containers: chests

An entity that is not a player can have **slots of its own**: a container. Its items are held by it
(`HeldItem::holder` is the chest), out of sight, in its slots. Moving them is the slots' intents
again, so it is predicted like the rest.

| | What |
|---|---|
| Making one | a template with the `Container` component (`slots`, 1 to 36): authored in a map like any template, or declared by a mod (`declare.ContainerTemplate( name, look, size, slots )`: the server adds it to the map's templates, and clients get it with the map) |
| Opening one | look at it within 3 m and open the inventory (I): the inventory's key `opens` (a `CbKey` setting) sends the Open intent; the screen's chest part shows its slots. Closing the screen closes it; so does walking more than 4 m from it, or dying, or it being gone |
| Moving | drag between its slots and the player's as within one (move, merge, Shift-drag half, drag out to drop): an intent's slot with `kContainerSlotBit` (0x80) is the open container's |
| Filling one | a server mod: `ctx.PutInContainer( chest, kind )` (onto a stack of its kind with room, else the first free slot); `ctx.Containers()`, `ctx.ContainerItem( chest, slot )` read them |
| Gone | what it held falls out of it |

**The chest mod** (`server_mods/chest`) is the example: it declares the template `chest` (a static
box 0.9 x 0.6 x 0.55 m, its look `client/scenes/prefabs/chest.tscn`), places `chest.count` of them on the
ground in a ring around the spawn point, and fills each with `chest.items` items a player may pick
up. Not yet: a corpse's bag (a ragdoll carrying the dead player's items, or a box where it fell:
undecided).

**A shop** is not a container: it is a mod's intent (`shop.buy`, the `shop` mod): a button sends
it, the mod takes the coins and gives the item ([server-mods.md](server-mods.md#intents-a-mod-declares)).

### An item's own HUD

`hud` on its `CbItem`: a HUD scene that comes with the item, so a new gun or skill brings its own
lines and no mod's HUD has to name it. `hud_shows`: **In the hand** (while the viewer's own player
has one out) or **While carried** (in any slot).

| | What |
|---|---|
| Shown | once, for the viewer's own player, however many copies there are; freed when the condition stops |
| Inside it | any HUD nodes, and a [sheet](looks.md#a-huds-sheet); `{hand.gun.rounds}` reads the copy in the hand |
| Its name | not `hud_*.tscn`: those are a mod's HUDs, shown all the time (`scenes/ui/pistol_hud.tscn`) |
| Where it sits | its own: each scene places itself (the brawl kit's four skills take a row each) |

- **The examples**: the pistol's `scenes/ui/pistol_hud.tscn` (in the hand: what its second use does, on
  its key), and each brawl skill's line (while carried: READY or the seconds left).
- **The game shows it** (`game.gd`, `_update_kind_huds`): the bake writes `hud` and `hudshows` lines
  with the item; the server skips them.

### The left hand

`hand` on its `CbItem`: **The left hand while carried** keeps it in the left hand for as long as the
player has it, beside what the slots' hand holds (a torch beside a gun). Its own key, if it has
one, uses it where it is.

| What is selected | The left hand |
|---|---|
| nothing, or an item with one hand (`other_hand` none) | the item |
| an item whose other hand is as the animation has it (`other_hand` 3: the pistol, the bat) | the item; the selected one is held with one hand meanwhile |
| an item whose other hand is at a marker (the rifle's barrel) | put away (its `holster`, or out of sight) until that is put away |
| one such item itself | that item; the others are put away |

- **Of two such items** the one in the lower slot is out.
- **Its pose** is its pack's: an overlay filtered to the left arm, weighted by the item's bare kind
  (1 while it is out in a hand). See [overlays](characters.md#animation-packs).
- **Not for gear**: the grappling hook is not held at all (out of sight), its line is tied at the
  waist, and the left arm only throws it: its pack's overlay, for the 0.45 s of its `Throwing`
  motion; a two-handed gun lets go meanwhile ([overlays](characters.md#animation-packs)).
- **`hand.<field>`** in a look reads the slots' hand, not the left.
- **In first person** an arm is drawn when any item held asks for it (`view_left_hand`,
  `view_right_hand`): the bat hides the left, a torch beside it shows it again.

**The keys**: slot 1's is 1, slot 2's is 2 ... (0 for the tenth); the bag past the tenth is
reached with the mouse. An item's own key is a mod action named `<kind>.use` (`frag.grenade.use`,
H), declared by its `use_key`; a HUD shows it as `{key:frag.grenade.use}`. The player's own choice
wins for both: the Keys page of the settings. Both are sent held, with the input, so a press is
the simulation's to see on every machine; the dash and the hook's throw are predicted from them.

Whichever way, the item's mod is told the same thing, on the tick it happens:

```cpp
if ( ctx.Used( slot, m_gun ) ) { ... }      // used this tick, from the hand or by its own key
bool trigger = ctx.Using( slot, m_gun );     // in use: the button down with one in the hand, or its key held
uint32_t which = ctx.UsedItem( slot, m_gun ); // the copy that was used (0: none)
```

- **`using.<kind>`** in a condition (a motion's, a state machine's, a look's) is the same as
  `ctx.Using`.
- **The simulation and the mods agree**: both read what was used from the same function
  (`Simulation::ItemUses`), on the slots as they were before the tick's keys and intents.
- **`<kind>.used`** is declared for an item of a mod that takes its items from its look and is used
  once a press or while held, so its motions can start on it (`when` On a cue) with no line of C++.

- **The use button is the engine's**, like jump and sprint: no mod declares a `fire` action any more.
- **`<kind>.used`**: where a mod declares that event (`declare.Event( "gun.pistol.used" )`), every simulation records it on the tick of the use, at the player, with the item as the other entity. The player's own simulation has it at once, so a `CbReaction` on it plays on the click with no `CbPrediction`.
- **What using it does** is its sheet's (step 5, M282: every item a sheet): the pistol's `Fire` motion takes a round off and says `item.use` in every simulation, so your own shot is seen and heard on the click; the server mod hears it and does what a sheet cannot (the shot's hit test, the gun's rounds). A `CbPrediction` is left only for what a server mod alone still says (the mark mod's scan).
- A dead or frozen player uses nothing; a held button is one use.

An item is **in use** (in a hand) or **stowed** (carried, in no hand). A stowed item is in no hand:
`HeldItem`, item layers, state machine conditions and item-kind conditions in looks do not see it.
It keeps its entity, its board and its look, and drops like any other.

Mods describe their items with properties and never touch the slots:

```cpp
m_bat = declare.ItemKind( "melee.bat" );
declare.ItemProperty( m_bat, "slot", 2.0f );                        // the engine's: its own slot (from 1); without it: the first free one.
                                                                    // Better said on the item: CbItem.slot (and CbItem.use)
declare.ItemProperty( m_bat, "holster", declare.Socket( "Back" ) ); // the engine's, optional: where it hangs while another slot is selected
```

| For a mod (`Context`) | |
|---|---|
| `SlotCount()` | how many slots players have (0: none) |
| `SelectedSlot( player )` | which one is selected (-1: empty hands) |
| `SlotItem( player, slot )` | the item in one (0: empty) |
| `CarriedItems( player )` | everything carried, each with its `slot` |
| `CarriedItemsView( player )` | same list in NetId order, shared for one tick. Use `const auto&` and keep a copy if needed after the Context ends |
| `ItemHolders()` | all (item, holder) pairs in item NetId order, with holder 0 for loose items |

The `inventory` mod's rules:

| Situation | What happens |
|---|---|
| A life starts | the server's **starter pack** is given (the same for everyone), then the player's own **starter gear** (what mods added for it): [What a life starts with](#what-a-life-starts-with) |
| Death | what the life started with is taken back; anything else carried drops where the player stood. The next life starts with the slot that was selected |
| A body taken over | a life is its body's: a player that takes another body (possession) finds it with what it carries and is given nothing; back in its own, that body's starting items are still its life's, and a death takes them back (M235) |
| Empty hands | freelook again (a weapon turns camera-facing on when it comes out) |

### What a life starts with

As Roblox has it (StarterPack, a player's StarterGear, the Backpack; M297.6: until then each item's
sheet said `param inventory.start 1`, which fit one game only). The server decides; no item does.

| | What | Where |
|---|---|---|
| **Starter pack** | the item kinds every player starts each life with | a text file of the server's: `starter_packs/NAME.cfg`, one kind a line, `#` a comment. `cb_server --starter-pack NAME`, or a preset's line (`presets/tdm.cfg`: `--starter-pack tdm`); none named: `default`. A kind no mod on the server declares is left out, so one pack serves any set of mods |
| **Starter gear** | a player's own, after the pack: a team's kit, an item bought to keep | the server's, per player, in memory: any server mod changes it (`ctx.SetStarterGear`, `AddStarterGear`, `RemoveStarterGear`, `StarterGear`, `StarterPack`); someone new in the slot starts with none. Changed during a life, the next life has it (to give one now as well: `GiveItem`) |
| **What is carried** | this life's items | the inventory mod gives the pack and the gear when a life starts, and a death takes them back (the rest drops) |

```
# starter_packs/tdm.cfg: team deathmatch's
brawl.fist
brawl.dash_strike
melee.bat
sword.blade
```

Items are numbered by the server when it starts (its schema), and every player is sent the numbers
when it joins: a pack names kinds, the server gives numbers.

The mod's look (`server_mods/inventory/client`, a package like the others) is all data, and
reads the engine's slots themselves, so it follows the hands on the tick of the key:

| Part | What |
|---|---|
| The grid | `inventory.columns` x `inventory.rows` slots (server options; 8 x 4 = 32 by default, 36 at most). The first row is the hotbar; slots 1 to 10 have keys (1 to 9, 0) unless an item suggests one, the bag's are reached with the mouse |
| The hotbar | a `CbList` of Slots across the bottom, as long as a row (`max_rows` bound to `inventory.columns`): each slot its item's icon, its number, its count, a frame while `slot.selected`, its name as a tooltip |
| The inventory screen (I) | every slot, a grid of `inventory.columns` (`CbList.columns`), with a free cursor: drag a slot onto another to move it, Shift-drag for half a stack, drag it out of the screen to drop it ([Screens](looks.md#screens)) |
| Icons | an item kind's `CbItem.icon`; without one, the game takes a picture of its scene once (its meshes, framed) |

The mod publishes one field for it: `inventory.columns`, how wide the grid is.

**Holsters are optional, twice over.** The mod chooses whether its item has one, and the character
chooses whether it has that socket: a `CbSocket` node named like it (`Back`, `Hip`) under a
`BoneAttachment3D`, moved in the editor like the hand sockets. Without either, a stowed item is
simply out of sight. The mannequin has both: the bat hangs across the back, the pistol on the right hip.

## Both hands on an item

Where the hands hold an item is said by the item: its `CbItem` names two markers of its scene
(ordinary `Marker3D` nodes).

| On the `CbItem` | Means | Without it |
|---|---|---|
| `carry_grip` | the item is carried at this marker: the point is in the hand's socket (whichever hand the item is in: a mod holds it in `RightHand` or `LeftHand`), the marker's -Z along the fingers, +Y up | the item is carried at its scene's origin |
| `other_hand` | what the other hand does while it is empty (below) | **Free**: the item is one-handed |
| `other_grip` | the marker the other hand is held at | |

| `other_hand` | The other hand |
|---|---|
| **Free** | does what the animation does |
| **At the marker** | its arm is bent so that the wrist is at `other_grip`, wherever the carrying hand and the animation take the item; it keeps the turn its animation gives it (the rifle) |
| **At the marker and turned with it** | and the palm is turned as the marker is, as a hand carrying an item placed there would be |
| **As the animations have it** | stays where the item's animations have it relative to the carrying hand, place and turn; no marker. For animations made with both hands on the item (the pistol's, the bat's): they are kept exactly as they are, and kept together when the carrying arm is aimed up or down, where a free hand lets the two drift a few centimetres apart |

Move a marker, not the model: a mesh imported with its origin anywhere is held where its carrying
marker is.

| Step | What |
|---|---|
| Bake | with the item's body: the body's centre and the other hand's `grip` are written in the carrying hand's frame, so the server and the pose never see the scene's own origin; the server puts the grip in the schema, so every client has it. The viewer draws the scene moved so that the carrying marker is in the socket (and, lying in the world, where the body is) |
| Pose | last of all: the item is where the carrying hand ended up (after the aim), and the other arm is bent at the elbow and turned at the shoulder so its wrist is on the grip. The elbow stays on the side the animation had it; out of reach, the arm goes as far as it can |
| When | while the other hand is empty. Two items, one in each hand, are each carried one-handed |

- It is part of the pose: other players see it, and the server's hit tests pose the same arms.
- Fingers are the animation's: the solve places the wrist and turns the hand, it does not close it.
- The markers are baked with the item (its `CbItem`); the body may be turned any way, but not scaled.
- `check_grips.gd` checks what scenes built in code bake to.
- **To turn an item in the hand, turn its carrying marker**, and nothing else: the body stays where
  the scene has it (the bake writes how it is turned in the carried frame, a `turn` line, and the
  simulation lays the body down that way). The scene root's own transform is not used by the game
  (the editor warns if it is not zero): the root is what the game places.
- **What an item shows is the item's**: a reaction inside its scene, under a node at the place
  (the rifle's `Muzzle`), with subject `^^` (whoever holds it). A scene it adds goes under that
  node (`place` Parent: the flash), a beam starts there (`place_node = ..`: the tracer). Move or
  turn the item, its marker or that node, and the effect goes with it; nothing reads the hand.
- **A holster is not a hand**: in any other socket (`Back`, `Hip`) the scene is drawn as it is,
  from its origin, so turning the carrying marker does not turn the item on the back. The bat is
  carried across the fingers (its marker is turned a quarter) and hangs along the back as before.
- **Where the palms are is the character's**: its `CbSocket` nodes named `RightHand` and `LeftHand`
  (under the hand bones' `BoneAttachment3D`). They are baked into the character's `anim.cfg`
  (`socket.RightHand = ...`), because the pose needs them: the item's frame is the carrying hand's
  socket, and an aligned grip puts the other hand's socket on it. A character without those nodes
  gets a built-in palm.

| You changed | To see it |
|---|---|
| a character's hand sockets (or anything else in its scene) | save the scene: it bakes on save. For a character in the game's own project that is all; restart the server and the game. A character that is a package: `tools\publish_mod.ps1 -Character <name>` |
| an item's scene (its grips, its body) | `tools\publish_mod.ps1 -Mod <mod>` (it bakes and installs the item), then restart the server |
| which character you are looking at | the server says, and it says it when it starts (`character: ual_mannequin, shipped with the game`) and the game's debug text does too (`animation: res://characters/...`). On a machine that has `ual_mannequin` built that is the default, not `mannequin`: edit that one's scene, or start `cb_server --character mannequin` |
| (in a checkout) | the server reads the game's own characters from `godot/characters/`, where saving bakes them; a build elsewhere reads the copies next to it (`bin/characters/`, made when it is built) |

## Items in the world

An item can also **lie in the world**: the same entity (NetId, board, look) with a physics body,
so it falls, tumbles, gets shot across the floor, and does so identically on every screen.

| Mod API | Does |
|---|---|
| the item's `CbBody` and its `CollisionShape3D` nodes | its body in the world, placed from the grip (the bat: a 0.82 m box whose centre is 0.31 m in front of it), with the item's `mass`. One box or ball, or several shapes of any kind a map's body can have (box, sphere, capsule, cylinder, convex polygon; turned and scaled any way) making one body: a hammer's head and handle. Authored with Godot's shape gizmo, baked to `items/<kind>.cfg` |
| `declare.ItemKind( "x", BoxItem( half, center, mass ) )` | the same from code, for a mod without a look (`SphereItem` too); a baked body replaces it |
| `ctx.SpawnWorldItem( kind, grip, rotation, velocity )` | one on the floor |
| `ctx.DropItem( item, grip, rotation, velocity )` | out of the hand; thrown if it has a velocity |
| `ctx.PickUpItem( SlotTarget( slot ), item, socket )` | into a free socket (drop what is there first, in the same tick) |
| `ctx.ItemsNear( point, radius )`, `ctx.Items()`, `ctx.ItemKindOf( id )`, `ctx.ItemHolder( id )` | what lies around, nearest first; every item; what and whose |
| `ctx.SpawnItem` into a taken socket | drops what was there (it may be one someone picked up) |

### Making an item

One scene is one item, and its root says so: a `CbItem`, a kind of entity (`CbEntity`, [maps](maps.md#entities-and-kinds)),
its body its `CbBody` child as any entity's is:

```
Bat          CbItem             kind "melee.bat"  display_name "Bat"               (scenes/prefabs/bat.tscn)
│                               its sheet (bat.cbsheet) says: param pickup.hold_seconds 0.5 s
├── Body     CbBody             mass 1.1: its body when it lies in the world
│   └── Shape  CollisionShape3D   a BoxShape3D: its shape
├── Carry    Marker3D           where the carrying hand holds it: the item's carry_grip
├── Other    Marker3D           for the other hand: the item's other_grip
├── Handle…  MeshInstance3D     how it looks
└── Tip      Node3D             a place on it, for what its sheet's reactions show there
```

| On the `CbItem` | Meaning |
|---|---|
| `kind` | the kind a server mod declares (`declare.ItemKind( "melee.bat" )`). One scene per kind; the baked file is named after it |
| `display_name` | what prompts and lists call it (`{look:field}`, an item's `{name}`) |
| its sheet's `param` lines | named numbers any server mod may read (`param pickup.hold_seconds 0.5 s`). They replace what the item's mod declared in code for the same name. (Before M286, the `CbItem`'s `properties`.) |
| `carry_grip`, `other_hand`, `other_grip` | [where the hands hold it](#both-hands-on-an-item) |
| `use`, `slot` | [how it is used](#using-an-item), and the slot it goes to (1 is the first; 0: the first free one) |
| `hand` | [the left hand](#the-left-hand) while it is carried, or the slots' hand while it is selected |
| `stack` | [how many one slot holds](#stacks): a stack, one item with a count |
| `bullet` | thrown fast and small (a dart, a rocket): in the world it is moved with continuous collision against what moves too, so it does not pass a thin crate or door between two steps ([Things that fly](motions.md#things-that-fly-the-grenades)) |
| **Breaks walls**: `break_speed`, `break_hole`, `break_through` | lying in the world, a copy that meets a [wall that breaks](maps.md#walls-that-break) at `break_speed` m/s or faster (0: never) knocks a hole in it, in the same step, so every player's own simulation shows it at once: `break_hole` metres (its radius) at 30 m/s, wider the faster; the pieces flung its way; it goes on with `break_through` of its velocity (0: it bounces off as it would). `<kind>.smash` is said there, where a mod declares it (the item first, the wall second). The cannon ball's |
| `view_offset`, `view_rotation`, `view_fov`, `view_left_hand`, `view_right_hand` | [first person](#first-person): where the hands and the item are in the holder's own view, the field of view they are drawn with, and which arms are drawn |
| `view_camera` | first person, the other way: the item [floats](#floating) in front of the camera instead of being where the animation has it |
| **Bake item** (button), saving the scene | writes what the server reads of it (`.cinderbox/items/<kind>.cfg`, hidden) |

| Under it | Meaning |
|---|---|
| a `CbBody` | its [body](maps.md#a-body) when it lies in the world, as any body says it: what it weighs (`mass`), how it grips, how it bounces, rolls and slows. Its `CollisionShape3D` children are its shapes |
| `CollisionShape3D` nodes (under the `CbBody`) | the body's shape: one or several shapes (box, sphere, capsule, cylinder, convex polygon), each where it is; up to 16, a hull up to 256 points. One unscaled box or ball bakes as items always have (`shape`, `half`, `center`, `turn`), so such an item's file and hash do not change; anything else bakes as `part` lines |
| two `Marker3D`s | [where the hands hold it](#both-hands-on-an-item): the item's `carry_grip` and `other_grip` name them |
| anything else | its look: meshes, lights, particles; its sheet (`CbRules`) for what it shows (`as holder`: whoever holds it); `CbPrediction` nodes for what its own use looks like on the click, which speak only for the copy in the viewer's hand ([Predictions](looks.md#predictions)) |

### An item with no code

A mod can take its items from its look: `declare.ItemsOfLook()` in its `Declare`, and every scene of
its client project whose root is a `CbItem` is an item kind of the mod. What the scene says is all
there is to say:

| On the `CbItem` | The server reads it as |
|---|---|
| `kind` | the item kind (`gun.pistol`): the scene is the declaration |
| the body, `mass`, the grips | as for any item |
| its sheet's `param` lines | numbers any mod may read: the rules that apply to it (`param gun.damage 25` makes it a gun; its `slot` is the `CbItem`'s) |
| its sheet's `field ... on item` lines | **its own state**, a field of every copy (`field gun.rounds int on item = 12`): a new copy starts with the value, and keeps its own from then on (simulation state: predicted, rolled back, in a joiner's snapshot). The value's type is the field's (a whole number an Int, a decimal a Float, true / false a Bool). Server mods read and write it (`ctx.Get` / `ctx.Set` on the item); looks read the one in a player's hand as `hand.<field>` |
| `animation_pack` | the pack it brings: its layers the character has while it is held (`gun.pistol_hold`), and its [overlay](characters.md#animation-packs) while it is carried at all (the boots' dash pose): a `CbAnimPack` scene of the same project |
| `holster` | the socket it hangs in while it is put away (`Hip`, `Back`) |
| its sheet's `use` rule and motion blocks (the server compiles them, M294) | [what using it does](motions.md#what-an-item-does): the boots' dash, the hook's line and rope |
| `use_key` | its own key (`H`): uses the first one carried, wherever it is (the action `<kind>.use`); the player's own wins |

What it looks and sounds like when it is used is in the scene too, on cues that do not name the
item (the `item` mod's):

| Cue | Means | Who says it |
|---|---|---|
| `item.use` | it did what it does: a shot, a swing | the item's sheet (the pistol's `Fire`); for an item nobody rules, the `item` mod on the press |
| `item.use_failed` | it was tried and could not: an empty magazine | the item's sheet (`Dry`) |
| `item.reach` | where the use reached: `b` what, the point where it came from, the vector where it ended (a tracer) | the mod that rules it (`gun`), after the sheet's `item.use` |
| `item.use2` | its second use (right mouse) | a mod that gives it one (`mark`), or the `item` mod |
| `item.hit` | the use landed: `event.value` is what it did, the point is where | the mod that rules it |
| `item.reload` | it is being made ready again | the item's sheet (`Reload`, or `Dry`) |

**One cue, three listeners.** They are separate things, and each is authored in its own place:

| Listener | Where | Does | Seen by |
|---|---|---|---|
| a reaction in the item's sheet (`as holder`) | `rules/<item>.cbsheet` | the item's own looks and sounds: a flash at its `Muzzle`, a tracer, a sound, sparks where it hit. Only the item in the hand answers; one put away is silent | everyone |
| a transition of the item's animation pack | `scenes/animations/<pack>.tscn`, the AnimationTree: a condition named like the cue | the **body's** animation: the recoil, the swing. It runs in the simulation, so hit tests see it | everyone, the server too |
| a `CbPrediction` in the item's scene | `scenes/prefabs/<item>.tscn` | says the cue at once for the player who presses, before the server answers | that player |

A reaction does not move the body, and a state machine plays no sound: a shot is both, on one cue.

So a second gun is a copy of `scenes/prefabs/pistol.tscn` with other numbers, another model and its own
reaction nodes: published, it is in the game.

### Seeing it in a hand, in the editor

Select the item's root and tick **Preview > Hold**. A stand-in figure (the SDK skeleton's bones,
as boxes) stands a metre beside the item, holding a copy of it.

| | |
|---|---|
| The pose | the state a baked animation pack of the project starts in, playing (`preview_pack`: a folder of `res://anim`; empty: the first). Save the pack's scene first: the preview reads what is baked |
| The hands | the carrying hand on `carry_grip`; the other where `other_hand` and `other_grip` put it. Move a marker and the copy follows within half a second |
| `preview_aim` | the carrying arm aimed level, as a gun's mod has it (it makes the holder face the camera) |
| The hand's socket | the one of the character this checkout's server plays (`godot/characters/<name>/anim.cfg`); without a checkout, the built-in one |
| How true it is | it is posed by the code that poses players in the game. It is one state of one pack on the placeholder's proportions: not a swing, not another character |

**First person, beside the 3D view.** While Hold is on, a panel to the right of the 3D view shows
what the holder sees: the arms and the item as the game draws them for the holder's own view, with
the item's `view_offset`, `view_rotation`, `view_fov` and hands. Change a number in the inspector
and the picture follows, so the settings are found by looking instead of by playing.

| It shows | It does not |
|---|---|
| the pack's state machine, running: the state it starts in, and what a fired cue moves it to | what only the server decides: how long a stance lasts is the look's guess (the prediction's) |
| the arms as bone boxes on the placeholder's proportions | your character's mesh |
| a look level and straight ahead | the floating mode's picture (`view_camera`: use that camera's own Preview) |

**A cue, in both.** Name an event in **Preview > Cue** (`melee.swing`, `item.use`) and press
**Fire the cue**. On the figure and in the First person panel alike:

| What plays | From |
|---|---|
| the animation | the pack's state machine, which runs for real: a state entered on the event (`Shoot` on `item.use`), or on a stance a `CbPrediction` of the item sets with that cue (`melee_swing`), held for the prediction's cooldown |
| the item's effects | the item in the hand is drawn as the game draws it (M303.4: the scene cooked in memory, one node and its sheet's reactions) under a director of its own: flames, sparks, a muzzle flash with its light, a tracer. A scene whose look does not cook whole is copied instead, with a warning that says why |
| the mod's world reactions | the project's `scenes/vfx/reactions*.tscn` are under the figure's director too: a swing's sound |

The item in the hand is made again twice a second so it follows the edits (a cook takes 2 to 3 ms), except for three seconds
after a cue (its effects are playing). Cues that need someone else (a hit: `$other`) have nobody to
name here: the Cue Preview panel has two stand-in players for those.

Nothing of either is saved with the scene. `check_item_preview.gd` draws both outside the editor,
with a cue if asked ([testing](testing.md)).

### First person

There is one animation. What a player's body does in third person is what its holder sees in
first person: the same clips at the same moment, drawn again for the eye.

| | What it is |
|---|---|
| The rule | the world is always the third-person one: the body, what it holds and carries, their shadows, the lights and effects are what everyone sees. First person changes nothing in it; it only does not draw the viewer's own body, and shows copies made for the eye |
| The body | keeps the pose everyone sees and casts that pose's shadow, with what is in its hand and on its back. In its holder's own view it is not drawn |
| The legs | a copy of the body's lower half in the body's pose, for the holder alone, casting nothing. It slides back, level, as the holder looks down, just far enough for the waist to stay under the bottom of the picture: legs and feet are seen, never above the waist |
| The view model | the arms and what they hold, drawn a second time for the holder alone: by a camera of its own over the world, so they never pass into a wall, with a field of view of their own |
| The pose of the view model | the same animations, steadied: the upper body as it is standing still, held under the camera and turned with it. A swing or a shot's recoil shows; the walk does not swing the arms across the screen |
| Where the view model is | stitched to the camera: its pose is made from the simulation's aim (a moment behind the camera), and just before the frame is drawn the arms, the hands and what they hold are moved as one piece to where the camera is now. Against the camera they stand still whatever the player does: turning, looking up and down, walking. A sway or a lag would be an effect added on purpose (there is none) |

**The item's settings** (the `CbItem`, group First person). They change only the holder's own picture.

| Setting | Does | Leave it |
|---|---|---|
| `view_offset` | moves the hands and the item: metres to the right, up, ahead. The arms reach from shoulders that stay | 0: where the animation has them |
| `view_rotation` | turns the item about the carrying hand, in degrees: x tips it up, y turns it left, z rolls it. The hands turn with it | 0 |
| `view_fov` | the field of view the arms and the item are drawn with. Less than 60 makes them flatter and smaller, as shooters do | 0: the game's own, 60 |
| `view_left_hand`, `view_right_hand` | whether each arm is drawn | on |

- **Why an offset is usually needed.** A third-person hold is made to be seen from outside: the
  bat's rests at the hip, 60 cm below the eye and behind it. The offset and the rotation bring it
  into the picture; the animation still plays through them.
- **To find the numbers**: tick Preview > Hold on the item and watch the First person panel
  ([above](#seeing-it-in-a-hand-in-the-editor)); in the game, `--view-probe=N` prints where the hand is
  from the camera ([testing](testing.md)).
- **A hand out of reach** stays at the arm's length, and the item stays in it.

| Item | Settings |
|---|---|
| bat | offset (-0.16, 0.31, 0.77), rotation (40, 30, 0), the left arm not drawn (the clips are one-handed) |
| pistol | offset (0, 0.05, 0.03) |

#### Floating

The other way, for an item that should not follow the body's animation in the view at all: name a
`CbViewCamera` in **View Camera**. The item is then held by the camera where that node stands
(select it and tick Preview in the 3D view to place it by looking), follows a turn a moment late,
moves with the steps, and the arms are bent onto its grips. Its animation in the view is its own:
an `AnimationPlayer` in the scene that moves the meshes and the grip markers under one `Node3D`,
played by a `CbReaction` with the condition `first_person`. `view_offset` and `view_rotation` are
not used; `view_fov` and the hands are. No shipped item uses it. The shadow is still the body's.

The baked file has two readers. The **server** takes the body, the grip and the properties from
it; the **game** takes the scene, the name and the first-person view. Nothing else says what an
item looks like: there is no entry for it in a reactions scene.


Publishing the mod bakes every item too (`tools\publish_mod.ps1`, or by hand below) and ships the
files in the item; the server reads them from there (`item melee.bat: body from mod melee's item
(box, 1.10 kg)`, `item melee.bat: pickup.hold_seconds = 0.5`). The baked files are committed with
the mod, so servers and tests built from source have them. A change reaches servers when the mod is
published again.

```sh
godot --headless --path server_mods/melee/client --script <repo>/godot/addons/cinderbox_maps/bake_mod.gd
```

Who may pick up what, and when, is a mod's. The **pickup** mod is the example:

- Near an item (1.5 m along the ground, not behind you), its NetId goes on your board as
  `pickup.target`. **E** takes it, **G** throws what you hold. With the `inventory` mod running, a
  taken item goes to its slot (see [The inventory](#the-inventory)); without it there is only the
  right hand: what was there drops, and dying drops it.
- **Hold to pick up**: an item may take a moment: `param pickup.hold_seconds 0.5 s` in its sheet
  (the bat; the pistol is a tap), or `declare.ItemProperty( kind,
  "pickup.hold_seconds", 0.5f )` in its mod. `pickup.hold` says how long the item in reach needs,
  and while E is held on it `pickup.since` is the tick the hold began (0: none). Letting go or
  losing the item starts over. The board changes when a hold starts and ends, not every tick.
- Its look is a proximity prompt, all data: a world reaction while `$local`'s `pickup.target` is set
  puts a `CbPromptLabel` on the item it names, `$local@pickup.target`, and moves it when that
  changes: `"[{key:pickup}]  Pick up {look:pickup.target}"` for a tap, `"Hold [...]"` with a bar
  that fills (`since_field = "pickup.since"`, `duration_field = "pickup.hold"`: the label counts from
  the game's clock) for an item that needs holding.

```
PickupReactions            (scenes/vfx/reactions_pickup.tscn)
├── Prompt      while  $local: pickup.target, pickup.hold == 0   prompt.tscn        "[E]  Pick up Pistol"
└── PromptHold  while  $local: pickup.target, pickup.hold > 0    prompt_hold.tscn   "Hold [E]  Pick up Bat" + bar
                both under $local@pickup.target
```

**Item properties** are how mods agree on what an item is like without knowing each other: a named
number on an item kind (`declare.ItemProperty( kind, name, value )`) that any mod reads with
`ctx.ItemProperty( kind, name, fallback )`. The melee mod says how long its bat takes; the pickup
mod is the one that cares.

The same pieces make any prompt: a mod puts an entity's NetId in a field, its look shows a
`CbPromptLabel` on `$local@thatfield`.

The **expire** mod keeps the floor clean: an item someone held and then left lying is removed after
`expire.seconds`; picking it up stops the clock. Items nobody ever held (a map's own, the seeded
ones) stay.
