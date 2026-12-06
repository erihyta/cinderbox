extends SceneTree
## Checks a look drawn through the RenderingServer, effects and all (step 6b, M303: look.h's
## DrawnItem), against the same look built as nodes (M302), step by step:
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_drawn_look.gd
##
## A scene made here, as a bat's: a barrel with a material of its own, sparks (one shot), flames
## (off), a light and an animation that lights the flames, dims the light and lifts the model. Both
## are given the same steps (the animation played and moved on, a material field set, the sparks
## started again, the model hidden); after each, every part is what the built node is: shown, its
## place, an emitter's emitting, a light's energy and colour, a mesh's glow. Exit code 1 if anything
## differs.


func _initialize() -> void:
	var root := Node3D.new()
	root.name = "Thing"
	var model := Node3D.new()
	model.name = "Model"
	root.add_child(model)
	var barrel := MeshInstance3D.new()
	barrel.name = "Barrel"
	var box := BoxMesh.new()
	box.size = Vector3(0.1, 0.1, 0.8)
	barrel.mesh = box
	var glow := StandardMaterial3D.new()
	glow.resource_local_to_scene = true
	glow.emission_enabled = true
	glow.emission = Color(1, 0.4, 0.1)
	barrel.set_surface_override_material(0, glow)
	model.add_child(barrel)
	for which in ["Sparks", "Flames"]:
		var particles := GPUParticles3D.new()
		particles.name = which
		particles.amount = 12 if which == "Sparks" else 30
		particles.one_shot = which == "Sparks"
		particles.emitting = false
		var process := ParticleProcessMaterial.new()
		process.direction = Vector3(0, 1, 0)
		process.spread = 30.0
		process.initial_velocity_min = 1.0
		process.initial_velocity_max = 3.0
		particles.process_material = process
		var quad := QuadMesh.new()
		quad.size = Vector2(0.05, 0.05)
		var spark := StandardMaterial3D.new()
		spark.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		spark.billboard_mode = BaseMaterial3D.BILLBOARD_PARTICLES
		quad.material = spark
		particles.draw_pass_1 = quad
		particles.position = Vector3(0, 0, -0.4)
		model.add_child(particles)
	var light := OmniLight3D.new()
	light.name = "Light"
	light.light_energy = 2.0
	light.omni_range = 3.0
	root.add_child(light)
	var player := AnimationPlayer.new()
	player.name = "AnimationPlayer"
	var slash := Animation.new()
	slash.length = 0.5
	var t := slash.add_track(Animation.TYPE_VALUE)
	slash.track_set_path(t, "Model/Flames:emitting")
	slash.value_track_set_update_mode(t, Animation.UPDATE_DISCRETE)
	slash.track_insert_key(t, 0.0, true)
	slash.track_insert_key(t, 0.3, false)
	t = slash.add_track(Animation.TYPE_VALUE)
	slash.track_set_path(t, "Light:light_energy")
	slash.track_insert_key(t, 0.0, 0.0)
	slash.track_insert_key(t, 0.2, 4.0)
	t = slash.add_track(Animation.TYPE_VALUE)
	slash.track_set_path(t, "Model:position")
	slash.track_insert_key(t, 0.0, Vector3.ZERO)
	slash.track_insert_key(t, 0.5, Vector3(0, 1, 0))
	var library := AnimationLibrary.new()
	library.add_animation("slash", slash)
	player.add_animation_library("", library)
	root.add_child(player)
	get_root().add_child(root)
	_root = root


var _root: Node3D
var _done := false


func _process(_delta: float) -> bool:
	if _done:
		return true
	_done = true
	# (In the tree's first frame: the scene is in it now.)
	var root := _root
	var steps := [
		{"play": ["AnimationPlayer", "slash"]},
		{"advance": 0.1},
		{"advance": 0.15},
		{"set": ["Model/Barrel", "surface_material_override/0:emission_energy_multiplier", 4.0]},
		{"call": ["Model/Sparks", "restart"]},
		{"advance": 0.1},
		{"set": ["Model", "visible", false]},
		{"advance": 0.3},
		{"set": ["Light", "light_color", Color(0.2, 0.4, 1.0)]},
	]
	var differences: PackedStringArray = CbPackageFile.check_drawn_look(root, steps)
	for line in differences:
		print("FAIL: ", line)
	print("check_drawn_look: %s (%d steps)" % ["ok" if differences.is_empty() else "%d differences" % differences.size(), steps.size()])
	root.queue_free()
	quit(0 if differences.is_empty() else 1)
	return true
