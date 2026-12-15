extends SceneTree
## Checks the list of nodes a mod may use (CbPackageFile.supported_nodes: the ones with orange icons in
## the editor) against what the cook takes:
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_supported_nodes.gd
##
## Every 3D node Godot has, and the plain ones beside them, is put in a look and in a map; every control in a
## HUD.
## One on the list is there whole, one that is not on it is left out. Exit code 1 if any does not hold.

## On the list for a character's scene or an animation pack's, where another node cooks them.
const CHARACTERS := ["AnimationTree"]
## Nodes that are no part of a scene by themselves, or need a device to be made.
const SKIPPED := ["Window", "SubViewport"]

var _failures := 0


func _check(ok: bool, what: String) -> void:
	if not ok:
		_failures += 1
		print("  %-60s FAIL" % what)


## A node of the class with the least it needs to be something.
func _make(type: String) -> Node:
	if type == "Terrain3D":
		# (Its ground is files in a folder: check_terrain.gd's.)
		var maker: SceneTree = load("res://addons/cinderbox_maps/check_terrain.gd").new()
		var map: Node = maker._level()
		maker.free()
		var terrain: Node = map.get_node("Terrain3D")
		map.remove_child(terrain)
		terrain.owner = null
		map.free()
		return terrain
	var node: Node = ClassDB.instantiate(type)
	if node is MeshInstance3D:
		node.mesh = BoxMesh.new()
	elif node is GPUParticles3D:
		node.process_material = ParticleProcessMaterial.new()
		node.draw_pass_1 = BoxMesh.new()
	elif node is BoneAttachment3D:
		node.bone_name = "Hips"
	return node


func _cooks_in(type: String, use: String) -> bool:
	var root: Node = CanvasLayer.new() if use == "hud" else Node3D.new()
	root.name = "Root"
	var node := _make(type)
	node.name = "Node"
	root.add_child(node)
	var baked: Dictionary = CbPackageFile.baked_scene(root, use)
	root.free()
	return _whole(baked)


func _whole(baked: Dictionary) -> bool:
	var whole: bool = baked.get("built") != null and (baked.get("not_shown", PackedStringArray()) as PackedStringArray).is_empty()
	if baked.get("built") != null:
		baked["built"].free()
	return whole


func _initialize() -> void:
	var listed := CbPackageFile.supported_nodes()
	var looked := 0
	var orange := 0
	for type in ClassDB.get_class_list():
		if type.begins_with("Cb") or type.begins_with("Cinderbox") or not ClassDB.is_parent_class(type, "Node") or not ClassDB.can_instantiate(type) \
				or ClassDB.class_get_api_type(type) == ClassDB.APIType.API_EDITOR or type in SKIPPED:
			continue
		var control: bool = ClassDB.is_parent_class(type, "Control") or type == "CanvasLayer"
		if not control and not ClassDB.is_parent_class(type, "Node3D") and not type in ["Node", "AnimationPlayer", "AnimationTree", "AudioStreamPlayer", "WorldEnvironment"]:
			continue
		looked += 1
		orange += int(type in listed)
		var cooks: bool = _cooks_in(type, "hud") if control else _cooks_in(type, "look") or _cooks_in(type, "map")
		if type in CHARACTERS:
			_check(type in listed and not cooks, "%s is on the list, for characters" % type)
		elif type in listed:
			_check(cooks, "%s is on the list, and cooks" % type)
		else:
			_check(not cooks, "%s is not on the list, and is left out" % type)
	_check(orange >= 25 and looked > 100, "%d nodes looked at, %d of them on the list" % [looked, orange])
	print("check_supported_nodes: %d nodes, %d on the list: %s" % [looked, orange, "ok" if _failures == 0 else "%d FAILED" % _failures])
	quit(0 if _failures == 0 else 1)
