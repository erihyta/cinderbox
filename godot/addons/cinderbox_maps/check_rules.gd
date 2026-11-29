extends SceneTree
## Checks the rules sheet (CbRules, cue_rules.h): a scene's reactions as lines of text.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_rules.gd
##
## World (CbDirector)
## ├── player_0              entity
## │   └── RightHand
## │       └── Item          entity (item)   {melee.hot}
## │           ├── Barrel, Timer
## │           └── Rules     CbRules  check_rules_good.cbsheet: while melee.hot hide Barrel;
## │                                  on melee.hit with $other:combat.health < 50, Timer.hide() and a shake
## └── player_1              entity   {combat.health}
## And a prediction (predict use as melee.swing), and a sheet with mistakes (check_rules_bad.cbsheet): each is said with its line, the rest still works.

var _failures := 0
var _frames := 0
var _world: CbDirector
var _p0: Node3D
var _p1: Node3D
var _item: Node3D
var _barrel: Node3D
var _timer: Node3D
var _rules: CbRules
var _bad: CbRules
var _shakes := 0


func _check(what: String, ok: bool) -> void:
	print("  %-62s %s" % [what, "ok" if ok else "FAIL"])
	if not ok:
		_failures += 1


func _node3d(name: String, parent: Node) -> Node3D:
	var n := Node3D.new()
	n.name = name
	parent.add_child(n)
	return n


func _initialize() -> void:
	_world = CbDirector.new()
	_world.name = "World"
	_world.auto_update = false
	get_root().add_child(_world)
	_world.screen_effect.connect(func(_s, _t, _c, _f): _shakes += 1)
	_p0 = _node3d("player_0", _world)
	_world.add_entity(_p0, "player", "", 10)
	_item = _node3d("Item", _node3d("RightHand", _p0))
	_world.add_entity(_item, "item", "test.bat", 12)
	_world.set_state(_item, {"melee.hot": false})
	_p1 = _node3d("player_1", _world)
	_world.add_entity(_p1, "player", "", 11)
	_world.set_state(_p1, {"combat.health": 100})
	_world.set_local(_p0)
	_barrel = _node3d("Barrel", _item)
	_timer = _node3d("Timer", _item)
	_rules = CbRules.new()
	_rules.name = "Rules"
	_rules.sheet = "res://addons/cinderbox_maps/check_rules_good.cbsheet"
	_item.add_child(_rules)
	_rules.owner = _item
	_bad = CbRules.new()
	_bad.name = "Bad"
	_item.add_child(_bad)
	_bad.owner = _item
	_bad.sheet = "res://addons/cinderbox_maps/check_rules_bad.cbsheet"


## A sheet is a text file (M297.3): a node holds its path; set again, or saved in the editor, its
## rules are built again from the file as it is.
func _check_sheet_file() -> void:
	_check("a sheet is its file's path", _rules.sheet == "res://addons/cinderbox_maps/check_rules_good.cbsheet")
	var path := "res://addons/cinderbox_maps/check_rules_scratch.cbsheet"
	var f := FileAccess.open(path, FileAccess.WRITE)
	f.store_string("cbsheet 1\nreact on test.a\n\tcall Barrel hide\nreact on test.b\n\tcall Timer hide\n")
	f.close()
	_bad.sheet = path
	_check("another sheet: its rules, at once (2)", _bad.get_reaction_count() == 2 and _bad.get_problems().is_empty())
	f = FileAccess.open(path, FileAccess.READ_WRITE)
	f.seek_end()
	f.store_string("react on test.c\n\tcall Barrel show\n")
	f.close()
	_bad.sheet = path
	_check("its file changed (saved in the script editor): built again (3)", _bad.get_reaction_count() == 3)
	DirAccess.remove_absolute(ProjectSettings.globalize_path(path))
	_bad.sheet = path
	_check("a sheet that is not there: nothing, and said (moved or renamed)", _bad.get_reaction_count() == 0
		and " ".join(_bad.get_warnings()).contains("is not there") and " ".join(_bad.get_problems()).contains("is not there"))
	_bad.sheet = "user://elsewhere.cbsheet"
	_check("a sheet outside the project is refused", " ".join(_bad.get_warnings()).contains("not a .cbsheet file of this project"))
	_bad.sheet = ""
	_check("no sheet: nothing, and a warning to give it one", _bad.get_reaction_count() == 0
		and _bad.get_warnings().size() == 1)
	_bad.sheet = "res://addons/cinderbox_maps/check_rules_bad.cbsheet"


