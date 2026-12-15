# Maps and entities

Levels authored in the Godot editor and baked for the server. Part of the [manual](../README.md#the-manual).

## Maps

A map is a Godot scene with marker nodes in it, baked into a `.cbmap` file the server loads. The
markers carry what the simulation needs; everything else in the scene is the look. There are two
for what is solid: an **entity** (`CbEntity`: what is made, owned and removed together) and a
**body** (`CbBody`: one rigid body, its [shapes](#collision-shapes) its `CollisionShape3D` children).

| Node | What it becomes |
|---|---|
| `CbJoint` | Two bodies [joined](#joints) when the level is built. |
| `CbBody`, `static` on, alone | Solid level geometry: floor, wall, ramp, step, platform: each of its [shapes](#collision-shapes) a piece of the level. |
| `CbEntity` with a `CbBody` under it | An entity the level starts with, its body that body: a [body](#a-body) like any other (`mass`, `density`, `friction`, `bounce`), drawn by its own meshes. Solid to characters unless the body is `pushed_by_characters` ([who pushes what](#who-pushes-what)); a `static` body stands where it is (a pedestal). See [entities and kinds](#entities-and-kinds) |
| `CbEntity`, `breakable` on | A [wall that breaks](#walls-that-break): static and whole until a mod breaks it, then the `CbBody` pieces under it. |
| `CbSpawn` | Where players appear. One per map without a `tag`. With a `tag` (M277), a place a server mod names instead: the teams mod spawns team 1 within the radius of the one tagged `team1`, team 2 at `team2` (`Context::Place`; map version 13) |

### A map of your own

A map is a [mod](server-mods.md#a-mods-project) like any other: a project of its own, published and fetched
the same way.

1. **Make it**: `powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New mymap -Map`. It is a small map
   that plays at once: a floor, a ramp, crates, a ball, a wall that breaks, where players appear.
2. **Open `server_mods\mymap\client` in Godot**, and `scenes/mymap.tscn` in it. Its root is a **`CbMap`**:
   that is what makes a scene a map.
3. **Change it**: static `CbBody` nodes for what is solid ([shapes](#collision-shapes) under them), entities
   (`CbEntity` with a `CbBody`) for what moves, [walls that break](#walls-that-break), one `CbSpawn`, and
   [how it looks](#how-a-map-looks). What stands in many places is a scene of its own (a `CbEntity` with no
   `kind`), placed as any scene in Godot: change it once, and it changes everywhere.
4. **Save the scene**: that bakes it. What does not fit, or is left out, is said in the Output panel.
5. **Press Test mod** in the toolbar: the game starts on it.

| Then | |
|---|---|
| Publish it | `tools\publish_mod.ps1 -Mod mymap` |
| Run a server on it | `cb_server --map mymap` |
| Play it as two players | `tools\playtest.ps1 -Map mymap` |
| Several maps in one mod | a `CbMap` scene each: the one named as the mod is `--map mymap`, another `--map mymap.night` |

What else the mod has (items, kinds, sheets, a HUD) runs with its map. It needs no C++
([mods that are a package alone](server-mods.md#a-mod-without-code)), and nobody is asked for a map's package
unless the server plays that map.

### Ours

Maps like any other, to look at and copy from:

| Mod | |
|---|---|
| `arena` | a city block for 8 to 10 players, 140 m across, with [walls that break](#the-arenas-walls) |
| `test_ground` | for trying movement, slopes, the camera and physics, with a pit of balls south-east of the spawn. The playtests' map |
| `night` | a yard at night: a sky, fog, textures, lamps, a fire, one of the game's shaders |
| `island` | an island of [terrain](#terrain) 500 m across in a sea: a beach, a hill with standing stones, a path, a well dug into it, grass and bushes, palms |

### How a map looks

Anything you put in the scene. The package keeps every node and every property; the game builds the kinds
it approves (orange icons):

| | |
|---|---|
| Sky, fog, light | `WorldEnvironment` (its `Environment`, with a procedural, physical or panorama sky), `DirectionalLight3D`, `OmniLight3D`, `SpotLight3D`, `FogVolume`, `ReflectionProbe` |
| Shapes | `MeshInstance3D`, `MultiMeshInstance3D` (many of one mesh), `GridMap`, the CSG shapes, a [terrain](#terrain) |
| The rest | [what a look is made of](looks.md#what-a-look-is-made-of): materials with pictures, [the game's shaders](looks.md#shaders), `GPUParticles3D`, `Decal`, `Label3D`, `AnimationPlayer`, sheets; and `Sprite3D` |

- **Whose sky**: a map with a `WorldEnvironment` is lit by what is in it alone, as in your editor. One
  with only a `DirectionalLight3D` has it in place of the game's sun. Any other has the game's sky and sun.
- **The game draws with Godot's Mobile renderer**, your project with Forward+: what only Forward+ has
  (volumetric fog and `FogVolume`, SSAO, SSR, SDFGI) shows in your editor and not in the game.
- **Baked light** (`LightmapGI`) and sounds placed in the scene are not shown yet: publishing says so.
- **The look is not the collision**: a `GridMap` or a CSG shape needs a static `CbBody` with shapes under it.

### Terrain

A map's ground can be sculpted and painted with [Terrain3D](https://terrain3d.readthedocs.io), the plugin
Godot's terrain makers use (1.1.0, MIT). It comes with the game and the SDK; nobody installs it.

| | |
|---|---|
| Have it in a mod's project | `tools\sdk.ps1 -Terrain mymod` (a project made with `-New mymod -Map` has it): its tools are in the editor |
| Make one | add a `Terrain3D` node to the map, give it a data directory (`assets/terrain`), then its own tools: regions, sculpting, textures, holes, colour, plants, its sea (Ocean Mesh) |
| Walk on it | **save the scene**: that bakes the ground players stand on, from the same heights the game draws. Nothing else to add |

- **What is drawn is what is walked on**, to half a millimetre: the package keeps the heights on the
  simulation's grid. At the terrain's outer edge, where the plugin runs the ground down to its level
  (`world_background` and its `ground_level`), the ground does too.
- **Its plants** (grass, bushes: Terrain3D's instancer) are drawn, and **are not solid**. Something one bumps
  into is a scene of its own with a static `CbBody`, placed as any scene (`island`'s palms).
- **The sea** is drawn only: one walks on the sea floor. Its shader is Terrain3D's own; a shader of your own
  on the terrain (its material's `shader_override`) is not shown, and publishing says so.
- **What it costs**: about 2 MB of package a square kilometre (heights, what is painted, colour) besides its
  textures; 2 km x 2 km is the [largest ground](#how-big-a-level-may-be) one height field holds, and a larger
  terrain is several. Its ground is finer near the camera by itself: drawing it costs the same however big.
- **Spawning on a slope**: a player whose place by the `CbSpawn` is inside the hill (the places around it
  are at its height) stands on the ground above it.
- Not yet: its navigation painting (bots find their ways by the level's shapes), and streaming a terrain
  larger than about 4 x 4 km.

### How a map reaches a player

The server names the map's package and sends only what its other mods add to the map (their kinds), so a
large map joins as fast as a small one. A game without the package says so and leaves, or fetches it first.
Both sides build the level from the same bytes, checked by their hash, and can never disagree about it.
With no `--map` the server plays the built-in sandbox, sent whole and drawn as its collision shapes.

Baked values are rounded to fixed-point (1/1024 m,
1/4096 rad) so a map is identical on every platform, and the order of the nodes in the scene is
the order entities are created in, which is part of the map's identity. See `src/sim/map.h` for
the format and `src/sim/reflect.h` for the component registry.

## Walls that break

A breakable entity (a `CbEntity` with `breakable` on) is a wall (or anything static) and what it
breaks into, authored beforehand.

| Under it | Is |
|---|---|
| `CollisionShape3D` nodes | the wall's shapes while it is whole |
| meshes (and other look nodes) | how it looks whole; the pieces' meshes are not part of it |
| `CbBody` nodes | its pieces: each a body of its own (its shapes, its meshes, its [body](#a-body) settings), at most 256 |

- **Whole**, it is static: it costs nothing in rollback, and nothing that bumps into it breaks it.
- **Broken** (a mod calls `ctx.Break`; the frag grenade's blast does): a **hole**. The pieces near
  the blast fly away from it; the rest **stand** where they were, static (they cost nothing either),
  until another blast takes them or nothing holds them up any more. Everyone sees the same pieces.
- **What holds it up**: `held_at` on the entity (Bottom by default; Top, Sides: a wall
  between pillars, hung from a ceiling) says which pieces hold it: those along that edge of its
  shapes. A standing piece stays up while pieces that touch it, one to the next, join it to a held
  one; after every break, any that nothing joins falls. Blow out the foot of an arch and the arch
  comes down.
- **Which pieces touch** is found by the bake: two pieces whose faces are within 3 cm of each other
  (bricks laid with a gap, chunks the Fracture tool cut). An edge or a corner alone does not hold.
- **Glued** (`glue`, newtons; 0: the static wall above): the wall never stands whole. From the
  start its pieces are bodies of their own, welded where they touch, the held ones static. A weld
  pulled, pushed or twisted harder than its glue breaks; a piece left with no weld is rubble. So a
  glued wall or tower sags, cracks and falls apart by its own physics: blow out its foot and what is
  above comes down under its own weight; a heavy ball cracks the welds it hits. A blast still frees
  the pieces near it. Each piece is a body that sleeps when still, so a glued wall costs a little
  more than a static one: for towers, bridges, wooden things, not every wall of a map.
- **Pieces are rubble**: solid ([who pushes what](#who-pushes-what)): players stand on them and are
  stopped by them, but never shove them. Blasts, shots and other bodies move them.
- The bake makes the wall a static template placed where it stands, and each piece a template of its
  own; its pieces are not the map's props. `test_ground.tscn` has two, 12 m north of the spawn:
  `BrickWall` (twelve bricks placed by hand) and `ConcreteWall` (28 chunks cut by the tool below);
  `GreatWall` across the north end, 11 m ahead of the spawn (24 x 7 m, 150 chunks); and
  `GluedTower` at its west side (2.5 x 6 x 2.5 m, 40 chunks welded at 20000 N).

### Cutting a wall into chunks

Pieces can be placed by hand (bricks, planks), or cut: select a breakable `CbEntity` and press
**Fracture** in the 3D toolbar (it is there while one is selected).

| Setting | What |
|---|---|
| Pieces | how many chunks (2 to 256) |
| Seed | another number, other chunks; the same number, the same chunks |
| Crowd | 0 to 1: the share of chunks crowded around a child `Node3D` named `FractureFocus` (else the wall's centre): small chunks there, big ones farther out |

- It cuts the wall's `BoxShape3D` and `ConvexPolygonShape3D` shapes (others: it says why not) into
  irregular convex chunks (Voronoi cells). Each is a `CbBody` with a hull and a mesh of its own.
- A thin wall is cut through: every chunk goes from one face to the other. Thin is judged on all its
  shapes together, so a wall built of boxes around its windows is cut through too.
- Outside faces get the wall's own material (its first mesh's); the cut faces a darker copy of it.
  Textures run on across chunks (laid on from the side each face looks toward, a metre a repeat).
- Each chunk is cut against its 40 nearest, then any other whose side a corner of it turns out to
  be on: exact, and a wall of 150 chunks is cut in a tenth of a second.
- It replaces the pieces the wall had, taking their body settings (`density`, `friction`, ...);
  each chunk weighs by its size (with none before, it rolls to a stop: 0.05). Undo puts the old pieces back. The settings are kept on the node
  for next time.
- A script can cut too: `wall.fracture(pieces, seed, crowd)` gives the chunks.

### The arena's walls

`arena.tscn`'s walls that break are wall **designs**, each a scene of its own in the mod's
`scenes/prefabs/` (a breakable `CbEntity` cut into chunks), placed many times: the chunks are
shared, so the arena's scene stays small. Edit a design and every wall of it changes.

| Design | Size (m) | Chunks | Where |
|---|---|---|---|
| `tower_wall_a`, `_b`, `_c` | 15.6 x 3.1 x 0.5, four windows | 44 | the towers: a storey and a side each, between the corner columns, held by the floor, the slab above and the columns; three cuts, so neighbours differ |
| `tower_entrance` | the same, a door and two windows | 44 | each tower's ground floor, facing its street |
| `garage_parapet` | 10.6 x 1.2 x 0.35, brick | 14 | the garages' open long side, two a floor |
| `garage_rail` | 15.6 x 1.2 x 0.4 | 20 | the garages' short sides |
| `garage_side_a`, `_b` | 22 x 4.5 x 0.4 | 60 | the ramps' outer wall, a storey each |
| `cover_wall_a`, `_b` | 6 x 2.5 x 0.35, brick | 24 | cover in the plazas |

94 walls, 3424 chunks; the map is 0.7 MB baked, its package 1 MB. The towers are not solid: behind the
walls are seven floors and a core; through the windows, or a hole, a player gets in. To cut a design another
way: open its scene, select its root, **Fracture**, save; then publish the mod (or save `arena.tscn` too),
which bakes the arena with it.

## Joints

A `CbJoint` joins two of the map's bodies when the level is built, as a sheet's `weld`, `rope`,
`spring`, `hinge`, `pivot` and `nocollide` do (the same joints, on every machine, from the map alone).

| On the joint | Means |
|---|---|
| `kind` | Weld (as they are), Rope (no further apart than its length), Spring (pulled back to its length), Hinge (turning about the joint's Z axis, blue, only), Pivot (turning every way), No Collide (passing through each other) |
| `body_a`, `body_b` | each a `CbBody` (an entity's, or a static one alone: the level) or a `CbEntity` (its body). Not a breakable's piece, not one body twice |
| where it stands | where it holds both; a rope or a spring holds A there and B at `end` (in the joint's frame) |
| `length` | a rope's or a spring's (0: as far apart as they are) |
| `stiffness` | a spring's, cycles a second (2) |

A static body of several shapes is held by its first. A joint that names nothing the map made a body
of is skipped, with a warning. `test_ground` has two, west of the spawn: a crate roped under a beam,
and a door hinged to its post. At most 1024 a map (map version 14).

## Who pushes what

Characters read the physics world and never write it themselves (M246; the hybrid network model
needs it: [ROADMAP step 3](../ROADMAP.md#3-two-network-models)). A body is one of two kinds, the
same on every server:

| | Solid (the default) | `pushed_by_characters` (a ball, a can) |
|---|---|---|
| A character walking into it | is stopped, and can stand on it | walks through it; its **pusher** (a capsule where it stands, in the physics world) shoves it. From above, it is stood on as a solid one is if it weighs 1/16 of the character or more (an 8 kg crate; not a 1 kg ball) and is no steeper there than the character can stand on (a heavy ball rolling in is walked through, not stood on by its side) |
| What moves it | skills, shots, blasts, other bodies | the same, and pushers |
| A falling one | pushes the character out, by its share of the two weights (a pebble hardly, a crate of the player's weight by half) | passes through the character |

- Rubble (a broken wall's pieces) and props spawned by mods are solid; items lying about and
  ragdolls are pushed by characters.
- Walking does not slow a character against what it pushes: a pusher shoves at its own speed. Heavy
  things are better solid.
- Balls under half a metre across roll under a standing character's capsule (the default one
  hovers 0.58 m up), and so under its pusher: in a pit, only the balls on top of others are met.
- `test_ground`'s balls have the flag (the two by the spawn, the pit's); its crates do not.

## Collision shapes

Every `CbBody` takes Godot's own `CollisionShape3D` nodes as direct children; Godot's handles, and
**Mesh > Create Collision Shape** on a model, make them as usual.

| The body | Its shapes are |
|---|---|
| static, alone | each a piece of level geometry of its own, where it is |
| an entity's | one body of all of them, a [body](#a-body) as its settings say; it falls and tumbles as one |
| a breakable's piece | that piece's |

A body's weight (`mass`) is the whole body's, however many shapes it has. A ray, a shot or a hook
that meets any of its shapes meets the one entity.

**Its look**: an entity with meshes (or sprites, lights, particles) of its own (under it, or under
its body) is drawn by them: each entity made from it is a copy of that node, moved with the body, as
big as the node stands in the map; the node itself is not drawn where it was placed. An entity with a
`visual` keeps that prefab; one with neither draws its shape's default prefab. An entity that is only
a box or a ball (one `BoxShape3D` or `SphereShape3D` under its body, nothing turned, nothing else said
of it) is the map's simple prop list, as a crate is.

| Shape | Baked as |
|---|---|
| `BoxShape3D` | a box, turned any way (yaw, pitch and roll) |
| `SphereShape3D` | a sphere (scaled unevenly: its largest scale, with a warning) |
| `CapsuleShape3D` | a capsule along its Y (scaled unevenly across: its larger scale, with a warning) |
| `CylinderShape3D` | a hull: two rims of 16 points (any scale kept: an oval drum stays oval) |
| `ConvexPolygonShape3D` | a hull of its points (4 to 1024; Box3D keeps at most 128 corners) |
| `ConcavePolygonShape3D` | a triangle mesh (a cave, an arch, stairs). **Level geometry only** (a static body's, alone) |
| `HeightMapShape3D` | a height field (terrain), scaled; a point that is not a number is a hole in the cells around it. **Level geometry only** |
| anything else | skipped, with a warning |

- A disabled `CollisionShape3D` is skipped, and so is a hull whose points lie in a plane.
- Triangle meshes and height fields never move: Box3D collides a moving body with one only when
  it is static. Under an entity's body or an item they are skipped (or the item's bake stops)
  with a reason. A model's **Mesh > Create Collision Shape**, type **Trimesh**, makes one.
- The third-person camera stops at the level as it is: a hillside, a cave wall, a hull's own faces
  (the game's own copy of the level's static shapes, built once per map). Props never stop it.
- From a model: select its `MeshInstance3D` (under the static `CbBody`), **Mesh > Create Collision
  Shape**, placement **Sibling**, type **Single Convex** (one hull) or **Simplified Convex**. A
  concave model (an arch) is several hulls: **Multiple Convex** makes them.
- A hull's points are stored on the map's 1/1024 m grid, scaled; hulls alike are stored once.
  Every machine builds the same hull from them (the fourth reference run checks it on every build).
- A map drawn without its scene shows a hull as its bounding box. Watching a view file (which has
  no level of its own) the camera stops at boxes, balls, capsules and hulls' bounds only.
- Godot's warning on a `CollisionShape3D` ("must be a child of a physics body") does not apply here
  and can be ignored: Cinderbox's physics reads it, Godot's never runs.
- The bake says what it made of the map, and of each node it could not use, in the Output panel.
- Items keep their own shape settings (`item.cfg`) for now.

Turns are stored as yaw, pitch and roll (Godot's YXZ order) on the 1/4096 rad grid. Maps baked
before this (version 3: boxes without roll; version 4: no hulls; version 5: one shape per body;
version 6: no triangle meshes or height fields; version 7: no rolling or drag; version 8: no
breakables; version 9: no holes, so any break brings a whole wall down; version 10: no glue) still
load. A placed entity turns with roll too.

### How big a level may be

| | At most |
|---|---|
| A triangle mesh | 524,288 triangles and 262,144 vertices: a bigger one is cut into several |
| A height map | 2049 points a side: 2 x 2 km at a point a metre, 4 x 4 km at one every 2 m. Several may stand side by side (a [terrain](#terrain) is cut so by itself) |
| Bodies (pieces of the level, props, entities, each piece of a breakable) | 16,384 |
| The whole baked map | 64 MB: about 3.5 million triangles, or 3 of the largest height maps |

- **What is too big stops the bake**, and it says which shape and what to do. The map baked before stays.
- **Many small pieces cost more than one mesh**: 10,000 boxes take 2.3 ms of every tick and 9 MB of what is
  sent to who joins; half a million triangles in one mesh, nothing measurable. Pieces that stand together
  (a fence, a staircase) are better one mesh.
- **Collide with something simpler than what is drawn**: a body touches at most 256 triangles at once, so
  on a mesh with triangles of a few centimetres it may sink in.
- **Joining**: the largest level is 4 MB to send, about 15 s at 150 ms and 1% loss; the player comes into
  the world when it is there.
- **Bots** find ways on levels up to 640 x 640 m for now (the server's log says when it is bigger).

## A body

What a body is is said one way wherever a scene describes one (`CbBody`; `CbItem` is one too):

| What | Meaning |
|---|---|
| `mass` | kilograms. 0: its volume times `density` (an item starts at 1) |
| `density` | kilograms per cubic metre, used when no mass is given: at 40, a crate 1 m across is 40 kg |
| `friction` | how it grips what it touches: 0 is ice, 0.6 the usual |
| `bounce` | how much of a hit it gives back: 0 none, 1 all of it |
| `rolling` | rolling resistance (balls, capsules): a ball on the ground slows by about this times gravity. 0 rolls on until something stops it (the shipped maps' crates and chunks say 0.05) |
| `drag` | how fast its speed and spin fade, per second, in the air too: a beach ball 1, a stone 0 |
| `spin_drag` | how much faster its spin alone fades (a heavy crate that stops turning). A map's body only |
| `gravity_scale` | how much gravity pulls it (0.75: a ball that floats a little). A map's body only |
| `static` | it never moves: alone, a piece of the level; an entity's, one that stands where it is. A map's body only |
| `pushed_by_characters` | characters walk through it and shove it ([who pushes what](#who-pushes-what)). A map's body only |

- Every simulation builds the same body from them: weight decides what a player's push, a hook's
  pull and a rope share with it; friction and bounce are the physics engine's.
- A map's are baked into the `.cbmap` (in thousandths: the simulation's `Material` and `Body`
  components), an item's into its baked file (`mass`, and `friction` / `bounce` / `rolling` /
  `drag` when they are not the usual).

## Entities and kinds

An entity (`CbEntity`) is what is made, owned and removed together; its body is its `CbBody` child
(one for now; a breakable's are its pieces). Where it stands, it is placed.

| On the entity | Means |
|---|---|
| `kind` | with a body: the kind's name, so other entities place the same by naming it; without a body of its own: the kind it places, defined elsewhere in the map, or else a **character**'s (a character package's name, `critter`): its body standing where the entity is, facing where it faces, nobody driving it (a player may take it over, a mod may drive it); the server loads it from its package and players download it, spawned when the game starts. The editor draws a stand-in capsule there |
| `placed` | off: the kind is defined, not placed (what the spawn button makes, below) |
| `spawnable` | the one kind the spawn button (F) creates. What a player spawns counts against the server's caps (`--spawns-per-player`, 100; `--spawns-global`, 512: the oldest go first); the spawn button's last `--spawn-lifetime` (20 s, the props mod's rule), a sheet's as long as it says (else for ever); a sheet's `spawn` names any kind by its name |
| `lifetime` | seconds until it goes once made (0: for ever) |
| `visual` | the prefab clients draw for it: `res://prefabs/<visual>.tscn`; without it, its own meshes, else its shape's default prefab |
| `breakable`, `held_at`, `glue` | a [wall that breaks](#walls-that-break) |

- An entity with a body and no `kind` defines a kind just for itself; identical ones are shared.
- An item's scene (`CbItem`) is a kind of entity too ([items](items.md#making-an-item)); one placed in a
  map is not yet (a mod puts items in the world). A character's scene (`CbCharacter`) is a kind a map
  places by its name.
- A static body under an entity: it never falls and the kill plane ignores it (a pedestal).
- The bake writes kinds as the simulation's templates and components (`src/sim/reflect.h`): a body's
  `Material` and `Body`, a loose body's `Prop` (its owner, its lifetime), a breakable's pieces.

### A mod's kinds

A kind need not be a map's: a mod's client project makes its own, any map's to spawn (the `props`
mod's crate, beach ball and plank).

| | |
|---|---|
| The scene | one under `res://scenes`, its root a `CbEntity` whose `kind` is named after the mod (`props.crate`), one `CbBody` under it (its shapes, its meshes): what a map's kind has |
| Baked | saving it, or publishing the mod: its body (the map's words: its shapes, what it weighs, how it grips) |
| On a server | when the mod runs, its kinds join the map's (one the map has by that name stays the map's), so every player gets them with the map; each is drawn as its scene, cooked in the mod's package |
| Made | `spawn props.crate at aim, within 30 m` in a sheet; `ctx.SpawnKind` or `ctx.PlaceKind` by its place in `ctx.Map().templates` in C++; `/spawn crate` in the chat (the `spawn` mod) |
| Its sheet | a `CbRules` in the scene whose sheet is `entity MOD.KIND` ([sheets](sheets.md#an-entitys-sheet)): each entity of the kind runs it (the props mod's thruster, balloon and button). Its abilities are baked with it (`motions/<kind>.cfg`) |
| Its prompt | a `CbPrompt` in the scene ([below](#a-prompt)): E uses it |
| A wheel | a `CbWheel`: in a car's scene the joint between its chassis (`body_a`) and a wheel part (`body_b`): Box3D's wheel joint at the node (it turns about the node's Z, out of the car's side; rides along its Y on a spring; steers about it), and how the car's driver drives it (`drives`, `steers` with `steer_degrees`, `brakes`, `torque`, `top_speed`, `radius`, `suspension_hertz`, `suspension_damping`, `travel`). In a wheel's own scene, with no ends: how it is driven when the tool gun puts it on an axle |
| A seat | a `CbSeat` (and a `CbPrompt`): E sits the player, its feet at the node, facing its -Z; a driver's W and S drive the wheels joined to it, A and D steer them (a tank's turn when none steers), no key a brake; a `passenger` only rides; jump stands up. No sheet |
| Several bodies | other kinds' scenes under its root (`CbEntity` instances: four wheels, a seat) are its parts, and `CbJoint` nodes between its bodies (its own, a part's) its joints: made whole where it is spawned, resting as one; undo and the remover take all of it (the vehicles mod's buggy). Its parts are scenes of the same project. A part's look, sheet and prompt are its own kind's |
| Not yet | one that breaks |

### A prompt

A `CbPrompt` on an entity (a map's or a mod's kind's) is what a player near it may use with E, as
Roblox's ProximityPrompt: a button, a door. It draws `[E]  Press Button` where it is while it is the
player's to use.

| On the prompt | Means |
|---|---|
| `action_text`, `object_text` | what E does, to what: `Press`, `Button` |
| `distance` | how near the player's eyes must be (metres from the prompt; 2.5) |
| `look` | on: the player must also look at it (about 16 degrees); off: near is enough |
| `hold_seconds` | how long E is held (0: a press); a bar fills meanwhile |

- Where it is put counts: the distance is measured from there, and it is drawn there.
- Used: the entity's sheet's `starts on used` runs on every machine ([sheets](sheets.md#an-entitys-sheet)).
- The pickup mod chooses: what the player looks at first (an item or a prompt), then the nearest. An
  item in the hand may keep E for itself (`pickup.blocks`: the tool gun's wheel).
- One prompt an entity.

Kinds are part of the map, so they travel to clients with it and the server can spawn them at
runtime. They are initial values only: a kind says what an entity starts as, never how it behaves.
