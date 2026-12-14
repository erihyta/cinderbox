#include "cinderbox_client_parts.h"
#include "cinderbox_map_nodes.h"
#include "frame_prof.h"

namespace cb::gd
{


CinderboxClient::CinderboxClient() = default;

CinderboxClient::~CinderboxClient()
{
	// (The persons out of the tree, M305.3: nothing else frees them.)
	for ( const auto& [visual, id] : m_nodes )
	{
		auto* person = Object::cast_to<CbPerson>( ObjectDB::get_instance( id ) );
		if ( person != nullptr && person->get_parent() == nullptr && person->is_queued_for_deletion() == false )
		{
			memdelete( person );
		}
	}
}

void CinderboxClient::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_source", "source" ), &CinderboxClient::set_source );
	ClassDB::bind_method( D_METHOD( "open_view", "path" ), &CinderboxClient::open_view );
	ClassDB::bind_method( D_METHOD( "stop" ), &CinderboxClient::stop );
	ClassDB::bind_method( D_METHOD( "is_running" ), &CinderboxClient::is_running );
	ClassDB::bind_method( D_METHOD( "control", "name", "value" ), &CinderboxClient::control );
	ClassDB::bind_method( D_METHOD( "takes_input" ), &CinderboxClient::takes_input );
	ClassDB::bind_method( D_METHOD( "has_first_person" ), &CinderboxClient::has_first_person );
	ClassDB::bind_method( D_METHOD( "get_view_scale" ), &CinderboxClient::get_view_scale );
	ClassDB::bind_method( D_METHOD( "send_intent", "kind", "a", "b" ), &CinderboxClient::send_intent );
	ClassDB::bind_method( D_METHOD( "set_local_value", "name", "value" ), &CinderboxClient::set_local_value );
	ClassDB::bind_method( D_METHOD( "get_local_value", "name" ), &CinderboxClient::get_local_value );
	ClassDB::bind_method( D_METHOD( "want_cursor", "who", "wanted" ), &CinderboxClient::want_cursor );
	ClassDB::bind_method( D_METHOD( "send_text", "channel", "text" ), &CinderboxClient::send_text );
	ClassDB::bind_method( D_METHOD( "want_typing", "who", "typing" ), &CinderboxClient::want_typing );
	ClassDB::bind_method( D_METHOD( "is_typing" ), &CinderboxClient::is_typing );
	ClassDB::bind_method( D_METHOD( "wants_cursor" ), &CinderboxClient::wants_cursor );
	ClassDB::bind_method( D_METHOD( "takes_pointer" ), &CinderboxClient::takes_pointer );
	ClassDB::bind_method( D_METHOD( "takes_wheel" ), &CinderboxClient::takes_wheel );
	ClassDB::bind_method( D_METHOD( "add_pointer", "radians" ), &CinderboxClient::add_pointer );
	ClassDB::bind_method( D_METHOD( "add_wheel", "notches" ), &CinderboxClient::add_wheel );
	ClassDB::bind_method( D_METHOD( "get_slot_count", "player" ), &CinderboxClient::get_slot_count );
	ClassDB::bind_method( D_METHOD( "get_rows", "list" ), &CinderboxClient::get_rows );
	ClassDB::bind_method( D_METHOD( "get_selected_slot", "player" ), &CinderboxClient::get_selected_slot );
	ClassDB::bind_method( D_METHOD( "get_slot_item", "player", "slot" ), &CinderboxClient::get_slot_item );
	ClassDB::bind_method( D_METHOD( "get_item_count", "item" ), &CinderboxClient::get_item_count );
	ClassDB::bind_method( D_METHOD( "get_open_container", "player" ), &CinderboxClient::get_open_container );
	ClassDB::bind_method( D_METHOD( "send_mod_intent", "name", "a", "b" ), &CinderboxClient::send_mod_intent );
	ClassDB::bind_method( D_METHOD( "get_containers" ), &CinderboxClient::get_containers );
	ClassDB::bind_method( D_METHOD( "get_item_icon", "item" ), &CinderboxClient::get_item_icon );
	ClassDB::bind_method( D_METHOD( "set_input", "move", "camera_yaw", "camera_pitch", "jump", "sprint", "use", "actions", "view", "slot_keys" ),
						  &CinderboxClient::set_input, DEFVAL( 0 ), DEFVAL( 0 ) );
	ClassDB::bind_method( D_METHOD( "get_actions" ), &CinderboxClient::get_actions );
	ClassDB::bind_method( D_METHOD( "get_mod_names" ), &CinderboxClient::get_mod_names );
	ClassDB::bind_method( D_METHOD( "get_field", "net_id", "name" ), &CinderboxClient::get_field );
	ClassDB::bind_method( D_METHOD( "get_local_field", "name" ), &CinderboxClient::get_local_field );
	ClassDB::bind_method( D_METHOD( "check_conditions", "net_id", "conditions" ), &CinderboxClient::check_conditions );
	ClassDB::bind_method( D_METHOD( "check_local_conditions", "conditions" ), &CinderboxClient::check_local_conditions );
	ClassDB::bind_method( D_METHOD( "evaluate", "net_id", "expression" ), &CinderboxClient::evaluate );
	ClassDB::bind_method( D_METHOD( "evaluate_local", "expression" ), &CinderboxClient::evaluate_local );
	ClassDB::bind_method( D_METHOD( "format_local_fields", "format" ), &CinderboxClient::format_local_fields );
	ClassDB::bind_method( D_METHOD( "get_local_net_id" ), &CinderboxClient::get_local_net_id );
	ClassDB::bind_method( D_METHOD( "is_local_player_dead" ), &CinderboxClient::is_local_player_dead );
	ClassDB::bind_method( D_METHOD( "get_tick_time" ), &CinderboxClient::get_tick_time );
	ClassDB::bind_method( D_METHOD( "get_tick_rate" ), &CinderboxClient::get_tick_rate );
	ClassDB::bind_method( D_METHOD( "get_camera_target" ), &CinderboxClient::get_camera_target );
	ClassDB::bind_method( D_METHOD( "get_view_position", "view", "camera" ), &CinderboxClient::get_view_position );
	ClassDB::bind_method( D_METHOD( "set_first_person", "value" ), &CinderboxClient::set_first_person );
	ClassDB::bind_method( D_METHOD( "get_first_person" ), &CinderboxClient::get_first_person );
	ClassDB::bind_method( D_METHOD( "place_view_items", "camera", "delta" ), &CinderboxClient::place_view_items );
	ClassDB::bind_method( D_METHOD( "get_view_layer" ), &CinderboxClient::get_view_layer );
	ClassDB::bind_method( D_METHOD( "get_view_fov" ), &CinderboxClient::get_view_fov );
	ClassDB::bind_method( D_METHOD( "get_animations_caught_up" ), &CinderboxClient::get_animations_caught_up );
	ClassDB::bind_method( D_METHOD( "get_local_animation" ), &CinderboxClient::get_local_animation );
	ClassDB::bind_method( D_METHOD( "get_drawn_clips", "net_id" ), &CinderboxClient::get_drawn_clips );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "first_person", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE ), "set_first_person",
				  "get_first_person" );
	ClassDB::bind_method( D_METHOD( "get_camera_distance", "target", "direction", "max_distance", "radius" ),
						  &CinderboxClient::get_camera_distance );
	ClassDB::bind_method( D_METHOD( "get_bone_position", "net_id", "bone" ), &CinderboxClient::get_bone_position );
	ClassDB::bind_method( D_METHOD( "get_kind", "net_id" ), &CinderboxClient::get_kind );
	ClassDB::bind_method( D_METHOD( "get_entity_template_name", "net_id" ), &CinderboxClient::get_entity_template_name );
	ClassDB::bind_method( D_METHOD( "get_entity_node", "net_id" ), &CinderboxClient::get_entity_node );
	ClassDB::bind_method( D_METHOD( "get_players" ), &CinderboxClient::get_players );
	ClassDB::bind_method( D_METHOD( "add_item", "kind", "config" ), &CinderboxClient::add_item );
	ClassDB::bind_method( D_METHOD( "get_items", "kind", "holder" ), &CinderboxClient::get_items );
	ClassDB::bind_method( D_METHOD( "get_entity_name", "net_id" ), &CinderboxClient::get_entity_name );
	ClassDB::bind_method( D_METHOD( "get_player_name", "net_id" ), &CinderboxClient::get_player_name );
	ClassDB::bind_method( D_METHOD( "format_fields", "net_id", "format" ), &CinderboxClient::format_fields );
	ClassDB::bind_method( D_METHOD( "get_required_items" ), &CinderboxClient::get_required_items );
	ClassDB::bind_method( D_METHOD( "get_character" ), &CinderboxClient::get_character );
	ClassDB::bind_method( D_METHOD( "use_characters" ), &CinderboxClient::use_characters );
	ClassDB::bind_method( D_METHOD( "rebuild_nodes" ), &CinderboxClient::rebuild_nodes );
	ClassDB::bind_method( D_METHOD( "add_world_scene", "scene" ), &CinderboxClient::add_world_scene );
	ClassDB::bind_method( D_METHOD( "clear_world_scenes" ), &CinderboxClient::clear_world_scenes );
	ClassDB::bind_method( D_METHOD( "get_director" ), &CinderboxClient::get_director );
	ClassDB::bind_method( D_METHOD( "get_stats" ), &CinderboxClient::get_stats );
	ClassDB::bind_method( D_METHOD( "get_frame_times" ), &CinderboxClient::get_frame_times );
	ClassDB::bind_method( D_METHOD( "reset_frame_times" ), &CinderboxClient::reset_frame_times );
	ClassDB::bind_method( D_METHOD( "get_source_state" ), &CinderboxClient::get_source_state );
	ClassDB::bind_method( D_METHOD( "has_local_player" ), &CinderboxClient::has_local_player );
	ClassDB::bind_method( D_METHOD( "get_local_player_position" ), &CinderboxClient::get_local_player_position );
	ClassDB::bind_method( D_METHOD( "get_visual_node", "visual_id" ), &CinderboxClient::get_visual_node );

	ClassDB::bind_method( D_METHOD( "set_map_dir", "dir" ), &CinderboxClient::set_map_dir );
	ClassDB::bind_method( D_METHOD( "get_map_dir" ), &CinderboxClient::get_map_dir );
	ClassDB::bind_method( D_METHOD( "get_map_name" ), &CinderboxClient::get_map_name );
	ClassDB::bind_method( D_METHOD( "set_prefab_dir", "dir" ), &CinderboxClient::set_prefab_dir );
	ClassDB::bind_method( D_METHOD( "get_prefab_dir" ), &CinderboxClient::get_prefab_dir );

	ADD_PROPERTY( PropertyInfo( Variant::STRING, "prefab_dir", PROPERTY_HINT_DIR ), "set_prefab_dir", "get_prefab_dir" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "map_dir", PROPERTY_HINT_DIR ), "set_map_dir", "get_map_dir" );

	// visual_id is stable for the whole life of a visual (including its destroy effect).
	ADD_SIGNAL( MethodInfo( "visual_spawned", PropertyInfo( Variant::INT, "visual_id" ), PropertyInfo( Variant::INT, "net_id" ),
							PropertyInfo( Variant::STRING, "kind" ), PropertyInfo( Variant::OBJECT, "node" ),
							PropertyInfo( Variant::VECTOR3, "position" ), PropertyInfo( Variant::BOOL, "with_effect" ),
							PropertyInfo( Variant::STRING, "template_name" ) ) );
	ADD_SIGNAL( MethodInfo( "visual_destroying", PropertyInfo( Variant::INT, "visual_id" ), PropertyInfo( Variant::INT, "net_id" ),
							PropertyInfo( Variant::STRING, "kind" ), PropertyInfo( Variant::VECTOR3, "position" ),
							PropertyInfo( Variant::STRING, "template_name" ) ) );
	ADD_SIGNAL( MethodInfo( "visual_removed", PropertyInfo( Variant::INT, "visual_id" ) ) );
	ADD_SIGNAL( MethodInfo( "text_received", PropertyInfo( Variant::STRING, "channel" ), PropertyInfo( Variant::STRING, "from" ),
							PropertyInfo( Variant::STRING, "text" ) ) );
	ADD_SIGNAL( MethodInfo( "player_jumped", PropertyInfo( Variant::INT, "net_id" ), PropertyInfo( Variant::VECTOR3, "position" ),
							PropertyInfo( Variant::BOOL, "is_local" ) ) );
	ADD_SIGNAL( MethodInfo( "player_landed", PropertyInfo( Variant::INT, "net_id" ), PropertyInfo( Variant::VECTOR3, "position" ),
							PropertyInfo( Variant::BOOL, "is_local" ) ) );
	ADD_SIGNAL( MethodInfo( "footstep", PropertyInfo( Variant::INT, "net_id" ), PropertyInfo( Variant::VECTOR3, "position" ),
							PropertyInfo( Variant::BOOL, "is_local" ) ) );
	// strength is the approach speed in m/s, so an effect can be chosen by how hard the hit was.
	ADD_SIGNAL( MethodInfo( "impact", PropertyInfo( Variant::INT, "net_id" ), PropertyInfo( Variant::VECTOR3, "position" ),
							PropertyInfo( Variant::FLOAT, "strength" ), PropertyInfo( Variant::STRING, "kind" ),
							PropertyInfo( Variant::STRING, "template_name" ) ) );
	ADD_SIGNAL( MethodInfo( "source_state_changed", PropertyInfo( Variant::STRING, "state" ) ) );
	// The server's mods changed (a first join, or a different server): actions and fields to rebind.
	ADD_SIGNAL( MethodInfo( "schema_changed" ) );
	ADD_SIGNAL( MethodInfo( "map_shown", PropertyInfo( Variant::OBJECT, "map", PROPERTY_HINT_NODE_TYPE, "Node3D" ) ) );
	// A server mod announced something. a is who it is about, b the other entity (0 if none).
	ADD_SIGNAL( MethodInfo( "mod_event", PropertyInfo( Variant::STRING, "name" ), PropertyInfo( Variant::INT, "net_id_a" ),
							PropertyInfo( Variant::INT, "net_id_b" ), PropertyInfo( Variant::INT, "value" ),
							PropertyInfo( Variant::VECTOR3, "position" ), PropertyInfo( Variant::VECTOR3, "vector" ) ) );
	// The local player just pressed a mod action; on a live connection, before the server answered.
	ADD_SIGNAL( MethodInfo( "action_pressed", PropertyInfo( Variant::STRING, "name" ) ) );
	// Someone joined, left or was renamed.
	ADD_SIGNAL( MethodInfo( "names_changed" ) );
}

