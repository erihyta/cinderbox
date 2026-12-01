extends SceneTree
## Checks the effects reactions create, drawn from their looks with no node (the director's effects,
## cue_cooked.h: Effects):
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_drawn_effects.gd
##
## The game's own effect (res://vfx/jump.tscn, cooked in memory) where a cue happened: drawn, no node
## added, gone after its lifetime. One that rides along with a node follows it as it moves, is hidden
## with it, and goes when it is freed; a beam is stretched from its start to the cue's end. A scene
## that is not drawn whole (here one with a Label3D, which no look has) is built as nodes, as before.
## Then a crowd's worth at once (500): still no node, and what making and moving them on costs.
##
## Exit code 1 if any of it does not happen.

const JUMP := "res://vfx/jump.tscn"
const LABEL := "user://check_drawn_effects_label.tscn"

var _failures := 0
var _director: CbDirector
var _p: Node3D
var _carrier: Node3D
var _frame := 0
var _since := 0.0
var _nodes := 0
var _phase := 0


func _check(ok: bool, what: String) -> void:
	print("  %-66s %s" % [what, "ok" if ok else "FAIL"])
	if not ok:
		_failures += 1


func _reaction(name: String, event: String, scene: String, lifetime: float) -> CbReaction:
	var r := CbReaction.new()
	r.name = name
	r.event = event
	r.subject = NodePath("$at")
	r.scene = scene
	r.scene_lifetime = lifetime
	_director.add_child(r)
	return r


func _count_nodes(node: Node) -> int:
	var count := 1
	for child in node.get_children():
		count += _count_nodes(child)
	return count


func _initialize() -> void:
	var label := PackedScene.new()
	var root := Label3D.new()
	root.name = "Label"
	root.text = "!"
	label.pack(root)
	root.free()
	ResourceSaver.save(label, LABEL)

	_director = CbDirector.new()
	_director.auto_update = false
	get_root().add_child(_director)
	_p = Node3D.new()
	_p.name = "p"
	_director.add_child(_p)
	_director.add_entity(_p, "player", "", 1)
	_carrier = Node3D.new()
	_carrier.name = "carrier"
	_carrier.position = Vector3(5, 0, 0)
	_director.add_child(_carrier)
	_director.add_entity(_carrier, "prop", "", 2)
	var puff := _reaction("Puff", "t.puff", JUMP, 0.3)
	puff.place = CbReaction.PLACE_EVENT_POINT
	var ride := _reaction("Ride", "t.ride", JUMP, 0.0)
	ride.offset = Vector3(0, 1, 0)
	ride.place = CbReaction.PLACE_FOLLOW
	var beam := _reaction("Beam", "t.beam", JUMP, 0.3)
	beam.place = CbReaction.PLACE_BEAM
	var label_r := _reaction("Label", "t.label", LABEL, 0.3)
	label_r.place = CbReaction.PLACE_EVENT_POINT
	var crowd := _reaction("Crowd", "t.crowd", JUMP, 0.5)
	crowd.place = CbReaction.PLACE_EVENT_POINT


func _effect(scene: String) -> Dictionary:
	for e in _director.get_effects():
		if e.scene == scene:
			return e
	return {}


func _process(delta: float) -> bool:
	_frame += 1
	_since += delta
	match _phase:
		0:
			if _frame < 3:
				return false
			_nodes = _count_nodes(_director)
			_director.cue("t.puff", _p, null, {"point": Vector3(1, 0, 2)})
			var puff := _effect(JUMP)
			_check(_director.get_effect_count() == 1 and _count_nodes(_director) == _nodes, "a cue's effect: drawn, no node added")
			_check(not puff.is_empty() and (puff.transform as Transform3D).origin.is_equal_approx(Vector3(1, 0, 2)) and puff.anchor == null, "... where the cue happened, staying there")
			_director.cue("t.ride", _carrier, null, {})
			var ride: Dictionary = _director.get_effects()[-1]
			_check(ride.anchor == _carrier and (ride.transform as Transform3D).origin.is_equal_approx(Vector3(5, 1, 0)), "one that rides along: drawn following what it rides along with")
			_carrier.position = Vector3(6, 0, 0)
			_check((_director.get_effects()[-1].transform as Transform3D).origin.is_equal_approx(Vector3(6, 1, 0)), "... it follows it as it moves")
			_carrier.visible = false
			_check(not _director.get_effects()[-1].visible, "... hidden with it")
			_carrier.visible = true
			_director.cue("t.beam", _p, null, {"point": Vector3(0, 1, 0), "end": Vector3(0, 1, -4)})
			var stretched: Transform3D = _director.get_effects()[-1].transform
			_check(stretched.origin.is_equal_approx(Vector3(0, 1, 0)) and is_equal_approx(stretched.basis.get_scale().z, 4.0), "a beam: from its start, stretched to the cue's end")
			_director.cue("t.label", _p, null, {"point": Vector3(0, 0, 0)})
			var built := _director.get_children().filter(func(n): return n.scene_file_path == LABEL)
			_check(built.size() == 1 and _effect(LABEL).is_empty(), "a scene not drawn whole (a Label3D): built as nodes, as before")
			_since = 0.0
			_phase = 1
		1:
			if _since < 0.5:
				return false
			_check(_director.get_effect_count() == 1, "their time over, the cue's effects are gone (the one riding along stays)")
			_carrier.free()
			_phase = 2
		2:
			_check(_director.get_effect_count() == 0, "what it rode along with freed: it goes too")
			var before := _count_nodes(_director)
			var start := Time.get_ticks_usec()
			for i in 500:
				_director.cue("t.crowd", _p, null, {"point": Vector3(i % 25, 0, i / 25)})
			var made := Time.get_ticks_usec() - start
			_check(_director.get_effect_count() == 500 and _count_nodes(_director) == before, "500 at once: drawn, still no node added")
			start = Time.get_ticks_usec()
			var nodes: Array[Node] = []
			for i in 500:
				var node: Node = CbDirector.instantiate(load(JUMP))
				get_root().add_child(node)
				nodes.append(node)
			var built := Time.get_ticks_usec() - start
			for node in nodes:
				node.free()
			print("  (500 made: drawn %.1f ms, as nodes %.1f ms)" % [made / 1000.0, built / 1000.0])
			_since = 0.0
			_phase = 3
		3:
			if _since < 0.7:
				return false
			_check(_director.get_effect_count() == 0, "... and gone after their lifetime")
			_check(_failures == 0, "all of it")
			quit(1 if _failures > 0 else 0)
	return false
