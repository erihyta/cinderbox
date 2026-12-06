#include "cinderbox_body.h"

#include "cinderbox_entity_nodes.h"

#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace cb::gd
{

void CbBody::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_mass", "value" ), &CbBody::set_mass );
	ClassDB::bind_method( D_METHOD( "get_mass" ), &CbBody::get_mass );
	ClassDB::bind_method( D_METHOD( "set_density", "value" ), &CbBody::set_density );
	ClassDB::bind_method( D_METHOD( "get_density" ), &CbBody::get_density );
	ClassDB::bind_method( D_METHOD( "set_friction", "value" ), &CbBody::set_friction );
	ClassDB::bind_method( D_METHOD( "get_friction" ), &CbBody::get_friction );
	ClassDB::bind_method( D_METHOD( "set_bounce", "value" ), &CbBody::set_bounce );
	ClassDB::bind_method( D_METHOD( "get_bounce" ), &CbBody::get_bounce );
	ClassDB::bind_method( D_METHOD( "set_rolling", "value" ), &CbBody::set_rolling );
	ClassDB::bind_method( D_METHOD( "get_rolling" ), &CbBody::get_rolling );
	ClassDB::bind_method( D_METHOD( "set_drag", "value" ), &CbBody::set_drag );
	ClassDB::bind_method( D_METHOD( "get_drag" ), &CbBody::get_drag );
	ADD_GROUP( "Body", "" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "mass", PROPERTY_HINT_RANGE, "0,1000,0.01,or_greater,suffix:kg" ), "set_mass", "get_mass" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "density", PROPERTY_HINT_RANGE, "0.001,1000,0.001,or_greater,suffix:kg/m3" ), "set_density",
				  "get_density" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "friction", PROPERTY_HINT_RANGE, "0,2,0.01,or_greater" ), "set_friction", "get_friction" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "bounce", PROPERTY_HINT_RANGE, "0,1,0.01" ), "set_bounce", "get_bounce" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "rolling", PROPERTY_HINT_RANGE, "0,1,0.005" ), "set_rolling", "get_rolling" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "drag", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater,suffix:/s" ), "set_drag", "get_drag" );
	ClassDB::bind_method( D_METHOD( "set_spin_drag", "value" ), &CbBody::set_spin_drag );
	ClassDB::bind_method( D_METHOD( "get_spin_drag" ), &CbBody::get_spin_drag );
	ClassDB::bind_method( D_METHOD( "set_gravity_scale", "value" ), &CbBody::set_gravity_scale );
	ClassDB::bind_method( D_METHOD( "get_gravity_scale" ), &CbBody::get_gravity_scale );
	ClassDB::bind_method( D_METHOD( "set_static", "value" ), &CbBody::set_static );
	ClassDB::bind_method( D_METHOD( "get_static" ), &CbBody::get_static );
	ClassDB::bind_method( D_METHOD( "set_pushed_by_characters", "pushed" ), &CbBody::set_pushed_by_characters );
	ClassDB::bind_method( D_METHOD( "get_pushed_by_characters" ), &CbBody::get_pushed_by_characters );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "spin_drag", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater,suffix:/s" ), "set_spin_drag", "get_spin_drag" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "gravity_scale", PROPERTY_HINT_RANGE, "-2,4,0.01,or_greater,or_less" ), "set_gravity_scale",
				  "get_gravity_scale" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "static" ), "set_static", "get_static" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "pushed_by_characters" ), "set_pushed_by_characters", "get_pushed_by_characters" );
}

PackedStringArray CbBody::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	bool shapes = false;
	for ( int i = 0; i < get_child_count(); ++i )
	{
		shapes = shapes || Object::cast_to<CollisionShape3D>( get_child( i ) ) != nullptr;
	}
	if ( shapes == false )
	{
		warnings.push_back( "Give it CollisionShape3D children: its shapes. (Their own warning about a missing physics body can be "
							"ignored: Cinderbox's physics reads them.)" );
	}
	if ( m_static == false && Object::cast_to<CbEntity>( get_parent() ) == nullptr )
	{
		warnings.push_back( "A body that moves is an entity's: put it under a CbEntity (alone, only a static body is: a piece of the "
							"level)." );
	}
	return warnings;
}

void CbBody::_notification( int what )
{
	if ( ( what == NOTIFICATION_CHILD_ORDER_CHANGED || what == NOTIFICATION_PARENTED ) && Engine::get_singleton()->is_editor_hint() )
	{
		update_configuration_warnings();
	}
}

} // namespace cb::gd
