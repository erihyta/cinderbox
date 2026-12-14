extends SceneTree
## Checks a map's terrain (src/godot/terrain.h), made with Terrain3D as a modder's is: regions saved in a
## folder, heights, two textures and a hole painted, a colour, plants of both kinds.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_terrain.gd
##
## (With a window it checks the ground at a terrain's outer edges too: the plugin has that from its shader.)
##
## - The map's bake: height fields whose ground is the terrain's at every point, its triangles the ones the
##   plugin draws, its hole a hole, and near an outer edge what the plugin makes of it there.
## - The package: the same terrain built of it, in the tree, with no folder and no file of its own: each height
##   the one that is walked on, what is painted, its plants.
##
## Exit code 0 when everything held.

const DIR := "user://check_terrain"
const SIZE := 64
const PLACES := [Vector2i(0, 0), Vector2i(1, 0), Vector2i(0, 1), Vector2i(-3, -1)]
const SPACING := 2.0

var _failures := 0


func _check(ok: bool, what: String, detail := "") -> void:
	print(("ok    " if ok else "FAIL  ") + what + ("" if ok or detail.is_empty() else ": " + detail))
	_failures += 0 if ok else 1


func _add(parent: Node, node: Node, name: String) -> Node:
	node.name = name
	parent.add_child(node)
	node.owner = parent if parent.owner == null else parent.owner
	return node


func _height(x: int, z: int) -> float:
	return sin(x * 0.21) * 3.0 + cos(z * 0.17 + x * 0.05) * 4.0 + float((x * 7 + z * 13) % 5) * 0.11


func _picture(color: Color) -> ImageTexture:
	var image := Image.create(64, 64, true, Image.FORMAT_RGBA8)
	image.fill(color)
	image.generate_mipmaps()
	return ImageTexture.create_from_image(image)


## A map with a terrain in it; its regions are files (as Terrain3D saves them) in DIR.
func _level() -> CbMap:
	DirAccess.make_dir_recursive_absolute(DIR)
	for file in DirAccess.get_files_at(DIR):
		DirAccess.remove_absolute(DIR.path_join(file))
	for place in PLACES:
		var heights := PackedFloat32Array()
		var painted := PackedInt32Array()
		for z in SIZE:
			for x in SIZE:
				heights.append(_height(place.x * SIZE + x, place.y * SIZE + z))
				# (Its texture, the one over it, how much of that; and in one place nothing at all.)
				var control := ((x / 8) % 2) << 27 | 1 << 22 | (z * 4) << 14
				if place == Vector2i(0, 0) and x >= 20 and x < 23 and z == 30:
					control |= 1 << 2
				painted.append(control)
		var region: Resource = ClassDB.instantiate("Terrain3DRegion")
		region.region_size = SIZE
		region.vertex_spacing = SPACING
		region.height_map = Image.create_from_data(SIZE, SIZE, false, Image.FORMAT_RF, heights.to_byte_array())
		region.control_map = Image.create_from_data(SIZE, SIZE, false, Image.FORMAT_RF, painted.to_byte_array())
		if place == Vector2i(1, 0):
			var color := Image.create(SIZE, SIZE, false, Image.FORMAT_RGBA8)
			color.fill(Color(0.8, 0.5, 0.4, 0.5))
			color.generate_mipmaps()
			region.color_map = color
		if place == Vector2i(0, 0):
			var cards: Array[Transform3D] = []
			var tints := PackedColorArray()
			for i in 12:
				cards.append(Transform3D(Basis(Vector3.UP, i), Vector3(4 + i * 2, 1, 9)))
				tints.append(Color(1, 1.0 - i * 0.05, 1))
			var bushes: Array[Transform3D] = [Transform3D(Basis(), Vector3(5, 2, 5))]
			region.instances = {0: {Vector2i(0, 0): [cards, tints, true]}, 1: {Vector2i(0, 0): [bushes, PackedColorArray([Color.WHITE]), true]}}
		region.location = place
		ResourceSaver.save(region, DIR.path_join(Terrain3DUtil.location_to_filename(place)), ResourceSaver.FLAG_COMPRESS)

	var map := CbMap.new()
	map.name = "Hills"
	_add(map, CbSpawn.new(), "Spawn")
	var assets: Resource = ClassDB.instantiate("Terrain3DAssets")
	for color in [Color(0.2, 0.5, 0.1, 0.4), Color(0.5, 0.4, 0.3, 0.7)]:
		var texture: Resource = ClassDB.instantiate("Terrain3DTextureAsset")
		texture.id = assets.get_texture_count()
		texture.name = "Ground%d" % texture.id
		texture.albedo_texture = _picture(color)
		texture.normal_texture = _picture(Color(0.5, 0.5, 1, 0.8))
		texture.uv_scale = 0.2
		assets.set_texture_asset(texture.id, texture)
	var tuft: Resource = ClassDB.instantiate("Terrain3DMeshAsset")
	tuft.name = "Tuft"
	tuft.generated_type = 1
	tuft.lod0_range = 60.0
	assets.set_mesh_asset(0, tuft)
	var bush := Node3D.new()
	bush.name = "Bush"
	for lod in 2:
		var leaves := MeshInstance3D.new()
		var ball := ArrayMesh.new()
		var shape := SphereMesh.new()
		shape.radial_segments = 12 >> lod
		shape.rings = 6 >> lod
		ball.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, shape.get_mesh_arrays())
		leaves.mesh = ball
		_add(bush, leaves, "BushLOD%d" % lod)
	var packed := PackedScene.new()
	packed.pack(bush)
	bush.free()
	var shrub: Resource = ClassDB.instantiate("Terrain3DMeshAsset")
	shrub.name = "Bush"
	shrub.id = 1
	shrub.scene_file = packed
	shrub.lod0_range = 25.0
	assets.set_mesh_asset(1, shrub)
	var material: Resource = ClassDB.instantiate("Terrain3DMaterial")
	material._shader_parameters = {"ground_level": -2.0, "region_blend": 0.25, "blend_sharpness": 0.4}
	var terrain: Node3D = ClassDB.instantiate("Terrain3D")
	terrain.material = material
	terrain.assets = assets
	terrain.vertex_spacing = SPACING
	terrain.data_directory = DIR
	_add(map, terrain, "Terrain3D")
	return map


