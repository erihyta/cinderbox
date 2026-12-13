#include "cinderbox_hud.h"
#include "frame_prof.h"

#include "cue_names.h"
#include "scene_bake.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

#include "cinderbox_client.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace cb::gd
{

namespace
{

bool InGame()
{
	return Engine::get_singleton()->is_editor_hint() == false;
}

double Now()
{
	return double( Time::get_singleton()->get_ticks_msec() ) / 1000.0;
}

// On a CbList's row: the entity it is for, and its place in the list. (Names made on first use: a
// StringName cannot be made while the library loads.)
const StringName& SubjectMeta()
{
	static const StringName name = "cb_subject";
	return name;
}

const StringName& RankMeta()
{
	static const StringName name = "cb_rank";
	return name;
}

const StringName& NamesMeta()
{
	static const StringName name = "cb_names";
	return name;
}

// Whether what holds this is hidden (so nothing of it is drawn, whatever it says itself).
bool HiddenAbove( Node* node )
{
	const CanvasItem* parent = Object::cast_to<CanvasItem>( node->get_parent() );
	return parent != nullptr && parent->is_visible_in_tree() == false;
}

} // namespace

CinderboxClient* FindClient( Node* from, ObjectID& cache )
{
	if ( auto* client = Object::cast_to<CinderboxClient>( ObjectDB::get_instance( cache ) ) )
	{
		return client;
	}
	if ( from->is_inside_tree() == false )
	{
		return nullptr;
	}
	auto* client = Object::cast_to<CinderboxClient>( from->get_tree()->get_first_node_in_group( "cinderbox_client" ) );
	cache = client != nullptr ? client->get_instance_id() : ObjectID();
	return client;
}

int64_t SubjectOf( const Node* node, const CinderboxClient* client, int* rank )
{
	for ( const Node* at = node; at != nullptr; at = at->get_parent() )
	{
		if ( at->has_meta( SubjectMeta() ) )
		{
			if ( rank != nullptr )
			{
				*rank = int( at->get_meta( RankMeta(), 0 ) );
			}
			return int64_t( at->get_meta( SubjectMeta() ) );
		}
	}
	if ( rank != nullptr )
	{
		*rank = 0;
	}
	return client != nullptr ? client->get_local_net_id() : 0;
}

Dictionary RowNames( const Node* node )
{
	for ( const Node* at = node; at != nullptr; at = at->get_parent() )
	{
		if ( at->has_meta( SubjectMeta() ) )
		{
			return at->get_meta( NamesMeta(), Dictionary() );
		}
	}
	return Dictionary();
}

// --- CbPromptLabel ---------------------------------------------------------------------------------

CbPromptLabel::CbPromptLabel()
{
	// Readable from anywhere: facing the camera, the same size on screen, never hidden by the thing
	// it is about.
	set_billboard_mode( BaseMaterial3D::BILLBOARD_ENABLED );
	set_draw_flag( FLAG_FIXED_SIZE, true );
	set_draw_flag( FLAG_DISABLE_DEPTH_TEST, true );
	set_pixel_size( 0.0012f );
	set_font_size( 26 );
	set_outline_size( 10 );
}

void CbPromptLabel::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_text_format", "value" ), &CbPromptLabel::set_text_format );
	ClassDB::bind_method( D_METHOD( "get_text_format" ), &CbPromptLabel::get_text_format );
	ClassDB::bind_method( D_METHOD( "set_height", "value" ), &CbPromptLabel::set_height );
	ClassDB::bind_method( D_METHOD( "get_height" ), &CbPromptLabel::get_height );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "text_format", PROPERTY_HINT_MULTILINE_TEXT ), "set_text_format", "get_text_format" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "height", PROPERTY_HINT_RANGE, "0,3,0.01,suffix:m" ), "set_height", "get_height" );
	ClassDB::bind_method( D_METHOD( "set_progress_field", "value" ), &CbPromptLabel::set_progress_field );
	ClassDB::bind_method( D_METHOD( "get_progress_field" ), &CbPromptLabel::get_progress_field );
	ClassDB::bind_method( D_METHOD( "set_bar_color", "value" ), &CbPromptLabel::set_bar_color );
	ClassDB::bind_method( D_METHOD( "get_bar_color" ), &CbPromptLabel::get_bar_color );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "progress_field", PROPERTY_HINT_PLACEHOLDER_TEXT, "pickup.progress" ),
				  "set_progress_field", "get_progress_field" );
	ClassDB::bind_method( D_METHOD( "set_since_field", "value" ), &CbPromptLabel::set_since_field );
	ClassDB::bind_method( D_METHOD( "get_since_field" ), &CbPromptLabel::get_since_field );
	ClassDB::bind_method( D_METHOD( "set_duration_field", "value" ), &CbPromptLabel::set_duration_field );
	ClassDB::bind_method( D_METHOD( "get_duration_field" ), &CbPromptLabel::get_duration_field );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "since_field", PROPERTY_HINT_PLACEHOLDER_TEXT, "pickup.since" ), "set_since_field",
				  "get_since_field" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "duration_field", PROPERTY_HINT_PLACEHOLDER_TEXT, "pickup.hold" ), "set_duration_field",
				  "get_duration_field" );
	ADD_PROPERTY( PropertyInfo( Variant::COLOR, "bar_color" ), "set_bar_color", "get_bar_color" );
}

namespace
{

// The bar is drawn like the text: facing the camera, the same size at any distance, over everything.
// Sizes are in the label's units (what a metre away looks like).
constexpr float kBarWidth = 0.11f;
constexpr float kBarHeight = 0.009f;
constexpr float kBarDrop = -0.03f; // under the text

Ref<StandardMaterial3D> BarMaterial( const Color& color, int priority )
{
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_shading_mode( BaseMaterial3D::SHADING_MODE_UNSHADED );
	material->set_transparency( BaseMaterial3D::TRANSPARENCY_ALPHA );
	material->set_billboard_mode( BaseMaterial3D::BILLBOARD_ENABLED );
	material->set_flag( BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE, true );
	material->set_flag( BaseMaterial3D::FLAG_FIXED_SIZE, true );
	material->set_flag( BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true );
	material->set_albedo( color );
	material->set_render_priority( priority );
	return material;
}

} // namespace

