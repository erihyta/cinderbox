#include "cue_director.h"

#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include "cue_guard.h"
#include "cue_prediction.h"
#include "cue_reaction.h"

#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>

using namespace godot;

namespace cb::gd
{

void CbDirector::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "get_listener_count" ), &CbDirector::get_listener_count );
	ClassDB::bind_method( D_METHOD( "add_entity", "node", "kind", "template_name", "id" ), &CbDirector::add_entity, DEFVAL( 0 ) );
	ClassDB::bind_method( D_METHOD( "set_state", "entity", "state" ), &CbDirector::set_state );
	ClassDB::bind_method( D_METHOD( "get_state", "entity" ), &CbDirector::get_state );
	ClassDB::bind_method( D_METHOD( "set_world_state", "state" ), &CbDirector::set_world_state );
	ClassDB::bind_method( D_METHOD( "set_known", "names" ), &CbDirector::set_known );
	ClassDB::bind_method( D_METHOD( "set_local", "entity" ), &CbDirector::set_local );
	ClassDB::bind_method( D_METHOD( "get_local" ), &CbDirector::get_local );
	ClassDB::bind_method( D_METHOD( "cue", "name", "at", "other", "args" ), &CbDirector::cue, DEFVAL( Variant() ),
						  DEFVAL( Dictionary() ) );
	ClassDB::bind_method( D_METHOD( "press", "action" ), &CbDirector::press );
	ClassDB::bind_method( D_METHOD( "hold", "action" ), &CbDirector::hold );
	ClassDB::bind_method( D_METHOD( "explain_press", "action" ), &CbDirector::explain_press );
	ClassDB::bind_method( D_METHOD( "pending_predictions" ), &CbDirector::pending_predictions );
	ClassDB::bind_method( D_METHOD( "explain", "name", "at", "other", "args" ), &CbDirector::explain, DEFVAL( Variant() ),
						  DEFVAL( Dictionary() ) );
	ClassDB::bind_method( D_METHOD( "update" ), &CbDirector::update );
	ClassDB::bind_method( D_METHOD( "add_stand_in", "self", "host", "holder" ), &CbDirector::add_stand_in );
	ClassDB::bind_method( D_METHOD( "set_stand_in_holder", "self", "holder" ), &CbDirector::set_stand_in_holder );
	ClassDB::bind_method( D_METHOD( "remove_stand_in", "self" ), &CbDirector::remove_stand_in );
	ClassDB::bind_method( D_METHOD( "get_stand_in_count" ), &CbDirector::get_stand_in_count );
	ClassDB::bind_method( D_METHOD( "get_voice_count" ), &CbDirector::get_voice_count );
	ClassDB::bind_method( D_METHOD( "get_effect_count" ), &CbDirector::get_effect_count );
	ClassDB::bind_method( D_METHOD( "get_effects" ), &CbDirector::get_effects );
	ClassDB::bind_method( D_METHOD( "clear_effects" ), &CbDirector::clear_effects );
	ClassDB::bind_method( D_METHOD( "set_ticks", "tick", "confirmed" ), &CbDirector::set_ticks );
	ClassDB::bind_method( D_METHOD( "set_answer_ticks", "value" ), &CbDirector::set_answer_ticks );
	ClassDB::bind_method( D_METHOD( "get_answer_ticks" ), &CbDirector::get_answer_ticks );
	ClassDB::bind_method( D_METHOD( "get_taken_back_count" ), &CbDirector::get_taken_back_count );
	ClassDB::bind_method( D_METHOD( "get_late_answer_count" ), &CbDirector::get_late_answer_count );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "answer_ticks" ), "set_answer_ticks", "get_answer_ticks" );
	ClassDB::bind_static_method( "CbDirector", D_METHOD( "check_scene", "scene" ), &CbDirector::check_scene );
	ClassDB::bind_static_method( "CbDirector", D_METHOD( "instantiate", "scene" ), &CbDirector::instantiate );
	ClassDB::bind_method( D_METHOD( "set_auto_update", "value" ), &CbDirector::set_auto_update );
	ClassDB::bind_method( D_METHOD( "get_auto_update" ), &CbDirector::get_auto_update );
	ADD_PROPERTY( PropertyInfo( Variant::BOOL, "auto_update" ), "set_auto_update", "get_auto_update" );

	// A press was shown as this cue before the server answered (CbPrediction).
	ADD_SIGNAL( MethodInfo( "predicted", PropertyInfo( Variant::STRING, "cue" ) ) );
	// The server did not answer it: what it showed was taken back (set_ticks).
	ADD_SIGNAL( MethodInfo( "taken_back", PropertyInfo( Variant::STRING, "cue" ) ) );
	// A reaction shook the camera or flashed the screen: the viewer's, so the game applies it.
	ADD_SIGNAL( MethodInfo( "screen_effect", PropertyInfo( Variant::FLOAT, "shake" ), PropertyInfo( Variant::FLOAT, "shake_time" ),
							PropertyInfo( Variant::COLOR, "flash_color" ), PropertyInfo( Variant::FLOAT, "flash_time" ) ) );
}

