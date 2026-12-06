extends Node
## Uses the player's own mods, then starts the game.
##
## Two kinds of content reach the game, both packages (.cbpackage, step 6b: read by our own package
## reader, built and drawn by our code; nothing of them goes through a Godot loader or parser):
##   - a server's packages: the look of a server mod (the pistol's HUD, effects, sounds). A server
##     announces which packages it needs; game.gd finds them in the workshop and uses them on join.
##     Servers never send them (workshop.gd).
##   - the player's own mods (restyles): cooked by tools\cook_mod.ps1 from a project of their own
##     (mods_src/), installed by hand, used here at startup and again after a server's packages, so
##     their looks, HUDs and sounds take the place of what the game and the packages ship (M305.1).
## Neither can change gameplay: the simulation lives in C++, and the rules in the server's mods.
##
## Player mods are searched in (later ones take the place of earlier ones, alphabetically within a
## folder): <game folder>/mods, user://mods, and every --mods=<dir> on the command line. A Godot pack
## (.zip, what a player mod was until M305.1) is not used: its warning says to cook it again.

## The player's mods that were read, in order. game.gd uses them again after a server's
## packages so they keep the last word.
static var player_mods: PackedStringArray = []


func _ready() -> void:
	var dirs: Array[String] = [OS.get_executable_path().get_base_dir().path_join("mods"), "user://mods"]
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--mods="):
			dirs.append(arg.substr(7))
	for dir in dirs:
		_use_mods_in(dir)
	get_tree().change_scene_to_file.call_deferred("res://game.tscn")


func _use_mods_in(dir: String) -> void:
	if not DirAccess.dir_exists_absolute(dir):
		return
	var files := Array(DirAccess.get_files_at(dir))
	files.sort()
	for file in files:
		var path: String = dir.path_join(file)
		if file.get_extension().to_lower() == "zip":
			push_warning("Mod %s is a Godot pack, which the game no longer loads (M305.1): cook it again with tools\\cook_mod.ps1" % file)
			continue
		if file.get_extension().to_lower() != "cbpackage":
			continue
		var problem := use_mod(path)
		if problem != "":
			push_warning("Mod %s refused: %s" % [file, problem])
			continue
		print("Mod used: ", file)
		player_mods.append(path)


## Reads a player's mod with the package reader and lays what it holds over what the game has: its
## looks, HUDs, sounds, sheets and files take the place of those of the same paths. "" or why not.
static func use_mod(path: String) -> String:
	var item := CbPackageFile.new()
	var why := item.open(path)
	if why != "":
		return why
	item.add_looks(PackedStringArray())
	return ""