void CbPromptLabel::ShowBar( float progress )
{
	if ( m_barBack == nullptr )
	{
		Ref<QuadMesh> back;
		back.instantiate();
		back->set_size( Vector2( kBarWidth + 0.006f, kBarHeight + 0.006f ) );
		back->set_center_offset( Vector3( 0, kBarDrop, 0 ) );
		m_barBack = memnew( MeshInstance3D );
		m_barBack->set_mesh( back );
		m_barBack->set_material_override( BarMaterial( Color( 0, 0, 0, 0.55f ), 1 ) );
		add_child( m_barBack );
		m_fillMesh.instantiate();
		m_barFill = memnew( MeshInstance3D );
		m_barFill->set_mesh( m_fillMesh );
		m_barFill->set_material_override( BarMaterial( m_barColor, 2 ) );
		add_child( m_barFill );
	}
	bool show = progress > 0.0f;
	m_barBack->set_visible( show );
	m_barFill->set_visible( show );
	if ( show )
	{
		// From the left edge: wider, and moved half its width to the right.
		float width = kBarWidth * std::min( progress, 1.0f );
		m_fillMesh->set_size( Vector2( width, kBarHeight ) );
		m_fillMesh->set_center_offset( Vector3( -0.5f * kBarWidth + 0.5f * width, kBarDrop, 0 ) );
	}
}

PackedStringArray CbPromptLabel::_get_configuration_warnings() const
{
	return names::Problems( this );
}

CinderboxClient* CbPromptLabel::Client()
{
	return FindClient( this, m_client );
}

void CbPromptLabel::_ready()
{
	set_process( InGame() );
}

void CbPromptLabel::_process( double )
{
	godot_prof::Timed timed( godot_prof::Labels );
	if ( is_queued_for_deletion() )
	{
		return; // leaving: its reaction has moved on to another target this frame
	}
	if ( Shown() == false )
	{
		set_visible( false );
		return;
	}
	// Upright above whatever it is about, however that lies (a bat on its side); a prompt where it is.
	if ( auto* parent = Object::cast_to<Node3D>( get_parent() ); parent != nullptr && m_inPlace == false )
	{
		set_global_transform( Transform3D( Basis(), parent->get_global_position() + Vector3( 0, float( m_height ), 0 ) ) );
	}
	CinderboxClient* client = FindClient( this, m_client );
	String text = client != nullptr && client->has_local_player() ? client->format_local_fields( m_format ).strip_edges() : String();
	set_visible( text.is_empty() == false );
	set_text( text );
	if ( m_sinceField.is_empty() == false && m_durationField.is_empty() == false && client != nullptr )
	{
		Variant since = client->get_local_field( m_sinceField );
		Variant duration = client->get_local_field( m_durationField );
		double began = since.get_type() == Variant::NIL ? 0.0 : double( since );
		double ticks = duration.get_type() == Variant::NIL ? 0.0 : double( duration ) * client->get_tick_rate();
		ShowBar( began > 0.0 && ticks > 0.0 ? float( std::clamp( ( client->get_tick_time() - began ) / ticks, 0.001, 1.0 ) ) : 0.0f );
	}
	else if ( m_progressField.is_empty() == false && client != nullptr )
	{
		Variant value = client->get_local_field( m_progressField );
		ShowBar( value.get_type() == Variant::NIL ? 0.0f : float( double( value ) ) );
	}
}

// --- CbFieldLabel ----------------------------------------------------------------------------------

void CbFieldLabel::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_text_format", "value" ), &CbFieldLabel::set_text_format );
	ClassDB::bind_method( D_METHOD( "get_text_format" ), &CbFieldLabel::get_text_format );
	ClassDB::bind_method( D_METHOD( "set_conditions", "value" ), &CbFieldLabel::set_conditions );
	ClassDB::bind_method( D_METHOD( "get_conditions" ), &CbFieldLabel::get_conditions );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "text_format", PROPERTY_HINT_MULTILINE_TEXT ), "set_text_format", "get_text_format" );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "conditions" ), "set_conditions", "get_conditions" );
	ClassDB::bind_method( D_METHOD( "set_choice_field", "value" ), &CbFieldLabel::set_choice_field );
	ClassDB::bind_method( D_METHOD( "get_choice_field" ), &CbFieldLabel::get_choice_field );
	ClassDB::bind_method( D_METHOD( "set_choices", "value" ), &CbFieldLabel::set_choices );
	ClassDB::bind_method( D_METHOD( "get_choices" ), &CbFieldLabel::get_choices );
	ADD_GROUP( "Choices", "" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "choice_field", PROPERTY_HINT_PLACEHOLDER_TEXT, "deathmatch.ending" ), "set_choice_field",
				  "get_choice_field" );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "choices" ), "set_choices", "get_choices" );
}

PackedStringArray CbFieldLabel::_get_configuration_warnings() const
{
	return names::Problems( this );
}

void CbFieldLabel::_ready()
{
	set_process( InGame() );
}

void CbFieldLabel::_process( double )
{
	godot_prof::Timed timed( godot_prof::Labels );
	// (Not while what holds it is hidden: a scoreboard's rows, five labels a player, while Tab is not
	// held. It says what it shows when that is shown. M259: 2,600 labels a frame at 255 players.)
	if ( HiddenAbove( this ) )
	{
		return;
	}
	CinderboxClient* client = FindClient( this, m_client );
	int rank = 0;
	int64_t subject = SubjectOf( this, client, &rank );
	const Dictionary names = RowNames( this );
	bool show = client != nullptr && client->has_local_player() && client->CheckWith( subject, m_conditions, names );
	String format = m_format;
	if ( show && m_choiceField.is_empty() == false )
	{
		// The line the server's number picks; none (a mod that is not running, an empty line, a
		// number past the last) and there is nothing to say.
		Variant picked = client->get_field( subject, m_choiceField );
		if ( picked.get_type() == Variant::NIL )
		{
			picked = client->EvaluateWith( subject, m_choiceField, names );
		}
		int64_t line = picked.get_type() == Variant::NIL ? -1 : int64_t( double( picked ) );
		String choice = line >= 0 && line < m_choices.size() ? m_choices[line] : String();
		show = choice.is_empty() == false;
		format = m_format.is_empty() ? choice : m_format.replace( "{choice}", choice );
	}
	set_visible( show );
	if ( show && format.is_empty() == false )
	{
		set_text( client->FormatWith( subject, format.replace( "{rank}", String::num_int64( rank ) ), names ) );
	}
}

// --- CbFieldBinding --------------------------------------------------------------------------------

