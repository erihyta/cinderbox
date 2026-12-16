// A headless experiment on the existing hybrid paths. Run without arguments for the live
// and replay checks, or with --bench N for the server's fake clients. See docs/scoreboard.md.
#include "game_client.h"
#include "game_server.h"
#include "netsim.h"
#include "replay.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using namespace cb;
using Clock = std::chrono::steady_clock;

void Check( bool ok, const char* reason )
{
	if ( !ok )
	{
		std::fprintf( stderr, "scoreboard: %s\n", reason );
		std::exit( 1 );
	}
}

enum class Mode { Idle, Results, Shared };
constexpr int kPoints = 10;

// A fixed award to every current participant has a compact representation. AwardThrough(n)
// includes all earlier awards. No event history, recipient list or second copy of the totals.
// A new body gets an offset that cancels awards before its join. This experiment has one
// body per participant for the whole session (no possession). All arithmetic here is bounded
// by the short test runs. The server and observers evaluate the same expression.
int Total( int base, int through )
{
	return base + kPoints * through;
}

class Scores final : public mods::ServerMod
{
public:
	explicit Scores( Mode mode ) : m_mode( mode ) {}
	const char* Name() const override { return "scores"; }

	void Declare( mods::Declarations& d ) override
	{
		// Identical field layout in all three runs, including the no-award control.
		m_base = d.Field( "scores.base", BoardType::Int, BoardScope::Entity, true );
		m_through = d.Field( "scores.through", BoardType::Int, BoardScope::Global );
	}

	void Tick( mods::Context& ctx ) override
	{
		for ( PlayerSlot slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( ctx.Joining( slot ) )
			{
				m_joined[slot] = awards;
				const int base = initial[slot] - ( m_mode == Mode::Shared ? Total( 0, awards ) : 0 );
				if ( base != 0 && ( m_mode != Mode::Results || ctx.Tick() != nextAward ) )
				{
					ctx.Set( SlotTarget( slot ), m_base, base );
				}
			}
		}
		if ( ctx.Tick() != nextAward || m_mode == Mode::Idle )
		{
			return;
		}
		nextAward = interval == 0 ? UINT32_MAX : nextAward + interval;
		++awards;
		if ( m_mode == Mode::Shared )
		{
			ctx.Set( 0, m_through, awards );
			++writes;
			return;
		}
		for ( PlayerSlot slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( ctx.Joining( slot ) || ( ctx.InWorld( slot ) && !ctx.Leaving( slot ) ) )
			{
				ctx.Set( SlotTarget( slot ), m_base, Total( initial[slot], awards - m_joined[slot] ) );
				++writes;
			}
		}
	}

	uint32_t nextAward = UINT32_MAX;
	uint32_t interval = 0;
	std::array<int, kMaxPlayers> initial{};
	int awards = 0;
	int writes = 0;

private:
	Mode m_mode;
	std::array<int, kMaxPlayers> m_joined{};
	mods::FieldHandle m_base, m_through;
};

int Score( const Simulation& sim, const ModSchema& schema, PlayerSlot slot )
{
	const uint32_t id = sim.PlayerNetId( slot );
	const auto* base = schema.FindField( "scores.base" );
	const auto* through = schema.FindField( "scores.through" );
	Check( id && base && through, "missing score row or schema" );
	return Total( sim.BoardValue( id, base->slot ), sim.GlobalBoardValue( through->slot ) );
}

ServerOptions Options( uint16_t port )
{
	ServerOptions o;
	o.port = port;
	o.netModel = net::NetModel::Hybrid;
	o.fakeSeed = 42;
	o.fakeRadius = 15.0f;
	o.verbose = false;
	o.config.physicsArenaMB = 64;
	return o;
}