func _process(_delta: float) -> bool:
	_frames += 1
	if _frames == 2:
		_check("five actions, a prediction and three HUD lines: nine nodes", _rules.get_reaction_count() == 9)
		var bindings := []
		for child in _rules.get_children(true):
			if child.get_class() == "CbFieldBinding":
				bindings.append(child)
		_check("show: a binding that hides its target", bindings.size() == 3 and bindings[0].hides
			and bindings[0].conditions == PackedStringArray(["combat.health > 0"]) and String(bindings[0].target) == "../../Panel")
		_check("text: words into a property, only while it holds", not bindings[1].hides and bindings[1].text_format == "HP {combat.health}"
			and bindings[1].property == "tooltip_text" and bindings[1].conditions == PackedStringArray(["combat.health < 50"]))
		_check("bind: an expression into a part of a property", not bindings[2].hides and bindings[2].field == "combat.health / 100"
			and bindings[2].property == "modulate:a" and bindings[2].conditions == PackedStringArray(["?combat.health"]))
		# (A reaction is no node, M303.3: its settings, its plain paths from the rules' node.)
		var two := {}
		for reaction in _rules.get_reactions():
			if reaction["event"] == "test.two":
				two[String(reaction["target"])] = reaction
		_check("a setting holds for the actions below it: at point, delay 0.5", two.has("../Barrel")
			and two["../Barrel"]["place"] == CbReaction.PLACE_EVENT_POINT and is_equal_approx(two["../Barrel"]["delay"], 0.5))
		_check("... and not for the ones above: at end, no delay", two.has("../Timer")
			and two["../Timer"]["place"] == CbReaction.PLACE_EVENT_END and two["../Timer"]["delay"] == 0.0)
		_check("its reactions are no nodes (M303.3): only the prediction and the HUD lines are", _rules.get_children(true).size() == 4
			and _rules.get_reactions().size() == 5)
		var predicted: CbPrediction = null
		for child in _rules.get_children(true):
			if child is CbPrediction:
				predicted = child
		_check("the prediction, as written", predicted != null and predicted.action == "use" and predicted.cue == "melee.swing"
			and is_equal_approx(predicted.cooldown, 0.5) and predicted.changes == PackedStringArray(["melee.swings += 1"])
			and predicted.stance == "melee_swing" and predicted.stance_layer == "full" and predicted.conditions == PackedStringArray(["!combat.dead"]))
		_check("none of them is saved with the scene (internal)", _rules.get_child_count() == 0)
		_check("the good sheet says nothing", _rules.get_problems().is_empty())
		_world.set_state(_item, {"melee.hot": true})
		_world.update()
		_check("while melee.hot: the Barrel is hidden", not _barrel.visible)
		_world.set_state(_item, {"melee.hot": false})
		_world.update()
		_check("... and shown again when it is not", _barrel.visible)
		_world.set_state(_p1, {"combat.health": 60})
		_world.cue("melee.hit", _p0, _p1, {"value": 10})
		_check("on melee.hit with health 60: nothing", _timer.visible and _shakes == 0)
		_world.set_state(_p1, {"combat.health": 40})
		_world.cue("melee.hit", _p0, _p1, {"value": 10})
		_check("with health 40: the Timer hidden and a shake", not _timer.visible and _shakes == 1)
		var problems: PackedStringArray = _bad.get_problems()
		print("    the bad sheet: ", " | ".join(problems))
		var lines := []
		for p in problems:
			lines.append(int(p.get_slice(":", 0).get_slice(" ", 1)))
		lines.sort()
		_check("its mistakes, each at its line (4, 5, 7, 8, 10, 13, 16, 18, 19)", lines == [4, 5, 7, 8, 10, 13, 16, 18, 19])
		_check("the lines without one still work (12, 15)", _bad.get_reaction_count() == 2)
		_timer.visible = true
		_world.cue("test.fine", _item, null, {})
		_check("... and acts", not _timer.visible)
		_check_sheet_file()
		quit(0 if _failures == 0 else 1)
	return false
