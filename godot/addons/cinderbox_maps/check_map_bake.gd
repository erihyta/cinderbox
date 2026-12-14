extends SceneTree
## Checks a map as its package has it (src/godot/scene_bake.h, a scene for a map): a level with much in it,
## built by our code and compared with its scene, property by property, though no code names a property of
## any of it: a sky, fog and glow, a sun, a fog volume, a reflection probe, a grid of a mesh library, many
## of one mesh, CSG shapes, decals, words, sprites, an animation. Its entities keep the numbers the baked
## map names them by; its colliders, joints and what only the simulation reads are not in it; its sky is
## read by the game and its own put back after.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_map_bake.gd
##   godot --path godot --resolution 1200x500 --script res://addons/cinderbox_maps/check_map_bake.gd -- [--out=F.png]
##
## With a window the two are also drawn side by side and the pictures compared (left: the scene, right:
## what is built of its package). Exit code 1 if any of it does not hold.

var _failures := 0
var _frame := 0
var _viewports: Array[SubViewport] = []


func _check(ok: bool, what: String, detail := "") -> void:
	print("  %-78s %s%s" % [what, "ok" if ok else "FAIL", "" if ok or detail == "" else "  (" + detail.left(2000) + ")"])
	if not ok:
		_failures += 1


func _add(to: Node, node: Node, name: String, at := Vector3.ZERO) -> Node:
	node.name = name
	if node is Node3D:
		node.position = at
	to.add_child(node)
	return node


func _box(size: Vector3, color: Color) -> MeshInstance3D:
	var made := MeshInstance3D.new()
	made.mesh = BoxMesh.new()
	made.mesh.size = size
	var paint := StandardMaterial3D.new()
	paint.albedo_color = color
	made.material_override = paint
	return made


func _picture(side: int, how: Callable) -> ImageTexture:
	var image := Image.create(side, side, false, Image.FORMAT_RGBA8)
	for y in side:
		for x in side:
			image.set_pixel(x, y, how.call(float(x) / side, float(y) / side))
	image.generate_mipmaps()
	return ImageTexture.create_from_image(image)


