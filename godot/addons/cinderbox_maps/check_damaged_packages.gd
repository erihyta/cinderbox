extends SceneTree
## Builds damaged packages, as many as it is asked to (the reader alone is fuzzed in CI; this is what
## comes after it): scenes of every kind approved for a HUD, for a look, for a character and for a map, baked, then
## changed at random as somebody writing a package by hand could (other kinds, other parents, properties of
## one kind on another, absurd numbers and texts, animations into what no animation may set), read by the
## package reader and built by the game's own code. Each is put in the tree for a frame (a look is drawn as
## an item is, too, and its animations moved on; a character is posed) and freed. Nothing is checked of what
## it looks like: only that the game is still there.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_damaged_packages.gd [-- --runs=1500 --from=1]
##
## A crash names the last seed printed: --from=SEED --runs=1 builds that one again. Exit code 1 if too
## few could be built to say anything.

const USES := ["hud", "look", "character", "map"]

var _seed := 0
var _last := 0
var _built := 0
var _refused := 0
var _scenes := {} # use -> [nodes]
var _nodes: Array[Node] = []
var _given := 0 # (so that each resource that fits is given to something)
var _world: Node3D


func _arg(name: String, otherwise: int) -> int:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--%s=" % name):
			return int(arg.get_slice("=", 1))
	return otherwise


## A scene with one of each kind approved for a use: the nodes side by side, each resource where one is taken.
func _everything(use: String) -> Node:
	var root: Node = CanvasLayer.new() if use == "hud" else Node3D.new()
	root.name = "Everything"
	var image := Image.create(16, 16, false, Image.FORMAT_RGBA8)
	image.fill(Color(0.5, 0.2, 0.9))
	var picture := ImageTexture.create_from_image(image)
	var resources: Array[Resource] = []
	var kinds := CbPackageFile.approved_kinds(use)
	for kind in kinds:
		if ClassDB.is_parent_class(kind, "Resource") and not kind in ["ArrayMesh", "Shader", "Animation", "AnimationLibrary", "MeshLibrary"]:
			resources.append(ClassDB.instantiate(kind))
	if "ArrayMesh" in kinds:
		var mesh := ArrayMesh.new()
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, BoxMesh.new().get_mesh_arrays())
		resources.append(mesh)
	for resource in resources:
		if resource is ShaderMaterial:
			resource.shader = load("res://shaders/flow.gdshader")
			resource.set_shader_parameter("picture", picture)
			resource.set_shader_parameter("glow", 3.0)
		elif resource is Curve:
			resource.add_point(Vector2(0, 1))
			resource.add_point(Vector2(1, 0))
		elif resource is Skin:
			resource.add_bind(0, Transform3D())
		else:
			_fill(resource, resources, picture)
	for kind in kinds:
		if not ClassDB.is_parent_class(kind, "Node"):
			continue
		var node: Node = ClassDB.instantiate(kind)
		node.name = kind
		_fill(node, resources, picture)
		if node is Label or node is Label3D:
			node.text = "Damaged %s" % kind
		root.add_child(node)
		var under: Node = Label.new() if use == "hud" else MeshInstance3D.new()
		under.name = "Under"
		if use == "hud":
			under.text = "under"
		else:
			under.mesh = BoxMesh.new()
		node.add_child(under)
	return root


## The look of check_look_bake.gd, with an animation and more in it.
func _rich() -> Node:
	var maker: SceneTree = load("res://addons/cinderbox_maps/check_look_bake.gd").new()
	var scene: Node = maker._scene()
	maker.free()
	return scene


## The level of check_map_bake.gd.
func _level() -> Node:
	var maker: SceneTree = load("res://addons/cinderbox_maps/check_map_bake.gd").new()
	var scene: Node = maker._level()
	maker.free()
	return scene


## The terrain of check_terrain.gd.
func _terrain() -> Node:
	var maker: SceneTree = load("res://addons/cinderbox_maps/check_terrain.gd").new()
	var scene: Node = maker._level()
	maker.free()
	return scene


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
	_world = Node3D.new()
	root.add_child(_world)
	_seed = _arg("from", 1)
	_last = _seed + _arg("runs", 1500)
	for use in USES:
		_scenes[use] = [_everything(use)]
	_scenes["look"].append(_rich())
	_scenes["map"].append(_level())
	_scenes["map"].append(_terrain())
	for path in ["res://characters/mannequin/character.tscn"]:
		_scenes["character"].append((load(path) as PackedScene).instantiate())
	for use in USES:
		for scene in _scenes[use]:
			var whole: Dictionary = CbPackageFile.baked_scene(scene, use)
			print("  a %s: %s nodes, %s resources; %s %s" % [use, whole.get("nodes"), whole.get("resources"), whole.get("error", ""),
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
		CbPackageFile.damaged_scene(null, "", 0)
		for use in USES:
			for scene in _scenes[use]:
				scene.free()
		var enough := _built > _refused
		print("check_damaged_packages: %d damaged scenes built, %d refused by the reader: %s" % [_built, _refused, "ok" if enough else "too few built"])
		quit(0 if enough else 1)
		return true
	# (A few a frame: what is slow about a frame of one is the frame.)
	for i in 10:
		if _seed >= _last:
			break
		if _seed % 250 == 0 or _last - _arg("from", 1) < 20:
			print("  seed ", _seed)
		var use: String = USES[_seed % USES.size()]
		var scenes: Array = _scenes[use]
		var since := Time.get_ticks_msec()
		var built: Node = CbPackageFile.damaged_scene(scenes[_seed / USES.size() % scenes.size()], use, _seed)
		if Time.get_ticks_msec() - since > 1000:
			print("  seed %d: %d ms to build" % [_seed, Time.get_ticks_msec() - since])
		_seed += 1
		if built == null:
			_refused += 1
			continue
		_built += 1
		if use == "character":
			CbPackageFile.draws_character(built, _world)
		if use == "look":
			var drawn: Node = CbPackageFile.drawn_nodes(built)
			if drawn != null:
				_world.add_child(drawn)
				for player in ["Player", "AnimationPlayer"]:
					CbPackageFile.play_part(drawn, player, "turn")
				CbPackageFile.advance(drawn, 0.3)
				CbPackageFile.advance(drawn, 5.0)
				_nodes.append(drawn)
		root.add_child(built)
		for player in built.find_children("*", "AnimationPlayer", true, false):
			for animation in player.get_animation_list():
				player.play(animation)
				player.advance(0.3)
		_nodes.append(built)
	return false
