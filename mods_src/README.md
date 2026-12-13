# Client mod projects

These are **client** mods (restyles): cosmetic mods for the Godot client that players install
themselves. The game's rules are server mods, compiled into `cb_server`, and each server mod's own
look is a package (`server_mods/<mod>/client/`, see [Packages](../docs/server-mods.md#packages)).
A client mod is used after both, so it can restyle the base game and any item, but never change what
the rules do.

Each folder here is a small Godot project, cooked into a client mod with
`tools\cook_mod.ps1 -Project mods_src\<name>`. The result is `mods\<name>.cbpackage`: a package
(step 6b, M305.1), like a server mod's look. The game reads it with its own package reader and builds what
it holds with its own code; no Godot loader or parser sees it. (Until M305.1 a client mod was a
Godot pack, `.zip`: the game no longer loads one, and says so.)

A mod replaces a scene, a sheet or a sound of the game (`godot/`) or of a server mod by having its own
in `restyles/`, at the path the game has it. What it adds is in folders like
[every mod's](../docs/server-mods.md#a-mods-project):

| Folder | Holds |
|---|---|
| `restyles/` | what replaces the game's own: `restyles/prefabs/prop_box.tscn`, `restyles/vfx/jump.tscn` |
| `restyles/mods/<mod>/` | what replaces a server mod's: `restyles/mods/gun/scenes/prefabs/pistol.tscn` |
| `scenes/`, `rules/`, `assets/` | what is new: world reactions, a HUD, their sheets and sounds |

## What a mod can hold

What cooks (the cook compares each with its scene, and stops at what it cannot cook, saying what):
- **looks** (props, items, effects, a character): meshes with
  `StandardMaterial3D` materials, `GPUParticles3D` effects, lights, `AnimationPlayer` value tracks,
  a rules sheet (`CbRules`), markers and nodes;
- **HUDs**: every node and property of the scene, its pictures with them; the game shows the
  [kinds it approves](../docs/looks.md#hud-nodes) and publishing says what it does not;
- **sounds** (`.wav`: PCM of 8, 16 or 24 bits, or float; mono or stereo; imported as they are);
- **sheets** (`.cbsheet`).

Not yet: textures on materials (a HUD's pictures are), fonts, shaders, a map's
scene (`restyles/maps/`: a step of its own), the built-in rig's `prefabs/player.tscn` and `ragdoll.tscn`. A
script, or a node or property of a look outside the lists, stops the cook.

## Files the game looks up

The paths are the game's: a restyle of one is at `restyles/` and that path.

| Path | Used for | Notes |
|---|---|---|
| a character (the mannequin, a character package) | each body of a server's character | Not by a path: a scene under `scenes/` whose root is a `CbCharacter` of that name ([characters.md](../docs/characters.md)). It changes what its player sees, not the server's hit tests. `<name>_ragdoll.tscn` beside it, if there is one, is its ragdoll. |
| `prefabs/player.tscn` | a player on a server with no character (the built-in rig, `--character none`) | The root sits at the feet and faces +Z. It contains a `CinderboxSkeleton`, which poses it from the simulation (bone boxes, or a `Skeleton3D` with humanoid-profile bone names, with `use_slot_color` for the player's colour). |
| `prefabs/prop_box.tscn` | box props | Unit cube (1×1×1). The node is scaled to the prop's size. |
| `prefabs/prop_sphere.tscn` | sphere props | Unit-diameter sphere, scaled like the box. |
| `prefabs/static_box.tscn` | level geometry | Unit cube, scaled to each wall, ramp, step or platform. |
| `prefabs/<visual>.tscn` | entities from a map template | A template names the prefab it draws as. Unit-sized like the others: the client scales it to the shape the template authored. |
| `prefabs/ragdoll.tscn` | the built-in rig's ragdolls (optional) | Posed like a player; without it the player prefab is used. It needs a `CinderboxSkeleton` to be posed. |
| any scene named `reactions*.tscn` | what plays on which event | A scene with a rules sheet (`CbRules`): scenes, sounds, camera shake and screen flashes, on the game's events and the server mods' (see [Looks](../docs/looks.md)). Every scene of this name is used, so ship `scenes/vfx/reactions_<yourmod>.tscn` and your effects are added to the game's instead of replacing them. |
| under `mods/gun/scenes/`: `vfx/reactions_gun.tscn`, `ui/hud_gun.tscn`, `ui/pistol_hud.tscn`, `prefabs/pistol.tscn`, `vfx/muzzle_flash.tscn`, `vfx/tracer.tscn`, `vfx/bullet_spark.tscn`, `vfx/hit_puff.tscn` | the pistol's look | These come with the gun mod's package; a client mod can override any of them, because player mods are used after the server's. The tracer is one metre long along -Z; a beam reaction stretches it. |
| `assets/sfx/NAME.wav` | sounds and other shared files | A reaction can name any stream your mod ships, for example `res://assets/sfx/<yours>.wav`. |
| `vfx/prop_spawn.tscn`, `vfx/prop_destroy.tscn` | prop spawned / removed | One-shot effects the game's own reactions play. Every `GPUParticles3D` in the scene is restarted; the node is freed after its lifetime. |
| `vfx/jump.tscn`, `vfx/land.tscn` | a player jumps / lands | Placed at the player's feet. |
| `ui/hud.tscn` | the game's HUD | Any `Control` tree. Optional nodes with unique names `%Stats`, `%Banner` and `%Help` are filled by the game. (The player's name is typed in the menu, `ui/menu.tscn`.) |
| any scene named `hud_*.tscn` | a mod's HUD | Laid over the game's HUD. Build it from ordinary controls plus the [HUD nodes](../docs/looks.md#hud-nodes) (`CbFieldLabel`, `CbFieldBinding`, `CbList` for a scoreboard or a kill feed, `CbKey`, `CbClick`), which read the server mods' fields and events by name. |
| `maps/<name>.tscn` | the level's visuals | The scene the server's map was baked from, named after it. Not cooked yet (a step of its own): a mod's is said and left out. |

Prop prefabs whose root has the metadata `tint_by_net_id = true` get a per-prop color from the game.
Leave it out to keep your own material. (A cooked look carries no metadata: a mod's prop prefab
keeps its own material.)

Prefabs are purely visual. Collision, movement and timing come from the simulation, so physics
bodies in a prefab are not used for gameplay. Jolt bodies may still be used for debris and similar
effects that only exist on one client.

A map restyle replaces only how a level looks. The collision comes from the baked map the server sends,
so moving a wall in a map mod moves the picture and not the wall: players still collide with the
server's geometry. Changing a level for real means baking a new map and running a server on it (see
[Maps](../docs/maps.md)).

## Authoring Cinderbox resources

Rules sheets, HUD nodes (and any other Cinderbox type) need the game's viewer extension present
while the mod project is open and while it is cooked. `tools\cook_mod.ps1` copies
the SDK's parts (`addons/cinderbox/`: the extension, the placeholder skeleton) into
the mod project for you (the build does too, into every project here); to edit in the editor, open
the project after that. They are developer files: nothing of them is in the package.

## example_neon

This mod replaces the prop spawn effect with a magenta burst, gives box props a glowing cyan
material (both in `restyles/`), and adds three reactions of its own (`rules/reactions_neon.cbsheet`, the sheet of `scenes/vfx/reactions_neon.tscn`): a landing puff and
blip only the local player gets, using a sound the mod ships itself; a burst when a `heavy_crate`
is destroyed; and a magenta screen flash when the local player spawns something.
