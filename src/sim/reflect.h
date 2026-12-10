#pragma once

// The component registry: what a baked map says of an entity it defines, and what its fields mean.
//
// This is a schema, not storage. One description drives two things: the baker, which writes what a
// map's CbEntity and CbBody nodes say into a .cbmap as these components, and the simulation, which
// applies them when it creates the entity.
//
// A schema entry is not always a flecs component. Some describe how the entity is created (Body,
// Material feed Box3D's body and shape definitions) and some do map to components (Velocity,
// Prop). What they have in common is that they are initial values, never runtime state.
//
// Values are stored quantized on the map's fixed-point grid, so an authored number is the same on
// every platform. A field the author did not set is absent, and the simulation keeps the engine
// default; that is how a map baked today still loads when a field is added tomorrow.

#include "box3d/math_functions.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cb
{

// FNV-1a 32, used to identify components and fields by name in files. Names are the stable
// identity: entries may be reordered freely, but never renamed without breaking baked maps.
constexpr uint32_t Fnv32( const char* text )
{
	uint32_t hash = 0x811c9dc5u;
	for ( const char* p = text; *p != '\0'; ++p )
	{
		hash ^= uint32_t( uint8_t( *p ) );
		hash *= 0x01000193u;
	}
	return hash;
}

enum class FieldType : uint8_t
{
	Float = 0,
	Int = 1,
	Bool = 2,
	Enum = 3,
	Vec3 = 4,
};

struct FieldDef
{
	const char* name = "";
	FieldType type = FieldType::Float;
	// Shown in the editor and used when the simulation asks for a value that was not authored.
	float defaults[3] = { 0.0f, 0.0f, 0.0f };
	float min = -16000.0f;
	float max = 16000.0f;
	// "Box,Sphere,Capsule" for Enum fields, otherwise nullptr.
	const char* enumNames = nullptr;
	const char* doc = "";

	uint32_t Id() const
	{
		return Fnv32( name );
	}
};

struct ComponentDef
{
	const char* name = "";
	const char* doc = "";
	std::vector<FieldDef> fields;

	uint32_t Id() const
	{
		return Fnv32( name );
	}
	const FieldDef* Field( uint32_t fieldId ) const;
};

// Every component an author may attach, in the order the editor lists them.
const std::vector<ComponentDef>& AuthorableComponents();
const ComponentDef* FindComponent( uint32_t componentId );
const ComponentDef* FindComponent( const std::string& name );

// --- Authored values -----------------------------------------------------------------------------

// One field as it sits in a map file: quantized, and identified by name hash so that reordering or
// adding fields never invalidates a baked map.
struct AuthoredField
{
	uint32_t id = 0;
	int32_t raw[3] = { 0, 0, 0 };
};

struct AuthoredComponent
{
	uint32_t id = 0;
	std::vector<AuthoredField> fields;
};

// A template without shapes of its own (its Shape component says it), or without a look in the
// map's scene (its visual, or the shape's default prefab, draws it).
inline constexpr uint32_t kNoShapes = 0xFFFFFFFFu;
inline constexpr uint32_t kNoLook = 0xFFFFFFFFu;

// One piece a breakable template comes apart into: a template of its own (a body, its look), where
// it is in the breakable's frame and how it is turned (yaw, pitch, roll as a piece is).
struct TemplatePiece
{
	uint32_t templateIndex = 0;
	b3Vec3 position = { 0.0f, 0.0f, 0.0f };
	float pitch = 0.0f;
	float yaw = 0.0f;
	float roll = 0.0f;
	// It holds the wall up (it stands on the ground, or is held where the wall is fixed): a piece
	// that no chain of touching pieces joins to one of these falls.
	bool held = false;

	bool operator==( const TemplatePiece& o ) const
	{
		return templateIndex == o.templateIndex && position.x == o.position.x && position.y == o.position.y && position.z == o.position.z &&
			   pitch == o.pitch && yaw == o.yaw && roll == o.roll && held == o.held;
	}
};

// Two pieces of a breakable that touch (indices into its pieces, a < b): each holds the other up.
struct PieceLink
{
	uint16_t a = 0;
	uint16_t b = 0;

	bool operator==( const PieceLink& o ) const = default;
};

// A named entity definition a map can place and the server can spawn at runtime.
// A part of a kind of several bodies (M326: a car's wheels, its seat): another kind, by its name
// (made when this one is), where it is in this one's frame and how it is turned.
struct TemplatePart
{
	std::string kind;
	b3Vec3 position = { 0.0f, 0.0f, 0.0f };
	float pitch = 0.0f;
	float yaw = 0.0f;
	float roll = 0.0f;
};
// A joint between two of its bodies (0: its own, k: part k - 1), as a map's (LevelJoint), in its frame.
struct TemplateJoint
{
	uint8_t kind = 0; // BodyJoint
	uint16_t a = 0, b = 0;
	b3Vec3 at = {}, to = {}, axis = { 0.0f, 0.0f, 1.0f };
	float length = 0.0f;
	float stiffness = 0.0f;
	// A wheel's (BodyJoint::Wheel, a CbWheel; M326.1): A the chassis, B the wheel turning about `axis`,
	// riding along `up` on a spring (`hertz`, `damping`, `travel` either way), steering up to `steer`
	// radians about it. And how it is driven (WheelRole, on B).
	b3Vec3 up = { 0.0f, 1.0f, 0.0f };
	float hertz = 4.0f, damping = 0.7f, travel = 0.15f, steer = 0.0f;
	uint8_t roles = 0; // kWheelDrives | kWheelSteers | kWheelBrakes
	float torque = 150.0f, topSpeed = 8.0f, radius = 0.4f;
};
// A wheel's roles (WheelRole::roles, TemplateJoint::roles).
inline constexpr uint8_t kWheelDrives = 1;
inline constexpr uint8_t kWheelSteers = 2;
inline constexpr uint8_t kWheelBrakes = 4;

struct EntityTemplate
{
	std::string name;
	// Prefab a client draws for it (presentation only; the simulation ignores it).
	std::string visual;
	std::vector<AuthoredComponent> components;
	// Its body's shapes, LevelLayout::shapeSets[shapes] (its CollisionShape3D children), in place of
	// the Shape component; kNoShapes: the Shape component.
	uint32_t shapes = kNoShapes;
	// Without a visual: the node of the map's scene that draws it (its own node, copied for each
	// entity), counted in scene-tree order over CbEntity nodes and breakables' pieces (MapLookNodes).
	// Presentation only.
	uint32_t look = kNoLook;
	// What it breaks into (a Break command): none, it does not break.
	std::vector<TemplatePiece> pieces;
	// Which of its pieces touch. Broken in part (a hole), a piece stands while touching pieces join it
	// to a held one. None (a map from before), every piece falls when any part of it breaks.
	std::vector<PieceLink> links;
	// Glued (newtons, 0: not): it never stands whole; from the start its pieces are bodies of their
	// own, welded where they touch (its links), the held ones static. A weld pulled or pushed harder
	// than this breaks (twisted: this times a metre), so it sags, cracks and falls apart by its own
	// physics; a blast frees the pieces near it.
	float glue = 0.0f;
	// Its parts and the joints between its bodies (M326): made with it, spawned and undone as one.
	std::vector<TemplatePart> parts;
	std::vector<TemplateJoint> joints;

	const AuthoredComponent* Find( uint32_t componentId ) const;
};

// What a client's template list says draws a template: its visual (a prefab's name), or "#<n>"
// for the n-th look node of the map's scene, or "" (the shape's default prefab).
std::string TemplateLookName( const EntityTemplate& t );

// Readers used by the simulation. `fallback` is returned when the field was not authored, so
// callers can pass the engine's own default.
bool TemplateHas( const EntityTemplate& t, uint32_t componentId );
float TemplateFloat( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, float fallback );
int32_t TemplateInt( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, int32_t fallback );
bool TemplateBool( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, bool fallback );
b3Vec3 TemplateVec3( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, b3Vec3 fallback );

// Drops fields and components the registry does not know, and clamps values to their range. Run on
// anything that came from a file before the simulation sees it.
void SanitizeTemplate( EntityTemplate& t );

} // namespace cb