void CinderboxClient::EnsureAnimations()
{
	if ( m_animSet )
	{
		return;
	}
	m_animSet = anim::AnimSet::CreateProcedural();
}

void CinderboxClient::Open( std::unique_ptr<present::ViewSource> source )
{
	m_source.reset();
	EnsureAnimations();
	if ( !m_mirror )
	{
		m_mirror = std::make_unique<present::Mirror>( m_animSet );
	}
	m_frame = present::ViewFrame();
	m_haveFrame = false;
	m_lastActions = 0;
	m_sourceCount += 1;
	m_source = std::move( source );
}

void CinderboxClient::set_source( const Variant& source )
{
	if ( Engine::get_singleton()->is_editor_hint() )
	{
		return;
	}
	if ( source.get_validated_object() == nullptr )
	{
		UtilityFunctions::push_warning( "Cinderbox: set_source needs an object (see object_source.h); use stop() to drop one" );
		return;
	}
	Open( std::make_unique<ObjectSource>( source ) );
}

void CinderboxClient::open_view( const String& path )
{
	if ( Engine::get_singleton()->is_editor_hint() )
	{
		return;
	}
	Open( std::make_unique<present::ViewFileSource>( ToStd( ProjectSettings::get_singleton()->globalize_path( path ) ) ) );
}

void CinderboxClient::stop()
{
	m_source.reset();
}

bool CinderboxClient::is_running() const
{
	return m_source != nullptr;
}

void CinderboxClient::control( const String& name, double value )
{
	if ( m_source )
	{
		m_source->Control( ToStd( name ), value );
	}
}

bool CinderboxClient::has_first_person() const
{
	const std::vector<CharacterInfo>& characters = m_frame.schema.characters;
	if ( m_mirror )
	{
		// A prop a player drives has no eyes to look out of.
		flecs::entity mine = m_mirror->VisualOf( m_frame.frame.localNetId );
		if ( mine.is_valid() && mine.get<present::Visual>().kind != present::VisualKind::Player )
		{
			return false;
		}
	}
	const uint8_t local = m_mirror ? m_mirror->LocalCharacter() : uint8_t( 0 );
	return characters.empty() || characters[local < characters.size() ? local : 0].firstPerson;
}

double CinderboxClient::get_view_scale() const
{
	const float usual = mover::FeetBelowCenter( kDefaultCapsuleRadius, kDefaultCapsuleHalfHeight ) + kDefaultCapsuleHalfHeight + kDefaultCapsuleRadius;
	flecs::entity mine = m_mirror ? m_mirror->VisualOf( m_frame.frame.localNetId ) : flecs::entity();
	if ( mine.is_valid() == false )
	{
		return 1.0;
	}
	const present::Visual& v = mine.get<present::Visual>();
	float height = usual;
	if ( v.kind == present::VisualKind::Player )
	{
		const std::vector<CharacterInfo>& characters = m_frame.schema.characters;
		if ( v.character < characters.size() )
		{
			const CharacterInfo& c = characters[v.character];
			height = mover::FeetBelowCenter( c.radius, c.halfHeight ) + c.halfHeight + c.radius;
		}
	}
	else
	{
		switch ( v.shape )
		{
			case ShapeKind::Sphere:
				height = 2.0f * v.halfExtents.x;
				break;
			case ShapeKind::Capsule:
				height = 2.0f * ( v.halfExtents.x + v.halfExtents.y );
				break;
			default:
				height = 2.0f * v.halfExtents.y;
				break;
		}
	}
	return double( std::clamp( height / usual, 0.5f, 4.0f ) );
}

bool CinderboxClient::takes_input() const
{
	return m_source != nullptr && m_source->TakesInput();
}

void CinderboxClient::_exit_tree()
{
	m_source.reset();
}

void CinderboxClient::_enter_tree()
{
	// HUD nodes (CbFieldLabel) find the client through this group.
	add_to_group( "cinderbox_client" );
}

void CinderboxClient::set_local_value( const String& name, double value )
{
	std::string key = ToStd( name.strip_edges() );
	if ( key.rfind( "ui.", 0 ) == 0 && key.size() > 3 && key.size() <= 64 && ( m_localValues.count( key ) != 0 || m_localValues.size() < 256 ) )
	{
		m_localValues[key] = value;
	}
}

double CinderboxClient::get_local_value( const String& name ) const
{
	auto found = m_localValues.find( ToStd( name.strip_edges() ) );
	return found != m_localValues.end() ? found->second : 0.0;
}

void CinderboxClient::want_cursor( int64_t who, bool wanted )
{
	auto found = std::find( m_cursorWanters.begin(), m_cursorWanters.end(), who );
	if ( wanted && found == m_cursorWanters.end() )
	{
		m_cursorWanters.push_back( who );
	}
	else if ( wanted == false && found != m_cursorWanters.end() )
	{
		m_cursorWanters.erase( found );
	}
}

void CinderboxClient::send_text( const String& channel, const String& text )
{
	if ( m_source != nullptr && channel.strip_edges().is_empty() == false && text.strip_edges().is_empty() == false )
	{
		m_source->SendText( ToStd( channel.strip_edges() ), ToStd( text ) );
	}
}

void CinderboxClient::want_typing( int64_t who, bool typing )
{
	auto found = std::find( m_typers.begin(), m_typers.end(), who );
	if ( typing && found == m_typers.end() )
	{
		m_typers.push_back( who );
	}
	else if ( typing == false && found != m_typers.end() )
	{
		m_typers.erase( found );
	}
}

bool CinderboxClient::is_typing() const
{
	for ( int64_t who : m_typers )
	{
		if ( ObjectDB::get_instance( ObjectID( uint64_t( who ) ) ) != nullptr )
		{
			return true;
		}
	}
	return false;
}

void CinderboxClient::TakeTexts()
{
	if ( m_frame.textCount < m_textsSeen )
	{
		m_textsSeen = 0; // another source
	}
	uint64_t fresh = std::min<uint64_t>( m_frame.textCount - m_textsSeen, m_frame.texts.size() );
	m_textsSeen = m_frame.textCount;
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	for ( size_t i = m_frame.texts.size() - size_t( fresh ); i < m_frame.texts.size(); ++i )
	{
		const present::ViewText& t = m_frame.texts[i];
		ShownText shown;
		shown.serial = ++m_textSerial;
		shown.at = now;
		shown.channel = String::utf8( t.channel.c_str() );
		shown.from = t.from < kMaxPlayers ? String::utf8( m_frame.names[t.from].c_str() ) : String();
		shown.text = String::utf8( t.text.c_str() );
		m_texts.push_back( shown );
		if ( m_texts.size() > 100 )
		{
			m_texts.pop_front();
		}
		emit_signal( "text_received", shown.channel, shown.from, shown.text );
	}
}

bool CinderboxClient::takes_pointer() const
{
	return m_frame.localClock.takesPointer;
}

bool CinderboxClient::takes_wheel() const
{
	return m_frame.localClock.takesWheel;
}

void CinderboxClient::add_pointer( const Vector2& radians )
{
	const double units = 65536.0 / ( 2.0 * detmath::kPi );
	m_pointerX = std::clamp( m_pointerX + double( radians.x ) * units, -32767.0, 32767.0 );
	m_pointerY = std::clamp( m_pointerY + double( radians.y ) * units, -32767.0, 32767.0 );
}

void CinderboxClient::add_wheel( int64_t notches )
{
	m_wheel = int( std::clamp<int64_t>( m_wheel + notches, -127, 127 ) );
}

bool CinderboxClient::wants_cursor() const
{
	// (A screen that was freed without saying so no longer asks.)
	for ( int64_t who : m_cursorWanters )
	{
		if ( ObjectDB::get_instance( ObjectID( uint64_t( who ) ) ) != nullptr )
		{
			return true;
		}
	}
	return false;
}

Array CinderboxClient::get_rows( const String& list ) const
{
	Array out;
	const CharString name = list.utf8();
	const auto it = m_frame.rows.find( std::string( name.get_data(), size_t( name.length() ) ) );
	if ( it == m_frame.rows.end() )
	{
		return out;
	}
	for ( const present::ViewFrame::Row& row : it->second )
	{
		Dictionary fields;
		for ( const auto& [field, value] : row )
		{
			const String words = String::utf8( value.c_str() );
			fields[String::utf8( field.c_str() )] = words.is_valid_float() ? Variant( words.to_float() ) : Variant( words );
		}
		out.push_back( fields );
	}
	return out;
}

int64_t CinderboxClient::get_slot_count( int64_t player ) const
{
	flecs::entity ve = m_mirror ? m_mirror->VisualOf( uint32_t( player ) ) : flecs::entity();
	return ve.is_valid() ? int64_t( ve.get<present::Visual>().slotCount ) : 0;
}

int64_t CinderboxClient::get_open_container( int64_t player ) const
{
	flecs::entity ve = m_mirror ? m_mirror->VisualOf( uint32_t( player ) ) : flecs::entity();
	return ve.is_valid() ? int64_t( ve.get<present::Visual>().container ) : 0;
}

PackedInt64Array CinderboxClient::get_containers() const
{
	PackedInt64Array out;
	if ( !m_mirror )
	{
		return out;
	}
	m_mirror->ForEach( [&]( uint64_t, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim*,
							const present::RagdollAnim* ) {
		// (A player's and an item's slotCount say other things.)
		if ( v.kind != present::VisualKind::Player && v.kind != present::VisualKind::Item && v.slotCount > 0 )
		{
			out.push_back( int64_t( v.netId ) );
		}
	} );
	return out;
}

int64_t CinderboxClient::get_selected_slot( int64_t player ) const
{
	flecs::entity ve = m_mirror ? m_mirror->VisualOf( uint32_t( player ) ) : flecs::entity();
	uint8_t selected = ve.is_valid() ? ve.get<present::Visual>().slotIndex : kNoSlot;
	return ve.is_valid() && selected < ve.get<present::Visual>().slotCount ? int64_t( selected ) : -1;
}