func _level() -> Node3D:
	var root := CbMap.new()
	root.name = "Level"
	# The sky, the fog, the light.
	var world := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	env.sky = Sky.new()
	var dusk := ProceduralSkyMaterial.new()
	dusk.sky_top_color = Color(0.05, 0.06, 0.2)
	dusk.sky_horizon_color = Color(0.6, 0.3, 0.3)
	dusk.ground_horizon_color = Color(0.4, 0.25, 0.3)
	env.sky.sky_material = dusk
	env.ambient_light_energy = 0.6
	env.fog_enabled = true
	env.fog_light_color = Color(0.5, 0.35, 0.45)
	env.fog_density = 0.03
	env.fog_sky_affect = 0.2
	env.glow_enabled = true
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	world.environment = env
	_add(root, world, "World")
	var moon := DirectionalLight3D.new()
	moon.light_color = Color(0.6, 0.7, 1.0)
	moon.light_energy = 0.8
	moon.shadow_enabled = true
	_add(root, moon, "Moon", Vector3(0, 5, 0))
	moon.rotation = Vector3(-0.9, 0.7, 0)
	var mist := FogVolume.new()
	mist.size = Vector3(4, 1, 4)
	mist.material = FogMaterial.new()
	mist.material.density = 0.4
	_add(root, mist, "Mist", Vector3(2, 0.5, 0))
	var probe := ReflectionProbe.new()
	probe.size = Vector3(8, 4, 8)
	_add(root, probe, "Probe", Vector3(0, 1, 0))

	# The ground: a static body, its collider the simulation's alone.
	var checks := _picture(64, func(u, v): return Color(0.5, 0.5, 0.45) if (int(u * 4) + int(v * 4)) % 2 == 0 else Color(0.3, 0.32, 0.35))
	var ground := CbBody.new()
	ground.set("static", true)
	_add(root, ground, "Ground")
	var floor_look := _box(Vector3(16, 0.2, 16), Color.WHITE)
	floor_look.material_override.albedo_texture = checks
	floor_look.material_override.uv1_triplanar = true
	_add(ground, floor_look, "Look", Vector3(0, -0.1, 0))
	var solid := CollisionShape3D.new()
	solid.shape = BoxShape3D.new()
	solid.shape.size = Vector3(16, 0.2, 16)
	_add(ground, solid, "Shape", Vector3(0, -0.1, 0))

	# Entities: a crate, and a wall of two pieces, each with its look.
	var crate := CbEntity.new()
	_add(root, crate, "Crate", Vector3(-1.5, 0.5, 1))
	var body := CbBody.new()
	_add(crate, body, "Body")
	_add(body, _box(Vector3.ONE, Color(0.6, 0.4, 0.2)), "Look")
	var crate_shape := CollisionShape3D.new()
	crate_shape.shape = BoxShape3D.new()
	_add(body, crate_shape, "Shape")
	var wall := CbEntity.new()
	wall.breakable = true
	_add(root, wall, "Wall", Vector3(1.5, 0, -2))
	for i in 2:
		var piece := CbBody.new()
		_add(wall, piece, "Piece%d" % i, Vector3(i * 1.0, 0.5, 0))
		_add(piece, _box(Vector3.ONE, Color(0.5 + 0.2 * i, 0.5, 0.5)), "Look")
		var shape := CollisionShape3D.new()
		shape.shape = BoxShape3D.new()
		_add(piece, shape, "Shape")
	var spawn := CbSpawn.new()
	_add(root, spawn, "Spawn", Vector3(0, 1, 3))

	# What levels are built of in Godot.
	var library := MeshLibrary.new()
	for id in [0, 1, 5]: # (numbered with gaps, as one left by its maker)
		library.create_item(id)
		library.set_item_name(id, "tile%d" % id)
		var tile := BoxMesh.new()
		tile.size = Vector3(0.9, 0.3 + 0.1 * id, 0.9)
		var paint := StandardMaterial3D.new()
		paint.albedo_color = Color.from_hsv(id * 0.15, 0.6, 0.7)
		tile.material = paint
		library.set_item_mesh(id, tile)
		library.set_item_shapes(id, [BoxShape3D.new(), Transform3D()])
	var grid := GridMap.new()
	grid.mesh_library = library
	grid.cell_size = Vector3.ONE
	for x in 4:
		for z in 3:
			grid.set_cell_item(Vector3i(x - 6, 0, z - 5), [0, 1, 5][(x + z) % 3], [0, 10, 16, 22][x])
	_add(root, grid, "Tiles")
	var many := MultiMeshInstance3D.new()
	many.multimesh = MultiMesh.new()
	many.multimesh.transform_format = MultiMesh.TRANSFORM_3D
	many.multimesh.use_colors = true
	many.multimesh.mesh = SphereMesh.new()
	many.multimesh.mesh.radius = 0.15
	many.multimesh.mesh.height = 0.3
	many.multimesh.mesh.material = StandardMaterial3D.new()
	many.multimesh.mesh.material.vertex_color_use_as_albedo = true
	many.multimesh.instance_count = 30
	for i in 30:
		many.multimesh.set_instance_transform(i, Transform3D(Basis(), Vector3(sin(i) * 3, 0.15, 3 + cos(i * 1.7) * 2)))
		many.multimesh.set_instance_color(i, Color.from_hsv(i / 30.0, 0.8, 1))
	_add(root, many, "Pebbles")
	var arch := CSGCombiner3D.new()
	_add(root, arch, "Arch", Vector3(-3, 1, -1))
	var block := CSGBox3D.new()
	block.size = Vector3(2, 2, 0.6)
	_add(arch, block, "Block")
	var hole := CSGCylinder3D.new()
	hole.operation = CSGShape3D.OPERATION_SUBTRACTION
	hole.radius = 0.6
	hole.height = 2
	hole.sides = 24
	hole.rotation.x = PI / 2
	_add(arch, hole, "Hole", Vector3(0, -0.4, 0))
	hole.rotation.x = PI / 2
	var slab := CSGPolygon3D.new()
	slab.polygon = PackedVector2Array([Vector2(0, 0), Vector2(1, 0), Vector2(0.5, 1)])
	_add(root, slab, "Slab", Vector3(3.5, 0, 0))
	var sign := Sprite3D.new()
	sign.texture = checks
	sign.pixel_size = 0.015
	_add(root, sign, "Sign", Vector3(0, 1.8, -2))
	var words := Label3D.new()
	words.text = "EXIT"
	words.modulate = Color(0.4, 1, 0.6)
	_add(root, words, "Words", Vector3(0, 2.6, -2))
	var stain := Decal.new()
	stain.texture_albedo = checks
	stain.size = Vector3(1.5, 1, 1.5)
	stain.modulate = Color(1, 0.3, 0.3)
	_add(root, stain, "Stain", Vector3(0, 0, 1.5))
	var lamp := OmniLight3D.new()
	lamp.light_color = Color(1, 0.7, 0.3)
	lamp.light_energy = 4
	lamp.shadow_enabled = true
	_add(root, lamp, "Lamp", Vector3(-1, 2, 0))
	var player := AnimationPlayer.new()
	var flicker := Animation.new()
	var t := flicker.add_track(Animation.TYPE_VALUE)
	flicker.track_set_path(t, "Lamp:light_energy")
	flicker.track_insert_key(t, 0.0, 4.0)
	flicker.track_insert_key(t, 1.0, 1.0)
	var animations := AnimationLibrary.new()
	animations.add_animation("flicker", flicker)
	player.add_animation_library("", animations)
	_add(root, player, "Player")
	return root