void CbFieldBinding::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_field", "value" ), &CbFieldBinding::set_field );
	ClassDB::bind_method( D_METHOD( "get_field" ), &CbFieldBinding::get_field );
	ClassDB::bind_method( D_METHOD( "set_target", "value" ), &CbFieldBinding::set_target );
	ClassDB::bind_method( D_METHOD( "get_target" ), &CbFieldBinding::get_target );
	ClassDB::bind_method( D_METHOD( "set_property", "value" ), &CbFieldBinding::set_property );
	ClassDB::bind_method( D_METHOD( "get_property" ), &CbFieldBinding::get_property );
	ClassDB::bind_method( D_METHOD( "set_multiply", "value" ), &CbFieldBinding::set_multiply );
	ClassDB::bind_method( D_METHOD( "get_multiply" ), &CbFieldBinding::get_multiply );
	ClassDB::bind_method( D_METHOD( "set_add", "value" ), &CbFieldBinding::set_add );
	ClassDB::bind_method( D_METHOD( "get_add" ), &CbFieldBinding::get_add );
	ClassDB::bind_method( D_METHOD( "set_conditions", "value" ), &CbFieldBinding::set_conditions );
	ClassDB::bind_method( D_METHOD( "get_conditions" ), &CbFieldBinding::get_conditions );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "field" ), "set_field", "get_field" );
	ADD_PROPERTY( PropertyInfo( Variant::NODE_PATH, "target" ), "set_target", "get_target" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "property", PROPERTY_HINT_PLACEHOLDER_TEXT, "value, visible, scale:x, modulate:a" ), "set_property",
				  "get_property" );
	ClassDB::bind_method( D_METHOD( "set_text_format", "value" ), &CbFieldBinding::set_text_format );
	ClassDB::bind_method( D_METHOD( "get_text_format" ), &CbFieldBinding::get_text_format );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "text_format", PROPERTY_HINT_MULTILINE_TEXT ), "set_text_format", "get_text_format" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "multiply" ), "set_multiply", "get_multiply" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "add" ), "set_add", "get_add" );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "conditions" ), "set_conditions", "get_conditions" );
	ClassDB::bind_method( D_METHOD( "set_hides", "value" ), &CbFieldBinding::set_hides );
	ClassDB::bind_method( D_METHOD( "get_hides" ), &CbFieldBinding::get_hides );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "hides" ), "set_hides", "get_hides" );
}

PackedStringArray CbFieldBinding::_get_configuration_warnings() const
{
	return names::Problems( this );
}

void CbFieldBinding::_ready()
{
	set_process( InGame() );
}

void CbFieldBinding::_process( double )
{
	godot_prof::Timed timed( godot_prof::Labels );
	CinderboxClient* client = FindClient( this, m_client );
	Node* target = get_node_or_null( m_target );
	if ( client == nullptr || target == nullptr )
	{
		return;
	}
	int64_t subject = SubjectOf( this, client );
	if ( m_conditions.is_empty() == false )
	{
		bool holds = client->has_local_player() && client->CheckWith( subject, m_conditions, RowNames( this ) );
		Variant visible = m_hides ? target->get( "visible" ) : Variant();
		if ( visible.get_type() == Variant::BOOL && bool( visible ) != holds )
		{
			target->set( "visible", holds );
		}
		if ( holds == false )
		{
			return;
		}
	}
	// (A part of a property, "scale:x", is reached by its path.)
	const bool part = m_property.contains( ":" );
	auto read = [&]( const String& property ) { return part ? target->get_indexed( NodePath( property ) ) : target->get( StringName( property ) ); };
	// (Within what it may be: a server's number may be any.)
	auto write = [&]( const String& property, const Variant& value ) { SetWithin( target, property, value ); };
	if ( m_textFormat.is_empty() == false )
	{
		// Words: into "text" unless another property is named.
		int rank = 0;
		SubjectOf( this, client, &rank );
		String property = m_property.is_empty() || m_property == "value" ? String( "text" ) : m_property;
		String text = client->FormatWith( subject, m_textFormat.replace( "{rank}", String::num_int64( rank ) ), RowNames( this ) );
		if ( String( read( property ) ) != text )
		{
			write( property, text );
		}
		return;
	}
	if ( m_field.is_empty() || m_property.is_empty() )
	{
		return;
	}
	// A field's name, or an expression over fields ("combat.health * 100 / combat.max_health").
	Variant value = client->get_field( subject, m_field );
	if ( value.get_type() == Variant::NIL )
	{
		value = client->EvaluateWith( subject, m_field, RowNames( this ) );
	}
	if ( value.get_type() == Variant::NIL )
	{
		return; // the server does not run the mod that declares it
	}
	Variant current = read( m_property );
	const double number = double( value ) * m_multiply + m_add;
	if ( std::isfinite( number ) == false )
	{
		return;
	}
	if ( current.get_type() == Variant::BOOL )
	{
		value = number != 0.0;
	}
	else if ( current.get_type() == Variant::INT )
	{
		value = int64_t( std::clamp( number, -1e15, 1e15 ) );
	}
	else
	{
		value = number;
	}
	if ( value != current )
	{
		write( m_property, value );
	}
}

// --- CbList ----------------------------------------------------------------------------------------

CbList::CbList()
{
	set_vertical( true );
}

