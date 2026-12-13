extends SceneTree
## Draws an item's in-hand preview (CbItem.preview_hold) outside the editor and saves the picture:
##
##   godot --path server_mods/<mod>/client --script <repo>/godot/addons/cinderbox_maps/check_item_preview.gd -- --scene=res://scenes/prefabs/bat.tscn --out=<file.png> [--aim] [--view]
##
## The stand-in figure should hold the item by its carrying grip, drawn as the game draws it (M303.4:
## its scene cooked in memory). Exit code 1 when there is no figure, when what is in its hand is not
## exactly one copy of the item, or when it is a copy of the scene and not its cooked look.

var _item: Node3D
var _out := ""
var _frames := 0
# --view: the picture is what the holder sees in first person (CbItem.preview_view), not the figure.
var _view := false
var _arms: Node3D
var _held: Node3D
var _camera: Camera3D
# --cue=NAME: fired a second in (CbItem.fire_preview_cue); --after=SECONDS: the picture is taken that
# much later (0.2).
var _cue := ""
var _after := 0.2
var _seconds := 0.0
var _fired := false


func _initialize() -> void:
	var scene := ""
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--scene="):
			scene = arg.substr(8)
		elif arg.begins_with("--out="):
			_out = arg.substr(6)
		elif arg.begins_with("--cue="):
			_cue = arg.substr(6)
		elif arg.begins_with("--after="):
			_after = float(arg.substr(8))
	_item = (load(scene) as PackedScene).instantiate()
	_item.set_meta("cb_preview", true)
	root.add_child(_item)
	_item.set("preview_aim", OS.get_cmdline_user_args().has("--aim"))
	_item.set("preview_hold", true)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-50, 30, 0)
	root.add_child(light)
	var camera := Camera3D.new()
	root.add_child(camera)
	_camera = camera
	_view = OS.get_cmdline_user_args().has("--view")
	if _view:
		# Away from the item and its figure, so the picture has nothing else in it.
		var place := Node3D.new()
		place.position = Vector3(50, 0, 0)
		root.add_child(place)
		_arms = ClassDB.instantiate("CinderboxSkeleton")
		_arms.set("use_slot_color", false)
		_arms.set("body_color", Color(0.75, 0.78, 0.82))
		place.add_child(_arms)
		_held = Node3D.new()
		place.add_child(_held)
	camera.look_at_from_position(Vector3(-0.6, 0.5, -2.4), Vector3(0.6, -0.1, 0))


func _process(delta: float) -> bool:
	_frames += 1
	_seconds += delta
	if _view:
		var seen: Dictionary = _item.call("preview_view", _arms, _held)
		if seen.has("eye"):
			_camera.global_transform = (_arms.get_parent() as Node3D).global_transform * (seen["eye"] as Transform3D)
			_camera.fov = seen["fov"]
			_camera.near = 0.01
		elif _frames > 60:
			printerr("no first-person view: preview_view said nothing")
			quit(1)
			return true
	if _cue != "" and not _fired and _seconds >= 1.0:
		_fired = true
		_item.call("fire_preview_cue", _cue)
	# (Long enough for the copy in the hand to have been made again a few times.)
	if _frames < 100 or (_cue != "" and _seconds < 1.0 + _after):
		return false
	var figure: Node = null
	for child in _item.get_children(true):
		if child.name == "HoldPreview":
			figure = child
	if figure == null:
		printerr("no figure: the preview did not start")
		quit(1)
		return true
	print("figure at ", (figure as Node3D).position)
	# One copy of the item in the hand (a whole copy of the scene, under the preview's own
	# director), with as many meshes as the item has: no more.
	var own := _item.find_children("*", "MeshInstance3D", true, true).size()
	var kept := _item.get_children(false)
	var copies := 0
	var parts := 0
	var copy: Node3D = null
	for child in _item.get_children(true):
		if not kept.has(child) and child != figure and not child.is_queued_for_deletion():
			copies += 1
			copy = child.get_node_or_null("player_0/RightHand/Item")
			if copy != null:
				for mesh in copy.find_children("*", "MeshInstance3D", true, false):
					# (What a reaction added since, a flash, is not the item's.)
					if mesh.owner == copy or mesh.owner == null and mesh.get_parent() == copy or copy.is_ancestor_of(mesh) and mesh.scene_file_path == "" and not mesh.has_meta("cb_added"):
						parts += 1
	# (M303.4) What the game draws: the scene cooked in memory, one node and its rules' nodes.
	var drawn: Dictionary = CbPackageFile.describe_drawn(copy) if copy != null else {}
	if not drawn.is_empty():
		parts = int(drawn["meshes"])
	print("copies in the hand: %d, %s, with %d meshes (the item has %d)" % [copies,
		"its cooked look (one node, %d rules node(s))" % drawn["rules"] if not drawn.is_empty() else "a copy of its scene", parts, own])
	if copies != 1 or copy == null or (_cue == "" and parts != own):
		printerr("the copy in the hand is not one copy of the item")
		quit(1)
		return true
	if drawn.is_empty():
		printerr("the hand holds a copy of the scene, not what the game draws (its cooked look): see the warning above")
		quit(1)
		return true
	# An item whose other hand is at a marker: that hand is at the marker of the copy in the hand
	# (within a few centimetres: the wrist is at the marker, or the palm when it is turned with it).
	var other := _item.get_node_or_null(_item.get("other_grip")) as Node3D if int(_item.get("other_hand")) in [1, 2] else null
	if other != null:
		var marker: Vector3 = copy.global_transform * (_item.global_transform.affine_inverse() * other.global_position)
		var hand: Vector3 = figure.call("get_joint_global_transform", "LeftHand").origin
		print("the other hand is %.0f mm from its marker" % (hand.distance_to(marker) * 1000.0))
		if hand.distance_to(marker) > 0.12:
			printerr("the other hand is not at its marker")
			quit(1)
			return true
	if _out != "":
		root.get_texture().get_image().save_png(_out)
	quit(0)
	return true
