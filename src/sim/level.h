#pragma once

// The sandbox layout. Pure data, so tools and the client can inspect it without a simulation.

#include "components.h"
#include "reflect.h"

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace cb
{

// A piece of solid level geometry: a box, a sphere, a capsule, a convex hull, a triangle mesh or a
// height field, turned any way. The turn is
// yaw, then pitch, then roll (Godot's YXZ order): rotation = yaw(Y) * pitch(X) * roll(Z).
// halfExtents as Shape's: a box's half size; a sphere's radius in x; a capsule's radius in x and
// half the distance between its two sphere centres in y (it stands along Y); a hull's bounds,
// with its points in LevelLayout::hulls.
struct LevelBox
{
	b3Vec3 center;
	b3Vec3 halfExtents;
	float pitch; // rotation about X in radians (ramps)
	float yaw;	 // rotation about Y in radians
	float roll = 0.0f; // rotation about Z in radians
	ShapeKind kind = ShapeKind::Box;
	uint32_t hull = 0; // a hull's points: LevelLayout::hulls[hull]; a mesh's, a height field's: theirs
};

// A triangle mesh of the level (a cave, an arch, stairs): its vertices on the position grid, in its
// piece's frame, and three indices a triangle, counter-clockwise seen from the side it faces.
struct LevelMesh
{
	std::vector<b3Vec3> vertices;
	std::vector<uint32_t> indices;
};

// A height field (terrain): countX by countZ points `scale` apart (x, z) from the piece's origin
// at a corner, each height times scale.y; a cell whose `holes` byte is 1 is a hole.
struct LevelHeightField
{
	uint32_t countX = 0;
	uint32_t countZ = 0;
	b3Vec3 scale = { 1.0f, 1.0f, 1.0f };
	std::vector<float> heights;	 // countX * countZ, row by row (z), on the position grid
	std::vector<uint8_t> holes;	 // (countX - 1) * (countZ - 1), or empty: none
};

struct LevelSurface; // level_surface.h

// A big part of a map (a triangle mesh, a height field): held once however many copies of the map there
// are, and not changed once it is in one. What Box3D makes of it is made once too (SurfaceOf).
template <typename T>
class LevelPart
{
public:
	LevelPart( T value )
		: m_held( std::make_shared<Holder>( std::move( value ) ) )
	{
	}
	const T& operator*() const
	{
		return m_held->value;
	}
	const T* operator->() const
	{
		return &m_held->value;
	}

	struct Holder
	{
		explicit Holder( T v )
			: value( std::move( v ) )
		{
		}
		const T value;
		mutable std::once_flag once;
		mutable std::shared_ptr<const LevelSurface> surface;
	};
	const Holder& Held() const
	{
		return *m_held;
	}

private:
	std::shared_ptr<const Holder> m_held;
};

// A character's body the map places, nobody driving it (a CbEntity naming a character): the server spawns it when
// the game starts, of that character (a character package's name: the server loads it and announces it).
struct LevelBody
{
	std::string character;
	b3Vec3 feet = {};
	float yaw = 0.0f;
};

// A place a mod names (M277: a CbSpawn with a tag): where a team spawns. The simulation ignores it;
// the server's mods read it (Context::Place).
struct LevelPlace
{
	std::string tag;
	b3Vec3 at = {};
	float yaw = 0.0f;
	float radius = 0.0f;
};

// A joint the map makes between two of its bodies when the level is built (a CbJoint): as a sheet's
// (BodyJoint: weld, rope, spring, hinge, pivot, no-collide). Each end a body the map made, by its index
// in its list: a static piece, a prop, or a placed entity (not a breakable).
struct LevelJointEnd
{
	enum class Kind : uint8_t
	{
		Static = 1,
		Prop = 2,
		Instance = 3,
	};
	Kind kind = Kind::Static;
	uint32_t index = 0;
};
struct LevelJoint
{
	BodyJoint kind = BodyJoint::Weld;
	LevelJointEnd a;
	LevelJointEnd b;
	b3Vec3 at = {};						  // where it holds A, in the map (and B, but a rope's and a spring's)
	b3Vec3 to = {};						  // where a rope or a spring holds B, in the map
	b3Vec3 axis = { 0.0f, 0.0f, 1.0f }; // a hinge turns about it, in the map
	float length = 0.0f;				  // a rope's, a spring's: 0, as far apart as they are
	float stiffness = 0.0f;				  // a spring's: cycles a second (0: 2)
};

struct LevelProp
{
	ShapeKind kind;
	b3Vec3 position;
	b3Vec3 halfExtents;
	// Its body, as every body is described (a template's Material, an item's): what it weighs
	// (kg; 0: its volume times `density`, kg/m^3), how it grips, how it bounces.
	float mass = 0.0f;
	float density = 40.0f;
	float friction = 0.6f;
	float restitution = 0.0f;
	float rolling = 0.0f; // rolling resistance (a ball slows by about this times gravity)
	float drag = 0.0f;	  // how fast its speed and spin fade, per second
};

// One placement of a template in the level, turned as a piece is (yaw, pitch, roll).
struct LevelInstance
{
	uint32_t templateIndex;
	b3Vec3 position;
	float pitch;
	float yaw;
	float roll = 0.0f;
};

struct LevelLayout
{
	// Short name of the map, used by clients to find its visuals (its package's scene, or res://maps/<name>.tscn).
	// The simulation ignores it: it is presentation data that travels with the level.
	std::string name;
	// Entity definitions the level places and the server can spawn at runtime.
	std::vector<EntityTemplate> templates;
	std::vector<LevelInstance> instances;
	// Template the spawn-prop button creates, or kNoTemplate to keep the built-in behaviour.
	uint32_t spawnTemplate = kNoTemplate;
	std::vector<LevelBox> statics;
	// The hulls' points, each list in its piece's own frame (centred and turned with it, the
	// scale already in), on the position grid. Box3D builds the same hull from them everywhere.
	std::vector<std::vector<b3Vec3>> hulls;
	std::vector<LevelPart<LevelMesh>> meshes;
	std::vector<LevelPart<LevelHeightField>> heightFields;
	// Bodies of several shapes (a template's CollisionShape3D children): each set's pieces in the
	// body's own frame (a piece's center is its offset from the body's origin).
	std::vector<std::vector<LevelBox>> shapeSets;
	std::vector<LevelProp> props;
	std::vector<LevelBody> bodies;
	std::vector<LevelPlace> places;
	// Made last, once every body is (version 14 on).
	std::vector<LevelJoint> joints;
	b3Vec3 spawnCenter;
	float spawnRadius;
};

const LevelLayout& GetLevelLayout();

} // namespace cb