const std::vector<CinderboxClient::HeldRef>* CinderboxClient::HeldOf( int64_t holder ) const
{
	if ( !m_mirror )
	{
		return nullptr;
	}
	if ( m_heldIndexFrame != m_mirrorFrames )
	{
		m_heldIndexFrame = m_mirrorFrames;
		for ( auto& [who, items] : m_heldIndex )
		{
			items.clear();
		}
		m_mirror->ForEach( [&]( uint64_t, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim*,
								const present::RagdollAnim* ) {
			if ( v.kind == present::VisualKind::Item && v.holder != 0 )
			{
				m_heldIndex[int64_t( v.holder )].push_back( { int64_t( v.netId ), int( v.itemKind ), int( v.slotIndex ) } );
			}
		} );
	}
	auto found = m_heldIndex.find( holder );
	return found != m_heldIndex.end() ? &found->second : nullptr;
}

int64_t CinderboxClient::get_slot_item( int64_t player, int64_t slot ) const
{
	int64_t found = 0;
	if ( !m_mirror || player == 0 || slot < 0 || slot >= kMaxSlots )
	{
		return 0;
	}
	if ( const std::vector<HeldRef>* held = HeldOf( player ) )
	{
		for ( const HeldRef& item : *held )
		{
			found = int64_t( item.slotIndex ) == slot ? item.netId : found;
		}
	}
	return found;
}

bool CinderboxClient::send_mod_intent( const String& name, int64_t a, int64_t b )
{
	int index = m_frame.schema.FindIntent( ToStd( name.strip_edges() ) );
	if ( index < 0 )
	{
		return false;
	}
	send_intent( int64_t( kFirstModIntent ) + index, a, b );
	return true;
}

int64_t CinderboxClient::get_item_count( int64_t item ) const
{
	flecs::entity ve = m_mirror && item != 0 ? m_mirror->VisualOf( uint32_t( item ) ) : flecs::entity();
	return ve.is_valid() ? std::max<int64_t>( 1, int64_t( ve.get<present::Visual>().slotCount ) ) : 0;
}

void CinderboxClient::send_intent( int64_t kind, int64_t a, int64_t b )
{
	// The slots' own, or one a mod declares (kFirstModIntent + its place in the schema).
	bool known = ( kind >= 1 && kind <= int64_t( kLastSlotIntent ) ) ||
				 ( kind >= int64_t( kFirstModIntent ) && size_t( kind - kFirstModIntent ) < m_frame.schema.intents.size() );
	if ( known && a >= 0 && a <= 255 && b >= 0 && b <= 255 && m_intents.size() < 16 )
	{
		m_intents.push_back( { uint8_t( kind ), uint8_t( a ), uint8_t( b ) } );
	}
}

void CinderboxClient::set_input( const Vector2& move, double camera_yaw, double camera_pitch, bool jump, bool sprint,
								 bool use, int64_t actions, int64_t view, int64_t slot_keys )
{
	if ( takes_input() == false )
	{
		return;
	}
	// Godot's camera yaw: 0 looks down -Z. The simulation's: 0 looks down +Z, positive turns left
	// (toward +X). A Godot camera with rotation.y = r looks along (-sin r, 0, -cos r), which is
	// the simulation's yaw r + pi.
	PlayerInput in;
	in.moveRight = int8_t( std::clamp( int( std::lround( move.x * 127.0 ) ), -127, 127 ) );
	in.moveForward = int8_t( std::clamp( int( std::lround( move.y * 127.0 ) ), -127, 127 ) );
	in.cameraYaw = detmath::RadiansToYaw( float( camera_yaw ) + detmath::kPi );
	in.buttons = uint8_t( ( jump ? BtnJump : 0 ) | ( sprint ? BtnSprint : 0 ) | ( use ? BtnUse : 0 ) );
	// Pitch: a positive Godot rotation.x looks up, which is the simulation's convention too.
	double pitchTurns = std::clamp( camera_pitch / ( 2.0 * detmath::kPi ), -0.24, 0.24 );
	in.cameraPitch = int16_t( std::clamp( int( std::lround( pitchTurns * 65536.0 ) ), -int( kMaxCameraPitch ), int( kMaxCameraPitch ) ) );
	in.actions = ActionBits( actions );
	in.slotKeys = uint16_t( slot_keys & 0xFFFF );
	in.view = view >= 0 && view < int64_t( kViewModes ) ? uint8_t( view ) : uint8_t( 0 );
	if ( ViewMode( in.view ) == ViewMode::FirstPerson && has_first_person() == false )
	{
		in.view = uint8_t( ViewMode::ThirdPerson ); // (every simulation would take it so)
	}
	// The next intent, once the last one has had a tick to itself: the simulation carries one out
	// when the count changes, so two in one tick would be one.
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	if ( m_intentSeqSet == false )
	{
		// Not from 0: a player who comes back into its slot must not repeat a count it left there.
		m_intentSeqSet = true;
		m_intentSeq = uint8_t( Time::get_singleton()->get_ticks_usec() >> 8 );
	}
	if ( m_intents.empty() == false && now - m_intentAt >= 2.0 / std::max( get_tick_rate(), 10.0 ) )
	{
		m_intent[0] = m_intents.front()[0];
		m_intent[1] = m_intents.front()[1];
		m_intent[2] = m_intents.front()[2];
		m_intents.erase( m_intents.begin() );
		m_intentSeq = uint8_t( m_intentSeq + 1 );
		m_intentAt = now;
	}
	in.intent = m_intent[0];
	in.intentA = m_intent[1];
	in.intentB = m_intent[2];
	in.intentSeq = m_intentSeq;
	// What the mouse and the wheel did since the last input, while an ability takes them.
	in.pointerX = int16_t( std::lround( m_pointerX ) );
	in.pointerY = int16_t( std::lround( m_pointerY ) );
	in.wheel = int8_t( m_wheel );
	m_pointerX -= double( in.pointerX );
	m_pointerY -= double( in.pointerY );
	m_wheel = 0;
	m_source->SetInput( in );

	// Presses are announced here, before the server has seen them, so feedback does not wait.
	ActionBits pressed = in.actions & ~m_lastActions;
	m_lastActions = in.actions;
	AnnouncePresses( pressed );
	// The use button is the engine's, and a look predicts it like an action: by the name "use".
	if ( use && m_lastUse == false )
	{
		emit_signal( "action_pressed", String( "use" ) );
		if ( m_mirror )
		{
			Director()->press( String( "use" ) );
		}
	}
	else if ( use && m_mirror )
	{
		Director()->hold( String( "use" ) );
	}
	m_lastUse = use;
	// What stays down keeps predicting where a look says so (CbPrediction.while_held: automatic fire).
	if ( m_mirror )
	{
		for ( const ModAction& a : m_frame.schema.actions )
		{
			if ( ( in.actions & ~pressed ) & ( ActionBits( 1 ) << a.bit ) )
			{
				Director()->hold( String( a.name.c_str() ) );
			}
		}
	}
}

void CinderboxClient::AnnouncePresses( ActionBits pressed )
{
	for ( const ModAction& a : m_frame.schema.actions )
	{
		if ( pressed & ( ActionBits( 1 ) << a.bit ) )
		{
			emit_signal( "action_pressed", String( a.name.c_str() ) );
			// The looks' predictions (CbPrediction) say what the server will answer, and show it now.
			if ( m_mirror )
			{
				Director()->press( String( a.name.c_str() ) );
			}
		}
	}
}

String CinderboxClient::VisualScene( const std::string& visual ) const
{
	const String name = String::utf8( visual.c_str() );
	return name.contains( "." ) ? cooked_looks::KindScene( name ) : m_prefabDir.path_join( name + String( ".tscn" ) );
}

Ref<PackedScene> CinderboxClient::LoadPrefab( const char* name )
{
	auto it = m_prefabs.find( name );
	if ( it != m_prefabs.end() )
	{
		return it->second;
	}
	const String path = VisualScene( name );
	Ref<PackedScene> scene = ResourceLoader::get_singleton()->load( path, "PackedScene" );
	if ( scene.is_null() )
	{
		UtilityFunctions::push_warning( "Cinderbox: missing prefab ", path );
	}
	m_prefabs[name] = scene;
	return scene;
}

int CinderboxClient::MapLookOf( const present::Visual& v ) const
{
	if ( v.templateIndex >= m_frame.templateVisuals.size() )
	{
		return -1;
	}
	const std::string& visual = m_frame.templateVisuals[v.templateIndex];
	if ( visual.size() < 2 || visual[0] != '#' )
	{
		return -1;
	}
	const int look = std::atoi( visual.c_str() + 1 );
	return look >= 0 && size_t( look ) < m_mapLooks.size() ? look : -1;
}

Node3D* CinderboxClient::MapLookCopy( const present::Visual& v )
{
	const int look = MapLookOf( v );
	auto* source = look >= 0 ? Object::cast_to<Node3D>( ObjectDB::get_instance( m_mapLooks[size_t( look )] ) ) : nullptr;
	if ( source == nullptr )
	{
		return nullptr;
	}
	auto* copy = Object::cast_to<Node3D>( source->duplicate() );
	if ( copy != nullptr )
	{
		// Without the bodies under it (a breakable's pieces: each draws itself when it is there).
		std::vector<Node*> nested;
		std::function<void( Node* )> find = [&]( Node* n ) {
			for ( int i = 0; i < n->get_child_count(); ++i )
			{
				Node* child = n->get_child( i );
				if ( child->has_meta( "cb_look" ) )
				{
					nested.push_back( child );
				}
				else
				{
					find( child );
				}
			}
		};
		find( copy );
		for ( Node* n : nested )
		{
			n->get_parent()->remove_child( n );
			memdelete( n );
		}
		copy->set_visible( true );
		copy->set_transform( Transform3D() );
	}
	return copy;
}

void CinderboxClient::HideMapLooks()
{
	if ( m_hiddenFor == m_frame.templateVisuals )
	{
		return;
	}
	m_hiddenFor = m_frame.templateVisuals;
	std::vector<bool> used( m_mapLooks.size(), false );
	for ( size_t t = 0; t < m_frame.templateVisuals.size(); ++t )
	{
		present::Visual v;
		v.templateIndex = uint32_t( t );
		const int look = MapLookOf( v );
		if ( look >= 0 )
		{
			used[size_t( look )] = true;
		}
	}
	for ( size_t i = 0; i < m_mapLooks.size(); ++i )
	{
		if ( auto* node = Object::cast_to<Node3D>( ObjectDB::get_instance( m_mapLooks[i] ) ) )
		{
			node->set_visible( used[i] == false );
		}
	}
}

Ref<PackedScene> CinderboxClient::Prefab( const present::Visual& v )
{
	// An entity made from a map template draws as whatever the template names, so a map author
	// picks the look without touching the client.
	if ( v.templateIndex < m_frame.templateVisuals.size() )
	{
		const std::string& visual = m_frame.templateVisuals[v.templateIndex];
		if ( visual.empty() == false && visual[0] != '#' )
		{
			Ref<PackedScene> scene = LoadPrefab( visual.c_str() );
			if ( scene.is_valid() )
			{
				return scene;
			}
			// Fall through to the shape's default prefab, so a missing one is not an invisible entity.
		}
	}

	switch ( v.kind )
	{
		case present::VisualKind::Static:
			return LoadPrefab( "static_box" );
		case present::VisualKind::Player:
		{
			const ViewCharacter* character = ViewOf( v.character );
			if ( character != nullptr && character->folder.is_empty() == false )
			{
				return LoadScene( character->folder + String( "character.tscn" ) );
			}
			return LoadPrefab( "player" );
		}
		case present::VisualKind::Ragdoll:
		{
			const ViewCharacter* character = ViewOf( v.character );
			if ( character != nullptr && character->folder.is_empty() == false )
			{
				String own = character->folder + String( "ragdoll.tscn" );
				return LoadScene( ResourceLoader::get_singleton()->exists( own ) ? own : character->folder + String( "character.tscn" ) );
			}
			String path = m_prefabDir.path_join( "ragdoll.tscn" );
			return ResourceLoader::get_singleton()->exists( path ) ? LoadPrefab( "ragdoll" ) : LoadPrefab( "player" );
		}
		case present::VisualKind::Item:
		{
			// The look a mod gave this kind of item; nothing drawn without one.
			if ( v.itemKind < m_frame.schema.itemKinds.size() )
			{
				auto it = m_itemLooks.find( m_frame.schema.itemKinds[v.itemKind] );
				if ( it != m_itemLooks.end() )
				{
					return LoadScene( it->second );
				}
			}
			return Ref<PackedScene>();
		}
		case present::VisualKind::Prop:
		default:
			return LoadPrefab( v.shape == ShapeKind::Sphere ? "prop_sphere" : "prop_box" );
	}
}

