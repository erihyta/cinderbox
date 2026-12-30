extends RefCounted
## The unattended player (--autoplay=SECONDS): it plays for that long by a script of its own, saves
## screenshots along the way (--screenshot=FILE --screenshot-every=SECONDS), says what it saw and
## quits: 0 when nothing desynced.
##
## --view-probe[=N]: instead it goes into first person (slot N out) and walks and turns by a plan,
## and the run reports how far its hand moved on the screen in each part (it should stand still).
## --probe-frames=DIR keeps a run of frames from each part, --probe-use uses what it has out once,
## --probe-pitch=DEGREES looks that far up (down: negative) all the while.

## What a player asks of its slots (the simulation's SlotIntent).
const INTENT_SELECT := 1
const Host := preload("res://host.gd")

var game: Node
## How long the run lasts (0: nobody is playing unattended).
var seconds := 0.0
var view_probe := false
## --score-probe holds the public scoreboard open with a stationary observer.
var _score_probe := false
var _score_trace: Array = []
var _first_playing_ms := 0
var _probe_slot := 0
var _probe_frames_dir := ""
var _probe_use := false
## --spam-use=N: the use button pressed over and over with slot N out (finding a stuck animation).
var spam_slot := 0
var _next_spam_report := 0.0
var _probe_body := {}
var _probe_frames := {} # part -> [Image]
var _probe_part_since := {} # part -> when it began
## view_probe: per part of the plan, the hand's place in the camera's frame: [least, most] of each axis.
var _probe := {}
var screenshot := ""
var playing_since := -1.0
var rng := RandomNumberGenerator.new()
var auto_move := Vector2.ZERO
var screenshot_every := 0.0
var _next_screenshot := 0.0
var _screenshots := 0
var _event_counts := {}
## Typed text: lines the unattended player said, and the lines it heard back (a chat mod's).
var _said := 0
var _heard: Array[String] = []
## Its visit to the chat box: 0 not yet, 1 its key pressed, 2 typing, 3 Enter pressed, 4 done;
## and what it saw on the way.
var _chat_step := 0
## What it types, a line at a time: to everyone, then a command (the spawn mod's, if the server runs it).
const CHAT_LINES := ["hello from the unattended player", "/spawn buggy"]
var _chat_seen := ""
## The viewer's guesses (CbPrediction) made, and the ones the server never answered (taken back).
var _guesses := 0
var _taken_back := {}
## M259: the frames from a few seconds in (--measure-from=SECONDS, 3): how long each took, end to
## end, and Godot's process time; what the client's own thread and its simulation's took is the
## client's to say (get_frame_times, get_stats), from where the measuring began.
var _measure_from := 3.0
var _measuring := false
var _measured_since := 0.0
var _frame_ms: Array[float] = []
var _last_frame_usec := 0
var _process_ms := 0.0
var _stats_at_start := {}


func _init(owner: Node, args: Dictionary) -> void:
	game = owner
	seconds = float(args.get("autoplay", "0"))
	_measure_from = float(args.get("measure-from", "3"))
	view_probe = args.has("view-probe")
	_score_probe = args.has("score-probe")
	if _score_probe and args.has("score-trace"):
		RenderingServer.frame_post_draw.connect(_trace_scores)
	_probe_slot = int(args.get("view-probe", "0")) if view_probe else 0
	# --probe-frames=DIR: the probe also keeps what was drawn, a run of frames from each part of
	# its plan, so what is on the screen can be measured (tools outside the game compare them).
	_probe_frames_dir = args.get("probe-frames", "")
	_probe_use = args.has("probe-use")
	spam_slot = int(args.get("spam-use", "0"))
	if view_probe and _probe_frames_dir != "":
		RenderingServer.frame_post_draw.connect(_probe_capture)
	screenshot = args.get("screenshot", "")
	screenshot_every = float(args.get("screenshot-every", "0"))
	rng.seed = Time.get_ticks_usec()
	game.get_node("Client").text_received.connect(func(channel, from, text): _heard.append("%s %s: %s" % [channel, from, text]))
	var director: CbDirector = game.get_node("Client").get_director()
	director.predicted.connect(func(_cue): _guesses += 1)
	director.taken_back.connect(func(cue): _taken_back[cue] = _taken_back.get(cue, 0) + 1)


