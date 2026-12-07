#include "cinderbox_entity_nodes.h"

#include "cinderbox_body.h"
#include "cinderbox_map_nodes.h"
#include "sheet_motions.h"
#include "sheet_parts.h"
#include "reflect.h"

#include <godot_cpp/classes/capsule_mesh.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>

using namespace godot;

namespace cb::gd
{

// --- CbEntity -----------------------------------------------------------------------------------

void CbEntity::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "bake_kind" ), &CbEntity::bake_kind );
	ClassDB::bind_method( D_METHOD( "bake_kind_to_project" ), &CbEntity::bake_kind_to_project );
	ClassDB::bind_method( D_METHOD( "set_kind", "name" ), &CbEntity::set_kind );
	ClassDB::bind_method( D_METHOD( "get_kind" ), &CbEntity::get_kind );
	ClassDB::bind_method( D_METHOD( "set_visual", "visual" ), &CbEntity::set_visual );
	ClassDB::bind_method( D_METHOD( "get_visual" ), &CbEntity::get_visual );
	ClassDB::bind_method( D_METHOD( "set_placed", "value" ), &CbEntity::set_placed );
	ClassDB::bind_method( D_METHOD( "get_placed" ), &CbEntity::get_placed );
	ClassDB::bind_method( D_METHOD( "set_spawnable", "value" ), &CbEntity::set_spawnable );
	ClassDB::bind_method( D_METHOD( "get_spawnable" ), &CbEntity::get_spawnable );
	ClassDB::bind_method( D_METHOD( "set_lifetime", "seconds" ), &CbEntity::set_lifetime );
	ClassDB::bind_method( D_METHOD( "get_lifetime" ), &CbEntity::get_lifetime );
	ClassDB::bind_method( D_METHOD( "set_breakable", "value" ), &CbEntity::set_breakable );
	ClassDB::bind_method( D_METHOD( "get_breakable" ), &CbEntity::get_breakable );
	ClassDB::bind_method( D_METHOD( "set_held_at", "held" ), &CbEntity::set_held_at );
	ClassDB::bind_method( D_METHOD( "get_held_at" ), &CbEntity::get_held_at );
	ClassDB::bind_method( D_METHOD( "set_glue", "glue" ), &CbEntity::set_glue );
	ClassDB::bind_method( D_METHOD( "get_glue" ), &CbEntity::get_glue );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "kind" ), "set_kind", "get_kind" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "visual" ), "set_visual", "get_visual" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "placed" ), "set_placed", "get_placed" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "spawnable" ), "set_spawnable", "get_spawnable" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "lifetime", PROPERTY_HINT_RANGE, "0,3600,0.1,or_greater,suffix:s" ), "set_lifetime", "get_lifetime" );
	ADD_GROUP( "Breakable", "" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "breakable" ), "set_breakable", "get_breakable" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "held_at", PROPERTY_HINT_FLAGS, "Bottom,Top,Sides" ), "set_held_at", "get_held_at" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "glue", PROPERTY_HINT_RANGE, "0,200000,100,or_greater,suffix:N" ), "set_glue", "get_glue" );
	BIND_CONSTANT( HELD_BOTTOM );
	BIND_CONSTANT( HELD_TOP );
	BIND_CONSTANT( HELD_SIDES );
}

bool CbEntity::_set( const StringName& name, const Variant& value )
{
	if ( name == StringName( "template_name" ) )
	{
		m_kind = value;
		return true;
	}
	return false;
}

PackedStringArray CbEntity::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( get_owner() == nullptr && is_inside_tree() )
	{
		// The root of its own scene: a mod's kind. What its bake says.
		const Dictionary baked = BakeKind( const_cast<CbEntity*>( this ) );
		if ( String( baked["error"] ).is_empty() == false )
		{
			warnings.push_back( baked["error"] );
		}
		const Array said = baked["warnings"];
		for ( int64_t i = 0; i < said.size(); ++i )
		{
			warnings.push_back( said[i] );
		}
		return warnings;
	}
	int bodies = 0;
	bool shapes = false;
	for ( int i = 0; i < get_child_count(); ++i )
	{
		bodies += Object::cast_to<CbBody>( get_child( i ) ) != nullptr ? 1 : 0;
		shapes = shapes || Object::cast_to<CollisionShape3D>( get_child( i ) ) != nullptr;
	}
	if ( m_breakable )
	{
		if ( shapes == false )
		{
			warnings.push_back( "Give it CollisionShape3D children: its shapes while it stands whole." );
		}
		if ( bodies == 0 )
		{
			warnings.push_back( "Give it CbBody children: the pieces it breaks into (each its shapes and meshes)." );
		}
	}
	else if ( bodies == 0 && m_kind.is_empty() )
	{
		warnings.push_back( "Give it a CbBody child (its body, its shapes under it), or name a kind: one defined elsewhere in the map, or a "
							"character's (critter)." );
	}
	else if ( bodies > 1 )
	{
		warnings.push_back( "One body an entity for now: several are a breakable's pieces only." );
	}
	return warnings;
}

void CbEntity::_notification( int what )
{
	if ( what == NOTIFICATION_CHILD_ORDER_CHANGED && Engine::get_singleton()->is_editor_hint() )
	{
		update_configuration_warnings();
	}
	if ( what == NOTIFICATION_ENTER_TREE || what == NOTIFICATION_READY || what == NOTIFICATION_CHILD_ORDER_CHANGED )
	{
		UpdatePreview();
	}
}