void CinderboxClient::HandleEvents()
{
	const auto& visuals = m_mirror->World();
	for ( const present::Event& e : m_mirror->Events() )
	{
		m_frameTimes.events[size_t( e.type ) < 8 ? size_t( e.type ) : 7] += 1;
		Vector3 position = ToGodot( e.position );
		switch ( e.type )
		{
			case present::EventType::Spawned:
			{
				flecs::entity ve( visuals, e.visual );
				if ( ve.is_alive() == false )
				{
					break;
				}
				const present::Visual& v = ve.get<present::Visual>();
				if ( v.kind == present::VisualKind::Static && m_hideStaticBoxes && v.templateIndex == kNoTemplate )
				{
					// The map scene already draws the map's own pieces. Something static made from a
					// template (a mod's chest, a map's static entity) is not in the scene: its own look
					// draws it, as for anything else.
					break;
				}
				// (Another player's item out of sight has no node: one is made when it comes into sight;
				// one that only looks is drawn without one, M260.)
				Node3D* node = ItemOutOfSight( v ) || DrawsWithoutNode( v ) ? nullptr : CreateNode( e.visual, v );
				emit_signal( "visual_spawned", int64_t( e.visual ), int64_t( e.netId ), String( KindName( e.kind, v.slot ) ), node, position,
							 e.withEffect, TemplateName( v.templateIndex ) );
				break;
			}
			case present::EventType::Destroying:
			{
				flecs::entity ve( visuals, e.visual );
				if ( auto drawn = m_drawnItems.find( e.visual ); drawn != m_drawnItems.end() && drawn->second->Drawing() != nullptr )
				{
					drawn->second->Drawing()->SetVisible( false );
				}
				if ( ve.is_alive() && ve.get<present::Visual>().kind == present::VisualKind::Item )
				{
					// Out of the hand now, not when its destroy effect has played out: a new item may
					// take the socket this very frame.
					auto found = m_nodes.find( e.visual );
					if ( auto* node = found != m_nodes.end() ? Object::cast_to<Node3D>( ObjectDB::get_instance( found->second ) ) : nullptr )
					{
						node->set_name( "Leaving" );
						node->set_visible( false );
					}
					ItemsChanged( ve.get<present::Visual>().holder );
				}
				uint32_t templateIndex = ve.is_alive() ? ve.get<present::Visual>().templateIndex : kNoTemplate;
				const PlayerSlot slot = ve.is_alive() ? ve.get<present::Visual>().slot : kNoPlayer;
				emit_signal( "visual_destroying", int64_t( e.visual ), int64_t( e.netId ), String( KindName( e.kind, slot ) ), position,
							 TemplateName( templateIndex ) );
				break;
			}
			case present::EventType::Removed:
			{
				m_stateHashes.erase( e.visual );
				m_nodeCharacters.erase( e.visual );
				m_itemHolders.erase( e.visual );
				m_bodies.erase( e.visual );
				m_drawnItems.erase( e.visual );
				m_effects.erase( e.visual );
				if ( m_firstPersonVisual == e.visual )
				{
					m_firstPersonVisual = 0;
				}
				auto it = m_nodes.find( e.visual );
				if ( it != m_nodes.end() )
				{
					if ( auto* node = Object::cast_to<Node>( ObjectDB::get_instance( it->second ) ) )
					{
						node->set_name( "Removed" );
						node->queue_free();
					}
					m_nodes.erase( it );
				}
				emit_signal( "visual_removed", int64_t( e.visual ) );
				break;
			}
			case present::EventType::Jumped:
			case present::EventType::Landed:
			{
				bool isLocal = e.netId == m_frame.frame.localNetId;
				emit_signal( e.type == present::EventType::Jumped ? "player_jumped" : "player_landed", int64_t( e.netId ),
							 position - Vector3( 0, FeetOf( e.visual ), 0 ), isLocal );
				break;
			}
			case present::EventType::Footstep:
			{
				bool isLocal = e.netId == m_frame.frame.localNetId;
				emit_signal( "footstep", int64_t( e.netId ), position - Vector3( 0, FeetOf( e.visual ), 0 ), isLocal );
				break;
			}
			case present::EventType::Impact:
			{
				flecs::entity ve( visuals, e.visual );
				uint32_t templateIndex = ve.is_alive() ? ve.get<present::Visual>().templateIndex : kNoTemplate;
				const PlayerSlot slot = ve.is_alive() ? ve.get<present::Visual>().slot : kNoPlayer;
				emit_signal( "impact", int64_t( e.netId ), position, e.strength, String( KindName( e.kind, slot ) ),
							 TemplateName( templateIndex ) );
				break;
			}
			case present::EventType::Mod:
			{
				if ( e.modType >= m_frame.schema.events.size() )
				{
					break;
				}
				String name( m_frame.schema.events[e.modType].c_str() );
				emit_signal( "mod_event", name, int64_t( e.netId ), int64_t( e.otherNetId ), int64_t( e.value ), position,
							 ToGodot( e.vector ) );
				break;
			}
		}

		// Reactions hear the same events as cues, by name (after a spawned entity's node exists).
		std::string cue;
		uint32_t other = 0;
		Dictionary args;
		args["point"] = position;
		switch ( e.type )
		{
			case present::EventType::Spawned:
				cue = e.withEffect ? "spawned" : "";
				break;
			case present::EventType::Destroying:
				cue = "destroying";
				break;
			case present::EventType::Jumped:
			case present::EventType::Landed:
			case present::EventType::Footstep:
				cue = e.type == present::EventType::Jumped ? "jumped" : e.type == present::EventType::Landed ? "landed" : "footstep";
				args["point"] = position - Vector3( 0, FeetOf( e.visual ), 0 );
				break;
			case present::EventType::Impact:
				cue = "impact";
				other = e.otherNetId;
				args["strength"] = e.strength;
				break;
			case present::EventType::Mod:
				cue = e.modType < m_frame.schema.events.size() ? m_frame.schema.events[e.modType] : "";
				other = e.otherNetId;
				args["value"] = e.value;
				args["end"] = ToGodot( e.vector );
				break;
			default:
				break;
		}
		if ( cue.empty() == false )
		{
			Cue( cue, e.netId, other, args );
		}
	}
}

// The pose the view's arms are drawn in, in first person (see set_first_person): `models` is a copy
// of the viewer's own pose, and from the spine up it becomes a steady pose of the same animations,
// put as one piece under the camera's eye, which stands still above the feet, and turned so that it
// follows the camera; the arms are moved by the held item's view offset. The body's own pose is not
// touched.
void CinderboxClient::FirstPersonBody( uint32_t netId, uint8_t character, uint64_t visual, const AnimState* state, present::Models& models )
{
	const present::CharacterAnim& look = m_mirror->Library().Of( character );
	const anim::AnimSet& set = *look.set;
	DrawnBody* skeleton = BodyOf( visual );
	bool on = m_firstPerson && state != nullptr && skeleton != nullptr;
	if ( DrawnBody* was = BodyOf( m_firstPersonVisual ) )
	{
		if ( was != skeleton || on == false )
		{
			was->SetFirstPerson( false );
			was->SetViewArms( false );
			was->SetViewHands( true, true );
		}
	}
	m_firstPersonVisual = on ? visual : 0;
	if ( on == false )
	{
		return;
	}
	skeleton->SetFirstPerson( true );
	m_viewAimKnown = false;
	// The body draws no arms of its own: the view's are a copy (DrawnBody::SetViewPose),
	// drawn as what is held says: which hands, with what field of view, and bent onto it when it
	// floats in the view (CbItem.view_camera) and not as the pose has them.
	bool floats = false;
	// (A hand is drawn when any of what is held asks for it: the bat hides the left, a torch in
	// the left hand beside it shows it again.)
	bool hands[2] = { true, true };
	bool asked[2] = { false, false };
	m_viewFov = 0.0f;
	if ( auto holding = m_heldKinds.find( netId ); holding != m_heldKinds.end() )
	{
		Transform3D ignored;
		for ( uint16_t kind : holding->second )
		{
			floats |= ViewFrameOf( kind, ignored );
			if ( kind < m_frame.schema.itemKinds.size() )
			{
				const std::string& name = m_frame.schema.itemKinds[kind];
				auto shown = m_itemViewHands.find( name );
				asked[0] = asked[0] || shown == m_itemViewHands.end() || shown->second.first;
				asked[1] = asked[1] || shown == m_itemViewHands.end() || shown->second.second;
				hands[0] = asked[0];
				hands[1] = asked[1];
				if ( auto fov = m_itemViewFovs.find( name ); fov != m_itemViewFovs.end() )
				{
					m_viewFov = fov->second;
				}
			}
		}
	}
	skeleton->SetViewMove( Transform3D() );
	skeleton->SetViewArms( floats );
	skeleton->SetViewHands( hands[0], hands[1] );
	m_viewSpeed = state->groundSpeed;
	int head = anim::FindJoint( set, "Head" );
	int spine = anim::FindJoint( set, "Spine" );
	int chest = anim::FindJoint( set, "UpperChest" );
	int arms[2] = { anim::FindJoint( set, "LeftShoulder" ), anim::FindJoint( set, "RightShoulder" ) };
	if ( head < 0 || spine < 0 || chest < 0 || arms[0] < 0 || arms[1] < 0 || size_t( head ) >= models.size() )
	{
		return;
	}
	const auto& restModels = set.RestModels();
	auto placeOf = []( const ozz::math::Float4x4& m ) {
		float v[4];
		ozz::math::StorePtrU( m.cols[3], v );
		return b3Vec3{ v[0], v[1], v[2] };
	};
	auto between = [&]( const present::Models& from ) {
		return b3MulSV( 0.5f, b3Add( placeOf( from[size_t( arms[0] )] ), placeOf( from[size_t( arms[1] )] ) ) );
	};

	// The upper body comes from a pose of its own: the same animations, but standing still and not
	// yet aimed. What the walk and the sprint do to the body (the hips sway, lean and turn, and the
	// spine and the arms with them) would tilt what is held with every step, and the pose's aim turns
	// the carrying arm alone against that swaying chest. Here the upper body is steady and is aimed
	// as one piece, so the arms and the hands on an item are exactly as the animations have them
	// (the stance's own turn of the shoulders, the other hand's place). The hips and the legs below
	// stay the real pose's: they walk.
	int aimedFrom = state->aiming != 0 && set.AimJoints().empty() == false ? set.AimJoints().back().first : -1;
	{
		const present::AnimLibrary& library = m_mirror->Library();
		if ( m_viewPose == nullptr || m_viewPoseSet != &set || m_viewPoseGraph != look.graph.get() )
		{
			m_viewPose = std::make_unique<anim::PoseEvaluator>( set );
			std::string ignored;
			m_viewPose->SetGraph( look.graph, ignored );
			m_viewPose->SetPacks( library.packs, look.packClips );
			m_viewPoseSet = &set;
			m_viewPoseGraph = look.graph.get();
		}
		AnimState still = *state;
		still.aiming = 0;
		still.legYaw = 0.0f;
		still.legsBackward = 0;
		still.groundSpeed = 0.0f;
		still.moveForward = 0.0f;
		still.moveRight = 0.0f;
		if ( look.graph != nullptr && look.graph->layers.empty() == false )
		{
			// The base layer where it starts (standing), at one moment of it.
			AnimGraphLayerState base;
			base.started = 1;
			base.state = base.previous = uint8_t( look.graph->layers[0].start );
			base.weight = 1.0f;
			base.stateTime = 1.0f;
			still.graph[0] = base;
		}
		// A grip with a place on the item is solved on it; hands "as animated" are already.
		anim::HandGrip grip;
		bool placed = m_mirror->GripOf( netId, grip ) && grip.asAnimated == false;
		m_viewPose->Evaluate( still, placed ? &grip : nullptr );
		const present::Models& steady = m_viewPose->Models();
		auto parents = set.Skeleton().joint_parents();
		std::vector<bool> above( models.size(), false );
		for ( size_t joint = size_t( spine ); joint < models.size() && joint < steady.size(); ++joint )
		{
			int parent = parents[joint];
			above[joint] = int( joint ) == spine || ( parent >= 0 && above[size_t( parent )] );
			if ( above[joint] )
			{
				models[joint] = steady[joint];
			}
		}
	}

	b3Vec3 restHead = placeOf( restModels[size_t( head )] );
	// The camera's eye stands over the feet at the rest pose's head height (anim::EyeHeight).
	b3Vec3 eye = { 0.0f, restHead.y, 0.0f };
	// One point of it is held under the head: aiming, the joint the arm is aimed from (its shoulder),
	// so the hand and what it holds stand still on the screen; otherwise the point between the
	// shoulders.
	auto pinned = [&]() { return aimedFrom >= 0 ? placeOf( models[size_t( aimedFrom )] ) : between( models ); };
	b3Vec3 pinnedAtRest = aimedFrom >= 0 ? placeOf( restModels[size_t( aimedFrom )] ) : between( restModels );

	// The held items' offsets, along where the player looks (in the body's frame: it faces +Z and
	// its right is -X).
	Vector3 offset;
	Vector3 turn;
	auto held = m_heldKinds.find( netId );
	if ( held != m_heldKinds.end() )
	{
		for ( uint16_t kind : held->second )
		{
			if ( kind < m_frame.schema.itemKinds.size() )
			{
				auto it = m_itemViewOffsets.find( m_frame.schema.itemKinds[kind] );
				offset += it != m_itemViewOffsets.end() ? it->second : Vector3();
				auto turned = m_itemViewTurns.find( m_frame.schema.itemKinds[kind] );
				turn += turned != m_itemViewTurns.end() ? turned->second : Vector3();
			}
		}
	}
	b3CosSin yaw = detmath::CosSin( state->aimYaw );
	b3CosSin pitch = detmath::CosSin( state->aimPitch );
	b3Vec3 forward = { yaw.sine * pitch.cosine, pitch.sine, yaw.cosine * pitch.cosine };
	b3Vec3 right = { -yaw.cosine, 0.0f, yaw.sine };
	b3Vec3 up = { -yaw.sine * pitch.sine, pitch.cosine, -yaw.cosine * pitch.sine };
	// Where a camera with this aim is, as the game places its own (get_view_position): what the
	// pose below is made for.
	m_viewAimCamera = Transform3D( Basis( Vector3( right.x, right.y, right.z ), Vector3( up.x, up.y, up.z ), Vector3( -forward.x, -forward.y, -forward.z ) ),
								   Vector3( 0.0f, anim::EyeHeight( set ), 0.0f ) + Vector3( forward.x, forward.y, forward.z ) * kEyeAhead );
	m_viewAimKnown = true;

	if ( aimedFrom >= 0 && set.AimTip() >= 0 )
	{
		// Aiming: the whole piece is turned so that the aimed arm is on the line of sight again.
		b3Vec3 line = b3Sub( placeOf( models[size_t( set.AimTip() )] ), pinned() );
		if ( b3LengthSquared( line ) > 1e-8f )
		{
			anim::RotateSubtreeAbout( set, models, spine, pinned(), anim::Arc( b3Normalize( line ), forward ) );
		}
	}
	else
	{
		// Not aiming: it turns with the camera the rest of the way, like something the camera holds.
		// The pose has turned the shoulders by only a part of the pitch (the look chain's shares up
		// to the chest, while the character faces the camera).
		auto parents = set.Skeleton().joint_parents();
		float turned = 0.0f;
		for ( const auto& [joint, share] : set.LookJoints() )
		{
			for ( int j = arms[0]; j >= 0; j = parents[size_t( j )] )
			{
				turned += j == joint ? share : 0.0f;
			}
		}
		float pitchLeft = state->aimPitch * ( 1.0f - turned * float( state->look ) / 255.0f );
		anim::RotateSubtreeAbout( set, models, spine, pinned(), b3MakeQuatFromAxisAngle( b3Vec3{ 0.0f, 1.0f, 0.0f }, state->aimYaw ) );
		anim::RotateSubtreeAbout( set, models, spine, pinned(), b3MakeQuatFromAxisAngle( right, pitchLeft ) );
	}
	// Its held point is where the rest pose has it under the head, carried round with the camera:
	// the arms come out of the same place on the screen wherever the player looks.
	b3Vec3 pivot = { 0.0f, anim::EyeHeight( set ), 0.0f };
	b3Vec3 fromPivot = b3Sub( b3Add( eye, b3Sub( pinnedAtRest, restHead ) ), pivot );
	fromPivot = b3RotateVector( b3MakeQuatFromAxisAngle( b3Vec3{ 0.0f, 1.0f, 0.0f }, state->aimYaw ), fromPivot );
	fromPivot = b3RotateVector( b3MakeQuatFromAxisAngle( right, state->aimPitch ), fromPivot );
	anim::TranslateSubtree( set, models, spine, b3Sub( b3Add( pivot, fromPivot ), pinned() ) );
	// The held item's place in the view: the hands are turned about the carrying one and moved
	// there, and the arms reach for it. (The camera's axes in this frame: right, up, and back.)
	b3Vec3 placed = b3Add( b3MulSV( offset.x, right ), b3Add( b3MulSV( offset.y, up ), b3MulSV( offset.z, forward ) ) );
	Basis axes( Vector3( right.x, right.y, right.z ), Vector3( up.x, up.y, up.z ), Vector3( -forward.x, -forward.y, -forward.z ) );
	Basis turned = axes * Basis::from_euler( turn * float( Math_PI / 180.0 ) ) * axes.inverse();
	int carrying = anim::FindJoint( set, "RightHand" );
	b3Vec3 about = carrying >= 0 && size_t( carrying ) < models.size() ? placeOf( models[size_t( carrying )] ) : b3Vec3{ 0.0f, 0.0f, 0.0f };
	Vector3 hand( about.x, about.y, about.z );
	// (Not what floats in the view: its view camera says where it is.)
	if ( floats == false )
	{
		skeleton->SetViewMove( Transform3D( turned, hand + Vector3( placed.x, placed.y, placed.z ) - turned.xform( hand ) ) );
	}
}

