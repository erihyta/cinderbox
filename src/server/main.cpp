// Headless dedicated server.
//
//   cb_server [--port N] [--tick-rate HZ] [--seed N] [--substeps N]
//             [--spawn-lifetime SEC] [--spawns-per-player N] [--spawns-global N]
//             [--map NAME] [--record FILE] [--record-view FILE [--view-rate HZ] [--view-compact]] [--mods A,B | --mods none] [--list-mods]
//             [--dump-names FILE] [--exit-when-empty SEC] [--packages DIR] [--mod-option NAME=VALUE]... [--move NAME=VALUE]...
//             [--character NAME [--workshop DIR]] [--quiet]
//             [--fake-players N [--fake-seed N] [--fake-radius M] [--fake-rtt MS] [--fake-fight]] [--bench SEC]
//
// --fake-players N (the crowd bench, M251): the first N slots are played by bot brains in the
//   server, and each is a client that is sent what a player would be and acknowledges it a round
//   trip (--fake-rtt, 100 ms) later; nothing goes on the network, it is counted. --fake-radius M:
//   they walk back toward the spawn once M metres from it (a crowd). --fake-fight: they use what is
//   in their hands on whoever is within reach. --fake-seed: the same seed plays the same session.
// --bench-inputs FILE: preload a crowd recording and reuse just its player inputs. The server
//   still simulates, plans, encodes and handles the fake acknowledgements.
// --bench SEC: the server runs as fast as it can on a clock of its own for SEC seconds of game,
//   prints what the fake players would have been sent (per player and per second, by part) and the
//   tick's parts, and stops.
//
// --map NAME: a mod's map (the mod's name, or MOD.MAP where it has several), out of the mod's package, which
// players then need too.
// --move NAME=VALUE: how players move (sim/move_params.h): walk_speed, sprint_speed, accelerate,
// friction, stop_speed, air_control, gravity, jump_speed, turn_rate, max_fall. A character that says
// how it moves (its anim.cfg, "move.walk_speed") wins over these; a mod's SetMove wins over both.
//
// Every gameplay mod compiled in (server_mods/) runs unless --mods names a subset. Mods with a look
// need their package: its SHA-256 is read from <packages dir>/<mod>.package (default: items/ next
// to this executable) and announced to clients, who must have that exact item to join.
//
// --look-source DIR: with --dump-names, the folder of the mods' client projects (server_mods): the
//   names a mod takes from its look are written too.
// --dump-names FILE: writes what every mod compiled into this server declares (its fields, events,
// actions, item kinds, stances, layers, sockets, animation packs and motion sets) and exits. The
// editor reads the file (res://.cinderbox/names.cfg in a mod's project): names are completed
// while typing and one nobody declares is said, and publishing a look checks against it.
//
// --physics-threads N: the physics step runs on N more threads than the server's own (default: a
//   quarter of the machine's threads, at most 3; 0: none).
//   What is simulated is the same with any number.
// --exit-when-empty SEC: the server stops by itself once nobody has been connected for SEC seconds
// (from its start too: one nobody joins does not stay). For a server a game starts to try
// something (godot/host.gd): it cannot be left running by accident.
//
// --character NAME: everyone plays as NAME (default: ual_mannequin if this build has it, else
// mannequin, the game's own character).
//   - A workshop character (NAME has an item manifest) is announced like a mod's item, and the server
//     reads its skeleton, clips and hitboxes from the same file players have:
//     <workshop>/NAME/<sha256>.cbpackage, a package (default workshop: the game's user folder,
//     where tools/publish_mod.ps1 installs items).
//   - A character that ships with the game is read from characters/NAME/ next to this executable
//     (the build copies godot/characters/NAME/ there); players have it in their base game.
//   - none: the procedural placeholder rig.
//
// --preset NAME (M276): the arguments in presets/NAME.cfg, as if written where --preset stands (so
// what comes after it wins): next to this executable, in the working folder, or in a checkout's
// presets/. One argument and its value a line ("--map arena", "--mod-option deathmatch.kills=20");
// # starts a comment. A preset names no other preset. Every server game the project ships is one:
//   cb_server --preset tdm      team deathmatch, the slice (ROADMAP step 4)

#include "game_server.h"
#include "package_mod.h"
#include "registry.h"
#ifdef CB_SCORE_DELIVERY
#include "score_delivery_server.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined( _WIN32 )
#include <windows.h>
#include <timeapi.h>
#endif