void Bench( int players, Mode mode, const char* label, bool uncapped )
{
	auto server = std::make_unique<GameServer>();
	auto mod = std::make_unique<Scores>( mode );
	Scores& scores = *mod;
	constexpr uint32_t warm = 120, ticks = 180;
	scores.nextAward = warm;
	scores.interval = 30;
	server->AddMod( std::move( mod ) );
	ServerOptions o = Options( 48162 );
	o.fakePlayers = uint32_t( players );
	o.fakeWarmupSeconds = 2;
	if ( uncapped )
	{
		o.clientBudgetKbits = 0;
		o.stateBudget = kMaxPlayers;
	}
	Check( server->Start( o ), "benchmark startup" );
	Check( server->Bench().fakes == uint32_t( players ) && o.config.tickRate == 60, "unexpected benchmark configuration" );
	std::vector<double> times;
	double elapsed = 0;
	double now = 0;
	// The engine starts counting after a step reaches fromTick. Subtract the counters
	// at the warm-up boundary so the measurements cover exactly the same updates.
	CrowdBench before;
	for ( uint32_t tick = 0; tick < warm + ticks; ++tick )
	{
		if ( tick == warm )
		{
			before = server->Bench();
		}
		const auto start = Clock::now();
		server->Update( now );
		const double ms = std::chrono::duration<double, std::milli>( Clock::now() - start ).count();
		Check( server->Tick() == tick + 1, "benchmark clock skipped a tick" );
		now += 1.0 / 60;
		if ( tick >= warm )
		{
			elapsed += ms;
			times.push_back( ms );
		}
	}
	const auto& b = server->Bench();
	Check( b.ticks - before.ticks == ticks && b.resyncs == 0, "benchmark window or resync" );
	const int expected = mode == Mode::Idle ? 0 : 6;
	Check( scores.awards == expected && scores.writes == expected * ( mode == Mode::Shared ? 1 : players ), "award count" );
	for ( int i = 0; i < players; ++i )
	{
		Check( Score( server->Sim(), server->Schema(), PlayerSlot( i ) ) == expected * kPoints, "server score" );
	}
	std::sort( times.begin(), times.end() );
	Check( b.sampled > before.sampled, "no state samples" );
	const double others = double( b.othersUpdated - before.othersUpdated ) / double( b.sampled - before.sampled );
	std::printf( "%d,%s,%s,%d,%d,%llu,%llu,%llu,%.2f,%.3f,%.3f,%.3f\n",
				 players, uncapped ? "open" : "default", label, scores.awards, scores.writes,
				 (unsigned long long)( b.states.bytes - before.states.bytes ), (unsigned long long)( b.frames.bytes - before.frames.bytes ),
				 (unsigned long long)( b.wire - before.wire ), others,
				 elapsed / ticks, times[ticks / 2 - 1], times[ticks * 95 / 100 - 1] );
	std::fflush( stdout );
}

// Exercise replacements at an exact tick, independent of socket arrival order.
void ReplacePlayer( Mode mode )
{
	Scores scores( mode );
	mods::Declarations declarations;
	declarations.BeginMod( scores.Name() );
	scores.Declare( declarations );
	const auto& schema = declarations.Schema();
	SimConfig config;
	config.fields = 1;
	config.globalFields = 1;
	config.physicsArenaMB = 64;
	Simulation sim( config );
	flecs::world world;
	uint64_t rng = 1;
	std::array<PlayerInput, kMaxPlayers> previous{};
	auto step = [&]( std::vector<PlayerEvent> events ) {
		InputFrame frame;
		frame.tick = sim.Tick();
		frame.events = std::move( events );
		mods::Context ctx( sim, schema, frame, previous, world, rng );
		scores.Tick( ctx );
		sim.Step( frame );
	};
	scores.initial[0] = 3;
	scores.initial[1] = 8;
	step( { { PlayerEventType::Join, 0 }, { PlayerEventType::Join, 1 } } );
	const uint32_t old = sim.PlayerNetId( 1 );
	auto expect = [&]( int a, int b ) {
		Check( Score( sim, schema, 0 ) == a && Score( sim, schema, 1 ) == b, "score on slot reuse" );
	};
	expect( 3, 8 );
	scores.nextAward = sim.Tick();
	scores.interval = 1;
	step( {} );
	expect( 13, 18 );
	scores.initial[1] = 0;
	step( { { PlayerEventType::Leave, 1 }, { PlayerEventType::Join, 1 } } );
	Check( sim.PlayerNetId( 1 ) != old, "slot reused without a new identity" );
	expect( 23, 10 );
	std::vector<uint8_t> snapshot;
	sim.SavePortable( snapshot );
	Simulation observer( config );
	Check( observer.LoadPortable( snapshot ), "load late scoreboard" );
	Check( Score( observer, schema, 0 ) == 23 && Score( observer, schema, 1 ) == 10, "late scoreboard" );

	// Corrupt only a row. Comparing physical transforms cannot detect this kind of divergence.
	InputFrame correct;
	correct.tick = sim.Tick();
	InputFrame wrong = correct;
	SimCommand change{};
	change.type = CommandType::SetField;
	change.target = SlotTarget( 0 );
	change.index = uint16_t( schema.FindField( "scores.base" )->slot );
	change.value = 99;
	wrong.commands.push_back( change );
	sim.Step( correct );
	observer.Step( wrong );
	Check( sim.PhysicsHash() == observer.PhysicsHash(), "score affected physics" );
	Check( Score( observer, schema, 0 ) != Score( sim, schema, 0 ), "missed divergent total" );
	sim.SavePortable( snapshot );
	Check( observer.LoadPortable( snapshot ) && Score( observer, schema, 0 ) == 23, "restore correct total" );
}

