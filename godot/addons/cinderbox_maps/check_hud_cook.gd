extends SceneTree
## Checks the generic bake on HUDs (src/godot/scene_bake.h): a HUD scene as its package's scene chunk,
## built again by our code and compared with the scene, property by property; its pictures; and what
## the game does not show, said.
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_hud_cook.gd
##
## A HUD like the mods' (a layer; a panel with its style box, anchored; a field's label with its
## settings and conditions; a progress bar; a list; a key; a binding) with pictures in it (one
## compressed, one kept exactly, one from an atlas, a gradient) is baked and built the same, though no
## code names a property of any of it. Not shown, each said and the rest shown: a node of a kind not
## approved (a Button: an empty one is in its place, and what is under it stays), a resource of one (a
## Theme), a script, a path out of the scene, a number past what Godot lets it be. Exit code 1 if any
## of it does not hold.

var _failures := 0


func _check(ok: bool, what: String, detail := "") -> void:
	print("  %-66s %s%s" % [what, "ok" if ok else "FAIL", "" if ok or detail == "" else "  (" + detail + ")"])
	if not ok:
		_failures += 1


func _image(side: int) -> Image:
	var image := Image.create(side, side, false, Image.FORMAT_RGBA8)
	for y in side:
		for x in side:
			image.set_pixel(x, y, Color(float(x) / side, float(y) / side, float((x / 8 + y / 8) % 2), 1.0))
	return image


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
	panel.tooltip_text = "a property no list of ours ever had"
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
	settings.add_stacked_outline()
	settings.set_stacked_outline_size(0, 3)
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
	title.label_settings = settings # (one resource, two controls: kept once)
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


func _add_pictures(root: Node) -> void:
	var small := ImageTexture.create_from_image(_image(32))
	var large := ImageTexture.create_from_image(_image(512))
	for pair in [["Small", small], ["Large", large], ["Again", small]]:
		var rect := TextureRect.new()
		rect.name = pair[0]
		rect.texture = pair[1]
		rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		root.add_child(rect)
	var part := AtlasTexture.new()
	part.atlas = large
	part.region = Rect2(8, 8, 64, 32)
	var cut := TextureRect.new()
	cut.name = "Part"
	cut.texture = part
	root.add_child(cut)
	var gradient := Gradient.new()
	gradient.offsets = PackedFloat32Array([0, 0.25, 1])
	gradient.colors = PackedColorArray([Color.RED, Color.GREEN, Color.BLUE])
	var ramp := GradientTexture2D.new()
	ramp.gradient = gradient
	ramp.fill = GradientTexture2D.FILL_RADIAL
	var glow := TextureRect.new()
	glow.name = "Glow"
	glow.texture = ramp
	root.add_child(glow)
	var frame := StyleBoxTexture.new()
	frame.texture = small
	frame.texture_margin_left = 4
	var framed := Panel.new()
	framed.name = "Framed"
	framed.add_theme_stylebox_override("panel", frame)
	root.add_child(framed)


func _script() -> GDScript:
	var script := GDScript.new()
	script.source_code = "extends PanelContainer\n"
	script.reload()
	return script


