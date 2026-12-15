# Step 6e, part 4: the generic bake, and maps as mods

Written 2026-12-13; rewritten the same day around the generic bake (the owner: no binding each node and
property by hand, and Terrain3D and other plugins to come).
**Approved 2026-12-13, with what [§7](#7-decided-by-the-owner-2026-12-13-as-proposed) proposes.**
M330 through M335 are in [history](HISTORY.md). M336 remains planned.
[ROADMAP 6e](../ROADMAP.md#6e-the-studios-groundwork) has the parts before it.

**The aim**: what a modder makes in Godot is what the game shows, with no list of properties kept by
hand; and anyone ships a map like any other mod, with textures, terrain and a sky.

## 1. Where it stands

Three bakes today:

| | Stored as | Read by |
|---|---|---|
| **The simulation's**: colliders, joints, items' bodies, animations, sheets | our formats (`.cbmap`, ozz, cfgs, sheets) | the server and every game |
| **Looks and HUDs** | a package's chunks, from lists written by hand: 228 fields, 10 kinds of parts, 25 of controls | the game: characters, items and effects drawn with no nodes, HUDs as nodes our code builds |
| **Maps** | not baked: Godot scenes inside the base game | Godot's own loader |

What the hand-written lists cost: Godot stores 136 properties of its standard material and we carry 23,
none of them a texture; an `Environment` has 100 and we carry none. Every new kind is code in four
places (format, bake, builder, comparison).

**Measured for this plan** (throwaway scenes and maps, this machine):

| Tried | What happened |
|---|---|
| A bake that names no property, over the arena (12,025 nodes) | built back with nothing different in 76 ms; 136 KB deflated |
| The same over a sky with fog, a shader with two textures, CSG, `GridMap`, a decal, a reflection probe, a fog volume, an animation | nothing different |
| 48 kinds, each stored property given absurd values (5,207 of them) | **22 crash or hang Godot**, nearly all a count in the billions (`SphereMesh.rings`) |
| The same, numbers kept within **Godot's own limits** for each property and raw arrays refused (2,971) | **none** |
| A map mesh of 99,000 triangles | **the server stops as it starts**: the level's memory runs out (64,000 works; the bake allows 524,288) |
| Terrain of 513 x 513 points | joining brings it twice, in the map and in the world's image: 1.3 MB |
| Terrain of 1025 x 1025 | no navigation mesh: bots find no way anywhere |

Not seen by these trials: what the graphics card does with absurd values (they ran with no window), and
Terrain3D, which is not tried yet.

## 2. The generic bake

**The bake keeps everything; the game builds what it approves.**

```
scene chunk   resources: kind, {property: value}                 a material, an Environment, a BoxMesh
              nodes:     kind, name, parent, {property: value}
              value:     a number, a vector, a colour, a text, a path inside the scene, a list,
                         a resource of the scene, or a raw chunk (a mesh, a texture, a sound)
```

| | |
|---|---|
| What is written | every node and resource, each property Godot stores that is not its kind's default. By Godot's own lists: no property is named in our code |
| What is never written | scripts, signals, groups, metadata |
| What the game builds | **approved kinds** only. One it does not approve leaves an empty node in its place, so what is under it still shows |
| A kind approved later | packages already published show it, with no publishing again |
| The editor | orange icons come from the same list; publishing says what this game will not show, and goes on |
| One builder | a map and a HUD: its nodes go in the game. A character, an item, an effect: built once, read into its drawn look as today, and freed, so nodes still never grow with players |

**Approving a kind** is a line: its name and where it may be (a map, a HUD, a drawn look). Before the
line: does it act by itself (a web request, a window, the microphone), does it read a file by its path,
does it hold raw arrays?

### What keeps it safe

Anyone can write a package by hand, so the game trusts nothing in it:

| Checked | |
|---|---|
| Kinds | on the approved list, for that use |
| Properties | one the kind has and stores, of its type |
| Numbers | within the limits Godot itself gives the property; where it gives none, ours |
| Raw data | meshes, textures and sounds only as chunks of ours, checked byte by byte as now; any other raw array only for a kind we looked at (`GridMap`'s cells) |
| Paths | inside the scene, never out of it, never to a file |
| Animations | value tracks on what the bake may store; a called method only from our list |
| Shaders | **only ours, by name**; their textures and values come along whatever they are. A modder's own shader stays refused (decided 2026-11-21) |
| Amounts | nodes, resources, depth, vertices and texture bytes capped |

The reader stays plain C++, fuzzed in CI. New: a Godot check that builds thousands of damaged packages.

**Why not Godot's `.pck` with the scripts blocked**: scripts are not the only way in. A
[translation file can run code](https://seclists.org/oss-sec/2026/q4/396) (2026-10-26, unpatched then),
another [reads past its memory](https://seclists.org/oss-sec/2026/q4/157), and Godot's makers answered
that the second is not a security issue. We would keep a Godot of our own and need the approved list anyway.

**What this changes of [step 6b](step6b-plan.md)**: a part was "a kind from a fixed list and named
fields, never a class name for Godot to build". It becomes a class name from the approved list, its
properties checked by Godot's own. The package, its hashes, its reader and the store stay.

### Textures

| | |
|---|---|
| Stored | ready for the graphics card: BC7 for colour, BC5 for normals, BC4 for one channel, BC6H for a sky; plain numbers for terrain heights. No PNG or JPEG is decoded on a player's machine |
| Where | wherever a property takes one: materials, our shaders, HUDs, icons, decals, skies |
| Made by | Godot's import: what it compressed for the graphics card is kept as it is (a mod's project is set to its best quality, BC7). One it did not compress stays exact up to 256 x 256, and is made BC7 above |
| Largest | 4096 a side and 16 MB: 2048 x 2048 in colour is 5.6 MB, a sky of 4096 x 2048 is 11 MB |

## 3. What stays our own work

| | Why |
|---|---|
| The simulation's data | the server runs no Godot, and every machine must compute the same |
| Raw data: meshes, textures, sounds | it must be checked before use; a short list that hardly grows |
| What is drawn without nodes | the drawing code knows meshes, lights, particles, decals and words. Another kind on an item or a character is not shown, and publishing says so |
| A plugin | ships inside our game and SDK, never in a mod; a small adapter if it keeps its data outside its properties |

**Terrain3D** (MIT; its page says Godot 4.5 to 4.8+). Its node, material and texture list are ordinary
properties. Its terrain is files in a folder, read by Godot's loader, so the adapter bakes each region's
pictures as chunks and hands them back in the game (`Terrain3DData.add_region`). The map's bake takes
the same heights for our colliders, and the plugin's own collision is switched off.

Tried at M330's end (1.1.0 on Godot 4.8, its demo's three square kilometres, nothing kept): made again
from its properties and bare pictures, with no folder, it has the same heights to the last bit and is
drawn with its textures. What its adapter must do:

| | |
|---|---|
| In the tree first, then `region_size`, then `add_region` for each | used before it is in the tree it crashes; with another size it takes the regions and has no heights |
| `data_directory` left empty, `collision_mode` 0, `free_editor_textures` off | else it reads files by Godot's loader, makes colliders nobody uses, drops its textures |
| The control picture kept to the bit | its floats are whole numbers (which texture, a hole) |
| Its camera given by the game | `clipmap_target` and the like name a node: the bake keeps no node as a value yet |
| Its shader's values | a table (`_shader_parameters`): to look at before it is approved |
| Plants (`Terrain3DMeshAsset.scene_file`) | a scene inside a resource: baked as one, or left out at first |
| Size | about 3.7 MB a square kilometre packed, heights at full precision (half would be 1.7 MB, but up to 25 cm off what one walks on) |

**It loads its whole terrain at once**: streaming its regions in and out is [still being
made](https://terrain3d.readthedocs.io/en/latest/docs/tips.html). What that means for us:

| | |
|---|---|
| Drawing | costs the same however large the terrain: its ground is drawn finer near the camera by itself |
| Memory | about 13 MB of the graphics card's a square kilometre (heights, what is painted where, a colour): 50 MB for 2 x 2 km, 200 MB for 4 x 4 |
| How large a map can be | our colliders end at about 4 x 4 km before that matters ([maps.md](maps.md#how-big-a-level-may-be)) |
| A map larger than that | needs streaming of the whole level (the server's colliders, plants, buildings), not of the terrain alone: a step of its own, not planned |

## 4. Maps as mods

A map's project is a mod's ([the layout](server-mods.md#a-mods-project)):

```
server_mods/arena/client/
  scenes/arena.tscn     its root a CbMap: the map (one scene, one baked file)
  scenes/parts/...      the walls it is made of, the maker's own folders
  assets/...            textures, models
  rules/, scenes/ui/    only if it has rules or a HUD of its own
```

| | |
|---|---|
| `CbMap` | a new node, the root of a map's scene. The nodes inside are today's |
| Baking | saving the scene bakes it (the arena: 60 ms). No Bake Map button |
| The package | the baked map, its scene by the generic bake (without the colliders), and whatever else the mod has |
| A server | `--map arena`; a mod with several maps: `--map arena.night`. Only the map played is asked of players |
| A mod without C++ | a package alone is a mod: its kinds, sheets and HUDs run. `vehicles.cpp` goes |
| Joining | the welcome names the map's package and brings only the kinds the server's mods add. The game puts the two together and checks the hash of the whole, or refuses and says why |
| Sky, sun, fog, decals, `GridMap` and CSG looks | kinds to approve, nothing more. A map with no sky has the game's own |
| Replays, a map from a file, the built-in sandbox | the whole map inside, as now |

**Kept from what was decided**: no other mods' entities on a map; no level and spawn list apart; one
project per mod, none merged; a package is never turned back into nodes in the editor.

## 5. Milestones

Each is merged, pushed and playable on its own.

| # | What | Done when | Size |
|---|---|---|---|
| **M330** ([done](HISTORY.md)) | **The generic bake, and HUDs on it**: the scene chunk, the approved list, the builder, textures. HUDs' hand-written lists go. Then a trial of Terrain3D on it, nothing kept | every HUD looks the same; one with pictures works; damaged packages never crash the game; what Terrain3D needs is written down | large |
| **M331** ([done](HISTORY.md)) | **Items, effects and characters on it**: their lists go, every mod is published again | every look compares equal to its scene, and the crowd bench's nodes stay flat; an item with textures and one with a shader of ours | large |
| **M332** ([done](HISTORY.md)) | **Colliders of a real map's size**: the level's memory sized right; a mesh or terrain no longer in the world's image; the bake refuses what will not fit, with why | half a million triangles and a 2049 x 2049 terrain start, play and are joined with 0 desyncs | medium |
| **M333** ([done](HISTORY.md)) | **A map in a package**: `CbMap`, mods without C++, `--map NAME`, the welcome names the map, the map drawn from its package, its sky and fog | two games join a map the base game does not have, at night in fog; a missing or wrong package says so; the game's own sky is back after leaving | large |
| **M334** ([done](HISTORY.md)) | **Ours move**: `arena` and `test_ground` mods of their own, `example_arena` the SDK's starter; the old way of loading gone; the manual's "make a map"; the Fracture button in every mod's project | tests, presets and playtests run on the moved maps, reference hashes the same | medium |
| **M335** ([done](HISTORY.md)) | **Terrain3D**: in the game and the SDK, its adapter, its colliders | a sculpted, painted terrain is walked on in two games with 0 desyncs | medium |
| **M336** | **Bots on big maps**: the navigation mesh in tiles, on several threads | bots cross a 1025 x 1025 terrain; the server is up within a few seconds | medium |

**Why this order**: HUDs are nodes already, the smallest thing to prove the bake on. Terrain3D is tried
in M330 so that a surprise comes before the rest is built on it. M332 comes before M333 because a
stranger's map must not be able to stop a server. Ours move late, so the game stays playable all along.

## 6. Not in this step

| Later | Why not now |
|---|---|
| Baked light (`LightmapGI`) | its textures are of another shape, and baked shadows stay behind when a wall breaks |
| Colliders from `GridMap` and CSG | their looks come along; their shapes need our bake. Until then: `CollisionShape3D`s |
| Shaders written by modders | a decision of its own: no files or network, but one can freeze the graphics card |
| Plugins after Terrain3D | one at a time, when there is a need |
| Godot 4.8's texture streaming | whether textures built from bytes can use it: with the optimizing, at the end |
| Another map without restarting the server; a player's own restyle of a map | once maps are packages |
| Levels streamed in and out | up to about 4 x 4 km nothing needs it; past that the server's colliders need it as much as the terrain does |

## 7. Decided by the owner (2026-12-13: as proposed)

| # | Question | Decided |
|---|---|---|
| 1 | The Fracture button (cuts a wall into pieces) is only in the game's own project, and the arena leaves it | **it comes along**: in a mod's project too, only while a breakable entity is selected |
| 2 | The largest package. Today 16 MB in a store | **128 MB for one with a map** (about 30 materials at 1024 x 1024); others stay at 16 |
| 3 | Colour textures: best quality, or half the download (no smooth transparency, bands in gradients) | **best quality** |
| 4 | Costly sky effects (SDFGI, volumetric fog, screen-space reflections) come along with `Environment` | **allowed**; a graphics setting that turns them off comes later, with the owner's OK |
| 5 | M336, bots on big maps | **in this step, last** |

## 8. Risks

| Risk | What is done about it |
|---|---|
| An approved kind does something nobody thought of | the questions before each line, Godot's own limits, the damaged packages built in CI; a kind can be taken off the list without publishing anything again |
| Looks change by accident | each compared with its scene when published, as now |
| A new Godot renames a property or changes a default | what happens to any Godot scene; the package says which Godot it was made with, and every mod is checked when we move |
| Building looks makes joining slower | measured in M331 with every mod on |
| Terrain3D does not fit | tried: it does ([§3](#3-what-stays-our-own-work)) |
| The game's copy of map and kinds differs from the server's | both put together by the same code, the whole's hash checked before playing |
| The simulation changes by accident | reference hashes compared at every milestone |