Dictionary CbEntity::bake_kind()
{
	return BakeKind( this );
}

void CbEntity::bake_kind_to_project()
{
	const Dictionary baked = bake_kind();
	if ( String( baked["text"] ).is_empty() )
	{
		UtilityFunctions::push_error( "Kind bake failed (", get_scene_file_path(), "): ", baked["error"] );
		return;
	}
	DirAccess::make_dir_recursive_absolute( "res://kinds" );
	const String path = "res://kinds/" + get_kind().strip_edges() + ".cfg";
	BakeKindMotions();
	const PackedByteArray bytes = String( baked["text"] ).to_utf8_buffer();
	// (A bake that changes nothing touches nothing: it runs on every save and every publish.)
	if ( FileAccess::file_exists( path ) && FileAccess::get_file_as_bytes( path ) == bytes )
	{
		return;
	}
	Ref<FileAccess> file = FileAccess::open( path, FileAccess::WRITE );
	if ( file.is_null() )
	{
		UtilityFunctions::push_error( "Kind bake: cannot write ", path );
		return;
	}
	file->store_buffer( bytes );
	UtilityFunctions::print( "Baked kind ", get_kind(), " into ", path, ". Publish the mod for servers to get it." );
}

void CbEntity::BakeKindMotions() const
{
	// Its sheet's abilities (an entity's own, M325): what the kind carries is their parts (as an
	// item's, M294), and the server compiles them. None: a file an earlier bake left goes.
	const String kind = get_kind().strip_edges();
	const String path = "res://motions/" + kind + ".cfg";
	std::string lines = "cinderbox_motions\t3\n";
	std::vector<std::string> names;
	sheet::OwnerParts recorded;
	String error;
	if ( BakeSheetMotions( this, kind, 0, lines, names, &recorded, error ) == false )
	{
		UtilityFunctions::push_error( "Kind bake: ", error );
		return;
	}
	if ( names.empty() )
	{
		const String was = FileAccess::file_exists( path ) ? FileAccess::get_file_as_string( path ) : String();
		if ( was.contains( "\nkind\t" + kind + "\n" ) )
		{
			DirAccess::remove_absolute( path );
		}
		return;
	}
	if ( std::any_of( recorded.sheets.begin(), recorded.sheets.end(), []( const sheet::OwnerParts::Sheet& s ) { return s.path.empty(); } ) )
	{
		UtilityFunctions::push_error( "Kind bake: its sheet is kept inside the scene: save it as a .cbsheet file (the server compiles it from the file)" );
		return;
	}
	const std::string name = kind.utf8().get_data();
	const std::string parts = sheet::WriteParts( recorded, "The parts of the kind " + name + "'s scene its sheet's abilities name, and its sheets: "
																 "the server compiles them. Edit the kind's scene and bake again." );
	DirAccess::make_dir_recursive_absolute( "res://motions" );
	const PackedByteArray bytes = String::utf8( parts.c_str() ).to_utf8_buffer();
	if ( FileAccess::file_exists( path ) && FileAccess::get_file_as_bytes( path ) == bytes )
	{
		return;
	}
	Ref<FileAccess> file = FileAccess::open( path, FileAccess::WRITE );
	if ( file.is_null() )
	{
		UtilityFunctions::push_error( "Kind bake: cannot write ", path );
		return;
	}
	file->store_buffer( bytes );
	UtilityFunctions::print( "Baked kind ", kind, "'s abilities into ", path );
}

void CbEntity::UpdatePreview()
{
	if ( Engine::get_singleton()->is_editor_hint() == false || is_inside_tree() == false || get_class() != String( "CbEntity" ) )
	{
		return;
	}
	// Placing a kind the scene does not define (no body of its own): a character's, standing here.
	bool body = false;
	for ( int i = 0; i < get_child_count(); ++i )
	{
		body = body || Object::cast_to<CbBody>( get_child( i ) ) != nullptr;
	}
	bool defined = false;
	Node* scene = get_owner() != nullptr ? get_owner() : this;
	if ( body == false && m_kind.is_empty() == false )
	{
		TypedArray<Node> found = scene->find_children( "*", "CbEntity", true, false );
		for ( int64_t i = 0; i < found.size() && defined == false; ++i )
		{
			const auto* other = Object::cast_to<CbEntity>( found[i] );
			defined = other != nullptr && other != this && other->get_kind() == m_kind;
		}
	}
	const bool show = body == false && m_kind.is_empty() == false && defined == false;
	if ( show == false )
	{
		if ( m_preview != nullptr )
		{
			m_preview->set_visible( false );
		}
		return;
	}
	if ( m_preview == nullptr )
	{
		m_preview = memnew( MeshInstance3D );
		add_child( m_preview, false, Node::INTERNAL_MODE_BACK ); // (never saved, never baked)
	}
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_albedo( Color( 1.0f, 0.7f, 0.3f, 0.35f ) );
	material->set_transparency( BaseMaterial3D::TRANSPARENCY_ALPHA );
	material->set_shading_mode( BaseMaterial3D::SHADING_MODE_UNSHADED );
	Ref<CapsuleMesh> mesh;
	mesh.instantiate();
	mesh->set_radius( 0.3f );
	mesh->set_height( 1.6f );
	mesh->set_material( material );
	m_preview->set_mesh( mesh );
	m_preview->set_position( Vector3( 0.0f, 0.8f, 0.0f ) );
	m_preview->set_visible( true );
}

} // namespace cb::gd
