extends SceneTree
## Checks the generic bake on looks (src/godot/scene_bake.h): an item's scene with much in it, as its
## package's scene chunk, built by our code and compared with the scene, property by property, though no
## code names a property of any of it; then drawn as the game draws an item, with no node of its own,
## against the scene's nodes.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_look_bake.gd
##   godot --path godot --resolution 1200x500 --script res://addons/cinderbox_maps/check_look_bake.gd -- [--out=F.png]
##
## Materials with pictures (laid on from the sides, a normal map, the roughness of one channel), one of
## the game's own shaders with the pictures and values it takes, a mesh of arrays with two materials, a
## shape with many sides, particles with a ramp, a curve and noise, lights, a decal, words; an
## animation that turns, moves and fades. What the game does not show is said and the rest shown: a
## modder's own shader, a method an animation calls, a track out of the scene or at a number too large, a
## kind not approved. With a window the two are also drawn side by side and the pictures compared
## (left: Godot's nodes, right: as the game draws it). Exit code 1 if any of it does not hold.

var _failures := 0
var _frame := 0
var _viewports: Array[SubViewport] = []


func _check(ok: bool, what: String, detail := "") -> void:
	print("  %-72s %s%s" % [what, "ok" if ok else "FAIL", "" if ok or detail == "" else "  (" + detail.left(1500) + ")"])
	if not ok:
		_failures += 1


func _picture(side: int, how: Callable) -> ImageTexture:
	var image := Image.create(side, side, false, Image.FORMAT_RGBA8)
	for y in side:
		for x in side:
			image.set_pixel(x, y, how.call(float(x) / side, float(y) / side))
	image.generate_mipmaps()
	return ImageTexture.create_from_image(image)


func _add(to: Node, node: Node, name: String, at := Vector3.ZERO) -> Node:
	node.name = name
	if node is Node3D:
		node.position = at
	to.add_child(node)
	return node


