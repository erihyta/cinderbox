#pragma once

// HUDs cooked (step 6b, M304; docs/step6b-plan.md §10, E6): a HUD scene (a mod's res://ui/hud_*.tscn,
// an item's own HUD, a pickup's prompt) as a HUD chunk of its item: its controls, each a kind of the
// fixed list (package_format.h, ControlKinds), every property its scene sets a field of the list, its
// StyleBoxFlat and LabelSettings by their fields. The game builds the controls with our code from it;
// no Godot loader reads a stranger's HUD.
//
// A scene with a node or a property the list does not have is not cooked (said, left out: its scene
// is used from the pack, until M305). Every cooked HUD is built again at publish and compared with its
// scene, property by property: what the game builds is what the modder made.

#include "package_format.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <string>

namespace cb::gd
{

// Whether a scene is a HUD's: its root a control of the list (a CanvasLayer, a Control, a 3D prompt).
bool IsHudScene( godot::Node* root );

// The scene as a HUD chunk of `item`, named `name` (its res:// path). False, with what is left out
// and why in `leftOut`, when it is not (a node of a kind not listed, a property the list lacks).
bool CookHud( godot::Node* root, const std::string& name, cb::package::Package& item, godot::PackedStringArray& leftOut );

// The HUD's nodes, built by our code from its chunk (null: no HUD there). Each owned by the root, as
// a scene's are (a rules sheet's paths climb no higher than it).
godot::Node* BuildHud( const cb::package::Package& item, size_t chunk );

// Where a scene and the HUD built from it differ: the nodes' classes, names and order, and every
// property each stores (their style resources' too). Empty: the same.
godot::PackedStringArray CompareHud( godot::Node* scene, godot::Node* built );

// (Before Godot goes: the default objects kept to know what a property is by default.)
void ClearHudDefaults();

} // namespace cb::gd
