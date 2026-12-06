extends SceneTree
## Makes res://maps/test_ground.tscn and bakes it: everything example_arena.tscn has (a copy, so the
## two can change apart), its east wall opened onto bumpy terrain 40 m across, with a building-sized
## block (12 x 36 x 12 m) standing on it. The balls roll to a stop (rolling 0.05; the spawnable
## bouncy ball 0.03). Walls a grenade breaks: one of twelve bricks, one of concrete cut into 28
## chunks by the fracture tool, a great one (24 x 7 m, 150 chunks) across the north end, and a
## glued tower (40 chunks welded together) at its west side.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/make_test_ground.gd
##
## Then play it: cb_server --map test_ground (or the game's --host-local "--server-arg=--map test_ground").
## Running it again makes the scene anew from the arena: edits made to test_ground.tscn are lost.

const Fracture := preload("res://addons/cinderbox_maps/fracture.gd")
const OUT_SCENE := "res://maps/test_ground.tscn"
const OUT_MAP := "res://maps/test_ground.cbmap"
const TERRAIN_MESH := "res://maps/test_ground_terrain.res"
# The terrain: 81 by 81 points half a metre apart, east of the arena (x 20.5 to 60.5, z -20 to 20).
const POINTS := 81
const SPACING := 0.5
const ORIGIN := Vector3(40.5, 0.0, 0.0)


func _height(x: float, z: float) -> float:
	# Hills and dips up to about 3 m, fading to 0 at the arena's edge (its west side) so one walks on.
	var bumps := 1.6 * sin(x * 0.31) * cos(z * 0.27) + 0.7 * sin(x * 0.83 + z * 0.51) + 0.9 * cos(z * 0.19 - x * 0.12)
	var from_edge := clampf((x + 20.0) / 6.0, 0.0, 1.0)
	return (bumps + 1.2) * from_edge * from_edge * (3.0 - 2.0 * from_edge)


func _material(color: Color) -> StandardMaterial3D:
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	return material


# A breakable wall of concrete, a box of `size` cut by the fracture tool into `pieces` chunks.
func _cut_wall(wall_name: String, at: Vector3, size: Vector3, color: Color, pieces: int, seed: int, crowd: float) -> CbEntity:
	var wall := CbEntity.new()
	wall.breakable = true
	wall.name = wall_name
	wall.position = at
	var slab := BoxShape3D.new()
	slab.size = size
	var shape := CollisionShape3D.new()
	shape.name = "Shape"
	shape.shape = slab
	wall.add_child(shape)
	var look := MeshInstance3D.new()
	look.name = "Mesh"
	var mesh := BoxMesh.new()
	mesh.size = size
	mesh.material = _material(color)
	look.mesh = mesh
	wall.add_child(look)
	for chunk in Fracture.fracture(wall, pieces, seed, crowd).pieces:
		chunk.density = 60.0
		wall.add_child(chunk)
	wall.set_meta("cinderbox_fracture", {"pieces": pieces, "seed": seed, "crowd": crowd})
	return wall


