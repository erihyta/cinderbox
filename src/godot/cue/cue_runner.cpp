#include "cue_runner.h"

#include "cue_cooked.h"
#include "cue_director.h"
#include "cue_guard.h"
#include "cue_names.h"

#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/property_tweener.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <atomic>

using namespace godot;

namespace cb::gd
{

namespace
{
std::atomic<uint64_t> g_nextReaction{ 1 };
} // namespace

Reaction::Reaction( Node* origin, bool homeIsOrigin, const String& name )
	: m_id( g_nextReaction++ ), m_origin( origin ), m_homeIsOrigin( homeIsOrigin ), m_name( name )
{
}

String Reaction::Where( const Node* from ) const
{
	if ( m_origin == nullptr )
	{
		return m_name;
	}
	String path = from != nullptr && m_origin->is_inside_tree() && from->is_inside_tree() ? String( from->get_path_to( m_origin ) )
				  : m_origin->is_inside_tree()										   ? String( m_origin->get_path() )
																						   : String( m_origin->get_name() );
	return m_name.is_empty() ? path : path + "/" + m_name;
}

bool Reaction::Set( const String& name, const Variant& value )
{
#define CB_REACTION_SET( Type, word, member, initial )                                                                             \
	if ( name == #word )                                                                                                           \
	{                                                                                                                              \
		member = static_cast<Type>( value );                                                                                       \
		Changed();                                                                                                                 \
		return true;                                                                                                               \
	}
	CB_REACTION_SETTINGS( CB_REACTION_SET )
#undef CB_REACTION_SET
	return false;
}

Variant Reaction::Get( const String& name ) const
{
#define CB_REACTION_GET( Type, word, member, initial )                                                                             \
	if ( name == #word )                                                                                                           \
	{                                                                                                                              \
		return Variant( member );                                                                                                  \
	}
	CB_REACTION_SETTINGS( CB_REACTION_GET )
#undef CB_REACTION_GET
	return Variant();
}

Dictionary Reaction::Settings() const
{
	Dictionary out;
#define CB_REACTION_ALL( Type, word, member, initial ) out[#word] = Variant( member );
	CB_REACTION_SETTINGS( CB_REACTION_ALL )
#undef CB_REACTION_ALL
	return out;
}

void Reaction::Attach( CbDirector* director )
{
	if ( m_director == director )
	{
		return;
	}
	if ( m_director != nullptr )
	{
		m_director->Unregister( this );
	}
	m_director = director;
	if ( m_director != nullptr )
	{
		m_director->Register( this );
	}
}

bool Reaction::InTree() const
{
	return m_origin != nullptr && m_origin->is_inside_tree();
}

Node* Reaction::Home() const
{
	return m_homeIsOrigin || m_origin == nullptr ? m_origin : m_origin->get_parent();
}

void Reaction::End()
{
	if ( R().on == false )
	{
		return;
	}
	// Put back what it set, play its off animation, free its scene: nothing is left behind when a
	// reaction goes away while on (a world scene reloaded, an item put away).
	cue::Context context;
	context.director = m_director;
	R().on = false;
	Act( false, context );
}

void Reaction::Changed()
{
	m_parsed = false;
	if ( m_director != nullptr )
	{
		m_director->Reindex();
	}
}

bool Reaction::Parse()
{
	if ( m_parsed )
	{
		return m_valid;
	}
	m_parsed = true;
	m_tests.clear();
	m_valid = true;
	const String subject = String( m_subject );
	m_subjectNear = subject.is_empty() || subject == "^" || subject == "^^";
	for ( const NodePath& path : { m_subject, m_player, m_target, m_sceneParent, m_placeNode } )
	{
		m_valid &= cue::CheckPath( path, nullptr );
	}
	for ( int64_t i = 0; i < m_conditions.size(); ++i )
	{
		cue::Condition condition;
		m_valid &= cue::ParseCondition( m_conditions[i], condition, nullptr );
		m_tests.push_back( condition );
	}
	// Empty text compiles to an empty program; whether there is an expression is the text's to say.
	m_valid &= cue::ParseCondition( m_valueExpression, m_valueProgram, nullptr );
	m_valid &= cue::ParseCondition( m_volumeExpression, m_volumeProgram, nullptr );
	return m_valid;
}

bool Reaction::Refused( const String& method, const String& property )
{
	return ( method.is_empty() == false && cue::MethodAllowed( method ) == false ) ||
		   ( property.is_empty() == false && cue::PropertyAllowed( property ) == false );
}

Node* Reaction::Subject( const cue::Context& context ) const
{
	static const NodePath kOwnEntity( "^" );
	return cue::Resolve( m_subject.is_empty() ? kOwnEntity : m_subject, m_origin, context );
}

bool Reaction::Holds( const cue::Context& context, Node* subject, String* why ) const
{
	auto no = [&]( const String& reason ) {
		if ( why != nullptr )
		{
			*why = reason;
		}
		return false;
	};
	// Kind and template: what the director was told about the subject's entity.
	Node* entity = cue::EntityOf( subject, context.director );
	String kind = entity != nullptr ? String( entity->get_meta( cue::kKindMeta, "" ) ) : String();
	// (A player is a character too: one a person drives.)
	const bool kindHolds = kind == m_subjectKind || ( m_subjectKind == "character" && kind == "player" );
	if ( m_subjectKind.is_empty() == false && m_subjectKind != "any" && kindHolds == false )
	{
		return no( "the subject is " + ( kind.is_empty() ? String( "no entity" ) : "a " + kind ) + ", not a " + m_subjectKind );
	}
	String templateName = entity != nullptr ? String( entity->get_meta( cue::kTemplateMeta, "" ) ) : String();
	if ( m_subjectTemplate.is_empty() == false && templateName != m_subjectTemplate )
	{
		return no( "the subject's template is \"" + templateName + "\", not \"" + m_subjectTemplate + "\"" );
	}
	for ( int64_t i = 0; i < int64_t( m_tests.size() ); ++i )
	{
		String missing;
		double value = cue::Evaluate( m_tests[size_t( i )], m_origin, entity, context, &missing );
		if ( missing.is_empty() == false )
		{
			return no( "condition \"" + m_conditions[i] + "\": " + missing + " finds nothing" );
		}
		if ( value == 0.0 )
		{
			return no( "condition \"" + m_conditions[i] + "\" is false" );
		}
	}
	return true;
}

String Reaction::Refusal( const cue::Context& context, double now, bool rolled ) const
{
	if ( const_cast<Reaction*>( this )->Parse() == false )
	{
		return "a path or condition does not parse (see the node's warnings)";
	}
	if ( context.predicted && NeedsServer() )
	{
		return m_waitForServer ? String( "it waits for the server's cue (wait_for_server)" )
							   : String( "it waits for the server's cue: it uses the cue's point, end, value or other entity" );
	}
	Node* subject = Subject( context );
	if ( subject == nullptr )
	{
		return "the subject " + ( m_subject.is_empty() ? String( "^" ) : String( m_subject ) ) + " finds nothing";
	}
	// The cue names the subject on this reaction's side (a subject from the cue: any cue).
	bool atA = context.at != nullptr && subject == context.at;
	bool atB = context.other != nullptr && subject == context.other;
	bool named = m_eventSide == SIDE_A ? atA : m_eventSide == SIDE_B ? atB : ( atA || atB );
	if ( cue::FromCue( m_subject ) == false && named == false )
	{
		String side = m_eventSide == SIDE_A ? "at ($at)" : m_eventSide == SIDE_B ? "the other one ($other)" : "either one";
		return "the subject (" + String( subject->get_name() ) + ") is not " + side + " in this cue";
	}
	// A reaction inside an item's own scene that listens at whoever holds the item is the item's
	// answer to what its holder does: it hears only while the item is in use. Put away (on the hip,
	// on the back) it is silent, so every item can answer the same cue ("item.use") and only the
	// one in the hand does. (As a CbPrediction in an item's scene already is.)
	Node* own = cue::EntityOf( m_origin, context.director );
	// (What holds it: a stand-in's is its scope's, M303.2.)
	Node* ownHolder = own != nullptr && own == cue::CurrentSelf().self ? cue::CurrentSelf().holder
					  : own != nullptr && own->get_parent() != nullptr ? cue::EntityOf( own->get_parent(), context.director )
																		: nullptr;
	if ( own != nullptr && own != subject && ownHolder != nullptr && ownHolder == subject )
	{
		Dictionary state = own->get_meta( cue::kStateMeta, Dictionary() );
		if ( state.has( "in_use" ) && bool( state["in_use"] ) == false )
		{
			return "the item it is in is put away";
		}
	}
	String why;
	if ( Holds( context, subject, &why ) == false )
	{
		return why;
	}
	if ( m_cooldown > 0.0 && now - R().lastFired < m_cooldown )
	{
		return "cooling down";
	}
	if ( rolled )
	{
		return "the chance roll said no";
	}
	return String();
}

bool Reaction::NeedsServer() const
{
	if ( m_waitForServer || m_place == PLACE_EVENT_POINT || m_place == PLACE_EVENT_END || m_place == PLACE_BEAM )
	{
		return true;
	}
	auto fromOther = []( const NodePath& path ) { return path.get_name_count() > 0 && String( path.get_name( 0 ) ) == "$other"; };
	for ( const NodePath& path : { m_subject, m_player, m_target, m_sceneParent, m_placeNode } )
	{
		if ( fromOther( path ) )
		{
			return true;
		}
	}
	for ( int64_t i = 0; i < m_conditions.size(); ++i )
	{
		cue::Condition condition;
		if ( cue::ParseCondition( m_conditions[i], condition, nullptr ) && cue::ReadsTheCue( condition ) )
		{
			return true;
		}
	}
	// A value computed from the cue ("event.strength") is not known before the cue comes.
	for ( const String& expression : { m_valueExpression, m_volumeExpression } )
	{
		cue::Condition parsed;
		if ( cue::ParseCondition( expression, parsed, nullptr ) && cue::ReadsTheCue( parsed ) )
		{
			return true;
		}
	}
	return false;
}

// What `property` becomes: the value, or the value expression's, as the kind of thing the property
// holds (a bool for a bool, a whole number for an int, else a number).
Variant Reaction::Value( const cue::Context& context, const Variant& current ) const
{
	if ( m_valueExpression.strip_edges().is_empty() )
	{
		return m_value;
	}
	Node* entity = cue::EntityOf( Subject( context ), context.director );
	double value = cue::Evaluate( m_valueProgram, m_origin, entity, context );
	switch ( current.get_type() )
	{
		case Variant::BOOL:
			return value != 0.0;
		case Variant::INT:
			return int64_t( Math::round( value ) );
		default:
			return value;
	}
}

String Reaction::Explain( const cue::Context& context, double now ) const
{
	if ( m_when != WHEN_EVENT )
	{
		return "a \"while\": it follows its conditions, not cues";
	}
	String refusal = Refusal( context, now, false );
	if ( refusal.is_empty() == false )
	{
		return refusal;
	}
	String acts = "acts";
	if ( m_delay > 0.0 )
	{
		acts += " after " + String::num( m_delay, 2 ) + " s";
	}
	if ( m_chance < 1.0 )
	{
		acts += " (" + String::num_int64( int64_t( Math::round( m_chance * 100.0 ) ) ) + "% of the time)";
	}
	return acts;
}

bool Reaction::Fire( const cue::Context& context, double now, Started* started )
{
	if ( m_when != WHEN_EVENT )
	{
		return false;
	}
	if ( Parse() == false )
	{
		if ( m_warned == false )
		{
			m_warned = true;
			UtilityFunctions::push_warning( "CbReaction ", Where(), ": a path or condition does not parse; it will not act" );
		}
		return false;
	}
	bool rolled = m_chance < 1.0 && UtilityFunctions::randf() >= m_chance;
	if ( Refusal( context, now, rolled ).is_empty() == false )
	{
		return false;
	}
	// The cooldown (which keeps twenty props landing at once from stacking twenty sounds) starts now.
	R().lastFired = now;
	if ( started != nullptr )
	{
		started->reaction = m_id;
	}
	if ( m_delay > 0.0 && m_director != nullptr && m_director->is_inside_tree() )
	{
		// Later, with the cue's entities looked up again (they may be gone by then).
		uint64_t at = context.at != nullptr ? context.at->get_instance_id() : 0;
		uint64_t other = context.other != nullptr ? context.other->get_instance_id() : 0;
		Dictionary args = context.args.duplicate();
		args["point"] = context.point;
		args["end"] = context.end;
		// A guess's delay is numbered, so that taking the guess back can cancel it.
		uint64_t serial = 0;
		if ( started != nullptr )
		{
			serial = ++m_nextDelay;
			started->delayed = serial;
			m_guessedDelays[serial].started.reaction = started->reaction;
		}
		// (And who it acts for: a kind's reaction, for its stand-in.)
		const cue::Self& self = cue::CurrentSelf();
		args["cb_self"] = self.self != nullptr ? int64_t( self.self->get_instance_id() ) : int64_t( 0 );
		args["cb_holder"] = self.holder != nullptr ? int64_t( self.holder->get_instance_id() ) : int64_t( 0 );
		args["cb_host"] = self.host != nullptr ? int64_t( self.host->get_instance_id() ) : int64_t( 0 );
		m_director->Delay( m_id, m_delay, at, other, args, serial );
		return true;
	}
	Act( true, context, started );
	return true;
}

void Reaction::Delayed( uint64_t at, uint64_t other, Dictionary args, uint64_t serial )
{
	if ( m_director == nullptr )
	{
		return;
	}
	Started* started = nullptr;
	if ( serial != 0 )
	{
		auto guess = m_guessedDelays.find( serial );
		if ( guess == m_guessedDelays.end() )
		{
			return; // the guess was taken back before its time
		}
		if ( guess->second.kept )
		{
			m_guessedDelays.erase( guess );
		}
		else
		{
			guess->second.acted = true;
			started = &guess->second.started;
		}
	}
	cue::Context context;
	context.director = m_director;
	context.local = m_director->get_local();
	context.event = true;
	context.at = Object::cast_to<Node>( ObjectDB::get_instance( ObjectID( at ) ) );
	context.other = Object::cast_to<Node>( ObjectDB::get_instance( ObjectID( other ) ) );
	context.args = args;
	context.point = args.get( "point", Vector3() );
	context.end = args.get( "end", context.point );
	auto look = [&]( const char* key ) { return Object::cast_to<Node>( ObjectDB::get_instance( ObjectID( uint64_t( int64_t( args.get( key, 0 ) ) ) ) ) ); };
	if ( int64_t( args.get( "cb_self", 0 ) ) != 0 )
	{
		Node* self = look( "cb_self" );
		if ( self == nullptr )
		{
			return; // (its stand-in went in the meantime)
		}
		cue::SelfScope scope( self, look( "cb_holder" ), look( "cb_host" ) );
		Act( true, context, started );
		return;
	}
	Act( true, context, started );
}

void Reaction::TakeBack( const Started& started )
{
	if ( started.delayed != 0 )
	{
		auto guess = m_guessedDelays.find( started.delayed );
		if ( guess == m_guessedDelays.end() )
		{
			return;
		}
		Started done = guess->second.started;
		bool acted = guess->second.acted;
		m_guessedDelays.erase( guess );
		if ( acted )
		{
			done.delayed = 0;
			TakeBack( done );
		}
		return;
	}
	for ( ObjectID id : started.nodes )
	{
		if ( auto* node = Object::cast_to<Node>( ObjectDB::get_instance( id ) ) )
		{
			node->queue_free();
		}
	}
	if ( Effects* effects = started.effects.empty() || m_director == nullptr ? nullptr : m_director->GetEffects() )
	{
		for ( uint64_t effect : started.effects )
		{
			effects->Remove( effect );
		}
	}
	if ( auto* voice = Object::cast_to<Node>( ObjectDB::get_instance( started.voice ) );
		 voice != nullptr && int64_t( voice->get_meta( "cb_voice", 0 ) ) == started.voicePlay )
	{
		voice->call( "stop" ); // (still its sound: the voice stays, for the next)
	}
	auto* player = Object::cast_to<AnimationPlayer>( ObjectDB::get_instance( started.player ) );
	if ( player != nullptr && player->is_playing() && player->get_current_animation() == started.animation )
	{
		player->stop();
		if ( started.before.is_empty() == false && player->has_animation( started.before ) )
		{
			player->play( started.before );
		}
	}
	if ( auto* target = Object::cast_to<Node>( ObjectDB::get_instance( started.target ) ) )
	{
		// Unless something else has set it since (its blend still running counts as this one's).
		bool blending = R().tween.is_valid() && R().tween->is_running();
		if ( blending || target->get_indexed( started.property ) == started.set )
		{
			if ( blending )
			{
				R().tween->kill();
				R().tween.unref();
			}
			target->set_indexed( started.property, started.was );
		}
	}
}

void Reaction::Keep( const Started& started )
{
	auto guess = m_guessedDelays.find( started.delayed );
	if ( started.delayed == 0 || guess == m_guessedDelays.end() )
	{
		return;
	}
	if ( guess->second.acted )
	{
		m_guessedDelays.erase( guess );
	}
	else
	{
		guess->second.kept = true;
	}
}

namespace
{

// What a path names (M303.1): a node, or a part of a drawn look (the nearest node along the path that
// draws one, and the rest of the path: a part of it).
struct Aim
{
	godot::Node* node = nullptr;
	cb::gd::PartHost* host = nullptr;
	godot::Node* hostNode = nullptr;
	godot::String part;
	godot::ObjectID Id() const
	{
		godot::Node* n = node != nullptr ? node : hostNode;
		return n != nullptr ? godot::ObjectID( n->get_instance_id() ) : godot::ObjectID();
	}
	bool Is( const godot::ObjectID& id, const godot::String& onPart ) const
	{
		return Id() == id && part == onPart;
	}
	bool Empty() const
	{
		return node == nullptr && host == nullptr;
	}
};

Aim AimAt( const godot::NodePath& path, godot::Node* origin, const cue::Context& context )
{
	Aim aim;
	if ( path.is_empty() )
	{
		return aim;
	}
	aim.node = cue::Resolve( path, origin, context );
	if ( aim.node != nullptr )
	{
		return aim;
	}
	const int64_t count = path.get_name_count();
	for ( int64_t keep = count - 1; keep >= 1; --keep )
	{
		godot::String prefix, rest;
		for ( int64_t i = 0; i < count; ++i )
		{
			godot::String& into = i < keep ? prefix : rest;
			into += ( into.is_empty() ? godot::String() : godot::String( "/" ) ) + godot::String( path.get_name( i ) );
		}
		godot::Node* base = cue::Resolve( godot::NodePath( prefix ), origin, context );
		cb::gd::PartHost* host = base != nullptr ? cb::gd::PartHostOf( base ) : nullptr;
		if ( host != nullptr && host->HasPart( rest ) )
		{
			aim.host = host;
			aim.hostNode = base;
			aim.part = rest;
			return aim;
		}
		if ( base != nullptr )
		{
			break; // (a node that draws no look: the path names nothing)
		}
	}
	return aim;
}

} // namespace

void Reaction::Update( const cue::Context& context )
{
	if ( m_when != WHEN_WHILE )
	{
		return;
	}
	if ( Parse() == false )
	{
		if ( m_warned == false )
		{
			m_warned = true;
			UtilityFunctions::push_warning( "CbReaction ", Where(), ": a path or condition does not parse; it will not act" );
		}
		return;
	}
	Node* subject = Subject( context );
	bool on = subject != nullptr && Holds( context, subject );
	// Still on, but what it acts on is another node now (another item in the hand): end there first.
	if ( on && R().on )
	{
		const Aim target = AimAt( m_target, m_origin, context );
		const Aim player = AimAt( m_player, m_origin, context );
		bool moved = ( R().haveOriginal && ( target.Empty() || target.Is( R().onTarget, R().onPart ) == false ) ) ||
					 ( R().onPlayer.is_valid() && ( player.Empty() || player.Is( R().onPlayer, R().onPlayerPart ) == false ) );
		// Its scene too: a prompt above "$local@pickup.target" moves to the next item in reach.
		if ( m_sceneParent.is_empty() == false )
		{
			auto* spawned = Object::cast_to<Node>( ObjectDB::get_instance( R().spawned ) );
			const Aim parent = AimAt( m_sceneParent, m_origin, context );
			Node* now = parent.node != nullptr ? parent.node : parent.hostNode;
			if ( Effects* effects = R().effect != 0 && m_director != nullptr ? m_director->GetEffects() : nullptr )
			{
				moved |= effects->AnchorOf( R().effect ) != ( now != nullptr ? ObjectID( now->get_instance_id() ) : ObjectID() );
			}
			else
			{
				moved |= ( spawned != nullptr ? spawned->get_parent() : nullptr ) != now;
			}
		}
		if ( moved )
		{
			R().on = false;
			Act( false, context );
		}
	}
	if ( on != R().on )
	{
		R().on = on;
		Act( on, context );
	}
	else if ( on && R().haveOriginal && m_valueExpression.strip_edges().is_empty() == false )
	{
		// Still on: the property follows its expression (a health bar follows the health).
		if ( auto* target = Object::cast_to<Node>( ObjectDB::get_instance( R().onTarget ) ) )
		{
			Variant value = Value( context, R().original );
			if ( value != R().lastSet )
			{
				R().lastSet = value;
				if ( PartHost* host = R().onPart.is_empty() ? nullptr : PartHostOf( target ) )
				{
					host->SetPart( R().onPart, m_property, value );
				}
				else
				{
					SetProperty( target, NodePath( m_property ).get_as_property_path(), value );
				}
			}
		}
	}
}

Reaction::Run& Reaction::R() const
{
	const cue::Self& self = cue::CurrentSelf();
	return m_runs[self.self != nullptr ? uint64_t( self.self->get_instance_id() ) : 0];
}

void Reaction::Forget( uint64_t self )
{
	auto run = m_runs.find( self );
	if ( run == m_runs.end() )
	{
		return;
	}
	if ( auto* spawned = Object::cast_to<Node>( ObjectDB::get_instance( run->second.spawned ) ) )
	{
		spawned->queue_free();
	}
	if ( Effects* effects = run->second.effect != 0 && m_director != nullptr ? m_director->GetEffects() : nullptr )
	{
		effects->Remove( run->second.effect );
	}
	m_runs.erase( run );
}

void Reaction::FireAlone()
{
	cue::Context context;
	context.director = m_director;
	context.local = m_director != nullptr ? m_director->get_local() : nullptr;
	Act( true, context );
}

void Reaction::SetOn( bool on )
{
	if ( on == R().on )
	{
		return;
	}
	cue::Context context;
	context.director = m_director;
	context.local = m_director != nullptr ? m_director->get_local() : nullptr;
	R().on = on;
	Act( on, context );
}

Node* Reaction::PlaySound( Node* parent, bool global, const Vector3& where, double gain, const Transform3D& frame )
{
	// The items' cooked sound (M302: a WAV the reader checked); else the game's own, or the pack's.
	Ref<AudioStream> stream = cooked_looks::Sound( m_sound );
	stream = stream.is_valid() ? stream : Ref<AudioStream>( ResourceLoader::get_singleton()->load( m_sound, "AudioStream" ) );
	if ( stream.is_null() || parent == nullptr )
	{
		return nullptr;
	}
	// Where it is heard: where it was made (a voice does not follow what made it).
	Vector3 at = where;
	if ( global == false )
	{
		auto* spatial = Object::cast_to<Node3D>( parent );
		at = spatial != nullptr && spatial->is_inside_tree() ? spatial->get_global_transform().xform( frame.xform( m_offset ) ) : frame.xform( m_offset );
	}
	const double volume = m_volumeDb + UtilityFunctions::linear_to_db( gain );
	const double pitch = std::max( 0.01, m_pitchScale + UtilityFunctions::randf_range( -m_pitchJitter, m_pitchJitter ) );
	if ( m_director != nullptr )
	{
		// The voice pool (M303.2): no node of its own.
		return m_director->PlayVoice( stream, at, volume, pitch, m_bus, m_maxDistance );
	}
	// (No director, a reaction fired alone: a player of its own, as before.)
	auto* player = memnew( AudioStreamPlayer3D );
	player->set_stream( stream );
	player->set_volume_db( float( volume ) );
	player->set_pitch_scale( float( pitch ) );
	if ( m_bus.is_empty() == false )
	{
		player->set_bus( m_bus );
	}
	if ( m_maxDistance > 0.0 )
	{
		player->set_max_distance( float( m_maxDistance ) );
	}
	parent->add_child( player );
	if ( global && player->is_inside_tree() )
	{
		player->set_global_position( where );
	}
	else
	{
		player->set_position( frame.xform( m_offset ) );
	}
	player->connect( "finished", Callable( player, "queue_free" ) );
	player->play();
	return player;
}

Variant Reaction::SetProperty( Node* target, const NodePath& path, const Variant& wanted )
{
	Variant value = wanted;
	if ( Within( target, m_property, value ) == false )
	{
		return target->get_indexed( path ); // (nothing a package may set)
	}
	if ( R().tween.is_valid() )
	{
		R().tween->kill();
		R().tween.unref();
	}
	// Numbers, vectors and colours can blend; anything else changes at once.
	Variant::Type type = value.get_type();
	bool blends = type == Variant::INT || type == Variant::FLOAT || type == Variant::VECTOR2 || type == Variant::VECTOR3 ||
				  type == Variant::COLOR || type == Variant::QUATERNION || type == Variant::BASIS;
	if ( m_blendTime > 0.0 && blends && target->is_inside_tree() )
	{
		R().tween = target->create_tween();
		R().tween->tween_property( target, NodePath( m_property ), value, m_blendTime );
		return value;
	}
	target->set_indexed( path, value );
	return value;
}

void Reaction::Act( bool on, const cue::Context& context, Started* started )
{
	bool event = m_when == WHEN_EVENT;
	bool refused = Refused( m_method, m_property );

	// Animation: the one for on; for a "while" ending, the off one (where the on one played).
	String animation = on ? m_animation : m_animationOff;
	// (M303.1) A drawn look's player part: its animations played by the look.
	Aim playerPart = on ? AimAt( m_player, m_origin, context ) : Aim();
	if ( on == false && R().onPlayerPart.is_empty() == false )
	{
		playerPart.hostNode = Object::cast_to<Node>( ObjectDB::get_instance( R().onPlayer ) );
		playerPart.host = playerPart.hostNode != nullptr ? PartHostOf( playerPart.hostNode ) : nullptr;
		playerPart.part = R().onPlayerPart;
	}
	if ( playerPart.host != nullptr )
	{
		if ( on && event == false )
		{
			R().onPlayer = playerPart.Id();
			R().onPlayerPart = playerPart.part;
		}
		if ( animation.is_empty() == false )
		{
			playerPart.host->PlayPart( playerPart.part, animation );
		}
		else if ( on == false )
		{
			playerPart.host->StopPart( playerPart.part );
		}
		if ( on == false )
		{
			R().onPlayer = ObjectID();
			R().onPlayerPart = String();
		}
	}
	auto* player = playerPart.host != nullptr ? nullptr
			   : on					   ? Object::cast_to<AnimationPlayer>( cue::Resolve( m_player, m_origin, context ) )
									   : Object::cast_to<AnimationPlayer>( ObjectDB::get_instance( R().onPlayer ) );
	if ( on && event == false && playerPart.host == nullptr )
	{
		R().onPlayer = player != nullptr ? ObjectID( player->get_instance_id() ) : ObjectID();
	}
	if ( on == false && playerPart.host == nullptr )
	{
		R().onPlayer = ObjectID();
	}
	if ( player != nullptr && animation.is_empty() == false && player->has_animation( animation ) )
	{
		if ( started != nullptr )
		{
			started->player = ObjectID( player->get_instance_id() );
			started->animation = animation;
			started->before = player->is_playing() ? String( player->get_current_animation() ) : String();
		}
		player->stop();
		player->play( animation );
	}
	else if ( player != nullptr && on == false && m_animationOff.is_empty() && player->get_current_animation() == m_animation )
	{
		player->stop(); // no off animation: the on one ends with the "while"
	}

	// A drawn look's part (M303.1): set, put back and called through the look.
	Aim targetPart = on ? AimAt( m_target, m_origin, context ) : Aim();
	if ( on == false && R().onPart.is_empty() == false )
	{
		targetPart.hostNode = Object::cast_to<Node>( ObjectDB::get_instance( R().onTarget ) );
		targetPart.host = targetPart.hostNode != nullptr ? PartHostOf( targetPart.hostNode ) : nullptr;
		targetPart.part = R().onPart;
	}
	if ( targetPart.host != nullptr && refused == false )
	{
		PartHost* host = targetPart.host;
		if ( m_property.is_empty() == false )
		{
			if ( on )
			{
				if ( event == false && R().haveOriginal == false )
				{
					R().original = host->GetPart( targetPart.part, m_property );
					R().haveOriginal = true;
					R().onTarget = targetPart.Id();
					R().onPart = targetPart.part;
				}
				R().lastSet = Value( context, event ? host->GetPart( targetPart.part, m_property ) : R().original );
				host->SetPart( targetPart.part, m_property, R().lastSet );
			}
			else if ( R().haveOriginal )
			{
				host->SetPart( targetPart.part, m_property, R().original );
			}
		}
		if ( on && m_method.is_empty() == false )
		{
			host->CallPart( targetPart.part, m_method, m_methodArgs );
		}
	}
	if ( on == false && targetPart.host != nullptr )
	{
		R().haveOriginal = false;
		R().onTarget = ObjectID();
		R().onPart = String();
	}
	// Property: set it; a "while" puts back what was there when it ends (on the node it set).
	Node* target = targetPart.host != nullptr ? nullptr
				   : on						  ? cue::Resolve( m_target, m_origin, context )
											  : Object::cast_to<Node>( ObjectDB::get_instance( R().onTarget ) );
	if ( target != nullptr && m_property.is_empty() == false && refused == false )
	{
		NodePath path = NodePath( m_property ).get_as_property_path();
		if ( on )
		{
			if ( event == false && R().haveOriginal == false )
			{
				R().original = target->get_indexed( path );
				R().haveOriginal = true;
				R().onTarget = ObjectID( target->get_instance_id() );
			}
			R().lastSet = Value( context, event ? target->get_indexed( path ) : R().original );
			if ( started != nullptr && event )
			{
				started->target = ObjectID( target->get_instance_id() );
				started->property = path;
				started->was = target->get_indexed( path );
			}
			const Variant set = SetProperty( target, path, R().lastSet );
			if ( started != nullptr && event )
			{
				started->set = set;
			}
		}
		else if ( R().haveOriginal )
		{
			SetProperty( target, path, R().original );
		}
	}
	if ( on == false )
	{
		R().haveOriginal = false;
		R().onTarget = ObjectID();
	}
	// Method: with its arguments ("restart", "play" ["slash"], "set_visible" [false]).
	if ( on && target != nullptr && m_method.is_empty() == false && refused == false && target->has_method( m_method ) )
	{
		if ( m_methodArgs.size() <= target->get_method_argument_count( m_method ) )
		{
			target->callv( m_method, m_methodArgs );
		}
		else if ( m_warned == false )
		{
			m_warned = true;
			UtilityFunctions::push_warning( "CbReaction ", Where(), ": ", m_method, " takes fewer arguments than method_args has" );
		}
	}

	// Screen effects: the viewer's, so the director hands them to whoever draws the screen.
	if ( on && event && HasScreenEffect() )
	{
		if ( auto* director = Object::cast_to<CbDirector>( context.director ) )
		{
			director->emit_signal( "screen_effect", m_shake, m_shakeTime, m_flashColor, m_flashTime );
		}
	}

	// Where a scene and a sound go (M303.1: a drawn look's part too: under the look, where the part is).
	Node* parent = nullptr;
	bool inPart = false;
	Transform3D partFrame;
	// A scene drawn from its look (the director's effects) needs no node, nor does a sound: only a
	// scene built as nodes does.
	auto* director = Object::cast_to<CbDirector>( context.director );
	Effects* effects = director != nullptr && on && m_scene.is_empty() == false ? director->GetEffects() : nullptr;
	const bool drawn = effects != nullptr && effects->Drawn( m_scene );
	const bool makes = on && m_scene.is_empty() == false && drawn == false;
	String followPart; // (what a drawn scene follows: the parent, and its part when it is a part host)
	if ( m_sceneParent.is_empty() )
	{
		parent = Home();
		// (A kind's reaction, for a stand-in: where the stand-in is.)
		if ( cue::CurrentSelf().self != nullptr && cue::EntityOf( m_origin, context.director ) == cue::CurrentSelf().self )
		{
			parent = cue::CurrentSelf().self;
			inPart = true;
		}
	}
	else
	{
		const Aim aim = AimAt( m_sceneParent, m_origin, context );
		parent = aim.node != nullptr ? aim.node : aim.hostNode;
		followPart = aim.host != nullptr ? aim.part : String();
		Transform3D global;
		inPart = aim.host != nullptr && aim.host->PartTransform( aim.part, global, partFrame );
		// (A person's socket, M305.3: what rides along with it goes under a node made for it.)
		Transform3D frame;
		if ( Node* anchor = makes && aim.host != nullptr ? aim.host->AnchorOf( aim.part, frame ) : nullptr )
		{
			parent = anchor;
			partFrame = frame;
			inPart = true;
		}
	}
	bool global = false;
	Transform3D where;
	// Where a node or a drawn look's part is in the world (false: nothing there).
	auto placeAt = [&]( const NodePath& path, Transform3D& out ) -> bool {
		const Aim aim = AimAt( path, m_origin, context );
		Transform3D inHost;
		if ( aim.host != nullptr )
		{
			return aim.host->PartTransform( aim.part, out, inHost );
		}
		if ( PartHost* standIn = aim.node != nullptr && aim.node->is_inside_tree() == false ? PartHostOf( aim.node ) : nullptr )
		{
			return standIn->PartTransform( String(), out, inHost ); // (a stand-in, M303.2: where it is drawn)
		}
		if ( auto* at = Object::cast_to<Node3D>( aim.node ) )
		{
			out = at->get_global_transform();
			return true;
		}
		return false;
	};
	switch ( m_place )
	{
		case PLACE_EVENT_POINT:
		case PLACE_EVENT_END:
			global = context.event;
			where.origin = ( m_place == PLACE_EVENT_END ? context.end : context.point ) + m_offset;
			break;
		case PLACE_NODE:
			if ( Transform3D at; placeAt( m_placeNode, at ) )
			{
				// Where the node is and how it is turned, then (M296: its rotation too; it stays there).
				global = true;
				where.basis = at.basis.orthonormalized();
				where.origin = at.origin + m_offset;
			}
			break;
		case PLACE_BEAM:
		{
			// A one-metre scene along its -Z, stretched from place_node (or the cue point) to the end.
			Transform3D at;
			const bool there = placeAt( m_placeNode, at );
			Vector3 from = ( there ? at.origin : context.point ) + m_offset;
			Vector3 along = context.end - from;
			real_t length = along.length();
			if ( length > 0.01f )
			{
				Vector3 up = Math::abs( along.normalized().y ) < 0.99f ? Vector3( 0, 1, 0 ) : Vector3( 1, 0, 0 );
				where.basis = Basis::looking_at( along, up ).scaled_local( Vector3( 1, 1, length ) );
			}
			where.origin = from;
			global = context.event;
			break;
		}
		case PLACE_FOLLOW:
			parent = Subject( context );
			followPart = String();
			break;
		case PLACE_PARENT:
		default:
			break;
	}
	// What a drawn scene goes with: where it happened, or what it follows (taken before a part host
	// out of the tree is traded for what holds it, or a sound is put where the part is).
	const bool stays = global;
	Node* follow = global ? nullptr : parent;
	const Transform3D placed = where;
	if ( PartHost* host = parent != nullptr && parent->is_inside_tree() == false ? PartHostOf( parent ) : nullptr )
	{
		Transform3D frame, inHost;
		if ( makes == false && host->PartTransform( String(), frame, inHost ) )
		{
			// A sound, or a scene drawn: no node needed. A sound is heard where the part is (a voice
			// follows nothing), or where it happened; a person or a stand-in out of the tree stays out.
			if ( global == false )
			{
				global = true;
				where = Transform3D( Basis(), ( frame * ( inPart ? partFrame : Transform3D() ) ).xform( m_offset ) );
			}
		}
		// A stand-in (M303.2) or a person (M305.3) is out of the tree: under what holds it (or in the
		// tree now), where the part is.
		else if ( Node* by = host->HeldBy( frame ) )
		{
			parent = by;
			partFrame = frame * partFrame;
			inPart = true;
		}
	}
	if ( global )
	{
		parent = context.director != nullptr ? context.director : parent; // stays where it happened
	}

	// Scene: drawn where it happened or following what it rides along with (no node), or added under
	// the parent; a cue's goes after its lifetime, a "while"'s when it ends.
	if ( m_scene.is_empty() == false )
	{
		if ( on && drawn )
		{
			const uint64_t made = stays		   ? effects->Make( m_scene, placed, nullptr, String(), event ? m_sceneLifetime : 0.0 )
								  : follow != nullptr ? effects->Make( m_scene, Transform3D( Basis(), m_offset ), follow, followPart,
																	   event ? m_sceneLifetime : 0.0 )
													  : 0;
			if ( made != 0 && event == false )
			{
				R().effect = made;
			}
			else if ( made != 0 && started != nullptr )
			{
				started->effects.push_back( made );
			}
		}
		else if ( on )
		{
			// Built from the items' cooked look of it (M302); else the scene, checked first (a scene with
			// anything but listed nodes and data is not added).
			Node* spawned = parent != nullptr ? cooked_looks::Build( m_scene ) : nullptr;
			if ( spawned == nullptr && parent != nullptr )
			{
				Ref<PackedScene> packed = ResourceLoader::get_singleton()->load( m_scene, "PackedScene" );
				spawned = cue::Instantiate( packed );
			}
			if ( spawned != nullptr )
			{
				// What a reaction adds is an effect: a flash, a tracer, a puff. It casts no shadow,
				// whatever its scene says.
				TypedArray<Node> parts = spawned->find_children( "*", "GeometryInstance3D", true, false );
				parts.push_back( spawned );
				for ( int i = 0; i < parts.size(); ++i )
				{
					if ( auto* part = Object::cast_to<GeometryInstance3D>( parts[i] ) )
					{
						part->set_cast_shadows_setting( GeometryInstance3D::SHADOW_CASTING_SETTING_OFF );
					}
				}
				parent->add_child( spawned );
				if ( auto* spatial = Object::cast_to<Node3D>( spawned ) )
				{
					if ( global )
					{
						spatial->set_global_transform( where );
					}
					else if ( inPart )
					{
						spatial->set_transform( partFrame * Transform3D( Basis(), m_offset ) );
					}
					else
					{
						spatial->set_position( m_offset );
					}
				}
				// One-shot particles start over, so the burst plays.
				TypedArray<Node> particles = spawned->find_children( "*", "GPUParticles3D", true, false );
				if ( auto* self = Object::cast_to<GPUParticles3D>( spawned ) )
				{
					particles.push_back( self );
				}
				for ( int64_t i = 0; i < particles.size(); ++i )
				{
					if ( auto* emitter = Object::cast_to<GPUParticles3D>( particles[i] ) )
					{
						emitter->restart();
					}
				}
				if ( event )
				{
					if ( started != nullptr )
					{
						started->nodes.push_back( ObjectID( spawned->get_instance_id() ) );
					}
					if ( m_sceneLifetime > 0.0 && spawned->is_inside_tree() )
					{
						Ref<SceneTreeTimer> timer = spawned->get_tree()->create_timer( m_sceneLifetime );
						timer->connect( "timeout", Callable( spawned, "queue_free" ) );
					}
				}
				else
				{
					R().spawned = spawned->get_instance_id();
				}
			}
		}
		else
		{
			if ( auto* spawned = Object::cast_to<Node>( ObjectDB::get_instance( R().spawned ) ) )
			{
				spawned->queue_free();
				R().spawned = ObjectID();
			}
			if ( Effects* own = R().effect != 0 && director != nullptr ? director->GetEffects() : nullptr )
			{
				own->Remove( R().effect );
			}
			R().effect = 0;
		}
	}

	// Sound: once, where the scene would go.
	if ( on && m_sound.is_empty() == false )
	{
		// volume_expression is a factor on top of volume_db: 0 is silent (nothing is played), 1 is
		// as loud as volume_db says, and no louder than four times that.
		double gain = 1.0;
		if ( m_volumeExpression.strip_edges().is_empty() == false )
		{
			Node* entity = cue::EntityOf( Subject( context ), context.director );
			gain = Math::clamp( cue::Evaluate( m_volumeProgram, m_origin, entity, context ), 0.0, 4.0 );
		}
		if ( gain > 0.0 )
		{
			Node* sound = PlaySound( parent, global, where.origin, gain, inPart ? partFrame : Transform3D() );
			if ( sound != nullptr && started != nullptr )
			{
				if ( CbDirector::IsVoice( sound ) )
				{
					// (Which play of it: a voice is soon another sound's.)
					started->voice = ObjectID( sound->get_instance_id() );
					started->voicePlay = int64_t( sound->get_meta( "cb_voice", 0 ) );
				}
				else
				{
					started->nodes.push_back( ObjectID( sound->get_instance_id() ) );
				}
			}
		}
	}
}

} // namespace cb::gd