void CbList::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_of", "value" ), &CbList::set_of );
	ClassDB::bind_method( D_METHOD( "get_of" ), &CbList::get_of );
	ClassDB::bind_method( D_METHOD( "set_item_kind", "value" ), &CbList::set_item_kind );
	ClassDB::bind_method( D_METHOD( "get_item_kind" ), &CbList::get_item_kind );
	ClassDB::bind_method( D_METHOD( "set_where", "value" ), &CbList::set_where );
	ClassDB::bind_method( D_METHOD( "get_where" ), &CbList::get_where );
	ClassDB::bind_method( D_METHOD( "set_sort_by", "value" ), &CbList::set_sort_by );
	ClassDB::bind_method( D_METHOD( "get_sort_by" ), &CbList::get_sort_by );
	ClassDB::bind_method( D_METHOD( "set_descending", "value" ), &CbList::set_descending );
	ClassDB::bind_method( D_METHOD( "get_descending" ), &CbList::get_descending );
	ClassDB::bind_method( D_METHOD( "set_max_rows", "value" ), &CbList::set_max_rows );
	ClassDB::bind_method( D_METHOD( "get_max_rows" ), &CbList::get_max_rows );
	ClassDB::bind_method( D_METHOD( "set_conditions", "value" ), &CbList::set_conditions );
	ClassDB::bind_method( D_METHOD( "get_conditions" ), &CbList::get_conditions );
	ClassDB::bind_method( D_METHOD( "get_entries" ), &CbList::get_entries );
	ClassDB::bind_method( D_METHOD( "set_event", "value" ), &CbList::set_event );
	ClassDB::bind_method( D_METHOD( "get_event" ), &CbList::get_event );
	ClassDB::bind_method( D_METHOD( "set_seconds", "value" ), &CbList::set_seconds );
	ClassDB::bind_method( D_METHOD( "get_seconds" ), &CbList::get_seconds );
	ClassDB::bind_method( D_METHOD( "set_nobody_text", "value" ), &CbList::set_nobody_text );
	ClassDB::bind_method( D_METHOD( "get_nobody_text" ), &CbList::get_nobody_text );
	ClassDB::bind_method( D_METHOD( "on_mod_event", "name", "a", "b", "value", "position", "vector" ), &CbList::on_mod_event );
	ADD_GROUP( "Rows", "" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "of", PROPERTY_HINT_ENUM, "Players,Items,Items its subject holds,Slots of its subject,Events that happened,Slots of the container open to its subject,Rows a mod published" ), "set_of", "get_of" );
	ClassDB::bind_method( D_METHOD( "set_rows", "value" ), &CbList::set_rows );
	ClassDB::bind_method( D_METHOD( "get_rows" ), &CbList::get_rows );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "rows", PROPERTY_HINT_PLACEHOLDER_TEXT, "shop.offers" ), "set_rows", "get_rows" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "item_kind", PROPERTY_HINT_PLACEHOLDER_TEXT, "pistol.gun (empty: any)" ), "set_item_kind",
				  "get_item_kind" );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "where" ), "set_where", "get_where" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "sort_by", PROPERTY_HINT_PLACEHOLDER_TEXT, "deathmatch.score" ), "set_sort_by",
				  "get_sort_by" );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "descending" ), "set_descending", "get_descending" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "max_rows", PROPERTY_HINT_RANGE, "0,64,1,or_greater" ), "set_max_rows", "get_max_rows" );
	ClassDB::bind_method( D_METHOD( "set_columns", "value" ), &CbList::set_columns );
	ClassDB::bind_method( D_METHOD( "get_columns" ), &CbList::get_columns );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "columns", PROPERTY_HINT_RANGE, "0,36,1" ), "set_columns", "get_columns" );
	ADD_GROUP( "Events", "" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "event", PROPERTY_HINT_PLACEHOLDER_TEXT, "combat.killed" ), "set_event", "get_event" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "seconds", PROPERTY_HINT_RANGE, "0.5,30,0.1,or_greater" ), "set_seconds", "get_seconds" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "nobody_text" ), "set_nobody_text", "get_nobody_text" );
	ADD_GROUP( "Shown", "" );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "conditions" ), "set_conditions", "get_conditions" );

	BIND_ENUM_CONSTANT( OF_PLAYERS );
	BIND_ENUM_CONSTANT( OF_ITEMS );
	BIND_ENUM_CONSTANT( OF_HELD_ITEMS );
	BIND_ENUM_CONSTANT( OF_SLOTS );
	BIND_ENUM_CONSTANT( OF_EVENTS );
	BIND_ENUM_CONSTANT( OF_CONTAINER_SLOTS );
	BIND_ENUM_CONSTANT( OF_ROWS );
}

Control* CbList::Template() const
{
	for ( int i = 0; i < get_child_count(); ++i )
	{
		if ( auto* control = Object::cast_to<Control>( get_child( i ) ); control != nullptr && control->has_meta( SubjectMeta() ) == false )
		{
			return control;
		}
	}
	return nullptr;
}

void CbList::_validate_property( PropertyInfo& property ) const
{
	names::Hint( this, property );
}

PackedStringArray CbList::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( Template() == nullptr )
	{
		warnings.push_back( "Give it a child (any Control): that is one row. In the game it is copied for every entry, and the "
							"CbFieldLabel and CbFieldBinding nodes in it read that entry's fields." );
	}
	if ( m_of == OF_ROWS && m_rowsList.strip_edges().is_empty() )
	{
		warnings.push_back( "Name the list whose rows it shows (rows: shop.offers): a mod publishes them (Context::SetRows)." );
	}
	if ( m_of == OF_EVENTS && m_event.strip_edges().is_empty() )
	{
		warnings.push_back( "Name the event it lists (combat.killed): a row is shown for each one that happens, for a while." );
	}
	warnings.append_array( names::Problems( this ) );
	return warnings;
}

void CbList::_ready()
{
	set_process( InGame() );
	if ( InGame() )
	{
		// The row as designed is the pattern: hidden, and its own nodes do not run.
		if ( Control* pattern = Template() )
		{
			pattern->set_visible( false );
			pattern->set_process_mode( PROCESS_MODE_DISABLED );
		}
	}
}

PackedInt64Array CbList::get_entries() const
{
	PackedInt64Array out;
	for ( int64_t id : m_entries )
	{
		out.push_back( id );
	}
	return out;
}

// An event of the kind it lists: one more row, for a while.
void CbList::on_mod_event( const String& name, int64_t a, int64_t b, int64_t value, const Vector3&, const Vector3& )
{
	CinderboxClient* client = FindClient( this, m_client );
	if ( m_of != OF_EVENTS || name != m_event || client == nullptr )
	{
		return;
	}
	auto who = [&]( int64_t id ) {
		String n = id != 0 ? client->get_entity_name( id ) : String();
		return n.is_empty() ? m_nobody : n;
	};
	m_happened.push_back( { a, b, value, who( a ), who( b ), Now() + double( m_seconds ) } );
	// (The newest are kept when there are more than fit.)
	while ( m_maxRows > 0 && int( m_happened.size() ) > m_maxRows )
	{
		m_happened.erase( m_happened.begin() );
	}
}

