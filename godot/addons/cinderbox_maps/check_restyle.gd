extends SceneTree
## Checks a player's own mod as the game uses it (step 6b, M305.1): a package, read by the item
## reader and laid over what the game and the server's items ship; no Godot pack, no Godot loader.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_restyle.gd -- <example_neon.cbpackage> <folder of its own>
##
## The example restyle (mods_src/example_neon, cooked by tools\cook_mod.ps1) is used: its world
## reactions are listed with the items', its prop box and spawn effect are built from its looks (the
## game's own scenes of those paths not loaded), its sound plays from its samples. Then a server's
## item (the melee mod's, cooked here) and a restyle of one of its sheets: the restyle, used after
## the item as the game does, has the last word. A Godot pack, or a damaged item, is refused. Exit
## code 1 if any of it does not hold.

const Boot := preload("res://boot.gd")
const Workshop := preload("res://workshop.gd")

var _failures := 0


func _check(ok: bool, what: String, detail := "") -> void:
	print("  %-60s %s%s" % [what, "ok" if ok else "FAIL", "" if ok or detail == "" else "  (" + detail + ")"])
	if not ok:
		_failures += 1


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() != 2:
		print("check_restyle.gd -- <example_neon.cbpackage> <folder of its own>")
		quit(2)
		return
	var neon: String = args[0]
	var folder: String = args[1]
	DirAccess.make_dir_recursive_absolute(folder)

	var why := Boot.use_mod(neon)
	_check(why == "", "the example restyle is used", why)
	_check(CbPackageFile.cooked_scenes("res://vfx/reactions").has("res://vfx/reactions_neon.tscn"), "its world reactions are listed with the items'")
	var spawn: Node = CbPackageFile.build_scene("res://vfx/prop_spawn.tscn")
	_check(spawn != null and spawn.name == "NeonSpawn" and spawn is GPUParticles3D, "the spawn effect is its own, built from its look")
	var box: Node = CbPackageFile.build_scene("res://prefabs/prop_box.tscn")
	_check(box != null and box.name == "NeonBox", "the prop box is its own (a prefab of the game, restyled)")
	var blip = CbPackageFile.cooked_sound("res://assets/sfx/neon_blip.wav")
	_check(blip is AudioStreamWAV and (blip as AudioStreamWAV).data.size() > 0, "its sound plays from its samples")
	for made in [spawn, box]:
		if made != null:
			made.free()

	# A server's item, then a restyle of its world reactions' sheet: the last word is the restyle's.
	var project := ProjectSettings.globalize_path("res://").path_join("../server_mods/melee/client").simplify_path()
	var melee := folder.path_join("melee.cbpackage")
	_check(String(CbPackageFile.cook(project, "melee", melee).get("error", "")) == "", "a server mod's item cooked (the melee's)")
	_check(Workshop.use("melee", melee) == "", "... used, as on joining")
	var theirs := CbPackageFile.cooked_text("res://vfx/reactions_melee.cbsheet")
	var restyle_project := folder.path_join("restyle")
	DirAccess.make_dir_recursive_absolute(restyle_project.path_join("vfx"))
	var mine := "cbsheet 2\nreactions melee\n\n# The bat's hits, quieter (a player's restyle).\non melee.hit        at point: sound bat_hit -20 dB\n"
	FileAccess.open(restyle_project.path_join("vfx/reactions_melee.cbsheet"), FileAccess.WRITE).store_string(mine)
	var restyle := folder.path_join("restyle.cbpackage")
	_check(String(CbPackageFile.cook(restyle_project, "restyle", restyle).get("error", "")) == "", "a restyle of its sheet cooked")
	_check(Boot.use_mod(restyle) == "", "... used after the item")
	_check(theirs != "" and CbPackageFile.cooked_text("res://vfx/reactions_melee.cbsheet") == mine, "the restyle has the last word")
	_check(Workshop.use("melee", melee) == "" and Boot.use_mod(restyle) == ""
		and CbPackageFile.cooked_text("res://vfx/reactions_melee.cbsheet") == mine, "... again after the items are used again (game.gd's order)")

	# Refused: a Godot pack (a player mod until M305.1), a damaged item.
	var pack := folder.path_join("old.zip")
	var zip := ZIPPacker.new()
	zip.open(pack)
	zip.start_file("vfx/a.txt")
	zip.write_file("a pack's file".to_utf8_buffer())
	zip.close_file()
	zip.close()
	_check(Boot.use_mod(pack).contains("CBPK"), "a Godot pack: refused")
	var bytes := FileAccess.get_file_as_bytes(neon)
	bytes[bytes.size() - 20] ^= 1
	var damaged := folder.path_join("damaged.cbpackage")
	FileAccess.open(damaged, FileAccess.WRITE).store_buffer(bytes)
	_check(Boot.use_mod(damaged).contains("hash"), "a damaged item: refused")
	print("check_restyle: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)
