extends SceneTree
## Checks HUDs cooked (step 6b, M304): a HUD scene as its item's HUD chunk (controls of a fixed
## list, their fields, their style boxes and label settings), built again by our code and compared
## with the scene, property by property; and what is not cooked, said.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_hud_cook.gd
##
## A HUD like the mods' (a layer; a panel with its style box, anchored; a field's label with its
## settings and conditions; a progress bar; a list; a key; a binding) is cooked and built the same.
## Not cooked, each said: a node of a class the list does not have (a Button), a property the list
## does not have (a tooltip), a resource of another kind (a StyleBoxLine), a script. Exit code 1 if
## any of it does not hold.

var _failures := 0


func _check(ok: bool, what: String, detail := "") -> void:
	print("  %-60s %s%s" % [what, "ok" if ok else "FAIL", "" if ok or detail == "" else "  (" + detail + ")"])
	if not ok:
		_failures += 1


func _hud() -> CanvasLayer:
	var root := CanvasLayer.new()
	root.name = "CheckHud"
	root.layer = 3
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.05, 0.05, 0.07, 0.88)
	style.set_corner_radius_all(8)
	style.content_margin_left = 12
	style.border_color = Color(1, 0.85, 0.35)
	style.set_border_width_all(2)
	var panel := PanelContainer.new()
	panel.name = "Panel"
	panel.set_anchors_and_offsets_preset(Control.PRESET_CENTER_BOTTOM)
	panel.offset_top = -120
	panel.custom_minimum_size = Vector2(240, 64)
	panel.add_theme_stylebox_override("panel", style)
	root.add_child(panel)
	var box := VBoxContainer.new()
	box.name = "Box"
	box.add_theme_constant_override("separation", 6)
	panel.add_child(box)
	var settings := LabelSettings.new()
	settings.font_size = 18
	settings.font_color = Color(1, 0.85, 0.35)
	settings.outline_size = 4
	settings.outline_color = Color(0, 0, 0, 0.8)
	var label := CbFieldLabel.new()
	label.name = "Health"
	label.text_format = "HP {combat.health}"
	label.conditions = PackedStringArray(["?combat.health"])
	label.label_settings = settings
	label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	box.add_child(label)
	var title := Label.new()
	title.name = "Title"
	title.text = "Ammo, Ünïcode"
	title.label_settings = settings # (one resource, two controls: cooked once)
	box.add_child(title)
	var bar := ProgressBar.new()
	bar.name = "Bar"
	bar.max_value = 30
	bar.value = 12.5
	bar.show_percentage = false
	bar.add_theme_stylebox_override("fill", style)
	box.add_child(bar)
	var list := CbList.new()
	list.name = "Rows"
	list.set("of", 1)
	list.set("max_rows", 8)
	list.set("sort_by", "combat.score")
	box.add_child(list)
	var key := CbKey.new()
	key.name = "Key"
	key.set("action", "check_menu")
	key.set("key", "M")
	key.set("cursor", true)
	root.add_child(key)
	var binding := CbFieldBinding.new()
	binding.name = "Shown"
	binding.set("target", NodePath("../Panel"))
	binding.set("property", "visible")
	binding.set("conditions", PackedStringArray(["combat.health > 0"]))
	root.add_child(binding)
	return root


func _script() -> GDScript:
	var script := GDScript.new()
	script.source_code = "extends PanelContainer
"
	script.reload()
	return script


func _initialize() -> void:
	var scene := _hud()
	var cooked: Dictionary = CbPackageFile.cook_hud(scene)
	_check(cooked.has("built") and (cooked["left_out"] as PackedStringArray).is_empty(), "a HUD like the mods' is cooked", str(cooked.get("left_out")))
	if cooked.has("built"):
		_check(int(cooked["controls"]) == 9 and int(cooked["styles"]) == 2, "... its 9 controls and 2 resources (the shared one once)",
			"%s controls, %s styles" % [cooked["controls"], cooked["styles"]])
		var differences: PackedStringArray = cooked["differences"]
		_check(differences.is_empty(), "... built by our code: every property as the scene's", "; ".join(differences))
		var built: Node = cooked["built"]
		var title := built.get_node_or_null("Panel/Box/Title") as Label
		_check(title != null and title.text == "Ammo, Ünïcode" and title.label_settings != null and title.label_settings.font_size == 18,
			"... a label's text and settings")
		var bar := built.get_node_or_null("Panel/Box/Bar") as ProgressBar
		_check(bar != null and is_equal_approx(bar.value, 12.5) and bar.get_theme_stylebox("fill") is StyleBoxFlat, "... a bar's value and its fill's style")
		_check(String(built.get_node("Shown").get("target")) == "../Panel" and built.get_node("Shown").owner == built, "... a binding's path, owned as a scene's")
		built.free()
	scene.free()

	# What is not cooked, each said.
	var cases := [
		["a Button (a class the list does not have)", func(h: Node) -> void: h.get_node("Panel/Box").add_child(Button.new()), "not a HUD control of the list"],
		["a tooltip (a property the list does not have)", func(h: Node) -> void: (h.get_node("Panel") as Control).tooltip_text = "hi", "tooltip_text"],
		["a StyleBoxLine", func(h: Node) -> void: (h.get_node("Panel") as Control).add_theme_stylebox_override("panel", StyleBoxLine.new()), "theme_override_styles/panel"],
		["a script", func(h: Node) -> void: h.get_node("Panel").set_script(_script()), "a script"],
	]
	for case in cases:
		var bad := _hud()
		(case[1] as Callable).call(bad)
		var result: Dictionary = CbPackageFile.cook_hud(bad)
		var said := " ".join(result.get("left_out", PackedStringArray()))
		_check(not result.has("built") and said.contains(case[2]), "not cooked: " + case[0], said)
		if result.has("built"):
			(result["built"] as Node).free()
		bad.free()
	print("check_hud_cook: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)
