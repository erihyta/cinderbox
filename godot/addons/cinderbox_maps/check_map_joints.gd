extends SceneTree
## Checks what the map bake makes of joints (CbJoint): a rope from an entity to a static body alone
## (the level), a hinge from an entity's body to a post; a joint naming nothing, or a breakable's piece,
## or one body twice, is skipped and said.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_map_joints.gd
##
## Exit code 0 when everything held.

var _failures := 0


func _check(what: String, ok: bool, detail = "") -> void:
	print(("ok    " if ok else "FAIL  ") + what + ("" if ok or str(detail) == "" else ": " + str(detail)))
	if not ok:
		_failures += 1


func _box(parent: Node3D, size: Vector3) -> void:
	var shape := BoxShape3D.new()
	shape.size = size
	var node := CollisionShape3D.new()
	node.shape = shape
	parent.add_child(node)


func _static(root: Node3D, name: String, at: Vector3, size: Vector3) -> CbBody:
	var body := CbBody.new()
	body.name = name
	body.set("static", true)
	body.position = at
	_box(body, size)
	root.add_child(body)
	return body


func _entity(root: Node3D, name: String, at: Vector3, size: Vector3) -> CbEntity:
	var entity := CbEntity.new()
	entity.name = name
	entity.position = at
	var body := CbBody.new()
	body.name = "Body"
	_box(body, size)
	entity.add_child(body)
	root.add_child(entity)
	return entity


func _joint(root: Node3D, name: String, kind: int, a: NodePath, b: NodePath, at: Vector3) -> CbJoint:
	var joint := CbJoint.new()
	joint.name = name
	joint.kind = kind
	joint.body_a = a
	joint.body_b = b
	joint.position = at
	root.add_child(joint)
	return joint


func _initialize() -> void:
	var root := Node3D.new()
	root.name = "JointsMap"
	root.add_child(CbSpawn.new())
	_static(root, "Ground", Vector3(0, -0.5, 0), Vector3(20, 1, 20))
	_static(root, "Beam", Vector3(0, 6, 0), Vector3(4, 0.4, 0.4))
	_static(root, "Post", Vector3(5, 1.5, 0), Vector3(0.2, 3, 0.2))
	_entity(root, "Crate", Vector3(0, 3, 0), Vector3(0.6, 0.6, 0.6))
	_entity(root, "Door", Vector3(5.6, 1.2, 0), Vector3(1, 2, 0.1))
	var wall := CbEntity.new()
	wall.name = "Wall"
	wall.breakable = true
	wall.position = Vector3(-6, 1, 0)
	_box(wall, Vector3(2, 2, 0.2))
	var piece := CbBody.new()
	piece.name = "Piece"
	_box(piece, Vector3(2, 2, 0.2))
	wall.add_child(piece)
	root.add_child(wall)

	# A rope from the crate's top to the beam's foot: A at the joint, B at its end.
	var rope := _joint(root, "Rope", CbJoint.ROPE, NodePath("../Crate"), NodePath("../Beam"), Vector3(0, 3.3, 0))
	rope.end = Vector3(0, 2.5, 0)
	# A hinge of the door's body to the post, about the joint's Z: turned to stand up.
	var hinge := _joint(root, "Hinge", CbJoint.HINGE, NodePath("../Door/Body"), NodePath("../Post"), Vector3(5.1, 1.2, 0))
	hinge.rotation = Vector3(-PI / 2, 0, 0)
	_joint(root, "Nowhere", CbJoint.WELD, NodePath("../Crate"), NodePath("../Nothing"), Vector3())
	_joint(root, "ToPiece", CbJoint.WELD, NodePath("../Crate"), NodePath("../Wall/Piece"), Vector3())
	_joint(root, "Twice", CbJoint.WELD, NodePath("../Door"), NodePath("../Door/Body"), Vector3())

	var result: Dictionary = CinderboxMapBaker.new().bake(root, "user://check_map_joints.cbmap")
	_check("the bake succeeds", result["ok"], result["error"])
	_check("two joints made: the rope and the hinge", int(result.get("joints", -1)) == 2, result.get("joints"))
	var said := {}
	for warning in result.get("warnings", []):
		for name in ["Nowhere", "ToPiece", "Twice"]:
			if str(warning).contains(name):
				said[name] = str(warning)
	_check("a joint naming no node: skipped, said", said.has("Nowhere") and said["Nowhere"].contains("names no node"), said)
	_check("a joint naming a breakable's piece: skipped, said", said.has("ToPiece") and said["ToPiece"].contains("breakable"), said)
	_check("a joint of one body twice: skipped, said", said.has("Twice") and said["Twice"].contains("one body"), said)

	root.free()
	print("%d failure(s)" % _failures)
	quit(1 if _failures > 0 else 0)
