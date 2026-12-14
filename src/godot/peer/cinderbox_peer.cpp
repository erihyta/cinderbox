#include "cinderbox_peer.h"

#include "live_source.h"
#include "replay_source.h"

#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cstring>
#include <string>

using namespace godot;

namespace cb::gd
{

namespace
{

std::string ToStd( const String& s )
{
	CharString utf8 = s.utf8();
	return std::string( utf8.get_data(), size_t( utf8.length() ) );
}

} // namespace

CinderboxPeer::CinderboxPeer() = default;
CinderboxPeer::~CinderboxPeer() = default;

void CinderboxPeer::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "connect_to_server" ), &CinderboxPeer::connect_to_server );
	ClassDB::bind_method( D_METHOD( "open_replay", "path" ), &CinderboxPeer::open_replay );
	ClassDB::bind_method( D_METHOD( "stop" ), &CinderboxPeer::stop );
	ClassDB::bind_method( D_METHOD( "is_running" ), &CinderboxPeer::is_running );
	ClassDB::bind_method( D_METHOD( "take", "whole" ), &CinderboxPeer::take );
	ClassDB::bind_method( D_METHOD( "camera_free_distance", "origin", "direction", "max_distance", "radius" ),
						  &CinderboxPeer::camera_free_distance );
	ClassDB::bind_method( D_METHOD( "takes_input" ), &CinderboxPeer::takes_input );
	ClassDB::bind_method( D_METHOD( "set_input", "input" ), &CinderboxPeer::set_input );
	ClassDB::bind_method( D_METHOD( "control", "name", "value" ), &CinderboxPeer::control );
	ClassDB::bind_method( D_METHOD( "send_text", "channel", "text" ), &CinderboxPeer::send_text );
	ClassDB::bind_method( D_METHOD( "query_server", "host", "port" ), &CinderboxPeer::query_server );
	ClassDB::bind_method( D_METHOD( "get_query" ), &CinderboxPeer::get_query );

	ClassDB::bind_method( D_METHOD( "set_host", "host" ), &CinderboxPeer::set_host );
	ClassDB::bind_method( D_METHOD( "get_host" ), &CinderboxPeer::get_host );
	ClassDB::bind_method( D_METHOD( "set_port", "port" ), &CinderboxPeer::set_port );
	ClassDB::bind_method( D_METHOD( "get_port" ), &CinderboxPeer::get_port );
	ClassDB::bind_method( D_METHOD( "set_player_name", "name" ), &CinderboxPeer::set_player_name );
	ClassDB::bind_method( D_METHOD( "get_player_name" ), &CinderboxPeer::get_player_name );
	ClassDB::bind_method( D_METHOD( "set_rollback_min", "ticks" ), &CinderboxPeer::set_rollback_min );
	ClassDB::bind_method( D_METHOD( "get_rollback_min" ), &CinderboxPeer::get_rollback_min );
	ClassDB::bind_method( D_METHOD( "set_rollback_max", "ticks" ), &CinderboxPeer::set_rollback_max );
	ClassDB::bind_method( D_METHOD( "get_rollback_max" ), &CinderboxPeer::get_rollback_max );
	ClassDB::bind_method( D_METHOD( "set_reconcile_every", "ticks" ), &CinderboxPeer::set_reconcile_every );
	ClassDB::bind_method( D_METHOD( "get_reconcile_every" ), &CinderboxPeer::get_reconcile_every );
	ClassDB::bind_method( D_METHOD( "set_physics_threads", "threads" ), &CinderboxPeer::set_physics_threads );
	ClassDB::bind_method( D_METHOD( "get_physics_threads" ), &CinderboxPeer::get_physics_threads );
	ClassDB::bind_method( D_METHOD( "set_package_folders", "folders" ), &CinderboxPeer::set_package_folders );
	ClassDB::bind_method( D_METHOD( "get_package_folders" ), &CinderboxPeer::get_package_folders );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "package_folders" ), "set_package_folders", "get_package_folders" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "host" ), "set_host", "get_host" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "port", PROPERTY_HINT_RANGE, "1,65535" ), "set_port", "get_port" );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "player_name" ), "set_player_name", "get_player_name" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "rollback_min", PROPERTY_HINT_RANGE, "1,64" ), "set_rollback_min", "get_rollback_min" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "rollback_max", PROPERTY_HINT_RANGE, "1,64" ), "set_rollback_max", "get_rollback_max" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "reconcile_every", PROPERTY_HINT_RANGE, "1,8" ), "set_reconcile_every", "get_reconcile_every" );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "physics_threads", PROPERTY_HINT_RANGE, "-1,31" ), "set_physics_threads", "get_physics_threads" );
}