String CbDirector::check_scene( const Ref<PackedScene>& scene )
{
	return cue::CheckScene( scene );
}

Node* CbDirector::instantiate( const Ref<PackedScene>& scene )
{
	return cue::Instantiate( scene );
}

void CbDirector::add_entity( Node* node, const String& kind, const String& template_name, int64_t id )
{
	if ( node == nullptr )
	{
		return;
	}
	if ( id != 0 )
	{
		Dictionary ids = get_meta( cue::kIdsMeta, Dictionary() );
		ids[id] = int64_t( node->get_instance_id() );
		set_meta( cue::kIdsMeta, ids );
	}
	node->set_meta( cue::kEntityMeta, true );
	node->set_meta( cue::kKindMeta, kind );
	node->set_meta( cue::kTemplateMeta, template_name );
	if ( node->has_meta( cue::kStateMeta ) == false )
	{
		node->set_meta( cue::kStateMeta, Dictionary() );
	}
}

void CbDirector::set_state( Node* entity, const Dictionary& state )
{
	if ( entity != nullptr )
	{
		entity->set_meta( cue::kStateMeta, state );
	}
}

Dictionary CbDirector::get_state( Node* entity ) const
{
	return entity != nullptr ? Dictionary( entity->get_meta( cue::kStateMeta, Dictionary() ) ) : Dictionary();
}

void CbDirector::set_world_state( const Dictionary& state )
{
	set_meta( cue::kStateMeta, state );
}

void CbDirector::set_known( const PackedStringArray& names )
{
	set_meta( cue::kKnownMeta, names );
}

void CbDirector::set_local( Node* entity )
{
	m_local = entity != nullptr ? ObjectID( entity->get_instance_id() ) : ObjectID();
}

Node* CbDirector::get_local() const
{
	return Object::cast_to<Node>( ObjectDB::get_instance( m_local ) );
}

void CbDirector::add_stand_in( Node* self, Node* host, Node* holder )
{
	if ( self == nullptr || host == nullptr )
	{
		return;
	}
	remove_stand_in( self );
	const uint64_t id = self->get_instance_id();
	m_standIns[id] = { ObjectID( host->get_instance_id() ), ObjectID() };
	m_standInsOf[host->get_instance_id()].push_back( id );
	set_stand_in_holder( self, holder );
}

void CbDirector::set_stand_in_holder( Node* self, Node* holder )
{
	auto found = self != nullptr ? m_standIns.find( self->get_instance_id() ) : m_standIns.end();
	const ObjectID now = holder != nullptr ? ObjectID( holder->get_instance_id() ) : ObjectID();
	if ( found == m_standIns.end() || found->second.holder == now )
	{
		return;
	}
	auto drop = [&]( std::unordered_map<uint64_t, std::vector<uint64_t>>& index, uint64_t key, uint64_t id ) {
		auto list = index.find( key );
		if ( list != index.end() )
		{
			list->second.erase( std::remove( list->second.begin(), list->second.end(), id ), list->second.end() );
			if ( list->second.empty() )
			{
				index.erase( list );
			}
		}
	};
	drop( m_heldBy, uint64_t( found->second.holder ), found->first );
	found->second.holder = now;
	if ( now.is_valid() )
	{
		m_heldBy[uint64_t( now )].push_back( found->first );
	}
}

