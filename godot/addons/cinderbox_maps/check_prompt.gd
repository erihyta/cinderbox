extends SceneTree
## Checks a prompt (CbPrompt: what E uses, as Roblox's ProximityPrompt) and what the bake makes of it:
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_prompt.gd
##
## - on a kind's body, scaled with it: its numbers in the kind (a Prompt component: its distance,
##   hold, look, and where it is in the entity's frame, the body's place and scale in, as its shapes);
## - its text is "[{key:pickup}]  " and its words;
## - a kind without one has no Prompt component.
## Exit code 1 if anything is wrong.

var _failures := 0


func _check(what: String, ok: bool, detail = "") -> void:
	print(("ok    " if ok else "FAIL  ") + what + ("" if ok or str(detail) == "" else ": " + str(detail)))
	if not ok:
		_failures += 1


func _kind(name: String, with_prompt: bool) -> Array:
	var entity := CbEntity.new()
	entity.name = name
	entity.kind = "check." + name.to_lower()
	entity.scene_file_path = "res://prefabs/%s.tscn" % name.to_lower() # (a kind's scene is a prefab)
	var body := CbBody.new()
	body.name = "Body"
	body.transform = Transform3D(Basis.from_scale(Vector3(2, 2, 2)), Vector3(0, 0.1, 0))
	entity.add_child(body)
	var shape := CollisionShape3D.new()
	shape.shape = BoxShape3D.new()
	body.add_child(shape)
	var prompt: CbPrompt = null
	if with_prompt:
		prompt = CbPrompt.new()
		prompt.name = "Prompt"
		prompt.position = Vector3(0, 0, 0.25)
		prompt.action_text = "Press"
		prompt.object_text = "Button"
		prompt.distance = 4.0
		prompt.look = false
		prompt.hold_seconds = 0.5
		body.add_child(prompt)
	return [entity, prompt]


func _initialize() -> void:
	var made: Array = _kind("Button", true)
	var baked: Dictionary = made[0].bake_kind()
	var text := str(baked.get("text", ""))
	var line := ""
	for one in text.split("\n"):
		if one.begins_with("component Prompt"):
			line = one
	var words := line.split(" ", false)
	var numbers := {}
	for i in range(2, words.size() - 1):
		if not words[i].is_valid_float():
			numbers[words[i]] = words[i + 1]
	_check("the kind has a Prompt component", line != "", text)
	_check("its distance, hold and look", numbers.get("distance", "").to_float() == 4.0 and
		is_equal_approx(numbers.get("hold", "").to_float(), 0.5) and numbers.get("look", "") == "0", line)
	# Where it is: (0, 0, 0.25) on a body at (0, 0.1, 0) scaled 2.
	var at := words.slice(words.find("offset") + 1, words.find("offset") + 4)
	_check("where it is, in the entity's frame, scaled", at.size() == 3 and abs(at[0].to_float()) < 0.01 and
		abs(at[1].to_float() - 0.1) < 0.01 and abs(at[2].to_float() - 0.5) < 0.01, line)

	var prompt: CbPrompt = made[1]
	_check("its text: the key, then its words", prompt.text_format == "[{key:pickup}]  Press Button", prompt.text_format)

	var plain: Array = _kind("Crate", false)
	_check("a kind without one has no Prompt", not str(plain[0].bake_kind().get("text", "")).contains("Prompt"))
	made[0].free()
	plain[0].free()
	print("%d failure(s)" % _failures)
	quit(1 if _failures > 0 else 0)
