// End-to-end tests over real UDP loopback: a GameServer and headless GameClients in one process.
//
//   cb_net_tests [name]

#include "big_map.h"
#include "bytes_patch.h"
#include "package_load.h"
#include "server_query.h"
#include "detmath.h"
#include "bot_brain.h"
#include "anim_graph.h"
#include "character_package.h"
#include "joint_math.h"
#include "level_query.h"
#include "live_source.h"
#include "capture.h"
#include "replay_player.h"
#include "mirror.h"
#include "pose.h"
#include "package_cook.h"
#include "sha256.h"
#include "sheet_test.h"
#include "registry.h"
#include "spawn/closest_name.h"
#include "fingerprint.h"
#include "game_client.h"
#include "result_patch.h"
#include "repair_bench.h"
#include "game_server.h"
#include "mover.h"
#include "map.h"
#include "netsim.h"
#include "replay.h"
#include "replay_source.h"
#include "simulation.h"
#include "box3d/box3d.h"
#include "util.h"
#include "worker_pool.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <latch>
#include <limits>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <thread>


#if defined( _WIN32 )
#include <windows.h>
#include <timeapi.h>
#else
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>
#endif

using namespace cb;

namespace
{

int g_failures = 0;

// A client project of this checkout (server_mods/<mod>/client, or characters/<mod>/client), cooked
// in memory as Publish cooks it (M299): the tests read cooked chunks, as a server reads its workshop
// items. Cooked once a process; an item with nothing in it when there is no such project.
std::shared_ptr<const package::Package> SourceItem( const std::string& mod, const char* where = "server_mods" )
{
	static std::mutex mutex;
	static std::map<std::string, std::shared_ptr<const package::Package>> cooked;
	const std::string dir = std::string( CB_SOURCE_DIR ) + "/" + where + "/" + mod + "/client";
	std::lock_guard<std::mutex> lock( mutex );
	auto found = cooked.find( dir );
	if ( found == cooked.end() )
	{
		std::string error;
		std::shared_ptr<const package::Package> one = CookFolderPackage( dir, mod, error );
		found = cooked.emplace( dir, one != nullptr ? one : std::make_shared<const package::Package>() ).first;
	}
	return found->second;
}

// A test's own project folder, cooked the same way (each time: a test may change it).
std::shared_ptr<const package::Package> CookedDir( const std::string& dir )
{
	std::string error;
	std::shared_ptr<const package::Package> one = CookFolderPackage( dir, "test", error );
	return one != nullptr ? one : std::make_shared<const package::Package>();
}

// Real-time thresholds (late inputs) only hold when the simulation runs at optimized speed: in a
// Debug build the server and four simulating clients cannot keep up on one thread. Nor on a machine
// too slow or too busy to: CB_NO_TIMING_CHECKS=1 turns them off (CI's shared macOS runner, where
// they failed one run in three with nothing wrong).
bool TimingChecks()
{
#if defined( NDEBUG )
	const char* off = std::getenv( "CB_NO_TIMING_CHECKS" );
	return off == nullptr || off[0] == '\0' || off[0] == '0';
#else
	return false;
#endif
}
const bool kTimingChecks = TimingChecks();

#define CHECK( cond )                                                                                                            \
	do                                                                                                                           \
	{                                                                                                                            \
		if ( !( cond ) )                                                                                                         \
		{                                                                                                                        \
			std::printf( "    CHECK FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond );                                            \
			++g_failures;                                                                                                        \
			return;                                                                                                              \
		}                                                                                                                        \
	}                                                                                                                            \
	while ( 0 )

using Clock = std::chrono::steady_clock;

// What a test script calls the number keys: the top bits of the actions, which no mod's action has
// (the mods' come from the bottom), and which Bot::Sample turns into slot intents.
// And the use button (the left mouse button), which is the engine's too.
constexpr ActionBits kKeyUse = ActionBits( 1 ) << 58;
constexpr ActionBits kKeySlot4 = ActionBits( 1 ) << 59;
constexpr ActionBits kKeySlot1 = ActionBits( 1 ) << 60;
constexpr ActionBits kKeySlot2 = ActionBits( 1 ) << 61;
constexpr ActionBits kKeySlot3 = ActionBits( 1 ) << 62;
constexpr ActionBits kKeyHands = ActionBits( 1 ) << 63;
constexpr ActionBits kSlotKeys = kKeySlot1 | kKeySlot2 | kKeySlot3 | kKeySlot4 | kKeyHands;

// An item kind's own key ("H" for the frag): the mod action "<kind>.use" its scene declares.
ActionBits UseKey( const ModSchema& schema, const std::string& kind )
{
	return schema.ActionMask( kind + ".use" );
}

struct Bot
{
	std::unique_ptr<GameClient> client;
	BotBrain brain;
	// Replaces the brain when set.
	std::function<PlayerInput( uint32_t )> script;

	// The slot key the bot pressed last (kKeySlot1 ..): its intent stays in its input, as a player's
	// does, so it is carried out once.
	ActionBits slotKey = 0;
	ActionBits slotKeyDown = 0;
	uint8_t slotPresses = 0;

	PlayerInput Sample( uint32_t tick )
	{
		if ( script )
		{
			PlayerInput in = script( tick );
			// Slots are the engine's now: a script still says "the pistol's key" as a bit, and this
			// turns it into the intent a number key sends.
			ActionBits key = in.actions & kSlotKeys;
			if ( key != 0 && key != slotKeyDown )
			{
				// A press: one more intent. (Held, it is one press, as a key is.)
				slotKey = key;
				slotPresses = uint8_t( slotPresses + 1 );
			}
			slotKeyDown = key;
			if ( in.actions & kKeyUse )
			{
				in.buttons |= BtnUse;
			}
			in.actions = in.actions & ~( kSlotKeys | kKeyUse );
			if ( slotKey != 0 )
			{
				uint8_t slot = slotKey & kKeySlot1 ? 0 : slotKey & kKeySlot2 ? 1 : slotKey & kKeySlot3 ? 2 : slotKey & kKeySlot4 ? 3 : kNoSlot;
				in.intent = uint8_t( SlotIntent::Select );
				in.intentA = slot;
				in.intentSeq = slotPresses;
			}
			return in;
		}
		// The spawn button is a mod action; its bit comes from the server's schema.
		brain.spawnAction = client->Schema().ActionMask( "spawn_prop" );
		return brain.Next();
	}
};

struct Harness
{
	GameServer server;
	std::vector<Bot> bots;
	Clock::time_point start;
	// Opt in for tests of tick ordering that need a particular update cadence.
	double stepSeconds = 0.0;
	double elapsed = 0.0;
	static constexpr double kReconnectGrace = 10.0;
	uint16_t port = 0;
	uint16_t clientPort = 0; // port bots connect to (the proxy's, when there is one)
	std::unique_ptr<net::NetSimProxy> proxy;

	// Runs every compiled server mod, like cb_server does by default.
	explicit Harness( uint16_t p, const std::string& recordPath = {}, const std::string& mapPath = {},
					  const std::map<std::string, std::string>& modOptions = {},
					  const std::function<void( ServerOptions& )>& configure = {},
					  std::vector<std::unique_ptr<mods::ServerMod>> extraMods = {} )
		: port( p )
		, clientPort( p )
	{
		// A test's own mods first (they declare before the shipped ones).
		for ( auto& mod : extraMods )
		{
			server.AddMod( std::move( mod ) );
		}
		// Every mod that runs by default; a disabled one (a "disabled" file: the impact grenade) only
		// when the test names it, in the mod option "test.mods" (a, b), as cb_server --mods would.
		// The brawler's kit runs by default too, but its skills take the hotbar's first slots, where
		// the tests expect the pistol, the bat and the rifle: it runs only when named as well.
		std::string named;
		if ( auto it = modOptions.find( "test.mods" ); it != modOptions.end() )
		{
			named = "," + it->second + ",";
		}
		for ( const mods::ModInfo& info : mods::CompiledMods() )
		{
			const bool asked = named.find( "," + std::string( info.name ) + "," ) != std::string::npos;
			if ( ( info.onByDefault && std::string( info.name ) != "brawl" ) || asked )
			{
				server.AddMod( info.create() );
			}
		}
		ServerOptions options;
		options.port = port;
		options.mapPath = mapPath;
		options.recordHashes = true;
		options.verbose = false;
		options.config.physicsArenaMB = 64;
		options.reconnectGraceSeconds = kReconnectGrace;
		options.recordPath = recordPath;
		options.modOptions = modOptions;
		// (Tests run every mod; chests stand only where a test asks for them.)
		options.modOptions.emplace( "chest.count", "0" );
		// (Each mod's client project, cooked: SourceItem.)
		options.lookItems = []( const std::string& mod ) { return ListLookItems( *SourceItem( mod ) ); };
		// (And the names their sheets declare, timers among them: M286, M287.)
		options.lookSheets = []( const std::string& mod ) { return ListSheets( *SourceItem( mod ) ); };
		// (And their kinds: props.crate.)
		options.lookKinds = []( const std::string& mod ) { return ListLookKinds( *SourceItem( mod ) ); };
		options.loadItemShape = []( const std::string& mod, const std::string& kind, ItemShape& shape, std::string& error,
									std::map<std::string, float>& properties ) {
			return LoadItemShape( *SourceItem( mod ), kind, shape, error, &properties );
		};
		options.loadMotions = []( const std::string& mod, const std::string& set, std::string& text, std::string& error ) {
			return LoadMotions( *SourceItem( mod ), set, text, error );
		};
		if ( configure )
		{
			configure( options );
		}
		if ( server.Start( options ) == false )
		{
			std::printf( "    server failed to start on port %u (is another test on it?)\n", port );
			std::fflush( stdout );
			std::exit( 1 );
		}
		start = Clock::now();
	}

	// Route bots added from now on through a degraded link.
	void AddNetSim( uint16_t proxyPort, const net::NetSimConfig& config )
	{
		proxy = std::make_unique<net::NetSimProxy>();
		if ( proxy->Start( proxyPort, "127.0.0.1", port, config ) == false )
		{
			std::printf( "    netsim failed to start on port %u\n", proxyPort );
		}
		clientPort = proxyPort;
	}

	double Now() const
	{
		if ( stepSeconds > 0.0 )
		{
			return elapsed;
		}
		return std::chrono::duration<double>( Clock::now() - start ).count();
	}

	Bot& AddBot( uint32_t rollbackWindow = 8, const std::string& name = {}, const std::function<void( ClientOptions& )>& configure = {} )
	{
		Bot bot;
		bot.client = std::make_unique<GameClient>();
		bot.brain = BotBrain( 1000 + bots.size() );
		ClientOptions options;
		options.port = clientPort;
		options.minRollbackTicks = rollbackWindow;
		options.maxRollbackTicks = std::max<uint32_t>( rollbackWindow, 20 );
		options.verbose = false;
		options.logName = "bot" + std::to_string( bots.size() );
		options.playerName = name.empty() ? options.logName : name;
		// On a machine too slow for the real-time limits (CB_NO_TIMING_CHECKS), a bot sends its input
		// further ahead, so it still reaches the server in time: tests that say on which tick the
		// server saw a press hold there too.
		if ( kTimingChecks == false )
		{
			options.leadMarginTicks = 6;
		}
		if ( configure )
		{
			configure( options );
		}
		bot.client->Start( options, Now() );
		bots.push_back( std::move( bot ) );
		return bots.back();
	}

	void RunUntil( double until, const std::function<void( double )>& onStep = {} )
	{
		const double rate = server.Sim().Config().tickRate;
		const auto tick = std::chrono::duration_cast<Clock::duration>( std::chrono::duration<double>( 1.0 / rate ) );
		while ( Now() < until )
		{
			const auto began = Clock::now();
			double now = Now();
			server.Update( now );
			if ( proxy )
			{
				// Keep link delays on ENet's real RTT and retry clock even
				// when instrumentation slows the session clock below.
				proxy->Update( std::chrono::duration<double>( Clock::now().time_since_epoch() ).count() );
			}
			// Each client on a thread of its own for this step, as each is on a machine of its own in
			// a real session: a client resimulates its whole rollback window for every frame, and
			// several of them one after another take longer than a tick, which makes every input
			// late and says nothing about the netcode. They share nothing but the sockets, and all
			// are done before the server runs again or the test looks at them. Only once all of them
			// play: while one is still joining they go one after another, so they join in the order
			// they were added and tests can tell which slot is whose.
			bool allPlaying = bots.size() > 1;
			for ( const Bot& b : bots )
			{
				allPlaying = allPlaying && b.client->State() == ClientState::Playing;
			}
			if ( allPlaying )
			{
				std::vector<std::thread> stepping;
				for ( Bot& b : bots )
				{
					stepping.emplace_back( [&b, now] { b.client->Update( now, [&b]( uint32_t tick ) { return b.Sample( tick ); } ); } );
				}
				for ( std::thread& t : stepping )
				{
					t.join();
				}
			}
			else
			{
				for ( Bot& b : bots )
				{
					b.client->Update( now, [&b]( uint32_t tick ) { return b.Sample( tick ); } );
				}
			}
			if ( onStep )
			{
				onStep( now );
			}
			if ( stepSeconds > 0.0 )
			{
				elapsed += stepSeconds;
				continue;
			}
			std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
			// A slow update can force both sides to catch up many ticks before
			// polling again. Limit its cost to one tick of session time on slow
			// builds. Never advance faster than ENet's real timeout and RTT clock.
			// Explicit stalls below still count in full.
			if ( kTimingChecks == false )
			{
				const auto spent = Clock::now() - began;
				if ( spent > tick )
				{
					start += spent - tick;
				}
			}
			Stall();
		}
	}

	bool WaitFor( double seconds, const std::function<bool()>& ready )
	{
		const double end = Now() + seconds;
		while ( !ready() && Now() < end )
		{
			RunUntil( std::min( Now() + 0.05, end ) );
		}
		return ready();
	}

	// ENet tests for timeout when a reliable packet is due for another retry.
	// The server's grace period starts when ENet reports the disconnect.
	bool WaitForDeparture()
	{
		const int before = server.ConnectedClients();
		// A retry interval doubles each time. Allow a retry past the six
		// second threshold and a second for the initial idle ping.
		if ( !WaitFor( 13.0, [&] { return server.ConnectedClients() < before; } ) )
		{
			return false;
		}
		RunUntil( Now() + kReconnectGrace + 0.5 );
		return server.ConnectedClients() == before - 1;
	}

	// A machine that stalls (CB_TEST_STALL_MS=150): the whole session, server and clients, frozen that
	// many milliseconds every second or so (0.7 to 1.3 s apart), as a busy machine freezes a process.
	// Off unless asked: for looking into what a hitch does (M271: net_brawl_lag_compensation).
	void Stall()
	{
		static const int ms = std::getenv( "CB_TEST_STALL_MS" ) != nullptr ? std::atoi( std::getenv( "CB_TEST_STALL_MS" ) ) : 0;
		if ( ms <= 0 )
		{
			return;
		}
		if ( nextStall == 0.0 )
		{
			nextStall = Now() + 1.0;
		}
		if ( Now() >= nextStall )
		{
			std::this_thread::sleep_for( std::chrono::milliseconds( ms ) );
			stallSeed = stallSeed * 1103515245u + 12345u;
			nextStall = Now() + 0.7 + 0.6 * double( ( stallSeed >> 16 ) % 1000 ) / 1000.0;
		}
	}
	double nextStall = 0.0;
	uint32_t stallSeed = 2026;

	// Every confirmed client state we can still look up must equal the server's.
	int CompareWithServer( Bot& bot, int& compared )
	{
		RollbackSession* s = bot.client->Session();
		if ( s == nullptr )
		{
			return 1;
		}
		int mismatches = 0;
		uint32_t confirmed = s->ConfirmedTick();
		uint32_t from = confirmed > 400 ? confirmed - 400 : 0;
		for ( uint32_t t = from; t <= confirmed; ++t )
		{
			uint64_t clientHash, serverHash;
			if ( s->GetConfirmedHash( t, clientHash ) && server.GetRecordedHash( t, serverHash ) )
			{
				++compared;
				if ( clientHash != serverHash )
				{
					++mismatches;
				}
			}
		}
		return mismatches;
	}

	void Report()
	{
		const auto& ss = server.GetStats();
		std::printf( "    server tick %u, %d connected, late inputs %llu, snapshots %llu, reconnects %llu\n", server.Tick(),
					 server.ConnectedClients(), (unsigned long long)ss.lateInputs, (unsigned long long)ss.snapshotsSent,
					 (unsigned long long)ss.reconnects );
		for ( size_t i = 0; i < bots.size(); ++i )
		{
			GameClient& c = *bots[i].client;
			RollbackSession* s = c.Session();
			std::printf( "    bot%zu: %s slot %u tick %u confirmed %u rollbacks %llu checksums ok %llu desyncs %llu welcomes %llu\n", i,
						 ToString( c.State() ), c.Slot(), c.CurrentTick(), c.ConfirmedTick(),
						 s ? (unsigned long long)s->GetStats().rollbacks : c.Hybrid() ? (unsigned long long)c.Hybrid()->GetStats().states : 0ull,
						 (unsigned long long)c.GetStats().checksumsVerified, (unsigned long long)c.GetStats().desyncs,
						 (unsigned long long)c.GetStats().welcomes );
		}
	}
};

size_t CountPlayers( Simulation& sim )
{
	size_t n = 0;
	for ( int i = 0; i < kMaxPlayers; ++i )
	{
		n += sim.IsPlayerActive( PlayerSlot( i ) ) ? 1 : 0;
	}
	return n;
}

// A fixed world per Context, including empty bags. Expire must see even a one-tick pickup.
void TestItemViews()
{
	SimConfig config;
	config.slots = 4;
	Simulation sim( config, LevelLayout{} );
	sim.SetItemShapes( { ItemShape{} } );
	InputFrame frame;
	frame.events.push_back( { PlayerEventType::Join, 0 } );
	frame.events.push_back( { PlayerEventType::Join, 1 } );
	sim.Step( frame );
	frame = {};
	frame.tick = sim.Tick();
	SimCommand give;
	give.type = CommandType::SpawnItem;
	give.target = SlotTarget( 0 );
	frame.commands.assign( 3, give );
	sim.Step( frame );
	const uint32_t player = sim.PlayerNetId( 0 );
	const auto ids = sim.CarriedItemsOf( player );
	auto expire = mods::CreateMod( "expire" );
	CHECK( ids.size() == 3 && expire );
	if ( ids.size() != 3 || !expire )
	{
		return;
	}

	ModSchema schema;
	flecs::world world;
	std::array<PlayerInput, kMaxPlayers> previous{};
	uint64_t rng = 1;
	const std::map<std::string, std::string> options = { { "expire.seconds", "0.05" } }; // 3 ticks at 60 Hz
	auto setHolder = [&]( size_t i, uint32_t holder ) {
		auto e = sim.FindEntity( ids[i] );
		HeldItem item = e.get<HeldItem>();
		item.holder = holder;
		item.count = i == 0 ? 5 : 0;
		e.set<HeldItem>( item );
	};
	setHolder( 2, 0 ); // never seen held
	for ( uint32_t t = 0; t <= 6; ++t )
	{
		setHolder( 0, t == 0 || t == 2 ? player : 0 );
		setHolder( 1, t < 3 ? player : 0 );
		frame.commands.clear();
		frame.tick = sim.Tick() + t;
		mods::Context ctx( sim, schema, frame, previous, world, rng );
		if ( t == 0 )
		{
			ctx.SetOptions( &options );
			expire->Start( ctx );
		}
		const auto& bag = ctx.CarriedItemsView( 0 );
		CHECK( ctx.CarriedItemsView( kNoPlayer ).empty() && ctx.CarriedItemsView( 1 ).empty() );
		CHECK( &bag == &ctx.CarriedItemsView( 0 ) );
		const auto expected = sim.CarriedItemsOf( player );
		CHECK( bag.size() == expected.size() );
		for ( size_t i = 0; i < bag.size() && i < expected.size(); ++i )
		{
			CHECK( bag[i].netId == expected[i] && bag[i].count == ( expected[i] == ids[0] ? 5 : 1 ) );
		}
		const auto holders = ctx.ItemHolders();
		CHECK( holders.size() == ids.size() );
		for ( size_t i = 0; i < holders.size() && i < ids.size(); ++i )
		{
			CHECK( holders[i].first == ids[i] && holders[i].second == ctx.ItemHolder( ids[i] ) );
		}
		expire->Tick( ctx );
		CHECK( frame.commands.size() == ( t == 6 ? 2u : 0u ) );
		if ( frame.commands.size() == 2 )
		{
			CHECK( frame.commands[0].type == CommandType::Destroy && frame.commands[0].target == ids[0] );
			CHECK( frame.commands[1].type == CommandType::Destroy && frame.commands[1].target == ids[1] );
		}
		ctx.Destroy( ids[0] );
		auto copy = ctx.CarriedItems( 0 );
		copy.clear();
		CHECK( ctx.CarriedItemsView( 0 ).size() == expected.size() && ctx.ItemHolders() == holders );
	}
}

// Two players ask about the same prompts from different places. Commands issued by one
// player take effect only after all queries for the tick have been answered.
void TestPickupPrompts()
{
	LevelLayout map{};
	EntityTemplate button;
	button.name = "button";
	button.components.push_back( { Fnv32( "Prompt" ), {} } );
	EntityTemplate seat;
	seat.name = "seat";
	AuthoredComponent prompt;
	prompt.id = Fnv32( "Prompt" );
	prompt.fields.push_back( { Fnv32( "distance" ), { MapQuantize( 4.0f, kMapPositionScale ) } } );
	prompt.fields.push_back( { Fnv32( "hold" ), { MapQuantize( 0.5f, kMapPositionScale ) } } );
	prompt.fields.push_back( { Fnv32( "look" ), { 0 } } );
	prompt.fields.push_back( { Fnv32( "offset" ), { MapQuantize( 1.0f, kMapPositionScale ), 0, 0 } } );
	seat.components.push_back( prompt );
	map.templates = { button, seat, EntityTemplate{} };
	map.instances.push_back( { 0, { -2, 5, 0 }, 0, 0 } );
	map.instances.push_back( { 0, { 2, 5, 0 }, 0, 0 } );
	map.instances.push_back( { 1, { 0, 5, 8 }, 0, 1.5707963f } );
	map.instances.push_back( { 2, { 0, 5, 0 }, 0, 0 } ); // closer, no prompt
	Simulation sim( SimConfig{}, map );
	CHECK( sim.Entities().size() == 4 );
	if ( sim.Entities().size() != 4 )
	{
		return;
	}
	const uint32_t left = sim.Entities()[0].netId, right = sim.Entities()[1].netId;
	flecs::entity chair = sim.FindEntity( sim.Entities()[2].netId );
	Shape shape = chair.get<Shape>();
	shape.scale = 2;
	chair.set<Shape>( shape );
	// Move the left button to another table. Equal distances still break by NetId.
	sim.FindEntity( left ).add<StaticGeometry>();

	ModSchema schema;
	flecs::world world;
	std::array<PlayerInput, kMaxPlayers> previous{};
	uint64_t rng = 1;
	InputFrame frame;
	mods::Context ctx( sim, schema, frame, previous, world, rng );
	CHECK( ctx.PromptsNear( { 0, 5, 0 }, 1.99f ).empty() );
	const auto tied = ctx.PromptsNear( { 0, 5, 0 }, 2 );
	CHECK( tied.size() == 2 && tied[0].netId == left && tied[1].netId == right && tied[0].distance == 2 &&
		   tied[0].reach == 2.5f && tied[0].look && tied[0].hold == 0 );
	// The local +X offset rotates to -Z and doubles with the seat's scale.
	const auto offset = ctx.PromptsNear( { 0, 5, 6 }, 0.001f );
	CHECK( offset.size() == 1 && offset[0].netId == chair.get<NetId>().value && offset[0].reach == 4 &&
		   !offset[0].look && offset[0].hold == 0.5f );
	ctx.Destroy( left );
	ctx.SpawnKind( 0, { 10, 5, 0 }, 0, {}, 0, 0 );
	const auto other = ctx.PromptsNear( { 1, 5, 0 }, 3 );
	CHECK( other.size() == 2 && other[0].netId == right && other[0].distance == 1 && other[1].netId == left );
	sim.Step( frame );

	InputFrame next;
	next.tick = sim.Tick();
	mods::Context after( sim, schema, next, previous, world, rng );
	CHECK( after.PromptsNear( { -2, 5, 0 }, 1 ).empty() );
	const auto spawned = after.PromptsNear( { 10, 5, 0 }, 1 );
	CHECK( spawned.size() == 1 && spawned[0].netId > right );
	const auto moved = after.PromptsNear( { 0, 5, 6 }, 1 );
	CHECK( moved.size() == 1 && moved[0].position.y < 5 );
}

// Many overlapping queries over a row of prompts. Each player's centre and
// distance ordering must be independent of earlier queries in the same tick.
void TestDensePrompts()
{
	LevelLayout map{};
	EntityTemplate button;
	button.name = "button";
	button.components.push_back( { Fnv32( "Prompt" ), {} } );
	map.templates.push_back( button );
	for ( int i = 0; i < 256; ++i )
	{
		map.instances.push_back( { 0, { float( i ), 5, 0 }, 0, 0 } );
	}
	Simulation sim( SimConfig{}, map );
	ModSchema schema;
	flecs::world world;
	std::array<PlayerInput, kMaxPlayers> previous{};
	uint64_t rng = 1;
	InputFrame frame;
	mods::Context ctx( sim, schema, frame, previous, world, rng );
	for ( int centre = 4; centre < 252; ++centre )
	{
		const auto nearby = ctx.PromptsNear( { float( centre ), 5, 0 }, 4 );
		CHECK( nearby.size() == 9 );
		for ( size_t i = 0; i < nearby.size(); ++i )
		{
			const int distance = int( ( i + 1 ) / 2 );
			const int x = centre + ( i % 2 ? -distance : distance );
			CHECK( nearby[i].position.x == float( x ) && nearby[i].distance == float( distance ) );
		}
	}
}

// A client must play the server's map, not its own idea of a level. The server sends the baked
// bytes on join; if that were skipped, entities created later (players spawning) would differ.
void TestMapSync()
{
	// A small map that is clearly not the built-in sandbox.
	LevelLayout authored;
	authored.name = "net_test_arena";
	authored.spawnCenter = { -6.0f, 1.5f, -9.0f };
	authored.spawnRadius = 3.0f;
	authored.statics.push_back( { { 0.0f, -0.5f, 0.0f }, { 25.0f, 0.5f, 25.0f }, 0.0f, 0.0f } );
	authored.statics.push_back( { { 0.0f, 1.0f, -14.0f }, { 25.0f, 1.0f, 0.5f }, 0.0f, 0.0f } );
	authored.props.push_back( { ShapeKind::Box, { -6.0f, 0.5f, -5.0f }, { 0.5f, 0.5f, 0.5f } } );

	// A template the spawn button creates, so the bots exercise it over the network.
	EntityTemplate ball;
	ball.name = "ball";
	ball.visual = "prop_bouncy";
	AuthoredComponent shape;
	shape.id = Fnv32( "Shape" );
	shape.fields.push_back( { Fnv32( "kind" ), { int32_t( ShapeKind::Sphere ), 0, 0 } } );
	shape.fields.push_back( { Fnv32( "radius" ), { MapQuantize( 0.3f, kMapPositionScale ), 0, 0 } } );
	AuthoredComponent material;
	material.id = Fnv32( "Material" );
	material.fields.push_back( { Fnv32( "restitution" ), { MapQuantize( 0.8f, kMapPositionScale ), 0, 0 } } );
	AuthoredComponent prop;
	prop.id = Fnv32( "Prop" );
	prop.fields.push_back( { Fnv32( "lifetime_seconds" ), { MapQuantize( 4.0f, kMapPositionScale ), 0, 0 } } );
	ball.components = { shape, material, prop };
	authored.templates.push_back( ball );
	authored.instances.push_back( { 0, { -6.0f, 4.0f, -6.0f }, 0.0f, 0.0f } );
	authored.spawnTemplate = 0;

	QuantizeLayout( authored );

	std::vector<uint8_t> bytes;
	SerializeMap( authored, bytes );
	std::filesystem::path mapPath = std::filesystem::temp_directory_path() / "cb_net_test_arena.cbmap";
	std::string error;
	CHECK( WriteMapFile( mapPath.string(), bytes, error ) );

	Harness h( 17836, {}, mapPath.string() );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 3.0 );
	h.AddBot(); // late joiner: gets the map with its snapshot
	h.RunUntil( 6.0 );
	h.Report();

	CHECK( CountPlayers( h.server.Sim() ) == 3 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->State() == ClientState::Playing );
		CHECK( b.client->GetStats().desyncs == 0 );
		// The client rebuilt its simulation from the server's map, not from the built-in one.
		CHECK( b.client->Map().name == authored.name );
		CHECK( b.client->Map().statics.size() == authored.statics.size() );
		// The map's, and the mods' templates after them (the chest mod's, the props mod's kinds): the map
		// the server runs.
		std::vector<uint8_t> served;
		SerializeMap( h.server.Sim().Map(), served );
		CHECK( b.client->MapHash() == MapHash( served.data(), served.size() ) && b.client->MapHash() != MapHash( bytes.data(), bytes.size() ) );
		// Templates travel with the map, so clients can create the same entities the server does.
		CHECK( b.client->Map().templates.size() == 12 && b.client->Map().templates[1].name == "chest" &&
			   b.client->Map().templates[2].name.rfind( "props.", 0 ) == 0 ); // (and the props mod's kinds)
		CHECK( b.client->Map().templates[0].visual == "prop_bouncy" );
		CHECK( b.client->Map().spawnTemplate == 0 );
		int compared = 0;
		CHECK( h.CompareWithServer( b, compared ) == 0 );
		CHECK( compared > 20 );
	}

	// Players really did spawn where the map says, not where the sandbox would have put them.
	bool sawPlayer = false;
	Simulation& sim = h.server.Sim();
	for ( const auto& r : sim.Entities() )
	{
		flecs::entity e( sim.World(), r.entity );
		if ( e.has<Character>() == false )
		{
			continue;
		}
		sawPlayer = true;
		const Transform& t = e.get<Transform>();
		CHECK( t.position.z < 0.0f );
	}
	CHECK( sawPlayer );

	std::filesystem::remove( mapPath );
}

void TestLoopbackSession()
{
	Harness h( 17801 );
	for ( int i = 0; i < 4; ++i )
	{
		h.AddBot();
	}
	h.RunUntil( 3.0 );
	uint64_t lateAtJoin = h.server.GetStats().lateInputs;
	uint32_t tickAtJoin = h.server.Tick();
	h.RunUntil( 6.0 );
	h.Report();

	// Once settled, inputs must reach the server in time (loopback has no real latency).
	uint64_t lateSteady = h.server.GetStats().lateInputs - lateAtJoin;
	uint64_t playerTicks = uint64_t( h.server.Tick() - tickAtJoin ) * 4;
	std::printf( "    steady state: %llu late inputs of %llu player-ticks\n", (unsigned long long)lateSteady,
				 (unsigned long long)playerTicks );
	CHECK( kTimingChecks == false || lateSteady * 100 < playerTicks );

	CHECK( CountPlayers( h.server.Sim() ) == 4 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->State() == ClientState::Playing );
		CHECK( b.client->GetStats().desyncs == 0 );
		CHECK( b.client->GetStats().checksumsVerified >= 5 );
		int compared = 0;
		CHECK( h.CompareWithServer( b, compared ) == 0 );
		CHECK( compared > 100 );
		// The client runs ahead of the server (prediction), but not by much on loopback.
		RollbackSession* s = b.client->Session();
		// (How far ahead depends on how promptly the machine runs each thread: a slow CI runner's timing.)
		CHECK( kTimingChecks == false || s->CurrentTick() + 10 > h.server.Tick() );
		CHECK( kTimingChecks == false || s->CurrentTick() < h.server.Tick() + 10 );
	}

	// Slots are distinct.
	for ( size_t i = 0; i < h.bots.size(); ++i )
	{
		for ( size_t j = i + 1; j < h.bots.size(); ++j )
		{
			CHECK( h.bots[i].client->Slot() != h.bots[j].client->Slot() );
		}
	}
}

void TestLateJoin()
{
	Harness h( 17802 );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 3.0 );
	h.AddBot();
	h.RunUntil( 6.0 );
	h.Report();

	CHECK( CountPlayers( h.server.Sim() ) == 3 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->State() == ClientState::Playing );
		CHECK( b.client->GetStats().desyncs == 0 );
		CHECK( b.client->GetStats().welcomes == 1 );
		int compared = 0;
		CHECK( h.CompareWithServer( b, compared ) == 0 );
		CHECK( compared > 50 );
	}
	// The late joiner started from a snapshot well after tick 0.
	uint64_t unused;
	CHECK( h.bots[2].client->Session()->GetConfirmedHash( 10, unused ) == false );
}

void TestReconnect()
{
	Harness h( 17803 );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 2.0 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->State() == ClientState::Playing && b.client->Session() != nullptr );
	}

	PlayerSlot slot0 = h.bots[0].client->Slot();
	PlayerSlot slot1 = h.bots[1].client->Slot();

	// Client notices first (e.g. its network interface changed) and comes straight back.
	h.bots[0].client->DropConnectionHard();
	uint32_t frozenAt = h.bots[0].client->Session()->CurrentTick();
	bool sawFrozen = false;
	h.RunUntil( 2.5, [&]( double ) {
		if ( h.bots[0].client->State() != ClientState::Playing )
		{
			sawFrozen = sawFrozen || h.bots[0].client->Session()->CurrentTick() == frozenAt;
		}
	} );
	CHECK( sawFrozen );

	// Server drops the other one silently; the client has to time out first.
	h.server.DropClientHard( slot1, h.Now() );
	// The slot must still be reclaimed within the server's original grace.
	// Give both clients a full comparison interval after the slot is reclaimed.
	const bool reconnected = h.WaitFor( Harness::kReconnectGrace, [&] { return h.server.GetStats().reconnects == 2; } );
	h.RunUntil( h.Now() + 1.5 );
	h.Report();

	CHECK( reconnected );
	CHECK( CountPlayers( h.server.Sim() ) == 2 );
	CHECK( h.server.GetStats().reconnects == 2 );
	CHECK( h.bots[0].client->Slot() == slot0 );
	CHECK( h.bots[1].client->Slot() == slot1 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->State() == ClientState::Playing );
		CHECK( b.client->GetStats().welcomes == 2 );
		CHECK( b.client->GetStats().desyncs == 0 );
		int compared = 0;
		CHECK( h.CompareWithServer( b, compared ) == 0 );
		CHECK( compared > 50 );
	}
}

void TestGraceExpiry()
{
	Harness h( 17804 );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 1.5 );
	CHECK( CountPlayers( h.server.Sim() ) == 2 );

	// Stop updating bot 1 entirely: its connection times out and the grace period expires.
	Bot gone = std::move( h.bots[1] );
	h.bots.pop_back();
	gone.client.reset();
	CHECK( h.WaitForDeparture() );
	h.Report();
	CHECK( CountPlayers( h.server.Sim() ) == 1 );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

void TestLossySession()
{
	// A bad connection: ~70 ms RTT with jitter, 3% loss and duplicates each way.
	std::filesystem::path replayPath = std::filesystem::temp_directory_path() / "cinderbox_net_test.cbr";
	{
		Harness h( 17805, replayPath.string() );
		net::NetSimConfig bad;
		bad.latencyMs = 30;
		bad.jitterMs = 10;
		bad.lossPercent = 3.0f;
		bad.duplicatePercent = 1.0f;
		bad.seed = 7;
		h.AddNetSim( 17806, bad );
		for ( int i = 0; i < 4; ++i )
		{
			h.AddBot();
		}
		// In the real-time test a client's rollback must not hold up the server,
		// the UDP relay or the other clients. Each bot owns its update loop until
		// we join it. Slow builds keep RunUntil's shared, paced session clock.
		std::vector<Bot> clients;
		std::vector<std::thread> workers;
		std::atomic<bool> running = true;
		if ( kTimingChecks )
		{
			clients.swap( h.bots ); // RunUntil now services only the server and relay.
			for ( Bot& bot : clients )
			{
				workers.emplace_back( [&bot, &running, start = h.start] {
					while ( running.load() )
					{
						const double now = std::chrono::duration<double>( Clock::now() - start ).count();
						bot.client->Update( now, [&bot]( uint32_t tick ) { return bot.Sample( tick ); } );
						std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
					}
				} );
			}
		}
		h.RunUntil( 4.0 );
		const uint32_t tickBefore = h.server.Tick();
		const uint64_t lateBefore = h.server.GetStats().lateInputs;
		const uint64_t expectedBefore = h.server.GetStats().inputTicks;
		h.RunUntil( 10.0 );
		if ( kTimingChecks )
		{
			running = false;
			for ( auto& worker : workers )
			{
				worker.join();
			}
			clients.swap( h.bots );
		}
		h.Report();

		// Once settled, lost packets must not make inputs late (no head-of-line blocking, and the
		// prediction window grows with the latency).
		uint64_t late = h.server.GetStats().lateInputs - lateBefore;
		uint64_t expected = h.server.GetStats().inputTicks - expectedBefore;
		std::printf( "    steady state: %llu late inputs of %llu (%.2f%%), windows", (unsigned long long)late,
					 (unsigned long long)expected, expected ? 100.0 * double( late ) / double( expected ) : 0.0 );
		for ( Bot& b : h.bots )
		{
			std::printf( " %u", b.client->GetStats().rollbackWindow );
		}
		std::printf( "; stalled" );
		for ( Bot& b : h.bots )
		{
			std::printf( " %.2fs (%llu of %llu batches no use)", b.client->GetStats().stalledSeconds,
						 (unsigned long long)b.client->GetStats().batchesIgnored, (unsigned long long)b.client->GetStats().batchesReceived );
		}
		std::printf( "; frames sent again %llu\n", (unsigned long long)h.server.GetStats().framesResent );
		CHECK( expected > 0 && expected == 4 * uint64_t( h.server.Tick() - tickBefore ) );
		CHECK( kTimingChecks == false || late * 50 < expected ); // under 2%

		auto ps = h.proxy->GetStats();
		std::printf( "    netsim: %u links, %llu forwarded, %llu dropped, %llu duplicated\n", ps.links,
					 (unsigned long long)ps.forwarded, (unsigned long long)ps.dropped, (unsigned long long)ps.duplicated );
		CHECK( ps.dropped > 0 );
		CHECK( CountPlayers( h.server.Sim() ) == 4 );
		for ( Bot& b : h.bots )
		{
			CHECK( b.client->State() == ClientState::Playing );
			CHECK( b.client->GetStats().desyncs == 0 );
			CHECK( b.client->GetStats().rttMs >= 50 );
			CHECK( b.client->Session()->GetStats().rollbacks > 0 );
			int compared = 0;
			CHECK( h.CompareWithServer( b, compared ) == 0 );
			CHECK( compared > 100 );
		}
	}

	// The server recorded the session; replaying it reproduces every recorded checksum.
	net::ReplayReader replay;
	std::string error;
	CHECK( replay.Open( replayPath.string(), error ) );
	CHECK( replay.Fingerprint() == BuildFingerprint() );
	CHECK( replay.Frames().size() > 500 );
	CHECK( replay.Checksums().size() > 5 );
	Simulation sim( replay.Config(), replay.Map() ); // (the map it ran: its mods' kinds in it)
	sim.SetAnimGraph( replay.Graph() ); // what the server ran: the character's state machine
	sim.SetAnimPacks( replay.Packs() );
	sim.SetMotions( replay.MotionSets() );
	sim.SetItemShapes( replay.Schema().itemShapes ); // where each kind is stowed
	size_t next = 0;
	size_t verified = 0;
	for ( const InputFrame& frame : replay.Frames() )
	{
		while ( next < replay.Checksums().size() && replay.Checksums()[next].tick == sim.Tick() )
		{
			CHECK( sim.ComputeHash() == replay.Checksums()[next].hash );
			++verified;
			++next;
		}
		sim.Step( frame );
	}
	std::printf( "    replay: %zu ticks, %zu checksums verified\n", replay.Frames().size(), verified );
	CHECK( verified > 5 );
	std::filesystem::remove( replayPath );
}

// About 18 degrees down (65536 = a full turn): from one spawn point's eye to the next one's chest.
constexpr int16_t kAimAtChest = -3300;

// Server mods end to end: one player picks the pistol and shoots another until it dies. The rules
// run only on the server; the clients only receive commands and must agree with it on everything,
// ragdoll included, while seeing the board values and events the mods published.
void TestModsSession()
{
	Harness h( 47790 );
	const ModSchema& schema = h.server.Schema();
	CHECK( schema.FindField( "combat.health" ) != nullptr );
	CHECK( schema.FindEvent( "item.use" ) >= 0 );
	CHECK( kKeyUse != 0 );
	ActionBits fire = kKeyUse;
	ActionBits pistol = kKeySlot1;
	ActionBits spawn = schema.ActionMask( "spawn_prop" );

	// Slot 0 stands at x = -5.25 and slot 1 at x = -3.75 (the sandbox spawn grid): slot 0 looks
	// toward +X at slot 1, 1.5 m away, and a little down from its eye to the chest (players are hit
	// by their hitboxes, and the eye is level with the top of the head).
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.cameraPitch = kAimAtChest;
		uint32_t t = tick % 1000;
		if ( t >= 100 && t < 110 )
		{
			in.actions = pistol;
		}
		else if ( t >= 150 && t < 400 && ( t % 20 ) < 3 )
		{
			// Held for a few ticks like a real click, so one late input cannot swallow it.
			in.actions = fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.actions = ( tick % 40 ) < 3 ? spawn : 0;
		return in;
	};
	Bot& shooter = h.bots[0];
	Bot& target = h.bots[1];

	bool sawDeadOnClient = false;
	bool sawRagdollOnClient = false;
	uint32_t targetEventsSeen = 0;
	int killedEvent = schema.FindEvent( "combat.killed" );
	const BoardField* deadField = schema.FindField( "combat.dead" );
	h.RunUntil( 9.0, [&]( double ) {
		RollbackSession* s = target.client->Session();
		if ( s == nullptr || target.client->Schema().fields.empty() )
		{
			return;
		}
		Simulation& sim = s->Sim();
		uint32_t me = sim.PlayerNetId( target.client->Slot() );
		if ( me != 0 && sim.BoardValue( me, deadField->slot ) == 1 )
		{
			sawDeadOnClient = true;
		}
		for ( const auto& r : sim.Entities() )
		{
			sawRagdollOnClient |= flecs::entity( sim.World(), r.entity ).has<Ragdoll>();
		}
		const SimGlobals& g = sim.Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == killedEvent && e.netIdB == me )
			{
				++targetEventsSeen;
			}
		}
	} );
	h.Report();

	Simulation& server = h.server.Sim();
	uint32_t shooterId = server.PlayerNetId( shooter.client->Slot() );
	uint32_t targetId = server.PlayerNetId( target.client->Slot() );
	const BoardField* kills = schema.FindField( "combat.kills" );
	const BoardField* deaths = schema.FindField( "combat.deaths" );
	std::printf( "    shooter kills %d, target deaths %d, target health %d\n", server.BoardValue( shooterId, kills->slot ),
				 server.BoardValue( targetId, deaths->slot ), server.BoardValue( targetId, schema.FindField( "combat.health" )->slot ) );
	CHECK( server.BoardValue( shooterId, kills->slot ) >= 1 );
	CHECK( server.BoardValue( targetId, deaths->slot ) >= 1 );
	// The pistol out means aiming, in the pose itself: the shooter aims, the target does not.
	CHECK( server.EntityAnimState( shooterId ) != nullptr && server.EntityAnimState( shooterId )->aiming == 1 );
	CHECK( server.EntityAnimState( targetId ) != nullptr && server.EntityAnimState( targetId )->aiming == 0 );
	CHECK( sawDeadOnClient );
	CHECK( sawRagdollOnClient );
	CHECK( targetEventsSeen > 0 );
	// Respawned by the time the session ends.
	CHECK( server.PlayerCharacter( target.client->Slot() )->dead == 0 );

	// The target's spawn presses made props through the props mod.
	uint32_t owned = 0;
	for ( const auto& r : server.Entities() )
	{
		const Spawned* p = flecs::entity( server.World(), r.entity ).try_get<Spawned>();
		owned += p != nullptr && p->owner == targetId ? 1 : 0;
	}
	std::printf( "    target owns %u props\n", owned );
	CHECK( owned > 0 );

	for ( Bot& b : h.bots )
	{
		int compared = 0;
		CHECK( h.CompareWithServer( b, compared ) == 0 );
		CHECK( compared > 100 );
		CHECK( b.client->GetStats().desyncs == 0 );
		CHECK( b.client->GetStats().checksumsVerified > 0 );
	}
}

// A client that stalls for a moment (a hitch, a dragged window) comes back behind the server. It must
// catch up quickly: until it does, every input it sends arrives late and the server drops presses.
void TestStallRecovery()
{
	Harness h( 47795 );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 2.0 );

	// Stall the second bot for 0.4 s: the server keeps ticking, the bot does nothing.
	Bot& stalled = h.bots[1];
	double resumeAt = h.Now() + 0.4;
	while ( h.Now() < resumeAt )
	{
		double now = h.Now();
		h.server.Update( now );
		h.bots[0].client->Update( now, [&]( uint32_t tick ) { return h.bots[0].Sample( tick ); } );
		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
	}

	// Let it notice, then count what arrives late over the next second.
	h.RunUntil( h.Now() + 0.25 );
	uint64_t lateBefore = h.server.GetStats().lateInputs;
	h.RunUntil( h.Now() + 1.0 );
	uint64_t late = h.server.GetStats().lateInputs - lateBefore;
	std::printf( "    after a 0.4 s stall: %llu late inputs in the next second, clock error %.1f ticks\n",
				 (unsigned long long)late, stalled.client->GetStats().tickError );
	h.Report();
	if ( kTimingChecks )
	{
		CHECK( late < 10 );
	}
	CHECK( stalled.client->GetStats().desyncs == 0 );
}

// Names: cleaned up by the server, made unique, and known to every client by slot.
void TestNames()
{
	using namespace net;
	CHECK( SanitizeName( "  Sam  ", 0 ) == "Sam" );
	CHECK( SanitizeName( "a\tb\nc", 0 ) == "abc" );
	CHECK( SanitizeName( "", 4 ) == "Player 5" );
	CHECK( SanitizeName( std::string( 40, 'x' ), 0 ).size() == kMaxPlayerName );
	// A cut never lands inside a UTF-8 character ("\xc3\xa9" is one).
	std::string accents;
	for ( int i = 0; i < 20; ++i )
	{
		accents += "\xc3\xa9";
	}
	std::string cut = SanitizeName( accents, 0 );
	CHECK( cut.size() % 2 == 0 && cut.size() <= kMaxPlayerName );

	Harness h( 47797 );
	h.AddBot( 8, "Sam" );
	h.AddBot( 8, "Sam" );
	h.AddBot( 8, "\x01" );
	h.RunUntil( 2.0 );
	for ( Bot& b : h.bots )
	{
		const auto& names = b.client->Names();
		std::printf( "    bot sees: [%s] [%s] [%s]\n", names[0].c_str(), names[1].c_str(), names[2].c_str() );
		CHECK( names[0] == "Sam" );
		CHECK( names[1] == "Sam (2)" );
		CHECK( names[2] == "Player 3" );
	}

	// A player leaving is gone from everyone's roster.
	h.bots[1].client->DropConnectionHard();
	h.bots.erase( h.bots.begin() + 1 );
	CHECK( h.WaitForDeparture() );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->Names()[1].empty() );
	}
}

// A look published again while the server runs: the item players need changes for everyone
// connected (their schema says the new one, and says it changed) and for whoever joins later; the
// simulation does not notice. An item of a mod the server does not announce is not taken.
void TestItemsReplaced()
{
	using namespace net;
	const std::string first( 64, 'a' ), second( 64, 'b' );
	{
		MsgPackages msg, back;
		msg.packages = { { "melee", first }, { "pistol", second } };
		std::vector<uint8_t> bytes;
		Encode( msg, bytes );
		ByteReader r( bytes.data(), bytes.size() );
		CHECK( ReadType( r ) == MsgType::Packages && Decode( r, back ) && back.packages == msg.packages );
	}
	Harness h( 47891, {}, {}, {}, [&]( ServerOptions& options ) { options.packages = { { "melee", first }, { "pistol", first } }; } );
	h.AddBot();
	h.RunUntil( 1.5 );
	uint64_t before = h.bots[0].client->SchemaGeneration();
	CHECK( h.bots[0].client->Schema().packages.size() == 2 && h.bots[0].client->Schema().packages[0].sha256 == first );
	CHECK( h.server.ReplaceItem( { "nothing", second } ) == false );
	CHECK( h.server.ReplaceItem( { "melee", second } ) );
	h.RunUntil( h.Now() + 1.0 );
	CHECK( h.bots[0].client->SchemaGeneration() == before + 1 );
	CHECK( h.bots[0].client->Schema().packages[0].sha256 == second && h.bots[0].client->Schema().packages[1].sha256 == first );
	h.AddBot();
	h.RunUntil( h.Now() + 1.5 );
	CHECK( h.bots[1].client->Schema().packages[0].sha256 == second );
	h.Report();
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// Deathmatch rounds end to end: kills score, the limit ends the round, everyone is frozen through
// the intermission, and the next round starts clean. Clients agree with the server throughout.
// SHA-256 test vectors, and a character package read the way the server reads one (M299: a cooked
// item): the file players have, checked against its hash, then by the package reader.
void TestCharacterPackage()
{
	CHECK( Sha256Hex( "", 0 ) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" );
	CHECK( Sha256Hex( "abc", 3 ) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" );
	const char* twoBlocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; // 56 bytes: padding spills over
	CHECK( Sha256Hex( twoBlocks, std::strlen( twoBlocks ) ) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" );

	namespace fs = std::filesystem;
	const fs::path dir = fs::temp_directory_path() / "cinderbox_character_test";
	const fs::path baked = dir / "project" / ".cinderbox" / "characters" / "example";
	const std::string workshop = ( dir / "workshop" ).string();
	fs::remove_all( dir );
	fs::create_directories( baked );
	CHECK( anim::AnimSet::CreateProcedural()->Save( baked.string() ) );
	std::ofstream( baked / "character.tscn" ) << "[gd_scene]"; // (no baked file: not cooked)
	auto put = [&]( const std::vector<uint8_t>& bytes, ModPackage& manifest ) {
		manifest.mod = "example";
		manifest.sha256 = manifest.sha256.empty() ? Sha256Hex( bytes.data(), bytes.size() ) : manifest.sha256;
		const fs::path path = PackagePath( workshop, manifest );
		fs::create_directories( path.parent_path() );
		std::ofstream( path, std::ios::binary ).write( reinterpret_cast<const char*>( bytes.data() ), std::streamsize( bytes.size() ) );
	};
	// (False when it could not be cooked: a lambda that returns a value cannot CHECK.)
	auto cook = [&]( bool withHitboxes, std::vector<uint8_t>& bytes, cb::package::Package& cooked ) {
		if ( withHitboxes )
		{
			std::ofstream( baked / "hitboxes.cfg" ) << anim::FormatHitboxes( anim::DefaultHitboxes() );
		}
		else
		{
			fs::remove( baked / "hitboxes.cfg" );
		}
		std::string why;
		const bool ok = cb::package::CookFolder( ( dir / "project" ).string(), "example", cooked, why ) && cb::package::Cook( cooked, bytes, why );
		if ( ok == false )
		{
			std::printf( "    not cooked: %s\n", why.c_str() );
		}
		return ok;
	};

	std::vector<uint8_t> bytes;
	cb::package::Package cooked;
	CHECK( cook( true, bytes, cooked ) );
	const bool noScene = std::none_of( cooked.chunks.begin(), cooked.chunks.end(), []( const cb::package::Chunk& c ) { return c.name.find( ".tscn" ) != std::string::npos; } );
	CHECK( cooked.chunks.size() >= 4 && noScene ); // anim.cfg, graph.cfg, hitboxes.cfg, the skeleton and clips
	ModPackage manifest;
	put( bytes, manifest );
	std::string error, warnings;
	std::shared_ptr<const cb::package::Package> read = LoadPackage( workshop, manifest, error );
	CHECK( read != nullptr );
	auto character = read != nullptr ? LoadCharacterPackage( *read, "example", error, warnings ) : nullptr;
	CHECK( character != nullptr );
	if ( character != nullptr )
	{
		CHECK( character->name == "example" );
		CHECK( character->hitboxes.boxes.size() == anim::DefaultHitboxes().boxes.size() );
		CHECK( character->animations->Skeleton().num_joints() == anim::AnimSet::CreateProcedural()->Skeleton().num_joints() );
	}

	// Not the file the manifest names (a file in its place): refused.
	ModPackage wrong = manifest;
	wrong.sha256[0] = wrong.sha256[0] == '0' ? '1' : '0';
	put( bytes, wrong );
	CHECK( LoadPackage( workshop, wrong, error ) == nullptr && error.find( "not the package" ) != std::string::npos );
	// Not there at all.
	ModPackage gone = manifest;
	gone.sha256 = std::string( 64, 'a' );
	CHECK( LoadPackage( workshop, gone, error ) == nullptr && error.find( "no package" ) != std::string::npos );
	// Its hash, but no package (a pack, as items were until M299): refused by the reader.
	const std::string zip = "PK\x05\x06" + std::string( 18, '\0' );
	ModPackage old;
	put( std::vector<uint8_t>( zip.begin(), zip.end() ), old );
	CHECK( LoadPackage( workshop, old, error ) == nullptr && error.find( "refused" ) != std::string::npos );
	std::printf( "    an old pack: %s\n", error.substr( error.find( "refused" ) ).c_str() );

	// No hitboxes: refused.
	ModPackage bare;
	CHECK( cook( false, bytes, cooked ) );
	put( bytes, bare );
	read = LoadPackage( workshop, bare, error );
	CHECK( read != nullptr && LoadCharacterPackage( *read, "example", error, warnings ) == nullptr );
	CHECK( error.find( "hitboxes.cfg" ) != std::string::npos );

	fs::remove_all( dir );
}

// Hitboxes in a session: aiming at the head does the pistol's head damage (x2 by default), so the
// target falls in two hits instead of four.
// The sneak mod: holding the crouch key swaps the player's Base layer for the mod's pack (loaded
// from its client project, fitted to the mannequin), in the server's simulation and so in its hit
// tests; letting go restores it. Bots follow without desyncs.
// Items in the world, end to end: the pickup mod drops one of every item kind around the spawn;
// slot 0 takes out the bat, throws it (G), walks after it and presses E until it holds something
// again. The bat takes holding (its mod's "pickup.hold_seconds"): a tap does nothing, a held key
// fills "pickup.progress" and then takes it. The thrown bat's physics runs on the server and on
// both clients, which must agree.
void TestPickup()
{
	Harness h( 47804, {}, {}, { { "pickup.spawn_each", "1" } } );
	const ModSchema& schema = h.server.Schema();
	ActionBits bat = kKeySlot2;
	ActionBits pickup = schema.ActionMask( "pickup" );
	ActionBits drop = schema.ActionMask( "drop" );
	const BoardField* target = schema.FindField( "pickup.target" );
	const BoardField* progress = schema.FindField( "pickup.since" );
	const BoardField* hold = schema.FindField( "pickup.hold" );
	CHECK( bat != 0 && pickup != 0 && drop != 0 && target != nullptr && progress != nullptr && hold != nullptr &&
		   schema.itemKinds.size() >= 2 );
	if ( target == nullptr || progress == nullptr || hold == nullptr )
	{
		return;
	}
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		if ( tick >= 100 && tick < 110 )
		{
			in.actions = bat;
		}
		else if ( tick >= 170 && tick < 175 )
		{
			in.actions = drop;
		}
		else if ( tick >= 200 && tick < 420 )
		{
			in.moveForward = tick < 272 ? 127 : 0; // up to where the thrown bat came to lie
			// Taps first (too short for a bat), then holds.
			in.actions = tick < 320 ? ( ( tick % 20 ) < 2 ? pickup : 0 ) : ( ( tick % 60 ) < 50 ? pickup : 0 );
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	Simulation& server = h.server.Sim();
	auto lying = [&]() {
		int n = 0;
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			const HeldItem* item = flecs::entity( server.World(), r.entity ).try_get<HeldItem>();
			n += item != nullptr && item->holder == 0 ? 1 : 0;
		}
		return n;
	};
	int mostLying = 0;
	bool heldBat = false;
	bool thrown = false;
	bool targeted = false;
	bool heldAgain = false;
	bool tappedInVain = false;
	bool halfway = false;
	bool needsHolding = false;
	int sinceChanges = 0;
	int32_t lastSince = 0;
	h.RunUntil( 8.0, [&]( double ) {
		uint32_t me = server.PlayerNetId( h.bots[0].client->Slot() );
		uint32_t inHand = server.HeldItemOf( me, kSocketRightHand );
		mostLying = std::max( mostLying, lying() );
		heldBat |= inHand != 0 && server.Tick() < 170;
		thrown |= heldBat && inHand == 0 && server.Tick() > 175 && server.Tick() < 200;
		targeted |= server.BoardValue( me, target->slot ) != 0;
		heldAgain |= thrown && inHand != 0 && server.Tick() > 200;
		// Taps (before tick 320) never take the bat; a held key shows progress on the way.
		tappedInVain |= server.Tick() > 300 && server.Tick() < 320 && inHand == 0 && server.BoardValue( me, target->slot ) != 0;
		// What a look draws: from the tick the hold began, over the time it takes.
		int32_t began = server.BoardValue( me, progress->slot );
		float takes = BoardToFloat( server.BoardValue( me, hold->slot ) ) * float( server.Config().tickRate );
		float fill = began > 0 && takes > 0.0f ? float( int32_t( server.Tick() ) - began ) / takes : 0.0f;
		sinceChanges += began != lastSince ? 1 : 0;
		lastSince = began;
		halfway |= fill > 0.2f && fill < 0.9f;
		needsHolding |= BoardToFloat( server.BoardValue( me, hold->slot ) ) > 0.4f;
	} );
	h.Report();
	{
		// Where the thrown bats came to lie from the player (the pickup's reach is 1.5 m along the ground).
		uint32_t me = server.PlayerNetId( h.bots[0].client->Slot() );
		const Transform* at = server.EntityTransform( me );
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			flecs::entity e( server.World(), r.entity );
			const HeldItem* item = e.try_get<HeldItem>();
			const Transform* where = e.try_get<Transform>();
			if ( item != nullptr && item->holder == 0 && where != nullptr && at != nullptr && int( item->kind ) == schema.FindItemKind( "melee.bat" ) )
			{
				std::printf( "    a bat lies %.2f m ahead and %.2f m to the side of the player, %.2f m up\n", where->position.z - at->position.z,
							 where->position.x - at->position.x, where->position.y );
			}
		}
	}
	std::printf( "    most lying %d, bat held %d, thrown %d, targeted %d, held again %d\n", mostLying, int( heldBat ), int( thrown ),
				 int( targeted ), int( heldAgain ) );
	// (One of every kind but the two grenades, which are not for picking up and are not scattered.)
	CHECK( mostLying >= int( schema.itemKinds.size() ) - 2 );
	// The bat's body is the one authored in its scene and baked (not the default small box).
	int batKind = schema.FindItemKind( "melee.bat" );
	CHECK( batKind >= 0 && std::max( schema.itemShapes[size_t( batKind )].half.x, schema.itemShapes[size_t( batKind )].half.z ) > 0.3f && schema.itemShapes[size_t( batKind )].mass > 1.0f );
	CHECK( heldBat && thrown && targeted && heldAgain );
	std::printf( "    taps did nothing %d, \"pickup.hold\" said so %d, progress seen on the way %d\n", int( tappedInVain ),
				 int( needsHolding ), int( halfway ) );
	CHECK( tappedInVain && needsHolding && halfway );
	// The board changes when a hold starts and ends, not while it runs.
	std::printf( "    \"pickup.since\" changed %d times\n", sinceChanges );
	CHECK( sinceChanges >= 2 && sinceChanges < 40 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// The inventory: a life starts with a pistol (slot 1) and a bat (slot 2), carried but put away.
// Switching slots moves items between the hand and stowed and never drops or makes one. A slot is a
// place, not a kind's: picking up a bat that lies in the world while carrying one puts it in the
// free slot and into the hand, and the first stays in its own. Each bat comes out by its own slot's
// key, the one asked for. A thrown bat leaves its slot empty and the other where it was. The number
// of items never changes. (What a life starts with is counted, not assumed: the rifle is local, and
// a checkout without it starts with one item fewer.)
void TestInventory()
{
	// (A grid of 8 x 1, the server's options: room for the bat picked up.)
	Harness h( 47805, {}, {}, { { "pickup.spawn_each", "1" }, { "inventory.columns", "8" }, { "inventory.rows", "1" } } );
	const ModSchema& schema = h.server.Schema();
	CHECK( h.server.Sim().Config().slots == 8 );
	ActionBits gunSlot = kKeySlot1;
	ActionBits batSlot = kKeySlot2;
	// The slot the picked-up bat went to (the first free one), as its key is in a player's input.
	std::atomic<int> pickedSlot{ -1 };
	ActionBits pickup = schema.ActionMask( "pickup" );
	ActionBits drop = schema.ActionMask( "drop" );
	int gunKind = schema.FindItemKind( "gun.pistol" );
	int batKind = schema.FindItemKind( "melee.bat" );
	CHECK( gunSlot != 0 && batSlot != 0 && pickup != 0 && drop != 0 && gunKind >= 0 && batKind >= 0 );
	if ( gunKind < 0 || batKind < 0 )
	{
		return;
	}
	Simulation& server = h.server.Sim();
	struct Count
	{
		int lying = 0;
		int carried = 0; // by `holder`
		int stowed = 0;	 // of those
		int total = 0;
	};
	auto count = [&]( uint32_t holder ) {
		Count c;
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			const HeldItem* item = flecs::entity( server.World(), r.entity ).try_get<HeldItem>();
			if ( item == nullptr )
			{
				continue;
			}
			c.total += 1;
			c.lying += item->holder == 0 ? 1 : 0;
			c.carried += holder != 0 && item->holder == holder ? 1 : 0;
			c.stowed += holder != 0 && item->holder == holder && item->stowed != 0 ? 1 : 0;
		}
		return c;
	};
	auto kindOf = [&]( uint32_t netId ) {
		const HeldItem* item = netId != 0 ? server.FindEntity( netId ).try_get<HeldItem>() : nullptr;
		return item != nullptr ? int( item->kind ) : -1;
	};
	// The bat the pickup mod left lying at the start.
	uint32_t lyingBat = 0;
	bool reached = false;
	h.AddBot().script = [&, gunSlot, batSlot, pickup, drop]( uint32_t tick ) {
		PlayerInput in;
		uint32_t me = server.PlayerNetId( h.bots[0].client->Slot() );
		if ( ( tick >= 100 && tick < 110 ) || ( tick >= 560 && tick < 570 ) )
		{
			in.actions = batSlot;
		}
		else if ( ( tick >= 150 && tick < 160 ) || ( tick >= 520 && tick < 530 ) || ( tick >= 670 && tick < 680 ) )
		{
			in.actions = gunSlot;
		}
		else if ( tick >= 600 && tick < 605 && pickedSlot >= 0 )
		{
			in.slotKeys = uint16_t( 1u << pickedSlot );
		}
		else if ( tick >= 640 && tick < 645 )
		{
			in.actions = drop;
		}
		else if ( tick >= 200 && tick < 500 && reached == false && me != 0 && lyingBat != 0 )
		{
			// Walk to the lying bat, looking at it, pressing E in pulses (a bat takes holding).
			const Transform* at = server.EntityTransform( me );
			const Transform* to = server.EntityTransform( lyingBat );
			if ( at != nullptr && to != nullptr )
			{
				float dx = to->position.x - at->position.x;
				float dz = to->position.z - at->position.z;
				in.cameraYaw = detmath::RadiansToYaw( std::atan2( dx, dz ) );
				in.moveForward = dx * dx + dz * dz > 0.8f * 0.8f ? 127 : 0;
				in.actions = ( tick % 60 ) < 50 ? pickup : 0;
			}
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	bool startsStowed = false;
	bool batOut = false;
	bool gunOut = false;
	bool droppedBySwitching = false;
	bool bothKept = false;
	bool awayAndKept = false;
	bool ownBatOut = false;
	bool pickedOut = false;
	bool thrown = false;
	bool gunAfterThrow = false;
	bool slotsAtStart = false;
	bool slotsWithTwo = false;
	bool slotsAfterThrow = false;
	uint32_t ownBat = 0;
	int start = 0;		 // what a life starts with
	int lyingAtStart = 0; // what the pickup mod left lying: one of each kind
	int startTotal = 0;
	int leastTotal = 1000;
	int mostTotal = 0;
	h.RunUntil( 12.5, [&]( double ) {
		uint32_t tick = server.Tick();
		uint32_t me = server.PlayerNetId( h.bots[0].client->Slot() );
		if ( me == 0 )
		{
			return;
		}
		uint32_t inHand = server.HeldItemOf( me, kSocketRightHand );
		Count c = count( me );
		if ( tick > 80 )
		{
			startTotal = startTotal == 0 ? c.total : startTotal;
			leastTotal = std::min( leastTotal, c.total );
			mostTotal = std::max( mostTotal, c.total );
		}
		if ( lyingBat == 0 )
		{
			for ( const Simulation::EntityRef& r : server.Entities() )
			{
				const HeldItem* item = flecs::entity( server.World(), r.entity ).try_get<HeldItem>();
				lyingBat = item != nullptr && item->holder == 0 && int( item->kind ) == batKind ? r.netId : lyingBat;
			}
		}
		if ( tick > 80 && tick < 100 && inHand == 0 && c.carried > 0 && c.stowed == c.carried )
		{
			// The items of every mod the checkout has (tests run every mod), and one of each lying about.
			startsStowed = c.carried >= 2 && c.carried <= 7 && c.lying >= 2;
			start = c.carried;
			lyingAtStart = c.lying;
		}
		if ( tick > 130 && tick < 150 && kindOf( inHand ) == batKind )
		{
			batOut = c.carried == start && c.stowed == start - 1;
			ownBat = inHand;
		}
		// What is in each slot is the simulation's to say (the look reads it from there).
		uint32_t pistolSlot = server.SlotItem( me, 0 );
		uint32_t batsSlot = server.SlotItem( me, 1 );
		const HeldItem* picked = lyingBat != 0 ? server.FindEntity( lyingBat ).try_get<HeldItem>() : nullptr;
		if ( picked != nullptr && picked->holder == me && picked->slot != kNoSlot )
		{
			pickedSlot = int( picked->slot );
		}
		uint32_t freeSlot = pickedSlot >= 0 ? server.SlotItem( me, uint8_t( pickedSlot.load() ) ) : 0;
		slotsAtStart |= tick > 130 && tick < 150 && ownBat != 0 && batsSlot == ownBat && kindOf( pistolSlot ) == gunKind;
		slotsWithTwo |= reached && tick < 640 && batsSlot == ownBat && freeSlot == lyingBat && pickedSlot > 1 && kindOf( pistolSlot ) == gunKind;
		slotsAfterThrow |= tick > 700 && batsSlot == ownBat && pickedSlot > 1 && freeSlot == 0 && kindOf( pistolSlot ) == gunKind;
		gunOut |= tick > 180 && tick < 200 && kindOf( inHand ) == gunKind && c.carried == start && c.stowed == start - 1;
		droppedBySwitching |= tick > 100 && tick < 200 && c.lying != lyingAtStart;
		// The lying bat is in the hand: picked up, into the free slot; the first bat is still carried.
		if ( inHand == lyingBat && lyingBat != 0 && tick < 520 )
		{
			reached = true;
			const HeldItem* old = ownBat != 0 ? server.FindEntity( ownBat ).try_get<HeldItem>() : nullptr;
			// (By the bats themselves: with more than one free slot the bot may pick up something else too.)
			bothKept |= old != nullptr && old->holder == me && old->stowed != 0 && c.carried > start;
		}
		// The pistol's slot: the picked-up bat is put away and kept.
		awayAndKept |= tick > 545 && tick < 560 && kindOf( inHand ) == gunKind && picked != nullptr && picked->holder == me && picked->stowed != 0;
		// The bats' own keys: each brings out its own.
		ownBatOut |= tick > 585 && tick < 600 && inHand == ownBat && ownBat != 0 && picked != nullptr && picked->stowed != 0;
		pickedOut |= tick > 625 && tick < 640 && inHand == lyingBat && reached;
		thrown |= tick > 655 && tick < 670 && inHand == 0 && picked != nullptr && picked->holder == 0 && ownBat != 0 &&
				  server.FindEntity( ownBat ).get<HeldItem>().holder == me;
		gunAfterThrow |= tick > 690 && tick < 710 && kindOf( inHand ) == gunKind;
	} );
	h.Report();
	std::printf( "    a life starts with %d items (%d lying about); starts stowed %d, bat out %d, pistol out %d, dropped by switching %d\n", start,
				 lyingAtStart, int( startsStowed ), int( batOut ), int( gunOut ), int( droppedBySwitching ) );
	std::printf( "    picked up the lying bat %d, both bats kept %d; put away and kept %d; the first bat's key %d, the second's %d\n", int( reached ),
				 int( bothKept ), int( awayAndKept ), int( ownBatOut ), int( pickedOut ) );
	std::printf( "    thrown %d, pistol after %d; items %d at the start, %d to %d throughout\n", int( thrown ), int( gunAfterThrow ), startTotal,
				 leastTotal, mostTotal );
	CHECK( startsStowed && batOut && gunOut );
	CHECK( droppedBySwitching == false );
	CHECK( reached && bothKept );
	CHECK( awayAndKept && ownBatOut && pickedOut );
	CHECK( thrown && gunAfterThrow );
	std::printf( "    the slots: at the start %d, with two bats %d, after the throw %d\n", int( slotsAtStart ), int( slotsWithTwo ),
				 int( slotsAfterThrow ) );
	CHECK( slotsAtStart && slotsWithTwo && slotsAfterThrow );
	CHECK( startTotal == lyingAtStart + 2 * start && leastTotal == startTotal && mostTotal == startTotal ); // none made, none lost
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// An item's body as its scene's bake writes it (items/<kind>.cfg): parsed, and refused when it is
// not a body the physics can build.
void TestItemShapes()
{
	ItemShape shape;
	std::string error;
	CHECK( ParseItemShape( "# baked\nshape box\nhalf 0.035 0.035 0.41\ncenter 0 0 -0.31\nmass 1.1\n", shape, error ) );
	CHECK( shape.kind == 0 && shape.half.z == 0.41f && shape.center.z == -0.31f && shape.mass == 1.1f );
	CHECK( ParseItemShape( "shape sphere\r\nhalf 0.2 0.2 0.2\r\n", shape, error ) && shape.kind == 1 && shape.mass == 1.0f );
	CHECK( shape.friction == 0.6f && shape.restitution == 0.0f ); // the usual, when the file does not say
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nfriction 0.05\nbounce 0.7\n", shape, error ) && shape.friction == 0.05f &&
		   shape.restitution == 0.7f );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nbounce 1.5\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape sphere\nhalf 0.1 0.1 0.1\nrolling 0.08\ndrag 1.5\n", shape, error ) && shape.rolling == 0.08f &&
		   shape.drag == 1.5f );
	CHECK( ParseItemShape( "shape sphere\nhalf 0.1 0.1 0.1\nrolling 3\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape sphere\nhalf 0.1 0.1 0.1\ndrag -1\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nfriction -1\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape capsule\nhalf 0.1 0.1 0.1\n", shape, error ) == false && error.empty() == false );
	CHECK( ParseItemShape( "shape box\n", shape, error ) == false );				   // no size
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1\n", shape, error ) == false );	   // two numbers
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 9\n", shape, error ) == false );   // 18 m long
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nmass 0\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape box\nhalf nan 0.1 0.1\n", shape, error ) == false );
	// The ones the mods ship.
	const std::string root = CB_SOURCE_DIR;
	CHECK( LoadItemShape( *SourceItem( "melee" ), "melee.bat", shape, error ) && std::max( shape.half.x, shape.half.z ) > 0.3f ); // long, along how it is carried
	CHECK( LoadItemShape( *SourceItem( "gun" ), "gun.pistol", shape, error ) && shape.mass < 1.0f );
	CHECK( LoadItemShape( *SourceItem( "melee" ), "no.such", shape, error ) == false );
	// Properties authored on the body ride along: the bat's hold time is in its scene, not in its mod.
	ItemProperties properties;
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nproperty pickup.hold_seconds 0.75\nproperty a.b 2\n", shape, error, &properties ) );
	CHECK( properties.size() == 2 && properties["pickup.hold_seconds"] == 0.75f && properties["a.b"] == 2.0f );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nproperty lonely\n", shape, error, &properties ) == false );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nproperty x nan\n", shape, error, &properties ) == false );
	// A grip: where the other hand holds the item, baked from the marker its CbItem names.
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\n", shape, error ) && shape.grip == 0 );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip -0.05 0.02 0.1 0 0 0 1 0\n", shape, error ) );
	CHECK( shape.grip == 1 && shape.gripPosition.x == -0.05f && shape.gripPosition.z == 0.1f && shape.gripRotation[3] == 1.0f );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip 0 0 0.1 0 0.7071 0 0.7071 1\n", shape, error ) && shape.grip == 2 );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip 0 0 0 0 0 0 1 2\n", shape, error ) && shape.grip == 3 ); // as animated
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip 0 0 0 0 0 0 1 3\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip 0 0 0.1\n", shape, error ) == false );			   // no rotation
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip 0 0 5 0 0 0 1 0\n", shape, error ) == false );   // out of reach
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\ngrip 0 0 0.1 0 0 0 3 0\n", shape, error ) == false ); // not a rotation
	// The body's turn in the frame the item is carried in: a carrying grip may be turned any way.
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\n", shape, error ) && shape.turn[3] == 1.0f );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.4\nturn 0 0.70711 0 0.70711\n", shape, error ) && shape.turn[1] > 0.7f && shape.turn[3] > 0.7f );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nturn 0 0 0\n", shape, error ) == false );
	CHECK( ParseItemShape( "shape box\nhalf 0.1 0.1 0.1\nturn 0 0 0 5\n", shape, error ) == false );
	// It travels in the schema, so every client poses the same arms.
	{
		ModSchema schema;
		schema.itemKinds = { "test.rifle" };
		ItemShape rifle;
		CHECK( ParseItemShape( "shape box\nhalf 0.03 0.08 0.4\nturn 0.5 0.5 0.5 0.5\ngrip 0 -0.02 -0.3 0 0.7071 0 0.7071 1\n", rifle, error ) );
		schema.itemShapes = { rifle };
		std::vector<uint8_t> bytes;
		EncodeSchema( schema, bytes );
		ModSchema back;
		CHECK( DecodeSchema( bytes.data(), bytes.size(), back ) );
		CHECK( back.itemShapes.size() == 1 && back.itemShapes[0] == rifle && back.itemShapes[0].grip == 2 && back.itemShapes[0].turn[0] == 0.5f );
	}
	// The shipped pistol and bat are held with both hands.
	CHECK( LoadItemShape( *SourceItem( "gun" ), "gun.pistol", shape, error ) && shape.grip == 3 ); // as its animations have the hands
	CHECK( LoadItemShape( *SourceItem( "melee" ), "melee.bat", shape, error ) && shape.grip != 0 );
	properties.clear();
	CHECK( LoadItemShape( *SourceItem( "melee" ), "melee.bat", shape, error, &properties ) );
	CHECK( properties.count( "pickup.hold_seconds" ) == 1 && properties["pickup.hold_seconds"] == 0.5f );
}

// An item's body of several shapes (items/<kind>.cfg "part" lines, as the bake writes them for an
// item with more than one CollisionShape3D, or one a box or ball cannot say): parsed, its one shape
// the box that holds them; refused when a part is not a body; through the schema unchanged; and in
// the world one body of all of them, weighing what the file says, whatever part a ray meets.
// The camera against the level as it is (LevelQuery, what a live or replay source answers the
// viewer's camera with): a terrain hill and a triangle-mesh wall stop the camera's ball where their
// surfaces are, not at their bounds; open sky lets it go its whole way; a prop never stops it;
// there is no answer before a level, and a new level replaces the old.
void TestLevelQuery()
{
	LevelLayout map;
	map.name = "camera";
	map.spawnCenter = { 0.0f, 1.5f, 20.0f };
	map.spawnRadius = 2.0f;
	LevelHeightField hill;
	hill.countX = 9;
	hill.countZ = 9;
	for ( int z = 0; z < 9; ++z )
	{
		for ( int x = 0; x < 9; ++x )
		{
			hill.heights.push_back( 4.0f - 0.25f * float( ( x - 4 ) * ( x - 4 ) + ( z - 4 ) * ( z - 4 ) ) );
		}
	}
	map.heightFields.push_back( hill );
	map.statics.push_back( { { -4.0f, 0.0f, -4.0f }, { 8.0f, 4.0f, 8.0f }, 0.0f, 0.0f, 0.0f, ShapeKind::HeightField, 0 } );
	// A wall of two triangles at z 10, facing -Z, 6 m wide and 4 m high.
	LevelMesh wall;
	wall.vertices = { { -3.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f }, { 3.0f, 4.0f, 0.0f }, { -3.0f, 4.0f, 0.0f } };
	wall.indices = { 0, 2, 1, 0, 3, 2 };
	map.meshes.push_back( wall );
	map.statics.push_back( { { 0.0f, 0.0f, 10.0f }, { 3.0f, 4.0f, 0.001f }, 0.0f, 0.0f, 0.0f, ShapeKind::Mesh, 0 } );
	map.props.push_back( { ShapeKind::Box, { 0.0f, 1.0f, -10.0f }, { 1.0f, 1.0f, 1.0f } } ); // in the way of the last look
	QuantizeLayout( map );

	LevelQuery query;
	CHECK( query.FreeDistance( { 0.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 20.0f, 0.2f ) < 0.0f ); // no level yet
	query.SetLevel( map, 1 );
	const float onHill = query.FreeDistance( { 0.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 20.0f, 0.2f );			 // down onto its top (4 m)
	const float onSlope = query.FreeDistance( { 2.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 20.0f, 0.2f );		 // its side, 3 m up
	const float atWall = query.FreeDistance( { 0.0f, 2.0f, 5.0f }, { 0.0f, 0.0f, 1.0f }, 20.0f, 0.2f );			 // the wall 5 m ahead
	const float sky = query.FreeDistance( { 0.0f, 10.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 20.0f, 0.2f );				 // up: nothing
	const float pastProp = query.FreeDistance( { 0.0f, 1.0f, -5.0f }, { 0.0f, 0.0f, -1.0f }, 20.0f, 0.2f );		 // through the box
	std::printf( "    the camera's ball stops %.2f m down on the hill's top, %.2f m on its side, %.2f m at the wall; up %.2f m; through a prop %.2f m\n",
				 onHill, onSlope, atWall, sky, pastProp );
	CHECK( std::fabs( onHill - 5.8f ) < 0.05f );  // 10 - 4 - 0.2
	CHECK( std::fabs( onSlope - 6.8f ) < 0.15f ); // 10 - 3 - 0.2 (the cells are flat between points)
	CHECK( std::fabs( atWall - 4.8f ) < 0.02f );
	CHECK( sky == 20.0f && pastProp == 20.0f );
	// A new level: the old one's hill is gone.
	LevelLayout flat;
	flat.name = "flat";
	flat.spawnCenter = { 0.0f, 1.5f, 0.0f };
	flat.spawnRadius = 2.0f;
	flat.statics.push_back( { { 0.0f, -0.5f, 0.0f }, { 20.0f, 0.5f, 20.0f }, 0.0f, 0.0f } );
	QuantizeLayout( flat );
	query.SetLevel( flat, 2 );
	const float onFlat = query.FreeDistance( { 0.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 20.0f, 0.2f );
	CHECK( std::fabs( onFlat - 9.8f ) < 0.02f );
}

void TestItemParts()
{
	// A hammer: a handle along the item's -Z (a capsule turned from Y), a head, and a wedge (a hull).
	const std::string hammer = "# baked\n"
							   "part capsule 0.03 0.3 0 0 0 -0.3 0.70711 0 0 0.70711\n"
							   "part box 0.12 0.05 0.05 0 0 -0.62 0 0 0 1\n"
							   "part hull 0.06 0.05 0.05 0.18 0 -0.62 0 0 0 1 4 0 -0.05 -0.05 0 0.05 -0.05 0 0 0.05 0.06 0 0\n"
							   "mass 2\n";
	ItemShape shape;
	std::string error;
	CHECK( ParseItemShape( hammer, shape, error ) );
	std::printf( "    the hammer: %zu parts, held in a box of %.2f x %.2f x %.2f\n", shape.parts.size(), shape.half.x, shape.half.y,
				 shape.half.z );
	CHECK( shape.parts.size() == 3 && shape.parts[2].kind == 3 && shape.parts[2].points.size() == 4 && shape.mass == 2.0f );
	CHECK( shape.kind == 0 && shape.center.z == 0.0f && shape.turn[3] == 1.0f && shape.half.z > 0.66f && shape.half.x > 0.23f );
	// Refused: a flat hull, a turn that is no rotation, an unknown kind, too many parts.
	CHECK( ParseItemShape( "part hull 0.1 0.1 0.1 0 0 0 0 0 0 1 4 0 0 0 0.1 0 0 0 0 0.1 0.1 0 0.1\n", shape, error ) == false );
	CHECK( ParseItemShape( "part box 0.1 0.1 0.1 0 0 0 0 0 0 3\n", shape, error ) == false );
	CHECK( ParseItemShape( "part cone 0.1 0.1 0.1 0 0 0 0 0 0 1\n", shape, error ) == false );
	std::string many;
	for ( int i = 0; i < 17; ++i )
	{
		many += "part sphere 0.05 0 0 0 0 0 0 0 0 1\n";
	}
	CHECK( ParseItemShape( many, shape, error ) == false );
	CHECK( ParseItemShape( hammer, shape, error ) );

	// Through the schema as it was written.
	ModSchema schema;
	schema.itemKinds = { "test.hammer" };
	schema.itemShapes = { shape };
	std::vector<uint8_t> bytes;
	EncodeSchema( schema, bytes );
	ModSchema back;
	CHECK( DecodeSchema( bytes.data(), bytes.size(), back ) && back.itemShapes.size() == 1 && back.itemShapes[0] == shape );

	// In the world: dropped from a metre, it lands and lies; it weighs 2 kg; head and handle are it.
	LevelLayout map;
	map.name = "items";
	map.spawnCenter = { 0.0f, 1.5f, 8.0f };
	map.spawnRadius = 2.0f;
	map.statics.push_back( { { 0.0f, -0.5f, 0.0f }, { 10.0f, 0.5f, 10.0f }, 0.0f, 0.0f } );
	QuantizeLayout( map );
	SimConfig config;
	Simulation sim( config, map );
	sim.SetItemShapes( { shape } );
	InputFrame f;
	SimCommand c;
	c.type = CommandType::SpawnItem;
	c.target = 0;
	c.index = 0;
	c.mode = kNoSocket;
	c.value = 1;
	c.a = { 0.0f, 1.0f, 0.0f };
	f.commands.push_back( c );
	for ( int i = 0; i < 180; ++i )
	{
		f.tick = sim.Tick();
		sim.Step( f );
		f.commands.clear();
	}
	uint32_t item = 0;
	for ( const Simulation::EntityRef& r : sim.Entities() )
	{
		item = flecs::entity( sim.World(), r.entity ).has<HeldItem>() ? r.netId : item;
	}
	CHECK( item != 0 );
	flecs::entity e = sim.FindEntity( item );
	CHECK( e.has<PhysicsBody>() );
	const float mass = b3Body_GetMass( sim.BodyOf( e.get<PhysicsBody>() ) );
	const Transform at = *sim.EntityTransform( item );
	b3Vec3 head = b3Add( at.position, b3RotateVector( at.rotation, { 0.0f, 0.0f, -0.62f } ) );
	b3Vec3 grip = b3Add( at.position, b3RotateVector( at.rotation, { 0.0f, 0.0f, -0.1f } ) );
	RayHit onHead, onHandle;
	bool headHit = sim.CastRay( { head.x, 3.0f, head.z }, { 0.0f, -4.0f, 0.0f }, 0, onHead );
	bool handleHit = sim.CastRay( { grip.x, 3.0f, grip.z }, { 0.0f, -4.0f, 0.0f }, 0, onHandle );
	std::printf( "    lying: %.3f kg, its grip %.3f m up; down onto the head %.3f m, onto the handle %.3f m\n", mass, at.position.y,
				 headHit ? onHead.point.y : -1.0f, handleHit ? onHandle.point.y : -1.0f );
	CHECK( std::fabs( mass - 2.0f ) < 0.01f );
	CHECK( at.position.y > 0.0f && at.position.y < 0.2f );
	CHECK( headHit && onHead.netId == item && handleHit && onHandle.netId == item );
	CHECK( onHead.point.y > onHandle.point.y ); // the head stands higher than the handle
}

// An item's pose: a pack's layer the character does not have is an overlay, laid over the body
// (or its bone filter) while its weight says so. The boots and the hook are carried, out of sight:
// their packs take the overlay slots, one for each such layer (the boots' Dash, the hook's left-arm
// Grapple), for as long as the player has them. The boots' dash pose shows while the Dash motion
// is on, on the client the tick the server has it (predicted), and is gone after. The hook's is a
// throw of the left arm: in while its Throwing motion is on (predicted too), out a second later
// (whatever the line does: the pull needs no hands), and at nothing before.
void TestItemPoses()
{
	const std::string root = CB_SOURCE_DIR;
	std::shared_ptr<const CharacterAsset> mannequin;
	Harness h( 47895, {}, {}, {}, [&]( ServerOptions& options ) {
		std::string error, warnings;
		mannequin = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
		options.character = mannequin;
		options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
			return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
		};
	} );
	const ModSchema& schema = h.server.Schema();
	// The boots' own key (V): used where they are.
	ActionBits dash = UseKey( schema, "dash.boots" );
	int boots = -1, hook = -1;
	for ( size_t i = 0; i < schema.animPacks.size(); ++i )
	{
		boots = schema.animPacks[i].name == "dash.boots_dash" && schema.animPacks[i].graph.empty() == false ? int( i ) : boots;
		hook = schema.animPacks[i].name == "grapple.hook_arm" && schema.animPacks[i].graph.empty() == false ? int( i ) : hook;
	}
	CHECK( mannequin != nullptr && dash != 0 && boots >= 0 && hook >= 0 );
	if ( mannequin == nullptr || dash == 0 || boots < 0 || hook < 0 )
	{
		return;
	}
	const uint32_t dashAt = 240, throwAt = 300;
	const ActionBits grapple = UseKey( schema, "grapple.hook" ); // the hook's own key (Q)
	CHECK( grapple != 0 );
	Bot& bot = h.AddBot();
	bot.script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.moveForward = 127;
		if ( tick >= dashAt && tick < dashAt + 4 )
		{
			in.actions = dash;
		}
		if ( tick >= throwAt && tick < throwAt + 4 )
		{
			in.actions = grapple;
		}
		return in;
	};

	// The overlay slots of the player, after the character's own layers: which pack, how much.
	struct Seen
	{
		uint8_t source[kOverlaySlots] = {};
		float weight[kOverlaySlots] = {};
	};
	std::map<uint32_t, Seen> truth, predicted;
	auto look = [&]( const Simulation& sim, PlayerSlot slot, std::map<uint32_t, Seen>& into ) {
		uint32_t netId = sim.PlayerNetId( slot );
		AnimStateCopy anim = netId != 0 ? sim.EntityAnimState( netId ) : AnimStateCopy();
		size_t own = sim.Graph() != nullptr ? sim.Graph()->layers.size() : 0;
		if ( anim == nullptr || own == 0 || into.count( sim.Tick() ) != 0 )
		{
			return;
		}
		Seen seen;
		for ( size_t i = 0; i < kOverlaySlots && own + i < anim->graph.size(); ++i )
		{
			seen.source[i] = anim->graph[own + i].source;
			seen.weight[i] = anim->graph[own + i].weight;
		}
		into[sim.Tick()] = seen;
	};
	Simulation& server = h.server.Sim();
	h.server.SetTickObserver( [&] {
		if ( bot.client->State() == ClientState::Playing )
		{
			look( server, bot.client->Slot(), truth );
		}
	} );
	auto script = bot.script;
	bot.script = [&, script]( uint32_t tick ) {
		if ( bot.client->Session() != nullptr && bot.client->State() == ClientState::Playing )
		{
			look( bot.client->Session()->Sim(), bot.client->Slot(), predicted );
		}
		return script( tick );
	};
	h.RunUntil( 7.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	CHECK( bot.client->GetStats().desyncs == 0 );

	const uint32_t before = dashAt - 10, during = dashAt + 6, after = dashAt + 40;
	const uint32_t throwing = throwAt + 20, thrown = throwAt + 75;
	bool have = truth.count( before ) && truth.count( during ) && truth.count( after ) && predicted.count( during ) && truth.count( throwing ) &&
				predicted.count( throwing ) && truth.count( thrown );
	CHECK( have );
	if ( have == false )
	{
		return;
	}
	// Which slot is whose: both packs are in, one each, whichever order.
	int bootsSlot = -1, hookSlot = -1;
	for ( size_t i = 0; i < kOverlaySlots; ++i )
	{
		bootsSlot = truth[before].source[i] == uint8_t( boots + 1 ) ? int( i ) : bootsSlot;
		hookSlot = truth[before].source[i] == uint8_t( hook + 1 ) ? int( i ) : hookSlot;
	}
	std::printf( "    overlays: the boots' pack in slot %d, the hook's in slot %d\n", bootsSlot, hookSlot );
	CHECK( bootsSlot >= 0 && hookSlot >= 0 && bootsSlot != hookSlot );
	if ( bootsSlot < 0 || hookSlot < 0 )
	{
		return;
	}
	std::printf( "    the dash pose: %.2f before, %.2f during (predicted %.2f), %.2f after; the grapple's arm: %.2f\n", truth[before].weight[bootsSlot],
				 truth[during].weight[bootsSlot], predicted[during].weight[bootsSlot], truth[after].weight[bootsSlot], truth[during].weight[hookSlot] );
	CHECK( truth[before].weight[bootsSlot] == 0.0f );
	CHECK( truth[during].weight[bootsSlot] > 0.2f && predicted[during].weight[bootsSlot] == truth[during].weight[bootsSlot] );
	CHECK( truth[after].weight[bootsSlot] == 0.0f );
	CHECK( truth[during].weight[hookSlot] == 0.0f );
	std::printf( "    the grapple's throw: %.2f while throwing (predicted %.2f), %.2f a second later\n", truth[throwing].weight[hookSlot],
				 predicted[throwing].weight[hookSlot], truth[thrown].weight[hookSlot] );
	CHECK( truth[throwing].weight[hookSlot] > 0.9f && predicted[throwing].weight[hookSlot] == truth[throwing].weight[hookSlot] );
	CHECK( truth[thrown].weight[hookSlot] == 0.0f );
	int compared = 0;
	CHECK( h.CompareWithServer( bot, compared ) == 0 );
}

// A held item brings its layers: with the bat out, the player's "UpperBody" layer plays from the
// melee mod's pack (how it is held and swung), and the legs stay the player's own; crouching (the
// sneak mod's swap of "FullBody") plays under it, the bat still held its way; standing up gives the
// player's own legs back; throwing the bat away gives its own upper body back. Clients agree
// throughout.
void TestItemLayers()
{
	const std::string root = CB_SOURCE_DIR;
	std::shared_ptr<const CharacterAsset> mannequin;
	Harness h( 47806, {}, {}, { { "test.mods", "sneak" } }, [&]( ServerOptions& options ) {
		std::string error, warnings;
		mannequin = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
		options.character = mannequin;
		options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
			return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
		};
	} );
	const ModSchema& schema = h.server.Schema();
	ActionBits bat = kKeySlot2;
	ActionBits crouch = schema.ActionMask( "crouch" );
	ActionBits drop = schema.ActionMask( "drop" );
	int carry = -1;
	int sneak = -1;
	for ( size_t i = 0; i < schema.animPacks.size(); ++i )
	{
		carry = schema.animPacks[i].name == "melee.hold" && schema.animPacks[i].graph.empty() == false ? int( i ) : carry;
		sneak = schema.animPacks[i].name == "sneak.crouch" && schema.animPacks[i].graph.empty() == false ? int( i ) : sneak;
	}
	CHECK( mannequin != nullptr && bat != 0 && crouch != 0 && drop != 0 && carry >= 0 && sneak >= 0 );
	if ( mannequin == nullptr || carry < 0 || sneak < 0 )
	{
		return;
	}
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		if ( tick >= 100 && tick < 110 )
		{
			in.actions = bat;
		}
		else if ( tick >= 200 && tick < 260 )
		{
			in.actions = crouch;
		}
		else if ( tick >= 320 && tick < 325 )
		{
			in.actions = drop;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	Simulation& server = h.server.Sim();
	bool sawCarry = false;
	bool sawCrouch = false;
	bool carryAgain = false;
	bool ownAgain = false;
	bool wrong = false;
	h.RunUntil( 7.0, [&]( double ) {
		uint32_t tick = server.Tick();
		AnimStateCopy a = server.EntityAnimState( server.PlayerNetId( h.bots[0].client->Slot() ) );
		if ( a == nullptr )
		{
			return;
		}
		if ( a->graph.size() < 2 )
		{
			return;
		}
		// The mannequin's layers: "FullBody", then "UpperBody".
		uint8_t legs = a->graph[0].source;
		uint8_t upper = a->graph[1].source;
		sawCarry |= tick > 130 && tick < 195 && upper == uint8_t( carry + 1 ) && legs == 0;
		sawCrouch |= tick > 215 && tick < 255 && legs == uint8_t( sneak + 1 ) && upper == uint8_t( carry + 1 );
		carryAgain |= tick > 275 && tick < 315 && upper == uint8_t( carry + 1 ) && legs == 0;
		ownAgain |= tick > 345 && upper == 0 && legs == 0;
		// Never the bat's layer once the bat is gone, never the player's own upper body while it is held.
		wrong |= ( tick > 345 && upper != 0 ) || ( tick > 275 && tick < 315 && upper != uint8_t( carry + 1 ) );
	} );
	h.Report();
	std::printf( "    the bat's upper body %d, a crouch under it %d, standing again %d, its own after the throw %d\n", int( sawCarry ),
				 int( sawCrouch ), int( carryAgain ), int( ownAgain ) );
	CHECK( sawCarry && sawCrouch && carryAgain && ownAgain );
	CHECK( wrong == false );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

void TestSneak()
{
	const std::string root = CB_SOURCE_DIR;
	std::shared_ptr<const CharacterAsset> mannequin;
	Harness h( 47803, {}, {}, { { "test.mods", "sneak" } }, [&]( ServerOptions& options ) {
		std::string error, warnings;
		mannequin = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
		options.character = mannequin;
		options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
			return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
		};
	} );
	CHECK( mannequin != nullptr );
	const ModSchema& schema = h.server.Schema();
	ActionBits crouch = schema.ActionMask( "crouch" );
	// The sneak mod's pack, among whatever packs other mods ship.
	int sneakPack = -1;
	for ( size_t i = 0; i < schema.animPacks.size(); ++i )
	{
		sneakPack = schema.animPacks[i].name == "sneak.crouch" ? int( i ) : sneakPack;
	}
	CHECK( crouch != 0 && sneakPack >= 0 && schema.animPacks[size_t( sneakPack )].graph.empty() == false );
	if ( mannequin == nullptr || crouch == 0 || sneakPack < 0 )
	{
		return;
	}

	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		if ( tick >= 120 && tick < 300 )
		{
			in.actions = crouch;
		}
		// Sprinting all along: the crouch slows it by itself.
		in.moveForward = 127;
		in.buttons = BtnSprint;
		return in;
	};
	std::string error, warnings;
	auto graph = CompileAnimGraph( schema.characters.front().graph, schema, error, warnings );
	AnimGraphPacks packs = CompileAnimPacks( schema, warnings );
	CHECK( graph != nullptr && packs.size() == schema.animPacks.size() );
	if ( graph == nullptr || packs.size() != schema.animPacks.size() )
	{
		return;
	}
	// Every pack's clips, fitted to the mannequin, as a client does.
	std::vector<std::shared_ptr<const anim::PackClips>> fitted;
	for ( size_t i = 0; i < packs.size(); ++i )
	{
		// A pack whose look is not in this checkout (the rifle's) is not available: its swaps do nothing.
		if ( schema.animPacks[i].graph.empty() )
		{
			fitted.push_back( nullptr );
			continue;
		}
		auto packSet = LoadAnimPack( *SourceItem( schema.animPacks[i].mod ), schema.animPacks[i].name, error,
										   warnings );
		CHECK( packs[i] != nullptr && packSet != nullptr );
		if ( packs[i] == nullptr || packSet == nullptr )
		{
			return;
		}
		fitted.push_back( anim::FitPack( packSet, *packs[i], *mannequin->animations, warnings ) );
	}
	anim::PoseEvaluator pose( *mannequin->animations );
	pose.SetGraph( graph, warnings );
	pose.SetPacks( packs, fitted );
	Simulation& server = h.server.Sim();
	float standing = 0.0f, sneaking = 10.0f;
	bool swapped = false, restored = false;
	// The sneak mod slows its player (SetMove) and gives the speeds back.
	float sneakSpeed = 0.0f, runSpeed = 0.0f;
	bool slowed = false, givenBack = false;
	h.RunUntil( 7.0, [&]( double ) {
		uint32_t netId = server.PlayerNetId( h.bots[0].client->Slot() );
		AnimStateCopy a = server.EntityAnimState( netId );
		if ( a == nullptr || a->graph[0].started == 0 )
		{
			return;
		}
		pose.Evaluate( *a );
		float v[4];
		ozz::math::StorePtrU( pose.Models()[size_t( anim::FindJoint( *mannequin->animations, "Head" ) )].cols[3], v );
		const Character* body = server.PlayerCharacter( h.bots[0].client->Slot() );
		float speed = body != nullptr ? b3Length( b3Vec3{ body->velocity.x, 0.0f, body->velocity.z } ) : 0.0f;
		MoveParams move = server.PlayerMove( h.bots[0].client->Slot() );
		if ( a->graph[0].source == uint8_t( sneakPack + 1 ) && a->graph[0].stateTime > 0.5f )
		{
			slowed |= move[MoveParam::WalkSpeed] == 1.5f && move[MoveParam::SprintSpeed] == 1.5f;
			sneakSpeed = std::max( sneakSpeed, speed );
			swapped = true;
			sneaking = std::min( sneaking, v[1] );
		}
		else if ( a->graph[0].source == 0 )
		{
			restored |= swapped;
			givenBack |= swapped && move == MoveParams{};
			runSpeed = swapped && a->graph[0].stateTime > 1.0f ? std::max( runSpeed, speed ) : runSpeed;
			if ( swapped == false )
			{
				standing = std::max( standing, v[1] );
			}
		}
	} );
	h.Report();
	std::printf( "    head: standing %.2f, sneaking %.2f; swapped %d, restored %d\n", standing, sneaking, int( swapped ), int( restored ) );
	CHECK( swapped && restored );
	CHECK( sneaking < standing - 0.3f );
	std::printf( "    speed: sneaking %.2f m/s, afterwards %.2f; slowed %d, given back %d\n", sneakSpeed, runSpeed, int( slowed ),
				 int( givenBack ) );
	CHECK( slowed && givenBack );
	CHECK( sneakSpeed > 1.0f && sneakSpeed < 1.6f && runSpeed > 6.0f );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// Found in roadmap step 1 (after M235): the gun hurt players only (a hit's target had to have a
// slot), so a wave's NPCs were shoved and never hurt by the pistol or the rifle, while the brawl
// fist hurt them. A test mod stands an NPC 4 m in front of the bot; the bot shoots it: it is hurt.
class GunTargetMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_gun_target";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		const PlayerSlot slot = 0;
		if ( m_asked == false && ctx.Tick() > 90 && ctx.InWorld( slot ) )
		{
			const Transform* me = ctx.EntityTransform( ctx.PlayerNetId( slot ) );
			const b3Vec3 aim = ctx.AimDirection( slot );
			const float level = b3Length( b3Vec3{ aim.x, 0.0f, aim.z } );
			if ( me != nullptr && level > 0.5f )
			{
				b3Vec3 feet = { me->position.x + 4.0f * aim.x / level, me->position.y, me->position.z + 4.0f * aim.z / level };
				b3Vec3 walkable;
				feet = ctx.NearestWalkable( feet, walkable ) ? walkable : feet;
				ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ feet.x, feet.y + 0.05f, feet.z }, 0.0f );
				m_asked = true;
			}
		}
		if ( m_asked && npc == 0 )
		{
			for ( uint32_t body : ctx.IdleBodies() )
			{
				ctx.Drive( body, PlayerInput{} ); // it stands
				npc = body;
				break;
			}
		}
	}
	std::atomic<uint32_t> npc{ 0 };

private:
	bool m_asked = false;
};

void TestGunHurtsNpc()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	auto target = std::make_unique<GunTargetMod>();
	GunTargetMod* mod = target.get();
	extra.push_back( std::move( target ) );
	Harness h( 47940, {}, {}, {}, {}, std::move( extra ) );
	const int hurt = h.server.Schema().FindEvent( "combat.hurt" );
	CHECK( hurt >= 0 );
	h.AddBot().script = []( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.actions = kKeySlot1; // the pistol
		if ( tick > 300 && tick < 500 && ( tick % 20 ) < 3 )
		{
			in.actions |= kKeyUse;
		}
		return in;
	};
	int hurtNpc = 0;
	uint32_t seenUpTo = 0;
	h.RunUntil( 10.0, [&]( double ) {
		const SimGlobals& g = h.server.Sim().Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == hurt && e.netIdA == mod->npc && e.tick > seenUpTo )
			{
				++hurtNpc;
				seenUpTo = e.tick;
			}
		}
	} );
	h.Report();
	GameClient& client = *h.bots[0].client;
	std::printf( "    the NPC %u hurt %d times by the pistol; desyncs %u\n", mod->npc.load(), hurtNpc, unsigned( client.GetStats().desyncs ) );
	CHECK( mod->npc != 0 && hurtNpc > 0 );
	CHECK( client.GetStats().desyncs == 0 );
}

// M242: hurt, a character flinches. The combat mod says combat.hurt at the victim (it was said at
// the attacker), and the mannequin's tree has a OneShot on it: Hit_Chest over the upper body. A test
// mod hurts the bot once; its Flinch layer (the mannequin's third) fades in at once, then out.
class HurtOnceMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_hurt_once";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_damage = declare.Event( "combat.damage" );
	}
	void Tick( mods::Context& ctx ) override
	{
		const uint32_t body = ctx.PlayerNetId( 0 );
		if ( body != 0 && ctx.InWorld( 0 ) && ++m_ticks == 120 )
		{
			ctx.Emit( m_damage, 0, body, 10, b3Vec3{ 0.0f, 0.0f, 0.0f }, b3Vec3{ 0.0f, 0.0f, 0.0f } );
			hurtAt = ctx.Tick();
		}
	}
	std::atomic<uint32_t> hurtAt{ 0 };

private:
	mods::EventHandle m_damage;
	uint32_t m_ticks = 0;
};

void TestFlinch()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	auto hurt = std::make_unique<HurtOnceMod>();
	HurtOnceMod* mod = hurt.get();
	extra.push_back( std::move( hurt ) );
	const std::string root = CB_SOURCE_DIR;
	Harness h( 47942, {}, {}, {}, [&]( ServerOptions& options ) {
		std::string error, warnings;
		options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
	}, std::move( extra ) );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };
	float before = -1.0f, most = 0.0f, after = -1.0f;
	h.RunUntil( 5.0, [&]( double ) {
		Simulation& sim = h.server.Sim();
		AnimStateCopy a = sim.EntityAnimState( sim.PlayerNetId( 0 ) );
		const uint32_t at = mod->hurtAt;
		if ( a == nullptr || a->graph.size() < 3 )
		{
			return;
		}
		const float weight = a->graph[2].weight;
		if ( at == 0 )
		{
			before = weight;
		}
		else if ( sim.Tick() <= at + 20 )
		{
			most = std::max( most, weight );
		}
		else if ( sim.Tick() > at + 60 )
		{
			after = weight;
		}
	} );
	h.Report();
	std::printf( "    the Flinch layer's weight: %.2f before, up to %.2f just after the hurt, %.2f a second later\n", double( before ),
				 double( most ), double( after ) );
	CHECK( mod->hurtAt != 0 && before == 0.0f && most > 0.5f && after == 0.0f );
}

void TestHeadshot()
{
	Harness h( 47801 );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits pistol = kKeySlot1;
	int hitEvent = schema.FindEvent( "item.hit" );

	// From one spawn point's eye to the next one's head: 0.15 m down over 1.5 m, about 5.7 degrees.
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.cameraPitch = -1040;
		in.actions = pistol;
		if ( tick > 200 && tick < 300 && ( tick % 20 ) < 3 ) // once the target has landed, until it is down
		{
			in.actions |= fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; }; // stands still

	std::map<uint32_t, int32_t> damageByTick;
	// Only the player hits: the pistol also reports a wall or the ground as a hit, with 0 damage.
	const uint32_t shooterId = h.server.Sim().PlayerNetId( h.bots[0].client->Slot() );
	// The inventory at a death: what the life started with is taken back (nothing is left lying),
	// and the next life gets its own.
	uint32_t diedAt = 0; // the server tick the death was first seen (0: alive)
	int carriedWhileDead = 0;
	int mostLying = 0;
	bool wasDead = false;
	bool newLifeHasItems = false;
	int firstLife = 0; // what the first life carried (the items of every mod the checkout has)
	h.RunUntil( 9.0, [&]( double ) {
		Simulation& sim = h.server.Sim();
		uint32_t victim = sim.PlayerNetId( h.bots[1].client->Slot() );
		const Character* body = sim.PlayerCharacter( h.bots[1].client->Slot() );
		int carried = 0;
		int lying = 0;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const HeldItem* item = flecs::entity( sim.World(), r.entity ).try_get<HeldItem>();
			carried += item != nullptr && item->holder == victim ? 1 : 0;
			lying += item != nullptr && item->holder == 0 ? 1 : 0;
		}
		mostLying = std::max( mostLying, lying );
		if ( body != nullptr && body->dead != 0 )
		{
			// The mod sees the death a tick later and its commands run the tick after: by ticks, not
			// by how often this is called.
			diedAt = diedAt == 0 ? sim.Tick() : diedAt;
			wasDead = true;
			carriedWhileDead = sim.Tick() > diedAt + 5 ? std::max( carriedWhileDead, carried ) : carriedWhileDead;
		}
		else
		{
			diedAt = 0;
			firstLife = wasDead ? firstLife : std::max( firstLife, carried );
			newLifeHasItems |= wasDead && firstLife > 0 && carried == firstLife;
		}
		const SimGlobals& g = h.server.Sim().Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == hitEvent && e.netIdB != shooterId && h.server.Sim().EntityAnimState( e.netIdB ) != nullptr )
			{
				damageByTick[e.tick] = e.value;
			}
		}
	} );
	h.Report();

	int heads = 0;
	int others = 0;
	for ( const auto& [tick, damage] : damageByTick )
	{
		( damage == 50 ? heads : others ) += 1;
	}
	std::printf( "    %d head hits, %d other hits\n", heads, others );
	CHECK( heads >= 2 );
	CHECK( others == 0 );
	Simulation& server = h.server.Sim();
	uint32_t targetId = server.PlayerNetId( h.bots[1].client->Slot() );
	CHECK( server.BoardValue( targetId, schema.FindField( "combat.deaths" )->slot ) >= 1 );
	std::printf( "    died %d: carried while dead %d, most left lying %d, the next life has its items %d\n", int( wasDead ), carriedWhileDead,
				 mostLying, int( newLifeHasItems ) );
	CHECK( wasDead && carriedWhileDead == 0 && mostLying == 0 && newLifeHasItems );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// The combat mod on its own terms: a weapon says "combat.damage", and health, death and the next
// life follow from the server's options. Slot 0 shoots slot 1 in the head (50) with 60 health and a
// one-second respawn: the first hit takes 50, the second what is left, the kill is credited, and
// the victim is back a second later with full health.
void TestCombat()
{
	Harness h( 47812, {}, {}, { { "combat.max_health", "60" }, { "combat.respawn_seconds", "1" } } );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits pistol = kKeySlot1;
	int hurtEvent = schema.FindEvent( "combat.hurt" );
	int killedEvent = schema.FindEvent( "combat.killed" );
	int respawnedEvent = schema.FindEvent( "combat.respawned" );
	CHECK( hurtEvent >= 0 && killedEvent >= 0 && respawnedEvent >= 0 && schema.FindEvent( "combat.heal" ) >= 0 );

	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.cameraPitch = -1040; // from one spawn point's eye to the next one's head
		in.actions = pistol;
		if ( tick > 200 && tick < 260 && ( tick % 20 ) < 3 )
		{
			in.actions |= fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; }; // stands still

	h.RunUntil( 2.0 ); // both are in: their ids are known
	Simulation& server = h.server.Sim();
	const uint32_t shooterId = server.PlayerNetId( h.bots[0].client->Slot() );
	const uint32_t victimId = server.PlayerNetId( h.bots[1].client->Slot() );
	CHECK( shooterId != 0 && victimId != 0 && shooterId != victimId );
	int healthSlot = schema.FindField( "combat.health" )->slot;
	std::map<uint32_t, int32_t> hurts; // tick -> health lost
	uint32_t killedAt = 0;
	uint32_t backAt = 0;
	int32_t healthWhenDead = -1;
	h.RunUntil( 8.0, [&]( double ) {
		const SimGlobals& g = server.Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == hurtEvent && e.netIdA == victimId && e.netIdB == shooterId )
			{
				hurts[e.tick] = e.value;
			}
			if ( int( e.type ) == killedEvent && e.netIdA == shooterId && e.netIdB == victimId && killedAt == 0 )
			{
				killedAt = e.tick;
			}
			if ( int( e.type ) == respawnedEvent && e.netIdA == victimId && killedAt != 0 && e.tick > killedAt && backAt == 0 )
			{
				backAt = e.tick;
			}
		}
		const Character* body = server.PlayerCharacter( h.bots[1].client->Slot() );
		if ( body != nullptr && body->dead != 0 )
		{
			healthWhenDead = server.BoardValue( victimId, healthSlot );
		}
	} );
	h.Report();

	std::vector<int32_t> lost;
	for ( const auto& [tick, value] : hurts )
	{
		lost.push_back( value );
	}
	std::printf( "    hurt %d times (%d, %d), killed at tick %u, back at tick %u, health %d\n", int( lost.size() ),
				 lost.size() > 0 ? lost[0] : 0, lost.size() > 1 ? lost[1] : 0, killedAt, backAt, server.BoardValue( victimId, healthSlot ) );
	CHECK( server.BoardValue( victimId, schema.FindField( "combat.max_health" )->slot ) == 60 );
	CHECK( lost.size() == 2 && lost[0] == 50 && lost[1] == 10 ); // the second hit takes what is left, and no hit lands on the dead
	CHECK( killedAt != 0 && healthWhenDead == 0 );
	uint32_t rate = server.Config().tickRate;
	CHECK( backAt >= killedAt + rate && backAt <= killedAt + rate + 4 );
	CHECK( server.BoardValue( victimId, healthSlot ) == 60 );
	CHECK( server.BoardValue( victimId, schema.FindField( "combat.dead" )->slot ) == 0 );
	CHECK( server.BoardValue( victimId, schema.FindField( "combat.deaths" )->slot ) == 1 );
	CHECK( server.BoardValue( shooterId, schema.FindField( "combat.kills" )->slot ) == 1 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// The pistol's second action: slot 0 aims at slot 1 and presses "mark". The server answers every
// accepted press with pistol.scan, and with pistol.marked naming the player the ray found; a mark
// harms nobody and is accepted once a second.
void TestPistolMark()
{
	Harness h( 47811 );
	const ModSchema& schema = h.server.Schema();
	ActionBits mark = schema.ActionMask( "use2" );
	ActionBits pistol = kKeySlot1;
	int scanEvent = schema.FindEvent( "item.use2" );
	int markedEvent = schema.FindEvent( "mark.found" );
	CHECK( mark != 0 && scanEvent >= 0 && markedEvent >= 0 );

	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.cameraPitch = -1040; // from one spawn point's eye to the next one's head
		in.actions = pistol;
		if ( tick > 200 && ( tick % 10 ) < 3 ) // far more often than a mark is accepted
		{
			in.actions |= mark;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; }; // stands still

	std::map<uint32_t, uint32_t> scans;	 // tick -> what the ray hit
	std::map<uint32_t, uint32_t> marks;	 // tick -> who was marked
	const uint32_t casterId = h.server.Sim().PlayerNetId( h.bots[0].client->Slot() );
	h.RunUntil( 7.0, [&]( double ) {
		const SimGlobals& g = h.server.Sim().Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == scanEvent && e.netIdA == casterId )
			{
				scans[e.tick] = e.netIdB;
			}
			if ( int( e.type ) == markedEvent && e.netIdA == casterId )
			{
				marks[e.tick] = e.netIdB;
			}
		}
	} );
	h.Report();

	Simulation& server = h.server.Sim();
	uint32_t targetId = server.PlayerNetId( h.bots[1].client->Slot() );
	int onTarget = 0;
	for ( const auto& [tick, who] : marks )
	{
		onTarget += who == targetId ? 1 : 0;
		CHECK( scans.count( tick ) == 1 ); // a mark is always a scan that found someone
	}
	uint32_t closest = UINT32_MAX;
	uint32_t last = 0;
	for ( const auto& [tick, hit] : scans )
	{
		closest = last != 0 ? std::min( closest, tick - last ) : closest;
		last = tick;
	}
	std::printf( "    %d scans, %d marks (%d on the target), closest two scans %u ticks apart\n", int( scans.size() ), int( marks.size() ),
				 onTarget, closest );
	CHECK( scans.size() >= 3 && scans.size() <= 8 );
	CHECK( onTarget >= 2 && onTarget == int( marks.size() ) );
	CHECK( closest >= server.Config().tickRate ); // once a second
	CHECK( server.BoardValue( targetId, schema.FindField( "combat.health" )->slot ) == 100 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// Automatic fire: slot 0 takes out the rifle and holds "fire"; slot 1 does the same with the pistol.
// The rifle answers the held trigger with a shot every tenth of a second, the pistol with one shot
// for the press. Held on to the end of the magazine, the rifle clicks once, reloads, and fires on.
void TestRifle()
{
	Harness h( 47823 );
	// (The second gun's look is licensed and local: a checkout without it has one gun.)
	if ( h.server.Schema().FindItemKind( "gun.rifle" ) < 0 )
	{
		std::printf( "    skipped: this checkout has no rifle (server_mods/gun/client/scenes/prefabs/rifle.tscn is local)\n" );
		return;
	}
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits rifle = kKeySlot3;
	ActionBits pistol = kKeySlot1;
	int rifleFired = schema.FindEvent( "item.use" );
	int rifleDry = schema.FindEvent( "item.use_failed" );
	int rifleReload = schema.FindEvent( "item.reload" );
	int pistolFired = schema.FindEvent( "item.use" );
	CHECK( fire != 0 && rifle != 0 && rifleFired >= 0 && rifleDry >= 0 && rifleReload >= 0 && pistolFired >= 0 );
	CHECK( schema.FindItemKind( "gun.rifle" ) >= 0 && schema.FindField( "gun.rounds" ) != nullptr );

	// Held for two seconds (20 shots), a tap (1), then held for good (9, a reload, and on).
	auto trigger = []( uint32_t tick ) { return ( tick >= 200 && tick < 320 ) || tick == 400 || tick >= 460; };
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraPitch = 8000; // at the sky: nobody is hurt, no life ends, no magazine is refilled
		in.actions = tick < 150 ? rifle : ( trigger( tick ) ? fire : ActionBits( 0 ) );
		return in;
	};
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraPitch = 8000;
		in.actions = tick < 150 ? pistol : ( trigger( tick ) ? fire : ActionBits( 0 ) );
		return in;
	};

	std::set<uint32_t> shots, clicks, reloads, pistolShots;
	int32_t ammoAfterHold = -1;
	int32_t ammoAfterTap = -1;
	// (Its rounds are the rifle's own field, M287: the copy its holder carries.)
	const BoardField* ammo = schema.FindField( "gun.rounds" );
	const int rifleKind = schema.FindItemKind( "gun.rifle" );
	auto roundsOf = [&]( Simulation& sim, uint32_t holder ) {
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const HeldItem* item = flecs::entity( sim.World(), r.entity ).try_get<HeldItem>();
			if ( item != nullptr && item->holder == holder && int( item->kind ) == rifleKind )
			{
				return sim.BoardValue( r.netId, ammo->slot );
			}
		}
		return -1;
	};
	h.RunUntil( 17.0, [&]( double ) {
		Simulation& sim = h.server.Sim();
		const uint32_t rifleman = sim.PlayerNetId( h.bots[0].client->Slot() );
		const uint32_t gunner = sim.PlayerNetId( h.bots[1].client->Slot() );
		const SimGlobals& g = sim.Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( e.netIdA == rifleman && int( e.type ) == rifleFired )
			{
				shots.insert( e.tick );
			}
			if ( e.netIdA == rifleman && int( e.type ) == rifleDry )
			{
				clicks.insert( e.tick );
			}
			if ( e.netIdA == rifleman && int( e.type ) == rifleReload )
			{
				reloads.insert( e.tick );
			}
			if ( e.netIdA == gunner && int( e.type ) == pistolFired )
			{
				pistolShots.insert( e.tick );
			}
		}
		if ( rifleman != 0 && sim.Tick() >= 360 && sim.Tick() < 390 )
		{
			ammoAfterHold = roundsOf( sim, rifleman );
		}
		if ( rifleman != 0 && sim.Tick() >= 430 && sim.Tick() < 450 )
		{
			ammoAfterTap = roundsOf( sim, rifleman );
		}
	} );
	h.Report();

	// The first hold: every shot six ticks after the last.
	std::vector<uint32_t> ticks( shots.begin(), shots.end() );
	int held = 0;
	bool evenly = true;
	for ( size_t i = 0; i < ticks.size() && ticks[i] < 390; ++i )
	{
		held += 1;
		evenly &= i == 0 || ticks[i] - ticks[i - 1] == 6;
	}
	// The second: the nine left, then nothing for the reload (two seconds), then the next magazine.
	uint32_t longest = 0;
	for ( size_t i = size_t( held ) + 2; i < ticks.size(); ++i )
	{
		longest = std::max( longest, ticks[i] - ticks[i - 1] );
	}
	std::printf( "    rifle: %d shots, %d in the two seconds held (evenly: %d), ammo %d after, %d after a tap; %d clicks, %d reloads, longest pause %u ticks\n",
				 int( shots.size() ), held, int( evenly ), ammoAfterHold, ammoAfterTap, int( clicks.size() ), int( reloads.size() ), longest );
	std::printf( "    pistol, held the same way: %d shots\n", int( pistolShots.size() ) );
	CHECK( held == 20 && evenly );
	CHECK( ammoAfterHold == 10 && ammoAfterTap == 9 );
	CHECK( shots.size() > 60 );								   // 21, the 9 left, and more than one magazine after
	CHECK( clicks.size() == reloads.size() && clicks.size() >= 2 && clicks.size() <= 3 ); // one click for each empty magazine
	CHECK( longest >= 120 && longest <= 128 );				   // the reload
	CHECK( pistolShots.size() == 3 );						   // a press each: the pistol is not automatic
	// The rounds are the pistol's own field (its scene starts a copy at 12): three shots left nine.
	{
		Simulation& sim = h.server.Sim();
		const BoardField* rounds = schema.FindField( "gun.rounds" );
		int pistolKind = schema.FindItemKind( "gun.pistol" );
		uint32_t shooter = sim.PlayerNetId( h.bots[1].client->Slot() );
		int32_t left = -1;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const HeldItem* item = flecs::entity( sim.World(), r.entity ).try_get<HeldItem>();
			if ( rounds != nullptr && item != nullptr && item->holder == shooter && int( item->kind ) == pistolKind )
			{
				left = sim.BoardValue( r.netId, rounds->slot );
			}
		}
		std::printf( "    the pistol's own rounds after three shots: %d\n", int( left ) );
		CHECK( left == 9 );
	}
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// Swapped one gun for the other, either way, the body aims with the one that is out: the one put
// away does not take the aim with it. (The guns set a stance too until M243; nothing read it.)
void TestGunSwap()
{
	Harness h( 47824 );
	// (The second gun's look is licensed and local: a checkout without it has one gun.)
	if ( h.server.Schema().FindItemKind( "gun.rifle" ) < 0 )
	{
		std::printf( "    skipped: this checkout has no rifle (server_mods/gun/client/scenes/prefabs/rifle.tscn is local)\n" );
		return;
	}
	const ModSchema& schema = h.server.Schema();
	ActionBits rifle = kKeySlot3;
	ActionBits pistol = kKeySlot1;
	CHECK( rifle != 0 && pistol != 0 && schema.FindStance( "gun" ) < 0 );
	// The rifle, the pistol, the rifle, the pistol: a key every second and a half.
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		uint32_t step = tick / 90;
		in.actions = tick % 90 < 10 && step >= 1 && step <= 4 ? ( step % 2 == 1 ? rifle : pistol ) : uint16_t( 0 );
		return in;
	};
	int held[5] = {};
	int total[5] = {};
	h.RunUntil( 7.6, [&]( double ) {
		Simulation& sim = h.server.Sim();
		AnimStateCopy anim = sim.EntityAnimState( sim.PlayerNetId( h.bots[0].client->Slot() ) );
		uint32_t step = sim.Tick() / 90;
		// The last half second of each: long after the swap.
		if ( anim != nullptr && step >= 1 && step <= 4 && sim.Tick() % 90 >= 60 )
		{
			total[step] += 1;
			held[step] += anim->aiming != 0 ? 1 : 0;
		}
	} );
	h.Report();
	std::printf( "    aiming: rifle %d/%d, then pistol %d/%d, then rifle %d/%d, then pistol %d/%d\n", held[1], total[1], held[2], total[2], held[3],
				 total[3], held[4], total[4] );
	for ( int step = 1; step <= 4; ++step )
	{
		CHECK( total[step] > 0 && held[step] == total[step] );
	}
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// Layers end to end: slot 0 takes out the pistol, then the bat (a full-body stance), and swings at
// slot 1, which stands still. Swings play the swing stance, hits go out as combat.damage, the combat mod (which
// keeps health) applies them and credits the kill, and clients agree on every pose-carrying tick.
void TestMelee()
{
	Harness h( 47802 );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits bat = kKeySlot2;
	ActionBits pistol = kKeySlot1;
	ActionBits hands = kKeyHands;
	// (The swing is the bat's sheet since M282: no stances; its event says it swung.)
	const int swingEvent = schema.FindEvent( "melee.swing" );
	CHECK( fire != 0 && bat != 0 && pistol != 0 && swingEvent >= 0 );

	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384; // toward slot 1
		if ( tick >= 100 && tick < 110 )
		{
			in.actions = pistol;
		}
		else if ( tick >= 160 && tick < 170 )
		{
			in.actions = bat;
		}
		else if ( tick >= 275 && tick < 285 )
		{
			// The bat goes on the back, still hot from the first hit (the swing pressed at 225 strikes
			// at 261: this body has no clip marker, so its sheet's timeout, 0.6 s, strikes).
			in.actions = hands;
		}
		else if ( tick >= 405 && tick < 415 )
		{
			in.actions = bat;
		}
		else if ( tick >= 220 && ( tick % 45 ) < 3 )
		{
			in.actions = fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	Simulation& server = h.server.Sim();
	int swings = 0;
	uint32_t seenEvents = 0;
	// The pistol and then the bat are items in the attacker's right hand (the swap is one tick: the
	// pistol mod takes its gun away as the melee mod puts the bat there). The bat has its own state:
	// hot after a hit.
	int gunKind = schema.FindItemKind( "gun.pistol" );
	int batKind = schema.FindItemKind( "melee.bat" );
	int hand = schema.FindSocket( "RightHand" );
	const BoardField* hot = schema.FindField( "melee.hot_left" ); // (the bat's own timer, M287)
	CHECK( gunKind >= 0 && batKind >= 0 && hand == int( kSocketRightHand ) && hot != nullptr );
	bool heldGun = false;
	bool gunAfterBat = false;
	bool heldBat = false;
	bool batWasHot = false;
	// The bat cools by itself, wherever it is: put away while hot, it is cold two seconds after the hit.
	uint32_t hotBat = 0;
	bool hotOnTheBack = false;
	bool coldOnTheBack = false;
	int killedEvent = schema.FindEvent( "combat.killed" );
	uint32_t kills = 0;
	std::map<uint32_t, bool> counted;
	h.RunUntil( 11.0, [&]( double ) {
		uint32_t attacker = server.PlayerNetId( h.bots[0].client->Slot() );
		{
			if ( uint32_t bat = server.HeldItemOf( attacker, uint32_t( hand ) ) )
			{
				flecs::entity e = server.FindEntity( bat );
				uint16_t kind = e.is_valid() ? e.get<HeldItem>().kind : uint16_t( 0xFFFF );
				heldGun |= kind == uint16_t( gunKind );
				gunAfterBat |= heldBat && kind == uint16_t( gunKind );
				heldBat |= kind == uint16_t( batKind );
				batWasHot |= server.BoardValue( bat, hot->slot ) != 0;
				if ( hotBat == 0 && kind == uint16_t( batKind ) && server.BoardValue( bat, hot->slot ) != 0 )
				{
					hotBat = bat;
				}
			}
			if ( hotBat != 0 && server.HeldItemOf( attacker, uint32_t( hand ) ) != hotBat && server.FindEntity( hotBat ).is_valid() )
			{
				bool isHot = server.BoardValue( hotBat, hot->slot ) != 0;
				hotOnTheBack |= isHot && server.Tick() < 330;
				coldOnTheBack |= isHot == false && server.Tick() >= 386 && server.Tick() < 400;
			}
		}
		const SimGlobals& g = server.Globals();
		for ( ; seenEvents < g.modEventCount; ++seenEvents )
		{
			const ModEventRecord& e = g.modEvents[seenEvents % kModEventHistory];
			swings += int( e.type ) == swingEvent && e.netIdA == attacker ? 1 : 0;
		}
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == killedEvent && e.netIdA == attacker && counted[e.tick] == false )
			{
				counted[e.tick] = true;
				++kills;
			}
		}
	} );
	h.Report();
	std::printf( "    swings %d, kills by the bat %u\n", swings, kills );
	// (A swing is over at its clip's done marker; with no marker on this body, by its waits' times, 1.9
	// s: a press every 45 ticks starts one when the last is over.)
	CHECK( swings >= 3 );
	std::printf( "    the pistol: held %d, still there after the bat %d; the bat: held %d, hot after a hit %d\n", int( heldGun ),
				 int( gunAfterBat ), int( heldBat ), int( batWasHot ) );
	CHECK( heldGun );
	CHECK( gunAfterBat == false );
	CHECK( heldBat );
	CHECK( batWasHot );
	std::printf( "    put away hot: still hot on the back %d, cold there two seconds after the hit %d\n", int( hotOnTheBack ), int( coldOnTheBack ) );
	CHECK( hotOnTheBack && coldOnTheBack );
	CHECK( kills >= 1 );
	uint32_t attackerId = server.PlayerNetId( h.bots[0].client->Slot() );
	CHECK( server.BoardValue( attackerId, schema.FindField( "combat.kills" )->slot ) >= 1 );
	CHECK( server.PlayerCharacter( h.bots[0].client->Slot() )->faceCamera == 1 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// The bat strikes where the player looks, up and down as well: looking over the other player's
// head misses, looking level or at the legs hits.
void TestMeleePitch()
{
	Harness h( 47893 );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits bat = kKeySlot2;
	int healthSlot = schema.FindField( "combat.health" )->slot;
	auto pitchOf = std::make_shared<int16_t>( int16_t( 13000 ) ); // 71 degrees up
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384; // toward slot 1
		in.cameraPitch = *pitchOf;
		if ( tick >= 100 && tick < 110 )
		{
			in.actions = bat;
		}
		else if ( tick >= 160 && ( tick % 45 ) < 3 )
		{
			in.actions = fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	Simulation& server = h.server.Sim();
	int swingEvent = schema.FindEvent( "melee.swing" );
	h.RunUntil( 7.0 );
	uint32_t victim = server.PlayerNetId( h.bots[1].client->Slot() );
	uint32_t attacker = server.PlayerNetId( h.bots[0].client->Slot() );
	bool swung = false;
	const SimGlobals& g = server.Globals();
	for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
	{
		swung |= int( g.modEvents[i].type ) == swingEvent && g.modEvents[i].netIdA == attacker;
	}
	int afterHigh = server.BoardValue( victim, healthSlot );
	std::printf( "    swinging while looking over its head: swung %d, health %d\n", int( swung ), afterHigh );
	CHECK( swung );
	CHECK( afterHigh == 100 );
	// The body follows the look: the attacker's pose is led by the same pitch.
	CHECK( server.EntityAnimState( attacker )->look == 255 );

	*pitchOf = int16_t( -4000 ); // 22 degrees down: at its legs
	h.RunUntil( 9.0 );
	int afterLow = server.BoardValue( victim, healthSlot );
	std::printf( "    looking at its legs: health %d\n", afterLow );
	CHECK( afterLow < 100 || server.PlayerCharacter( h.bots[1].client->Slot() )->dead != 0 );
	h.Report();
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// A shot goes at what is under the crosshair of the camera the player looks through. Turned 17
// degrees away from the other player, the camera behind the shooter looks past them and so does
// the shot. Over the right shoulder the same turn puts the crosshair on them (the line of sight
// starts 0.45 m to the side), and the shot, from the head, goes there. First person looks straight.
void TestAimViews()
{
	Harness h( 47894 );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits pistol = kKeySlot1;
	int healthSlot = schema.FindField( "combat.health" )->slot;
	// Spawn points are 1.5 m apart: the line from the shoulder turns by asin( 0.45 / 1.5 ) to meet it.
	const uint16_t straight = 16384;
	const uint16_t turned = uint16_t( straight + 3178 );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraPitch = kAimAtChest;
		in.actions = pistol;
		in.cameraYaw = turned;
		in.view = uint8_t( ViewMode::ThirdPerson );
		if ( tick >= 330 && tick < 390 )
		{
			in.view = uint8_t( ViewMode::ShoulderRight );
		}
		else if ( tick >= 390 )
		{
			in.cameraYaw = straight;
			in.view = uint8_t( ViewMode::FirstPerson );
		}
		bool window = ( tick > 200 && tick < 300 ) || ( tick >= 340 && tick < 345 ) || ( tick >= 400 && tick < 405 );
		if ( window && ( tick % 20 ) < 3 )
		{
			in.actions |= fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	Simulation& server = h.server.Sim();
	auto health = [&]() { return server.BoardValue( server.PlayerNetId( h.bots[1].client->Slot() ), healthSlot ); };
	h.RunUntil( 5.3 );
	int beside = health();
	h.RunUntil( 6.3 );
	int shoulder = health();
	h.RunUntil( 7.5 );
	int firstPerson = health();
	std::printf( "    health: 5 shots turned away from behind %d, one with the same turn over the shoulder %d, one straight in first person %d\n", beside, shoulder,
				 firstPerson );
	CHECK( beside == 100 );
	CHECK( shoulder < beside );
	CHECK( firstPerson < shoulder );
	h.Report();
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// Supply only the confirmed events the real Deathmatch mod reads. TestDeathmatch
// and TestTeams exercise the weapon and damage paths that produce those events.
class ScoreInputs final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_score_inputs";
	}
	void Declare( mods::Declarations& declare ) override
	{
		killed = declare.Event( "combat.killed", true );
	}
	void Tick( mods::Context& ctx ) override
	{
		for ( const auto& event : ctx.RecentEvents() )
		{
			if ( int( event.type ) == killed.index )
			{
				++seen;
			}
		}
		if ( possess )
		{
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, GetLevelLayout().spawnCenter, 0.0f, PlayerSlot( 0 ) );
			possess = false;
		}
		for ( PlayerSlot victim : victims )
		{
			ctx.Emit( killed, fall ? 0 : ctx.PlayerNetId( 0 ), ctx.PlayerNetId( victim ) );
		}
		victims.clear();
	}
	mods::EventHandle killed;
	std::vector<PlayerSlot> victims;
	bool fall = false;
	bool possess = false;
	int seen = 0;
};

// Public values consumed by the HUD. Never infer the expected scores from
// the commands, combat counters or a hash of the physical world.
struct MatchScores
{
	int player0, player1, team1, team2;
	int round = 1, phase = 0, winningTeam = 0, ending = 0;
	uint32_t winner = 0;
	bool operator==( const MatchScores& ) const = default;
};

MatchScores ReadMatchScores( const Simulation& sim, const ModSchema& schema )
{
	auto score = [&]( PlayerSlot slot ) { return sim.BoardValue( sim.PlayerNetId( slot ), schema.FindField( "deathmatch.score" )->slot ); };
	auto global = [&]( const char* name ) { return sim.GlobalBoardValue( schema.FindField( name )->slot ); };
	return { score( 0 ), score( 1 ), global( "deathmatch.team_score_1" ), global( "deathmatch.team_score_2" ),
			 global( "deathmatch.round" ), global( "deathmatch.phase" ), global( "deathmatch.winning_team" ),
			 global( "deathmatch.ending" ), uint32_t( global( "deathmatch.winner" ) ) };
}

// Use the same capture as LiveSource and ReplaySource, including the legacy
// control. A missing board on an occupied body must not pass as a zero.
MatchScores PresentedScores( Simulation& sim, const ModSchema& schema, const IntegerResults& results )
{
	present::PresentationFrame frame;
	present::CaptureFrame( sim, frame, &results );
	auto score = [&]( PlayerSlot slot ) {
		const uint32_t id = sim.PlayerNetId( slot );
		for ( const auto& e : frame.entities )
		{
			if ( id && e.netId == id && e.hasBoard )
			{
				return e.board.values[schema.FindField( "deathmatch.score" )->slot];
			}
		}
		return id ? INT32_MIN : 0;
	};
	auto global = [&]( const char* name ) { return frame.board[schema.FindField( name )->slot]; };
	return { score( 0 ), score( 1 ), global( "deathmatch.team_score_1" ), global( "deathmatch.team_score_2" ),
			 global( "deathmatch.round" ), global( "deathmatch.phase" ), global( "deathmatch.winning_team" ),
			 global( "deathmatch.ending" ), uint32_t( global( "deathmatch.winner" ) ) };
}

enum class ScoreMode { Legacy, Results, Shared, Atomic, Single };

bool GroupedScores( ScoreMode mode )
{
	return mode == ScoreMode::Atomic || mode == ScoreMode::Single;
}

const char* ScoreOption( ScoreMode mode )
{
	if ( mode == ScoreMode::Single )
	{
		return "deathmatch.score_single";
	}
	return mode == ScoreMode::Atomic ? "deathmatch.score_atomic" :
		   mode == ScoreMode::Shared ? "deathmatch.score_shared" : "deathmatch.score_results";
}

void CheckDeathmatchScores( bool shadow, ScoreMode mode = ScoreMode::Legacy, bool inputs = false,
						   std::vector<MatchScores>* observed = nullptr )
{
	const bool shared = mode == ScoreMode::Shared;
	const bool results = mode != ScoreMode::Legacy;
	const char* file = results ? "cb_deathmatch_results.cbr" : shadow ? "cb_deathmatch_shadow.cbr" : "cb_deathmatch_scores.cbr";
	const auto path = std::filesystem::temp_directory_path() / file;
	std::map<uint32_t, MatchScores> checkpoints;
	std::vector<MatchScores> recorded;
	{
		auto driver = std::make_unique<ScoreInputs>();
		ScoreInputs& input = *driver;
		std::vector<std::unique_ptr<mods::ServerMod>> extra;
		extra.push_back( std::move( driver ) );
		Harness h( results ? 48356 : shadow ? 48353 : 48351, path.string(), {},
				   { { "test.mods", "teams" }, { "deathmatch.kills", "2" }, { "deathmatch.pause_seconds", "3" },
					 { "deathmatch.fall_penalty", "2" } },
				   [shadow, results, mode, inputs]( ServerOptions& o ) {
					   o.netModel = inputs ? net::NetModel::Inputs : net::NetModel::Hybrid;
					   if ( results )
					   {
						   o.modOptions[ScoreOption( mode )] = "1";
					   }
					   o.reconnectGraceSeconds = 0.25;
					   if ( shadow )
					   {
						   o.modOptions["deathmatch.score_shadow"] = "1";
					   }
				   }, std::move( extra ) );
		h.stepSeconds = 1.0 / 120.0;
		Simulation& server = h.server.Sim();
		const ModSchema& schema = h.server.Schema();
		const auto* field = schema.FindField( "deathmatch.score" );
		CHECK( field && field->shared && field->type == BoardType::Int );
		h.server.SetTickObserver( [&] { recorded.push_back( PresentedScores( server, schema, h.server.Results() ) ); } );
		auto join = [&]( const char* name ) {
			h.AddBot( 8, name ).script = []( uint32_t ) { return PlayerInput{}; };
			return h.WaitFor( 3.0, [&] { return h.bots.back().client->State() == ClientState::Playing; } );
		};
		auto at = [&]( MatchScores expected ) {
			// Even when totals should stay unchanged, wait for the input to be
			// consumed and for every client to have a subsequent character state.
			const uint32_t after = server.Tick() + 6;
			bool match = h.WaitFor( 4.0, [&] {
				if ( server.Tick() < after || PresentedScores( server, schema, h.server.Results() ) != expected )
				{
					return false;
				}
				for ( Bot& bot : h.bots )
				{
					GameClient& c = *bot.client;
					if ( ( !inputs && ( !c.Hybrid() || c.Hybrid()->StateTick() < after ) ) || !c.Sim() ||
						 c.ConfirmedTick() < after || c.Results().Rows() != h.server.Results().Rows() ||
						 PresentedScores( *c.Sim(), c.Schema(), c.Results() ) != expected )
					{
						return false;
					}
					for ( size_t i = 0; i < h.bots.size(); ++i )
					{
						const uint32_t id = server.PlayerNetId( PlayerSlot( i ) );
						if ( !id || c.Sim()->PlayerNetId( PlayerSlot( i ) ) != id ||
							 c.Sim()->BoardValue( id, field->slot ) != server.BoardValue( id, field->slot ) )
						{
							return false;
						}
					}
				}
				return true;
			} );
			if ( !match )
			{
				const auto actual = PresentedScores( server, schema, h.server.Results() );
				std::printf( "    checkpoint %zu at tick %u: server players %d %d, teams %d %d, round %d phase %d\n",
							 checkpoints.size() + 1, server.Tick(), actual.player0, actual.player1, actual.team1, actual.team2, actual.round, actual.phase );
				h.Report();
			}
			if ( observed )
			{
				observed->push_back( PresentedScores( server, schema, h.server.Results() ) );
			}
			checkpoints.emplace( server.Tick(), expected );
			return match;
		};

		CHECK( join( "one" ) && join( "two" ) && at( { 0, 0, 0, 0 } ) );
		input.victims = { 1 };
		CHECK( at( { 1, 0, 1, 0 } ) );
		input.fall = true;
		input.victims = { 1 };
		CHECK( at( { 1, -2, 1, -2 } ) );
		const auto raw = ReadMatchScores( server, schema );
		if ( results )
		{
			CHECK( raw.player0 == 0 && raw.player1 == 0 && raw.team1 == 0 && raw.team2 == 0 );
			CHECK( h.server.Results().Rows().size() == ( GroupedScores( mode ) ? 10u : 6u ) );
		}
		else
		{
			CHECK( raw.player0 == 1 && raw.player1 == -2 && h.server.Results().Rows().empty() );
		}
		input.fall = false;
		const auto originalBody = server.PlayerNetId( 0 );
		const size_t possession = recorded.size();
		input.possess = true;
		CHECK( at( { 1, -2, 1, -2 } ) && originalBody != server.PlayerNetId( 0 ) );
		CHECK( !results || recorded.at( possession ).player0 == 1 );
		CHECK( recorded.at( possession + 1 ).player0 == 1 );

		// A new participant gets a fresh score. The team's penalty survives.
		const uint32_t old = server.PlayerNetId( 1 );
		h.server.DropClientHard( 1, h.Now() );
		h.bots.pop_back();
		CHECK( h.WaitFor( 2.0, [&] { return server.PlayerNetId( 1 ) == 0; } ) );
		CHECK( join( "replacement" ) && at( { 1, 0, 1, -2 } ) );
		CHECK( h.bots[1].client->Slot() == 1 && server.PlayerNetId( 1 ) != old );

		const auto team = schema.FindField( "team.id" )->slot;
		CHECK( server.BoardValue( server.PlayerNetId( 1 ), team ) == 2 );
		auto intent = std::find( schema.intents.begin(), schema.intents.end(), "teams.join" );
		CHECK( intent != schema.intents.end() );
		h.bots[1].script = [id = uint8_t( kFirstModIntent + ( intent - schema.intents.begin() ) )]( uint32_t ) {
			PlayerInput in;
			in.intent = id;
			in.intentA = 1;
			in.intentSeq = 1;
			return in;
		};
		CHECK( h.WaitFor( 3.0, [&] { return server.BoardValue( server.PlayerNetId( 1 ), team ) == 1; } ) );
		input.victims = { 1 }; // friendly kill
		CHECK( at( { 1, 0, 1, -2 } ) && input.seen == 3 );
		CHECK( join( "late" ) && at( { 1, 0, 1, -2 } ) );
		if ( results )
		{
			CHECK( h.bots.back().client->Results().Rows().size() == ( GroupedScores( mode ) ? 13u : 7u ) );
		}
		CHECK( server.BoardValue( server.PlayerNetId( 2 ), team ) == 2 );
		CHECK( server.BoardValue( server.PlayerNetId( 2 ), field->slot ) == 0 );
		const MatchScores intermission{ 2, 0, 2, -2, 1, 1, 1, 2, server.PlayerNetId( 0 ) };
		input.victims = { 2 };
		CHECK( at( intermission ) );
		input.victims = { 2 }; // ignored during intermission
		CHECK( at( intermission ) && input.seen == 5 );
		CHECK( at( { 0, 0, 0, 0, 2 } ) );
		for ( Bot& b : h.bots )
		{
			CHECK( b.client->GetStats().desyncs == 0 && ( inputs || b.client->Hybrid()->GetStats().rejected == 0 ) );
			CHECK( b.client->GetStats().resultMismatches == 0 && b.client->GetStats().resultRequests == 0 );
			CHECK( results || b.client->GetStats().resultChecks == 0 );
			CHECK( b.client->GetStats().operationFailures == 0 );
			CHECK( shared ? b.client->GetStats().resultOperations > 0 : b.client->GetStats().resultOperations == 0 );
		}
		CHECK( h.server.GetStats().operationFallbacks == 0 );
		if ( shared )
		{
			// The first client saw all three pairs of changes and all five resets.
			CHECK( h.bots.front().client->GetStats().resultOperations == 11 );
		}
	}

	ReplayPlayer player;
	std::string error;
	CHECK( player.Open( path.string(), error ) );
	const auto& replay = player.Reader();
	CHECK( !replay.Truncated() );
	std::filesystem::remove( path );
	Simulation& sim = player.Sim();
	CHECK( replay.Frames().size() == recorded.size() );
	const auto playerField = replay.Schema().FindField( "deathmatch.score" )->slot;
	std::array<uint16_t, 4> teamFields{};
	for ( size_t i = 0; i < teamFields.size(); ++i )
	{
		teamFields[i] = replay.Schema().FindField( "deathmatch.team_score_" + std::to_string( i + 1 ) )->slot;
	}
	size_t legacyWrites = 0, adds = 0, resets = 0;
	size_t checked = 0;
	for ( const InputFrame& frame : replay.Frames() )
	{
		player.SeekTo( frame.tick + 1 );
		const auto scores = PresentedScores( sim, replay.Schema(), player.Results() );
		CHECK( results || frame.results.empty() );
		CHECK( !frame.resultDigest ); // checkpoints are live-only
		CHECK( shared || frame.operations.empty() );
		for ( const auto& op : frame.operations )
		{
			// All awards and resets in this script occur on a stable roster.
			// No score value should accompany the operation.
			CHECK( frame.results.empty() );
			if ( op.kind == IntegerOperation::Add )
			{
				CHECK( op.delta == ( adds == 2 || adds == 3 ? -2 : 1 ) );
				++adds;
			}
			else
			{
				CHECK( op.kind == ( resets ? IntegerOperation::ResetGlobal : IntegerOperation::ResetPlayers ) );
				++resets;
			}
		}
		for ( const auto& cmd : frame.commands )
		{
			if ( cmd.type == CommandType::SetField &&
				 ( cmd.target ? cmd.index == playerField : std::find( teamFields.begin(), teamFields.end(), cmd.index ) != teamFields.end() ) )
			{
				++legacyWrites;
			}
		}
		CHECK( scores == recorded.at( frame.tick ) );
		auto it = checkpoints.find( sim.Tick() );
		if ( it != checkpoints.end() )
		{
			CHECK( scores == it->second );
			++checked;
		}
	}
	CHECK( checked == checkpoints.size() && checked == 10 );
	CHECK( results ? legacyWrites == 0 : legacyWrites > 0 );
	CHECK( !shared || ( adds == 6 && resets == 5 ) );
	for ( auto it = checkpoints.rbegin(); it != checkpoints.rend(); ++it )
	{
		player.SeekTo( it->first );
		CHECK( PresentedScores( sim, replay.Schema(), player.Results() ) == it->second );
	}
	CHECK( player.ChecksumFailures() == 0 );
	std::printf( "    %s: %zu Deathmatch score checkpoints matched on server, %s clients and replay, %zu replay ticks verified\n",
				 results ? ScoreOption( mode ) : "legacy", checked, inputs ? "input" : "hybrid", recorded.size() );
}

void TestDeathmatchScores()
{
	CheckDeathmatchScores( false );
}

struct ScoreTraffic
{
	uint64_t frames, states, other, wire, hash;
	bool operator==( const ScoreTraffic& ) const = default;
};

// Same fall events, same number of SetField commands. With a zero penalty
// all values stay at zero. Compare the actual encoded streams, since a
// character board and a global total take different paths through hybrid.
void CheckDeathmatchTraffic( bool shadow, std::vector<ScoreTraffic>& results, uint16_t port )
{
	for ( int batch : { 0, 1, 16 } )
	{
		uint64_t writes = 0;
		for ( int penalty = 0; penalty <= ( batch == 0 ? 0 : 1 ); ++penalty )
		{
			GameServer server;
			auto driver = std::make_unique<ScoreInputs>();
			ScoreInputs& input = *driver;
			input.fall = true;
			server.AddMod( std::move( driver ) );
			server.AddMod( mods::CreateMod( "deathmatch" ) );
			server.AddMod( mods::CreateMod( "teams" ) );
			ServerOptions o;
			o.port = port;
			o.verbose = false;
			o.netModel = net::NetModel::Hybrid;
			o.config.physicsArenaMB = 64;
			o.fakePlayers = 16;
			o.fakeWarmupSeconds = 1.0f;
			o.fakeSeed = 42;
			o.modOptions["deathmatch.fall_penalty"] = std::to_string( penalty );
			if ( shadow )
			{
				o.modOptions["deathmatch.score_shadow"] = "1";
			}
			CHECK( server.Start( o ) );
			int falls = 0;
			double now = 0.0;
			for ( int tick = 0; tick < 300; ++tick )
			{
				// Two passes over all players. Leave time for acknowledgements.
				if ( batch && tick >= 72 && falls < 32 && ( tick - 72 ) % ( 6 * batch ) == 0 )
				{
					for ( int i = 0; i < batch; ++i )
					{
						input.victims.push_back( PlayerSlot( falls++ % 16 ) );
					}
				}
				server.Update( now );
				now += 1.0 / 60.0;
			}
			const auto& b = server.Bench();
			CHECK( server.Tick() == 300 && b.resyncs == 0 && b.states.bytes && b.frames.bytes );
			CHECK( falls == ( batch ? 32 : 0 ) && input.seen == falls );
			if ( penalty == 0 )
			{
				writes = b.commands[size_t( CommandType::SetField )];
			}
			CHECK( b.commands[size_t( CommandType::SetField )] == writes );
			const int expected = -2 * penalty;
			for ( PlayerSlot i = 0; i < 16; ++i )
			{
				CHECK( server.Sim().BoardValue( server.Sim().PlayerNetId( i ), server.Schema().FindField( "deathmatch.score" )->slot ) == expected );
			}
			const MatchScores totals{ expected, expected, expected * 8, expected * 8 };
			CHECK( ReadMatchScores( server.Sim(), server.Schema() ) == totals );
			results.push_back( { b.frames.bytes, b.states.bytes, b.other.bytes, b.wire, server.Sim().ComputeHash() } );
			std::printf( "    Deathmatch traffic: batch %d penalty %d falls %d frames %llu states %llu other %llu estimated wire %llu\n",
						 batch, penalty, falls, (unsigned long long)b.frames.bytes, (unsigned long long)b.states.bytes,
						 (unsigned long long)b.other.bytes, (unsigned long long)b.wire );
		}
	}
}

void TestDeathmatchTraffic()
{
	std::vector<ScoreTraffic> results;
	CheckDeathmatchTraffic( false, results, 48352 );
}

// Combat's confirmed event arrives one tick later. Its scorer can leave on
// that tick. Only the team keeps the delta, even on immediate slot reuse.
void CheckDeathmatchDeparture( bool shadow, bool immediate, bool fall, MatchScores& result, ScoreMode mode = ScoreMode::Legacy )
{
	const bool results = mode != ScoreMode::Legacy;
	GameServer server;
	auto driver = std::make_unique<ScoreInputs>();
	ScoreInputs& input = *driver;
	server.AddMod( std::move( driver ) );
	server.AddMod( mods::CreateMod( "deathmatch" ) );
	server.AddMod( mods::CreateMod( "teams" ) );
	ServerOptions o;
	o.port = results ? 48357 : 48355;
	if ( results )
	{
		o.modOptions[ScoreOption( mode )] = "1";
	}
	o.verbose = false;
	o.netModel = net::NetModel::Hybrid;
	o.config.physicsArenaMB = 64;
	o.modOptions["deathmatch.kills"] = "1"; // A stale individual award would end the round.
	if ( shadow )
	{
		o.modOptions["deathmatch.score_shadow"] = "1";
	}
	CHECK( server.Start( o ) );
	CHECK( server.AddBot( "departing" ) == 0 && server.AddBot( "opponent" ) == 1 );
	double now = 0.0;
	auto step = [&] {
		server.Update( now );
		now += 1.0 / 60.0;
	};
	step();
	input.fall = fall;
	input.victims = { PlayerSlot( fall ? 0 : 1 ) };
	step();
	const auto old = server.Sim().PlayerNetId( 0 );
	server.RemoveBot( 0 );
	if ( !immediate )
	{
		step();
		CHECK( server.Sim().PlayerNetId( 0 ) == 0 );
		step(); // No participant has a score in this slot now.
	}
	CHECK( server.AddBot( "replacement" ) == 0 );
	step();
	CHECK( input.seen == 1 && server.Sim().PlayerNetId( 0 ) != 0 && server.Sim().PlayerNetId( 0 ) != old );
	result = PresentedScores( server.Sim(), server.Schema(), server.Results() );
	const MatchScores expected{ 0, 0, fall ? -1 : 1, 0 };
	CHECK( result == expected && server.GetStats().operationFallbacks == 0 );
	if ( results )
	{
		const auto& rows = server.Results().Rows();
		const unsigned fields = GroupedScores( mode ) ? 3 : 1;
		CHECK( rows.size() == 2 * fields + 4 );
		for ( unsigned i = 0; i < fields; ++i )
		{
			CHECK( rows[i].player == 0 && rows[i].generation == 2 );
			CHECK( rows[i].body == server.Sim().PlayerNetId( 0 ) && rows[i].value == 0 );
		}
	}
	if ( !fall )
	{
		// A fresh kill belongs to the new occupant and can win the round.
		const auto replacement = server.Sim().PlayerNetId( 0 );
		input.victims = { 1 };
		step();
		step();
		const MatchScores won{ 1, 0, 2, 0, 1, 1, 1, 2, replacement };
		CHECK( input.seen == 2 && PresentedScores( server.Sim(), server.Schema(), server.Results() ) == won );
	}
}

void CheckDeathmatchRepair( net::NetModel model, uint16_t port, bool shared, bool selective )
{
	auto driver = std::make_unique<ScoreInputs>();
	ScoreInputs& input = *driver;
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::move( driver ) );
	Harness h( port, {}, {}, { { "test.mods", "teams" }, { shared ? "deathmatch.score_shared" : "deathmatch.score_results", "1" } },
			   [model, selective]( ServerOptions& o ) {
				   o.netModel = model;
				   o.selectiveRepair = selective;
			   }, std::move( extra ) );
	h.stepSeconds = 1.0 / 120.0;
	for ( int i = 0; i < 2; ++i )
	{
		h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };
		CHECK( h.WaitFor( 4.0, [&] { return h.bots.back().client->State() == ClientState::Playing; } ) );
	}
	const MatchScores expected{ 1, 0, 1, 0 };
	auto correct = [&]( GameClient& client ) {
		return client.Sim() && client.Results().Rows() == h.server.Results().Rows() &&
			   PresentedScores( *client.Sim(), client.Schema(), client.Results() ) == expected;
	};
	input.victims = { 1 };
	CHECK( h.WaitFor( 4.0, [&] {
		for ( auto& bot : h.bots )
		{
			if ( !correct( *bot.client ) || !bot.client->GetStats().resultChecks )
			{
				return false;
			}
		}
		return true;
	} ) );

	const auto authoritative = h.server.Results().Rows();
	const auto snapshots = h.server.GetStats().snapshotsSent;
	bool changed = false;
	h.server.SetTickObserver( [&] { changed |= h.server.Results().Rows() != authoritative; } );
	for ( size_t i = 0; i < 2; ++i )
	{
		GameClient& client = *h.bots[i].client;
		GameClient& other = *h.bots[1 - i].client;
		const auto before = client.GetStats();
		const auto otherRequests = other.GetStats().resultRequests;
		const auto reset = client.ResetGeneration();
		const uint32_t start = h.server.Tick();

		// Mutate only a stored value in this test's non-const client. Keep
		// the real sequence, membership, generation, body and simulation.
		const bool team = i == 1;
		const auto field = client.Schema().FindField( team ? "deathmatch.team_score_1" : "deathmatch.score" )->slot;
		const auto* row = client.Results().Find( IntegerResult{ team ? kNoPlayer : PlayerSlot( 0 ), field }.Id() );
		CHECK( row && row->value == 1 );
		auto wrong = *row;
		wrong.value = team ? -99 : 777;
		CHECK( const_cast<IntegerResults&>( client.Results() ).Apply( { wrong }, client.Schema() ) );
		auto visible = expected;
		( team ? visible.team1 : visible.player0 ) = wrong.value;
		CHECK( PresentedScores( *client.Sim(), client.Schema(), client.Results() ) == visible );
		CHECK( correct( other ) && client.GetStats().resultRequests == 0 );

		CHECK( h.WaitFor( 2.5, [&] { return correct( client ) && client.GetStats().resultRepairs == 1; } ) );
		const uint32_t elapsed = h.server.Tick() - start;
		const auto repairedAt = client.GetStats().resultChecks;
		CHECK( repairedAt > before.resultChecks && client.GetStats().resultMismatches == 1 && client.GetStats().resultRequests == 1 );
		CHECK( h.WaitFor( 2.0, [&] { return client.GetStats().resultChecks > repairedAt; } ) );
		CHECK( correct( client ) && correct( other ) && client.GetStats().resultMismatches == 1 );
		CHECK( client.GetStats().resultRepairs == 1 && other.GetStats().resultRequests == otherRequests );
		CHECK( client.ResetGeneration() == reset && client.GetStats().welcomes == 1 && client.GetStats().desyncs == 0 );
		CHECK( !changed && input.seen == 1 && h.server.GetStats().resultBaselinesSent + h.server.GetStats().resultPatchesSent == i + 1 );
		CHECK( h.server.GetStats().snapshotsSent == snapshots && h.server.GetStats().resyncRequests == 0 );
		std::printf( "    %s %s %s score %d repaired to 1 in %u server ticks, next digest matched, no score change or world reset\n",
					 shared ? "shared" : "results", net::ToString( model ), team ? "team" : "player", wrong.value, elapsed );
	}
	h.server.SetTickObserver( {} );
	CHECK( h.server.GetStats().resultBaselineBytes == ( selective ? 0 : 2 * ( 17 + 2 + 2 * 16 + 4 * 8 ) ) );
	CHECK( h.server.GetStats().resultPatchBytes == ( selective ? 23 + 15 : 0 ) );
	CHECK( h.server.GetStats().resultRequestBytes == ( selective ? 62 : 10 ) );
	if ( shared )
	{
		// A bad local operand overflows on the next legitimate +1. Discard
		// both additions together, repair, then continue from the baseline.
		auto& client = *h.bots.front().client;
		auto bad = client.Results().Rows().front();
		CHECK( bad.player == 0 && bad.value == 1 );
		bad.value = INT32_MAX;
		CHECK( const_cast<IntegerResults&>( client.Results() ).Apply( { bad }, client.Schema() ) );
		input.victims = { 1 };
		CHECK( h.WaitFor( 2.5, [&] { return client.GetStats().resultRepairs == 2; } ) );
		const MatchScores repaired{ 2, 0, 2, 0 };
		CHECK( client.GetStats().operationFailures == 1 && h.server.GetStats().snapshotsSent == snapshots );
		// Two bad operands in the only group require a full fallback.
		CHECK( h.server.GetStats().resultBaselinesSent == ( selective ? 1u : 3u ) );
		CHECK( PresentedScores( *client.Sim(), client.Schema(), client.Results() ) == repaired );
		input.fall = true;
		input.victims = { 0 };
		CHECK( h.WaitFor( 2.0, [&] { return correct( client ) && input.seen == 3; } ) );
		CHECK( h.server.GetStats().operationFallbacks == 0 && client.GetStats().resultOperations == 4 );
	}
}

void TestDeathmatchRepair()
{
	for ( bool shared : { false, true } )
	{
		for ( bool selective : { false, true } )
		{
			CheckDeathmatchRepair( net::NetModel::Hybrid, 48360, shared, selective );
			CheckDeathmatchRepair( net::NetModel::Inputs, 48361, shared, selective );
		}
	}
}

void CheckDeathmatchRecovery( ScoreMode mode )
{
	const bool shared = mode == ScoreMode::Shared;
	auto driver = std::make_unique<ScoreInputs>();
	ScoreInputs& input = *driver;
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::move( driver ) );
	const auto option = ScoreOption( mode );
	Harness h( 48358, {}, {}, { { "test.mods", "teams" }, { option, mode == ScoreMode::Legacy ? "0" : "1" } },
			   []( ServerOptions& o ) { o.netModel = net::NetModel::Hybrid; }, std::move( extra ) );
	h.stepSeconds = 1.0 / 120.0;
	h.AddNetSim( 48359, {} );
	auto join = [&] {
		h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };
		return h.WaitFor( 4.0, [&] { return h.bots.back().client->State() == ClientState::Playing; } );
	};
	auto synced = [&]( MatchScores expected ) {
		return h.WaitFor( 4.0, [&] {
			for ( auto& b : h.bots )
			{
				GameClient& c = *b.client;
				if ( c.State() != ClientState::Playing || !c.Sim() || c.Results().Rows() != h.server.Results().Rows() ||
					 PresentedScores( *c.Sim(), c.Schema(), c.Results() ) != expected )
				{
					return false;
				}
			}
			return true;
		} );
	};
	CHECK( join() && join() && synced( { 0, 0, 0, 0 } ) );
	// Drop every packet around a multi-award tick. Then duplicate delivery.
	net::NetSimConfig link;
	link.lossPercent = 100;
	h.proxy->SetConfig( link );
	input.victims = { 1, 1 };
	h.RunUntil( h.Now() + 0.25 );
	CHECK( input.seen == 2 && h.proxy->GetStats().dropped > 0 );
	auto& client = *h.bots.front().client;
	CHECK( PresentedScores( *client.Sim(), client.Schema(), client.Results() ) == MatchScores{} );
	link.lossPercent = 0;
	link.duplicatePercent = 100;
	h.proxy->SetConfig( link );
	CHECK( synced( { 2, 0, 2, 0 } ) && h.proxy->GetStats().duplicated > 0 );
	CHECK( h.server.GetStats().reconnects == 0 );
	h.proxy->SetConfig( {} );

	// Miss a signed change entirely, then replace the local view at welcome.
	CHECK( client.GetStats().resultOperations == ( shared ? 4u : 0u ) );
	const auto body = h.server.Sim().PlayerNetId( 0 );
	h.server.DropClientHard( 0, h.Now() );
	input.fall = true;
	input.victims = { 0 };
	h.RunUntil( h.Now() + 0.25 );
	const MatchScores missed{ 2, 0, 2, 0 };
	CHECK( input.seen == 3 && PresentedScores( *client.Sim(), client.Schema(), client.Results() ) == missed );
	// Corrupt the disconnected client's actual storage in every mode.
	const auto field = client.Schema().FindField( "deathmatch.team_score_1" )->slot;
	if ( mode == ScoreMode::Legacy )
	{
		const_cast<BoardValues&>( client.Sim()->GlobalBoard() )[field] = -99;
	}
	else
	{
		CHECK( const_cast<IntegerResults&>( client.Results() ).Apply( { { kNoPlayer, field, 0, 0, -99 } }, client.Schema() ) );
	}
	CHECK( PresentedScores( *client.Sim(), client.Schema(), client.Results() ).team1 == -99 );
	client.DropConnectionHard();
	CHECK( synced( { 1, 0, 1, 0 } ) );
	CHECK( h.server.GetStats().reconnects == 1 && client.Slot() == 0 && h.server.Sim().PlayerNetId( 0 ) == body );
	// A signed change after the welcome must start at the repaired total.
	input.victims = { 0 };
	CHECK( synced( { 0, 0, 0, 0 } ) );
	CHECK( h.server.GetStats().operationFallbacks == 0 && client.GetStats().operationFailures == 0 );
}

void TestDeathmatchRecovery()
{
	for ( auto mode : { ScoreMode::Legacy, ScoreMode::Results, ScoreMode::Shared, ScoreMode::Atomic, ScoreMode::Single } )
	{
		CheckDeathmatchRecovery( mode );
	}
}

// The UDP matches advance on independently timed joins. Also drive the
// same server inputs on fixed ticks so transient differences are visible.
void CheckScoreTimeline()
{
	std::vector<MatchScores> traces[5];
	for ( auto mode : { ScoreMode::Legacy, ScoreMode::Results, ScoreMode::Shared, ScoreMode::Atomic, ScoreMode::Single } )
	{
		GameServer server;
		auto driver = std::make_unique<ScoreInputs>();
		auto& input = *driver;
		server.AddMod( std::move( driver ) );
		server.AddMod( mods::CreateMod( "deathmatch" ) );
		server.AddMod( mods::CreateMod( "teams" ) );
		ServerOptions o;
		o.port = 48363;
		o.verbose = false;
		o.config.physicsArenaMB = 64;
		o.modOptions["deathmatch.kills"] = "3";
		o.modOptions["deathmatch.pause_seconds"] = "1";
		if ( mode != ScoreMode::Legacy )
		{
			o.modOptions[ScoreOption( mode )] = "1";
		}
		CHECK( server.Start( o ) );
		CHECK( server.AddBot( "one" ) == 0 && server.AddBot( "two" ) == 1 );
		auto& trace = traces[size_t( mode )];
		double now = 0;
		for ( unsigned tick = 0; tick < 120; ++tick )
		{
			if ( tick == 5 )
			{
				input.victims = { 1, 1 };
			}
			if ( tick == 10 )
			{
				input.fall = true;
				input.victims = { 1 };
			}
			input.possess = tick == 15;
			if ( tick == 25 )
			{
				input.fall = false;
				input.victims = { 1 };
			}
			server.Update( now );
			now += 1.0 / 60.0;
			CHECK( server.Tick() == tick + 1 );
			trace.push_back( PresentedScores( server.Sim(), server.Schema(), server.Results() ) );
		}
		CHECK( input.seen == 4 && trace[14].player0 == 2 && trace[14].player1 == -1 && trace.back().round == 2 );
		CHECK( server.GetStats().operationFallbacks == 0 );
	}
	CHECK( traces[1] == traces[2] && traces[1] == traces[3] && traces[1] == traces[4] );
	for ( size_t i = 0; i < traces[0].size(); ++i )
	{
		if ( i == 15 && traces[0][i].player0 == INT32_MIN )
		{
			// The legacy mod copies the score on the following tick. Compare
			// every other field even while that one binding is absent.
			auto expected = traces[1][i];
			CHECK( expected.player0 == 2 );
			expected.player0 = INT32_MIN;
			CHECK( traces[0][i] == expected );
			std::printf( "    legacy score unbound on possession tick, all table modes retained 2\n" );
		}
		else
		{
			CHECK( traces[0][i] == traces[1][i] );
		}
	}
}

void TestDeathmatchResults()
{
	CheckScoreTimeline();
	std::vector<MatchScores> legacy;
	for ( bool inputs : { false, true } )
	{
		for ( auto mode : { ScoreMode::Legacy, ScoreMode::Results, ScoreMode::Shared, ScoreMode::Atomic, ScoreMode::Single } )
		{
			std::vector<MatchScores> observed;
			CheckDeathmatchScores( inputs && mode != ScoreMode::Legacy, mode, inputs, &observed );
			if ( legacy.empty() )
			{
				legacy = observed;
			}
			CHECK( observed.size() == 10 && observed == legacy );
		}
	}
	for ( bool immediate : { false, true } )
	{
		for ( bool fall : { false, true } )
		{
			MatchScores result{};
			CheckDeathmatchDeparture( false, immediate, fall, result, ScoreMode::Results );
			MatchScores shared{};
			CheckDeathmatchDeparture( false, immediate, fall, shared, ScoreMode::Shared );
			MatchScores atomic{};
			CheckDeathmatchDeparture( false, immediate, fall, atomic, ScoreMode::Atomic );
			MatchScores single{};
			CheckDeathmatchDeparture( false, immediate, fall, single, ScoreMode::Single );
			CHECK( shared == result && atomic == result && single == result );
		}
	}
}

void TestDeathmatchShadow()
{
	CheckDeathmatchScores( true );
	for ( bool immediate : { false, true } )
	{
		for ( bool fall : { false, true } )
		{
			MatchScores before{}, after{};
			CheckDeathmatchDeparture( false, immediate, fall, before );
			CheckDeathmatchDeparture( true, immediate, fall, after );
			CHECK( before == after );
			std::printf( "    %s slot reuse on a pending %s: replacement score %d, team score %d\n",
						 immediate ? "same-tick" : "delayed", fall ? "fall" : "kill", after.player0, after.team1 );
		}
	}
	std::vector<ScoreTraffic> control, shadow;
	CheckDeathmatchTraffic( false, control, 48354 );
	CheckDeathmatchTraffic( true, shadow, 48354 );
	CHECK( control.size() == 5 && control == shadow );
}

// Real combat writes the two counters one tick before Deathmatch scores.
// A two-victim change, a self-kill and a quiet repair must all preserve
// grouped public values independently of raw simulation timing.
void CheckDeathmatchAtomic( ScoreMode mode, bool inputs, bool distance )
{
	class Damage final : public mods::ServerMod
	{
	public:
		const char* Name() const override { return "test_damage"; }
		void Declare( mods::Declarations& d ) override { damage = d.Event( "combat.damage" ); }
		void Tick( mods::Context& ctx ) override
		{
			for ( auto victim : victims )
			{
				ctx.Emit( damage, ctx.PlayerNetId( 0 ), ctx.PlayerNetId( victim ), 200 );
			}
			victims.clear();
		}
		mods::EventHandle damage;
		std::vector<PlayerSlot> victims;
	};

	using Counts = std::array<int32_t, 5>; // attacker score, kills, deaths, then two victims' deaths
	auto presented = []( Simulation& sim, const ModSchema& schema, const IntegerResults& results ) {
		present::PresentationFrame frame;
		present::CaptureFrame( sim, frame, &results );
		auto field = [&]( PlayerSlot slot, const char* name ) {
			for ( const auto& entity : frame.entities )
			{
				if ( entity.netId == sim.PlayerNetId( slot ) && entity.hasBoard )
				{
					return entity.board.values[schema.FindField( name )->slot];
				}
			}
			return int32_t( -999 );
		};
		return Counts{ field( 0, "deathmatch.score" ), field( 0, "combat.kills" ), field( 0, "combat.deaths" ),
					   field( 1, "combat.deaths" ), field( 2, "combat.deaths" ) };
	};
	const Counts before{}, pair{ 2, 2, 0, 1, 1 }, penalty{ 1, 2, 1, 1, 1 };
	const auto path = std::filesystem::temp_directory_path() / "cb_atomic.cbr";
	std::vector<Counts> history;
	size_t start = 0;
	{
		auto driver = std::make_unique<Damage>();
		auto& input = *driver;
		std::vector<std::unique_ptr<mods::ServerMod>> extra;
		extra.push_back( std::move( driver ) );
		Harness h( 48364, path.string(), {}, { { ScoreOption( mode ), "1" }, { "deathmatch.score_shared", "1" } },
				   [&]( ServerOptions& o ) {
					   o.netModel = inputs ? net::NetModel::Inputs : net::NetModel::Hybrid;
					   o.statesByDistance = distance;
				   }, std::move( extra ) );
		h.stepSeconds = 1.0 / 120.0;
		h.AddNetSim( 48365, {} );
		auto join = [&] {
			h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };
			return h.WaitFor( 4.0, [&] { return h.bots.back().client->State() == ClientState::Playing; } );
		};
		auto read = [&]( GameClient& c ) { return presented( *c.Sim(), c.Schema(), c.Results() ); };
		auto synced = [&]( Counts expected ) {
			for ( auto& b : h.bots )
			{
				if ( b.client->Results().Rows() != h.server.Results().Rows() || read( *b.client ) != expected )
				{
					return false;
				}
			}
			return true;
		};
		CHECK( join() && join() && join() && h.WaitFor( 3.0, [&] { return synced( before ); } ) );
		const auto& schema = h.server.Schema();
		auto& sim = h.server.Sim();
		const auto kills = schema.FindField( "combat.kills" )->slot;
		bool masked = false;
		start = sim.Tick();
		h.server.SetTickObserver( [&] {
			const Counts visible = presented( sim, schema, h.server.Results() );
			masked |= sim.BoardValue( sim.PlayerNetId( 0 ), kills ) == 2 && visible == before;
			history.push_back( visible );
		} );
		auto change = [&]( Counts from, Counts to ) {
			bool split = false;
			h.RunUntil( h.Now() + 0.6, [&]( double ) {
				for ( auto& bot : h.bots )
				{
					const auto value = read( *bot.client );
					split |= value != from && value != to;
				}
			} );
			return !split && synced( to );
		};
		input.victims = { 1, 2 };
		CHECK( change( before, pair ) && masked );
		CHECK( join() && h.WaitFor( 3.0, [&] { return synced( pair ); } ) );
		// Join with nonzero combat stats. Inspect the unprojected boards of
		// the owner, the victims and a late spectator as well as the HUD.
		const auto deaths = schema.FindField( "combat.deaths" )->slot;
		auto raw = [&]( const Simulation& world, int k, int d ) {
			return world.BoardValue( world.PlayerNetId( 0 ), kills ) == k &&
				   world.BoardValue( world.PlayerNetId( 1 ), deaths ) == d &&
				   world.BoardValue( world.PlayerNetId( 2 ), deaths ) == d;
		};
		CHECK( raw( sim, 2, 1 ) );
		if ( mode == ScoreMode::Single && !inputs && distance )
		{
			// Directly check the welcome image too. A subsequent state could
			// otherwise hide a duplicate sent only during the handshake.
			const std::array<uint16_t, 2> fields{ kills, deaths };
			IntegerResults stale;
			CHECK( stale.Apply( { { 0, kills, 1, sim.PlayerNetId( 1 ), 2 } }, schema ) );
			const auto hash = sim.ComputeHash();
			for ( bool portable : { false, true } )
			{
				auto image = [&]( HybridBoardFilter filter ) {
					std::vector<uint8_t> bytes;
					if ( portable )
					{
						sim.SavePortable( bytes, filter );
						// Compare only the entity data, before the two physics archives.
						uint32_t length = 0;
						std::memcpy( &length, bytes.data(), sizeof( length ) );
						bytes.resize( sizeof( length ) + length );
					}
					else
					{
						sim.SaveState( bytes, true, 0, filter );
					}
					return bytes;
				};
				const auto full = image( {} );
				CHECK( full == image( { fields, &stale } ) );
				const auto filtered = image( { fields, &h.server.Results() } );
				CHECK( full.size() == filtered.size() );
				int changes = 0;
				for ( size_t i = 0; i < full.size(); ++i )
				{
					if ( full[i] != filtered[i] )
					{
						CHECK( !filtered[i] && ( full[i] == 1 || full[i] == 2 ) );
						++changes;
					}
				}
				CHECK( changes == 3 );
			}
			CHECK( hash == sim.ComputeHash() );
		}
		const bool suppressed = mode == ScoreMode::Single && !inputs;
		for ( const auto& bot : h.bots )
		{
			CHECK( raw( *bot.client->Sim(), suppressed ? 0 : 2, suppressed ? 0 : 1 ) );
		}
		input.victims = { 0 };
		CHECK( change( pair, penalty ) );
		auto& client = *h.bots.front().client;
		auto wrong = client.Results().Rows();
		for ( auto& row : wrong )
		{
			if ( row.player == 0 || row.player == 2 )
			{
				row.value = 777;
			}
		}
		CHECK( const_cast<IntegerResults&>( client.Results() ).Apply( wrong, schema ) );
		const Counts corrupt{ 777, 777, 777, 1, 777 };
		CHECK( read( client ) == corrupt );
		bool split = false;
		h.RunUntil( h.Now() + 2.5, [&]( double ) {
			const auto value = read( client );
			split |= value != corrupt && value != penalty;
		} );
		CHECK( !split && synced( penalty ) && client.GetStats().resultOperations == 0 );
		CHECK( raw( sim, 2, 1 ) && sim.BoardValue( sim.PlayerNetId( 0 ), deaths ) == 1 );
		for ( const auto& bot : h.bots )
		{
			const auto& world = *bot.client->Sim();
			CHECK( raw( world, suppressed ? 0 : 2, suppressed ? 0 : 1 ) );
			CHECK( world.BoardValue( world.PlayerNetId( 0 ), deaths ) == ( suppressed ? 0 : 1 ) );
			CHECK( !bot.client->GetStats().desyncs );
		}
		CHECK( client.GetStats().resultRepairs == 1 && client.GetStats().resultMismatches == 1 );
		CHECK( h.server.GetStats().resultBaselinesSent == 1 && h.server.GetStats().snapshotsSent == 4 );
		h.server.SetTickObserver( {} );
	}
	ReplayPlayer player;
	std::string error;
	CHECK( player.Open( path.string(), error ) );
	std::filesystem::remove( path );
	CHECK( start + history.size() == player.Reader().Frames().size() );
	for ( size_t i = 0; i < history.size(); ++i )
	{
		CHECK( history[i] == before || history[i] == pair || history[i] == penalty );
		player.SeekTo( uint32_t( start + i + 1 ) );
		CHECK( presented( player.Sim(), player.Reader().Schema(), player.Results() ) == history[i] );
	}
	CHECK( player.ChecksumFailures() == 0 );
	CHECK( player.Sim().BoardValue( player.Sim().PlayerNetId( 0 ), player.Reader().Schema().FindField( "combat.kills" )->slot ) == 2 );
}

void TestDeathmatchAtomic()
{
	mods::Declarations d;
	d.BeginMod( "test" );
	const auto field = d.Field( "public", BoardType::Int, BoardScope::Entity, true );
	d.PreferIntegerResult( field );
	d.PreferIntegerResult( field );
	CHECK( d.ResultFields().size() == 1 && d.Errors().empty() );
	d.PreferIntegerResult( d.Field( "private", BoardType::Int, BoardScope::Private ) );
	d.PreferIntegerResult( d.Field( "owner", BoardType::Int ) );
	d.PreferIntegerResult( d.Field( "global", BoardType::Int, BoardScope::Global ) );
	d.PreferIntegerResult( d.Field( "float", BoardType::Float, BoardScope::Entity, true ) );
	CHECK( d.ResultFields().size() == 1 && d.Errors().size() == 4 );
	CheckDeathmatchAtomic( ScoreMode::Atomic, false, true );
	CheckDeathmatchAtomic( ScoreMode::Single, false, true );
	CheckDeathmatchAtomic( ScoreMode::Single, false, false );
	CheckDeathmatchAtomic( ScoreMode::Single, true, false );
}

void TestDeathmatch()
{
	Harness h( 47799, {}, {}, { { "deathmatch.kills", "2" }, { "deathmatch.pause_seconds", "2" } } );
	const ModSchema& schema = h.server.Schema();
	CHECK( schema.FindField( "deathmatch.score" ) != nullptr );
	ActionBits fire = kKeyUse;
	ActionBits pistol = kKeySlot1;

	// The same duel as mods_session: slot 0 shoots slot 1, which stands still.
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.cameraPitch = kAimAtChest;
		in.actions = pistol;
		if ( tick > 90 && ( tick % 20 ) < 3 )
		{
			in.actions |= fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };

	Simulation& server = h.server.Sim();
	const BoardField* phase = schema.FindField( "deathmatch.phase" );
	const BoardField* round = schema.FindField( "deathmatch.round" );
	const BoardField* winner = schema.FindField( "deathmatch.winner" );
	// How the round ended is a number; the words for it are the look's.
	const BoardField* ending = schema.FindField( "deathmatch.ending" );
	CHECK( ending != nullptr );
	int32_t endingSeen = 0;
	bool sawIntermission = false;
	bool frozenInIntermission = true;
	uint32_t winnerSeen = 0;
	h.RunUntil( 16.0, [&]( double ) {
		if ( server.GlobalBoardValue( phase->slot ) == 1 )
		{
			sawIntermission = true;
			winnerSeen = uint32_t( server.GlobalBoardValue( winner->slot ) );
			endingSeen = server.GlobalBoardValue( ending->slot );
			for ( int s = 0; s < 2; ++s )
			{
				const Character* c = server.PlayerCharacter( PlayerSlot( s ) );
				frozenInIntermission &= c == nullptr || c->frozen == 1;
			}
		}
	} );
	h.Report();
	std::printf( "    round %d, phase %d, winner seen %u (shooter %u)\n", server.GlobalBoardValue( round->slot ),
				 server.GlobalBoardValue( phase->slot ), winnerSeen, server.PlayerNetId( 0 ) );
	CHECK( sawIntermission );
	CHECK( frozenInIntermission );
	CHECK( winnerSeen == server.PlayerNetId( 0 ) );
	CHECK( endingSeen == 2 ); // flawless: the other one never scored
	CHECK( server.GlobalBoardValue( round->slot ) >= 2 );
	for ( Bot& b : h.bots )
	{
		int compared = 0;
		CHECK( h.CompareWithServer( b, compared ) == 0 );
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

void TestSelectiveRepair()
{
	using namespace net;
	ModSchema schema;
	schema.fields = { { "score", BoardType::Int, BoardScope::Entity, 0, true } };
	std::vector<IntegerResult> rows;
	for ( PlayerSlot player = 0; player < 32; ++player )
	{
		rows.push_back( { player, 0, 1, uint32_t( player + 1 ), player } );
	}
	rows[1].value = INT32_MIN;
	IntegerResults server, client;
	CHECK( server.Apply( rows, schema ) );
	auto bad = rows;
	bad[1].value = INT32_MAX;
	bad[30].value = -900;
	CHECK( client.Apply( bad, schema ) );
	MsgResultRequest request{ 60, SummarizeResults( client, client.Digest( 60 ) ) };
	std::vector<uint8_t> bytes;
	Encode( request, bytes );
	MsgResultRequest decoded;
	auto read = [&] {
		ByteReader r( bytes.data(), bytes.size() );
		return ReadType( r ) == MsgType::ResultRequest && Decode( r, decoded );
	};
	CHECK( bytes.size() == 47 && read() );
	MsgResultPatch patch;
	CHECK( MakeResultPatch( decoded, server, patch ) );
	CHECK( patch.rows == std::vector<IntegerResult>( { rows[1], rows[30] } ) && server.Rows() == rows );
	bytes.pop_back();
	CHECK( !read() );
	Encode( MsgResultRequest{ 60 }, bytes );
	CHECK( read() && bytes.size() == 5 && !decoded.hints.count );
	Encode( patch, bytes );
	MsgResultPatch got;
	auto readPatch = [&] {
		ByteReader r( bytes.data(), bytes.size() );
		return ReadType( r ) == MsgType::ResultPatch && Decode( r, got );
	};
	CHECK( bytes.size() == 39 && readPatch() && got.rows == patch.rows );
	bytes.push_back( 0 );
	CHECK( !readPatch() );
	bytes.resize( bytes.size() - 2 );
	CHECK( !readPatch() );
	ResultRepair pending;
	pending.BeginSelective( 60, client, server.Digest( 60 ) );
	CHECK( !pending.Receive( { 59, patch.rows }, schema, client ) );
	CHECK( !pending.Receive( { 60, { rows[1] } }, schema, client ) );
	CHECK( !pending.Receive( { 60, { rows[1], bad[30] } }, schema, client ) && client.Rows() == bad );
	// The correction must preserve a later replacement and operation.
	const IntegerResult replacement{ 1, 0, 2, 100, 0 };
	const std::vector<IntegerOperation> ops{ { IntegerOperation::Add, 0, 30, 1, 10 } };
	CHECK( client.Apply( { replacement }, schema, ops ) && !pending.Advance( 61, { replacement }, client, ops ) );
	CHECK( pending.Receive( patch, schema, client ) && !pending.Receive( patch, schema, client ) );
	CHECK( client.Rows()[1] == replacement && client.Rows()[30].value == 40 );

	// A missing binding, a different generation, multiple differences in
	// the same group, or a forged summary must never produce a partial fix.
	auto ambiguous = [&]( const std::vector<IntegerResult>& wrong ) {
		IntegerResults view;
		return view.Apply( wrong, schema ) &&
			   !MakeResultPatch( { 60, SummarizeResults( view, view.Digest( 60 ) ) }, server, patch );
	};
	bad = rows;
	bad[2].value++;
	bad[6].value++;
	CHECK( ambiguous( bad ) ); // their average position appears to implicate row 4
	bad = rows;
	bad[2].generation++;
	bad[3].value--;
	CHECK( ambiguous( bad ) );
	bad.pop_back();
	CHECK( ambiguous( bad ) );
	auto forged = request;
	forged.hints.groups[0].weighted = INT64_MIN;
	CHECK( !MakeResultPatch( forged, server, patch ) );
	forged = request;
	forged.hints.groups[1].sum = INT64_MAX;
	CHECK( !MakeResultPatch( forged, server, patch ) );
	Encode( MsgResultPatch{ 60, rows }, bytes );
	CHECK( !readPatch() ); // more rows than the hint limit
	request.hints.count = uint16_t( kMaxIntegerResults + 1 );
	Encode( request, bytes );
	CHECK( !read() );
}

void TestResultRepair()
{
	using namespace net;
	ModSchema schema;
	schema.fields = { { "public", BoardType::Int, BoardScope::Entity, 0, true },
					  { "team", BoardType::Int, BoardScope::Global, 0 } };
	const IntegerResult player{ 0, 0, 1, 40, 3 }, team{ kNoPlayer, 0, 0, 0, -2 };
	IntegerResults server, client;
	CHECK( server.Apply( { player, team }, schema ) );
	CHECK( client.Apply( { { 0, 0, 1, 40, 9 }, team }, schema ) );
	const MsgResultBaseline repair{ 60, 65, server.Digest( 65 ), server.Rows() };
	CHECK( client.Digest( 65 ) != repair.digest && server.Digest( 64 ) != repair.digest );

	std::vector<uint8_t> bytes;
	Encode( repair, bytes );
	MsgResultBaseline got;
	auto read = [&] {
		ByteReader r( bytes.data(), bytes.size() );
		return ReadType( r ) == MsgType::ResultBaseline && Decode( r, got );
	};
	CHECK( read() && got.rows == repair.rows && got.tick == 65 && got.checkpoint == 60 && got.digest == repair.digest );
	bytes.pop_back();
	CHECK( !read() );

	ResultRepair pending;
	pending.Begin( 60 );
	const auto before = client.Rows();
	auto corrupt = repair;
	corrupt.rows.front().value = 54;
	CHECK( !pending.Receive( corrupt, 65, schema, client ) && client.Rows() == before );
	auto stale = repair;
	stale.checkpoint = 59;
	CHECK( !pending.Receive( stale, 65, schema, client ) && client.Rows() == before );
	// A reliable reply can get ahead of a frame hole.
	CHECK( !pending.Receive( repair, 62, schema, client ) && client.Rows() == before );
	CHECK( !pending.Advance( 64, {}, client ) && client.Rows() == before );
	CHECK( pending.Advance( 65, {}, client ) && client.Rows() == server.Rows() );

	// A delayed reply must keep the newer team award and replacement.
	pending.Begin( 60 );
	client = {};
	CHECK( client.Apply( before, schema ) );
	const IntegerResult award{ kNoPlayer, 0, 0, 0, 6 }, leave{ 0, 0, 1, 0, 0 }, replacement{ 0, 0, 2, 51, 0 };
	auto advance = [&]( uint32_t tick, IntegerResult row ) {
		return client.Apply( { row }, schema ) && !pending.Advance( tick, { row }, client );
	};
	CHECK( advance( 65, team ) && advance( 66, award ) );
	CHECK( pending.Receive( repair, 66, schema, client ) );
	CHECK( client.Rows() == std::vector<IntegerResult>( { player, award } ) );
	CHECK( server.Apply( { award }, schema ) );
	const MsgResultBaseline later{ 120, 121, server.Digest( 121 ), server.Rows() };
	pending.Begin( 120 );
	CHECK( !pending.Receive( repair, 120, schema, client ) && pending.Checkpoint() == 120 );
	CHECK( advance( 122, leave ) && advance( 123, replacement ) );
	CHECK( pending.Receive( later, 123, schema, client ) );
	CHECK( client.Rows() == std::vector<IntegerResult>( { replacement, award } ) );
	CHECK( !pending.Receive( later, 123, schema, client ) );

	// Bound the temporary journal. After overflow an old response cannot
	// erase newer changes. The next checkpoint can start a clean repair.
	pending.Begin( 60 );
	for ( uint32_t i = 0; i <= 2 * kMaxIntegerResults; ++i )
	{
		CHECK( !pending.Advance( 61 + i, { award }, client ) );
	}
	CHECK( !pending.Checkpoint() && !pending.Receive( repair, 5000, schema, client ) );
	CHECK( client.Rows().front() == replacement );
	const IntegerResults empty;
	pending.Begin( 5040 );
	CHECK( pending.Receive( { 5040, 5040, empty.Digest( 5040 ), {} }, 5040, schema, client ) );
	CHECK( client.Rows().empty() );
}

void TestOperationFallback()
{
	class BadAdd final : public mods::ServerMod
	{
	public:
		const char* Name() const override { return "bad_add"; }
		void Declare( mods::Declarations& declare ) override
		{
			field = declare.Field( "bad_add.total", BoardType::Int, BoardScope::Global );
		}
		void Tick( mods::Context& ctx ) override
		{
			if ( ctx.Tick() == 0 )
			{
				ctx.PublishInteger( field, 10 );
			}
			if ( award )
			{
				ctx.PublishInteger( field, 17 );
				ctx.ShareIntegerAdd( field, 8 ); // Incorrect hint. Only 17 may reach the client.
				award = false;
			}
		}
		mods::FieldHandle field;
		bool award = false;
	};
	auto mod = std::make_unique<BadAdd>();
	auto& driver = *mod;
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::move( mod ) );
	Harness h( 48362, {}, {}, {}, []( ServerOptions& o ) { o.netModel = net::NetModel::Hybrid; }, std::move( extra ) );
	h.stepSeconds = 1.0 / 120.0;
	auto& client = *h.AddBot().client;
	auto value = [&]( int32_t expected ) {
		return h.WaitFor( 3.0, [&] {
			const auto& rows = client.Results().Rows();
			return rows.size() == 1 && rows.front().value == expected;
		} );
	};
	CHECK( value( 10 ) );
	driver.award = true;
	CHECK( value( 17 ) && h.server.GetStats().operationFallbacks == 1 );
	CHECK( !client.GetStats().resultOperations && !client.GetStats().resultRequests );
}

void TestIntegerOperations()
{
	using namespace net;
	using Op = IntegerOperation;
	ModSchema schema;
	schema.fields = { { "player", BoardType::Int, BoardScope::Entity, 0, true },
					  { "team", BoardType::Int, BoardScope::Global, 0 },
					  { "owner", BoardType::Int, BoardScope::Entity, 1 },
					  { "other", BoardType::Int, BoardScope::Entity, 2, true } };
	const IntegerResult player{ 0, 0, 2, 19, 14 }, other{ 0, 2, 2, 19, 8 }, team{ kNoPlayer, 0, 0, 0, -7 };
	const std::vector<IntegerResult> baseline{ player, other, team };
	IntegerResults table;
	CHECK( table.Apply( baseline, schema ) );
	const Op personal{ Op::Add, 0, 0, 2, 1 }, global{ Op::Add, 0, kNoPlayer, 0, 1 };
	const Op reset{ Op::ResetPlayers, 0 }, clear{ Op::ResetGlobal, 0 };
	// The post-change roster includes a replacement and excludes a leaver.
	IntegerResults group;
	CHECK( group.Apply( { player, other, { 1, 0, 1, 20, 22 }, { 2, 0, 1, 21, 4 }, team }, schema ) );
	const Op all{ Op::AddPlayers, 0, kNoPlayer, 0, 10 };
	CHECK( group.Apply( { { 1, 0, 1, 0, 0 }, { 2, 0, 2, 22, 0 } }, schema, { all } ) );
	CHECK( group.Rows().size() == 4 && group.Rows()[0].value == 24 && group.Rows()[1] == other &&
		   group.Rows()[2].value == 10 && group.Rows()[3] == team );
	const auto beforeGroup = group.Rows();
	CHECK( !group.Apply( {}, schema, { { Op::AddPlayers, 1, kNoPlayer, 0, 1 } } ) );
	CHECK( !group.Apply( {}, schema, { { Op::AddPlayers, 0, kNoPlayer, 0, INT32_MAX } } ) );
	CHECK( group.Rows() == beforeGroup );

	// A v66 replay may carry the personal change but cannot contain a group award.
	const auto path = std::filesystem::temp_directory_path() / "cb_net_test_group.cbr";
	std::vector<uint8_t> mapBytes, schemaBytes;
	SerializeMap( GetLevelLayout(), mapBytes );
	EncodeSchema( schema, schemaBytes );
	ReplayWriter writer;
	CHECK( writer.Open( path.string(), 0, {}, mapBytes, schemaBytes ) );
	InputFrame first, second;
	first.results = baseline;
	first.operations = { personal };
	second.tick = 1;
	second.operations = { all };
	writer.AddFrame( first );
	writer.AddFrame( second );
	writer.Close();
	ReplayReader reader;
	std::string error;
	CHECK( reader.Open( path.string(), error ) && !reader.Truncated() );
	CHECK( reader.Frames().size() == 2 && reader.Frames()[1] == second );
	{
		std::fstream file( path, std::ios::binary | std::ios::in | std::ios::out );
		const uint32_t previousVersion = 66;
		file.seekp( sizeof( uint32_t ) );
		file.write( reinterpret_cast<const char*>( &previousVersion ), sizeof( previousVersion ) );
		CHECK( file.good() );
	}
	CHECK( reader.Open( path.string(), error ) && reader.Truncated() && reader.Frames().size() == 1 );
	std::filesystem::remove( path );

	for ( const auto& invalid : std::vector<Op>{ { Op::Add, 0, 0, 1, 3 }, { Op::Add, 0, 9, 1, 1 },
											   { Op::Add, 0, 0, 2, INT32_MAX }, { Op::ResetPlayers, 1 },
											   { Op::ResetGlobal, 0, 0, 2 }, { Op::Add, 1, 0, 2, 5 } } )
	{
		CHECK( !table.Apply( {}, schema, { global, invalid } ) && table.Rows() == baseline );
	}
	CHECK( !table.Apply( {}, schema, std::vector<Op>( kMaxIntegerOperations + 1, personal ) ) );
	CHECK( table.Apply( {}, schema, { personal, reset, personal, global, clear } ) );
	CHECK( table.Rows()[0].value == 1 && table.Rows()[1] == other && table.Rows()[2].value == 0 );
	CHECK( table.Apply( { { 0, 0, 3, 33, 0 } }, schema, { { Op::Add, 0, 0, 3, -4 } } ) );
	CHECK( table.Rows()[0].value == -4 && !table.Apply( {}, schema, { personal } ) );

	// A late baseline already includes the operation at its own tick.
	// Reapply only the subsequent signed change, exactly once.
	ResultRepair repair;
	repair.Begin( 60 );
	IntegerResults authority;
	CHECK( authority.Apply( baseline, schema ) );
	const MsgResultBaseline message{ 60, 62, authority.Digest( 62 ), baseline };
	CHECK( !repair.Advance( 62, {}, table, { personal } ) );
	CHECK( !repair.Advance( 63, {}, table, { personal, global } ) );
	CHECK( repair.Receive( message, 63, schema, table ) );
	CHECK( table.Rows()[0].value == 15 && table.Rows()[2].value == -6 );
	CHECK( !repair.Receive( message, 63, schema, table ) && table.Rows()[0].value == 15 );

	FrameCodec encoder, decoder;
	InputFrame frame, out;
	std::vector<uint8_t> bytes;
	auto read = [&] {
		ByteReader r( bytes.data(), bytes.size() );
		return ReadType( r ) == MsgType::Frame && decoder.Decode( r, out ) && r.AtEnd();
	};
	encoder.Encode( frame, bytes );
	const size_t empty = bytes.size();
	frame.operations = { personal, global };
	encoder.Encode( frame, bytes );
	CHECK( read() && out == frame && bytes.size() == empty + 10 );
	bytes.pop_back();
	CHECK( !read() );
	frame.results = baseline;
	frame.resultDigest = 17;
	frame.operations = { reset, clear, { Op::Add, 0, 0, UINT32_MAX, INT32_MIN }, { Op::AddPlayers, 0, kNoPlayer, 0, 10 } };
	encoder.Encode( frame, bytes );
	CHECK( read() && out == frame );
	frame = {};
	encoder.Encode( frame, bytes );
	CHECK( read() && out == frame );
	frame.operations = { { Op::Add, 0, 0, 0, 1 } };
	encoder.Encode( frame, bytes );
	CHECK( !read() );
	frame.operations.assign( kMaxIntegerOperations + 1, global );
	encoder.Encode( frame, bytes );
	CHECK( !read() );
}

void TestIntegerResults()
{
	using namespace net;
	ModSchema schema;
	schema.fields = { { "public", BoardType::Int, BoardScope::Entity, 0, true },
					  { "team", BoardType::Int, BoardScope::Global, 0 },
					  { "owner", BoardType::Int, BoardScope::Entity, 1 },
					  { "secret", BoardType::Int, BoardScope::Private, 2 },
					  { "float", BoardType::Float, BoardScope::Global, 1 } };
	const IntegerResult player{ 0, 0, 2, 42, -3 }, team{ kNoPlayer, 0, 0, 0, 10 };
	const std::vector<IntegerResult> baseline{ player, team };
	IntegerResults table;
	CHECK( table.Apply( baseline, schema ) );
	for ( const IntegerResult& bad : std::vector<IntegerResult>{
			  { 0, 0, 1, 41, 77 }, { 0, 0, 1, 0, 0 }, { 0, 0, 2, 0, 8 }, { 1, 1, 2, 9, 3 },
			  { 1, 2, 2, 9, 3 }, { kNoPlayer, 1, 0, 0, 1 }, { kNoPlayer, 0, 0, 7, 2 } } )
	{
		CHECK( !table.Apply( { bad }, schema ) && table.Rows() == baseline );
	}
	CHECK( !table.Apply( { { 0, 0, 2, 42, 22 }, { 1, 1, 2, 9, 3 } }, schema ) && table.Rows() == baseline );
	CHECK( table.Apply( { { 0, 0, 2, 0, 0 } }, schema ) && table.Rows().size() == 1 && table.Rows()[0] == team );
	CHECK( table.Apply( { { 0, 0, 3, 77, 0 } }, schema ) && table.Rows()[0].value == 0 );

	// A changed player and team append 26 bytes. Reusing a frame must
	// discard the last batch, and a short tail cannot be read as a full one.
	FrameCodec enc, dec;
	InputFrame frame, decoded;
	std::vector<uint8_t> bytes;
	auto readFrame = [&] {
		ByteReader r( bytes.data(), bytes.size() );
		return ReadType( r ) == MsgType::Frame && dec.Decode( r, decoded );
	};
	enc.Encode( frame, bytes );
	const auto baseSize = bytes.size();
	frame.results = baseline;
	enc.Encode( frame, bytes );
	CHECK( readFrame() && decoded.results == baseline && bytes.size() == baseSize + 26 );
	bytes.pop_back();
	CHECK( !readFrame() );
	frame.results.clear();
	enc.Encode( frame, bytes );
	CHECK( readFrame() && decoded.results.empty() && bytes.size() == baseSize );
	frame.resultDigest = table.Digest( 60 );
	enc.Encode( frame, bytes );
	CHECK( readFrame() && decoded.resultDigest == frame.resultDigest && bytes.size() == baseSize + 8 );
	bytes.pop_back();
	CHECK( !readFrame() );
	frame.resultDigest = 0;
	enc.Encode( frame, bytes );
	CHECK( readFrame() && !decoded.resultDigest );

	MsgWelcome welcome, got;
	auto read = [&] {
		ByteReader r( bytes.data(), bytes.size() );
		return ReadType( r ) == MsgType::Welcome && Decode( r, got );
	};
	Encode( welcome, bytes );
	const auto empty = bytes.size();
	welcome.results = baseline;
	Encode( welcome, bytes );
	CHECK( read() && got.results == baseline && bytes.size() == empty + 26 );
	bytes.pop_back();
	CHECK( !read() );
	for ( const auto& invalid : std::vector<std::vector<IntegerResult>>{
			  { player, player }, { team, player }, { { 0, 0, 2, 0, 0 } }, { { 0, 0, 0, 42, 1 } } } )
	{
		welcome.results = invalid;
		Encode( welcome, bytes );
		CHECK( !read() );
	}
	welcome.results.clear();
	for ( PlayerSlot slot = 0; slot < kMaxPlayers; ++slot )
	{
		welcome.results.push_back( { slot, 0, 1, uint32_t( slot ) + 1, slot } );
	}
	for ( uint16_t field = 0; field < 4; ++field )
	{
		welcome.results.push_back( { kNoPlayer, field, 0, 0, 0 } );
	}
	Encode( welcome, bytes );
	CHECK( read() && got.results == welcome.results && bytes.size() == empty + 16402 );
	// A three-column public list must fit the entire supported roster.
	welcome.results.clear();
	for ( PlayerSlot slot = 0; slot < kMaxPlayers; ++slot )
	{
		for ( uint16_t field = 0; field < 3; ++field )
		{
			welcome.results.push_back( { slot, field, 1, uint32_t( slot ) + 1, slot } );
		}
	}
	for ( uint16_t field = 0; field < 4; ++field )
	{
		welcome.results.push_back( { kNoPlayer, field, 0, 0, 0 } );
	}
	Encode( welcome, bytes );
	CHECK( read() && got.results == welcome.results && bytes.size() == empty + 49138 );
	// Two legal-sized batches can also cross the *view* limit in a
	// recording. Re-labelling that recording as v67 must fail at tick 1.
	ModSchema wide;
	for ( uint16_t field = 0; field < 3; ++field )
	{
		wide.fields.push_back( { "counter" + std::to_string( field ), BoardType::Int, BoardScope::Entity, field, true } );
	}
	std::vector<uint8_t> mapBytes, schemaBytes;
	SerializeMap( GetLevelLayout(), mapBytes );
	EncodeSchema( wide, schemaBytes );
	const auto path = std::filesystem::temp_directory_path() / "cb_net_test_wide.cbr";
	ReplayWriter writer;
	CHECK( writer.Open( path.string(), 0, {}, mapBytes, schemaBytes ) );
	InputFrame first, second;
	auto split = welcome.results.begin() + 2048;
	first.results.assign( welcome.results.begin(), split );
	second.tick = 1;
	second.results.assign( split, welcome.results.end() - 4 );
	writer.AddFrame( first );
	writer.AddFrame( second );
	writer.Close();
	ReplayReader reader;
	std::string error;
	CHECK( reader.Open( path.string(), error ) && !reader.Truncated() && reader.Frames().size() == 2 );
	{
		std::fstream file( path, std::ios::binary | std::ios::in | std::ios::out );
		const uint32_t oldVersion = 67;
		file.seekp( sizeof( uint32_t ) );
		file.write( reinterpret_cast<const char*>( &oldVersion ), sizeof( oldVersion ) );
		CHECK( file.good() );
	}
	CHECK( reader.Open( path.string(), error ) && reader.Truncated() && reader.Frames().size() == 1 );
	std::filesystem::remove( path );
	welcome.results.resize( kMaxIntegerResults + 1 );
	Encode( welcome, bytes );
	CHECK( !read() );
	welcome.results.clear();
	Encode( welcome, bytes );
	CHECK( read() && got.results.empty() && bytes.size() == empty );
}

void TestProtocol()
{
	using namespace net;

	// The mod schema survives the trip, and a client refuses one that points outside the board or
	// the action bits, so presentation can index with what it read.
	{
		ModSchema schema;
		schema.mods = { "pistol" };
		schema.fields.push_back( { "gun.ammo", BoardType::Int, BoardScope::Entity, 3 } );
		schema.fields.push_back( { "round.time", BoardType::Float, BoardScope::Global, 0 } );
		schema.events = { "item.use", "combat.killed" };
		schema.actions.push_back( { "fire", 0, "MouseLeft" } );
		schema.packages.push_back( { "pistol", std::string( 64, 'a' ) } );
		schema.characters.front().graph = std::string( 70000, 'g' ); // longer than any name: its own length prefix
		std::vector<uint8_t> bytes;
		EncodeSchema( schema, bytes );
		ModSchema back;
		CHECK( DecodeSchema( bytes.data(), bytes.size(), back ) );
		CHECK( back == schema );
		CHECK( back.ActionMask( "fire" ) == 1 );
		CHECK( back.FindEvent( "combat.killed" ) == 1 );

		ModSchema bad = schema;
		bad.fields[0].slot = uint16_t( kFieldLimit );
		EncodeSchema( bad, bytes );
		CHECK( DecodeSchema( bytes.data(), bytes.size(), back ) == false );
		bytes.resize( bytes.size() - 1 );
		CHECK( DecodeSchema( bytes.data(), bytes.size(), back ) == false );

		// An item hash has to be a real SHA-256.
		bad = schema;
		bad.packages[0].sha256 = "not-a-hash";
		EncodeSchema( bad, bytes );
		CHECK( DecodeSchema( bytes.data(), bytes.size(), back ) == false );

		// An empty schema (a server without mods) is valid.
		CHECK( DecodeSchema( nullptr, 0, back ) && back.fields.empty() );

		// The config carries how players move; one outside a parameter's range is refused.
		{
			MsgWelcome welcome;
			welcome.config.move.values[int( MoveParam::WalkSpeed )] = 4.5f;
			welcome.config.move.values[int( MoveParam::MaxFall )] = 30.0f;
			std::vector<uint8_t> packet;
			Encode( welcome, packet );
			MsgWelcome got;
			ByteReader r( packet.data(), packet.size() );
			CHECK( ReadType( r ) == MsgType::Welcome );
			CHECK( Decode( r, got ) && got.config == welcome.config );
			// Its world and its schema go deflated: the same read back, an empty one too; one
			// cut short, or one that says it inflates to more than it can, refused.
			CHECK( got.image.empty() && got.schema.empty() );
			MsgWelcome full = welcome;
			full.schema.assign( 5000, 7 );
			for ( uint32_t i = 0; i < 40000; ++i )
			{
				full.image.push_back( uint8_t( ( i * i ) >> 7 ) );
			}
			std::vector<uint8_t> deflated;
			Encode( full, deflated );
			ByteReader rf( deflated.data(), deflated.size() );
			CHECK( ReadType( rf ) == MsgType::Welcome && Decode( rf, got ) && got.image == full.image && got.schema == full.schema );
			ByteReader cut( deflated.data(), deflated.size() - 2000 );
			CHECK( ReadType( cut ) == MsgType::Welcome && Decode( cut, got ) == false );
			const size_t imageAt = packet.size() - ( 2 * 8 + 2 ); // (two empty ones, each two sizes; the model, the states' pace)
			std::vector<uint8_t> bomb = packet;
			bomb[imageAt + 3] = 0x03; // (48 MB of it, from nothing)
			ByteReader rb( bomb.data(), bomb.size() );
			CHECK( ReadType( rb ) == MsgType::Welcome && Decode( rb, got ) == false );
			welcome.config.move.values[int( MoveParam::Gravity )] = -1.0f;
			Encode( welcome, packet );
			ByteReader r2( packet.data(), packet.size() );
			CHECK( ReadType( r2 ) == MsgType::Welcome );
			CHECK( Decode( r2, got ) == false );
		}

		// Non-finite commands never leave the server.
		SimCommand c;
		c.type = CommandType::Impulse;
		CHECK( IsSendableCommand( c ) );
		c.b.y = std::numeric_limits<float>::infinity();
		CHECK( IsSendableCommand( c ) == false );
	}

	// Frame delta codec round trip, with every input field and every kind of command.
	FrameCodec enc, dec;
	uint64_t rng = 5;
	for ( uint32_t t = 0; t < 500; ++t )
	{
		InputFrame f;
		f.tick = t;
		if ( ( NextRandom( rng ) % 20 ) == 0 )
		{
			f.events.push_back( { PlayerEventType::Join, PlayerSlot( NextRandom( rng ) % kMaxPlayers ) } );
		}
		for ( int i = 0; i < 8; ++i )
		{
			f.inputs[i] = enc.Previous()[i];
			if ( ( NextRandom( rng ) % 4 ) == 0 )
			{
				f.inputs[i].moveForward = int8_t( NextRandom( rng ) % 255 - 127 );
				f.inputs[i].cameraYaw = uint16_t( NextRandom( rng ) );
				f.inputs[i].cameraPitch = int16_t( int( NextRandom( rng ) % 32000 ) - 16000 );
				f.inputs[i].actions = uint16_t( NextRandom( rng ) );
			}
		}
		uint64_t kinds = NextRandom( rng ) % 4;
		for ( uint64_t k = 0; k < kinds; ++k )
		{
			SimCommand c;
			c.type = CommandType( 1 + NextRandom( rng ) % kLastCommandType );
			c.mode = uint8_t( NextRandom( rng ) % 3 );
			c.index = uint16_t( NextRandom( rng ) % 5 );
			c.target = ( NextRandom( rng ) & 1 ) ? SlotTarget( 3 ) : uint32_t( NextRandom( rng ) % 1000 );
			c.value = int32_t( NextRandom( rng ) % 7 ) - 3;
			c.a = { RandomRange( rng, -5.0f, 5.0f ), 0.0f, -0.0f };
			if ( NextRandom( rng ) & 1 )
			{
				c.b = { 1.0f, 2.0f, 3.0f };
			}
			f.commands.push_back( c );
		}
		std::vector<uint8_t> bytes;
		enc.Encode( f, bytes );
		ByteReader r( bytes.data(), bytes.size() );
		CHECK( ReadType( r ) == MsgType::Frame );
		InputFrame out;
		CHECK( dec.Decode( r, out ) );
		CHECK( out == f );
		CHECK( r.AtEnd() );
	}

	// A full server (M252): every slot joining in one tick (a server's fake players all do), the
	// highest slot's input changed, and every player's name. Until the count was a varint, more
	// than 255 joins in a frame lost the rest of it, and more than 255 names most of them.
	{
		InputFrame f;
		f.tick = 7;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			f.events.push_back( { PlayerEventType::Join, PlayerSlot( i ) } );
		}
		f.inputs[kMaxPlayers - 1].moveForward = 90;
		SimCommand c;
		c.type = CommandType::Spawn;
		c.target = SlotTarget( PlayerSlot( kMaxPlayers - 1 ) );
		f.commands.push_back( c );
		FrameCodec full, back;
		std::vector<uint8_t> bytes;
		full.Encode( f, bytes );
		ByteReader r( bytes.data(), bytes.size() );
		CHECK( ReadType( r ) == MsgType::Frame );
		InputFrame out;
		CHECK( back.Decode( r, out ) && r.AtEnd() );
		CHECK( out == f );

		MsgPlayerNames names;
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			names.names.push_back( { PlayerSlot( i ), "player " + std::to_string( i ) } );
		}
		Encode( names, bytes );
		ByteReader rn( bytes.data(), bytes.size() );
		CHECK( ReadType( rn ) == MsgType::PlayerNames );
		MsgPlayerNames got;
		CHECK( Decode( rn, got ) && rn.AtEnd() );
		CHECK( got.names == names.names && got.whole );
		// Only what changed (M255): a new name, and a slot left ("").
		MsgPlayerNames change;
		change.whole = false;
		change.names = { { PlayerSlot( 700 ), "late" }, { PlayerSlot( 3 ), "" } };
		Encode( change, bytes );
		ByteReader rc( bytes.data(), bytes.size() );
		CHECK( ReadType( rc ) == MsgType::PlayerNames );
		CHECK( Decode( rc, got ) && rc.AtEnd() && got.whole == false && got.names == change.names );
	}

	// Puppets (M253): every change of one comes back exactly, against another or none; one that
	// moved a little and turned costs a few bytes.
	{
		uint64_t prng = 11;
		auto random = [&]( uint32_t n ) { return uint32_t( NextRandom( prng ) % n ); };
		const uint32_t tick = 90000;
		auto make = [&]( Puppet base ) {
			Puppet p = base;
			if ( random( 2 ) )
			{
				p.x += int32_t( random( 400 ) ) - 200;
				p.z += int32_t( random( 400 ) ) - 200;
			}
			if ( random( 4 ) == 0 )
			{
				p.y = int32_t( random( 1u << 30 ) ) - ( 1 << 29 );
			}
			p.facing = random( 2 ) ? uint16_t( random( 65536 ) ) : p.facing;
			p.aimYaw = random( 2 ) ? int8_t( random( 256 ) ) : p.aimYaw;
			p.aimPitch = random( 2 ) ? int8_t( random( 256 ) ) : p.aimPitch;
			p.flags = random( 3 ) == 0 ? uint8_t( random( 128 ) ) : p.flags;
			p.slot = random( 8 ) == 0 ? PlayerSlot( random( kMaxPlayers + 1 ) ) : p.slot;
			p.lastJumpTick = random( 4 ) == 0 ? tick - 1 - random( 5000 ) : p.lastJumpTick;
			p.airSince = random( 4 ) == 0 ? ( random( 2 ) ? 0 : tick - 1 - random( 300 ) ) : p.airSince;
			p.stepCount += random( 3 );
			if ( random( 6 ) == 0 )
			{
				p.motionsOn = MotionsOn{};
				for ( uint32_t n = random( kMotionsOnShown + 1 ), k = 0; k < n; ++k )
				{
					p.motionsOn.Add( uint16_t( random( 65536 ) ) );
				}
			}
			p.layerCount = random( 5 ) == 0 ? uint8_t( random( kPuppetLayers + 1 ) ) : p.layerCount;
			for ( size_t l = 0; l < kPuppetLayers; ++l )
			{
				if ( l >= p.layerCount )
				{
					p.stances[l] = 0;
					p.layers[l] = PuppetLayer{};
					continue;
				}
				p.stances[l] = random( 6 ) == 0 ? uint8_t( random( 256 ) ) : p.stances[l];
				if ( random( 4 ) == 0 )
				{
					p.layers[l] = { uint8_t( random( 2 ) ? random( 64 ) : 0xFF ), uint8_t( random( 64 ) ), uint8_t( random( 256 ) ),
									uint8_t( random( 4 ) ), random( 3 ) == 0 ? 0u : tick - 1 - random( 20000 ) };
				}
			}
			// What it carries (M260): kinds, and which are in use.
			if ( random( 5 ) == 0 )
			{
				p.kindCount = uint8_t( random( kPuppetKinds + 1 ) );
				for ( size_t k = 0; k < kPuppetKinds; ++k )
				{
					p.kinds[k] = k < p.kindCount ? uint16_t( random( 300 ) ) : uint16_t( 0 );
				}
				p.kindsInUse = uint16_t( random( 65536 ) );
			}
			return p;
		};
		Puppet was;
		uint32_t roundTrips = 0;
		for ( int i = 0; i < 2000; ++i )
		{
			const Puppet now = make( was );
			const bool against = random( 5 ) != 0;
			std::vector<uint8_t> bytes;
			EncodePuppet( now, against ? &was : nullptr, tick, bytes );
			ByteReader r( bytes.data(), bytes.size() );
			Puppet back;
			roundTrips += DecodePuppet( r, against ? &was : nullptr, tick, back ) && r.AtEnd() && back == now ? 1 : 0;
			was = now;
		}
		CHECK( roundTrips == 2000 );
		// Walking (20 cm a state) and turning a little: the place's axes and their changes, the facing.
		Puppet a;
		a.x = 5000;
		a.z = -7000;
		a.facing = 1000;
		Puppet b = a;
		b.x += 51;
		b.z -= 12;
		b.facing += 300;
		std::vector<uint8_t> bytes;
		EncodePuppet( b, &a, tick, bytes );
		std::printf( "    a puppet that walked and turned: %zu bytes (a change of nothing: ", bytes.size() );
		CHECK( bytes.size() <= 6 );
		bytes.clear();
		EncodePuppet( b, &b, tick, bytes );
		std::printf( "%zu)\n", bytes.size() );
		CHECK( bytes.size() == 1 );
	}

	// A client's inputs: each as few bytes as it needs, whichever of its 64 actions are held.
	{
		MsgInput sent;
		sent.newestTick = 90;
		sent.sequence = 201;
		sent.ackTick = 80;
		sent.stateAck = 78;
		for ( int i = 0; i < 6; ++i )
		{
			PlayerInput in;
			in.seenBack = 7; // (M261: the same in every one, so only the first says it)
			in.moveForward = int8_t( 20 * i );
			in.cameraYaw = uint16_t( 1000 * i );
			in.cameraPitch = int16_t( -300 * i );
			in.buttons = uint8_t( i & 3 );
			in.intent = uint8_t( i % 3 );
			in.intentSeq = uint8_t( i );
			in.actions = i == 0 ? 0 : i == 1 ? 1 : i == 2 ? ActionBits( 1 ) << 9 : i == 3 ? ActionBits( 1 ) << 40 : i == 4 ? ~ActionBits( 0 ) : 3;
			// The wheel and the mouse, while an ability takes them: in the fourth only.
			in.wheel = i == 3 ? int8_t( -2 ) : int8_t( 0 );
			in.pointerX = i == 3 ? int16_t( 1200 ) : int16_t( 0 );
			in.pointerY = i == 3 ? int16_t( -40 ) : int16_t( 0 );
			sent.inputs.push_back( in );
		}
		std::vector<uint8_t> bytes;
		Encode( sent, bytes );
		ByteReader r( bytes.data(), bytes.size() );
		CHECK( ReadType( r ) == MsgType::Input );
		MsgInput got;
		CHECK( Decode( r, got ) && r.AtEnd() );
		CHECK( got.inputs == sent.inputs && got.newestTick == 90 && got.sequence == 201 && got.ackTick == 80 && got.stateAck == 78 );
		std::printf( "    six inputs, their actions from none to all 64: %zu bytes\n", bytes.size() );
		// 8 of header (the newest tick, the sequence, the acknowledgements a byte each behind it, the
		// count), 13 an input, and 0 + 1 + 2 + 6 + 8 + 1 bytes of actions; 2 of slot keys and 1 of how
		// far back the player saw in the first (the later ones say only what changed); the wheel and the
		// mouse, 5 bytes, in the first (all of it is written) and where they change (the fourth, the fifth).
		CHECK( bytes.size() == 1 + 8 + 6 * 13 + 18 + 2 + 1 + 3 * 5 );
		// No state yet, and an acknowledgement past the newest input (a client just welcomed).
		MsgInput none;
		none.newestTick = 5;
		none.ackTick = 9;
		none.stateAck = 0;
		none.inputs.resize( 1 );
		bytes.clear();
		Encode( none, bytes );
		ByteReader r2( bytes.data(), bytes.size() );
		MsgInput back;
		CHECK( ReadType( r2 ) == MsgType::Input && Decode( r2, back ) && back.ackTick == 9 && back.stateAck == 0 && back.newestTick == 5 );
		// The server's count of a client's input packets lost, and the repeats it sizes.
		MsgInputLoss loss;
		loss.perMille = 120;
		bytes.clear();
		Encode( loss, bytes );
		ByteReader r3( bytes.data(), bytes.size() );
		MsgInputLoss lossBack;
		CHECK( ReadType( r3 ) == MsgType::InputLoss && Decode( r3, lossBack ) && lossBack.perMille == 120 );
		const uint32_t repeats[] = { InputRepeats( 0, 12 ), InputRepeats( 20, 12 ), InputRepeats( 50, 12 ), InputRepeats( 120, 12 ),
									 InputRepeats( 300, 12 ), InputRepeats( 900, 12 ) };
		std::printf( "    each input in so many packets: %u at no loss, %u at 2%%, %u at 5%%, %u at 12%%, %u at 30%%, %u at 90%%\n", repeats[0],
					 repeats[1], repeats[2], repeats[3], repeats[4], repeats[5] );
		CHECK( repeats[0] == 4 && repeats[1] == 4 && repeats[2] == 5 && repeats[3] == 7 && repeats[4] == 12 && repeats[5] == 12 );
	}

	// The hybrid's frames (M248): without the inputs, with physics events of every kind, pushers'
	// places (as changes since the frame before, or whole) and the physics checksum.
	{
		std::vector<InputFrame> sent( 3 );
		for ( uint32_t i = 0; i < 3; ++i )
		{
			InputFrame& f = sent[i];
			f.tick = 500 + i;
			f.inputs[2].moveForward = 50; // (not sent: decoded as the base's)
			SimCommand c;
			c.type = CommandType::Spawn;
			c.a = { 1.0f, 2.0f, 3.0f };
			f.commands.push_back( c );
			for ( uint8_t type = 0; type <= uint8_t( PhysicsEventType::Spawn ); ++type )
			{
				PhysicsEvent e;
				e.type = PhysicsEventType( type );
				e.phase = uint8_t( type % 3 );
				e.after = uint16_t( type );
				e.mode = 2;
				e.kind = uint16_t( 300 + type );
				e.slot = 4;
				e.count = 7;
				e.netId = 0x10000020u + type;
				e.owner = type % 2 ? 0x10000001u : 0;
				e.ticks = 600;
				e.made = type == uint8_t( PhysicsEventType::Ragdoll ) ? 77 : 0;
				e.at = { -1.5f, 2.25f, 3.0f };
				e.vector = { 0.0f, -0.0f, 9.5f };
				e.hitAt = { 4.0f, 0.0f, 0.0f };
				e.turn[0] = 0.5f;
				e.turn[3] = 0.5f;
				e.yaw = -1.25f;
				e.mass = 80.0f;
				if ( type == uint8_t( PhysicsEventType::IntoWorld ) )
				{
					e.board = { 1, -2, 3 };
				}
				if ( type == uint8_t( PhysicsEventType::Enter ) )
				{
					e.body = { 9, 8, 7, 6 };
				}
				if ( type == uint8_t( PhysicsEventType::Spawn ) )
				{
					e.command = c;
				}
				f.physics.push_back( e );
			}
			// Two that walk, one that jumps far (whole again), and one that joins on the last.
			f.pushers.push_back( { 0x10000001u, int32_t( 1000 + 20 * i ), 512, -3000, 400, 900 } );
			f.pushers.push_back( { 0x10000003u, -70000, int32_t( i == 1 ? 900000 : 1024 ), 5, 400, 900 } );
			if ( i == 2 )
			{
				f.pushers.push_back( { 0x10000009u, 1, 2, 3, 350, 800 } );
			}
		}
		const InputFrame* frames[] = { &sent[0], &sent[1], &sent[2] };
		const uint64_t sums[] = { 0x1234567890abcdefull, 0, 42 };
		std::vector<uint8_t> bytes;
		EncodeFrameBatch( {}, frames, 3, bytes, false, sums );
		ByteReader r( bytes.data(), bytes.size() );
		uint32_t first = 0, count = 0;
		std::vector<InputFrame> got;
		std::vector<uint64_t> gotSums;
		CHECK( ReadType( r ) == MsgType::FrameBatch && ReadFrameBatchHeader( r, first, count ) && first == 500 && count == 3 );
		CHECK( ReadFrameBatchBody( r, {}, first, count, got, &gotSums ) && r.AtEnd() );
		for ( uint32_t i = 0; i < 3 && got.size() == 3; ++i )
		{
			CHECK( got[i].physics == sent[i].physics );
			CHECK( got[i].pushers == sent[i].pushers );
			CHECK( got[i].commands.size() == 1 && got[i].commands[0].type == CommandType::Spawn );
			CHECK( got[i].inputs[2].moveForward == 0 );
			CHECK( gotSums[i] == sums[i] );
		}
		std::printf( "    three hybrid frames, nine physics events and two or three pushers each: %zu bytes\n", bytes.size() );
		// A batch with any one byte wrong is read or refused, never read through a missing base (a
		// pusher's short change with no place before it once was).
		uint32_t refused = 0, read = 0;
		for ( size_t at = 3; at < bytes.size(); ++at )
		{
			for ( uint8_t flip : { uint8_t( 0x01 ), uint8_t( 0x02 ), uint8_t( 0x80 ), uint8_t( 0xFF ) } )
			{
				std::vector<uint8_t> bad = bytes;
				bad[at] ^= flip;
				ByteReader br( bad.data(), bad.size() );
				uint32_t f0 = 0, n = 0;
				std::vector<InputFrame> back;
				std::vector<uint64_t> backSums;
				const bool ok = ReadType( br ) == MsgType::FrameBatch && ReadFrameBatchHeader( br, f0, n ) && n <= 64 &&
								ReadFrameBatchBody( br, {}, f0, n, back, &backSums );
				( ok ? read : refused ) += 1;
			}
		}
		std::printf( "    the batch with one byte wrong, %u ways: %u read, %u refused\n", read + refused, read, refused );
		CHECK( refused > 0 );
	}

	// Frame batches: a chain from any starting tick decodes back to the same frames.
	{
		std::vector<InputFrame> history( 40 );
		InputArray running{};
		for ( uint32_t t = 0; t < history.size(); ++t )
		{
			history[t].tick = t;
			running[t % 8].moveForward = int8_t( t );
			// Actions anywhere in the word: the first bit, the forty-first, the last.
			running[t % 5].actions = t % 3 == 0 ? ActionBits( 1 ) : t % 3 == 1 ? ( ActionBits( 1 ) << 40 ) | 2 : ActionBits( 1 ) << 63;
			running[( t * 3 ) % 64].cameraYaw = uint16_t( t * 977 );
			history[t].inputs = running;
			if ( t % 7 == 0 )
			{
				history[t].events.push_back( { PlayerEventType::Leave, PlayerSlot( t % 64 ) } );
			}
		}
		for ( uint32_t first : { 0u, 1u, 17u, 39u } )
		{
			std::vector<const InputFrame*> ptrs;
			for ( uint32_t t = first; t < history.size(); ++t )
			{
				ptrs.push_back( &history[t] );
			}
			InputArray base = first > 0 ? history[first - 1].inputs : InputArray{};
			std::vector<uint8_t> bytes;
			EncodeFrameBatch( base, ptrs.data(), ptrs.size(), bytes );
			ByteReader r( bytes.data(), bytes.size() );
			CHECK( ReadType( r ) == MsgType::FrameBatch );
			uint32_t firstTick, count;
			CHECK( ReadFrameBatchHeader( r, firstTick, count ) );
			CHECK( firstTick == first && count == ptrs.size() );
			std::vector<InputFrame> decoded;
			CHECK( ReadFrameBatchBody( r, base, firstTick, count, decoded ) );
			CHECK( r.AtEnd() );
			for ( uint32_t i = 0; i < count; ++i )
			{
				CHECK( decoded[i] == history[first + i] );
			}
			// A wrong base must not silently produce the right frames.
			if ( first > 0 )
			{
				InputArray wrong{};
				wrong[5].moveRight = 99;
				ByteReader r2( bytes.data(), bytes.size() );
				ReadType( r2 );
				ReadFrameBatchHeader( r2, firstTick, count );
				std::vector<InputFrame> bad;
				ReadFrameBatchBody( r2, wrong, firstTick, count, bad );
				CHECK( bad.empty() || !( bad[0] == history[first] ) || history[first].inputs[5] == wrong[5] );
			}
		}
	}

	// Garbage must never crash or be accepted as a welcome with an absurd blob.
	std::vector<uint8_t> junk;
	for ( int i = 0; i < 20000; ++i )
	{
		junk.resize( NextRandom( rng ) % 64 );
		for ( auto& b : junk )
		{
			b = uint8_t( NextRandom( rng ) );
		}
		ByteReader r( junk.data(), junk.size() );
		auto type = ReadType( r );
		if ( !type )
		{
			continue;
		}
		MsgWelcome w;
		MsgInput in;
		MsgHello hello;
		FrameCodec fc;
		InputFrame f;
		switch ( *type )
		{
			case MsgType::Welcome:
				Decode( r, w );
				break;
			case MsgType::Map:
			{
				MsgMap level;
				Decode( r, level );
				break;
			}
			case MsgType::Input:
				Decode( r, in );
				break;
			case MsgType::Hello:
				Decode( r, hello );
				break;
			case MsgType::Frame:
				fc.Decode( r, f );
				break;
			case MsgType::FrameBatch:
			{
				uint32_t firstTick, count;
				std::vector<InputFrame> frames;
				if ( ReadFrameBatchHeader( r, firstTick, count ) )
				{
					ReadFrameBatchBody( r, InputArray{}, firstTick, count, frames );
				}
				break;
			}
			default:
				break;
		}
	}
}

// Swinging the bat must not depend on what the legs do: standing, walking or sprinting, a press of
// fire starts a swing, the swing's animation plays on the upper body, and its strike marker comes.
void TestSprintSwing()
{
	// The mannequin, so the strike comes from the swing animation's marker, and the bat's carry pack.
	const std::string root = CB_SOURCE_DIR;
	std::shared_ptr<const CharacterAsset> mannequin;
	Harness h( 47840, {}, {}, {}, [&]( ServerOptions& options ) {
		std::string error, warnings;
		mannequin = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
		options.character = mannequin;
		options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
			return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
		};
	} );
	CHECK( mannequin != nullptr );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits bat = kKeySlot2;
	int swingEvent = schema.FindEvent( "melee.swing" );
	int strikeEvent = schema.FindEvent( "melee.strike" );
	CHECK( fire != 0 && bat != 0 && swingEvent >= 0 && strikeEvent >= 0 );

	// Bat out, then swing every 1.25 s (a swing lasts 1.1 s, to its clip's melee.done marker):
	// standing (ticks 200..500), walking (500..800), sprinting (800..1100), in a circle so the walls
	// are never reached.
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = uint16_t( tick * 40 );
		if ( tick >= 100 && tick < 110 )
		{
			in.actions = bat;
		}
		if ( tick >= 500 )
		{
			in.moveForward = 127;
		}
		if ( tick >= 800 )
		{
			in.buttons = BtnSprint;
		}
		if ( tick >= 200 && ( tick % 75 ) < 3 )
		{
			in.actions = fire;
		}
		return in;
	};

	Simulation& server = h.server.Sim();
	int swings[3] = {};
	int strikes[3] = {};
	uint32_t seen = 0;
	bool sprinted = false;
	h.RunUntil( 19.5, [&]( double ) {
		const SimGlobals& g = server.Globals();
		if ( const Character* c = server.PlayerCharacter( h.bots[0].client->Slot() ) )
		{
			sprinted |= c->sprinting != 0 && b3Length( c->velocity ) > 5.0f;
		}
		for ( ; seen < g.modEventCount; ++seen )
		{
			if ( g.modEventCount - seen > kModEventHistory )
			{
				continue;
			}
			const ModEventRecord& e = g.modEvents[seen % kModEventHistory];
			int phase = e.tick < 500 ? 0 : e.tick < 800 ? 1 : 2;
			swings[phase] += int( e.type ) == swingEvent ? 1 : 0;
			strikes[phase] += int( e.type ) == strikeEvent ? 1 : 0;
		}
	} );
	h.Report();
	std::printf( "    swings / strikes: standing %d / %d, walking %d / %d, sprinting %d / %d\n", swings[0], strikes[0], swings[1], strikes[1],
				 swings[2], strikes[2] );
	CHECK( sprinted );
	for ( int phase = 0; phase < 3; ++phase )
	{
		CHECK( swings[phase] >= 4 );
		CHECK( strikes[phase] >= swings[phase] - 1 ); // the last swing's strike may be still to come
	}
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// A stat a view source published, or `fallback` when it has none of that name and type.
template <typename T>
T StatOf( const present::ViewFrame& frame, const char* name, T fallback )
{
	for ( const present::ViewStat& stat : frame.stats )
	{
		if ( stat.name == name )
		{
			if ( const T* value = std::get_if<T>( &stat.value ) )
			{
				return *value;
			}
		}
	}
	return fallback;
}

// Takes frames from a source until `done( frame )` or `seconds` have passed. True when done.
bool TakeUntil( present::ViewSource& source, present::ViewFrame& frame, double seconds,
				const std::function<bool( const present::ViewFrame& )>& done, const std::function<void()>& meanwhile = {} )
{
	auto start = Clock::now();
	while ( std::chrono::duration<double>( Clock::now() - start ).count() < seconds )
	{
		if ( meanwhile )
		{
			meanwhile();
		}
		if ( source.Take( frame ) && done( frame ) )
		{
			return true;
		}
		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
	}
	return false;
}

// A joining client scans the live simulation's two Box3D slots while it rolls back.
// Keep the scan and restore unordered so ThreadSanitizer can catch a write to inUse.
void TestWorldRestore()
{
	SimConfig config;
	config.slots = 1;
	Simulation sim( config, LevelLayout{} );
	InputFrame frame;
	frame.events.push_back( { PlayerEventType::Join, 0 } );
	sim.Step( frame );
	Snapshot saved;
	sim.Save( saved );
	frame = {};
	frame.tick = saved.tick;
	sim.Step( frame );
	const uint64_t expected = sim.ComputeHash();

	std::latch start( 2 );
	std::thread joining( [&] {
		start.arrive_and_wait();
		for ( int i = 0; i < 8; ++i )
		{
			Simulation other( config, LevelLayout{} );
		}
	} );
	start.arrive_and_wait();
	for ( int i = 0; i < 32; ++i )
	{
		sim.Load( saved );
		CHECK( sim.ComputeHash() == saved.hash );
		sim.Step( frame );
		CHECK( sim.ComputeHash() == expected );
	}
	joining.join();
	sim.Load( saved );
	Snapshot restored;
	sim.Save( restored );
	CHECK( restored.physics == saved.physics );
}

// The viewer protocol (present/view.h): a viewer is handed the same frames by a live connection
// and by the recording of that session, and tells neither apart.
void TestViewSources()
{
	std::filesystem::path replayPath = std::filesystem::temp_directory_path() / "cinderbox_view_test.cbr";
	ActionBits spawn = 0;
	{
		Harness h( 17830, replayPath.string() );
		spawn = h.server.Schema().ActionMask( "spawn_prop" );
		CHECK( spawn != 0 );

		// The first to join, so the recording's slot 0: it throws a prop now and then.
		ClientOptions options;
		options.port = h.clientPort;
		options.verbose = false;
		options.logName = "view";
		options.playerName = "Viewer";
		LiveSource live( options );
		CHECK( live.TakesInput() );

		present::ViewFrame frame;
		auto serve = [&h]() { h.RunUntil( h.Now() + 0.002 ); };
		CHECK( TakeUntil( live, frame, 10.0, []( const present::ViewFrame& f ) { return f.state == "playing" && f.hasWorld && f.frame.localNetId != 0; }, serve ) );
		CHECK( frame.rate == 1.0f );
		CHECK( frame.mapHash != 0 );
		CHECK( frame.schemaGeneration != 0 );
		CHECK( frame.schema.ActionMask( "spawn_prop" ) == spawn );
		CHECK( frame.names[0] == "Viewer" );
		CHECK( frame.localPressed == 0 ); // a source the viewer feeds reports no presses
		h.AddBot();

		// It plays on: ticks advance, serials only grow, and its input reaches the world (a prop appears).
		uint32_t firstTick = frame.frame.tick;
		uint64_t lastSerial = frame.serial;
		size_t entitiesBefore = frame.frame.entities.size();
		bool serialsGrow = true;
		bool propSeen = false;
		auto start = Clock::now();
		while ( std::chrono::duration<double>( Clock::now() - start ).count() < 3.0 )
		{
			serve();
			double t = std::chrono::duration<double>( Clock::now() - start ).count();
			PlayerInput in;
			in.moveForward = 100;
			in.actions = std::fmod( t, 1.0 ) < 0.2 ? spawn : uint16_t( 0 );
			live.SetInput( in );
			if ( live.Take( frame ) )
			{
				serialsGrow &= frame.serial > lastSerial;
				lastSerial = frame.serial;
				propSeen |= frame.frame.entities.size() > entitiesBefore + 1; // the bot, and a prop
			}
		}
		CHECK( serialsGrow );
		CHECK( propSeen );
		CHECK( frame.frame.tick > firstTick + 100 );
		CHECK( frame.frame.hasInputs );
		CHECK( StatOf<int64_t>( frame, "desyncs", -1 ) == 0 );
		CHECK( StatOf<int64_t>( frame, "checksums_verified", 0 ) > 0 );
		CHECK( StatOf<bool>( frame, "fp_environment_ok", false ) );
		std::printf( "    live: tick %u, %zu entities, rtt %lld ms\n", frame.frame.tick, frame.frame.entities.size(),
					 (long long)StatOf<int64_t>( frame, "rtt_ms", -1 ) );
	}

	// A file that is not there: rejected, with a reason.
	{
		ReplaySource missing( ( std::filesystem::temp_directory_path() / "cinderbox_no_such_file.cbr" ).string() );
		present::ViewFrame frame;
		CHECK( TakeUntil( missing, frame, 5.0, []( const present::ViewFrame& f ) { return f.state == "rejected"; } ) );
		CHECK( StatOf<std::string>( frame, "reject_reason", "" ).empty() == false );
		CHECK( frame.hasWorld == false );
	}

	// The recording of that session, through the same interface.
	ReplaySource replay( replayPath.string() );
	CHECK( replay.TakesInput() == false );
	present::ViewFrame frame;
	CHECK( TakeUntil( replay, frame, 10.0, []( const present::ViewFrame& f ) { return f.hasWorld && f.frame.localNetId != 0; } ) );
	CHECK( frame.state == "playing" );
	CHECK( frame.mapHash != 0 );
	CHECK( frame.schema.ActionMask( "spawn_prop" ) == spawn );
	CHECK( StatOf<bool>( frame, "build_matches", false ) );
	CHECK( StatOf<int64_t>( frame, "replay_follow", -1 ) == 0 ); // the first player there is
	double length = StatOf<double>( frame, "replay_length_seconds", 0.0 );
	CHECK( length > 2.0 );

	// To the end at 16x: every recorded checksum holds, and the followed player's presses come along.
	replay.Control( "speed", 16.0 );
	uint16_t pressed = 0;
	CHECK( TakeUntil( replay, frame, 20.0, [&pressed]( const present::ViewFrame& f ) {
		pressed |= f.localPressed;
		return StatOf<bool>( f, "replay_ended", false );
	} ) );
	CHECK( frame.rate == 0.0f );
	CHECK( ( pressed & spawn ) != 0 );
	CHECK( StatOf<int64_t>( frame, "desyncs", -1 ) == 0 );
	CHECK( StatOf<int64_t>( frame, "checksums_verified", 0 ) > 0 );
	uint32_t endTick = frame.frame.tick;
	uint64_t endGeneration = frame.frame.resetGeneration;

	// Back to one second in, paused: the world jumps (a new generation) and stays where it is.
	replay.Control( "pause", 1.0 );
	replay.Control( "seek", 1.0 );
	CHECK( TakeUntil( replay, frame, 10.0, [endGeneration]( const present::ViewFrame& f ) { return f.frame.resetGeneration != endGeneration; } ) );
	uint32_t soughtTick = frame.frame.tick;
	CHECK( soughtTick > 0 && soughtTick < endTick );
	CHECK( StatOf<bool>( frame, "replay_paused", false ) );
	std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
	replay.Take( frame );
	CHECK( frame.frame.tick == soughtTick );

	// One tick on, still paused; then nobody followed: no local player.
	replay.Control( "step", 1.0 );
	CHECK( TakeUntil( replay, frame, 5.0, [soughtTick]( const present::ViewFrame& f ) { return f.frame.tick == soughtTick + 1; } ) );
	replay.Control( "follow", -1.0 );
	CHECK( TakeUntil( replay, frame, 5.0, []( const present::ViewFrame& f ) { return f.frame.localNetId == 0; } ) );
	CHECK( StatOf<int64_t>( frame, "replay_follow", 0 ) == -1 );
	std::printf( "    replay: %.1f s, end tick %u, %lld checksums verified\n", length, endTick,
				 (long long)StatOf<int64_t>( frame, "checksums_verified", 0 ) );
	std::error_code ignored;
	std::filesystem::remove( replayPath, ignored );
}

// Private fields: the "secret" mod gives each player a number that only that player is sent. Every
// client has its own and exactly what the server keeps for it; the simulation has none of it (it
// is not a board value, and nobody desyncs over it); and a slot that is given up starts empty.
void TestPrivateFields()
{
	Harness h( 47813, {}, {}, { { "secret.numbers", "1" } } );
	const ModSchema& schema = h.server.Schema();
	const BoardField* field = schema.FindField( "secret.number" );
	CHECK( field != nullptr && field->scope == BoardScope::Private );
	if ( field == nullptr )
	{
		return;
	}
	for ( int i = 0; i < 4; ++i )
	{
		h.AddBot();
	}
	h.RunUntil( 3.0 );
	h.Report();

	bool allDiffer = true;
	for ( size_t i = 0; i < h.bots.size(); ++i )
	{
		GameClient& client = *h.bots[i].client;
		CHECK( client.State() == ClientState::Playing );
		int32_t mine = client.Privates().values[field->slot];
		int32_t kept = h.server.Privates( client.Slot() ).values[field->slot];
		std::printf( "    slot %u was told %d (the server keeps %d)\n", unsigned( client.Slot() ), mine, kept );
		CHECK( mine >= 1 && mine <= 99 );
		CHECK( mine == kept );
		// Nothing else arrived with it: every other private slot is empty (but the shop's coins,
		// which are the player's own too).
		const BoardField* coins = schema.FindField( "shop.coins" );
		for ( size_t s = 0; s < client.Privates().values.size(); ++s )
		{
			CHECK( s == field->slot || ( coins != nullptr && s == coins->slot ) || client.Privates().values[s] == 0 );
		}
		for ( size_t j = 0; j < h.bots.size(); ++j )
		{
			allDiffer &= j == i || h.bots[j].client->Privates().values[field->slot] != mine;
		}
		// It is not in the simulation, so it cannot desync anyone and no other client holds it.
		CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
	}
	std::printf( "    four numbers, all different: %d (they are random, 1 to 99)\n", int( allDiffer ) );
}

// Asking a server what it is before joining (ServerQuery, a menu's): its map, how many play, the
// packages it needs, and whether this game could join; the asker never becomes a player.
// Nobody at the address: told so once the wait is over.
void TestServerInfo()
{
	const std::string sha( 64, 'a' );
	Harness h( 47898, {}, {}, {}, [&]( ServerOptions& options ) { options.packages = { { "chat", sha }, { "gun", sha } }; } );
	h.AddBot();
	h.RunUntil( 2.0 );
	ServerQuery query;
	CHECK( query.Start( "127.0.0.1", 47898, h.Now() ) );
	h.RunUntil( h.Now() + 3.0, [&]( double now ) { query.Update( now ); } );
	CHECK( query.Done() && query.Ok() );
	const net::MsgInfo& info = query.Info();
	std::printf( "    answered: map \"%s\", %u of %u players, %zu items, compatible %d\n", info.map.c_str(), unsigned( info.players ),
				 unsigned( info.maxPlayers ), info.packages.size(), int( query.Compatible() ) );
	CHECK( info.map.empty() == false && info.players == 1 && info.maxPlayers == kMaxPlayers );
	CHECK( info.packages.size() == 2 && info.packages[0].mod == "chat" && info.packages[0].sha256 == sha );
	CHECK( query.Compatible() );
	h.RunUntil( h.Now() + 1.0 );
	CHECK( h.server.GetStats().infoRequests == 1 && h.server.GetStats().joins == 1 );
	CHECK( h.bots[0].client->Names()[1].empty() ); // nobody else is in the game

	ServerQuery nobody;
	nobody.Start( "127.0.0.1", 47899, h.Now() );
	double asked = h.Now();
	while ( nobody.Update( h.Now() ) == false && h.Now() - asked < 10.0 )
	{
		std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
	}
	std::printf( "    nobody there: \"%s\" after %.1f s\n", nobody.Error().c_str(), h.Now() - asked );
	CHECK( nobody.Done() && nobody.Ok() == false && nobody.Error().rfind( "No answer", 0 ) == 0 );
}

// Typed text (the chat mod): a line one player types reaches everyone, with who said it; a channel
// no mod declared goes nowhere; a long line is cut; past the burst, only the sender is told to slow
// down. None of it touches the simulation.
void TestChat()
{
	using namespace net;
	CHECK( SanitizeText( "  hi\tthere \n", kMaxText ) == "hithere" );
	CHECK( SanitizeText( std::string( 300, 'x' ), kMaxText ).size() == kMaxText );
	Harness h( 47897, {}, {}, { { "chat.max_length", "20" }, { "chat.burst", "2" } } );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 2.0 );
	GameClient& a = *h.bots[0].client;
	GameClient& b = *h.bots[1].client;
	CHECK( a.State() == ClientState::Playing && b.State() == ClientState::Playing );
	a.SendText( "chat", "  hello everyone  " );
	a.SendText( "nowhere", "lost" );
	h.RunUntil( h.Now() + 1.0 );
	for ( GameClient* c : { &a, &b } )
	{
		CHECK( c->TextCount() == 1 );
		if ( c->Texts().empty() == false )
		{
			const MsgText& t = c->Texts().back();
			std::printf( "    slot %u heard [%s] %u: \"%s\"\n", unsigned( c->Slot() ), t.channel.c_str(), unsigned( t.from ), t.text.c_str() );
			CHECK( t.channel == "chat" && t.from == a.Slot() && t.text == "hello everyone" );
		}
	}
	// A long line, then one past the burst (2 lines): the first is cut to chat.max_length, the
	// second is not said, and only its sender hears why.
	a.SendText( "chat", std::string( 50, 'x' ) );
	h.RunUntil( h.Now() + 0.5 );
	a.SendText( "chat", "one too many" );
	h.RunUntil( h.Now() + 1.0 );
	CHECK( b.TextCount() == 2 && b.Texts().back().text == std::string( 20, 'x' ) );
	CHECK( a.TextCount() == 3 && a.Texts().back().from == kNoPlayer && a.Texts().back().text.rfind( "Slow down", 0 ) == 0 );
	std::printf( "    the sender was told: \"%s\"\n", a.Texts().empty() ? "" : a.Texts().back().text.c_str() );
	for ( GameClient* c : { &a, &b } )
	{
		CHECK( c->GetStats().desyncs == 0 && c->GetStats().checksumsVerified > 0 );
	}
}

// Joining over a bad link (75 ms and 2% lost each way): the world arrives before the frames kept for
// resending run out, so nobody is sent it twice (each time it took as long, and no join ever ended).
void TestJoining()
{
	Harness h( 47792, {}, std::string( CB_SOURCE_DIR ) + "/server_mods/test_ground/client/.cinderbox/maps/test_ground.cbmap" );
	net::NetSimConfig link;
	link.latencyMs = 75;
	link.jitterMs = 10;
	link.lossPercent = 2.0f;
	h.AddNetSim( 47793, link );
	for ( int i = 0; i < 4; ++i )
	{
		const double from = h.Now();
		h.AddBot();
		while ( h.bots.back().client->State() != ClientState::Playing && h.Now() - from < 20.0 )
		{
			h.RunUntil( h.Now() + 0.02 );
		}
		std::printf( "    joined in %.2f s\n", h.Now() - from );
	}
	h.RunUntil( h.Now() + 3.0 );
	h.Report();
	for ( Bot& bot : h.bots )
	{
		CHECK( bot.client->GetStats().welcomes == 1 );
		CHECK( bot.client->GetStats().desyncs == 0 && bot.client->GetStats().checksumsVerified > 0 );
	}
}

// A level of many megabytes (terrain and a mesh of small triangles), over 75 ms and 1% lost each way: it
// goes first, the player comes into the world when its game has it, and the world, sent then, is there
// before the frames after it run out. Nobody is sent the level twice: not for the world again, nor for
// coming back.
void TestBigMap()
{
	const char* big = std::getenv( "CB_BIG_MAP" ); // ("512 2049": the largest there may be)
	unsigned meshSide = 200, fieldSide = 769;
	if ( big != nullptr )
	{
		std::sscanf( big, "%u %u", &meshSide, &fieldSide );
	}
	const std::string path = ( std::filesystem::temp_directory_path() / "cinderbox_big_map_test.cbmap" ).string();
	{
		std::vector<uint8_t> bytes;
		std::string error;
		SerializeMap( test::BigMap( meshSide, fieldSide ), bytes );
		CHECK( WriteMapFile( path, bytes, error ) );
	}
	{
		Harness h( 47794, {}, path );
		net::NetSimConfig link;
		link.latencyMs = 75;
		link.jitterMs = 5;
		link.lossPercent = 1.0f;
		h.AddNetSim( 47795, link );
		uint64_t forLevel = 0;
		for ( int i = 0; i < 2; ++i )
		{
			const double from = h.Now();
			const uint64_t sent = h.server.GetStats().bytesSent;
			h.AddBot();
			h.RunUntil( h.Now() + 0.5 );
			// (Its level still on its way: nobody stands in the world for it.)
			const bool waits = h.bots.back().client->MapHash() == 0;
			CHECK( waits == false || h.server.Sim().PlayerNetId( PlayerSlot( i ) ) == 0 );
			while ( h.bots.back().client->State() != ClientState::Playing && h.Now() - from < 90.0 )
			{
				h.RunUntil( h.Now() + 0.05 );
			}
			forLevel = h.server.GetStats().bytesSent - sent;
			std::printf( "    joined in %.1f s (%.1f MB sent meanwhile)\n", h.Now() - from, double( forLevel ) / 1048576.0 );
			CHECK( h.bots.back().client->State() == ClientState::Playing );
		}
		h.RunUntil( h.Now() + 3.0 );
		// Comes back: the world again, not the level.
		const uint64_t sent = h.server.GetStats().bytesSent;
		const double from = h.Now();
		h.bots[1].client->DropConnectionHard();
		while ( h.Now() - from < 1.0 || ( h.bots[1].client->State() != ClientState::Playing && h.Now() - from < 30.0 ) )
		{
			h.RunUntil( h.Now() + 0.05 );
		}
		const uint64_t again = h.server.GetStats().bytesSent - sent;
		std::printf( "    came back in %.1f s (%.1f MB sent meanwhile)\n", h.Now() - from, double( again ) / 1048576.0 );
		CHECK( again < forLevel / 2 );
		h.RunUntil( h.Now() + 3.0 );
		h.Report();
		for ( Bot& bot : h.bots )
		{
			CHECK( bot.client->GetStats().desyncs == 0 && bot.client->GetStats().checksumsVerified > 0 );
		}
		CHECK( h.bots[0].client->GetStats().welcomes == 1 && h.bots[1].client->GetStats().welcomes == 2 );
	}
	std::filesystem::remove( path );
}

// A long run of bytes told by another (bytes_patch.h): whatever was put in, taken out or changed, and of
// nothing alike; a patch that is none refused. And small where little is new.
void TestBytesPatch()
{
	using net::ApplyPatch, net::MakePatch;
	uint64_t rng = 11;
	std::vector<uint8_t> from( 60000 );
	for ( uint8_t& b : from )
	{
		b = uint8_t( NextRandom( rng ) % 7 );
	}
	std::vector<uint8_t> made;
	for ( int round = 0; round < 300; ++round )
	{
		std::vector<uint8_t> to = round % 50 == 49 ? std::vector<uint8_t>() : from;
		for ( uint64_t n = NextRandom( rng ) % 6; n > 0; --n )
		{
			const size_t at = to.empty() ? 0 : size_t( NextRandom( rng ) % to.size() );
			const size_t count = std::min<size_t>( to.size() - at, size_t( NextRandom( rng ) % 900 ) );
			if ( NextRandom( rng ) & 1 )
			{
				to.erase( to.begin() + std::ptrdiff_t( at ), to.begin() + std::ptrdiff_t( at + count ) );
			}
			else
			{
				to.insert( to.begin() + std::ptrdiff_t( at ), 1 + count, uint8_t( NextRandom( rng ) ) );
			}
		}
		const std::vector<uint8_t> patch = MakePatch( from, to );
		CHECK( ApplyPatch( from, patch, 1 << 20, made ) && made == to );
		CHECK( patch.size() < 8000 );
		CHECK( to.size() < 100 || ApplyPatch( from, patch, to.size() - 1, made ) == false ); // (more than it may make)
	}
	CHECK( ApplyPatch( {}, MakePatch( {}, from ), 1 << 20, made ) && made == from );
	for ( int i = 0; i < 5000; ++i )
	{
		std::vector<uint8_t> junk( NextRandom( rng ) % 40 );
		for ( uint8_t& b : junk )
		{
			b = NextRandom( rng ) % 3 == 0 ? uint8_t( NextRandom( rng ) ) : uint8_t( 0 );
		}
		ApplyPatch( from, junk, 1 << 20, made );
		CHECK( made.size() <= size_t( 1 ) << 20 );
	}
}

// A map a mod brings (cb_server --map NAME): the server names its package and sends only what its level has
// besides (the kinds its other mods add); a game with the package makes the level of it, one without, or
// with another file in its place, is sent the whole. All of them are in the same world.
void TestPackagedMap()
{
	const std::filesystem::path folder = std::filesystem::temp_directory_path() / "cinderbox_packaged_map_test";
	std::filesystem::remove_all( folder );
	package::Package item;
	item.mod = "yard";
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Map;
	chunk.name = "maps/big.cbmap";
	std::vector<uint8_t> level;
	SerializeMap( test::BigMap( 320, 257 ), level );
	chunk.bytes = package::EncodeMap( level );
	item.chunks.push_back( chunk );
	std::vector<uint8_t> file;
	std::string why;
	package::Package read;
	CHECK( package::Cook( item, file, why, &read ) );
	CHECK( package::MapNames( read ) == std::vector<std::string>{ "big" } && package::MapOf( read, "big" ) != nullptr && package::MapOf( read, "big" )->bytes == level &&
		   package::MapOf( read, "other" ) == nullptr && read.engineVersion == package::kEngineVersionOfMaps );
	const double levelKb = double( chunk.bytes.size() ) / 1024.0;
	const ModPackage named{ "yard", Sha256Hex( file.data(), file.size() ) };
	auto put = [&]( const char* where, const std::vector<uint8_t>& bytes ) {
		const std::filesystem::path path = package::PackagePath( ( folder / where ).string(), named.mod, named.sha256 );
		std::filesystem::create_directories( path.parent_path() );
		std::ofstream( path, std::ios::binary ).write( reinterpret_cast<const char*>( bytes.data() ), std::streamsize( bytes.size() ) );
	};
	put( "workshop", file );
	std::vector<uint8_t> tampered = file;
	tampered[tampered.size() / 2] ^= 1;
	put( "tampered", tampered );

	{
		Harness h( 47796, {}, {}, {}, [&]( ServerOptions& options ) {
			options.packagedMap = { "yard.big", named, "big", level };
			options.packages.push_back( named );
		} );
		struct Joins
		{
			const char* what;
			std::vector<std::string> folders;
			bool whole;
		};
		const std::vector<Joins> all = { { "with the package", { ( folder / "cache" ).string(), ( folder / "workshop" ).string() }, false },
										 { "without it", { ( folder / "cache" ).string() }, true },
										 { "with another file in its place", { ( folder / "tampered" ).string() }, true } };
		for ( const Joins& one : all )
		{
			h.AddBot( 8, {}, [&]( ClientOptions& options ) { options.packagedMap = FindMapsIn( one.folders ); } );
			const double from = h.Now();
			while ( h.bots.back().client->State() != ClientState::Playing && h.Now() - from < 30.0 )
			{
				h.RunUntil( h.Now() + 0.02 );
			}
			const GameClient& client = *h.bots.back().client;
			// Measure this client's map transfer separately from its welcome,
			// transport retries and traffic for players already in the world.
			const double kb = double( client.GetStats().mapBytesReceived ) / 1024.0;
			std::printf( "    %s: joined in %.2f s, %.2f KB of map messages (the level is %.0f)\n", one.what, h.Now() - from, kb, levelKb );
			CHECK( client.State() == ClientState::Playing && client.Map().name == "yard.big" );
			CHECK( kb > 0.0 );
			CHECK( one.whole ? kb > 0.9 * levelKb : kb < 0.5 * levelKb );
		}
		h.RunUntil( h.Now() + 3.0 );
		h.Report();
		for ( Bot& bot : h.bots )
		{
			CHECK( bot.client->GetStats().desyncs == 0 && bot.client->GetStats().checksumsVerified > 0 );
		}
	}
	std::filesystem::remove_all( folder );
}

// What a typed name means (the spawn mod's closest_name.h): its own name, its mod's with it, the start
// of it, a word of it, misspelled a little; of two as close, the shorter; nothing like any, none.
void TestClosestName()
{
	const std::vector<std::string> names = { "brawl.dash_strike", "brawl.fist", "frag.grenade", "grenade.shell", "gun.pistol", "gun.rifle", "melee.bat",
											 "props.balloon", "props.beach_ball", "props.crate", "toolgun.gun", "vehicles.buggy", "vehicles.passenger_seat",
											 "vehicles.seat", "heavy_crate" };
	const std::pair<const char*, const char*> meant[] = {
		{ "pistol", "gun.pistol" },			{ "gun.pistol", "gun.pistol" },		{ "Beach Ball", "props.beach_ball" }, { "ball", "props.beach_ball" },
		{ "crate", "props.crate" },			{ "heavy crate", "heavy_crate" },	{ "heavy", "heavy_crate" },			  { "seat", "vehicles.seat" },
		{ "passenger", "vehicles.passenger_seat" }, { "bugy", "vehicles.buggy" }, { "pistl", "gun.pistol" },		  { "grenade", "frag.grenade" },
		{ "frag", "frag.grenade" },			{ "dash strike", "brawl.dash_strike" }, { "toolgun", "toolgun.gun" },	  { "BAT", "melee.bat" },
		{ "bal", "props.balloon" },			{ "aeroplane", "" },				{ "xy", "" },						  { "...", "" } };
	for ( const auto& [typed, name] : meant )
	{
		const int found = mods::ClosestName( typed, names );
		const std::string got = found >= 0 ? names[size_t( found )] : std::string();
		if ( got != name )
		{
			std::printf( "    \"%s\" means \"%s\", not \"%s\"\n", typed, got.c_str(), name );
		}
		CHECK( got == name );
	}
}

// "/spawn NAME" (the spawn mod), typed into the chat: nobody hears the line, only the server's answer, the
// one who typed it. A car stands on its wheels where its player looks, whole, theirs; an item lies at
// their feet; a name is any of what there is, the closest. A command no mod has is answered too.
void TestSpawnCommand()
{
	Harness h( 47913, {}, {}, { { "spawn.burst", "4" }, { "spawn.burst_seconds", "60" } } );
	h.AddBot();
	h.AddBot();
	for ( Bot& bot : h.bots )
	{
		bot.script = []( uint32_t ) { return PlayerInput{}; };
	}
	h.RunUntil( 2.0 );
	GameClient& a = *h.bots[0].client;
	GameClient& b = *h.bots[1].client;
	Simulation& sim = h.server.Sim();
	auto said = [&]( const std::string& line ) {
		const size_t before = a.TextCount();
		a.SendText( "chat", line );
		h.RunUntil( h.Now() + 0.6 );
		const std::string last = a.TextCount() > before && a.Texts().empty() == false && a.Texts().back().from == kNoPlayer ? a.Texts().back().text : std::string();
		std::printf( "    %s -> \"%s\"\n", line.c_str(), last.c_str() );
		return last;
	};
	auto count = [&]( const std::string& name ) {
		int n = 0;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const TemplateRef* t = flecs::entity( sim.World(), r.entity ).try_get<TemplateRef>();
			n += t != nullptr && sim.Map().templates[t->index].name == name ? 1 : 0;
		}
		return n;
	};
	auto lying = [&]( const std::string& name ) {
		int n = 0;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const HeldItem* item = flecs::entity( sim.World(), r.entity ).try_get<HeldItem>();
			n += item != nullptr && item->holder == 0 && h.server.Schema().itemKinds[item->kind] == name ? 1 : 0;
		}
		return n;
	};
	const int pistols = lying( "gun.pistol" );
	CHECK( said( "/spawn Buggy" ) == "Spawned vehicles.buggy." );
	CHECK( count( "vehicles.buggy" ) == 1 && count( "vehicles.wheel" ) == 4 && count( "vehicles.seat" ) == 1 && count( "vehicles.passenger_seat" ) == 1 );
	for ( const Simulation::EntityRef& r : sim.Entities() )
	{
		const flecs::entity e( sim.World(), r.entity );
		const TemplateRef* t = e.try_get<TemplateRef>();
		if ( t != nullptr && sim.Map().templates[t->index].name == "vehicles.buggy" )
		{
			const b3Vec3 from = b3Sub( e.get<Transform>().position, sim.EntityTransform( sim.PlayerNetId( a.Slot() ) )->position );
			const b3Vec3 at = e.get<Transform>().position;
			std::printf( "    the buggy at %.2f %.2f %.2f, %.2f m from its player\n", double( at.x ), double( at.y ), double( at.z ), double( b3Length( from ) ) );
			CHECK( b3Length( from ) > 1.5f && b3Length( from ) < 12.5f && e.get<Spawned>().owner == sim.PlayerNetId( a.Slot() ) );
		}
	}
	CHECK( said( "/SPAWN pistl" ) == "Spawned gun.pistol." && lying( "gun.pistol" ) == pistols + 1 );
	CHECK( said( "/spawn  beach ball " ) == "Spawned props.beach_ball." && count( "props.beach_ball" ) == 1 );
	CHECK( said( "/spawn zzzzzz" ).rfind( "Nothing here is called", 0 ) == 0 );
	CHECK( said( "/fly" ) == "No command /fly here. There is: /spawn" );
	CHECK( said( "/spawn" ).find( "buggy" ) != std::string::npos );
	CHECK( said( "/spawn crate" ) == "Spawned props.crate." || count( "heavy_crate" ) > 0 );
	CHECK( said( "/spawn plank" ).rfind( "Slow down", 0 ) == 0 && count( "props.plank" ) == 0 );
	// Nobody else heard any of it; and everyone has the same world.
	CHECK( b.TextCount() == 0 );
	h.Report();
	for ( GameClient* c : { &a, &b } )
	{
		CHECK( c->GetStats().desyncs == 0 && c->GetStats().checksumsVerified > 0 );
	}
}

// Movement parameters reach every client: the server's options, with its character's own values
// laid over them, travel in the welcome's config, so a client predicts the same walk and jump.
void TestMoveParams()
{
	// The critter's baked files, with how it moves in its anim.cfg replaced (what CbCharacter.movement
	// bakes): its own walk and sprint left out, a jump and a fall of its own put in.
	std::filesystem::path source = std::filesystem::path( CB_SOURCE_DIR ) / "characters/critter/client/.cinderbox/characters/critter";
	std::filesystem::path dir = std::filesystem::temp_directory_path() / "cinderbox_move_test";
	std::filesystem::remove_all( dir );
	std::filesystem::create_directories( dir );
	for ( const auto& entry : std::filesystem::directory_iterator( source ) )
	{
		if ( entry.is_regular_file() )
		{
			std::filesystem::copy_file( entry.path(), dir / entry.path().filename() );
		}
	}
	{
		std::ifstream in( dir / "anim.cfg" );
		std::string kept, line;
		while ( std::getline( in, line ) )
		{
			kept += line.rfind( "move.", 0 ) == 0 ? "" : line + "\n";
		}
		in.close();
		std::ofstream cfg( dir / "anim.cfg", std::ios::trunc );
		cfg << kept << "move.jump_speed = 9\nmove.max_fall = 12\n";
	}
	std::string error, warnings;
	auto critter = LoadCharacterFolder( dir.string(), "critter", error, warnings );
	std::filesystem::remove_all( dir );
	if ( critter == nullptr )
	{
		std::printf( "    the critter did not load: %s\n", error.c_str() );
	}
	CHECK( critter != nullptr );
	if ( critter == nullptr )
	{
		return;
	}

	Harness h( 47841, {}, {}, {}, [&]( ServerOptions& options ) {
		// As `cb_server --move walk_speed=4.5 --move jump_speed=5` would.
		options.config.move.values[int( MoveParam::WalkSpeed )] = 4.5f;
		options.config.move.values[int( MoveParam::JumpSpeed )] = 5.0f;
		options.character = critter;
	} );
	MoveParams expected;
	expected.values[int( MoveParam::WalkSpeed )] = 4.5f; // the server's option
	expected.values[int( MoveParam::JumpSpeed )] = 9.0f; // the character's wins over the server's
	expected.values[int( MoveParam::MaxFall )] = 12.0f;	 // the character's
	Simulation& server = h.server.Sim();
	CHECK( server.Config().move == expected );

	h.AddBot().script = []( uint32_t tick ) {
		PlayerInput in;
		in.moveForward = 127;
		in.buttons = tick > 200 && tick < 204 ? uint8_t( BtnJump ) : uint8_t( 0 );
		return in;
	};
	float walk = 0.0f, rise = 0.0f;
	h.RunUntil( 5.0, [&]( double ) {
		const Character* c = server.PlayerCharacter( h.bots[0].client->Slot() );
		if ( c != nullptr )
		{
			walk = std::max( walk, b3Length( b3Vec3{ c->velocity.x, 0.0f, c->velocity.z } ) );
			rise = std::max( rise, c->velocity.y );
		}
	} );
	h.Report();
	std::printf( "    walked at %.2f m/s, jumped at %.2f m/s\n", walk, rise );
	CHECK( walk > 4.4f && walk < 4.51f );
	CHECK( rise > 8.0f && rise <= 9.0f );
	GameClient& client = *h.bots[0].client;
	CHECK( client.Session() != nullptr && client.Session()->Sim().Config().move == expected );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
}

// Motions are predicted: behind 50 ms each way, a player's own dash and double jump happen in its
// own simulation on the tick of the press, exactly as the server then has them, so nothing is
// corrected. The dash mod's rules (the charges) run on the server; the dash itself is its motion
// set, baked from server_mods/dash/client/scenes/motions.
void TestDash()
{
	std::filesystem::path replayPath = std::filesystem::temp_directory_path() / "cinderbox_dash_test.cbr";
	const uint32_t dashAt = 300, secondDashAt = 330, jumpAt = 480, doubleJumpAt = 495;
	{
		Harness h( 47851, replayPath.string(), {}, { { "dash.double_jump", "1" } } );
		const ModSchema& schema = h.server.Schema();
		// The boots' own key (V): used where they are.
		ActionBits dash = UseKey( schema, "dash.boots" );
		const BoardField* charges = schema.FindField( "dash.charges" );
		int started = schema.FindEvent( "dash.started" );
		int doubleJump = schema.FindEvent( "dash.double_jump" );
		CHECK( dash != 0 && charges != nullptr && started >= 0 && doubleJump >= 0 );
		bool haveSet = false;
		for ( const MotionSetInfo& set : schema.motionSets )
		{
			haveSet |= set.name == "dash.moves" && set.text.empty() == false;
		}
		CHECK( haveSet );
		if ( dash == 0 || charges == nullptr || haveSet == false )
		{
			return;
		}
		net::NetSimConfig link;
		link.latencyMs = 50;
		h.AddNetSim( 47852, link );
		Bot& bot = h.AddBot();

		// What the client predicted for each tick the first time it had simulated it, and what the
		// server then had for that tick.
		struct Seen
		{
			b3Vec3 position;
			b3Vec3 velocity;
			int32_t charges;
			uint32_t events;
		};
		std::map<uint32_t, Seen> predicted, truth;
		Simulation& server = h.server.Sim();
		auto look = [&]( const Simulation& sim, PlayerSlot slot, std::map<uint32_t, Seen>& into ) {
			uint32_t netId = sim.PlayerNetId( slot );
			const Character* c = sim.PlayerCharacter( slot );
			if ( netId == 0 || c == nullptr || into.count( sim.Tick() ) != 0 )
			{
				return;
			}
			into[sim.Tick()] = { sim.EntityTransform( netId )->position, c->velocity, sim.BoardValue( netId, charges->slot ),
								 sim.Globals().modEventCount };
		};
		// Every tick is looked at, of both: the server after each one it runs, the client as it asks
		// for the input of the next (an update of either can run several, on a busy machine).
		bot.script = [&]( uint32_t tick ) {
			GameClient& client = *bot.client;
			if ( client.Session() != nullptr && client.State() == ClientState::Playing )
			{
				look( client.Session()->Sim(), client.Slot(), predicted );
			}
			PlayerInput in;
			in.moveForward = 127;
			// Each key is held for a few ticks: one press.
			if ( ( tick >= dashAt && tick < dashAt + 4 ) || ( tick >= secondDashAt && tick < secondDashAt + 4 ) )
			{
				in.actions |= dash;
			}
			if ( ( tick >= jumpAt && tick < jumpAt + 3 ) || ( tick >= doubleJumpAt && tick < doubleJumpAt + 3 ) )
			{
				in.buttons = BtnJump;
			}
			return in;
		};
		h.server.SetTickObserver( [&] {
			GameClient& client = *bot.client;
			if ( client.State() == ClientState::Playing )
			{
				look( server, client.Slot(), truth );
			}
		} );
		h.RunUntil( 11.0 );
		h.server.SetTickObserver( {} );
		h.Report();
		GameClient& client = *h.bots[0].client;
		CHECK( client.GetStats().rttMs >= 90 );
		CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );

		// The server had the dash on the tick of the press (the state after tick `dashAt`).
		CHECK( truth.count( dashAt ) && truth.count( dashAt + 1 ) && predicted.count( dashAt + 1 ) );
		if ( truth.count( dashAt + 1 ) == 0 || truth.count( dashAt ) == 0 || predicted.count( dashAt + 1 ) == 0 )
		{
			return;
		}
		float before = b3Length( truth[dashAt].velocity ), after = b3Length( truth[dashAt + 1].velocity );
		std::printf( "    server: %.2f m/s before the press, %.2f after; charges %d -> %d\n", before, after, truth[dashAt].charges,
					 truth[dashAt + 1].charges );
		CHECK( before < 3.1f && after > 10.5f );
		CHECK( truth[dashAt].charges == 2 && truth[dashAt + 1].charges == 1 );
		// The second dash took the other charge, and the mod gave both back in time.
		CHECK( truth.count( secondDashAt + 1 ) && truth[secondDashAt + 1].charges == 0 );
		CHECK( truth.rbegin()->second.charges == 2 );
		// The double jump: a second rise in the air.
		CHECK( truth.count( doubleJumpAt + 1 ) && truth[doubleJumpAt + 1].velocity.y > 6.0f );
		// (Other mods' motions may add their own: the flight mod's thrust is on Space in the air too.)
		CHECK( truth.rbegin()->second.events >= 3 );

		// The client had every one of those ticks the same way, the first time it simulated them:
		// its own dash was never corrected. (From a little before the first press to the end.)
		int compared = 0, wrong = 0;
		float worst = 0.0f;
		for ( const auto& [tick, seen] : predicted )
		{
			auto it = truth.find( tick );
			if ( tick < dashAt - 30 || it == truth.end() )
			{
				continue;
			}
			compared += 1;
			float off = b3Distance( seen.position, it->second.position );
			worst = std::max( worst, off );
			if ( off != 0.0f || seen.charges != it->second.charges || seen.events != it->second.events )
			{
				// The charge coming back is the mod's command: the one thing here that is the server's
				// to say, a round trip later. It does not move the player.
				wrong += off != 0.0f || seen.events != it->second.events ? 1 : 0;
			}
		}
		std::printf( "    %d predicted ticks compared with the server's: %d differ, worst %.4f m\n", compared, wrong, worst );
		CHECK( compared > 200 );
		CHECK( wrong == 0 && worst == 0.0f );
		// And it had the dash on the tick of the press: its prediction of that tick, made ahead of the
		// server, already had the speed, the charge taken and the events (the slot key's
		// "dash.boots.used", which starts the motion, and the motion's "dash.started").
		CHECK( b3Length( predicted[dashAt + 1].velocity ) > 10.5f && predicted[dashAt + 1].charges == 1 &&
			   predicted[dashAt + 1].events == truth[dashAt + 1].events && truth[dashAt + 1].events == truth[dashAt].events + 2 );
	}

	// The recording replays it: the motions travel in its header's schema.
	net::ReplayReader replay;
	std::string error;
	CHECK( replay.Open( replayPath.string(), error ) );
	CHECK( replay.MotionSets() != nullptr && replay.MotionSets()->list.size() >= 2 );
	Simulation sim( replay.Config(), replay.Map() );
	sim.SetAnimGraph( replay.Graph() );
	sim.SetAnimPacks( replay.Packs() );
	sim.SetMotions( replay.MotionSets() );
	sim.SetItemShapes( replay.Schema().itemShapes );
	size_t next = 0, verified = 0;
	for ( const InputFrame& frame : replay.Frames() )
	{
		while ( next < replay.Checksums().size() && replay.Checksums()[next].tick == sim.Tick() )
		{
			CHECK( sim.ComputeHash() == replay.Checksums()[next].hash );
			++verified;
			++next;
		}
		sim.Step( frame );
	}
	std::printf( "    replay: %zu ticks, %zu checksums verified, %u events\n", replay.Frames().size(), verified, sim.Globals().modEventCount );
	CHECK( verified > 5 && sim.Globals().modEventCount >= 3 );
	std::filesystem::remove( replayPath );
}

// Thrown from the hand across the wire, behind 100 ms: the impact grenade (the grenade mod: off by
// default, and tests run every mod) is an item the player carries (slot 7); its key plays the throw on the left arm, and the clip's marker lets go of the one
// carried (a sheet's launch carried). The client's own simulation throws it on the tick the
// server does, where and as the server has it, and it flies the same way in both: nothing about it
// is corrected. What it does when it lands is the mod's C++ on the server: it goes off
// (grenade.blast) and is gone; and the mod gives a new one a little after.
void TestGrenade()
{
	const uint32_t throwAt = 300;
	// Then a crate is put down in front of the player (the props mod's key) and a second grenade
	// thrown at the floor beside it.
	const uint32_t crateAt = 480, secondAt = 600;
	// Then at its own feet: that one kills it, and the body is thrown.
	const uint32_t thirdAt = 720, fourthAt = 840;
	// (A grenade that kills at its centre and a metre or two around: the last one is thrown at the
	// thrower's own feet.)
	// (The throw is the character's to play: a character, and the grenade's pack.)
	const std::string root = CB_SOURCE_DIR;
	Harness h( 47881, {}, {}, { { "grenade.damage", "300" }, { "test.mods", "grenade" } }, [&]( ServerOptions& options ) {
		std::string error, warnings;
		options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
		options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
			return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
		};
	} );
	const ModSchema& schema = h.server.Schema();
	const ActionBits throwKey = UseKey( schema, "grenade.shell" ); // the impact grenade's own key (J)
	int shell = schema.FindItemKind( "grenade.shell" );
	int blast = schema.FindEvent( "grenade.blast" );
	ActionBits spawnKey = schema.ActionMask( "spawn_prop" );
	CHECK( schema.FindEvent( "grenade.release" ) >= 0 && shell >= 0 && blast >= 0 && spawnKey != 0 );
	if ( shell < 0 || blast < 0 )
	{
		return;
	}
	net::NetSimConfig link;
	link.latencyMs = 50;
	h.AddNetSim( 47882, link );
	Bot& bot = h.AddBot();

	// Where the grenade is at each tick: as the client first had it, and as the server had it.
	struct Seen
	{
		int count = 0;
		uint32_t netId = 0;
		b3Vec3 position = {};
	};
	std::map<uint32_t, Seen> predicted, truth;
	Simulation& server = h.server.Sim();
	auto look = [&]( const Simulation& sim, std::map<uint32_t, Seen>& into ) {
		if ( into.count( sim.Tick() ) != 0 )
		{
			return;
		}
		Seen seen;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const HeldItem* item = sim.FindEntity( r.netId ).try_get<HeldItem>();
			if ( item != nullptr && item->kind == uint16_t( shell ) && item->holder == 0 )
			{
				seen.count += 1;
				seen.netId = r.netId;
				seen.position = sim.EntityTransform( r.netId )->position;
			}
		}
		into[sim.Tick()] = seen;
	};
	bot.script = [&]( uint32_t tick ) {
		GameClient& client = *bot.client;
		if ( client.Session() != nullptr && client.State() == ClientState::Playing )
		{
			look( client.Session()->Sim(), predicted );
		}
		PlayerInput in;
		in.cameraPitch = 1500; // a little upward: a throw that lands some metres off
		if ( tick >= throwAt && tick < throwAt + 4 )
		{
			in.actions |= throwKey;
		}
		if ( tick >= crateAt && tick < crateAt + 4 )
		{
			in.actions |= spawnKey;
		}
		if ( tick >= secondAt - 30 )
		{
			in.cameraPitch = -7000; // down at the floor a few metres ahead
			in.actions |= tick >= secondAt && tick < secondAt + 4 ? throwKey : ActionBits( 0 );
		}
		if ( tick >= thirdAt - 30 )
		{
			in.cameraPitch = -15000; // straight down
			in.actions |= ( tick >= thirdAt && tick < thirdAt + 4 ) || ( tick >= fourthAt && tick < fourthAt + 4 ) ? throwKey : ActionBits( 0 );
		}
		return in;
	};
	uint32_t blasts = 0, seenEvents = 0, secondBlastTick = 0;
	b3Vec3 blastAt = {};
	// The crate: how fast it moves just before the second grenade, and the most after it went off.
	float crateBefore = -1.0f, crateAfter = 0.0f, crateFrom = 0.0f, crateSpin = 0.0f;
	// And the thrower, who stands in the blast: hurt, not thrown.
	float throwerMoved = 0.0f;
	// And its body, once its own grenade has killed it.
	float bodyFlew = 0.0f, bodySpeed = 0.0f;
	uint32_t lateBlasts = 0;
	bool died = false;
	b3Vec3 bodyFrom = {};
	bool bodySeen = false;
	h.server.SetTickObserver( [&] {
		if ( bot.client->State() != ClientState::Playing )
		{
			return;
		}
		look( server, truth );
		const SimGlobals& g = server.Globals();
		for ( ; seenEvents < g.modEventCount; ++seenEvents )
		{
			const ModEventRecord& e = g.modEvents[seenEvents % kModEventHistory];
			if ( int( e.type ) == blast )
			{
				if ( e.tick < secondAt )
				{
					blasts += 1;
					blastAt = e.point;
				}
				else
				{
					secondBlastTick = secondBlastTick == 0 ? e.tick : secondBlastTick;
					lateBlasts += 1;
				}
			}
		}
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			flecs::entity e = server.FindEntity( r.netId );
			const Spawned* prop = e.try_get<Spawned>();
			if ( prop == nullptr || prop->owner == 0 || e.has<HeldItem>() || e.has<Velocity>() == false )
			{
				continue;
			}
			float speed = b3Length( e.get<Velocity>().linear );
			if ( server.Tick() == secondAt )
			{
				crateBefore = speed;
				crateFrom = b3Distance( e.get<Transform>().position, server.EntityTransform( server.PlayerNetId( bot.client->Slot() ) )->position );
			}
			crateAfter = secondBlastTick != 0 ? std::max( crateAfter, speed ) : crateAfter;
			crateSpin = secondBlastTick != 0 ? std::max( crateSpin, b3Length( e.get<Velocity>().angular ) ) : crateSpin;
		}
		if ( const Character* c = server.PlayerCharacter( bot.client->Slot() );
			 c != nullptr && secondBlastTick != 0 && c->dead == 0 && server.Tick() < thirdAt )
		{
			throwerMoved = std::max( throwerMoved, b3Length( c->velocity ) );
		}
		if ( const Character* c = server.PlayerCharacter( bot.client->Slot() ) )
		{
			died |= c->dead != 0;
		}
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			flecs::entity e = server.FindEntity( r.netId );
			if ( e.has<Ragdoll>() == false )
			{
				continue;
			}
			b3Vec3 at = e.get<Transform>().position;
			bodyFrom = bodySeen ? bodyFrom : at;
			bodySeen = true;
			bodyFlew = std::max( bodyFlew, b3Distance( at, bodyFrom ) );
			bodySpeed = std::max( bodySpeed, b3Length( e.get<RagdollPose>().linear[0] ) );
		}
	} );
	h.RunUntil( 16.5 );
	h.server.SetTickObserver( {} );
	h.Report();
	GameClient& client = *bot.client;
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );

	// The press plays the throw; the clip's marker lets go of the grenade it carried a quarter of a
	// second in (0.27 s: 16 ticks, and its motion hears it the tick after).
	uint32_t leftAt = 0;
	for ( const auto& [tick, seen] : truth )
	{
		leftAt = leftAt == 0 && tick >= throwAt && seen.count == 1 ? tick : leftAt;
	}
	std::printf( "    pressed at tick %u: it left the hand %u ticks later\n", throwAt, leftAt - throwAt );
	CHECK( leftAt > throwAt + 10 && leftAt < throwAt + 25 );
	if ( leftAt == 0 || truth.count( leftAt - 1 ) == 0 )
	{
		return;
	}
	CHECK( truth[leftAt - 1].count == 0 );
	// It flew, went off once, and was gone.
	uint32_t goneAt = 0;
	float furthest = 0.0f;
	b3Vec3 start = truth[leftAt].position;
	for ( const auto& [tick, seen] : truth )
	{
		if ( tick >= leftAt && seen.count == 1 )
		{
			furthest = std::max( furthest, b3Distance( seen.position, start ) );
		}
		goneAt = goneAt == 0 && tick > leftAt && seen.count == 0 ? tick : goneAt;
	}
	std::printf( "    flew %.1f m, went off %.2f s after it left (%u blast) at (%.1f, %.1f, %.1f)\n", furthest,
				 goneAt > leftAt ? float( goneAt - leftAt ) / 60.0f : -1.0f, blasts, blastAt.x, blastAt.y, blastAt.z );
	CHECK( blasts == 1 && goneAt > leftAt + 10 && furthest > 4.0f );

	// The client had the grenade on the same ticks, at the same places, the first time it simulated
	// them: its own throw was never corrected while it flew. (Its going off is the server's to say.)
	int compared = 0, wrong = 0;
	for ( const auto& [tick, seen] : predicted )
	{
		auto it = truth.find( tick );
		if ( tick < throwAt - 30 || it == truth.end() || ( goneAt != 0 && tick >= goneAt ) )
		{
			continue;
		}
		compared += 1;
		wrong += seen.count != it->second.count || seen.netId != it->second.netId || b3Distance( seen.position, it->second.position ) != 0.0f ? 1 : 0;
	}
	std::printf( "    %d predicted ticks compared with the server's: %d differ\n", compared, wrong );
	CHECK( compared > 40 && wrong == 0 );
	CHECK( predicted.count( leftAt ) && predicted[leftAt].count == 1 && predicted[leftAt].netId == truth[leftAt].netId );

	// A blast throws what is loose near it: the crate that lay still in front of the player moves.
	std::printf( "    a crate %.1f m away, at %.2f m/s before the second grenade: up to %.1f m/s after it went off\n", crateFrom, crateBefore,
				 crateAfter );
	CHECK( secondBlastTick > secondAt && crateBefore >= 0.0f && crateBefore < 0.5f && crateAfter > 3.0f );
	// It tumbles (the push is off its centre), and the thrower, alive in the same blast, stands.
	std::printf( "    the crate turns at up to %.1f rad/s; the thrower, alive, moves at %.2f m/s\n", crateSpin, throwerMoved );
	CHECK( crateSpin > 1.0f && throwerMoved < 0.5f );
	// Killed by its own (the fourth, at its feet), the body is thrown: it does not drop where it stood.
	std::printf( "    %u grenades went off after the first, and the thrower %s; its body goes %.1f m (up to %.1f m/s)\n", lateBlasts,
				 died ? "died" : "lived", bodyFlew, bodySpeed );
	CHECK( lateBlasts >= 2 && died );
	CHECK( bodySeen && bodyFlew > 2.0f );
}

// A chest across the wire, behind 100 ms: the chest mod's (a container template it declares, placed
// on the ground near the spawn point, filled with what a player may pick up). The bot walks to it,
// looks at it, opens it (the Open intent, in its own input) and drags the chest's first item into a
// slot of its bag: the item is the bot's, on the server and on its own screen, and nothing is
// corrected.
void TestChest()
{
	Harness h( 47885, {}, {}, { { "chest.count", "1" }, { "chest.radius", "4" }, { "chest.items", "3" } } );
	net::NetSimConfig link;
	link.latencyMs = 50;
	h.AddNetSim( 47886, link );
	Bot& bot = h.AddBot();
	Simulation& server = h.server.Sim();
	uint32_t chest = 0;
	uint8_t seq = 0;
	uint32_t openedAt = 0, movedAt = 0;
	const uint8_t bagSlot = 20;
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.intentSeq = seq;
		uint32_t me = server.PlayerNetId( bot.client->Slot() );
		if ( chest == 0 )
		{
			for ( const Simulation::EntityRef& r : server.Entities() )
			{
				chest = server.FindEntity( r.netId ).has<Container>() ? r.netId : chest;
			}
		}
		const Transform* at = me != 0 ? server.EntityTransform( me ) : nullptr;
		const Transform* to = chest != 0 ? server.EntityTransform( chest ) : nullptr;
		if ( at == nullptr || to == nullptr || tick < 120 )
		{
			return in;
		}
		// Toward it, looking at it; near enough, it opens it, then takes the first item.
		float dx = to->position.x - at->position.x;
		float dz = to->position.z - at->position.z;
		float flat = std::sqrt( dx * dx + dz * dz );
		float dy = to->position.y - ( at->position.y + kViewPivotHeight );
		in.cameraYaw = detmath::RadiansToYaw( std::atan2( dx, dz ) );
		in.cameraPitch = int16_t( std::atan2( dy, flat ) * 65536.0f / 6.2831853f );
		in.moveForward = flat > 1.6f && openedAt == 0 ? 127 : 0;
		if ( flat <= 1.6f && openedAt == 0 )
		{
			in.intent = uint8_t( SlotIntent::Open );
			in.intentSeq = ++seq;
			openedAt = tick;
		}
		else if ( openedAt != 0 && movedAt == 0 && tick > openedAt + 20 )
		{
			in.intent = uint8_t( SlotIntent::Move );
			in.intentA = kContainerSlotBit | 0;
			in.intentB = bagSlot;
			in.intentSeq = ++seq;
			movedAt = tick;
		}
		return in;
	};
	uint32_t firstItem = 0;
	h.server.SetTickObserver( [&] {
		if ( chest != 0 && firstItem == 0 )
		{
			firstItem = server.SlotItem( chest, 0 );
		}
	} );
	h.RunUntil( 8.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	uint32_t me = server.PlayerNetId( bot.client->Slot() );
	int inChest = 0;
	for ( uint8_t s = 0; chest != 0 && s < 9; ++s )
	{
		inChest += server.SlotItem( chest, s ) != 0 ? 1 : 0;
	}
	std::printf( "    a chest %s; opened at tick %u, the first item moved at %u: in the bag's slot %d now %d, the chest holds %d\n",
				 chest != 0 ? "placed" : "missing", openedAt, movedAt, int( bagSlot ) + 1, int( server.SlotItem( me, bagSlot ) == firstItem && firstItem != 0 ),
				 inChest );
	CHECK( chest != 0 && firstItem != 0 && openedAt != 0 && movedAt != 0 );
	CHECK( server.SlotItem( me, bagSlot ) == firstItem && server.SlotItem( chest, 0 ) == 0 && inChest >= 1 );
	CHECK( server.FindEntity( me ).get<Slots>().open == chest );
	CHECK( bot.client->GetStats().desyncs == 0 );
	int compared = 0;
	CHECK( h.CompareWithServer( bot, compared ) == 0 );
}

// An intent a mod declares: the shop mod's "shop.buy", in a bot's input as a screen's button sends
// it (kFirstModIntent + its place, the offer in intentA). The mod reads it on the tick it arrives:
// a bat (1 coin of the 3 a player starts with) is bought and given, three times; asked a fourth
// time, refused (no coins left); the coins are the player's own private field, on its client too.
void TestShop()
{
	Harness h( 47887 );
	const ModSchema& schema = h.server.Schema();
	const int buy = schema.FindIntent( "shop.buy" );
	const int bat = schema.FindItemKind( "melee.bat" );
	const int refused = schema.FindEvent( "shop.refused" );
	const BoardField* coins = schema.FindField( "shop.coins" );
	CHECK( buy >= 0 && bat >= 0 && refused >= 0 && coins != nullptr );
	if ( buy < 0 || bat < 0 || coins == nullptr )
	{
		return;
	}
	Bot& bot = h.AddBot();
	const uint32_t firstAt = 200, every = 20, lastAt = firstAt + 3 * every;
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.intent = uint8_t( kFirstModIntent + buy );
		in.intentA = 1; // the bat
		in.intentSeq = tick < firstAt ? 0 : uint8_t( 1 + std::min( tick - firstAt, lastAt - firstAt ) / every );
		return in;
	};
	Simulation& server = h.server.Sim();
	auto bats = [&]() {
		uint32_t me = server.PlayerNetId( bot.client->Slot() );
		int n = 0;
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			const HeldItem* item = server.FindEntity( r.netId ).try_get<HeldItem>();
			n += item != nullptr && me != 0 && item->holder == me && item->kind == uint16_t( bat ) ? 1 : 0;
		}
		return n;
	};
	int32_t coinsBefore = -1, coinsEnd = -1;
	int batsBefore = -1, batsEnd = -1;
	uint32_t refusals = 0, seenEvents = 0;
	h.server.SetTickObserver( [&] {
		uint32_t tick = server.Tick();
		int32_t now = h.server.Privates( bot.client->Slot() ).values[coins->slot];
		if ( tick == firstAt - 10 )
		{
			coinsBefore = now;
			batsBefore = bats();
		}
		if ( tick == lastAt + 40 )
		{
			coinsEnd = now;
			batsEnd = bats();
		}
		const SimGlobals& g = server.Globals();
		for ( ; seenEvents < g.modEventCount; ++seenEvents )
		{
			refusals += int( g.modEvents[seenEvents % kModEventHistory].type ) == refused ? 1 : 0;
		}
	} );
	h.RunUntil( 5.5 );
	h.server.SetTickObserver( {} );
	h.Report();
	std::printf( "    coins %d, bats %d; after asking for four: %d, %d (%u refused); its own client sees %d coins\n", coinsBefore, batsBefore,
				 coinsEnd, batsEnd, refusals, bot.client->Privates().values[coins->slot] );
	CHECK( coinsBefore == 3 && batsBefore == 1 );
	CHECK( coinsEnd == 0 && batsEnd == 4 && refusals == 1 );
	CHECK( bot.client->Privates().values[coins->slot] == 0 && bot.client->GetStats().desyncs == 0 );
	// Its offers, as the shop published them (M292): the rows of shop.offers, on the client; the bat
	// second (what intentA 1 asked for), the rifle only where it is (a local look).
	const auto& lists = bot.client->PublishedRows();
	const auto offers = lists.find( "shop.offers" );
	const size_t count = offers != lists.end() ? offers->second.size() : 0;
	CHECK( count >= 2 && count <= 3 );
	if ( count >= 2 )
	{
		const auto& second = offers->second[1];
		auto field = [&]( const std::string& name ) {
			for ( const auto& [n, v] : second )
			{
				if ( n == name )
				{
					return v;
				}
			}
			return std::string();
		};
		std::printf( "    the offers: %zu rows; the second: %s, %s\n", count, field( "shop.name" ).c_str(), field( "shop.cost" ).c_str() );
		CHECK( field( "shop.name" ) == "Bat" && field( "shop.price" ) == "1" && field( "shop.cost" ) == "1 coin" );
	}
}

// The brawler's kit (the brawl mod, step 5's measure): bot A walks up to bot B and goes through it,
// the skills by their slots' keys (2 to 5: the fist stays in the hand all the while):
// three jabs (the third a finisher, which tosses B: A walks to where it got up), a dash strike pressed twice (the second within its 3 s does
// nothing), an uppercut, a jump and a ground slam that lands beside B, and a jab while B guards
// (a quarter of the damage). What each did is counted by its events on the server; B's damage by
// combat.damage. Nothing is corrected on either client.
void TestBrawl()
{
	Harness h( 47889, {}, {}, { { "test.mods", "brawl" }, { "combat.max_health", "1000" } } );
	const ModSchema& schema = h.server.Schema();
	// The skills' slots' keys use them (CbItem.slot_key_uses): 2 to 5, as a player's input has them.
	const uint16_t dashKey = 1u << 1, upperKey = 1u << 2, slamKey = 1u << 3, guardKey = 1u << 4;
	const int jab = schema.FindEvent( "brawl.jab.hit" ), finisher = schema.FindEvent( "brawl.finisher.hit" );
	const int dashHit = schema.FindEvent( "brawl.dash_strike.hit" ), dashStarted = schema.FindEvent( "brawl.dash_strike.started" );
	const int upperHit = schema.FindEvent( "brawl.uppercut.hit" ), landed = schema.FindEvent( "brawl.slam.landed" );
	const int damage = schema.FindEvent( "combat.damage" );
	CHECK( jab >= 0 && finisher >= 0 && dashHit >= 0 && dashStarted >= 0 && upperHit >= 0 && landed >= 0 && damage >= 0 );
	if ( jab < 0 || damage < 0 )
	{
		return;
	}
	Simulation& server = h.server.Sim();
	h.AddBot();
	h.AddBot();
	Bot& a = h.bots[0]; // (both first: a second AddBot may move the first)
	Bot& b = h.bots[1];
	bool fistKept = true;
	// A: to within 1.6 m of B, looking at it; then the step of the plan that this tick is in.
	a.script = [&]( uint32_t tick ) {
		PlayerInput in;
		uint32_t me = server.PlayerNetId( a.client->Slot() ), it = server.PlayerNetId( b.client->Slot() );
		const Transform* at = me != 0 ? server.EntityTransform( me ) : nullptr;
		const Transform* to = it != 0 ? server.EntityTransform( it ) : nullptr;
		if ( at != nullptr && to != nullptr )
		{
			float dx = to->position.x - at->position.x, dz = to->position.z - at->position.z;
			in.cameraYaw = detmath::RadiansToYaw( std::atan2( dx, dz ) );
			in.moveForward = dx * dx + dz * dz > 1.0f * 1.0f ? 127 : 0; // (close: its last steps turn its body to B, and the body's facing is where it hits)
			// Far (the finisher throws B some 28 m since M275 strikes its ragdoll too): it runs.
			in.buttons |= dx * dx + dz * dz > 4.0f * 4.0f ? BtnSprint : 0;
		}
		in.actions = tick >= 280 && tick < 290 ? kKeySlot1 : 0; // the fist out
		auto at_ = [&]( uint32_t when ) { return tick >= when && tick < when + 3; };
		// (A punch is over at its clip's ready marker; with no pack here, by its waits' times: 63 ticks.
		// Within the combo's window of 90.)
		if ( at_( 320 ) || at_( 390 ) || at_( 460 ) || at_( 1610 ) )
		{
			in.actions |= kKeyUse; // jab, jab, finisher; and the jab on a guard
		}
		if ( at_( 1120 ) || at_( 1160 ) )
		{
			in.slotKeys |= dashKey; // the second within the 3 s: nothing
		}
		if ( at_( 1300 ) )
		{
			in.slotKeys |= upperKey;
		}
		if ( at_( 1460 ) )
		{
			in.buttons |= BtnJump;
		}
		if ( at_( 1480 ) )
		{
			in.slotKeys |= slamKey;
		}
		// The skills' keys never take the fist out of the hand.
		fistKept = fistKept && ( tick < 300 || server.SelectedSlot( me ) == 0 );
		return in;
	};
	// B stands; it guards around the last jab.
	b.script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.slotKeys = tick >= 1590 && tick < 1640 ? guardKey : 0;
		return in;
	};
	std::map<int, int> count;
	std::vector<int32_t> damages;
	uint32_t seen = 0, downFrom = 0, downTo = 0;
	h.server.SetTickObserver( [&] {
		const SimGlobals& g = server.Globals();
		uint32_t victim = server.PlayerNetId( b.client->Slot() );
		// The finisher tosses B (its ragdoll), and B gets up again.
		if ( flecs::entity be = server.FindEntity( victim ); be.is_valid() && be.has<Downed>() )
		{
			downFrom = downFrom == 0 ? server.Tick() : downFrom;
			downTo = server.Tick();
		}
		for ( ; seen < g.modEventCount; ++seen )
		{
			const ModEventRecord& e = g.modEvents[seen % kModEventHistory];
			count[int( e.type )] += 1;
			if ( int( e.type ) == damage && e.netIdB == victim )
			{
				damages.push_back( e.value );
			}
		}
	} );
	h.RunUntil( 29.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	std::string list;
	for ( int32_t d : damages )
	{
		list += " " + std::to_string( d );
	}
	std::printf( "    jabs %d, finishers %d, dash strikes started %d (pressed twice), hit %d, uppercuts %d, slams landed %d; B's damage:%s; B down "
				 "from tick %u to %u\n",
				 count[jab], count[finisher], count[dashStarted], count[dashHit], count[upperHit], count[landed], list.c_str(), downFrom, downTo );
	CHECK( downFrom > 460 && downFrom < 520 && downTo < 1120 ); // (tossed by the finisher, up before the dash strike)
	CHECK( count[jab] == 3 && count[finisher] == 1 );
	CHECK( count[dashStarted] == 1 && count[dashHit] == 1 && count[upperHit] == 1 && count[landed] == 1 );
	// 8, 8, 20, 15, 18, 25, and the guarded jab: 2.
	CHECK( damages == std::vector<int32_t>( { 8, 8, 20, 15, 18, 25, 2 } ) );
	CHECK( fistKept );
	CHECK( a.client->GetStats().desyncs == 0 && b.client->GetStats().desyncs == 0 );
}

// The sword (M279): A takes its sword out and walks to B, looking at it; B faces A. Three swings:
// the first lands (30); B holds its block up long before the second (a fifth: 6, sword.blocked);
// B's block goes up just before the third lands (a parry: nothing, sword.parried, A reels: its
// sword.stunned on, its walk slowed). A's swing finds B where A looks, and A faces its camera while
// the sword is out.
void TestSword()
{
	Harness h( 48260, {}, {}, { { "test.mods", "sword" }, { "combat.max_health", "1000" } } );
	const ModSchema& schema = h.server.Schema();
	const int damage = schema.FindEvent( "combat.damage" ), blocked = schema.FindEvent( "sword.blocked" ),
			  parried = schema.FindEvent( "sword.parried" ), hit = schema.FindEvent( "sword.hit" );
	const ActionBits block = schema.ActionMask( "use2" );
	CHECK( damage >= 0 && blocked >= 0 && parried >= 0 && hit >= 0 && block != 0 );
	if ( damage < 0 )
	{
		return;
	}
	Simulation& server = h.server.Sim();
	h.AddBot();
	h.AddBot();
	Bot& a = h.bots[0];
	Bot& b = h.bots[1];
	// Which slot the sword is in (each life starts with one: its scene's slot 6, or the next free).
	auto swordSlot = [&]( uint32_t player ) {
		for ( uint8_t i = 0; i < 16; ++i )
		{
			const uint32_t item = server.SlotItem( player, i );
			const flecs::entity e = item != 0 ? server.FindEntity( item ) : flecs::entity();
			const HeldItem* held = e.is_valid() ? e.try_get<HeldItem>() : nullptr;
			if ( held != nullptr && held->kind < schema.itemKinds.size() && schema.itemKinds[held->kind] == "sword.blade" )
			{
				return int( i );
			}
		}
		return -1;
	};
	auto look = [&]( uint32_t me, uint32_t it, PlayerInput& in, bool walk ) {
		const Transform* at = me != 0 ? server.EntityTransform( me ) : nullptr;
		const Transform* to = it != 0 ? server.EntityTransform( it ) : nullptr;
		if ( at != nullptr && to != nullptr )
		{
			const float dx = to->position.x - at->position.x, dz = to->position.z - at->position.z;
			in.cameraYaw = detmath::RadiansToYaw( std::atan2( dx, dz ) );
			in.moveForward = walk && dx * dx + dz * dz > 1.6f * 1.6f ? 127 : 0;
		}
	};
	const uint32_t swings[3] = { 400, 600, 800 };
	// (Found by the server's tick observer: the scripts read only what it wrote.)
	int slots[2] = { -1, -1 };
	a.script = [&]( uint32_t tick ) {
		PlayerInput in;
		const uint32_t me = server.PlayerNetId( a.client->Slot() ), it = server.PlayerNetId( b.client->Slot() );
		look( me, it, in, true );
		if ( tick >= 250 && slots[0] >= 0 )
		{
			in.intent = uint8_t( SlotIntent::Select );
			in.intentA = uint8_t( slots[0] );
			in.intentSeq = 1;
		}
		for ( uint32_t at : swings )
		{
			in.actions |= tick >= at && tick < at + 3 ? kKeyUse : 0;
		}
		return in;
	};
	b.script = [&]( uint32_t tick ) {
		PlayerInput in;
		const uint32_t me = server.PlayerNetId( b.client->Slot() ), it = server.PlayerNetId( a.client->Slot() );
		look( me, it, in, false );
		if ( tick >= 250 && slots[1] >= 0 )
		{
			in.intent = uint8_t( SlotIntent::Select );
			in.intentA = uint8_t( slots[1] );
			in.intentSeq = 1;
		}
		// Held from well before the second swing; raised just before the third lands (its strike is
		// 0.4 s after the press: the hit is said about 30 ticks after it, and heard the tick after).
		const bool held = ( tick >= swings[1] - 60 && tick < swings[1] + 80 ) || ( tick >= swings[2] + 22 && tick < swings[2] + 80 );
		in.actions |= held ? block : 0;
		return in;
	};
	std::vector<int32_t> damages;
	int counts[2] = { 0, 0 };
	int hits = 0;
	bool stunned = false, facing = false;
	uint32_t seen = 0;
	h.server.SetTickObserver( [&] {
		const SimGlobals& g = server.Globals();
		const uint32_t victim = server.PlayerNetId( b.client->Slot() ), attacker = server.PlayerNetId( a.client->Slot() );
		slots[0] = attacker != 0 ? swordSlot( attacker ) : -1;
		slots[1] = victim != 0 ? swordSlot( victim ) : -1;
		for ( ; seen < g.modEventCount; ++seen )
		{
			const ModEventRecord& e = g.modEvents[seen % kModEventHistory];
			if ( int( e.type ) == damage && e.netIdB == victim )
			{
				damages.push_back( e.value );
			}
			counts[0] += int( e.type ) == blocked ? 1 : 0;
			counts[1] += int( e.type ) == parried ? 1 : 0;
			hits += int( e.type ) == hit ? 1 : 0;
		}
		// (Stunned: a status, M288.)
		const int stun = schema.FindStatus( "stunned" );
		if ( stun >= 0 && attacker != 0 && server.FindEntity( attacker ).is_valid() )
		{
			stunned = stunned || HasMotionStatus( server.GetMotionState( server.FindEntity( attacker ) ), stun, server.Tick() );
		}
		const Character* c = server.PlayerCharacter( a.client->Slot() );
		facing = facing || ( c != nullptr && c->faceCamera != 0 );
	} );
	h.RunUntil( 16.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	std::string list;
	for ( int32_t d : damages )
	{
		list += " " + std::to_string( d );
	}
	std::printf( "    swings that found B %d; B's damage:%s; blocked %d, parried %d; A stunned %d, faced its camera %d\n", hits, list.c_str(), counts[0],
				 counts[1], int( stunned ), int( facing ) );
	CHECK( hits == 3 );
	CHECK( damages == std::vector<int32_t>( { 30, 6 } ) );
	CHECK( counts[0] == 1 && counts[1] == 1 && stunned && facing );
	CHECK( a.client->GetStats().desyncs == 0 && b.client->GetStats().desyncs == 0 );
}

// Bots (M281): the bots mod fills a game of two teams up to four players. A person (standing still)
// joins; three bots join after it, a second apart, named, and the teams are two and two. They find
// their enemies and fight with the brawl kit or the sword: in 20 s their hits do damage, and someone
// falls. A second person joins: a bot leaves. The people's games never disagree with the server.
// Names declared in a mod's sheets (M286): declared for the mod after its C++, the C++'s found
// again, one with another type a mistake said with the sheet's path and line.
void TestSheetDeclarations()
{
	mods::Declarations declare;
	declare.BeginMod( "test" );
	declare.Field( "test.x", BoardType::Int );
	declare.DeclareSheet( "prefabs/t.cbsheet", "cbsheet 2\nitem test.thing\n# a sheet\ntuning\n\tdamage 25 hp\nstate\n\trounds int = 3\n"
											   "state of owner\n\tx float\n\ty bool shared\nstate of world\n\tround int\ninputs\n\tgo = key G\n"
											   "events\n\te everyone\n" );
	const ModSchema& schema = declare.Schema();
	const BoardField* y = schema.FindField( "test.y" );
	const BoardField* round = schema.FindField( "test.round" );
	const ModAction* go = schema.FindAction( "go" );
	CHECK( y != nullptr && y->type == BoardType::Bool && y->shared && y->scope == BoardScope::Entity );
	CHECK( round != nullptr && round->scope == BoardScope::Global );
	CHECK( schema.FindField( "test.rounds" ) == nullptr ); // (an item's own: baked with the item)
	CHECK( schema.FindEvent( "test.e" ) >= 0 && go != nullptr && go->key == "G" );
	CHECK( schema.FindField( "test.damage" ) == nullptr ); // (a param: the item's property)
	bool said = false;
	for ( const std::string& e : declare.Errors() )
	{
		said = said || ( e.find( "test.x" ) != std::string::npos && e.find( "prefabs/t.cbsheet line 9" ) != std::string::npos );
	}
	CHECK( declare.Errors().size() == 1 && said );
	// A timer (M287): the C++'s float of that name becomes one.
	mods::Declarations timed;
	timed.BeginMod( "test" );
	timed.Field( "test.cool", BoardType::Float );
	timed.DeclareSheet( "prefabs/c.cbsheet", "cbsheet 2\nitem test.c\nstate of owner\n\tcool timer\nstate of world\n\tround timer\n" );
	CHECK( timed.Errors().empty() && timed.Schema().FindField( "test.cool" )->timer && timed.Schema().FindField( "test.round" )->timer &&
		   timed.Schema().FindField( "test.round" )->scope == BoardScope::Global );
	// A sheet's own mistake, with its path.
	mods::Declarations again;
	again.BeginMod( "test" );
	again.DeclareSheet( "prefabs/h.cbsheet", "cbsheet 2\nitem test.h\nstate of owner\n\tz int maybe\n" );
	CHECK( again.Errors().size() == 1 && again.Errors()[0].find( "prefabs/h.cbsheet line 4" ) != std::string::npos );
	// A sheet of version 0 or 1 is refused: the server says which, and does not start.
	mods::Declarations old;
	old.BeginMod( "test" );
	old.DeclareSheet( "prefabs/o.cbsheet", "on test.e\n    sound res://x.wav\n" );
	old.DeclareSheet( "prefabs/empty.cbsheet", "\n# nothing yet\n" );
	old.DeclareSheet( "prefabs/one.cbsheet", "cbsheet 1\nfield test.x int\n" );
	CHECK( old.Errors().size() == 2 && old.Errors()[0].find( "prefabs/o.cbsheet: a sheet's first line says its version" ) != std::string::npos &&
		   old.Errors()[1].find( "prefabs/one.cbsheet: a sheet of version 1 is no longer read" ) != std::string::npos );
}

// M291: every sheet test of the mods (server_mods/*/client/**/*.cbtest), as cb_sheet test runs them,
// each on a server of its own, headless. What failed, by file and line.
void TestSheetTests()
{
	namespace fs = std::filesystem;
	const std::string root = CB_SOURCE_DIR;
	std::vector<std::string> files;
	for ( const fs::directory_entry& e : fs::recursive_directory_iterator( root + "/server_mods" ) )
	{
		const std::string path = e.path().generic_string();
		if ( e.is_regular_file() && e.path().extension() == ".cbtest" && path.find( "/.godot/" ) == std::string::npos )
		{
			files.push_back( path );
		}
	}
	std::sort( files.begin(), files.end() );
	int tests = 0, failed = 0;
	for ( const std::string& file : files )
	{
		std::vector<SheetTestResult> results;
		std::string error;
		const bool read = RunSheetTests( file, root, results, error );
		CHECK( read );
		if ( read == false )
		{
			std::printf( "    %s\n", error.c_str() );
			continue;
		}
		for ( const SheetTestResult& r : results )
		{
			++tests;
			failed += r.passed ? 0 : 1;
			for ( const std::string& why : r.failures )
			{
				std::printf( "    %s\n", why.c_str() );
			}
		}
	}
	std::printf( "    %zu files, %d tests, %d failed\n", files.size(), tests, failed );
	CHECK( files.size() >= 14 && failed == 0 );
}

void TestBots()
{
	Harness h( 48270, {}, {}, { { "test.mods", "brawl,sword,teams,deathmatch,bots" }, { "bots.fill", "4" }, { "teams.count", "2" } } );
	const ModSchema& schema = h.server.Schema();
	const int damage = schema.FindEvent( "combat.damage" );
	const BoardField* team = schema.FindField( "team.id" );
	const BoardField* deaths = schema.FindField( "combat.deaths" );
	CHECK( damage >= 0 && team != nullptr && deaths != nullptr );
	if ( damage < 0 || team == nullptr || deaths == nullptr )
	{
		return;
	}
	Simulation& server = h.server.Sim();
	// The kit's skills that wait out a cooldown (M297: a bot asks the motion whether it is ready).
	const int skills[3] = { schema.FindEvent( "brawl.dash_strike.started" ), schema.FindEvent( "brawl.uppercut.started" ),
							schema.FindEvent( "brawl.slam.started" ) };
	auto still = []( uint32_t ) { return PlayerInput{}; };
	h.AddBot().script = still;
	auto botSlots = [&] {
		std::vector<PlayerSlot> out;
		for ( int i = 0; i < 16; ++i )
		{
			if ( h.server.IsBot( PlayerSlot( i ) ) )
			{
				out.push_back( PlayerSlot( i ) );
			}
		}
		return out;
	};
	int fromBots = 0, dealt = 0, skillsUsed = 0;
	uint32_t seen = 0;
	h.server.SetTickObserver( [&] {
		const SimGlobals& g = server.Globals();
		for ( ; seen < g.modEventCount; ++seen )
		{
			const ModEventRecord& e = g.modEvents[seen % kModEventHistory];
			int by = -1;
			for ( int i = 0; i < 16 && e.netIdA != 0; ++i )
			{
				by = server.PlayerNetId( PlayerSlot( i ) ) == e.netIdA ? i : by;
			}
			if ( int( e.type ) == damage && by >= 0 && h.server.IsBot( PlayerSlot( by ) ) )
			{
				fromBots += 1;
				dealt += e.value;
			}
			const bool skill = int( e.type ) == skills[0] || int( e.type ) == skills[1] || int( e.type ) == skills[2];
			skillsUsed += skill && by >= 0 && h.server.IsBot( PlayerSlot( by ) ) ? 1 : 0;
		}
	} );
	h.RunUntil( 5.0 );
	const std::vector<PlayerSlot> joined = botSlots();
	std::string names;
	int sizes[3] = { 0, 0, 0 };
	for ( int i = 0; i < 16; ++i )
	{
		const uint32_t id = server.PlayerNetId( PlayerSlot( i ) );
		const int32_t t = id != 0 ? server.BoardValue( id, team->slot ) : 0;
		sizes[std::clamp( t, 0, 2 )] += id != 0 ? 1 : 0;
	}
	for ( PlayerSlot s : joined )
	{
		names += " \"" + h.bots[0].client->Names()[s] + "\"";
	}
	h.RunUntil( 25.0 );
	int fell = 0;
	for ( int i = 0; i < 16; ++i )
	{
		const uint32_t id = server.PlayerNetId( PlayerSlot( i ) );
		fell += id != 0 ? server.BoardValue( id, deaths->slot ) : 0;
	}
	h.AddBot().script = still;
	h.RunUntil( 29.0 );
	h.server.SetTickObserver( {} );
	const size_t afterSecond = botSlots().size();
	h.Report();
	std::printf( "    bots after 5 s: %zu (%s), teams %d and %d (none %d); in 20 s their hits %d (%d damage), skills used %d, deaths %d; a "
				 "second person: %zu bots\n",
				 joined.size(), names.c_str(), sizes[1], sizes[2], sizes[0], fromBots, dealt, skillsUsed, fell, afterSecond );
	CHECK( joined.size() == 3 && names.find( "\"Bot 1\"" ) != std::string::npos && names.find( "\"Bot 3\"" ) != std::string::npos );
	CHECK( sizes[1] == 2 && sizes[2] == 2 );
	CHECK( fromBots >= 5 && dealt > 0 && fell >= 1 );
	CHECK( skillsUsed >= 2 ); // (5 in each run: a skill is pressed when its motion is ready)
	CHECK( afterSecond == 2 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// A fused grenade across the wire, behind 100 ms: the frag mod's grenade is thrown from the hand like
// the impact one, bounces off the floor without going off, and when its time is up (2.5 s after it
// left the hand) the simulation says frag.grenade.expired where it is, with who threw it, and
// removes it, on the client on the same tick as on the server; its sheet sets it off there, on that
// tick (frag.cbsheet: a motion the grenade owns), and the mod's C++ hurts who is near.
void TestFrag()
{
	const uint32_t throwAt = 300;
	const std::string root = CB_SOURCE_DIR;
	Harness h( 47883, {}, {}, {}, [&]( ServerOptions& options ) {
		std::string error, warnings;
		options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
		options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
			return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
		};
	} );
	const ModSchema& schema = h.server.Schema();
	const ActionBits throwKey = UseKey( schema, "frag.grenade" ); // the frag's own key (H)
	int frag = schema.FindItemKind( "frag.grenade" );
	int expired = schema.FindEvent( "frag.grenade.expired" );
	int blast = schema.FindEvent( "frag.blast" );
	CHECK( frag >= 0 && expired >= 0 && blast >= 0 && schema.itemShapes[size_t( frag )].expiredEvent == uint16_t( expired ) );
	if ( frag < 0 || expired < 0 || blast < 0 )
	{
		return;
	}
	net::NetSimConfig link;
	link.latencyMs = 50;
	h.AddNetSim( 47884, link );
	Bot& bot = h.AddBot();

	// The grenade in the world at each tick (as the client first had it, and as the server had it),
	// and the expired events each saw.
	struct Seen
	{
		int count = 0;
		uint32_t netId = 0;
		b3Vec3 position = {};
		b3Vec3 velocity = {};
	};
	std::map<uint32_t, Seen> predicted, truth;
	std::map<uint32_t, ModEventRecord> predictedExpiry, trueExpiry;
	auto look = [&]( const Simulation& sim, std::map<uint32_t, Seen>& into, std::map<uint32_t, ModEventRecord>& expiries ) {
		if ( into.count( sim.Tick() ) != 0 )
		{
			return;
		}
		Seen seen;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const HeldItem* item = sim.FindEntity( r.netId ).try_get<HeldItem>();
			if ( item != nullptr && item->kind == uint16_t( frag ) && item->holder == 0 )
			{
				seen.count += 1;
				seen.netId = r.netId;
				seen.position = sim.EntityTransform( r.netId )->position;
				seen.velocity = sim.FindEntity( r.netId ).get<Velocity>().linear;
			}
		}
		into[sim.Tick()] = seen;
		const SimGlobals& g = sim.Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( int( e.type ) == expired )
			{
				expiries[e.tick] = e;
			}
		}
	};
	bot.script = [&]( uint32_t tick ) {
		GameClient& client = *bot.client;
		if ( client.Session() != nullptr && client.State() == ClientState::Playing )
		{
			look( client.Session()->Sim(), predicted, predictedExpiry );
		}
		PlayerInput in;
		in.cameraPitch = -5000; // down at the floor a few metres ahead: it bounces
		in.actions = tick >= throwAt && tick < throwAt + 4 ? throwKey : ActionBits( 0 );
		return in;
	};
	Simulation& server = h.server.Sim();
	uint32_t seenEvents = 0, blastTick = 0, blastBy = 0;
	b3Vec3 blastAt = {};
	// How many the player carries (one stack of up to three), by tick.
	std::map<uint32_t, int> stack;
	h.server.SetTickObserver( [&] {
		if ( bot.client->State() != ClientState::Playing )
		{
			return;
		}
		look( server, truth, trueExpiry );
		uint32_t me = server.PlayerNetId( bot.client->Slot() );
		int count = 0;
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			const HeldItem* item = server.FindEntity( r.netId ).try_get<HeldItem>();
			count += item != nullptr && item->holder == me && item->kind == uint16_t( frag ) ? int( StackOf( *item ) ) : 0;
		}
		stack[server.Tick()] = count;
		const SimGlobals& g = server.Globals();
		for ( ; seenEvents < g.modEventCount; ++seenEvents )
		{
			const ModEventRecord& e = g.modEvents[seenEvents % kModEventHistory];
			if ( int( e.type ) == blast && blastTick == 0 )
			{
				blastTick = e.tick;
				blastAt = e.point;
				blastBy = e.netIdA;
			}
		}
	} );
	h.RunUntil( 9.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	CHECK( bot.client->GetStats().desyncs == 0 );

	// Thrown from the hand at its clip's marker; then it lies in the world until its time is up.
	uint32_t leftAt = 0, goneAt = 0;
	bool bounced = false;
	for ( const auto& [tick, seen] : truth )
	{
		leftAt = leftAt == 0 && tick >= throwAt && seen.count == 1 ? tick : leftAt;
		goneAt = goneAt == 0 && leftAt != 0 && tick > leftAt && seen.count == 0 ? tick : goneAt;
		bounced |= leftAt != 0 && goneAt == 0 && seen.count == 1 && seen.velocity.y > 1.0f && tick > leftAt + 5;
	}
	uint32_t player = server.PlayerNetId( bot.client->Slot() );
	const ModEventRecord* fuse = trueExpiry.empty() ? nullptr : &trueExpiry.begin()->second;
	std::printf( "    left the hand %u ticks after the press; bounced %d; gone %.2f s after it left; its time up at tick %u (the thrower's %d); "
				 "the blast at tick %u, %.2f m from where it was\n",
				 leftAt - throwAt, int( bounced ), float( goneAt - leftAt ) / 60.0f, fuse != nullptr ? fuse->tick : 0u,
				 int( fuse != nullptr && fuse->netIdB == player ), blastTick, fuse != nullptr ? b3Distance( blastAt, fuse->point ) : -1.0f );
	CHECK( leftAt > throwAt + 10 && leftAt < throwAt + 25 && bounced );
	CHECK( goneAt >= leftAt + 149 && goneAt <= leftAt + 152 );
	CHECK( fuse != nullptr && trueExpiry.size() == 1 && fuse->netIdB == player && fuse->netIdA == truth[leftAt].netId );
	// The blast is its sheet's (owner item): on the tick its time is up, where it was, on every machine.
	CHECK( blastTick != 0 && fuse != nullptr && blastTick == fuse->tick && b3Distance( blastAt, fuse->point ) < 0.001f );
	// The client had all of it on the same ticks, at the same places, the first time it simulated
	// them: the flight, the bounces, and its time being up.
	int compared = 0, wrong = 0;
	for ( const auto& [tick, seen] : predicted )
	{
		auto it = truth.find( tick );
		if ( tick < throwAt || it == truth.end() )
		{
			continue;
		}
		compared += 1;
		wrong += seen.count != it->second.count || seen.netId != it->second.netId || b3Distance( seen.position, it->second.position ) != 0.0f ? 1 : 0;
	}
	bool sameExpiry = fuse != nullptr && predictedExpiry.count( fuse->tick ) == 1 && b3Distance( predictedExpiry[fuse->tick].point, fuse->point ) == 0.0f;
	std::printf( "    %d predicted ticks compared with the server's: %d differ; its time up predicted on the same tick %d\n", compared, wrong,
				 int( sameExpiry ) );
	CHECK( compared > 150 && wrong == 0 && sameExpiry );
	// Three to a stack: full before the throw, one fewer after, full again a refill later.
	std::printf( "    carried: %d before the throw, %d after it, %d a refill later\n", stack[throwAt - 1], stack[leftAt + 5], stack[leftAt + 80] );
	CHECK( stack[throwAt - 1] == 3 && stack[leftAt + 5] == 2 && stack[leftAt + 80] == 3 );
}

// The frag grenade breaks a wall (a breakable: a map template with pieces): thrown ahead at a wall
// of 8 x 4 bricks standing in its way. With a break radius bigger than the wall, its blast takes it
// all; with the default (half its blast's), it blows a hole: the bricks near it fly, the rest stand
// (static, held at the wall's foot), and, tick for tick, the client that predicted it has the same
// bricks standing where the server has them.
// The sandbox with a breakable wall of 8 x 4 bricks (held at its foot), `ahead` metres in front of
// the first player, written to `mapPath`. `first`: the wall's template (its bricks' is the next).
// `glue`: its bricks welded where they touch from the start (0: a static wall until broken).
void WriteBrickWallMap( const std::filesystem::path& mapPath, float ahead, uint32_t& first, float glue = 0.0f )
{
	LevelLayout map = GetLevelLayout();
	map.name = "wall";
	map.shapeSets.push_back( { { { 0.0f, 0.0f, 0.0f }, { 2.0f, 1.0f, 0.2f }, 0.0f, 0.0f, 0.0f, ShapeKind::Box } } );
	map.shapeSets.push_back( { { { 0.0f, 0.0f, 0.0f }, { 0.24f, 0.24f, 0.19f }, 0.0f, 0.0f, 0.0f, ShapeKind::Box } } );
	EntityTemplate wall;
	wall.name = "wall";
	AuthoredComponent body;
	body.id = Fnv32( "Body" );
	AuthoredField fixed;
	fixed.id = Fnv32( "type" );
	fixed.raw[0] = 0;
	body.fields.push_back( fixed );
	wall.components.push_back( body );
	wall.shapes = uint32_t( map.shapeSets.size() - 2 );
	first = uint32_t( map.templates.size() );
	for ( int row = 0; row < 4; ++row )
	{
		for ( int column = 0; column < 8; ++column )
		{
			TemplatePiece piece = { first + 1, { -1.75f + 0.5f * float( column ), -0.75f + 0.5f * float( row ), 0.0f } };
			piece.held = row == 0;
			wall.pieces.push_back( piece );
			const uint16_t i = uint16_t( row * 8 + column );
			if ( column < 7 )
			{
				wall.links.push_back( { i, uint16_t( i + 1 ) } );
			}
			if ( row < 3 )
			{
				wall.links.push_back( { i, uint16_t( i + 8 ) } );
			}
		}
	}
	EntityTemplate brick;
	brick.name = "brick";
	brick.shapes = uint32_t( map.shapeSets.size() - 1 );
	AuthoredComponent rubble;
	rubble.id = Fnv32( "Debris" );
	brick.components.push_back( rubble );
	wall.glue = glue;
	map.templates.push_back( wall );
	map.templates.push_back( brick );
	// `ahead` metres in front of where the first player stands, across its look (a brick's middle, not a
	// seam between two, straight ahead of it).
	const b3Vec3 spawn = map.spawnCenter;
	map.instances.push_back( { first, { spawn.x - 5.0f, 1.0f, spawn.z + ahead }, 0.0f, 0.0f } );
	QuantizeLayout( map );
	std::vector<uint8_t> bytes;
	SerializeMap( map, bytes );
	std::string error;
	CHECK( WriteMapFile( mapPath.string(), bytes, error ) );
}

void TestFragBreaks()
{
	const std::string root = CB_SOURCE_DIR;
	// Just in front of where the first player stands: its grenade hits it and goes off at its foot.
	const b3Vec3 spawn = GetLevelLayout().spawnCenter;
	std::filesystem::path mapPath = std::filesystem::temp_directory_path() / "cb_net_test_frag_wall.cbmap";
	uint32_t first = 0;
	WriteBrickWallMap( mapPath, 1.5f, first );

	// Bricks loose, and those standing (by NetId, where they are).
	struct Bricks
	{
		int walls = 0;
		int loose = 0;
		std::vector<std::pair<uint32_t, b3Vec3>> standing;
	};
	auto run = [&]( uint16_t port, const char* breakRadius, Bricks& server, bool moving = false ) {
		const uint32_t throwAt = 240;
		std::map<std::string, std::string> options;
		if ( breakRadius != nullptr )
		{
			options["frag.break_radius"] = breakRadius;
		}
		Harness h( port, {}, mapPath.string(), options, [&]( ServerOptions& options ) {
			std::string error, warnings;
			options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
			options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
				return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
			};
		} );
		const ActionBits throwKey = UseKey( h.server.Schema(), "frag.grenade" );
		net::NetSimConfig link;
		link.latencyMs = 50;
		h.AddNetSim( uint16_t( port + 1 ), link );
		Bot& bot = h.AddBot();
		bot.script = [&]( uint32_t tick ) {
			PlayerInput in;
			in.cameraPitch = -3000;
			in.actions = tick >= throwAt && tick < throwAt + 4 ? throwKey : ActionBits( 0 );
			return in;
		};
		auto bricks = [&]( const Simulation& sim ) {
			Bricks out;
			for ( const Simulation::EntityRef& r : sim.Entities() )
			{
				flecs::entity e = sim.FindEntity( r.netId );
				const TemplateRef* ref = e.try_get<TemplateRef>();
				out.walls += ref != nullptr && ref->index == first ? 1 : 0;
				if ( ref != nullptr && ref->index == first + 1 )
				{
					if ( e.has<WallPiece>() )
					{
						out.standing.push_back( { r.netId, e.get<Transform>().position } );
					}
					else
					{
						++out.loose;
					}
				}
			}
			return out;
		};
		uint32_t brokenAt = 0;
		b3Vec3 blastAt = {};
		const int blastEvent = h.server.Schema().FindEvent( "frag.blast" );
		h.server.SetTickObserver( [&] {
			const Simulation& sim = h.server.Sim();
			brokenAt = brokenAt == 0 && bricks( sim ).loose > 0 ? sim.Tick() : brokenAt;
			const SimGlobals& g = sim.Globals();
			for ( uint32_t k = 0; k < std::min<uint32_t>( g.modEventCount, kModEventHistory ); ++k )
			{
				const ModEventRecord& record = g.modEvents[( g.modEventCount - 1 - k ) % kModEventHistory];
				if ( int( record.type ) == blastEvent )
				{
					blastAt = record.point;
				}
			}
		} );
		h.RunUntil( 8.0 );
		h.server.SetTickObserver( {} );
		h.Report();
		server = bricks( h.server.Sim() );
		GameClient& client = *bot.client;
		const Bricks mine = client.Session() != nullptr ? bricks( client.Session()->Sim() ) : Bricks{ -1 };
		bool same = server.standing.size() == mine.standing.size();
		for ( size_t i = 0; same && i < server.standing.size(); ++i )
		{
			// (Glued bricks are bodies that may still move, and the client is a lead ahead: the same bricks,
			// and the checksums say the rest.)
			same = server.standing[i].first == mine.standing[i].first &&
				   ( moving || b3Distance( server.standing[i].second, mine.standing[i].second ) < 1e-5f );
		}
		std::printf( "    the blast at (%.2f %.2f %.2f); the wall at (%.2f %.2f %.2f)\n", blastAt.x, blastAt.y, blastAt.z, spawn.x - 5.0f, 1.0f, spawn.z + 1.5f );
		std::printf( "    break radius %s: the wall broke at tick %u (%.2f s after the throw); the server has %d wall, %d bricks loose, %d "
					 "standing; the client %d wall, %d loose, %d standing (%s); desyncs %u\n",
					 breakRadius != nullptr ? breakRadius : "default", brokenAt, float( brokenAt - throwAt ) / 60.0f, server.walls, server.loose,
					 int( server.standing.size() ), mine.walls, mine.loose, int( mine.standing.size() ), same ? "the same" : "not the same",
					 unsigned( client.GetStats().desyncs ) );
		CHECK( brokenAt > throwAt && server.walls == 0 && mine.walls == 0 && mine.loose == server.loose && same && client.GetStats().desyncs == 0 );
	};
	Bricks all, hole, glued;
	run( 47900, "12", all );
	CHECK( all.loose == 32 && all.standing.empty() );
	// A radius of its own, smaller than the default (half the blast's): the grenade lands a little
	// over half a metre short of the wall (it goes through its thrower since M246: characters touch
	// no body), where the default takes its whole foot and so all of it.
	run( 47902, "1.3", hole );
	CHECK( hole.loose > 0 && hole.standing.size() > 8 && hole.loose + int( hole.standing.size() ) == 32 );
	// Glued (its bricks bodies from the start, welded): the blast takes its foot and what is above,
	// held up only by welds, comes down by its own weight; the client has the same bricks still glued.
	WriteBrickWallMap( mapPath, 1.5f, first, 30000.0f );
	run( 47904, "3.5", glued, true );
	CHECK( glued.loose > 16 && glued.loose + int( glued.standing.size() ) == 32 );
	std::error_code ignored;
	std::filesystem::remove( mapPath, ignored );
}

// M216: characters per body. A test mod declares a second character (the mannequin's baked files with
// a capsule of its own: 0.5 m round, 3 m tall) and makes a player it on a press; the server and the
// bot's own simulation both run that body as it, its capsule standing on its feet, with no desync.
class ShapeshiftMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_shift";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_shift = declare.Action( "test.shift", "" );
		m_big = declare.Character( "test.big" );
	}
	void Tick( mods::Context& ctx ) override
	{
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( ctx.Pressed( PlayerSlot( slot ), m_shift ) )
			{
				ctx.SetCharacter( SlotTarget( PlayerSlot( slot ) ), m_big );
			}
		}
	}

private:
	mods::ActionHandle m_shift;
	mods::CharacterHandle m_big;
};

void TestCharacters()
{
	namespace fs = std::filesystem;
	const std::string root = CB_SOURCE_DIR;
	const fs::path dir = fs::temp_directory_path() / "cb_net_test_characters";
	fs::remove_all( dir );
	fs::create_directories( dir / ".cinderbox" / "characters" );
	fs::copy( root + "/godot/characters/mannequin", dir / ".cinderbox" / "characters" / "test.big", fs::copy_options::recursive );
	{
		std::ofstream cfg( dir / ".cinderbox" / "characters" / "test.big" / "anim.cfg", std::ios::app );
		cfg << "\ncapsule_radius = 0.5\ncapsule_height = 3\n";
	}
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<ShapeshiftMod>() );
	Harness h(
		47910, {}, {}, {},
		[&]( ServerOptions& options ) {
			options.loadCharacter = [dir]( const std::string&, const std::string& name, std::string& error, std::string& warnings ) {
				return LoadCharacterPackage( *CookedDir( dir.string() ), name, error, warnings );
			};
		},
		std::move( extra ) );
	const ModSchema& schema = h.server.Schema();
	CHECK( schema.characters.size() == 2 && schema.characters[1].name == "test.big" && schema.characters[1].radius == 0.5f &&
		   schema.characters[1].halfHeight == 1.0f && schema.characters[1].graph.empty() == false );
	const ActionBits shift = schema.ActionMask( "test.shift" );
	Bot& bot = h.AddBot();
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = tick >= 120 && tick < 125 ? shift : 0;
		return in;
	};
	h.RunUntil( 5.0 );
	h.Report();
	GameClient& client = *h.bots[0].client;
	Simulation& server = h.server.Sim();
	const uint32_t netId = server.PlayerNetId( client.Slot() );
	const flecs::entity body = server.FindEntity( netId );
	CHECK( body.is_valid() && server.CharacterOf( body ) == 1 );
	const Shape shape = body.is_valid() ? body.get<Shape>() : Shape{};
	std::printf( "    the server: the player is character %u, its capsule %.2f / %.2f, its centre %.2f m up\n", unsigned( server.CharacterOf( body ) ),
				 double( shape.halfExtents.x ), double( shape.halfExtents.y ), double( server.EntityTransform( netId )->position.y ) );
	CHECK( shape.halfExtents.x == 0.5f && shape.halfExtents.y == 1.0f );
	// Its feet on the ground: the centre the capsule's own height above it (1 + 1.5 - 0.02).
	CHECK( std::fabs( server.EntityTransform( netId )->position.y - 2.48f ) < 0.1f );
	RollbackSession* session = client.Session();
	CHECK( session != nullptr && session->Sim().CharacterOf( session->Sim().FindEntity( netId ) ) == 1 );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
	fs::remove_all( dir );
}

// A kind of several bodies (the vehicles mod's buggy: its wheels and seats, their joints) spawned by a mod:
// the server simulates it from the numbers it sends, so the games have the same car, falling, rolling.
class CarMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_car";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		const std::vector<EntityTemplate>& kinds = ctx.Map().templates;
		for ( uint32_t k = 0; k < kinds.size() && ctx.InWorld( 0 ) && m_spawned < 3; ++k )
		{
			if ( kinds[k].name == "vehicles.buggy" )
			{
				ctx.SpawnKind( k, { -6.0f + 4.0f * float( m_spawned ), 3.0f, 5.0f }, 0.4f, { 2.0f, 0.0f, 1.0f }, 0, 0 );
				++m_spawned;
			}
		}
	}

private:
	int m_spawned = 0;
};

void TestModKindSpawned()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<CarMod>() );
	Harness h( 47791, {}, {}, {}, {}, std::move( extra ) );
	h.AddBot();
	h.RunUntil( 5.0 );
	h.Report();
	int wheels = 0;
	for ( const auto& r : h.server.Sim().Entities() )
	{
		wheels += flecs::entity( h.server.Sim().World(), r.entity ).has<WheelRole>() ? 1 : 0;
	}
	CHECK( wheels >= 12 );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 && h.bots[0].client->GetStats().checksumsVerified > 0 );
}

// M219: a server whose own character is not a humanoid (the critter), and a mod's character with
// no first-person camera. The schema says the critter falls as no ragdoll and fits no humanoid
// pack; a test mod kills a critter asking for a ragdoll and none is made, on the server or the
// bot's simulation; another bot made the camera-less character looks in first person and is seen
// from behind on the server as in its own simulation (it does not turn to the camera). No desyncs.
class AnySkeletonMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_any_skeleton";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_die = declare.Action( "test.die", "" );
		m_blind = declare.Action( "test.blind", "" );
		m_character = declare.Character( "test.blind" );
	}
	void Tick( mods::Context& ctx ) override
	{
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( ctx.Pressed( PlayerSlot( slot ), m_die ) )
			{
				ctx.Kill( SlotTarget( PlayerSlot( slot ) ), true );
			}
			if ( ctx.Pressed( PlayerSlot( slot ), m_blind ) )
			{
				ctx.SetCharacter( SlotTarget( PlayerSlot( slot ) ), m_character );
			}
		}
	}

private:
	mods::ActionHandle m_die, m_blind;
	mods::CharacterHandle m_character;
};

void TestAnySkeleton()
{
	namespace fs = std::filesystem;
	const std::string root = CB_SOURCE_DIR;
	const fs::path dir = fs::temp_directory_path() / "cb_net_test_any_skeleton";
	fs::remove_all( dir );
	fs::create_directories( dir / ".cinderbox" / "characters" );
	// The mannequin without its first-person camera.
	fs::copy( root + "/godot/characters/mannequin", dir / ".cinderbox" / "characters" / "test.blind", fs::copy_options::recursive );
	{
		std::ifstream in( dir / ".cinderbox" / "characters" / "test.blind" / "anim.cfg" );
		std::string line, text;
		while ( std::getline( in, line ) )
		{
			text += line.rfind( "first_person", 0 ) == 0 || line.rfind( "eye", 0 ) == 0 ? std::string() : line + "\n";
		}
		in.close();
		std::ofstream( dir / ".cinderbox" / "characters" / "test.blind" / "anim.cfg" ) << text;
	}
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<AnySkeletonMod>() );
	Harness h(
		47912, {}, {}, {},
		[&]( ServerOptions& options ) {
			std::string error, warnings;
			options.character = LoadCharacterPackage( *SourceItem( "critter", "characters" ), "critter", error, warnings );
			CHECK( options.character != nullptr );
			options.loadCharacter = [dir]( const std::string&, const std::string& name, std::string& error, std::string& warnings ) {
				return LoadCharacterPackage( *CookedDir( dir.string() ), name, error, warnings );
			};
			options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
				return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
			};
		},
		std::move( extra ) );
	const ModSchema& schema = h.server.Schema();
	CHECK( schema.characters.size() == 2 && schema.animPacks.empty() == false );
	if ( schema.characters.size() != 2 )
	{
		return;
	}
	const CharacterInfo& critter = schema.characters[0];
	std::printf( "    the critter: ragdoll %s, first person %s, packs fitting %zu of %zu; test.blind: first person %s\n",
				 critter.ragdoll ? "yes" : "no", critter.firstPerson ? "yes" : "no",
				 size_t( std::count( critter.packs.begin(), critter.packs.end(), uint8_t( 1 ) ) ), critter.packs.size(),
				 schema.characters[1].firstPerson ? "yes" : "no" );
	CHECK( critter.ragdoll == false && critter.firstPerson && schema.characters[1].firstPerson == false && schema.characters[1].ragdoll );
	CHECK( schema.animPacks.empty() || ( critter.packs.size() == schema.animPacks.size() &&
										 std::count( critter.packs.begin(), critter.packs.end(), uint8_t( 1 ) ) == 0 ) );
	const ActionBits die = schema.ActionMask( "test.die" ), blind = schema.ActionMask( "test.blind" );
	Bot& dying = h.AddBot();
	dying.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.moveForward = tick > 60 && tick < 150 ? 127 : 0;
		in.actions = tick >= 180 && tick < 184 ? die : 0;
		return in;
	};
	Bot& looking = h.AddBot();
	looking.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = tick >= 60 && tick < 64 ? blind : 0;
		in.view = tick > 120 ? uint8_t( ViewMode::FirstPerson ) : uint8_t( ViewMode::ThirdPerson );
		in.cameraYaw = 16384;
		return in;
	};
	int ragdolls = 0;
	h.server.SetTickObserver( [&] {
		const Simulation& sim = h.server.Sim();
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			ragdolls += sim.FindEntity( r.netId ).has<Ragdoll>() ? 1 : 0;
		}
	} );
	h.RunUntil( 5.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	Simulation& server = h.server.Sim();
	GameClient& first = *h.bots[0].client;
	GameClient& second = *h.bots[1].client;
	const Character* killed = server.PlayerCharacter( first.Slot() );
	const Character* blindOne = server.PlayerCharacter( second.Slot() );
	const float camera = detmath::WrapAngle( detmath::YawToRadians( 16384 ) );
	std::printf( "    the killed critter dead %d, ragdolls seen %d; the camera-less body faces %.3f (its camera %.3f); desyncs %u and %u\n",
				 killed != nullptr ? int( killed->dead ) : -1, ragdolls, blindOne != nullptr ? double( blindOne->facingYaw ) : -9.0,
				 double( camera ), unsigned( first.GetStats().desyncs ), unsigned( second.GetStats().desyncs ) );
	CHECK( killed != nullptr && killed->dead && ragdolls == 0 );
	CHECK( blindOne != nullptr && server.CharacterOf( server.FindEntity( server.PlayerNetId( second.Slot() ) ) ) == 1 &&
		   std::fabs( blindOne->facingYaw - camera ) > 0.5f );
	CHECK( first.GetStats().desyncs == 0 && second.GetStats().desyncs == 0 && first.GetStats().checksumsVerified > 0 &&
		   second.GetStats().checksumsVerified > 0 );
	fs::remove_all( dir );
}

// M220: possession on a live server. A test mod spawns a body nobody drives when the game starts,
// and on a press the player possesses it (ctx.IdleBodies, ctx.Possess); later it spawns another
// and the player takes it at once (SpawnCharacter with a possessor). The server and the bot's own
// simulation agree on who drives what, the bodies left stand nobody's, and there are no desyncs.
class PossessMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_possess";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_take = declare.Action( "test.take", "" );
		m_become = declare.Action( "test.become", "" );
	}
	void Tick( mods::Context& ctx ) override
	{
		if ( m_spawned == false )
		{
			m_spawned = true;
			const b3Vec3 spawn = GetLevelLayout().spawnCenter;
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ spawn.x + 3.0f, spawn.y, spawn.z }, 0.0f );
		}
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( ctx.Pressed( PlayerSlot( slot ), m_take ) )
			{
				const std::vector<uint32_t> free = ctx.IdleBodies();
				if ( free.empty() == false )
				{
					ctx.Possess( PlayerSlot( slot ), free.front() );
				}
			}
			if ( ctx.Pressed( PlayerSlot( slot ), m_become ) )
			{
				const b3Vec3 spawn = GetLevelLayout().spawnCenter;
				ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ spawn.x - 3.0f, spawn.y, spawn.z }, 1.0f, PlayerSlot( slot ) );
			}
		}
	}

private:
	mods::ActionHandle m_take, m_become;
	bool m_spawned = false;
};

void TestPossession()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<PossessMod>() );
	// (A view file of it, for watching in the game: CB_POSSESSION_VIEW names where.)
	const char* viewPath = std::getenv( "CB_POSSESSION_VIEW" );
	Harness h( 47914, {}, {}, {}, [&]( ServerOptions& options ) { options.recordViewPath = viewPath != nullptr ? viewPath : ""; }, std::move( extra ) );
	const ModSchema& schema = h.server.Schema();
	const ActionBits take = schema.ActionMask( "test.take" ), become = schema.ActionMask( "test.become" );
	Bot& bot = h.AddBot();
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = tick >= 120 && tick < 124 ? take : tick >= 240 && tick < 244 ? become : 0;
		in.moveForward = tick > 150 && tick < 230 ? 127 : 0;
		return in;
	};
	h.RunUntil( 6.0 );
	h.Report();
	GameClient& client = *h.bots[0].client;
	Simulation& server = h.server.Sim();
	RollbackSession* session = client.Session();
	const uint32_t now = server.PlayerNetId( client.Slot() );
	int idle = 0;
	for ( const Simulation::EntityRef& r : server.Entities() )
	{
		idle += server.FindEntity( r.netId ).has<IdleBody>() ? 1 : 0;
	}
	std::printf( "    the player drives %u now; bodies nobody drives: %d; desyncs %u, checksums %u\n", now, idle, unsigned( client.GetStats().desyncs ),
				 unsigned( client.GetStats().checksumsVerified ) );
	// Its first body and the one it took first stand nobody's; it drives the last one spawned for it.
	CHECK( idle == 2 && server.FindEntity( now ).has<Character>() && session != nullptr && session->Sim().PlayerNetId( client.Slot() ) == now );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
}

// M221: the possess mod on a live server, on the sandbox's props. The bot takes the nearest body
// (a prop), walks it about, then takes the nearest other: the server and its own simulation agree
// on what it drives, and there are no desyncs.
void TestPossessProp()
{
	const char* viewPath = std::getenv( "CB_POSSESS_VIEW" ); // (a view file of it, for the game)
	Harness h( 47916, {}, {}, { { "test.mods", "possess" } },
			   [&]( ServerOptions& options ) { options.recordViewPath = viewPath != nullptr ? viewPath : ""; } );
	const ActionBits take = h.server.Schema().ActionMask( "possess.nearest" );
	CHECK( take != 0 );
	Bot& bot = h.AddBot();
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = ( tick >= 90 && tick < 94 ) || ( tick >= 330 && tick < 334 ) ? take : 0;
		in.moveForward = tick > 120 && tick < 300 ? 127 : 0;
		in.cameraYaw = uint16_t( tick * 40 );
		return in;
	};
	uint32_t firstTaken = 0;
	h.server.SetTickObserver( [&] {
		const Simulation& sim = h.server.Sim();
		if ( sim.Tick() == 200 )
		{
			firstTaken = sim.PlayerNetId( 0 );
		}
	} );
	h.RunUntil( 7.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	GameClient& client = *h.bots[0].client;
	Simulation& server = h.server.Sim();
	const uint32_t now = server.PlayerNetId( client.Slot() );
	const flecs::entity first = server.FindEntity( firstTaken );
	std::printf( "    first it drove %u (%s), now %u (%s); desyncs %u, checksums %u\n", firstTaken,
				 first.is_valid() && first.has<DrivenProp>() == false && first.has<Spawned>() ? "a prop again" : "?", now,
				 server.FindEntity( now ).has<DrivenProp>() ? "a prop" : "a character's body", unsigned( client.GetStats().desyncs ),
				 unsigned( client.GetStats().checksumsVerified ) );
	CHECK( first.is_valid() && first.has<Spawned>() && first.has<DrivenProp>() == false && now != firstTaken );
	CHECK( client.Session() != nullptr && client.Session()->Sim().PlayerNetId( client.Slot() ) == now );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
}

// Found in roadmap step 1 (after M234): the inventory mod kept what a life started with by the
// player's slot, not by its body. A player who took another body and came back had its own starting
// items forgotten, so its death dropped them as loot beside the next life's new ones. The bot takes
// the body a test mod spawned, takes its own back, and dies: the bat its body started with goes with
// it, and the next life gets one of its own.
class BodyKitMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_body_kit";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_take = declare.Action( "test.take", "" );
		m_die = declare.Action( "test.die", "" );
		m_damage = declare.Event( "combat.damage" );
	}
	void Tick( mods::Context& ctx ) override
	{
		if ( m_spawned == false )
		{
			m_spawned = true;
			const b3Vec3 spawn = GetLevelLayout().spawnCenter;
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ spawn.x + 3.0f, spawn.y, spawn.z }, 0.0f );
		}
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( ctx.Pressed( PlayerSlot( slot ), m_take ) )
			{
				const std::vector<uint32_t> idle = ctx.IdleBodies();
				if ( idle.empty() == false )
				{
					ctx.Possess( PlayerSlot( slot ), idle.front() );
				}
			}
			if ( ctx.Pressed( PlayerSlot( slot ), m_die ) )
			{
				// A death as a game has one: the combat mod's, so it brings the player back too.
				const uint32_t body = ctx.PlayerNetId( PlayerSlot( slot ) );
				ctx.Emit( m_damage, body, body, 1000, b3Vec3{ 0.0f, 0.0f, 0.0f }, b3Vec3{ 0.0f, 0.0f, 0.0f } );
			}
		}
	}

private:
	mods::ActionHandle m_take, m_die;
	mods::EventHandle m_damage;
	bool m_spawned = false;
};

void TestInventoryBodies()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<BodyKitMod>() );
	Harness h( 47944, {}, {}, {}, {}, std::move( extra ) );
	const ModSchema& schema = h.server.Schema();
	const ActionBits take = schema.ActionMask( "test.take" ), die = schema.ActionMask( "test.die" );
	const int batKind = schema.FindItemKind( "melee.bat" );
	CHECK( take != 0 && die != 0 && batKind >= 0 );
	Bot& bot = h.AddBot();
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = ( tick >= 120 && tick < 124 ) || ( tick >= 240 && tick < 244 ) ? take : ( tick >= 380 && tick < 384 ) ? die : 0;
		return in;
	};
	Simulation& server = h.server.Sim();
	auto batOf = [&]( uint32_t holder ) {
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			const HeldItem* item = flecs::entity( server.World(), r.entity ).try_get<HeldItem>();
			if ( item != nullptr && holder != 0 && item->holder == holder && int( item->kind ) == batKind )
			{
				return r.netId;
			}
		}
		return uint32_t( 0 );
	};
	// The body it starts in; whether it left it and came back; the bat that body carried just before
	// it died; and that bat a second after the death.
	uint32_t first = 0, bat = 0, deathTick = 0;
	bool left = false, back = false, batGone = false, batLying = false, nextLifeBat = false;
	h.server.SetTickObserver( [&] {
		const uint32_t body = server.PlayerNetId( 0 );
		const flecs::entity e = server.FindEntity( body );
		const Character* c = e.is_valid() ? e.try_get<Character>() : nullptr;
		if ( first == 0 && body != 0 && c != nullptr )
		{
			first = body;
		}
		left |= first != 0 && body != 0 && body != first;
		back |= left && body == first;
		if ( back && c != nullptr && c->dead == 0 && deathTick == 0 )
		{
			bat = batOf( body );
		}
		if ( back && c != nullptr && c->dead != 0 && deathTick == 0 )
		{
			deathTick = server.Tick();
		}
		if ( deathTick != 0 && server.Tick() == deathTick + 60 && bat != 0 )
		{
			const flecs::entity b = server.FindEntity( bat );
			const HeldItem* item = b.is_valid() ? b.try_get<HeldItem>() : nullptr;
			batGone = b.is_valid() == false;
			batLying = item != nullptr && item->holder == 0;
		}
		nextLifeBat |= deathTick != 0 && c != nullptr && c->dead == 0 && batOf( body ) != 0;
	} );
	h.RunUntil( 12.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	GameClient& client = *h.bots[0].client;
	std::printf( "    left its body %d, back %d; its bat %u before it died (tick %u): %s; the next life's bat %d; desyncs %u, checksums %u\n",
				 int( left ), int( back ), bat, deathTick, batGone ? "gone" : batLying ? "LYING IN THE WORLD" : "?", int( nextLifeBat ),
				 unsigned( client.GetStats().desyncs ), unsigned( client.GetStats().checksumsVerified ) );
	CHECK( left && back && bat != 0 && deathTick != 0 );
	CHECK( batGone && batLying == false );
	CHECK( nextLifeBat );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
}

// M222: an NPC on a live server. A test mod spawns a body when the game starts and drives it in a
// square (forward, its look turned a quarter every second): the bot's own simulation predicts it
// with its last input and agrees (no desyncs); the mod sends only the changes; a shot at it through
// the server's hit tests hits it by its hitboxes (a zone).
class NpcMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_npc";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		const b3Vec3 spawn = GetLevelLayout().spawnCenter;
		if ( m_body == 0 )
		{
			if ( m_asked == false )
			{
				m_asked = true;
				ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ spawn.x + 4.0f, spawn.y, spawn.z + 4.0f }, 0.0f );
			}
			const std::vector<uint32_t> free = ctx.IdleBodies();
			m_body = free.empty() ? 0 : free.front();
			return;
		}
		++m_ticks;
		PlayerInput in;
		in.moveForward = 100;
		in.cameraYaw = uint16_t( ( m_ticks / 60 ) * 16384 );
		PlayerInput before;
		const bool driven = ctx.DrivenByMod( m_body, &before );
		if ( driven == false || ( before == in ) == false )
		{
			++m_sent;
		}
		ctx.Drive( m_body, in );
		if ( m_ticks == 200 )
		{
			// A shot at it, from 6 m off, through the server's hit tests.
			const Transform* t = ctx.EntityTransform( m_body );
			RayHit hit;
			const b3Vec3 from = { t->position.x - 6.0f, t->position.y, t->position.z };
			m_hit = ctx.CastRay( from, b3Vec3{ 12.0f, 0.0f, 0.0f }, 0, hit ) && hit.netId == m_body && hit.zone != nullptr;
			m_zone = hit.zone != nullptr ? hit.zone : "";
		}
	}

	uint32_t m_body = 0;
	uint32_t m_ticks = 0;
	uint32_t m_sent = 0;
	bool m_asked = false;
	bool m_hit = false;
	std::string m_zone;
};

void TestNpc()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	auto mod = std::make_unique<NpcMod>();
	NpcMod* npc = mod.get();
	extra.push_back( std::move( mod ) );
	const std::string root = CB_SOURCE_DIR;
	Harness h( 47918, {}, {}, {},
			   [&]( ServerOptions& options ) {
				   std::string error, warnings;
				   options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
				   const char* view = std::getenv( "CB_NPC_VIEW" ); // (a view file of it, for the game)
				   options.recordViewPath = view != nullptr ? view : "";
			   },
			   std::move( extra ) );
	h.AddBot();
	h.RunUntil( 6.0 );
	h.Report();
	GameClient& client = *h.bots[0].client;
	Simulation& server = h.server.Sim();
	const flecs::entity body = server.FindEntity( npc->m_body );
	const Transform* at = server.EntityTransform( npc->m_body );
	std::printf( "    the NPC %u: driven %d, at (%.1f, %.1f); %u inputs sent in %u ticks; the shot %s (%s); desyncs %u, checksums %u\n",
				 npc->m_body, int( body.has<ModDriven>() ), at != nullptr ? double( at->position.x ) : 0.0, at != nullptr ? double( at->position.z ) : 0.0,
				 npc->m_sent, npc->m_ticks, npc->m_hit ? "hit it" : "missed", npc->m_zone.c_str(), unsigned( client.GetStats().desyncs ),
				 unsigned( client.GetStats().checksumsVerified ) );
	CHECK( body.is_valid() && body.has<ModDriven>() && body.has<Character>() );
	CHECK( npc->m_sent > 0 && npc->m_sent < npc->m_ticks / 30 );
	CHECK( npc->m_hit );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
	RollbackSession* session = client.Session();
	CHECK( session != nullptr && session->Sim().FindEntity( npc->m_body ).has<ModDriven>() );
}

// Found after M222: leaving a body after firing the cannon crashed the server. The bot fires, then
// takes over the nearest body while the ball flies, and again once it has landed.
void TestLeaveAfterFiring()
{
	const std::string root = CB_SOURCE_DIR;
	Harness h( 47920, {}, {}, { { "test.mods", "cannon,possess" } }, [&]( ServerOptions& options ) {
		std::string error, warnings;
		options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
	} );
	const ActionBits fire = UseKey( h.server.Schema(), "cannon.cannon" );
	const ActionBits take = h.server.Schema().ActionMask( "possess.nearest" );
	CHECK( fire != 0 && take != 0 );
	Bot& bot = h.AddBot();
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = ( tick >= 120 && tick < 124 ) ? fire : ( tick >= 126 && tick < 130 ) || ( tick >= 300 && tick < 304 ) ? take : 0;
		return in;
	};
	h.RunUntil( 7.0 );
	h.Report();
	GameClient& client = *h.bots[0].client;
	std::fprintf( stderr, "    desyncs %u, checksums %u\n", unsigned( client.GetStats().desyncs ), unsigned( client.GetStats().checksumsVerified ) );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
	// The body it drives now carries the player's health and deaths (the combat mod's), as its first did.
	Simulation& server = h.server.Sim();
	auto field = [&]( const char* name ) {
		for ( const BoardField& f : h.server.Schema().fields )
		{
			if ( f.name == name )
			{
				const flecs::entity body = server.FindEntity( server.PlayerNetId( client.Slot() ) );
				return server.HasBoard( body ) ? server.GetBoard( body ).values[f.slot] : -1;
			}
		}
		return -2;
	};
	std::fprintf( stderr, "    on its new body: combat.health %d, combat.deaths %d\n", field( "combat.health" ), field( "combat.deaths" ) );
	CHECK( field( "combat.health" ) == 100 && field( "combat.deaths" ) == 0 );
}

// Found after M222 (hunting bugs): everything at once. Every mod, the ones off by default too;
// three bots pressing every action, slot keys and intents, jumping, turning, changing views and
// possessing what is near, on a seeded random script; a test mod spawning bodies, driving them at
// random (NPCs), giving them back, killing players and NPCs with and without ragdolls and
// respawning them. No crash, no desyncs.
class ChaosMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_chaos";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		++m_ticks;
		const b3Vec3 spawn = GetLevelLayout().spawnCenter;
		auto random = [&]( uint32_t n ) { return uint32_t( ctx.Random() % n ); };
		if ( m_ticks % 90 == 0 && m_spawned < 6 )
		{
			++m_spawned;
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ spawn.x + float( random( 9 ) ) - 4.0f, spawn.y + 1.0f, spawn.z + float( random( 9 ) ) },
								float( random( 6 ) ) );
		}
		// Bodies nobody drives: some are driven.
		for ( uint32_t body : ctx.IdleBodies() )
		{
			if ( random( 30 ) == 0 )
			{
				PlayerInput in;
				in.moveForward = int8_t( random( 255 ) ) ;
				in.moveRight = int8_t( random( 255 ) );
				in.cameraYaw = uint16_t( random( 65536 ) );
				ctx.Drive( body, in );
				m_npcs.push_back( body );
			}
		}
		for ( size_t i = 0; i < m_npcs.size(); ++i )
		{
			const uint32_t npc = m_npcs[i];
			if ( ctx.DrivenByMod( npc ) == false )
			{
				continue;
			}
			const uint32_t roll = random( 400 );
			if ( roll < 8 )
			{
				PlayerInput in;
				in.moveForward = int8_t( random( 255 ) );
				in.cameraYaw = uint16_t( random( 65536 ) );
				in.buttons = uint8_t( random( 8 ) );
				ctx.Drive( npc, in );
			}
			else if ( roll < 10 )
			{
				ctx.StopDriving( npc );
			}
			else if ( roll < 12 )
			{
				ctx.Kill( npc, random( 2 ) == 0 );
			}
			else if ( roll < 14 )
			{
				ctx.Respawn( npc );
			}
		}
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			const uint32_t body = ctx.PlayerNetId( PlayerSlot( slot ) );
			if ( body == 0 )
			{
				continue;
			}
			const uint32_t roll = random( 600 );
			if ( roll == 0 )
			{
				ctx.Kill( SlotTarget( PlayerSlot( slot ) ), random( 2 ) == 0 );
			}
			else if ( roll < 4 )
			{
				ctx.Respawn( SlotTarget( PlayerSlot( slot ) ) );
			}
			else if ( roll < 8 )
			{
				// Tossed (M249), breaking what it hits hard.
				const b3Vec3 way = { float( random( 21 ) ) - 10.0f, 3.0f + float( random( 5 ) ), float( random( 21 ) ) - 10.0f };
				ctx.Toss( body, way, {}, {}, 8.0f, 1.2f );
			}
		}
	}

private:
	uint32_t m_ticks = 0;
	uint32_t m_spawned = 0;
	std::vector<uint32_t> m_npcs;
};

// `hybrid`: the same in the hybrid network model (M248): NPCs, bodies changing hands, driven props
// and items dropped by others keep every client's physics the server's.
void RunChaos( bool hybrid )
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<ChaosMod>() );
	const std::string root = CB_SOURCE_DIR;
	const char* record = std::getenv( "CB_CHAOS_REPLAY" ); // (a recording of it, for cb_replay)
	Harness h( hybrid ? 47948 : 47922, record != nullptr ? record : "", {}, { { "test.mods", "cannon,flight,grenade,sneak,possess" } },
			   [&]( ServerOptions& options ) {
				   options.netModel = hybrid ? net::NetModel::Hybrid : net::NetModel::Inputs;
				   const char* view = std::getenv( "CB_CHAOS_VIEW" ); // (a view file of it, for the game)
				   options.recordViewPath = view != nullptr ? view : "";
				   std::string error, warnings;
				   options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
				   options.loadAnimPack = [root]( const std::string& mod, const std::string& pack, std::string& error, std::string& warnings ) {
					   return LoadAnimPack( *SourceItem( mod ), pack, error, warnings );
				   };
			   },
			   std::move( extra ) );
	const ModSchema& schema = h.server.Schema();
	ActionBits every = 0;
	for ( const auto& action : schema.actions )
	{
		every |= ActionBits( 1 ) << action.bit;
	}
	for ( int b = 0; b < 3; ++b )
	{
		Bot& bot = h.AddBot();
		auto rng = std::make_shared<uint64_t>( 0x9E3779B97F4A7C15ull * uint64_t( b + 1 ) );
		auto held = std::make_shared<PlayerInput>();
		bot.script = [rng, held, every]( uint32_t tick ) {
			auto next = [&]() {
				*rng ^= *rng << 13;
				*rng ^= *rng >> 7;
				*rng ^= *rng << 17;
				return *rng;
			};
			PlayerInput& in = *held;
			if ( tick % 12 == 0 )
			{
				in.moveForward = int8_t( next() % 255 );
				in.moveRight = int8_t( next() % 255 );
				in.cameraYaw = uint16_t( next() );
				in.cameraPitch = int16_t( int( next() % 32000 ) - 16000 );
				in.buttons = uint8_t( next() & kEngineButtons );
				in.actions = ActionBits( next() ) & every;
				in.slotKeys = uint16_t( next() & 0x3FF );
				in.view = uint8_t( next() % kViewModes );
				if ( next() % 3 == 0 )
				{
					in.intent = uint8_t( 1 + next() % 4 );
					in.intentA = uint8_t( next() % 10 );
					in.intentB = uint8_t( next() % 10 );
					in.intentSeq = uint8_t( in.intentSeq + 1 );
				}
			}
			return in;
		};
	}
	// What went on: bodies changing hands, NPCs, ragdolls, props players spawned.
	uint32_t swaps = 0, mostNpcs = 0, mostRagdolls = 0, mostProps = 0;
	std::array<uint32_t, 3> last{};
	// (The hybrid: the server's physics bodies after each tick, to say what a desync differed in.)
	std::map<uint32_t, std::vector<HybridSession::BodyAt>> serverBodies;
	h.server.SetTickObserver( [&] {
		if ( hybrid )
		{
			HybridSession::PhysicsBodies( h.server.Sim(), serverBodies[h.server.Sim().Tick()] );
			serverBodies.erase( serverBodies.begin(), serverBodies.lower_bound( h.server.Sim().Tick() > 900 ? h.server.Sim().Tick() - 900 : 0 ) );
		}
		const Simulation& sim = h.server.Sim();
		for ( int s = 0; s < 3; ++s )
		{
			const uint32_t now = sim.PlayerNetId( PlayerSlot( s ) );
			swaps += last[size_t( s )] != 0 && now != 0 && now != last[size_t( s )] ? 1 : 0;
			last[size_t( s )] = now;
		}
		uint32_t npcs = 0, ragdolls = 0, props = 0;
		for ( const Simulation::EntityRef& r : sim.Entities() )
		{
			const flecs::entity e = sim.FindEntity( r.netId );
			npcs += e.has<ModDriven>() ? 1 : 0;
			ragdolls += e.has<Ragdoll>() ? 1 : 0;
			props += e.has<Spawned>() && e.get<Spawned>().owner != 0 ? 1 : 0;
		}
		mostNpcs = std::max( mostNpcs, npcs );
		mostRagdolls = std::max( mostRagdolls, ragdolls );
		mostProps = std::max( mostProps, props );
	} );
	// The hybrid: every client's characters somewhere else before each of its physics steps, and the
	// second bot's states a second late (a slow link: its characters' side older than its physics).
	// The client's physics reads no character: its checksums must all still match.
	auto scramble = [&]( double ) {
		for ( size_t b = 0; b < h.bots.size(); ++b )
		{
			if ( HybridSession* hs = hybrid ? h.bots[b].client->Hybrid() : nullptr )
			{
				hs->SetScrambleCharacters( 3.0f );
				hs->SetStateLag( b == 1 ? 60 : 0 );
			}
		}
	};
	h.RunUntil( 10.0, scramble );
	// A late joiner, from a portable snapshot with NPCs, driven props and bodies nobody drives in it.
	h.AddBot();
	h.RunUntil( 20.0, scramble );
	h.server.SetTickObserver( {} );
	h.Report();
	for ( size_t b = 0; b < h.bots.size(); ++b )
	{
		// What a hybrid client's physics differed in, the first time.
		const GameClient& c = *h.bots[b].client;
		if ( c.FirstDesyncTick() != UINT32_MAX )
		{
			auto it = serverBodies.find( c.FirstDesyncTick() + 1 );
			const std::vector<HybridSession::BodyAt>& mine = c.FirstDesyncBodies();
			std::fprintf( stderr, "    bot %zu: its physics differed at tick %u: %zu bodies, the server %zu%s\n", b, c.FirstDesyncTick(), mine.size(),
						  it != serverBodies.end() ? it->second.size() : size_t( 0 ), it != serverBodies.end() ? "" : " (not kept)" );
			if ( it != serverBodies.end() )
			{
				const auto& theirs = it->second;
				size_t shown = 0;
				for ( size_t x = 0, y = 0; ( x < theirs.size() || y < mine.size() ) && shown < 12; )
				{
					const bool both = x < theirs.size() && y < mine.size() && theirs[x].netId == mine[y].netId;
					if ( both )
					{
						if ( std::memcmp( &theirs[x].at, &mine[y].at, sizeof( b3Vec3 ) ) != 0 || std::memcmp( &theirs[x].linear, &mine[y].linear, sizeof( b3Vec3 ) ) != 0 )
						{
							std::fprintf( stderr, "      %x: server (%.4f %.4f %.4f) going (%.3f %.3f %.3f), client (%.4f %.4f %.4f) going (%.3f %.3f %.3f)\n",
										  theirs[x].netId, theirs[x].at.x, theirs[x].at.y, theirs[x].at.z, theirs[x].linear.x, theirs[x].linear.y,
										  theirs[x].linear.z, mine[y].at.x, mine[y].at.y, mine[y].at.z, mine[y].linear.x, mine[y].linear.y, mine[y].linear.z );
							shown += 1;
						}
						++x;
						++y;
					}
					else if ( y >= mine.size() || ( x < theirs.size() && theirs[x].netId < mine[y].netId ) )
					{
						std::fprintf( stderr, "      %x: only the server's (%.4f %.4f %.4f)\n", theirs[x].netId, theirs[x].at.x, theirs[x].at.y, theirs[x].at.z );
						shown += 1;
						++x;
					}
					else
					{
						std::fprintf( stderr, "      %x: only the client's (%.4f %.4f %.4f)\n", mine[y].netId, mine[y].at.x, mine[y].at.y, mine[y].at.z );
						shown += 1;
						++y;
					}
				}
			}
		}
	}
	for ( Bot& b : h.bots )
	{
		int compared = 0;
		CHECK( hybrid || ( h.CompareWithServer( b, compared ) == 0 && compared > 50 ) );
		CHECK( hybrid == false || ( b.client->Hybrid() != nullptr && b.client->Hybrid()->GetStats().physicsSteps > 400 ) );
	}
	std::fprintf( stderr, "    bodies changed hands %u times; at most %u NPCs, %u ragdolls, %u props players spawned\n", swaps, mostNpcs,
				  mostRagdolls, mostProps );
	CHECK( swaps > 0 && mostNpcs > 0 && mostRagdolls > 0 && mostProps > 0 );
	for ( size_t b = 0; b < h.bots.size(); ++b )
	{
		const GameClient& client = *h.bots[b].client;
		std::fprintf( stderr, "    bot %zu: desyncs %u, checksums %u; bodies moved before its physics steps %llu\n", b, unsigned( client.GetStats().desyncs ),
					  unsigned( client.GetStats().checksumsVerified ),
					  client.Hybrid() != nullptr ? (unsigned long long)client.Hybrid()->GetStats().scrambled : 0ull );
		CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );
	}
}

void TestChaos()
{
	RunChaos( false );
}

void TestChaosHybrid()
{
	RunChaos( true );
}

// Combat hurts NPCs too (after M223): a test mod drives a body, standing, and has the player hit it
// three times (combat.damage, 40 each): it is hurt, then killed, the kill the player's; brought back
// by its mod (Respawn), it is at full health again.
class HurtNpcMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_hurt_npc";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_damage = declare.Event( "combat.damage" );
		m_health = declare.Field( "combat.health", BoardType::Int );
	}
	void Tick( mods::Context& ctx ) override
	{
		++m_ticks;
		const b3Vec3 spawn = GetLevelLayout().spawnCenter;
		if ( m_ticks == 30 )
		{
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ spawn.x + 4.0f, spawn.y, spawn.z }, 0.0f );
		}
		if ( m_ticks == 40 )
		{
			const std::vector<uint32_t> free = ctx.IdleBodies();
			m_npc = free.empty() ? 0 : free.front();
			ctx.Drive( m_npc, PlayerInput{} );
		}
		if ( m_ticks == 90 )
		{
			m_healthBefore = ctx.Get( m_npc, m_health ); // (before any hit)
		}
		const uint32_t player = ctx.PlayerNetId( 0 );
		if ( m_npc != 0 && player != 0 && ( m_ticks == 100 || m_ticks == 110 || m_ticks == 120 ) )
		{
			ctx.Emit( m_damage, player, m_npc, 40, ctx.EntityTransform( m_npc )->position );
		}
		if ( m_ticks == 140 )
		{
			const Character* c = ctx.BodyCharacter( m_npc );
			m_deadAt140 = c != nullptr && c->dead != 0;
			ctx.Respawn( m_npc );
		}
	}
	mods::EventHandle m_damage;
	mods::FieldHandle m_health;
	int32_t m_healthBefore = -1;
	uint32_t m_ticks = 0;
	uint32_t m_npc = 0;
	bool m_deadAt140 = false;
};

void TestCombatNpc()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	auto mod = std::make_unique<HurtNpcMod>();
	HurtNpcMod* hurt = mod.get();
	extra.push_back( std::move( mod ) );
	Harness h( 47924, {}, {}, {}, {}, std::move( extra ) );
	h.AddBot();
	h.RunUntil( 4.0 );
	h.Report();
	Simulation& server = h.server.Sim();
	auto field = [&]( uint32_t netId, const char* name ) {
		for ( const BoardField& f : h.server.Schema().fields )
		{
			if ( f.name == name )
			{
				const flecs::entity e = server.FindEntity( netId );
				return server.HasBoard( e ) ? server.GetBoard( e ).values[f.slot] : -1;
			}
		}
		return -2;
	};
	const uint32_t player = server.PlayerNetId( h.bots[0].client->Slot() );
	std::printf( "    the NPC: dead after three hits %d; now health %d, deaths %d; the player's kills %d; desyncs %u\n", int( hurt->m_deadAt140 ),
				 field( hurt->m_npc, "combat.health" ), field( hurt->m_npc, "combat.deaths" ), field( player, "combat.kills" ),
				 unsigned( h.bots[0].client->GetStats().desyncs ) );
	std::printf( "    its health before it was hit: %d\n", hurt->m_healthBefore );
	CHECK( hurt->m_healthBefore == 100 );
	CHECK( hurt->m_deadAt140 && field( hurt->m_npc, "combat.health" ) == 100 && field( hurt->m_npc, "combat.deaths" ) == 1 &&
		   field( player, "combat.kills" ) == 1 );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// Teams (M276): three players, teams 1, 2, 1 as they join (the smallest team first). A test mod has
// slot 0 hurt slot 1 (the other team's) and slot 2 (its own team's), 30 each, then kill slot 1:
// combat hurts only the other team's, unless combat.friendly_fire; deathmatch scores the kill for
// team 1 too.
class HurtTeamsMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_hurt_teams";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_damage = declare.Event( "combat.damage" );
	}
	void Tick( mods::Context& ctx ) override
	{
		const uint32_t a = ctx.PlayerNetId( 0 ), b = ctx.PlayerNetId( 1 ), c = ctx.PlayerNetId( 2 );
		if ( a == 0 || b == 0 || c == 0 )
		{
			return;
		}
		++m_ticks;
		if ( m_ticks == 30 )
		{
			ctx.Emit( m_damage, a, b, 30, ctx.EntityTransform( b )->position );
			ctx.Emit( m_damage, a, c, 30, ctx.EntityTransform( c )->position );
		}
		if ( m_ticks == 60 )
		{
			ctx.Emit( m_damage, a, b, 200, ctx.EntityTransform( b )->position );
		}
	}
	mods::EventHandle m_damage;
	uint32_t m_ticks = 0;
};

void TestTeams()
{
	for ( int friendlyFire = 0; friendlyFire < 2; ++friendlyFire )
	{
		std::vector<std::unique_ptr<mods::ServerMod>> extra;
		extra.push_back( std::make_unique<HurtTeamsMod>() );
		Harness h( uint16_t( 48230 + 10 * friendlyFire ), {}, {},
				   { { "test.mods", "teams" }, { "combat.friendly_fire", friendlyFire != 0 ? "1" : "0" }, { "combat.respawn_seconds", "30" } },
				   {}, std::move( extra ) );
		for ( int i = 0; i < 3; ++i )
		{
			h.AddBot();
			h.RunUntil( 0.5 * double( i + 1 ) );
		}
		h.RunUntil( 4.0 );
		h.Report();
		Simulation& server = h.server.Sim();
		const ModSchema& schema = h.server.Schema();
		auto field = [&]( PlayerSlot slot, const char* name ) {
			return server.BoardValue( server.PlayerNetId( slot ), schema.FindField( name )->slot );
		};
		const int32_t teams[3] = { field( 0, "team.id" ), field( 1, "team.id" ), field( 2, "team.id" ) };
		const int32_t teamScore = server.GlobalBoardValue( schema.FindField( "deathmatch.team_score_1" )->slot );
		std::printf( "    friendly fire %d: teams %d %d %d; slot 1 dead %d, slot 2's health %d; team 1's score %d, team 2's %d\n", friendlyFire,
					 teams[0], teams[1], teams[2], field( 1, "combat.dead" ), field( 2, "combat.health" ), teamScore,
					 server.GlobalBoardValue( schema.FindField( "deathmatch.team_score_2" )->slot ) );
		CHECK( teams[0] == 1 && teams[1] == 2 && teams[2] == 1 );
		CHECK( field( 1, "combat.dead" ) == 1 && teamScore == 1 );
		CHECK( field( 2, "combat.health" ) == ( friendlyFire != 0 ? 70 : 100 ) );
		for ( Bot& b : h.bots )
		{
			CHECK( b.client->GetStats().desyncs == 0 );
		}
	}
}

// Teams spawned apart and chosen (M277): a map with the places "team1" and "team2" (CbSpawn tags),
// 12 m either side of the spawn. Two players join, teams 1 and 2, each standing within its team's
// place; the first then picks team 2 on the team screen (the intent teams.join): it is in team 2,
// chose it itself, and starts again within team 2's place.
void TestTeamsChosen()
{
	LevelLayout map = GetLevelLayout();
	map.name = "teams";
	const b3Vec3 spawn = map.spawnCenter;
	map.places.push_back( { "team1", { spawn.x - 12.0f, spawn.y, spawn.z }, 0.0f, 3.0f } );
	map.places.push_back( { "team2", { spawn.x + 12.0f, spawn.y, spawn.z }, 0.0f, 3.0f } );
	QuantizeLayout( map );
	std::vector<uint8_t> bytes;
	SerializeMap( map, bytes );
	std::string error;
	const std::filesystem::path mapPath = std::filesystem::temp_directory_path() / "cb_net_test_teams.cbmap";
	CHECK( WriteMapFile( mapPath.string(), bytes, error ) );

	Harness h( 48250, {}, mapPath.string(), { { "test.mods", "teams" } } );
	const ModSchema& schema = h.server.Schema();
	int join = -1;
	for ( size_t i = 0; i < schema.intents.size(); ++i )
	{
		join = schema.intents[i] == "teams.join" ? int( i ) : join;
	}
	CHECK( join >= 0 );
	h.AddBot().script = [join]( uint32_t tick ) {
		PlayerInput in;
		if ( tick > 150 )
		{
			in.intent = uint8_t( kFirstModIntent + join );
			in.intentA = 2;
			in.intentSeq = 1;
		}
		return in;
	};
	h.RunUntil( 0.5 );
	h.AddBot();
	Simulation& server = h.server.Sim();
	auto field = [&]( PlayerSlot slot, const char* name ) {
		const BoardField* f = schema.FindField( name );
		return f->scope == BoardScope::Private ? h.server.Privates( slot ).values[f->slot] : server.BoardValue( server.PlayerNetId( slot ), f->slot );
	};
	auto from = [&]( PlayerSlot slot, int team ) {
		const Transform* t = server.EntityTransform( server.PlayerNetId( slot ) );
		const b3Vec3 at = map.places[size_t( team - 1 )].at;
		return t != nullptr ? std::sqrt( ( t->position.x - at.x ) * ( t->position.x - at.x ) + ( t->position.z - at.z ) * ( t->position.z - at.z ) ) : 99.0f;
	};
	h.RunUntil( 2.0 );
	const int32_t teamsBefore[2] = { field( 0, "team.id" ), field( 1, "team.id" ) };
	const float placedBefore[2] = { from( 0, 1 ), from( 1, 2 ) };
	const int32_t chosenBefore = field( 0, "teams.chosen" );
	h.RunUntil( 4.0 );
	h.Report();
	std::printf( "    teams %d %d, %.2f and %.2f m from their places, chosen %d; after picking team 2: team %d, chosen %d, %.2f m from its place\n",
				 teamsBefore[0], teamsBefore[1], double( placedBefore[0] ), double( placedBefore[1] ), chosenBefore, field( 0, "team.id" ),
				 field( 0, "teams.chosen" ), double( from( 0, 2 ) ) );
	CHECK( teamsBefore[0] == 1 && teamsBefore[1] == 2 && chosenBefore == 0 );
	CHECK( placedBefore[0] < 3.0f && placedBefore[1] < 3.0f );
	CHECK( field( 0, "team.id" ) == 2 && field( 0, "teams.chosen" ) == 1 && from( 0, 2 ) < 3.0f );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->GetStats().desyncs == 0 );
	}
}

// A map places a character's body (CbCharacterBody): test_ground's critter. The server puts the
// critter on its list (from its item), and spawns the body on the first tick: nobody's, standing on
// its feet; a client has it too.
void TestMapBody()
{
	const std::string root = CB_SOURCE_DIR;
	Harness h( 47926, {}, root + "/server_mods/test_ground/client/.cinderbox/maps/test_ground.cbmap", {}, [&]( ServerOptions& options ) {
		options.loadCharacter = [root]( const std::string&, const std::string& name, std::string& error, std::string& warnings ) {
			return LoadCharacterPackage( *SourceItem( name, "characters" ), name, error, warnings );
		};
	} );
	const ModSchema& schema = h.server.Schema();
	int critter = -1;
	for ( size_t i = 0; i < schema.characters.size(); ++i )
	{
		critter = schema.characters[i].name == "critter" ? int( i ) : critter;
	}
	CHECK( critter > 0 );
	h.AddBot();
	h.RunUntil( 3.0 );
	h.Report();
	Simulation& server = h.server.Sim();
	uint32_t body = 0;
	for ( const Simulation::EntityRef& r : server.Entities() )
	{
		const flecs::entity e = server.FindEntity( r.netId );
		body = e.has<IdleBody>() && int( server.CharacterOf( e ) ) == critter ? r.netId : body;
	}
	const Transform* at = body != 0 ? server.EntityTransform( body ) : nullptr;
	const float feet = critter > 0 ? mover::FeetBelowCenter( schema.characters[size_t( critter )].radius, schema.characters[size_t( critter )].halfHeight ) : 0.0f;
	std::printf( "    the map's critter: body %u at (%.2f, %.2f, %.2f), its feet %.3f m up\n", body, at ? double( at->position.x ) : 0.0,
				 at ? double( at->position.y ) : 0.0, at ? double( at->position.z ) : 0.0, at ? double( at->position.y - feet ) : -1.0 );
	CHECK( body != 0 && at != nullptr && std::fabs( at->position.y - feet ) < 0.1f );
	RollbackSession* session = h.bots[0].client->Session();
	CHECK( session != nullptr && session->Sim().FindEntity( body ).has<IdleBody>() && h.bots[0].client->GetStats().desyncs == 0 );
}

// Step 9: finding the way. A map with a wall across it and a doorway 5 m off to one side: the
// server's navigation mesh finds the way through the doorway, and a test mod walks an NPC along it
// (FindPath, then WalkToward each corner in turn) to a point behind the wall. The bot's own
// simulation agrees all the way (no desyncs).
class WalkerMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_walker";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		++m_ticks;
		if ( m_ticks == 20 )
		{
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, m_start, 0.0f );
		}
		if ( m_body == 0 )
		{
			const std::vector<uint32_t> free = ctx.IdleBodies();
			if ( free.empty() == false && m_ticks > 40 )
			{
				m_body = free.front();
				const Transform* t = ctx.EntityTransform( m_body );
				const b3Vec3 feet = { t->position.x, m_start.y, t->position.z };
				m_found = ctx.FindPath( feet, m_goal, m_corners );
			}
			return;
		}
		// Toward the next corner; on to the one after once near.
		const Transform* t = ctx.EntityTransform( m_body );
		while ( m_next < m_corners.size() &&
				b3Length( b3Vec3{ m_corners[m_next].x - t->position.x, 0.0f, m_corners[m_next].z - t->position.z } ) < 0.4f )
		{
			++m_next;
		}
		ctx.Drive( m_body, m_next < m_corners.size() ? ctx.WalkToward( m_body, m_corners[m_next] ) : PlayerInput{} );
	}

	b3Vec3 m_start = { 0.0f, 0.0f, -6.0f };
	b3Vec3 m_goal = { 0.0f, 0.0f, 6.0f };
	std::vector<b3Vec3> m_corners;
	bool m_found = false;
	size_t m_next = 0;
	uint32_t m_body = 0;
	uint32_t m_ticks = 0;
};

void TestNavigation()
{
	namespace fs = std::filesystem;
	LevelLayout map;
	map.name = "doorway";
	map.spawnCenter = { -12.0f, 1.5f, -12.0f };
	map.spawnRadius = 2.0f;
	map.statics.push_back( { { 0.0f, -0.5f, 0.0f }, { 20.0f, 0.5f, 20.0f }, 0.0f, 0.0f } );
	// The wall at z = 0, from x = -20 to 4 and from 6 to 20: the doorway between x = 4 and 6.
	map.statics.push_back( { { -8.0f, 1.5f, 0.0f }, { 12.0f, 1.5f, 0.25f }, 0.0f, 0.0f } );
	map.statics.push_back( { { 13.0f, 1.5f, 0.0f }, { 7.0f, 1.5f, 0.25f }, 0.0f, 0.0f } );
	QuantizeLayout( map );
	std::vector<uint8_t> bytes;
	SerializeMap( map, bytes );
	const fs::path path = fs::temp_directory_path() / "cb_net_test_doorway.cbmap";
	std::string error;
	CHECK( WriteMapFile( path.string(), bytes, error ) );

	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	auto mod = std::make_unique<WalkerMod>();
	WalkerMod* walker = mod.get();
	extra.push_back( std::move( mod ) );
	Harness h( 47928, {}, path.string(), {}, {}, std::move( extra ) );
	h.AddBot();
	h.RunUntil( 12.0 );
	h.Report();
	const Transform* at = walker->m_body != 0 ? h.server.Sim().EntityTransform( walker->m_body ) : nullptr;
	bool throughDoor = false;
	for ( const b3Vec3& c : walker->m_corners )
	{
		throughDoor = throughDoor || ( c.x > 3.5f && c.x < 6.5f && std::fabs( c.z ) < 1.5f );
	}
	std::printf( "    the way: %zu corners%s; the NPC ended at (%.2f, %.2f), the goal (0, 6); desyncs %u\n", walker->m_corners.size(),
				 throughDoor ? ", through the doorway" : "", at ? double( at->position.x ) : 0.0, at ? double( at->position.z ) : 0.0,
				 unsigned( h.bots[0].client->GetStats().desyncs ) );
	CHECK( walker->m_found && walker->m_corners.size() >= 3 && throughDoor );
	CHECK( at != nullptr && b3Length( b3Vec3{ at->position.x - 0.0f, 0.0f, at->position.z - 6.0f } ) < 1.0f );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
	fs::remove( path );
}

// NPCs use items (M228): their input selects slots and uses what they hold, as a player's does. A
// test mod gives an NPC the brawl kit's fist, has it select it (its slot's key), walk up to the bot
// and jab it; the bot jabs back. Both are hurt (combat), the bot's own simulation agrees.
class BrawlerMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_brawler";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		++m_ticks;
		const b3Vec3 at = GetLevelLayout().spawnCenter;
		if ( m_ticks == 20 )
		{
			m_fist = mods::ItemKindHandle{ ctx.Schema().FindItemKind( "brawl.fist" ) };
			ctx.SpawnCharacter( mods::CharacterHandle{ 0 }, b3Vec3{ at.x + 3.0f, at.y, at.z }, 0.0f );
		}
		if ( m_npc == 0 )
		{
			const std::vector<uint32_t> free = ctx.IdleBodies();
			if ( free.empty() == false && m_ticks > 30 )
			{
				m_npc = free.front();
				ctx.Drive( m_npc, PlayerInput{} );
				ctx.GiveItem( m_npc, m_fist, mods::SocketHandle{} );
			}
			return;
		}
		const uint32_t player = ctx.PlayerNetId( 0 );
		const Transform* target = player != 0 ? ctx.EntityTransform( player ) : nullptr;
		PlayerInput in = target != nullptr ? ctx.WalkToward( m_npc, target->position, 1.6f ) : PlayerInput{};
		if ( target != nullptr )
		{
			// Facing it even when near enough to stop.
			const Transform* me = ctx.EntityTransform( m_npc );
			in.cameraYaw = detmath::RadiansToYaw( std::atan2( target->position.x - me->position.x, target->position.z - me->position.z ) );
		}
		in.slotKeys = m_ticks > 40 && m_ticks < 44 ? 1 : 0; // its slot 1's key: the fist out
		in.buttons |= m_ticks > 60 && m_ticks % 30 < 3 ? uint8_t( BtnUse ) : uint8_t( 0 );
		ctx.Drive( m_npc, in );
	}
	mods::ItemKindHandle m_fist;
	uint32_t m_npc = 0;
	uint32_t m_ticks = 0;
};

void TestNpcItems()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	auto mod = std::make_unique<BrawlerMod>();
	BrawlerMod* brawler = mod.get();
	extra.push_back( std::move( mod ) );
	Harness h( 47930, {}, {}, { { "test.mods", "brawl" } }, {}, std::move( extra ) );
	Bot& bot = h.AddBot();
	Simulation& server = h.server.Sim();
	bot.script = [&]( uint32_t tick ) {
		PlayerInput in;
		const uint32_t me = server.PlayerNetId( bot.client->Slot() );
		const Transform* mine = me != 0 ? server.EntityTransform( me ) : nullptr;
		const Transform* npc = brawler->m_npc != 0 ? server.EntityTransform( brawler->m_npc ) : nullptr;
		if ( mine != nullptr && npc != nullptr )
		{
			const float dx = npc->position.x - mine->position.x, dz = npc->position.z - mine->position.z;
			in.cameraYaw = detmath::RadiansToYaw( std::atan2( dx, dz ) );
			in.moveForward = dx * dx + dz * dz > 1.6f * 1.6f ? 127 : 0; // back to it when knocked away
		}
		in.slotKeys = tick > 50 && tick < 54 ? 1 : 0;
		in.buttons = tick > 90 && tick % 40 < 3 ? uint8_t( BtnUse ) : uint8_t( 0 );
		return in;
	};
	// The player's blows (its fist's hit events) and the NPC's, as the server's simulation says them.
	const int jabHit = h.server.Schema().FindEvent( "brawl.jab.hit" ), finisherHit = h.server.Schema().FindEvent( "brawl.finisher.hit" );
	int byPlayer = 0, byNpc = 0;
	uint32_t seen = 0;
	h.RunUntil( 8.0, [&]( double ) {
		const SimGlobals& g = server.Globals();
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			const ModEventRecord& e = g.modEvents[i];
			if ( ( int( e.type ) == jabHit || int( e.type ) == finisherHit ) && e.tick > seen )
			{
				( e.netIdA == brawler->m_npc ? byNpc : byPlayer ) += 1;
			}
		}
		for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
		{
			seen = std::max( seen, g.modEvents[i].tick );
		}
	} );
	h.Report();
	std::printf( "    blows: the player's %d, the NPC's %d\n", byPlayer, byNpc );
	const BoardField* field = h.server.Schema().FindField( "combat.health" );
	auto health = [&]( uint32_t netId ) { return field != nullptr && netId != 0 ? server.BoardValue( netId, field->slot ) : -1; };
	const uint32_t player = server.PlayerNetId( h.bots[0].client->Slot() );
	const Slots* slots = brawler->m_npc != 0 ? server.FindEntity( brawler->m_npc ).try_get<Slots>() : nullptr;
	std::printf( "    the NPC holds slot %d; the player's health %d, the NPC's %d; desyncs %u\n", slots != nullptr ? int( slots->selected ) : -1,
				 health( player ), health( brawler->m_npc ), unsigned( h.bots[0].client->GetStats().desyncs ) );
	CHECK( slots != nullptr && slots->selected == 0 );
	CHECK( health( player ) < 100 && health( player ) >= 0 );
	CHECK( health( brawler->m_npc ) < 100 && health( brawler->m_npc ) >= 0 );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// Step 10: waves. The waves mod's NPCs (the brawl fist each) come for the bot; a test mod stands in
// for the bot's own fists (a blow to every NPC near it, once a second), so the waves fall and the
// next, bigger, comes. The NPCs hurt the bot, the kills are the bot's, and the bot's simulation agrees.
class FistsMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_fists";
	}
	void Declare( mods::Declarations& declare ) override
	{
		m_damage = declare.Event( "combat.damage" );
	}
	void Tick( mods::Context& ctx ) override
	{
		const uint32_t player = ctx.PlayerNetId( 0 );
		const Transform* at = player != 0 ? ctx.EntityTransform( player ) : nullptr;
		if ( at == nullptr || ++m_ticks % 60 != 0 )
		{
			return;
		}
		for ( uint32_t npc : ctx.ModDrivenBodies() )
		{
			const Transform* t = ctx.EntityTransform( npc );
			const Character* c = ctx.BodyCharacter( npc );
			if ( t != nullptr && c != nullptr && c->dead == 0 && b3Length( t->position - at->position ) < 2.5f )
			{
				ctx.Emit( m_damage, player, npc, 50, t->position );
			}
		}
	}
	mods::EventHandle m_damage;
	uint32_t m_ticks = 0;
};

void TestWaves()
{
	std::vector<std::unique_ptr<mods::ServerMod>> extra;
	extra.push_back( std::make_unique<FistsMod>() );
	Harness h( 47932, {}, {},
			   { { "test.mods", "brawl,waves" },
				 { "waves.first", "2" },
				 { "waves.grow", "1" },
				 { "waves.pause_seconds", "1" },
				 { "waves.ring", "6" } },
			   {}, std::move( extra ) );
	Bot& bot = h.AddBot();
	Simulation& server = h.server.Sim();
	// The bot goes for the nearest NPC standing (its blows knock it back).
	bot.script = [&]( uint32_t ) {
		PlayerInput in;
		const uint32_t me = server.PlayerNetId( bot.client->Slot() );
		const Transform* mine = me != 0 ? server.EntityTransform( me ) : nullptr;
		float best = 1e30f;
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			const flecs::entity e = server.FindEntity( r.netId );
			const Transform* t = e.has<ModDriven>() && e.get<Character>().dead == 0 ? server.EntityTransform( r.netId ) : nullptr;
			if ( mine != nullptr && t != nullptr && b3Length( t->position - mine->position ) < best )
			{
				best = b3Length( t->position - mine->position );
				in.cameraYaw = detmath::RadiansToYaw( std::atan2( t->position.x - mine->position.x, t->position.z - mine->position.z ) );
				in.moveForward = best > 1.2f ? 127 : 0;
			}
		}
		return in;
	};
	const ModSchema& schema = h.server.Schema();
	const BoardField* wave = schema.FindField( "waves.wave" );
	const BoardField* health = schema.FindField( "combat.health" );
	const BoardField* kills = schema.FindField( "combat.kills" );
	CHECK( wave != nullptr && health != nullptr && kills != nullptr );
	if ( wave == nullptr || health == nullptr || kills == nullptr )
	{
		return;
	}
	int lowest = 1000, most = 0;
	uint32_t traced = 0;
	h.RunUntil( 25.0, [&]( double ) {
		const uint32_t me = server.PlayerNetId( h.bots[0].client->Slot() );
		lowest = me != 0 ? std::min( lowest, server.BoardValue( me, health->slot ) ) : lowest;
		size_t npcs = 0;
		for ( const Simulation::EntityRef& r : server.Entities() )
		{
			npcs += server.FindEntity( r.netId ).has<ModDriven>() ? 1 : 0;
		}
		most = std::max( most, int( npcs ) );
		if ( std::getenv( "CB_WAVES_TRACE" ) != nullptr && server.Tick() % 60 == 0 && server.Tick() != traced )
		{
			traced = server.Tick();
			for ( const Simulation::EntityRef& r : server.Entities() )
			{
				const flecs::entity e = server.FindEntity( r.netId );
				if ( e.has<ModDriven>() || r.netId == me )
				{
					const Transform* t = server.EntityTransform( r.netId );
					const PlayerInput in = e.has<ModDriven>() ? e.get<ModDriven>().input : PlayerInput{};
					std::printf( "  t%u %u (%.2f, %.2f, %.2f) dead %d fwd %d yaw %u btn %d\n", server.Tick(), r.netId, double( t->position.x ),
								 double( t->position.y ), double( t->position.z ), int( e.get<Character>().dead ), int( in.moveForward ),
								 unsigned( in.cameraYaw ), int( in.buttons ) );
				}
			}
		}
	} );
	h.Report();
	const uint32_t me = server.PlayerNetId( h.bots[0].client->Slot() );
	std::printf( "    wave %d; at most %d NPCs at once; the bot's lowest health %d, its kills %d; desyncs %u\n",
				 server.GlobalBoardValue( wave->slot ), most, lowest, server.BoardValue( me, kills->slot ), unsigned( h.bots[0].client->GetStats().desyncs ) );
	CHECK( server.GlobalBoardValue( wave->slot ) >= 3 );
	CHECK( lowest < 100 );
	CHECK( server.BoardValue( me, kills->slot ) >= 5 ); // (the first two waves: 2 + 3)
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// How much a client pays for NPCs: one wave of 32 coming for the bot, against the same seconds with
// none (the step's time, a rollback's ticks). Printed; checked only that it stays in sync.
void TestWavesCost()
{
	Harness h( 47934, {}, {},
			   { { "test.mods", "brawl,waves" },
				 { "waves.first", "32" },
				 { "waves.most", "32" },
				 { "waves.pause_seconds", "6" },
				 { "waves.ring", "10" } },
			   {} );
	h.AddBot();
	h.RunUntil( 2.0 );
	RollbackSession* session = h.bots[0].client->Session();
	CHECK( session != nullptr );
	if ( session == nullptr )
	{
		return;
	}
	// No NPCs from 2 s to 5.5 s; the wave (at 6 s) all there from 8 s on.
	const RollbackSession::Stats s0 = session->GetStats();
	h.RunUntil( 5.5 );
	const RollbackSession::Stats s1 = session->GetStats();
	h.RunUntil( 8.0 );
	const RollbackSession::Stats s2 = session->GetStats();
	h.RunUntil( 13.0 );
	const RollbackSession::Stats s3 = session->GetStats();
	h.Report();
	size_t npcs = 0;
	for ( const Simulation::EntityRef& r : h.server.Sim().Entities() )
	{
		npcs += h.server.Sim().FindEntity( r.netId ).has<ModDriven>() ? 1 : 0;
	}
	auto perStep = [&]( const RollbackSession::Stats& a, const RollbackSession::Stats& b ) {
		return b.steps > a.steps ? double( b.stepNs - a.stepNs ) / double( b.steps - a.steps ) / 1e6 : 0.0;
	};
	auto perSecond = [&]( const RollbackSession::Stats& a, const RollbackSession::Stats& b, double seconds ) {
		return double( b.steps - a.steps ) / seconds;
	};
	std::printf( "    a client's tick: %.3f ms with no NPCs, %.3f ms with %zu (%.0f and %.0f ticks a second, resimulated ones included); desyncs %llu\n",
				 perStep( s0, s1 ), perStep( s2, s3 ), npcs, perSecond( s0, s1, 3.5 ), perSecond( s2, s3, 5.0 ),
				 (unsigned long long)h.bots[0].client->GetStats().desyncs );
	CHECK( npcs == 32 );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}

// The cannon (a mod of its own, off by default): a ball fired at a wall of 8 x 4 bricks 6 m ahead
// breaks a hole in it with no blast, and goes on through: past the wall, while bricks still stand.
// The ball's scene says it breaks walls (CbItem.break_speed), so the simulation breaks it in the
// step the ball meets it: the player's own simulation, ahead of the server by its lead, shows the
// wall broken on the very tick the server breaks it (not a lead later, after a correction), and
// ends with the same bricks standing.
void TestCannon()
{
	const std::string root = CB_SOURCE_DIR;
	std::filesystem::path mapPath = std::filesystem::temp_directory_path() / "cb_net_test_cannon_wall.cbmap";
	uint32_t first = 0;
	WriteBrickWallMap( mapPath, 6.0f, first );
	const b3Vec3 spawn = GetLevelLayout().spawnCenter;
	const float wallZ = spawn.z + 6.0f;
	const uint32_t fireAt = 240;
	Harness h( 47906, {}, mapPath.string(), { { "test.mods", "cannon" } }, [&]( ServerOptions& options ) {
		std::string error, warnings;
		options.character = LoadCharacterFolder( root + "/godot/characters/mannequin", "mannequin", error, warnings );
	} );
	const ActionBits fire = UseKey( h.server.Schema(), "cannon.cannon" );
	const int ballKind = h.server.Schema().FindItemKind( "cannon.ball" );
	CHECK( fire != 0 && ballKind >= 0 && h.server.Schema().itemShapes[size_t( std::max( ballKind, 0 ) )].breakSpeed > 0.0f );
	net::NetSimConfig link;
	link.latencyMs = 50;
	h.AddNetSim( 47907, link );
	Bot& bot = h.AddBot();
	struct Bricks
	{
		int walls = 0;
		int loose = 0;
		int standing = 0;
	};
	auto count = [&]( const Simulation& sim ) {
		Bricks r;
		for ( const Simulation::EntityRef& e : sim.Entities() )
		{
			flecs::entity entity = sim.FindEntity( e.netId );
			const TemplateRef* ref = entity.try_get<TemplateRef>();
			r.walls += ref != nullptr && ref->index == first ? 1 : 0;
			if ( ref != nullptr && ref->index == first + 1 )
			{
				( entity.has<WallPiece>() ? r.standing : r.loose ) += 1;
			}
		}
		return r;
	};
	// The tick the player's own simulation (its present, predicted) first has the wall broken.
	uint32_t clientSaw = 0;
	bot.script = [&]( uint32_t tick ) {
		auto* session = bot.client->Session();
		if ( clientSaw == 0 && session != nullptr && session->Sim().Tick() > fireAt && count( session->Sim() ).walls == 0 )
		{
			clientSaw = session->Sim().Tick();
		}
		PlayerInput in;
		in.actions = tick >= fireAt && tick < fireAt + 4 ? fire : ActionBits( 0 );
		return in;
	};
	uint32_t serverBroke = 0;
	float farthest = -1e9f;
	h.server.SetTickObserver( [&] {
		const Simulation& sim = h.server.Sim();
		serverBroke = serverBroke == 0 && sim.Tick() > fireAt && count( sim ).walls == 0 ? sim.Tick() : serverBroke;
		for ( const Simulation::EntityRef& e : sim.Entities() )
		{
			const HeldItem* item = sim.FindEntity( e.netId ).try_get<HeldItem>();
			if ( item != nullptr && item->holder == 0 && int( item->kind ) == ballKind )
			{
				farthest = std::max( farthest, sim.EntityTransform( e.netId )->position.z );
			}
		}
	} );
	h.RunUntil( 7.0 );
	h.server.SetTickObserver( {} );
	h.Report();
	const Bricks server = count( h.server.Sim() );
	const Bricks mine = bot.client->Session() != nullptr ? count( bot.client->Session()->Sim() ) : Bricks{ -1 };
	const bool same = mine.walls == server.walls && mine.loose == server.loose && mine.standing == server.standing;
	std::printf( "    a ball got to z %.2f (the wall at %.2f); the server broke the wall on tick %u, the player's own simulation showed it broken "
				 "on tick %u; the server has %d bricks loose, %d standing; the client %s; desyncs %u\n",
				 farthest, wallZ, serverBroke, clientSaw, server.loose, server.standing, same ? "the same" : "not the same",
				 uint32_t( bot.client->GetStats().desyncs ) );
	CHECK( serverBroke > fireAt && server.walls == 0 && server.loose > 0 && server.standing > 0 && server.loose + server.standing == 32 );
	CHECK( farthest > wallZ + 1.0f && same && bot.client->GetStats().desyncs == 0 );
	// Predicted: on the server's tick (a tick's give for when the script looks), not a lead later.
	CHECK( clientSaw != 0 && clientSaw <= serverBroke + 1 );
	std::error_code ignored;
	std::filesystem::remove( mapPath, ignored );
}

// Motions that hold are predicted too: behind 50 ms each way, flying into a wall, landing, a
// jetpack run until its tank is empty and a glide down are, tick for tick, what the server then
// has: the position, the fuel the gauge shows, the events. The flight mod's C++ only gives the fuel
// a player joins with; the rest is its motion set.
void TestFlight()
{
	// Ticks: flight on, up and forward into the wall, let go, off and down; then the jetpack until
	// it is empty, and a glide down.
	const uint32_t flyOn = 300, level = 345, letGo = 700, flyOff = 760, thrustFrom = 960, thrustTo = 1230, glideTo = 1410;
	// The jetpack is off unless the server says so.
	Harness h( 47861, {}, {}, { { "flight.jetpack", "1" }, { "test.mods", "flight" } } );
	const ModSchema& schema = h.server.Schema();
	ActionBits fly = schema.ActionMask( "fly" );
	const BoardField* on = schema.FindField( "flight.on" );
	const BoardField* fuel = schema.FindField( "flight.fuel" );
	bool haveSet = false;
	for ( const MotionSetInfo& set : schema.motionSets )
	{
		haveSet |= set.name == "flight.moves" && set.text.empty() == false;
	}
	CHECK( fly != 0 && on != nullptr && fuel != nullptr && haveSet );
	if ( fly == 0 || on == nullptr || fuel == nullptr || haveSet == false )
	{
		return;
	}
	net::NetSimConfig link;
	link.latencyMs = 50;
	h.AddNetSim( 47862, link );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		if ( ( tick >= flyOn && tick < flyOn + 4 ) || ( tick >= flyOff && tick < flyOff + 4 ) )
		{
			in.actions = fly;
		}
		if ( tick >= flyOn && tick < letGo )
		{
			// Toward the sandbox's wall, climbing.
			in.moveForward = 127;
			in.cameraPitch = tick < level ? int16_t( 2500 ) : int16_t( 0 ); // a little way up, below the walls' tops
		}
		if ( ( tick >= thrustFrom && tick < thrustTo ) )
		{
			in.buttons = BtnJump;
		}
		if ( tick >= thrustTo && tick < glideTo )
		{
			in.buttons = BtnSprint;
			in.moveForward = -127;
		}
		return in;
	};

	struct Seen
	{
		b3Vec3 position;
		int32_t on;
		int32_t fuel; // the float's bits: compared exactly
		uint32_t events;
		uint8_t grounded;
	};
	std::map<uint32_t, Seen> predicted, truth;
	Simulation& server = h.server.Sim();
	auto look = [&]( const Simulation& sim, PlayerSlot slot, std::map<uint32_t, Seen>& into ) {
		uint32_t netId = sim.PlayerNetId( slot );
		const Character* c = sim.PlayerCharacter( slot );
		if ( netId == 0 || c == nullptr || into.count( sim.Tick() ) != 0 )
		{
			return;
		}
		into[sim.Tick()] = { sim.EntityTransform( netId )->position, sim.BoardValue( netId, on->slot ), sim.BoardValue( netId, fuel->slot ),
							 sim.Globals().modEventCount, c->grounded };
	};
	// The server's state at every tick it runs (an update can run several); the client's as it shows it.
	h.server.SetTickObserver( [&] {
		GameClient& client = *h.bots[0].client;
		if ( client.State() == ClientState::Playing )
		{
			look( server, client.Slot(), truth );
		}
	} );
	h.RunUntil( 33.0, [&]( double ) {
		GameClient& client = *h.bots[0].client;
		if ( client.Session() != nullptr && client.State() == ClientState::Playing )
		{
			look( client.Session()->Sim(), client.Slot(), predicted );
		}
	} );
	h.server.SetTickObserver( {} );
	h.Report();
	GameClient& client = *h.bots[0].client;
	CHECK( client.GetStats().rttMs >= 90 );
	CHECK( client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );

	// What the server had: flight on by the press, a climb, a stop at the wall, down again; a tank
	// run empty in the air and filled again on the ground; a slow fall while gliding.
	auto at = [&]( uint32_t tick ) { return truth.count( tick ) ? truth[tick] : Seen{}; };
	float start = at( flyOn ).position.y;
	CHECK( at( flyOn ).on == 0 && at( flyOn + 1 ).on == 1 && at( flyOff + 1 ).on == 0 );
	float top = at( letGo ).position.y - start;
	float along = b3Distance( b3Vec3{ at( letGo ).position.x, 0.0f, at( letGo ).position.z },
							  b3Vec3{ at( flyOn ).position.x, 0.0f, at( flyOn ).position.z } );
	// It flew until the wall stopped it: the last half second before the keys were let go went nowhere.
	float lastStretch = b3Distance( at( letGo ).position, at( letGo - 30 ).position );
	std::printf( "    flew %.2f m up and %.2f m along; the last half second %.3f m (the wall)\n", top, along, lastStretch );
	// (How high depends a little on which inputs arrived late: a busy machine repeats a held key for a
	// tick or two. The wall, not the height, is what stops it.)
	CHECK( top > 0.3f && top < 3.5f && along > 3.0f && along < 38.0f && lastStretch < 0.05f );
	CHECK( at( thrustFrom - 1 ).grounded == 1 && BoardToFloat( at( thrustFrom - 1 ).fuel ) >= 100.0f );
	float lowest = 100.0f, peak = 0.0f, fastestFall = 0.0f;
	for ( const auto& [tick, seen] : truth )
	{
		if ( tick > thrustFrom && tick <= glideTo )
		{
			lowest = std::min( lowest, BoardToFloat( seen.fuel ) );
			peak = std::max( peak, seen.position.y - start );
		}
		if ( tick > thrustTo + 60 && tick <= glideTo && seen.grounded == 0 && truth.count( tick - 1 ) )
		{
			fastestFall = std::min( fastestFall, ( seen.position.y - truth[tick - 1].position.y ) * 60.0f );
		}
	}
	std::printf( "    jetpack: fuel down to %.2f, %.2f m up; gliding down at %.2f m/s\n", lowest, peak, fastestFall );
	CHECK( lowest <= 0.0f && peak > 8.0f );
	CHECK( fastestFall < -1.0f && fastestFall > -2.6f );
	CHECK( truth.rbegin()->second.grounded == 1 && BoardToFloat( truth.rbegin()->second.fuel ) >= 100.0f );

	// The client had every one of those ticks the same way the first time it simulated them.
	int compared = 0, wrong = 0;
	float worst = 0.0f;
	for ( const auto& [tick, seen] : predicted )
	{
		auto it = truth.find( tick );
		if ( tick < flyOn - 30 || it == truth.end() )
		{
			continue;
		}
		compared += 1;
		float off = b3Distance( seen.position, it->second.position );
		worst = std::max( worst, off );
		wrong += off != 0.0f || seen.on != it->second.on || seen.fuel != it->second.fuel || seen.events != it->second.events ? 1 : 0;
	}
	std::printf( "    %d predicted ticks compared with the server's: %d differ, worst %.4f m\n", compared, wrong, worst );
	CHECK( compared > 900 );
	CHECK( wrong == 0 && worst == 0.0f );
	// Its own press switched flight on in its own prediction of that tick.
	CHECK( predicted.count( flyOn + 1 ) && predicted[flyOn + 1].on == 1 );
}

// A grappling hook is predicted: behind 50 ms each way, the throw (a press), the pull along the rope
// and the letting go (the next press) are, tick for tick, what the server then has. And two players with their hooks in one
// ball agree with the server about where everything went. The grapple mod's C++ declares names;
// the hook is its motion.
void TestGrapple()
{
	const uint32_t throwAt = 300, letGo = 420, again = 480, letGoAgain = 600;
	{
		Harness h( 47871 );
		const ModSchema& schema = h.server.Schema();
		ActionBits grapple = UseKey( schema, "grapple.hook" ); // the hook's own key (Q)
		int fired = schema.FindEvent( "grapple.fired" );
		CHECK( grapple != 0 && fired >= 0 );
		if ( grapple == 0 )
		{
			return;
		}
		net::NetSimConfig link;
		link.latencyMs = 50;
		h.AddNetSim( 47872, link );
		h.AddBot().script = [=]( uint32_t tick ) {
			PlayerInput in;
			in.cameraPitch = 500; // at the wall ahead, below its top
			// The first one ends at that wall: the second is thrown at the wall to the side.
			in.cameraYaw = tick >= letGo + 20 ? uint16_t( 16384 ) : uint16_t( 0 );
			// One press throws it, the next lets it go: each key press is a few ticks long.
			for ( uint32_t press : { throwAt, letGo, again, letGoAgain } )
			{
				if ( tick >= press && tick < press + 4 )
				{
					in.actions = grapple;
				}
			}
			// Swinging a little on the second one.
			in.moveRight = tick >= again && tick < letGoAgain ? int8_t( 127 ) : int8_t( 0 );
			return in;
		};
		struct Seen
		{
			b3Vec3 position;
			b3Vec3 end;
			bool tethered;
			bool holds;
			uint32_t events;
		};
		std::map<uint32_t, Seen> predicted, truth;
		Simulation& server = h.server.Sim();
		auto look = [&]( const Simulation& sim, PlayerSlot slot, std::map<uint32_t, Seen>& into ) {
			uint32_t netId = sim.PlayerNetId( slot );
			if ( netId == 0 || sim.EntityTransform( netId ) == nullptr || into.count( sim.Tick() ) != 0 )
			{
				return;
			}
			Seen seen{ sim.EntityTransform( netId )->position, {}, false, false, sim.Globals().modEventCount };
			uint16_t motion = 0;
			seen.tethered = sim.EntityHold( netId, seen.end, seen.holds, motion );
			into[sim.Tick()] = seen;
		};
		// The server's state at every tick it runs (an update can run several); the client's as it shows it.
		h.server.SetTickObserver( [&] {
			GameClient& client = *h.bots[0].client;
			if ( client.State() == ClientState::Playing )
			{
				look( server, client.Slot(), truth );
			}
		} );
		h.RunUntil( 13.0, [&]( double ) {
			GameClient& client = *h.bots[0].client;
			if ( client.Session() != nullptr && client.State() == ClientState::Playing )
			{
				look( client.Session()->Sim(), client.Slot(), predicted );
			}
		} );
		h.server.SetTickObserver( {} );
		h.Report();
		GameClient& client = *h.bots[0].client;
		CHECK( client.GetStats().rttMs >= 90 && client.GetStats().desyncs == 0 && client.GetStats().checksumsVerified > 0 );

		// The server: thrown on the press, holding after the flight, pulled a long way toward the
		// wall, let go with the key.
		auto at = [&]( uint32_t tick ) { return truth.count( tick ) ? truth[tick] : Seen{}; };
		CHECK( at( throwAt ).tethered == false && at( throwAt + 1 ).tethered && at( throwAt + 1 ).holds == false );
		CHECK( at( throwAt + 60 ).holds && at( letGo + 2 ).tethered == false );
		float pulled = at( letGo ).position.z - at( throwAt ).position.z;
		std::printf( "    the hook pulled the player %.2f m toward the wall in %.1f s\n", pulled, float( letGo - throwAt ) / 60.0f );
		CHECK( pulled > 6.0f );
		CHECK( at( again + 60 ).holds && at( letGoAgain + 2 ).tethered == false );

		// The client had every tick the same way the first time it simulated it.
		int compared = 0, wrong = 0;
		float worst = 0.0f;
		for ( const auto& [tick, seen] : predicted )
		{
			auto it = truth.find( tick );
			if ( tick < throwAt - 30 || it == truth.end() )
			{
				continue;
			}
			compared += 1;
			float off = b3Distance( seen.position, it->second.position ) + b3Distance( seen.end, it->second.end );
			worst = std::max( worst, off );
			wrong += off != 0.0f || seen.tethered != it->second.tethered || seen.holds != it->second.holds || seen.events != it->second.events ? 1 : 0;
		}
		std::printf( "    %d predicted ticks compared with the server's: %d differ, worst %.4f m\n", compared, wrong, worst );
		CHECK( compared > 300 && wrong == 0 && worst == 0.0f );
		// (The client's simulation is looked at when the test's loop runs: on a slow machine it may
		// have run a few ticks between two looks. The first tick seen after the press is tethered.)
		auto firstAfter = predicted.lower_bound( throwAt + 1 );
		CHECK( firstAfter != predicted.end() && firstAfter->first <= throwAt + 4 && firstAfter->second.tethered );
	}

	// Two players, one ball: both hooks hold it, but a hook pulls only its own player (its rope and
	// its pull do not react): the players fly to the ball, which does not move until they reach it;
	// and everyone agrees.
	{
		Harness h( 47873 );
		ActionBits grapple = UseKey( h.server.Schema(), "grapple.hook" );
		struct Aim
		{
			std::atomic<int> yaw[2] = { 0, 0 };
			std::atomic<int> pitch[2] = { 0, 0 };
		};
		auto aim = std::make_shared<Aim>();
		for ( int i = 0; i < 2; ++i )
		{
			h.AddBot().script = [=]( uint32_t tick ) {
				PlayerInput in;
				in.cameraYaw = uint16_t( aim->yaw[i].load() );
				in.cameraPitch = int16_t( aim->pitch[i].load() );
				in.actions = tick >= 300 && tick < 304 ? grapple : ActionBits( 0 ); // one press: it stays out
				return in;
			};
		}
		Simulation& server = h.server.Sim();
		// The sandbox's first ball.
		uint32_t ball = 0;
		b3Vec3 ballAt = {};
		int bothOn = 0;
		b3Vec3 ballHeld = {};
		float drift = 0.0f;	  // how far the ball went while both held it and neither had reached it
		float nearest = 1e9f; // the nearest a player came to it
		float startFar = 0.0f;
		h.RunUntil( 9.0, [&]( double ) {
			if ( ball == 0 )
			{
				RayHit hit;
				if ( server.CastRay( { 4.0f, 6.0f, -3.0f }, { 0.0f, -8.0f, 0.0f }, 0, hit ) && hit.netId != 0 )
				{
					ball = hit.netId;
					ballAt = server.EntityTransform( ball )->position;
				}
			}
			if ( ball != 0 && server.Tick() < 290 )
			{
				for ( int i = 0; i < 2; ++i )
				{
					uint32_t netId = server.PlayerNetId( h.bots[size_t( i )].client->Slot() );
					const Transform* t = netId != 0 ? server.EntityTransform( netId ) : nullptr;
					if ( t == nullptr )
					{
						continue;
					}
					b3Vec3 to = b3Sub( server.EntityTransform( ball )->position, b3Add( t->position, b3Vec3{ 0.0f, kViewPivotHeight, 0.0f } ) );
					float flat = std::sqrt( to.x * to.x + to.z * to.z );
					aim->yaw[i].store( int( uint16_t( int( std::atan2( to.x, to.z ) * 65536.0f / 6.2831853f ) ) ) );
					aim->pitch[i].store( int( std::atan2( to.y, flat ) * 65536.0f / 6.2831853f ) );
				}
			}
			// (From the throw on: a hook lets go by itself when its player and the ball have met.)
			if ( ball != 0 && server.Tick() > 300 && server.Tick() < 420 )
			{
				int on = 0;
				float apart = 1e9f;
				for ( int i = 0; i < 2; ++i )
				{
					flecs::entity e = server.FindEntity( server.PlayerNetId( h.bots[size_t( i )].client->Slot() ) );
					const MotionHold* tether = e.is_valid() ? e.try_get<MotionHold>() : nullptr;
					on += tether != nullptr && tether->on != 0 && tether->flying == 0 && tether->missed == 0 && tether->anchor == ball ? 1 : 0;
					if ( e.is_valid() )
					{
						apart = std::min( apart, b3Distance( e.get<Transform>().position, server.EntityTransform( ball )->position ) );
					}
				}
				if ( on == 2 && bothOn < 2 )
				{
					ballHeld = server.EntityTransform( ball )->position;
					startFar = apart;
				}
				bothOn = std::max( bothOn, on );
				nearest = std::min( nearest, apart );
				// (Until a player reaches it: then it is bumped, as anything a player runs into is.)
				if ( on == 2 && apart > 1.6f )
				{
					drift = std::max( drift, b3Distance( server.EntityTransform( ball )->position, ballHeld ) );
				}
			}
		} );
		h.Report();
		std::printf( "    two hooks in one ball: the players came from %.2f m to %.2f m; the ball moved %.3f m before they reached it\n", startFar,
					 nearest, drift );
		CHECK( ball != 0 && bothOn == 2 && drift < 0.01f && nearest < startFar - 2.0f );
		for ( Bot& b : h.bots )
		{
			int compared = 0;
			CHECK( b.client->GetStats().desyncs == 0 );
			CHECK( h.CompareWithServer( b, compared ) == 0 && compared > 100 );
		}
	}
}

// Every few seconds a player dies and leaves a ragdoll (shot in the back), and comes back a
// second later: ragdolls for physics_alone.
class KillNowAndThenMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_kill_now_and_then";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		const uint32_t t = ctx.Tick();
		const PlayerSlot slot = PlayerSlot( ( t / 150 ) % 3 );
		const uint32_t body = ctx.PlayerNetId( slot );
		if ( body != 0 && ctx.InWorld( slot ) && t % 150 == 100 )
		{
			ctx.Kill( body, true, b3Vec3{ 0.0f, 1.0f, 0.0f }, b3Vec3{ 0.0f, 2.0f, -6.0f } );
		}
		if ( body != 0 && t % 150 == 40 )
		{
			ctx.Respawn( body );
		}
	}
};

// The physics world is a function of its inputs (M246; ROADMAP step 3): a server's session on
// test_ground (its balls pushed by characters), the brawl kit and every default mod, three bots
// pressing everything every tick (punches, dashes, guns, frags, props) and walking into whatever
// is there. Its recording is played again by a simulation whose every player stands still (all
// inputs zero), following the server's physics: given each tick's physics events and pushers.
// Its physics world must be the server's on every tick: what the characters did reached the
// physics only by those.
void TestPhysicsAlone()
{
	const std::string root = CB_SOURCE_DIR;
	std::filesystem::path replayPath = std::filesystem::temp_directory_path() / "cinderbox_physics_alone.cbr";
	std::map<uint32_t, InputFrame> made;   // the server's physics inputs, by tick
	std::map<uint32_t, uint64_t> hashes;   // its physics hash after that tick
	// Where its physics bodies are after a tick (to say what differs, when something does).
	using Bodies = std::vector<std::pair<uint32_t, b3Vec3>>;
	auto bodiesOf = []( Simulation& sim ) {
		Bodies out;
		for ( const auto& r : sim.Entities() )
		{
			flecs::entity e( sim.World(), r.entity );
			if ( ( e.has<PhysicsBody>() || e.has<RagdollBodies>() ) && e.has<Character>() == false && e.has<Transform>() )
			{
				out.push_back( { r.netId, e.get<Transform>().position } );
			}
		}
		return out;
	};
	std::map<uint32_t, Bodies> bodies;
	std::map<uint32_t, uint64_t> worlds; // its Box3D physics world's hash after that tick
	size_t events[256] = {}, pushers = 0; // (by PhysicsEventType: four of them counted here, M270: past them it wrote out of the array)
	{
		std::vector<std::unique_ptr<mods::ServerMod>> extra;
		extra.push_back( std::make_unique<KillNowAndThenMod>() );
		Harness h( 47946, replayPath.string(), root + "/server_mods/test_ground/client/.cinderbox/maps/test_ground.cbmap", { { "test.mods", "brawl" } }, {}, std::move( extra ) );
		h.server.SetTickObserver( [&] {
			const InputFrame& m = h.server.Sim().PhysicsMade();
			made[m.tick] = m;
			hashes[m.tick] = h.server.Sim().PhysicsHash();
			bodies[m.tick] = bodiesOf( h.server.Sim() );
			worlds[m.tick] = h.server.Sim().PhysicsWorldHash();
			for ( const PhysicsEvent& e : m.physics )
			{
				events[size_t( e.type )] += 1;
			}
			pushers += m.pushers.size();
		} );
		// Two walk through the balls (test_ground's, a little ahead of the spawn), the fist out and
		// punching (the brawl kit's first slot); one presses everything (frags, props).
		for ( int i = 0; i < 2; ++i )
		{
			h.AddBot().script = [=]( uint32_t tick ) {
				PlayerInput in;
				in.cameraYaw = uint16_t( 32768 + ( i == 0 ? 2000 : -2000 ) );
				const uint32_t t = tick % 600;
				in.actions = t >= 30 && t < 40 ? kKeySlot1 : ( t > 60 && t % 25 < 3 ? kKeyUse : 0 );
				in.moveForward = t > 60 && t < 300 ? int8_t( 90 ) : t >= 300 && t < 540 ? int8_t( -90 ) : int8_t( 0 );
				return in;
			};
		}
		h.AddBot().brain.chaotic = true;
		h.RunUntil( 12.0 );
		h.server.SetTickObserver( {} );
		h.Report();
	}
	std::printf( "    the server made %zu pushes, %zu breaks, %zu items into the world, %zu ragdolls; %zu pushers' places\n", events[0],
				 events[1], events[2], events[3], pushers );
	CHECK( pushers > 0 );
	CHECK( events[0] > 0 ); // (the fist's and the dash's shoves on bodies)

	net::ReplayReader replay;
	std::string error;
	CHECK( replay.Open( replayPath.string(), error ) );
	// Twice: with the players there, standing still (their bodies in the characters' world, M247),
	// and with no characters at all (no joins: commands for players do nothing). The physics world
	// must be the server's on every tick, by its entities and by Box3D's own bytes.
	for ( const bool characters : { true, false } )
	{
		auto followerSim = std::make_unique<Simulation>( replay.Config(), replay.Map() ); // (two simulations: not on the stack)
		Simulation& follower = *followerSim;
		{
			std::vector<Simulation::CharacterBody> kinds;
			std::string ignored;
			Simulation::CharactersOf( replay.Schema(), kinds, ignored );
			follower.SetCharacters( std::move( kinds ) );
		}
		follower.SetAnimPacks( replay.Packs() );
		follower.SetMotions( replay.MotionSets() );
		follower.SetItemShapes( replay.Schema().itemShapes );
		follower.SetFollowsPhysics( true );
		// (The server's simulation again: the recording played as it was, to say where they differ.)
		auto referenceSim = std::make_unique<Simulation>( replay.Config(), replay.Map() );
		Simulation& reference = *referenceSim;
		{
			std::vector<Simulation::CharacterBody> kinds;
			std::string ignored;
			Simulation::CharactersOf( replay.Schema(), kinds, ignored );
			reference.SetCharacters( std::move( kinds ) );
		}
		reference.SetAnimPacks( replay.Packs() );
		reference.SetMotions( replay.MotionSets() );
		reference.SetItemShapes( replay.Schema().itemShapes );
		size_t compared = 0, liveOther = 0;
		uint32_t firstWrong = UINT32_MAX, firstWrongWorld = UINT32_MAX;
		for ( InputFrame frame : replay.Frames() )
		{
			reference.Step( frame );
			frame.inputs = {}; // (everyone stands still)
			if ( characters == false )
			{
				frame.events.clear(); // (nobody joins)
			}
			if ( auto it = made.find( frame.tick ); it != made.end() )
			{
				frame.pushers = it->second.pushers;
				frame.physics = it->second.physics;
			}
			follower.Step( frame );
			if ( auto it = hashes.find( frame.tick ); it != hashes.end() )
			{
				compared += 1;
				if ( it->second != follower.PhysicsHash() && firstWrong == UINT32_MAX )
				{
					firstWrong = frame.tick;
					const Bodies mine = bodiesOf( follower );
					const Bodies& theirs = bodies[frame.tick];
					std::printf( "    tick %u: the server has %zu bodies, the follower %zu; inputs that tick: %zu events, %zu pushers\n", frame.tick,
								 theirs.size(), mine.size(), frame.physics.size(), frame.pushers.size() );
					for ( size_t k = 0, shown = 0; k < std::max( mine.size(), theirs.size() ) && shown < 6; ++k )
					{
						const bool both = k < mine.size() && k < theirs.size();
						if ( both && mine[k].first == theirs[k].first && b3Distance( mine[k].second, theirs[k].second ) == 0.0f )
						{
							continue;
						}
						shown += 1;
						std::printf( "      #%zu: server %u (%.4f %.4f %.4f), follower %u (%.4f %.4f %.4f)\n", k, k < theirs.size() ? theirs[k].first : 0,
									 k < theirs.size() ? theirs[k].second.x : 0.f, k < theirs.size() ? theirs[k].second.y : 0.f,
									 k < theirs.size() ? theirs[k].second.z : 0.f, k < mine.size() ? mine[k].first : 0,
									 k < mine.size() ? mine[k].second.x : 0.f, k < mine.size() ? mine[k].second.y : 0.f, k < mine.size() ? mine[k].second.z : 0.f );
					}
				}
				// Box3D's bytes against the server's simulation played again from its recording: the live
				// server's own bytes also hold what only a live session leaves in them, and that moves no
				// body (macOS's: its world's bytes not its replay's, every body the same), so they are
				// only counted.
				const uint64_t replayed = reference.PhysicsWorldHash();
				liveOther += worlds[frame.tick] != replayed ? 1 : 0;
				if ( replayed != follower.PhysicsWorldHash() && firstWrongWorld == UINT32_MAX )
				{
					firstWrongWorld = frame.tick;
					// Where: the server's world again (the recording played as it was) against this one,
					// byte by byte, and every body's state bit by bit.
					std::vector<uint8_t> theirs, mine;
					reference.PhysicsWorldBytes( theirs );
					follower.PhysicsWorldBytes( mine );
					size_t at = 0;
					while ( at < theirs.size() && at < mine.size() && theirs[at] == mine[at] )
					{
						++at;
					}
					size_t differing = 0;
					for ( size_t k = 0; k < theirs.size() && k < mine.size(); ++k )
					{
						differing += theirs[k] != mine[k] ? 1 : 0;
					}
					std::printf( "    tick %u: Box3D's bytes, %zu and %zu, %zu differ, the first at %zu:", frame.tick, theirs.size(), mine.size(), differing, at );
					for ( size_t k = at > 8 ? at - 8 : 0; k < at + 24 && k < theirs.size() && k < mine.size(); ++k )
					{
						std::printf( " %02x/%02x", theirs[k], mine[k] );
					}
					std::printf( "\n" );
					// (Where in Box3D's snapshot: the follower's was the last made, laid out as the other's.)
					for ( size_t k = 0, shown = 0; k < theirs.size() && k < mine.size() && shown < 4; ++k )
					{
						if ( theirs[k] != mine[k] )
						{
							std::printf( "      byte %zu: %s\n", k, Simulation::PhysicsByteSection( k ).c_str() );
							std::printf( "        %s\n", Simulation::PhysicsContactByte( mine, k ).c_str() );
							shown += 1;
							while ( k + 1 < theirs.size() && k + 1 < mine.size() && k - ( k & ~size_t( 7 ) ) < 7 && theirs[k + 1] != mine[k + 1] )
							{
								++k; // (the rest of the same word)
							}
						}
					}
					std::printf( "      Box3D's structs here: %s\n", Simulation::PhysicsStructSizes().c_str() );
					for ( const auto& r : follower.Entities() )
					{
						flecs::entity w( follower.World(), r.entity );
						flecs::entity v = reference.FindEntity( r.netId );
						const PhysicsBody* a = w.try_get<PhysicsBody>();
						const PhysicsBody* b = v.is_valid() ? v.try_get<PhysicsBody>() : nullptr;
						if ( a == nullptr || b == nullptr || a->body.world0 != 0 )
						{
							continue;
						}
						const b3BodyId x = follower.BodyOf( *a ), y = reference.BodyOf( *b );
						const b3Vec3 lx = b3Body_GetLinearVelocity( x ), ly = b3Body_GetLinearVelocity( y );
						const b3Vec3 ax = b3Body_GetAngularVelocity( x ), ay = b3Body_GetAngularVelocity( y );
						const b3WorldTransform tx = b3Body_GetTransform( x ), ty = b3Body_GetTransform( y );
						const bool same = b3Body_IsAwake( x ) == b3Body_IsAwake( y ) && std::memcmp( &lx, &ly, sizeof( lx ) ) == 0 &&
										  std::memcmp( &ax, &ay, sizeof( ax ) ) == 0 && std::memcmp( &tx, &ty, sizeof( tx ) ) == 0 &&
										  x.index1 == y.index1;
						if ( same == false )
						{
							std::printf( "      body of %u: awake %d/%d, id %d/%d, velocity (%g %g %g)/(%g %g %g), angular (%g %g %g)/(%g %g %g)\n", r.netId,
										 int( b3Body_IsAwake( y ) ), int( b3Body_IsAwake( x ) ), y.index1, x.index1, ly.x, ly.y, ly.z, lx.x, lx.y, lx.z, ay.x,
										 ay.y, ay.z, ax.x, ax.y, ax.z );
						}
					}
				}
			}
		}
		auto said = []( uint32_t tick ) {
			return tick == UINT32_MAX ? std::string( "the same on every one" ) : "different from tick " + std::to_string( tick );
		};
		std::printf( "    a follower %s: %zu ticks compared; its physics world's entities %s (the live server's), its Box3D world %s "
					 "(the server's simulation played again; the live server's own bytes not that on %zu ticks)\n",
					 characters ? "whose players stood still" : "with no characters at all", compared, said( firstWrong ).c_str(),
					 said( firstWrongWorld ).c_str(), liveOther );
		CHECK( compared > 400 );
		CHECK( firstWrong == UINT32_MAX );
#if defined( __APPLE__ )
		// (Reported only on macOS: a float in Box3D's contact data, every body the same bit for bit:
		// ROADMAP, Leftovers, Physics. Strict everywhere else.)
		if ( firstWrongWorld != UINT32_MAX )
		{
			std::printf( "    (macOS: Box3D's bytes differ, every body the same: reported, not failed)\n" );
		}
#else
		CHECK( firstWrongWorld == UINT32_MAX );
#endif
	}
	// (Kept with CB_KEEP_REPLAY set: `cb_replay hybrid` measures the hybrid on it.)
	if ( std::getenv( "CB_KEEP_REPLAY" ) == nullptr )
	{
		std::filesystem::remove( replayPath );
	}
	else
	{
		std::printf( "    kept %s\n", replayPath.string().c_str() );
	}
}

// The state message (net/state_codec.h): a world of players and props saved every second tick,
// each state encoded whole and against one a few states older, decoded back byte for byte; then
// cut short and with bytes changed, which must fail or decode to something, never crash.
void TestStateCodec()
{
	SimConfig config;
	config.physicsArenaMB = 32;
	Simulation sim( config );
	uint64_t rng = 99;
	std::vector<net::StateFrame> states;
	size_t whole = 0, change = 0, count = 0;
	for ( uint32_t t = 0; t < 400; ++t )
	{
		InputFrame frame;
		frame.tick = t;
		if ( t == 0 )
		{
			for ( PlayerSlot slot = 0; slot < 6; ++slot )
			{
				frame.events.push_back( { PlayerEventType::Join, slot } );
			}
		}
		for ( int i = 0; i < 6; ++i )
		{
			const uint64_t r = NextRandom( rng );
			frame.inputs[i].moveForward = int8_t( int( r % 255 ) - 127 );
			frame.inputs[i].cameraYaw = uint16_t( r >> 16 );
		}
		if ( t % 25 == 5 )
		{
			SimCommand spawn;
			spawn.type = CommandType::Spawn;
			spawn.a = { float( t % 7 ) - 3.0f, 3.0f, 2.0f };
			frame.commands.push_back( spawn );
		}
		sim.Step( frame );
		if ( sim.Tick() % 2 != 0 )
		{
			continue;
		}
		net::StateFrame state;
		state.tick = sim.Tick();
		state.inputs = frame.inputs;
		sim.SaveState( state.state, true );
		const net::StateFrame* base = states.size() >= 4 ? &states[states.size() - 4] : nullptr;
		for ( const net::StateFrame* against : { (const net::StateFrame*)nullptr, base } )
		{
			std::vector<uint8_t> message;
			net::EncodeState( state, against, message );
			( against ? change : whole ) += message.size();
			ByteReader r( message.data(), message.size() );
			uint32_t tick = 0, baseTick = 0;
			net::StateFrame back;
			CHECK( net::ReadType( r ) == net::MsgType::State );
			CHECK( net::ReadStateHeader( r, tick, baseTick ) );
			CHECK( tick == state.tick && baseTick == ( against ? against->tick : net::kNoStateBase ) );
			CHECK( net::DecodeState( r, tick, against, back ) );
			CHECK( back.state == state.state );
			CHECK( std::memcmp( back.inputs.data(), state.inputs.data(), sizeof( state.inputs ) ) == 0 );

			// Cut short anywhere, or a byte changed anywhere: never a crash.
			for ( int k = 0; k < 24; ++k )
			{
				std::vector<uint8_t> bad( message );
				const uint64_t r2 = NextRandom( rng );
				if ( k % 2 == 0 )
				{
					bad.resize( size_t( r2 % bad.size() ) );
				}
				else
				{
					bad[size_t( r2 % bad.size() )] ^= uint8_t( 1 + ( r2 >> 32 ) % 255 );
				}
				ByteReader br( bad.data(), bad.size() );
				net::StateFrame junk;
				if ( net::ReadType( br ) == net::MsgType::State && net::ReadStateHeader( br, tick, baseTick ) )
				{
					net::DecodeState( br, tick, against, junk );
				}
			}
		}
		if ( base != nullptr )
		{
			count += 1;
		}
		states.push_back( std::move( state ) );
	}
	std::printf( "    %zu states: %zu bytes whole on average, %zu as a change against one 8 ticks older\n", states.size(),
				 whole / states.size(), count > 0 ? change / count : 0 );
	CHECK( count > 100 );
	CHECK( change < whole );

	// Updates (M250): odd entities in every state, even ones in every third, each against the
	// record the client had of it; a new one whole, a gone one named (now and then the first is
	// taken as gone for a state, and comes back). The client, which gets every
	// one, has each entity as its last update had it, byte for byte.
	std::vector<net::StateLayout> layouts( states.size() );
	for ( size_t i = 0; i < states.size(); ++i )
	{
		CHECK( net::ReadLayout( states[i].state, layouts[i] ) );
	}
	struct Kept
	{
		const std::vector<net::StateFrame>* states;
		const std::vector<net::StateLayout>* layouts;
	} kept = { &states, &layouts };
	auto layoutOf = []( const void* context, uint32_t tick ) -> const net::StateLayout* {
		const Kept* k = static_cast<const Kept*>( context );
		for ( size_t i = 0; i < k->states->size(); ++i )
		{
			if ( ( *k->states )[i].tick == tick )
			{
				return &( *k->layouts )[i];
			}
		}
		return nullptr;
	};
	// What the client should have: the newest state's head, each entity as the state of its last
	// update had it.
	auto compose = [&]( size_t now, const std::map<uint32_t, uint32_t>& from ) {
		net::StateFrame f;
		f.tick = states[now].tick;
		f.inputs = states[now].inputs;
		const net::StateLayout& l = layouts[now];
		auto put = [&]( const void* q, size_t n ) { f.state.insert( f.state.end(), (const uint8_t*)q, (const uint8_t*)q + n ); };
		put( &l.magic, 4 );
		put( &l.headSize, 4 );
		put( l.head, l.headSize );
		const uint32_t n = uint32_t( from.size() );
		put( &n, 4 );
		for ( const auto& [netId, tick] : from )
		{
			const net::StateSpan* e = layoutOf( &kept, tick )->Find( netId );
			put( &e->netId, 4 );
			put( &e->recordSize, 4 );
			put( e->record, e->recordSize );
			put( &e->bodiesSize, 4 );
			if ( e->bodiesSize > 0 )
			{
				put( &e->hash, 8 );
				put( e->bodies, e->bodiesSize );
			}
		}
		return f;
	};
	std::deque<net::StateFrame> client;
	auto stateOf = []( const void* context, uint32_t tick ) -> const net::StateFrame* {
		const net::StateFrame* found = nullptr;
		for ( const net::StateFrame& f : *static_cast<const std::deque<net::StateFrame>*>( context ) )
		{
			found = f.tick == tick ? &f : found;
		}
		return found;
	};
	std::map<uint32_t, uint32_t> last; // each entity the client has: the tick of its last update
	size_t updateBytes = 0, updateCount = 0, left = 0, removals = 0, carried = 0, eventsSent = 0;
	uint32_t serial = 0;
	for ( size_t i = 4; i < states.size(); ++i )
	{
		std::vector<net::EntityUpdate> updates;
		std::vector<uint32_t> removed;
		std::map<uint32_t, uint32_t> next;
		const uint32_t away = i % 20 == 10 && layouts[i].entities.empty() == false ? layouts[i].entities[0].netId : 0;
		for ( const auto& [netId, tick] : last )
		{
			if ( layouts[i].Find( netId ) == nullptr || netId == away )
			{
				removed.push_back( netId );
			}
		}
		for ( const net::StateSpan& e : layouts[i].entities )
		{
			if ( e.netId == away )
			{
				continue;
			}
			auto had = last.find( e.netId );
			if ( had != last.end() && e.netId % 4 == 2 && i % 5 == 1 )
			{
				// Carried (M257): against the record it has in its newest state, whatever its age.
				net::EntityUpdate u;
				u.netId = e.netId;
				u.carried = layoutOf( &kept, had->second )->Find( e.netId );
				u.version = had->second;
				updates.push_back( u );
				next[e.netId] = states[i].tick;
				carried += 1;
			}
			else if ( had == last.end() || e.netId % 2 == 1 || i % 3 == 0 )
			{
				updates.push_back( { e.netId, had != last.end() ? had->second : 0u } );
				next[e.netId] = states[i].tick;
			}
			else
			{
				next[e.netId] = had->second;
				left += 1;
			}
		}
		removals += removed.size();
		const net::StateFrame* base = i > 4 ? &states[i - 1] : nullptr;
		std::vector<uint8_t> message;
		std::vector<PlayerSlot> everyone;
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			everyone.push_back( PlayerSlot( slot ) );
		}
		// Events at characters (M257), every other state: two at one, one at another (by NetId), each
		// before the state's tick, its point to 1/64 m.
		std::vector<net::CharacterEvent> events;
		if ( i % 2 == 0 && layouts[i].entities.size() >= 2 )
		{
			const uint32_t a = layouts[i].entities[0].netId, b = layouts[i].entities[1].netId;
			for ( int k = 0; k < 3; ++k )
			{
				net::CharacterEvent e;
				e.character = k < 2 ? a : b;
				e.serial = serial++;
				e.record.type = uint16_t( 3 + k );
				e.record.netIdA = k == 1 ? 777u : e.character;
				e.record.netIdB = k == 2 ? a : 0u;
				e.record.tick = states[i].tick - 1 - uint32_t( k );
				e.record.value = k == 0 ? -5 : 0;
				e.record.late = k == 1 ? 1 : 0;
				e.record.point = { float( i ) * 0.25f, 1.5f, float( 2 - k ) * -0.015625f + 0.0f }; // (no -0: it comes back 0)
				e.record.vector = k == 2 ? b3Vec3{ 0.1f, -2.0f, 3.0f } : b3Vec3{};
				events.push_back( e );
			}
			eventsSent += events.size();
		}
		CHECK( net::EncodeUpdates( states[i], base, updates, removed, everyone, layoutOf, &kept, message, nullptr, nullptr, &events ) );
		ByteReader r( message.data(), message.size() );
		uint32_t tick = 0, baseTick = 0;
		net::StateFrame back;
		CHECK( net::ReadType( r ) == net::MsgType::State && net::ReadStateHeader( r, tick, baseTick ) );
		CHECK( baseTick == ( base != nullptr ? base->tick : net::kNoStateBase ) );
		const net::StateFrame* clientBase = base != nullptr ? stateOf( &client, base->tick ) : nullptr;
		CHECK( net::DecodeState( r, tick, clientBase, client.empty() ? nullptr : &client.back(), stateOf, &client, back ) );
		for ( int k = 0; k < 12; ++k )
		{
			// Cut short anywhere, or a byte changed anywhere: never a crash.
			std::vector<uint8_t> bad( message );
			const uint64_t r2 = NextRandom( rng );
			if ( k % 2 == 0 )
			{
				bad.resize( size_t( r2 % bad.size() ) );
			}
			else
			{
				bad[size_t( r2 % bad.size() )] ^= uint8_t( 1 + ( r2 >> 32 ) % 255 );
			}
			ByteReader br( bad.data(), bad.size() );
			net::StateFrame junk;
			uint32_t t2 = 0, b2 = 0;
			if ( net::ReadType( br ) == net::MsgType::State && net::ReadStateHeader( br, t2, b2 ) )
			{
				net::DecodeState( br, t2, clientBase, client.empty() ? nullptr : &client.back(), stateOf, &client, junk );
			}
		}
		last = next;
		CHECK( back.state == compose( i, last ).state );
		bool eventsSame = back.events.size() == events.size();
		for ( size_t k = 0; eventsSame && k < events.size(); ++k )
		{
			const net::CharacterEvent& x = events[k];
			const net::CharacterEvent& y = back.events[k];
			eventsSame = x.character == y.character && x.serial == y.serial &&
						 std::memcmp( &x.record, &y.record, sizeof( ModEventRecord ) ) == 0; // (the points are 64ths: exact)
		}
		CHECK( eventsSame );
		CHECK( std::memcmp( back.inputs.data(), states[i].inputs.data(), sizeof( states[i].inputs ) ) == 0 );
		client.push_back( std::move( back ) );
		updateBytes += base != nullptr ? message.size() : 0;
		updateCount += base != nullptr ? 1 : 0;
	}
	std::printf( "    updates: %zu entities left out (kept as the client had them), %zu named gone, %zu carried, %zu events; %zu bytes a state "
				 "on average\n",
				 left, removals, carried, eventsSent, updateBytes / std::max<size_t>( updateCount, 1 ) );
	CHECK( left > 100 && updateCount > 100 && removals > 0 && carried > 20 && eventsSent > 100 );
}

// --- The hybrid network model (M248; ROADMAP step 3) ---------------------------------------------

void UseHybridModel( ServerOptions& options )
{
	options.netModel = net::NetModel::Hybrid;
}

// LiveSource consumes latched presses and mouse deltas when sampled. Once
// prediction fills its window, the next input must wait for a runnable tick.
void CheckStalledInput( uint16_t port, net::NetModel model )
{
	Harness h( port, {}, {}, {}, [model]( ServerOptions& o ) { o.netModel = model; } );
	h.stepSeconds = 1.0 / 120.0;
	h.AddNetSim( uint16_t( port + 1 ), {} );
	Bot& bot = h.AddBot();
	GameClient& client = *bot.client;
	bool pending = false;
	uint32_t samples = 0;
	bot.script = [&]( uint32_t ) {
		PlayerInput in;
		++samples;
		if ( pending )
		{
			in.wheel = 1;
			pending = false;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	CHECK( client.State() == ClientState::Playing );
	net::NetSimConfig blackout;
	blackout.lossPercent = 100.0f;
	h.proxy->SetConfig( blackout );
	h.RunUntil( 1.6 );
	CHECK( client.GetStats().stalledSeconds > 0.0 );
	const uint32_t frozen = client.CurrentTick();
	samples = 0;
	pending = true;
	h.RunUntil( 1.7 );
	std::printf( "    frozen at tick %u, %u input samples during the stall\n", frozen, samples );
	CHECK( client.CurrentTick() == frozen && samples == 0 && pending );
	h.proxy->SetConfig( {} );
	uint32_t advanced = 0;
	h.RunUntil( 2.5, [&]( double ) { advanced += client.GetStats().ticksLastFrame; } );
	CHECK( client.State() == ClientState::Playing && client.CurrentTick() > frozen );
	CHECK( samples == advanced && !pending && client.GetStats().desyncs == 0 );
}

void TestStalledInput()
{
	CheckStalledInput( 48240, net::NetModel::Inputs );
	CheckStalledInput( 48242, net::NetModel::Hybrid );
}

// Where a bot's own body is, by tick: the server's (from its tick observer), and the bot's first
// prediction of it. How often the prediction was within 5 cm of where the server then had it.
struct OwnTrack
{
	std::map<uint32_t, b3Vec3> server, client;

	void Server( Simulation& sim, PlayerSlot slot )
	{
		if ( const Transform* t = sim.EntityTransform( sim.PlayerNetId( slot ) ) )
		{
			server[sim.Tick()] = t->position;
		}
	}
	void Client( GameClient& game )
	{
		Simulation* sim = game.Sim();
		// (Its own character is at the predicted tick, ahead of the physics.)
		const Transform* t = sim != nullptr && game.Hybrid() != nullptr && game.Hybrid()->StateTick() > 0
								 ? sim->EntityTransform( sim->PlayerNetId( game.Slot() ) )
								 : nullptr;
		if ( t != nullptr )
		{
			client.emplace( game.Hybrid()->PredictedTick(), t->position );
		}
	}
	// (Ticks both saw; how many of them within 5 cm.)
	std::pair<uint32_t, uint32_t> Near() const
	{
		uint32_t both = 0, within = 0;
		for ( const auto& [tick, at] : client )
		{
			auto it = server.find( tick );
			if ( it != server.end() )
			{
				both += 1;
				within += b3Distance( it->second, at ) < 0.05f ? 1 : 0;
			}
		}
		return { both, within };
	}
	// How far off the rest were: under 20 cm, under a metre, more (bumped, corrected).
	std::string Misses() const
	{
		uint32_t small = 0, middle = 0, large = 0;
		for ( const auto& [tick, at] : client )
		{
			auto it = server.find( tick );
			const float off = it != server.end() ? b3Distance( it->second, at ) : 0.0f;
			small += off >= 0.05f && off < 0.2f ? 1 : 0;
			middle += off >= 0.2f && off < 1.0f ? 1 : 0;
			large += off >= 1.0f ? 1 : 0;
		}
		return "off by 5 to 20 cm " + std::to_string( small ) + ", 20 cm to 1 m " + std::to_string( middle ) + ", more " + std::to_string( large );
	}
};

void CheckHybridClient( GameClient& c )
{
	const GameClient::Stats& s = c.GetStats();
	const HybridSession* hs = c.Hybrid();
	std::printf( "    %s: %llu states (%llu of no use), stalled %.2fs, %llu taken, %.1f ticks predicted again a state; its physics "
				 "%llu ticks (%llu waited for a frame), %d behind the server, %llu checksums, %llu desyncs\n",
				 c.Slot() == 0 ? "slot 0" : "a bot", (unsigned long long)s.statesReceived, (unsigned long long)s.statesIgnored,
				 s.stalledSeconds, hs ? (unsigned long long)hs->GetStats().states : 0ull,
				 hs && hs->GetStats().states > 0 ? double( hs->GetStats().resimulatedTicks ) / double( hs->GetStats().states ) : 0.0,
				 hs ? (unsigned long long)hs->GetStats().physicsSteps : 0ull, hs ? (unsigned long long)hs->GetStats().physicsStalls : 0ull,
				 int( s.physicsBehind ), (unsigned long long)s.checksumsVerified, (unsigned long long)s.desyncs );
}

// Server mods end to end in the hybrid: the mods session's shooting (a pistol, a kill, a ragdoll, a
// respawn, props), every client a hybrid client. The frames go without the inputs, the states come
// as changes, the physics is the server's (its checksums), and what the server decided reaches the
// clients: a kill by the state, its ragdoll by the physics events.
void TestHybridSession()
{
	Harness h( 47990, {}, {}, {}, UseHybridModel );
	const ModSchema& schema = h.server.Schema();
	ActionBits fire = kKeyUse;
	ActionBits pistol = kKeySlot1;
	ActionBits spawn = schema.ActionMask( "spawn_prop" );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		in.cameraPitch = kAimAtChest;
		uint32_t t = tick % 1000;
		if ( t >= 100 && t < 110 )
		{
			in.actions = pistol;
		}
		else if ( t >= 150 && t < 400 && ( t % 20 ) < 3 )
		{
			in.actions = fire;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.actions = ( tick % 40 ) < 3 ? spawn : 0;
		return in;
	};
	h.RunUntil( 1.5 );
	h.AddBot(); // walks about (its brain)
	Bot& shooter = h.bots[0];
	Bot& target = h.bots[1];
	Bot& walker = h.bots[2];

	OwnTrack track;
	h.server.SetTickObserver( [&] { track.Server( h.server.Sim(), walker.client->Slot() ); } );
	bool sawDeadOnClient = false;
	bool sawRagdollOnClient = false;
	const BoardField* deadField = schema.FindField( "combat.dead" );
	h.RunUntil( 9.0, [&]( double ) {
		track.Client( *walker.client );
		Simulation* sim = target.client->Sim();
		if ( sim == nullptr || target.client->Schema().fields.empty() )
		{
			return;
		}
		uint32_t me = sim->PlayerNetId( target.client->Slot() );
		sawDeadOnClient |= me != 0 && sim->BoardValue( me, deadField->slot ) == 1;
		for ( const auto& r : sim->Entities() )
		{
			sawRagdollOnClient |= flecs::entity( sim->World(), r.entity ).has<Ragdoll>();
		}
	} );
	h.server.SetTickObserver( {} );
	h.Report();

	Simulation& server = h.server.Sim();
	const uint32_t shooterId = server.PlayerNetId( shooter.client->Slot() );
	const uint32_t targetId = server.PlayerNetId( target.client->Slot() );
	CHECK( server.BoardValue( shooterId, schema.FindField( "combat.kills" )->slot ) >= 1 );
	CHECK( sawDeadOnClient );
	CHECK( sawRagdollOnClient );
	uint32_t owned = 0;
	for ( const auto& r : server.Entities() )
	{
		const Spawned* p = flecs::entity( server.World(), r.entity ).try_get<Spawned>();
		owned += p != nullptr && p->owner == targetId ? 1 : 0;
	}
	CHECK( owned > 0 );
	// The props mod's own kinds (its look's) joined the map every client got, and are what its spawn
	// button made here (the map has no spawnable kind of its own).
	uint32_t ownKinds = 0, propsMade = 0;
	for ( const EntityTemplate& t : target.client->Map().templates )
	{
		ownKinds += t.name.rfind( "props.", 0 ) == 0 ? 1 : 0;
	}
	for ( const auto& r : server.Entities() )
	{
		const flecs::entity e( server.World(), r.entity );
		const TemplateRef* kind = e.has<Spawned>() && e.get<Spawned>().owner == targetId ? e.try_get<TemplateRef>() : nullptr;
		propsMade += kind != nullptr && kind->index < server.Map().templates.size() && server.Map().templates[kind->index].name.rfind( "props.", 0 ) == 0;
	}
	std::printf( "    the props mod's kinds in the client's map: %u; made by its spawn button: %u of %u\n", ownKinds, propsMade, owned );
	CHECK( ownKinds == 6 && propsMade == owned );

	const GameServer::Stats& ss = h.server.GetStats();
	std::printf( "    server: %llu states sent (%llu whole), %.0f bytes each, %.2f ms a tick on them; %llu frame batches\n",
				 (unsigned long long)ss.statesSent, (unsigned long long)ss.statesWhole,
				 ss.statesSent ? double( ss.stateBytes ) / double( ss.statesSent ) : 0.0,
				 ss.ticks ? ss.stateMsTotal / double( ss.ticks ) : 0.0, (unsigned long long)ss.batchesSent );
	CHECK( ss.batchesSent > 0 );
	CHECK( ss.statesSent > 500 );
	CHECK( ss.statesWhole * 20 < ss.statesSent ); // whole only the first, and after a lost base
	for ( Bot& b : h.bots )
	{
		GameClient& c = *b.client;
		CheckHybridClient( c );
		CHECK( c.State() == ClientState::Playing );
		CHECK( c.Model() == net::NetModel::Hybrid );
		CHECK( c.Session() == nullptr && c.Hybrid() != nullptr );
		CHECK( c.GetStats().checksumsVerified > 10 && c.GetStats().desyncs == 0 );
		CHECK( c.GetStats().statesReceived > 150 );
		CHECK( c.GetStats().statesIgnored * 10 < c.GetStats().statesReceived );
		CHECK( c.Hybrid()->GetStats().rejected == 0 );
		CHECK( c.Hybrid()->GetStats().physicsSteps > 400 );
	}
	const auto [both, within] = track.Near();
	std::printf( "    the walker's own body predicted within 5 cm of the server's %u of %u ticks\n", within, both );
	CHECK( both > 200 );
	CHECK( within * 10 >= both * 8 );
}

// Puts the first eight players along a line once they are all in: 0, 30, 70, 150 m out and on.
class SpreadOutMod final : public mods::ServerMod
{
public:
	static constexpr int kPlayers = 8;
	static constexpr float kAlong[kPlayers] = { 0.0f, 30.0f, 70.0f, 150.0f, 180.0f, 200.0f, 230.0f, 250.0f };
	const char* Name() const override
	{
		return "test_spread_out";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		bool all = ctx.Tick() > 60;
		for ( PlayerSlot slot = 0; slot < kPlayers; ++slot )
		{
			all = all && ctx.InWorld( slot );
		}
		if ( done || all == false )
		{
			return;
		}
		for ( PlayerSlot slot = 0; slot < kPlayers; ++slot )
		{
			ctx.RespawnAt( ctx.PlayerNetId( slot ), { kAlong[slot], 1.5f, 0.0f }, 0.0f );
		}
		done = true;
	}
	bool done = false;
};

// A replacement worker starts with no jobs seen. It must wait for the new
// batch, even when the previous pool finished a job just before the resize.
void TestWorkerRestart()
{
	WorkerPool pool;
	for ( int threads : { 2, 1, 3, 0, 2 } )
	{
		pool.Start( threads );
		CHECK( pool.Threads() == threads );
		for ( int batch = 0; batch < 2; ++batch )
		{
			std::latch ready( threads + 1 );
			std::array<std::atomic<int>, 64> visits{};
			std::array<int, 4> counts{};
			pool.Run( visits.size(), [&]( size_t i, int worker ) {
				// Hold each participant's first item until all workers and the caller are in Run.
				if ( i <= size_t( threads ) )
				{
					ready.arrive_and_wait();
				}
				++visits[i];
				++counts[size_t( worker )];
			} );
			for ( int i = 0; i <= threads; ++i )
			{
				CHECK( counts[size_t( i )] > 0 );
			}
			for ( const auto& count : visits )
			{
				CHECK( count == 1 );
			}
		}
	}
}

// States by distance (M250): eight players 30 to 250 m apart on a wide floor, six on a lossy link;
// then with a budget much smaller than the entities there are. Each client's view of the others, against the server's at the same tick: the near ones
// within a few states' walk (every character in every state: exactly), and refreshed all along;
// the states smaller than with every character in every state.
// The crowd bench (M251) as a ratchet: fake players in a crowd, on a clock of the test's own (the
// same session, byte for byte, however slow the machine), and what each is sent must stay under
// the numbers below. Lower them as the bytes go down (docs/scaling.md); a change that raises
// them has to say why.
void TestCrowdBench()
{
	// What M257 measured (24 fake players within 10 m, fighting with what the tests' players start
	// with in the hand, the default mods but brawl; 5 s counted after 5 s of warming up), with a
	// little room. (M251: 59.5 B, 775 kbit/s, 3.5 whole; M253: 11.9 B, 491 kbit/s; M256: 203 kbit/s;
	// M255: 10.7 B, 190 kbit/s.)
	constexpr double kMostBytesPerOtherCharacter = 12.0; // on the wire, with what it holds and its input, not its events (10.6)
	constexpr double kMostKbitsPerPlayer = 185.0;		  // (163: events with their characters, once, not in every frame twice)
	// (4.2: an entity goes whole until its first is acknowledged; an item that waited unchanged
	// longer than a base is kept goes whole when it changes.)
	constexpr double kMostWholeRecordsPerState = 4.8;
	Harness h( 47960, {}, {}, {}, [&]( ServerOptions& o ) {
		o.netModel = net::NetModel::Hybrid;
		o.fakePlayers = 24;
		o.fakeRadius = 10.0f;
		o.fakeRoundTripMs = 100;
		o.fakeSeed = 7;
		o.fakeFight = true;
	} );
	const double dt = 1.0 / 60.0;
	for ( int tick = 0; tick < 600; ++tick )
	{
		h.server.Update( double( tick ) * dt );
	}
	const CrowdBench& b = h.server.Bench();
	std::printf( "%s", FormatBench( b ).c_str() );
	CHECK( b.fakes == 24 );
	CHECK( b.resyncs == 0 );
	CHECK( b.sampled > 0 && b.othersUpdated > 0 );
	// (The events at them apart: M257 sends them with their characters, not in the frames.)
	const double perOther = double( b.withoutEvents - std::min( b.withoutEvents, b.ownOnly ) ) / double( std::max<uint64_t>( b.othersUpdated, 1 ) );
	const double seconds = double( b.ticks ) / 60.0;
	const double kbits = double( b.wire ) * 8.0 / 1000.0 / ( double( b.fakes ) * seconds );
	std::printf( "    %.1f B per other character (at most %.0f), %.0f kbit/s per player (at most %.0f)\n", perOther,
				 kMostBytesPerOtherCharacter, kbits, kMostKbitsPerPlayer );
	CHECK( perOther <= kMostBytesPerOtherCharacter );
	CHECK( kbits <= kMostKbitsPerPlayer );
	// What a player is thought to have stays the state's entities, and the gone ones not yet
	// acknowledged (M250 let it grow without end once something was gone: everything after it in
	// NetId order then went whole in every state).
	const double wholePerState = double( b.wholeRecords ) / double( std::max<uint64_t>( b.sampled, 1 ) );
	std::printf( "    %.2f records whole a state (at most %.1f); known %llu at most, against %llu entities\n", wholePerState,
				 kMostWholeRecordsPerState, (unsigned long long)b.knownMost, (unsigned long long)b.entitiesMost );
	CHECK( wholePerState <= kMostWholeRecordsPerState );
	CHECK( b.knownMost <= b.entitiesMost + 64 );
}

// Feed exactly the same inputs through the real server with and without state
// workers. A small budget forces choices and a long run recycles the state ring.
// A reservation can itself be queued. It must delay a later command
// without turning into an entry in either frame.
void TestCommandReservation()
{
	mods::CommandQueue queue;
	InputFrame frame;
	SimCommand first, last;
	first.value = 1;
	last.value = 2;
	frame.commands.resize( kMaxCommandsPerFrame );
	queue.Add( frame, &first );
	for ( size_t i = 1; i < kMaxCommandsPerFrame; ++i )
	{
		queue.Add( frame, nullptr );
	}
	queue.Add( frame, &last );
	CHECK( queue.Pending() == kMaxCommandsPerFrame + 1 );
	frame.commands.clear();
	queue.Begin( frame );
	CHECK( frame.commands.size() == 1 && frame.commands.front() == first );
	CHECK( queue.Pending() == 1 );
	queue.Add( frame, &first );
	frame.commands.clear();
	queue.Begin( frame );
	CHECK( frame.commands.size() == 2 && frame.commands[0] == last && frame.commands[1] == first );
	CHECK( queue.Pending() == 0 );
}

// Exercise the ordinary join path, without recorded inputs or benchmark flags.
void TestDeathmatchMassJoin()
{
	const auto path = std::filesystem::temp_directory_path() / "cb_mass_join.cbr";
	constexpr unsigned ticks = 12;
	std::vector<std::vector<SimCommand>> expected( ticks );
	std::vector<uint64_t> physics( ticks );
	for ( int mode = 0; mode < 5; ++mode )
	{
		{
			Harness h( uint16_t( 47965 + mode ), path.string(), {}, { { "test.mods", "brawl" } }, [&]( ServerOptions& o ) {
				o.fakePlayers = 255;
				o.fakeRadius = 15;
				o.fakeSeed = 42;
				o.fakeFight = true;
				if ( mode )
				{
					o.modOptions[ScoreOption( ScoreMode( mode ) )] = "1";
				}
			} );
			for ( unsigned t = 0; t < ticks; ++t )
			{
				h.server.Update( double( t ) / 60.0 );
				const auto hash = h.server.Sim().PhysicsHash();
				if ( mode == 0 )
				{
					physics[t] = hash;
				}
				CHECK( physics[t] == hash );
			}
			CHECK( h.server.Tick() == ticks );
		}
		net::ReplayReader replay;
		std::string error;
		CHECK( replay.Open( path.string(), error ) && !replay.Truncated() && replay.Frames().size() == ticks );
		std::filesystem::remove( path );
		const auto* field = replay.Schema().FindField( "deathmatch.score" );
		CHECK( field );
		unsigned writes = 0;
		for ( const auto& frame : replay.Frames() )
		{
			std::vector<SimCommand> gameplay;
			for ( const auto& cmd : frame.commands )
			{
				if ( cmd.type == CommandType::SetField && cmd.target && cmd.index == field->slot )
				{
					++writes;
				}
				else
				{
					gameplay.push_back( cmd );
				}
			}
			if ( !mode )
			{
				CHECK( frame.tick != 0 || frame.commands.size() == kMaxCommandsPerFrame );
				expected[frame.tick] = gameplay;
			}
			CHECK( gameplay == expected[frame.tick] );
		}
		CHECK( writes == ( mode ? 0u : 255u ) );
	}
}

void TestCrowdPlayback()
{
	const auto path = std::filesystem::temp_directory_path() / "cb_crowd_playback.cbr";
	constexpr uint32_t ticks = 240;
	auto configure = []( ServerOptions& o ) {
		o.netModel = net::NetModel::Hybrid;
		o.fakePlayers = 12;
		o.fakeWarmupSeconds = 1.0f;
		o.fakeSeed = 7;
		o.fakeRadius = 10.0f;
		o.fakeFight = true;
		o.stateBudget = 2;
		o.stateEvery = 3;
	};
	auto advance = []( GameServer& server ) {
		double now = 0.0;
		for ( uint32_t t = 0; t < ticks; ++t )
		{
			server.Update( now );
			now += 1.0 / 60.0;
		}
		CHECK( server.Tick() == ticks );
	};
	std::vector<uint64_t> hashes( ticks + 1 );
	{
		Harness h( 47961, path.string(), {}, {}, configure );
		advance( h.server );
		for ( uint32_t t = 0; t <= ticks; ++t )
		{
			CHECK( h.server.GetRecordedHash( t, hashes[t] ) );
		}
	}
	auto inputs = std::make_shared<net::ReplayReader>();
	std::string error;
	const bool loaded = inputs->Open( path.string(), error );
	std::filesystem::remove( path );
	CHECK( loaded && inputs->Frames().size() == ticks );
	if ( !loaded || inputs->Frames().size() != ticks )
	{
		return;
	}
	uint64_t digest = 0, wire = 0;
	for ( int workers : { 0, 3 } )
	{
		Harness h( uint16_t( 47962 + workers ), {}, {}, {}, [&]( ServerOptions& o ) {
			configure( o );
			o.fakeInputs = inputs;
			o.fakeSeed = 99; // A brain run by mistake would give different inputs.
			o.fakeFight = false;
			o.stateThreads = workers;
		} );
		advance( h.server );
		for ( uint32_t t = 0; t <= ticks; ++t )
		{
			uint64_t actual = 0;
			CHECK( h.server.GetRecordedHash( t, actual ) && actual == hashes[t] );
		}
		const CrowdBench& bench = h.server.Bench();
		CHECK( bench.fakeInputMs == 0.0 && bench.planDigest != 0 && bench.wire > 0 );
		if ( workers == 0 )
		{
			digest = bench.planDigest;
			wire = bench.wire;
		}
		CHECK( bench.planDigest == digest && bench.wire == wire );
	}
}

void TestHybridFar()
{
	LevelLayout wide;
	wide.name = "net_test_wide";
	wide.spawnCenter = { 0.0f, 1.5f, 0.0f };
	wide.statics.push_back( { { 60.0f, -0.5f, 0.0f }, { 200.0f, 0.5f, 200.0f }, 0.0f, 0.0f } );
	QuantizeLayout( wide );
	std::vector<uint8_t> bytes;
	SerializeMap( wide, bytes );
	const std::string mapPath = ( std::filesystem::temp_directory_path() / "cb_net_test_wide.cbmap" ).string();
	std::string error;
	CHECK( WriteMapFile( mapPath, bytes, error ) );

	struct Run
	{
		bool placed = false;
		double bytesPerState = 0.0;
		float farError = 0.0f; // metres, the worst (the nearest is 30 m away)
		double errorSum = 0.0;
		uint32_t compared = 0, refreshes = 0;	 // of the far ones: how often one moved on a client
		uint64_t desyncs = 0;
		uint64_t carried = 0, corrupt = 0; // updates against what a client has (M257); states it could not read
	};
	auto run = [&]( uint16_t port, bool byDistance, uint32_t budget = 256 ) {
		std::vector<std::unique_ptr<mods::ServerMod>> mods;
		mods.push_back( std::make_unique<SpreadOutMod>() );
		const SpreadOutMod* spread = static_cast<const SpreadOutMod*>( mods.back().get() );
		Harness h( port, {}, mapPath, {}, [&]( ServerOptions& o ) {
			UseHybridModel( o );
			o.statesByDistance = byDistance;
			o.stateBudget = budget;
			o.stateThreads = byDistance ? 2 : 0; // (the threaded path: the bytes are the same)
		}, std::move( mods ) );
		h.AddBot();
		h.AddBot();
		net::NetSimConfig bad;
		bad.latencyMs = 25;
		bad.jitterMs = 5;
		bad.lossPercent = 3.0f;
		bad.seed = 5;
		h.AddNetSim( uint16_t( port + 1 ), bad );
		for ( int i = 2; i < SpreadOutMod::kPlayers; ++i )
		{
			h.AddBot();
		}
		// Do not mix the initial teleport with position error while walking.
		// The spawn row ends at x=5.25. The nearest remote destination is
		// x=30. Require both observers to see the initial spread by 12 s.
		Run out;
		out.placed = h.WaitFor( 12.0, [&] {
			if ( !spread->done )
			{
				return false;
			}
			for ( int observer : { 0, 2 } )
			{
				GameClient& c = *h.bots[observer].client;
				Simulation* sim = c.Sim();
				for ( PlayerSlot slot = 1; slot < SpreadOutMod::kPlayers; ++slot )
				{
					const Transform* t = sim ? sim->EntityTransform( sim->PlayerNetId( slot ) ) : nullptr;
					if ( !t || t->position.x < SpreadOutMod::kAlong[slot] * 0.5f )
					{
						return false;
					}
				}
			}
			return true;
		} );
		if ( !out.placed )
		{
			std::printf( "    initial spread did not reach both observers on port %u\n", port );
			return out;
		}
		h.RunUntil( std::max( 4.0, h.Now() ) + 1.0 );
		// Where the server had each player, by tick.
		std::map<uint32_t, std::array<b3Vec3, SpreadOutMod::kPlayers>> had;
		h.server.SetTickObserver( [&] {
			Simulation& s = h.server.Sim();
			std::array<b3Vec3, SpreadOutMod::kPlayers>& at = had[s.Tick()];
			for ( PlayerSlot slot = 0; slot < SpreadOutMod::kPlayers; ++slot )
			{
				const Transform* t = s.EntityTransform( s.PlayerNetId( slot ) );
				at[slot] = t != nullptr ? t->position : b3Vec3{};
			}
		} );
		const uint64_t sentBefore = h.server.GetStats().statesSent, bytesBefore = h.server.GetStats().stateBytes;
		const uint64_t carriedBefore = h.server.GetStats().updatesCarried;
		std::array<std::array<b3Vec3, SpreadOutMod::kPlayers>, 2> seen{};
		const double from = h.Now();
		h.RunUntil( from + 4.0, [&]( double ) {
			for ( int k = 0; k < 2; ++k )
			{
				GameClient& c = *h.bots[k == 0 ? 0 : 2].client;
				Simulation* sim = c.Sim();
				const PlayerSlot me = c.Slot();
				auto server = sim != nullptr && c.Hybrid() != nullptr ? had.find( c.Hybrid()->PlacedTick() ) : had.end();
				if ( server == had.end() )
				{
					continue;
				}
				for ( PlayerSlot slot = 0; slot < SpreadOutMod::kPlayers; ++slot )
				{
					const Transform* t = slot != me ? sim->EntityTransform( sim->PlayerNetId( slot ) ) : nullptr;
					if ( t == nullptr )
					{
						continue;
					}
					const float off = b3Length( b3Sub( t->position, server->second[slot] ) );
					out.farError = std::max( out.farError, off );
					out.errorSum += off;
					out.compared += 1;
					out.refreshes += b3Length( b3Sub( t->position, seen[k][slot] ) ) > 0.001f ? 1 : 0;
					seen[k][slot] = t->position;
				}
			}
		} );
		h.server.SetTickObserver( {} );
		const GameServer::Stats& ss = h.server.GetStats();
		out.bytesPerState = double( ss.stateBytes - bytesBefore ) / double( std::max<uint64_t>( ss.statesSent - sentBefore, 1 ) );
		out.carried = ss.updatesCarried - carriedBefore;
		for ( Bot& b : h.bots )
		{
			CheckHybridClient( *b.client );
			out.desyncs += b.client->GetStats().desyncs + b.client->Hybrid()->GetStats().rejected;
			out.corrupt += b.client->GetStats().statesCorrupt;
		}
		return out;
	};
	const Run byDistance = run( 48110, true );
	const Run all = run( 48120, false );
	// A budget of 6 a state, of the 56 entities (7 a player, a group sent whole: one group a state):
	// they come round in turn.
	const Run few = run( 48130, true, 6 );
	CHECK( byDistance.placed && all.placed && few.placed );
	const double fewError = few.errorSum / double( std::max( few.compared, 1u ) );
	std::printf( "    with 6 a state: %.0f bytes a state, off by %.2f m on average, %.2f at most; %llu updates carried\n", few.bytesPerState, fewError,
				 few.farError, (unsigned long long)few.carried );
	const double meanError = byDistance.errorSum / double( std::max( byDistance.compared, 1u ) );
	std::printf( "    by distance: %.0f bytes a state (every character: %.0f); the others on a client off by %.2f m on average, %.2f at most "
				 "(%.2f with every character), %u compared, %u moved\n",
				 byDistance.bytesPerState, all.bytesPerState, meanError, byDistance.farError, all.farError, byDistance.compared, byDistance.refreshes );
	CHECK( byDistance.desyncs == 0 && all.desyncs == 0 );
	CHECK( all.compared > 1000 );
	CHECK( byDistance.corrupt == 0 && all.corrupt == 0 && few.corrupt == 0 );
	CHECK( byDistance.compared > 1000 && byDistance.refreshes > 200 );
	// (A far one is refreshed as much less often as it is further, M257, but at least every 12th
	// state, 6th in view: walking all that time, and twice that when a refresh is lost. Without the
	// least, 7.1 m on CI's Linux GCC.)
	CHECK( meanError < 1.5 && byDistance.farError < 7.0f );
	CHECK( all.farError < 0.01f );
	// (Every entity comes round, a few states later in turn.)
	CHECK( few.desyncs == 0 && few.compared > 1000 && fewError < 2.0 && few.farError < 10.0f );
	// (Since M253 the others cost a few bytes each, so a budget of entities saves next to nothing:
	// a state is mostly its head and the own character. What it still must not do is cost more:
	// what waits longer than a base is kept went whole until M257; it goes against the record the
	// client has, carried. How many is the link's timing: state_codec checks them byte for byte.)
	CHECK( few.bytesPerState < byDistance.bytesPerState * 1.1 );
	// (The own character and what it holds stay a good part of a state: the far ones' share is what
	// goes, and it grows with the players; cb_bot measures it.)
	CHECK( byDistance.bytesPerState < all.bytesPerState * 0.9 );
}

// Puts slot 0 and slot 1 `apart` metres apart (8 by default), facing each other, once both are in.
class FaceOffMod final : public mods::ServerMod
{
public:
	// sayEvery: once they face off, a word of this mod's at player 0 that often (ticks; 0: none).
	explicit FaceOffMod( float apart = 8.0f, uint32_t sayEvery = 0 )
		: m_apart( apart )
		, m_sayEvery( sayEvery )
	{
	}
	const char* Name() const override
	{
		return "test_face_off";
	}
	void Declare( mods::Declarations& declare ) override
	{
		if ( m_sayEvery != 0 )
		{
			m_said = declare.Event( "test.face_off.said" );
		}
	}
	void Tick( mods::Context& ctx ) override
	{
		if ( done && m_sayEvery != 0 && ctx.Tick() % m_sayEvery == 0 )
		{
			ctx.Emit( m_said, SlotTarget( 0 ) );
		}
		if ( done || ctx.Tick() < 60 || ctx.InWorld( 0 ) == false || ctx.InWorld( 1 ) == false )
		{
			return;
		}
		ctx.RespawnAt( ctx.PlayerNetId( 0 ), { 0.0f, 1.5f, -0.5f * m_apart }, 0.0f );
		ctx.RespawnAt( ctx.PlayerNetId( 1 ), { 0.0f, 1.5f, 0.5f * m_apart }, 3.1415927f );
		done = true;
	}
	bool done = false;

private:
	float m_apart;
	uint32_t m_sayEvery = 0;
	mods::EventHandle m_said;
};

// Lag compensation of the motions (M250, SimConfig::compensation): the brawl kit's jab, a find, from
// a player 50 ms each way from the server, at a player running across its front 1.6 m away. The
// jab strikes 22 ticks after the press, so the attacker presses as a player would, when its game
// shows the target coming in front by then. Each strike, on the server, is compared with what the
// attacker's own game showed on that tick: the target clearly in the fist's reach, or clearly out
// of it. With lag compensation the server agrees with every one; without, it strikes where the
// target is by then, and most of those the attacker saw land are missed.
void TestBrawlLagCompensation()
{
	struct Result
	{
		int strikes = 0;
		int seenIn = 0, hitIn = 0;	 // in reach as the attacker saw it, and of those hit
		int seenOut = 0, hitOut = 0; // out of reach, and of those hit
		bool found = false;			 // the jab and its event, in the schema
		int strayHits = 0;			 // hits on a tick without a strike
		uint32_t seenBack = 0;		 // the attacker's inputs said, the most
		int unjudged = 0;			 // strikes the server could not see as the attacker did (below)
	};
	auto run = [&]( uint16_t port, uint32_t ms ) {
		std::vector<std::unique_ptr<mods::ServerMod>> mods;
		mods.push_back( std::make_unique<FaceOffMod>( 1.6f ) );
		const FaceOffMod* faceOff = static_cast<const FaceOffMod*>( mods.back().get() );
		Harness h( port, {}, {}, { { "test.mods", "brawl" }, { "combat.max_health", "1000000" } }, [&]( ServerOptions& o ) {
			UseHybridModel( o );
			o.lagCompensationMs = ms;
		}, std::move( mods ) );
		const ModSchema& schema = h.server.Schema();
		const int jabHit = schema.FindEvent( "brawl.jab.hit" );
		std::string warnings;
		const std::shared_ptr<const Motions> motions = CompileMotions( schema, warnings );
		int jab = -1;
		for ( size_t i = 0; motions != nullptr && i < motions->list.size(); ++i )
		{
			jab = motions->list[i].name == "brawl.fist/Jab" ? int( i ) : jab;
		}
		Result out;
		out.found = jabHit >= 0 && jab >= 0;
		if ( out.found == false )
		{
			return out;
		}
		net::NetSimConfig link;
		link.latencyMs = 50;
		h.AddNetSim( uint16_t( port + 1 ), link );
		h.AddBot();
		h.AddBot();
		Bot& attacker = h.bots[0];
		Bot& target = h.bots[1];
		Simulation& server = h.server.Sim();
		// The target: running across the attacker's front, sprinting, toward 2.5 m one side and back
		// (turning about when it gets there), by where it is.
		target.script = [&]( uint32_t tick ) {
			PlayerInput in;
			const Transform* at = server.EntityTransform( server.PlayerNetId( target.client->Slot() ) );
			const float goal = ( tick / 60 ) % 2 == 0 ? 2.5f : -2.5f;
			if ( at == nullptr || faceOff->done == false )
			{
				return in;
			}
			// (Toward +x: yaw a quarter turn, its right +z; toward -x, its right -z.)
			const bool east = at->position.x < goal;
			in.cameraYaw = east ? 16384 : 49152;
			if ( std::fabs( at->position.x - goal ) > 0.1f )
			{
				in.moveForward = 127;
				in.buttons = BtnSprint;
			}
			// (And back to 1.6 m away, when a jab has thrown it back.)
			if ( std::fabs( at->position.z - 0.8f ) > 0.1f )
			{
				in.moveRight = ( at->position.z < 0.8f ) == east ? int8_t( 127 ) : int8_t( -127 );
			}
			return in;
		};
		// The attacker stands facing +z, the fist out, and jabs as a player would: when its own game
		// shows the target coming to the front by the strike (22 ticks after the press), at most every
		// 100 ticks (the combo's window is over by then: never a finisher). Where its game has the
		// target, by tick.
		std::map<uint32_t, float> seenAcross; // the target's x from the attacker's, as its game shows it
		uint32_t pressedAt = 0;
		float lastComing = 0.0f; // (where it saw the target would be by the strike, the tick before)
		uint32_t lastComingAt = 0;
		attacker.script = [&]( uint32_t tick ) {
			PlayerInput in;
			in.actions = tick >= 280 && tick < 290 ? kKeySlot1 : 0;
			Simulation* sim = attacker.client->Sim();
			const uint32_t me = sim != nullptr ? sim->PlayerNetId( attacker.client->Slot() ) : 0;
			const uint32_t them = sim != nullptr ? sim->PlayerNetId( target.client->Slot() ) : 0;
			const Transform* at = me != 0 ? sim->EntityTransform( me ) : nullptr;
			const Transform* to = them != 0 ? sim->EntityTransform( them ) : nullptr;
			if ( at != nullptr && to != nullptr )
			{
				seenAcross[tick] = to->position.x - at->position.x;
			}
			const auto before = seenAcross.find( tick - 4 );
			if ( faceOff->done && tick > 330 && tick >= pressedAt + 100 && before != seenAcross.end() && seenAcross.count( tick ) > 0 )
			{
				const float x = seenAcross[tick];
				const float coming = x + ( x - before->second ) / 4.0f * 22.0f;
				// In front by then: close to it, or crossing it since the tick before (its game shows the
				// target in steps of a state: the estimate may jump over a narrow window, M256).
				const bool crossing = lastComingAt + 1 == tick && ( coming > 0.0f ) != ( lastComing > 0.0f ) && std::fabs( coming ) < 0.35f &&
									  std::fabs( lastComing ) < 0.35f;
				pressedAt = std::fabs( coming ) < 0.2f || crossing ? tick : pressedAt;
				lastComing = coming;
				lastComingAt = tick;
			}
			in.actions |= pressedAt != 0 && tick < pressedAt + 3 ? kKeyUse : 0;
			return in;
		};
		h.RunUntil( 4.0 );
		// Each strike (the wait for it ends, by the marker or its time: the step of its finds starts, the
		// first after the press), how far back the input of its tick said the attacker saw, whether that
		// input came late (the server used the one before: not what the attacker saw on the tick), and
		// what it hit.
		struct Strike
		{
			uint32_t back = 0;
			bool late = false;
		};
		std::map<uint32_t, Strike> strikes;
		std::set<uint32_t> hits;
		uint32_t counted = 0;
		uint64_t late = h.server.GetStats().lateInputs;
		uint64_t cut = h.server.SeenCappedOf( attacker.client->Slot() );
		h.server.SetTickObserver( [&] {
			const uint32_t me = server.PlayerNetId( attacker.client->Slot() );
			const flecs::entity e = server.FindEntity( me );
			const uint32_t tick = server.Tick() - 1;
			// (Either player's: the count is the server's. Or it said further back than its round trip
			// explains, M265: judged as the limit says.)
			const bool lateNow = h.server.GetStats().lateInputs != late || h.server.SeenCappedOf( attacker.client->Slot() ) != cut;
			late = h.server.GetStats().lateInputs;
			cut = h.server.SeenCappedOf( attacker.client->Slot() );
			if ( e.is_valid() && server.HasMotionState( e ) )
			{
				const uint32_t back = h.server.LastInputs()[attacker.client->Slot()].seenBack;
				out.seenBack = std::max<uint32_t>( out.seenBack, back );
				const MotionState state = server.GetMotionState( e );
				if ( size_t( jab ) < state.slots.size() && state.slots[size_t( jab )].step == 1 && state.slots[size_t( jab )].stepTick == tick )
				{
					strikes[tick] = { back, lateNow };
				}
			}
			const SimGlobals& g = server.Globals();
			const uint32_t them = server.PlayerNetId( target.client->Slot() );
			for ( ; counted < g.modEventCount; ++counted )
			{
				const ModEventRecord& r = g.modEvents[counted % kModEventHistory];
				if ( int( r.type ) == jabHit && r.netIdA == me && r.netIdB == them )
				{
					hits.insert( r.tick );
				}
			}
		} );
		counted = server.Globals().modEventCount;
		// (In reach: the target's centre within the fist's box, 0.4 m each side, and its own 0.3 m
		// round: 0.7 m. Clearly: 0.3 m inside, or 0.15 m outside. With lag compensation, a strike the
		// server could not see as the attacker did is not judged: its input late, or saying further
		// back than the server keeps the past or than the attacker's round trip explains (M265); the
		// server strikes as the input before says, or as far back as it allows, by design. Seen only
		// on a machine that stalls: none on one that keeps time. What still disagrees after a stall
		// (M271): its game showed the target from an update older than the state it placed (states
		// by distance left it out of a few), and the server rewinds everyone to the state's tick.)
		const uint32_t window = server.Config().compensation;
		auto tally = [&] {
			out.strikes = out.seenIn = out.hitIn = out.seenOut = out.hitOut = out.unjudged = 0;
			for ( const auto& [tick, strike] : strikes )
			{
				out.strikes += 1;
				const auto seen = seenAcross.find( tick );
				if ( seen == seenAcross.end() )
				{
					continue;
				}
				if ( window > 0 && ( strike.late || strike.back > window ) )
				{
					out.unjudged += 1;
					continue;
				}
				const float across = std::fabs( seen->second );
				const bool hit = hits.count( tick ) > 0;
				if ( across < 0.4f )
				{
					out.seenIn += 1;
					out.hitIn += hit ? 1 : 0;
				}
				else if ( across > 0.85f )
				{
					out.seenOut += 1;
					out.hitOut += hit ? 1 : 0;
				}
			}
		};
		// To 26 s, enough on a machine that keeps time. One that does not (CI's shared macOS runner,
		// M261.8: 2 strikes seen clearly in reach where 5 to 9 are usual) aims worse and strikes less
		// often: the run goes on, to 56 s at most, until it has what the checks below need.
		for ( double until = 26.0;; until += 5.0 )
		{
			h.RunUntil( until );
			tally();
			if ( ( out.strikes >= 8 && out.seenIn >= 3 ) || until >= 56.0 )
			{
				break;
			}
		}
		h.server.SetTickObserver( {} );
		for ( uint32_t tick : hits )
		{
			out.strayHits += strikes.count( tick ) == 0 ? 1 : 0;
		}
		for ( Bot& b : h.bots )
		{
			CheckHybridClient( *b.client );
		}
		return out;
	};
	const Result with = run( 48160, 500 );
	const Result without = run( 48170, 0 );
	CHECK( with.found && without.found );
	CHECK( with.strayHits == 0 && without.strayHits == 0 ); // (every hit was on a strike)
	std::printf( "    jabs at a running player (seen %u ticks back at most): %d strikes (%d not judged); seen in reach %d, hit %d; "
				 "seen out of reach %d, hit %d. Without: %d strikes; in reach %d, hit %d; out %d, hit %d\n",
				 with.seenBack, with.strikes, with.unjudged, with.seenIn, with.hitIn, with.seenOut, with.hitOut, without.strikes, without.seenIn,
				 without.hitIn, without.seenOut, without.hitOut );
	CHECK( with.strikes >= 8 && without.strikes >= 8 && with.seenBack >= 4 );
	// With: every strike clearly in reach hits, none clearly out of it does.
	CHECK( with.seenIn + with.seenOut >= 3 && with.hitIn == with.seenIn && with.hitOut == 0 );
	// Without: most of those it saw land are missed.
	CHECK( without.seenIn >= 3 && without.hitIn * 2 <= without.seenIn );
}

// Puppets (M253, M254): another's character as a few numbers, its animation run by each client.
// The brawl kit's fighter walks about and jabs at a player 1.6 m off, through a link of 50 ms each
// way that loses 3% of what it carries; on the other's game it is a puppet (no inputs of it, its
// record without its animation), and every layer of its state machine is in the state the server's
// is, at the tick it stands as, its clock within a tick of the server's (never more than a few apart
// after a lost state: the next brings the layer's state again).
void TestHybridPuppets()
{
	std::vector<std::unique_ptr<mods::ServerMod>> mods;
	// (A word of a mod's at the fighter every 40 ticks: until M296 the item mod said item.use on each
	// jab, which the fist's sheet rules now.)
	mods.push_back( std::make_unique<FaceOffMod>( 1.6f, 40 ) );
	const FaceOffMod* faceOff = static_cast<const FaceOffMod*>( mods.back().get() );
	Harness h( 48180, {}, {}, { { "test.mods", "brawl" }, { "combat.max_health", "1000000" } }, UseHybridModel, std::move( mods ) );
	net::NetSimConfig link;
	link.latencyMs = 50;
	link.lossPercent = 3.0f;
	h.AddNetSim( 48181, link );
	h.AddBot();
	h.AddBot();
	Bot& fighter = h.bots[0];
	Bot& watcher = h.bots[1];
	// The fighter: the fist out, then a jab every 40 ticks, and walking a while now and then.
	fighter.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = tick >= 280 && tick < 290 ? kKeySlot1 : 0;
		if ( faceOff->done && tick > 330 )
		{
			in.actions |= tick % 40 < 3 ? kKeyUse : 0;
			in.moveForward = ( tick / 120 ) % 3 == 1 ? int8_t( 60 ) : int8_t( 0 );
			in.moveRight = ( tick / 120 ) % 3 == 2 ? int8_t( -90 ) : int8_t( 0 );
		}
		return in;
	};
	h.RunUntil( 5.0 );
	Simulation& server = h.server.Sim();
	const uint32_t fighterId = server.PlayerNetId( fighter.client->Slot() );
	// The server's animation of it, by the state it is in (after the tick before).
	struct Layers
	{
		uint8_t count = 0;
		uint8_t state[8] = {};
		float stateTime[8] = {};
	};
	auto layersOf = []( const AnimState& a ) {
		Layers out;
		out.count = uint8_t( std::min<size_t>( a.graph.size(), 8 ) );
		for ( size_t l = 0; l < out.count; ++l )
		{
			out.state[l] = a.graph[l].started ? a.graph[l].state : 0xFF;
			out.stateTime[l] = a.graph[l].stateTime;
		}
		return out;
	};
	std::map<uint32_t, Layers> onServer;
	std::set<std::pair<size_t, uint8_t>> statesSeen; // (layer, state) the server's went through
	// The events at the fighter (M257): the server's (each type and tick), and what each game heard
	// of them from the server (HybridSession::HeardEvents).
	using Said = std::multiset<std::pair<uint16_t, uint32_t>>;
	Said onServerEvents, saidByModsOnServer, heardBy[2];
	uint32_t heardSeen[2] = {};
	const uint32_t eventsFrom = server.Tick() + 30;
	h.server.SetTickObserver( [&] {
		// (Those sent with a character: not one for everyone.)
		for ( const Simulation::StepEvent& s : server.StepEvents() )
		{
			if ( s.record.netIdA == fighterId && s.character != 0 )
			{
				onServerEvents.insert( { s.record.type, s.record.tick } );
				// (M297.5: and what is about another character, a jab that landed: the server's word.)
				if ( s.command || server.AboutAnotherCharacter( s.record ) )
				{
					saidByModsOnServer.insert( { s.record.type, s.record.tick } );
				}
			}
		}
		if ( const AnimStateCopy a = server.EntityAnimState( fighterId ) )
		{
			onServer[server.Tick()] = layersOf( *a );
			for ( size_t l = 0; l < a->graph.size(); ++l )
			{
				statesSeen.insert( { l, a->graph[l].state } );
			}
		}
	} );
	uint32_t samples = 0, same = 0, within = 0, puppet = 0;
	float worst = 0.0f;
	const float dt = 1.0f / 60.0f;
	h.RunUntil( 16.0, [&]( double ) {
		Simulation* sim = watcher.client->Sim();
		const HybridSession* hs = watcher.client->Hybrid();
		if ( sim == nullptr || hs == nullptr )
		{
			return;
		}
		for ( int b = 0; b < 2; ++b )
		{
			const HybridSession* heard = h.bots[size_t( b )].client->Hybrid();
			const uint32_t count = heard != nullptr ? heard->HeardCount() : 0;
			for ( uint32_t n = std::max( heardSeen[b], count - std::min( count, HybridSession::kHeardHistory ) ); n < count; ++n )
			{
				const ModEventRecord& e = heard->HeardEvents()[n % HybridSession::kHeardHistory];
				if ( e.netIdA == fighterId )
				{
					heardBy[b].insert( { e.type, e.tick } );
				}
			}
			heardSeen[b] = count;
		}
		const flecs::entity e = sim->FindEntity( fighterId );
		const AnimStateCopy a = sim->EntityAnimState( fighterId );
		const auto it = onServer.find( hs->PlacedTick() );
		if ( e.is_valid() == false || a == nullptr || it == onServer.end() )
		{
			return;
		}
		puppet += e.has<PuppetState>() ? 1 : 0;
		const Layers mine = layersOf( *a );
		const Layers& theirs = it->second;
		samples += 1;
		bool allSame = mine.count == theirs.count;
		float off = 0.0f;
		for ( size_t l = 0; allSame && l < mine.count; ++l )
		{
			allSame = mine.state[l] == theirs.state[l];
			off = std::max( off, std::fabs( mine.stateTime[l] - theirs.stateTime[l] ) );
		}
		same += allSame ? 1 : 0;
		within += allSame && off <= 1.5f * dt ? 1 : 0;
		worst = allSame ? std::max( worst, off ) : worst;
	} );
	h.server.SetTickObserver( {} );
	// (Those of the second before the end may still be on their way.)
	const uint32_t eventsTo = server.Tick() - 60;
	auto inWindow = [&]( const Said& all ) {
		Said out;
		for ( const auto& [type, tick] : all )
		{
			if ( tick >= eventsFrom && tick < eventsTo )
			{
				out.insert( { type, tick } );
			}
		}
		return out;
	};
	// The other's game hears every one, once; the fighter's own only what a mod said (the face-off's
	// word, a hit's combat.damage) and what is about another character (M297.5: a jab that landed):
	// the rest (its fist's used, the jab's start) it says itself, predicting.
	const Said all = inWindow( onServerEvents ), saidByMods = inWindow( saidByModsOnServer );
	const Said watcherHeard = inWindow( heardBy[1] ), fighterHeard = inWindow( heardBy[0] );
	std::printf( "    the events at the fighter: %zu on the server (%zu a mod's), the other's game heard %zu, its own %zu\n", all.size(), saidByMods.size(),
				 watcherHeard.size(), fighterHeard.size() );
	CHECK( all.size() >= 20 && saidByMods.size() >= 10 && all.size() > saidByMods.size() );
	CHECK( watcherHeard == all );
	CHECK( fighterHeard == saidByMods );
	for ( Bot& b : h.bots )
	{
		CheckHybridClient( *b.client );
	}
	std::printf( "    the fighter on the other's game: %u looks (%u as a puppet), every layer in the server's state in %u, its clock within a "
				 "tick in %u (%.0f ms off at most); the server's went through %zu states\n",
				 samples, puppet, same, within, double( worst ) * 1000.0, statesSeen.size() );
	CHECK( samples > 300 && puppet == samples );
	CHECK( statesSeen.size() >= 4 ); // (it walked, jabbed and stood)
	CHECK( same * 100 >= samples * 97 );
	CHECK( within * 100 >= samples * 95 );

	// What the fighter carries (M260): what it has put away out of sight (the brawl kit's other
	// skills) is not on the watcher's game, which knows it all from its puppet; what is in its hand
	// is. Its own game has every one of its items.
	{
		uint16_t onServerKinds[kPuppetKinds], watcherKinds[kPuppetKinds];
		uint8_t onServerCount = 0, watcherCount = 0;
		uint16_t onServerInUse = 0, watcherInUse = 0;
		server.KindsOf( fighterId, onServerKinds, onServerCount, onServerInUse );
		Simulation* seen = watcher.client->Sim();
		seen->KindsOf( fighterId, watcherKinds, watcherCount, watcherInUse );
		size_t items = 0, hiddenOnServer = 0, onWatcher = 0, onFighter = 0;
		for ( uint32_t item : server.CarriedItemsOf( fighterId ) )
		{
			items += 1;
			const flecs::entity e = server.FindEntity( item );
			const HeldItem& held = e.get<HeldItem>();
			const bool hidden = held.stowed != 0 && held.socket == kNoSocket;
			hiddenOnServer += hidden ? 1 : 0;
			onWatcher += seen->FindEntity( item ).is_valid() ? 1 : 0;
			onFighter += fighter.client->Sim()->FindEntity( item ).is_valid() ? 1 : 0;
		}
		std::printf( "    what the fighter carries: %zu items (%zu put away out of sight); the watcher has %zu of them, the fighter "
					 "%zu; its puppet names %u kinds (%u on the server)\n",
					 items, hiddenOnServer, onWatcher, onFighter, unsigned( watcherCount ), unsigned( onServerCount ) );
		CHECK( items >= 4 && hiddenOnServer >= 3 );
		CHECK( onWatcher == items - hiddenOnServer );
		CHECK( onFighter == items );
		CHECK( watcherCount == onServerCount && watcherInUse == onServerInUse &&
			   std::equal( watcherKinds, watcherKinds + watcherCount, onServerKinds ) );
	}
}

// Sets a field only its player sees and one everyone sees on every player, each its slot + 7.
class TwoFieldsMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_two_fields";
	}
	void Declare( mods::Declarations& declare ) override
	{
		secret = declare.Field( "test.secret", BoardType::Int );
		shown = declare.Field( "test.shown", BoardType::Int, BoardScope::Entity, true );
	}
	void Tick( mods::Context& ctx ) override
	{
		for ( PlayerSlot slot = 0; slot < 2; ++slot )
		{
			if ( ctx.InWorld( slot ) && ctx.Tick() % 30 == 0 )
			{
				ctx.Set( ctx.PlayerNetId( slot ), secret, int32_t( slot ) + 7 );
				ctx.Set( ctx.PlayerNetId( slot ), shown, int32_t( slot ) + 7 );
			}
		}
	}
	mods::FieldHandle secret, shown;
};

// Fields only their player sees (M255): a player's own fields reach its own game; another's reach
// it only when shared (in its record's view, and no command in a frame says them either).
void TestHybridOwnFields()
{
	std::vector<std::unique_ptr<mods::ServerMod>> mods;
	mods.push_back( std::make_unique<TwoFieldsMod>() );
	Harness h( 48190, {}, {}, {}, UseHybridModel, std::move( mods ) );
	h.AddBot();
	h.AddBot();
	const ModSchema& schema = h.server.Schema();
	const BoardField* secret = schema.FindField( "test.secret" );
	const BoardField* shown = schema.FindField( "test.shown" );
	CHECK( secret != nullptr && shown != nullptr && secret->shared == false && shown->shared );
	if ( secret == nullptr || shown == nullptr )
	{
		return;
	}
	int ownSecret[2] = {}, ownShown[2] = {}, otherShown[2] = {}, otherSecretMost[2] = {};
	h.RunUntil( 6.0, [&]( double ) {
		for ( int b = 0; b < 2; ++b )
		{
			GameClient& c = *h.bots[size_t( b )].client;
			Simulation* sim = c.Sim();
			if ( sim == nullptr || c.Hybrid() == nullptr )
			{
				continue;
			}
			const PlayerSlot me = c.Slot();
			const PlayerSlot them = PlayerSlot( 1 - me );
			ownSecret[b] = std::max( ownSecret[b], sim->BoardValue( sim->PlayerNetId( me ), secret->slot ) );
			ownShown[b] = std::max( ownShown[b], sim->BoardValue( sim->PlayerNetId( me ), shown->slot ) );
			otherShown[b] = std::max( otherShown[b], sim->BoardValue( sim->PlayerNetId( them ), shown->slot ) );
			otherSecretMost[b] = std::max( otherSecretMost[b], sim->BoardValue( sim->PlayerNetId( them ), secret->slot ) );
		}
	} );
	for ( int b = 0; b < 2; ++b )
	{
		const int me = int( h.bots[size_t( b )].client->Slot() );
		std::printf( "    slot %d's game: its own secret %d and shown %d; the other's shown %d, secret %d at most\n", me, ownSecret[b], ownShown[b],
					 otherShown[b], otherSecretMost[b] );
		CHECK( ownSecret[b] == me + 7 && ownShown[b] == me + 7 );
		CHECK( otherShown[b] == ( 1 - me ) + 7 );
		CHECK( otherSecretMost[b] == 0 );
	}
}

// Lag compensation (M250): a shooter 50 ms each way from the server fires at a player strafing
// across its sight 8 m away, aiming where its own game shows the target (a few ticks in the
// past). With lag compensation the server tests the shot against the target as the shooter saw it
// and nearly every one hits; without, against where the target is by then, and many miss.
void TestLagCompensation()
{
	struct Result
	{
		int shots = 0, hits = 0;
		uint32_t seenBack = 0; // the shooter's inputs said, the most
	};
	auto run = [&]( uint16_t port, uint32_t ms ) {
		std::vector<std::unique_ptr<mods::ServerMod>> mods;
		mods.push_back( std::make_unique<FaceOffMod>() );
		const FaceOffMod* faceOff = static_cast<const FaceOffMod*>( mods.back().get() );
		Harness h( port, {}, {}, { { "combat.max_health", "1000000" } }, [&]( ServerOptions& o ) {
			UseHybridModel( o );
			o.lagCompensationMs = ms;
		}, std::move( mods ) );
		const ModSchema& schema = h.server.Schema();
		const int useEvent = schema.FindEvent( "item.use" );
		const int hitEvent = schema.FindEvent( "item.hit" );
		net::NetSimConfig link;
		link.latencyMs = 50;
		h.AddNetSim( uint16_t( port + 1 ), link );
		h.AddBot();
		h.AddBot();
		Bot& shooter = h.bots[0];
		Bot& target = h.bots[1];
		// The target strafes, left and right, a direction for 0.4 s.
		target.script = []( uint32_t tick ) {
			PlayerInput in;
			in.cameraYaw = 32768; // (toward the shooter: its right is across the shooter's sight)
			in.moveRight = ( tick / 24 ) % 2 == 0 ? int8_t( 127 ) : int8_t( -127 );
			return in;
		};
		// The shooter: the pistol out, aiming at the target as its own game has it, a shot every
		// half a second.
		shooter.script = [&]( uint32_t tick ) {
			PlayerInput in;
			in.actions = kKeySlot1;
			Simulation* sim = shooter.client->Sim();
			const uint32_t me = sim != nullptr ? sim->PlayerNetId( shooter.client->Slot() ) : 0;
			const uint32_t them = sim != nullptr ? sim->PlayerNetId( target.client->Slot() ) : 0;
			const Transform* at = me != 0 ? sim->EntityTransform( me ) : nullptr;
			const Transform* to = them != 0 ? sim->EntityTransform( them ) : nullptr;
			if ( at == nullptr || to == nullptr || faceOff->done == false )
			{
				return in;
			}
			const float dx = to->position.x - at->position.x;
			const float dz = to->position.z - at->position.z;
			const float flat = std::sqrt( dx * dx + dz * dz );
			const float dy = to->position.y - ( at->position.y + kViewPivotHeight );
			in.cameraYaw = detmath::RadiansToYaw( std::atan2( dx, dz ) );
			in.cameraPitch = int16_t( std::atan2( dy, flat ) * 65536.0f / 6.2831853f );
			in.actions |= tick % 30 == 0 ? kKeyUse : 0;
			return in;
		};
		h.RunUntil( 4.0 );
		Result out;
		std::map<uint32_t, uint32_t> shots, hits; // tick -> what it hit
		const uint32_t shooterId = h.server.Sim().PlayerNetId( shooter.client->Slot() );
		h.server.SetTickObserver( [&] {
			out.seenBack = std::max<uint32_t>( out.seenBack, h.server.LastInputs()[shooter.client->Slot()].seenBack );
		} );
		h.RunUntil( 10.0, [&]( double ) {
			const SimGlobals& g = h.server.Sim().Globals();
			for ( uint32_t i = 0; i < std::min( g.modEventCount, kModEventHistory ); ++i )
			{
				const ModEventRecord& e = g.modEvents[i];
				if ( e.netIdA == shooterId && int( e.type ) == useEvent )
				{
					shots[e.tick] = e.netIdB;
				}
				if ( e.netIdA == shooterId && int( e.type ) == hitEvent )
				{
					hits[e.tick] = e.netIdB;
				}
			}
		} );
		h.server.SetTickObserver( {} );
		const uint32_t targetId = h.server.Sim().PlayerNetId( target.client->Slot() );
		out.shots = int( shots.size() );
		for ( const auto& [tick, who] : hits )
		{
			out.hits += who == targetId ? 1 : 0;
		}
		for ( Bot& b : h.bots )
		{
			CheckHybridClient( *b.client );
		}
		return out;
	};
	const Result with = run( 48140, 500 );
	const Result without = run( 48150, 0 );
	std::printf( "    lag compensation: %d of %d shots hit (the shooter saw the target %u ticks back at most); without: %d of %d\n", with.hits,
				 with.shots, with.seenBack, without.hits, without.shots );
	CHECK( with.shots >= 10 && without.shots >= 10 );
	CHECK( with.seenBack >= 4 );
	CHECK( with.hits * 10 >= with.shots * 8 );
	CHECK( without.hits * 10 <= without.shots * 6 );
}

// Lag compensation's limit (M265, GameServer::SeenBackLimit): a player cannot say it saw the others
// further back than its round trip explains. Before, every input could say the whole
// lagCompensationMs (500 ms here) and have its hits judged against where the others were half a
// second ago. Two players, one whose game says 255 ticks back in every input (a modified game), the
// other as it saw them; on the server's own link, then 50 ms each way: the claim is cut to the
// limit, which is further back on the longer link, and the honest player is never cut.
void TestSeenBackCapped()
{
	struct Result
	{
		uint32_t window = 0;
		int ticks = 0;
		uint64_t cheatCut = 0, honestCut = 0;
		uint32_t cheatMost = 0, honestMost = 0;
		uint64_t cheatSum = 0;
		bool cheatAtLimit = true; // every tick it said as far back as its limit allowed when it came, no further
	};
	auto run = [&]( uint16_t port, uint32_t latencyMs ) {
		Harness h( port, {}, {}, {}, UseHybridModel );
		if ( latencyMs > 0 )
		{
			net::NetSimConfig link;
			link.latencyMs = latencyMs;
			h.AddNetSim( uint16_t( port + 1 ), link );
		}
		h.AddBot( 8, {}, []( ClientOptions& o ) { o.tamperInput = []( PlayerInput& in ) { in.seenBack = 255; }; } );
		h.AddBot();
		// Both walk about, so the honest one's game shows the other moving (its view behind).
		for ( Bot& b : h.bots )
		{
			b.script = []( uint32_t tick ) {
				PlayerInput in;
				in.cameraYaw = uint16_t( tick * 200 );
				in.moveForward = 127;
				return in;
			};
		}
		h.RunUntil( 3.0 );
		const PlayerSlot cheat = h.bots[0].client->Slot();
		const PlayerSlot honest = h.bots[1].client->Slot();
		Result out;
		out.window = h.server.Sim().Config().compensation;
		const uint64_t cheatCutBefore = h.server.SeenCappedOf( cheat );
		const uint64_t honestCutBefore = h.server.SeenCappedOf( honest );
		// (The limits of the last second: an input is cut when it comes, a few ticks before its own, more
		// on a slow machine that sends further ahead; a late one leaves the one before standing.)
		std::deque<uint32_t> limits( 1, h.server.SeenBackLimitOf( cheat ) );
		h.server.SetTickObserver( [&] {
			const uint32_t said = h.server.LastInputs()[cheat].seenBack;
			out.ticks += 1;
			out.cheatMost = std::max( out.cheatMost, said );
			out.cheatSum += said;
			// (Cut when it came, by the limit then: this tick's or the tick before's.)
			limits.push_back( h.server.SeenBackLimitOf( cheat ) );
			if ( limits.size() > 60 )
			{
				limits.pop_front();
			}
			out.cheatAtLimit = out.cheatAtLimit && std::find( limits.begin(), limits.end(), said ) != limits.end();
			out.honestMost = std::max<uint32_t>( out.honestMost, h.server.LastInputs()[honest].seenBack );
		} );
		h.RunUntil( 8.0 );
		h.server.SetTickObserver( {} );
		out.cheatCut = h.server.SeenCappedOf( cheat ) - cheatCutBefore;
		out.honestCut = h.server.SeenCappedOf( honest ) - honestCutBefore;
		for ( Bot& b : h.bots )
		{
			CheckHybridClient( *b.client );
		}
		return out;
	};
	const Result onSite = run( 48200, 0 );
	const Result away = run( 48210, 50 );
	for ( const Result* r : { &onSite, &away } )
	{
		std::printf( "    %s: a game saying 255 ticks back cut on %llu of %d ticks, to %.1f on average (%u at most; the window %u); "
					 "the honest one saw %u back at most, cut on %llu\n",
					 r == &onSite ? "the server's own link" : "50 ms each way", (unsigned long long)r->cheatCut, r->ticks,
					 r->ticks > 0 ? double( r->cheatSum ) / r->ticks : 0.0, r->cheatMost, r->window, r->honestMost,
					 (unsigned long long)r->honestCut );
		CHECK( r->window == 30 && r->ticks >= 200 );
		// Cut on nearly every tick (not on one whose input came late: the one before stands), always
		// to the limit, and short of the window.
		// (Which ticks are cut, and how far, depends on which inputs came late: on a slow CI runner more.)
		CHECK( kTimingChecks == false || r->cheatAtLimit );
		CHECK( kTimingChecks == false || r->cheatCut * 10 >= uint64_t( r->ticks ) * 9 );
		CHECK( kTimingChecks == false || ( r->honestCut == 0 && r->honestMost >= 2 ) );
	}
	CHECK( onSite.cheatMost < onSite.window );
	// Further back on the longer link: the limit follows the round trip.
	CHECK( kTimingChecks == false || double( away.cheatSum ) / away.ticks > double( onSite.cheatSum ) / onSite.ticks + 3.0 );
}

// Another player's events reach the game (M273). A pistol fired by one player at a wall: its
// item.use (the muzzle's flash, the tracer) and item.hit (the spark where it lands) are the server's
// events at the shooter, which a hybrid client hears with the shooter's character (M257). The game
// takes its frames through the view codec (packet_handoff, object_source): the codec left the heard
// ring out, so a game saw none of another player's events, and only predictions played (a player's
// own shot). Here the watcher's frames go through the codec, as the game's do, into a mirror.
void TestRemoteCues()
{
	Harness h( 48220, {}, {}, {}, UseHybridModel );
	const ModSchema& schema = h.server.Schema();
	const int useEvent = schema.FindEvent( "item.use" );
	const int hitEvent = schema.FindEvent( "item.hit" );
	CHECK( useEvent >= 0 && hitEvent >= 0 );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		// Nine shots, leaving half a second to deliver the last one.
		in.actions = kKeySlot1 | ( tick >= 210 && tick < 480 && tick % 30 < 2 ? kKeyUse : 0 );
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };
	const uint32_t shooter = h.server.Sim().PlayerNetId( h.bots[0].client->Slot() );
	struct Count
	{
		int use = 0, hit = 0;
	};
	Count server, heard, shown;
	uint32_t serverSeen = h.server.Sim().Globals().modEventCount, heardSeen = 0;
	present::Mirror mirror( anim::AnimSet::CreateProcedural() );
	present::ViewFrame published, decoded, last;
	std::vector<uint8_t> bytes;
	bool haveLast = false, codecOk = true;
	auto tally = [&]( Count& c, int type, uint32_t a ) {
		c.use += type == useEvent && a == shooter ? 1 : 0;
		c.hit += type == hitEvent && a == shooter ? 1 : 0;
	};
	h.RunUntil( 8.0, [&]( double ) {
		const SimGlobals& g = h.server.Sim().Globals();
		for ( ; serverSeen < g.modEventCount; ++serverSeen )
		{
			const ModEventRecord& e = g.modEvents[serverSeen % kModEventHistory];
			tally( server, int( e.type ), e.netIdA );
		}
		GameClient& w = *h.bots[1].client;
		Simulation* sim = w.Sim();
		const HybridSession* hybrid = w.Hybrid();
		if ( sim == nullptr || hybrid == nullptr )
		{
			return;
		}
		const uint32_t count = hybrid->HeardCount();
		for ( heardSeen = std::max( heardSeen, count - std::min( count, HybridSession::kHeardHistory ) ); heardSeen < count; ++heardSeen )
		{
			const ModEventRecord& e = hybrid->HeardEvents()[heardSeen % HybridSession::kHeardHistory];
			tally( heard, int( e.type ), e.netIdA );
		}
		// The frame as LiveSource fills it, through the codec as the game takes it.
		published.serial += 1;
		published.state = "playing";
		published.hasWorld = true;
		present::CaptureFrame( *sim, published.frame );
		published.frame.localNetId = sim->Globals().playerNetIds[w.Slot()];
		published.frame.heardCount = count;
		published.frame.heard.assign( hybrid->HeardEvents(), hybrid->HeardEvents() + HybridSession::kHeardHistory );
		present::EncodeView( published, haveLast ? &last : nullptr, 0.0, bytes );
		codecOk = codecOk && present::DecodeView( bytes.data(), bytes.size(), haveLast ? &last : nullptr, decoded );
		last = published;
		haveLast = true;
		mirror.Update( decoded.frame, 0.5f, 1.0f / 60.0f );
		for ( const present::Event& e : mirror.Events() )
		{
			if ( e.type == present::EventType::Mod )
			{
				tally( shown, int( e.modType ), e.netId );
			}
		}
	} );
	std::printf( "    the shooter's shots and hits: on the server %d and %d; the other's game heard %d and %d, and shown through the codec %d and %d\n",
				 server.use, server.hit, heard.use, heard.hit, shown.use, shown.hit );
	CHECK( codecOk );
	CHECK( server.use == 9 && server.hit == 9 );
	CHECK( heard.use == server.use && heard.hit == server.hit );
	CHECK( shown.use == server.use && shown.hit == server.hit );
	for ( Bot& b : h.bots )
	{
		CheckHybridClient( *b.client );
	}
}

// A shooter's own game shows its own shot at once (the gun's sheet's Fire, which its own simulation
// runs): item.use at the shooter is in its own frames on the tick of the press, once, and the
// server's word for it is not shown again; the hit (item.hit) is the server's, heard.
// The physics gun's Grab captures the wheel and its Rotate the mouse: the player's own game knows
// while they are on, on the ticks its own character is at (ahead of the physics: the clock read at
// HybridSession::PredictedTick, as LiveSource does), so it sends them instead of zooming and turning
// the camera from the grab on, and stops when they end. A test mod puts a crate 3 m in front of the
// bot, who looks down at it (a miss grabs nothing, and takes nothing).
class CrateAheadMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_crate_ahead";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Tick( mods::Context& ctx ) override
	{
		const PlayerSlot slot = 0;
		if ( m_done || ctx.Tick() < 120 || ctx.InWorld( slot ) == false )
		{
			return;
		}
		const Transform* me = ctx.EntityTransform( ctx.PlayerNetId( slot ) );
		const b3Vec3 aim = ctx.AimDirection( slot );
		const float level = b3Length( b3Vec3{ aim.x, 0.0f, aim.z } );
		if ( me != nullptr && level > 0.5f )
		{
			const float half = 0.25f;
			const b3Vec3 at = { me->position.x + 3.0f * aim.x / level, me->position.y + half - 0.9f, me->position.z + 3.0f * aim.z / level };
			ctx.SpawnShape( ShapeKind::Box, { half, half, half }, at, 0.0f, {}, 0, 0 );
			m_done = true;
		}
	}

private:
	bool m_done = false;
};

void TestPhysgunTakes()
{
	std::vector<std::unique_ptr<mods::ServerMod>> crate;
	crate.push_back( std::make_unique<CrateAheadMod>() );
	Harness h(
		48280, {}, {}, { { "test.mods", "physgun" } },
		[&]( ServerOptions& o ) {
			UseHybridModel( o );
			o.starterPackText = "physgun.gun\n";
		},
		std::move( crate ) );
	const ActionBits rotate = h.server.Schema().ActionMask( "rotate" );
	CHECK( rotate != 0 );
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraPitch = int16_t( -30 * 65536 / 360 ); // (down at the crate)
		in.slotKeys = tick >= 150 && tick < 160 ? uint16_t( 1 << 8 ) : uint16_t( 0 ); // (slot 9, the gun's)
		in.actions = tick >= 240 && tick < 420 ? kKeyUse : 0;
		in.actions |= tick >= 330 && tick < 380 ? rotate : 0;
		return in;
	};
	// The predicted ticks the game was told the wheel (the mouse) was taken: the first and the last.
	uint32_t wheelFrom = 0, wheelTo = 0, mouseFrom = 0, mouseTo = 0;
	int serverOn = 0;
	h.RunUntil( 9.0, [&]( double ) {
		GameClient& w = *h.bots[0].client;
		Simulation* sim = w.Sim();
		const HybridSession* hybrid = w.Hybrid();
		if ( sim == nullptr || hybrid == nullptr )
		{
			return;
		}
		const uint32_t at = hybrid->PredictedTick();
		const MotionClock clock = sim->EntityMotionClock( sim->Globals().playerNetIds[w.Slot()], at );
		wheelFrom = clock.takesWheel && wheelFrom == 0 ? at : wheelFrom;
		wheelTo = clock.takesWheel ? at : wheelTo;
		mouseFrom = clock.takesPointer && mouseFrom == 0 ? at : mouseFrom;
		mouseTo = clock.takesPointer ? at : mouseTo;
		const MotionClock served = h.server.Sim().EntityMotionClock( h.server.Sim().PlayerNetId( w.Slot() ) );
		serverOn += served.takesWheel ? 1 : 0;
	} );
	std::printf( "    the gun's game: the wheel taken from tick %u to %u (held 240 to 419), the mouse from %u to %u (E 330 to 379); the server's: %d looks\n",
				 wheelFrom, wheelTo, mouseFrom, mouseTo, serverOn );
	CHECK( serverOn > 0 );
	// (The press finds the crate, and Grab carries it from the next tick. The clock reads the tick
	// before the one its character is at: a start is told on the tick after it, and the last held tick
	// on the one after that.)
	CHECK( wheelFrom >= 242 && wheelFrom <= 244 && wheelTo >= 419 && wheelTo <= 422 );
	CHECK( mouseFrom >= 331 && mouseFrom <= 333 && mouseTo >= 379 && mouseTo <= 382 );
}

void TestOwnShots()
{
	Harness h( 48226, {}, {}, {}, UseHybridModel );
	// Keep the real loopback connection, but give slow builds the same number
	// of updates. Stop firing early enough for the last hit to arrive.
	constexpr double step = 1.0 / 120.0;
	h.stepSeconds = step;
	bool batched = false;
	const ModSchema& schema = h.server.Schema();
	const int useEvent = schema.FindEvent( "item.use" );
	const int hitEvent = schema.FindEvent( "item.hit" );
	CHECK( useEvent >= 0 && hitEvent >= 0 );
	// The pistol fires on the rising edge. The harness joins the input thread
	// before we inspect the frame, and presses are 30 ticks apart.
	uint32_t pressTick = UINT32_MAX;
	bool held = false;
	h.AddBot().script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.cameraYaw = 16384;
		const bool down = tick >= 210 && tick < 480 && tick % 30 < 2;
		if ( down && !held )
		{
			pressTick = tick;
		}
		held = down;
		in.actions = kKeySlot1 | ( down ? kKeyUse : 0 );
		return in;
	};
	h.RunUntil( 1.0 );
	h.AddBot().script = []( uint32_t ) { return PlayerInput{}; };
	const uint32_t shooter = h.server.Sim().PlayerNetId( h.bots[0].client->Slot() );
	struct Count
	{
		int use = 0, hit = 0;
	};
	Count server, heard, shown;
	uint32_t serverSeen = h.server.Sim().Globals().modEventCount, heardSeen = 0;
	uint32_t firstServer = 0, firstPredicted = 0, shownSeen = 0;
	present::Mirror mirror( anim::AnimSet::CreateProcedural() );
	auto tally = [&]( Count& c, int type, uint32_t a ) {
		c.use += type == useEvent && a == shooter ? 1 : 0;
		c.hit += type == hitEvent && a == shooter ? 1 : 0;
	};
	present::PresentationFrame frame;
	h.RunUntil( 8.0, [&]( double ) {
		const SimGlobals& g = h.server.Sim().Globals();
		for ( ; serverSeen < g.modEventCount; ++serverSeen )
		{
			const ModEventRecord& e = g.modEvents[serverSeen % kModEventHistory];
			tally( server, int( e.type ), e.netIdA );
			firstServer = firstServer == 0 && int( e.type ) == useEvent && e.netIdA == shooter ? e.tick : firstServer;
		}
		GameClient& w = *h.bots[0].client;
		Simulation* sim = w.Sim();
		const HybridSession* hybrid = w.Hybrid();
		if ( sim == nullptr || hybrid == nullptr )
		{
			return;
		}
		const uint32_t count = hybrid->HeardCount();
		for ( heardSeen = std::max( heardSeen, count - std::min( count, HybridSession::kHeardHistory ) ); heardSeen < count; ++heardSeen )
		{
			const ModEventRecord& e = hybrid->HeardEvents()[heardSeen % HybridSession::kHeardHistory];
			tally( heard, int( e.type ), e.netIdA );
		}
		present::CaptureFrame( *sim, frame );
		frame.localNetId = sim->Globals().playerNetIds[w.Slot()];
		// (As LiveSource fills it: what the game shows.)
		frame.heardCount = hybrid->ShownCount();
		frame.heard.assign( hybrid->ShownEvents(), hybrid->ShownEvents() + HybridSession::kHeardHistory );

		// PredictedTick is the next input. One update can predict several ticks.
		// Only count a press once its tick actually ran (prediction can stall).
		const uint32_t next = hybrid->PredictedTick();
		const bool fired = pressTick < next && next - pressTick <= w.GetStats().ticksLastFrame;
		// Simulate a long frame just as a press is due. The cursor should
		// advance past the shot by more than one tick in that same update.
		batched = batched || ( fired && next > pressTick + 1 );
		h.stepSeconds = !batched && next >= 210 && next % 30 == 0 ? 5 * step : step;
		int shots = 0;
		while ( shownSeen < frame.heardCount )
		{
			const ModEventRecord& e = frame.heard[shownSeen++ % HybridSession::kHeardHistory];
			if ( e.netIdA == shooter && int( e.type ) == useEvent )
			{
				CHECK( e.tick == pressTick );
				firstPredicted = firstPredicted == 0 ? e.tick : firstPredicted;
				++shots;
			}
		}

		// The mirror must deliver each predicted shot in this update, exactly once.
		const int before = shown.use;
		mirror.Update( frame, 0.5f, 1.0f / 60.0f );
		for ( const present::Event& e : mirror.Events() )
		{
			if ( e.type == present::EventType::Mod )
			{
				tally( shown, int( e.modType ), e.netId );
			}
		}
		CHECK( shots == int( fired ) );
		CHECK( shown.use - before == shots );
	} );
	std::printf( "    the shooter's shots and hits: on the server %d and %d; heard from the server %d and %d; shown in its own game %d and %d; "
				 "first shot tick on server %u, predicted %u\n",
				 server.use, server.hit, heard.use, heard.hit, shown.use, shown.hit, firstServer, firstPredicted );
	CHECK( batched );
	CHECK( server.use == 9 && server.hit == 9 );
	CHECK( heard.use == 0 && heard.hit == server.hit ); // (its own shot is not the server's to say to it)
	CHECK( shown.use == server.use && shown.hit == server.hit );
	CHECK( firstPredicted != 0 && firstPredicted <= firstServer );
}

// M297.5: what a player's own motion says about another character is the server's word. A fighter
// jabs the player in front of it: its own game predicts the jab, but the hit (brawl.jab.hit, B the
// other) it shows when the server says it, once each, as the other's game does; nothing of it from
// its own guess.
void CheckOwnHits( uint16_t port, int workers )
{
	std::vector<std::unique_ptr<mods::ServerMod>> mods;
	mods.push_back( std::make_unique<FaceOffMod>( 1.6f ) );
	const FaceOffMod* faceOff = static_cast<const FaceOffMod*>( mods.back().get() );
	Harness h( port, {}, {}, { { "test.mods", "brawl" }, { "combat.max_health", "1000000" } },
			   [workers]( ServerOptions& o ) {
				   UseHybridModel( o );
				   o.stateThreads = workers;
			   },
			   std::move( mods ) );
	h.AddBot();
	h.AddBot();
	Bot& fighter = h.bots[0];
	h.bots[1].script = []( uint32_t ) { return PlayerInput{}; }; // (it stands where the face-off put it)
	fighter.script = [&]( uint32_t tick ) {
		PlayerInput in;
		in.actions = tick >= 280 && tick < 290 ? kKeySlot1 : 0;
		if ( faceOff->done && tick > 330 )
		{
			in.actions |= tick % 40 < 3 ? kKeyUse : 0;
		}
		return in;
	};
	h.RunUntil( 1.0 );
	// (A jab, a jab, then the finisher, which tosses the other far: both kinds of hit.)
	const int jab = h.server.Schema().FindEvent( "brawl.jab.hit" ), finisher = h.server.Schema().FindEvent( "brawl.finisher.hit" );
	CHECK( jab >= 0 && finisher >= 0 );
	auto isHit = [&]( int type ) { return type == jab || type == finisher; };
	const uint32_t me = h.server.Sim().PlayerNetId( fighter.client->Slot() );
	int server = 0, heard = 0, shown = 0, guessed = 0;
	uint32_t serverSeen = h.server.Sim().Globals().modEventCount, heardSeen = 0;
	present::Mirror mirror( anim::AnimSet::CreateProcedural() );
	present::PresentationFrame frame;
	h.RunUntil( 12.0, [&]( double ) {
		const SimGlobals& g = h.server.Sim().Globals();
		for ( ; serverSeen < g.modEventCount; ++serverSeen )
		{
			const ModEventRecord& e = g.modEvents[serverSeen % kModEventHistory];
			server += isHit( int( e.type ) ) && e.netIdA == me ? 1 : 0;
		}
		GameClient& w = *fighter.client;
		Simulation* sim = w.Sim();
		const HybridSession* hybrid = w.Hybrid();
		if ( sim == nullptr || hybrid == nullptr )
		{
			return;
		}
		const uint32_t count = hybrid->HeardCount();
		for ( heardSeen = std::max( heardSeen, count - std::min( count, HybridSession::kHeardHistory ) ); heardSeen < count; ++heardSeen )
		{
			const ModEventRecord& e = hybrid->HeardEvents()[heardSeen % HybridSession::kHeardHistory];
			heard += isHit( int( e.type ) ) && e.netIdA == me ? 1 : 0;
		}
		// (Its own guesses of a hit: what its prediction said, which its game does not show.)
		present::CaptureFrame( *sim, frame );
		frame.localNetId = sim->Globals().playerNetIds[w.Slot()];
		frame.heardCount = hybrid->ShownCount();
		frame.heard.assign( hybrid->ShownEvents(), hybrid->ShownEvents() + HybridSession::kHeardHistory );
		mirror.Update( frame, 0.5f, 1.0f / 60.0f );
		for ( const present::Event& e : mirror.Events() )
		{
			shown += e.type == present::EventType::Mod && isHit( int( e.modType ) ) && e.netId == me ? 1 : 0;
		}
	} );
	for ( Bot& b : h.bots )
	{
		CheckHybridClient( *b.client );
	}
	guessed = shown - heard;
	std::printf( "    the fighter's hits that landed: on the server %d; told to its own game %d; shown there %d (%d of them its own guess)\n", server, heard,
				 shown, guessed );
	CHECK( server >= 3 );
	CHECK( heard >= server - 1 && heard <= server ); // (the last perhaps still on its way)
	CHECK( shown == heard );
}

void TestOwnHits()
{
	CheckOwnHits( 48234, 0 );
}

void TestOwnHitsWorkers()
{
	CheckOwnHits( 48380, 2 );
}

// M297.6: what a life starts with is the server's: its starter pack (here a text of one kind, the
// bat), then each player's own starter gear, which a mod changes (here: the pistol for whoever is
// in slot 0, from its first tick in the game). Slot 0 starts with the bat and the pistol, slot 1
// with the bat alone; no item's sheet says anything about it.
class StarterGearMod final : public mods::ServerMod
{
public:
	const char* Name() const override
	{
		return "test_starter_gear";
	}
	void Declare( mods::Declarations& ) override
	{
	}
	void Start( mods::Context& ctx ) override
	{
		m_pistol = { ctx.Schema().FindItemKind( "gun.pistol" ) };
		pack = ctx.StarterPack().size();
	}
	void Tick( mods::Context& ctx ) override
	{
		if ( ctx.Joining( 0 ) && m_pistol.Valid() )
		{
			ctx.AddStarterGear( 0, m_pistol );
			gear = ctx.StarterGear( 0 ).size();
		}
	}
	size_t pack = 0, gear = 0;

private:
	mods::ItemKindHandle m_pistol;
};

void TestStarterGear()
{
	std::vector<std::unique_ptr<mods::ServerMod>> mods;
	mods.push_back( std::make_unique<StarterGearMod>() );
	const StarterGearMod* starter = static_cast<const StarterGearMod*>( mods.back().get() );
	Harness h( 48236, {}, {}, {}, [&]( ServerOptions& o ) { o.starterPackText = "# one kind a line\nmelee.bat\nno.such_item\n"; }, std::move( mods ) );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 3.0 );
	Simulation& server = h.server.Sim();
	const ModSchema& schema = h.server.Schema();
	auto kinds = [&]( PlayerSlot slot ) {
		std::vector<std::string> out;
		for ( uint32_t item : server.CarriedItemsOf( server.PlayerNetId( slot ) ) )
		{
			const flecs::entity e = server.FindEntity( item );
			const HeldItem* held = e.is_valid() ? e.try_get<HeldItem>() : nullptr;
			const std::string kind = held != nullptr && held->kind < schema.itemKinds.size() ? schema.itemKinds[held->kind] : "?";
			if ( kind != "frag.grenade" ) // (the frag mod's own: it hands out grenades itself, one at a time)
			{
				out.push_back( kind );
			}
		}
		std::sort( out.begin(), out.end() );
		return out;
	};
	const std::vector<std::string> first = kinds( 0 ), second = kinds( 1 );
	auto joined = []( const std::vector<std::string>& v ) {
		std::string s;
		for ( const std::string& k : v )
		{
			s += ( s.empty() ? "" : ", " ) + k;
		}
		return s;
	};
	std::printf( "    the starter pack: %zu kind (the other not on this server); slot 0's gear %zu; slot 0 carries %s; slot 1 carries %s\n", starter->pack,
				 starter->gear, joined( first ).c_str(), joined( second ).c_str() );
	CHECK( starter->pack == 1 && starter->gear == 1 );
	CHECK( first == std::vector<std::string>( { "gun.pistol", "melee.bat" } ) );
	CHECK( second == std::vector<std::string>( { "melee.bat" } ) );
}

// The hybrid on a bad connection: ~70 ms round trip with jitter, 3% loss and duplicates. A lost
// state costs nothing but itself (the next is a few ticks away, against a base the client has); a
// lost frame comes again in the next packets, and the physics, behind, has waited for it rarely.
void TestHybridLossy()
{
	Harness h( 47993, {}, {}, {}, UseHybridModel );
	net::NetSimConfig bad;
	bad.latencyMs = 30;
	bad.jitterMs = 10;
	bad.lossPercent = 3.0f;
	bad.duplicatePercent = 1.0f;
	bad.seed = 11;
	h.AddNetSim( 47994, bad );
	for ( int i = 0; i < 3; ++i )
	{
		h.AddBot();
	}
	h.RunUntil( 4.0 );
	const uint64_t lateBefore = h.server.GetStats().lateInputs;
	const uint64_t expectedBefore = h.server.GetStats().inputTicks;
	OwnTrack track;
	h.server.SetTickObserver( [&] { track.Server( h.server.Sim(), h.bots[0].client->Slot() ); } );
	h.RunUntil( 10.0, [&]( double ) { track.Client( *h.bots[0].client ); } );
	h.server.SetTickObserver( {} );
	h.Report();
	const uint64_t late = h.server.GetStats().lateInputs - lateBefore;
	const uint64_t expected = h.server.GetStats().inputTicks - expectedBefore;
	std::printf( "    steady state: %llu late inputs of %llu\n", (unsigned long long)late, (unsigned long long)expected );
	CHECK( kTimingChecks == false || late * 50 < expected );
	CHECK( h.proxy->GetStats().dropped > 0 );
	// Each input in as many packets as the loss the server counts asks (M261: 3% each way, so 4 or 5).
	for ( Bot& b : h.bots )
	{
		const auto& s = b.client->GetStats();
		std::printf( "    a bot's input packets: %u in a thousand lost, as the server counts them; each input in %u\n", s.lossPerMille,
					 s.inputRepeats );
		// (The loss the server counts includes inputs that came too late: on a slow CI runner more.)
		CHECK( kTimingChecks == false || ( s.lossPerMille >= 5 && s.lossPerMille <= 80 ) );
		// (As many as that loss asks: 4 or 5 at 3%; a slow runner's 6%, 6, which the loss bound above
		// allows. M304.1: a fixed 4 or 5 failed on Windows runners when they counted 6%.)
		CHECK( kTimingChecks == false || ( s.inputRepeats >= 4 && s.inputRepeats <= net::InputRepeats( 80, 12 ) ) );
	}
	for ( Bot& b : h.bots )
	{
		CheckHybridClient( *b.client );
		CHECK( b.client->State() == ClientState::Playing );
		CHECK( b.client->GetStats().desyncs == 0 && b.client->GetStats().checksumsVerified > 10 );
		CHECK( b.client->GetStats().rttMs >= 50 );
		CHECK( b.client->GetStats().statesReceived > 150 );
		CHECK( b.client->GetStats().statesIgnored * 4 < b.client->GetStats().statesReceived );
	}
	const auto [both, within] = track.Near();
	std::printf( "    own body predicted within 5 cm of the server's %u of %u ticks; %s\n", within, both, track.Misses().c_str() );
	CHECK( both > 200 );
	// Only a sanity check: how often the prediction meets something that moved since depends on how
	// far behind the physics runs, which is the jitter this machine adds (88 to 92% of ticks here
	// alone, 63 to 78% on CI's runners or beside other tests, nothing late). How close the prediction
	// is, is hybrid_model's to say, with its delays its own (90% within 5 cm).
	CHECK( within * 2 >= both );
}

// A hybrid client that loses its connection comes back as the same player, and its states start
// again whole (its old bases are gone with the welcome).
void TestHybridReconnect()
{
	Harness h( 47996, {}, {}, {}, UseHybridModel );
	h.AddBot();
	h.AddBot();
	h.RunUntil( 2.0 );
	const PlayerSlot slot0 = h.bots[0].client->Slot();
	h.bots[0].client->DropConnectionHard();
	h.RunUntil( 2.5 );
	const uint64_t before = h.bots[0].client->GetStats().statesReceived;
	h.RunUntil( 6.0 );
	h.Report();
	CHECK( CountPlayers( h.server.Sim() ) == 2 );
	CHECK( h.server.GetStats().reconnects == 1 );
	CHECK( h.bots[0].client->Slot() == slot0 );
	CHECK( h.bots[0].client->GetStats().welcomes == 2 );
	CHECK( h.bots[0].client->GetStats().statesReceived > before + 50 );
	for ( Bot& b : h.bots )
	{
		CHECK( b.client->State() == ClientState::Playing );
		CHECK( b.client->Hybrid() != nullptr && b.client->Hybrid()->StateTick() > 0 && b.client->GetStats().desyncs == 0 );
	}
}



// The own throws drawn at once in the hybrid (M249): 50 ms each way, a bot throws a frag. Its
// client draws one from within a few ticks of the press (the server's comes into its physics, in
// the past, a round trip and the buffer later); then the server's takes over, carried forward to
// the predicted tick. What is drawn at each predicted tick is near where the server had its frag
// at that tick.
void TestHybridOwnThrow()
{
	Harness h( 47956, {}, {}, {}, UseHybridModel );
	net::NetSimConfig link;
	link.latencyMs = 50;
	h.AddNetSim( 47957, link );
	const ModSchema& schema = h.server.Schema();
	const ActionBits throwKey = UseKey( schema, "frag.grenade" );
	const int frag = schema.FindItemKind( "frag.grenade" );
	CHECK( throwKey != 0 && frag >= 0 );
	const uint32_t press = 300;
	h.AddBot().script = [=]( uint32_t tick ) {
		PlayerInput in;
		in.cameraPitch = 3000; // (up a little: a long arc)
		in.actions = tick >= press && tick < press + 4 ? throwKey : ActionBits( 0 );
		return in;
	};
	Simulation& server = h.server.Sim();
	std::map<uint32_t, b3Vec3> truth; // the server's frag, by tick
	h.server.SetTickObserver( [&] {
		for ( const auto& r : server.Entities() )
		{
			flecs::entity e( server.World(), r.entity );
			const HeldItem* item = e.try_get<HeldItem>();
			if ( item != nullptr && item->holder == 0 && item->kind == uint16_t( frag ) && e.has<Transform>() )
			{
				truth[server.Tick()] = e.get<Transform>().position;
			}
		}
	} );
	struct Drawn
	{
		b3Vec3 at;
		bool server;
		float handedOver;
	};
	std::map<uint32_t, Drawn> drawn; // by predicted tick, as first drawn
	uint32_t firstDrawn = 0, firstServer = 0;
	std::vector<HybridSession::DrawnLaunch> launches;
	h.RunUntil( 9.0, [&]( double ) {
		HybridSession* hs = h.bots[0].client->Hybrid();
		if ( hs == nullptr )
		{
			return;
		}
		hs->OwnLaunches( launches );
		for ( const HybridSession::DrawnLaunch& d : launches )
		{
			if ( d.kind != uint16_t( frag ) )
			{
				continue;
			}
			b3Vec3 at = d.grip.position;
			if ( d.server )
			{
				const Transform* t = hs->Sim().EntityTransform( d.netId );
				if ( t == nullptr )
				{
					continue;
				}
				at = b3Lerp( d.grip.position, b3Add( t->position, d.forward ), d.handedOver );
				firstServer = firstServer == 0 ? hs->PredictedTick() : firstServer;
			}
			firstDrawn = firstDrawn == 0 ? hs->PredictedTick() : firstDrawn;
			drawn.emplace( hs->PredictedTick(), Drawn{ at, d.server, d.handedOver } );
		}
	} );
	h.server.SetTickObserver( {} );
	h.Report();
	uint32_t compared = 0, nearby = 0;
	float worst = 0.0f, sum = 0.0f;
	bool handed = false;
	for ( const auto& [tick, d] : drawn )
	{
		auto it = truth.find( tick );
		if ( it == truth.end() )
		{
			continue;
		}
		const float off = b3Distance( it->second, d.at );
		compared += 1;
		nearby += off < 0.3f ? 1 : 0;
		sum += off;
		worst = std::max( worst, off );
		handed = handed || d.handedOver >= 1.0f;
	}
	const uint32_t serverFirst = truth.empty() ? 0 : truth.begin()->first;
	std::printf( "    pressed at %u: the server's frag from tick %u; drawn from predicted tick %u, the server's taking over at %u; drawn "
				 "within 30 cm of the server's %u of %u ticks, %.3f m on average, %.3f at most\n",
				 press, serverFirst, firstDrawn, firstServer, nearby, compared, compared ? sum / float( compared ) : 0.0f, worst );
	CHECK( firstDrawn != 0 && firstDrawn <= press + 30 && firstDrawn <= serverFirst + 2 );
	CHECK( firstServer > firstDrawn + 10 ); // (the server's a round trip and the buffer later)
	CHECK( handed );
	CHECK( compared > 60 && nearby * 10 >= compared * 9 );
	CHECK( h.bots[0].client->GetStats().desyncs == 0 );
}
} // namespace

// Under ThreadSanitizer or AddressSanitizer a crash is the sanitizer's to report: it says where, in
// the right way (M296.1). The handler below calls backtrace, which is not safe in a signal: TSan
// stops the program on that call, before the stack is printed (net_hybrid_far, once in M296's CI).
#if defined( __SANITIZE_THREAD__ ) || defined( __SANITIZE_ADDRESS__ )
#define CB_SANITIZER_SAYS_CRASHES 1
#elif defined( __has_feature )
#if __has_feature( thread_sanitizer ) || __has_feature( address_sanitizer )
#define CB_SANITIZER_SAYS_CRASHES 1
#endif
#endif

#if defined( _WIN32 )
// A crash says where: the return addresses from this executable's start, for llvm-symbolizer
// (--relative-address) with its .pdb.
LONG WINAPI SayWhereItCrashed( EXCEPTION_POINTERS* info )
{
	void* frames[48];
	const USHORT count = CaptureStackBackTrace( 0, 48, frames, nullptr );
	const uintptr_t base = reinterpret_cast<uintptr_t>( GetModuleHandleA( nullptr ) );
	std::fprintf( stderr, "crashed: exception 0x%08lx at 0x%llx; the stack, from the executable's start:\n",
				  info->ExceptionRecord->ExceptionCode,
				  static_cast<unsigned long long>( reinterpret_cast<uintptr_t>( info->ExceptionRecord->ExceptionAddress ) - base ) );
	for ( USHORT i = 0; i < count; ++i )
	{
		std::fprintf( stderr, "  0x%llx\n", static_cast<unsigned long long>( reinterpret_cast<uintptr_t>( frames[i] ) - base ) );
	}
	std::fflush( stderr );
	return EXCEPTION_CONTINUE_SEARCH;
}
#else
// The same on Linux and macOS: the stack as backtrace has it, on a stack of its own (so a stack
// that overflowed says where too).
void SayWhereItCrashed( int signal )
{
	static const char said[] = "crashed: a signal; the stack:\n";
	(void)!write( 2, said, sizeof( said ) - 1 );
	void* frames[64];
	const int count = backtrace( frames, 64 );
	backtrace_symbols_fd( frames, count, 2 );
	::signal( signal, SIG_DFL );
	raise( signal );
}
#endif

int main( int argc, char** argv )
{
	// Every index answer checked against a scan of every entity (simulation.h).
	Simulation::s_checkIndexes = true;
#if defined( _WIN32 )
	SetUnhandledExceptionFilter( SayWhereItCrashed );
	// (Room left for it when the stack overflows.)
	ULONG guarantee = 64 * 1024;
	SetThreadStackGuarantee( &guarantee );
	timeBeginPeriod( 1 );
#elif !defined( CB_SANITIZER_SAYS_CRASHES )
	{
		static char own[256 * 1024];
		stack_t alternate{};
		alternate.ss_sp = own;
		alternate.ss_size = sizeof( own );
		sigaltstack( &alternate, nullptr );
		struct sigaction action{};
		action.sa_handler = SayWhereItCrashed;
		action.sa_flags = SA_ONSTACK;
		for ( int signal : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT } )
		{
			sigaction( signal, &action, nullptr );
		}
	}
#endif

	if ( argc == 2 && ( std::string( argv[1] ) == "--bench-repair" || std::string( argv[1] ) == "--bench-repair-net" ) )
	{
		return cb::bench::BenchResultRepair( std::string( argv[1] ) == "--bench-repair-net" );
	}

	struct Test
	{
		const char* name;
		std::function<void()> fn;
	};
	const Test tests[] = {
		{ "protocol", TestProtocol },
		{ "integer_results", TestIntegerResults },
		{ "integer_operations", TestIntegerOperations },
		{ "operation_fallback", TestOperationFallback },
		{ "result_repair", TestResultRepair },
		{ "selective_repair", TestSelectiveRepair },
		{ "map_sync", TestMapSync },
		{ "loopback_session", TestLoopbackSession },
		{ "late_join", TestLateJoin },
		{ "reconnect", TestReconnect },
		{ "physics_alone", TestPhysicsAlone },
		{ "state_codec", TestStateCodec },
		{ "hybrid_session", TestHybridSession },
		{ "hybrid_lossy", TestHybridLossy },
		{ "hybrid_far", TestHybridFar },
		{ "crowd_bench", TestCrowdBench },
		{ "command_reservation", TestCommandReservation },
		{ "deathmatch_mass_join", TestDeathmatchMassJoin },
		{ "crowd_playback", TestCrowdPlayback },
		{ "worker_restart", TestWorkerRestart },
		{ "lag_compensation", TestLagCompensation },
		{ "brawl_lag_compensation", TestBrawlLagCompensation },
		{ "seen_back_capped", TestSeenBackCapped },
		{ "remote_cues", TestRemoteCues },
		{ "own_shots", TestOwnShots },
		{ "physgun_takes", TestPhysgunTakes },
		{ "own_hits", TestOwnHits },
		{ "own_hits_workers", TestOwnHitsWorkers },
		{ "starter_gear", TestStarterGear },
		{ "hybrid_puppets", TestHybridPuppets },
		{ "hybrid_own_fields", TestHybridOwnFields },
		{ "hybrid_reconnect", TestHybridReconnect },
		{ "hybrid_own_throw", TestHybridOwnThrow },
		{ "grace_expiry", TestGraceExpiry },
		{ "lossy_session", TestLossySession },
		{ "mods_session", TestModsSession },
		{ "stall_recovery", TestStallRecovery },
		{ "stalled_input", TestStalledInput },
		{ "names", TestNames },
		{ "items_replaced", TestItemsReplaced },
		{ "deathmatch", TestDeathmatch },
		{ "deathmatch_scores", TestDeathmatchScores },
		{ "deathmatch_traffic", TestDeathmatchTraffic },
		{ "deathmatch_shadow", TestDeathmatchShadow },
		{ "deathmatch_results", TestDeathmatchResults },
		{ "deathmatch_atomic", TestDeathmatchAtomic },
		{ "deathmatch_recovery", TestDeathmatchRecovery },
		{ "deathmatch_repair", TestDeathmatchRepair },
		{ "character_package", TestCharacterPackage },
		{ "item_shapes", TestItemShapes },
		{ "item_parts", TestItemParts },
		{ "level_query", TestLevelQuery },
		{ "sneak", TestSneak },
		{ "move_params", TestMoveParams },
		{ "dash", TestDash },
		{ "grenade", TestGrenade },
		{ "frag", TestFrag },
		{ "frag_breaks", TestFragBreaks },
		{ "cannon", TestCannon },
		{ "characters", TestCharacters },
		{ "mod_kind_spawned", TestModKindSpawned },
		{ "spawn_command", TestSpawnCommand },
		{ "joining", TestJoining },
		{ "big_map", TestBigMap },
		{ "bytes_patch", TestBytesPatch },
		{ "packaged_map", TestPackagedMap },
		{ "closest_name", TestClosestName },
		{ "any_skeleton", TestAnySkeleton },
		{ "possession", TestPossession },
		{ "possess_prop", TestPossessProp },
		{ "inventory_bodies", TestInventoryBodies },
		{ "npc", TestNpc },
		{ "leave_after_firing", TestLeaveAfterFiring },
		{ "chaos", TestChaos },
		{ "chaos_hybrid", TestChaosHybrid },
		{ "combat_npc", TestCombatNpc },
		{ "teams", TestTeams },
		{ "teams_chosen", TestTeamsChosen },
		{ "sword", TestSword },
		{ "sheet_declarations", TestSheetDeclarations },
		{ "sheet_tests", TestSheetTests },
		{ "bots", TestBots },
		{ "map_body", TestMapBody },
		{ "navigation", TestNavigation },
		{ "npc_items", TestNpcItems },
		{ "waves", TestWaves },
		{ "waves_cost", TestWavesCost },
		{ "chest", TestChest },
		{ "shop", TestShop },
		{ "brawl", TestBrawl },
		{ "flight", TestFlight },
		{ "grapple", TestGrapple },
		{ "chat", TestChat },
		{ "server_info", TestServerInfo },
		{ "headshot", TestHeadshot },
		{ "flinch", TestFlinch },
		{ "gun_npc", TestGunHurtsNpc },
		{ "pistol_mark", TestPistolMark },
		{ "rifle", TestRifle },
		{ "gun_swap", TestGunSwap },
		{ "combat", TestCombat },
		{ "private_fields", TestPrivateFields },
		{ "melee", TestMelee },
		{ "melee_pitch", TestMeleePitch },
		{ "aim_views", TestAimViews },
		{ "pickup", TestPickup },
		{ "pickup_prompts", TestPickupPrompts },
		{ "dense_prompts", TestDensePrompts },
		{ "item_views", TestItemViews },
		{ "inventory", TestInventory },
		{ "item_layers", TestItemLayers },
		{ "item_poses", TestItemPoses },
		{ "sprint_swing", TestSprintSwing },
		{ "view_sources", TestViewSources },
		{ "world_restore", TestWorldRestore },
	};

	// A name, or several with commas (in the table's order: to see what one leaves for the next).
	const char* filter = argc > 1 ? argv[1] : nullptr;
	const std::string names = filter != nullptr ? "," + std::string( filter ) + "," : "";
	int run = 0;
	for ( const Test& t : tests )
	{
		if ( filter != nullptr && names.find( "," + std::string( t.name ) + "," ) == std::string::npos )
		{
			continue;
		}
		++run;
		int before = g_failures;
		auto start = Clock::now();
		std::printf( "[ RUN  ] %s\n", t.name );
		std::fflush( stdout );
		t.fn();
		double ms = std::chrono::duration<double, std::milli>( Clock::now() - start ).count();
		std::printf( "[ %s ] %s (%.0f ms)\n", g_failures == before ? " OK " : "FAIL", t.name, ms );
		std::fflush( stdout );
	}
	if ( run == 0 )
	{
		std::printf( "no test named %s\n", filter );
		return 1;
	}
	return g_failures == 0 ? 0 : 1;
}