void CbDirector::remove_stand_in( Node* self )
{
	auto found = self != nullptr ? m_standIns.find( self->get_instance_id() ) : m_standIns.end();
	if ( found == m_standIns.end() )
	{
		return;
	}
	set_stand_in_holder( self, nullptr );
	const uint64_t id = found->first;
	auto of = m_standInsOf.find( uint64_t( found->second.host ) );
	if ( of != m_standInsOf.end() )
	{
		of->second.erase( std::remove( of->second.begin(), of->second.end(), id ), of->second.end() );
	}
	m_standIns.erase( found );
	// What its runs made goes with it.
	for ( const auto& [reaction, host] : m_hostOf )
	{
		if ( Reaction* r = Live( reaction ) )
		{
			r->Forget( id );
		}
	}
}

Node* CbDirector::HostOf( Node* node ) const
{
	static const StringName kHost( "cue_host" );
	for ( Node* n = node; n != nullptr && n != this; n = n->get_parent() )
	{
		if ( n->has_meta( kHost ) )
		{
			return n;
		}
	}
	return nullptr;
}

template <typename Act>
void CbDirector::ForStandIns( Node* host, bool all, const Node* at, const Node* other, const Act& act )
{
	auto of = m_standInsOf.find( host->get_instance_id() );
	if ( of == m_standInsOf.end() )
	{
		return;
	}
	// Which: (a copy: a reaction may end one).
	std::vector<uint64_t> which;
	if ( all )
	{
		which = of->second;
	}
	else
	{
		// A cue is about an entity and its holder's ("^", "^^"): only the stand-ins it names, or
		// whose holder it names, can hear it.
		for ( const Node* named : { at, other } )
		{
			if ( named == nullptr || ( named == other && other == at ) )
			{
				continue;
			}
			const uint64_t id = named->get_instance_id();
			if ( auto one = m_standIns.find( id ); one != m_standIns.end() && one->second.host == ObjectID( host->get_instance_id() ) )
			{
				which.push_back( id );
			}
			if ( auto held = m_heldBy.find( id ); held != m_heldBy.end() )
			{
				for ( uint64_t self : held->second )
				{
					if ( m_standIns[self].host == ObjectID( host->get_instance_id() ) )
					{
						which.push_back( self );
					}
				}
			}
		}
	}
	for ( uint64_t id : which )
	{
		auto one = m_standIns.find( id );
		auto* self = one != m_standIns.end() ? Object::cast_to<Node>( ObjectDB::get_instance( ObjectID( id ) ) ) : nullptr;
		if ( self == nullptr )
		{
			continue;
		}
		cue::SelfScope scope( self, Object::cast_to<Node>( ObjectDB::get_instance( one->second.holder ) ), host );
		act();
	}
}

Node* CbDirector::PlayVoice( const Ref<AudioStream>& stream, const Vector3& where, double volumeDb, double pitch, const StringName& bus, double maxDistance )
{
	if ( stream.is_null() )
	{
		return nullptr;
	}
	static const StringName kVoice( "cb_voice" );
	// Where the listener is: the camera's.
	Vector3 listener = where;
	if ( is_inside_tree() && get_viewport() != nullptr && get_viewport()->get_camera_3d() != nullptr )
	{
		listener = get_viewport()->get_camera_3d()->get_global_position();
	}
	AudioStreamPlayer3D* voice = nullptr;
	AudioStreamPlayer3D* farthest = nullptr;
	real_t farthestDistance = -1.0f;
	for ( ObjectID id : m_voices )
	{
		auto* one = Object::cast_to<AudioStreamPlayer3D>( ObjectDB::get_instance( id ) );
		if ( one == nullptr )
		{
			continue;
		}
		if ( one->is_playing() == false )
		{
			voice = one;
			break;
		}
		const real_t distance = one->get_global_position().distance_to( listener );
		if ( distance > farthestDistance )
		{
			farthestDistance = distance;
			farthest = one;
		}
	}
	if ( voice == nullptr && m_voices.size() < size_t( kVoices ) )
	{
		voice = memnew( AudioStreamPlayer3D );
		voice->set_name( String( "Voice" ) + String::num_int64( int64_t( m_voices.size() ) ) );
		voice->set_meta( kVoice, int64_t( 0 ) );
		add_child( voice, false, INTERNAL_MODE_BACK );
		m_voices.push_back( ObjectID( voice->get_instance_id() ) );
	}
	if ( voice == nullptr )
	{
		// (All busy: the farthest makes way for a nearer one.)
		if ( farthest == nullptr || where.distance_to( listener ) >= farthestDistance )
		{
			return nullptr;
		}
		voice = farthest;
		voice->stop();
	}
	voice->set_stream( stream );
	voice->set_volume_db( float( volumeDb ) );
	voice->set_pitch_scale( float( pitch ) );
	voice->set_bus( bus.is_empty() ? StringName( "Master" ) : bus );
	voice->set_max_distance( float( std::max( maxDistance, 0.0 ) ) );
	voice->set_global_position( where );
	voice->set_meta( kVoice, ++m_voicePlays ); // (which play: a guess taken back stops its own only)
	voice->play();
	return voice;
}