func _scene() -> Node3D:
	var root := Node3D.new()
	root.name = "Thing"
	var bricks := _picture(128, func(u, v): return Color(0.7, 0.25 + 0.2 * float(int(v * 8) % 2), 0.15) if fmod(u * 4 + 0.5 * float(int(v * 8) % 2), 1.0) > 0.08 else Color(0.8, 0.8, 0.75))
	var bumps := _picture(64, func(u, v): return Color(0.5 + 0.4 * sin(u * 25.0), 0.5 + 0.4 * sin(v * 25.0), 1.0))
	var rough := _picture(64, func(u, v): return Color(u, v, 0.0))

	var wall := MeshInstance3D.new()
	wall.mesh = BoxMesh.new()
	var brick := StandardMaterial3D.new()
	brick.albedo_texture = bricks
	brick.uv1_triplanar = true
	brick.uv1_scale = Vector3(1.5, 1.5, 1.5)
	brick.normal_enabled = true
	brick.normal_texture = bumps
	brick.roughness_texture = rough
	brick.roughness_texture_channel = BaseMaterial3D.TEXTURE_CHANNEL_GREEN
	brick.clearcoat_enabled = true
	brick.rim_enabled = true
	wall.material_override = brick
	_add(root, wall, "Wall", Vector3(-2.2, 0, 0))

	var orb := MeshInstance3D.new()
	var ball := SphereMesh.new()
	ball.radius = 0.5
	ball.height = 1.0
	ball.radial_segments = 24
	var shield := ShaderMaterial.new()
	shield.shader = load("res://shaders/flow.gdshader")
	shield.set_shader_parameter("picture", bricks)
	shield.set_shader_parameter("color", Color(0.3, 0.7, 1.0))
	shield.set_shader_parameter("speed", Vector2.ZERO)
	shield.set_shader_parameter("edge", 2.5)
	shield.set_shader_parameter("times", Vector2(2, 1))
	ball.material = shield
	orb.mesh = ball
	orb.transparency = 0.1
	_add(root, orb, "Orb", Vector3(-0.9, 0, 0))

	# A mesh of arrays, as a model brings: two surfaces, each its material, one by its vertex colours.
	var model := ArrayMesh.new()
	var torus := TorusMesh.new()
	torus.inner_radius = 0.2
	torus.outer_radius = 0.5
	model.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, torus.get_mesh_arrays())
	var prism := PrismMesh.new()
	prism.size = Vector3(0.5, 0.5, 0.5)
	var arrays := prism.get_mesh_arrays()
	var colors := PackedColorArray()
	for v in arrays[Mesh.ARRAY_VERTEX]:
		colors.append(Color(float(v.x > 0), float(v.y > 0), 0))
	arrays[Mesh.ARRAY_COLOR] = colors
	model.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var gold := StandardMaterial3D.new()
	gold.albedo_color = Color(1, 0.8, 0.3)
	gold.metallic = 0.6
	gold.roughness = 0.4
	model.surface_set_material(0, gold)
	var ground := ShaderMaterial.new()
	ground.shader = load("res://shaders/blend.gdshader")
	ground.set_shader_parameter("picture", bricks)
	ground.set_shader_parameter("picture_red", rough)
	ground.set_shader_parameter("picture_green", bumps)
	ground.set_shader_parameter("size", 0.5)
	model.surface_set_material(1, ground)
	var ring := MeshInstance3D.new()
	ring.mesh = model
	ring.rotation = Vector3(1.1, 0.3, 0)
	_add(root, ring, "Ring", Vector3(0.4, 0, 0))

	var sign := MeshInstance3D.new()
	var board := QuadMesh.new()
	board.size = Vector2(0.6, 0.6)
	var paint := ORMMaterial3D.new()
	paint.albedo_texture = bricks
	paint.orm_texture = rough
	paint.uv1_offset = Vector3(0.25, 0, 0)
	board.material = paint
	sign.mesh = board
	_add(root, sign, "Sign", Vector3(1.5, 0.25, 0))
	var words := Label3D.new()
	words.text = "Ünïcode"
	words.modulate = Color(1, 0.9, 0.2)
	words.pixel_size = 0.01
	_add(root, words, "Words", Vector3(1.5, -0.4, 0))
	var mark := Decal.new()
	mark.texture_albedo = rough
	mark.size = Vector3(0.6, 2, 0.6)
	mark.rotation.x = PI / 2
	_add(wall, mark, "Mark", Vector3(0.2, 0.1, 0.5))

	var lamp := OmniLight3D.new()
	lamp.light_color = Color(0.4, 1, 0.5)
	lamp.light_energy = 3.0
	lamp.omni_range = 2.0
	_add(root, lamp, "Lamp", Vector3(0.4, 0.9, 0.8))
	var beam := SpotLight3D.new()
	beam.light_energy = 4.0
	beam.spot_angle = 30.0
	beam.light_projector = bricks
	_add(root, beam, "Beam", Vector3(-2.2, 0, 2))

	var sparks := GPUParticles3D.new()
	sparks.amount = 40
	sparks.emitting = false
	sparks.one_shot = true
	var how := ParticleProcessMaterial.new()
	how.emission_shape = ParticleProcessMaterial.EMISSION_SHAPE_BOX
	how.emission_box_extents = Vector3(0.5, 0.1, 0.5)
	how.turbulence_enabled = true
	var ramp := GradientTexture1D.new()
	ramp.gradient = Gradient.new()
	ramp.gradient.add_point(0.5, Color.RED)
	how.color_ramp = ramp
	var shrink := CurveTexture.new()
	shrink.curve = Curve.new()
	shrink.curve.add_point(Vector2(0, 1), 0, -1)
	shrink.curve.add_point(Vector2(1, 0))
	how.scale_curve = shrink
	sparks.process_material = how
	var speck := QuadMesh.new()
	speck.size = Vector2(0.05, 0.05)
	var cloud := NoiseTexture2D.new()
	cloud.width = 64
	cloud.height = 64
	cloud.noise = FastNoiseLite.new()
	cloud.noise.seed = 1234567
	var smoke := StandardMaterial3D.new()
	smoke.albedo_texture = cloud
	smoke.billboard_mode = BaseMaterial3D.BILLBOARD_PARTICLES
	speck.material = smoke
	sparks.draw_pass_1 = speck
	_add(root, sparks, "Sparks", Vector3(0, 1, 0))

	var player := AnimationPlayer.new()
	var turn := Animation.new()
	turn.length = 1.0
	turn.loop_mode = Animation.LOOP_LINEAR
	var t := turn.add_track(Animation.TYPE_ROTATION_3D)
	turn.track_set_path(t, "Ring")
	turn.rotation_track_insert_key(t, 0.0, Quaternion.from_euler(Vector3(1.1, 0.3, 0)))
	turn.rotation_track_insert_key(t, 1.0, Quaternion.from_euler(Vector3(0.2, 1.5, 0)))
	t = turn.add_track(Animation.TYPE_VALUE)
	turn.track_set_path(t, "Wall:position")
	turn.track_insert_key(t, 0.0, Vector3(-2.2, 0, 0))
	turn.track_insert_key(t, 1.0, Vector3(-2.2, 0.6, 0))
	turn.track_set_interpolation_type(t, Animation.INTERPOLATION_CUBIC)
	t = turn.add_track(Animation.TYPE_BEZIER)
	turn.track_set_path(t, "Lamp:light_energy")
	turn.bezier_track_insert_key(t, 0.0, 3.0)
	turn.bezier_track_insert_key(t, 1.0, 0.0)
	t = turn.add_track(Animation.TYPE_VALUE)
	turn.track_set_path(t, "Wall:material_override:emission_energy_multiplier")
	turn.track_insert_key(t, 0.0, 1.0)
	turn.track_insert_key(t, 1.0, 3.0)
	var library := AnimationLibrary.new()
	library.add_animation("turn", turn)
	player.add_animation_library("", library)
	_add(root, player, "Player")
	return root


