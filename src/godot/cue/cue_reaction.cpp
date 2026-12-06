#include "cue_reaction.h"

#include "cue_names.h"

#include "cue_director.h"
#include "cue_guard.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/property_tweener.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>

using namespace godot;

namespace cb::gd
{

void CbReaction::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "fire" ), &CbReaction::fire );
	ClassDB::bind_method( D_METHOD( "set_on", "on" ), &CbReaction::set_on );
	ClassDB::bind_method( D_METHOD( "is_on" ), &CbReaction::is_on );

#define CB_REACTION_PROP( type, name, hint, hintText )                                                                             \
	ClassDB::bind_method( D_METHOD( "set_" #name, "value" ), &CbReaction::set_##name );                                            \
	ClassDB::bind_method( D_METHOD( "get_" #name ), &CbReaction::get_##name );                                                     \
	ADD_PROPERTY( PropertyInfo( type, #name, hint, hintText ), "set_" #name, "get_" #name );

	ADD_GROUP( "When", "" );
	CB_REACTION_PROP( Variant::INT, when, PROPERTY_HINT_ENUM, "On a cue,While" )
	CB_REACTION_PROP( Variant::STRING, event, PROPERTY_HINT_PLACEHOLDER_TEXT, "melee.hit, footstep, impact" )
	CB_REACTION_PROP( Variant::INT, event_side, PROPERTY_HINT_ENUM, "The cue is at the subject (A),The subject is the other one (B),Either" )
	CB_REACTION_PROP( Variant::NODE_PATH, subject, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::STRING, subject_kind, PROPERTY_HINT_ENUM_SUGGESTION, "any,character,player,body,static,ragdoll,item" )
	CB_REACTION_PROP( Variant::STRING, subject_template, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::PACKED_STRING_ARRAY, conditions, PROPERTY_HINT_NONE, "" )
	ADD_GROUP( "Timing", "" );
	CB_REACTION_PROP( Variant::FLOAT, delay, PROPERTY_HINT_RANGE, "0,10,0.01,suffix:s" )
	CB_REACTION_PROP( Variant::FLOAT, chance, PROPERTY_HINT_RANGE, "0,1,0.01" )
	CB_REACTION_PROP( Variant::FLOAT, cooldown, PROPERTY_HINT_RANGE, "0,10,0.01,suffix:s" )
	CB_REACTION_PROP( Variant::BOOL, wait_for_server, PROPERTY_HINT_NONE, "" )
	ADD_GROUP( "Animation", "" );
	CB_REACTION_PROP( Variant::NODE_PATH, animation_player, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AnimationPlayer" )
	CB_REACTION_PROP( Variant::STRING, animation, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::STRING, animation_off, PROPERTY_HINT_NONE, "" )
	ADD_GROUP( "Property", "" );
	CB_REACTION_PROP( Variant::NODE_PATH, target, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::STRING, property, PROPERTY_HINT_PLACEHOLDER_TEXT, "visible, or surface_material_override/0:albedo_color" )
	ClassDB::bind_method( D_METHOD( "set_value", "value" ), &CbReaction::set_value );
	ClassDB::bind_method( D_METHOD( "get_value" ), &CbReaction::get_value );
	ADD_PROPERTY( PropertyInfo( Variant::NIL, "value", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_NIL_IS_VARIANT ),
				  "set_value", "get_value" );
	CB_REACTION_PROP( Variant::STRING, value_expression, PROPERTY_HINT_PLACEHOLDER_TEXT, "combat.health / combat.max_health" )
	CB_REACTION_PROP( Variant::FLOAT, blend_time, PROPERTY_HINT_RANGE, "0,5,0.01,suffix:s" )
	CB_REACTION_PROP( Variant::STRING, method, PROPERTY_HINT_PLACEHOLDER_TEXT, "restart" )
	CB_REACTION_PROP( Variant::ARRAY, method_args, PROPERTY_HINT_NONE, "" )
	ADD_GROUP( "Scene", "scene" );
	CB_REACTION_PROP( Variant::STRING, scene, PROPERTY_HINT_FILE, "*.tscn,*.scn" )
	CB_REACTION_PROP( Variant::NODE_PATH, scene_parent, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::FLOAT, scene_lifetime, PROPERTY_HINT_RANGE, "0,30,0.05,suffix:s" )
	ADD_GROUP( "Place", "" );
	CB_REACTION_PROP( Variant::INT, place, PROPERTY_HINT_ENUM, "Under its parent,Cue point,Cue end,Beam (to the cue end),At place_node,Follow the subject" )
	CB_REACTION_PROP( Variant::NODE_PATH, place_node, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::VECTOR3, offset, PROPERTY_HINT_NONE, "" )
	ADD_GROUP( "Sound", "" );
	CB_REACTION_PROP( Variant::STRING, sound, PROPERTY_HINT_FILE, "*.wav,*.ogg,*.mp3" )
	CB_REACTION_PROP( Variant::FLOAT, volume_db, PROPERTY_HINT_RANGE, "-60,24,0.1,suffix:dB" )
	CB_REACTION_PROP( Variant::STRING, volume_expression, PROPERTY_HINT_PLACEHOLDER_TEXT, "event.strength / 4" )
	CB_REACTION_PROP( Variant::FLOAT, pitch_scale, PROPERTY_HINT_RANGE, "0.01,4,0.01" )
	CB_REACTION_PROP( Variant::FLOAT, pitch_jitter, PROPERTY_HINT_RANGE, "0,1,0.01" )
	CB_REACTION_PROP( Variant::STRING, bus, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::FLOAT, max_distance, PROPERTY_HINT_RANGE, "0,500,0.1,suffix:m" )
	ADD_GROUP( "Screen", "" );
	CB_REACTION_PROP( Variant::FLOAT, shake, PROPERTY_HINT_RANGE, "0,1,0.001" )
	CB_REACTION_PROP( Variant::FLOAT, shake_time, PROPERTY_HINT_RANGE, "0,5,0.01,suffix:s" )
	CB_REACTION_PROP( Variant::COLOR, flash_color, PROPERTY_HINT_NONE, "" )
	CB_REACTION_PROP( Variant::FLOAT, flash_time, PROPERTY_HINT_RANGE, "0,5,0.01,suffix:s" )
#undef CB_REACTION_PROP

	BIND_ENUM_CONSTANT( WHEN_EVENT );
	BIND_ENUM_CONSTANT( WHEN_WHILE );
	BIND_ENUM_CONSTANT( SIDE_A );
	BIND_ENUM_CONSTANT( SIDE_B );
	BIND_ENUM_CONSTANT( SIDE_EITHER );
	BIND_ENUM_CONSTANT( PLACE_PARENT );
	BIND_ENUM_CONSTANT( PLACE_EVENT_POINT );
	BIND_ENUM_CONSTANT( PLACE_EVENT_END );
	BIND_ENUM_CONSTANT( PLACE_BEAM );
	BIND_ENUM_CONSTANT( PLACE_NODE );
	BIND_ENUM_CONSTANT( PLACE_FOLLOW );
}

void CbReaction::_notification( int what )
{
	if ( what == NOTIFICATION_ENTER_TREE )
	{
		CbDirector* found = nullptr;
		for ( Node* n = get_parent(); n != nullptr && found == nullptr; n = n->get_parent() )
		{
			found = Object::cast_to<CbDirector>( n );
		}
		m_r.Attach( found );
	}
	else if ( what == NOTIFICATION_EXIT_TREE )
	{
		m_r.End();
		m_r.Attach( nullptr );
	}
}

void CbReaction::_validate_property( PropertyInfo& property ) const
{
	names::Hint( this, property );
}

PackedStringArray CbReaction::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( m_r.m_when == Reaction::WHEN_EVENT && m_r.m_event.strip_edges().is_empty() )
	{
		warnings.push_back( "Name the cue this reacts to (a mod's event like melee.hit, or footstep, impact)." );
	}
	if ( m_r.m_when == Reaction::WHEN_WHILE && m_r.m_conditions.is_empty() )
	{
		warnings.push_back( "A \"while\" reaction needs conditions (like melee.hot, or pistol.ammo > 0)." );
	}
	if ( m_r.m_animation.is_empty() && m_r.m_property.is_empty() && m_r.m_method.is_empty() && m_r.m_scene.is_empty() && m_r.m_sound.is_empty() &&
		 m_r.m_shake <= 0.0 && m_r.m_flashColor.a <= 0.0f )
	{
		warnings.push_back( "It does nothing yet: set an animation, a property, a method, a scene, a sound or a screen effect." );
	}
	if ( m_r.m_method.is_empty() == false && m_r.m_target.is_empty() )
	{
		warnings.push_back( "Calling a method needs a target node." );
	}
	if ( Reaction::Refused( m_r.m_method, m_r.m_property ) )
	{
		warnings.push_back( "The game refuses this method or property. Methods: restart, play, play_backwards, stop, pause, queue, "
							"seek, advance, show, hide, set_visible, set_emitting, set_text, set_value, set_frame, set_modulate, "
							"set_volume_db, set_pitch_scale, set_speed_scale (set anything else with `property`). Properties: any but "
							"script and metadata." );
	}
	if ( m_r.m_property.is_empty() == false && m_r.m_value.get_type() == Variant::NIL && m_r.m_valueExpression.strip_edges().is_empty() )
	{
		warnings.push_back( "The property is set to <null>: give the value a type and a value." );
	}
	if ( m_r.m_when == Reaction::WHEN_EVENT && m_r.m_scene.is_empty() == false && m_r.m_sceneLifetime <= 0.0 )
	{
		warnings.push_back( "scene_lifetime is 0: every cue adds a scene that is never freed (unless the scene frees itself)." );
	}
	if ( m_r.m_when == Reaction::WHEN_WHILE && ( m_r.m_delay > 0.0 || m_r.m_chance < 1.0 ) )
	{
		warnings.push_back( "delay and chance are for cue reactions; a \"while\" follows its conditions." );
	}
	if ( m_r.m_when == Reaction::WHEN_WHILE && m_r.m_place != Reaction::PLACE_PARENT && m_r.m_place != Reaction::PLACE_FOLLOW && m_r.m_place != Reaction::PLACE_NODE )
	{
		warnings.push_back( "A \"while\" has no cue to place things at: use Under its parent, At place_node or Follow the subject." );
	}
	String error;
	const char* names[] = { "Subject", "Animation player", "Target", "Scene parent", "Place node" };
	const NodePath paths[] = { m_r.m_subject, m_r.m_player, m_r.m_target, m_r.m_sceneParent, m_r.m_placeNode };
	for ( int i = 0; i < 5; ++i )
	{
		if ( cue::CheckPath( paths[i], &error ) == false )
		{
			warnings.push_back( String( names[i] ) + ": " + error );
		}
	}
	for ( int64_t i = 0; i < m_r.m_conditions.size(); ++i )
	{
		cue::Condition condition;
		if ( cue::ParseCondition( m_r.m_conditions[i], condition, &error ) == false )
		{
			warnings.push_back( "Condition \"" + m_r.m_conditions[i] + "\": " + error );
		}
	}
	const char* expressionNames[] = { "Value expression", "Volume expression" };
	const String expressions[] = { m_r.m_valueExpression, m_r.m_volumeExpression };
	for ( int i = 0; i < 2; ++i )
	{
		cue::Condition parsed;
		if ( cue::ParseCondition( expressions[i], parsed, &error ) == false )
		{
			warnings.push_back( String( expressionNames[i] ) + " \"" + expressions[i] + "\": " + error );
		}
	}
	if ( m_r.m_valueExpression.strip_edges().is_empty() == false && m_r.m_property.is_empty() )
	{
		warnings.push_back( "value_expression needs a property to set." );
	}
	if ( m_r.m_volumeExpression.strip_edges().is_empty() == false && m_r.m_sound.is_empty() )
	{
		warnings.push_back( "volume_expression needs a sound." );
	}
	warnings.append_array( names::Problems( this ) );
	return warnings;
}

} // namespace cb::gd