namespace
{

void Usage()
{
	std::printf( "usage: cb_server [--port N] [--tick-rate HZ] [--seed N] [--substeps N]\n"
				 "                 [--spawn-lifetime SEC] [--spawns-per-player N] [--spawns-global N]\n"
				 "                 [--map NAME] [--record FILE] [--record-view FILE [--view-rate HZ] [--view-compact]] [--mods A,B | --mods none] [--list-mods]\n"
				 "                 [--dump-names FILE] [--exit-when-empty SEC] [--packages DIR] [--mod-option NAME=VALUE]... [--move NAME=VALUE]...\n"
				 "                 [--physics-threads N] [--net-model hybrid|inputs] [--selective-repair] [--every-character] [--state-budget N] [--client-budget KBITS] [--state-threads N] [--lag-compensation MS]\n"
				 "                 [--character NAME [--workshop DIR]] [--preset NAME] [--starter-pack NAME] [--quiet]\n"
				 "                 [--fake-players N [--fake-seed N] [--fake-radius M] [--fake-rtt MS] [--fake-fight]] [--bench SEC [--bench-inputs FILE]]\n" );
}

// The packages this server reads (packages, M299), each read and checked once: by its
// hash, so a mod published again is another.
class WorkshopPackages
{
public:
	explicit WorkshopPackages( std::string dir )
		: m_dir( std::move( dir ) )
	{
	}
	std::shared_ptr<const cb::package::Package> Get( const cb::ModPackage& item, std::string& error )
	{
		std::lock_guard<std::mutex> lock( m_mutex );
		auto found = m_packages.find( item.sha256 );
		if ( found != m_packages.end() )
		{
			return found->second;
		}
		std::shared_ptr<const cb::package::Package> read = cb::LoadPackage( m_dir, item, error );
		if ( read != nullptr )
		{
			m_packages[item.sha256] = read;
		}
		return read;
	}

private:
	std::string m_dir;
	std::mutex m_mutex;
	std::map<std::string, std::shared_ptr<const cb::package::Package>> m_packages;
};

// <dir>/<mod>.package: "sha256=<64 hex digits>" (written by tools/publish_mod.ps1).
bool ReadPackage( const std::string& dir, const std::string& mod, cb::ModPackage& out )
{
	std::ifstream in( std::filesystem::path( dir ) / ( mod + ".package" ) );
	std::string line;
	while ( std::getline( in, line ) )
	{
		while ( line.empty() == false && ( line.back() == '\r' || line.back() == ' ' ) )
		{
			line.pop_back();
		}
		if ( line.rfind( "sha256=", 0 ) == 0 && cb::IsSha256( line.substr( 7 ) ) )
		{
			out.mod = mod;
			out.sha256 = line.substr( 7 );
			return true;
		}
	}
	return false;
}

std::vector<std::string> SplitList( const std::string& list )
{
	std::vector<std::string> out;
	size_t start = 0;
	while ( start <= list.size() )
	{
		size_t comma = list.find( ',', start );
		std::string item = list.substr( start, comma == std::string::npos ? std::string::npos : comma - start );
		if ( item.empty() == false )
		{
			out.push_back( item );
		}
		if ( comma == std::string::npos )
		{
			break;
		}
		start = comma + 1;
	}
	return out;
}

// The names every compiled mod declares, one a line, for the editor and for publishing a look:
//
//   cinderbox_names	1
//   mod	dash
//   field	dash.charges	int	entity
//   event	dash.started
//   action	dash	V
//   item	pistol.gun
//   stance / layer / socket / pack / motions	<name>
//
// Every mod, the ones switched off by default too: a look may be written for any of them.
// `lookSource`: the folder the mods' client projects are in (server_mods): what a mod takes from its
// look (its items, the actions their motions bring) is read from the scenes' baked files there, so
// the editor knows those names too. Empty: only what the code declares.
bool DumpNames( const char* path, const std::string& lookSource )
{
	cb::mods::Declarations declarations;
	// (Each mod's client project cooked in memory, as Publish cooks it: read as a server reads items.)
	auto cooked = [lookSource]( const std::string& mod ) {
		std::string ignored;
		std::shared_ptr<const cb::package::Package> item = cb::CookFolderPackage( ( std::filesystem::path( lookSource ) / mod / "client" ).string(), mod, ignored );
		return item != nullptr ? item : std::make_shared<const cb::package::Package>();
	};
	if ( lookSource.empty() == false )
	{
		declarations.SetLookItems( [cooked]( const std::string& mod ) { return cb::ListLookItems( *cooked( mod ) ); } );
	}
	std::string text = "cinderbox_names\t1\n";
	for ( const cb::mods::ModInfo& info : cb::mods::CompiledMods() )
	{
		std::unique_ptr<cb::mods::ServerMod> mod = cb::mods::CreateMod( info.name );
		if ( mod != nullptr )
		{
			declarations.BeginMod( mod->Name() );
			mod->Declare( declarations );
			// And what its look's sheets declare (M286), as the server will.
			if ( lookSource.empty() == false )
			{
				declarations.DeclareSheets( cb::ListSheets( *cooked( mod->Name() ) ) );
			}
			text += std::string( "mod\t" ) + info.name + "\n";
		}
	}
	// (Two mods that cannot run together may disagree here: what each declared is still a name.)
	const cb::ModSchema& schema = declarations.Schema();
	static const char* const kTypes[] = { "int", "float", "bool" };
	static const char* const kScopes[] = { "entity", "global", "private" };
	for ( const cb::BoardField& f : schema.fields )
	{
		text += "field\t" + f.name + "\t" + kTypes[int( f.type ) % 3] + "\t" + kScopes[int( f.scope ) % 3] + "\n";
	}
	for ( const std::string& name : schema.events )
	{
		text += "event\t" + name + "\n";
	}
	for ( const cb::ModAction& a : schema.actions )
	{
		text += "action\t" + a.name + "\t" + a.key + "\n";
	}
	auto list = [&]( const char* what, const std::vector<std::string>& names ) {
		for ( const std::string& name : names )
		{
			text += std::string( what ) + "\t" + name + "\n";
		}
	};
	list( "item", schema.itemKinds );
	list( "intent", schema.intents );
	list( "stance", schema.stances );
	list( "status", schema.statuses );
	list( "layer", schema.layers );
	list( "socket", schema.sockets );
	for ( const cb::AnimPackInfo& pack : schema.animPacks )
	{
		text += "pack\t" + pack.name + "\n";
	}
	for ( const cb::MotionSetInfo& set : schema.motionSets )
	{
		text += "motions\t" + set.name + "\n";
	}
	// The lists mods publish rows of (M292), and their rows' fields.
	for ( const auto& rows : declarations.RowLists() )
	{
		text += "rows\t" + rows.list + "\n";
		for ( const std::string& field : rows.fields )
		{
			text += "row\t" + field + "\n";
		}
	}
	// Written only when it changed, so nothing that watches the file is woken for nothing.
	{
		std::ifstream in( path, std::ios::binary );
		std::string had( ( std::istreambuf_iterator<char>( in ) ), std::istreambuf_iterator<char>() );
		if ( in && had == text )
		{
			return true;
		}
	}
	std::ofstream out( path, std::ios::binary | std::ios::trunc );
	out << text;
	if ( !out )
	{
		std::printf( "cannot write %s\n", path );
		return false;
	}
	std::printf( "wrote %s: %zu fields, %zu events, %zu actions, %zu item kinds\n", path, schema.fields.size(), schema.events.size(),
				 schema.actions.size(), schema.itemKinds.size() );
	return true;
}

int g_physicsThreads = -1; // --physics-threads (-1: not given)

// The command line with each --preset NAME replaced by the preset's arguments (see the top). False
// (and why, printed) for a preset that is not found or names another.
bool ExpandPresets( int argc, char** argv, const std::filesystem::path& exeDir, std::vector<std::string>& out )
{
	out.clear();
	out.push_back( argv[0] );
	for ( int i = 1; i < argc; ++i )
	{
		if ( std::string( argv[i] ) != "--preset" )
		{
			out.push_back( argv[i] );
			continue;
		}
		if ( i + 1 >= argc )
		{
			std::printf( "--preset wants a name\n" );
			return false;
		}
		const std::string name = argv[++i];
		std::vector<std::filesystem::path> places = { exeDir / "presets", std::filesystem::current_path() / "presets" };
#if defined( CB_PRESETS_SOURCE_DIR )
		places.push_back( CB_PRESETS_SOURCE_DIR );
#endif
		std::filesystem::path file;
		for ( const std::filesystem::path& place : places )
		{
			if ( file.empty() && std::filesystem::exists( place / ( name + ".cfg" ) ) )
			{
				file = place / ( name + ".cfg" );
			}
		}
		std::ifstream in( file );
		if ( file.empty() || !in )
		{
			std::printf( "no preset named %s (presets/%s.cfg next to cb_server, in the working folder or the checkout)\n", name.c_str(),
						 name.c_str() );
			return false;
		}
		std::string line;
		while ( std::getline( in, line ) )
		{
			line = line.substr( 0, line.find( '#' ) );
			std::istringstream words( line );
			std::string word;
			while ( words >> word )
			{
				if ( word == "--preset" )
				{
					std::printf( "preset %s names another preset: a preset is arguments only\n", name.c_str() );
					return false;
				}
				out.push_back( word );
			}
		}
	}
	return true;
}

// The map `name` says, into `options`: a mod's ("night": the mod's map of its own name, or its only one;
// "arena.night": another of the arena mod's), out of the mod's package. What else the mod has runs with it.
bool FindMap( const std::string& name, const std::string& packagesDir, WorkshopPackages& workshop, cb::ServerOptions& options, std::vector<std::string>& mods )
{
	const size_t dot = name.find( '.' );
	const std::string mod = name.substr( 0, dot );
	std::string map = dot == std::string::npos ? mod : name.substr( dot + 1 );
	cb::ModPackage item;
	if ( ReadPackage( packagesDir, mod, item ) == false )
	{
		std::printf( "no map %s: no package of a mod %s in %s\n", name.c_str(), mod.c_str(), packagesDir.c_str() );
		return false;
	}
	std::string error;
	const std::shared_ptr<const cb::package::Package> cooked = workshop.Get( item, error );
	if ( cooked == nullptr )
	{
		std::printf( "no map %s: %s\n", name.c_str(), error.c_str() );
		return false;
	}
	const std::vector<std::string> maps = cb::package::MapNames( *cooked );
	if ( dot == std::string::npos && maps.size() == 1 )
	{
		map = maps[0]; // (whatever its scene is called)
	}
	const cb::package::Map* found = cb::package::MapOf( *cooked, map );
	if ( found == nullptr )
	{
		std::string has;
		for ( const std::string& one : maps )
		{
			has += ( has.empty() ? "" : ", " ) + ( one == mod ? mod : mod + "." + one );
		}
		std::printf( "no map %s: mod %s has %s\n", name.c_str(), mod.c_str(), has.empty() ? "none" : has.c_str() );
		return false;
	}
	options.packagedMap = { map == mod ? mod : mod + "." + map, item, map, found->bytes };
	if ( std::find( mods.begin(), mods.end(), mod ) == mods.end() )
	{
		mods.push_back( mod );
	}
	return true;
}

bool ParseArgs( int argc, char** argv, cb::ServerOptions& o, std::vector<std::string>& mods, bool& listMods,
				std::string& packagesDir, std::string& character, std::string& workshopDir, std::string& mapName,
				double& benchSeconds, std::string& benchInputs )
{
	for ( int i = 1; i < argc; ++i )
	{
		std::string arg = argv[i];
		if ( arg == "--help" || arg == "-h" )
		{
			return false;
		}
		if ( arg == "--selective-repair" )
		{
			o.selectiveRepair = true;
			continue;
		}
		if ( arg == "--quiet" )
		{
			o.verbose = false;
			continue;
		}
		if ( arg == "--net-model" && i + 1 < argc )
		{
			// How clients' worlds are kept (ROADMAP step 3): every client simulating the whole world
			// from everyone's inputs, or the hybrid (the physics from the server's events, the characters
			// the server's, the client's own predicted).
			const std::string model = argv[++i];
			if ( model != "inputs" && model != "hybrid" )
			{
				std::printf( "--net-model is inputs or hybrid, not %s\n", model.c_str() );
				return false;
			}
			o.netModel = model == "hybrid" ? cb::net::NetModel::Hybrid : cb::net::NetModel::Inputs;
			continue;
		}
		if ( arg == "--every-character" )
		{
			// The hybrid: every client sent every character in every state, not by how far they are
			// (M250, ServerOptions::statesByDistance).
			o.statesByDistance = false;
			continue;
		}
		if ( arg == "--lag-compensation" && i + 1 < argc )
		{
			// The hybrid: how far back (ms) a player's hits may take the others, as it saw them (0: none).
			o.lagCompensationMs = uint32_t( std::max( 0, std::atoi( argv[++i] ) ) );
			continue;
		}
		if ( arg == "--state-budget" && i + 1 < argc )
		{
			// The most entities a client is sent in one state by distance (ServerOptions::stateBudget).
			o.stateBudget = uint32_t( std::max( 1, std::atoi( argv[++i] ) ) );
			continue;
		}
		if ( arg == "--client-budget" && i + 1 < argc )
		{
			// What the others' updates may take of a client's states, kbit/s (M257; 0: no limit).
			o.clientBudgetKbits = uint32_t( std::max( 0, std::atoi( argv[++i] ) ) );
			continue;
		}
		if ( arg == "--record" && i + 1 < argc )
		{
			o.recordPath = argv[++i];
			continue;
		}
		if ( arg == "--record-view" && i + 1 < argc )
		{
			o.recordViewPath = argv[++i];
			continue;
		}
		if ( arg == "--view-rate" && i + 1 < argc )
		{
			o.recordViewRate = uint32_t( std::max( 0, std::atoi( argv[++i] ) ) );
			continue;
		}
		if ( arg == "--view-compact" )
		{
			o.recordViewCompact = true;
			continue;
		}
		if ( arg == "--map" && i + 1 < argc )
		{
			mapName = argv[++i];
			continue;
		}
		if ( arg == "--mods" && i + 1 < argc )
		{
			std::string list = argv[++i];
			mods = list == "none" ? std::vector<std::string>{} : SplitList( list );
			continue;
		}
		if ( arg == "--list-mods" )
		{
			listMods = true;
			continue;
		}
		if ( ( arg == "--dump-names" || arg == "--look-source" ) && i + 1 < argc )
		{
			++i; // (handled before anything starts)
			continue;
		}
		if ( arg == "--bench" && i + 1 < argc )
		{
			benchSeconds = std::max( double( o.fakeWarmupSeconds ) + 5.0, std::atof( argv[++i] ) );
			continue;
		}
		if ( arg == "--bench-inputs" && i + 1 < argc )
		{
			benchInputs = argv[++i];
			continue;
		}
		if ( arg == "--exit-when-empty" && i + 1 < argc )
		{
			++i; // (read by main)
			continue;
		}
		if ( arg == "--fake-players" && i + 1 < argc )
		{
			o.fakePlayers = uint32_t( std::clamp( std::atoi( argv[++i] ), 0, cb::kMaxPlayers ) );
			continue;
		}
		if ( arg == "--fake-seed" && i + 1 < argc )
		{
			o.fakeSeed = std::strtoull( argv[++i], nullptr, 10 );
			continue;
		}
		if ( arg == "--fake-radius" && i + 1 < argc )
		{
			o.fakeRadius = std::max( 0.0f, float( std::atof( argv[++i] ) ) );
			continue;
		}
		if ( arg == "--fake-rtt" && i + 1 < argc )
		{
			o.fakeRoundTripMs = uint32_t( std::clamp( std::atoi( argv[++i] ), 0, 2000 ) );
			continue;
		}
		if ( arg == "--fake-fight" )
		{
			o.fakeFight = true;
			continue;
		}
		if ( arg == "--state-threads" && i + 1 < argc )
		{
			// Threads besides the server's own that encode each client's state by distance (0: none).
			o.stateThreads = std::max( 0, std::atoi( argv[++i] ) );
			continue;
		}
		if ( arg == "--physics-threads" && i + 1 < argc )
		{
			// Threads for the physics step besides the server's own (0: none).
			g_physicsThreads = std::atoi( argv[++i] );
			continue;
		}
		if ( arg == "--packages" && i + 1 < argc )
		{
			packagesDir = argv[++i];
			continue;
		}
		if ( arg == "--character" && i + 1 < argc )
		{
			character = argv[++i];
			continue;
		}
		if ( arg == "--workshop" && i + 1 < argc )
		{
			workshopDir = argv[++i];
			continue;
		}
		if ( arg == "--starter-pack" && i + 1 < argc )
		{
			o.starterPack = argv[++i]; // (M297.6: starter_packs/NAME.cfg, what every life starts with)
			continue;
		}
		if ( arg == "--mod-option" && i + 1 < argc )
		{
			std::string kv = argv[++i];
			size_t eq = kv.find( '=' );
			if ( eq == std::string::npos )
			{
				std::printf( "--mod-option wants name=value, got %s\n", kv.c_str() );
				return false;
			}
			o.modOptions[kv.substr( 0, eq )] = kv.substr( eq + 1 );
			continue;
		}
		if ( arg == "--move" && i + 1 < argc )
		{
			std::string kv = argv[++i];
			size_t eq = kv.find( '=' );
			int param = eq == std::string::npos ? -1 : cb::MoveParamByName( kv.substr( 0, eq ).c_str() );
			const char* number = eq == std::string::npos ? "" : kv.c_str() + eq + 1;
			char* end = nullptr;
			float value = std::strtof( number, &end );
			if ( param < 0 || end == number || *end != '\0' )
			{
				std::printf( "--move wants name=value, got %s. Names:", kv.c_str() );
				for ( int p = 0; p < cb::kMoveParams; ++p )
				{
					std::printf( " %s", cb::MoveParamInfoOf( p ).name );
				}
				std::printf( "\n" );
				return false;
			}
			const cb::MoveParamInfo& info = cb::MoveParamInfoOf( param );
			if ( ( value >= info.min && value <= info.max ) == false )
			{
				std::printf( "--move %s must be in [%g, %g]\n", info.name, double( info.min ), double( info.max ) );
				return false;
			}
			o.config.move.values[param] = value;
			continue;
		}
		if ( i + 1 >= argc )
		{
			std::printf( "missing value for %s\n", arg.c_str() );
			return false;
		}
		unsigned long long v = std::strtoull( argv[++i], nullptr, 10 );
		if ( arg == "--port" )
			o.port = uint16_t( v );
		else if ( arg == "--tick-rate" )
			o.config.tickRate = uint32_t( v );
		else if ( arg == "--seed" )
			o.config.seed = v;
		else if ( arg == "--substeps" )
			o.config.subSteps = uint32_t( v );
		else if ( arg == "--spawn-lifetime" )
			o.config.spawnLifetimeSeconds = uint32_t( v ); // (the spawn button's props: the props mod's)
		else if ( arg == "--spawns-per-player" )
			o.config.spawnsPerPlayer = uint32_t( v );
		else if ( arg == "--spawns-global" )
			o.config.spawnsGlobal = uint32_t( v );
		else
		{
			std::printf( "unknown option %s\n", arg.c_str() );
			return false;
		}
	}
	if ( o.config.tickRate < 10 || o.config.tickRate > 240 )
	{
		std::printf( "--tick-rate must be in [10, 240]\n" );
		return false;
	}
	if ( o.config.subSteps < 1 || o.config.subSteps > 16 )
	{
		std::printf( "--substeps must be in [1, 16]\n" );
		return false;
	}
	return true;
}

// Optional audit outside server.Update's timers. Compare the score values
// seen at each confirmed tick, not hashes of their different storage.
struct ScoreAudit
{
	cb::IntegerResults observer;
	uint64_t scores = cb::kHashSeed, physics = cb::kHashSeed;
	uint32_t writes = 0, operations = 0, bulkOps = 0, changes = 0;
	std::array<int32_t, cb::kMaxPlayers> last{}, lastKills{}, lastDeaths{};

