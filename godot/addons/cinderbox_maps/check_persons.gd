extends SceneTree
## Checks persons: a player's or a ragdoll's entity is out of the tree, its sockets places the pose
## puts, so the crowd's nodes do not grow with its players. Reactions find it by its id and place
## things at its sockets. What a reaction creates is drawn (the director's effects, no node): where
## it happened, or following the person or its socket as the pose moves it, and the person stays out
## of the tree. An item another player holds (a stand-in) has its flash follow its muzzle the same way.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_persons.gd
##
## Exit code 1 if any of it does not happen.

const HAND := Vector3(0.3, 1.2, 0.1)

var _failures := 0
var _director: CbDirector
var _a: Node3D
var _b: Node3D
var _stand_in: Node3D
var _item: Node3D
var _frame := 0
var _since := 0.0
var _nodes := 0


func _check(ok: bool, what: String) -> void:
	print("  %-70s %s" % [what, "ok" if ok else "FAIL"])
	if not ok:
		_failures += 1


func _initialize() -> void:
	_director = CbDirector.new()
	get_root().add_child(_director)
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = "res://addons/cinderbox_maps/check_persons.cbsheet"
	_director.add_child(rules)
	_a = CbPackageFile.person(_director)
	_a.name = "player_8"
	_a.position = Vector3(2, 0, 0)
	_a.add_socket("RightHand", Transform3D(Basis(), HAND))
	_a.add_socket("Hip", Transform3D(Basis(), Vector3(0, 0.9, 0)))
	_director.add_entity(_a, "player", "", 8)
	_b = CbPackageFile.person(_director)
	_b.name = "player_9"
	_b.position = Vector3(-5, 0, 0)
	_b.add_socket("RightHand", Transform3D(Basis(), HAND))
	_director.add_entity(_b, "player", "", 9)


# The last effect drawn (its description), or an empty one.
func _last() -> Dictionary:
	var effects: Array = _director.get_effects()
	return effects[-1] if not effects.is_empty() else {}


# The director's voices that are playing now.
func _playing_voices() -> int:
	return _director.get_children(true).filter(func(n): return n is AudioStreamPlayer3D and n.playing).size()


func _at(effect: Dictionary, where: Vector3) -> bool:
	return not effect.is_empty() and (effect.transform as Transform3D).origin.is_equal_approx(where)


func _process(delta: float) -> bool:
	_frame += 1
	if _frame > 10:
		_since += delta
	match _frame:
		2:
			_check(not _a.is_inside_tree() and not _b.is_inside_tree(), "two persons: entities of the director's, out of the tree")
			_nodes = _director.get_child_count()
			_director.cue("person.swing", _a, null, {})
		3:
			var swing := _last()
			_check(_director.get_effect_count() == 1 and swing.get("anchor") == null, "a swing draws its scene, no node (it stays where it was made)")
			_check(_at(swing, Vector3(2, 0, 0) + HAND), "... where the hand's socket is")
			_check(_director.get_voice_count() == 1, "... and its sound on a voice")
			_check(not _a.is_inside_tree() and _a.get_child_count() == 0 and _director.get_child_count() == _nodes, "... the person still out of the tree, no node made")
			_director.cue("person.mark", _a, null, {})
		4:
			var mark := _last()
			_check(mark.get("anchor") == _a and _at(mark, Vector3(2, 0, 0)), "what rides along with it is drawn where it is, following it")
			_check(not _a.is_inside_tree() and _director.get_child_count() == _nodes, "... and it stays out of the tree")
			_a.position = Vector3(3, 0, 0)
			_check(_at(_last(), Vector3(3, 0, 0)), "... and it follows the person as it moves")
			_director.cue("person.grip", _a, null, {})
		5:
			var grip := _last()
			_check(grip.get("anchor") == _a and grip.get("part") == "RightHand" and _at(grip, Vector3(3, 0, 0) + HAND), "a scene riding along with a socket: drawn where the socket is")
			_check(_a.get_socket_node("RightHand") == null and not _a.is_inside_tree(), "... no node made for the socket, the person out of the tree")
			_a.place_socket("RightHand", Transform3D(Basis(), HAND + Vector3(0, 0.5, 0)))
			_check(_at(_last(), Vector3(3, 0.5, 0) + HAND), "... and it follows the hand as the pose moves it")
			_director.cue("person.call", _b, null, {})
		6:
			_check(not _b.is_inside_tree(), "only a sound riding along: the person stays out of the tree")
			_check(_playing_voices() >= 1, "... the sound plays on a voice")
		_ when _since > 0.6 and _frame < 1000:
			# (The effects' lifetimes are over.)
			_check(_director.get_effect_count() == 0, "their time over, the effects are gone")
			_check(not _a.is_inside_tree() and _director.get_child_count() == _nodes, "... and the person never went into the tree")
			_stand_in_held()
			_frame = 1000
		1002:
			var flash := _last()
			_check(flash.get("anchor") == _stand_in and flash.get("part") == "Model/Muzzle", "another's item held in its hand: its flash drawn at its muzzle")
			_check(not _a.is_inside_tree() and _a.get_socket_node("RightHand") == null, "... the person still out of the tree")
			_check(_failures == 0, "all of it")
			_director.remove_stand_in(_stand_in)
			_stand_in.free()
			for person in [_a, _b]:
				if not person.is_inside_tree():
					person.free()
			_item.free()
			quit(1 if _failures > 0 else 0)
	return false


## An item another player holds, its look drawn and no node, its kind's reactions under a host:
## check_drawn_reactions's item, held in the person's right hand.
func _stand_in_held() -> void:
	_item = Node3D.new()
	_item.name = "Thing"
	var model := Node3D.new()
	model.name = "Model"
	_item.add_child(model)
	var barrel := MeshInstance3D.new()
	barrel.name = "Barrel"
	barrel.mesh = BoxMesh.new()
	model.add_child(barrel)
	var muzzle := Marker3D.new()
	muzzle.name = "Muzzle"
	muzzle.position = Vector3(0, 0, -0.5)
	model.add_child(muzzle)
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = "res://addons/cinderbox_maps/check_drawn_reactions.cbsheet"
	_item.add_child(rules)
	var host := Node3D.new()
	host.name = "kind_thing"
	host.set_meta("cue_host", true)
	var kind_rules := CbRules.new()
	kind_rules.name = "Rules"
	kind_rules.sheet = "res://addons/cinderbox_maps/check_drawn_reactions.cbsheet"
	host.add_child(kind_rules)
	_director.add_child(host)
	_stand_in = CbPackageFile.stand_in(_item, _a, "RightHand")
	if _stand_in == null or _stand_in.is_inside_tree():
		_check(false, "the item is drawn, as a stand-in")
		quit(1)
		return
	_director.add_entity(_stand_in, "item", "thing", 20)
	_director.add_stand_in(_stand_in, host, _a)
	_director.cue("thing.flash", _a, null, {})