bool CbDirector::IsVoice( Node* node )
{
	return node != nullptr && node->has_meta( "cb_voice" );
}

void CbDirector::Register( Reaction* reaction )
{
	m_live[reaction->Id()] = reaction;
	m_reactions.push_back( reaction->Id() );
	m_dirty = true;
}

void CbDirector::Unregister( Reaction* reaction )
{
	const uint64_t id = reaction->Id();
	m_live.erase( id );
	m_reactions.erase( std::remove( m_reactions.begin(), m_reactions.end(), id ), m_reactions.end() );
	m_dirty = true;
}

std::vector<Reaction*> CbDirector::Reactions() const
{
	std::vector<Reaction*> out;
	for ( uint64_t id : m_reactions )
	{
		if ( Reaction* reaction = Live( id ) )
		{
			out.push_back( reaction );
		}
	}
	return out;
}

void CbDirector::Delay( uint64_t reaction, double seconds, uint64_t at, uint64_t other, const Dictionary& args, uint64_t serial )
{
	if ( is_inside_tree() == false )
	{
		return;
	}
	get_tree()->create_timer( seconds )->connect( "timeout", callable_mp( this, &CbDirector::Delayed ).bind( reaction, at, other, args, serial ) );
}

void CbDirector::Delayed( uint64_t reaction, uint64_t at, uint64_t other, Dictionary args, uint64_t serial )
{
	if ( Reaction* r = Live( reaction ) )
	{
		r->Delayed( at, other, args, serial );
	}
}

void CbDirector::Register( CbPrediction* prediction )
{
	m_predictions.push_back( ObjectID( prediction->get_instance_id() ) );
}

void CbDirector::Unregister( CbPrediction* prediction )
{
	ObjectID id( prediction->get_instance_id() );
	m_predictions.erase( std::remove( m_predictions.begin(), m_predictions.end(), id ), m_predictions.end() );
}

void CbDirector::Index()
{
	if ( m_dirty == false )
	{
		return;
	}
	m_dirty = false;
	m_whiles.clear();
	m_byCue.clear();
	m_hostOf.clear();
	for ( uint64_t id : m_reactions )
	{
		Reaction* reaction = Live( id );
		if ( reaction == nullptr )
		{
			continue;
		}
		if ( Node* host = HostOf( reaction->Origin() ) )
		{
			m_hostOf[id] = ObjectID( host->get_instance_id() ); // (a kind's: M303.2)
		}
		if ( reaction->IsWhile() )
		{
			m_whiles.push_back( id );
		}
		else
		{
			m_byCue[reaction->Event().strip_edges()].push_back( id );
		}
	}
}

cue::Context CbDirector::BaseContext() const
{
	cue::Context context;
	context.director = const_cast<CbDirector*>( this );
	context.local = get_local();
	return context;
}

cue::Context CbDirector::CueContext( Node* at, Node* other, const Dictionary& args ) const
{
	cue::Context context = BaseContext();
	context.event = true;
	context.at = at;
	context.other = other;
	context.args = args;
	context.point = args.get( "point", Vector3() );
	context.end = args.get( "end", context.point );
	return context;
}

