#include "cinderbox_entity_nodes.h"

#include "cinderbox_body.h"
#include "reflect.h"

#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace cb::gd
{

// --- CbEntity -----------------------------------------------------------------------------------

void CbEntity::_bind_methods()
{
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
		warnings.push_back( "Give it a CbBody child (its body, its shapes under it), or name a kind defined elsewhere in the map." );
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
}

} // namespace cb::gd