func _looks_of(node: Node, out := {}) -> Dictionary:
	if node.has_meta("cb_look"):
		out[int(node.get_meta("cb_look"))] = node.name
	for child in node.get_children():
		_looks_of(child, out)
	return out


func _initialize() -> void:
	await process_frame
	var scene := _level()
	var baked: Dictionary = CbPackageFile.baked_scene(scene, "map")
	var said := "; ".join(baked.get("not_shown", PackedStringArray()))
	_check(baked.has("built") and said == "", "a level with much in it is baked whole", String(baked.get("error", "")) + said)
	if not baked.has("built"):
		scene.free()
		_finish()
		return
	var built: Node = baked["built"]
	_check((baked["differences"] as PackedStringArray).is_empty(), "... built by our code: every property as the scene's", "; ".join(baked["differences"]))
	_check(_looks_of(built) == {0: &"Crate", 1: &"Wall", 2: &"Piece0", 3: &"Piece1"}, "... its entities and pieces by the baked map's numbers", str(_looks_of(built)))
	_check(built.find_children("*", "CollisionShape3D", true, false).is_empty() and built.get_node("Ground").get_class() == "Node3D" and built.get_node("Spawn").get_class() == "Node3D",
		"... nothing of the simulation's in it")
	var tiles := built.get_node("Tiles") as GridMap
	_check(tiles.get_used_cells().size() == 12 and tiles.mesh_library.get_item_list() == PackedInt32Array([0, 1, 5]) and tiles.mesh_library.get_item_shapes(0).is_empty(),
		"... a grid's cells, and its library without its collisions")

	# What a map may not bring is said, and the rest shown.
	var odd := _level()
	_add(odd, AudioStreamPlayer3D.new(), "Wind")
	_add(odd, Camera3D.new(), "Eye")
	var viewport := SubViewport.new()
	viewport.size = Vector2i(16, 16)
	_add(odd, viewport, "Screen")
	var strange: Dictionary = CbPackageFile.baked_scene(odd, "map")
	said = "; ".join(strange.get("not_shown", PackedStringArray()))
	_check(said.contains("Wind is a AudioStreamPlayer3D") and said.contains("Screen is a SubViewport") and not said.contains("Eye"), "what a map may not bring is said", said)
	if strange.has("built"):
		_check((strange["differences"] as PackedStringArray).is_empty(), "... and the rest is as it was", "; ".join(strange["differences"]))
		strange["built"].free()
	odd.free()

	# A city's worth of meshes, each with a material of its own over its mesh's (a property a node has only once
	# it has the mesh): the last as the first.
	var city := CbMap.new()
	var block := BoxMesh.new()
	var paint := StandardMaterial3D.new()
	paint.albedo_color = Color.RED
	for i in 5000:
		var house := MeshInstance3D.new()
		house.mesh = block
		house.set_surface_override_material(0, paint)
		_add(city, house, "House%d" % i)
	var whole: Dictionary = CbPackageFile.baked_scene(city, "map")
	_check(whole.has("built") and (whole["not_shown"] as PackedStringArray).is_empty() and (whole["differences"] as PackedStringArray).is_empty()
		and whole["built"].get_node("House4999").get_surface_override_material(0) != null, "5000 meshes with a material each over their own, all as they were",
		"; ".join((whole.get("not_shown", PackedStringArray()) as PackedStringArray).slice(0, 3)))
	if whole.has("built"):
		whole["built"].free()
	city.free()

	_skies(built)
	if DisplayServer.get_name() == "headless":
		scene.free()
		built.free()
		_finish()
		return
	for level in [scene, built]:
		var view := SubViewport.new()
		view.size = Vector2i(600, 500)
		view.own_world_3d = true
		view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		var eye := Camera3D.new()
		view.add_child(eye)
		view.add_child(level)
		root.add_child(view)
		eye.look_at_from_position(Vector3(1, 3.2, 7.5), Vector3(-0.3, 0.6, -1))
		_viewports.append(view)