## The ground of a baked map at a point of a triangle: by the height field's own cells, as Box3D cuts them.
func _solid(pieces: Array, at: Vector3) -> float:
	for piece in pieces:
		if piece.kind != "height_field":
			continue
		var euler: Vector3 = piece.rotation
		var local: Vector3 = Basis.from_euler(euler).inverse() * (at - piece.center)
		var columns: int = piece.count.x
		var rows: int = piece.count.y
		var c: float = local.x / piece.scale.x
		var r: float = local.z / piece.scale.z
		if c < -0.001 or r < -0.001 or c > columns - 0.999 or r > rows - 0.999:
			continue
		var column := clampi(int(floorf(c + 0.0005)), 0, columns - 2)
		var row := clampi(int(floorf(r + 0.0005)), 0, rows - 2)
		c -= column
		r -= row
		var h := func(dc: int, dr: int) -> float: return piece.heights[(row + dr) * columns + column + dc]
		# (Its two triangles meet along the cell's 12 and 21: src/height_field.c.)
		if c + r <= 1.0:
			return h.call(0, 0) + (h.call(1, 0) - h.call(0, 0)) * c + (h.call(0, 1) - h.call(0, 0)) * r
		return h.call(1, 1) + (h.call(0, 1) - h.call(1, 1)) * (1.0 - c) + (h.call(1, 0) - h.call(1, 1)) * (1.0 - r)
	return NAN


