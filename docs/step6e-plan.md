# Step 6e, part 4: maps are mods

Written 2026-12-13. **Proposed: nothing here is built until the owner approves it.**
[ROADMAP 6e](../ROADMAP.md#6e-the-studios-groundwork) has the parts before it.

**The aim**: anyone makes a map in a Godot project of their own, with their textures, terrain and sky,
publishes it as a package, and a server plays it with `--map NAME`. Players get it from the workshop
like any mod's look, never from the server.

## 1. Where it stands

| | Today | So |
|---|---|---|
| Where a map lives | `godot/maps/`, in the base game. The game loads `res://maps/NAME.tscn` from its own files | nobody but us can ship one |
| Textures | no package can hold one, an item's neither | every mod is plain colours |
| Sky, sun, fog | the game's own (`godot/game.tscn`), the same on every map | no night, no fog |
| Colliders | triangle meshes and terrain already bake, and stand on the server and in every game | the pieces are there; their size is not (next table) |
| How a map reaches a player | whole, in the server's welcome | fine for ours (the arena: 84 KB), not for a real one |
| A mod | must have a C++ file, even an empty one (`vehicles.cpp`) | a stranger's map cannot be one |

**Measured for this plan** (throwaway maps, this machine):

| A map with | What happens today |
|---|---|
| a mesh of 64,000 triangles | works |
| a mesh of 99,000 triangles | **the server stops as it starts**: the memory set aside for the level's meshes runs out. The bake allows 524,288 |
| terrain of 513 x 513 points | works. Joining brings 1.3 MB: the map, then **the same terrain again** in the world's image. The bots' navigation mesh takes 6 s |
| terrain of 1025 x 1025 | stands, but **no navigation mesh**: bots find no way anywhere. Joining would bring about 5 MB |

At 150 ms with loss, 350 KB took 1 to 7 s to arrive, and a server keeps 17 s of frames for who is
joining: a map with real terrain could not be joined over a poor link.

**Tried, and it works**: textures as GPU-ready blocks, made in Godot with no window (a 1024 x 1024 in
0.2 s) and built from plain bytes in the game; an HDR sky picture the same way.

## 2. How it will be

**A map's project** is a mod's project ([the layout](server-mods.md#a-mods-project)), nothing new in it:

```
server_mods/arena/client/
  scenes/arena.tscn     its root a CbMap: the map (one scene, one baked file)
  scenes/parts/...      the walls it is made of, the maker's own folders
  assets/...            textures, models
  rules/, scenes/ui/    only if it has rules or a HUD of its own
```

| | |
|---|---|
| `CbMap` | a new node, the root of a map's scene: what a scene is, its root says, as with `CbItem` and `CbEntity`. The nodes inside are today's (`CbBody`, `CbEntity`, `CbJoint`, `CbSpawn`) |
| Baking | saving the scene bakes it, as with every other scene of a mod (the arena: 60 ms). No Bake Map button |
| The package | the baked map, its look, its textures, and whatever else the mod has |
| A server | `--map arena`: the package `arena`'s map. A mod with several maps: `--map arena.night`. Only the map played is asked of players |
| A mod without C++ | a package alone is a mod: its kinds, sheets and HUDs run. `vehicles.cpp` goes |
| Joining | the welcome names the map's package and brings only the kinds the server's mods add. The game puts the two together and checks the hash of the whole, or refuses and says why |
| Replays | keep the whole map inside, so one plays with no packages |
| A map from a file, the built-in sandbox | still sent whole, for tests and tools |

**Kept from what was decided**: no other mods' entities on a map; no level and spawn list apart; one
project per mod, none merged; a package is never turned back into nodes; no shaders of a modder's.

### Textures (for every mod, not only maps)

| | |
|---|---|
| Where | a material's colour, normal, roughness, metallic, occlusion and emission; a HUD's `TextureRect`; an item's icon |
| Laid on how | scale, offset, triplanar (a wall tiled with no UVs), filter and repeat |
| Stored | BC7 for colour, BC5 for normals, BC4 for one channel, BC6H for a sky. Never a PNG or JPEG: no picture is decoded on a player's machine |
| Largest | 2048 x 2048 (5.6 MB); a sky 4096 x 2048 (11 MB) |
| Checked | format, size and bytes match, before anything is made; fuzzed with the rest of the reader |

### The look

- The whole map is one look, each entity's part marked by its number, as the bake numbers them today:
  the arena has 394 meshes of its own and 3,518 kinds (nearly all pieces of walls), too many for a look
  each, and past a look's 4,096 parts.
- Drawn with no nodes, as items are. The arena's scene is 12,025 nodes in the game today.
- What can be in it: what an item's look can (the orange nodes: meshes, lights, particles, animations).

### Sky and light

| | |
|---|---|
| Nodes | one `WorldEnvironment`, up to four `DirectionalLight3D` |
| Sky | a plain colour, Godot's procedural or physical sky, or a panorama picture |
| Also | ambient light, fog, tonemap, glow, SSAO, brightness, contrast and saturation |
| A map without them | has the game's own, as now |
| Left out, and said so when publishing | SDFGI, VoxelGI, volumetric fog, screen-space reflections: a map must not decide that a weak machine cannot play it |

## 3. Milestones

Each is merged, pushed and playable on its own.

| # | What | Done when | Size |
|---|---|---|---|
| **M330** | **Textures in packages**, for every mod | an item and a HUD with textures look the same cooked as in Godot; broken ones are refused | large |
| **M331** | **Colliders of a real map's size**: the level's memory sized right; a mesh or terrain no longer in the world's image; the bake refuses what will not fit, with why | half a million triangles and a 2049 x 2049 terrain start, play and are joined with 0 desyncs | medium |
| **M332** | **A map in a package**: `CbMap`, baked on save; mods without C++; `--map NAME`; the welcome names the map | two games join a map the base game does not have; a missing or wrong package says so; `vehicles.cpp` gone | large |
| **M333** | **Its look from the package** | the arena, cooked, compares equal to its scene and adds no node | medium |
| **M334** | **Sky, sun and fog** | a night map with fog, and the game's own sky back after leaving | medium |
| **M335** | **Ours move**: `arena` and `test_ground` mods of their own, `example_arena` the SDK's starter; `godot/maps` and the old way of loading gone; the manual's "make a map" | every test, preset and playtest runs on the moved maps, reference hashes the same | medium |
| **M336** | **Bots on big maps**: the navigation mesh in tiles, built on several threads | bots cross a 1025 x 1025 terrain; the server is up within a few seconds | medium |

**Why this order**: textures are useful the day they land, whatever happens to the rest. M331 comes
before M332 because a stranger's map must not be able to stop a server. Ours move last, so the game
stays playable all along. M336 can wait or go: only bots need it.

## 4. Not in this step

| Later | Why not now |
|---|---|
| Baked light (`LightmapGI`) | the largest single piece, and baked shadows stay behind when a wall breaks |
| Terrain blending several textures | Godot needs a shader for it; when it comes it is a material of ours, as decided 2026-11-21. Until then: one texture, vertex colours, or several meshes |
| `GridMap`, CSG nodes | they can bake to meshes and colliders later; instanced scenes do the job now |
| Decals, reflection probes, looping sounds at a place | each is small; when a map asks |
| Another map without restarting the server | a game mode's feature, not a package's |
| A player's own restyle of a map | once maps are packages |

## 5. For the owner to decide

| # | Question | Proposed |
|---|---|---|
| 1 | The Fracture button (cuts a wall into pieces) is only in the game's own project today. The arena leaves that project | **it comes along**: shown in a mod's project too, only while a breakable entity is selected. The same button, nothing new |
| 2 | How big may a map's package be? Today a package is at most 16 MB in a store | **128 MB for one with a map** (about 30 materials at 1024 x 1024); others stay at 16 |
| 3 | Colour textures: best quality, or half the download (BC1: no smooth transparency, banding in gradients) | **best quality** |
| 4 | M336, bots on big maps | **in this step, last** |

## 6. Risks

| Risk | What is done about it |
|---|---|
| The game's copy of map and kinds differs from the server's | both are put together by the same code, and the whole's hash is checked before playing |
| A stranger's map slows every player | the store's limits on triangles, textures, lights and parts; how fast it draws is looked at when we optimize |
| The simulation changes by accident | the baked files stay as they are: the reference hashes are compared at every milestone |
| Loading 128 MB takes long | measured in M333 on a map of that size; read on a thread if it is felt |
