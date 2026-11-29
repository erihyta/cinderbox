extends SceneTree
## Cooks a mod's client project into its workshop item (step 6b, M299, M300): tools/publish_mod.ps1
## runs it in the project, after Godot exported the project's pack; the Godot checks run it on every
## mod's project without a pack.
##
##   godot --headless --path <project> --script <this file> -- <mod> <pack.zip or ""> <out.cbitem>
##
## The item holds the project's simulation files and sheets (what the server reads), its item kinds'
## looks (their scenes' meshes, materials and parts: CbItemFile.cook, src/godot/look_cook.h), and the
## pack, for what is not cooked yet. It is read back with the item reader, and each look is built as
## the game draws it and compared with its scene, before it is written. What of a scene is not cooked
## yet is said (that item keeps its scene in the game). Exit code 0 when the item was written.


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 3:
		print("cook_item.gd -- <mod> <pack.zip or \"\"> <out.cbitem>")
		quit(2)
		return
	var result: Dictionary = CbItemFile.cook("res://", args[0], args[1], args[2])
	var left: PackedStringArray = result["left_out"]
	if String(result["error"]) != "":
		printerr("%s could not be cooked: %s" % [args[0], result["error"]])
		quit(1)
		return
	var item := CbItemFile.new()
	var why := item.open(args[2])
	print("cooked %s: %s" % [args[0], item.describe().strip_edges() if why == "" else why])
	print("  %d looks, %d sounds; left out (drawn or played from the pack until it is cooked):%s" % [int(result["looks"]), int(result.get("sounds", 0)),
		" nothing" if left.is_empty() else "\n    " + "\n    ".join(left)])
	quit(0 if why == "" else 1)
