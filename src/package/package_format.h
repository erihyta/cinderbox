#pragma once

// A package (step 6b, M298; once called a cooked item; docs/step6b-plan.md §4, §5): what a mod's
// look and its simulation data reach players as, instead of a Godot pack. One file, <sha256>.cbpackage,
// named by its SHA-256 (E1). This library is its only reader: plain C++, no Godot types (as src/expr and
// src/sheet), so the game, the server, the store and the tools read a package the same way, and a
// fuzzer can run it alone (E8). Everything is checked before anything is given out: sizes before
// bytes, each chunk's hash, every count against a cap, every float finite, every reference to a
// chunk of the right kind. A package is refused whole on its first problem, with why.
//
// The file, little-endian:
//
//   "CBPK"  u32 format version (kFormatVersion)  u32 manifest size  manifest  chunks
//
// A scene chunk (a look, a character, a HUD) and a texture chunk: scene_format.h.
//
// The manifest:
//
//   u32 engine version   the reader's version the package was cooked for (kEngineVersion)
//   str8 mod             the mod's name ([a-z0-9_]), at most 64
//   u16 chunk count, then each: u8 kind, str16 name, u64 size, 32 bytes SHA-256
//   u16 reads count, then each: u8 what (ReadKind), str8 name: the names the package reads (a server
//       can say early what it lacks)
//   the budgets: u32 triangles, vertices, texture bytes, sound milliseconds, parts (what it uses,
//       checked against what the chunks hold, so a store can refuse before anyone downloads)
//
// The chunks follow the manifest back to back, in its order, and fill the file to its end.
// (str8: a u8 length and the bytes; str16: a u16 length.)

