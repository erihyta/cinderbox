extends SceneTree
## Checks what a sheet's abilities bake to (docs/sheets.md), with the parts of the scene they name:
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_motion_blocks.gd
##
## A sheet under a CbMotionSet (a player file), or under a CbItem (an item's), bakes into a motions
## file of version 3: steps (wait, wait until ... or ...), guards (if, else: conditions written into
## the file), ends, a movement's seconds, an edge (starts when). Regions, markers and paths are the
## scene's. A sheet that cannot run refuses the bake and says its file and line. Exit code 0 when
## everything held.

const SHEET := "res://addons/cinderbox_maps/check_motion_blocks.cbsheet"
## The sheet each check writes: a file of its own, removed at the end (a sheet is a text file).
const SCRATCH := "res://addons/cinderbox_maps/check_motion_blocks_scratch.cbsheet"
## A player file's head: what each check's abilities start with.
const MOVES := "cbsheet 2\nplayer test.moves\n"

var _failures := 0


func _initialize() -> void:
	root.add_child(_set_with(SHEET))


func _check(what: String, ok: bool, detail: String = "") -> void:
	print("  %-66s %s  %s" % [what, "ok  " if ok else "FAIL", detail])
	if not ok:
		_failures += 1


func _set_with(file: String) -> CbMotionSet:
	var set := CbMotionSet.new()
	set.name = "Moves"
	set.motion_set = "test.moves"
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = file
	set.add_child(rules)
	return set


## A check's sheet, as written.
func _scratch(text: String) -> void:
	var f := FileAccess.open(SCRATCH, FileAccess.WRITE)
	f.store_string(text)
	f.close()


## A player file's sheet that refuses the bake, saying `says`.
func _refused(what: String, text: String, says: String) -> void:
	_scratch(MOVES + text)
	var set := _set_with(SCRATCH)
	var baked: Dictionary = set.bake()
	var error := String(baked["error"])
	_check(what, String(baked["text"]).is_empty() and error.contains(says), error)
	set.free()


var _done := false


# (In the first frame: a node added to the tree is ready then, and its sheet read.)
func _process(_delta: float) -> bool:
	if _done:
		return true
	_done = true
	_run()
	return true


