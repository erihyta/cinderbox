# Client mod projects

These are **client** mods (restyles): cosmetic mods for the Godot client that players install
themselves. The game's rules are server mods, compiled into `cb_server`, and each server mod's own
look is a workshop item (`server_mods/<mod>/client/`, see [Workshop items](../docs/server-mods.md#workshop-items)).
A client mod is used after both, so it can restyle the base game and any item, but never change what
the rules do.

Each folder here is a small Godot project, cooked into a client mod with
`tools\cook_mod.ps1 -Project mods_src\<name>`. The result is `mods\<name>.cbitem`: a cooked item
(step 6b, M305.1), like a workshop item. The game reads it with its own item reader and builds what
it holds with its own code; no Godot loader or parser sees it. (Until M305.1 a client mod was a
Godot pack, `.zip`: the game no longer loads one, and says so.)

A mod works by having a scene, a sheet or a sound at the same `res://` path as one of the game
(`godot/`) or of an item: the game uses the mod's instead. New ones can go in the same folders.

## What a mod can hold

What cooks (the cook compares each with its scene, and stops at what it cannot cook, saying what):
- **looks** (`prefabs/`, `vfx/`, and a character in `characters/<name>/`): meshes with
  `StandardMaterial3D` materials, `GPUParticles3D` effects, lights, `AnimationPlayer` value tracks,
  a rules sheet (`CbRules`), markers and nodes;
- **HUDs** (`ui/`): the controls of a fixed list, their styles (`StyleBoxFlat`) and text settings
  (`LabelSettings`), and the [HUD nodes](../docs/looks.md#hud-nodes);
- **sounds** (`.wav`: PCM of 8, 16 or 24 bits, or float; mono or stereo; imported as they are);
- **sheets** (`.cbsheet`).

Not yet: textures and fonts (no mod uses one), shaders (never: materials are a fixed list), a map's
scene (`maps/`: a step of its own), the built-in rig's `prefabs/player.tscn` and `ragdoll.tscn`. A
script, or a node or property outside the lists, stops the cook.

## Files the game looks up

| Path | Used for | Notes |
|---|---|---|
| `characters/<name>/character.tscn` | each body of a server's character (the mannequin, a character item) | The character's own scene, with its baked files beside it ([characters.md](../docs/characters.md)). A mod that replaces it changes what its player sees, not the server's hit tests. `ragdoll.tscn` beside it, if there is one, is its ragdoll. |
| `prefabs/player.tscn` | a player on a server with no character (the built-in rig, `--character none`) | The root sits at the feet and faces +Z. It contains a `CinderboxSkeleton`, which poses it from the simulation (bone boxes, or a `Skeleton3D` with humanoid-profile bone names, with `use_slot_color` for the player's colour). |
| `prefabs/prop_box.tscn` | box props | Unit cube (1×1×1). The node is scaled to the prop's size. |
| `prefabs/prop_sphere.tscn` | sphere props | Unit-diameter sphere, scaled like the box. |
| `prefabs/static_box.tscn` | level geometry | Unit cube, scaled to each wall, ramp, step or platform. |
| `prefabs/<visual>.tscn` | entities from a map template | A template names the prefab it draws as. Unit-sized like the others: the client scales it to the shape the template authored. |
| `prefabs/ragdoll.tscn` | the built-in rig's ragdolls (optional) | Posed like a player; without it the player prefab is used. It needs a `CinderboxSkeleton` to be posed. |
| `vfx/reactions*.tscn` | what plays on which event | A scene with a rules sheet (`CbRules`): scenes, sounds, camera shake and screen flashes, on the game's events and the server mods' (see [Looks](../docs/looks.md)). Every scene matching this name is used, so ship `vfx/reactions_<yourmod>.tscn` and your effects are added to the game's instead of replacing them. |
| `vfx/reactions_gun.tscn`, `ui/hud_gun.tscn`, `ui/pistol_hud.tscn`, `prefabs/pistol.tscn`, `vfx/muzzle_flash.tscn`, `vfx/tracer.tscn`, `vfx/bullet_spark.tscn`, `vfx/hit_puff.tscn` | the pistol's look | These come with the pistol's workshop item; a client mod can override any of them at the same path, because player mods are used after items. The tracer is one metre long along -Z; a beam reaction stretches it. |
| `assets/...` | sounds and other shared files | A reaction can name any stream your mod ships, for example `res://assets/sfx/<yours>.wav`. |
| `vfx/prop_spawn.tscn`, `vfx/prop_destroy.tscn` | prop spawned / removed | One-shot effects the game's own reactions play. Every `GPUParticles3D` in the scene is restarted; the node is freed after its lifetime. |
| `vfx/jump.tscn`, `vfx/land.tscn` | a player jumps / lands | Placed at the player's feet. |
| `ui/hud.tscn` | the game's HUD | Any `Control` tree. Optional nodes with unique names `%Stats`, `%Banner` and `%Help` are filled by the game. (The player's name is typed in the menu, `ui/menu.tscn`.) |
| `ui/hud_<mod>.tscn` | a mod's HUD | Laid over the game's HUD. Build it from ordinary controls plus the [HUD nodes](../docs/looks.md#hud-nodes) (`CbFieldLabel`, `CbFieldBinding`, `CbList` for a scoreboard or a kill feed, `CbKey`, `CbClick`), which read the server mods' fields and events by name. |
| `maps/<name>.tscn` | the level's visuals | The scene the server's map was baked from, named after it. Not cooked yet (a step of its own): a mod's is said and left out. |

Prop prefabs whose root has the metadata `tint_by_net_id = true` get a per-prop color from the game.
Leave it out to keep your own material. (A cooked look carries no metadata: a mod's prop prefab
keeps its own material.)

Prefabs are purely visual. Collision, movement and timing come from the simulation, so physics
bodies in a prefab are not used for gameplay. Jolt bodies may still be used for debris and similar
effects that only exist on one client.

A map mod replaces only how a level looks. The collision comes from the baked map the server sends,
so moving a wall in a map mod moves the picture and not the wall: players still collide with the
server's geometry. Changing a level for real means baking a new map and running a server on it (see
[Maps](../docs/maps.md)).

## Authoring Cinderbox resources

Rules sheets, HUD nodes (and any other Cinderbox type) need the game's viewer extension present
while the mod project is open and while it is cooked. `tools\cook_mod.ps1` copies
`cinderbox.gdextension` and the viewer library (`godot\bin\libcinderbox.*`, never the peer) into
the mod project for you (the build does too, into every project here); to edit in the editor, open
the project after that. They are developer files: nothing of them is in the cooked item.

## example_neon

This mod replaces the prop spawn effect with a magenta burst, gives box props a glowing cyan
material, and adds three reactions of its own (`vfx/reactions_neon.cbsheet`, a rules sheet in `vfx/reactions_neon.tscn`): a landing puff and
blip only the local player gets, using a sound the mod ships itself; a burst when a `heavy_crate`
is destroyed; and a magenta screen flash when the local player spawns something.