func _initialize() -> void:
	var arena := load("res://maps/example_arena.tscn") as PackedScene
	var root := arena.instantiate() as Node3D
	root.name = "TestGround"
	var east := root.get_node_or_null("WallEast")
	if east != null:
		root.remove_child(east)
		east.free()

	# The terrain: its collision a height map, its look the same heights as triangles.
	var ground := CbBody.new()
	ground.set("static", true)
	ground.name = "Terrain"
	ground.position = ORIGIN
	root.add_child(ground)
	var heights := PackedFloat32Array()
	for z in POINTS:
		for x in POINTS:
			heights.append(_height((x - (POINTS - 1) / 2) * SPACING, (z - (POINTS - 1) / 2) * SPACING))
	var map := HeightMapShape3D.new()
	map.map_width = POINTS
	map.map_depth = POINTS
	map.map_data = heights
	var shape := CollisionShape3D.new()
	shape.name = "Shape"
	shape.shape = map
	shape.scale = Vector3(SPACING, 1.0, SPACING)
	ground.add_child(shape)
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	var half := (POINTS - 1) / 2
	var at := func(x: int, z: int) -> Vector3: return Vector3((x - half) * SPACING, heights[z * POINTS + x], (z - half) * SPACING)
	for z in POINTS - 1:
		for x in POINTS - 1:
			for p in [[x, z], [x + 1, z], [x, z + 1], [x + 1, z], [x + 1, z + 1], [x, z + 1]]:
				st.add_vertex(at.call(p[0], p[1]))
	st.index()
	st.generate_normals()
	# (Its mesh in a binary file of its own: as text in the scene it is a megabyte.)
	ResourceSaver.save(st.commit(), TERRAIN_MESH)
	var look := MeshInstance3D.new()
	look.name = "Mesh"
	look.mesh = load(TERRAIN_MESH)
	var grass := _material(Color(0.36, 0.52, 0.3))
	grass.cull_mode = BaseMaterial3D.CULL_DISABLED
	look.material_override = grass
	ground.add_child(look)

	# The tower: a block the size of a building, on the terrain (its foot below the ground there).
	var tower := CbBody.new()
	tower.set("static", true)
	tower.name = "Tower"
	var foot := 46.0
	tower.position = Vector3(foot, 18.0 + _height(foot - ORIGIN.x, -8.0) - 1.0, -8.0)
	var tower_box := BoxShape3D.new()
	tower_box.size = Vector3(12, 36, 12)
	var tower_shape := CollisionShape3D.new()
	tower_shape.name = "Shape"
	tower_shape.shape = tower_box
	tower.add_child(tower_shape)
	root.add_child(tower)
	var block := MeshInstance3D.new()
	block.name = "Mesh"
	var box := BoxMesh.new()
	box.size = Vector3(12, 36, 12)
	box.material = _material(Color(0.55, 0.52, 0.5))
	block.mesh = box
	tower.add_child(block)

	# A wall that breaks (a frag grenade's blast breaks it): 4 x 3 m, twelve bricks of 1 x 1 x 0.4 m.
	var wall := CbEntity.new()
	wall.breakable = true
	wall.name = "BrickWall"
	wall.position = Vector3(0, 1.5, -12)
	var whole := BoxShape3D.new()
	whole.size = Vector3(4, 3, 0.4)
	var whole_shape := CollisionShape3D.new()
	whole_shape.name = "Shape"
	whole_shape.shape = whole
	wall.add_child(whole_shape)
	var whole_look := MeshInstance3D.new()
	whole_look.name = "Mesh"
	var whole_mesh := BoxMesh.new()
	whole_mesh.size = Vector3(4, 3, 0.4)
	whole_mesh.material = _material(Color(0.62, 0.32, 0.24))
	whole_look.mesh = whole_mesh
	wall.add_child(whole_look)
	var brick_mesh := BoxMesh.new()
	brick_mesh.size = Vector3(0.98, 0.98, 0.4)
	brick_mesh.material = _material(Color(0.62, 0.32, 0.24))
	var dark := BoxMesh.new()
	dark.size = Vector3(0.98, 0.98, 0.4)
	dark.material = _material(Color(0.5, 0.25, 0.19))
	for row in 3:
		for column in 4:
			var brick := CbBody.new()
			brick.name = "Brick%d_%d" % [row, column]
			brick.rolling = 0.05
			brick.position = Vector3(-1.5 + column, -1.0 + row, 0)
			var brick_box := BoxShape3D.new()
			brick_box.size = Vector3(0.98, 0.98, 0.4)
			var brick_shape := CollisionShape3D.new()
			brick_shape.name = "Shape"
			brick_shape.shape = brick_box
			brick.add_child(brick_shape)
			var look_brick := MeshInstance3D.new()
			look_brick.name = "Mesh"
			look_brick.mesh = brick_mesh if (row + column) % 2 == 0 else dark
			brick.add_child(look_brick)
			wall.add_child(brick)
	root.add_child(wall)

	# A concrete wall cut by the fracture tool (the Fracture button does the same): 5 x 3.5 x 0.5 m in
	# 28 irregular chunks, crowded toward its middle.
	root.add_child(_cut_wall("ConcreteWall", Vector3(-8, 1.75, -12), Vector3(5, 3.5, 0.5), Color(0.66, 0.66, 0.63), 28, 5, 0.4))
	# A great one across the arena's north end, 11 m ahead of the spawn: 24 x 7 x 0.6 m in 150 chunks,
	# a little crowded toward its middle, for holes upon holes.
	root.add_child(_cut_wall("GreatWall", Vector3(0, 3.5, 15), Vector3(24, 7, 0.6), Color(0.6, 0.6, 0.64), 150, 11, 0.25))
	# A glued tower (CbEntity.glue): 2.5 x 6 x 2.5 m in 40 chunks, welded where they touch at
	# 20000 N, standing at its foot. It is bodies from the start: a hole lets what is above it sag,
	# crack and fall by its own physics.
	var glued := _cut_wall("GluedTower", Vector3(-12, 3, 8), Vector3(2.5, 6, 2.5), Color(0.72, 0.6, 0.45), 40, 3, 0.0)
	glued.glue = 20000.0
	root.add_child(glued)

	# Balls that roll to a stop: the props (0.05) and the spawnable kind's.
	var material := root.get_node_or_null("Templates/bouncy_ball/Body")
	if material != null:
		material.set("rolling", 0.03)

	for child in root.get_children():
		_own(child, root)
	var packed := PackedScene.new()
	packed.pack(root)
	var saved := ResourceSaver.save(packed, OUT_SCENE)
	var result: Dictionary = CinderboxMapBaker.new().bake(root, OUT_MAP)
	print("saved %s (%s); baked %s: %s statics, %s props, %s templates, %s bytes %s" % [OUT_SCENE, error_string(saved), OUT_MAP, result.get("statics"),
		result.get("props"), result.get("templates"), result.get("bytes"), result.get("error")])
	if result.get("warnings", []).size() > 0:
		print("warnings: ", result["warnings"])
	root.free()
	quit(0 if saved == OK and result.get("ok", false) else 1)


func _own(node: Node, owner: Node) -> void:
	node.owner = owner
	for child in node.get_children():
		_own(child, owner)
