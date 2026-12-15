#pragma once

// The generic bake (docs/step6e-plan.md §2): a scene as a scene chunk of its package
// (src/package/scene_format.h), and built from it again.
//
// The bake (scene_bake.cpp) names no property: it writes every node and every resource it holds,
// each property Godot's own list says is stored and whose value is not the kind's default. Pictures
// become texture chunks, as Godot's import made them; a mesh that is not one of Godot's shapes, its
// arrays. Never written: scripts, signals, groups, metadata; and what is the simulation's alone (a
// body's shapes, its joints), which its own bakes read.
//
// The builder (scene_build.cpp) trusts nothing in it: anyone can write a package by hand. It builds
// the kinds on the approved list (src/package/approved_kinds.h) and sets a property only when Godot
// lists it for the kind, as stored and of the value's type, its numbers within the limits Godot gives
// them. What it skips it says (LeftOut): publishing asks it, so a modder reads what this game will
// not show.

#include "package_format.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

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

// What the bake says of a scene besides its nodes, kept with its root: "carried" (where a hand
// carries it), "icon", "tracks" (what a character's animations move besides its bones). Built, it is
// metadata of the root: "cb_carried", "cb_icon", "cb_tracks". (A map's entities and their pieces have
// their numbers besides, "cb_look": the ones its baked map names them by.)
using Besides = std::vector<std::pair<godot::String, godot::Variant>>;

// Bakes the scenes of one package: a picture or a mesh several of them show is one chunk.
class SceneBaker
{
public:
	explicit SceneBaker( cb::package::Package& item )
		: m_item( item )
	{
	}
	// Adds the scene at `root` as a chunk named `name` (its res:// path), after the pictures and
	// meshes it shows. `left` gets what a package cannot keep (a path out of the scene, a picture too
	// large). False, with why, when it is no scene a package can hold (too many nodes).
	bool Bake( godot::Node* root, const std::string& name, cb::package::SceneUse use, LeftOut& left, godot::String& why, const Besides& besides = {} );

private:
	friend class SceneWriter;
	bool PictureChunk( const godot::Ref<godot::Texture2D>& texture, const std::string& scene, uint16_t& chunk, godot::String& why );
	// An image a resource holds, as it is (a terrain's heights, as heights).
	bool ImageChunk( const godot::Ref<godot::Image>& image, cb::package::TextureFormat format, const std::string& scene, uint16_t& chunk, godot::String& why );
	// A scene a resource holds (a plant's): a scene chunk of its own, for nothing but that. `left` gets what of it is not shown.
	bool PartChunk( const godot::Ref<godot::PackedScene>& part, const std::string& scene, uint16_t& chunk, godot::PackedStringArray& left, godot::String& why );
	bool MeshChunk( const godot::Ref<godot::Mesh>& mesh, const std::string& scene, uint16_t& chunk, godot::PackedStringArray& left, godot::String& why );
	uint16_t Add( cb::package::ChunkKind kind, const godot::Ref<godot::Resource>& of, const std::string& otherwise, std::vector<uint8_t> bytes );

	cb::package::Package& m_item;
	std::map<uint64_t, uint16_t> m_made; // by the resource's instance id
};

// What a package's scenes share: a picture is made once.
struct PackageResources
{
	std::map<uint16_t, godot::Ref<godot::Texture2D>> pictures;
};

// The scene's nodes, from its chunk, each owned by the root (as a scene's are); null when there is
// none there. `left`, when given, gets what was left out.
godot::Node* BuildBaked( const cb::package::Package& item, size_t chunk, LeftOut* left = nullptr, PackageResources* shared = nullptr );

// A scene baked in memory as publishing bakes it, read back by the package reader and built: what the
// game would show of it. Null, and why, when a package cannot hold it. `read` gets the package (its
// scene the last chunk).
godot::Node* Rebuilt( godot::Node* root, const godot::String& path, cb::package::SceneUse use, LeftOut& left, godot::String& why,
					  cb::package::Package* read = nullptr, const Besides& besides = {} );

// Where a scene and the one built from its chunk differ, but for what was left out: the nodes' kinds,
// names and order, and every property each stores (their resources' too). Empty: the same.
godot::PackedStringArray CompareBaked( godot::Node* scene, godot::Node* built, cb::package::SceneUse use, const LeftOut& left );

// Sets a property of an object as a package could have set it: one its kind stores, within its limits
// (a number past them: the nearest it may be), of its type or a number made so. What a sheet's
// rules, a HUD's bindings and a look's animations set goes through it: a server's number may be any. `property` may go into what the object holds
// ("material_override:emission_energy_multiplier"). False: none it may set.
bool SetWithin( godot::Object* object, const godot::String& property, const godot::Variant& value );
// The same, not set: `value` made what it may be there.
bool Within( godot::Object* object, const godot::String& property, godot::Variant& value );

// (Before Godot goes: the default objects kept to know what a property is by default.)
void ClearSceneDefaults();

} // namespace cb::gd
