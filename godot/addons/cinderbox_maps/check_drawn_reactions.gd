extends SceneTree
## Checks reactions acting on a drawn look's parts (step 6b, M303.1): an item whose look is cooked
## whole is one node drawing it (CbDrawnItem), its rules' nodes under it; their reactions set, play,
## call and place things on its parts by path, as on a scene's nodes.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_drawn_reactions.gd
##
## A bat-like item (check_drawn_reactions.cbsheet): while hot its barrel glows, and stops when it is
## not; a swing plays its animation (the flames on); a hide hides its model; a flash makes a scene
## at its muzzle, under the item. Exit code 1 if any of it does not happen.

var _failures := 0
var _director: CbDirector
var _drawn: Node3D
var _frame := 0
var _since := 0.0


func _check(ok: bool, what: String) -> void:
	print("  %-58s %s" % [what, "ok" if ok else "FAIL"])
	if not ok:
		_failures += 1


func _initialize() -> void:
	var root := Node3D.new()
	root.name = "Thing"
	var model := Node3D.new()
	model.name = "Model"
	root.add_child(model)
	var barrel := MeshInstance3D.new()
	barrel.name = "Barrel"
	barrel.mesh = BoxMesh.new()
	var glow := StandardMaterial3D.new()
	glow.resource_local_to_scene = true
	glow.emission_enabled = true
	barrel.set_surface_override_material(0, glow)
	model.add_child(barrel)
	var muzzle := Marker3D.new()
	muzzle.name = "Muzzle"
	muzzle.position = Vector3(0, 0, -0.5)
	model.add_child(muzzle)
	for which in ["Sparks", "Flames"]:
		var particles := GPUParticles3D.new()
		particles.name = which
		particles.emitting = false
		particles.one_shot = which == "Sparks"
		particles.process_material = ParticleProcessMaterial.new()
		particles.draw_pass_1 = QuadMesh.new()
		model.add_child(particles)
	var player := AnimationPlayer.new()
	player.name = "AnimationPlayer"
	var slash := Animation.new()
	slash.length = 0.5
	var t := slash.add_track(Animation.TYPE_VALUE)
	slash.track_set_path(t, "Model/Flames:emitting")
	slash.value_track_set_update_mode(t, Animation.UPDATE_DISCRETE)
	slash.track_insert_key(t, 0.0, true)
	slash.track_insert_key(t, 0.4, false)
	var library := AnimationLibrary.new()
	library.add_animation("slash", slash)
	player.add_animation_library("", library)
	root.add_child(player)
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = "res://addons/cinderbox_maps/check_drawn_reactions.cbsheet"
	root.add_child(rules)

	_drawn = CbItemFile.drawn_item(root)
	root.free()
	_director = CbDirector.new()
	get_root().add_child(_director)
	if _drawn == null:
		_check(false, "the item is drawn")
		return
	_director.add_child(_drawn)
	_director.add_entity(_drawn, "item", "thing", 7)
	_director.set_state(_drawn, {"thing.hot": 0})


func _glow() -> float:
	var materials: Array = CbItemFile.probe_part(_drawn, "Model/Barrel").get("materials", [])
	return float((materials[0] as Material).get("emission_energy_multiplier")) if not materials.is_empty() and materials[0] else -1.0


func _process(delta: float) -> bool:
	_frame += 1
	if _frame > 8:
		_since += delta
	if _drawn == null:
		quit(1)
		return true
	match _frame:
		2:
			print("  the item: %d node(s) under it: %s" % [_drawn.get_child_count(), _drawn.get_children().map(func(n): return n.get_class())])
			_check(_drawn.get_child_count() == 1, "one node for its rules, nothing for its parts")
			_director.set_state(_drawn, {"thing.hot": 1})
			_director.update()
		3:
			_check(is_equal_approx(_glow(), 4.0), "while hot, the barrel glows (its own material)")
			_director.set_state(_drawn, {"thing.hot": 0})
			_director.update()
		4:
			_check(is_equal_approx(_glow(), 1.0), "... and stops when it is not")
			_director.cue("thing.swing", _drawn, null, {})
		6:
			_check(bool(CbItemFile.probe_part(_drawn, "Model/Flames").get("emitting", false)), "a swing plays its animation: the flames are on")
			_director.cue("thing.flash", _drawn, null, {})
		7:
			var made := _drawn.get_children().filter(func(n): return n is GPUParticles3D)
			_check(made.size() == 1, "a flash is made under the item")
			if made.size() == 1:
				_check((made[0] as Node3D).position.is_equal_approx(Vector3(0, 0, -0.5)), "... where its muzzle is")
			_director.cue("thing.hide", _drawn, null, {})
		8:
			_check(not bool(CbItemFile.probe_part(_drawn, "Model").get("visible", true)), "a hide hides its model")
		_ when _since > 0.8:
			_check(not bool(CbItemFile.probe_part(_drawn, "Model/Flames").get("emitting", true)), "the animation ran on: the flames are off again")
			print("check_drawn_reactions: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
			quit(0 if _failures == 0 else 1)
	return false
