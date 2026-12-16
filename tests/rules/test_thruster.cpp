// Compare the shipped sheet with a generated definition, with no Luau linked.
#include "held_force.h"
#include "hybrid_session.h"
#include "map.h"
#include "protocol.h"
#include "rollback.h"
#include "sheet_parts.h"
#include "sheet_v1.h"
#include "box3d/box3d.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace
{
using namespace cb;
using namespace cb::rules;
using Bytes = std::vector<uint8_t>;
using Program = std::shared_ptr<const Motions>;
constexpr size_t ticks = 120;
constexpr size_t batch = 6;

void Check( bool ok, const std::string& why, size_t t = 0 )
{
	if ( !ok )
	{
		std::fprintf( stderr, "thruster at sample %zu: %s\n", t, why.c_str() );
		std::exit( 1 );
	}
}

Program Reference( const char* path, std::string& baked )
{
	std::ifstream input( path );
	const std::string text{ std::istreambuf_iterator<char>( input ), {} };
	Check( !text.empty(), "missing reference sheet" );
	sheet::OwnerParts parts;
	parts.sheets.push_back( { "rules/thruster.cbsheet", {} } );
	auto read = [&]( const std::string& name, std::string& out ) {
		out = text;
		return name == parts.sheets.front().path;
	};
	std::string error;
	const bool ok = sheet::MotionsFromParts( parts, read, baked, error );
	Check( ok, error );
	ModSchema schema;
	sheet::Strings errors;
	for ( const auto& d : sheet::ReadDeclarations( text, errors ) )
	{
		if ( d.kind == sheet::Declaration::Kind::Action )
		{
			schema.actions.push_back( { d.name, 0, d.key } );
		}
		if ( d.kind == sheet::Declaration::Kind::Field )
		{
			Check( d.type == "bool", "unexpected reference field" );
			schema.fields.push_back( { d.name, BoardType::Bool, BoardScope::Entity, 0 } );
		}
	}
	Check( errors.empty() && schema.actions.size() == 1 && schema.actions.front().key == "Y" && schema.fields.size() == 1,
		   "reference schema" );
	schema.motionSets.push_back( { "props", forceKind, baked } );
	const auto motions = CompileMotions( schema, error );
	Check( motions && error.empty() && motions->list.size() == 3, "reference compile " + error );
	return motions;
}

Program Generated( const Bytes& bytes )
{
	const auto defs = Decode( bytes );
	Check( defs && defs->force && !defs->condition && !defs->award, "expected one held force" );
	ModSchema schema;
	const auto motions = BindHeldForce( *defs->force, schema );
	Check( motions && schema.actions.front().key == "Y" && motions->list.size() == 3, "generated schema" );
	Check( !BindHeldForce( *defs->force, schema ), "slot collision" );
	return motions;
}

LevelLayout Layout()
{
	LevelLayout map;
	map.name = "held force";
	map.spawnCenter = { 0, 1.5f, 0 };
	map.spawnRadius = 2;
	map.statics.push_back( { { 0, -0.5f, 0 }, { 100, 0.5f, 100 }, 0, 0 } );
	EntityTemplate prop;
	prop.name = forceKind;
	auto q = []( float n ) { return MapQuantize( n, kMapPositionScale ); };
	prop.components.push_back( { Fnv32( "Shape" ), {
		{ Fnv32( "kind" ), { int32_t( ShapeKind::Box ) } },
		{ Fnv32( "size" ), { q( 0.24f ), q( 0.24f ), q( 0.46f ) } }
	} } );
	prop.components.push_back( { Fnv32( "Material" ), { { Fnv32( "mass" ), { q( 1.0f ) } } } } );
	map.templates.push_back( prop );
	prop.name = "fixture.block";
	prop.components[1].fields[0].raw[0] = q( 2.0f );
	map.templates.push_back( prop );
	QuantizeLayout( map );
	return map;
}

// Initial join and spawn happen before the common input recording.
using Props = std::array<uint32_t, 4>;
Props Setup( Simulation& sim, bool weld )
{
	InputFrame frame;
	frame.events = { { PlayerEventType::Join, 0 }, { PlayerEventType::Join, 1 } };
	sim.Step( frame );
	frame.events.clear();
	const int bodies = weld ? 4 : 3;
	for ( int i = 0; i < bodies; ++i )
	{
		SimCommand spawn;
		spawn.type = CommandType::Spawn;
		spawn.value = i == 3 ? 1 : 0;
		spawn.target = i < 2 ? sim.PlayerNetId( PlayerSlot( i ) ) : 0;
		spawn.index = uint16_t( i == 1 ? 16384 : 49152 ); // -X and +X
		spawn.a = { 0, 0.12f, i == 0 ? 6.0f : i == 1 ? -6.0f : 10.0f };
		if ( i == 3 )
		{
			spawn.a = { 0.46f, 0.12f, 6.0f };
		}
		frame.commands.push_back( spawn );
	}
	for ( int i = 0; i < 23; ++i )
	{
		frame.tick = sim.Tick();
		sim.Step( frame );
		frame.commands.clear();
	}
	Props ids{};
	size_t count = 0;
	for ( const auto& r : sim.Entities() )
	{
		if ( sim.FindEntity( r.netId ).has<TemplateRef>() )
		{
			Check( count < ids.size(), "unexpected prop" );
			ids[count++] = r.netId;
		}
	}
	Check( count == size_t( bodies ), "missing prop" );
	if ( weld )
	{
		// Supply the same confirmed joint event a follower would receive.
		PhysicsEvent joint;
		joint.type = PhysicsEventType::Join;
		joint.netId = ids[0];
		joint.owner = ids[3];
		joint.mode = uint8_t( BodyJoint::Weld );
		joint.at.z = -0.23f;
		frame.physics.push_back( joint );
		sim.SetFollowsPhysics( true );
	}
	frame.tick = sim.Tick();
	sim.Step( frame );
	sim.SetFollowsPhysics( false );
	if ( weld )
	{
		Check( b3Body_GetJointCount( sim.BodyOf( sim.FindEntity( ids[0] ).get<PhysicsBody>() ) ) == 1, "missing weld" );
	}
	return ids;
}

using Flags = std::array<int32_t, 3>;
Flags Firing( Simulation& sim, const Props& ids )
{
	return { sim.BoardValue( ids[0], 0 ), sim.BoardValue( ids[1], 0 ), sim.BoardValue( ids[2], 0 ) };
}

struct Sample
{
	uint64_t physics, gameplay, predicted, hybrid;
	Flags firing;
	Bytes wire;
	bool operator==( const Sample& ) const = default;
};

std::vector<Sample> Run( const Program& motions, const std::vector<InputFrame>& frames, const char* label, bool weld )
{
	SimConfig config;
	config.fields = 1;
	config.motions = 3;
	config.physicsArenaMB = 64;
	config.spawnLifetimeSeconds = 0;
	const auto map = Layout();
	auto server = std::make_unique<Simulation>( config, map );
	server->SetMotions( motions );
	const Props ids = Setup( *server, weld );
	Bytes initial;
	server->SavePortable( initial );
	auto hybrid = std::make_unique<HybridSession>( config, 0, 24, map );
	auto rollback = std::make_unique<RollbackSession>( config, 0, 12, 12, map );
	for ( Simulation* client : { &hybrid->Sim(), &rollback->Sim() } )
	{
		client->SetMotions( motions );
		Check( client->LoadPortable( initial ), "initial snapshot" );
	}
	hybrid->Start();
	Snapshot reset;
	rollback->Sim().Save( reset );
	rollback->Reset( reset, {} );
	std::unique_ptr<Simulation> late;
	net::FrameCodec encoder, decoder;
	encoder.Reset( {} );
	decoder.Reset( {} );
	std::vector<Sample> trace;
	size_t events = 0, total = 0, wrongPredictions = 0;
	Bytes state;
	for ( size_t i = 0; i < frames.size(); ++i )
	{
		const auto& f = frames[i];
		Check( server->Tick() == f.tick, "frame alignment", i );
		if ( i % batch == 0 )
		{
			server->SaveState( state, true );
		}
		server->Step( f );
		const auto physics = server->PhysicsHash();
		const auto gameplay = server->ComputeHash();
		const Flags firing = Firing( *server, ids );
		Check( firing == Flags{ int( f.inputs[0].actions & 1 ), int( f.inputs[1].actions & 1 ), 0 }, "owner or firing state", i );
		if ( i == 20 )
		{
			Check( server->EntityTransform( ids[0] )->position.x > 0.5f && server->EntityTransform( ids[1] )->position.x < -0.1f &&
				   std::abs( server->EntityTransform( ids[2] )->position.x ) < 0.05f, "directions or idle prop" );
			Check( !weld || server->EntityTransform( ids[3] )->position.x > 0.95f, "welded block did not move" );
		}

		// Delta-code the real hybrid inputs. No character input or guessed thrust reaches physics here.
		const auto& made = server->PhysicsMade();
		for ( const auto& event : made.physics )
		{
			events += event.type == PhysicsEventType::EntityKey ? 1u : 0u;
		}
		Bytes bytes;
		ByteWriter out( bytes );
		encoder.EncodeBody( made, out, false );
		total += bytes.size();
		ByteReader in( bytes.data(), bytes.size() );
		InputFrame received;
		Check( decoder.DecodeBody( in, received ) && in.AtEnd() && received.tick == f.tick, "hybrid frame decode", i );
		Check( hybrid->Predict( f.inputs[0] ), "hybrid prediction", i );
		Check( hybrid->AddFrame( received ), "hybrid frame queue", i );
		hybrid->AddChecksum( f.tick, physics );
		Check( hybrid->AdvancePhysics( f.tick + 1 ) == 1 && hybrid->Sim().PhysicsHash() == physics &&
			   Firing( hybrid->Sim(), ids ) == firing, "hybrid physics or firing", i );

		if ( i == 16 )
		{
			// Join while both buttons are held. No replay of the press is available.
			Bytes image;
			server->SavePortable( image );
			late = std::make_unique<Simulation>( config, map );
			late->SetMotions( motions );
			Check( late->LoadPortable( image ) && firing == Flags{ 1, 1, 0 }, "active join" );
			late->SetFollowsPhysics( true );
		}
		else if ( late )
		{
			late->Step( received );
		}
		if ( late )
		{
			Check( late->PhysicsHash() == physics && Firing( *late, ids ) == firing, "late join divergence", i );
		}

		// Inputs-model prediction repeats remote input. Delay confirmation so
		// the remote press and release really require rollback.
		Check( rollback->AdvanceOne( f.inputs[0] ), "inputs prediction stalled", i );
		const auto prediction = rollback->Sim().ComputeHash();
		wrongPredictions += Firing( rollback->Sim(), ids ) != firing ? 1u : 0u;
		if ( ( i + 1 ) % batch == 0 )
		{
			for ( size_t j = i + 1 - batch; j <= i; ++j )
			{
				rollback->AddAuthoritativeFrame( frames[j] );
			}
			rollback->Reconcile();
			Check( rollback->Sim().ComputeHash() == gameplay && rollback->Sim().PhysicsHash() == physics &&
				   Firing( rollback->Sim(), ids ) == firing, "rollback correction", i );
			hybrid->AddState( f.tick + 1 - batch, state.data(), state.size() );
			hybrid->Reconcile();
		}
		trace.push_back( { physics, gameplay, prediction, hybrid->Sim().ComputeHash(), firing, std::move( bytes ) } );
	}
	const auto& rs = rollback->GetStats();
	const auto& hs = hybrid->GetStats();
	Check( events == 8 && wrongPredictions && rs.rollbacks && rs.resimulatedTicks && rs.loads, "expected input edges and rollbacks" );
	Check( !hs.desyncs && !hs.rejected && hs.checksums == ticks && hs.resimulatedTicks, "hybrid reconciliation" );
	std::printf( "%s: %zu ticks, %zu key edges, %zu frame bytes, %zu wrong predictions, %llu rollbacks, %llu replayed ticks, "
				 "%llu hybrid character ticks replayed\n", label, trace.size(), events, total, wrongPredictions,
				 (unsigned long long)rs.rollbacks, (unsigned long long)rs.resimulatedTicks, (unsigned long long)hs.resimulatedTicks );
	return trace;
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 3 || argc == 4, "usage: cb_thruster SHEET RULES [TRACE]" );
	std::ifstream input( argv[2], std::ios::binary );
	const Bytes bytes{ std::istreambuf_iterator<char>( input ), {} };
	Check( bytes.size() == 11, "force definition size" );
	for ( size_t i = 0; i < bytes.size(); ++i )
	{
		Check( !Decode( Bytes( bytes.begin(), bytes.begin() + i ) ), "truncated definition" );
	}
	for ( size_t index : { 3, 7, 8, 10 } )
	{
		Bytes bad = bytes;
		bad[index] ^= 0xff;
		Check( !Decode( bad ), "unknown entity, key, axis or acceleration" );
	}
	std::string baked;
	const auto reference = Reference( argv[1], baked );
	const auto generated = Generated( bytes );
	std::vector<InputFrame> recording( ticks );
	for ( size_t i = 0; i < ticks; ++i )
	{
		auto& f = recording[i];
		f.tick = 25 + uint32_t( i );
		f.inputs[0].actions = ( i >= 5 && i < 26 ) || i == 54;
		f.inputs[1].actions = ( i >= 12 && i < 21 ) || ( i >= 38 && i < 47 );
		f.inputs[0].moveForward = i < 40 ? 60 : 0;
	}
	Bytes trace;
	ByteWriter out( trace );
	out.WriteBlob( bytes );
	for ( bool weld : { false, true } )
	{
		std::puts( weld ? "welded" : "free" );
		const auto baseline = Run( reference, recording, "sheet", weld );
		const auto candidate = Run( generated, recording, "Luau", weld );
		for ( size_t i = 0; i < ticks; ++i )
		{
			const auto& row = candidate[i];
			Check( baseline[i] == row, "sheet and generated traces differ", i );
			// Write fields individually so CI compares no struct padding.
			out.Write( row.physics );
			out.Write( row.gameplay );
			out.Write( row.predicted );
			out.Write( row.hybrid );
			for ( int32_t flag : row.firing )
			{
				out.Write( flag );
			}
			out.WriteBlob( row.wire );
		}
	}
	if ( argc == 4 )
	{
		std::ofstream file( argv[3], std::ios::binary );
		file.write( reinterpret_cast<const char*>( trace.data() ), std::streamsize( trace.size() ) );
		file.close();
		Check( bool( file ), "writing CI trace" );
	}
	std::printf( "Equal per tick. Baked motion text %zu bytes, generated definition %zu bytes\n", baked.size(), bytes.size() );
}