func _initialize() -> void:
	var scene := _hud()
	var baked: Dictionary = CbPackageFile.baked_scene(scene, "hud")
	var said := "; ".join(baked.get("not_shown", PackedStringArray()))
	_check(baked.has("built") and said == "", "a HUD like the mods' is baked whole", String(baked.get("error", "")) + said)
	if baked.has("built"):
		_check(int(baked["nodes"]) == 9 and int(baked["resources"]) == 2, "... its 9 nodes and 2 resources (the shared one once)",
			"%s nodes, %s resources" % [baked["nodes"], baked["resources"]])
		var differences: PackedStringArray = baked["differences"]
		_check(differences.is_empty(), "... built by our code: every property as the scene's", "; ".join(differences))
		var built: Node = baked["built"]
		var title := built.get_node_or_null("Panel/Box/Title") as Label
		_check(title != null and title.text == "Ammo, Ünïcode" and title.label_settings != null and title.label_settings.font_size == 18,
			"... a label's text and settings")
		_check(title != null and title.label_settings.stacked_outline_count == 1 and title.label_settings.get_stacked_outline_size(0) == 3,
			"... a property that comes with another (a stacked outline's size)")
		var bar := built.get_node_or_null("Panel/Box/Bar") as ProgressBar
		_check(bar != null and is_equal_approx(bar.value, 12.5) and bar.get_theme_stylebox("fill") is StyleBoxFlat, "... a bar's value and its fill's style")
		_check((built.get_node("Panel") as Control).tooltip_text != "", "... a property no list of ours has (a tooltip)")
		_check(String(built.get_node("Shown").get("target")) == "../Panel" and built.get_node("Shown").owner == built, "... a binding's path, owned as a scene's")
		built.free()
	scene.free()

	# Pictures.
	var shown := _hud()
	_add_pictures(shown)
	var pictures: Dictionary = CbPackageFile.baked_scene(shown, "hud")
	said = "; ".join(pictures.get("not_shown", PackedStringArray()))
	_check(pictures.has("built") and said == "", "a HUD with pictures is baked whole", String(pictures.get("error", "")) + said)
	if pictures.has("built"):
		var built: Node = pictures["built"]
		_check((pictures["differences"] as PackedStringArray).is_empty(), "... and built the same", "; ".join(pictures["differences"]))
		_check(int(pictures["pictures"]) == 2, "... its 2 pictures, each once however many show it", str(pictures["pictures"]))
		var small := (built.get_node("Small") as TextureRect).texture
		var was := _image(32)
		_check(small.get_image().get_data() == was.get_data() and small == (built.get_node("Again") as TextureRect).texture, "... a small one exactly")
		var large := (built.get_node("Large") as TextureRect).texture.get_image()
		_check(large.get_format() == Image.FORMAT_BPTC_RGBA and large.get_size() == Vector2i(512, 512), "... a large one compressed (BC7)", str(large.get_format()))
		var part := (built.get_node("Part") as TextureRect).texture as AtlasTexture
		_check(part != null and part.region == Rect2(8, 8, 64, 32) and part.atlas.get_width() == 512, "... a part of one (an AtlasTexture)")
		var glow := (built.get_node("Glow") as TextureRect).texture as GradientTexture2D
		_check(glow != null and glow.gradient.get_point_count() == 3 and glow.gradient.colors[1] == Color.GREEN, "... a gradient's colours")
		built.free()
	shown.free()
	var kept := Image.create(64, 64, true, Image.FORMAT_RGBA8)
	kept.compress(Image.COMPRESS_S3TC)
	var as_made: Dictionary = CbPackageFile.baked_picture(ImageTexture.create_from_image(kept))
	_check(as_made.get("format", 0) in [4, 5] and as_made.get("mipmaps", false), "a picture the import compressed is kept as it made it", str(as_made))
	var sky := Image.create(64, 32, false, Image.FORMAT_RGBF)
	sky.fill(Color(4, 2, 1))
	var bright: Dictionary = CbPackageFile.baked_picture(ImageTexture.create_from_image(sky))
	_check(bright.get("format", 0) in [8, 9], "a bright one (HDR) is compressed as one", str(bright))
	var huge: Dictionary = CbPackageFile.baked_picture(ImageTexture.create_from_image(Image.create(5000, 8, false, Image.FORMAT_RGBA8)))
	_check(not huge.has("format") and String(huge["why"]).contains("Size Limit"), "one too large is said, with what to do", str(huge))

	# What is not shown, each said; the rest is.
	var cases := [
		["a Button (a kind not approved), a Label under it", func(h: Node) -> void:
			var button := Button.new()
			button.name = "Go"
			button.position = Vector2(40, 8)
			var under := Label.new()
			under.name = "Under"
			under.text = "still here"
			button.add_child(under)
			h.add_child(button), "Go is a Button",
			func(b: Node) -> bool:
				return b.get_node("Go").get_class() == "Control" and (b.get_node("Go") as Control).position == Vector2(40, 8) and (b.get_node("Go/Under") as Label).text == "still here"],
		["a Theme (a resource not approved)", func(h: Node) -> void: (h.get_node("Panel") as Control).theme = Theme.new(), "its theme is a Theme",
			func(b: Node) -> bool: return (b.get_node("Panel") as Control).theme == null],
		["a script", func(h: Node) -> void: h.get_node("Panel").set_script(_script()), "has a script",
			func(b: Node) -> bool: return b.get_node("Panel").get_script() == null],
		["a path out of the scene", func(h: Node) -> void: h.get_node("Shown").set("target", NodePath("../../Other")), "a path out of the scene",
			func(b: Node) -> bool: return b.get_node("Shown").get("target") == NodePath("..")], # (as it comes)
		["a layer over the game's menus", func(h: Node) -> void: (h as CanvasLayer).layer = 5000, "made 49",
			func(b: Node) -> bool: return (b as CanvasLayer).layer == 49],
		["a million columns", func(h: Node) -> void:
			var grid := GridContainer.new()
			grid.name = "Grid"
			grid.columns = 1000000
			h.add_child(grid), "made 1024",
			func(b: Node) -> bool: return (b.get_node("Grid") as GridContainer).columns == 1024],
		["letters of 5000", func(h: Node) -> void: (h.get_node("Panel/Box/Title") as Label).add_theme_font_size_override("font_size", 5000), "made 512",
			func(b: Node) -> bool: return (b.get_node("Panel/Box/Title") as Label).get_theme_font_size("font_size") == 512],
		["gradients of more pixels than a scene may have", func(h: Node) -> void:
			for i in 6:
				var ramp := GradientTexture2D.new()
				ramp.gradient = Gradient.new()
				ramp.width = 2048
				ramp.height = 2048
				var rect := TextureRect.new()
				rect.name = "Ramp%d" % i
				rect.texture = ramp
				h.add_child(rect), "more than a scene may have made",
			func(b: Node) -> bool: return (b.get_node("Ramp2") as TextureRect).texture != null and (b.get_node("Ramp5") as TextureRect).texture == null],
	]
	for case in cases:
		var odd := _hud()
		(case[1] as Callable).call(odd)
		var result: Dictionary = CbPackageFile.baked_scene(odd, "hud")
		said = "; ".join(result.get("not_shown", PackedStringArray()))
		_check(result.has("built") and said.contains(case[2]) and (case[3] as Callable).call(result["built"]), "said, and the rest shown: " + case[0], said)
		if result.has("built"):
			_check((result["differences"] as PackedStringArray).is_empty(), "... nothing else differs", "; ".join(result["differences"]))
			(result["built"] as Node).free()
		odd.free()
	print("check_hud_cook: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)
