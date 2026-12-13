extends SceneTree
## Builds the sneak mod's animation pack, a scene in its project (run there, after its clips were made
## by make_weapon_clips.gd -- --mod=sneak):
##
##   godot --headless --path server_mods/sneak/client --script <repo>/godot/addons/cinderbox_maps/make_sneak_pack.gd
##
## The scene (scenes/animations/crouch.tscn) is made the way one is made by hand: the SDK's placeholder
## skeleton (no model), an AnimationPlayer with its clips by file, and an AnimationTree. The tree's root
## is a state machine, so its one layer is named "FullBody", the layer the sneak mod swaps. Characters on
## other skeletons get the clips fitted by the profile's bone names. Edit it freely in Godot (saving it
## bakes it); run this again only to make it anew. The clips are the Standard (CC0) animations.

const PLACEHOLDER := "res://addons/cinderbox/placeholder/"
const OUT := "res://scenes/animations/crouch.tscn"


func _initialize() -> void:
	var pack := CbAnimPack.new()
	pack.name = "SneakCrouch"
	pack.character_name = "sneak.crouch"
	var skeleton := (load(PLACEHOLDER + "skeleton.tscn") as PackedScene).instantiate(PackedScene.GEN_EDIT_STATE_INSTANCE)
	pack.add_child(skeleton)
	skeleton.owner = pack
	skeleton.unique_name_in_owner = true
	pack.skeleton_path = pack.get_path_to(skeleton)
	var library := AnimationLibrary.new()
	library.add_animation("Crouch_Idle", load("res://assets/clips/Crouch_Idle.res"))
	library.add_animation("Crouch_Fwd", load("res://assets/clips/Crouch_Fwd.res"))
	library.add_animation("Jump", load(PLACEHOLDER + "clips/Jump.res"))
	var player := AnimationPlayer.new()
	player.name = "AnimationPlayer"
	pack.add_child(player)
	player.owner = pack
	player.root_node = player.get_path_to(pack)
	player.add_animation_library("", library)
	pack.animation_player_path = pack.get_path_to(player)

	# Base: crouched, walking by speed (backwards the same walk reversed), falling like anyone.
	var base := AnimationNodeStateMachine.new()
	var crouch := AnimationNodeBlendSpace1D.new()
	crouch.min_space = -4.0
	crouch.max_space = 4.0
	for point in [[-3.0, "Crouch_Fwd", true], [0.0, "Crouch_Idle", false], [3.0, "Crouch_Fwd", false]]:
		var clip := AnimationNodeAnimation.new()
		clip.animation = point[1]
		if point[2]:
			clip.play_mode = AnimationNodeAnimation.PLAY_MODE_BACKWARD
		crouch.add_blend_point(clip, point[0], -1, ("Back" if point[2] else "") + point[1])
	base.add_node("Crouch", crouch, Vector2(300, 100))
	var fall := AnimationNodeAnimation.new()
	fall.animation = "Jump"
	base.add_node("Fall", fall, Vector2(550, 100))
	_go(base, "Start", "Crouch")
	_go(base, "Crouch", "Fall", "not grounded and airborne_time > 0.12", 0.2)
	_go(base, "Fall", "Crouch", "grounded", 0.15)

	var tree := AnimationTree.new()
	tree.name = "AnimationTree"
	tree.tree_root = base
	pack.add_child(tree)
	tree.owner = pack
	tree.root_node = tree.get_path_to(pack)
	tree.anim_player = tree.get_path_to(player)
	tree.active = false
	pack.animation_tree_path = pack.get_path_to(tree)
	pack.graph_inputs = {"Crouch/blend_position": "forward_speed"}
	pack.editor_description = "The sneak mod's crouch: an idle and a walk (backwards the walk reversed), and a fall. It replaces a character's FullBody layer while the mod says so. Saving this scene bakes it."

	DirAccess.make_dir_recursive_absolute(OUT.get_base_dir())
	var packed := PackedScene.new()
	var ok := packed.pack(pack) == OK and ResourceSaver.save(packed, OUT) == OK
	print("%s: %s" % [OUT, "saved" if ok else "NOT saved"])
	pack.free()
	quit(0 if ok else 1)


func _go(machine: AnimationNodeStateMachine, from: String, to: String, when := "", xfade := 0.0) -> void:
	var t := AnimationNodeStateMachineTransition.new()
	t.advance_mode = AnimationNodeStateMachineTransition.ADVANCE_MODE_AUTO
	if when.contains(" "):
		t.advance_expression = when
	elif when != "":
		t.advance_condition = when
	t.xfade_time = xfade
	machine.add_transition(from, to, t)