func _initialize() -> void:
	await process_frame
	var scene := _scene()
	var baked: Dictionary = CbPackageFile.baked_scene(scene, "look")
	var said := "; ".join(baked.get("not_shown", PackedStringArray()))
	_check(baked.has("built") and said == "", "a look with much in it is baked whole", String(baked.get("error", "")) + said)
	if baked.has("built"):
		_check((baked["differences"] as PackedStringArray).is_empty(), "... built by our code: every property as the scene's", "; ".join(baked["differences"]))
		_check(int(baked["pictures"]) == 3 and int(baked["meshes"]) == 1, "... its 3 pictures and its mesh's arrays, each once", "%s, %s" % [baked["pictures"], baked["meshes"]])
		(baked["built"] as Node).free()
	root.add_child(scene)
	var steps := [{"play": ["Player", "turn"]}, {"advance": 0.3}, {"set": ["Ring", "visible", false]}, {"advance": 0.4},
		{"set": ["Lamp", "light_color", Color.RED]}, {"set": ["Orb", "transparency", 0.5]}, {"set": ["Wall", "cast_shadow", 0]},
		{"set": ["Words", "text", "other"]}, {"set": ["Sparks", "amount", 12]}, {"set": ["Orb", "position", Vector3(0, 2, 0)]}]
	var apart: PackedStringArray = CbPackageFile.check_drawn_look(scene, steps)
	_check(apart.is_empty(), "drawn with no node, and given the same steps: the same as nodes", "; ".join(apart))
	_check(not CbPackageFile.check_drawn_look(scene, [{"set": ["Wall", "process_thread_group", 1]}]).is_empty(), "... what no package may set, no rule sets")
	root.remove_child(scene)

	# Said, and the rest shown.
	var own := Shader.new()
	own.code = "shader_type spatial; void fragment() { ALBEDO = vec3(1.0); }"
	var cases := [
		["a modder's own shader", func(s: Node) -> void: (s.get_node("Orb").mesh.material as ShaderMaterial).shader = own, "a shader that is not one of the game's",
			func(b: Node) -> bool: return b.get_node("Orb").mesh is SphereMesh],
		["an animation that calls a method", func(s: Node) -> void:
			var a: Animation = s.get_node("Player").get_animation("turn")
			var t := a.add_track(Animation.TYPE_METHOD)
			a.track_set_path(t, "Sparks")
			a.track_insert_key(t, 0.0, {"method": "queue_free", "args": []}), "not a method",
			func(b: Node) -> bool: return b.get_node("Player").get_animation("turn").get_track_count() == 4],
		["a track out of the scene", func(s: Node) -> void: _track(s, "../../Other:visible", false), "out of the scene",
			func(b: Node) -> bool: return b.get_node("Player").get_animation("turn").get_track_count() == 4],
		["a track at a script", func(s: Node) -> void: _track(s, "Wall:script", 1), "no property a package may set",
			func(b: Node) -> bool: return b.get_node("Player").get_animation("turn").get_track_count() == 4],
		["a track to two billion particles", func(s: Node) -> void: _track(s, "Sparks:amount", 2000000000), "past what it may be",
			func(b: Node) -> bool: return b.get_node("Player").get_animation("turn").get_track_count() == 4],
		["a whole number along a curve", func(s: Node) -> void:
			_track(s, "Words:font_size", 32)
			s.get_node("Player").get_animation("turn").track_set_interpolation_type(4, Animation.INTERPOLATION_CUBIC), "make it linear",
			func(b: Node) -> bool: return b.get_node("Player").get_animation("turn").get_track_count() == 4],
		["a web request", func(s: Node) -> void: _add(s, HTTPRequest.new(), "Fetch"), "Fetch is a HTTPRequest",
			func(b: Node) -> bool: return b.get_node("Fetch").get_class() == "Node"],
		["a camera (a place: nothing said)", func(s: Node) -> void: _add(s, Camera3D.new(), "Eye"), "",
			func(b: Node) -> bool: return b.get_node("Eye").get_class() == "Node3D"],
		["a million sides", func(s: Node) -> void:
			s.get_node("Orb").mesh.radial_segments = 1000000, "made 1000",
			func(b: Node) -> bool: return b.get_node("Orb").mesh.radial_segments == 1000],
	]
	for case in cases:
		var odd := _scene()
		(case[1] as Callable).call(odd)
		var result: Dictionary = CbPackageFile.baked_scene(odd, "look")
		said = "; ".join(result.get("not_shown", PackedStringArray()))
		_check(result.has("built") and (said.contains(case[2]) if case[2] != "" else said == "") and (case[3] as Callable).call(result["built"]), "said, and the rest shown: " + case[0], said)
		if result.has("built"):
			_check((result["differences"] as PackedStringArray).is_empty(), "... nothing else differs", "; ".join(result["differences"]))
			(result["built"] as Node).free()
		odd.free()

	if DisplayServer.get_name() == "headless":
		scene.free()
		_finish()
		return
	# The two, each in a world of its own, under the same light and eye.
	for drawn in [false, true]:
		var viewport := SubViewport.new()
		viewport.size = Vector2i(600, 500)
		viewport.own_world_3d = true
		viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		var sun := DirectionalLight3D.new()
		sun.rotation = Vector3(-0.7, 0.5, 0)
		sun.shadow_enabled = true
		viewport.add_child(sun)
		var eye := Camera3D.new()
		eye.position = Vector3(-0.3, 0.3, 4.2)
		viewport.add_child(eye)
		var around := WorldEnvironment.new()
		around.environment = Environment.new()
		around.environment.background_mode = Environment.BG_COLOR
		around.environment.background_color = Color(0.25, 0.3, 0.35)
		around.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
		around.environment.ambient_light_color = Color(0.5, 0.5, 0.5)
		viewport.add_child(around)
		viewport.add_child(CbPackageFile.drawn_item(scene) if drawn else scene)
		root.add_child(viewport)
		_viewports.append(viewport)