## The game under a map with a sky, one with a sun alone, and none: whose sky and sun are lit.
func _skies(level: Node) -> void:
	var game: Node = load("res://game.tscn").instantiate()
	root.add_child(game)
	var own: Environment = game.get_node("WorldEnvironment").environment
	var lit := func() -> Array: return [game.get_node("WorldEnvironment").environment == own, game.get_node("Sun").visible]
	_check(own != null and lit.call() == [true, true], "the game has its own sky and sun")
	game._on_map_shown(level)
	_check(lit.call() == [false, false], "... a map with a sky takes both's place")
	var plain := Node3D.new()
	game._on_map_shown(plain)
	_check(lit.call() == [true, true], "... one with neither has them back")
	_add(plain, DirectionalLight3D.new(), "Sun")
	game._on_map_shown(plain)
	_check(lit.call() == [true, false], "... one with a sun alone takes the sun's")
	game._on_map_shown(null)
	_check(lit.call() == [true, true], "... and without a map they are there")
	plain.free()
	game.free()


func _process(_delta: float) -> bool:
	_frame += 1
	if _viewports.is_empty() or _frame < 60:
		return false
	var was := _viewports[0].get_texture().get_image()
	var now := _viewports[1].get_texture().get_image()
	var most := 0.0
	var off := 0
	for y in was.get_height():
		for x in was.get_width():
			var a := was.get_pixel(x, y)
			var b := now.get_pixel(x, y)
			var apart := maxf(absf(a.r - b.r), maxf(absf(a.g - b.g), absf(a.b - b.b)))
			most = maxf(most, apart)
			off += int(apart > 0.03)
	_check(off == 0, "drawn: the picture the scene itself makes", "%d pixels, the most %.3f apart" % [off, most])
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--out="):
			var both := Image.create(1200, 500, false, was.get_format())
			both.blit_rect(was, Rect2i(0, 0, 600, 500), Vector2i.ZERO)
			both.blit_rect(now, Rect2i(0, 0, 600, 500), Vector2i(600, 0))
			both.save_png(arg.trim_prefix("--out="))
	for viewport in _viewports:
		viewport.queue_free()
	_viewports.clear()
	_finish()
	return true


func _finish() -> void:
	print("check_map_bake: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)
