extends SceneTree
## Cooks a mod's client project into its package (step 6b, M299 to M305): tools/publish_mod.ps1
## runs it in the project; the Godot checks run it on every mod's and character's project.
##
##   godot --headless --path <project> --script <this file> -- <mod> <out.cbpackage> [--strict]
##
## The item holds the project's simulation files and sheets (what the server reads), its looks (its
## item kinds', effects', prefabs' and characters' scenes: meshes, materials, parts), its HUDs and its
## sounds (CbPackageFile.cook, src/godot/look_cook.h, scene_bake.h). It is read back with the package reader,
## and each look and HUD is built as the game builds it and compared with its scene, before it is
## written. Since M305 a package carries no Godot pack: what of a scene cannot be cooked is not shown,
## so it is an error, said with what it is. What the package holds and this game does not show (a HUD's
## node of a kind it does not build) is said, and the package written: a later game may. --strict: that is
## an error too (the checks, on our own mods). Exit code 0 when the package was written.


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var strict := args.has("--strict")
	if args.size() != (3 if strict else 2):
		print("cook_package.gd -- <mod> <out.cbpackage> [--strict]")
		quit(2)
		return
	var result: Dictionary = CbPackageFile.cook("res://", args[0], args[1])
	var left: PackedStringArray = result["left_out"]
	if String(result.get("error", "")) != "":
		printerr("%s could not be cooked: %s" % [args[0], result["error"]])
		quit(1)
		return
	var item := CbPackageFile.new()
	var why := item.open(args[1])
	print("cooked %s: %s" % [args[0], item.describe().strip_edges() if why == "" else why])
	print("  %d looks, %d sounds, %d HUDs" % [int(result["looks"]), int(result.get("sounds", 0)), int(result.get("huds", 0))])
	if not left.is_empty():
		# (No pack carries it any more: it would not be shown, M305.)
		printerr("%s: not cooked, so not shown in the game:\n    %s" % [args[0], "\n    ".join(left)])
		DirAccess.remove_absolute(args[1])
		quit(1)
		return
	var not_shown: PackedStringArray = result.get("not_shown", PackedStringArray())
	if not not_shown.is_empty():
		printerr("%s: in the package, but not shown by this game:\n    %s" % [args[0], "\n    ".join(not_shown)])
	quit(0 if why == "" and not (strict and not not_shown.is_empty()) else 1)
