extends SceneTree
## Cooks a mod's client project into its workshop item (step 6b, M299): tools/publish_mod.ps1 runs
## it after Godot exported the project's pack.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/cook_item.gd -- <project> <mod> <pack.zip> <out.cbitem>
##
## The item holds the project's simulation files and sheets (what the server reads: CbItemFile.cook,
## src/item/item_cook.h) and the pack, for what is not cooked yet; it is read back with the item
## reader before it is written. Exit code 0 when the item was written.


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 4:
		print("cook_item.gd -- <project> <mod> <pack.zip> <out.cbitem>")
		quit(2)
		return
	var problem := CbItemFile.cook(args[0], args[1], args[2], args[3])
	if problem != "":
		printerr("%s could not be cooked: %s" % [args[1], problem])
		quit(1)
		return
	var item := CbItemFile.new()
	var why := item.open(args[3])
	print("cooked %s: %s" % [args[1], item.describe().strip_edges() if why == "" else why])
	quit(0 if why == "" else 1)