#include "scene_format.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace cb::package
{

inline constexpr uint32_t kFormatVersion = 1;
// The game a package is cooked for; the reader reads every one up to its own. A package says the least its
// chunks need (EngineVersionOf), so one without what is new is the same file as before. 6: terrain (heights,
// what is painted on them, scenes inside a scene's resources). 5: maps. 4: looks and characters as
// scenes; 3: HUDs as scenes, and textures. (What an older one has instead is refused: publish it again.)
inline constexpr uint32_t kEngineVersion = 6;
inline constexpr uint32_t kEngineVersionOfTerrain = 6;
inline constexpr uint32_t kEngineVersionOfMaps = 5;
inline constexpr uint32_t kEngineVersionWithoutMaps = 4;

// The caps: what a chunk, a package and each kind of thing may be at most.
inline constexpr uint64_t kMaxPackageBytes = 128u << 20;
inline constexpr uint64_t kMaxChunkBytes = 16u << 20;
inline constexpr uint32_t kMaxManifestBytes = 1u << 20;
inline constexpr uint32_t kMaxChunks = 4096;
inline constexpr uint32_t kMaxReads = 4096;
inline constexpr size_t kMaxModName = 64;
inline constexpr size_t kMaxChunkName = 256;
inline constexpr size_t kMaxName = 64;
inline constexpr uint64_t kMaxTextBytes = 4u << 20;	   // a simulation file's, a sheet's
inline constexpr uint64_t kMaxMapBytes = 64u << 20;	   // a baked map's, unpacked (sim/map.h, kMapByteLimit)
inline constexpr uint32_t kMaxSurfaces = 64;			   // a mesh's
inline constexpr uint32_t kMaxSurfaceVertices = 262144; // a surface's
inline constexpr uint32_t kMaxSurfaceIndices = 3u * 262144u;
inline constexpr uint32_t kMaxPackageVertices = 1u << 21; // every mesh of a package together
inline constexpr uint32_t kMaxBones = 1024;
inline constexpr float kMaxCoordinate = 100000.0f; // metres, a position's part
inline constexpr uint32_t kMaxSoundMilliseconds = 60000;
inline constexpr uint32_t kMaxSoundRate = 96000;

enum class ChunkKind : uint8_t
{
	SimCfg = 1,	  // a simulation file: items/<kind>.cfg, kinds/<kind>.cfg, motions/<owner>.cfg, anim/<pack>/{anim,graph}.cfg (text)
	Ozz = 2,	  // a skeleton or a clip: ozz's own archive
	Sheet = 3,	  // a sheet's text, by its res:// path
	Mesh = 4,	  // vertex arrays and indices, per surface
	Material = 5, // these two, and 8 and 9, are of packages made for an older game: refused
	Look = 6,
	Sound = 7,	  // a WAV file, whole (E2: Godot reads it, after the header is checked here)
	Pack = 8,
	Hud = 9,
	Scene = 10,	  // a scene, every node and property of it (scene_format.h): a look, a character, a HUD, a map
	Texture = 11, // a picture, ready for the graphics card
	Map = 12,	  // a baked map, maps/<map>.cbmap (sim/map.h), packed: the server's and every game's level
};
const char* ChunkKindName( ChunkKind kind );

enum class ReadKind : uint8_t
{
	Field = 1,
	Event = 2,
	Action = 3,
	Status = 4,
	ItemKind = 5,
};

// --- A mesh ---------------------------------------------------------------------------------------

// What a surface's vertices carry besides their positions (bits).
enum SurfaceFormat : uint8_t
{
	kHasNormals = 1 << 0,
	kHasTangents = 1 << 1,
	kHasUv = 1 << 2,
	kHasUv2 = 1 << 3,
	kHasColors = 1 << 4,
	kHasSkin = 1 << 5, // four bones (u16) and four weights a vertex
	kSurfaceFormatAll = 0x3F,
};

struct Surface
{
	uint8_t format = 0;
	uint32_t vertexCount = 0;
	std::vector<float> positions; // 3 a vertex
	std::vector<float> normals;	  // 3
	std::vector<float> tangents;  // 4
	std::vector<float> uv;		  // 2
	std::vector<float> uv2;		  // 2
	std::vector<float> colors;	  // 4
	std::vector<uint16_t> bones;  // 4
	std::vector<float> weights;	  // 4
	std::vector<uint32_t> indices; // triangles (3 each); none: the vertices are the triangles
	std::array<float, 6> aabb{};   // min x y z, max x y z
	bool operator==( const Surface& ) const = default;
};

struct Mesh
{
	uint16_t boneCount = 0; // the skeleton's joints a skinned surface may name (0: none is)
	std::vector<Surface> surfaces;
	bool operator==( const Mesh& ) const = default;
};

// --- A sound: a WAV file (E2), its header read here -------------------------------------------------

struct Sound
{
	uint16_t format = 1; // 1 PCM, 3 IEEE float
	uint16_t channels = 1;
	uint32_t rate = 44100;
	uint16_t bitsPerSample = 16;
	uint32_t milliseconds = 0;
	// Where its samples are in the chunk (M305: they are what the game gives Godot, no WAV file).
	uint32_t dataOffset = 0;
	uint32_t dataBytes = 0;
	bool operator==( const Sound& ) const = default;
};

// --- A baked map ------------------------------------------------------------------------------------

// Its bytes as the server sends them (what is in them is the simulation's to check: DeserializeMap).
struct Map
{
	std::vector<uint8_t> bytes;
	bool operator==( const Map& ) const = default;
};
std::vector<uint8_t> EncodeMap( const std::vector<uint8_t>& map );

// --- The package ---------------------------------------------------------------------------------------

struct Budgets
{
	uint32_t triangles = 0;
	uint32_t vertices = 0;
	uint32_t textureBytes = 0;
	uint32_t soundMilliseconds = 0;
	uint32_t parts = 0;
	bool operator==( const Budgets& ) const = default;
};

struct NameRead
{
	ReadKind what = ReadKind::Field;
	std::string name;
	bool operator==( const NameRead& ) const = default;
};

struct Chunk
{
	ChunkKind kind = ChunkKind::SimCfg;
	std::string name;
	std::vector<uint8_t> bytes;
	// What the reader made of it (the kinds that are not plain bytes or text).
	std::variant<std::monostate, Mesh, Sound, Scene, Texture, Map> read;
};

struct Package
{
	uint32_t engineVersion = kEngineVersionWithoutMaps;
	std::string mod;
	std::vector<Chunk> chunks;
	std::vector<NameRead> reads;
	Budgets budgets;
};

// A package from its bytes: true, or false with why (the first problem; nothing given out then).
bool Read( const uint8_t* data, size_t size, Package& out, std::string& why );

// The bytes of a package (the cooker's, the tests'): each chunk's bytes as given (Encode* below make
// them from the structs), the sizes, the hashes and the budgets filled in. The budgets are worked
// out from the chunks, as Read checks them.
std::vector<uint8_t> Write( const Package& item );
// The least engine version a chunk needs (0: any).
uint32_t EngineVersionOf( const Chunk& chunk );
std::vector<uint8_t> EncodeMesh( const Mesh& mesh );
// The map a package has by its name (maps/<name>.cbmap); null: none.
const Map* MapOf( const Package& item, const std::string& name );
// The maps it has, by their names.
std::vector<std::string> MapNames( const Package& item );
// What a package's chunks use (the manifest's budgets): the reader's sum, for the writer.
Budgets BudgetsOf( const Package& item );

// What a package holds, in words (cb_package dump).
std::string Describe( const Package& item );

} // namespace cb::package
