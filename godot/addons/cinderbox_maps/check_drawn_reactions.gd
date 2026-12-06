extends SceneTree
## Checks reactions acting on a drawn look's parts (step 6b, M303.1): an item whose look is cooked
## whole is one node drawing it (CbDrawnItem), its rules' nodes under it; their reactions set, play,
## call and place things on its parts by path, as on a scene's nodes.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_drawn_reactions.gd
##
## A bat-like item (check_drawn_reactions.cbsheet), in its holder's hand: while hot its barrel glows,
## and stops when it is not; a swing (said at its holder, as an item's events are) plays its
## animation (the flames on); a hide hides its model; a flash draws a scene at its muzzle, following
## it, no node (and a sound there, on the director's voices). Then the same item as another player's
## is (M303.2): stand-ins out of the tree, their kind's reactions under one host node acting for each:
## the one whose state says hot glows, a swing plays on the one in use, a flash follows its muzzle,
## its holder's cue hides it (not one put away, nor another's).
## Exit code 1 if any of it does not happen.

var _failures := 0
var _director: CbDirector
var _drawn: Node3D
var _owner: Node3D
var _frame := 0
var _since := 0.0
var _root: Node3D
var _stand_in: Node3D
var _holder: Node3D
var _host: Node3D
var _stand_ins_made: Array[Node3D] = []
var _made_before := 0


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

	_drawn = CbPackageFile.drawn_item(root)
	_root = root
	_director = CbDirector.new()
	get_root().add_child(_director)
	if _drawn == null:
		_check(false, "the item is drawn")
		return
	# (In its holder's hand: an item's events are said at its holder.)
	_owner = Node3D.new()
	_owner.name = "Owner"
	_director.add_child(_owner)
	_director.add_entity(_owner, "player", "", 6)
	_owner.add_child(_drawn)
	_director.add_entity(_drawn, "item", "thing", 7)
	_director.set_state(_drawn, {"thing.hot": 0})


func _glow() -> float:
	var materials: Array = CbPackageFile.probe_part(_drawn, "Model/Barrel").get("materials", [])
	return float((materials[0] as Material).get("emission_energy_multiplier")) if not materials.is_empty() and materials[0] else -1.0


func _process(delta: float) -> bool:
	_frame += 1
	if _frame > 8:
		_since += delta
	if _drawn == null:
		quit(1)
		return true
	if _stand_in != null:
		_stand_in_steps()
		return false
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
			_director.cue("thing.swing", _owner, null, {})
		6:
			_check(bool(CbPackageFile.probe_part(_drawn, "Model/Flames").get("emitting", false)), "a swing plays its animation: the flames are on")
			_director.cue("thing.flash", _owner, null, {})
		7:
			var effects: Array = _director.get_effects()
			var flash: Dictionary = effects[-1] if not effects.is_empty() else {}
			_check(flash.get("anchor") == _drawn and flash.get("part") == "Model/Muzzle" and _drawn.get_child_count() == 1, "a flash is drawn following the muzzle, no node made")
			if not flash.is_empty():
				_check((flash.transform as Transform3D).origin.is_equal_approx(_drawn.global_transform * Vector3(0, 0, -0.5)), "... where its muzzle is")
			_director.cue("thing.hide", _owner, null, {})
		8:
			_check(not bool(CbPackageFile.probe_part(_drawn, "Model").get("visible", true)), "a hide hides its model")
		_ when _since > 0.8 and _stand_in == null and _stand_ins_made.is_empty():
			_check(not bool(CbPackageFile.probe_part(_drawn, "Model/Flames").get("emitting", true)), "the animation ran on: the flames are off again")
			_check(_director.get_voice_count() > 0, "the flash's sound plays on a voice of the director's")
			_stand_ins()
		_ when _stand_in != null:
			_stand_in_steps()
	return false


## Another player's item (M303.2): out of the tree, its kind's reactions acting for it. Three of
## them: two held by one player (the second put away), one by another.
func _stand_ins() -> void:
	_host = Node3D.new()
	_host.name = "kind_thing"
	_host.set_meta("cue_host", true)
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = "res://addons/cinderbox_maps/check_drawn_reactions.cbsheet"
	_host.add_child(rules)
	_director.add_child(_host)
	var holders: Array[Node3D] = []
	for i in 2:
		var holder := Node3D.new()
		holder.name = "Holder%d" % i
		_director.add_child(holder)
		_director.add_entity(holder, "player", "", 8 + i)
		holders.append(holder)
	_holder = holders[0]
	for i in 3:
		var one: Node3D = CbPackageFile.stand_in(_root, _director)
		_check(one != null and not one.is_inside_tree(), "a stand-in: drawn, and no node of the tree")
		if one == null:
			quit(1)
			return
		_director.add_entity(one, "item", "thing", 20 + i)
		_director.add_stand_in(one, _host, holders[0] if i < 2 else holders[1])
		_director.set_state(one, {"thing.hot": 1 if i == 0 else 0, "in_use": i != 1})
		_stand_ins_made.append(one)
	_stand_in = _stand_ins_made[0]
	_check(_director.get_stand_in_count() == 3, "the director has the three")
	_frame = 100


func _glows(one: Node3D) -> bool:
	var materials: Array = CbPackageFile.probe_part(one, "Model/Barrel").get("materials", [])
	return not materials.is_empty() and is_equal_approx(float(materials[0].get("emission_energy_multiplier")), 4.0)


func _shown(one: Node3D) -> bool:
	return bool(CbPackageFile.probe_part(one, "Model").get("visible", false))


func _stand_in_steps() -> void:
	var a: Node3D = _stand_ins_made[0]
	var b: Node3D = _stand_ins_made[1]
	var c: Node3D = _stand_ins_made[2]
	match _frame:
		101:
			_director.update()
		102:
			_check(_glows(a) and not _glows(b) and not _glows(c), "the one whose state says hot glows, the others not")
			_director.cue("thing.swing", _holder, null, {})
			CbPackageFile.advance(a, 0.05)
		103:
			_check(bool(CbPackageFile.probe_part(a, "Model/Flames").get("emitting", false)), "a swing at its holder plays its animation")
			_check(not bool(CbPackageFile.probe_part(b, "Model/Flames").get("emitting", true)), "... and not the others'")
			_made_before = _director.get_child_count()
			_director.cue("thing.flash", _holder, null, {})
		104:
			var effects: Array = _director.get_effects()
			var flash: Dictionary = effects[-1] if not effects.is_empty() else {}
			_check(flash.get("anchor") == a and flash.get("part") == "Model/Muzzle" and _director.get_child_count() == _made_before, "a flash follows the stand-in's muzzle, no node made")
			if not flash.is_empty():
				_check((flash.transform as Transform3D).origin.is_equal_approx(Vector3(0, 0, -0.5)), "... where its muzzle is drawn")
			_director.cue("thing.held", _holder, null, {})
		105:
			_check(not _shown(a), "its holder's cue hides its model (\"^^\" is its holder)")
			_check(_shown(b), "... not the one it put away")
			_check(_shown(c), "... nor another player's")
			_director.remove_stand_in(a)
			_director.set_state(a, {"thing.hot": 0})
			_director.update()
		106:
			_check(_glows(a), "gone from the director, nothing acts for it any more")
			_check(_director.get_stand_in_count() == 2, "... and the director has two")
			print("check_drawn_reactions: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
			for one in _stand_ins_made:
				_director.remove_stand_in(one)
				one.free()
			_root.free()
			quit(0 if _failures == 0 else 1)