void CbList::_process( double )
{
	godot_prof::Timed timed( godot_prof::Lists );
	if ( HiddenAbove( this ) )
	{
		return; // (as a label: CbFieldLabel::_process)
	}
	CinderboxClient* client = FindClient( this, m_client );
	if ( m_of == OF_EVENTS && m_connected == false && client != nullptr )
	{
		client->connect( "mod_event", Callable( this, "on_mod_event" ) );
		m_connected = true;
	}
	Control* pattern = Template();
	int64_t subject = SubjectOf( get_parent(), client );
	bool show = client != nullptr && pattern != nullptr && client->has_local_player() &&
				client->CheckWith( subject, m_conditions, RowNames( get_parent() ) );
	set_visible( show );
	m_entries.clear();
	if ( show == false )
	{
		return;
	}

	PackedInt64Array found;
	switch ( m_of )
	{
		case OF_ITEMS:
			found = client->get_items( m_itemKind, 0 );
			break;
		case OF_HELD_ITEMS:
			found = subject != 0 ? client->get_items( m_itemKind, subject ) : PackedInt64Array();
			break;
		case OF_EVENTS:
		case OF_SLOTS:
		case OF_ROWS:
			break; // below
		case OF_PLAYERS:
		default:
			found = client->get_players();
			break;
	}
	struct Entry
	{
		int64_t id;
		double key;
		Dictionary names;
	};
	std::vector<Entry> order;
	std::vector<Dictionary> rowNames( size_t( found.size() ) );
	if ( m_of == OF_SLOTS )
	{
		// A row per slot of the subject's, empty ones too, in the slots' order. What a row is for is
		// the item in the slot (nothing, for an empty one); the slot itself is in the row's names.
		const int64_t count = client->get_slot_count( subject );
		const int64_t selected = client->get_selected_slot( subject );
		found.clear();
		rowNames.clear();
		for ( int64_t s = 0; s < count; ++s )
		{
			int64_t item = client->get_slot_item( subject, s );
			Dictionary names;
			names["slot.number"] = s + 1;
			names["slot.selected"] = s == selected ? 1 : 0;
			names["slot.empty"] = item == 0 ? 1 : 0;
			names["slot.count"] = client->get_item_count( item ); // (a stack: how many; 0 empty)
			found.push_back( item );
			rowNames.push_back( names );
		}
	}
	if ( m_of == OF_CONTAINER_SLOTS )
	{
		// A row per slot of the container open to the subject (a chest), empty ones too; none while
		// none is open. slot.container says a row's slot is the container's.
		const int64_t box = client->get_open_container( subject );
		const int64_t count = box != 0 ? client->get_slot_count( box ) : 0;
		found.clear();
		rowNames.clear();
		for ( int64_t s = 0; s < count; ++s )
		{
			int64_t item = client->get_slot_item( box, s );
			Dictionary names;
			names["slot.number"] = s + 1;
			names["slot.selected"] = 0;
			names["slot.empty"] = item == 0 ? 1 : 0;
			names["slot.count"] = client->get_item_count( item );
			names["slot.container"] = 1;
			found.push_back( item );
			rowNames.push_back( names );
		}
	}
	if ( m_of == OF_ROWS )
	{
		// A row per row the list's mod published, in its order (M292): its fields are the row's names
		// ({shop.name} in a format, shop.price in a condition), with row.index (from 0: what a click
		// asks for) and row.number (from 1). What a row is about is the subject.
		const Array rows = client->get_rows( m_rowsList.strip_edges() );
		found.clear();
		rowNames.clear();
		for ( int64_t i = 0; i < rows.size(); ++i )
		{
			Dictionary names = Dictionary( rows[i] ).duplicate();
			names["row.index"] = i;
			names["row.number"] = i + 1;
			found.push_back( subject );
			rowNames.push_back( names );
		}
	}
	if ( m_of == OF_EVENTS )
	{
		// A row per event that has not had its time yet, oldest first. What a row is about is the
		// event's first entity (the second, when there is no first); the rest is in its names.
		double now = Now();
		while ( m_happened.empty() == false && m_happened.front().expires <= now )
		{
			m_happened.erase( m_happened.begin() );
		}
		found.clear();
		rowNames.clear();
		for ( const Happened& h : m_happened )
		{
			Dictionary names;
			names["a"] = h.aName;
			names["b"] = h.bName;
			names["event.a"] = h.a;
			names["event.b"] = h.b;
			names["event.value"] = h.value;
			found.push_back( h.a != 0 ? h.a : h.b );
			rowNames.push_back( names );
		}
	}
	for ( int64_t i = 0; i < found.size(); ++i )
	{
		const Dictionary& names = rowNames[size_t( i )];
		if ( m_where.is_empty() || client->CheckWith( found[i], m_where, names ) )
		{
			Variant key = m_sortBy.is_empty() ? Variant() : client->EvaluateWith( found[i], m_sortBy, names );
			order.push_back( { found[i], key.get_type() == Variant::NIL ? 0.0 : double( key ), names } );
		}
	}
	if ( m_sortBy.is_empty() == false )
	{
		// Ties keep the world's order, so rows do not swap places from frame to frame.
		std::stable_sort( order.begin(), order.end(), [&]( const Entry& x, const Entry& y ) {
			return m_descending ? x.key > y.key : x.key < y.key;
		} );
	}
	if ( m_maxRows > 0 && int( order.size() ) > m_maxRows )
	{
		order.resize( size_t( m_maxRows ) );
	}

	// A grid: lines of `columns` rows, stacked; a row goes into its line, in its place.
	const size_t columns = m_columns > 0 ? size_t( m_columns ) : 0;
	auto lineFor = [&]( size_t i ) -> Node* {
		if ( columns == 0 )
		{
			return this;
		}
		size_t line = i / columns;
		while ( m_lines.size() <= line )
		{
			auto* box = memnew( HBoxContainer );
			box->set_name( "Line" + String::num_int64( int64_t( m_lines.size() ) ) );
			box->add_theme_constant_override( "separation", get_theme_constant( "separation" ) );
			box->set_alignment( get_alignment() );
			box->set_mouse_filter( Control::MOUSE_FILTER_IGNORE );
			add_child( box );
			m_lines.push_back( ObjectID( box->get_instance_id() ) );
		}
		return Object::cast_to<Node>( ObjectDB::get_instance( m_lines[line] ) );
	};
	if ( columns > 0 && is_vertical() == false )
	{
		set_vertical( true );
	}
	// A row per entry, in order; rows are kept and handed to whoever has that place now.
	for ( size_t i = 0; i < order.size(); ++i )
	{
		Control* row = i < m_rows.size() ? Object::cast_to<Control>( ObjectDB::get_instance( m_rows[i] ) ) : nullptr;
		if ( row == nullptr )
		{
			row = Object::cast_to<Control>( pattern->duplicate() );
			if ( row == nullptr )
			{
				return;
			}
			row->set_process_mode( PROCESS_MODE_INHERIT );
			row->set_meta( SubjectMeta(), order[i].id );
			row->set_meta( RankMeta(), int( i ) + 1 );
			lineFor( i )->add_child( row );
			if ( i < m_rows.size() )
			{
				m_rows[i] = ObjectID( row->get_instance_id() );
			}
			else
			{
				m_rows.push_back( ObjectID( row->get_instance_id() ) );
			}
		}
		Node* line = lineFor( i );
		if ( line != nullptr && row->get_parent() != line )
		{
			row->reparent( line, false );
		}
		if ( line != nullptr && columns > 0 && row->get_index() != int( i % columns ) )
		{
			line->move_child( row, int( i % columns ) );
		}
		row->set_meta( SubjectMeta(), order[i].id );
		row->set_meta( RankMeta(), int( i ) + 1 );
		row->set_meta( NamesMeta(), order[i].names );
		row->set_visible( true );
		m_entries.push_back( order[i].id );
	}
	for ( size_t i = order.size(); i < m_rows.size(); ++i )
	{
		if ( auto* row = Object::cast_to<Control>( ObjectDB::get_instance( m_rows[i] ) ) )
		{
			row->set_visible( false );
		}
	}
	for ( size_t l = 0; l < m_lines.size(); ++l )
	{
		if ( auto* box = Object::cast_to<Control>( ObjectDB::get_instance( m_lines[l] ) ) )
		{
			box->set_visible( columns > 0 && l * columns < order.size() );
		}
	}
}