func _run() -> void:
	print("check_motion_blocks: a sheet's abilities bake into the motions file")
	var set: CbMotionSet = root.get_node("Moves")
	var baked: Dictionary = set.bake()
	var text := String(baked["text"])
	_check("the set bakes", text.is_empty() == false, String(baked["error"]))
	_check("as a file of version 3", text.begins_with("cinderbox_motions\t3\n"))
	_check("the sheet's three abilities", int(baked["motions"]) == 3, str(baked["motions"]))
	var slam := "motion\tSlam\nwhen\tpress\tslam\nif\t( not grounded )\ncooldown\t2\nduration\t3\nemit\ttest.started\n" + \
		"impulse\tself\t25\tworld\tvertical\t0\t-1\t0\nparam\tgravity\t30\n" + \
		"step\t0\t2\tgrounded\ngoon\nemit\ttest.landed\n" + \
		"guard\t( test.big > 0 )\nemit\ttest.big_landed\nparam\twalk_speed\t0\t0.5\n" + \
		"guard\tnot ( test.big > 0 )\nemit\ttest.small_landed\n" + \
		"guard\tnot ( test.big > 0 ) and ( test.loud )\nemit\ttest.loud_landed\n" + \
		"guard\nchange\ttest.count\t+=\t1\n"
	_check("a dive and a landing: a step that goes on, ifs as guards", text.contains(slam), text)
	_check("an edge: once, as its whole condition turns true", text.contains("motion\tLand\nwhen\tedge\tgrounded and not motion.Slam\nemit\ttest.touched\n"), text)
	var later := "motion\tLater\nwhen\tpress\tlater\nuses\t2\t3\nemit\ttest.later_a\nstep\t0.5\t0\nemit\ttest.later_b\n" + \
		"guard\t( test.halt )\nend\nguard\nparam\tfriction\t0\t1\n"
	_check("a wait by time, an end under an if, a movement's seconds", text.contains(later), text)
	var rules := set.get_node("Rules") as CbRules
	_check("its abilities are not nodes", rules.get_reaction_count() == 0 and rules.get_problems().is_empty(),
		"%d %s" % [rules.get_reaction_count(), rules.get_problems()])
	set.queue_free()

	# Under an item: its use, and who may run the others (whoever has it out, or carries it).
	_scratch("cbsheet 2\nitem test.hammer\ninputs\n\tspin = key G\nevents\n\tsmash\n\tlanded\n\tfast\n\tspun\n" +
		"ability Smash\n\tstarts when use pressed\n\tdo\n\t\temit smash\n\t\twait until grounded\n\t\temit landed\n" +
		"ability Glow\n\tstarts when speed > 5\n\tas carrier\n\tdo\n\t\temit fast\n" +
		"ability Spin\n\tstarts when spin pressed\n\tdo\n\t\temit spun\n")
	var item := CbItem.new()
	item.name = "Hammer"
	item.kind = "test.hammer"
	var item_rules := CbRules.new()
	item_rules.name = "Rules"
	item_rules.sheet = SCRATCH
	item.add_child(item_rules)
	var motions: Dictionary = item.bake_motions()
	var item_text := String(motions["text"])
	_check("an item's sheet bakes with it", item_text.begins_with("cinderbox_motions\t3\n"), String(motions["error"]))
	# (Each says whose it is: the item's, in the hand or carried.)
	_check("use pressed: the item's use", item_text.contains("motion\tSmash\nitem\ttest.hammer\thand\nwhen\tevent\ttest.hammer.used\nemit\ttest.smash\nstep\t0\t0\tgrounded\n"), item_text)
	_check("as carrier: whoever has it", item_text.contains("motion\tGlow\nitem\ttest.hammer\tcarried\nwhen\tedge\tspeed > 5\nif\t( carried.test.hammer )\n"), item_text)
	_check("by default: whoever has it out", item_text.contains("motion\tSpin\nitem\ttest.hammer\thand\nwhen\tpress\tspin\nif\t( test.hammer )\n"), item_text)
	item.free()

	# Queries: a region drawn in the scene (an Area3D, a box ahead), or one written in the line.
	_scratch(MOVES + "inputs\n\twave = key Q\n\tpoke = key E\n\tnear = key R\nevents\n\thit(target: entity)\n\tpoked(target: player)\n\tdone\n" +
		"ability Wave\n\tstarts when wave pressed\n\tdo\n\t\tfor each p in entities in Wave\n\t\t\tpush p away by 9 m/s\n\t\t\tpush p up by 4 m/s\n" +
		"\t\t\tmovement walk 0 m/s, for 1 s\n\t\t\temit hit(p)\n" +
		"ability Poke\n\tstarts when poke pressed\n\tdo\n\t\tfor each p in players in Cone, turned to aim, max 1\n\t\t\temit poked(p)\n" +
		"ability Near\n\tstarts when near pressed\n\tdo\n\t\tif not grounded\n\t\t\tfor each b in bodies in sphere 2 m\n\t\t\t\tpush b up by 3 m/s\n" +
		"\t\temit done\n")
	var finds := _set_with(SCRATCH)
	var region := Area3D.new()
	region.name = "Wave"
	var ball := CollisionShape3D.new()
	var sphere := SphereShape3D.new()
	sphere.radius = 4.0
	ball.shape = sphere
	ball.position = Vector3(0, 1, 0)
	region.add_child(ball)
	finds.add_child(region)
	var cone := CollisionShape3D.new()
	cone.name = "Cone"
	var box := BoxShape3D.new()
	box.size = Vector3(1, 2, 2.5)
	cone.shape = box
	cone.position = Vector3(0, 1, -1.75)  # ahead: Godot's forward is -Z
	finds.add_child(cone)
	var found: Dictionary = finds.bake()
	var found_text := String(found["text"])
	_check("queries bake", found_text.is_empty() == false, String(found["error"]))
	_check("a region: its sphere, then what happens to each", found_text.contains("motion\tWave\nwhen\tpress\twave\nfind\tall\t0\t16\tfacing\n" +
		"shape\t4\t0\t1\t0\nimpulse\tfound\t9\taway\tnone\nimpulse\tfound\t4\tup\tnone\nparam\twalk_speed\t0\t1\nemit\ttest.hit\nendfind\n"), found_text)
	_check("a box ahead: turned to the simulation's forward (+Z), players, one, with the aim",
		found_text.contains("find\tplayers\t0\t1\tlook\nshape\t0\t0.5\t0\t3\t-0.5\t0\t3\t0.5\t2\t3\t-0.5\t2\t3\t0.5\t0\t0.5\t"), found_text)
	_check("written in the line, under an if",
		found_text.contains("guard\t( not grounded )\nfind\tbodies\t0\t16\tfacing\nshape\t2\t0\t0\t0\nimpulse\tfound\t3\tup\tnone\nendfind\nguard\nemit\ttest.done\n"),
		found_text)
	finds.free()

	# A region under an item is not part of the item's body.
	var holder := CbItem.new()
	holder.kind = "test.wand"
	var settings := CbBody.new()
	holder.add_child(settings)
	var body := CollisionShape3D.new()
	body.shape = BoxShape3D.new()
	settings.add_child(body)
	var zone := Area3D.new()
	var zone_shape := CollisionShape3D.new()
	zone_shape.shape = SphereShape3D.new()
	zone.add_child(zone_shape)
	holder.add_child(zone)
	var item_baked: Dictionary = holder.bake()
	var item_lines := String(item_baked["text"])
	_check("an Area3D under an item is not its body", item_lines.contains("box") and not item_lines.contains("sphere"), item_lines.substr(0, 400))
	holder.free()

	# Lines thrown: one at once (the first it meets, or none), one that flies and holds.
	_scratch(MOVES + "inputs\n\tgrab = key Q\n\tswipe = key E\nevents\n\tthrown\n\ttook\n\tswiped(target: entity)\n" +
		"ability Grab\n\tstarts when grab pressed and not linked\n\tends when grab pressed\n\tdo\n\t\temit thrown\n" +
		"\t\tlet hook = line along aim within 10 m, speed 30 m/s, holds bodies players\n\t\twhile hook\n\t\t\temit took\n\t\t\tlink with hook, length 2 m\n" +
		"ability Swipe\n\tstarts when swipe pressed\n\tdo\n\t\tlet target = first entity along aim, sphere 0.5 m, within 3 m\n\t\tif target\n" +
		"\t\t\temit swiped(target)\n\t\t\tpush target along aim by 6 m/s\n")
	var casts := _set_with(SCRATCH)
	var cast_baked: Dictionary = casts.bake()
	var cast_text := String(cast_baked["text"])
	_check("lines bake", cast_text.is_empty() == false, String(cast_baked["error"]))
	_check("a line that flies: the probe, what it holds, its event, a rope to it",
		cast_text.contains("motion\tGrab\nwhen\tpress\tgrab\nif\t( not linked )\nuntil\t( pressed.grab )\nemit\ttest.thrown\n" +
		"probe\t10\t30\nholds\tbodies\tplayers\nhold_emit\ttest.took\nlink\thit\t2\t0\n"), cast_text)
	_check("one at once, a ball 0.5 m round, or none: what it does to what it met",
		cast_text.contains("motion\tSwipe\nwhen\tpress\tswipe\nprobe\t3\t0\nprobe_optional\nholds\tbodies\tcharacters\nprobe_shape\t0.5\t0\t0\t0\n" +
		"hold_emit\ttest.swiped\nimpulse\thit\t6\tlook\tnone\n"), cast_text)
	casts.free()
	_refused("a let in a later step", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\twait 1 s\n" +
		"\t\tlet t = first player along aim, within 5 m\n\t\tif t\n\t\t\tpush t up by 1 m/s\n", "line 9:")
	_refused("a let's lines not under its if", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tlet t = first player along aim, within 5 m\n", "line 8: let t ...: what it does to what its line holds goes under if t")

	# Amounts that are expressions. (A curve was drawn in a CbCurve beside the sheet until M268: a sheet
	# has none now.)
	_scratch(MOVES + "state of owner\n\tpower float\ninputs\n\twave = key Q\nability Wave\n\tstarts when wave pressed\n\tlasts 1 s\n\tdo\n" +
		"\t\tfor each p in entities in sphere 6 m\n\t\t\tpush p away by 9 m/s * power\n\t\tforce owner up by 2 m/s² * power\n")
	var amounts := _set_with(SCRATCH)
	var amount_baked: Dictionary = amounts.bake()
	var amount_text := String(amount_baked["text"])
	_check("expressions bake", amount_text.is_empty() == false, String(amount_baked["error"]))
	_check("an expression where a push's speed is, and a force's strength",
		amount_text.contains("impulse\tfound\t9 * test.power\taway\tnone\n") and amount_text.contains("force\tself\tup\taccel\t2 * test.power\t0\t0\t0\n"),
		amount_text)
	amounts.free()
	_refused("a curve", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\tpush owner up by curve(Falloff, 1)\n",
		"line 8: \"curve\"")

	# Markers and paths drawn in the scene: a muzzle tilted 30 degrees up, an arc 4 m ahead.
	_scratch(MOVES + "state of owner\n\tpower float\ninputs\n\tshoot = key Q\n\tleap = key E\n" +
		"ability Shoot\n\tstarts when shoot pressed\n\tdo\n\t\tlaunch new test.ball along Muzzle, speed 2 m/s * power, from Muzzle\n" +
		"ability Leap\n\tstarts when leap pressed\n\tlasts 1 s\n\tdo\n\t\tmovement gravity 0 m/s²\n\t\tfollow Arc over 1 s\n")
	var drawn := _set_with(SCRATCH)
	var muzzle := Marker3D.new()
	muzzle.name = "Muzzle"
	muzzle.position = Vector3(0.3, 1.5, -0.5)
	muzzle.rotation_degrees = Vector3(30, 0, 0)
	drawn.add_child(muzzle)
	var arc := Path3D.new()
	arc.name = "Arc"
	var points := Curve3D.new()
	points.add_point(Vector3(0, 0, 0))
	points.add_point(Vector3(0, 1, -2))
	points.add_point(Vector3(0, 0, -4))
	arc.curve = points
	drawn.add_child(arc)
	var drawn_baked: Dictionary = drawn.bake()
	var drawn_text := String(drawn_baked["text"])
	_check("markers and paths bake", drawn_text.is_empty() == false, String(drawn_baked["error"]))
	var shoot := ""
	for each in drawn_text.split("\n"):
		if each.begins_with("launch\t"):
			shoot = each
	var shot := shoot.split("\t")
	_check("a launch along the marker: its forward turned to +Z, 30 degrees up; its speed an expression",
		shot.size() == 10 and shot[2] == "2 * test.power" and shot[3] == "marker" and shot[7] == "0" and absf(float(shot[8]) - 0.5) < 0.001 and
		absf(float(shot[9]) - 0.866) < 0.001, shoot)
	_check("from the marker's place, turned to +Z", drawn_text.contains("\nfrom\t-0.3\t1.5\t0.5\n"), drawn_text)
	var arc_line := ""
	for each in drawn_text.split("\n"):
		if each.begins_with("path\tArc\t"):
			arc_line = each
	var arc_words := arc_line.split("\t")
	_check("a path: 32 points from where it starts, its end 4 m ahead (+Z)", arc_words.size() == 98 and arc_words[2] == "0" and
		arc_words[4] == "0" and absf(float(arc_words[97]) - 4.0) < 0.01 and absf(float(arc_words[96])) < 0.01, arc_line.substr(0, 120))
	_check("written up front, and followed", drawn_text.contains("motion\tLeap\npath\tArc\t") and drawn_text.contains("follow\tArc\t1\n"), drawn_text)
	drawn.free()
	_refused("along a marker that is not there", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tlaunch new test.ball along Nope, speed 3 m/s\n", "line 8: along Nope: no Node3D")
	_refused("a path that is not there", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tlasts 1 s\n\tdo\n\t\tfollow Nope over 1 s\n",
		"follow Nope: no Path3D")

	# An item's own ability: on its expiry, where it lies; walls broken, itself removed.
	_scratch("cbsheet 2\nitem test.bomb\ntuning\n\tradius 3 m\nevents\n\tboom\n" +
		"ability Blast\n\tstarts on expired\n\tas item\n\tdo\n\t\temit boom\n\t\tbreak level within radius, speed 12 m/s\n" +
		"\t\tfor each b in bodies in sphere 4 m\n\t\t\tpush b away by 10 m/s\n\t\tdespawn item\n")
	var bomb := CbItem.new()
	bomb.name = "Bomb"
	bomb.kind = "test.bomb"
	var bomb_rules := CbRules.new()
	bomb_rules.name = "Rules"
	bomb_rules.sheet = SCRATCH
	bomb.add_child(bomb_rules)
	var bomb_baked: Dictionary = bomb.bake_motions()
	var bomb_text := String(bomb_baked["text"])
	_check("an item's own ability: on its expiry, as item, no one's hand asked",
		bomb_text.contains("motion\tBlast\nwhen\tevent\ttest.bomb.expired\nowner\titem\nemit\ttest.boom\nbreak\t3\t12\t0\n" +
		"find\tbodies\t0\t16\tfacing\nshape\t4\t0\t0\t0\nimpulse\tfound\t10\taway\tnone\nendfind\nremove\n"), bomb_text + String(bomb_baked["error"]))
	bomb.free()
	_refused("as item in a player file", "ability A\n\tstarts on expired\n\tas item\n\tdo\n\t\tend\n", "line 5:")

	# A repeat (every T), and a push of momentum.
	_scratch(MOVES + "inputs\n\tflame = key Q\nevents\n\tlit\nability Flame\n\tstarts when flame pressed\n\tlasts 1 s\n\tdo\n\t\temit lit\n" +
		"\t\tevery 0.1 s\n\t\t\tfor each p in players in sphere 3 m\n\t\t\t\tpush p away by 0.6 m/s\n\t\t\tpush owner up by momentum 400 kg·m/s\n")
	var flame := _set_with(SCRATCH)
	var flame_baked: Dictionary = flame.bake()
	var flame_text := String(flame_baked["text"])
	_check("every: its lines repeat; a push of momentum", flame_text.contains("emit\ttest.lit\nevery\t0.1\nfind\tplayers\t0\t16\tfacing\n" +
		"shape\t3\t0\t0\t0\nimpulse\tfound\t0.6\taway\tnone\nendfind\nimpulse_momentum\tself\t400\tup\tnone\n"), flame_text + String(flame_baked["error"]))
	flame.free()

	# The SDK's starter sheet (a new mod's abilities) bakes, its name filled in.
	var starter := FileAccess.get_file_as_string(ProjectSettings.globalize_path("res://").path_join("../sdk/starters/motion_set.cbsheet"))
	_scratch(starter.replace("MODNAME", "demo"))
	var demo := _set_with(SCRATCH)
	var demo_baked: Dictionary = demo.bake()
	_check("the SDK's starter sheet bakes", starter.is_empty() == false and String(demo_baked["text"]).contains("motion\tUse\nwhen\tpress\tdemo_use\n" +
		"if\t( demo.charges > 0 )\ncooldown\t0.5\nchange\tdemo.charges\t-=\t1\nemit\tdemo.moved\nimpulse\tself\t10\tmove\thorizontal\nparam\tfriction\t0\t0.2\n"),
		String(demo_baked["text"]) + String(demo_baked["error"]))
	demo.free()

	# What refuses the bake, with its file and line.
	_refused("a region that is not there", "inputs\n\ta = key Q\nevents\n\tx(target: player)\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tfor each p in players in Nope\n\t\t\temit x(p)\n", "line 10: no node Nope")
	_refused("a force inside a for each", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\tfor each p in players in sphere 2 m\n" +
		"\t\t\tforce p up by 3 m/s²\n", "line 9: force lasts: not in a for each")
	_refused("away outside a for each", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\tpush owner away by 3 m/s\n", "line 8: away is from what a for each found")

	_run_items()
	_run_amounts()
	_refused("a line not indented under its ability", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\nemit x\n", "line 7: do: its lines go under it")
	_refused("an else with no if", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\telse\n",
		"line 8: an else comes right after an if's lines")
	_refused("a runs while with steps", "ability A\n\truns while grounded\n\tdo\n\t\twait 1 s\n", "line 5: a runs while ability's lines are")
	_refused("use in a player file", "ability A\n\tstarts when use pressed\n\tdo\n\t\tend\n", "line 4: use is an item's")
	_refused("two abilities of one name", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\nability A\n\tstarts when a pressed\n",
		"line 7: there is an ability A already")
	_refused("a line no ability has", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\tfly 3\n",
		"line 8: \"fly\" is not something an ability does")
	DirAccess.remove_absolute(ProjectSettings.globalize_path(SCRATCH))

	print("check_motion_blocks: %s" % ("all held" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)


# What an item's sheet bakes to (its motions file's text, or its error).
func _item_bake(text: String, kind: String, use: int = 1) -> String:
	_scratch(text)
	var item := CbItem.new()
	item.name = "Thing"
	item.kind = kind
	item.use = use
	var rules := CbRules.new()
	rules.name = "Rules"
	rules.sheet = SCRATCH
	item.add_child(rules)
	var baked: Dictionary = item.bake_motions()
	item.free()
	return String(baked["text"]) if String(baked["text"]).is_empty() == false else "ERROR " + String(baked["error"])


# What a player file's sheet bakes to (its text, or its error).
func _set_bake(text: String) -> String:
	_scratch(MOVES + text)
	var set := _set_with(SCRATCH)
	var baked: Dictionary = set.bake()
	set.free()
	return String(baked["text"]) if String(baked["text"]).is_empty() == false else "ERROR " + String(baked["error"])


# An item's abilities: its use pressed or held, what may stand where, an item's own.
func _run_items() -> void:
	var boots := _item_bake("cbsheet 2\nitem test.boots\nstate of owner\n\tleft int\nevents\n\tdashed\n" +
		"ability Use\n\tstarts when use pressed and left > 0\n\tcooldown 0.4 s\n\tdo\n\t\tleft -= 1\n\t\temit dashed\n" +
		"\t\tpush owner along move to 11 m/s, horizontal\n\t\tmovement friction 0, for 0.18 s\n", "test.boots")
	_check("use pressed: on the item's use", boots.contains("motion\tUse\nitem\ttest.boots\thand\nwhen\tevent\ttest.boots.used\n" +
		"if\t( test.left > 0 )\ncooldown\t0.4\nchange\ttest.left\t-=\t1\nemit\ttest.dashed\nimpulse\tself\t11\tmove\thorizontal\nparam\tfriction\t0\t0.18\n"), boots)
	var held := _item_bake("cbsheet 2\nitem test.guard\nevents\n\tup\nability Guard\n\truns while use held\n\ton start\n\t\temit up\n" +
		"\tevery tick\n\t\tmovement walk 1.5 m/s\n", "test.guard", 2)
	_check("use held: on while it is held",
		held.contains("motion\tGuard\nitem\ttest.guard\thand\nwhen\twhile\nif\t( using.test.guard )\nemit\ttest.up\nparam\twalk_speed\t1.5\n"), held)
	var placed := _set_bake("inputs\n\ta = key Q\nevents\n\tx(target: entity)\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tfor each p in entities in sphere 2 m, at up 1 m ahead 3 m\n\t\t\temit x(p)\n")
	_check("a shape written in the line, moved: a metre up, 3 m ahead (+Z)", placed.contains("shape\t2\t0\t1\t3\n"), placed)
	var counted := _set_bake("state of owner\n\thits int\ninputs\n\ta = key Q\nevents\n\tx(target: player)\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tfor each p in players in sphere 2 m\n\t\t\thits += 1\n\t\t\temit x(p)\n")
	_check("a field changed in a for each: the owner's, once for each found",
		counted.contains("find\tplayers\t0\t16\tfacing\nshape\t2\t0\t0\t0\nchange\ttest.hits\t+=\t1\nemit\ttest.x\nendfind\n"), counted)
	_refused("a launch in a for each", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\tfor each p in players in sphere 2 m\n" +
		"\t\t\tlaunch carried along aim, speed 3 m/s\n", "line 9:")
	_refused("despawn item in a player file", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n\t\tdespawn item\n", "line 8:")
	var lasting := _item_bake("cbsheet 2\nitem test.bomb\nability Boom\n\tstarts on expired\n\tas item\n\tdo\n\t\tforce owner up by 3 m/s²\n", "test.bomb")
	_check("a force in an item's own ability: it happens in one tick", lasting.begins_with("ERROR") and lasting.contains("line 7:"), lasting)
	var waits := _item_bake("cbsheet 2\nitem test.bomb\nevents\n\tx\nability Boom\n\tstarts on expired\n\tas item\n\tdo\n\t\twait 1 s\n\t\temit x\n",
		"test.bomb")
	_check("a wait in an item's own ability", waits.begins_with("ERROR") and waits.contains("happens in one tick"), waits)


# Every amount may be an expression: times, counts and directions stay numbers.
func _run_amounts() -> void:
	const HEAD := "state of owner\n\tpower float\n\tn int\n\textra float\ninputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tlasts 1 s\n\tdo\n"
	var moves := _set_bake(HEAD + "\t\tmovement walk 2 m/s * power, sprint 3 m/s\n")
	_check("a movement's values: expressions", moves.contains("param\twalk_speed\t2 * test.power\n") and moves.contains("param\tsprint_speed\t3\n"), moves)
	var changed := _set_bake(HEAD + "\t\tn += power + 1\n")
	_check("a change's value", changed.contains("change\ttest.n\t+=\ttest.power + 1\n"), changed)
	var top := _set_bake(HEAD + "\t\tsteer owner along aim, speed 2 m/s * power, accel 50 m/s²\n")
	_check("a steer's speed", top.contains("force\tself\tlook\tvelocity\t50\t2 * test.power\t0\t0\n"), top)
	var thrown := _set_bake(HEAD + "\t\tlaunch new test.ball along aim, speed 1 m/s + power, lift 2 m/s, ahead 0.5 m, lives 2 s * power\n")
	_check("a launch's speed and life", thrown.contains("launch\ttest.ball\t1 + test.power\t") and thrown.contains("2 * test.power"), thrown)
	var given := _set_bake(HEAD + "\t\tfor each p in players in sphere 3 m\n\t\t\tmovement walk 1 m/s * p.distance, for 1 s\n")
	_check("a movement a for each gives: its value an expression", given.contains("param\twalk_speed\t1 * distance\t1\n"), given)
	var walls := _set_bake(HEAD + "\t\tbreak level within 2 m * power, speed 10 m/s\n")
	_check("a break's numbers of several words", walls.contains("break\t2 * test.power\t10\t0\n"), walls)
	_refused("a movement's seconds from an expression", "state of owner\n\tpower float\ninputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tdo\n" +
		"\t\tmovement walk 1 m/s, for power\n", "line 10:")
	_refused("a movement of a parameter there is not", "inputs\n\ta = key Q\nability A\n\tstarts when a pressed\n\tlasts 1 s\n\tdo\n" +
		"\t\tmovement fly_power 3\n", "line 9:")
