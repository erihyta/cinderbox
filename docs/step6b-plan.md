# Step 6b: cooked items, planned

Written 2026-11-26 (after step 6, M292; it comes after [step 6.5](step6.5-plan.md), M293 to M297, so its
milestones are M298 to M305), for the owner and for whoever builds it; **refreshed 2026-11-29**
against the code after 6.5 (what 6.5 changed is said where it matters). M298 to M302 are built (as built: [§14](#14-milestones-in-order)); [ROADMAP.md step 6b](../ROADMAP.md#6b-cooked-items) is the decision (2026-11-17) and this
is the plan behind it. Where this file and the code disagree about what exists today, the code wins.

**In one paragraph.** A mod's look reaches players today as a Godot resource pack: binary scenes,
imported sounds, `.remap` files, loaded with `load_resource_pack` and Godot's resource loader. A
pack can run code before any check of ours sees it (M261.9), and every item a player sees is a
tree of nodes (a bat is 15). Step 6b replaces the pack with a **cooked item**: data our own small
reader checks (meshes, GPU-ready textures, sounds, ozz clips, sheets, and the scene's parts as kinds
from a fixed list with named fields), drawn through the RenderingServer with no node per entity.
Godot's editor stays the authoring tool; the cooker runs there, when publishing. The base game
stays a Godot pack (it is ours), but draws its own looks the same way. When the last milestone is
done, no stranger's bytes go through a Godot loader, and nodes no longer grow with players.

## Contents

1. [What does not change](#1-what-does-not-change)
2. [Where it stands](#2-where-it-stands)
3. [Goals and non-goals](#3-goals-and-non-goals)
4. [The item format](#4-the-item-format)
5. [The reader](#5-the-reader)
6. [The cooker](#6-the-cooker)
7. [Drawing a cooked look](#7-drawing-a-cooked-look)
8. [Effects: particles, lights, sounds, tracks](#8-effects-particles-lights-sounds-tracks)
9. [Reactions on cooked parts](#9-reactions-on-cooked-parts)
10. [HUDs](#10-huds)
11. [Delivery and the store](#11-delivery-and-the-store)
12. [The map](#12-the-map)
13. [Moving over](#13-moving-over)
14. [Milestones, in order](#14-milestones-in-order)
15. [Decisions for the owner](#15-decisions-for-the-owner)
16. [Risks](#16-risks)

---

## 1. What does not change

- **Authoring is Godot's editor**: a modder still makes a `CbItem` scene with meshes, materials,
  particles, a sheet, a HUD scene, and presses Publish. What a scene may contain does not shrink
  without a reason the editor says (the bake already warns what it cannot draw).
- **The simulation's data is as it is**: `items/<kind>.cfg`, `motions/<owner>.cfg` (since step 6.5's
  M294 the parts of the scene a sheet's motions name, not motions: the server compiles the sheets), the ozz
  skeletons and clips, a character's graph. They move into the cooked item unchanged; the server
  reads them as it does today (it already never uses Godot for them).
- **Sheets are text** (step 6, D4): the item carries the source; every reader compiles it. A
  `CbRules` node names its sheet by path (M297.3: a plain `.cbsheet` file, opened in Godot's script
  editor), and the server already compiles every motion from the sheets and the parts files (M294).
- **What a life starts with is the server's** (M297.6: starter packs, a player's starter gear): no
  item says it, so nothing about it is cooked.
- **Events reach looks as they do now**: a player's own predicted events are shown at once, and
  what its motions say about another character is the server's word (M297.1, M297.5). Cooking
  changes what draws a reaction, not which events it hears.
- **Items are named by SHA-256** and a server lists the ones it needs, as today.
- **Not Steam**; the store is ours (2026-11-17).

## 2. Where it stands

**What an item is today** (published zips, measured again 2026-11-29: the same files, smaller
zips than the plan first said):

| Mod | Files | Bytes | In it |
|---|---|---|---|
| gun (with the local rifle) | 73 | 88 KB | item and parts cfgs, a pack's ozz, imported `.sample` sounds and their `.import`, exported `.scn` scenes with `.remap`, sheets |
| brawl | 58 | 51 KB | six skills' scenes, five HUD scenes, sounds, sheets |
| sword | 22 | 41 KB | the blade, its pack, its reactions scene, four sounds |
| melee | 17 | 28 KB | the bat, its pack, its reactions scene, two sounds |

**What the mods' scenes use** (every `.tscn` under `server_mods/*/client` and `characters/*/client`):

| Kind | Count | | Kind | Count |
|---|---|---|---|---|
| `MeshInstance3D` | 57 | | `GPUParticles3D` (+ `ParticleProcessMaterial`) | 13 |
| `StandardMaterial3D` | 62 | | `AnimationPlayer` / `AnimationLibrary` / `Animation` (in scenes) | 11 / 11 / 8 |
| `BoxMesh` / `QuadMesh` / `SphereMesh` / `CylinderMesh` / `TorusMesh` | 47 / 13 / 4 / 4 / 1 | | `OmniLight3D` | 2 |
| `Node3D` / `Marker3D` / `BoneAttachment3D` | 24 / 8 / 13 | | `Gradient` / `GradientTexture1D` / `Curve` / `CurveTexture` | 3 / 3 / 2 / 1 |
| `CollisionShape3D` / `Area3D` (+ shapes) | 19 / 2 | | HUD: `CanvasLayer`, `Label`, `PanelContainer`, `VBox`/`HBox`, `ProgressBar`, `StyleBoxFlat`, `LabelSettings` | 18, 18, 9, 13, 2, 13, 32 |
| `CbItem`, `CbRules` (its sheet's path), `CbAnimPack`, `CbReaction` (by hand) | 16, 36, 9, 8 | | HUD: `CbFieldLabel`, `CbFieldBinding`, `CbList`, `CbKey`, `CbClick`, `CbDrag`, `CbItemIcon`, `CbPromptLabel`, `CbTextLog`, `CbTextEntry` | 53, 18, 9, 5, 3, 3, 3, 2, 1, 1 |
| animation trees (`AnimationTree`, state machines, blend trees) | 10 + | | `Skeleton3D` (+ `CinderboxSkeleton`, `CbCharacter`) | 12 (+1, +1) |

No mod uses a texture image yet (colours, emission and gradients only), no shader, no
`AudioStreamPlayer3D` or `TextureRect`, no 3D model file but the critter character's. Sounds are
short WAV files, imported as `.sample` (played by reactions' `sound` lines, not by nodes).

**What reads a scene in the game today**: `ItemLook::FromScene` and `CharacterLook::FromScene`
(`src/godot/look.h`), from a scene the pack's loader built; `CbDirector` instantiates an item's
scene when it has reactions (and the viewer's own items, and items lying in the world); HUD scenes
are instantiated whole; `boot.gd` / `game.gd` check a pack (`check_mod`, hardened in M262) and
`load_resource_pack` it.

**Measured** (M261.9): a bat is 15 nodes; at 255 fighting players bats are half of the scene's
7,900 nodes; at 1023, making and freeing what comes into sight is 68 ms of a 184 ms frame.

## 3. Goals and non-goals

| Goal | Done when |
|---|---|
| No stranger's bytes reach a Godot loader, but its sounds' (E2) | `load_resource_pack` and `ResourceLoader` never see a mod item; `check_mod` is deleted; a sound's WAV bytes go to Godot's `AudioStreamWAV.load_from_buffer` only after the reader's checks |
| The reader is the boundary | every check of [§5](#5-the-reader) holds against a fuzzer in CI; a hand-made item can only be refused or drawn |
| Nodes never grow with players | the crowd bench's node count is flat from 16 to 1023 players (`tools\crowd_client.ps1`) |
| One drawing path | the editor's previews, the base game's own looks and mods' looks are drawn by the same code from the same cooked data |
| Nothing a player sees changes by accident | each shipped item, cooked, is what its scene was: the same meshes' arrays, materials' fields, parts' places and sounds' samples, compared per item in the Godot checks (they run headless: no screenshots there; a screenshot compare in a playtest) |

**Not in 6b**: modders' own shaders (refused, decided 2026-11-21: materials come from shaders we
ship, later); 3D model formats on a player's machine (Godot imports on the modder's); a mod's own
map (maps are the base game's today, [§12](#12-the-map)); the online store's hosting
([§11](#11-delivery-and-the-store), a decision); removing GDScript from the shipped game
(postponed, step 0).

## 4. The item format

One file per item, `ITEM.cbitem`, named by its SHA-256 as today's zip is:

```
"CBIT" u32 format_version
manifest (a small table: see below)
chunk*  (kind u32, size u64, hash 32 bytes, bytes): each chunk's size and hash are in the manifest first
```

| Manifest field | |
|---|---|
| format version, the engine's version it was cooked for, the mod's name | Hytale proposal 7's "what an item was made for" |
| the names it reads (fields, events, actions, statuses, item kinds) | what the editor's names check saw: a server can say early what it lacks |
| each chunk: kind, name, size, SHA-256 | sizes before any byte is read; a chunk whose hash differs is refused |
| budgets used (triangles, vertices, texture bytes, sound seconds, parts) | the store refuses past its budgets before anyone downloads |

| Chunk kind | Holds | Today |
|---|---|---|
| `simcfg` | `items/<kind>.cfg`, `motions/<owner>.cfg` (its sheets' parts, M294), a pack's `graph.cfg` / `anim.cfg`, a character's files | the same files in the zip |
| `ozz` | a skeleton or a clip, ozz's own archive | the same |
| `sheet` | a sheet's text, by its `res://` path (a `uses` is found by it) | the same |
| `mesh` | vertex arrays (positions, normals, tangents, UVs, colours, bones, weights) and indices, per surface; an AABB | `Mesh` resources inside `.scn` |
| `material` | a fixed field list of `StandardMaterial3D` ([§7](#7-drawing-a-cooked-look)), texture references by chunk | inside `.scn` |
| `texture` | GPU-ready blocks (E3), mips, its size | none yet (gradients, curves: small arrays, in the part that uses them) |
| `sound` | a `.wav` file, whole (E2: Godot reads it, `AudioStreamWAV.load_from_buffer`, after the reader's checks) | `.sample` (Godot's) |
| `look` | a scene's parts: a tree of kinds from a fixed list, each with named fields and a transform ([§6](#6-the-cooker)) | the `.scn` itself |
| `hud` | a HUD scene's controls, as a fixed list ([§10](#10-huds)) | a `.scn` |
| `tracks` | an animation's tracks on parts' fields ([§8](#8-effects-particles-lights-sounds-tracks)) | `Animation` inside `.scn` |

Why one file, not loose files by hash: one download, one hash for the server to name, one place
for the caps; the store may still serve a chunk alone later (E1).

## 5. The reader

`src/item/` (plain C++, no Godot types, like `src/expr` and `src/sheet`): opens a `.cbitem` from
bytes, checks everything before giving anything out, and hands the game plain structs. The game
turns them into RenderingServer resources; nothing else parses an item.

| It checks | |
|---|---|
| sizes first | the manifest's sizes against the file's; each against a cap (a chunk, an item, a count of each kind) before allocating |
| hashes | each chunk's SHA-256 against the manifest |
| meshes | vertex and index counts capped; every index below the vertex count; every float finite; arrays of the lengths the counts say; bone indices below the skeleton's count |
| textures | a block format from the list, a size whose bytes match it and its mips, a cap on width and height |
| sounds | a WAV's RIFF header read first: its format (PCM or IMA ADPCM), rate, channels and length against caps, the data's size against the chunk's; then Godot's loader reads it (E2; PCM chunks of our own are an optional leftover) |
| ozz archives | checked whole by our code first (`ozz_check.h`), then ozz's reader; loading and sampling fuzzed |
| sheets | step 6's compiler, as text |
| parts | each a kind from the fixed list; each field a name the kind has, of its type, in its range; a parent before its child; references (a mesh, a material) to chunks that exist |
| HUDs | each control a kind from the fixed list, the same way |
| everything | a total cap per item; refused whole on the first problem, with why |

**Fuzzed**: a fuzzer target (libFuzzer, clang, Linux CI) over the whole reader with a corpus of
every shipped item cooked, plus a short deterministic mutation run in `cb_tests` on every platform
(E8). A crash or a hang is a red CI.

## 6. The cooker

In the extension (`src/godot/cook/`), run by Publish (`publish_mod.ps1` / the editor's button) on
the modder's machine, after Godot has imported everything. It replaces today's pack export, the
autobake's scene reading, and the scene reading in `ItemLook` / `CharacterLook`. Its output goes
through the reader before it is written, so the cooker cannot make what a game would refuse.

| A scene's node | Cooked as | Its fields |
|---|---|---|
| `MeshInstance3D` (any `Mesh`: primitives become arrays here) | `mesh` part | mesh, materials per surface, override, overlay, cast shadows, layers, visible |
| `Node3D`, `Marker3D` | `node` part (a place, a name for paths) | transform, visible |
| `BoneAttachment3D` | `bone` part | bone name |
| `GPUParticles3D` + `ParticleProcessMaterial` | `emitter` part | the process material's fields from a fixed list (direction, spread, velocities, gravity, scale and colour over life as small arrays, emission shape), amount, lifetime, one shot, explosiveness, draw pass mesh and material |
| `OmniLight3D`, `SpotLight3D` | `light` part | colour, energy, range, attenuation, angle, shadow |
| `AudioStreamPlayer3D` | `sound` part | sound, volume, range, autoplay |
| `AnimationPlayer` | `tracks` | value tracks on parts' fields from the fixed list, method tracks of the fixed methods (an emitter's `restart`, a part's `set_visible`), audio tracks |
| `CollisionShape3D`, `Area3D`, `CbHitbox` | simulation data, as today's bake | |
| `CbRules` | `sheet` (a path: the sheet's text is cooked by it) | |
| `CbItem`, `CbAnimPack`, `CbCharacter`, skeletons | as today's bakes, and a character's skinned meshes and sockets as `CharacterLook` takes them | |
| anything else | **not cooked**: the editor says so on the node (a configuration warning) and at Publish, as the bake says today what it cannot draw | |

## 7. Drawing a cooked look

The game makes RenderingServer resources from the reader's structs once per item (meshes, Godot
`StandardMaterial3D`s built by our code from the field list: Godot's own shader, ours), and draws
each entity's look as instances: `DrawnItem` and `DrawnBody` (M260) take cooked looks instead of
scene readers, and **every** item is drawn so: in another's hand, in the viewer's own (first
person too), holstered, lying in the world, in the editor's previews. `CbDirector` no longer
instantiates an item's scene.

| Material fields (first) | albedo colour and texture, metallic, roughness, emission (colour, energy, texture), normal map, transparency (alpha, scissor, depth prepass), unshaded, cull mode, billboard, vertex colour as albedo |
|---|---|

## 8. Effects: particles, lights, sounds, tracks

- **Emitters**: a RenderingServer particles instance with a `ParticleProcessMaterial` our code
  builds from the cooked fields (Godot's own shader); gradients and curves as small textures our
  code makes from cooked arrays.
- **Lights**: RenderingServer lights, shadows only near (as bodies' are).
- **Sounds**: a fixed pool of voices (say 32 3D players, nearest and loudest kept); a sound is
  made once per item from its WAV bytes (`AudioStreamWAV.load_from_buffer`, after the reader's
  checks: E2).
- **Tracks**: our own small player of value tracks on parts' fields and the fixed methods, sampled
  per frame for the entities in view (what `CbTrackPlayer` does for a character's effects today).
- **`create NAME`** (a reaction's effect, `vfx/NAME.tscn`): a cooked `look` of its own, drawn for
  its seconds like an item.

## 9. Reactions on cooked parts

A sheet's reaction names a node by path (`Model/Sparks`) and a property or method by Godot's name
(`surface_material_override/0:emission_energy_multiplier`, `restart`). Cooked, paths resolve to
part indices when the item loads, and properties and methods to the fixed fields:

| Today (Godot) | Cooked |
|---|---|
| `set PATH PROPERTY VALUE` on any node's any property | a field of the part's kind (`visible`, a material's `emission_energy`, `albedo_color`, a light's `energy`, an emitter's `emitting`, ...); another property is a mistake the cooker and the editor say |
| `call PATH METHOD` | the fixed methods (`restart`, `set_visible`, `play`) |
| `play PATH ANIMATION` | the cooked tracks |
| `create`, `sound`, `shake`, `flash` | as in §8, and the screen's own |

The reactions then run in the presentation's flecs world (the mirror), per entity, from the
compiled sheet: hand-placed `CbReaction` nodes stay for authoring and the Cue Preview, which cook
on the fly. Today's `CbReaction`-per-action nodes under each item instance go.

## 10. HUDs

A HUD is a fixed set of controls per screen, not per player (a scoreboard's rows are only those in
view), so nodes are allowed there; what is refused is Godot building them from a stranger's bytes.
Cooked as a `hud` chunk: each control a kind from a fixed list (`CanvasLayer`, `Control`,
`Label`, `Panel`, `PanelContainer`, `MarginContainer`, `VBox`/`HBoxContainer`, `GridContainer`,
`ProgressBar`, `TextureRect`, and our HUD nodes) with its layout, theme overrides (`StyleBoxFlat`,
`LabelSettings` fields) and fields; our code builds the controls (E6).

**As built (M304)**: chunk kind 9. Its style resources (`StyleBoxFlat`, `LabelSettings`, each a field
list; one shared by several controls once), then its controls (a kind of the list: the plan's and
`CenterContainer`, `ColorRect`, `Node`, our HUD nodes, `CbRules`, `CbPromptLabel`; a name; a parent
before it; its fields). One field list for every control (`kControlFields`, Godot's property names:
layout, anchors and offsets, size flags, minimum size, theme overrides, a label's text and settings,
a range's values, our nodes' fields); fields hold numbers (1 to 4), a text (UTF-8, at most 4 KB),
texts, a style or label settings by index, a node path (climbing no higher than the HUD) or a sheet of
the item. The reader checks each (fuzzed with the sample's HUD). **The cooker** reads every property
a node stores against its class's own default: each that differs is a field of the list, or the HUD
is not cooked and says which (a `Button`, a tooltip, a font, a script: from the pack until M305).
Every `res://ui/*.tscn` of a mod, an item's own HUD and a pickup's prompt (a `CbPromptLabel` scene in
`res://vfx`) is cooked; each is built again at publish and compared with its scene, property by
property. **The game** builds each HUD with our code (`cooked_looks::Build`: a look, or a HUD), its
nodes owned by its root as a scene's. **Measured**: all 20 of the mods' HUD scenes cook (the gun's,
the inventory's 39 controls, the deathmatch's 40, brawl's five skills'), nothing left out; an
unattended playtest shows 26 HUDs, all built from their items' cooked HUDs, none from a pack.

## 11. Delivery and the store

- **The game** fetches what a server names (today: from a folder store, `workshop.gd`,
  `workshop_fetch.gd`): declared size checked before downloading, the hash after, cached by hash.
  Unchanged but for the file being a `.cbitem` and read by the reader, not `load_resource_pack`.
- **The store**: static files by SHA-256 over HTTPS; every version kept; uploads checked by the
  same reader and the budgets before anyone can download. Where it is hosted, and how a modder
  uploads (an account, a key), is E10. Until then: the folder store, and `cb_store` serving a folder
  over HTTP for tests and LAN play.
- **Compressed** (Zstd) once items grow (E9).

## 12. The map

Maps are the base game's today (`godot/maps`, trusted: in its pack) and no mod ships one, so a map
is not a stranger's bytes yet. Cooking the map (statics, lights, environment, lightmaps: the largest
part) is for when a mod can bring one: proposed as its own step after 6b (E11). What 6b keeps
open: the map's visual is a scene the base game loads; nothing in 6b may assume a map is a pack.

## 13. Moving over

Only official items exist (the alpha loads official items only), so the switch is milestone by
milestone, each moving one part of an item from the pack to the cooked file:

1. A `.cbitem` holds the simulation data and sheets, and (until the last milestone) the pack for
   what is not cooked yet: the server reads only the cooked chunks from the first milestone on.
2. Looks, then effects, then reactions, then HUDs leave the pack.
3. The last milestone removes the pack from the item, `load_resource_pack` for items and
   `check_mod`.

Every milestone republishes every mod, and its Godot checks compare each item, cooked, with its
scene as Godot reads it (meshes' arrays, materials' fields, parts' places, sounds' samples); a
playtest compares what is on the screen.

## 14. Milestones, in order

| # | Milestone | What | Done when |
|---|---|---|---|
| **M298** (**done**, 2026-11-29: as built, below the table) | **The format and the reader** | `src/item/`: the `.cbitem` container, the manifest, caps and hashes, mesh, material, part, sound (a WAV, its header checked) and ozz chunks; `cb_item` (dump, check); the fuzz target and a deterministic run in `cb_tests` | a hand-made item of each kind of mistake is refused with why; the fuzzer runs in CI |
| **M299** (**done**, 2026-11-29: as built, below the table) | **Cooked simulation data** | the cooker in the extension writes `.cbitem` with every mod's simulation chunks and sheets (and today's pack inside, for the rest); Publish writes it; the server and the tests read only cooked chunks (no zip folders); `client_item.cfg` names the `.cbitem` | every mod published as `.cbitem`; every test passes reading them |
| **M300** (**done**, 2026-11-29: as built, below the table; its "Done when" changed: see there) | **Item looks cooked** | meshes, materials, parts; `ItemLook` from cooked data; every item drawn through the RenderingServer, the viewer's own and those lying in the world too; the editor's item preview drawn the same way | a bat, held by 255 players, is no node; each shipped item, cooked, compares equal to its scene |
| **M301** (**done**, 2026-11-29: as built, below the table) | **Characters cooked** | a character item's skinned meshes, skeleton, sockets; `CharacterLook` from cooked data; the base game's characters through the same cooker (at export) | the critter and the mannequin drawn from cooked data; the character checks pass |
| **M302** (**done**, 2026-11-29: as built, below the table) | **Effects** | emitters, lights, sounds (the voice pool), tracks, `create` effects cooked; the reaction scenes (`vfx/`) cooked | the sword's sparks, the bat's glow, the guns' muzzle flashes and every shipped sound from cooked items |
| **M303** (split in four, 2026-11-29: below the table; M303 itself **done**) | **Reactions on parts** | reactions from the compiled sheet in the mirror, per entity, on part indices and fixed fields; `CbReaction` nodes only in the editor | an item with reactions is no node in the game (a bat held by 255 players: M300's first aim, moved here); the Cue Preview runs the same code, and the editor's item preview draws the cooked look |
| **M304** (**done**, 2026-11-30: as built, [§10](#10-huds)) | **HUDs cooked** | the `hud` chunk; our code builds the controls | every shipped HUD from cooked data |
| **M305** (split in four, 2026-11-30; M305 to M305.3 **done**) | **No packs** | the pack leaves the item; `load_resource_pack` and `check_mod` go for mod content; players' own restyles are cooked items too; the store check (`cb_store`, the reader and budgets on upload) | no Godot loader sees a mod's bytes; the crowd bench's node count is flat |
| | *As built (M305)*: **the pack leaves the item**: publish cooks the project with no export (`pack_mod.ps1 -NoPack`: imported, baked, checked), and what cannot be cooked stops it, said; the reader refuses a pack chunk; `workshop.gd` reads an item and uses it (`use`: no unpacking, no mounting, no `check_mod`); the cache drops the packs once unpacked. **What the game took from the packs** comes from the items: their item kinds' cfgs, their world reactions' and HUDs' names (`CbItemFile.cooked_files`, `cooked_scenes`), characters' and animation packs' baked files (`cooked_looks::File`), whether a character is there, a map template's prefab (the chest: cooked as a look), icons (the item's cooked look, built), a used sheet (`uses`), a rules node's sheet. **The grapple's rope**: a link look part (kind 9: its motion, scene and socket; the scene a look of the item). **Sounds as samples** (asked by the owner, 2026-11-30): the reader finds the WAV's samples, and Godot is given them as an `AudioStreamWAV`'s data (16 bits as they are, 8 bits made signed, 24 bits and float made 16), never the file: no WAV parser of Godot's sees a mod's bytes. **Split** (each its own step): restyles cooked (M305.1), the store check (M305.2), nodes flat (M305.3) | `check_sound_samples` (each WAV kind as the game plays it); `check_workshop` (an item used, no pack; an old pack refused); every mod published with no pack and nothing left out; an unattended playtest with no pack mounted: every item, reaction, HUD, sound and the rope from the items (0 desyncs, no errors) |
| **M305.1** (**done**) | **Restyles cooked**: a player's own mod published as a cooked item, its looks, HUDs and sounds taking the place of the items' they restyle; `load_resource_pack` and `check_mod` gone from the game | no Godot loader sees any mod's bytes |
| | *As built*: `tools\cook_mod.ps1` (was `pack_mod.ps1`) cooks a player's mod project into `mods\<name>.cbitem`, as publish cooks a server mod's look (publish runs it). The game uses the `.cbitem`s of its mods folders at startup and again after a server's items (`Boot.use_mod`: the item reader, then its looks, HUDs, sounds, sheets and files laid over what is there: the last one used has the last word); a `.zip` is not used and says so. What a restyle can take the place of: an item's or the game's effects, world reactions, sounds, sheets and HUDs (the game's own HUD built from a restyle's first), a prop's or a map template's prefab (built from its cooked look), a character's look. Not yet: the built-in rig's prefabs, a map's scene (said at cook), textures and fonts. `load_resource_pack`, `check_mod` and the pack checks (`check_mod_validator`, `check_pack`) are gone; a HUD keeps unique names (`unique_name_in_owner`, for the game's own HUD's `%Stats`) | `check_restyle` (the example restyle used: its reactions, prop box, spawn effect and sound from its item; a restyle of an item's sheet has the last word, again after the items are used again; a pack and a damaged item refused); the Godot checks cook every player mod's project; an unattended playtest with the example restyle and an old pack in a mods folder (the restyle used, the pack refused; 0 desyncs, no errors) |
| **M305.2** (**done**) | **The store check**: `cb_store`, the reader and the budgets on what is added to a store (a folder until E10) | an item the reader refuses, or over a budget, never reaches a store |
| | *As built*: `item_store.h` (the item library): `StoreRefusal` (the reader, then the budgets against a store's limits: bytes, triangles, vertices, texture bytes, sound, parts; generous for what ships: the largest item is 300 KB, 4284 triangles, 46 parts), `AddToStore` (to `<mod>/<sha256>.cbitem`, the item's own mod, written under a temporary name and renamed; refused: nothing written) and `CheckStore` (every file again: its place, its hash's name, the reader, the limits). `cb_store add` / `check` on the command line; `publish_mod.ps1 -Store DIR` adds through it. Serving a store over HTTP stays with its hosting (E10). **Found on the way**: `publish_mod.ps1` from M305.1 had a tab in its default Godot path (a `\t` an edit script turned into one): publishing without `-Godot` failed; fixed | `cb_tests item_store` (added, refused when damaged or past each limit with nothing written, a store's hand-put files each said); every published item added with `cb_store` and the store checked (20 items, 0 wrong); a limit refuses the example restyle |
| **M305.3** (**done** for the world; the HUD's lists kept as they are) | **Nodes flat**: a character's body and sockets drawn and placed with no node per player (the crowd bench: 6 a player left after M303.3) | the crowd bench's node count is flat from 16 to 1023 players |
| | *As built*: **a person** (`CbPerson`, `cinderbox_person.h`): a player's or a ragdoll's entity, out of the tree like M303.2's stand-ins. The director knows it by its id as before; its sockets are places the pose puts (`PlaceSocket`), not nodes. It goes into the tree, under the director, only while something rides along with it: an item that is a node in a socket (the viewer's own; one whose look is not drawn whole), a scene a reaction makes `attached` to it or to a socket (`at actor attached`, `at actor/RightHand attached`, a stand-in's `at Muzzle attached`); a socket gets its node then, for what goes under it, and no other. Once nothing does it leaves the tree and its sockets' nodes go (`Release`, each frame). The viewer's own player, and a character with effects or tracks of its own (none ships), stay in it. For reactions a person is a part host (`cue_cooked.h`): `actor/RightHand` is where the pose has the hand, node or not; a scene there stays where it was made, and a sound only is heard where the person is (a voice), so neither puts it in the tree. A path may reach a person out of the tree (`cue_paths.cpp`: an entity the client keeps; nothing of a scene's is out of it). The rope's `from` socket and the look shots read a person's place without a node. **Found on the way**: the paths' "nothing outside the world" refused a person out of the tree, so the reactions about players (footsteps, jumps, swings) found no subject: fixed before the measure. It had refused another player's item (a stand-in) the same way since M303.2, outside its kind's own reactions: a world reaction about one finds it now. **Not yet flat**: a HUD list makes a row per entry: the deathmatch scoreboard keeps 6 nodes a player (HBox and 5 labels), and its lists took 19.6 ms a frame at 1023 players (kept as is, the owner, 2026-12-01: a suggested change in ROADMAP's A thousand in one crowd). The world's other growth is capped: props (the server's 256) and the 32 voices | `check_persons` (a scene and a sound where a socket is, the person staying out; attached to it, or to a socket (a node for that socket alone, following it as the pose moves it); only a sound: it stays out; let go once nothing rides along; another's item held in its hand puts its flash under that socket); every Godot check (85); 203 tests; an unattended playtest with bots (no errors or warnings, 0 desyncs, the grapple's ropes from the persons' hips). **The crowd bench** (the same recordings, `-Headless`): the world's nodes 2524 → 226 at 255 players, 9464 → 400 at 1023 (all nodes 4830 → 2532, 16378 → 7312); frames 22.9 → 21.0 ms at 255, 115 → 87 to 97 ms at 1023; the world's nodes 140, 176, 226, 400 at 16, 64, 255, 1023 (props and voices) |
| **M306** (**done**: [HISTORY](HISTORY.md)) | **Inside an item, fuzzed**: sheets, expressions, motions, state machines, characters, item bodies and ozz archives under libFuzzer; names nobody declares refused by `cb_sheet check` and the cook | the 2026-12-01 re-check's crash and `frag.pusj` refused; the fuzz job runs both targets |
| **M307** (**done**: [HISTORY](HISTORY.md)) | **Effects drawn**: what a reaction creates drawn from its look, no node | the godot checks count no node for an effect; 500 at once add none |
| **M308** (**done**: [HISTORY](HISTORY.md)) | **Effects that play by themselves**: an `AnimationPlayer`'s autoplay cooked; nesting 64 exactly; CI's fuzz corpora kept | an effect fades its light by itself, drawn |

**M298 as built** (2026-11-29):

| Planned | Built |
|---|---|
| `src/item/`: the container, the manifest, caps and hashes | `item_format.h` says the layout byte by byte: `CBIT`, the format version, the manifest (the engine version it was cooked for, the mod's name, each chunk's kind, name, size and SHA-256, the names it reads, the budgets), then the chunks back to back. Sizes are checked before bytes, each chunk's hash before its kind's checks, the budgets against what the chunks hold. SHA-256 moved here from `src/server` (the workshop checks use the same) |
| mesh, material, part, sound and ozz chunks | **mesh**: surfaces of positions and what each vertex carries (normals, tangents, two UVs, colours, four bones and weights), indices, a box; counts capped, floats finite and in range, indices below the vertices, bones below the mesh's, the box holding the positions. **material**: Godot's `StandardMaterial3D`, a fixed list of 19 fields (E4), each once, in its range; a texture field is refused until there are textures (E3). **look** (the parts): node, mesh and bone parts (E7: emitters, lights and sounds come with M302), a parent before its child, names a path can use (once per parent), a mesh part's mesh and materials chunks of those kinds, no more materials than surfaces. **sound**: a WAV whose header is read first (PCM 8, 16 or 24 bits or 32-bit float, mono or stereo, 4000 to 96000 Hz, 60 s at most, whole frames: E2). **simcfg** and **sheet**: UTF-8 text, the paths of the project (a sheet's `res://`, nothing that climbs). **ozz**: ozz's archive tag (a skeleton or a clip); its whole load stays where it is today, the server's and the game's, until M299 moves them onto cooked chunks |
| `cb_item` (dump, check) | `cb_item check FILE...` (ok, or why it is refused; exit code 1), `dump FILE`, and `sample DIR [FILE.ozz]`: items made in code, one chunk of every kind (the fuzzer's corpus) |
| the fuzz target and a deterministic run | `cb_item_fuzz` (libFuzzer, `-DCB_FUZZ=ON`): what reads writes back the same, or it traps; CI's `fuzz-item` job (sanitizers workflow, Linux clang, address and undefined sanitizers) runs it four minutes on the sample corpus and keeps what it finds. `cb_tests item_mutations`: 20,000 items damaged at random, half as bytes, half as chunks whose hashes are made right; each read (and written back the same) or refused with why, on every platform |
| Done when | `cb_tests item_format`: the sample (with a real ozz clip) reads back to what it was made of, byte for byte; 37 hand-made mistakes, each refused with what it says |

**M299 as built** (2026-11-29):

| Planned | Built |
|---|---|
| the cooker in the extension writes `.cbitem` with every mod's simulation chunks and sheets | `src/item/item_cook.h` (plain C++): `CookFolder` takes a client project's `items/*.cfg`, `motions/*.cfg`, `anim/<pack>/` and `characters/<name>/` (`anim.cfg`, `graph.cfg`, `hitboxes.cfg`, `.ozz`) and every `.cbsheet` (not under `bin/`, `starters/`, `placeholder/` or a dot folder: `res://PATH`), by their paths; `Cook` writes the item and reads it back with the reader. Exactly what each mod's pack carried of them (compared for all 20 projects). The extension's `CbItemFile.cook` runs it with the pack added |
| (and today's pack inside, for the rest) | a new chunk kind, **pack** (`pack.zip`, one an item, a zip whose end record reaches the chunk's end): Godot's export, unchanged, so the game reads what it read before. The game opens an item with `CbItemFile` (the reader first), writes the pack to `user://cache/packs/<mod>/<sha256>.zip` (a name of its own process's first, then renamed: a playtest's two games unpacked the same pack at once and one read half of it) and mounts that, after `check_mod`, as it mounted the whole item before |
| Publish writes it | `publish_mod.ps1`: `pack_mod.ps1` as before, then `cook_item.gd` (headless, in the game's project), then the hash of the cooked file names the item: `<workshop>/<mod>/<sha256>.cbitem` |
| the server and the tests read only cooked chunks (no zip folders) | `character_item.h`: a workshop item is read once (`LoadWorkshopItem`: its hash, then the reader) and everything the server reads comes from its chunks (characters, animation packs, item bodies, motions, look items, sheets, what a republish changes); miniz is gone from it. No folder reader is left but the base game's own characters (`LoadCharacterFolder`: ours, next to `cb_server`). The tests and the editor's names cook a mod's project in memory (`CookFolderItem`) and read that |
| `client_item.cfg` names the `.cbitem` | its hash is the cooked file's, and it says where it is kept |
| Done when: every mod published as `.cbitem`; every test passes reading them | 20 projects published (`cb_item check`: each read; every simulation file and sheet the same bytes as the repo's, nothing else); 202 tests; 59 Godot checks; two unattended playtests (both games load every item, 0 desyncs) |

**Dropped or changed, and why:**
- **One `modItem` option for the server instead of its six readers**: it would load animation packs
  in tests that run without them today (the rifle's pack is local only), changing what they test.
  The six readers stay; each reads from a cooked item.
- **The names an item reads** (the manifest's list) stay empty: they are the sheets' and the scenes'
  names, which the cooker does not compile yet; publishing still checks them (`check_names.gd`).
- **Sizes**: an item is two to three times its pack (gun 201 KB, the pack in it 88 KB): the
  simulation's files are in both, and the ozz clips are not compressed (E9: no compression yet). It
  shrinks as the looks leave the pack (M300 on) and the pack itself goes (M305).

**M300 as built** (2026-11-29):

| Planned | Built |
|---|---|
| meshes, materials, parts | `src/godot/look_cook.h`: Publish (`cook_item.gd`, now run in the mod's project) cooks each scene an `items/<kind>.cfg` names: a `MeshInstance3D`'s mesh (any `Mesh`: a `BoxMesh` as its arrays), its surfaces' materials (`material_override`, then the surface's override, then the mesh's own; a `StandardMaterial3D`'s fields of the list, every other property checked to be a fresh material's), the scene's `Node3D`, `Marker3D`, `BoneAttachment3D` and mesh nodes as parts with their names, places, visibility, shadows and layers; each mesh and material once an item. What a look cannot hold yet is said by path (particles, an animation, reactions, a script, a material overlay); a look with nothing left out is **complete**. The look chunk now says that, and where a hand carries the item |
| each shipped item, cooked, compares equal to its scene | every cook builds each look as the game draws it and compares it with its scene: each mesh's arrays (positions exactly; normals and tangents to 0.002, as Godot packs them), each material's fields, each part's place, shadow and layers, and (a complete look) that nothing the scene shows is missing. A difference fails the cook. The Godot checks cook every project (`cook-*`, 20 more checks). All 16 shipped items' looks compare equal; 12 are complete (brawl's six skills, the cannon and its ball, the boots, both grenades, the hook); the pistol, the rifle, the bat and the sword are not (reactions, particles, an animation) |
| `ItemLook` from cooked data | `ItemLook::FromCooked`: an `ArrayMesh` from the arrays, a `StandardMaterial3D` from the fields, made by our code once an item; nothing of the scene is loaded. `FromScene` cooks a scene in memory first: one way to draw an item. The game keeps each opened item's looks by their scenes' paths (`CbItemFile.add_looks`), but the scenes a player's own mod replaces (those stay drawn from the restyle until M305) |
| every item drawn through the RenderingServer, the viewer's own and those lying in the world too | an item with a complete look is **one node** (`CbDrawnItem`) wherever it is a node: lying in the world, in the viewer's hands (the first-person view's layer, its shadow a second drawing of the look) and holsters. The node is what reactions and prompts find; its meshes are RenderingServer instances where it is. Another player's such item is no node at all, as since M260. An item whose look is not complete keeps its scene until M302 and M303 |
| the editor's item preview drawn the same way | **moved to M303**: the preview runs the item's reactions and cues on a copy of its nodes (the swing's sparks, the shot's flash), which is M303's work |
| Done when: a bat, held by 255 players, is no node | **moved to M303**: the bat's sheet sets a material field on its barrel, plays an animation and restarts its sparks: effects (M302) and reactions on parts (M303). M300's: every item that only looks is drawn from its cooked look, one node or none; each shipped look compares equal to its scene |

Measured (an unattended playtest, two games): 9 items drawn from their looks in each game, as one node each (a grenade's scene was 7 nodes, a brawl skill's 4, the boots' 6); 0 desyncs. A look is not checked on a screen here (the checks run headless): the owner's playtest is that.

**M301 as built** (2026-11-29):

| Planned | Built |
|---|---|
| a character item's skinned meshes, skeleton, sockets | the look chunk can be a character's: how the `CinderboxSkeleton` drives it (retargeted or exact, the slot colour, the body colour, bone boxes for the placeholder rig), the pose's frame, the `Skeleton3D`'s bones (name, parent, rest, pose; none below itself), mesh parts skinned to it (each bind's bone and bind pose; the mesh's bones no more than its binds), bone attachments, and `CbSocket`s (a new part kind). Meshes carry four bones and weights a vertex (8 weights are said, not cooked). Publish cooks every `characters/<name>/character.tscn` (and `ragdoll.tscn`) whose folder the project baked, with the animation set the item carries |
| `CharacterLook` from cooked data | `CharacterLook::FromCooked`: bones and their global rests, the joints driven onto them by name (shared with the scene's reading now: `BindBones`), meshes as `ArrayMesh`es, rigid on an attachment's bone or in the root's frame, sockets (the hands and the head made when there are none), the placeholder's boxes. Every cook compares it with what the scene's nodes make (`CharacterLook::Compare`: bones, joint mapping, rests' bridge, meshes' arrays with bones and weights, binds and bind poses, places, materials, sockets, the driver's settings); a difference fails the cook. The game draws a character item from its cooked look (`LookOf`: the scene is not even loaded) |
| the base game's characters through the same cooker (at export) | **in memory, not at export**: the game's own characters are cooked when first drawn (`CharacterLook::FromScene`: the same cooker and drawing, and the nodes' reading when something is left out). The base game is ours and in its pack; cooking it at export would add a file to keep in step with each scene, for one scene instantiation a character saved |
| Done when: the critter and the mannequin drawn from cooked data; the character checks pass | the critter's published item: 16 rigid meshes on 13 bones, 36 parts, complete, equal to its scene; the mannequin and the UAL mannequin (a developer's own) cooked complete and equal (`check_look.gd`, `CbCharacter.check_cooked_look()`); an unattended playtest as the critter draws it from its item (the game says so in its log); 202 tests, 79 Godot checks |

What is left out until M302: a character's effects (particles, lights, sounds) and its animations'
tracks into them or into its items: such a character is drawn from its scene's nodes. None of the
shipped ones has any.

**M302 as built** (2026-11-29):

| Planned | Built |
|---|---|
| emitters, lights, tracks | new part kinds: **emitter** (a `GPUParticles3D`: a fixed list of its and its `ParticleProcessMaterial`'s fields, its colour ramp and scale curve as points, its draw pass's mesh and material), **light** (`OmniLight3D`, `SpotLight3D`: a fixed list), **rules** (a `CbRules`: its sheet, a sheet chunk of the item), **player** (an `AnimationPlayer`: its animations' value tracks on a fixed list of properties: `visible`, `emitting`, `position`, `rotation`, `scale`, `light_energy`, `light_color`). Materials gain `blend_mode` and the particle frames; a mesh part can own its materials (a scene's material local to it: one bat glows, not every bat). The field lists are one mechanism now (material, emitter, light), Godot's own property names; what else a node or resource has set is said, and its look is not complete |
| sounds (the voice pool) | every `.wav` a project imports as it is (no loop, trim or change) is a sound chunk; the game plays it as `AudioStreamWAV.load_from_buffer` of the checked WAV (E2), its samples (the import's lossy QOA is not copied). **The voice pool is not built**: a reaction's sound is still a node of its own, as before; the pool comes with M303, when reactions leave nodes |
| `create` effects cooked; the reaction scenes (`vfx/`) cooked | Publish cooks every `res://vfx/*.tscn`; a reaction's `create NAME`, the world's `reactions_*.tscn` (`presentation.gd`) and an item that does more than look (the bat, the sword, the pistol) are **nodes our code builds from the cooked look** (`BuildScene`): no Godot loader reads them. A look still has its nodes until reactions run on parts (M303); a look that only looks is drawn as before (M300). A `CbRules` node reads its sheet from the item. Every cook builds each complete look and compares it with its scene, part by part (places, meshes' arrays, materials, emitters' fields, ramps, curves and draw passes, lights, sheets, animations' keys) |
| Done when: the sword's sparks, the bat's glow, the guns' muzzle flashes and every shipped sound from cooked items | the bat (its flames, sparks, `slash` animation and its own glowing barrel), the sword's sparks, the pistol and its muzzle flash (`create muzzle_flash`: particles and a light), every other effect scene and every world reactions scene but two, and all 22 shipped sounds come from cooked items; an unattended playtest says so in its log ("built from its item's cooked look", "played from its item's cooked sound"). **Not yet: the rifle**: its scene has eight hand-placed `CbReaction` nodes, which M303 replaces with reactions from its sheet (its `create rifle_flash` builds the flash from the cooked look already) |

Still from the pack after M302: the rifle's scene (its `CbReaction` nodes, M303), the pickup prompts (`CbPromptLabel`, a HUD node: M304) and the grapple's world reactions (its rope is a `CbLinkLook`: M303); a character's effects and tracks (none shipped); a sound imported with a loop, a trim or a change (none shipped). The game's own effects and sounds (`godot/vfx`, `godot/assets`) are ours and stay in its pack.

**M303, split** (2026-11-29). Reactions today are `CbReaction` nodes the director runs, each acting
on nodes by path (a property set, a method called, an animation played, a scene made where a node
is). "No node" needs each of those to act on a drawn look's parts instead, and the reactions
themselves to run without nodes: too much for one step to stay checked. Four steps, each checked and
merged (five: the previews split from M303.3 when it was started, 2026-11-29):

| Step | What | Done when |
|---|---|---|
| **M303** (**done**) | **Drawn looks act**: a `DrawnItem` draws a cooked look whole (its emitters and lights too: Godot's own objects for their resources, out of any tree, drawn by instances of ours), and does what a reaction does to parts, by path: a part shown or hidden, moved, an emitter on or started again, a light's energy and colour, a mesh's material field (its own copy: one bat glows); a player's animations played by our own player of value tracks | `check_drawn_look.gd`: a look drawn and the same look built as nodes, given the same steps (an animation played and moved on, a field set, sparks started again, a part hidden), are the same after each (shown, place, emitting, light, glow) |
| **M303.1** (**done**) | **Reactions on drawn parts**: a reaction's target, place and "attached" find a drawn look's part when the item is a `CbDrawnItem`; every item with a complete look is one node and its rules (the bat: 11 nodes to 5) | the bat, the sword and the pistol play their reactions as a `CbDrawnItem`; the reaction checks pass on drawn looks |
| | *As built*: a reaction's target, animation player, place and "attached" parent that name no node find a part of the nearest node on the path that draws a look (`PartHost`, `cue_cooked.h`: `CbDrawnItem` is one): a property set and put back when a "while" ends (on its own copy of a material), a method called (`restart`, `show`, `hide`, `set_visible`), an animation played and stopped, a scene made at a part's place or under the item where the part is. An item whose look is complete is one `CbDrawnItem` and a `CbRules` node for each of its rules parts (their reactions under it, as before): the bat, the sword and the pistol were their scenes' nodes. Not yet: a "while"'s blend over time on a part (it sets at once), a prediction's take-back of a part's property | `check_drawn_reactions.gd`: a drawn item glows while hot and stops, plays its animation on a swing (its flames on, then off when it ends), makes a scene at its muzzle under it, hides its model; with nothing under it but its rules' node; an unattended playtest draws 18 items as one node each (9 before) |
| **M303.2** (**done**) | **Reactions without nodes**: the reaction's runner taken out of `CbReaction` (plain C++ on the rules a sheet compiles to), run per entity by the client for another player's items, which are then no node; the voice pool (a fixed set of 3D voices, the nearest and loudest kept) | a bat, held by 255 players, is no node; the crowd bench's node count is flat |
| | *As built*: **one set of reactions a kind, run for each item of it**. Another player's item whose look is complete is a **stand-in**: a `CbDrawnItem` made out of the tree (no notifications, no processing; the client places it and moves its animations on), its entity's kind, id and state as a node's. Its kind's rules are made once, as `CbRules` nodes under a **kind host** (a node under the director marked `cue_host`, not an entity), and the director runs each reaction under a host for each of the host's stand-ins in turn (`SelfScope`, `cue_paths.h`): "^" and plain paths are the stand-in, "^^" its holder; a cue runs only for the stand-ins it is at or whose holder it is at; a "while" keeps its state for each (`CbReaction`'s `Run`, forgotten with the stand-in: what it made goes too); an item put away still does not hear its holder's cues; "attached" goes under the socket that holds it. **The voice pool**: every reaction's sound plays on one of 32 3D voices under the director, where it was made (it does not follow what made it); all busy, the farthest from the camera makes way for a nearer one; a guess taken back stops its own play only. **Changed from the plan**: the runner stays in `CbReaction` for now (its nodes are one set a kind, so the count no longer grows with players); taking it out is M303.3's, with the viewer's own items and the world's reactions, which need it too. **Not yet flat**: each character's body and its sockets are nodes (6 a player); the rifle is 18 (its hand-placed reactions: M303.3) | `check_drawn_reactions.gd`: three stand-ins of one kind host (two held by one player, one put away, one by another): the one whose state says hot glows, a swing plays on the one it is at, a flash goes under what holds it, the holder's cue hides its item (not the one put away, nor another's), a stand-in gone is acted for no more; the flash's sound is on a voice. The crowd bench with every player holding a bat (`-StarterPack`): the world's nodes 811 at 64 players, 1957 at 255 (3475 with the bats as nodes); meshes, reactions and rules the same at both; its frames a little shorter than with the bats as nodes. An unattended playtest: 6 stand-ins, 0 desyncs |
| **M303.3** (**done**) | **Everything on it**: the rifle's hand-placed reactions as its sheet; the reaction's runner taken out of `CbReaction` (from M303.2: plain C++ on the rules a sheet compiles to, the stand-ins' entities with it); the viewer's own items and the world's reactions on the same runner; `CbReaction` nodes only in the editor; ~~the Cue Preview and the item preview run the same code and draw the cooked look~~ (M303.4) | no `CbReaction` in the game; ~~the previews show what the game shows~~ (M303.4) |
| | *As built*: **the runner** (`Reaction`, `cue_runner.h`): a reaction's settings (one list, `CB_REACTION_SETTINGS`: a node's properties and a sheet's words) and all it does, no node. A sheet's rules are runners its `CbRules` node holds (their plain paths from it: `../Barrel`), attached to the director it is under while in the tree; a `CbReaction` placed by hand holds one too (the editor's, checks'). The director keeps them by id (a guess's `Started` names its runner; a delay is the director's timer). Every reaction in the game is a sheet's: the viewer's own items, other players' (their kind's host), the world's reactions, characters'. **CbReaction only in the editor**: the guard refuses a scene with one outside it ("a reaction placed by hand is the editor's"), and the editor's favorites offer `CbRules` in its place. **The rifle**: its eight hand-placed reactions are its sheet's lines (its files are local: licensed, git-ignored); its look is complete now, drawn as one node or a stand-in. **The SDK's starters**: the item's reaction and prediction and the world reactions are sheets (`item.cbsheet`, `reactions.cbsheet`, copied by `sdk.ps1 -New`). The Cue Preview finds a sheet's reactions too (its cue and state names from them). **Changed from the plan**: the previews drawing the cooked look are **M303.4** (their checks draw pictures of what is in the hand: a step of their own); the stand-ins stay objects out of the tree (they cost nothing a frame; entities that are not nodes need cue paths and conditions on something else: the presentation client's) | the playtest and the crowd bench count no `CbReaction` node; `check_rules` (a sheet's reactions are no nodes; their settings, `get_reactions`), `check_guard` (a hand-placed reaction refused in the game, a sheet accepted); every reaction check passes on the runner. The crowd bench (rifles, 255 players): the world's nodes 2530 (7871 at M303.2) |
| **M303.4** (**done**) | **The previews on it**: the Cue Preview and the item preview draw the cooked look (the edited scene cooked in memory, `CbItemFile.drawn_item`'s path) and run its sheet as the game does | the previews show what the game shows: `check_item_preview` draws the cooked look in the hand |
| | *As built*: one way to make a drawn item (`MakeDrawnItem`: its look, a `CbRules` node a rules part, its grip) and one in-memory cook (`LookOfScene`: cooked as publish cooks, read back by the reader), shared by the game, both previews and the checks (`cooked_looks::DrawnFromScene` for the cue library). The item preview's hand and the Cue Preview's held item are the edited scene cooked and drawn (2 to 3 ms a cook, twice a second); a scene whose look does not cook whole is copied, and says why. **Found on the way** (the previews' pictures against main's): a drawn emitter in world space (the bat's flames) emitted where the item was first drawn, not where it is: it was drawn by a second instance of Godot's particles, and Godot's renderer takes an emitter's emission place from every instance of it (the holder's, at the origin, won). Drawn now by the holder's own instance (in the game too: other players' bats). **Not yet**: the Cue Preview has no check of its own (an editor-only panel; it calls the same function the item preview's check runs); a world reactions scene is still copied there (it has no look to draw); the gun project's preview check hangs at exit (as on main: after its picture and result) | `check_item_preview` (the bat, the sword, the pistol, the rifle; in first person; a swing, a shot): the hand holds the cooked look, one node and its rules, with as many meshes as the item; the pictures match main's, the flames on the bat in the hand |

## 15. Decisions for the owner

| # | Question | Options | Leaning |
|---|---|---|---|
| E1 | The item's shape | one `.cbitem` file / loose files named by hash with a manifest | **decided (the owner, 2026-11-27): one file** (one download, one hash to name, one place for caps); the store may serve chunks alone later |
| E2 | Sounds | PCM (16-bit, as today's WAVs, bigger) / Ogg Vorbis (smaller, a decoder to fuzz: stb_vorbis) / both | **decided (the owner, 2026-11-27): WAV, for now**: an item carries its sounds as `.wav` files; since M305 our reader reads them and Godot is given their samples (no Godot loader sees them). PCM chunks read by our own reader stay an option ([ROADMAP leftovers](../ROADMAP.md#leftovers-by-area), Sounds, optional) |
| E3 | Texture formats | desktop blocks (BC1, BC3, BC4, BC5, BC7) / those and mobile (ETC2, ASTC) | **desktop only** (no mobile build planned); no mod has a texture yet |
| E4 | Materials | a `StandardMaterial3D` field list now, our own shipped shaders later / our shaders now | **decided (the owner, 2026-11-29): the field list now** (Godot's own `StandardMaterial3D`, built by our code from the cooked fields; our own shipped shaders after). Why not a material's own file (`.tres`, `.res`): Godot's resource loader reads any class a file names, with a `script` on it or a shader (code), and is not ours to fuzz; the fields it would end up with are the same |
| E5 | Particles | `GPUParticles3D` cooked as emitter fields / our own particle system | **cooked fields** on Godot's particles (its shader is ours to trust) |
| E6 | HUDs | a fixed list of controls our code builds / Godot scenes behind today's guard until a later step | **the fixed list** (the controls the mods use are few, [§2](#2-where-it-stands)) |
| E7 | What an item's animation may move | parts' fixed fields and methods / any property | **decided (the owner, 2026-11-29): the fixed fields**: what is not one is said by the editor |
| E8 | Fuzzing | libFuzzer job in CI and a deterministic run in `cb_tests` / only the deterministic run | **decided (the owner, 2026-11-27): both** (the job on Linux clang, a few minutes; the run everywhere) |
| E9 | Compression | none now / Zstd now | **decided (the owner, 2026-11-27): none now** (items are 1.5 to 210 KB); Zstd with the store |
| E10 | The store's hosting and uploads | a CDN and an upload service now / the folder store and a LAN `cb_store` now, hosting with launch | **later**, with how players find servers (undecided, 2026-11-17) |
| E11 | The map | in 6b / its own step when a mod can bring a map | **its own step** ([§12](#12-the-map)) |
| E12 | Who builds | | **decided (the owner, 2026-11-29): Claude**, as steps 6 and 6.5 |

## 16. Risks

| Risk | Answer |
|---|---|
| A look changes when cooked (a material field missed) | the per-item compare in the Godot checks; a playtest after each looks milestone; the editor's preview draws the cooked look, so a modder sees what players will |
| The fixed lists are too small for a modder | the editor says what is not cooked on the node; a kind or a field is added in a milestone, with the reader's check |
| The reader has a hole | fuzzed in CI; small; no Godot types; sizes before bytes; the store and the game run the same one |
| The step is long (eight milestones) | M298 and M299 change nothing a player sees; M300 alone removes most nodes (held items); the owner can stop after M302 and keep packs for HUDs behind the guard |
| Godot's RenderingServer particles or lights behave differently from nodes | the same server draws both; the compare says |
