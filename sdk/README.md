# Cinderbox SDK

The Godot project a mod's **look** is made in: its item scenes, effects, HUD, animations and state
machines. No game and no server are needed to author. The rules are the mod's C++ half
(`server_mods/<mod>/<mod>.cpp`).

## Start

| Step | Command |
|---|---|
| 1. Build the extension (once, and after engine changes) | `cmake --build --preset godot-export` |
| 2. Put it into this project | `powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -Setup` |
| 3. Make a mod's project from this one | `powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New <mod>`; for a map, `-New <mod> -Map` |
| 4. Open `server_mods\<mod>\client` in Godot 4.8 and author | |
| 5. Try it | **Test mod** in the editor's toolbar, or `tools\test_mod.ps1 -Mod <mod>` ([below](#a-new-mod-both-halves)) |
| 6. Publish again while it runs | `powershell -ExecutionPolicy Bypass -File tools\publish_mod.ps1 -Mod <mod>`: the running game shows the new look within a second or two |

| `sdk.ps1` also | Does |
|---|---|
| `-Update <mod>` | refreshes a project's extension and placeholder (close the project in Godot first) |
| `-Extensions` | copies the SDK's parts (the built extension) into every mod's, character's and the SDK's project |
| `-Starters` | rebuilds `sdk\starters`' animation packs |
| `-Terrain <mod>` | puts [Terrain3D](../docs/maps.md#terrain) and its tools into a project (a map's terrain) |

## What is in the project

| Folder | What | Shipped in the mod? |
|---|---|---|
| `rules/` | the mod's rules sheets and their tests ([docs/sheets.md](../docs/sheets.md)) | the sheets |
| `scenes/` | what you make in Godot: `prefabs/`, `ui/`, `vfx/`, `animations/`, `motions/`. What a scene is, its root says, so folders inside are yours to choose | yes, baked or cooked |
| `assets/` | what you bring in: sounds in `sfx/`, clips in `clips/`, models | what the scenes and sheets use |
| `addons/cinderbox/` | the SDK's: the extension (the `Cb*` nodes, the bakers, the **Cue Preview** panel) and `placeholder/`, a humanoid skeleton with no model (`skeleton.tscn`; the editor draws its bones) and its locomotion clips | no |
| `starters/` (in `sdk\` only) | what `-New` copies into a mod's project, with the mod's name in it | no |

The whole layout, and the three things that go by name: [docs/server-mods.md](../docs/server-mods.md#a-mods-project).

- **Nothing needs listing**, and nothing baked is in your way: what the game reads is in a folder
  Godot hides (`.cinderbox/`).
- **Your files are your mod's own**: another mod may have files of the same names.
- **No scripts.** A mod's look is scenes, sheets and resources; a node's script is left out, and
  publishing says so.

## Finding the nodes

The editor's **Create New Node** dialog lists the Cinderbox nodes a mod is made of under
**Favorites**, on its left: `CbRules` (a scene's reactions as a sheet: a `CbReaction` placed by
hand is the editor's, M303.3), `CbPrediction`, `CbItem`, `CbLinkLook`,
`CbMotionSet` (its motions are a rules sheet's blocks), the HUD nodes (`CbList` and `CbKey` among them), and the character and map nodes. The extension puts them
there the first time a project is opened with it. One you take out of the favorites stays out.

**Orange icons** are the nodes the game takes, Godot's own (`MeshInstance3D`, `GPUParticles3D`,
`OmniLight3D`, ...) and ours. A node whose icon is still Godot's red, blue or green is not shown in the
game (`Sprite3D`, `Trail3D`): publishing names it and goes on, with an empty node in its place.

**Shaders**: the game's own are in `addons/cinderbox/shaders/`, for any `ShaderMaterial`
([what each draws](../docs/looks.md#shaders)). One you write yourself is not shown.

## What `-New <mod>` makes

| File | Start from it to |
|---|---|
| `scenes/prefabs/<mod>.tscn`, `rules/<mod>.cbsheet` | make the item: a `CbItem` (its kind, name), its body (a `CbBody`: its mass, its `CollisionShape3D` under it), two markers for where the hands hold it, a `Muzzle` for its effects; its sheet: a reaction to its use and a prediction of your own press |
| `scenes/vfx/reactions_<mod>.tscn`, `rules/reactions_<mod>.cbsheet` | world reactions: react to events, everyone's (its sheet) |
| `scenes/ui/hud_<mod>.tscn` | show fields while the item is out (`CbFieldLabel`) |
| `scenes/animations/<mod>_animations.tscn` | an animation pack: the default AnimationTree in full, replacing the upper body |
| `scenes/motions/<mod>_moves.tscn`, `rules/<mod>_moves.cbsheet` | add to how players move, predicted: a push on a press, with a charge and an event (an ability in the set's sheet) |

Files that already exist are kept. Delete the starters a mod does not need.

A **kind** of your mod's (`mymod.crate`, what `spawn mymod.crate at aim, within 30 m` makes) has no starter:
it is a scene whose root is a `CbEntity` ([maps](../docs/maps.md#a-mods-kinds)). A **map** is one whose root
is a `CbMap`.

## What `-New <mod> -Map` makes

`scenes/<mod>.tscn` alone: a small map that plays at once (**Test mod**), with a floor, a ramp, crates, a ball,
a wall that breaks and a spawn. Select its root to read what each is
([a map of your own](../docs/maps.md#a-map-of-your-own)). No C++: the mod is its package. The project has
[Terrain3D](../docs/maps.md#terrain), to sculpt a ground with.

## The files that are not scenes

| File | Who writes it | What it is | Edit it? |
|---|---|---|---|
| `project.godot` | Godot | the project's settings. Only its name matters: the mod's look does not ship its project settings | in Project Settings |
| `*.import` (next to every model, sound, texture) | Godot | how that file is imported: for a model, its bone map, skeleton name and each clip's loop mode. This is what the Import dock and Advanced Import Settings edit | in the Import dock |
| `*.uid` | Godot | the file's id, so moving it does not break references | no |
| `.cinderbox/items/<kind>.cfg` | saving an item, publishing | an item as the **server** reads it (its box, mass, where the hands hold it, its properties) and as the game finds it (its scene, name, first-person view). Baked from the item scene's `CbItem`, on save and when publishing | no: edit the scene |
| `.cinderbox/motions/<owner>.cfg` | saving a motion set, an item or a kind, publishing | which sheets its abilities are in, and the parts of its scene they name: what the server compiles them from | no: edit the scene |
| `.cinderbox/anim/<pack>/graph.cfg` | saving a pack, publishing | the pack's state machines as text: clips, layers, states, transitions, conditions. What the simulation runs | no: edit the tree |
| `.cinderbox/anim/<pack>/anim.cfg` | the same | which `.ozz` file is which clip, and the skeleton they were made on | no |
| `.cinderbox/anim/<pack>/*.ozz` | the same | the skeleton and the clips, in the format the game plays | no |
| `..\package.cfg` (beside `client\`) | publishing | the published mod's SHA-256: the exact package the server tells players they need | no |

- **Baked files are outputs.** They are overwritten on every save and publish; a change made in
  them is lost, and one whose scene is gone goes at the next publish. Commit the folder with the mod.
- **Publishing checks the package** the way the game does when it loads it: a script, or a node the
  game does not take, stops the publish with the reason.

## Animation packs

A pack is an ordinary Godot scene: a model, an `AnimationPlayer` and an `AnimationTree`, under a
`CbAnimPack` root. Select the root to read what the pack does (its Editor Description).

| Node | What to do with it |
|---|---|
| `CbAnimPack` (root) | `character_name` is the pack's name: the server mod asks for it by that name. `replaces` lists the layers it ships |
| `Skeleton3D` | the placeholder skeleton: what the clips play on. Characters get the clips fitted from it by bone name. Leave it |
| `AnimationPlayer` | the clips, by file: the placeholder's (`addons/cinderbox/placeholder/clips/`) and yours |
| `AnimationTree` | the state machines: edit them as any Godot state machine |

**The default tree, as the starter has it**

| In the tree | What it is |
|---|---|
| `FullBody` | a state machine for the whole body: the locomotion |
| `UpperBody` | a state machine for the spine, arms and head, played over `FullBody` |
| `UpperBodyBlend` | the Blend2 that lays `UpperBody` over `FullBody`; its filter is which bones the upper body moves |

| Layer | State | Plays | Leaves when |
|---|---|---|---|
| `FullBody` | `Move` | idle, walk, jog, sprint, blended by forward speed | `jumped`; or in the air for 0.12 s |
| | `JumpStart` | the push off | landed; or after 0.3 s |
| | `InAir` | the fall loop | `grounded` |
| | `Land` | the landing | after 0.35 s, or moving faster than 1.5 m/s; or `jumped` |
| `UpperBody` | `Hold` | the placeholder's idle: put your clip here | never (add a state for a use) |

**Which layers a mod replaces** is the root's `replaces` list:

| `replaces` | The mod overrides | The rest of the tree |
|---|---|---|
| `UpperBody` (the starter) | only the upper body | is there to see your upper body over a moving character; not baked |
| `FullBody` | only the locomotion | not baked |
| both, or empty | both | |

**Rules that are not Godot's** (what of a tree bakes, node by node: [docs/characters.md](../docs/characters.md#state-machines):
states may be animations, blend spaces, a `TimeScale`d one, or nested state machines; the root may
stack layers with `Blend2`, `Add2` and `OneShot`)

| Rule | Why |
|---|---|
| Transitions: Advance Mode **Auto**, with a condition or expression | the simulation runs the machine; nothing calls `travel()` |
| Conditions are the game's names: `forward_speed`, `speed`, `grounded`, `jumped`, `airborne_time`, `state_time`, a stance (`gun`), a server mod's event (`item.use`) | they are computed on the server and on every client |
| A blend space's position comes from **Graph Inputs** on the root (`FullBody/Move/blend_position = forward_speed`) | the same |
| The layer names are fixed: `FullBody`, `UpperBody` | a pack's layer replaces the character's layer of the same name |
| `UpperBodyBlend`'s amount is yours in the editor (1 to see the upper body); in the game the layer plays in full while the pack is swapped in | the server decides when |

**Your own clips**

1. Put the file (an FBX or glb with the animation) in `assets/clips/`.
2. Select it, open **Advanced Import Settings**:
   - on the `Skeleton3D` node, under Retarget: Bone Map, **New BoneMap**, and in it Profile, **New
     SkeletonProfileHumanoid**. Godot fills the map by the rig's bone names; check that the bones
     in the picture are green. Set Skeleton Name to `Skeleton3D`;
   - on the animation: its loop mode, and **Save to File** (a `.res` next to it, named as the clip
     should be called).
3. In the pack scene, select `AnimationPlayer`, and in the Animation panel: Animation, Manage
   Animations, the folder icon on the library: load the `.res`.
4. Use the clip in the tree, save the scene.

| If | Then |
|---|---|
| no bone map, or one made for another rig | the clip keeps its rig's bone names and **does nothing** on the skeleton, in the editor and in the game |
| it plays on `Skeleton3D` in the editor | it plays the same way in the game: characters get it fitted from this skeleton |
| you replace or delete a source file | the pack keeps working with the `.res` it has; the skeleton is the SDK's, never one of your files |
| you edit a clip in the AnimationPlayer | the `.res` is changed, and the next import of its source file overwrites it |

- **What the retarget does**: it renames the rig's bones to Godot's humanoid names (`Hips`, `Spine`,
  ...), turns every bone's rest to the profile's (Overwrite Axis) and rewrites the tracks to match,
  and drops what does not carry over (unmapped bones, positions other than the hips'). After it,
  one rotation means one movement on every humanoid skeleton, which is why a clip made on another
  rig plays on this one.

**The server's half** is two lines: `declare.AnimPack( "<mod>.animations" )`, and either
`declare.ItemLayers( kind, pack )` (plays while the item is held) or `ctx.SwapLayer`.

## Try things without a game

- **Cue Preview** (bottom panel): plays the open scene's reactions on stand-in players. Fire a cue
  by name, set any state name, pick the local player.
- **An item in a hand**: select an item's root and tick Preview > Hold: a figure beside it holds a copy, in the pose of the project's animation pack. Move a grip marker and watch the hand.
- **AnimationTree**: set a pack's tree Active in the editor to watch its states on the model.

## A new mod, both halves

```
powershell -ExecutionPolicy Bypass -File tools\sdk.ps1 -New mymod
```

| It makes | What |
|---|---|
| `server_mods/mymod/client/` | the look's project: an item (`scenes/prefabs/mymod.tscn`), reactions, a HUD, an animation pack, a motion |
| `server_mods/mymod/mymod.cpp` | the rules, in C++: it declares exactly the names those scenes use (`mymod.item`, `mymod.used`, `mymod_use`, `mymod.charges`, `mymod.moved`, `mymod.moves`, `mymod.animations`), gives every life the item (its scene asks for slot 5), and gives the motion's charges back |

| Then | Why |
|---|---|
| open `server_mods/mymod/client` in Godot and press **Test mod** (in the toolbar) | it saves the scenes, builds the server (which finds the new mod and writes its names for the editor), publishes the look (a name nobody declares stops it), and starts the game on a server of its own. The mod is in the game: its item in slot 5 if that is free (with the default mods it is not: the brawl kit takes 1 to 5, so the first free one), and its motion on X. Closing the game stops the server |
| or, in a terminal: `tools\test_mod.ps1 -Mod mymod` | the same thing; `-Bots 4` adds bot players, `-Only` runs just this mod beside `combat` and `inventory`, `-NoBuild` skips the build when only the look changed |
| while it runs: `tools\publish_mod.ps1 -Mod mymod` | the look is published again and the running game shows it within a second or two: scenes, effects, HUD, sounds, first-person settings. No restart. A change the server reads (an item's body or properties, an animation pack, a motion) is not taken this way: the server says so, and it is taken when the server is started again |

- **The names are known to the editor** after the first build ([Names](../docs/looks.md#names)): properties that hold one name offer them, and a node warns about one nobody declares.
- Files that are already there are kept: `-New` on an existing mod only adds what is missing.

## Not here yet

| Missing | Until then |
|---|---|
| A prebuilt SDK download: the extension has to be built from source | build with the `godot-export` preset |
| A change the server reads (an item's body or properties, an animation pack, a motion) taken while it runs | publishing says so; start the server again (Test mod does) |