Dictionary CbDirector::explain( const String& name, Node* at, Node* other, const Dictionary& args )
{
	Index();
	Dictionary result;
	auto it = m_byCue.find( name );
	if ( it == m_byCue.end() )
	{
		return result;
	}
	cue::Context context = CueContext( at, other, args );
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	for ( uint64_t id : it->second )
	{
		if ( Reaction* reaction = Live( id ) )
		{
			result[reaction->Where( this )] = reaction->Explain( context, now );
		}
	}
	return result;
}

namespace
{
// How long a press waits for the server's cue. After that the next cue of the name plays in full.
constexpr double kEchoSeconds = 1.0;
} // namespace

void CbDirector::Play( const String& name, const cue::Context& context, const std::vector<uint64_t>* skip, std::vector<Started>* started )
{
	Index();
	auto it = m_byCue.find( name );
	if ( it == m_byCue.end() )
	{
		return;
	}
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	// A copy: a reaction may add scenes with reactions of their own.
	std::vector<uint64_t> ids = it->second;
	for ( uint64_t id : ids )
	{
		if ( skip != nullptr && std::find( skip->begin(), skip->end(), id ) != skip->end() )
		{
			continue;
		}
		Reaction* reaction = Live( id );
		if ( auto hosted = m_hostOf.find( id ); reaction != nullptr && hosted != m_hostOf.end() )
		{
			// A kind's reaction (M303.2): for each of its stand-ins the cue is about (none of them
			// the viewer's own: no guess to take back).
			if ( auto* host = Object::cast_to<Node>( ObjectDB::get_instance( hosted->second ) ) )
			{
				ForStandIns( host, reaction->SubjectNearSelf() == false, context.at, context.other,
							 [&]() { reaction->Fire( context, now, nullptr ); } );
			}
			continue;
		}
		Started one;
		if ( reaction != nullptr && reaction->Fire( context, now, started != nullptr ? &one : nullptr ) && started != nullptr )
		{
			started->push_back( std::move( one ) );
		}
	}
}

void CbDirector::cue( const String& name, Node* at, Node* other, const Dictionary& args )
{
	// The server's word on something the viewer's press already showed: what played then does not
	// play again; what had to wait for this (it uses what only the server knows) plays now.
	Pending();
	std::vector<uint64_t> already;
	bool echo = false;
	if ( at != nullptr && at == get_local() )
	{
		for ( auto it = m_shown.begin(); it != m_shown.end(); ++it )
		{
			if ( it->cue == name )
			{
				// What it started stays, a delay still running too.
				for ( const Started& one : it->started )
				{
					already.push_back( one.reaction );
					if ( Reaction* reaction = Live( one.reaction ) )
					{
						reaction->Keep( one );
					}
				}
				m_shown.erase( it );
				echo = true;
				break;
			}
		}
		if ( echo == false )
		{
			double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
			while ( m_takenBackRecently.empty() == false && now - m_takenBackRecently.front().second > 2.0 )
			{
				m_takenBackRecently.pop_front();
			}
			for ( auto it = m_takenBackRecently.begin(); it != m_takenBackRecently.end(); ++it )
			{
				if ( it->first == name )
				{
					m_lateAnswers += 1;
					m_takenBackRecently.erase( it );
					break;
				}
			}
		}
	}
	Play( name, CueContext( at, other, args ), echo ? &already : nullptr, nullptr );
}

const std::deque<CbDirector::Shown>& CbDirector::Pending()
{
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	for ( auto it = m_shown.begin(); it != m_shown.end(); )
	{
		bool late = now - it->at > kEchoSeconds;
		bool unanswered = it->tick != 0 && m_confirmed > it->tick && int64_t( m_confirmed - it->tick ) > m_answerTicks;
		if ( late || unanswered )
		{
			Shown gone = std::move( *it );
			it = m_shown.erase( it );
			TakeBack( gone );
		}
		else
		{
			++it;
		}
	}
	return m_shown;
}

