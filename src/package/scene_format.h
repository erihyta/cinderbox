#pragma once

// A scene as a package keeps it (docs/step6e-plan.md §2): every node and resource of it by its kind
// (its class's name) and the properties it stores that are not its kind's default. Nothing here
// knows what a kind or a property is: the bake writes what Godot's own lists say
// (src/godot/scene_bake.h), and the game builds the kinds it approves (approved_kinds.h), each
// property checked against Godot's lists again. So no property is named by hand, and a kind approved
// later shows in packages already published.
//
// The reader checks the shape: counts against caps, names, text, every number finite, a parent before
// its child, a resource before what holds it (so none holds itself), a node's paths inside the scene.
//
// A scene chunk: u8 use (SceneUse), then packed (below):
//
//   u16 names, each str8                     the kinds' and properties' names, by their number
//   u32 resources, each: u16 kind, its properties
//   u32 nodes, each: u16 kind, u8 base (NodeBase), str8 name, u32 parent (the number of one before it;
//       the root's: 0xFFFFFFFF), its properties
//   (properties: u16 count, each u16 name, a value; a value: u8 ValueKind and what it holds)
//
// A texture chunk: u8 format (TextureFormat), u8 mipmaps (1: the whole chain), u16 width, u16 height,
// then packed: the pixels or blocks, the largest picture first. (Heights: whole numbers of 1/1024 m, each
// as it differs from what its neighbours expect, all their lowest bytes first. Read, they are Rf's floats.)
//
// Packed: u8 0 and the bytes, or u8 1, u32 their size and the bytes deflated.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cb::package
{

inline constexpr uint32_t kMaxSceneNodes = 32768;
inline constexpr uint32_t kMaxSceneResources = 16384;
inline constexpr uint32_t kMaxSceneDepth = 200;	 // nodes under nodes
inline constexpr uint32_t kMaxProperties = 2048; // one node's or resource's
inline constexpr uint32_t kMaxValueDepth = 8;	 // lists in lists
inline constexpr uint32_t kMaxValues = 1'000'000; // what its lists and tables hold, all together
inline constexpr size_t kMaxNodeName = 128;
inline constexpr size_t kMaxSceneText = 262144; // a text property's bytes
inline constexpr uint32_t kMaxTextureSide = 4096;
// What a scene or a texture unpacks to, and everything of a package together.
inline constexpr uint64_t kMaxUnpackedBytes = 64u << 20;
inline constexpr uint64_t kMaxPackageUnpackedBytes = 384u << 20;

// What a scene is for: which approved kinds it may have, and what the game does with it.
enum class SceneUse : uint8_t
{
	Hud = 1,
	Look = 2,	   // an item's, an effect's, an entity's, the world's reactions
	Character = 3, // a character's, or its ragdoll's
	Map = 4,	   // a level's: its nodes in the game's tree, its sky, its fog
	Part = 5,	   // one a map's resource holds (a terrain's plant): no scene of its own
};

// What an unapproved kind's node is built as: an empty one of these, at its place.
enum class NodeBase : uint8_t
{
	Node = 0,
	Node3D = 1,
	Control = 2,
	Node2D = 3,
};

// Godot's types, by our numbers.
enum class ValueKind : uint8_t
{
	Bool = 1,	 // whole
	Int = 2,	 // whole
	Float = 3,	 // number
	Text = 4,	 // text
	Name = 5,	 // text: a StringName
	Path = 6,	 // text: a NodePath
	Nothing = 7, // no resource, where the kind's default has one
	// Floats, as many as FloatsOf says:
	Vector2 = 10,
	Rect2 = 11,
	Vector3 = 12,
	Transform2D = 13,
	Vector4 = 14,
	Plane = 15,
	Quaternion = 16,
	Aabb = 17,
	Basis = 18,
	Transform3D = 19,
	Color = 20,
	// Wholes, as many as WholesOf says:
	Vector2i = 25,
	Rect2i = 26,
	Vector3i = 27,
	Vector4i = 28,
	Resource = 30, // whole: the number of a resource of the scene
	Chunk = 31,	   // whole: the number of a chunk of the package: a texture, a mesh's arrays
	List = 40,	   // values
	Table = 41,	   // values: key, value, key, value
	// Raw arrays:
	Bytes = 50,
	Ints = 51,	   // wholes, 32 bits
	Longs = 52,	   // wholes
	Floats = 53,   // floats
	Doubles = 54,  // numbers
	Texts = 55,	   // texts
	Vector2s = 56, // floats, 2 each
	Vector3s = 57, // 3
	Colors = 58,   // 4
	Vector4s = 59, // 4
	Transform3Ds = 60, // 12: a list of them (a terrain's plants)
};
// How many floats (or whole numbers) a kind of value holds; 0: none, or as many as it says.
size_t FloatsOf( ValueKind kind );
size_t WholesOf( ValueKind kind );
// How many floats each element of a raw array of them has (0: not one).
size_t FloatsEach( ValueKind kind );
// A raw array, a list or a table: built only where its kind was looked at (approved_kinds.h). (Texts
// are none.)
bool IsArray( ValueKind kind );

struct Value
{
	ValueKind kind = ValueKind::Bool;
	int64_t whole = 0;
	double number = 0.0;
	std::string text;
	std::vector<float> floats;
	std::vector<int64_t> wholes;
	std::vector<double> numbers;
	std::vector<uint8_t> bytes;
	std::vector<std::string> texts;
	std::vector<Value> values;
	bool operator==( const Value& ) const = default;
};

struct Property
{
	uint16_t name = 0; // of Scene::names
	Value value;
	bool operator==( const Property& ) const = default;
};

struct SceneResource
{
	uint16_t kind = 0; // of Scene::names
	std::vector<Property> properties;
	bool operator==( const SceneResource& ) const = default;
};

inline constexpr uint32_t kNoParent = 0xFFFFFFFF;
struct SceneNode
{
	uint16_t kind = 0; // of Scene::names
	NodeBase base = NodeBase::Node;
	std::string name;
	uint32_t parent = kNoParent;
	std::vector<Property> properties;
	bool operator==( const SceneNode& ) const = default;
};

struct Scene
{
	SceneUse use = SceneUse::Hud;
	std::vector<std::string> names;
	std::vector<SceneResource> resources; // one before what holds it
	std::vector<SceneNode> nodes;		  // node 0 its root
	std::vector<uint16_t> chunks;		  // the package's chunks its values name (the reader's)
	bool operator==( const Scene& ) const = default;
};

// Whether `name` may be a node's: what Godot takes (UTF-8, no . : @ / " %, nothing unprintable).
bool NodeNameFits( const std::string& name );
// Whether a node path, from a node `depth` under its scene's root, stays inside the scene: names, "."
// and "..", a name of the scene's own ("%Stats"), and after a ":" a property.
bool PathInside( const std::string& path, int depth );

enum class TextureFormat : uint8_t
{
	Rgba8 = 1,
	R8 = 2,
	Rg8 = 3,
	Bc1 = 4,   // DXT1
	Bc3 = 5,   // DXT5
	Bc4 = 6,   // RGTC_R
	Bc5 = 7,   // RGTC_RG
	Bc6h = 8,  // BPTC_RGBF
	Bc6hu = 9, // BPTC_RGBFU
	Bc7 = 10,  // BPTC_RGBA
	Rf = 11,   // a 32-bit float: heights
	Rh = 12,   // a 16-bit float
	Heights = 13, // a terrain's, on the simulation's grid (1/1024 m): what is drawn is what is walked on
	Bits = 14,	  // 32 bits that are no number (what is painted where on a terrain)
};
bool TextureFormatKnown( uint8_t format );
// A height as a package keeps it: the nearest on the simulation's grid.
inline constexpr float kHeightGrid = 1024.0f;
inline constexpr float kMostHeight = 16384.0f;
float OnGrid( float height );
// How many bytes a picture has, with its mipmaps when it has them.
uint64_t TextureBytes( TextureFormat format, uint32_t width, uint32_t height, bool mipmaps );

struct Texture
{
	TextureFormat format = TextureFormat::Bc7;
	bool mipmaps = false;
	uint16_t width = 0;
	uint16_t height = 0;
	std::vector<uint8_t> pixels;
	bool operator==( const Texture& ) const = default;
};

// `room`: how much more the package may unpack to; what this takes of it goes off.
bool ReadScene( const std::vector<uint8_t>& bytes, Scene& scene, uint64_t& room, std::string& why );
bool ReadTexture( const std::vector<uint8_t>& bytes, Texture& texture, uint64_t& room, std::string& why );
// (`deflate` off: as it is, for a fuzzer to change.)
std::vector<uint8_t> EncodeScene( const Scene& scene, bool deflate = true );
std::vector<uint8_t> EncodeTexture( const Texture& texture );

} // namespace cb::package
