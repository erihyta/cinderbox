#pragma once

// Authoring a character in the editor, and baking it for the game.
//
// A character scene (characters/<name>/character.tscn in a character package's project) has a
// CbCharacter at its root, the imported model under it (Skeleton3D and AnimationPlayer, bones named
// after Godot's SkeletonProfileHumanoid), a CinderboxSkeleton driving that Skeleton3D, and CbHitbox
// shapes under BoneAttachment3D nodes.
//
// A character is its AnimationTree (animation_tree_path): a state machine, or state machines
// layered with Blend2 nodes. The bake (saving the scene, the inspector's "Bake", packing the item)
// writes, next to the scene, what the game reads at runtime:
//   skeleton.ozz, one .ozz per animation the tree uses, anim.cfg,
//   graph.cfg (the tree's states, transitions and layers; see sim/anim_graph.h), hitboxes.cfg.
// The simulation runs the machine, so every screen and the server's hit tests agree; the tree
// itself never runs in the game. Exporting the item ships the baked files in its pack. Nothing is
// imported or converted when a player joins: the client and the server read them.

#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/animation_tree.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <string>
#include <vector>

namespace cb::gd
{

// A place on the character where a held item goes (a mod's sword, a torch): put it under a
// BoneAttachment3D, placed in that bone's frame. Its node name is the socket's ("RightHand", "Back").
// An item held there becomes its child "Item", so the character's own animations can reach it,
// for example an Animation Playback track on .../RightHand/Item/AnimationPlayer that plays the
// item's "slash". The socket's frame is the item's: the grip at its origin, the item pointing
// along -Z, +Y up. Children it has in the editor are previews; the game removes them.
// Every character has RightHand and LeftHand (made at the hands when the scene has none).
class CbSocket : public godot::Node3D
{
	GDCLASS( CbSocket, godot::Node3D )

public:
	// The bone it rides on; empty: the parent BoneAttachment3D's.
	void set_bone( const godot::String& v )
	{
		m_bone = v;
	}
	godot::String get_bone() const
	{
		return m_bone;
	}

	godot::PackedStringArray _get_configuration_warnings() const override;

protected:
	static void _bind_methods();

private:
	godot::String m_bone;
};

// A hit zone on a bone: put it under a BoneAttachment3D. Sphere, capsule and box shapes.
class CbHitbox : public godot::CollisionShape3D
{
	GDCLASS( CbHitbox, godot::CollisionShape3D )

public:
	void set_zone( const godot::String& v )
	{
		m_zone = v;
	}
	godot::String get_zone() const
	{
		return m_zone;
	}

	godot::PackedStringArray _get_configuration_warnings() const override;

protected:
	static void _bind_methods();

private:
	godot::String m_zone = "torso";
};

class CbCharacter : public godot::Node3D
{
	GDCLASS( CbCharacter, godot::Node3D )

public:
	// Writes the baked files into `folder` (res://characters/<name>/ when empty). Returns
	// { ok, error, folder, joints, clips, hitboxes, warnings }.
	godot::Dictionary bake_to( const godot::String& folder );
	// The inspector button, and what saving the scene in the editor does: bake_to() the default
	// folder and report.
	void bake();
	// What its animations do besides moving this skeleton's bones: every other track of every
	// animation of its AnimationPlayer, under the names the simulation plays clips by. Built when
	// asked (the game asks once per character): there is no file of it. See cinderbox_track_player.h.
	godot::Ref<godot::AnimationLibrary> build_track_library();
	// What the game draws of this scene (look.h, M260): { meshes, skinned, effects, sockets, tracks
	// (each "animation: path" as the entity plays it), not_drawn }.
	godot::Dictionary describe_look();
	// The look cooked in memory (M301), against what the scene's nodes make: {left_out, complete,
	// differences} (cooked_looks.h, CookedCharacterAgainstScene).
	godot::Dictionary check_cooked_look();
	godot::Callable get_bake_button();

	void set_character_name( const godot::String& v )
	{
		m_name = v;
	}
	godot::String get_character_name() const
	{
		return m_name;
	}
	void set_skeleton_path( const godot::NodePath& v )
	{
		m_skeleton = v;
	}
	godot::NodePath get_skeleton_path() const
	{
		return m_skeleton;
	}
	void set_animation_player_path( const godot::NodePath& v )
	{
		m_player = v;
	}
	godot::NodePath get_animation_player_path() const
	{
		return m_player;
	}
	void set_sample_rate( double v )
	{
		m_sampleRate = v;
	}
	double get_sample_rate() const
	{
		return m_sampleRate;
	}
	void set_aim_chain( const godot::String& v )
	{
		m_aimChain = v;
	}
	godot::String get_aim_chain() const
	{
		return m_aimChain;
	}
	void set_look_chain( const godot::String& v )
	{
		m_lookChain = v;
	}
	godot::String get_look_chain() const
	{
		return m_lookChain;
	}
	void set_aim_tip( const godot::String& v )
	{
		m_aimTip = v;
	}
	godot::String get_aim_tip() const
	{
		return m_aimTip;
	}
	void set_first_person_camera( const godot::NodePath& v )
	{
		m_firstPersonCamera = v;
	}
	godot::NodePath get_first_person_camera() const
	{
		return m_firstPersonCamera;
	}
	void set_eye( const godot::NodePath& v )
	{
		m_eye = v;
	}
	godot::NodePath get_eye() const
	{
		return m_eye;
	}
	void set_animation_tree_path( const godot::NodePath& v )
	{
		m_tree = v;
	}
	godot::NodePath get_animation_tree_path() const
	{
		return m_tree;
	}
	void set_graph_inputs( const godot::Dictionary& v )
	{
		m_graphInputs = v;
	}
	godot::Dictionary get_graph_inputs() const
	{
		return m_graphInputs;
	}
	void set_movement( const godot::Dictionary& v )
	{
		m_movement = v;
		update_configuration_warnings();
	}
	godot::Dictionary get_movement() const
	{
		return m_movement;
	}
	void set_face_forward( bool v )
	{
		m_faceForward = v;
	}
	bool get_face_forward() const
	{
		return m_faceForward;
	}
	void set_turn_legs( bool v )
	{
		m_turnLegs = v;
	}
	bool get_turn_legs() const
	{
		return m_turnLegs;
	}
	void set_lock_root_xz( bool v )
	{
		m_lockRootXZ = v;
	}
	bool get_lock_root_xz() const
	{
		return m_lockRootXZ;
	}