void CbDirector::TakeBack( const Shown& shown )
{
	for ( const Started& one : shown.started )
	{
		if ( Reaction* reaction = Live( one.reaction ) )
		{
			reaction->TakeBack( one );
		}
	}
	m_takenBack += 1;
	m_takenBackRecently.emplace_back( shown.cue, double( Time::get_singleton()->get_ticks_usec() ) / 1e6 );
	emit_signal( "taken_back", shown.cue );
}

void CbDirector::set_ticks( int64_t tick, int64_t confirmed )
{
	m_tick = uint32_t( std::max<int64_t>( tick, 0 ) );
	m_confirmed = uint32_t( std::max<int64_t>( confirmed, 0 ) );
	Pending();
}

Array CbDirector::pending_predictions()
{
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	Array out;
	for ( const Shown& shown : Pending() )
	{
		Dictionary entry;
		entry["cue"] = shown.cue;
		entry["age"] = now - shown.at;
		entry["changes"] = shown.changes;
		entry["stance"] = shown.stance;
		entry["stance_layer"] = shown.stanceLayer;
		out.push_back( entry );
	}
	return out;
}

Dictionary CbDirector::explain_press( const String& action ) const
{
	Dictionary out;
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	cue::Context base = BaseContext();
	for ( ObjectID id : m_predictions )
	{
		auto* prediction = Object::cast_to<CbPrediction>( ObjectDB::get_instance( id ) );
		if ( prediction != nullptr )
		{
			String why = prediction->Refusal( action, base, now );
			out[String( get_path_to( prediction ) )] = why.is_empty() ? "predicts " + prediction->Cue().strip_edges() : why;
		}
	}
	return out;
}

int CbDirector::press( const String& action )
{
	return Predict( action, false );
}

int CbDirector::hold( const String& action )
{
	return Predict( action, true );
}

int CbDirector::Predict( const String& action, bool held )
{
	Node* local = get_local();
	if ( local == nullptr )
	{
		return 0;
	}
	double now = double( Time::get_singleton()->get_ticks_usec() ) / 1e6;
	cue::Context base = BaseContext();
	int predicted = 0;
	std::vector<ObjectID> ids = m_predictions;
	for ( ObjectID id : ids )
	{
		auto* prediction = Object::cast_to<CbPrediction>( ObjectDB::get_instance( id ) );
		if ( prediction == nullptr || prediction->Accepts( action, base, now, held ) == false )
		{
			continue;
		}
		String name = prediction->Cue().strip_edges();
		cue::Context context = CueContext( local, nullptr, Dictionary() );
		context.predicted = true;
		Shown shown;
		shown.cue = name;
		shown.at = now;
		shown.tick = m_tick;
		shown.changes = prediction->get_changes();
		shown.stance = prediction->get_stance().strip_edges();
		shown.stanceLayer = prediction->get_stance_layer().strip_edges();
		Play( name, context, nullptr, &shown.started );
		m_shown.push_back( std::move( shown ) );
		emit_signal( "predicted", name );
		predicted += 1;
	}
	return predicted;
}

void CbDirector::update()
{
	Index();
	cue::Context context = BaseContext();
	std::vector<uint64_t> ids = m_whiles;
	for ( uint64_t id : ids )
	{
		if ( Reaction* reaction = Live( id ) )
		{
			if ( auto hosted = m_hostOf.find( id ); hosted != m_hostOf.end() )
			{
				if ( auto* host = Object::cast_to<Node>( ObjectDB::get_instance( hosted->second ) ) )
				{
					ForStandIns( host, true, nullptr, nullptr, [&]() { reaction->Update( context ); } );
				}
				continue;
			}
			reaction->Update( context );
		}
	}
}

void CbDirector::_process( double delta )
{
	if ( m_effects != nullptr )
	{
		m_effects->Advance( delta );
	}
	if ( m_autoUpdate )
	{
		update();
	}
}

void CbDirector::_exit_tree()
{
	m_effects.reset(); // (drawn in the world it was in)
}

Effects* CbDirector::GetEffects()
{
	if ( m_effects == nullptr && is_inside_tree() )
	{
		m_effects = NewEffects( this );
	}
	return m_effects.get();
}

} // namespace cb::gd
