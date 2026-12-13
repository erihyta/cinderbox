extends SceneTree
## Builds damaged packages, as many as it is asked to (the reader alone is fuzzed in CI; this is what
## comes after it): scenes of every approved kind, baked, then changed at random as somebody writing a
## package by hand could (other kinds, other parents, properties of one kind on another, absurd numbers
## and texts), read by the package reader and built by the game's own code. Each is put in the tree for a
## frame and freed. Nothing is checked of what it looks like: only that the game is still there.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_damaged_packages.gd [-- --runs=3000 --from=1]
##
## A crash names the last seed printed: --from=SEED --runs=1 builds that one again. Exit code 1 if too
## few could be built to say anything.

var _seed := 1
var _last := 0
var _built := 0
var _refused := 0
var _scenes: Array[Node] = []
var _nodes: Array[Node] = []
var _given := 0 # (so that each resource that fits is given to something)


func _arg(name: String, otherwise: int) -> int:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--%s=" % name):
			return int(arg.get_slice("=", 1))
	return otherwise


## A scene with one of each approved kind: the nodes side by side, each resource where one is taken.
func _everything() -> Node:
	var root := CanvasLayer.new()
	root.name = "Everything"
	var image := Image.create(16, 16, false, Image.FORMAT_RGBA8)
	image.fill(Color(0.5, 0.2, 0.9))
	var picture := ImageTexture.create_from_image(image)
	var resources: Array[Resource] = []
	for kind in CbPackageFile.approved_kinds():
		if ClassDB.is_parent_class(kind, "Resource"):
			resources.append(ClassDB.instantiate(kind))
	for resource in resources:
		_fill(resource, resources, picture)
	for kind in CbPackageFile.approved_kinds():
		if not ClassDB.is_parent_class(kind, "Node"):
			continue
		var node: Node = ClassDB.instantiate(kind)
		node.name = kind
		_fill(node, resources, picture)
		if node is Label:
			node.text = "Damaged %s" % kind
		root.add_child(node)
		var under := Label.new()
		under.name = "Under"
		under.text = "under"
		node.add_child(under)
	return root


## Every resource it takes given one of those there are, and every number one that is not its default.
func _fill(object: Object, resources: Array[Resource], picture: Texture2D) -> void:
	for p in object.get_property_list():
		if not (p.usage & PROPERTY_USAGE_STORAGE) and not String(p.name).begins_with("theme_override_"):
			continue
		if p.name in ["script", "process_thread_group"]:
			continue
		if p.type == TYPE_FLOAT and object.get(p.name) != null:
			object.set(p.name, float(object.get(p.name)) + 1.0)
		elif p.type == TYPE_OBJECT and p.hint == PROPERTY_HINT_RESOURCE_TYPE:
			for want in String(p.hint_string).split(","):
				var fits: Array = resources.filter(func(r): return r != object and r.is_class(want) and not _holds(r, object))
				if want == "Texture2D":
					fits.append(picture)
				if not fits.is_empty():
					object.set(p.name, fits[_given % fits.size()])
					_given += 1
					break


func _holds(resource: Resource, other: Object) -> bool:
	for p in resource.get_property_list():
		if p.type == TYPE_OBJECT and resource.get(p.name) is Resource:
			var inner: Resource = resource.get(p.name)
			if inner == other or _holds(inner, other):
				return true
	return false


func _initialize() -> void:
	_seed = _arg("from", 1)
	_last = _seed + _arg("runs", 3000)
	_scenes.append(_everything())
	var whole: Dictionary = CbPackageFile.cook_hud(_scenes[0])
	print("  a scene of every approved kind: %s nodes, %s resources; %s" % [whole.get("nodes"), whole.get("resources"),
		"built the same" if (whole.get("differences", PackedStringArray(["?"])) as PackedStringArray).is_empty() else "; ".join(whole.get("differences", PackedStringArray()))])
	for line in whole.get("not_shown", PackedStringArray()):
		print("    not shown: ", line)
	if whole.has("built"):
		(whole["built"] as Node).free()


func _process(_delta: float) -> bool:
	for node in _nodes:
		node.free()
	_nodes.clear()
	if _seed >= _last:
		for scene in _scenes:
			scene.free()
		var enough := _built > _refused
		print("check_damaged_packages: %d damaged scenes built, %d refused by the reader: %s" % [_built, _refused, "ok" if enough else "too few built"])
		quit(0 if enough else 1)
		return true
	# (A few a frame: what is slow about a frame of one is the frame.)
	for i in 10:
		if _seed >= _last:
			break
		if _seed % 500 == 0 or _last - _arg("from", 1) < 20:
			print("  seed ", _seed)
		var built: Node = CbPackageFile.damaged_scene(_scenes[_seed % _scenes.size()], _seed)
		_seed += 1
		if built == null:
			_refused += 1
			continue
		_built += 1
		root.add_child(built)
		_nodes.append(built)
	return false