double CinderboxPeer::camera_free_distance( const Vector3& origin, const Vector3& direction, double max_distance, double radius )
{
	if ( !m_source )
	{
		return -1.0;
	}
	return m_source->CameraFreeDistance( { float( origin.x ), float( origin.y ), float( origin.z ) },
										 { float( direction.x ), float( direction.y ), float( direction.z ) }, float( max_distance ), float( radius ) );
}

void CinderboxPeer::Start( std::unique_ptr<present::ViewSource> source )
{
	m_source.reset();
	m_handoff.Reset();
	m_source = std::move( source );
}

void CinderboxPeer::connect_to_server()
{
	ClientOptions options;
	options.host = ToStd( m_host );
	options.port = uint16_t( std::clamp( m_port, 1, 65535 ) );
	options.minRollbackTicks = uint32_t( std::max( 1, m_rollbackMin ) );
	options.maxRollbackTicks = uint32_t( std::max( m_rollbackMin, m_rollbackMax ) );
	options.reconcileEveryTicks = uint32_t( std::max( 1, m_reconcileEvery ) );
	PhysicsThreads::Start( m_physicsThreads >= 0 ? m_physicsThreads : PhysicsThreads::Suggested() );
	options.physicsThreaded = PhysicsThreads::Count() > 0;
	options.logName = "godot";
	options.playerName = ToStd( m_playerName );
	std::vector<std::string> folders;
	for ( const String& folder : m_packageFolders )
	{
		folders.push_back( ToStd( folder ) );
	}
	options.packagedMap = FindMapsIn( std::move( folders ) );
	Start( std::make_unique<LiveSource>( options ) );
}

void CinderboxPeer::open_replay( const String& path )
{
	Start( std::make_unique<ReplaySource>( ToStd( path ) ) );
}

void CinderboxPeer::stop()
{
	m_source.reset();
}

bool CinderboxPeer::is_running() const
{
	return m_source != nullptr;
}

PackedByteArray CinderboxPeer::take( bool whole )
{
	return m_source ? m_handoff.Take( *m_source, whole ) : PackedByteArray();
}

bool CinderboxPeer::takes_input() const
{
	return m_source != nullptr && m_source->TakesInput();
}

void CinderboxPeer::set_input( const PackedByteArray& input )
{
	if ( m_source && input.size() == int64_t( sizeof( PlayerInput ) ) )
	{
		PlayerInput in;
		std::memcpy( &in, input.ptr(), sizeof( PlayerInput ) );
		// From another library, so bounded like anything received.
		in.cameraPitch = std::clamp( in.cameraPitch, int16_t( -kMaxCameraPitch ), kMaxCameraPitch );
		in.buttons &= kEngineButtons;
		in.view = in.view < kViewModes ? in.view : uint8_t( 0 );
		in.intent = KnownIntent( in.intent ) ? in.intent : uint8_t( 0 );
		m_source->SetInput( in );
	}
}

void CinderboxPeer::send_text( const String& channel, const String& text )
{
	if ( m_source )
	{
		// (Bounded again where it is sent: GameClient::SendText.)
		m_source->SendText( ToStd( channel ).substr( 0, 64 ), ToStd( text ).substr( 0, 1024 ) );
	}
}

namespace
{

double Seconds()
{
	return double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
}

} // namespace

void CinderboxPeer::query_server( const String& host, int port )
{
	m_query = std::make_unique<ServerQuery>();
	m_query->Start( ToStd( host ), uint16_t( std::clamp( port, 1, 65535 ) ), Seconds() );
}

Dictionary CinderboxPeer::get_query()
{
	Dictionary out;
	if ( m_query == nullptr )
	{
		out["state"] = "none";
		return out;
	}
	if ( m_query->Update( Seconds() ) == false )
	{
		out["state"] = "asking";
		return out;
	}
	out["state"] = m_query->Ok() ? "answered" : "failed";
	out["error"] = String::utf8( m_query->Error().c_str() );
	const net::MsgInfo& info = m_query->Info();
	out["map"] = String::utf8( info.map.c_str() );
	out["players"] = int64_t( info.players );
	out["max_players"] = int64_t( info.maxPlayers );
	out["compatible"] = m_query->Compatible();
	Array packages;
	for ( const ModPackage& package : info.packages )
	{
		Dictionary entry;
		entry["mod"] = String::utf8( package.mod.c_str() );
		entry["sha256"] = String::utf8( package.sha256.c_str() );
		packages.push_back( entry );
	}
	out["packages"] = packages;
	return out;
}

void CinderboxPeer::control( const String& name, double value )
{
	if ( m_source )
	{
		m_source->Control( ToStd( name ), value );
	}
}

} // namespace cb::gd