void Live( Mode mode, uint16_t port )
{
	const auto path = std::filesystem::temp_directory_path() /
					  ( "cb_scores_" + std::to_string( Clock::now().time_since_epoch().count() ) + ".cbr" );
	PlayerSlot first = 0, late = 0;
	uint32_t firstAward = 0, secondAward = 0;
	{
		auto server = std::make_unique<GameServer>();
		auto mod = std::make_unique<Scores>( mode );
		Scores& scores = *mod;
		server->AddMod( std::move( mod ) );
		ServerOptions o = Options( port );
		o.recordPath = path.string();
		Check( server->Start( o ), "live server startup" );
		net::NetSimProxy proxy;
		net::NetSimConfig link;
		link.latencyMs = 25;
		link.jitterMs = 5;
		Check( proxy.Start( uint16_t( port + 1 ), "127.0.0.1", port, link ), "proxy startup" );
		ClientOptions a, b;
		a.port = uint16_t( port + 1 );
		b.port = port;
		a.verbose = b.verbose = false;
		a.reconnectIntervalSeconds = 0.2;
		GameClient one, two;
		const auto start = Clock::now();
		auto now = [&] { return std::chrono::duration<double>( Clock::now() - start ).count(); };
		bool joined = false;
		auto until = [&]( auto ready, const char* error ) {
			const double end = now() + 10;
			while ( !ready() )
			{
				const double t = now();
				Check( t < end, error );
				server->Update( t );
				proxy.Update( t );
				auto idle = []( uint32_t ) { return PlayerInput{}; };
				one.Update( t, idle );
				if ( joined )
				{
					two.Update( t, idle );
				}
				std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
			}
		};
		Check( one.Start( a, now() ), "first client startup" );
		until( [&] { return one.State() == ClientState::Playing && one.Sim()->PlayerNetId( one.Slot() ); }, "first join" );
		first = one.Slot();
		link.lossPercent = 5;
		link.duplicatePercent = 10;
		proxy.SetConfig( link );
		firstAward = scores.nextAward = server->Tick() + 3;
		until( [&] { return scores.awards == 1 && Score( *one.Sim(), one.Schema(), first ) == 10; }, "first award" );
		Check( two.Start( b, now() ), "late client startup" );
		joined = true;
		until( [&] {
			return two.State() == ClientState::Playing && two.Sim()->PlayerNetId( first ) &&
				   two.Sim()->PlayerNetId( two.Slot() ) && one.Sim()->PlayerNetId( two.Slot() );
		}, "late join" );
		late = two.Slot();
		Check( late != first && Score( *two.Sim(), two.Schema(), first ) == 10 && Score( *two.Sim(), two.Schema(), late ) == 0,
			   "late join inherited earlier award" );
		one.DropConnectionHard();
		secondAward = scores.nextAward = server->Tick() + 1;
		until( [&] {
			return server->GetStats().reconnects && scores.awards == 2 && one.State() == ClientState::Playing &&
				   one.Sim()->PlayerNetId( first ) && one.Sim()->PlayerNetId( late ) && Score( *one.Sim(), one.Schema(), first ) == 20 &&
				   Score( *two.Sim(), two.Schema(), first ) == 20 && Score( *two.Sim(), two.Schema(), late ) == 10;
		}, "second award or reconnect" );
		until( [&] { return server->Tick() > secondAward + 90; }, "settling" );
		Check( one.Slot() == first && proxy.GetStats().dropped && proxy.GetStats().duplicated, "reconnect or link impairment" );
		for ( GameClient* client : { &one, &two } )
		{
			Check( client->State() == ClientState::Playing && client->GetStats().desyncs == 0, "client failed" );
			Check( Score( *client->Sim(), client->Schema(), first ) == 20 && Score( *client->Sim(), client->Schema(), late ) == 10,
				   "client totals" );
		}
		std::printf( "%s: first 20, late 10, %llu dropped, %llu duplicated, reconnect OK\n",
					 mode == Mode::Shared ? "shared" : "results", (unsigned long long)proxy.GetStats().dropped,
					 (unsigned long long)proxy.GetStats().duplicated );
	}
	net::ReplayReader replay;
	std::string error;
	Check( replay.Open( path.string(), error ) && !replay.Truncated() && replay.Frames().size() > secondAward + 90, "replay load" );
	Simulation sim( replay.Config(), replay.Map() );
	sim.SetAnimGraph( replay.Graph() );
	sim.SetAnimPacks( replay.Packs() );
	sim.SetMotions( replay.MotionSets() );
	sim.SetItemShapes( replay.Schema().itemShapes );
	for ( const auto& frame : replay.Frames() )
	{
		sim.Step( frame );
		if ( frame.tick >= firstAward )
		{
			Check( Score( sim, replay.Schema(), first ) == ( frame.tick < secondAward ? 10 : 20 ), "replay first" );
			if ( sim.PlayerNetId( late ) )
			{
				Check( Score( sim, replay.Schema(), late ) == ( frame.tick < secondAward ? 0 : 10 ), "replay late" );
			}
		}
	}
	std::filesystem::remove( path );
}
} // namespace