func _initialize() -> void:
	await process_frame
	if not ClassDB.class_exists("Terrain3D"):
		_check(false, "the game has Terrain3D (addons/terrain_3d: cmake puts it there)")
		quit(1)
		return
	var map := _level()
	var baked: Dictionary = map.bake()
	_check(baked.ok and baked.warnings.is_empty(), "the map bakes", str(baked.get("error"), baked.get("warnings")))
	var fields: Array = baked.get("pieces", []).filter(func(p): return p.kind == "height_field")
	_check(fields.size() == 3, "four regions are three height fields: two side by side one, the others one each", str(fields.size()))
	var holes := 0
	for field in fields:
		holes += int(field.holes)
	# (A hole of three points in a row: the cells around them, 4 by 2. And the last cells of a region that has
	# another on one side of its corner alone.)
	_check(holes >= 8, "... with the hole", str(holes))

	# The terrain as the modder has it, in the tree: what the plugin itself says of it.
	var camera := Camera3D.new()
	camera.position = Vector3(60, 60, 60)
	root.add_child(camera)
	root.add_child(map)
	await process_frame
	var own: Object = map.get_node("Terrain3D").data
	var material: Resource = map.get_node("Terrain3D").material
	material.get_property_list() # (what the plugin knows its shader's values by)
	if material.get("region_blend") == null:
		# (With no renderer it has none of them, and does not run the ground to its level: nor does ours then.)
		_check(absf(_solid(fields, Vector3.ZERO) + 2.0) < 0.01, "at an outer corner the ground is at the level around it", str(_solid(fields, Vector3.ZERO)))
		material.world_background = 0
		fields = map.bake().pieces.filter(func(p): return p.kind == "height_field")
	var worst := 0.0
	var worst_triangle := 0.0
	var wrong := 0
	for place in PLACES:
		for z in SIZE - 1:
			for x in SIZE - 1:
				var corner := Vector3(place.x * SIZE + x, 0, place.y * SIZE + z) * SPACING
				var there: float = own.get_surface_height(corner)
				if is_nan(there):
					wrong += 0 if place == Vector2i(0, 0) else 1
					continue
				worst = maxf(worst, absf(_solid(fields, corner) - there))
				# The middle of each of the two triangles it draws: they meet from this corner to the opposite one.
				var a := there
				var b: float = own.get_surface_height(corner + Vector3(1, 0, 1) * SPACING)
				for side in [Vector3(1, 0, 0), Vector3(0, 0, 1)]:
					var c: float = own.get_surface_height(corner + side * SPACING)
					if is_nan(b) or is_nan(c):
						continue
					var middle: Vector3 = corner + (Vector3(1, 0, 1) + side) * SPACING / 3.0
					worst_triangle = maxf(worst_triangle, absf(_solid(fields, middle) - (a + b + c) / 3.0))
	# (At its edges the plugin adds up in single precision what ours does in double.)
	var near := 0.002 if material.get("region_blend") == null else 0.02
	_check(worst < near and wrong == 0, "every point of the ground is where the plugin has it", "%.4f m apart at most, %d holes that are none" % [worst, wrong])
	_check(worst_triangle < near, "... and every triangle the one it draws", "%.4f m apart at most" % worst_triangle)

	var whole: Dictionary = CbPackageFile.baked_scene(map, "map")
	var said := "; ".join(whole.get("not_shown", PackedStringArray()))
	_check(whole.has("built") and said.is_empty(), "the terrain is baked whole", String(whole.get("error", "")) + said)
	if not whole.has("built"):
		quit(1)
		return
	_check((whole.differences as PackedStringArray).is_empty(), "... every property and region as the scene's", "; ".join(whole.differences))
	var built: Node = whole.built
	var terrain: Node3D = built.get_node("Terrain3D")
	_check(terrain.data_directory == "" and terrain.collision_mode == 0, "... with no folder, and no collision of the plugin's")
	map.visible = false
	root.add_child(built)
	await process_frame
	await process_frame
	_check(terrain.data.get_region_count() == PLACES.size() and terrain.region_size == SIZE and not terrain.has_meta("cb_regions"),
		"in the tree it has its regions", str(terrain.data.get_region_count()))
	var apart := 0.0
	var paint := 0
	var off_grid := 0
	for place in PLACES:
		for z in range(0, SIZE, 3):
			for x in range(0, SIZE, 3):
				var at := Vector3(place.x * SIZE + x, 0, place.y * SIZE + z) * SPACING
				paint += int(own.get_control(at) != terrain.data.get_control(at))
				var was: float = own.get_height(at)
				var now: float = terrain.data.get_height(at)
				if is_nan(was) != is_nan(now):
					paint += 1
				elif not is_nan(was):
					apart = maxf(apart, absf(was - now))
					var raw: float = terrain.data.get_region(place).height_map.get_pixel(x, z).r
					off_grid += int(raw * 1024.0 != roundf(raw * 1024.0))
	_check(apart < 0.0006 and off_grid == 0, "... its heights on the simulation's grid, half a millimetre off at most", "%.5f, %d off the grid" % [apart, off_grid])
	_check(paint == 0, "... what is painted, to the bit", str(paint))
	var color: Color = terrain.data.get_color(Vector3(SIZE + 5, 0, 5) * SPACING)
	_check(absf(color.r - 0.8) < 0.01 and terrain.data.get_color(Vector3(5, 0, 5) * SPACING).r == 1.0, "... its colour, and none where none was", str(color))
	var shrub: Object = terrain.assets.get_mesh_asset(1)
	_check(terrain.assets.get_texture_count() == 2 and terrain.assets.get_mesh_count() == 2 and shrub.get_lod_count() == 2, "... its textures and its plants' meshes")
	var planted: Dictionary = terrain.data.get_region(Vector2i(0, 0)).instances
	_check(planted[0][Vector2i(0, 0)][0].size() == 12 and planted[1][Vector2i(0, 0)][0].size() == 1, "... its plants in the ground", str(planted.keys()))
	if DisplayServer.get_name() != "headless":
		_check(terrain.assets.get_mesh_asset(0).get_instance_count() == 12 and shrub.get_instance_count() == 1, "... and drawn")
	_check(terrain.get_camera() == camera, "... followed by the camera")

	# What a sheet or an animation may not set: a folder to read, say.
	var none := map.duplicate() as Node
	none.get_node("Terrain3D").data_directory = ""
	var empty: Dictionary = CbPackageFile.baked_scene(none, "map")
	_check("; ".join(empty.get("not_shown", PackedStringArray())).contains("no data directory"), "a terrain with no folder is said", str(empty.get("not_shown")))
	if empty.has("built"):
		empty.built.free()
	none.free()
	map.free()
	built.free()
	camera.free()
	print("check_terrain: ", "ok" if _failures == 0 else "%d FAILED" % _failures)
	quit(0 if _failures == 0 else 1)