func _track(scene: Node, path: String, value: Variant) -> void:
	var a: Animation = scene.get_node("Player").get_animation("turn")
	var t := a.add_track(Animation.TYPE_VALUE)
	a.track_set_path(t, path)
	a.track_insert_key(t, 0.0, value)


func _process(_delta: float) -> bool:
	_frame += 1
	if _viewports.is_empty() or _frame < 40:
		return false
	var was := _viewports[0].get_texture().get_image()
	var drawn := _viewports[1].get_texture().get_image()
	var most := 0.0
	var off := 0
	for y in was.get_height():
		for x in was.get_width():
			var a := was.get_pixel(x, y)
			var b := drawn.get_pixel(x, y)
			var apart := maxf(absf(a.r - b.r), maxf(absf(a.g - b.g), absf(a.b - b.b)))
			most = maxf(most, apart)
			off += int(apart > 0.03)
	_check(off == 0, "drawn as the game draws it, the picture Godot's nodes make", "%d pixels, the most %.3f apart" % [off, most])
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--out="):
			var both := Image.create(1200, 500, false, was.get_format())
			both.blit_rect(was, Rect2i(0, 0, 600, 500), Vector2i.ZERO)
			both.blit_rect(drawn, Rect2i(0, 0, 600, 500), Vector2i(600, 0))
			both.save_png(arg.trim_prefix("--out="))
	for viewport in _viewports:
		viewport.queue_free()
	_viewports.clear()
	_finish()
	return true


func _finish() -> void:
	print("check_look_bake: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)
