extends SceneTree
## Checks what the map bake makes of entities (CbEntity) and their bodies (CbBody):
##   - an entity whose body is only a box, nothing else said of it: the map's prop list;
##   - one with shapes and a mesh: a template of its shapes, drawn by its own node ("#<n>"), placed
##     where it stands, turned with roll;
##   - a kind defined and not placed (`placed` off), placed by another entity naming it: one template,
##     its own look;
##   - one with two shapes and nothing to draw: its shapes;
##   - a static body alone: the level's; a body that moves alone: skipped, said;
##   - the look numbers are MapLookNodes' order (the entities), and a look copied has its mesh.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_map_bodies.gd
##
## Exit code 0 when everything held.

var _failures := 0


func _check(what: String, ok: bool, detail = "") -> void:
	print(("ok    " if ok else "FAIL  ") + what + ("" if ok or str(detail) == "" else ": " + str(detail)))
	if not ok:
		_failures += 1


func _box(parent: Node3D, name: String, size: Vector3, at: Transform3D) -> CollisionShape3D:
	var shape := BoxShape3D.new()
	shape.size = size
	var node := CollisionShape3D.new()
	node.name = name
	node.shape = shape
	node.transform = at
	parent.add_child(node)
	return node


func _mesh(parent: Node3D) -> void:
	var mesh := MeshInstance3D.new()
	mesh.mesh = BoxMesh.new()
	parent.add_child(mesh)


func _body(bodies: Array, name: String) -> Dictionary:
	for body in bodies:
		if body["name"] == name:
			return body
	return {}


# An entity of one body (the body's settings are its own).
func _entity(name: String) -> Array:
	var entity := CbEntity.new()
	entity.name = name
	var body := CbBody.new()
	body.name = "Body"
	entity.add_child(body)
	return [entity, body]


func _initialize() -> void:
	var root := Node3D.new()
	root.name = "BodiesMap"
	root.add_child(CbSpawn.new())
	var ground := CbBody.new()
	ground.name = "Ground"
	ground.set("static", true)
	_box(ground, "Shape", Vector3(20, 1, 20), Transform3D())
	root.add_child(ground)
	var loose := CbBody.new()
	loose.name = "Loose"
	_box(loose, "Shape", Vector3(1, 1, 1), Transform3D())
	root.add_child(loose)

	# Look node 0: a plain crate (the prop list).
	var plain: Array = _entity("Plain")
	_box(plain[1], "Shape", Vector3(0.8, 0.8, 0.8), Transform3D())
	root.add_child(plain[0])
	# Look node 1: a table, two shapes and a mesh, scaled, turned with roll.
	var table: Array = _entity("Table")
	table[1].mass = 20.0
	table[0].transform = Transform3D(Basis.from_euler(Vector3(0.1, 0.5, 0.25), EULER_ORDER_YXZ).scaled(Vector3(2, 2, 2)), Vector3(3, 1, 0))
	_box(table[1], "Top", Vector3(1, 0.1, 1), Transform3D(Basis(), Vector3(0, 0.5, 0)))
	_box(table[1], "Leg", Vector3(0.1, 1, 0.1), Transform3D())
	_mesh(table[1])
	root.add_child(table[0])
	# Look node 2: the same table elsewhere: its own template (its own look), the shape set shared.
	var table2 := table[0].duplicate() as CbEntity
	table2.name = "Table2"
	table2.position = Vector3(-3, 1, 0)
	root.add_child(table2)
	# Look node 3: a crate with a mesh: a template (drawn by its node).
	var crate: Array = _entity("Crate")
	_box(crate[1], "Shape", Vector3(0.5, 0.5, 0.5), Transform3D())
	_mesh(crate[1])
	root.add_child(crate[0])
	# Look node 4: a kind defined, not placed (a barrel, its mesh under the entity); 5: an entity placing it.
	var barrel: Array = _entity("Barrel")
	barrel[0].placed = false
	var barrel_shape := CollisionShape3D.new()
	barrel_shape.shape = CylinderShape3D.new()
	barrel[1].add_child(barrel_shape)
	_mesh(barrel[0])
	root.add_child(barrel[0])
	var placed := CbEntity.new()
	placed.name = "PlacedBarrel"
	placed.kind = "Barrel"
	placed.position = Vector3(0, 2, 4)
	root.add_child(placed)
	# Look node 6: an entity of two shapes, nothing to draw.
	var ell: Array = _entity("Ell")
	_box(ell[1], "Long", Vector3(2, 0.2, 0.5), Transform3D())
	_box(ell[1], "Up", Vector3(0.2, 1, 0.5), Transform3D(Basis(), Vector3(0.9, 0.5, 0)))
	ell[0].position = Vector3(0, 3, -4)
	root.add_child(ell[0])

	var looks: Array = [plain[0], table[0], table2, crate[0], barrel[0], placed, ell[0]]

	var result: Dictionary = CinderboxMapBaker.new().bake(root, "user://check_map_bodies.cbmap")
	_check("the bake succeeds", result["ok"], result["error"])
	_check("one plain crate in the prop list", int(result["props"]) == 1, result["props"])
	_check("the static body alone is the level's", int(result["statics"]) == 1, result["statics"])
	var said := false
	for warning in result.get("warnings", []):
		said = said or (str(warning).contains("Loose") and str(warning).contains("CbEntity"))
	_check("a body that moves, alone: skipped, said", said, result.get("warnings"))
	var bodies: Array = result.get("bodies", [])
	var t_table: Dictionary = _body(bodies, "Table")
	var t_table2: Dictionary = _body(bodies, "Table2")
	var t_crate: Dictionary = _body(bodies, "Crate")
	var t_barrel: Dictionary = _body(bodies, "Barrel")
	var t_ell: Dictionary = _body(bodies, "Ell")
	_check("the table: its two shapes, drawn by its node (look 1)", t_table.get("shapes") == 2 and t_table.get("look") == 1 and
		t_table.get("visual") == "#1", t_table)
	_check("the second table: drawn by its own node (look 2)", t_table2.get("look") == 2 and t_table2.get("shapes") == 2, t_table2)
	_check("the crate: its box, drawn by its node (look 3)", t_crate.get("shapes") == 1 and t_crate.get("look") == 3, t_crate)
	_check("the barrel kind: its cylinder, its own look (4)", t_barrel.get("shapes") == 1 and t_barrel.get("look") == 4, t_barrel)
	_check("the two-shaped entity: two shapes, nothing to draw of its own", t_ell.get("shapes") == 2 and t_ell.get("look") == -1, t_ell)
	_check("five instances: two tables, the crate, the barrel and the two-shaped one",
		int(result["instances"]) == 5, result["instances"])

	# The bake numbered the look nodes as a client will find them.
	var found: Array = []
	_walk(root, found)
	_check("MapLookNodes' order is the scene's", found == looks, found)

	# What a client draws for "#1": a copy of the table's node, with its mesh.
	var copy := table[0].duplicate() as Node3D
	var meshes := 0
	for child in copy.get_child(0).get_children():
		if child is MeshInstance3D:
			meshes += 1
	_check("a copy of the table has its one mesh", meshes == 1, meshes)
	copy.free()

	root.free()
	print("%d failure(s)" % _failures)
	quit(1 if _failures > 0 else 0)


func _walk(node: Node, out: Array) -> void:
	if node is CbEntity:
		out.append(node)
	for child in node.get_children():
		_walk(child, out)
