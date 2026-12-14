#pragma once

// Authoring nodes for maps, and the baker that turns them into a .cbmap (see sim/map.h).
//
// A map scene is an ordinary Godot scene: meshes, lights and particles for the look, plus these
// marker nodes for the parts the simulation needs. The markers carry no behaviour. They are not
// Godot physics bodies on purpose: collision is Box3D's, on the server and inside the client's
// prediction, and Godot's own physics never sees them.
//
// Baking happens offline: a mod's map when its scene is saved (CbMap), the game's own by the Bake Map
// button (or tools/bake_map.ps1). At runtime the client gets the map from its package or the server.
//
// Conventions, matching the simulation:
// - Positions are the node's global position; +Y is up.
// - A static piece turns any way: yaw (around Y), pitch (around X) and roll (around Z), Godot's
//   YXZ order, each on a 1/4096 rad grid.
// - A CollisionShape3D's sizes are multiplied by the node's global scale.
//
// The nodes: CbEntity (an entity, cinderbox_entity_nodes.h) and its CbBody children (cinderbox_body.h);
// a static CbBody alone is a piece of the level; CbJoint; CbSpawn.

#include "cinderbox_body.h"

#include "components.h"

#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <vector>

namespace cb::gd
{
class CbEntity;
// A mod's kind (a scene whose root is a CbEntity, under res://scenes, named MOD.NAME): kinds/<kind>.cfg's
// text (kind_file.h); empty, and an error, when it is not one.
godot::Dictionary BakeKind( CbEntity* root );
} // namespace cb::gd

namespace cb::gd
{

// The root of a map a mod brings (a scene under res://scenes of its project): the level is what is under
// it. Saving the scene bakes it (maps/<the scene's name>.cbmap in the mod's baked folder), and a server runs
// it by the mod's name (`--map night`), or the mod's and the map's (`--map arena.night`).
class CbMap : public godot::Node3D
{
	GDCLASS( CbMap, godot::Node3D )

public:
	// { ok, error, warnings, ... } as CinderboxMapBaker's, and nothing written.
	godot::Dictionary bake();
	// Written when it changed; what is wrong is said.
	void bake_to_project();

	godot::PackedStringArray _get_configuration_warnings() const override;

protected:
	static void _bind_methods();
};

// Where players appear. Exactly one per map without a tag; the simulation spreads the slots around
// it. With a tag (M277), a place a mod names instead: the teams mod spawns team 1 at "team1".
class CbSpawn : public godot::Node3D
{
	GDCLASS( CbSpawn, godot::Node3D )

public:
	void set_radius( float radius );
	float get_radius() const
	{
		return m_radius;
	}
	void set_tag( const godot::String& tag )
	{
		m_tag = tag;
	}
	godot::String get_tag() const
	{
		return m_tag;
	}

	void _notification( int what );

protected:
	static void _bind_methods();

private:
	void UpdatePreview();

	float m_radius = 4.0f;
	godot::String m_tag;
	godot::MeshInstance3D* m_preview = nullptr;
};

// Two of a map's bodies joined when the level is built, as a sheet joins them: where the node stands
// is where it holds both (a rope or a spring: A there, B at `end`, in the node's frame), a hinge turns
// about the node's Z axis (blue). Each end a CbBody (an entity's, or a static one alone: the level) or
// a CbEntity (its body); not a breakable's piece.
class CbJoint : public godot::Node3D
{
	GDCLASS( CbJoint, godot::Node3D )

public:
	enum Kind
	{
		WELD = 0,
		ROPE = 1,
		SPRING = 2,
		HINGE = 3,
		PIVOT = 4,
		NO_COLLIDE = 5,
	};

	void set_kind( int kind )
	{
		m_kind = kind;
		update_configuration_warnings();
	}
	int get_kind() const
	{
		return m_kind;
	}
	void set_body_a( const godot::NodePath& path )
	{
		m_a = path;
		update_configuration_warnings();
	}
	godot::NodePath get_body_a() const
	{
		return m_a;
	}
	void set_body_b( const godot::NodePath& path )
	{
		m_b = path;
		update_configuration_warnings();
	}
	godot::NodePath get_body_b() const
	{
		return m_b;
	}
	void set_end( const godot::Vector3& v )
	{
		m_end = v;
	}
	godot::Vector3 get_end() const
	{
		return m_end;
	}
	void set_length( double v )
	{
		m_length = v;
	}
	double get_length() const
	{
		return m_length;
	}
	void set_stiffness( double v )
	{
		m_stiffness = v;
	}
	double get_stiffness() const
	{
		return m_stiffness;
	}

	godot::PackedStringArray _get_configuration_warnings() const override;

protected:
	static void _bind_methods();

private:
	int m_kind = WELD;
	godot::NodePath m_a;
	godot::NodePath m_b;
	godot::Vector3 m_end;	  // where a rope or a spring holds B, in the node's frame
	double m_length = 0.0;	  // a rope's, a spring's: 0, as far apart as they are
	double m_stiffness = 2.0; // a spring's: cycles a second
};

// The nodes of a map's scene a template's look can be (EntityTemplate::look): every CbEntity, and every
// breakable's piece (a CbBody of one), in scene-tree order: the bake numbers them so. The game finds each
// by its number, kept with it (metadata "cb_look": a package's scene has it; the game's own, NumberLooks).
// A look drawn is a copy of its node without the look nodes under it (a breakable's pieces).
void MapLookNodes( godot::Node* node, std::vector<godot::Node3D*>& out );
bool IsLookNode( const godot::Node* node );
void NumberLooks( godot::Node* root );

// One CollisionShape3D as a body's shape where `at` puts it (its place in the body's frame, scale
// and all): its kind, its half size as Shape has it, where it is and how it is turned (no scale:
// that is in the sizes), and a hull's points (in its own frame, scaled). Returns "" when it becomes a
// shape, else why not; what is kept but worth saying (an uneven sphere) goes to `warnings`.
// A triangle mesh (ConcavePolygonShape3D): `points` three a triangle, as Godot has them (clockwise
// seen from the side they face). A height field (HeightMapShape3D): `at` its corner, `countX` by
// `countZ` heights scaled by `scale` (a non-finite one makes the cells around it holes).
struct BakedShape
{
	cb::ShapeKind kind = cb::ShapeKind::Box;
	godot::Vector3 half;
	godot::Transform3D at;
	std::vector<godot::Vector3> points;
	int countX = 0;
	int countZ = 0;
	godot::Vector3 scale;
	std::vector<float> heights;
};
godot::String BakeShape( const godot::CollisionShape3D* node, const godot::Transform3D& at, const godot::String& name, BakedShape& out,
						 godot::Array& warnings );

// Walks a scene and writes the .cbmap. Entities are baked in scene-tree order, which is the order
// the simulation creates them in and therefore part of the map's identity.
class CinderboxMapBaker : public godot::RefCounted
{
	GDCLASS( CinderboxMapBaker, godot::RefCounted )

public:
	// Returns { ok, error, path, statics, pieces, props, spawn_found, bytes, hash, warnings }; pieces:
	// each static piece as stored ({ kind, center, half_extents, rotation: YXZ euler }).
	godot::Dictionary bake( godot::Node* root, const godot::String& path );

protected:
	static void _bind_methods();
};

} // namespace cb::gd

VARIANT_ENUM_CAST( cb::gd::CbJoint::Kind );