	bool Sample( cb::GameServer& server, uint32_t count, bool bulk, bool grouped )
	{
		const auto* frame = server.LastBenchFrame();
		const auto& schema = server.Schema();
		const auto* field = schema.FindField( "deathmatch.score" );
		if ( !frame || !field || !observer.Apply( frame->results, schema, frame->operations ) ||
			 observer.Rows() != server.Results().Rows() || server.GetStats().operationFallbacks )
		{
			return false;
		}
		const auto tick = server.Tick();
		if ( tick <= server.Bench().fromTick )
		{
			return true;
		}
		auto& sim = server.Sim();
		auto mix = [&]( uint32_t value ) { scores = ( scores ^ value ) * 0x100000001b3ull; };
		if ( tick % 60 == 0 )
		{
			physics = ( physics ^ sim.PhysicsHash() ) * 0x100000001b3ull;
		}
		const auto& rows = observer.Rows();
		const auto* kills = schema.FindField( "combat.kills" );
		const auto* deaths = schema.FindField( "combat.deaths" );
		if ( grouped ? ( !kills || !deaths || rows.size() != count * 3 + 4 ) : ( !rows.empty() && rows.size() != count + 4 ) )
		{
			return false;
		}
		for ( cb::PlayerSlot slot = 0; slot < count; ++slot )
		{
			const auto id = sim.PlayerNetId( slot );
			const auto* score = observer.Find( cb::IntegerResult{ slot, field->slot }.Id() );
			if ( !id || ( !rows.empty() && ( !score || score->body != id ) ) )
			{
				return false;
			}
			// In this fixed-roster fight the counters must equal the previous
			// simulation tick, when combat emitted the events being scored.
			if ( grouped )
			{
				const auto* k = observer.Find( cb::IntegerResult{ slot, kills->slot }.Id() );
				const auto* d = observer.Find( cb::IntegerResult{ slot, deaths->slot }.Id() );
				if ( !k || !d || k->body != id || d->body != id || k->generation != score->generation || d->generation != score->generation ||
					 ( tick > server.Bench().fromTick + 1 && ( k->value != lastKills[slot] || d->value != lastDeaths[slot] ) ) )
				{
					std::fprintf( stderr, "atomic counter mismatch tick %u slot %u\n", tick, unsigned( slot ) );
					return false;
				}
				lastKills[slot] = sim.BoardValue( id, kills->slot );
				lastDeaths[slot] = sim.BoardValue( id, deaths->slot );
			}
			const int32_t raw = sim.BoardValue( id, field->slot );
			const int32_t value = score ? score->value : raw;
			if ( bulk && value != int32_t( ( tick + 44 ) / 60 ) * 10 )
			{
				std::fprintf( stderr, "bulk mismatch tick %u slot %u value %d\n", tick, unsigned( slot ), value );
				return false;
			}
			mix( id );
			mix( uint32_t( value ) );
			if ( tick > server.Bench().fromTick + 1 && last[slot] != value )
			{
				++changes;
			}
			last[slot] = value;
		}
		for ( const char* name : { "deathmatch.team_score_1", "deathmatch.team_score_2", "deathmatch.team_score_3",
								   "deathmatch.team_score_4", "deathmatch.round", "deathmatch.phase", "deathmatch.winning_team",
								   "deathmatch.winner", "deathmatch.ending", "deathmatch.seconds" } )
		{
			const auto* f = schema.FindField( name );
			if ( !f )
			{
				return false;
			}
			const auto* row = observer.Find( cb::IntegerResult{ cb::kNoPlayer, f->slot }.Id() );
			mix( uint32_t( row ? row->value : sim.GlobalBoardValue( f->slot ) ) );
		}
		writes += uint32_t( frame->results.size() );
		operations += uint32_t( frame->operations.size() );
		for ( const auto& op : frame->operations )
		{
			bulkOps += op.kind == cb::IntegerOperation::AddPlayers;
		}
		return true;
	}
};

} // namespace

