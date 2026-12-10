#include "cinderbox_vehicle.h"

#include "cinderbox_entity_nodes.h"
#include "cinderbox_prompt.h"

#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace cb::gd
{

CbWheel::CbWheel()
{
	set_kind( 6 ); // (BodyJoint::Wheel)
}

void CbWheel::_bind_methods()
{
#define CB_BIND( name )                                                                                                                                \
	ClassDB::bind_method( D_METHOD( "set_" #name, "value" ), &CbWheel::set_##name );                                                                \
	ClassDB::bind_method( D_METHOD( "get_" #name ), &CbWheel::get_##name );
	CB_BIND( drives )
	CB_BIND( steers )
	CB_BIND( steer_degrees )
	CB_BIND( brakes )
	CB_BIND( torque )
	CB_BIND( top_speed )
	CB_BIND( radius )
	CB_BIND( suspension_hertz )
	CB_BIND( suspension_damping )
	CB_BIND( travel )
#undef CB_BIND
	ADD_GROUP( "Driven", "" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "drives" ), "set_drives", "get_drives" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "steers" ), "set_steers", "get_steers" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "steer_degrees", PROPERTY_HINT_RANGE, "0,60,0.5,suffix:\xC2\xB0" ), "set_steer_degrees",
				  "get_steer_degrees" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "brakes" ), "set_brakes", "get_brakes" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "torque", PROPERTY_HINT_RANGE, "0,5000,1,or_greater,suffix:N\xC2\xB7m" ), "set_torque", "get_torque" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "top_speed", PROPERTY_HINT_RANGE, "0,60,0.1,or_greater,suffix:m/s" ), "set_top_speed", "get_top_speed" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "radius", PROPERTY_HINT_RANGE, "0.05,3,0.01,suffix:m" ), "set_radius", "get_radius" );
	ADD_GROUP( "Suspension", "" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "suspension_hertz", PROPERTY_HINT_RANGE, "0,30,0.1,suffix:Hz" ), "set_suspension_hertz",
				  "get_suspension_hertz" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "suspension_damping", PROPERTY_HINT_RANGE, "0,4,0.01" ), "set_suspension_damping",
				  "get_suspension_damping" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "travel", PROPERTY_HINT_RANGE, "0,1,0.01,suffix:m" ), "set_travel", "get_travel" );
}

PackedStringArray CbWheel::_get_configuration_warnings() const
{
	// (In a wheel's own scene, no ends: how it is driven when the tool gun puts it on an axle.)
	if ( get_body_a().is_empty() && get_body_b().is_empty() )
	{
		return {};
	}
	PackedStringArray warnings = CbJoint::_get_configuration_warnings();
	if ( get_kind() != 6 )
	{
		warnings.push_back( "A wheel's kind is Wheel." );
	}
	return warnings;
}

void CbSeat::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_passenger", "value" ), &CbSeat::set_passenger );
	ClassDB::bind_method( D_METHOD( "get_passenger" ), &CbSeat::get_passenger );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "passenger" ), "set_passenger", "get_passenger" );
}

PackedStringArray CbSeat::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	const Node* entity = get_parent();
	while ( entity != nullptr && Object::cast_to<CbEntity>( entity ) == nullptr )
	{
		entity = entity->get_parent();
	}
	if ( entity == nullptr )
	{
		warnings.push_back( "Put it on an entity (under a CbEntity, or its CbBody): the seat." );
	}
	else if ( entity->find_children( "*", "CbPrompt", true, false ).is_empty() )
	{
		warnings.push_back( "Give its entity a CbPrompt (Sit, Seat): what a player uses to sit." );
	}
	return warnings;
}

} // namespace cb::gd
