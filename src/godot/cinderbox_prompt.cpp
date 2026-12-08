#include "cinderbox_prompt.h"

#include "cinderbox_client.h"
#include "cinderbox_entity_nodes.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace cb::gd
{

CbPrompt::CbPrompt()
{
	// Where it is put, not above its parent; the hold's bar from the pickup mod's fields.
	SetInPlace( true );
	set_since_field( "pickup.since" );
	set_duration_field( "pickup.hold" );
	Said();
}

void CbPrompt::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_action_text", "value" ), &CbPrompt::set_action_text );
	ClassDB::bind_method( D_METHOD( "get_action_text" ), &CbPrompt::get_action_text );
	ClassDB::bind_method( D_METHOD( "set_object_text", "value" ), &CbPrompt::set_object_text );
	ClassDB::bind_method( D_METHOD( "get_object_text" ), &CbPrompt::get_object_text );
	ClassDB::bind_method( D_METHOD( "set_distance", "value" ), &CbPrompt::set_distance );
	ClassDB::bind_method( D_METHOD( "get_distance" ), &CbPrompt::get_distance );
	ClassDB::bind_method( D_METHOD( "set_look", "value" ), &CbPrompt::set_look );
	ClassDB::bind_method( D_METHOD( "get_look" ), &CbPrompt::get_look );
	ClassDB::bind_method( D_METHOD( "set_hold_seconds", "value" ), &CbPrompt::set_hold_seconds );
	ClassDB::bind_method( D_METHOD( "get_hold_seconds" ), &CbPrompt::get_hold_seconds );
	ADD_GROUP( "Prompt", "" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "action_text", PROPERTY_HINT_PLACEHOLDER_TEXT, "Use" ), "set_action_text", "get_action_text" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "object_text", PROPERTY_HINT_PLACEHOLDER_TEXT, "Button" ), "set_object_text", "get_object_text" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "distance", PROPERTY_HINT_RANGE, "0.5,20,0.1,suffix:m" ), "set_distance", "get_distance" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "look" ), "set_look", "get_look" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "hold_seconds", PROPERTY_HINT_RANGE, "0,10,0.05,suffix:s" ), "set_hold_seconds", "get_hold_seconds" );
}

void CbPrompt::Said()
{
	// "[E]  Press Button": its key as the player has it, what it does, to what.
	const String words = ( m_action.strip_edges() + " " + m_object.strip_edges() ).strip_edges();
	set_text_format( "[{key:pickup}]  " + words );
	if ( Engine::get_singleton()->is_editor_hint() )
	{
		set_text( "[E]  " + words ); // (as the game draws it, to see where it is)
	}
}

void CbPrompt::_notification( int what )
{
	if ( what == NOTIFICATION_PARENTED && Engine::get_singleton()->is_editor_hint() )
	{
		update_configuration_warnings();
	}
}

PackedStringArray CbPrompt::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	bool onEntity = false;
	for ( const Node* n = get_parent(); n != nullptr && onEntity == false; n = n->get_parent() )
	{
		onEntity = Object::cast_to<CbEntity>( n ) != nullptr;
	}
	if ( onEntity == false )
	{
		warnings.push_back( "Put it on an entity (under a CbEntity, or its CbBody): the thing a player uses." );
	}
	if ( m_action.strip_edges().is_empty() )
	{
		warnings.push_back( "Say what E does (action_text: Press, Open)." );
	}
	return warnings;
}

bool CbPrompt::Shown()
{
	// Its entity: the node the game made for it (its NetId on it), up its parents (asked each frame: a
	// node may be given to another entity).
	int64_t entity = 0;
	for ( const Node* n = get_parent(); n != nullptr && entity == 0; n = n->get_parent() )
	{
		entity = n->has_meta( "cb_net_id" ) ? int64_t( n->get_meta( "cb_net_id" ) ) : 0;
	}
	CinderboxClient* client = Client();
	if ( client == nullptr || entity == 0 || client->has_local_player() == false )
	{
		return false;
	}
	const Variant target = client->get_local_field( "pickup.target" );
	const Variant prompt = client->get_local_field( "pickup.prompt" );
	return target.get_type() != Variant::NIL && int64_t( target ) == entity && prompt.get_type() != Variant::NIL && int64_t( prompt ) != 0;
}

} // namespace cb::gd