int main( int argc, char** argv )
{
	// --preset NAME: its arguments in its place (and from here on argc and argv are the expanded ones).
	std::vector<std::string> expanded;
	if ( ExpandPresets( argc, argv, std::filesystem::absolute( argv[0] ).parent_path(), expanded ) == false )
	{
		return 1;
	}
	std::vector<char*> expandedArgv;
	for ( std::string& arg : expanded )
	{
		expandedArgv.push_back( arg.data() );
	}
	expandedArgv.push_back( nullptr );
	argc = int( expanded.size() );
	argv = expandedArgv.data();

	cb::ServerOptions options;
	// The server's default is the hybrid (since 2026-11-01; ServerOptions' own stays inputs, which the tests
	// that build a server in place are written for).
	options.netModel = cb::net::NetModel::Hybrid;
	// Threads that encode each client's state by distance: a quarter of the machine's, at most 8.
	options.stateThreads = std::min( 8, int( std::thread::hardware_concurrency() / 4 ) );
	std::vector<std::string> modNames;
	for ( const cb::mods::ModInfo& info : cb::mods::CompiledMods() )
	{
		// A disabled mod (a "disabled" file in its folder) runs only when --mods names it.
		if ( info.onByDefault )
		{
			modNames.push_back( info.name );
		}
	}
	bool listMods = false;
	std::string packagesDir = ( std::filesystem::absolute( argv[0] ).parent_path() / "packages" ).string();
	const std::filesystem::path exeDir = std::filesystem::absolute( argv[0] ).parent_path();
	// The default character: the first the game ships (ual_mannequin exists only where the paid
	// animation pack was built locally; it is never in the repository).
	// Where the game's own characters are: in a checkout, the project's folder itself, where saving
	// a character's scene bakes it (so a restart is all an edit takes); anywhere else, the copies
	// next to the executable.
	std::filesystem::path charactersDir = exeDir / "characters";
#if defined( CB_CHARACTERS_SOURCE_DIR )
	if ( std::filesystem::exists( std::filesystem::path( CB_CHARACTERS_SOURCE_DIR ) ) )
	{
		charactersDir = CB_CHARACTERS_SOURCE_DIR;
	}
#endif
	std::string characterName = "none";
	for ( const char* shipped : { "ual_mannequin", "mannequin" } )
	{
		if ( std::filesystem::exists( charactersDir / shipped / "anim.cfg" ) )
		{
			characterName = shipped;
			break;
		}
	}
	std::string workshopDir = cb::DefaultWorkshopDir();
	std::string mapName;
	options.starterPackDirs.push_back( ( exeDir / "starter_packs" ).string() ); // (then the working folder's, the checkout's)
	double benchSeconds = 0.0;
	std::string benchInputs;
	if ( !ParseArgs( argc, argv, options, modNames, listMods, packagesDir, characterName, workshopDir, mapName, benchSeconds, benchInputs ) )
	{
		Usage();
		return 1;
	}
	auto workshop = std::make_shared<WorkshopPackages>( workshopDir );
	if ( mapName.empty() == false && FindMap( mapName, packagesDir, *workshop, options, modNames ) == false )
	{
		return 1;
	}
	cb::PhysicsThreads::Start( g_physicsThreads >= 0 ? g_physicsThreads : cb::PhysicsThreads::Suggested() );
	options.physicsThreaded = cb::PhysicsThreads::Count() > 0;
	for ( int i = 1; i + 1 < argc; ++i )
	{
		if ( std::string( argv[i] ) == "--dump-names" )
		{
			std::string lookSource;
			for ( int k = 1; k + 1 < argc; ++k )
			{
				lookSource = std::string( argv[k] ) == "--look-source" ? argv[k + 1] : lookSource;
			}
			return DumpNames( argv[i + 1], lookSource ) ? 0 : 1;
		}
	}
	if ( listMods )
	{
		for ( const cb::mods::ModInfo& info : cb::mods::CompiledMods() )
		{
			std::printf( "%s%s\n", info.name, info.onByDefault ? "" : "  (disabled: runs only when --mods names it)" );
		}
		return 0;
	}

#if defined( _WIN32 )
	timeBeginPeriod( 1 ); // 1 ms sleep resolution
#endif

	cb::GameServer server;
	for ( const std::string& name : modNames )
	{
		std::unique_ptr<cb::mods::ServerMod> mod = cb::mods::CreateMod( name );
		cb::ModPackage manifest;
		const bool packageAlone = mod == nullptr && ReadPackage( packagesDir, name, manifest );
		if ( packageAlone )
		{
			mod = cb::mods::MakePackageMod( name ); // (one this server was not built with: its package is all of it)
		}
		if ( mod == nullptr )
		{
			std::printf( "no mod named %s (see --list-mods), and no package of one in %s\n", name.c_str(), packagesDir.c_str() );
			return 1;
		}
		server.AddMod( std::move( mod ) );

		// The item players need for this mod's look, if it has one.
		bool clientContent = packageAlone;
		for ( const cb::mods::ModInfo& info : cb::mods::CompiledMods() )
		{
			clientContent |= name == info.name && info.clientContent;
		}
		if ( clientContent == false )
		{
			continue;
		}
		cb::ModPackage item;
		if ( ReadPackage( packagesDir, name, item ) )
		{
			options.packages.push_back( item );
		}
		else
		{
			std::printf( "warning: mod %s has client content but no item manifest in %s; clients will not load its look\n",
						 name.c_str(), packagesDir.c_str() );
		}
	}
	const std::filesystem::path builtIn = charactersDir / characterName;
	if ( characterName != "none" && characterName.empty() == false && std::filesystem::exists( builtIn / "anim.cfg" ) &&
		 std::filesystem::exists( std::filesystem::path( packagesDir ) / ( characterName + ".package" ) ) == false )
	{
		std::string error, warnings;
		options.character = cb::LoadCharacterFolder( builtIn.string(), characterName, error, warnings );
		if ( options.character == nullptr )
		{
			std::printf( "%s\n", error.c_str() );
			return 1;
		}
		if ( warnings.empty() == false )
		{
			std::printf( "character %s: %s\n", characterName.c_str(), warnings.c_str() );
		}
		std::printf( "character: %s, shipped with the game (%s, %zu hitboxes)\n", characterName.c_str(),
					 options.character->animations->Description().c_str(), options.character->hitboxes.boxes.size() );
	}
	if ( characterName != "none" && characterName.empty() == false && options.character == nullptr )
	{
		cb::ModPackage item;
		if ( ReadPackage( packagesDir, characterName, item ) == false )
		{
			std::printf( "no item manifest for character %s in %s (publish it with tools/publish_mod.ps1 -Character %s)\n",
						 characterName.c_str(), packagesDir.c_str(), characterName.c_str() );
			return 1;
		}
		std::string error, warnings;
		std::shared_ptr<const cb::package::Package> cooked = workshop->Get( item, error );
		options.character = cooked != nullptr ? cb::LoadCharacterPackage( *cooked, characterName, error, warnings ) : nullptr;
		if ( options.character == nullptr )
		{
			std::printf( "%s\n", error.c_str() );
			return 1;
		}
		if ( warnings.empty() == false )
		{
			std::printf( "character %s: %s\n", characterName.c_str(), warnings.c_str() );
		}
		std::printf( "character: %s (%s, %zu hitboxes)\n", characterName.c_str(),
					 options.character->animations->Description().c_str(), options.character->hitboxes.boxes.size() );
		options.packages.push_back( item );
	}
	// Everything else the server reads of the mods' looks comes from their packages too: a
	// mod's item, read (null and `error` when it has none, or it cannot be read).
	auto packageOf = [packagesDir, workshop]( const std::string& mod, std::string& error ) -> std::shared_ptr<const cb::package::Package> {
		cb::ModPackage item;
		if ( ReadPackage( packagesDir, mod, item ) == false )
		{
			error = "no item manifest for mod " + mod;
			return nullptr;
		}
		return workshop->Get( item, error );
	};
	// Animation packs (anim/<pack>/).
	options.loadAnimPack = [packageOf]( const std::string& mod, const std::string& pack, std::string& error,
									 std::string& warnings ) -> std::shared_ptr<const cb::anim::AnimSet> {
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, error );
		return item != nullptr ? cb::LoadAnimPack( *item, pack, error, warnings ) : nullptr;
	};
	// A character package's manifest (a map's CbEntity names one).
	options.characterPackage = [packagesDir]( const std::string& name, cb::ModPackage& item ) { return ReadPackage( packagesDir, name, item ); };
	// Characters a mod declares: characters/<name>/, baked from a CbCharacter scene of its look.
	options.loadCharacter = [packageOf]( const std::string& mod, const std::string& name, std::string& error,
									  std::string& warnings ) -> std::shared_ptr<const cb::CharacterAsset> {
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, error );
		return item != nullptr ? cb::LoadCharacterPackage( *item, name, error, warnings ) : nullptr;
	};
	// Motions: motions/<set>.cfg, the parts its sheets' motions name (M294); the server compiles the
	// motions from them and the sheets.
	options.loadMotions = [packageOf]( const std::string& mod, const std::string& set, std::string& text, std::string& error ) {
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, error );
		return item != nullptr && cb::LoadMotions( *item, set, text, error );
	};
	// And the items themselves, for a mod that takes them from its look.
	options.lookItems = [packagesDir, packageOf]( const std::string& mod ) {
		cb::ModPackage manifest;
		std::string error;
		if ( ReadPackage( packagesDir, mod, manifest ) == false )
		{
			return std::vector<cb::LookItem>{};
		}
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, error );
		if ( item == nullptr )
		{
			std::printf( "mod %s: its look's items could not be read: %s\n", mod.c_str(), error.c_str() );
			return std::vector<cb::LookItem>{};
		}
		return cb::ListLookItems( *item );
	};
	// And its look's kinds (props.crate), which join the map's.
	options.lookKinds = [packagesDir, packageOf]( const std::string& mod ) {
		cb::ModPackage manifest;
		std::string error;
		if ( ReadPackage( packagesDir, mod, manifest ) == false )
		{
			return std::map<std::string, std::string>{};
		}
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, error );
		if ( item == nullptr )
		{
			std::printf( "mod %s: its look's kinds could not be read: %s\n", mod.c_str(), error.c_str() );
			return std::map<std::string, std::string>{};
		}
		return cb::ListLookKinds( *item );
	};
	// And its look's sheets, for the names they declare (M286).
	options.lookSheets = [packagesDir, packageOf]( const std::string& mod ) {
		cb::ModPackage manifest;
		std::string error;
		if ( ReadPackage( packagesDir, mod, manifest ) == false )
		{
			return cb::Sheets{};
		}
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, error );
		if ( item == nullptr )
		{
			std::printf( "mod %s: its look's sheets could not be read: %s\n", mod.c_str(), error.c_str() );
			return cb::Sheets{};
		}
		return cb::ListSheets( *item );
	};
	// Item bodies too: items/<kind>.cfg, baked from the item's scene.
	options.loadItemShape = [packageOf]( const std::string& mod, const std::string& kind, cb::ItemShape& shape, std::string& error,
									  std::map<std::string, float>& properties ) {
		std::string ignored; // (a mod without an item has no bodies to read: not a problem)
		std::shared_ptr<const cb::package::Package> item = packageOf( mod, ignored );
		return item != nullptr && cb::LoadItemShape( *item, kind, shape, error, &properties );
	};
	if ( !benchInputs.empty() )
	{
		if ( benchSeconds == 0.0 || options.fakePlayers == 0 || !options.recordPath.empty() || !options.recordViewPath.empty() )
		{
			std::fprintf( stderr, "--bench-inputs needs --bench and --fake-players without recording\n" );
			return 1;
		}
		auto replay = std::make_shared<cb::net::ReplayReader>();
		std::string error;
		if ( !replay->Open( benchInputs, error ) )
		{
			std::fprintf( stderr, "cannot load benchmark inputs: %s\n", error.c_str() );
			return 1;
		}
		if ( replay->Truncated() || double( replay->Frames().size() ) < benchSeconds * options.config.tickRate )
		{
			std::fprintf( stderr, "benchmark input recording is incomplete or too short\n" );
			return 1;
		}
		options.fakeInputs = std::move( replay );
	}
