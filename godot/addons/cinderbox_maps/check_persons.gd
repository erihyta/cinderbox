extends SceneTree
## Checks persons (step 6b, M305.3): a player's or a ragdoll's entity is out of the tree, its
## sockets places the pose puts, so the crowd's nodes do not grow with its players. Reactions find
## it by its id and place things at its sockets; what rides along with it puts it in the tree (a
## socket's node made for what goes under that), and it leaves the tree once nothing does. An item
## another player holds (a stand-in, M303.2) puts what rides along with it under its holder's
## socket the same way.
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
var _made := 0


func _check(ok: bool, what: String) -> void:
	print("  %-66s %s" % [what, "ok" if ok else "FAIL"])
	if not ok:
		_failures += 1


func _initialize() -> void:
	_director = CbDirector.new()
	get_root().add_child(_director)
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = "res://addons/cinderbox_maps/check_persons.cbsheet"
	_director.add_child(rules)
	_a = CbItemFile.person(_director)
	_a.name = "player_8"
	_a.position = Vector3(2, 0, 0)
	_a.add_socket("RightHand", Transform3D(Basis(), HAND))
	_a.add_socket("Hip", Transform3D(Basis(), Vector3(0, 0.9, 0)))
	_director.add_entity(_a, "player", "", 8)
	_b = CbItemFile.person(_director)
	_b.name = "player_9"
	_b.position = Vector3(-5, 0, 0)
	_b.add_socket("RightHand", Transform3D(Basis(), HAND))
	_director.add_entity(_b, "player", "", 9)


func _process(delta: float) -> bool:
	_frame += 1
	if _frame > 10:
		_since += delta
	match _frame:
		2:
			_check(not _a.is_inside_tree() and not _b.is_inside_tree(), "two persons: entities of the director's, out of the tree")
			_made = _director.get_child_count()
			_director.cue("person.swing", _a, null, {})
		3:
			var made: Array = _director.get_children().slice(_made)
			_check(made.size() == 1, "a swing makes its scene, under the world (it stays where it was made)")
			if made.size() == 1:
				_check((made[0] as Node3D).global_position.is_equal_approx(Vector3(2, 0, 0) + HAND), "... where the hand's socket is")
			_check(_director.get_voice_count() == 1, "... and its sound on a voice")
			_check(not _a.is_inside_tree() and _a.get_child_count() == 0, "... the person still out of the tree, no node of it made")
			_director.cue("person.mark", _a, null, {})
		4:
			_check(_a.is_inside_tree() and _a.get_parent() == _director, "what rides along with it puts it in the tree, under the world")
			_check(_a.get_child_count() == 1 and (_a.get_child(0) as Node3D).position.is_zero_approx(), "... the scene under it, where it is")
			_director.cue("person.grip", _a, null, {})
		5:
			var hand: Node3D = _a.get_socket_node("RightHand")
			_check(hand != null and hand.get_parent() == _a and hand.get_child_count() == 1, "a scene riding along with a socket: a node made for the socket")
			_check(_a.get_socket_node("Hip") == null, "... and for no other socket")
			_a.place_socket("RightHand", Transform3D(Basis(), HAND + Vector3(0, 0.5, 0)))
			if hand != null and hand.get_child_count() == 1:
				_check((hand.get_child(0) as Node3D).global_position.is_equal_approx(Vector3(2, 0.5, 0) + HAND), "... and it follows the hand as the pose moves it")
			_check(not _a.release(), "nothing is let go of while something rides along")
			_director.cue("person.call", _b, null, {})
		6:
			_check(not _b.is_inside_tree(), "only a sound riding along: the person stays out of the tree")
			_check(_director.get_voice_count() == 2, "... the sound plays on a voice")
		_ when _since > 0.6 and _frame < 1000:
			# (The scenes' lifetimes are over: nothing rides along any more.)
			_check(_a.release() and not _a.is_inside_tree(), "once nothing rides along, it leaves the tree")
			_check(_a.get_socket_node("RightHand") == null, "... and its socket's node goes")
			_stand_in_held()
			_frame = 1000
		1002:
			var hand: Node3D = _a.get_socket_node("RightHand")
			_check(_a.is_inside_tree() and hand != null, "another's item held in its hand: its flash puts the person in the tree")
			_check(hand != null and hand.get_child_count() == 1, "... the flash under the hand's socket")
			_check(_failures == 0, "all of it")
			_director.remove_stand_in(_stand_in)
			_stand_in.free()
			for person in [_a, _b]:
				if not person.is_inside_tree():
					person.free()
			_item.free()
			quit(1 if _failures > 0 else 0)
	return false


## An item another player holds, its look drawn and no node (M303.2), its kind's reactions under a
## host: check_drawn_reactions's item, held in the person's right hand.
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
	_stand_in = CbItemFile.stand_in(_item, _a, "RightHand")
	if _stand_in == null or _stand_in.is_inside_tree():
		_check(false, "the item is drawn, as a stand-in")
		quit(1)
		return
	_director.add_entity(_stand_in, "item", "thing", 20)
	_director.add_stand_in(_stand_in, host, _a)
	_director.cue("thing.flash", _stand_in, null, {})