int SelectiveScores( bool benchmark );
int ScoreRecovery( bool benchmark );

int main( int argc, char** argv )
{
	if ( argc == 2 && ( std::string( argv[1] ) == "--recovery" || std::string( argv[1] ) == "--recovery-bench" ) )
	{
		return ScoreRecovery( std::string( argv[1] ) == "--recovery-bench" );
	}
	if ( argc == 2 && ( std::string( argv[1] ) == "--selective" || std::string( argv[1] ) == "--selective-bench" ) )
	{
		return SelectiveScores( std::string( argv[1] ) == "--selective-bench" );
	}
	if ( argc == 1 )
	{
		ReplacePlayer( Mode::Results );
		ReplacePlayer( Mode::Shared );
		Live( Mode::Results, 48164 );
		Live( Mode::Shared, 48166 );
		return 0;
	}
	int players = 0;
	const bool uncapped = argc == 4 && std::string( argv[3] ) == "--uncapped";
	const std::string n = argc >= 3 ? argv[2] : "";
	const auto parsed = std::from_chars( n.data(), n.data() + n.size(), players );
	Check( ( argc == 3 || uncapped ) && std::string( argv[1] ) == "--bench" && parsed.ec == std::errc{} && parsed.ptr == n.data() + n.size() &&
		   players > 0 && players <= kMaxPlayers,
		   "usage: cb_scoreboard [--bench 1..1023 [--uncapped] | --selective | --selective-bench | --recovery | --recovery-bench]" );
	std::puts( "players,budget,mode,awards,writes,state_bytes,frame_bytes,wire_bytes,others_per_state,mean_ms,p50_ms,p95_ms" );
	Bench( players, Mode::Idle, "idle", uncapped );
	Bench( players, Mode::Results, "results", uncapped );
	Bench( players, Mode::Shared, "shared", uncapped );
}