namespace
{

// A move made after the frame's moves were passed on to the renderer is passed on at once.
void PassOn( Node* node )
{
	if ( auto* spatial = Object::cast_to<Node3D>( node ) )
	{
		spatial->force_update_transform();
	}
	for ( int i = 0; i < node->get_child_count( true ); ++i )
	{
		PassOn( node->get_child( i, true ) );
	}
}

} // namespace

bool CinderboxClient::ViewFrameOf( uint16_t kind, Transform3D& frame ) const
{
	if ( kind >= m_frame.schema.itemKinds.size() )
	{
		return false;
	}
	auto it = m_itemViewFrames.find( m_frame.schema.itemKinds[kind] );
	if ( it == m_itemViewFrames.end() )
	{
		return false;
	}
	frame = it->second;
	return true;
}

// Where an item's scene goes in the world while it floats in the view: its eye (`frame`, in the
// scene) on the camera, turned back by the lag and moved by the step.
Transform3D CinderboxClient::ViewItemTransform( const Transform3D& frame ) const
{
	// A step: side to side once, down and up twice.
	Vector3 step( std::sin( m_viewStep ) * 0.006f, -std::abs( std::sin( m_viewStep ) ) * 0.008f, 0.0f );
	Transform3D held( Basis::from_euler( Vector3( m_viewLag.y, m_viewLag.x, 0.0f ) ), step * m_viewBob );
	return m_viewCamera * held * frame.affine_inverse();
}

void CinderboxClient::place_view_items( const Transform3D& camera, double delta )
{
	float dt = std::clamp( float( delta ), 0.0001f, 0.1f );
	Vector2 wanted;
	if ( m_viewCameraKnown )
	{
		// How fast the camera turns, in its own frame; what it holds follows a moment later.
		Vector3 turned = ( m_viewCamera.basis.inverse() * camera.basis ).orthonormalized().get_euler();
		const float kBehind = 0.02f; // seconds
		const float kMost = 0.07f; // radians
		wanted = Vector2( std::clamp( -turned.y / dt * kBehind, -kMost, kMost ), std::clamp( -turned.x / dt * kBehind, -kMost, kMost ) );
	}
	m_viewLag = m_viewLag.lerp( wanted, 1.0f - std::exp( -dt * 14.0f ) );
	// One step in about a metre and a half, showing as far as the viewer is moving.
	m_viewStep = std::fmod( m_viewStep + dt * m_viewSpeed * 2.1f, 6.2831853f );
	float moving = std::clamp( m_viewSpeed / 4.0f, 0.0f, 1.0f );
	m_viewBob += ( moving - m_viewBob ) * ( 1.0f - std::exp( -dt * 8.0f ) );
	m_viewCamera = camera;
	m_viewCameraKnown = true;
	static const StringName kFloating( "cb_floating" );
	DrawnBody* skeleton = BodyOf( m_firstPersonVisual );
	// The view model goes to the camera, as one piece: the arms, and the hands' sockets with what
	// is in them. (What floats in the view is placed from the camera already, below.)
	m_viewStitch = Transform3D();
	if ( skeleton != nullptr && m_viewAimKnown && skeleton->ViewArms() == false )
	{
		Transform3D body = skeleton->PoseGlobal();
		m_viewStitch = camera * m_viewAimCamera.affine_inverse() * body.affine_inverse();
		skeleton->PlaceViewRig( m_viewStitch );
		flecs::entity local = m_mirror ? m_mirror->VisualOf( m_frame.frame.localNetId ) : flecs::entity();
		if ( CbPerson* person = local.is_valid() ? PersonOf( local.id() ) : nullptr )
		{
			for ( const CbPerson::Socket& place : person->Sockets() )
			{
				Node3D* socket = person->NodeOf( place ); // (the viewer's own: every socket has one)
				Transform3D joint;
				bool hand = place.name == String( "RightHand" ) || place.name == String( "LeftHand" );
				if ( socket != nullptr && hand && skeleton->JointTransform( place.bone, joint, place.itemFrame, true ) )
				{
					socket->set_global_transform( m_viewStitch * body * joint * place.local );
					PassOn( socket );
				}
			}
		}
	}
	// The legs: slid back, level, as far as it takes for the waist to stay under the bottom of the
	// picture. The camera looks `down` below level and sees half its field of view below that; the
	// waist is `drop` under it and reaches kWaist ahead of the hips.
	if ( skeleton != nullptr )
	{
		Vector3 look = -camera.basis.get_column( 2 );
		Vector3 level( look.x, 0.0f, look.z );
		level = level.length() > 1e-4f ? level.normalized() : Vector3( camera.basis.get_column( 1 ).x, 0.0f, camera.basis.get_column( 1 ).z ).normalized();
		Vector3 shift;
		Transform3D hips, spine;
		Camera3D* eye = get_viewport() != nullptr ? get_viewport()->get_camera_3d() : nullptr;
		if ( eye != nullptr && skeleton->JointTransform( "Hips", hips ) && skeleton->JointTransform( "Spine", spine ) )
		{
			const float kWaist = 0.24f; // metres from the hips to the front of the waist, and a margin
			Transform3D body = skeleton->PoseGlobal();
			Vector3 waist = body.xform( spine.origin );
			float drop = float( camera.origin.y - waist.y );
			float ahead = float( ( camera.origin - body.xform( hips.origin ) ).dot( level ) );
			float edge = std::asin( std::clamp( float( -look.y ), -1.0f, 1.0f ) ) + float( eye->get_fov() ) * 0.5f * float( Math_PI / 180.0 );
			if ( edge > 0.05f && drop > 0.0f )
			{
				// Where the bottom of the picture meets the waist's height, ahead of the camera
				// (behind it, past straight down).
				float seen = ahead + drop * std::cos( edge ) / std::sin( edge );
				shift = -level * std::clamp( kWaist - seen, 0.0f, 0.8f );
			}
		}
		skeleton->PlaceViewLegs( shift );
	}
	bool armed = false;
	for ( ObjectID id : m_viewItems )
	{
		auto* item = Object::cast_to<Node3D>( ObjectDB::get_instance( id ) );
		if ( item == nullptr || item->is_inside_tree() == false || item->has_meta( kFloating ) == false )
		{
			continue;
		}
		item->set_global_transform( ViewItemTransform( item->get_meta( kFloating ) ) );
		// (The camera is placed after Godot passed this frame's moves on to the renderer.)
		item->force_update_transform();
		ViewLayers( item, true ); // what a reaction added under it since, too
		auto* socket = Object::cast_to<Node3D>( item->get_parent() );
		if ( skeleton == nullptr || socket == nullptr || armed )
		{
			continue;
		}
		// The arms: the carrying hand is on the item's grip as it is in the socket, wherever the
		// item's own animation has moved the grip since (a swing made in the item's scene carries
		// the hand), and the other hand is where the pose has it against the carrying one (on its
		// marker, or as the animations have it).
		armed = true;
		int side = socket == SocketNode( m_frame.frame.localNetId, uint8_t( kSocketLeftHand ) ) ? 0 : 1;
		Transform3D carrying = skeleton->ViewHand( side );
		Transform3D inSocket = socket->get_global_transform() * SceneInCarriedFrame( item );
		Transform3D gripNow = CbItem::CarryFrameUnder( item ) * SceneInCarriedFrame( item ); // identity while nothing moves it
		Transform3D hand = item->get_global_transform() * gripNow * inSocket.affine_inverse() * carrying;
		Transform3D other = hand * carrying.affine_inverse() * skeleton->ViewHand( 1 - side );
		anim::HandGrip grip;
		bool both = m_mirror->GripOf( m_frame.frame.localNetId, grip );
		skeleton->PlaceViewArms( camera, side == 0 ? hand : other, side == 0 ? other : hand, side == 0 || both, side == 1 || both );
	}
}