	godot::PackedStringArray _get_configuration_warnings() const override;

protected:
	// An animation pack bakes to .cinderbox/anim/<name>/ and has no hitboxes (CbAnimPack).
	virtual bool IsPack() const
	{
		return false;
	}
	// The layers of the tree that are baked (empty: all of them). A pack's choice.
	virtual godot::PackedStringArray ReplacedLayers() const
	{
		return godot::PackedStringArray();
	}
	static void _bind_methods();

private:
	// What is wrong with `movement` (a name that is no parameter, a value outside its range), or "".
	godot::String MovementError() const;
	// graph.cfg from the AnimationTree, and the animations it plays; an error, or "".
	godot::String BakeGraph( godot::AnimationTree* tree, godot::AnimationPlayer* player, std::string& out,
							 std::vector<godot::String>& animations, godot::String& warnings ) const;

	godot::String m_name;
	godot::NodePath m_skeleton;
	godot::NodePath m_player;
	double m_sampleRate = 30.0;
	bool m_lockRootXZ = true;
	// Turn the hips toward where the body walks (a forward walk going sideways); off when the
	// character has its own directional clips (strafes).
	bool m_turnLegs = true;
	// The chest faces where the body faces even when the clips turn the hips (strafes).
	bool m_faceForward = false;
	// What the pose turns toward where the player looks while a mod has it aim: bones (profile
	// names) with weights, in order, and the bone that ends up on the line of sight.
	// The state machine: an AnimationTree whose root is a state machine, or a blend tree of state
	// machines layered with Blend2 nodes (the filter is the layer's mask).
	godot::NodePath m_tree;
	// What drives the tree's numeric parameters, by their path under "parameters/":
	//   "FullBody/Locomotion/blend_position" -> "speed",  "UpperBodyBlend/blend_amount" -> "pistol or melee"
	// Expressions over simulation values (see sim/anim_graph.h).
	godot::Dictionary m_graphInputs;
	// How this character moves, where it differs from the server's: movement parameters by name
	// (sim/move_params.h) with their values, e.g. "walk_speed" -> 2.4 for clips made at that speed.
	// Baked as "move.<name>" lines of anim.cfg; the server lays them over its own.
	godot::Dictionary m_movement;
	godot::String m_aimChain = "RightUpperArm:1";
	godot::String m_aimTip = "RightHand";
	godot::String m_lookChain = "Spine:0.2 Chest:0.2 UpperChest:0.2 Neck:0.2 Head:0.2";
	// Its eyes. A Camera3D placed at them (this path; empty: the scene's one Camera3D) lets its
	// bodies be seen in first person, from there; without one they are seen from behind only. An
	// Eye marker (a Node3D: this path; empty: a node named Eye) says where they are without
	// allowing first person. Under a BoneAttachment3D either follows that bone. Shots start there
	// (else at the head; else at the top of the capsule).
	godot::NodePath m_firstPersonCamera;
	godot::NodePath m_eye;
	// The camera (true) or the marker found for the bake; null for neither.
	godot::Node3D* FindEye( bool& camera, godot::String& warnings ) const;
};

// Authoring a mod's animation pack: layers a server mod can swap a player's own for (a crouch walk
// for "FullBody", a way to hold an item for "UpperBody"). The same as a character (a model with a humanoid-profile Skeleton3D, an
// AnimationPlayer, an AnimationTree whose state machines are named like the characters' layers),
// without hitboxes; Bake writes .cinderbox/anim/<character_name>/ (graph.cfg, the skeleton the clips were
// made on, one .ozz per animation) into the mod's client project. The game fits the clips to each
// character by the profile's bone names. A pack is bones only: its animations' other tracks are
// not played.
//
// `replaces` names the layers it ships. A pack's scene can hold a whole tree (the full body's
// locomotion under its own upper body, to see them together in the editor) and replace only
// "UpperBody": the layers it does not name are not baked. Empty: every layer of the tree.
class CbAnimPack : public CbCharacter
{
	GDCLASS( CbAnimPack, CbCharacter )

public:
	godot::PackedStringArray _get_configuration_warnings() const override;
	void set_replaces( const godot::PackedStringArray& layers )
	{
		m_replaces = layers;
		update_configuration_warnings();
	}
	godot::PackedStringArray get_replaces() const
	{
		return m_replaces;
	}

protected:
	static void _bind_methods();
	bool IsPack() const override
	{
		return true;
	}
	godot::PackedStringArray ReplacedLayers() const override
	{
		return m_replaces;
	}

private:
	godot::PackedStringArray m_replaces;
};

} // namespace cb::gd
