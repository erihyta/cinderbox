#pragma once

// The generic bake (docs/step6e-plan.md §2): a scene as a scene chunk of its package
// (src/package/scene_format.h), and built from it again.
//
// The bake names no property: it writes every node and every resource it holds, each property
// Godot's own list says is stored and whose value is not the kind's default. Pictures become texture
// chunks, as Godot's import made them. Never written: scripts, signals, groups, metadata.
//
// The builder trusts nothing in it (anyone can write a package by hand). It builds the kinds on the
// approved list (approved_kinds.h) and sets a property only when Godot lists it for the kind, as
// stored and of the value's type, its numbers within the limits Godot gives them. What it skips it
// says (LeftOut): publishing asks it, so a modder reads what this game will not show.

#include "package_format.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace cb::gd
{

// Whether a scene is a HUD's: its root a layer, a control or a 3D prompt.
bool IsHudScene( godot::Node* root );

// What of a scene is not shown in the game, and why.
struct LeftOut
{
	godot::PackedStringArray said;
	// Each one's node (its path from the scene's root) and property ("": the node itself).
	std::set<std::pair<godot::String, godot::String>> where;
	void Add( const godot::String& node, const godot::String& property, const godot::String& what );
};

// Bakes the scenes of one package: a picture several of them show is one chunk.
class SceneBaker
{
public:
	explicit SceneBaker( cb::package::Package& item )
		: m_item( item )
	{
	}
	// Adds the scene at `root` as a chunk named `name` (its res:// path), after the pictures it
	// shows. `left` gets what a package cannot keep (a path out of the scene, a picture too large).
	// False, with why, when it is no scene a package can hold (too many nodes).
	bool Bake( godot::Node* root, const std::string& name, cb::package::SceneUse use, LeftOut& left, godot::String& why );

private:
	friend class SceneWriter;
	// The picture's chunk; false, and why, when it has none of a size and format a package takes.
	bool TextureChunk( const godot::Ref<godot::Texture2D>& texture, const std::string& scene, uint16_t& chunk, godot::String& why );

	cb::package::Package& m_item;
	std::map<uint64_t, uint16_t> m_textures; // by the resource's instance id
};

// The scene's nodes, from its chunk, each owned by the root (as a scene's are); null when there is
// none there. `left`, when given, gets what was left out.
godot::Node* BuildBaked( const cb::package::Package& item, size_t chunk, LeftOut* left = nullptr );

// Where a scene and the one built from its chunk differ, but for what was left out: the nodes' kinds,
// names and order, and every property each stores (their resources' too). Empty: the same.
godot::PackedStringArray CompareBaked( godot::Node* scene, godot::Node* built, const LeftOut& left );

// (Before Godot goes: the default objects kept to know what a property is by default.)
void ClearSceneDefaults();

} // namespace cb::gd