int64_t CinderboxClient::get_view_layer() const
{
	return int64_t( DrawnBody::kViewLayer );
}

Array CinderboxClient::get_drawn_clips( int64_t net_id ) const
{
	Array out;
	if ( !m_mirror )
	{
		return out;
	}
	const present::AnimLibrary& library = m_mirror->Library();
	m_mirror->ForEach( [&]( uint64_t, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim* anim,
							const present::RagdollAnim* ) {
		const auto& graph = library.Of( v.character ).graph;
		if ( anim == nullptr || int64_t( v.netId ) != net_id || !graph )
		{
			return;
		}
		for ( const anim::ActiveClip& clip : anim::ActiveClips( anim->shown, *graph, library.packs ) )
		{
			Dictionary entry;
			entry["channel"] = clip.channel;
			entry["clip"] = String::utf8( clip.name.c_str() );
			entry["time"] = clip.time;
			entry["loops"] = clip.loops;
			out.push_back( entry );
		}
	} );
	return out;
}

int64_t CinderboxClient::get_animations_caught_up() const
{
	int64_t count = 0;
	if ( m_mirror )
	{
		m_mirror->ForEach( [&]( uint64_t, const present::Visual&, const present::RenderPose&, const present::PlayerAnim* anim,
								const present::RagdollAnim* ) { count += anim != nullptr ? anim->catchUp.started : 0; } );
	}
	return count;
}

Dictionary CinderboxClient::get_local_animation() const
{
	Dictionary out;
	out["lead"] = m_lead;
	Array layers;
	const uint32_t local = m_frame.frame.localNetId;
	if ( m_mirror && local != 0 )
	{
		m_mirror->ForEach( [&]( uint64_t, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim* anim,
								const present::RagdollAnim* ) {
			if ( v.netId != local || anim == nullptr )
			{
				return;
			}
			for ( size_t i = 0; i < anim->current.graph.size(); ++i )
			{
				const AnimGraphLayerState& now = anim->current.graph[i];
				Dictionary layer;
				layer["state"] = int64_t( now.state );
				layer["time"] = now.time;
				layer["state_time"] = now.stateTime;
				layer["source"] = int64_t( now.source );
				layer["weight"] = now.weight;
				if ( i < anim->shown.graph.size() )
				{
					layer["shown_state"] = int64_t( anim->shown.graph[i].state );
					layer["shown_time"] = anim->shown.graph[i].time;
				}
				layers.push_back( layer );
			}
		} );
	}
	out["layers"] = layers;
	return out;
}

double CinderboxClient::get_view_fov() const
{
	if ( m_firstPerson == false || BodyOf( m_firstPersonVisual ) == nullptr )
	{
		return 0.0;
	}
	// (What is held asks for none: the game's own, 60.)
	return double( m_viewFov > 1.0f ? m_viewFov : 60.0f );
}

void CinderboxClient::ShadowsOnly( Node* node, bool on )
{
	static const StringName kCast( "cb_cast_was" );
	static const StringName kShown( "cb_shown_was" );
	if ( auto* drawn = Object::cast_to<CbDrawnItem>( node ) )
	{
		drawn->SetMode( on ? DrawnItem::Mode::kShadowOnly : DrawnItem::Mode::kWorld );
	}
	// (Not its lights: they light the world whoever looks.)
	if ( auto* part = Object::cast_to<GeometryInstance3D>( node ) )
	{
		if ( on && part->has_meta( kCast ) == false )
		{
			part->set_meta( kCast, int64_t( part->get_cast_shadows_setting() ) );
			// What casts none (a glow, particles) has nothing to show without being drawn.
			if ( part->get_cast_shadows_setting() == GeometryInstance3D::SHADOW_CASTING_SETTING_OFF )
			{
				part->set_meta( kShown, part->is_visible() );
				part->set_visible( false );
			}
			else
			{
				part->set_cast_shadows_setting( GeometryInstance3D::SHADOW_CASTING_SETTING_SHADOWS_ONLY );
			}
		}
		else if ( on == false && part->has_meta( kCast ) )
		{
			part->set_cast_shadows_setting( GeometryInstance3D::ShadowCastingSetting( int64_t( part->get_meta( kCast ) ) ) );
			part->remove_meta( kCast );
			if ( part->has_meta( kShown ) )
			{
				part->set_visible( bool( part->get_meta( kShown ) ) );
				part->remove_meta( kShown );
			}
		}
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		ShadowsOnly( node->get_child( i ), on );
	}
}

void CinderboxClient::ViewLayers( Node* node, bool on )
{
	static const StringName kLayers( "cb_layers" );
	static const StringName kCast( "cb_cast" );
	if ( auto* drawn = Object::cast_to<CbDrawnItem>( node ) )
	{
		drawn->SetMode( on ? DrawnItem::Mode::kInView : DrawnItem::Mode::kWorld );
	}
	if ( auto* visual = Object::cast_to<VisualInstance3D>( node ) )
	{
		// (In the view it casts no shadow: its shadow is cast from the body's hand, ItemShadow.)
		auto* geometry = Object::cast_to<GeometryInstance3D>( node );
		if ( on && visual->has_meta( kLayers ) == false )
		{
			visual->set_meta( kLayers, int64_t( visual->get_layer_mask() ) );
			// A light stays in the world's picture too: a muzzle flash lights the room, and the
			// arms that hold it.
			bool light = Object::cast_to<Light3D>( node ) != nullptr;
			visual->set_layer_mask( light ? visual->get_layer_mask() | DrawnBody::kViewLayer : DrawnBody::kViewLayer );
			if ( geometry != nullptr )
			{
				geometry->set_meta( kCast, int64_t( geometry->get_cast_shadows_setting() ) );
				geometry->set_cast_shadows_setting( GeometryInstance3D::SHADOW_CASTING_SETTING_OFF );
			}
		}
		else if ( on == false && visual->has_meta( kLayers ) )
		{
			visual->set_layer_mask( uint32_t( int64_t( visual->get_meta( kLayers ) ) ) );
			visual->remove_meta( kLayers );
			if ( geometry != nullptr && geometry->has_meta( kCast ) )
			{
				geometry->set_cast_shadows_setting( GeometryInstance3D::ShadowCastingSetting( int64_t( geometry->get_meta( kCast ) ) ) );
				geometry->remove_meta( kCast );
			}
		}
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		ViewLayers( node->get_child( i ), on );
	}
}

bool CinderboxClient::ItemOutOfSight( const present::Visual& v ) const
{
	// Put away with no place on the body (or on a body not drawn yet): nothing of it is seen, and
	// nothing of it plays (an item put away is silent). The viewer's own keep theirs: their
	// predictions (a grenade's own key) are the viewer's.
	return v.kind == present::VisualKind::Item && v.holder != 0 && v.holder != m_frame.frame.localNetId &&
		   SocketOf( v.holder, v.socket ) == nullptr;
}

void CinderboxClient::UpdateNodes()
{
	m_viewItems.clear();
	{
		// M260: what comes into sight gets its node (at 255 players, eight of every nine items were
		// nodes nobody saw).
		std::vector<std::pair<uint64_t, present::Visual>> appearing;
		m_mirror->ForEach( [&]( uint64_t id, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim*,
								const present::RagdollAnim* ) {
			if ( v.kind == present::VisualKind::Item && m_nodes.count( id ) == 0 && m_drawnItems.count( id ) == 0 && ItemOutOfSight( v ) == false )
			{
				appearing.emplace_back( id, v );
			}
		} );
		for ( const auto& [id, v] : appearing )
		{
			if ( DrawsWithoutNode( v ) )
			{
				m_drawnItems[id] = MakeNodeless( id, v );
			}
			else
			{
				m_stateHashes.erase( id ); // (a stand-in's until now, perhaps: its state goes to the node too)
				CreateNode( id, v );
			}
		}
	}
	{
		// A body that became another character is drawn by that one's scene from now on.
		std::vector<uint32_t> changed;
		m_mirror->ForEach( [&]( uint64_t id, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim*,
								const present::RagdollAnim* ) {
			auto was = m_nodeCharacters.find( id );
			if ( v.kind == present::VisualKind::Player && was != m_nodeCharacters.end() && was->second != v.character )
			{
				changed.push_back( v.netId );
			}
		} );
		if ( changed.empty() == false )
		{
			RebuildCharacterNodes( false, changed );
		}
	}
	m_mirror->ForEach( [&]( uint64_t id, const present::Visual& v, const present::RenderPose& pose, const present::PlayerAnim* anim,
							const present::RagdollAnim* ragdoll ) {
		if ( auto drawn = m_drawnItems.find( id ); drawn != m_drawnItems.end() )
		{
			UpdateDrawnItem( id, v, *drawn->second );
			return;
		}
		auto it = m_nodes.find( id );
		if ( it == m_nodes.end() )
		{
			return;
		}
		auto* node = Object::cast_to<Node3D>( ObjectDB::get_instance( it->second ) );
		if ( node == nullptr )
		{
			return;
		}
		if ( v.kind == present::VisualKind::Item )
		{
			UpdateItem( id, v, pose, node );
			return;
		}

		// (Its spawn's pop, and a loose body's size: a sheet's b.scale.)
		float s = std::max( pose.scale * v.scale, 0.0001f );
		Basis rotation( ToGodot( pose.rotation ) );
		if ( v.kind == present::VisualKind::Player || v.kind == present::VisualKind::Ragdoll )
		{
			// Out of the tree unless something rides along with it (M305.3: cinderbox_person.h); the
			// viewer's own, and a character with effects or tracks of its own, stay in it.
			if ( auto* person = Object::cast_to<CbPerson>( node ) )
			{
				auto effects = m_effects.find( id );
				const bool stays = ( v.kind == present::VisualKind::Player && v.netId == m_frame.frame.localNetId ) ||
								   m_trackPlayers.count( id ) != 0 || ( effects != m_effects.end() && effects->second.empty() == false );
				if ( stays != person->Stays() || ( stays && person->is_inside_tree() == false ) )
				{
					person->SetStays( stays );
				}
				person->Release();
			}
			// A dead player is its ragdoll now (if the mod left one); its own node waits unseen.
			DrawnBody* body = BodyOf( id );
			node->set_visible( v.dead == false );
			if ( body != nullptr )
			{
				body->SetVisible( v.dead == false );
			}
			if ( v.dead )
			{
				return;
			}
			Vector3 origin = ToGodot( pose.position );
			if ( v.kind == present::VisualKind::Player )
			{
				origin -= Vector3( 0, m_mirror->Library().Of( v.character ).feet, 0 );
			}
			const Transform3D placed( rotation.scaled( Vector3( s, s, s ) ), origin );
			node->set_transform( placed );
			if ( body != nullptr )
			{
				body->Place( placed );
				// Its shadow within kShadowDistance of the camera (the viewer's own always).
				body->SetShadows( m_eyeKnown == false || v.netId == m_frame.frame.localNetId ||
								  m_eye.distance_squared_to( origin ) < kShadowDistance * kShadowDistance );
			}

			// The pose: evaluated for players, hung off the parts for ragdolls. (A player's only when it
			// was posed again: far off and out of view it is now and then, M259.)
			present::Models* models = nullptr;
			uint32_t& applied = m_posesApplied[id];
			const bool posedAgain = anim != nullptr && ( anim->posed != applied || v.netId == m_frame.frame.localNetId );
			if ( anim != nullptr && anim->evaluator && posedAgain )
			{
				m_pose = anim->evaluator->Models();
				models = &m_pose;
				applied = anim->posed;
			}
			else if ( ragdoll != nullptr && ragdoll->models.empty() == false )
			{
				m_pose = ragdoll->models;
				models = &m_pose;
			}

			if ( models != nullptr )
			{
				if ( v.kind == present::VisualKind::Player && v.netId == m_frame.frame.localNetId )
				{
					// The view's arms have a pose of their own; the body keeps this one.
					m_viewModels = *models;
					FirstPersonBody( v.netId, v.character, id, anim != nullptr ? &anim->shown : nullptr, m_viewModels );
					if ( body != nullptr )
					{
						body->SetViewPose( m_firstPersonVisual == id ? &m_viewModels : nullptr );
					}
				}
				if ( body != nullptr )
				{
					body->ApplyPose( m_mirror->AnimSet( v.character ), *models );
				}
				PlaceSockets( id );
			}
			// What the playing animations do besides moving bones.
			if ( anim != nullptr && posedAgain )
			{
				auto playerIt = m_trackPlayers.find( id );
				auto* tracks = playerIt != m_trackPlayers.end()
									  ? Object::cast_to<CbTrackPlayer>( ObjectDB::get_instance( playerIt->second ) )
									  : nullptr;
				if ( tracks != nullptr )
				{
					const present::AnimLibrary& library = m_mirror->Library();
					const auto& graph = library.Of( v.character ).graph;
					const AnimState& state = anim->shown; // what the pose was evaluated from
					tracks->begin_frame();
					auto clips = graph ? anim::ActiveClips( state, *graph, library.packs ) : std::vector<anim::ActiveClip>{};
					for ( const anim::ActiveClip& clip : clips )
					{
						tracks->play_at( clip.channel, TrackClipName( String::utf8( clip.name.c_str() ) ), clip.time, clip.loops, clip.restarted );
					}
					tracks->end_frame();
				}
			}
			return;
		}

		if ( const int look = MapLookOf( v ); look >= 0 )
		{
			// Drawn by a copy of its node in the map: as big as it stands there.
			node->set_transform( Transform3D( rotation * Basis::from_scale( m_mapLookScales[size_t( look )] * s ), ToGodot( pose.position ) ) );
			return;
		}
		Vector3 size;
		switch ( v.shape )
		{
			case ShapeKind::Sphere:
				size = Vector3( 2.0f * v.halfExtents.x, 2.0f * v.halfExtents.x, 2.0f * v.halfExtents.x );
				break;
			case ShapeKind::Capsule:
				size = Vector3( 2.0f * v.halfExtents.x, 2.0f * ( v.halfExtents.y + v.halfExtents.x ), 2.0f * v.halfExtents.x );
				break;
			case ShapeKind::Box:
			case ShapeKind::Hull: // (a map without its scene: a hull drawn as its bounds)
			default:
				size = ToGodot( v.halfExtents ) * 2.0f;
				break;
		}
		// Local scale is applied before rotation, so boxes keep their shape when they turn.
		node->set_transform( Transform3D( rotation * Basis::from_scale( size * s ), ToGodot( pose.position ) ) );
	} );
}

