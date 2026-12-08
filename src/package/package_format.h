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
// A look chunk (M300 to M302): u16 part count, u8 flags (1: complete, 2: a character's, 4: still), 12 floats
// carried; a character's: u8 driver, 4 floats body colour, 12 floats pose in root, u16 skeleton part,
// u16 bone count, each bone (str8 name, i16 parent, 12 floats rest, 12 floats pose); then each part
// (u8 kind, str8 name, i16 parent, 12 floats, u8 visible; a mesh: u16 mesh, u8 materials and each u16,
// u8 shadow, u32 layers, u8 skinned and its binds: u16 count, each u16 bone and 12 floats; a bone or a
// socket: str8 bone).
//
// A HUD chunk (M304): u16 resource count, each (u8 kind: 1 a StyleBoxFlat, 2 a LabelSettings; its
// fields); u16 control count, each (u8 kind of the control list, str8 name, i16 parent, its fields).
// Fields are u16 count, each u16 id and its value: its channels as floats, a text (str16), texts (u16
// count, each str16), or a resource's index (u16).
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

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace cb::package
{

inline constexpr uint32_t kFormatVersion = 1;
// The game a package is cooked for; the reader reads every one up to its own. 2: a player part says
// the animation it plays when its look is shown (its autoplay).
inline constexpr uint32_t kEngineVersion = 2;

// The caps: what a chunk, a package and each kind of thing may be at most.
inline constexpr uint64_t kMaxPackageBytes = 64u << 20;
inline constexpr uint64_t kMaxChunkBytes = 16u << 20;
inline constexpr uint32_t kMaxManifestBytes = 1u << 20;
inline constexpr uint32_t kMaxChunks = 4096;
inline constexpr uint32_t kMaxReads = 4096;
inline constexpr size_t kMaxModName = 64;
inline constexpr size_t kMaxChunkName = 256;
inline constexpr size_t kMaxName = 64;
inline constexpr uint64_t kMaxTextBytes = 4u << 20;	   // a simulation file's, a sheet's
inline constexpr uint32_t kMaxSurfaces = 64;			   // a mesh's
inline constexpr uint32_t kMaxSurfaceVertices = 262144; // a surface's
inline constexpr uint32_t kMaxSurfaceIndices = 3u * 262144u;
inline constexpr uint32_t kMaxPackageVertices = 1u << 21; // every mesh of a package together
inline constexpr uint32_t kMaxBones = 1024;
inline constexpr float kMaxCoordinate = 100000.0f; // metres, a position's or a transform's part
inline constexpr uint32_t kMaxMaterialFields = 64;
inline constexpr uint32_t kMaxParts = 4096; // a look's
inline constexpr uint32_t kMaxSoundMilliseconds = 60000;
inline constexpr uint32_t kMaxSoundRate = 96000;
inline constexpr uint32_t kMaxControls = 1024;	  // a HUD's
inline constexpr uint32_t kMaxHudResources = 256; // its style boxes and label settings
inline constexpr size_t kMaxHudText = 4096;		  // a text field's bytes
inline constexpr size_t kMaxHudTexts = 256;		  // a list of texts' entries

enum class ChunkKind : uint8_t
{
	SimCfg = 1,	  // a simulation file: items/<kind>.cfg, kinds/<kind>.cfg, motions/<owner>.cfg, anim/<pack>/{anim,graph}.cfg (text)
	Ozz = 2,	  // a skeleton or a clip: ozz's own archive
	Sheet = 3,	  // a sheet's text, by its res:// path
	Mesh = 4,	  // vertex arrays and indices, per surface
	Material = 5, // a StandardMaterial3D's fields, from a fixed list (E4)
	Look = 6,	  // a scene's parts: a tree of kinds from a fixed list, each with its fields (E7)
	Sound = 7,	  // a WAV file, whole (E2: Godot reads it, after the header is checked here)
	Pack = 8,	  // a Godot pack (zip) of what was not cooked yet (M299 to M304): refused since M305, when
				  // nothing of a package goes through a Godot loader
	Hud = 9,	  // a HUD scene: controls of a fixed list, each with its fields (E6, M304)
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

// --- A material: Godot's StandardMaterial3D, a fixed list of its fields (E4) ----------------------

enum class MaterialField : uint16_t
{
	AlbedoColor = 1,	   // rgba, each 0..1
	Metallic = 2,		   // 0..1
	Roughness = 3,		   // 0..1
	EmissionEnabled = 4,   // bool
	Emission = 5,		   // rgb, each 0..1
	EmissionEnergy = 6,	   // 0..1000
	Transparency = 7,	   // 0 disabled, 1 alpha, 2 alpha scissor, 3 alpha hash, 4 depth pre-pass
	AlphaScissor = 8,	   // 0..1
	ShadingMode = 9,	   // 0 unshaded, 1 per pixel, 2 per vertex
	CullMode = 10,		   // 0 back, 1 front, 2 disabled
	BillboardMode = 11,	   // 0 disabled, 1 enabled, 2 fixed Y, 3 particles
	VertexColorAlbedo = 12, // bool
	NoDepthTest = 13,	   // bool
	RenderPriority = 14,   // -128..127
	AlbedoTexture = 15,	   // a texture chunk (none yet: textures come with E3)
	EmissionTexture = 16,
	NormalEnabled = 17,	   // bool
	NormalTexture = 18,
	NormalScale = 19,	   // -16..16
	BlendMode = 20,		   // 0 mix, 1 add, 2 subtract, 3 multiply, 4 premultiplied alpha (M302)
	ParticlesAnimHFrames = 21, // 1..128: a particle's frames across (billboard 3)
	ParticlesAnimVFrames = 22, // 1..128
	ParticlesAnimLoop = 23,	   // bool
};
const char* MaterialFieldName( MaterialField field );

// Fields: a material's, an emitter's, a light's, each a fixed list of Godot's own property names
// (M300, M302). An emitter's "process:" ones are its ParticleProcessMaterial's.
enum class FieldKind : uint8_t
{
	Material,
	Emitter,
	Light,
	Control,	   // a HUD's controls' (M304): Godot's and our HUD nodes' property names
	StyleBox,	   // a StyleBoxFlat's
	LabelSettings, // a LabelSettings'
};
// What a field holds besides numbers (M304: a HUD's).
enum FieldType : uint8_t
{
	kNumbers = 0,
	kText = 1,			// a text (UTF-8, at most kMaxHudText)
	kTexts = 2,			// a list of texts
	kStyle = 3,			// a StyleBoxFlat of the HUD, by its index
	kLabelSettings = 4, // a LabelSettings of the HUD, by its index
	kPath = 5,			// a node path from the control: names, "." and "..", climbing no higher than the HUD
	kSheet = 6,			// a sheet of the package, by its res:// path
};
struct FieldSpec
{
	uint16_t id;
	const char* name;
	uint8_t channels; // 1 a number, 2 a 2D vector, 3 a vector or an rgb colour, 4 an rgba colour (0: a texture: not yet, E3)
	bool integral;	  // a bool or an enum: whole numbers only
	bool color;		  // 3 or 4 channels: a colour (else a vector)
	float lo, hi;	  // each channel's range
	uint8_t type = kNumbers;
};
const std::vector<FieldSpec>& FieldList( FieldKind kind );
const FieldSpec* FieldOf( FieldKind kind, uint16_t id );

// An emitter's or a light's field's value (a material's are MaterialValue's, the same); a HUD's
// texts in `text` and `texts`, a resource's index in numbers[0].
struct FieldValue
{
	uint16_t field = 0;
	std::array<float, 4> numbers{};
	std::string text;
	std::vector<std::string> texts;
	bool operator==( const FieldValue& ) const = default;
};
// The fields of `kind` called `name` (a HUD's may have two: a number and a text, as Range's value and
// CbKey's).
std::vector<const FieldSpec*> FieldsNamed( FieldKind kind, const std::string& name );

// What an animation's track may change (M302): a fixed list, Godot's property names.
struct TrackProperty
{
	uint8_t id;
	const char* name;
	uint8_t channels;
	bool integral;
	bool color;
	float lo, hi;
};
const TrackProperty* TrackPropertyOf( uint8_t id );
const TrackProperty* TrackPropertyNamed( const std::string& name );

// A field's value: a number (a bool 0 or 1, an enum's index), a colour (rgb or rgba), or a chunk.
struct MaterialValue
{
	MaterialField field = MaterialField::Metallic;
	std::array<float, 4> numbers{}; // (a colour's channels; a number in [0])
	bool operator==( const MaterialValue& ) const = default;
};

struct Material
{
	std::vector<MaterialValue> fields; // each field once
	bool operator==( const Material& ) const = default;
};

// --- A look: a scene's parts (E7) -------------------------------------------------------------------

enum class PartKind : uint8_t
{
	Node = 1, // a place, a name for paths (Node3D, Marker3D)
	Mesh = 2, // a MeshInstance3D: a mesh chunk, materials per surface
	Bone = 3, // a BoneAttachment3D: what is under it follows the bone
	Socket = 4,	 // a CbSocket: where a character holds an item (M301)
	Emitter = 5, // a GPUParticles3D, its ParticleProcessMaterial and its draw pass (M302)
	Light = 6,	 // an OmniLight3D or a SpotLight3D (M302)
	Rules = 7,	 // a CbRules: its sheet, by its path (a sheet chunk of the package) (M302)
	Player = 8,	 // an AnimationPlayer and its animations' value tracks (M302)
	Link = 9,	 // a CbLinkLook: what a motion's line looks like (its motion, its scene, the socket it starts at) (M305)
	Prompt = 10, // a CbPrompt: what E does to its entity, said where it is ("Press" "Button") (M325.1)
};

// An emitter's gradient (its colour over its life) and curve (its scale over its life) (M302).
struct ColorPoint
{
	float offset = 0.0f;
	std::array<float, 4> color{ 1, 1, 1, 1 };
	bool operator==( const ColorPoint& ) const = default;
};
struct CurvePoint
{
	float x = 0.0f, y = 0.0f, left = 0.0f, right = 0.0f;
	uint8_t leftMode = 0, rightMode = 0; // 0 free, 1 linear
	bool operator==( const CurvePoint& ) const = default;
};

// An animation's value track (M302): what it changes (a part's path from the player's root, a
// property of the list), how, and its keys (each key's channels in `values`).
struct Track
{
	std::string target;
	uint8_t property = 1;
	uint8_t interpolation = 1; // 0 nearest, 1 linear, 2 cubic, 3 linear angle, 4 cubic angle
	uint8_t update = 0;		   // 0 continuous, 1 discrete, 2 capture
	std::vector<float> times, values, transitions;
	bool operator==( const Track& ) const = default;
};
struct Animation
{
	std::string name;
	float length = 1.0f;
	uint8_t loop = 0; // 0 none, 1 linear, 2 ping-pong
	std::vector<Track> tracks;
	bool operator==( const Animation& ) const = default;
};
const char* PartKindName( PartKind kind );

struct Part
{
	PartKind kind = PartKind::Node;
	std::string name;
	int16_t parent = -1;				  // a part before this one (-1: the look's root)
	std::array<float, 12> transform{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 }; // basis by rows, then origin
	bool visible = true;
	// Mesh: its mesh chunk, a material chunk per surface (kNoChunk: the mesh's own), its shadow.
	uint16_t mesh = 0;
	std::vector<uint16_t> materials;
	uint8_t castShadow = 1; // 0 off, 1 on, 2 double sided, 3 shadows only
	uint32_t layers = 1;
	// Mesh: its materials each instance's own (a scene's materials local to it: a reaction changes
	// one bat's glow, not every bat's) (M302).
	bool ownMaterials = false;
	// Mesh, skinned to the character's skeleton (M301): each bind's bone (an index into
	// Character::bones) and bind pose; the mesh's bone indices are binds.
	bool skinned = false;
	std::vector<uint16_t> bindBones;
	std::vector<std::array<float, 12>> bindPoses;
	// Bone: the bone it follows. Socket: the bone it is on ("": its parent bone part's).
	std::string bone;
	// Emitter (M302): its draw pass's mesh and material chunks, its fields, its colour ramp and
	// scale curve (none: empty). Light: its kind (0 omni, 1 spot) and fields.
	uint16_t drawMesh = 0xFFFF;
	uint16_t drawMaterial = 0xFFFF;
	std::vector<FieldValue> fields;
	std::vector<ColorPoint> ramp;
	uint8_t rampInterpolation = 0; // 0 linear, 1 constant, 2 cubic
	std::vector<CurvePoint> curve;
	float curveMin = 0.0f, curveMax = 1.0f;
	uint8_t lightKind = 0;
	// Rules: its sheet's path (res://...cbsheet).
	std::string sheet;
	// Player: the part its tracks' paths start at, its animations, and the one it plays when the look
	// is shown (its autoplay; -1: none; a package cooked for engine version 2 on).
	int16_t playerRoot = -1;
	std::vector<Animation> animations;
	int16_t autoplay = -1;
	// Link (M305): the motion whose line it draws ("set/Motion", "": any), its scene (res://...tscn,
	// a look of the package) and the socket it starts at ("": the chest).
	std::string linkMotion, linkScene, linkFrom;
	// Prompt (M325.1): what E does, to what ("Press", "Button").
	std::string promptAction, promptObject;
	bool operator==( const Part& ) const = default;
};
inline constexpr uint16_t kNoChunk = 0xFFFF;

// A look: its parts (part 0 its scene's root), where a hand carries it, and whether it is the whole of
// what its scene shows (M300). One that is not (its scene has particles, an animation, reactions: what
// is cooked from M302 on) is drawn from its scene until it is.
// A character's bone (M301): Skeleton3D's, by its index.
struct Bone
{
	std::string name;
	int16_t parent = -1; // another bone (-1: none); not itself, nor below itself
	std::array<float, 12> rest{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
	std::array<float, 12> pose{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 }; // as the scene has it (what the pose does not drive keeps)
	bool operator==( const Bone& ) const = default;
};

// What a character's look has besides its parts (M301): how the simulation's pose drives it
// (CinderboxSkeleton's settings) and its skeleton.
struct Character
{
	enum : uint8_t
	{
		kRetarget = 1,	// the pose onto the bones' own rests (else exactly)
		kSlotColor = 2, // the body tinted in its player's colour
		kBoneBoxes = 4, // no skeleton: a box on each joint of the pose (the placeholder rig)
	};
	uint8_t driver = 0;
	std::array<float, 4> bodyColor{ 0.9f, 0.35f, 0.3f, 1.0f };
	std::array<float, 12> poseInRoot{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 }; // the pose's frame in the scene's
	uint16_t skeletonPart = 0xFFFF;											 // the Skeleton3D's part (0xFFFF: none)
	std::vector<Bone> bones;
	bool operator==( const Character& ) const = default;
};

struct Look
{
	std::vector<Part> parts;
	bool complete = false;
	bool still = false; // it only looks: nothing in it reacts, emits, lights or plays (M302)
	std::array<float, 12> carried{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 }; // the carrying grip in the scene's frame
	bool character = false; // a character's look: `body` says the rest
	Character body;
	bool operator==( const Look& ) const = default;
};

// --- A HUD (M304, E6): controls of a fixed list, their fields, their style resources ----------------

// The controls a HUD may have: Godot's and our HUD nodes, by class name.
struct ControlKind
{
	uint8_t id;
	const char* name;
};
const std::vector<ControlKind>& ControlKinds();
const ControlKind* ControlKindOf( uint8_t id );
const ControlKind* ControlKindNamed( const std::string& name );

struct HudResource
{
	enum : uint8_t
	{
		kStyleBoxFlat = 1,
		kLabelSettings = 2,
	};
	uint8_t kind = kStyleBoxFlat;
	std::vector<FieldValue> fields;
	bool operator==( const HudResource& ) const = default;
};

struct Control
{
	uint8_t kind = 1;
	std::string name;
	int16_t parent = -1; // a control before this one (-1: the HUD's root)
	std::vector<FieldValue> fields;
	bool operator==( const Control& ) const = default;
};

struct Hud
{
	std::vector<HudResource> resources;
	std::vector<Control> controls; // control 0 its scene's root
	bool operator==( const Hud& ) const = default;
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
	std::variant<std::monostate, Mesh, Material, Look, Sound, Hud> read;
};

struct Package
{
	uint32_t engineVersion = kEngineVersion;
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
std::vector<uint8_t> EncodeMesh( const Mesh& mesh );
std::vector<uint8_t> EncodeMaterial( const Material& material );
// (`engineVersion`: the game it is cooked for: 1 has no player's autoplay.)
std::vector<uint8_t> EncodeLook( const Look& look, uint32_t engineVersion = kEngineVersion );
std::vector<uint8_t> EncodeHud( const Hud& hud );
// What a package's chunks use (the manifest's budgets): the reader's sum, for the writer.
Budgets BudgetsOf( const Package& item );

// What a package holds, in words (cb_package dump).
std::string Describe( const Package& item );

} // namespace cb::package