// --- CbKey -----------------------------------------------------------------------------------------

void CbKey::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_action", "value" ), &CbKey::set_action );
	ClassDB::bind_method( D_METHOD( "get_action" ), &CbKey::get_action );
	ClassDB::bind_method( D_METHOD( "set_key", "value" ), &CbKey::set_key );
	ClassDB::bind_method( D_METHOD( "get_key" ), &CbKey::get_key );
	ClassDB::bind_method( D_METHOD( "set_mode", "value" ), &CbKey::set_mode );
	ClassDB::bind_method( D_METHOD( "get_mode" ), &CbKey::get_mode );
	ClassDB::bind_method( D_METHOD( "set_value", "value" ), &CbKey::set_value );
	ClassDB::bind_method( D_METHOD( "get_value" ), &CbKey::get_value );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "action", PROPERTY_HINT_PLACEHOLDER_TEXT, "scores" ), "set_action", "get_action" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "key", PROPERTY_HINT_PLACEHOLDER_TEXT, "Tab" ), "set_key", "get_key" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "mode", PROPERTY_HINT_ENUM, "While held,Each press switches it" ), "set_mode", "get_mode" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "value", PROPERTY_HINT_PLACEHOLDER_TEXT, "ui. and the action (ui.scores)" ), "set_value", "get_value" );
	ClassDB::bind_method( D_METHOD( "set_cursor", "value" ), &CbKey::set_cursor );
	ClassDB::bind_method( D_METHOD( "get_cursor" ), &CbKey::get_cursor );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "cursor" ), "set_cursor", "get_cursor" );
	ClassDB::bind_method( D_METHOD( "set_opens", "value" ), &CbKey::set_opens );
	ClassDB::bind_method( D_METHOD( "get_opens" ), &CbKey::get_opens );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "opens" ), "set_opens", "get_opens" );
	ClassDB::bind_method( D_METHOD( "set_conditions", "value" ), &CbKey::set_conditions );
	ClassDB::bind_method( D_METHOD( "get_conditions" ), &CbKey::get_conditions );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "conditions" ), "set_conditions", "get_conditions" );

	BIND_ENUM_CONSTANT( MODE_HOLD );
	BIND_ENUM_CONSTANT( MODE_TOGGLE );
}

String CbKey::ValueName() const
{
	String value = m_value.strip_edges();
	return value.is_empty() ? "ui." + m_action.strip_edges() : value;
}

PackedStringArray CbKey::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	String action = m_action.strip_edges();
	if ( action.is_empty() || action.contains( " " ) )
	{
		warnings.push_back( "Name the key's action in one word (scores): \"{key:scores}\" then shows the key it is bound to." );
	}
	if ( OS::get_singleton()->find_keycode_from_string( m_key.strip_edges() ) == KEY_NONE )
	{
		warnings.push_back( "\"" + m_key + "\" is not a key's name. Write it as Godot does: Tab, M, F1, Space." );
	}
	if ( ValueName().begins_with( "ui." ) == false || ValueName().length() < 4 )
	{
		warnings.push_back( "The value it keeps is one of the viewer's own: its name starts with \"ui.\" (ui.bag)." );
	}
	warnings.append_array( names::Problems( this ) );
	return warnings;
}

void CbKey::_ready()
{
	set_process( InGame() );
}

void CbKey::_process( double )
{
	godot_prof::Timed timed( godot_prof::Labels );
	StringName action = "cb_" + m_action.strip_edges();
	InputMap* map = InputMap::get_singleton();
	CinderboxClient* client = FindClient( this, m_client );
	String value = ValueName();
	if ( client == nullptr || m_action.strip_edges().is_empty() || value.begins_with( "ui." ) == false )
	{
		return;
	}
	if ( map->has_action( action ) == false )
	{
		// The action is the game's from now on: whoever names it first gives it its default key.
		Key key = OS::get_singleton()->find_keycode_from_string( m_key.strip_edges() );
		if ( key == KEY_NONE )
		{
			return;
		}
		Ref<InputEventKey> event;
		event.instantiate();
		event->set_physical_keycode( key );
		map->add_action( action );
		map->action_add_event( action, event );
	}
	Input* input = Input::get_singleton();
	if ( m_mode == MODE_TOGGLE )
	{
		m_on = input->is_action_just_pressed( action ) ? m_on == false : m_on;
	}
	else
	{
		m_on = input->is_action_pressed( action );
	}
	bool on = m_on;
	if ( on && m_conditions.is_empty() == false )
	{
		on = client->CheckWith( SubjectOf( this, client ), m_conditions, RowNames( this ) );
	}
	if ( m_cursor )
	{
		client->want_cursor( int64_t( get_instance_id() ), on );
	}
	if ( m_said != int( on ) )
	{
		bool before = m_said == 1;
		m_said = int( on );
		client->set_local_value( value, on ? 1.0 : 0.0 );
		if ( m_opens && on != before )
		{
			client->send_intent( int64_t( on ? SlotIntent::Open : SlotIntent::Close ), 0, 0 );
		}
	}
}

void CbKey::_exit_tree()
{
	if ( CinderboxClient* client = InGame() ? FindClient( this, m_client ) : nullptr )
	{
		client->want_cursor( int64_t( get_instance_id() ), false );
		if ( m_said == 1 )
		{
			client->set_local_value( ValueName(), 0.0 );
		}
	}
}

// --- CbClick ---------------------------------------------------------------------------------------