namespace
{
// Never further ahead than this, whatever the latency.
constexpr float kMaxLead = 0.5f;
} // namespace

void CinderboxClient::LeadLocalPlayer( float )
{
	present::AnimLead lead;
	uint32_t local = m_frame.frame.localNetId;
	const present::AnimLibrary& library = m_mirror->Library();
	const auto& graph = library.Of( m_mirror->LocalCharacter() ).graph;
	if ( local == 0 || !graph )
	{
		m_lead = 0.0f;
		m_mirror->SetAnimLead( lead );
		return;
	}
	const ModSchema& schema = m_frame.schema;
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	float newest = 0.0f;
	for ( const auto& shown : Director()->Pending() )
	{
		// Only what the upper layers read (the character's own, or a pack's): its machine may not care.
		present::AnimLead::Input input;
		input.age = float( now - shown.at );
		int event = schema.FindEvent( ToStd( shown.cue ) );
		if ( event >= 0 && UpperLayersRead( *graph, library.packs, AnimExpr::VarKind::Event, event ) )
		{
			input.event = event;
		}
		int stance = shown.stance.is_empty() ? -1 : schema.FindStance( ToStd( shown.stance ) );
		int layer = shown.stanceLayer.is_empty() ? -1 : schema.FindLayer( ToStd( shown.stanceLayer ) );
		if ( stance >= 0 && layer >= 0 && layer < kLayerLimit && UpperLayersRead( *graph, library.packs, AnimExpr::VarKind::Stance, stance + 1 ) )
		{
			input.layer = layer;
			input.stance = uint8_t( stance + 1 );
		}
		if ( input.event >= 0 || input.layer >= 0 )
		{
			newest = std::max( newest, input.age );
			lead.inputs.push_back( input );
		}
	}
	// Ahead by the time since the oldest unanswered press, and not at all once it is answered: the
	// server acts on a press in the tick it was made, so its answer puts the stance or event in at
	// that tick (a rollback), and the state has it as old as the press already. (It used to be given
	// back slowly, as if the answer came a round trip after the press: on top of an answered state
	// that ran the swing ahead twice, a jump of the whole lead when the answer came.)
	m_lead = lead.inputs.empty() ? 0.0f : newest;
	m_lead = std::min( m_lead, kMaxLead );
	if ( m_lead <= 0.0f )
	{
		m_mirror->SetAnimLead( lead );
		return;
	}
	lead.netId = local;
	lead.seconds = m_lead;
	lead.tickSeconds = m_frame.frame.tickSeconds;
	if ( const Blackboard* board = BoardOf( local ) )
	{
		lead.board = *board;
	}
	lead.globalBoard = m_mirror->GlobalBoard();
	auto held = m_heldKinds.find( local );
	if ( held != m_heldKinds.end() )
	{
		lead.heldKinds = held->second;
	}
	if ( auto carried = m_carriedKinds.find( local ); carried != m_carriedKinds.end() )
	{
		lead.carriedKinds = carried->second;
	}
	if ( auto on = m_motionsOn.find( local ); on != m_motionsOn.end() )
	{
		lead.motionsOn = on->second;
	}
	m_mirror->SetAnimLead( lead );
}

void CinderboxClient::ApplyPredictedFields()
{
	m_privates = m_frame.privates; // this frame's, before what is predicted
	uint32_t local = m_frame.frame.localNetId;
	flecs::entity visual = local != 0 ? m_mirror->VisualOf( local ) : flecs::entity();
	if ( visual.is_valid() == false )
	{
		return;
	}
	const ModSchema& schema = m_frame.schema;
	for ( const auto& shown : Director()->Pending() )
	{
		for ( int64_t i = 0; i < shown.changes.size(); ++i )
		{
			cue::Change change;
			const BoardField* field = cue::ParseChange( shown.changes[i], change ) ? schema.FindField( ToStd( change.field ) ) : nullptr;
			if ( field == nullptr || field->scope == BoardScope::Global )
			{
				continue; // a field no mod on this server declared, or not the player's own
			}
			// Copies that are written again from the frame on every update, so this never adds up:
			// the mirror's board, or the frame's private fields.
			present::Visual& v = visual.get_mut<present::Visual>();
			int32_t& slot = field->scope == BoardScope::Private ? m_privates.values[field->slot] : v.board.values[field->slot];
			if ( field->type == BoardType::Float )
			{
				float value = BoardToFloat( slot );
				value = change.op == '-' ? value - float( change.value ) : change.op == '+' ? value + float( change.value ) : float( change.value );
				slot = BoardFromFloat( value );
			}
			else if ( field->type == BoardType::Bool )
			{
				slot = change.value != 0.0 ? 1 : 0;
			}
			else
			{
				int32_t amount = int32_t( change.value );
				slot = change.op == '-' ? slot - amount : change.op == '+' ? slot + amount : amount;
			}
		}
	}
}

void CinderboxClient::_process( double delta )
{
	if ( Engine::get_singleton()->is_editor_hint() || !m_mirror || !m_source )
	{
		return;
	}

	const auto frameFrom = std::chrono::steady_clock::now();
	auto clock = frameFrom;
	auto spentOn = [&clock]( double& ms ) {
		const auto now = std::chrono::steady_clock::now();
		ms += std::chrono::duration<double, std::milli>( now - clock ).count();
		clock = now;
	};
	UpdateIcons();
	spentOn( m_frameTimes.parts[FrameIcons] );
	if ( m_source->Take( m_frame ) )
	{
		m_haveFrame = true;
		m_frame.frame.resetGeneration += m_sourceCount << 32;
	}
	spentOn( m_frameTimes.take );
	if ( m_haveFrame == false )
	{
		return;
	}

	String state = get_source_state();
	if ( state != m_lastState )
	{
		m_lastState = state;
		emit_signal( "source_state_changed", state );
	}
	if ( m_frame.schemaGeneration != m_schemaGeneration )
	{
		m_schemaGeneration = m_frame.schemaGeneration;
		emit_signal( "schema_changed" );
	}
	if ( m_frame.namesGeneration != m_namesGeneration )
	{
		m_namesGeneration = m_frame.namesGeneration;
		emit_signal( "names_changed" );
	}
	TakeTexts();
	if ( m_frame.hasWorld == false )
	{
		return;
	}

	// Interpolate from the moment the frame was published, at the pace the source moves on.
	float tickSeconds = m_frame.frame.tickSeconds;
	double since = present::ViewClock() - m_frame.publishedAt;
	// (A source that sends a frame every few ticks: the way from the frame before takes that long.)
	double frameSeconds = double( tickSeconds ) * double( std::max<uint32_t>( m_frame.stride, 1 ) );
	float alpha = std::clamp( float( m_frame.alphaAtPublish + since * double( m_frame.rate ) / frameSeconds ), 0.0f, 1.0f );

	m_alpha = alpha;
	LeadLocalPlayer( float( delta ) );
	// Where the camera looks: characters far off, or out of view, are posed less often (M259). The
	// cone round the view: the half of its diagonal, and a margin for a body's size.
	if ( Camera3D* camera = get_viewport() != nullptr ? get_viewport()->get_camera_3d() : nullptr )
	{
		const Transform3D eye = camera->get_global_transform();
		m_eye = eye.origin;
		m_eyeKnown = true;
		const Vector2 size = get_viewport()->get_visible_rect().size;
		const double aspect = size.y > 0.0f ? double( size.x ) / double( size.y ) : 16.0 / 9.0;
		const double tanHalf = std::tan( double( camera->get_fov() ) * 0.5 * Math_PI / 180.0 );
		const double half = std::atan( tanHalf * std::sqrt( 1.0 + aspect * aspect ) ) + 10.0 * Math_PI / 180.0;
		const Vector3 forward = -eye.basis.get_column( 2 ).normalized();
		// (Zoomed in, what is far looks near: its distance as it looks against Godot's usual 75 degrees.)
		const float scale = float( tanHalf / std::tan( 37.5 * Math_PI / 180.0 ) );
		m_mirror->SetView( { eye.origin.x, eye.origin.y, eye.origin.z }, { forward.x, forward.y, forward.z },
						   half >= Math_PI ? -1.0f : float( std::cos( half ) ), scale );
	}
	clock = std::chrono::steady_clock::now();
	m_mirror->Update( m_frame.frame, alpha, float( delta ) );
	m_mirrorFrames += 1;
	spentOn( m_frameTimes.mirror );
	const present::PoseStats posed = m_mirror->TakePoseStats();
	m_frameTimes.poses += double( posed.ns ) / 1e6;
	m_frameTimes.evaluated += posed.evaluated;
	m_frameTimes.kept += posed.kept;
	// A rollback is reported once; later updates of the same frame are ordinary.
	m_frame.frame.rolledBack = false;

	UpdateMapVisual();
	RefreshHeldKinds();
	spentOn( m_frameTimes.parts[FrameHeldKinds] );
	HandleEvents();
	spentOn( m_frameTimes.parts[FrameEvents] );
	// Up to where the server has answered: a guess it left unanswered is taken back (CbDirector).
	Director()->set_ticks( int64_t( m_frame.frame.tick ), int64_t( m_frame.confirmedTick ) );
	// A source that plays someone else's input says what the local player pressed.
	AnnouncePresses( m_frame.localPressed );
	m_frame.localPressed = 0;
	ApplyPredictedFields();
	spentOn( m_frameTimes.parts[FrameFields] );
	UpdateNodes();
	spentOn( m_frameTimes.nodes );
	UpdateLinks();
	spentOn( m_frameTimes.parts[FrameLinks] );
	PushStates();
	spentOn( m_frameTimes.parts[FramePushStates] );
	Director()->update();
	spentOn( m_frameTimes.parts[FrameDirector] );
	m_frameTimes.frames += 1;
	m_frameTimes.total += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - frameFrom ).count();
}