#ifdef CB_SCORE_DELIVERY
	if ( !options.fakeFight )
	{
		server.AddMod( std::make_unique<cb::ScoreDeliveryDriver>() );
	}
#endif
	if ( server.Start( options ) == false )
	{
		return 1;
	}

#ifdef CB_SCORE_DELIVERY
	server.SetTickObserver( [&server] { cb::TraceScoreDelivery( server ); } );
#endif
	server.Sim().ProfileHolderIndex( options.fakeInputs != nullptr );
	// --bench SEC advances one tick per update on a simulation clock.
	double benchNow = 0.0;
	using Clock = std::chrono::steady_clock;
#ifdef CB_SCORE_DELIVERY
	const auto start = cb::DeliveryStart( server );
#else
	const auto start = Clock::now();
#endif
	auto seconds = [&] { return benchSeconds > 0.0 ? benchNow : std::chrono::duration<double>( Clock::now() - start ).count(); };
	// The tick's parts over the whole run (the status lines' are since the last one).
	double runTicks = 0.0, runTickMs = 0.0, runMods = 0.0, runStep = 0.0, runSave = 0.0, runSend = 0.0, runTickMax = 0.0;
	cb::Simulation::StepProfile warm{}; // the step's profile as the bench's warm-up ended
	std::vector<double> tickTimes;
	ScoreAudit audit;
	auto benchOption = [&]( const char* name ) {
		auto it = options.modOptions.find( name );
		return options.fakeInputs && it != options.modOptions.end() && std::strtod( it->second.c_str(), nullptr ) == 1;
	};
	const bool checkScores = benchOption( "deathmatch.bench_audit" );
	const bool grouped = benchOption( "deathmatch.score_atomic" ) || benchOption( "deathmatch.score_single" );
	const bool bulk = benchOption( "deathmatch.bench_bulk" );
	double lastMeasured = 0.0;
	uint64_t lastWire = 0;
	auto keepTiming = [&] {
		const auto& s = server.GetStats();
		runTicks += double( s.ticks );
		runTickMs += s.tickMsTotal;
		runMods += s.modsMs;
		runStep += s.stepMs;
		runSave += s.saveMs;
		runSend += s.sendMs;
		runTickMax = std::max( runTickMax, s.tickMsMax );
	};

	double nextStatus = 5.0;
	double lastStatus = 0.0;
	uint64_t lastBytesSent = 0;
	uint64_t lastBytesReceived = 0;
	uint64_t lastLate = 0;
	uint64_t lastInputTicks = 0;
	// --exit-when-empty: how long nobody may be connected before it stops (0: it never does).
	double emptySeconds = 0.0;
	for ( int i = 1; i + 1 < argc; ++i )
	{
		if ( std::string( argv[i] ) == "--exit-when-empty" )
		{
			emptySeconds = std::max( 1.0, std::atof( argv[i + 1] ) );
		}
	}
	double emptySince = 0.0;
	// A look published again while the server runs (tools/publish_mod.ps1 writes its manifest
	// here): taken up at once when it changes nothing the simulation reads; otherwise the server
	// says what has to be done, once, and keeps the item it started with.
	double nextPackages = 1.0;
	std::map<std::string, std::string> refused; // mod -> the item that was not taken
	for ( ;; )
	{
		double now = seconds();
		server.Update( now );
		if ( checkScores && !audit.Sample( server, options.fakePlayers, bulk, grouped ) )
		{
			std::fprintf( stderr, "score audit failed at tick %u\n", server.Tick() );
			return 1;
		}
		if ( now >= nextPackages )
		{
			nextPackages = now + 1.0;
			for ( const cb::ModPackage& have : std::vector<cb::ModPackage>( server.Schema().packages ) )
			{
				cb::ModPackage published;
				if ( ReadPackage( packagesDir, have.mod, published ) == false || published.sha256 == have.sha256 || refused[have.mod] == published.sha256 )
				{
					continue;
				}
				std::string error;
				std::shared_ptr<const cb::package::Package> before = workshop->Get( have, error );
				std::shared_ptr<const cb::package::Package> after = before != nullptr ? workshop->Get( published, error ) : nullptr;
				if ( after == nullptr )
				{
					std::printf( "%s was published again, but not taken: %s\n", have.mod.c_str(), error.c_str() );
					refused[have.mod] = published.sha256;
					continue;
				}
				const std::map<std::string, std::string> was = cb::PackageServerParts( *before ), is = cb::PackageServerParts( *after );
				if ( was != is )
				{
					std::string what;
					for ( const auto& [name, content] : is )
					{
						auto old = was.find( name );
						what += old == was.end() || old->second != content ? ( what.empty() ? "" : ", " ) + name : "";
					}
					for ( const auto& [name, content] : was )
					{
						what += is.count( name ) == 0 ? ( what.empty() ? "" : ", " ) + name + " (gone)" : "";
					}
					std::printf( "%s was published again with changes the simulation reads (%s): restart the server to take it. Players keep the look it started with.\n",
								 have.mod.c_str(), what.c_str() );
					refused[have.mod] = published.sha256;
					continue;
				}
				server.ReplaceItem( published );
				std::printf( "%s was published again: its look is %s now, for everyone here and whoever joins\n", have.mod.c_str(),
							 published.sha256.substr( 0, 12 ).c_str() );
			}
		}
		if ( emptySeconds > 0.0 )
		{
			emptySince = server.ConnectedClients() > 0 ? now : emptySince;
			if ( now - emptySince >= emptySeconds )
			{
				std::printf( "nobody connected for %.0f s: stopping\n", emptySeconds );
				return 0;
			}
		}

		// In playback, take the warmup boundary by tick. A five-second wall-clock
		// status window can be a tick or two late due to floating point accumulation.
		if ( options.fakeInputs && server.Tick() == server.Bench().fromTick )
		{
			warm = server.Sim().Profile();
			server.ResetTickTiming();
			lastMeasured = -server.Bench().sampleMs;
		}
		if ( options.fakeInputs && server.Tick() > server.Bench().fromTick )
		{
			const auto& stats = server.GetStats();
			const double measured = stats.tickMsTotal + stats.sendMs - server.Bench().sampleMs;
			tickTimes.push_back( measured - lastMeasured );
			lastMeasured = measured;
		}
		if ( !options.fakeInputs && now >= nextStatus )
		{
			const auto& s = server.GetStats();
			double avg = s.ticks ? s.tickMsTotal / double( s.ticks ) : 0.0;
			double upKbps = double( s.bytesSent - lastBytesSent ) * 8.0 / 1000.0 / ( now - lastStatus );
			double inKbps = double( s.bytesReceived - lastBytesReceived ) * 8.0 / 1000.0 / ( now - lastStatus );
			uint64_t expected = s.inputTicks - lastInputTicks;
			double latePercent = expected ? 100.0 * double( s.lateInputs - lastLate ) / double( expected ) : 0.0;
			const double per = s.ticks ? 1.0 / double( s.ticks ) : 0.0;
			std::printf( "[server %6u] %d connected, %zu entities, %zu KB physics | tick %.2f ms avg %.2f max (mods %.2f, step %.2f, "
						 "state %.2f; sending %.2f) | late inputs %.2f%% | snapshots %llu | out %.0f kbit/s | in %.0f kbit/s",
						 server.Tick(), server.ConnectedClients(), server.Sim().Entities().size(),
						 server.Sim().PhysicsBytesInUse() / 1024, avg, s.tickMsMax, s.modsMs * per, s.stepMs * per, s.saveMs * per,
						 s.sendMs * per, latePercent, (unsigned long long)s.snapshotsSent, upKbps, inKbps );
			if ( server.Bench().fakes > 0 )
			{
				// (What the fake players would have been sent, on the wire, estimated.)
				const uint64_t wire = server.Bench().wire;
				std::printf( " | to the fake players %.0f kbit/s", double( wire - lastWire ) * 8.0 / 1000.0 / ( now - lastStatus ) );
				lastWire = wire;
			}
			std::printf( "\n" );
			std::fflush( stdout );
			// (The bench's times from the end of its warm-up on, as what it counts: the first windows
			// are the joins'.)
			if ( lastStatus + 1e-6 >= options.fakeWarmupSeconds )
			{
				keepTiming();
			}
			else if ( now + 1e-6 >= options.fakeWarmupSeconds )
			{
				warm = server.Sim().Profile();
			}
			server.ResetTickTiming();
			lastBytesSent = s.bytesSent;
			lastBytesReceived = s.bytesReceived;
			lastLate = s.lateInputs;
			lastInputTicks = s.inputTicks;
			lastStatus = now;
			nextStatus = now + 5.0;
		}

		if ( benchSeconds > 0.0 )
		{
			benchNow += 1.0 / double( options.config.tickRate );
			if ( options.fakeInputs ? server.Tick() < benchSeconds * options.config.tickRate : benchNow < benchSeconds )
			{
				continue;
			}
			keepTiming();
			cb::Simulation::StepProfile sp = server.Sim().Profile();
			sp.steps -= warm.steps;
			sp.commandsNs -= warm.commandsNs;
			sp.charactersNs -= warm.charactersNs;
			sp.physicsNs -= warm.physicsNs;
			sp.afterNs -= warm.afterNs;
			sp.slotsNs -= warm.slotsNs;
			sp.motionsNs -= warm.motionsNs;
			sp.moverNs -= warm.moverNs;
			sp.animNs -= warm.animNs;
			const double steps = sp.steps > 0 ? double( sp.steps ) : 1.0;
			const double per = runTicks > 0.0 ? 1.0 / runTicks : 0.0;
			if ( options.fakeInputs )
			{
				if ( checkScores )
				{
					double burstMs = 0;
					for ( size_t i = 15; i < tickTimes.size(); i += 60 )
					{
						burstMs += tickTimes[i];
					}
					std::printf( "score audit: scores %016llx physics %016llx changes %u rows %u ops %u groups %u burst %.4f\n",
								 (unsigned long long)audit.scores, (unsigned long long)audit.physics, audit.changes,
								 audit.writes, audit.operations, audit.bulkOps, burstMs * 60.0 / double( tickTimes.size() ) );
				}
				std::sort( tickTimes.begin(), tickTimes.end() );
				std::printf( "holder index   %llu rebuilds, rebuild %.6f ms/tick, observers %.6f ms/tick\n",
							 (unsigned long long)( sp.holderRebuilds - warm.holderRebuilds ),
							 double( sp.holderRebuildNs - warm.holderRebuildNs ) * 1e-6 * per,
							 double( sp.holderObserverNs - warm.holderObserverNs ) * 1e-6 * per );
				const size_t n = tickTimes.size();
				std::printf( "tick distribution   p50 %.3f ms, p95 %.3f ms, p99 %.3f ms\n", tickTimes[( n * 50 - 1 ) / 100],
							 tickTimes[( n * 95 - 1 ) / 100], tickTimes[( n * 99 - 1 ) / 100] );
				std::printf( "recorded inputs: %.0f timed ticks, plan digest %016llx, simulation %016llx\n", runTicks,
							 (unsigned long long)server.Bench().planDigest, (unsigned long long)server.Sim().ComputeHash() );
			}
			std::printf( "%s", cb::FormatBench( server.Bench() ).c_str() );
			// (Sending is outside the tick's own time; the bench's sampling is left out of it.)
			const double sending = std::max( 0.0, runSend - server.Bench().sampleMs ) * per;
			std::printf( "server tick   %.2f ms on average of the %.1f a tick has: the tick %.2f (%.2f at most: mods %.2f, step %.2f [commands %.2f, "
						 "characters %.2f, physics %.2f, after %.2f], saving states %.2f), then sending %.2f\n",
						 runTickMs * per + sending, 1000.0 / double( options.config.tickRate ), runTickMs * per, runTickMax, runMods * per,
						 runStep * per, double( sp.commandsNs ) / steps / 1e6, double( sp.charactersNs ) / steps / 1e6,
						 double( sp.physicsNs ) / steps / 1e6, double( sp.afterNs ) / steps / 1e6, runSave * per, sending );
			std::printf( "              (the characters: slots %.2f, motions %.2f, movers and animation %.2f, written %.2f)\n", double( sp.slotsNs ) / steps / 1e6,
						 double( sp.motionsNs ) / steps / 1e6, double( sp.moverNs ) / steps / 1e6, double( sp.animNs ) / steps / 1e6 );
			std::printf( "              (%.1f s of game in %.1f s)\n", benchSeconds, std::chrono::duration<double>( Clock::now() - start ).count() );
			return 0;
		}
		double wait = server.TimeUntilNextTick( seconds() );
		if ( wait > 0.002 )
		{
			std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		}
		else if ( wait > 0.0 )
		{
			std::this_thread::yield();
		}
	}
}
