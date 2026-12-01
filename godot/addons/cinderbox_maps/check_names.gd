extends SceneTree
## Checks the names a project's scenes and sheets use against what the server's mods declare, run
## inside that project by tools/cook_mod.ps1 before a look is cooked:
##
##   godot --headless --path server_mods/<mod>/client --script <repo>/godot/addons/cinderbox_maps/check_names.gd
##
## Every .tscn of the project is opened and every node in it asked what it names that nobody
## declares (CbNames, the same check the editor shows as a warning in the scene tree): a reaction's
## event, a field in a condition or a format, a motion's action, a launch's item kind, and the sheet
## of its rules: what it cannot read, its expressions that are not ones, and every name they read
## (sheet_names.h, as cb_sheet check says them). A .cbsheet no scene uses is read the same way.
## The names are in res://cinderbox_names.cfg, which the server's build writes (cb_server
## --dump-names). Without that file there is nothing to check against, and nothing is said.
## Exit code 1 if a name is not declared.

func _files(dir: String, ending: String, into: PackedStringArray) -> void:
	for file in DirAccess.get_files_at(dir):
		if file.ends_with(ending):
			into.append(dir.path_join(file))
	for sub in DirAccess.get_directories_at(dir):
		if not sub.begins_with(".") and sub != "addons" and sub != "bin":
			_files(dir.path_join(sub), ending, into)


func _sheets_of(node: Node, into: Dictionary) -> void:
	if node is CbRules:
		into[node.sheet] = true
	for child in node.get_children():
		_sheets_of(child, into)


func _initialize() -> void:
	var names := CbNames.new()
	if not names.is_known():
		print("names: not checked (no res://cinderbox_names.cfg: build the server to get one)")
		quit(0)
		return
	var scenes := PackedStringArray()
	_files("res://", ".tscn", scenes)
	var problems := 0
	var used := {}
	for path in scenes:
		var packed := load(path) as PackedScene
		var root := packed.instantiate() if packed != null else null
		if root == null:
			continue
		for line in names.check_scene(root):
			problems += 1
			printerr("%s: %s" % [path, line])
		_sheets_of(root, used)
		root.free()
	var sheets := PackedStringArray()
	_files("res://", ".cbsheet", sheets)
	for path in sheets:
		if used.has(path):
			continue
		var said: Dictionary = names.sheet_problems(FileAccess.get_file_as_string(path))
		for line in said:
			for why in String(said[line]).split("\n"):
				problems += 1
				printerr("%s:%d: %s" % [path, line, why])
	print("names: %d scenes and %d sheets checked%s" % [scenes.size(), sheets.size(), "" if problems == 0 else ", %d problems" % problems])
	quit(0 if problems == 0 else 1)