Dictionary CinderboxClient::get_frame_times() const
{
	const double n = double( std::max<uint64_t>( m_frameTimes.frames, 1 ) );
	Dictionary d;
	d["frames"] = int64_t( m_frameTimes.frames );
	d["total_ms"] = m_frameTimes.total / n;
	d["take_ms"] = m_frameTimes.take / n;
	d["mirror_ms"] = m_frameTimes.mirror / n;
	d["poses_ms"] = m_frameTimes.poses / n;
	d["nodes_ms"] = m_frameTimes.nodes / n;
	d["posed"] = double( m_frameTimes.evaluated ) / n;
	d["kept"] = double( m_frameTimes.kept ) / n;
	int64_t players = 0;
	if ( m_mirror )
	{
		m_mirror->ForEach( [&]( uint64_t, const present::Visual& v, const present::RenderPose&, const present::PlayerAnim*, const present::RagdollAnim* ) {
			players += v.kind == present::VisualKind::Player ? 1 : 0;
		} );
	}
	d["characters"] = players;
	const char* eventNames[8] = { "spawned", "destroying", "removed", "jumped", "landed", "footstep", "impact", "mod" };
	for ( int t = 0; t < 8; ++t )
	{
		d[String( "events_" ) + eventNames[t]] = double( m_frameTimes.events[t] ) / n;
	}
	const char* frameParts[FramePartCount] = { "icons_update", "held_kinds", "events", "fields", "links", "push_states", "director" };
	for ( int p = 0; p < FramePartCount; ++p )
	{
		d[String( frameParts[p] ) + "_ms"] = m_frameTimes.parts[p] / n;
	}
	// The game's own nodes (M259: frame_prof.h).
	const godot_prof::Parts& parts = godot_prof::TheParts();
	const char* names[godot_prof::PartCount] = { "skeletons", "lists", "labels", "icons" };
	for ( int p = 0; p < godot_prof::PartCount; ++p )
	{
		d[String( names[p] ) + "_ms"] = parts.ms[p] / n;
		d[String( names[p] ) + "_count"] = double( parts.count[p] ) / n;
	}
	return d;
}

void CinderboxClient::reset_frame_times()
{
	m_frameTimes = FrameTimes{};
	godot_prof::TheParts() = godot_prof::Parts{};
}

// Links: for each player that has one out, the scene its CbLinkLook names, stretched from the
// player (a socket, or its chest) to the link's end. One metre of scene along -Z per metre of rope.
void CinderboxClient::UpdateLinks()
{
	if ( m_motionNamesGeneration != m_frame.schemaGeneration )
	{
		// The motions' names, in the schema's order: a link says which motion threw it by index.
		m_motionNamesGeneration = m_frame.schemaGeneration;
		m_motionNames.clear();
		std::string ignored;
		if ( std::shared_ptr<const Motions> motions = CompileMotions( m_frame.schema, ignored ) )
		{
			for ( const Motion& m : motions->list )
			{
				m_motionNames.push_back( m.name );
			}
		}
	}
	std::map<uint64_t, bool> seen;
	m_mirror->ForEach( [&]( uint64_t id, const present::Visual& v, const present::RenderPose& pose, const present::PlayerAnim*,
							const present::RagdollAnim* ) {
		if ( v.kind != present::VisualKind::Player || v.linked == false || v.dead || m_linkLooks.empty() )
		{
			return;
		}
		auto look = m_linkLooks.find( v.linkMotion < m_motionNames.size() ? m_motionNames[v.linkMotion] : std::string() );
		if ( look == m_linkLooks.end() )
		{
			look = m_linkLooks.find( std::string() );
		}
		if ( look == m_linkLooks.end() )
		{
			return;
		}
		auto existing = m_linkNodes.find( id );
		auto* rope = existing != m_linkNodes.end() ? Object::cast_to<Node3D>( ObjectDB::get_instance( existing->second.node ) ) : nullptr;
		if ( rope != nullptr && existing->second.motion != v.linkMotion )
		{
			rope->queue_free();
			rope = nullptr;
		}
		if ( rope == nullptr )
		{
			// Built from its cooked look (M305); else the game's own scene, checked first.
			Node* built = cooked_looks::Build( look->second.scene );
			if ( built == nullptr )
			{
				Ref<PackedScene> packed = ResourceLoader::get_singleton()->load( look->second.scene, "PackedScene" );
				built = cue::Instantiate( packed );
			}
			rope = Object::cast_to<Node3D>( built );
			if ( rope == nullptr && built != nullptr )
			{
				memdelete( built );
			}
			if ( rope == nullptr )
			{
				return;
			}
			Director()->add_child( rope );
			m_linkNodes[id] = { ObjectID( rope->get_instance_id() ), v.linkMotion };
		}
		seen[id] = true;

		// From the socket, where the player's pose has it (M305.3: no node needed); else from its chest.
		Vector3 from = Vector3( pose.position.x, pose.position.y + kViewPivotHeight, pose.position.z );
		Transform3D socket, inPerson;
		if ( CbPerson* player = PersonOf( id );
			 player != nullptr && look->second.from.is_empty() == false && player->PartTransform( String( look->second.from ), socket, inPerson ) )
		{
			from = socket.origin;
		}
		Vector3 along = Vector3( v.linkEnd.x, v.linkEnd.y, v.linkEnd.z ) - from;
		real_t length = along.length();
		Transform3D where;
		if ( length > 0.01f )
		{
			Vector3 up = Math::abs( along.normalized().y ) < 0.99f ? Vector3( 0, 1, 0 ) : Vector3( 1, 0, 0 );
			where.basis = Basis::looking_at( along, up ).scaled_local( Vector3( 1, 1, length ) );
		}
		where.origin = from;
		rope->set_global_transform( where );
	} );
	for ( auto it = m_linkNodes.begin(); it != m_linkNodes.end(); )
	{
		if ( seen.count( it->first ) == 0 )
		{
			if ( auto* rope = Object::cast_to<Node>( ObjectDB::get_instance( it->second.node ) ) )
			{
				rope->queue_free();
			}
			it = m_linkNodes.erase( it );
		}
		else
		{
			++it;
		}
	}
}

String CinderboxClient::TemplateName( uint32_t index ) const
{
	return index < m_frame.templateNames.size() ? String( m_frame.templateNames[index].c_str() ) : String();
}

String CinderboxClient::get_map_name() const
{
	return String( m_frame.mapName.c_str() );
}

// The map's scene: its package's, else one of the game's own named after it. If there is none, the baked
// collision boxes are drawn instead, so a client is never left in the void. Its nodes go in the game's
// tree; who lights it is told ("map_shown": a map may bring its own sky and sun).
void CinderboxClient::UpdateMapVisual()
{
	if ( m_frame.mapHash == m_visualMapHash )
	{
		return;
	}
	m_visualMapHash = m_frame.mapHash;
	m_hideStaticBoxes = false;
	m_mapLooks.clear();
	m_mapLookScales.clear();
	m_hiddenFor.clear();

	if ( auto* old = Object::cast_to<Node>( ObjectDB::get_instance( m_mapVisual ) ) )
	{
		old->queue_free();
	}
	m_mapVisual = ObjectID();

	// The level itself changed, so every visual belongs to the previous map.
	for ( const auto& entry : m_nodes )
	{
		if ( auto* node = Object::cast_to<Node>( ObjectDB::get_instance( entry.second ) ) )
		{
			node->set_name( "Removed" );
			node->queue_free();
		}
	}
	m_nodes.clear();
	m_bodies.clear();
	m_drawnItems.clear();
	m_firstPersonVisual = 0;
	m_stateHashes.clear();

	if ( m_frame.mapName.empty() )
	{
		emit_signal( "map_shown", Variant() );
		return;
	}
	const String name = String::utf8( m_frame.mapName.c_str() );
	const String path = m_mapDir.path_join( name + String( ".tscn" ) );
	Node* instance = cooked_looks::Map( name );
	if ( instance != nullptr )
	{
		UtilityFunctions::print( "Cinderbox: map \"", name, "\" drawn from its package" );
	}
	else if ( ResourceLoader::get_singleton()->exists( path ) )
	{
		instance = cue::Instantiate( ResourceLoader::get_singleton()->load( path ) );
		if ( instance != nullptr )
		{
			NumberLooks( instance );
		}
	}
	else
	{
		UtilityFunctions::print( "Cinderbox: no visuals for map \"", name, "\", drawing collision boxes" );
	}
	Node3D* node = Object::cast_to<Node3D>( instance );
	if ( node == nullptr )
	{
		if ( instance != nullptr )
		{
			memdelete( instance );
			UtilityFunctions::push_warning( "Cinderbox: cannot use the scene of map \"", name, "\", drawing collision boxes" );
		}
		emit_signal( "map_shown", Variant() );
		return;
	}
	node->set_name( "Map" );
	// The nodes templates may be drawn by, each at its number, and the scale each stands at in the map (its
	// copies keep it; the body has none).
	std::vector<Node3D*> looks;
	std::function<void( Node* )> number = [&]( Node* n ) {
		if ( auto* spatial = Object::cast_to<Node3D>( n ); spatial != nullptr && n->has_meta( "cb_look" ) )
		{
			const size_t at = size_t( int64_t( n->get_meta( "cb_look" ) ) ); // (bounded by the builder)
			looks.resize( std::max( looks.size(), at + 1 ), nullptr );
			looks[at] = spatial;
		}
		for ( int i = 0; i < n->get_child_count(); ++i )
		{
			number( n->get_child( i ) );
		}
	};
	number( node );
	for ( Node3D* look : looks )
	{
		if ( look == nullptr )
		{
			m_mapLooks.push_back( ObjectID() );
			m_mapLookScales.push_back( Vector3( 1, 1, 1 ) );
			continue;
		}
		Transform3D placed = look->get_transform();
		for ( Node* up = look->get_parent(); up != nullptr && up != node; up = up->get_parent() )
		{
			if ( auto* spatial = Object::cast_to<Node3D>( up ) )
			{
				placed = spatial->get_transform() * placed;
			}
		}
		m_mapLooks.push_back( ObjectID( look->get_instance_id() ) );
		m_mapLookScales.push_back( placed.basis.get_scale().abs() );
	}
	Director()->add_child( node );
	m_mapVisual = node->get_instance_id();
	m_hideStaticBoxes = true;
	HideMapLooks();
	emit_signal( "map_shown", node );
}

Dictionary CinderboxClient::get_stats() const
{
	Dictionary d;
	for ( const present::ViewStat& stat : m_frame.stats )
	{
		Variant value;
		if ( const int64_t* i = std::get_if<int64_t>( &stat.value ) )
		{
			value = *i;
		}
		else if ( const double* f = std::get_if<double>( &stat.value ) )
		{
			value = *f;
		}
		else if ( const bool* b = std::get_if<bool>( &stat.value ) )
		{
			value = *b;
		}
		else if ( const std::string* s = std::get_if<std::string>( &stat.value ) )
		{
			value = String::utf8( s->c_str() );
		}
		d[String::utf8( stat.name.c_str() )] = value;
	}
	d["state"] = get_source_state();
	d["entities"] = int64_t( m_frame.frame.entities.size() );
	d["animation"] = m_animSet ? String( m_animSet->Description().c_str() ) : String();
	return d;
}

String CinderboxClient::get_source_state() const
{
	if ( !m_source )
	{
		return "stopped";
	}
	if ( m_haveFrame == false )
	{
		return "starting";
	}
	return String( m_frame.state.c_str() );
}

bool CinderboxClient::has_local_player() const
{
	present::RenderPose pose;
	return m_mirror && m_mirror->LocalPlayer( pose );
}

Vector3 CinderboxClient::get_local_player_position() const
{
	present::RenderPose pose;
	if ( m_mirror && m_mirror->LocalPlayer( pose ) )
	{
		return ToGodot( pose.position );
	}
	return Vector3();
}

Node3D* CinderboxClient::get_visual_node( int64_t visual_id ) const
{
	auto it = m_nodes.find( uint64_t( visual_id ) );
	if ( it == m_nodes.end() )
	{
		// (Another player's item with reactions: its stand-in, out of the tree, M303.2.)
		auto drawn = m_drawnItems.find( uint64_t( visual_id ) );
		return drawn != m_drawnItems.end() ? drawn->second->StandIn() : nullptr;
	}
	return Object::cast_to<Node3D>( ObjectDB::get_instance( it->second ) );
}

} // namespace cb::gd