void CbClick::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_conditions", "value" ), &CbClick::set_conditions );
	ClassDB::bind_method( D_METHOD( "get_conditions" ), &CbClick::get_conditions );
	ClassDB::bind_method( D_METHOD( "set_sets", "value" ), &CbClick::set_sets );
	ClassDB::bind_method( D_METHOD( "get_sets" ), &CbClick::get_sets );
	ClassDB::bind_method( D_METHOD( "set_intent", "value" ), &CbClick::set_intent );
	ClassDB::bind_method( D_METHOD( "get_intent" ), &CbClick::get_intent );
	ClassDB::bind_method( D_METHOD( "set_from", "value" ), &CbClick::set_from );
	ClassDB::bind_method( D_METHOD( "get_from" ), &CbClick::get_from );
	ClassDB::bind_method( D_METHOD( "on_gui_input", "event" ), &CbClick::on_gui_input );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "conditions" ), "set_conditions", "get_conditions" );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "sets" ), "set_sets", "get_sets" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "intent", PROPERTY_HINT_ENUM, "Nothing,Select this slot,Move a slot here,Drop this slot" ),
				  "set_intent", "get_intent" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "from", PROPERTY_HINT_PLACEHOLDER_TEXT, "ui.picked" ), "set_from", "get_from" );
	ClassDB::bind_method( D_METHOD( "set_mod_intent", "value" ), &CbClick::set_mod_intent );
	ClassDB::bind_method( D_METHOD( "get_mod_intent" ), &CbClick::get_mod_intent );
	ClassDB::bind_method( D_METHOD( "set_intent_a", "value" ), &CbClick::set_intent_a );
	ClassDB::bind_method( D_METHOD( "get_intent_a" ), &CbClick::get_intent_a );
	ClassDB::bind_method( D_METHOD( "set_intent_b", "value" ), &CbClick::set_intent_b );
	ClassDB::bind_method( D_METHOD( "get_intent_b" ), &CbClick::get_intent_b );
	ADD_GROUP( "A mod's intent", "" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "mod_intent", PROPERTY_HINT_PLACEHOLDER_TEXT, "shop.buy" ), "set_mod_intent", "get_mod_intent" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "intent_a", PROPERTY_HINT_PLACEHOLDER_TEXT, "slot.number, 3" ), "set_intent_a", "get_intent_a" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "intent_b", PROPERTY_HINT_PLACEHOLDER_TEXT, "0" ), "set_intent_b", "get_intent_b" );

	BIND_ENUM_CONSTANT( INTENT_NONE );
	BIND_ENUM_CONSTANT( INTENT_SELECT );
	BIND_ENUM_CONSTANT( INTENT_MOVE_HERE );
	BIND_ENUM_CONSTANT( INTENT_DROP );
}

namespace
{

// "ui.picked = slot.number": the name, and what it becomes.
bool SplitSet( const String& text, String& name, String& expression )
{
	int64_t at = text.find( "=" );
	if ( at <= 0 )
	{
		return false;
	}
	name = text.substr( 0, at ).strip_edges();
	expression = text.substr( at + 1 ).strip_edges();
	return name.begins_with( "ui." ) && name.length() > 3 && name.contains( " " ) == false && expression.is_empty() == false &&
		   expression.begins_with( "=" ) == false;
}

} // namespace

PackedStringArray CbClick::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( Object::cast_to<Control>( get_parent() ) == nullptr )
	{
		warnings.push_back( "Put it under a Control: that is what is clicked." );
	}
	for ( const String& set : m_sets )
	{
		String name, expression;
		if ( SplitSet( set, name, expression ) == false )
		{
			warnings.push_back( "\"" + set + "\": write it as a name of the viewer's own, = and a value: ui.picked = slot.number" );
		}
	}
	warnings.append_array( names::Problems( this ) );
	return warnings;
}

void CbClick::_ready()
{
	if ( InGame() == false )
	{
		return;
	}
	if ( auto* control = Object::cast_to<Control>( get_parent() ) )
	{
		// A panel or a label lets the mouse through by default: this one is to be clicked.
		control->set_mouse_filter( Control::MOUSE_FILTER_STOP );
		control->connect( "gui_input", Callable( this, "on_gui_input" ) );
	}
}

void CbClick::on_gui_input( const Ref<InputEvent>& event )
{
	Ref<InputEventMouseButton> click = event;
	if ( click.is_null() || click->is_pressed() == false || click->get_button_index() != MOUSE_BUTTON_LEFT )
	{
		return;
	}
	// Several under one Control: the first whose conditions hold takes the click, so one that sets a
	// value does not make the next one's condition true in the same click.
	static uint64_t takenEvent = 0;
	if ( takenEvent == event->get_instance_id() )
	{
		return;
	}
	CinderboxClient* client = FindClient( this, m_client );
	if ( client == nullptr || client->has_local_player() == false )
	{
		return;
	}
	const int64_t subject = SubjectOf( this, client );
	const Dictionary names = RowNames( this );
	if ( client->CheckWith( subject, m_conditions, names ) == false )
	{
		return;
	}
	takenEvent = event->get_instance_id();

	// What it asks of the slots first (it reads the values as they are), then what it sets.
	const int64_t here = names.has( "slot.number" ) ? int64_t( double( names["slot.number"] ) ) - 1 : -1;
	if ( m_intent == INTENT_SELECT && here >= 0 )
	{
		client->send_intent( int64_t( SlotIntent::Select ), here, 0 );
	}
	else if ( m_intent == INTENT_DROP && here >= 0 )
	{
		client->send_intent( int64_t( SlotIntent::Drop ), here, 0 );
	}
	else if ( m_intent == INTENT_MOVE_HERE && here >= 0 )
	{
		Variant from = client->EvaluateWith( subject, m_from, names );
		int64_t slot = from.get_type() == Variant::NIL ? -1 : int64_t( double( from ) ) - 1;
		if ( slot >= 0 && slot != here )
		{
			client->send_intent( int64_t( SlotIntent::Move ), slot, here );
		}
	}
	// A mod's intent, with its two numbers (as the row reads them; 0 for none).
	if ( m_modIntent.strip_edges().is_empty() == false )
	{
		auto number = [&]( const String& expression ) -> int64_t {
			if ( expression.strip_edges().is_empty() )
			{
				return 0;
			}
			Variant value = expression.strip_edges().is_valid_float() ? Variant( expression.to_float() ) : client->EvaluateWith( subject, expression, names );
			return value.get_type() == Variant::NIL ? 0 : std::clamp<int64_t>( int64_t( std::llround( double( value ) ) ), 0, 255 );
		};
		client->send_mod_intent( m_modIntent, number( m_intentA ), number( m_intentB ) );
	}
	for ( const String& set : m_sets )
	{
		String name, expression;
		if ( SplitSet( set, name, expression ) == false )
		{
			continue;
		}
		if ( expression.is_valid_float() )
		{
			client->set_local_value( name, expression.to_float() );
			continue;
		}
		Variant value = client->EvaluateWith( subject, expression, names );
		client->set_local_value( name, value.get_type() == Variant::NIL ? 0.0 : double( value ) );
	}
}

