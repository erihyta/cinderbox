#pragma once

// What the generic bake and its builder share (scene_bake.h): what Godot says of a kind's properties
// and their limits, values as a package keeps them and as Godot has them, pictures, meshes, and
// whether two things are alike.

#include "approved_kinds.h"
#include "package_format.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace cb::gd::scenes
{

godot::String FromUtf8( const std::string& s );
std::string Utf8( const godot::String& s );
godot::ClassDBSingleton* Kinds();

// The game's own shaders, where its project and a mod's have them (the SDK's copy), and Terrain3D's sea.
inline constexpr const char* kShaderFolders[] = { "res://shaders/", "res://addons/cinderbox/shaders/", "res://addons/terrain_3d/extras/shaders/" };

// --- What Godot says of a kind ----------------------------------------------------------------------

// One of its properties, as Godot lists it.
struct Known
{
	godot::Variant::Type type = godot::Variant::NIL;
	int64_t hint = godot::PROPERTY_HINT_NONE;
	godot::String hintText;
	godot::String kind; // the resources it takes, when its hint does not say
	bool stored = false;
	bool edited = false; // the editor shows it
};
using KnownProperties = std::map<godot::String, Known>;

// Properties no package brings, whatever Godot lists: a script, what a node belongs to, a resource's
// file, which thread a node runs on, what ends the game.
bool Never( const godot::String& name );
KnownProperties PropertiesOf( godot::Object* object );

// A fresh object of a kind, kept: what its properties are by default. (A Variant holds it: a resource
// stays referenced; a node is freed by ClearSceneDefaults.)
struct Plain
{
	godot::Variant held;
	godot::Object* object = nullptr; // null: not a kind Godot makes
	KnownProperties known;
};
const Plain& PlainOf( const godot::String& kind );
// A property of an object: its kind's, or one it has only since another was set (`grown`: its list
// then, asked for again when `stale`). Null: none a package may set.
// `entry`: one of what the object grows by ("item/3/mesh"), which Godot lists as no property to keep
// until it is something.
const Known* KnownOf( godot::Object* object, const godot::String& name, KnownProperties& grown, bool& stale, int& looks, bool entry = false );

// What an object stores, in its own order.
std::vector<std::pair<godot::String, godot::Variant>> StoredOf( godot::Object* object );

// --- Limits -----------------------------------------------------------------------------------------

// The limits Godot gives a property's number ("0,100,1,or_greater"), or ours where it gives none.
// `kind` may be null (a kind not on the list: Godot's alone).
void LimitsOf( const Known& k, const cb::package::ApprovedKind* kind, const std::string& name, bool whole, double& lo, double& hi );
// Whether a whole number is one of an enum's choices ("Off,On" or "Off:0,On:4").
bool IsChoice( const godot::String& hint, int64_t v );
bool IsMask( const Known& k );
// Whether a property takes a resource of a kind: its hint's list ("Texture2D,-AtlasTexture"), or its class.
bool Takes( const Known& k, const godot::String& kind );

// --- Values -----------------------------------------------------------------------------------------

// A value that needs no resource, as Godot's, its floats as they are; NIL: another kind's.
godot::Variant PlainVariant( const cb::package::Value& v );
size_t ElementsOf( const cb::package::Value& v );

// --- Pictures and meshes ----------------------------------------------------------------------------

// A picture as Godot's import keeps it (a package has its pixels, not how it was made).
bool IsPicture( godot::Object* object );
godot::Ref<godot::ImageTexture> PictureOf( const cb::package::Texture& t );
// The image itself (a terrain's heights, what is painted on it); null: one Godot does not take.
godot::Ref<godot::Image> ImageOf( const cb::package::Texture& t );
// An image as it is, to the last bit; as a terrain's heights or bits, when `format` is one of those.
bool ImageFrom( const godot::Ref<godot::Image>& image, cb::package::TextureFormat format, cb::package::Texture& out, godot::String& why );
// An image as a package's picture: as the import made it when the graphics card reads that, else made
// so. False, and why, when it is none.
bool PictureFrom( godot::Ref<godot::Image> image, cb::package::Texture& out, godot::String& why );
// Any mesh's triangles; false, and why, when a package takes none of it. `left` gets what of it is not kept.
bool MeshFrom( const godot::Ref<godot::Mesh>& mesh, cb::package::Mesh& out, godot::PackedStringArray& left, godot::String& why );
// Its surfaces added to `out`.
void AddSurfaces( const cb::package::Mesh& mesh, godot::ArrayMesh* out );

// --- Alike ------------------------------------------------------------------------------------------

bool Near( double a, double b );
// Numbers as far as a float holds them, resources by what they store, pictures by their size, meshes by
// their arrays. `why` gets where two meshes part.
bool Same( const godot::Variant& a, const godot::Variant& b, godot::String* why = nullptr );

} // namespace cb::gd::scenes