## What the unattended player does this frame: {move, jump, sprint, use, actions}. It turns the
## game's look (yaw, pitch, first person) itself.
func steer(delta: float) -> Dictionary:
	if _score_probe:
		if InputMap.has_action("cb_scores") and not Input.is_action_pressed("cb_scores"):
			Input.action_press("cb_scores")
		return {"move": Vector2.ZERO, "jump": false, "sprint": false, "use": false, "actions": 0}
	var move := Vector2.ZERO
	var jump := false
	var sprint := false
	var use := false
	var actions := 0
	var keys = game.keys
	# Scripted player for unattended runs: props first, then the pistol, then the bat (if the
	# server runs the melee mod).
	if rng.randf() < delta * 1.5:
		auto_move = Vector2(rng.randf_range(-1, 1), rng.randf_range(0.2, 1))
	move = auto_move
	sprint = true
	jump = rng.randf() < delta * 1.0
	game.yaw += delta * 0.6
	if view_probe:
		var plan := _probe_plan(Time.get_ticks_msec() / 1000.0 - playing_since if playing_since >= 0.0 else 0.0)
		game.yaw += delta * (float(plan[2]) - 0.6)
		move = plan[1]
		sprint = bool(plan[3])
		jump = false
		game.first_person = true
		if plan[0] == "looking up and down":
			game.pitch = 0.9 * sin((Time.get_ticks_msec() / 1000.0) * 3.0)
		if game.args.has("probe-pitch"):
			game.pitch = deg_to_rad(float(game.args["probe-pitch"]))
	var elapsed := Time.get_ticks_msec() / 1000.0 - playing_since if playing_since >= 0.0 else 0.0
	# A hook, if the server has one: a press of its own key throws it, the next lets it go (one
	# press every two seconds).
	if view_probe:
		# The probe's player only walks and turns; with "--view-probe=N" it has slot N out.
		if _probe_slot > 0:
			_select(_probe_slot - 1)
	# Before the inventory screen opens, to the nearest chest (a container), looking at it: the
	# screen then opens it too.
	var to_chest := not view_probe and _to_chest(elapsed)
	if to_chest:
		move = auto_move
		jump = false
		sprint = false
	elif int(elapsed / 2.0) != _hooks and game.client.get_mod_names().has("grapple"):
		_hooks = int(elapsed / 2.0)
		actions |= keys.action_bit("grapple.hook.use")
	if spam_slot > 0:
		# --spam-use=N: slot N out, standing still, the use button pressed and let go as fast as
		# the game reads it, and the own player's animation said ten times a second.
		_select(spam_slot - 1)
		move = Vector2.ZERO
		jump = false
		actions = 0
		use = Engine.get_process_frames() % 4 < 2
		if elapsed >= _next_spam_report:
			_next_spam_report = elapsed + 0.1
			var anim: Dictionary = game.client.get_local_animation()
			var parts := []
			for layer in anim.get("layers", []):
				parts.append("%d:%d@%.2f/%.2f shown %d@%.2f w%.2f" % [layer.source, layer.state, layer.time, layer.state_time,
					layer.get("shown_state", -1), layer.get("shown_time", -1.0), layer.weight])
			var motions := String(game.client.get_stats().get("motions", "")).strip_edges().replace("
", " ; ")
			print("spam %.1fs lead %.2f | %s || %s" % [elapsed, anim.get("lead", 0.0), " | ".join(parts), motions])
	elif view_probe:
		# With --probe-use it uses what it has out once, a second into standing still: the
		# frames kept of that part are the use, from the press on.
		use = _probe_use and elapsed >= 4.0 and elapsed < 4.1
	elif elapsed < seconds * 0.4:
		if rng.randf() < delta * 2.0:
			actions |= keys.action_bit("spawn_prop")
		# A grenade now and then, if the server has them: its own key throws one, from wherever
		# it is carried.
		if rng.randf() < delta * 1.0:
			actions |= keys.action_bit("frag.grenade.use")
	elif elapsed < seconds * 0.7:
		_select(0)
		use = rng.randf() < delta * 3.0
	else:
		_select(1)
		use = rng.randf() < delta * 2.0
	# The inventory screen, if a mod brings one (a CbKey named "inventory"): opened in the
	# middle of the run, its first slot dragged onto its third (they trade places), closed.
	if not view_probe:
		_bag(elapsed - seconds * 0.45)
	# A line of chat a third of the way in, if the server has a box for it (a mod's CbTextEntry).
	if elapsed > seconds * 0.3:
		_chat()
	# Hold the scores key at the end (a mod's CbKey names it), so screenshots show them too.
	if elapsed > seconds * 0.8 and InputMap.has_action("cb_scores") and not Input.is_action_pressed("cb_scores"):
		Input.action_press("cb_scores")
	return {"move": move, "jump": jump, "sprint": sprint, "use": use, "actions": actions}


## The unattended player's visit to the inventory screen: what it has done of it so far.
var _bag_step := 0


func _bag(since: float) -> void:
	if not InputMap.has_action("cb_inventory"):
		return
	var due := [0.0, 0.6, 0.7, 0.8, 2.6]
	if _bag_step >= due.size() or since < due[_bag_step]:
		return
	# (With a chest about, the screen opens once the player stands at it, or two seconds late.)
	if _bag_step == 0 and game.client.get_containers().size() > 0 and not _chest_near and since < 2.0:
		return
	# The bag's cells, in order (a CbDrag in each; the hotbar's are not the bag's).
	var cells := []
	for drag in game.get_tree().root.find_children("*", "CbDrag", true, false):
		var cell := drag.get_parent() as Control
		var in_bag := false
		var up: Node = cell
		while up != null and not in_bag:
			in_bag = up.name == "Bag"
			up = up.get_parent()
		if cell != null and in_bag and cell.is_visible_in_tree() and not cells.has(cell):
			cells.append(cell)
	match _bag_step:
		0, 4:
			# The key itself, as a keyboard sends it (down, then up): it switches the screen.
			for bound in InputMap.action_get_events("cb_inventory"):
				for pressed in [true, false]:
					var key := (bound as InputEvent).duplicate() as InputEventKey
					if key != null:
						key.pressed = pressed
						Input.parse_input_event(key)
			print("autoplay: pressed the inventory key")
		1, 2, 3:
			# The first slot dragged onto the third: pressed, moved there, let go (a frame apart).
			if cells.size() >= 3:
				var from := (cells[0] as Control).get_global_rect().get_center()
				var to := (cells[2] as Control).get_global_rect().get_center()
				if _bag_step == 1:
					_mouse_button(from, true)
					_mouse_motion(from + Vector2(12, 0))
				elif _bag_step == 2:
					_mouse_motion(from.lerp(to, 0.5))
					_mouse_motion(to)
				else:
					_mouse_button(to, false)
					print("autoplay: dragged slot 1 onto slot 3 of ", cells.size(), " in the inventory screen")
	_bag_step += 1


## The chat box, as a player uses it: its key (with the mouse the game's), the words typed key by
## key, Enter.
func _chat() -> void:
	var entries: Array = game.get_tree().root.find_children("*", "CbTextEntry", true, false)
	if entries.is_empty() or _chat_step >= 4 * CHAT_LINES.size():
		return
	var entry = entries[0]
	match _chat_step % 4:
		0:
			Input.mouse_mode = Input.MOUSE_MODE_CAPTURED
			for bound in InputMap.action_get_events("cb_" + String(entry.action)) if InputMap.has_action("cb_" + String(entry.action)) else []:
				for pressed in [true, false]:
					var key := (bound as InputEvent).duplicate() as InputEventKey
					if key != null:
						key.pressed = pressed
						Input.parse_input_event(key)
		1:
			pass # (the key reaches the game a frame later)
		2:
			_chat_seen += "%sopened %s, typing %s" % ["" if _chat_seen == "" else "; ", entry.is_open(), game.client.is_typing()]
			for c in CHAT_LINES[_chat_step / 4]:
				var key := InputEventKey.new()
				key.pressed = true
				key.unicode = c.unicode_at(0)
				key.keycode = OS.find_keycode_from_string(c.to_upper()) if c != " " else KEY_SPACE
				Input.parse_input_event(key)
			var enter := InputEventKey.new()
			enter.pressed = true
			enter.keycode = KEY_ENTER
			Input.parse_input_event(enter)
			_said += 1
		3:
			_chat_seen += ", then closed %s, typing %s" % [not entry.is_open(), game.client.is_typing()]
	_chat_step += 1


## Where the unattended player's mouse was last (a drag is seen from how far the mouse moved).
var _mouse := Vector2.ZERO


func _mouse_button(at: Vector2, pressed: bool) -> void:
	_mouse = at
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.pressed = pressed
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
	event.position = at
	event.global_position = at
	Input.parse_input_event(event)


func _mouse_motion(at: Vector2) -> void:
	var event := InputEventMouseMotion.new()
	event.button_mask = MOUSE_BUTTON_MASK_LEFT
	event.relative = at - _mouse
	_mouse = at
	event.position = at
	event.global_position = at
	Input.parse_input_event(event)


var _chest_near := false


## The unattended player walks to the nearest container and looks at it, from a little before the
## inventory screen opens until it closes: true meanwhile.
func _to_chest(elapsed: float) -> bool:
	if elapsed < seconds * 0.2 or elapsed > seconds * 0.45 + 4.8:
		return false
	var client = game.client
	var me: Node3D = client.get_entity_node(client.get_local_net_id())
	var nearest: Node3D = null
	for id in client.get_containers():
		var node: Node3D = client.get_entity_node(id)
		if node != null and me != null and (nearest == null or node.global_position.distance_to(me.global_position) < nearest.global_position.distance_to(me.global_position)):
			nearest = node
	if nearest == null or me == null:
		return false
	var to := nearest.global_position - (me.global_position + Vector3(0, 1.5, 0))
	var flat := Vector2(to.x, to.z).length()
	game.yaw = atan2(-to.x, -to.z)
	game.pitch = atan2(to.y, flat)
	_chest_near = flat <= 1.8
	auto_move = Vector2.ZERO if _chest_near else Vector2(0, 1)
	return true


## The unattended player takes a slot's item out, once.
var _slot := -1
var _hooks := 0


func _select(slot: int) -> void:
	if slot != _slot:
		_slot = slot
		game.client.send_intent(INTENT_SELECT, slot, 0)


## view_probe: what the unattended player does `at` seconds into the run: [name, move, turn rate, sprint].
func _probe_plan(at: float) -> Array:
	if at < 3.0:
		return ["settle", Vector2.ZERO, 0.0, false]
	if at < 6.0:
		return ["standing still", Vector2.ZERO, 0.0, false]
	if at < 9.0:
		return ["walking ahead", Vector2(0, 1), 0.0, false]
	if at < 12.0:
		return ["sprinting ahead", Vector2(0, 1), 0.0, true]
	if at < 15.0:
		return ["strafing left and right", Vector2(1 if fmod(at, 1.0) < 0.5 else -1, 0), 0.0, false]
	if at < 18.0:
		return ["standing, turning", Vector2.ZERO, 2.5, false]
	if at < 21.0:
		return ["walking and turning", Vector2(0, 1), 2.5, false]
	return ["looking up and down", Vector2.ZERO, 0.0, false]


## view_probe with --probe-frames: the frame just drawn, half size, 48 in a row from one second
## into each part of the plan.
func _probe_capture() -> void:
	if playing_since < 0.0 or not game.client.first_person:
		return
	var now := Time.get_ticks_msec() / 1000.0 - playing_since
	var part: String = _probe_plan(now)[0]
	if part == "settle":
		return
	if not _probe_part_since.has(part):
		_probe_part_since[part] = now
		_probe_frames[part] = []
	if now - float(_probe_part_since[part]) < 1.0 or (_probe_frames[part] as Array).size() >= 48:
		return
	var image: Image = game.get_viewport().get_texture().get_image()
	image.resize(image.get_width() / 2, image.get_height() / 2, Image.INTERPOLATE_BILINEAR)
	(_probe_frames[part] as Array).append(image)


## view_probe: where the right hand is in the camera's own frame, this drawn frame.
func probe_sample() -> void:
	var client = game.client
	if not view_probe or playing_since < 0.0 or not client.first_person:
		return
	var part: String = _probe_plan(Time.get_ticks_msec() / 1000.0 - playing_since)[0]
	if part == "settle":
		return
	var camera: Camera3D = game.camera
	var hand: Vector3 = camera.global_transform.affine_inverse() * client.get_bone_position(client.get_local_net_id(), "RightHand")
	# The body's own place and facing against the camera's, to tell what moves when the hand does.
	var body: Node3D = client.get_entity_node(client.get_local_net_id())
	var origin: Vector3 = camera.global_transform.affine_inverse() * body.global_position
	var turn: float = wrapf(body.global_rotation.y - camera.global_rotation.y, -PI, PI)
	if not _probe_body.has(part):
		_probe_body[part] = [origin, origin, turn, turn]
	var was: Array = _probe_body[part]
	_probe_body[part] = [Vector3(minf(was[0].x, origin.x), minf(was[0].y, origin.y), minf(was[0].z, origin.z)),
		Vector3(maxf(was[1].x, origin.x), maxf(was[1].y, origin.y), maxf(was[1].z, origin.z)), minf(was[2], turn), maxf(was[3], turn)]
	if not _probe.has(part):
		_probe[part] = [hand, hand, 0]
	var seen: Array = _probe[part]
	_probe[part] = [Vector3(minf(seen[0].x, hand.x), minf(seen[0].y, hand.y), minf(seen[0].z, hand.z)),
		Vector3(maxf(seen[1].x, hand.x), maxf(seen[1].y, hand.y), maxf(seen[1].z, hand.z)), seen[2] + 1]


func on_mod_event(name: String, _a: int, _b: int, _value: int, _position: Vector3, _vector: Vector3) -> void:
	_event_counts[name] = _event_counts.get(name, 0) + 1


## Screenshots along the way, and at the end what the run saw; then the game quits.
func _measure(elapsed: float) -> void:
	var now := Time.get_ticks_usec()
	if not _measuring:
		if elapsed >= _measure_from:
			_measuring = true
			_measured_since = elapsed
			_last_frame_usec = now
			game.client.reset_frame_times()
			_stats_at_start = game.client.get_stats()
		return
	_frame_ms.append(float(now - _last_frame_usec) / 1000.0)
	_last_frame_usec = now
	_process_ms += Performance.get_monitor(Performance.TIME_PROCESS) * 1000.0


# Only the delivery experiment traces every drawn frame. Use the host wall
# clock to correlate with the local server, and the process clock for durations.
func _trace_scores() -> void:
	if seconds <= 0 or playing_since < 0:
		return
	var wall_us := int(Time.get_unix_time_from_system() * 1000000.0)
	var local_us := Time.get_ticks_usec()
	var rows := _score_rows()
	if rows == _score_trace:
		return
	_score_trace = rows
	var state: Dictionary = game.client.get_stats()
	print("drawn,", wall_us, ",", local_us, ",", state.get("confirmed_tick", 0), ",", state.get("result_repairs", 0), ",", JSON.stringify(rows))


# Read actual labels, including the row order, rather than inferred game state.
func _score_rows() -> Array:
	var rows := []
	for list in game.get_tree().root.find_children("*", "CbList", true, false):
		if list.sort_by != "deathmatch.score" or not list.is_visible_in_tree():
			continue
		for row in list.get_children():
			if not row is Control or not row.is_visible_in_tree() or not row.has_node("Score"):
				continue
			var player: Label = row.get_node("NameLocal") if row.get_node("NameLocal").visible else row.get_node("Name")
			var score: Label = row.get_node("Score")
			rows.append([player.text, score.text, row.get_node("Kills").text, row.get_node("Deaths").text,
					score.get_viewport_rect().encloses(score.get_global_rect())])
	return rows


func _report_frames() -> void:
	if _frame_ms.is_empty():
		return
	var sorted := _frame_ms.duplicate()
	sorted.sort()
	var n := sorted.size()
	var total: float = sorted.reduce(func(a, b): return a + b, 0.0)
	var mean := total / n
	var p95: float = sorted[mini(n - 1, int(n * 0.95))]
	print("frames: %d over %.1f s, %.1f ms on average (%.0f a second), %.1f at the 95th, %.1f at most; Godot's process %.2f ms a frame" % [
		n, total / 1000.0, mean, 1000.0 / mean, p95, sorted[n - 1], _process_ms / n])
	var t: Dictionary = game.client.get_frame_times()
	if _score_probe:
		var state: Dictionary = game.client.get_stats()
		print("score probe: ", JSON.stringify({
			"width": game.get_viewport().size.x, "height": game.get_viewport().size.y,
			"frames": n, "mean": mean, "p95": p95, "p99": sorted[mini(n - 1, int(n * 0.99))],
			"client": t.get("total_ms"), "lists": t.get("lists_ms"), "labels": t.get("labels_ms"),
			"first_playing_ms": _first_playing_ms, "tick": state.get("tick"), "ended": state.get("replay_ended", false),
			"rtt_ms": state.get("rtt_ms"), "confirmed": state.get("confirmed_tick"), "welcomes": state.get("welcomes"),
			"checks": state.get("result_checks"), "operations": state.get("result_operations"),
			"mismatches": state.get("result_mismatches"), "repairs": state.get("result_repairs"),
			"failures": state.get("operation_failures"),
			"checksums": state.get("checksums_verified", 0), "desyncs": state.get("desyncs", 0), "rows": _score_rows()
		}))
	print("the client's thread a frame: %.2f ms: taking the frame %.2f, the mirror %.2f (poses %.2f: %.0f of %d characters posed, %.0f kept), the nodes %.2f" % [
		t.get("total_ms", 0.0), t.get("take_ms", 0.0), t.get("mirror_ms", 0.0), t.get("poses_ms", 0.0), t.get("posed", 0.0), t.get("characters", 0),
		t.get("kept", 0.0), t.get("nodes_ms", 0.0)])
	print("the game's nodes a frame: skeletons %.2f ms (%.0f), lists %.2f (%.0f), labels %.2f (%.0f), icons %.2f (%.0f)" % [
		t.get("skeletons_ms", 0.0), t.get("skeletons_count", 0.0), t.get("lists_ms", 0.0), t.get("lists_count", 0.0),
		t.get("labels_ms", 0.0), t.get("labels_count", 0.0), t.get("icons_ms", 0.0), t.get("icons_count", 0.0)])
	print("the client's thread's other parts a frame: icons %.2f ms, held kinds %.2f, events %.2f, fields %.2f, links %.2f, states pushed %.2f, the director %.2f" % [
		t.get("icons_update_ms", 0.0), t.get("held_kinds_ms", 0.0), t.get("events_ms", 0.0), t.get("fields_ms", 0.0), t.get("links_ms", 0.0),
		t.get("push_states_ms", 0.0), t.get("director_ms", 0.0)])
	print("events a frame: spawned %.1f, destroying %.1f, removed %.1f, jumped %.1f, landed %.1f, footsteps %.1f, impacts %.1f, mods' %.1f" % [
		t.get("events_spawned", 0.0), t.get("events_destroying", 0.0), t.get("events_removed", 0.0), t.get("events_jumped", 0.0),
		t.get("events_landed", 0.0), t.get("events_footstep", 0.0), t.get("events_impact", 0.0), t.get("events_mod", 0.0)])
	print("nodes: %d" % Performance.get_monitor(Performance.OBJECT_NODE_COUNT))
	var s: Dictionary = game.client.get_stats()
	if s.has("source_fill_ms") and _stats_at_start.has("source_fill_ms"):
		var fills := int(s["source_fills"]) - int(_stats_at_start["source_fills"])
		var line := "its source's thread: frames filled %.2f ms each (%d)" % [
			(float(s["source_fill_ms"]) - float(_stats_at_start["source_fill_ms"])) / maxi(fills, 1), fills]
		if s.has("hybrid_physics_ms") and _stats_at_start.has("hybrid_physics_ms"):
			var ticks := int(s["hybrid_physics_ticks"]) - int(_stats_at_start["hybrid_physics_ticks"])
			var states := int(s["hybrid_states"]) - int(_stats_at_start["hybrid_states"])
			line += "; the physics %.2f ms a tick (%d), the others placed %.2f ms a state (%d), the prediction %.2f ms a tick" % [
				(float(s["hybrid_physics_ms"]) - float(_stats_at_start["hybrid_physics_ms"])) / maxi(ticks, 1), ticks,
				(float(s["hybrid_apply_ms"]) - float(_stats_at_start["hybrid_apply_ms"])) / maxi(states, 1), states,
				(float(s["hybrid_predict_ms"]) - float(_stats_at_start["hybrid_predict_ms"])) / maxi(ticks, 1)]
		print(line)


func finish() -> void:
	if seconds <= 0.0:
		return
	var client = game.client
	if playing_since < 0.0:
		if client.get_source_state() == "playing":
			_first_playing_ms = Time.get_ticks_msec()
			playing_since = _first_playing_ms / 1000.0
		return
	var elapsed := Time.get_ticks_msec() / 1000.0 - playing_since
	if not _score_probe or elapsed < seconds - 1.0:
		_measure(elapsed)
	if screenshot != "" and screenshot_every > 0.0 and elapsed >= _next_screenshot:
		_next_screenshot = elapsed + screenshot_every
		_screenshots += 1
		var path := "%s_%d.png" % [screenshot.trim_suffix(".png"), _screenshots]
		game.get_viewport().get_texture().get_image().save_png(path)
	if elapsed < seconds:
		return
	seconds = 0.0
	if screenshot != "":
		await RenderingServer.frame_post_draw
		game.get_viewport().get_texture().get_image().save_png(screenshot)
	_report_frames()
	var stats: Dictionary = client.get_stats()
	print("autoplay done: %s, checksums ok %d, desyncs %d, fingerprint %s, fp ok %s" % [
		stats.get("state"), stats.get("checksums_verified", 0), stats.get("desyncs", 0), stats.get("fingerprint", "none"), stats.get("fp_environment_ok", "not simulating")])
	print("mod events seen: ", _event_counts)
	var logs: Array = game.get_tree().root.find_children("*", "CbTextLog", true, false)
	print("typed text: said %d (%s), heard %s, the log shows %s" % [_said, _chat_seen, _heard, (logs[0] as Label).text.c_escape() if not logs.is_empty() else "(no log)"])
	# Other players' clips first seen a little way in (behind latency), drawn from their start.
	print("animations caught up: %d" % client.get_animations_caught_up())
	print("guesses: %d, taken back %d %s, of those answered late %d" % [_guesses, _taken_back.values().reduce(func(a, b): return a + b, 0),
		_taken_back, client.get_director().get_late_answer_count()])
	# What the scene costs: the reactions and predictions listening (a copy lying in the world has
	# only its own).
	for node in game.get_tree().root.find_children("*", "CbDirector", true, false):
		print("listening: %d reactions and predictions" % node.get_listener_count())
		# And its nodes: an item that only looks is one (M300: drawn from its cooked look).
		var drawn: Array = node.find_children("*", "CbDrawnItem", true, false)
		print("the world's nodes: %d; items drawn from their looks: %d (as one node each), %d others' with reactions as no node (stand-ins), %d voices" % [
			node.find_children("*", "", true, false).size(), drawn.size(), node.get_stand_in_count(), node.get_voice_count()])
		var classes := {}
		for one in node.find_children("*", "", true, false):
			classes[one.get_class()] = int(classes.get(one.get_class(), 0)) + 1
		var most: Array = classes.keys()
		most.sort_custom(func(a, b): return classes[a] > classes[b])
		print("the world's nodes by class: %s" % ", ".join(most.slice(0, 8).map(func(k): return "%s %d" % [k, classes[k]])))
		# (M305.3: and the rest of the game's, the HUDs' mostly.)
		var others := {}
		var outside := 0
		for one in game.get_tree().root.find_children("*", "", true, false):
			if one == node or node.is_ancestor_of(one):
				continue
			outside += 1
			others[one.get_class()] = int(others.get(one.get_class(), 0)) + 1
		var most_others: Array = others.keys()
		most_others.sort_custom(func(a, b): return others[a] > others[b])
		print("the other nodes: %d; by class: %s" % [outside, ", ".join(most_others.slice(0, 8).map(func(k): return "%s %d" % [k, others[k]]))])
		# (M304: the HUDs shown, built from their items' cooked HUDs or from a pack's scene.)
		print("HUDs: %d built from their items' cooked HUDs, %d from packs" % [game.presentation.hud_sources["cooked"], game.presentation.hud_sources["pack"]])
		# (M303.3: a reaction placed by hand is the editor's; the game's are its sheets' rules, no nodes.)
		print("reactions: %d, none of them a node (CbReaction nodes in the game: %d)" % [node.get_listener_count(),
			game.get_tree().root.find_children("*", "CbReaction", true, false).size()])
		break
	for part in _probe_frames:
		DirAccess.make_dir_recursive_absolute(_probe_frames_dir)
		var frames: Array = _probe_frames[part]
		for i in frames.size():
			(frames[i] as Image).save_png("%s/%s_%02d.png" % [_probe_frames_dir, String(part).replace(" ", "_").replace(",", ""), i])
	for part in _probe:
		var moved: Vector3 = (_probe[part][1] - _probe[part][0]) * 100.0
		print("view probe, %-24s the hand moved %.2f mm across, %.2f mm up and down, %.2f mm in depth on the screen (%d frames)" % [
			part + ":", moved.x * 10.0, moved.y * 10.0, moved.z * 10.0, _probe[part][2]])
		var middle: Vector3 = (_probe[part][0] + _probe[part][1]) * 0.5
		print("            %-24s the hand is %.0f mm to the right, %.0f mm up, %.0f mm ahead of the camera" % ["", middle.x * 1000.0, middle.y * 1000.0, -middle.z * 1000.0])
		var body_moved: Vector3 = (_probe_body[part][1] - _probe_body[part][0]) * 1000.0
		print("            %-24s the body's origin moved %.2f / %.2f / %.2f mm against the camera, its facing %.3f degrees" % [
			"", body_moved.x, body_moved.y, body_moved.z, rad_to_deg(_probe_body[part][3] - _probe_body[part][2])])
	# What a press of the use button would predict now, and why not (each CbPrediction, by its path).
	print("use would predict: ", client.get_director().explain_press("use"))
	game._stop()
	# (A source that cannot desync, a view file, reports none.)
	Host.stop()
	if _score_probe:
		# A live fight may still have sounds playing on the last frame. Give
		# the audio mixer time to release them before tearing down Godot.
		game.set_process(false)
		for voice in game.get_tree().root.find_children("*", "AudioStreamPlayer3D", true, false):
			voice.stop()
		await game.get_tree().create_timer(0.25).timeout
	game.get_tree().quit(0 if stats.get("desyncs", 0) == 0 and stats.get("state") == "playing" else 2)
