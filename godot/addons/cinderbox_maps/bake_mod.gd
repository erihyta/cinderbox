extends SceneTree
## Bakes a mod's project, run inside it:
##
##   godot --headless --path server_mods/melee/client --script <repo>/godot/addons/cinderbox_maps/bake_mod.gd
##
## Every scene of the mod (under res://scenes or res://restyles) is baked by what its root is, into the
## hidden .cinderbox folder:
##
##   CbItem        items/<kind>.cfg          its body (the CollisionShape3D nodes under it, placed from the
##                                           grip), its mass, its grips and properties, its scene's path,
##                                           name and first-person view
##   CbEntity      kinds/<kind>.cfg          a kind of the mod's (props.crate): its body, which the server
##                                           adds to the map's kinds, and its scene's path. One with no `kind`
##                                           is a part its maps place, baked with each
##   CbCharacter   characters/<name>/        the ozz skeleton and clips, the state machine, the hitboxes
##   CbAnimPack    anim/<name>/              the same of an animation pack
##   CbMap         maps/<scene>.cbmap        a level: its collision, its entities, where players appear; named
##                                           as its scene's file
##   CbMotionSet   motions/<motion_set>.cfg  the parts of the scene its sheets' motions name (an item's and
##                                           a kind's own are motions/<kind>.cfg)
##
## The server reads them from the mod's package, so what is drawn in the editor is what is in the game.
## Saving a scene in the editor does the same; tools\cook_mod.ps1 runs this before cooking, so what is
## published was baked from the scenes there are now. The files are committed with the mod, so tests and
## servers built from source have them too. A bake that changes nothing writes nothing; a file whose scene
## is gone goes (nobody sees the folder they are in). Exit code 1 if a scene does not bake.

var _failures := 0
## What was baked, by folder: {name: scene}.
var _made := {"items": {}, "kinds": {}, "maps": {}, "characters": {}, "anim": {}, "motions": {}}


func _initialize() -> void:
	for path in CbPackageFile.project_scenes("CbItem"):
		_bake(path, "items", func(item): return [item.kind, item.bake()], func(item): item.bake_to_project())
	for path in CbPackageFile.project_scenes("CbEntity"):
		_bake(path, "kinds", func(kind): return [kind.kind, kind.bake_kind()], func(kind): kind.bake_kind_to_project())
	for path in CbPackageFile.project_scenes("CbMap"):
		_bake(path, "maps", func(map): return [path.get_file().get_basename(), map.bake()], func(map): map.bake_to_project())
	for path in CbPackageFile.project_scenes("CbCharacter"):
		_bake(path, "characters", func(character): return [character.character_name, character.bake_to("")])
	for path in CbPackageFile.project_scenes("CbAnimPack"):
		_bake(path, "anim", func(pack): return [pack.character_name, pack.bake_to("")])
	for path in CbPackageFile.project_scenes("CbMotionSet"):
		_bake(path, "motions", func(motions): return [motions.motion_set, motions.bake()], func(motions): motions.bake_to_project())
	if _failures == 0:
		_drop_left()
	var counts := []
	for folder in _made:
		if not _made[folder].is_empty():
			counts.append("%d %s" % [_made[folder].size(), {"anim": "animation packs", "motions": "motion sets"}.get(folder, folder)])
	print("baked: %s%s" % [", ".join(counts) if not counts.is_empty() else "nothing", "" if _failures == 0 else "; %d FAILED" % _failures])
	quit(0 if _failures == 0 else 1)


## One scene: `bake` gives its name and what its bake said; `write`, when it did not write it already.
func _bake(path: String, folder: String, bake: Callable, write := Callable()) -> void:
	var packed := load(path) as PackedScene
	var root := packed.instantiate() if packed != null else null
	if root == null:
		_fail(path, "its scene cannot be loaded")
		return
	if folder == "kinds" and root.kind.strip_edges() == "":
		root.free()
		return
	# An instance made here does not know its file: the bake writes the path.
	root.scene_file_path = path
	var made: Array = bake.call(root)
	var name := String(made[0]).strip_edges()
	var said: Dictionary = made[1]
	var taken: String = _made["items"].get(name, _made["kinds"].get(name, "")) if folder in ["items", "kinds"] else _made[folder].get(name, "")
	if String(said.get("error", "")) != "" or not (said.get("ok", false) or String(said.get("text", "")) != ""):
		_fail(path, said.get("error", "the bake failed"))
	elif taken != "":
		_fail(path, "\"%s\" is %s's already" % [name, taken])
	else:
		if write.is_valid():
			write.call(root)
		_made[folder][name] = path
		print("  %s: %s" % [name, path])
		var warnings = said.get("warnings", "")
		if warnings is String and warnings != "":
			push_warning("%s: %s" % [path, warnings])
	root.free()


func _fail(path: String, why: String) -> void:
	_failures += 1
	printerr("%s: %s" % [path, why])


## What an earlier bake left of a scene that is gone, or of a name it no longer has.
func _drop_left() -> void:
	for folder in _made:
		var dir: String = "res://.cinderbox/" + folder
		if not DirAccess.dir_exists_absolute(dir):
			continue
		for file in DirAccess.get_files_at(dir):
			var name: String = file.get_basename()
			# (A motions file may be an item's or a kind's own.)
			if not _made[folder].has(name) and not (folder == "motions" and (_made["items"].has(name) or _made["kinds"].has(name))):
				DirAccess.remove_absolute(dir.path_join(file))
				print("  %s/%s goes: no scene makes it" % [folder, file])
		for sub in DirAccess.get_directories_at(dir):
			if not _made[folder].has(sub):
				for file in DirAccess.get_files_at(dir.path_join(sub)):
					DirAccess.remove_absolute(dir.path_join(sub).path_join(file))
				DirAccess.remove_absolute(dir.path_join(sub))
				print("  %s/%s/ goes: no scene makes it" % [folder, sub])
