#pragma once

// The authoring node for an entity: its bodies (CbBody children), its look; placed in a map, or a kind
// defined there. The baker writes it into the .cbmap as the simulation's templates and components
// (src/sim/reflect.h).
//
// It does nothing at runtime: the entities it describes are made by the simulation, on the server and
// in every client's.

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/templates/list.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace cb::gd
{

// An entity: what is made, owned and removed together. Its CbBody children are its bodies (one
// for now; a breakable's are its pieces), its meshes its look. It places itself in the level, a kind
// defined here (`kind`: others name it), or names a kind defined elsewhere in the map and has no body
// of its own. `placed` off: the kind is defined, not placed (what the spawn button makes).
class CbEntity : public godot::Node3D
{
	GDCLASS( CbEntity, godot::Node3D )

public:
	enum HeldAt
	{
		HELD_BOTTOM = 1,
		HELD_TOP = 2,
		HELD_SIDES = 4,
	};

	// A mod's kind (this the root of its own scene, under res://scenes): kinds/<kind>.cfg's text, and
	// written there (only when it changed). Saving the scene does it; tools/cook_mod.ps1 too.
	godot::Dictionary bake_kind();
	void bake_kind_to_project();
	// The root of its own scene with no `kind`: no kind of the mod's, a part its maps place (a wall, many times).
	bool IsPart() const
	{
		return m_kind.strip_edges().is_empty();
	}
	// A breakable's shape cut into chunks, as the editor's Fracture button does (cinderbox_fracture.h): { pieces:
	// CbBody nodes, put nowhere yet, error }.
	godot::Dictionary fracture( int pieces, int64_t seed, double crowd );
	// Its sheet's abilities' parts (motions/<kind>.cfg), for the server to compile (M325).
	void BakeKindMotions() const;

	void set_kind( const godot::String& name )
	{
		m_kind = name;
		update_configuration_warnings();
		UpdatePreview();
	}
	godot::String get_kind() const
	{
		return m_kind;
	}
	void set_visual( const godot::String& visual )
	{
		m_visual = visual;
	}
	godot::String get_visual() const
	{
		return m_visual;
	}
	void set_placed( bool v )
	{
		m_placed = v;
	}
	bool get_placed() const
	{
		return m_placed;
	}
	void set_spawnable( bool v )
	{
		m_spawnable = v;
	}
	bool get_spawnable() const
	{
		return m_spawnable;
	}
	void set_lifetime( double v )
	{
		m_lifetime = v;
	}
	double get_lifetime() const
	{
		return m_lifetime;
	}
	void set_breakable( bool v )
	{
		m_breakable = v;
		update_configuration_warnings();
	}
	bool get_breakable() const
	{
		return m_breakable;
	}
	void set_held_at( int held )
	{
		m_heldAt = held;
	}
	int get_held_at() const
	{
		return m_heldAt;
	}
	void set_glue( double glue )
	{
		m_glue = glue;
	}
	double get_glue() const
	{
		return m_glue;
	}

	godot::PackedStringArray _get_configuration_warnings() const override;
	void _notification( int what );

protected:
	static void _bind_methods();
	// (An older scene says template_name: the kind it names.)
	bool _set( const godot::StringName& name, const godot::Variant& value );

private:
	// In the editor: a stand-in where it places a kind the scene does not define (a character's).
	void UpdatePreview();
	godot::MeshInstance3D* m_preview = nullptr;

	godot::String m_kind;
	// Prefab clients draw for it: res://prefabs/<visual>.tscn. Empty: its own meshes, or its shape's.
	godot::String m_visual;
	bool m_placed = true;
	bool m_spawnable = false;
	double m_lifetime = 0.0; // seconds, 0: for ever
	// A wall that breaks: whole (its CollisionShape3D children), static and costing nothing until a
	// mod breaks it; its CbBody children are what it breaks into. Where it is held up, and its glue
	// (newtons, 0: not glued: its pieces bodies from the start, welded where they touch).
	bool m_breakable = false;
	int m_heldAt = HELD_BOTTOM;
	double m_glue = 0.0;
};

} // namespace cb::gd