// --- CbDrag ----------------------------------------------------------------------------------------

void CbDrag::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_inside", "value" ), &CbDrag::set_inside );
	ClassDB::bind_method( D_METHOD( "get_inside" ), &CbDrag::get_inside );
	ADD_PROPERTY( PropertyInfo( Variant::NODE_PATH, "inside", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Control" ), "set_inside", "get_inside" );
	ClassDB::bind_method( D_METHOD( "drag_data", "at" ), &CbDrag::drag_data );
	ClassDB::bind_method( D_METHOD( "can_drop", "at", "data" ), &CbDrag::can_drop );
	ClassDB::bind_method( D_METHOD( "drop", "at", "data" ), &CbDrag::drop );
}

PackedStringArray CbDrag::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( Object::cast_to<Control>( get_parent() ) == nullptr )
	{
		warnings.push_back( "Put it under a Control in a CbList of slots: that is what is dragged, and dropped on." );
	}
	return warnings;
}

void CbDrag::_ready()
{
	if ( InGame() == false )
	{
		return;
	}
	if ( auto* control = Object::cast_to<Control>( get_parent() ) )
	{
		control->set_mouse_filter( Control::MOUSE_FILTER_STOP );
		control->set_drag_forwarding( Callable( this, "drag_data" ), Callable( this, "can_drop" ), Callable( this, "drop" ) );
	}
}

int64_t CbDrag::Slot() const
{
	// (A container's slot is named so to the slots' intents: kContainerSlotBit and its index.)
	const Dictionary names = RowNames( this );
	int64_t slot = names.has( "slot.number" ) ? int64_t( double( names["slot.number"] ) ) - 1 : -1;
	return slot >= 0 && names.has( "slot.container" ) ? slot | int64_t( kContainerSlotBit ) : slot;
}

Variant CbDrag::drag_data( const Vector2& )
{
	CinderboxClient* client = FindClient( this, m_client );
	auto* row = Object::cast_to<Control>( get_parent() );
	const Dictionary names = RowNames( this );
	const int64_t slot = Slot();
	if ( client == nullptr || row == nullptr || client->has_local_player() == false || slot < 0 || names.get( "slot.empty", 1 ) != Variant( 0 ) )
	{
		return Variant();
	}
	// What follows the cursor: a copy of the slot, a little see-through.
	if ( auto* copy = Object::cast_to<Control>( row->duplicate() ) )
	{
		copy->set_modulate( Color( 1, 1, 1, 0.75f ) );
		copy->set_size( row->get_size() );
		copy->set_mouse_filter( Control::MOUSE_FILTER_IGNORE );
		auto* holder = memnew( Control );
		holder->add_child( copy );
		copy->set_position( -row->get_size() * 0.5f );
		row->set_drag_preview( holder );
	}
	m_dragging = true;
	m_draggedSlot = slot;
	Dictionary data;
	data["cb_slot"] = slot;
	data["cb_half"] = Input::get_singleton()->is_key_pressed( KEY_SHIFT );
	return data;
}

bool CbDrag::can_drop( const Vector2&, const Variant& data )
{
	Dictionary d = data;
	return data.get_type() == Variant::DICTIONARY && d.has( "cb_slot" ) && Slot() >= 0;
}

void CbDrag::drop( const Vector2&, const Variant& data )
{
	CinderboxClient* client = FindClient( this, m_client );
	Dictionary d = data;
	const int64_t from = int64_t( d.get( "cb_slot", -1 ) );
	const int64_t here = Slot();
	if ( client == nullptr || from < 0 || here < 0 || from == here )
	{
		return;
	}
	bool half = bool( d.get( "cb_half", false ) );
	client->send_intent( int64_t( half ? SlotIntent::Split : SlotIntent::Move ), from, here );
}

void CbDrag::_notification( int what )
{
	if ( what != NOTIFICATION_DRAG_END || m_dragging == false )
	{
		return;
	}
	m_dragging = false;
	// Let go nowhere that takes it: outside the screen it belongs to, it is thrown out.
	Viewport* viewport = get_viewport();
	// (A row is a copy in a list, maybe in a grid's line: `inside` is also found by its name, as an
	// ancestor or an ancestor's child.)
	Control* inside = m_inside.is_empty() ? nullptr : Object::cast_to<Control>( get_node_or_null( m_inside ) );
	const String name = m_inside.get_name_count() > 0 ? String( m_inside.get_name( m_inside.get_name_count() - 1 ) ) : String();
	for ( Node* up = get_parent(); inside == nullptr && up != nullptr && name.is_empty() == false; up = up->get_parent() )
	{
		inside = String( up->get_name() ) == name ? Object::cast_to<Control>( up ) : Object::cast_to<Control>( up->get_node_or_null( NodePath( name ) ) );
	}
	CinderboxClient* client = FindClient( this, m_client );
	if ( viewport == nullptr || inside == nullptr || client == nullptr || viewport->gui_is_drag_successful() || m_draggedSlot < 0 )
	{
		return;
	}
	if ( inside->get_global_rect().has_point( inside->get_global_mouse_position() ) == false )
	{
		client->send_intent( int64_t( SlotIntent::Drop ), m_draggedSlot, 0 );
	}
}

// --- CbItemIcon ------------------------------------------------------------------------------------

CbItemIcon::CbItemIcon()
{
	set_expand_mode( EXPAND_IGNORE_SIZE );
	set_stretch_mode( STRETCH_KEEP_ASPECT_CENTERED );
	set_mouse_filter( MOUSE_FILTER_IGNORE );
}

void CbItemIcon::_process( double )
{
	godot_prof::Timed timed( godot_prof::Icons );
	if ( InGame() == false )
	{
		return;
	}
	CinderboxClient* client = FindClient( this, m_client );
	int64_t item = client != nullptr ? SubjectOf( this, client ) : 0;
	// (A row of a list of slots is about the slot's item; outside one, the subject is a player.)
	set_texture( client != nullptr && item != 0 ? client->get_item_icon( item ) : Ref<Texture2D>() );
}

} // namespace cb::gd
