#include "game_server.h"

#include "bytes_patch.h"
#include "result_patch.h"

#include "kind_file.h"
#include "detmath.h"
#include "mover.h"

#include "capture.h"
#include "view_codec.h"
#include "fingerprint.h"
#include "sheet_parts.h"
#include "util.h"

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <fstream>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <random>

namespace cb
{

using namespace net;

GameServer::GameServer() = default;

GameServer::~GameServer()
{
	FinishStates( true );
	m_mods.clear(); // before the world their state lives in
	if ( m_modWorld )
	{
		ReleaseFlecsWorld( *m_modWorld );
	}
}

void GameServer::AddMod( std::unique_ptr<mods::ServerMod> mod )
{
	m_mods.push_back( std::move( mod ) );
}

bool GameServer::Start( const ServerOptions& options )
{
	m_results = {};
	m_resultFields.clear();
	m_resultCheckpoints = {};
	m_overflow = {};
	m_verifyResults = false;
	m_options = options;
	// Synthetic awards are only available during fixed-roster playback.
	if ( !options.fakeInputs )
	{
		m_options.modOptions.erase( "deathmatch.bench_bulk" );
		m_options.modOptions.erase( "deathmatch.bench_audit" );
	}
	m_options.stateEvery = std::clamp<uint32_t>( m_options.stateEvery, 1, 30 );

	mods::Declarations declarations;
	declarations.SetLookItems( options.lookItems );
	declarations.SetOptions( &m_options.modOptions );
	for ( const auto& mod : m_mods )
	{
		declarations.BeginMod( mod->Name() );
		mod->Declare( declarations );
		// What its look's sheets declare (M286): the same names again where the C++ declared them
		// (another type is a mistake), and the sheets' own.
		if ( options.lookSheets )
		{
			declarations.DeclareSheets( options.lookSheets( mod->Name() ) );
		}
	}
	for ( const std::string& error : declarations.Errors() )
	{
		Log( "mod error: %s", error.c_str() );
	}
	if ( declarations.Errors().empty() == false )
	{
		return false;
	}
	m_schema = declarations.Schema();
	m_schema.packages = options.packages;
	if ( LoadStarterPack() == false )
	{
		return false;
	}
	m_textChannels = declarations.TextChannels();
	m_chatCommands = declarations.ChatCommands();
	m_itemProperties = declarations.ItemProperties();
	m_itemLayers = declarations.ItemLayersByKind();
	// Item bodies authored in Godot (baked into the declaring mod's item) replace declared ones, and
	// so do the properties authored with them: what the scene says wins over what the code says.
	for ( size_t kind = 0; kind < m_schema.itemKinds.size() && options.loadItemShape; ++kind )
	{
		for ( const std::string& mod : declarations.ItemMods()[kind] )
		{
			ItemShape shape;
			std::string shapeError;
			std::map<std::string, float> authored;
			if ( options.loadItemShape( mod, m_schema.itemKinds[kind], shape, shapeError, authored ) )
			{
				m_schema.itemShapes[kind] = shape;
				for ( const auto& [name, value] : authored )
				{
					m_itemProperties[std::make_pair( int( kind ), name )] = value;
					Log( "item %s: %s = %g", m_schema.itemKinds[kind].c_str(), name.c_str(), double( value ) );
				}
				Log( "item %s: body from mod %s's item (%s, %.2f kg)", m_schema.itemKinds[kind].c_str(), mod.c_str(),
					 shape.kind == 1 ? "sphere" : "box", double( shape.mass ) );
				break;
			}
			if ( shapeError.empty() == false )
			{
				Log( "item %s: %s (mod %s); using the declared body", m_schema.itemKinds[kind].c_str(), shapeError.c_str(), mod.c_str() );
			}
		}
	}
	// The mods' kinds with abilities of their own (M325: an entity's sheet): each a motion set, named by
	// its kind.
	for ( const auto& mod : m_mods )
	{
		const std::string name = mod->Name();
		for ( const auto& [kindName, text] : options.lookKinds ? options.lookKinds( name ) : std::map<std::string, std::string>{} )
		{
			LevelKind kind;
			std::string error;
			const bool known = std::any_of( m_schema.motionSets.begin(), m_schema.motionSets.end(), [&]( const MotionSetInfo& s ) { return s.name == kindName; } );
			if ( ReadKind( text, kind, error ) && kind.motions && known == false && kindName.rfind( name + ".", 0 ) == 0 )
			{
				m_schema.motionSets.push_back( { name, kindName, "" } );
			}
		}
	}
	// The mods' motions, compiled here from their items' sheets and the parts of the scenes they name
	// (M294: sheet_parts.h): the text goes to everyone in the schema, and every simulation compiles it
	// against the same names.
	std::map<std::string, std::vector<std::pair<std::string, std::string>>> modSheets;
	for ( MotionSetInfo& set : m_schema.motionSets )
	{
		std::string setError, parts;
		sheet::OwnerParts owner;
		bool ok = options.loadMotions != nullptr && options.loadMotions( set.mod, set.name, parts, setError ) && sheet::ReadParts( parts, owner, setError );
		if ( ok )
		{
			if ( modSheets.count( set.mod ) == 0 )
			{
				modSheets[set.mod] = options.lookSheets ? options.lookSheets( set.mod ) : std::vector<std::pair<std::string, std::string>>{};
			}
			const auto& sheets = modSheets[set.mod];
			auto read = [&sheets]( const std::string& path, std::string& text ) {
				for ( const auto& [one, its] : sheets )
				{
					if ( one == path )
					{
						text = its;
						return true;
					}
				}
				return false;
			};
			auto list = [&sheets]() {
				sheet::Strings out;
				for ( const auto& one : sheets )
				{
					out.push_back( one.first );
				}
				return out;
			};
			ok = sheet::MotionsFromParts( owner, read, set.text, setError, list );
		}
		if ( ok == false )
		{
			set.text.clear();
			Log( "motions %s (mod %s) are not available%s%s; they do nothing", set.name.c_str(), set.mod.c_str(),
				 setError.empty() ? "" : ": ", setError.c_str() );
		}
	}
	{
		std::string warnings;
		m_motions = CompileMotions( m_schema, warnings );
		if ( warnings.empty() == false )
		{
			Log( "motions: %s", warnings.c_str() );
		}
		if ( m_motions )
		{
			Log( "motions: %zu", m_motions->list.size() );
			// (M296) A kind whose sheet has motions rules its own uses: they say what a use does and
			// when (on its use, or while it is used: the rifle, the guard), so the item mod says no
			// item.use for it; that is for items with no rules (until M296 a sheet wrote `param
			// item.ruled 1`, or its mod declared it).
			for ( size_t kind = 0; kind < m_schema.itemKinds.size(); ++kind )
			{
				const std::string set = m_schema.itemKinds[kind] + "/";
				const bool ruled = std::any_of( m_motions->list.begin(), m_motions->list.end(),
												[&set]( const Motion& m ) { return m.name.rfind( set, 0 ) == 0; } );
				if ( ruled && m_itemProperties.emplace( std::make_pair( int( kind ), std::string( "item.ruled" ) ), 1.0f ).second )
				{
					Log( "item %s: item.ruled = 1 (its sheet has motions)", m_schema.itemKinds[kind].c_str() );
				}
			}
		}
	}
	std::shared_ptr<const CharacterAsset> character = options.character ? options.character : BuiltInCharacter();
	m_schema.characters.front().name = character->name;
	// The characters the map places bodies of (a CbEntity naming a character): on the list like a mod's, each from
	// its own item (a character package: its name is its mod's), and that item announced to players.
	if ( options.mapPath.empty() == false )
	{
		LevelLayout placed;
		std::vector<uint8_t> bytes;
		std::string error;
		if ( LoadMapFile( options.mapPath, placed, bytes, error ) )
		{
			for ( const LevelBody& body : placed.bodies )
			{
				const bool known = std::any_of( m_schema.characters.begin(), m_schema.characters.end(),
												[&]( const CharacterInfo& c ) { return c.name == body.character; } );
				if ( known || m_schema.characters.size() >= kMaxCharacters )
				{
					continue;
				}
				CharacterInfo info;
				info.name = body.character;
				info.mod = body.character;
				m_schema.characters.push_back( info );
				ModPackage item;
				if ( options.characterPackage && options.characterPackage( body.character, item ) &&
					 std::none_of( m_schema.packages.begin(), m_schema.packages.end(), [&]( const ModPackage& i ) { return i.mod == item.mod; } ) )
				{
					m_schema.packages.push_back( item );
				}
			}
		}
	}
	// How players move: the server's options, then what its own character says about itself.
	for ( const auto& [param, value] : character->animations->Movement() )
	{
		m_options.config.move.values[param] = value;
	}
	// The characters: [0] the server's own, then those its mods declared, each read from its mod's
	// item (one that cannot be read is the built-in rig, so a body made it still stands).
	std::vector<std::shared_ptr<const CharacterAsset>> assets = { character };
	for ( size_t i = 1; i < m_schema.characters.size(); ++i )
	{
		CharacterInfo& info = m_schema.characters[i];
		std::string error, warnings;
		std::shared_ptr<const CharacterAsset> asset = options.loadCharacter ? options.loadCharacter( info.mod, info.name, error, warnings ) : nullptr;
		if ( asset == nullptr )
		{
			Log( "character %s (mod %s) is not available%s%s; its bodies are the built-in rig", info.name.c_str(), info.mod.c_str(),
				 error.empty() ? "" : ": ", error.c_str() );
			asset = BuiltInCharacter();
		}
		else if ( warnings.empty() == false )
		{
			Log( "character %s: %s", info.name.c_str(), warnings.c_str() );
		}
		for ( const auto& [param, value] : asset->animations->Movement() )
		{
			info.move.push_back( { uint8_t( param ), value } );
		}
		assets.push_back( asset );
	}
	for ( size_t i = 0; i < assets.size(); ++i )
	{
		CharacterInfo& info = m_schema.characters[i];
		info.graph = assets[i]->animations->GraphText();
		info.radius = assets[i]->animations->CapsuleRadius();
		info.halfHeight = assets[i]->animations->CapsuleHalfHeight();
		info.firstPerson = assets[i]->animations->FirstPerson();
		info.ragdoll = assets[i]->animations->Humanoid();
	}
	m_hits = std::make_unique<HitTester>( character );
	{
		std::string warnings;
		// The mods' animation packs, from their items: their graphs go to everyone in the schema.
		std::vector<std::shared_ptr<const anim::AnimSet>> packSets;
		for ( AnimPackInfo& pack : m_schema.animPacks )
		{
			std::shared_ptr<const anim::AnimSet> set;
			std::string packError;
			if ( options.loadAnimPack )
			{
				set = options.loadAnimPack( pack.mod, pack.name, packError, warnings );
			}
			if ( set == nullptr || set->GraphText().empty() )
			{
				Log( "animation pack %s (mod %s) is not available%s%s; its swaps do nothing", pack.name.c_str(), pack.mod.c_str(),
					 packError.empty() ? "" : ": ", packError.c_str() );
			}
			else
			{
				pack.graph = set->GraphText();
			}
			packSets.push_back( set );
		}
		m_animPacks = CompileAnimPacks( m_schema, warnings );
		// Each character's state machine, if it has one: the simulation runs it for its bodies, the hit
		// tests pose them by it, and it goes to every client in the schema; the packs fitted to its
		// skeleton.
		m_graphs.assign( assets.size(), nullptr );
		for ( size_t i = 0; i < assets.size(); ++i )
		{
			if ( i > 0 )
			{
				m_hits->AddCharacter( assets[i] );
			}
			const std::string& text = m_schema.characters[i].graph;
			if ( text.empty() )
			{
				continue;
			}
			std::string error;
			m_graphs[i] = CompileAnimGraph( text, m_schema, error, warnings );
			if ( m_graphs[i] == nullptr )
			{
				Log( "character %s: its state machine does not load: %s", assets[i]->name.c_str(), error.c_str() );
				if ( i == 0 )
				{
					return false;
				}
				continue;
			}
			m_hits->SetGraph( i, m_graphs[i], warnings );
			std::vector<std::shared_ptr<const anim::PackClips>> fitted;
			std::vector<uint8_t> fits;
			for ( size_t p = 0; p < m_animPacks.size(); ++p )
			{
				fitted.push_back( m_animPacks[p] && packSets[p] ? anim::FitPack( packSets[p], *m_animPacks[p], *assets[i]->animations, warnings )
															   : nullptr );
				// (A pack whose files are missing is said to fit: it does nothing anywhere.)
				fits.push_back( fitted.back() != nullptr || packSets[p] == nullptr ? 1 : 0 );
			}
			if ( std::find( fits.begin(), fits.end(), uint8_t( 0 ) ) != fits.end() )
			{
				m_schema.characters[i].packs = fits;
			}
			m_hits->SetPacks( i, m_animPacks, fitted );
		}
		if ( warnings.empty() == false )
		{
			Log( "character %s: %s", character->name.empty() ? "built-in" : character->name.c_str(), warnings.c_str() );
		}
	}
	// How much state the mods asked for: every simulation of the session is sized by it.
	m_options.config.fields = uint16_t( m_schema.FieldCount( BoardScope::Entity ) );
	m_options.config.globalFields = uint16_t( m_schema.FieldCount( BoardScope::Global ) );
	m_options.config.motions = uint16_t( m_motions ? m_motions->list.size() : 0 );
	// (The most any character has: its layers and the overlays after them, a pack's layer the
	// character does not have.)
	size_t layers = m_schema.layers.size();
	for ( const auto& graph : m_graphs )
	{
		layers = std::max( layers, graph ? LayerSlots( *graph ) : size_t( 0 ) );
	}
	m_options.config.layers = uint8_t( std::min( layers, size_t( kLayerLimit ) ) );
	// The hybrid's lag compensation for the motions' finds and probes, in the simulation (a
	// recording plays it again): as far back as the mods' casts (an input's seenBack is a byte).
	m_options.config.compensation =
		m_options.netModel == NetModel::Hybrid ? uint8_t( std::min<uint32_t>( m_options.LagCompensationTicks(), 255 ) ) : uint8_t( 0 );
	{
		// What that costs: every client keeps, hashes and rolls back as much.
		const SimConfig& c = m_options.config;
		Log( "state the mods asked for: %d fields an entity (%d bytes for one that has any), %d for the game, %d motions and %d layers (%zu bytes a player)",
			 int( c.fields ), int( c.fields ) * 4, int( c.globalFields ), int( c.motions ), int( c.layers ),
			 AnimStateBytes( c.layers ) + ( c.motions > 0 ? 8 + size_t( c.motions ) * sizeof( MotionSlot ) : 0 ) );
	}
	// Slots: how many the mods asked for, the hand the selected one's item is held in, and what
	// each kind says about itself (item properties, authored or declared).
	m_options.config.slots = uint8_t( declarations.SlotCount() );
	if ( m_options.config.slots > 0 )
	{
		auto hand = std::find( m_schema.sockets.begin(), m_schema.sockets.end(), "RightHand" );
		if ( hand == m_schema.sockets.end() )
		{
			m_schema.sockets.push_back( "RightHand" );
			hand = m_schema.sockets.end() - 1;
		}
		m_options.config.slotHand = uint8_t( hand - m_schema.sockets.begin() );
		for ( size_t kind = 0; kind < m_schema.itemShapes.size(); ++kind )
		{
			auto property = [&]( const char* name ) {
				auto found = m_itemProperties.find( std::make_pair( int( kind ), std::string( name ) ) );
				return found != m_itemProperties.end() ? int( found->second ) : 0;
			};
			int slot = property( "slot" );
			int holster = property( "holster" ); // a socket's place + 1 (Declarations::ItemProperty)
			m_schema.itemShapes[kind].slot = slot >= 1 && slot <= int( m_options.config.slots ) ? uint8_t( slot ) : uint8_t( 0 );
			m_schema.itemShapes[kind].holster = holster >= 1 && holster <= int( m_schema.sockets.size() ) ? uint8_t( holster - 1 ) : kNoSocket;
			// How it is used, and the event that says so: "<kind>.used", where a mod declared one.
			int use = property( "use" );
			m_schema.itemShapes[kind].use = use == kItemUsePress || use == kItemUseHold ? uint8_t( use ) : kItemUseInHand;
			m_schema.itemShapes[kind].hand = property( "hand" ) == kItemHandLeft ? kItemHandLeft : kItemHandSelected;
			// Its slot's key uses it (CbItem.slot_key_uses), for one used once a press or while held.
			m_schema.itemShapes[kind].slotKeyUses = property( "slot_key_uses" ) != 0 && m_schema.itemShapes[kind].use != kItemUseInHand ? 1 : 0;
			// Its own key, if its scene gives one (CbItem.use_key): an action's bit.
			auto useAction = declarations.ItemUseActions().find( int( kind ) );
			m_schema.itemShapes[kind].useAction = useAction != declarations.ItemUseActions().end() ? useAction->second : uint8_t( 255 );
			int usedEvent = m_schema.FindEvent( m_schema.itemKinds[kind] + ".used" );
			m_schema.itemShapes[kind].usedEvent = usedEvent >= 0 ? uint16_t( usedEvent ) : uint16_t( 0xFFFF );
		}
		Log( "slots: %d a player, the selected one's item in %s", int( m_options.config.slots ), hand->c_str() );
	}
	// Thrown fast: a bullet in the world (the item property "bullet", its CbItem's). Any kind, with
	// or without slots.
	for ( size_t kind = 0; kind < m_schema.itemShapes.size(); ++kind )
	{
		auto found = m_itemProperties.find( std::make_pair( int( kind ), std::string( "bullet" ) ) );
		m_schema.itemShapes[kind].bullet = found != m_itemProperties.end() && found->second != 0.0f ? 1 : 0;
		// How many a slot holds (the item property "stack": its CbItem's).
		auto stack = m_itemProperties.find( std::make_pair( int( kind ), std::string( "stack" ) ) );
		m_schema.itemShapes[kind].stack = stack != m_itemProperties.end() ? uint8_t( std::clamp( stack->second, 0.0f, 255.0f ) ) : 0;
	}
	// What says that a copy's time is up: "<kind>.expired", where a mod declares it (with or without
	// slots).
	for ( size_t kind = 0; kind < m_schema.itemShapes.size() && kind < m_schema.itemKinds.size(); ++kind )
	{
		int expired = m_schema.FindEvent( m_schema.itemKinds[kind] + ".expired" );
		m_schema.itemShapes[kind].expiredEvent = expired >= 0 ? uint16_t( expired ) : uint16_t( 0xFFFF );
		// What it breaks (its CbItem's break_speed, break_hole, break_through), and what says so:
		// "<kind>.smash", where a mod declares it.
		auto number = [&]( const char* name, float low, float high ) {
			auto found = m_itemProperties.find( std::make_pair( int( kind ), std::string( name ) ) );
			return found != m_itemProperties.end() ? std::clamp( found->second, low, high ) : 0.0f;
		};
		ItemShape& shape = m_schema.itemShapes[kind];
		shape.breakSpeed = number( "break_speed", 0.0f, 1000.0f );
		shape.breakHole = number( "break_hole", 0.0f, 20.0f );
		shape.breakThrough = number( "break_through", 0.0f, 1.0f );
		int smash = m_schema.FindEvent( m_schema.itemKinds[kind] + ".smash" );
		shape.breakEvent = smash >= 0 ? uint16_t( smash ) : uint16_t( 0xFFFF );
	}
	// What a new copy of each kind starts with in its own fields (declared by its scene).
	for ( const auto& [kind, defaults] : declarations.ItemFieldDefaults() )
	{
		if ( kind >= 0 && size_t( kind ) < m_schema.itemShapes.size() )
		{
			m_schema.itemShapes[size_t( kind )].fieldDefaults = defaults;
		}
	}
	// A field a state machine reads is shared (M255): every client runs the others' (M254).
	for ( BoardField& f : m_schema.fields )
	{
		if ( f.scope != BoardScope::Entity || f.shared )
		{
			continue;
		}
		auto reads = [&]( const std::shared_ptr<const AnimGraph>& g ) { return g != nullptr && g->Reads( AnimExpr::VarKind::EntityField, f.slot ); };
		f.shared = std::any_of( m_graphs.begin(), m_graphs.end(), reads ) || std::any_of( m_animPacks.begin(), m_animPacks.end(), reads );
	}
	// Retain the simulation copy when prediction or animation can read
	// this field. Motion text is checked conservatively, including comments.
	if ( m_options.netModel == NetModel::Hybrid )
	{
		for ( uint16_t slot : declarations.ResultFields() )
		{
			for ( const BoardField& f : m_schema.fields )
			{
				if ( f.scope != BoardScope::Entity || f.slot != slot )
				{
					continue;
				}
				auto reads = [&]( const auto& g ) { return g && g->Reads( AnimExpr::VarKind::EntityField, slot ); };
				auto mentions = [&]( const MotionSetInfo& set ) { return set.text.find( f.name ) != std::string::npos; };
				if ( std::any_of( m_graphs.begin(), m_graphs.end(), reads ) || std::any_of( m_animPacks.begin(), m_animPacks.end(), reads ) ||
					 std::any_of( m_schema.motionSets.begin(), m_schema.motionSets.end(), mentions ) )
				{
					Log( "retaining character state for %s (animation or motion dependency)", f.name.c_str() );
					continue;
				}
				m_resultFields.push_back( slot );
			}
		}
	}
	EncodeSchema( m_schema, m_schemaBytes );

	m_map = GetLevelLayout();
	const bool packaged = options.packagedMap.bytes.empty() == false;
	if ( packaged )
	{
		std::string error;
		if ( DeserializeMap( options.packagedMap.bytes.data(), options.packagedMap.bytes.size(), m_map, error ) == false )
		{
			Log( "cannot use map %s: %s", options.packagedMap.name.c_str(), error.c_str() );
			return false;
		}
		m_map.name = options.packagedMap.name;
	}
	else if ( options.mapPath.empty() == false )
	{
		std::string error;
		if ( LoadMapFile( options.mapPath, m_map, m_mapBytes, error ) == false )
		{
			Log( "cannot load map %s: %s", options.mapPath.c_str(), error.c_str() );
			return false;
		}
	}
	// The mods' templates (a chest) join the map's, unless it has one by that name: the map says.
	bool added = false;
	for ( const EntityTemplate& t : declarations.Templates() )
	{
		bool known = std::any_of( m_map.templates.begin(), m_map.templates.end(), [&]( const EntityTemplate& m ) { return m.name == t.name; } );
		if ( known == false )
		{
			m_map.templates.push_back( t );
			added = true;
		}
	}
	// And the mods' own kinds (a scene of a mod's look whose root is a CbEntity: props.crate): every
	// player gets them with the map and draws each as its scene; a sheet spawns one by its name.
	for ( const auto& mod : m_mods )
	{
		const std::string name = mod->Name();
		for ( const auto& [kindName, text] : options.lookKinds ? options.lookKinds( name ) : std::map<std::string, std::string>{} )
		{
			LevelKind kind;
			std::string error;
			if ( ReadKind( text, kind, error ) == false )
			{
				Log( "mod %s: kinds/%s.cfg: %s", name.c_str(), kindName.c_str(), error.c_str() );
			}
			else if ( kind.kind.name != kindName || kindName.rfind( name + ".", 0 ) != 0 )
			{
				Log( "mod %s: the kind %s is named after its mod and its file (%s.NAME, kinds/%s.NAME.cfg)", name.c_str(), kind.kind.name.c_str(),
					 name.c_str(), name.c_str() );
			}
			else if ( AddKind( m_map, kind ) == kNoTemplate )
			{
				Log( "mod %s: the map has a kind named %s already: the map's is used", name.c_str(), kindName.c_str() );
			}
			else
			{
				added = true;
			}
		}
	}
	if ( options.mapPath.empty() || added || packaged )
	{
		QuantizeLayout( m_map );
		SerializeMap( m_map, m_mapBytes );
		// What the server simulates is what every game reads, to the last bit: the map it sends, read
		// back (a number the file rounds and the layout did not would part them: a car's joints did).
		LevelLayout sent;
		std::string error;
		if ( DeserializeMap( m_mapBytes.data(), m_mapBytes.size(), sent, error ) )
		{
			m_map = std::move( sent );
		}
		else
		{
			Log( "the map with the mods' kinds cannot be read (%s): no game could either", error.c_str() );
			return false;
		}
	}
	m_mapHash = MapHash( m_mapBytes.data(), m_mapBytes.size() );
	EncodeMap( packaged );
	if ( m_mapMessage.size() > kMaxMessageBytes )
	{
		Log( "the map is %zu MB to send, and a message may be %zu: no game could join", m_mapMessage.size() >> 20, kMaxMessageBytes >> 20 );
		return false;
	}
	// A spawn naming a kind neither the map nor a running mod has spawns nothing: said, once.
	if ( m_motions )
	{
		for ( const Motion& m : m_motions->list )
		{
			std::vector<const std::vector<MotionEffect>*> lists = { &m.onEnd.effects };
			for ( const MotionStep& step : m.steps )
			{
				lists.push_back( &step.effects );
				for ( const MotionStep& repeat : step.repeats )
				{
					lists.push_back( &repeat.effects );
				}
			}
			for ( const std::vector<MotionEffect>* effects : lists )
			{
				for ( const MotionEffect& e : *effects )
				{
					const bool known = std::any_of( m_map.templates.begin(), m_map.templates.end(),
													[&]( const EntityTemplate& t ) { return Fnv32( t.name.c_str() ) == e.mapKind; } );
					if ( e.kind == MotionEffect::Kind::Spawn && e.mapKind != 0 && known == false )
					{
						Log( "motions %s: a spawn names a kind neither the map nor a running mod has: it spawns nothing", m.name.c_str() );
					}
				}
			}
		}
	}

	m_sim = std::make_unique<Simulation>( m_options.config, m_map );
	m_sim->SetPhysicsThreaded( m_options.physicsThreaded );
	// The characters' movers and animation on threads of their own (M258: the state threads may be
	// making the last state's updates meanwhile).
	m_simWorkers.Start( m_options.stateThreads );
	m_sim->SetParallelFor( [this]( size_t count, const std::function<void( size_t )>& fn ) {
		m_simWorkers.Run( count, [&]( size_t i, int ) { fn( i ); } );
	} );
	m_sim->SetCharacters( CharacterBodies() );
	m_sim->SetAnimPacks( m_animPacks );
	{
		std::vector<uint8_t> shared( m_options.config.fields, 0 );
		for ( const BoardField& f : m_schema.fields )
		{
			if ( f.scope == BoardScope::Entity && f.shared && f.slot < shared.size() )
			{
				shared[f.slot] = 1;
			}
		}
		m_sim->SetSharedFields( std::move( shared ) );
	}
	m_sim->SetEventsForEveryone( m_schema.eventsForEveryone );
	m_sim->SetMotions( m_motions );
	m_sim->SetItemShapes( m_schema.itemShapes );
	{
		// Where the server's own character can walk (mods find their way on it): what does not
		// move, as the simulation's physics has it.
		NavAgent agent;
		const CharacterInfo& own = m_schema.characters.front();
		agent.radius = own.radius;
		agent.height = mover::FeetBelowCenter( own.radius, own.halfHeight ) + own.halfHeight + own.radius;
		agent.maxSlope = m_options.config.move[MoveParam::MaxSlope];
		const auto started = std::chrono::steady_clock::now();
		std::string error;
		if ( m_nav.Build( *m_sim, agent, error ) )
		{
			Log( "navigation mesh: %zu polygons from %zu triangles, in %lld ms", m_nav.Polygons(), m_nav.Triangles(),
				 (long long)std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - started ).count() );
		}
		else
		{
			Log( "no navigation mesh: %s (FindPath finds nothing)", error.c_str() );
		}
	}
	m_modWorld = std::make_unique<flecs::world>( CreateFlecsWorld() );
	m_modRng = options.config.seed ^ 0x6D6F6473ull; // "mods"
	m_history.assign( kFrameHistory, InputFrame{} );
	for ( InputFrame& f : m_history )
	{
		f.tick = UINT32_MAX;
	}

	if ( m_transport.Listen( options.port, options.maxClients ) == false )
	{
		Log( "failed to listen on port %u", options.port );
		return false;
	}

	std::random_device rd;
	m_tokenState = ( uint64_t( rd() ) << 32 ) ^ rd() ^ uint64_t( std::chrono::steady_clock::now().time_since_epoch().count() );
	AddFakePlayers();
	if ( options.fakeInputs )
	{
		const auto& replay = *options.fakeInputs;
		const auto& frames = replay.Frames();
		if ( !m_bench.fakes || m_bench.fakes != options.fakePlayers || frames.empty() || replay.Truncated() ||
			 replay.Fingerprint() != BuildFingerprint() || replay.Config() != m_options.config || replay.MapBytes() != m_mapBytes ||
			 frames.front().events != m_pendingEvents ||
			 std::any_of( frames.begin() + 1, frames.end(), []( const InputFrame& f ) { return !f.events.empty(); } ) )
		{
			Log( "benchmark inputs need a matching build, config, map and fixed crowd joining on tick zero" );
			return false;
		}
	}

	if ( options.recordHashes )
	{
		m_hashes.push_back( m_sim->ComputeHash() );
	}

	if ( options.recordPath.empty() == false )
	{
		if ( m_replay.Open( options.recordPath, BuildFingerprint(), m_options.config, m_mapBytes, m_schemaBytes ) == false )
		{
			Log( "cannot write replay %s", options.recordPath.c_str() );
			return false;
		}
		m_replay.AddChecksum( 0, m_sim->ComputeHash() );
		Log( "recording to %s", options.recordPath.c_str() );
	}
	if ( options.recordViewPath.empty() == false )
	{
		uint32_t stride = options.recordViewRate > 0 ? std::max<uint32_t>( ( options.config.tickRate + options.recordViewRate / 2 ) / options.recordViewRate, 1 ) : 1;
		present::ViewPrecision precision = options.recordViewCompact ? present::ViewPrecision::Compact : present::ViewPrecision::Exact;
		if ( m_viewFile.Open( options.recordViewPath, stride, precision ) == false )
		{
			Log( "cannot write view file %s", options.recordViewPath.c_str() );
			return false;
		}
		Log( "recording the view to %s (%u frames a second, %s)", options.recordViewPath.c_str(), options.config.tickRate / stride,
			 options.recordViewCompact ? "compact" : "exact" );
	}

	Log( "listening on port %u, %u Hz, fingerprint %016llx, map %s (%u statics, %u props, hash %016llx), the %s network model",
		 options.port, options.config.tickRate, (unsigned long long)BuildFingerprint(),
		 packaged					  ? options.packagedMap.name.c_str()
		 : options.mapPath.empty() ? "built-in sandbox"
								   : options.mapPath.c_str(), unsigned( m_map.statics.size() ),
		 unsigned( m_map.props.size() ), (unsigned long long)m_mapHash, ToString( options.netModel ) );

	{
		// Only what differs from the engine's: most servers print nothing here.
		std::string moves;
		const MoveParams defaults;
		for ( int i = 0; i < kMoveParams; ++i )
		{
			if ( m_options.config.move.values[i] != defaults.values[i] )
			{
				char text[64];
				std::snprintf( text, sizeof( text ), "%s%s = %g", moves.empty() ? "" : ", ", MoveParamInfoOf( i ).name,
							   double( m_options.config.move.values[i] ) );
				moves += text;
			}
		}
		if ( moves.empty() == false )
		{
			Log( "movement: %s", moves.c_str() );
		}
	}

	if ( m_mods.empty() == false )
	{
		std::string names;
		for ( const auto& mod : m_mods )
		{
			names += names.empty() ? "" : ", ";
			names += mod->Name();
		}
		Log( "mods: %s (%zu fields, %zu events, %zu actions)", names.c_str(), m_schema.fields.size(), m_schema.events.size(),
			 m_schema.actions.size() );
		for ( const ModPackage& item : m_schema.packages )
		{
			Log( "clients need package %s %.12s", item.mod.c_str(), item.sha256.c_str() );
		}
		InputFrame none;
		none.tick = m_sim->Tick();
		mods::Context ctx( *m_sim, m_schema, none, m_lastInputs, *m_modWorld, m_modRng );
		ctx.SetOptions( &m_options.modOptions );
		ctx.SetItemProperties( &m_itemProperties );
		ctx.SetStarters( &m_starterPack, &m_starterGear );
		ctx.SetHitTester( m_hits.get() );
		ctx.SetNavMesh( &m_nav );
		ctx.SetBots( this );
		ctx.SetRows( &m_rows );
		for ( const auto& mod : m_mods )
		{
			mod->Start( ctx );
		}
		m_rows.changed.clear(); // (nobody is here yet: each is sent every list when welcomed)
	}
	return true;
}

std::vector<Simulation::CharacterBody> GameServer::CharacterBodies() const
{
	std::vector<Simulation::CharacterBody> bodies;
	for ( size_t i = 0; i < m_schema.characters.size(); ++i )
	{
		// As every client's simulation has them (Simulation::CharactersOf), with the graph compiled here.
		const CharacterInfo& info = m_schema.characters[i];
		Simulation::CharacterBody body;
		body.graph = i < m_graphs.size() ? m_graphs[i] : nullptr;
		body.radius = info.radius;
		body.halfHeight = info.halfHeight;
		body.move = info.move;
		body.firstPerson = info.firstPerson;
		body.ragdoll = info.ragdoll;
		body.packs = info.packs;
		bodies.push_back( std::move( body ) );
	}
	return bodies;
}

void GameServer::Log( const char* fmt, ... ) const
{
	if ( m_options.verbose == false )
	{
		return;
	}
	va_list args;
	va_start( args, fmt );
	std::printf( "[server %6u] ", m_sim ? m_sim->Tick() : 0 );
	std::vprintf( fmt, args );
	std::printf( "\n" );
	std::fflush( stdout );
	va_end( args );
}

int GameServer::ConnectedClients() const
{
	int n = 0;
	for ( const Client& c : m_clients )
	{
		n += ( c.used && c.connected ) ? 1 : 0;
	}
	return n;
}

bool GameServer::GetRecordedHash( uint32_t tick, uint64_t& hash ) const
{
	if ( tick >= m_hashes.size() )
	{
		return false;
	}
	hash = m_hashes[tick];
	return true;
}

GameServer::Client* GameServer::FindByPeer( PeerId peer )
{
	for ( Client& c : m_clients )
	{
		if ( c.used && c.connected && c.peer == peer )
		{
			return &c;
		}
	}
	return nullptr;
}

void GameServer::Reject( PeerId peer, const std::string& reason )
{
	Log( "rejecting peer %u: %s", peer, reason.c_str() );
	Encode( MsgReject{ reason }, m_buffer );
	m_transport.Send( peer, ChannelReliable, m_buffer, true );
	m_transport.Disconnect( peer );
}

double GameServer::TimeUntilNextTick( double now ) const
{
	if ( m_nextTickTime < 0.0 )
	{
		return 0.0;
	}
	return m_nextTickTime - now;
}

void GameServer::Update( double now )
{
	m_events.clear();
	m_transport.Poll( m_events );
	// A state's updates made meanwhile go now (M258). A client's coming or going, or anything but an
	// input, changes what they read: they are finished first.
	// In a recorded crowd benchmark, finish at the next state boundary even if
	// workers finish early. Otherwise wall-clock scheduling changes the fake acks.
	if ( !m_options.fakeInputs )
	{
		FinishStates( false );
	}
	for ( const NetEvent& ev : m_events )
	{
		ByteReader peek( ev.data.data(), ev.data.size() );
		const auto type = ev.type == NetEvent::Type::Received ? ReadType( peek ) : std::nullopt;
		if ( type.has_value() == false || *type != MsgType::Input )
		{
			FinishStates( true );
			break;
		}
	}
	for ( const NetEvent& ev : m_events )
	{
		HandleEvent( ev, now );
	}
	if ( m_bench.fakes > 0 )
	{
		FakeAcknowledgements( now );
	}

	// Players whose connection did not come back in time leave the world.
	for ( Client& c : m_clients )
	{
		if ( c.used && c.connected == false && c.bot == false && now - c.disconnectedAt > m_options.reconnectGraceSeconds )
		{
			FinishStates( true );
			if ( c.inWorld )
			{
				m_pendingEvents.push_back( { PlayerEventType::Leave, c.slot } );
			}
			Log( "slot %u left (reconnect grace expired)", c.slot );
			m_privates[c.slot] = Blackboard{}; // the next player in this slot starts with nothing
			c = Client{};
			m_namesDirty = true;
		}
	}

	const double dt = 1.0 / double( m_options.config.tickRate );
	if ( m_nextTickTime < 0.0 )
	{
		m_nextTickTime = now;
	}

	int ran = 0;
	while ( now >= m_nextTickTime && ran < 8 )
	{
		auto start = std::chrono::steady_clock::now();
		m_ticking = true;
		m_sampledInTick = 0.0;
		RunTick( now );
		m_ticking = false;
		// (Less the bench's sampling of a state's updates, sent in the tick when it waited for them.)
		double ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count() - m_sampledInTick;
		m_stats.ticks += 1;
		m_stats.tickMsTotal += ms;
		m_stats.tickMsMax = std::max( m_stats.tickMsMax, ms );
		m_nextTickTime += dt;
		++ran;
	}
	if ( ran > 0 )
	{
		// Once for all the ticks of this update, not once a tick: packets sent in one go leave in
		// one datagram, and are lost together. A frame's three packets have to be three datagrams.
		// The hybrid's frames go with its states (M256): one datagram every stateEvery ticks, each
		// frame in two of them; and on their own when no state has gone for longer than that.
		const auto sendFrom = std::chrono::steady_clock::now();
		const bool hybrid = m_options.netModel == NetModel::Hybrid;
		const bool stateMade = m_states.empty() == false && m_states.back().tick == m_sim->Tick();
		if ( hybrid == false || stateMade || m_sim->Tick() >= m_framesSentAt + 2 * std::max( m_options.stateEvery, 1u ) )
		{
			// (A state's updates are made meanwhile: its frames go with them, FinishStates.)
			if ( hybrid && stateMade && m_options.statesByDistance )
			{
				m_framesHeld = true;
				m_framesHeldAt = now;
			}
			else
			{
				SendFrames( now );
			}
			m_framesSentAt = m_sim->Tick();
		}
		m_bench.framesMs += BenchCounts() ? std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - sendFrom ).count() : 0.0;
		if ( m_options.netModel == NetModel::Hybrid )
		{
			m_sendingNow = true;
			SendStates();
			m_sendingNow = false;
		}
		if ( m_framesHeld && m_makingStates == false )
		{
			m_framesHeld = false;
			SendFrames( m_framesHeldAt ); // (none was made after all)
		}
		m_stats.sendMs += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - sendFrom ).count();
	}
	if ( now - m_nextTickTime > 0.25 )
	{
		Log( "running %.0f ms behind, skipping ahead", ( now - m_nextTickTime ) * 1000.0 );
		m_nextTickTime = now;
	}

	if ( m_namesDirty )
	{
		m_namesDirty = false;
		SendNames();
	}
	if ( m_bench.fakes > 0 && ran > 0 )
	{
		FakeSent();
	}

	m_transport.Flush();
	m_stats.bytesSent = m_transport.BytesSent();
	m_stats.bytesReceived = m_transport.BytesReceived();
}

void GameServer::HandleEvent( const NetEvent& ev, double now )
{
	switch ( ev.type )
	{
		case NetEvent::Type::Connected:
			Log( "peer %u connected", ev.peer );
			break;

		case NetEvent::Type::Disconnected:
			if ( Client* c = FindByPeer( ev.peer ) )
			{
				Log( "slot %u disconnected, holding for %.0f s", c->slot, m_options.reconnectGraceSeconds );
				c->connected = false;
				c->welcomed = false;
				c->peer = 0;
				c->disconnectedAt = now;
				c->lastInput = {};
			}
			break;

		case NetEvent::Type::Received:
		{
			ByteReader r( ev.data.data(), ev.data.size() );
			auto type = ReadType( r );
			if ( !type )
			{
				break;
			}

			Client* c = FindByPeer( ev.peer );
			if ( *type == MsgType::Hello )
			{
				MsgHello hello;
				if ( c == nullptr && Decode( r, hello ) )
				{
					HandleHello( ev.peer, hello, now );
				}
			}
			else if ( *type == MsgType::HaveMap && c != nullptr && c->hasMap == false )
			{
				MsgHaveMap msg;
				if ( Decode( r, msg ) && msg.hash == m_mapHash )
				{
					HasMap( *c, now );
				}
				else if ( r.Ok() && msg.hash == 0 && c->sentWholeMap == false && m_options.packagedMap.bytes.empty() == false )
				{
					// It has not got the map's package: the level itself (what it looks like it will lack).
					c->sentWholeMap = true;
					if ( m_wholeMap.empty() )
					{
						EncodeMap( false );
					}
					m_transport.Send( c->peer, ChannelReliable, m_wholeMap, true );
				}
			}
			else if ( *type == MsgType::Input && c != nullptr && c->welcomed )
			{
				MsgInput msg;
				if ( Decode( r, msg ) )
				{
					HandleInput( *c, msg, now );
				}
			}
			else if ( *type == MsgType::InfoRequest && c == nullptr )
			{
				// Someone asking what this server is (a menu, before joining): told, never welcomed.
				MsgInfo info;
				info.fingerprint = BuildFingerprint();
				info.map = m_map.name;
				info.maxPlayers = uint16_t( kMaxPlayers );
				for ( const Client& other : m_clients )
				{
					info.players += other.used ? 1 : 0;
				}
				info.packages = m_schema.packages;
				info.model = m_options.netModel;
				Encode( info, m_buffer );
				m_transport.Send( ev.peer, ChannelReliable, m_buffer, true );
				m_stats.infoRequests += 1;
			}
			else if ( *type == MsgType::Text && c != nullptr && c->welcomed )
			{
				MsgText msg;
				if ( Decode( r, msg ) )
				{
					HandleText( *c, msg );
				}
			}
			else if ( *type == MsgType::ResultRequest && c != nullptr && c->welcomed && !c->needsSnapshot )
			{
				MsgResultRequest msg;
				if ( Decode( r, msg ) )
				{
					m_stats.resultRequestBytes += ev.data.size();
					SendResultRepair( *c, msg, now );
				}
			}
			else if ( *type == MsgType::ResyncRequest && c != nullptr && c->welcomed )
			{
				MsgResyncRequest msg;
				if ( Decode( r, msg ) )
				{
					m_stats.resyncRequests += 1;
					if ( now - c->lastResyncAt >= m_options.resyncCooldownSeconds )
					{
						Log( "slot %u reported a desync at tick %u, resending state", c->slot, msg.tick );
						c->needsSnapshot = true;
					}
				}
			}
			break;
		}
	}
}

void GameServer::HandleHello( PeerId peer, const MsgHello& hello, double now )
{
	if ( hello.version != kProtocolVersion )
	{
		Reject( peer, "protocol version mismatch" );
		return;
	}
	if ( hello.fingerprint != BuildFingerprint() )
	{
		Reject( peer, "simulation build mismatch (client and server were built differently)" );
		return;
	}

	Client* target = nullptr;
	if ( hello.reconnectToken != 0 )
	{
		for ( Client& c : m_clients )
		{
			if ( c.used && c.token == hello.reconnectToken )
			{
				target = &c;
				break;
			}
		}
		if ( target != nullptr )
		{
			if ( target->connected )
			{
				// The old connection is stale (the client noticed before we did).
				m_transport.DropHard( target->peer );
			}
			Log( "slot %u reconnected (peer %u)", target->slot, peer );
			m_stats.reconnects += 1;
		}
	}

	if ( target == nullptr )
	{
		for ( Client& c : m_clients )
		{
			if ( c.used == false )
			{
				target = &c;
				break;
			}
		}
		if ( target == nullptr )
		{
			Reject( peer, "server full" );
			return;
		}

		PlayerSlot slot = PlayerSlot( target - m_clients.data() );
		*target = Client{};
		m_privates[slot] = Blackboard{};
		target->used = true;
		target->slot = slot;
		target->token = NextRandom( m_tokenState ) | 1;
		m_stats.joins += 1;
		target->name = UniqueName( SanitizeName( hello.name, slot ), *target );
		Log( "peer %u joins as slot %u (%s)", peer, slot, target->name.c_str() );
		m_namesDirty = true;
	}

	target->connected = true;
	target->peer = peer;
	target->welcomed = false;
	target->needsSnapshot = true;
	target->lastInput = {};
	target->lastResyncAt = now;
	for ( auto& s : target->inputs )
	{
		s.tick = UINT32_MAX;
	}
	target->hasMap = false;
	target->sentWholeMap = false;
	if ( hello.mapHash == m_mapHash )
	{
		HasMap( *target, now );
	}
	else
	{
		m_transport.Send( peer, ChannelReliable, m_mapMessage, true );
	}
}

// The game has the level: its player comes into the world (nobody stands there while a big one is on its
// way), and the world goes to it.
void GameServer::HasMap( Client& client, double now )
{
	client.hasMap = true;
	client.lastResyncAt = now;
	if ( client.inWorld == false )
	{
		client.inWorld = true;
		m_pendingEvents.push_back( { PlayerEventType::Join, client.slot } );
	}
}

void GameServer::HandleInput( Client& client, const MsgInput& msg, double now )
{
	uint32_t current = m_sim->Tick();
	// Its packets that did not come (M261): the gap in their numbers. (An older one after a newer is
	// dropped on the way, in order; a copy has the same number.)
	if ( client.fake == false )
	{
		const uint8_t gap = uint8_t( msg.sequence - client.inputSequence );
		if ( client.inputSeen == false || gap == 0 || gap > 128 )
		{
			client.inputPacketsCame += client.inputSeen && gap == 0 ? 0u : 1u;
		}
		else
		{
			client.inputPacketsCame += 1;
			client.inputPacketsLost += gap - 1u;
		}
		if ( client.inputSeen == false || ( gap != 0 && gap <= 128 ) )
		{
			client.inputSequence = msg.sequence;
		}
		client.inputSeen = true;
		if ( now - client.inputLossToldAt >= 2.0 )
		{
			// Told every two seconds, smoothed over the last few counts.
			const uint32_t all = client.inputPacketsCame + client.inputPacketsLost;
			if ( all > 0 )
			{
				const double lost = 1000.0 * double( client.inputPacketsLost ) / double( all );
				client.inputLoss = client.inputLossToldAt == 0.0 ? lost : client.inputLoss * 0.5 + lost * 0.5;
			}
			client.inputPacketsCame = client.inputPacketsLost = 0;
			client.inputLossToldAt = now;
			MsgInputLoss told;
			told.perMille = uint16_t( std::clamp( std::lround( client.inputLoss ), 0l, 1000l ) );
			Encode( told, m_buffer );
			m_transport.Send( client.peer, ChannelReliable, m_buffer, false );
		}
	}
	if ( m_options.netModel == NetModel::Hybrid )
	{
		// The newest state it has, if it is one still kept (packets come out of order: only forward).
		if ( msg.stateAck != 0 && ( client.stateAck == kNoStateBase || msg.stateAck > client.stateAck ) &&
			 msg.stateAck <= client.stateSent && KeptState( msg.stateAck ) != nullptr )
		{
			client.stateAck = msg.stateAck;
			if ( m_makingStates )
			{
				m_heldAcks.push_back( { size_t( &client - m_clients.data() ), msg.stateAck } ); // (FinishStates)
			}
			else
			{
				StateAcknowledged( client, msg.stateAck );
			}
		}
	}
	{
		// Acknowledgements only move forward (input packets can arrive out of order).
		uint32_t acked = std::max( client.ackTick, std::min( msg.ackTick, current ) );
		if ( acked > client.ackTick && acked - 1 < client.sentThrough )
		{
			// How long an answer takes: from sending the newest frame it now has to hearing so.
			double took = now - client.frameSentAt[( acked - 1 ) % kFrameHistory];
			if ( took >= 0.0 && took < 5.0 )
			{
				client.roundTripSpread += ( std::fabs( took - client.roundTrip ) - client.roundTripSpread ) * 0.1;
				client.roundTrip += ( took - client.roundTrip ) * 0.1;
				client.roundTrips += 1;
			}
		}
		client.ackTick = acked;
	}
	uint32_t count = uint32_t( msg.inputs.size() );
	uint32_t first = msg.newestTick + 1 - count;
	const uint32_t seenLimit = SeenBackLimit( client );
	for ( uint32_t i = 0; i < count; ++i )
	{
		uint32_t tick = first + i;
		if ( tick < current || tick >= current + kInputBuffer )
		{
			continue;
		}
		PlayerInput in = SanitizeInput( msg.inputs[i] );
		const bool capped = in.seenBack > seenLimit;
		in.seenBack = uint8_t( std::min<uint32_t>( in.seenBack, seenLimit ) );
		client.inputs[tick % kInputBuffer] = { tick, in, capped };
	}
}

// How far back a client's input may say it saw the others (PlayerInput::seenBack: lag
// compensation), at most: what its game shows at the round trip this server measures (M265).
// Before, any client could say the whole lagCompensationMs every time. A hybrid game runs about
// half a round trip and its jitter ahead of the server, and shows the others half a round trip
// behind, its physics' buffer further (GameClient::Update: about two states' worth and twice the
// jitter) and up to a state before that: the round trip and four times its spread, two states,
// and a margin for what the round trip does not show (its own lead margin; a lost state, which
// leaves the others where the one before put them a little longer). Measured over the network
// tests (M265): with a margin of 150 ms only a link losing 3% each way said more, in under 1% of
// its inputs; those are judged as the limit says, a little nearer the present than it saw. Until
// a few answers are measured, the whole window. Not in the inputs model: nothing there looks back.
uint32_t GameServer::SeenBackLimit( const Client& client ) const
{
	const uint32_t window = m_options.netModel == NetModel::Hybrid ? m_options.LagCompensationTicks() : 0;
	if ( client.roundTrips < kRoundTripsToLimit )
	{
		return window;
	}
	const double seconds = client.roundTrip + 4.0 * client.roundTripSpread + kSeenBackMargin;
	const double ticks = std::ceil( seconds * double( m_options.config.tickRate ) ) + 2.0 * double( m_options.stateEvery );
	return uint32_t( std::min( ticks, double( window ) ) );
}

uint32_t GameServer::SeenBackLimitOf( PlayerSlot slot ) const
{
	for ( const Client& c : m_clients )
	{
		if ( c.used && c.slot == slot )
		{
			return SeenBackLimit( c );
		}
	}
	return 0;
}

uint64_t GameServer::SeenCappedOf( PlayerSlot slot ) const
{
	for ( const Client& c : m_clients )
	{
		if ( c.used && c.slot == slot )
		{
			return c.seenCapped;
		}
	}
	return 0;
}

void GameServer::SendResultRepair( Client& client, const MsgResultRequest& request, double now )
{
	const uint32_t checkpoint = request.checkpoint;
	// Only answer for a checkpoint sent on this welcome. A client cannot
	// choose the values, request another player's view or force a world reset.
	if ( checkpoint <= client.framesFrom || checkpoint > client.sentThrough ||
		 checkpoint <= client.lastResultCheckpoint || now - client.lastResultRepairAt < 1.0 )
	{
		return;
	}
	const InputFrame* frame = HistoryFrame( checkpoint - 1 );
	if ( !frame || !frame->resultDigest )
	{
		return;
	}
	client.lastResultCheckpoint = checkpoint;
	client.lastResultRepairAt = now;
	if ( m_options.selectiveRepair && request.hints.count )
	{
		const auto& saved = m_resultCheckpoints[( checkpoint / m_options.config.tickRate ) % m_resultCheckpoints.size()];
		MsgResultPatch patch;
		if ( saved.tick == checkpoint && MakeResultPatch( request, saved.view, patch ) )
		{
			Encode( patch, m_buffer );
			m_transport.Send( client.peer, ChannelReliable, m_buffer, true );
			++m_stats.resultPatchesSent;
			m_stats.resultPatchBytes += m_buffer.size();
			return;
		}
	}
	const uint32_t tick = m_sim->Tick();
	Encode( MsgResultBaseline{ checkpoint, tick, m_results.Digest( tick ), m_results.Rows() }, m_buffer );
	m_transport.Send( client.peer, ChannelReliable, m_buffer, true );
	++m_stats.resultBaselinesSent;
	m_stats.resultBaselineBytes += m_buffer.size();
}

void GameServer::SendSnapshots()
{
	bool built = false;
	for ( Client& c : m_clients )
	{
		if ( c.used == false || c.connected == false || c.needsSnapshot == false || ( c.hasMap == false && c.fake == false ) )
		{
			continue;
		}
		if ( c.fake )
		{
			// (A fake player that fell behind starts over, from what it would have been welcomed with.)
			c.needsSnapshot = false;
			c.ackTick = m_sim->Tick();
			c.framesFrom = c.ackTick;
			c.sentThrough = c.ackTick;
			c.stateAck = kNoStateBase;
			c.stateSent = 0;
			c.known.clear();
			c.sent.clear();
			c.acks.clear();
			m_bench.resyncs += 1;
			continue;
		}

		if ( built == false )
		{
			m_sim->SavePortable( m_image, { m_resultFields, &m_results } );
			built = true;
		}

		MsgWelcome welcome;
		welcome.fingerprint = BuildFingerprint();
		welcome.config = m_options.config;
		welcome.slot = c.slot;
		welcome.reconnectToken = c.token;
		welcome.snapshotTick = m_sim->Tick();
		welcome.results = m_results.Rows();
		welcome.selectiveRepair = m_options.selectiveRepair;
		welcome.baseInputs = m_lastInputs;
		welcome.mapHash = m_mapHash;
		welcome.image = m_image;
		welcome.schema = m_schemaBytes;
		welcome.model = m_options.netModel;
		welcome.stateEvery = uint8_t( m_options.stateEvery );
		Encode( welcome, m_buffer );
		m_transport.Send( c.peer, ChannelReliable, m_buffer, true );

		c.needsSnapshot = false;
		c.welcomed = true;
		SendNames( c.peer );
		SendPrivates( c );
		SendRows( c.peer );
		// The welcome carries the inputs of snapshotTick - 1, so frames start at snapshotTick.
		c.ackTick = m_sim->Tick();
		c.framesFrom = c.ackTick;
		c.sentThrough = c.ackTick;
		c.stateAck = kNoStateBase;
		c.stateSent = 0;
		c.known.clear();
		c.sent.clear();
		m_stats.snapshotsSent += 1;
	}
}

bool GameServer::LoadStarterPack()
{
	m_starterPack.clear();
	std::string text = m_options.starterPackText;
	std::string from = "(its text)";
	if ( text.empty() )
	{
		std::vector<std::filesystem::path> places;
		for ( const std::string& dir : m_options.starterPackDirs )
		{
			places.push_back( dir );
		}
		places.push_back( std::filesystem::current_path() / "starter_packs" );
#if defined( CB_STARTER_PACKS_SOURCE_DIR )
		places.push_back( CB_STARTER_PACKS_SOURCE_DIR );
#endif
		for ( const std::filesystem::path& place : places )
		{
			const std::filesystem::path file = place / ( m_options.starterPack + ".cfg" );
			std::error_code ec;
			if ( from == "(its text)" && std::filesystem::exists( file, ec ) )
			{
				std::ifstream in( file, std::ios::binary );
				text.assign( std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() );
				from = file.generic_string();
			}
		}
		if ( from == "(its text)" )
		{
			if ( m_options.starterPack == "default" || m_options.starterPack.empty() )
			{
				Log( "starter pack: none (no starter_packs/default.cfg): lives start with nothing" );
				return true;
			}
			Log( "starter pack %s: no starter_packs/%s.cfg next to cb_server, in the working folder or the checkout", m_options.starterPack.c_str(),
				 m_options.starterPack.c_str() );
			return false;
		}
	}
	// One item kind a line; # starts a comment. A kind no mod here declares is left out (a pack may
	// name the items of mods this server does not run).
	std::istringstream lines( text );
	std::string line, missing;
	int left = 0;
	while ( std::getline( lines, line ) )
	{
		line = line.substr( 0, line.find( '#' ) );
		std::istringstream words( line );
		std::string kind;
		if ( !( words >> kind ) )
		{
			continue;
		}
		const int index = m_schema.FindItemKind( kind );
		if ( index < 0 )
		{
			left += 1;
			missing += ( missing.empty() ? "" : ", " ) + kind;
			continue;
		}
		m_starterPack.push_back( uint16_t( index ) );
	}
	Log( "starter pack %s (%s): %zu items%s%s%s", m_options.starterPack.c_str(), from.c_str(), m_starterPack.size(), left > 0 ? "; not on this server: " : "",
		 missing.c_str(), "" );
	return true;
}

void GameServer::RunTick( double now )
{
	uint32_t tick = m_sim->Tick();

	InputFrame frame;
	frame.tick = tick;
	frame.events.swap( m_pendingEvents );
	for ( const PlayerEvent& e : frame.events )
	{
		if ( e.type == PlayerEventType::Join && e.slot < kMaxPlayers )
		{
			m_starterGear[e.slot].clear(); // (someone new in the slot: its own gear, none yet)
		}
	}

	for ( Client& c : m_clients )
	{
		if ( c.used == false || c.inWorld == false )
		{
			continue;
		}
		if ( c.bot )
		{
			c.lastInput = c.botInput;
			frame.inputs[c.slot] = c.lastInput;
			continue;
		}
		if ( c.fake )
		{
			if ( m_options.fakeInputs )
			{
				c.lastInput = m_options.fakeInputs->Frames().at( tick ).inputs[c.slot];
				frame.inputs[c.slot] = c.lastInput;
				continue;
			}
			const auto from = std::chrono::steady_clock::now();
			c.lastInput = FakeInput( c );
			frame.inputs[c.slot] = c.lastInput;
			m_bench.fakeInputMs += BenchCounts() ? std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - from ).count() : 0.0;
			continue;
		}

		if ( c.connected && c.welcomed )
		{
			m_stats.inputTicks += 1;
			const Client::Slot& s = c.inputs[tick % kInputBuffer];
			if ( s.tick == tick )
			{
				c.lastInput = s.input;
				m_stats.seenCapped += s.seenCapped ? 1 : 0;
				c.seenCapped += s.seenCapped ? 1 : 0;
			}
			else
			{
				m_stats.lateInputs += 1;
			}
		}
		else
		{
			c.lastInput = {};
		}
		frame.inputs[c.slot] = c.lastInput;
	}

	m_overflow.Begin( frame );
	const bool overflowing = m_overflow.Pending() != 0;
	const auto modsFrom = std::chrono::steady_clock::now();
	RunMods( frame );
	m_stats.modsMs += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - modsFrom ).count();
	// The bodies the map places, on the first tick (as commands, so every simulation has them, a
	// joining one from the snapshot). After the mods' and by the same rule (Context::Add): until
	// M252's review they went past a full frame, simulated here and cut from the frame sent (a
	// server's fake players all join on the first tick and fill it).
	for ( const LevelBody& body : m_map.bodies )
	{
		if ( m_mapBodiesPlaced )
		{
			break;
		}
		SimCommand c;
		c.type = CommandType::SpawnBody;
		for ( size_t i = 0; i < m_schema.characters.size(); ++i )
		{
			c.index = m_schema.characters[i].name == body.character ? uint16_t( i ) : c.index;
		}
		c.a = { body.feet.x, body.feet.y, body.feet.z };
		c.value = int32_t( detmath::RadiansToYaw( body.yaw ) );
		m_overflow.Add( frame, &c );
	}
	m_mapBodiesPlaced = true;
	if ( !overflowing && m_overflow.Pending() )
	{
		Log( "tick %u: the commands are more than a frame holds (%zu): %zu wait for the next tick", tick, kMaxCommandsPerFrame, m_overflow.Pending() );
	}

	// Joining / reconnecting / desynced clients get the state before this tick.
	for ( Client& c : m_clients )
	{
		if ( c.used && c.connected && c.needsSnapshot )
		{
			c.lastResyncAt = now;
		}
	}
	if ( std::any_of( m_clients.begin(), m_clients.end(), []( const Client& c ) { return c.used && c.connected && c.needsSnapshot; } ) )
	{
		FinishStates( true ); // (a snapshot's client starts over)
	}
	SendSnapshots();

	const auto stepFrom = std::chrono::steady_clock::now();
	m_sim->KeepStepEvents( true ); // (the mods read them: RecentEvents)
	m_sim->SendEventsWithCharacters( m_options.netModel == NetModel::Hybrid && m_options.statesByDistance ); // (whole states have none)
	m_sim->Step( frame );
	m_stats.stepMs += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - stepFrom ).count();
	RecordPast();

	m_lastInputs = frame.inputs;
	CommitResults( frame );
	m_replay.AddFrame( frame );
	RecordView( frame );
	// Live only. One shared digest per simulated second even with no writes.
	// Keep checking after the last row leaves so a stale nonempty view heals.
	m_verifyResults |= !frame.results.empty();
	if ( m_verifyResults && m_sim->Tick() % m_options.config.tickRate == 0 )
	{
		frame.resultDigest = m_results.Digest( m_sim->Tick() );
		if ( m_options.selectiveRepair )
		{
			const uint32_t tick = m_sim->Tick();
			auto& saved = m_resultCheckpoints[( tick / m_options.config.tickRate ) % m_resultCheckpoints.size()];
			saved.tick = tick;
			saved.view = m_results;
		}
	}
	if ( m_options.netModel == NetModel::Hybrid )
	{
		// What its clients' physics is given for the tick: the physics events and pushers' places
		// it made (the replay has the frame as played: it makes them again).
		frame.physics = m_sim->PhysicsMade().physics;
		frame.pushers = m_sim->PhysicsMade().pushers;
		LeaveOutSkipped( frame, m_sim->FollowerSkipped() );
		// The events at characters (M257): not in the frames (the commands that said them are left
		// out), each sent with its character to those it is sent to, for a while.
		const bool sending = m_options.statesByDistance && ConnectedClients() > 0;
		for ( const Simulation::StepEvent& s : m_sim->StepEvents() )
		{
			if ( s.character != 0 && sending && m_makingStates )
			{
				m_heldEvents.push_back( { s.character, { s.record, s.command, m_eventSerial++ } } ); // (FinishStates)
			}
			else if ( s.character != 0 && sending )
			{
				m_characterEvents[s.character].push_back( { s.record, s.command, m_eventSerial++ } );
			}
		}
	}
	if ( m_bench.fakes > 0 )
	{
		CountFrame( frame );
	}
	m_history[tick % kFrameHistory] = std::move( frame );

	uint32_t stateTick = tick + 1;
	uint64_t hash = 0;
	bool haveHash = false;
	if ( m_options.recordHashes )
	{
		hash = m_sim->ComputeHash();
		haveHash = true;
		m_hashes.push_back( hash );
	}

	if ( m_replay.IsOpen() && m_options.replayChecksumInterval > 0 && stateTick % m_options.replayChecksumInterval == 0 )
	{
		if ( haveHash == false )
		{
			hash = m_sim->ComputeHash();
			haveHash = true;
		}
		m_replay.AddChecksum( stateTick, hash );
		if ( stateTick % ( 10 * m_options.replayChecksumInterval ) == 0 )
		{
			m_replay.Flush();
		}
	}

	// The hybrid: the physics checksum, every few ticks; the characters' state, every few ticks (as
	// they are now, compact: what clients are sent), kept for the clients' acknowledgements.
	if ( m_options.netModel == NetModel::Hybrid )
	{
		m_physicsSums.resize( kFrameHistory );
		m_physicsSums[tick % kFrameHistory] =
			m_options.checksumInterval > 0 && stateTick % m_options.checksumInterval == 0 ? m_sim->PhysicsHash() : 0;
	}
	if ( m_options.netModel == NetModel::Hybrid && stateTick % m_options.stateEvery == 0 && ConnectedClients() > 0 )
	{
		FinishStates( true ); // (the last one's updates read the states kept)
		auto start = std::chrono::steady_clock::now();
		auto part = start;
		auto spentOn = [&]( double& ms ) {
			const auto now = std::chrono::steady_clock::now();
			ms += BenchCounts() ? std::chrono::duration<double, std::milli>( now - part ).count() : 0.0;
			part = now;
		};
		StateFrame state;
		state.tick = stateTick;
		state.inputs = m_lastInputs;
		m_sim->SaveState( state.state, true, 0, { m_resultFields, &m_results } );
		m_states.push_back( std::move( state ) );
		spentOn( m_bench.saveStateMs );
		KeptLayout kept;
		if ( net::ReadLayout( m_states.back().state, kept.layout ) )
		{
			// Where everything is (by NetId, as the state has them): what a client is near.
			kept.placed.resize( kept.layout.entities.size() );
			kept.hidden.assign( kept.layout.entities.size(), 0 );
			for ( size_t i = 0; i < kept.layout.entities.size(); ++i )
			{
				const uint32_t netId = kept.layout.entities[i].netId;
				const flecs::entity e = m_sim->FindEntity( netId );
				const cb::HeldItem* held = e.is_valid() ? e.try_get<cb::HeldItem>() : nullptr;
				const uint32_t holder = held != nullptr ? held->holder : 0;
				const Transform* at = m_sim->EntityTransform( holder != 0 ? holder : netId );
				kept.placed[i] = { at != nullptr ? at->position : b3Vec3{}, holder };
				// (A character's: a container's are seen by whoever opens it.)
				const flecs::entity by = holder != 0 ? m_sim->FindEntity( holder ) : flecs::entity();
				kept.hidden[i] = held != nullptr && held->stowed != 0 && held->socket == kNoSocket && by.is_valid() && by.has<Character>() ? 1 : 0;
			}
			kept.head.resize( kept.layout.entities.size() );
			for ( size_t i = 0; i < kept.layout.entities.size(); ++i )
			{
				const net::StateSpan* holder = kept.placed[i].holder != 0 ? kept.layout.Find( kept.placed[i].holder ) : nullptr;
				kept.head[i] = holder != nullptr ? uint32_t( holder - kept.layout.entities.data() ) : uint32_t( i );
			}
			KeepGroups( kept );
			spentOn( m_bench.saveLayoutMs );
			KeepPuppets( kept );
		}
		spentOn( m_bench.savePuppetsMs );
		KeepEvents( kept, stateTick );
		spentOn( m_bench.saveEventsMs );
		m_layouts.push_back( std::move( kept ) );
		KeepRecordVersions( m_layouts.back(), stateTick );
		spentOn( m_bench.saveVersionsMs );
		while ( m_states.size() > kStateHistory )
		{
			m_states.pop_front();
			m_layouts.pop_front();
		}
		const double ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count();
		m_stats.stateMsTotal += ms;
		m_stats.saveMs += ms;
	}

	if ( m_options.checksumInterval > 0 && stateTick % m_options.checksumInterval == 0 && m_options.netModel == NetModel::Inputs )
	{
		if ( haveHash == false )
		{
			hash = m_sim->ComputeHash();
		}
		Encode( MsgChecksum{ stateTick, hash }, m_buffer );
		for ( const Client& c : m_clients )
		{
			if ( c.used && c.connected && c.welcomed )
			{
				Deliver( c, m_buffer, true, &CrowdBench::other );
			}
		}
	}

	if ( m_tickObserver )
	{
		m_tickObserver();
	}
}

// Keep independent absolute values on the server for baselines and checks.
// On the wire retain membership, possession and unrelated fields. Operations
// consume the previous values of their targets, even on a body change.
static bool PrepareOperations( InputFrame& frame, IntegerResults& previous, const IntegerResults& authority, const ModSchema& schema )
{
	if ( frame.operations.size() > kMaxIntegerOperations )
	{
		return false;
	}
	std::vector<IntegerResult> bindings;
	for ( auto row : frame.results )
	{
		const auto* old = previous.Find( row.Id() );
		if ( old && old->generation == row.generation && !row.Removed() )
		{
			const bool targeted = std::any_of( frame.operations.begin(), frame.operations.end(), [&]( const auto& op ) {
				return op.field == row.field && ( ( op.kind == IntegerOperation::ResetPlayers || op.kind == IntegerOperation::AddPlayers )
					? row.player != kNoPlayer : op.player == row.player );
			} );
			if ( targeted )
			{
				if ( old->body == row.body )
				{
					continue;
				}
				row.value = old->value;
			}
		}
		bindings.push_back( row );
	}
	if ( !previous.Apply( bindings, schema, frame.operations ) || previous.Rows() != authority.Rows() )
	{
		return false;
	}
	frame.results.swap( bindings );
	return true;
}

// Resolve possession and departures after stepping. Coalesce absolute writes.
void GameServer::CommitResults( InputFrame& frame )
{
	if ( frame.results.empty() && frame.operations.empty() && m_results.Rows().empty() )
	{
		return;
	}
	std::map<uint32_t, IntegerResult> changes;
	for ( auto row : m_results.Rows() )
	{
		if ( row.player != kNoPlayer && row.body != m_sim->PlayerNetId( row.player ) )
		{
			row.body = m_sim->PlayerNetId( row.player );
			if ( !row.body )
			{
				row.value = 0;
			}
			changes[row.Id()] = row;
		}
	}
	for ( auto row : frame.results )
	{
		if ( row.player != kNoPlayer )
		{
			row.body = m_sim->PlayerNetId( row.player );
			if ( !row.body )
			{
				continue;
			}
		}
		changes[row.Id()] = row;
	}
	frame.results.clear();
	for ( const auto& [id, row] : changes )
	{
		const auto* old = m_results.Find( id );
		if ( !old || *old != row )
		{
			frame.results.push_back( row );
		}
	}
	IntegerResults previous;
	if ( !frame.operations.empty() )
	{
		previous = m_results;
	}
	if ( !m_results.Apply( frame.results, m_schema ) )
	{
		Log( "invalid public integer results at tick %u", frame.tick );
		frame.results.clear();
		frame.operations.clear();
	}
	else if ( !frame.operations.empty() && !PrepareOperations( frame, previous, m_results, m_schema ) )
	{
		// The absolute changes are still intact. Never deliver both encodings.
		++m_stats.operationFallbacks;
		frame.operations.clear();
	}
}

// The mods see this tick's inputs and the world before it, and add their commands to the frame.
void GameServer::RunMods( InputFrame& frame )
{
	if ( m_mods.empty() )
	{
		return;
	}
	mods::Context ctx( *m_sim, m_schema, frame, m_lastInputs, *m_modWorld, m_modRng );
	ctx.SetOptions( &m_options.modOptions );
	ctx.SetItemProperties( &m_itemProperties );
	ctx.SetStarters( &m_starterPack, &m_starterGear );
	ctx.SetLayers( &m_layerWishes, &m_itemLayers );
	ctx.SetPrivates( &m_privates, &m_privatesChanged );
	ctx.SetHitTester( m_hits.get() );
	ctx.SetNavMesh( &m_nav );
	ctx.SetBots( this );
	ctx.SetOverflow( &m_overflow );
	ctx.SetTexts( &m_typed, &m_said );
	ctx.SetChatCommands( &m_chatCommandsTyped );
	ctx.SetRows( &m_rows );
	// Each player's view of the others, as its input says it saw them (this tick's mods see the
	// world as of Tick(): a view `seenBack` ticks before, kept by RecordPast), no further back
	// than lagCompensationTicks, nor than its round trip explains (HandleInput: SeenBackLimit).
	m_seenBy.fill( nullptr );
	if ( m_options.netModel == NetModel::Hybrid && m_past.empty() == false )
	{
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			const uint32_t back = std::min<uint32_t>( frame.inputs[slot].seenBack, m_options.LagCompensationTicks() );
			const uint32_t at = m_sim->Tick() - std::min( back, m_sim->Tick() );
			for ( const PastPoses& p : m_past )
			{
				m_seenBy[size_t( slot )] = back > 0 && p.tick == at ? &p : m_seenBy[size_t( slot )];
			}
		}
	}
	ctx.SetPast( &m_seenBy );
	const bool timing = BenchCounts();
	if ( timing && m_bench.modNames.size() != m_mods.size() )
	{
		m_bench.modNames.clear();
		for ( const auto& mod : m_mods )
		{
			m_bench.modNames.push_back( mod->Name() );
		}
		m_bench.modMs.assign( m_mods.size(), 0.0 );
	}
	for ( size_t m = 0; m < m_mods.size(); ++m )
	{
		const auto from = std::chrono::steady_clock::now();
		m_mods[m]->Tick( ctx );
		if ( timing )
		{
			m_bench.modMs[m] += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - from ).count();
		}
	}
	m_typed.clear();
	m_chatCommandsTyped.clear();
	SendSaid();
	SendRows();
	// What a mod told one player goes to that player, and to nobody else.
	for ( const Client& c : m_clients )
	{
		if ( c.used && m_privatesChanged[c.slot] )
		{
			SendPrivates( c );
		}
	}
	m_privatesChanged.fill( false );
	// Layers: what mods asked for, then what held items bring.
	ctx.ResolveLayers();
	// Whatever the mods produced, clients must be able to apply exactly the same list.
	frame.commands.erase( std::remove_if( frame.commands.begin(), frame.commands.end(),
										  []( const SimCommand& c ) { return IsSendableCommand( c ) == false; } ),
						  frame.commands.end() );
}

void GameServer::HandleText( const Client& c, const MsgText& text )
{
	// Only into a channel a mod declared, and not more than a few a tick from one player (what is
	// too many for a chat is its mod's to say).
	if ( std::find( m_textChannels.begin(), m_textChannels.end(), text.channel ) == m_textChannels.end() )
	{
		return;
	}
	std::string words = SanitizeText( text.text, kMaxText );
	size_t mine = size_t( std::count_if( m_typed.begin(), m_typed.end(), [&]( const mods::TypedText& t ) { return t.slot == c.slot; } ) +
						  std::count_if( m_chatCommandsTyped.begin(), m_chatCommandsTyped.end(),
										 [&]( const mods::ChatCommandTyped& t ) { return t.slot == c.slot; } ) +
						  std::count_if( m_said.begin(), m_said.end(), [&]( const mods::SaidText& t ) { return t.to == c.slot; } ) );
	if ( words.empty() || mine >= 4 )
	{
		return;
	}
	if ( words[0] == '/' )
	{
		// A command: never said. One no mod has is answered with those there are.
		const size_t space = std::min( words.find( ' ' ), words.size() );
		std::string name = words.substr( 1, space - 1 );
		std::transform( name.begin(), name.end(), name.begin(), []( char l ) { return l >= 'A' && l <= 'Z' ? char( l - 'A' + 'a' ) : l; } );
		const size_t from = words.find_first_not_of( ' ', space );
		if ( std::find( m_chatCommands.begin(), m_chatCommands.end(), name ) != m_chatCommands.end() )
		{
			m_chatCommandsTyped.push_back( { c.slot, text.channel, name, from == std::string::npos ? std::string() : words.substr( from ) } );
			return;
		}
		std::string there;
		for ( const std::string& one : m_chatCommands )
		{
			there += ( there.empty() ? " There is: /" : ", /" ) + one;
		}
		m_said.push_back( { text.channel, SanitizeText( ( name.empty() ? "A / starts a command." : "No command /" + name + " here." ) + there, kMaxText ),
							kNoPlayer, c.slot } );
		return;
	}
	m_typed.push_back( { c.slot, text.channel, std::move( words ) } );
}

void GameServer::SendSaid()
{
	for ( const mods::SaidText& said : m_said )
	{
		MsgText msg;
		msg.channel = said.channel;
		msg.from = said.from;
		msg.text = said.text;
		Encode( msg, m_buffer );
		for ( const Client& c : m_clients )
		{
			if ( c.used && c.connected && c.welcomed && ( said.to == kNoPlayer || said.to == c.slot ) )
			{
				Deliver( c, m_buffer, true, &CrowdBench::other );
			}
		}
	}
	m_said.clear();
}

int GameServer::AddBot( const std::string& name )
{
	for ( Client& c : m_clients )
	{
		if ( c.used )
		{
			continue;
		}
		const PlayerSlot slot = PlayerSlot( &c - m_clients.data() );
		c = Client{};
		m_privates[slot] = Blackboard{};
		c.used = true;
		c.bot = true;
		c.slot = slot;
		c.inWorld = true;
		c.name = UniqueName( SanitizeName( name, slot ), c );
		m_pendingEvents.push_back( { PlayerEventType::Join, slot } );
		m_namesDirty = true;
		Log( "a bot joins as slot %u (%s)", slot, c.name.c_str() );
		return int( slot );
	}
	return -1;
}

void GameServer::RemoveBot( PlayerSlot slot )
{
	if ( IsBot( slot ) == false )
	{
		return;
	}
	Client& c = m_clients[slot];
	Log( "the bot in slot %u leaves (%s)", slot, c.name.c_str() );
	m_pendingEvents.push_back( { PlayerEventType::Leave, slot } );
	m_privates[slot] = Blackboard{};
	c = Client{};
	m_namesDirty = true;
}

bool GameServer::IsBot( PlayerSlot slot ) const
{
	return slot < m_clients.size() && m_clients[slot].used && m_clients[slot].bot;
}

void GameServer::BotInput( PlayerSlot slot, const PlayerInput& input )
{
	if ( IsBot( slot ) )
	{
		m_clients[slot].botInput = input;
	}
}

std::string GameServer::UniqueName( const std::string& wanted, const Client& self ) const
{
	auto taken = [&]( const std::string& name ) {
		for ( const Client& c : m_clients )
		{
			if ( &c != &self && c.used && c.name == name )
			{
				return true;
			}
		}
		return false;
	};
	if ( taken( wanted ) == false )
	{
		return wanted;
	}
	for ( int n = 2;; ++n )
	{
		std::string suffix = " (" + std::to_string( n ) + ")";
		std::string candidate = wanted.substr( 0, kMaxPlayerName - suffix.size() ) + suffix;
		if ( taken( candidate ) == false )
		{
			return candidate;
		}
	}
}

void GameServer::SendPrivates( const Client& c )
{
	if ( c.connected == false || c.welcomed == false )
	{
		return;
	}
	MsgPrivateFields msg;
	msg.values = m_privates[c.slot];
	Encode( msg, m_buffer );
	Deliver( c, m_buffer, true, &CrowdBench::other );
}

// The level as it is sent: the whole of it, or a mod's by its package and what this one has besides.
void GameServer::EncodeMap( bool byPackage )
{
	MsgMap sent;
	sent.hash = m_mapHash;
	if ( byPackage )
	{
		sent.package = m_options.packagedMap.package;
		sent.packagedMap = m_options.packagedMap.map;
		sent.map = MakePatch( m_options.packagedMap.bytes, m_mapBytes );
	}
	else
	{
		sent.map = m_mapBytes;
	}
	Encode( sent, byPackage ? m_mapMessage : m_options.packagedMap.bytes.empty() ? m_mapMessage : m_wholeMap );
}

bool GameServer::ReplaceItem( const ModPackage& item )
{
	bool known = false;
	for ( ModPackage& mine : m_schema.packages )
	{
		if ( mine.mod == item.mod )
		{
			mine.sha256 = item.sha256;
			known = true;
		}
	}
	if ( known == false )
	{
		return false;
	}
	if ( m_options.packagedMap.bytes.empty() == false && m_options.packagedMap.package.mod == item.mod )
	{
		m_options.packagedMap.package = item; // (the same level: another is no look alone)
		EncodeMap( true );
	}
	// (Whoever joins from now on gets it in the welcome's schema.)
	EncodeSchema( m_schema, m_schemaBytes );
	MsgPackages msg;
	msg.packages = m_schema.packages;
	Encode( msg, m_itemsBuffer );
	for ( const Client& c : m_clients )
	{
		if ( c.used && c.connected && c.welcomed )
		{
			Deliver( c, m_itemsBuffer, true, &CrowdBench::other );
		}
	}
	return true;
}

void GameServer::SendRows( PeerId only )
{
	for ( const auto& [list, rows] : m_rows.lists )
	{
		if ( only == 0 && m_rows.changed.count( list ) == 0 )
		{
			continue;
		}
		MsgRows msg;
		msg.list = list;
		msg.rows = rows;
		Encode( msg, m_buffer );
		for ( const Client& c : m_clients )
		{
			if ( c.used && c.connected && c.welcomed && ( only == 0 || c.peer == only ) )
			{
				Deliver( c, m_buffer, true, &CrowdBench::other );
			}
		}
	}
	if ( only == 0 )
	{
		m_rows.changed.clear();
	}
}

void GameServer::SendNames( PeerId only )
{
	// To one just welcomed, every name; to everyone after a change, the slots whose name changed
	// since the last such message ("" for one left), so a join costs a name, not the list (M255: at
	// 1023 players every join sent every player ~13 KB).
	MsgPlayerNames msg;
	msg.whole = only != 0;
	if ( m_sentNames.size() != m_clients.size() )
	{
		m_sentNames.assign( m_clients.size(), std::string() );
	}
	for ( size_t i = 0; i < m_clients.size(); ++i )
	{
		const Client& c = m_clients[i];
		const std::string now = c.used ? c.name : std::string();
		if ( msg.whole )
		{
			if ( c.used )
			{
				msg.names.push_back( { c.slot, c.name } );
			}
		}
		else if ( now != m_sentNames[i] )
		{
			msg.names.push_back( { PlayerSlot( i ), now } );
			m_sentNames[i] = now;
		}
	}
	if ( msg.whole == false && msg.names.empty() )
	{
		return;
	}
	Encode( msg, m_buffer );
	for ( const Client& c : m_clients )
	{
		if ( c.used && c.connected && c.welcomed && ( only == 0 || c.peer == only ) )
		{
			Deliver( c, m_buffer, true, &CrowdBench::other );
		}
	}
}

void GameServer::RecordView( const InputFrame& frame )
{
	if ( m_viewFile.IsOpen() == false )
	{
		return;
	}
	present::ViewFrame& v = m_viewFrame;
	v.state = "playing";
	v.rate = 1.0f;
	if ( v.schemaGeneration == 0 )
	{
		// The session: fixed for as long as the server runs.
		v.mapHash = m_mapHash;
		v.mapName = m_map.name;
		for ( const EntityTemplate& t : m_map.templates )
		{
			v.templateNames.push_back( t.name );
			v.templateVisuals.push_back( t.visual );
		}
		v.schema = m_schema;
		v.schemaGeneration = 1;
	}
	std::array<std::string, kMaxPlayers> names;
	for ( const Client& c : m_clients )
	{
		if ( c.used )
		{
			names[c.slot] = c.name;
		}
	}
	if ( v.namesGeneration == 0 || names != v.names )
	{
		v.names = names;
		v.namesGeneration += 1;
	}
	// The lists the mods published (M292): a viewer of the file lists them as a player's screen does.
	if ( v.rows != m_rows.lists )
	{
		v.rows = m_rows.lists;
		v.rowsGeneration += 1;
	}
	present::CaptureFrame( *m_sim, v.frame, &m_results );
	v.frame.resetGeneration = 1;
	v.frame.hasInputs = true;
	v.frame.inputs = frame.inputs;
	v.hasWorld = true;
	v.stats.clear();
	v.stats.push_back( { "tick", int64_t( v.frame.tick ) } );
	m_viewFile.Add( v );
	if ( v.frame.tick % 600 == 0 )
	{
		m_viewFile.Flush();
	}
}

void GameServer::LeaveOutSkipped( InputFrame& frame, const std::vector<uint8_t>& skipped )
{
	// The players' joins and leaves: a hybrid client's characters come in states.
	frame.events.clear();
	if ( skipped.size() != frame.commands.size() )
	{
		return;
	}
	// The commands it skips; a physics event after one of them goes after the last kept before it
	// (what was left out does nothing there, so it is the same point of the step).
	std::vector<uint16_t> keptThrough( frame.commands.size() + 1, 0 ); // after = k + 1: how many kept of 0..k
	size_t kept = 0;
	for ( size_t k = 0; k < frame.commands.size(); ++k )
	{
		if ( skipped[k] == 0 )
		{
			frame.commands[kept++] = frame.commands[k];
		}
		keptThrough[k + 1] = uint16_t( kept );
	}
	m_stats.commandsLeftOut += frame.commands.size() - kept;
	frame.commands.resize( kept );
	for ( PhysicsEvent& e : frame.physics )
	{
		if ( e.phase == 0 && e.after < keptThrough.size() )
		{
			e.after = keptThrough[e.after];
		}
	}
}

const InputFrame* GameServer::HistoryFrame( uint32_t tick ) const
{
	const InputFrame& f = m_history[tick % kFrameHistory];
	return f.tick == tick ? &f : nullptr;
}

// Every client gets all frames from its acknowledgement up to the newest, unreliably, every tick.
// Clients that acknowledge the same tick share one encoded batch.
void GameServer::SendFrames( double now )
{
	uint32_t newest = m_sim->Tick() - 1;
	struct Encoded
	{
		uint32_t ack;
		bool pusherBase, pusherBefore;
		size_t frames;
		std::vector<uint8_t> bytes;
	};
	std::vector<Encoded> cache;
	std::vector<const InputFrame*> frames;

	for ( Client& c : m_clients )
	{
		if ( c.used == false || c.connected == false || c.welcomed == false || c.ackTick > newest )
		{
			continue;
		}

		if ( newest - c.ackTick >= kFrameHistory - 1 )
		{
			// Too far behind to catch up with frames; send the state instead.
			if ( c.needsSnapshot == false )
			{
				Log( "slot %u is %u ticks behind, resending state", c.slot, newest - c.ackTick );
				m_stats.ackTooOld += 1;
				c.needsSnapshot = true;
				c.lastResyncAt = now;
			}
			continue;
		}

		// Where this packet starts. Usually where the packet two before it began its new frames:
		// each frame is in three packets, so two lost in a row cost nothing. Counted in packets,
		// and one packet an update: a server that steps several ticks in one update (a hitch) sends
		// them in one packet. (M138 counted ticks and sent a packet a tick: those packets left in
		// one datagram and were lost together, and a client waited for the resend below far more
		// often than three losses in a row would have it.) From the oldest unacknowledged frame when
		// that has been out for longer than an answer takes: it, or what followed it, was lost.
		uint32_t first = c.ackTick;
		bool waited = c.ackTick < c.sentThrough && now - c.frameSentAt[c.ackTick % kFrameHistory] > std::max( 0.06, c.roundTrip * 1.5 + 0.03 );
		if ( waited == false && c.sentThrough > c.ackTick )
		{
			// (The hybrid's in two packets, M256: they go every stateEvery ticks, so a frame waits
			// longer for its third, and the physics' buffer covers a lost one.)
			const uint32_t before = m_options.netModel == NetModel::Hybrid ? c.sentBefore[0] : c.sentBefore[1];
			first = std::max( c.ackTick, std::min( before, c.sentThrough ) );
		}
		c.sentBefore[1] = c.sentBefore[0];
		c.sentBefore[0] = c.sentThrough;
		if ( waited )
		{
			m_stats.framesResent += newest + 1 - first;
		}
		for ( uint32_t t = first; t <= newest; ++t )
		{
			// (When it went out: the first time, or again from the start after a wait.)
			if ( t >= c.sentThrough || waited )
			{
				c.frameSentAt[t % kFrameHistory] = now;
			}
		}
		c.sentThrough = std::max( c.sentThrough, newest + 1 );

		// (The hybrid's pushers against the frame before, when the client has that one: not the first
		// after its snapshot. M256: every packet sent each place whole before.)
		const bool pusherBase = m_options.netModel == NetModel::Hybrid && first > c.framesFrom && HistoryFrame( first - 1 ) != nullptr;
		// (And the frame before that one, which its moves are predicted from.)
		const bool pusherBefore = pusherBase && first - 1 > c.framesFrom && HistoryFrame( first - 2 ) != nullptr;
		Encoded* hit = nullptr;
		for ( Encoded& e : cache )
		{
			if ( e.ack == first && e.pusherBase == pusherBase && e.pusherBefore == pusherBefore )
			{
				hit = &e;
				break;
			}
		}
		if ( hit == nullptr )
		{
			frames.clear();
			for ( uint32_t t = first; t <= newest && frames.size() < kMaxBatchFrames; ++t )
			{
				frames.push_back( HistoryFrame( t ) );
			}
			InputArray base{};
			if ( first > 0 )
			{
				base = HistoryFrame( first - 1 ) ? HistoryFrame( first - 1 )->inputs : m_lastInputs;
			}
			cache.push_back( { first, pusherBase, pusherBefore, frames.size(), {} } );
			hit = &cache.back();
			if ( m_options.netModel == NetModel::Hybrid )
			{
				// (Without the inputs: the clients simulate no one else's character. With the physics
				// checksums.)
				std::vector<uint64_t> sums( frames.size(), 0 );
				for ( size_t i = 0; i < frames.size(); ++i )
				{
					sums[i] = frames[i] != nullptr && m_physicsSums.size() == kFrameHistory ? m_physicsSums[frames[i]->tick % kFrameHistory] : 0;
				}
				EncodeFrameBatch( base, frames.data(), frames.size(), hit->bytes, false, sums.data(),
								  pusherBase ? &HistoryFrame( first - 1 )->pushers : nullptr,
								  pusherBefore ? &HistoryFrame( first - 2 )->pushers : nullptr );
			}
			else
			{
				EncodeFrameBatch( base, frames.data(), frames.size(), hit->bytes );
			}
		}
		// Out of order is fine, dropped for being overtaken is not: a packet holds frames the next
		// one may not (it starts later), and the client keeps one it cannot use yet.
		Deliver( c, hit->bytes, false, &CrowdBench::frames );
		m_stats.batchesSent += 1;
		m_stats.framesSent += hit->frames;
	}
}

const StateFrame* GameServer::KeptState( uint32_t tick ) const
{
	for ( const StateFrame& s : m_states )
	{
		if ( s.tick == tick )
		{
			return &s;
		}
	}
	return nullptr;
}

void GameServer::RecordPast()
{
	// The hybrid: where every character is and how it stands, after the step (as of Tick(): the
	// state of this tick is what clients are sent, and stand the others as).
	if ( m_options.netModel != NetModel::Hybrid || m_options.LagCompensationTicks() == 0 )
	{
		m_past.clear();
		return;
	}
	PastPoses now;
	if ( m_past.size() > m_options.LagCompensationTicks() + 1 )
	{
		now = std::move( m_past.front() ); // (its buffer, again)
		m_past.pop_front();
	}
	now.tick = m_sim->Tick();
	now.poses.clear();
	for ( const Simulation::EntityRef& r : m_sim->Entities() )
	{
		const flecs::entity e( m_sim->World(), r.entity );
		const Character* c = e.try_get<Character>();
		const Transform* t = c != nullptr ? m_sim->EntityTransform( r.netId ) : nullptr;
		AnimStateCopy anim = t != nullptr ? m_sim->EntityAnimState( r.netId ) : AnimStateCopy{};
		if ( anim != nullptr )
		{
			now.poses.push_back( { r.netId, *t, *anim, c->dead != 0 } );
		}
	}
	m_past.push_back( std::move( now ) );
}

const GameServer::KeptLayout* GameServer::KeptLayoutOf( uint32_t tick ) const
{
	// (Kept in tick order: found by halving.)
	size_t lo = 0, hi = m_states.size();
	while ( lo < hi )
	{
		const size_t mid = ( lo + hi ) / 2;
		if ( m_states[mid].tick < tick )
		{
			lo = mid + 1;
		}
		else
		{
			hi = mid;
		}
	}
	return lo < m_states.size() && m_states[lo].tick == tick && lo < m_layouts.size() ? &m_layouts[lo] : nullptr;
}

void GameServer::KeepGroups( KeptLayout& kept )
{
	// Each group by what its members name as their head (a character, or one standing alone; what
	// holds what is held by it heads a group of its own), in the state's order, each its members in
	// that order.
	const size_t n = kept.layout.entities.size();
	std::vector<uint32_t> groupAt( n, UINT32_MAX );
	for ( size_t i = 0; i < n; ++i )
	{
		groupAt[kept.head[i]] = 0;
	}
	kept.heads.clear();
	for ( size_t i = 0; i < n; ++i )
	{
		if ( groupAt[i] != UINT32_MAX )
		{
			groupAt[i] = uint32_t( kept.heads.size() );
			kept.heads.push_back( uint32_t( i ) );
		}
	}
	kept.groupOf.resize( n );
	kept.memberAt.assign( kept.heads.size() + 1, 0 );
	for ( size_t i = 0; i < n; ++i )
	{
		kept.groupOf[i] = groupAt[kept.head[i]];
		kept.memberAt[kept.groupOf[i] + 1] += 1;
	}
	for ( size_t g = 0; g < kept.heads.size(); ++g )
	{
		kept.memberAt[g + 1] += kept.memberAt[g];
	}
	kept.members.resize( n );
	std::vector<uint32_t> next( kept.memberAt.begin(), kept.memberAt.end() - 1 );
	for ( size_t i = 0; i < n; ++i )
	{
		kept.members[next[kept.groupOf[i]]++] = uint32_t( i );
	}
}

void GameServer::KeepRecordVersions( const KeptLayout& kept, uint32_t tick )
{
	for ( size_t i = 0; i < kept.layout.entities.size() && i < kept.viewRecordHash.size(); ++i )
	{
		const uint64_t hash = kept.viewRecordHash[i];
		if ( hash == 0 )
		{
			continue;
		}
		const net::StateSpan& s = kept.layout.entities[i];
		RecordVersions& versions = m_recordVersions[s.netId];
		versions.seenAt = tick;
		const size_t ring = versions.ring.size();
		if ( versions.ring[( versions.next + ring - 1 ) % ring].hash == hash )
		{
			continue; // (the newest already)
		}
		RecordVersion& v = versions.ring[versions.next];
		versions.next = uint32_t( ( versions.next + 1 ) % ring );
		v.hash = hash;
		v.view.assign( s.view, s.view + s.viewSize );
		v.span = {};
		v.span.netId = s.netId;
		v.span.record = v.view.data();
		v.span.recordSize = s.viewSize;
		v.span.view = v.view.data();
		v.span.viewSize = s.viewSize;
		v.span.bodiesSize = s.bodiesSize;
		v.span.hash = s.hash;
	}
	// (Those no state has had for longer than any client waits: gone.)
	if ( tick - m_recordVersionsSwept >= 256 )
	{
		m_recordVersionsSwept = tick;
		for ( auto it = m_recordVersions.begin(); it != m_recordVersions.end(); )
		{
			it = tick - it->second.seenAt > 256 ? m_recordVersions.erase( it ) : std::next( it );
		}
	}
}

namespace
{
// How long an event at a character is still sent with it, in ticks (M257): one sent later than
// that would say something long over (a far one, updated now and then, says only its newest).
constexpr uint32_t kEventWindow = 30;
} // namespace

void GameServer::KeepEvents( KeptLayout& kept, uint32_t tick )
{
	// (Those no update would send any more: gone.)
	const uint32_t every = std::max( m_options.stateEvery, 1u );
	kept.newestEvent.assign( kept.layout.entities.size(), 0 );
	for ( auto it = m_characterEvents.begin(); it != m_characterEvents.end(); )
	{
		std::vector<KeptEvent>& list = it->second;
		list.erase( std::remove_if( list.begin(), list.end(), [&]( const KeptEvent& e ) { return e.record.tick + kEventWindow < tick; } ), list.end() );
		if ( list.empty() )
		{
			it = m_characterEvents.erase( it );
			continue;
		}
		// Its newest; one since the state before is something it did (its update matters more).
		if ( const net::StateSpan* s = kept.layout.Find( it->first ) )
		{
			// Workers may still be planning when the next step changes the ECS.
			// Resolve targets here, after joining the previous state. A retained
			// event's target may have left since the last state was saved.
			for ( KeptEvent& e : list )
			{
				e.sendToOwner = e.command || m_sim->AboutAnotherCharacter( e.record );
			}
			const size_t i = size_t( s - kept.layout.entities.data() );
			kept.newestEvent[i] = list.back().record.tick + 1;
			if ( i < kept.changed.size() && list.back().record.tick + every >= tick )
			{
				kept.changed[i] = 1;
			}
		}
		++it;
	}
}

const net::StateSpan* GameServer::RecordVersionOf( uint32_t netId, uint64_t hash ) const
{
	const auto it = m_recordVersions.find( netId );
	if ( it == m_recordVersions.end() || hash == 0 )
	{
		return nullptr;
	}
	for ( const RecordVersion& v : it->second.ring )
	{
		if ( v.hash == hash )
		{
			return &v.span;
		}
	}
	return nullptr;
}

void GameServer::KeepPuppets( KeptLayout& kept )
{
	const size_t n = kept.layout.entities.size();
	kept.puppetGroup.assign( n, 0 );
	kept.puppets.clear();
	kept.viewBytes.clear();
	kept.fullHash.assign( n, 0 );
	kept.viewHash.assign( n, 0 );
	kept.viewRecordHash.assign( n, 0 );
	// Every character a client may draw as a puppet, its slot's last input saying how it looks (on
	// the state threads, M258: the simulation is only read).
	std::vector<int32_t> puppetAt( n, -1 );
	std::vector<Puppet> made( n );
	std::vector<uint8_t> isPuppet( n, 0 );
	const size_t slicesOf = m_stateWorkers.Threads() > 0 ? size_t( m_stateWorkers.Threads() ) * 4 : 1;
	m_sim->IndexItems(); // (who holds what, made here: the threads below read it, M260)
	m_stateWorkers.Run( slicesOf, [&]( size_t slice, int ) {
		for ( size_t i = n * slice / slicesOf; i < n * ( slice + 1 ) / slicesOf; ++i )
		{
			const uint32_t netId = kept.layout.entities[i].netId;
			const flecs::entity e = m_sim->FindEntity( netId );
			if ( m_sim->IsPuppet( e ) == false )
			{
				continue;
			}
			const PlayerSlot slot = e.get<Character>().slot;
			const PlayerInput* input = slot < kMaxPlayers && m_sim->PlayerNetId( slot ) == netId ? &m_lastInputs[slot] : nullptr;
			isPuppet[i] = m_sim->PuppetOf( netId, input, made[i] ) ? 1 : 0;
		}
	} );
	for ( size_t i = 0; i < n; ++i )
	{
		if ( isPuppet[i] != 0 )
		{
			puppetAt[i] = int32_t( kept.puppets.size() );
			kept.puppets.push_back( made[i] );
			kept.puppetGroup[i] = 1;
		}
	}
	// And what each holds (its group's).
	for ( size_t i = 0; i < n; ++i )
	{
		if ( kept.placed[i].holder != 0 && kept.head[i] != i && kept.puppetGroup[kept.head[i]] == 1 )
		{
			kept.puppetGroup[i] = 2;
		}
	}
	// Where each view goes (M258: made on the state threads, with the rest below, a slice each).
	std::vector<size_t> viewAt( n, SIZE_MAX );
	size_t viewBytes = 0;
	for ( size_t i = 0; i < n; ++i )
	{
		if ( kept.puppetGroup[i] != 0 )
		{
			viewAt[i] = viewBytes;
			viewBytes += kept.layout.entities[i].recordSize;
		}
	}
	kept.viewBytes.resize( viewBytes );
	m_sim->PrepareViews();
	// What a client is sent of each, hashed: its record (or view), its bodies, its puppet. (The
	// server's own, to tell records apart: eight bytes at a time, M258; the simulation's HashBytes,
	// a byte at a time, took most of a state's keeping at 1023 players.)
	auto hashOf = []( uint64_t h, const void* data, size_t size ) {
		const auto* p = static_cast<const uint8_t*>( data );
		size_t at = 0;
		for ( ; at + 8 <= size; at += 8 )
		{
			uint64_t w;
			std::memcpy( &w, p + at, 8 );
			h ^= w * 0x9E3779B97F4A7C15ull;
			h = ( ( h << 31 ) | ( h >> 33 ) ) * 0xBF58476D1CE4E5B9ull;
		}
		for ( ; at < size; ++at )
		{
			h = ( h ^ p[at] ) * 0x100000001b3ull;
		}
		return h ^ ( h >> 29 ) ^ uint64_t( size );
	};
	auto version = [&]( const uint8_t* record, uint32_t size, uint64_t bodies ) { return hashOf( hashOf( kHashSeed, record, size ), &bodies, sizeof( bodies ) ); };
	// What each costs sent whole (M257): what packing leaves of a record is about its bytes that are
	// not zeros.
	auto filled = []( const uint8_t* p, uint32_t size ) {
		uint32_t count = 0;
		for ( uint32_t b = 0; b < size; ++b )
		{
			count += p[b] != 0 ? 1 : 0;
		}
		return count;
	};
	kept.wholeView.assign( n, 0 );
	kept.wholeFull.assign( n, 0 );
	const Simulation& sim = *m_sim;
	auto keep = [&]( size_t i ) {
		net::StateSpan& s = kept.layout.entities[i];
		if ( viewAt[i] != SIZE_MAX )
		{
			sim.PuppetViewTo( s.record, s.recordSize, kept.viewBytes.data() + viewAt[i] );
		}
		s.view = viewAt[i] != SIZE_MAX ? kept.viewBytes.data() + viewAt[i] : nullptr;
		s.viewSize = s.view != nullptr ? s.recordSize : 0;
		s.puppet = puppetAt[i] >= 0 ? &kept.puppets[size_t( puppetAt[i] )] : nullptr;
		kept.fullHash[i] = version( s.record, s.recordSize, s.hash );
		kept.viewRecordHash[i] = s.view != nullptr ? version( s.view, s.viewSize, s.hash ) : 0;
		kept.viewHash[i] = s.view == nullptr	 ? 0
						   : s.puppet != nullptr ? hashOf( kept.viewRecordHash[i], s.puppet, sizeof( Puppet ) )
												 : kept.viewRecordHash[i];
		const uint32_t bodies = s.bodiesSize > 0 ? 8 + s.bodiesSize / 2 : 0;
		kept.wholeFull[i] = 8 + filled( s.record, s.recordSize ) + bodies;
		kept.wholeView[i] = s.view != nullptr ? 8 + filled( s.view, s.viewSize ) + bodies + ( s.puppet != nullptr ? 24 : 0 ) : kept.wholeFull[i];
	};
	const size_t slices = m_stateWorkers.Threads() > 0 ? size_t( m_stateWorkers.Threads() ) * 4 : 1;
	m_stateWorkers.Run( slices, [&]( size_t slice, int ) {
		for ( size_t i = n * slice / slices; i < n * ( slice + 1 ) / slices; ++i )
		{
			keep( i );
		}
	} );
	// Which characters did something since the state before (M257): their layers' states, their
	// flags (a jump, a fall, aiming).
	kept.changed.assign( n, 0 );
	const net::StateLayout* before = m_layouts.empty() ? nullptr : &m_layouts.back().layout;
	for ( size_t i = 0; i < n && before != nullptr; ++i )
	{
		const net::StateSpan& s = kept.layout.entities[i];
		const net::StateSpan* was = s.puppet != nullptr ? before->Find( s.netId ) : nullptr;
		if ( was == nullptr || was->puppet == nullptr )
		{
			continue;
		}
		const Puppet& a = *s.puppet;
		const Puppet& b = *was->puppet;
		bool differ = a.flags != b.flags || a.layerCount != b.layerCount;
		for ( size_t l = 0; l < a.layerCount && l < kPuppetLayers && differ == false; ++l )
		{
			differ = a.layers[l].state != b.layers[l].state || a.layers[l].start != b.layers[l].start;
		}
		kept.changed[i] = differ ? 1 : 0;
	}
	// Where each puppet looks (Matters: once a state, not once a client).
	kept.lookX.assign( n, 0.0f );
	kept.lookZ.assign( n, 0.0f );
	for ( size_t i = 0; i < n; ++i )
	{
		if ( const Puppet* p = kept.layout.entities[i].puppet )
		{
			const float look = detmath::YawToRadians( p->facing ) + float( p->aimYaw ) * ( detmath::kTwoPi / 256.0f );
			kept.lookX[i] = std::sin( look );
			kept.lookZ[i] = std::cos( look );
		}
	}
}

const net::StateLayout* GameServer::LayoutOfTick( const void* server, uint32_t tick )
{
	const KeptLayout* kept = static_cast<const GameServer*>( server )->KeptLayoutOf( tick );
	return kept != nullptr ? &kept->layout : nullptr;
}

namespace
{

// How much a character matters to a client a state (M257): an update is owed once it adds up to 1.
// Within this far, every state; further, as much less as it is further (twice as far, every other).
constexpr float kEveryStateWithin = 12.0f;
// However far: at least every 12th state (as M250's distances had a far one every 8th). Further than
// that, one walking 250 m off was sent every 20 states or so, 7 m from where it was (CI's
// net_hybrid_far on Linux GCC, after M258's merge).
constexpr float kLeastShare = 1.0f / 12.0f;
// In the client's view (this far from where its camera looks, either way): twice as much.
constexpr float kViewCos = 0.34f; // (70 degrees)
// One that did something (a layer's new state, a jump, aiming): half a state more.
constexpr float kChangedShare = 0.5f;
// One looking at the client (this close to it, within this far): a whole state more.
constexpr float kAimCos = 0.97f; // (14 degrees)
constexpr float kAimWithin = 60.0f;
// What a priority adds up to at most (one far off, waiting long, against one near that changes).
constexpr float kMostOwed = 1000.0f;

// How old the state a client's record of an entity is from may be, in states, for a change
// against it (the client keeps 32: GameClient::HandleState).
constexpr uint32_t kOldestBase = 24;
// What a carried update takes, about (M257: its flags, the change of its record, its puppet whole).
constexpr uint32_t kCarriedBytes = 48;
// What a character's events add to its update, about.
constexpr uint32_t kEventsBytes = 16;
// How many owed groups in a row may not fit a client's budget before it is full (M258).
constexpr uint32_t kMostMissed = 16;
// Up to how many messages a state's share the parts they have alike (M258).
constexpr size_t kCachedMessages = 128;

} // namespace

float GameServer::Matters( const Plan& plan, const KeptLayout& now, size_t i ) const
{
	// (No character of its own: everything, every state.)
	if ( plan.hasOwn == false )
	{
		return 1.0f;
	}
	const b3Vec3 to = b3Sub( now.placed[i].at, plan.ownAt );
	const float d = b3Length( to );
	const float flat = std::sqrt( to.x * to.x + to.z * to.z );
	// Near: every state; further, as much less as it is further, down to the least.
	float share = std::max( kLeastShare, 1.0f / std::max( 1.0f, d / kEveryStateWithin ) );
	// In its view: where its camera looks, either side (its last input).
	if ( flat > 0.5f && plan.viewX * to.x + plan.viewZ * to.z > kViewCos * flat )
	{
		share *= 2.0f;
	}
	// It did something: a layer's new state, a flag (a jump, aiming).
	if ( i < now.changed.size() && now.changed[i] != 0 )
	{
		share += kChangedShare;
	}
	// It looks at this client, near enough to matter (a shooter aiming at it).
	if ( i < now.lookX.size() && now.layout.entities[i].puppet != nullptr && flat > 0.5f && d < kAimWithin &&
		 -( now.lookX[i] * to.x + now.lookZ[i] * to.z ) > kAimCos * flat )
	{
		share += 1.0f;
	}
	return share;
}

void GameServer::EventsLost( Client& c, const Client::Sent& sent )
{
	for ( const Client::Sent::Covered& covered : sent.covered )
	{
		auto it = std::lower_bound( c.known.begin(), c.known.end(), covered.netId,
									[]( const Client::Known& k, uint32_t id ) { return k.netId < id; } );
		if ( it != c.known.end() && it->netId == covered.netId )
		{
			it->eventsSent = 0;
		}
	}
}

void GameServer::StateAcknowledged( Client& c, uint32_t tick )
{
	// (Acknowledgements only move forward: the states sent before this one are done with too, and
	// the client never had them: it keeps the newest. Their events go again: M257.)
	while ( c.sent.empty() == false && c.sent.front().tick < tick )
	{
		EventsLost( c, c.sent.front() );
		c.sent.pop_front();
	}
	if ( c.sent.empty() || c.sent.front().tick != tick )
	{
		return;
	}
	const Client::Sent& sent = c.sent.front();
	auto find = [&]( uint32_t netId ) {
		auto it = std::lower_bound( c.known.begin(), c.known.end(), netId, []( const Client::Known& k, uint32_t id ) { return k.netId < id; } );
		return it != c.known.end() && it->netId == netId ? it : c.known.end();
	};
	for ( size_t i = 0; i < sent.updated.size(); ++i )
	{
		if ( auto it = find( sent.updated[i] ); it != c.known.end() && it->removing == false && tick >= it->acked )
		{
			it->acked = tick;
			it->ackedHash = i < sent.hashes.size() ? sent.hashes[i] : 0;
			it->ackedViewHash = i < sent.viewHashes.size() ? sent.viewHashes[i] : 0;
			it->ackedPuppet = i < sent.puppets.size() && sent.puppets[i] != 0;
		}
	}
	// (Each state says a character's events from where the one before stopped: it has them all only
	// once it had those before too. One lost is sent again from there: EventsLost.)
	for ( const Client::Sent::Covered& covered : sent.covered )
	{
		if ( auto it = find( covered.netId ); it != c.known.end() && it->removing == false && covered.needs <= it->eventsAcked )
		{
			it->eventsAcked = std::max( it->eventsAcked, tick );
		}
	}
	for ( uint32_t netId : sent.removed )
	{
		if ( auto it = find( netId ); it != c.known.end() && it->removing )
		{
			c.known.erase( it );
		}
	}
	c.sent.pop_front();
}

// What a client is sent of the newest state, by distance (SendStates). Reads only the plan, the
// client's own bookkeeping and the kept states: a worker thread's.
void GameServer::PlanState( Plan& plan, Client& c, const StateFrame& newest, const KeptLayout& now,
							const std::vector<std::pair<uint32_t, PlayerSlot>>& players )
{
	const uint32_t every = std::max( m_options.stateEvery, 1u );
	const uint32_t baseTick = plan.base != nullptr ? plan.base->tick : kNoStateBase;
	plan.updates.clear();
	plan.inputSlots.clear();
	plan.says.clear();
	plan.sent.tick = newest.tick;
	plan.sent.updated.clear();
	plan.sent.removed.clear();
	plan.sent.hashes.clear();
	plan.sent.viewHashes.clear();
	plan.sent.puppets.clear();
	plan.sent.covered.clear();
	plan.events.clear();
	plan.added.clear();
	plan.sending.clear();
	auto clock = std::chrono::steady_clock::now();
	auto spentOn = [&clock]( double& ms ) {
		const auto now = std::chrono::steady_clock::now();
		ms = std::chrono::duration<double, std::milli>( now - clock ).count();
		clock = now;
	};
	// Whether a state is kept, by tick: the same few ticks come up for most entities.
	uint32_t lastAsked = 0;
	bool lastKept = false;
	auto keptAt = [&]( uint32_t tick ) {
		if ( tick != lastAsked )
		{
			lastAsked = tick;
			lastKept = newest.tick - tick <= kOldestBase * every && KeptLayoutOf( tick ) != nullptr;
		}
		return lastKept;
	};
	const size_t n = now.layout.entities.size();
	const size_t groups = now.heads.size();
	plan.knownAt.resize( n );
	plan.entries.resize( n );
	plan.groupScore.assign( groups, 0.0f );
	plan.groupChosen.assign( groups, 0 );
	plan.groupSize.assign( groups, 0 );
	plan.groupBytes.assign( groups, 0 );
	plan.due.clear();
	// Whose each entity is, as this client is sent it: its own (its character and what it holds),
	// or another's character or what another's holds, sent as a puppet (M253).
	auto mineOf = [&]( size_t i ) {
		return plan.ownId != 0 && ( now.layout.entities[i].netId == plan.ownId || now.placed[i].holder == plan.ownId );
	};
	auto puppetOf = [&]( size_t i, bool mine ) { return mine == false && i < now.puppetGroup.size() && now.puppetGroup[i] != 0; };
	auto hiddenFrom = [&]( size_t i ) { return i < now.hidden.size() && now.hidden[i] != 0 && mineOf( i ) == false; };
	// The walk: each entity's record of what the client has, and the gone ones named (until a state
	// naming them is acknowledged: StateAcknowledged). Each group as owed as its most owed: its own
	// character and what it holds before anything, then what it was never sent, then the rest by
	// their heads' priority (M257): what it was, and this state's share. One sent and not
	// acknowledged yet waits its turn as any other does, and goes whole again (resent every state, a
	// crowd's new ones took a small budget's every slot while acknowledgements were slow). Only that
	// here: what an update would take is worked out for the groups owed alone (M258: at 1023 players
	// a client's 10,000 entities are mostly what the others hold, and few groups are owed a state).
	size_t k = 0;
	auto gone = [&]( Client::Known& had ) {
		had.removing = true;
		plan.sent.removed.push_back( had.netId );
	};
	for ( size_t i = 0; i < n; ++i )
	{
		const uint32_t netId = now.layout.entities[i].netId;
		while ( k < c.known.size() && c.known[k].netId < netId )
		{
			gone( c.known[k++] );
		}
		Client::Known* had = k < c.known.size() && c.known[k].netId == netId ? &c.known[k++] : nullptr;
		plan.knownAt[i] = had;
		const bool mine = mineOf( i );
		if ( hiddenFrom( i ) )
		{
			// Another's item put away out of sight: not this client's (its holder's puppet says
			// what it carries); one it has goes.
			if ( had != nullptr )
			{
				gone( *had );
			}
			plan.knownAt[i] = nullptr;
			continue;
		}
		const bool puppet = puppetOf( i, mine );
		const bool otherKind = had != nullptr && had->removing == false && had->acked != 0 && had->ackedPuppet != puppet;
		const uint32_t sentAt = had != nullptr && otherKind == false ? had->sentAt : 0;
		float score = mine ? 1e9f : sentAt == 0 ? 1e6f : 0.0f;
		if ( now.head[i] == uint32_t( i ) )
		{
			Plan::Entry& entry = plan.entries[i];
			entry.owed = mine ? 0.0f : std::min( kMostOwed, ( sentAt != 0 ? had->priority : 0.0f ) + Matters( plan, now, i ) );
			score += mine ? 0.0f : entry.owed;
		}
		const uint32_t g = now.groupOf[i];
		plan.groupScore[g] = std::max( plan.groupScore[g], score );
	}
	while ( k < c.known.size() )
	{
		gone( c.known[k++] );
	}
	spentOn( plan.walkMs );
	// Each entity of a group owed: how it stands, and what its update would take (as its last update
	// did, or whole: the bytes packing leaves of it). What it has already costs nothing: it is not
	// sent.
	auto stands = [&]( uint32_t i ) {
		Plan::Entry& entry = plan.entries[i];
		const uint32_t netId = now.layout.entities[i].netId;
		Client::Known* had = plan.knownAt[i];
		entry.had = had;
		entry.chosen = false;
		entry.puppet = puppetOf( i, mineOf( i ) );
		const bool has = had != nullptr && had->removing == false;
		// (A record it has of the other kind is no base for this one.)
		const bool otherKind = has && had->acked != 0 && had->ackedPuppet != entry.puppet;
		entry.acked = has && otherKind == false ? had->acked : 0;
		const uint64_t version = entry.puppet ? now.viewHash[i] : now.fullHash[i];
		entry.same = entry.acked != 0 && had->ackedHash == version && had->sentHash == version;
		const bool whole = entry.acked == 0 || keptAt( entry.acked ) == false;
		// One whose base is too old, sent nothing since it acknowledged one: against the record it
		// has, if that one is still kept (its puppet whole: M257).
		entry.carried = whole && entry.acked != 0 && entry.puppet && now.viewRecordHash[i] != 0 && had->updatedAt == entry.acked
							? RecordVersionOf( netId, had->ackedViewHash )
							: nullptr;
		entry.bytes = entry.carried != nullptr	   ? kCarriedBytes
					  : whole || had->bytes == 0 ? ( entry.puppet ? now.wholeView[i] : now.wholeFull[i] )
												 : had->bytes;
	};
	// A character's events it does not have yet (M257): from the state it acknowledged having them
	// through, or as far back as they are sent. Its update is due for them too.
	const uint32_t windowFrom = newest.tick > kEventWindow ? newest.tick - kEventWindow : 0;
	auto eventsFrom = [&]( size_t h ) {
		const Client::Known* had = plan.entries[h].had;
		const bool has = had != nullptr && had->removing == false;
		return std::max( { has ? had->eventsAcked : 0u, has ? had->eventsSent : 0u, windowFrom } );
	};
	auto isHead = [&]( uint32_t h ) { return now.head[h] == h; };
	// The budget (M257): the groups owed an update (1 or more), most owed first, until the
	// client's bytes for this state are spent or as many entities as stateBudget; the rest wait
	// (still owed, and more by the next). The own one aside. A group that has nothing to send (all
	// it has already, and no events) is not one. Each group is looked at only when its turn comes
	// (M258: in a crowd most are owed, a few are sent a state), and the look ends once a few in a
	// row did not fit (a smaller one may still: the first goes, however big).
	// (Bytes sent; the updates' are before packing, which leaves about m_packed of them.)
	const double budget = m_options.clientBudgetKbits > 0 ? double( m_options.clientBudgetKbits ) * 1000.0 / 8.0 * double( every ) /
																 double( std::max( m_options.config.tickRate, 1u ) ) / m_packed
														   : 1e30;
	for ( size_t g = 0; g < groups; ++g )
	{
		if ( plan.groupScore[g] >= 1.0f )
		{
			plan.due.push_back( { plan.groupScore[g], now.heads[g] } );
		}
	}
	// (A heap, the most owed on top; of two as owed, the first in the state.)
	auto below = []( const auto& x, const auto& y ) { return x.first < y.first || ( x.first == y.first && x.second > y.second ); };
	std::make_heap( plan.due.begin(), plan.due.end(), below );
	size_t spent = 0;
	double spentBytes = 0.0;
	uint32_t missed = 0;
	while ( plan.due.empty() == false && missed < kMostMissed )
	{
		std::pop_heap( plan.due.begin(), plan.due.end(), below );
		const auto [score, h] = plan.due.back();
		plan.due.pop_back();
		const uint32_t g = now.groupOf[h];
		for ( uint32_t m = now.memberAt[g]; m < now.memberAt[g + 1]; ++m )
		{
			const uint32_t i = now.members[m];
			if ( hiddenFrom( i ) )
			{
				continue;
			}
			stands( i );
			plan.groupSize[g] += plan.entries[i].same ? 0 : 1;
			plan.groupBytes[g] += plan.entries[i].same ? 0 : plan.entries[i].bytes;
		}
		const bool eventsDue = isHead( h ) && h < now.newestEvent.size() && now.newestEvent[h] != 0 && now.newestEvent[h] > eventsFrom( h );
		plan.groupBytes[g] += eventsDue ? kEventsBytes : 0;
		if ( plan.groupSize[g] == 0 && eventsDue == false )
		{
			continue;
		}
		const bool own = score >= 1e9f;
		const bool over = spent + plan.groupSize[g] > m_options.stateBudget || spentBytes + double( plan.groupBytes[g] ) > budget;
		if ( own == false && spent > 0 && over )
		{
			missed += 1;
			continue;
		}
		missed = 0;
		plan.groupChosen[g] = 1;
		spent += own ? 0 : plan.groupSize[g];
		spentBytes += own ? 0.0 : double( plan.groupBytes[g] );
	}
	plan.budgeted = spentBytes;
	// The events at the characters chosen (M257), all it was not sent of those kept (its own
	// character's, only those a mod said and those about another character, M297.5: the rest its
	// game says itself, predicting it; what happens to another player is the server's to say).
	for ( size_t g = 0; g < groups; ++g )
	{
		const uint32_t h = now.heads[g];
		if ( plan.groupChosen[g] == 0 || isHead( h ) == false || h >= now.newestEvent.size() || now.newestEvent[h] == 0 )
		{
			continue;
		}
		const uint32_t netId = now.layout.entities[h].netId;
		const auto found = m_characterEvents.find( netId );
		if ( found == m_characterEvents.end() )
		{
			continue;
		}
		const bool own = netId == plan.ownId;
		const uint32_t from = eventsFrom( h );
		for ( const KeptEvent& e : found->second )
		{
			if ( e.record.tick >= from && e.record.tick < newest.tick && ( own == false || e.sendToOwner ) )
			{
				plan.events.push_back( { netId, e.record, e.serial } );
			}
		}
		plan.sent.covered.push_back( { netId, from > windowFrom ? from : 0u } );
		plan.entries[h].chosen = true; // (marks it covered, below)
	}
	spentOn( plan.chooseMs );
	// What it is sent (in NetId order: the message's), and what it will have, in its own records:
	// those sent, and those it has already (their turn taken); the rest owed what they were and this
	// state's share, more by the next.
	for ( size_t g = 0; g < groups; ++g )
	{
		if ( plan.groupChosen[g] != 0 )
		{
			for ( uint32_t m = now.memberAt[g]; m < now.memberAt[g + 1]; ++m )
			{
				if ( hiddenFrom( now.members[m] ) == false )
				{
					plan.sending.push_back( now.members[m] );
				}
			}
		}
		else if ( const uint32_t h = now.heads[g]; isHead( h ) && plan.knownAt[h] != nullptr && plan.knownAt[h]->removing == false )
		{
			plan.knownAt[h]->priority = plan.entries[h].owed;
		}
	}
	std::sort( plan.sending.begin(), plan.sending.end() );
	for ( uint32_t i : plan.sending )
	{
		const uint32_t netId = now.layout.entities[i].netId;
		Plan::Entry& entry = plan.entries[i];
		const bool covered = entry.chosen; // (by the events, above)
		entry.chosen = true;
		Client::Known* had = plan.knownAt[i];
		if ( entry.same )
		{
			// What it has (acknowledged, and nothing else sent since): not sent, its turn taken.
			had->sentAt = newest.tick;
			had->priority = 0.0f;
			had->eventsSent = covered ? newest.tick : had->eventsSent;
			continue;
		}
		// Against the record it has, if that one is still kept here and there.
		const bool kept = entry.acked != 0 && keptAt( entry.acked );
		const uint64_t version = entry.puppet ? now.viewHash[i] : now.fullHash[i];
		plan.updates.push_back(
			{ netId, kept ? entry.acked : 0u, entry.puppet, entry.carried, entry.carried != nullptr ? uint32_t( had->ackedViewHash ) : 0u } );
		plan.sent.updated.push_back( netId );
		plan.sent.hashes.push_back( version );
		plan.sent.viewHashes.push_back( entry.puppet ? now.viewRecordHash[i] : 0 );
		plan.sent.puppets.push_back( entry.puppet ? 1 : 0 );
		Client::Known known = had != nullptr && had->removing == false ? *had : Client::Known{};
		known.netId = netId;
		known.removing = false;
		known.sentAt = newest.tick;
		known.updatedAt = newest.tick;
		known.sentHash = version;
		known.priority = 0.0f;
		known.bytes = entry.bytes; // (until the encoding says: SendStates)
		known.eventsSent = covered ? newest.tick : known.eventsSent;
		if ( had != nullptr )
		{
			*had = known;
		}
		else
		{
			plan.added.push_back( known );
		}
	}
	// (The new ones into its records, in NetId order: the next walk goes through them in step with
	// a state's entities. Out of order, M250 sent everything after a gone one whole in every state.)
	if ( plan.added.empty() == false )
	{
		const size_t had = c.known.size();
		c.known.insert( c.known.end(), plan.added.begin(), plan.added.end() );
		std::inplace_merge( c.known.begin(), c.known.begin() + std::ptrdiff_t( had ), c.known.end(),
							[]( const Client::Known& a, const Client::Known& b ) { return a.netId < b.netId; } );
	}
	spentOn( plan.nextMs );
	// A slot's input goes with its character's update (not a puppet's: where it looks is in it).
	size_t pl = 0;
	for ( const net::EntityUpdate& u : plan.updates )
	{
		if ( u.puppet )
		{
			continue;
		}
		while ( pl < players.size() && players[pl].first < u.netId )
		{
			++pl;
		}
		if ( pl < players.size() && players[pl].first == u.netId )
		{
			plan.inputSlots.push_back( players[pl].second );
		}
	}
	std::sort( plan.inputSlots.begin(), plan.inputSlots.end() );
	plan.says.push_back( baseTick );
	plan.says.push_back( uint32_t( plan.updates.size() ) );
	for ( const net::EntityUpdate& u : plan.updates )
	{
		plan.says.push_back( u.netId );
		plan.says.push_back( u.carried != nullptr ? u.version : u.baseTick );
		plan.says.push_back( ( u.puppet ? 1u : 0u ) | ( u.carried != nullptr ? 2u : 0u ) );
	}
	plan.says.push_back( uint32_t( plan.sent.removed.size() ) );
	plan.says.insert( plan.says.end(), plan.sent.removed.begin(), plan.sent.removed.end() );
	plan.says.insert( plan.says.end(), plan.inputSlots.begin(), plan.inputSlots.end() );
	// (Each event by its serial.)
	plan.says.push_back( uint32_t( plan.events.size() ) );
	for ( const net::CharacterEvent& e : plan.events )
	{
		plan.says.push_back( e.serial );
	}
	// (A word at a time: only to tell plans apart quickly, compared in full when equal.)
	uint64_t hash = kHashSeed;
	for ( uint32_t v : plan.says )
	{
		hash = ( hash ^ v ) * 0x100000001b3ull;
	}
	plan.hash = hash;
	spentOn( plan.restMs );
}

// The newest state to every client that does not have it, as a change against the newest it has
// (whole when that is no longer kept, or it has none). Unreliable and in any order: the client
// keeps the newest, and the next one is a few ticks away.
//
// By distance (M250): each client is sent updates. Its own character, what it holds, everything
// near it, and what it was never sent, every state; a far one every few states (StatePeriod),
// each a change against the record of it the client last acknowledged; no more than stateBudget
// a state, the most overdue first. What is left out it keeps;
// what is gone is named until a state naming it is acknowledged. Each client's plan is made, and
// each different message encoded, on the state threads (stateThreads); the bytes are the same
// without them.
void GameServer::SendStates()
{
	if ( m_states.empty() )
	{
		return;
	}
	auto start = std::chrono::steady_clock::now();
	const StateFrame& newest = m_states.back();
	const KeptLayout* layout = KeptLayoutOf( newest.tick );
	auto due = [&]( const Client& c ) { return c.used && c.connected && c.welcomed && c.stateSent < newest.tick; };

	if ( m_options.statesByDistance && layout != nullptr )
	{
		FinishStates( true ); // (one at a time)
		m_stateWorkers.Start( m_options.stateThreads );
		// Whose slot each character is (by NetId), and where each client's own one is: read here,
		// so the threads read no simulation.
		std::vector<std::pair<uint32_t, PlayerSlot>> players;
		for ( int slot = 0; slot < kMaxPlayers; ++slot )
		{
			if ( const uint32_t id = m_sim->PlayerNetId( PlayerSlot( slot ) ); id != 0 )
			{
				players.push_back( { id, PlayerSlot( slot ) } );
			}
		}
		std::sort( players.begin(), players.end() );
		m_plans.resize( m_clients.size() );
		m_planned.clear();
		for ( size_t i = 0; i < m_clients.size(); ++i )
		{
			Client& c = m_clients[i];
			Plan& plan = m_plans[i];
			plan.active = due( c );
			plan.message = -1;
			if ( plan.active == false )
			{
				continue;
			}
			plan.base = c.stateAck != kNoStateBase ? KeptState( c.stateAck ) : nullptr;
			plan.ownId = m_sim->PlayerNetId( c.slot );
			const Transform* at = plan.ownId != 0 ? m_sim->EntityTransform( plan.ownId ) : nullptr;
			plan.hasOwn = at != nullptr;
			plan.ownAt = at != nullptr ? at->position : b3Vec3{};
			const float yaw = detmath::YawToRadians( c.lastInput.cameraYaw );
			plan.viewX = std::sin( yaw );
			plan.viewZ = std::cos( yaw );
			m_planned.push_back( i );
		}
		if ( m_planned.empty() )
		{
			return; // (nothing new to anyone)
		}
		// The updates are made on the state threads while this one goes on with the next tick (M258:
		// at 1023 players they took a third of a tick's time here); FinishStates sends them once
		// they are made. Until then what they read is not changed: what the clients acknowledge,
		// and the events at characters, wait (m_heldAcks, m_heldEvents); a new client, a state to
		// keep, a snapshot to send, wait for them.
		m_made = false;
		m_makingStates = true;
		m_making = std::thread( [this, players = std::move( players ), &newest, layout]() {
			MakeStates( newest, *layout, players );
			m_made = true;
		} );
		m_stats.stateMsTotal += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count();
		return;
	}
	SendWholeStates( newest );
	m_stats.stateMsTotal += std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count();
}

// Each client's plan and the messages, on the state threads (SendStates): reads the kept states,
// the plans and what each client has (its own: no one else changes it meanwhile).
void GameServer::MakeStates( const StateFrame& newest, const KeptLayout& now, const std::vector<std::pair<uint32_t, PlayerSlot>>& players )
{
	const auto planFrom = std::chrono::steady_clock::now();
	m_stateWorkers.Run( m_planned.size(), [&]( size_t n, int ) {
		const size_t i = m_planned[n];
		PlanState( m_plans[i], m_clients[i], newest, now, players );
	} );
	const auto encodeFrom = std::chrono::steady_clock::now();
	m_madePlanMs = std::chrono::duration<double, std::milli>( encodeFrom - planFrom ).count();
	// One message for the plans that say the same.
	m_messages.clear();
	std::unordered_map<uint64_t, std::vector<int>> byHash;
	for ( size_t i : m_planned )
	{
		Plan& plan = m_plans[i];
		std::vector<int>& alike = byHash[plan.hash];
		for ( size_t a = 0; a < alike.size() && plan.message < 0; ++a )
		{
			const Plan& first = m_plans[m_messages[size_t( alike[a] )].plan];
			plan.message = first.says == plan.says ? alike[a] : -1;
		}
		if ( plan.message < 0 )
		{
			plan.message = int( m_messages.size() );
			alike.push_back( plan.message );
			m_messages.push_back( { i, false, {} } );
		}
	}
	// (Parts shared between messages: a few clients' updates are much alike, a crowd's are not:
	// at 255 and 1023 players the cache cost more than it saved, M258.)
	m_updateCaches.resize( size_t( m_stateWorkers.Threads() ) + 1 );
	const bool cached = m_messages.size() <= kCachedMessages;
	m_stateWorkers.Run( m_messages.size(), [&]( size_t m, int worker ) {
		Message& message = m_messages[m];
		const Plan& plan = m_plans[message.plan];
		message.ok = net::EncodeUpdates( newest, plan.base, plan.updates, plan.sent.removed, plan.inputSlots, &GameServer::LayoutOfTick, this,
										 message.bytes, cached ? &m_updateCaches[size_t( worker )] : nullptr, &message.sizes, &plan.events,
										 &message.unpacked );
	} );
	m_madeEncodeMs = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - encodeFrom ).count();
	// What packing left of them (M257: the next states' budgets), slowly.
	double unpacked = 0.0, packed = 0.0;
	for ( const Message& message : m_messages )
	{
		unpacked += message.ok ? double( message.unpacked ) : 0.0;
		packed += message.ok ? double( message.bytes.size() ) : 0.0;
	}
	if ( unpacked > 0.0 )
	{
		m_packed = std::clamp( 0.9 * m_packed + 0.1 * packed / unpacked, 0.1, 1.0 );
	}
}

void GameServer::FinishStates( bool wait )
{
	if ( m_makingStates == false || ( wait == false && m_made == false ) )
	{
		return;
	}
	const auto waitFrom = std::chrono::steady_clock::now();
	m_making.join();
	m_makingStates = false;
	auto start = std::chrono::steady_clock::now();
	m_bench.stateWaitMs += BenchCounts() ? std::chrono::duration<double, std::milli>( start - waitFrom ).count() : 0.0;
	const StateFrame& newest = m_states.back(); // (no state is kept while it is made)
	const KeptLayout* now = KeptLayoutOf( newest.tick );
	m_bench.planMs += BenchCounts() ? m_madePlanMs : 0.0;
	m_bench.encodeMs += BenchCounts() ? m_madeEncodeMs : 0.0;
	for ( size_t i : m_planned )
	{
		const Plan& plan = m_plans[i];
		m_bench.planWalkMs += BenchCounts() ? plan.walkMs : 0.0;
		m_bench.planChooseMs += BenchCounts() ? plan.chooseMs : 0.0;
		m_bench.planNextMs += BenchCounts() ? plan.nextMs : 0.0;
		m_bench.planRestMs += BenchCounts() ? plan.restMs : 0.0;
		if ( m_options.fakeInputs )
		{
			m_bench.planDigest = ( m_bench.planDigest ^ newest.tick ^ i ) * 0x100000001b3ull;
			m_bench.planDigest = ( m_bench.planDigest ^ plan.hash ) * 0x100000001b3ull;
		}
	}
	// What came while it was made.
	for ( const auto& [client, tick] : m_heldAcks )
	{
		StateAcknowledged( m_clients[client], tick );
	}
	m_heldAcks.clear();
	const auto acksTo = std::chrono::steady_clock::now();
	m_bench.stateAcksMs += BenchCounts() ? std::chrono::duration<double, std::milli>( acksTo - start ).count() : 0.0;
	for ( const auto& [character, e] : m_heldEvents )
	{
		m_characterEvents[character].push_back( e );
	}
	m_heldEvents.clear();
	// Its frames first (held for it: they go in one datagram, M256), then each client's state.
	if ( m_framesHeld )
	{
		const auto framesFrom = std::chrono::steady_clock::now();
		m_framesHeld = false;
		SendFrames( m_framesHeldAt );
		m_bench.framesMs += BenchCounts() ? std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - framesFrom ).count() : 0.0;
	}
	double sampledHere = 0.0;
	for ( size_t i : m_planned )
	{
		Client& c = m_clients[i];
		Plan& plan = m_plans[i];
		const Message& message = m_messages[size_t( plan.message )];
		if ( message.ok == false )
		{
			continue; // (whole, below)
		}
		if ( c.fake && c.slot % 8 == 0 && BenchCounts() )
		{
			const auto sampleFrom = std::chrono::steady_clock::now();
			SampleState( plan, c.slot, newest, *now, message.bytes );
			const double sampled = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - sampleFrom ).count();
			m_bench.sampleMs += m_ticking ? 0.0 : sampled;
			m_sampledInTick += m_ticking ? sampled : 0.0;
			sampledHere += sampled;
		}
		// What each update took (M257: the next one's estimate). Both in NetId order.
		auto at = c.known.begin();
		for ( size_t u = 0; u < plan.updates.size() && u < message.sizes.size(); ++u )
		{
			at = std::lower_bound( at, c.known.end(), plan.updates[u].netId, []( const Client::Known& k, uint32_t id ) { return k.netId < id; } );
			if ( at != c.known.end() && at->netId == plan.updates[u].netId )
			{
				at->bytes = message.sizes[u];
			}
		}
		m_stats.stateBudgeted += plan.budgeted;
		for ( const net::EntityUpdate& u : plan.updates )
		{
			m_stats.updatesCarried += u.carried != nullptr ? 1 : 0;
		}
		if ( c.fake )
		{
			// (What a player is thought to have may hold more than the state only by the gone
			// ones not yet acknowledged.)
			m_bench.knownMost = std::max<uint64_t>( m_bench.knownMost, c.known.size() );
			m_bench.entitiesMost = std::max<uint64_t>( m_bench.entitiesMost, now->layout.entities.size() );
		}
		c.sent.push_back( plan.sent );
		while ( c.sent.size() > kStateHistory )
		{
			EventsLost( c, c.sent.front() );
			c.sent.pop_front();
		}
		Deliver( c, message.bytes, false, &CrowdBench::states );
		c.stateSent = newest.tick;
		m_stats.statesSent += 1;
		m_stats.statesWhole += plan.base == nullptr ? 1 : 0;
		m_stats.stateBytes += message.bytes.size();
		m_bench.statesWhole += c.fake && plan.base == nullptr && BenchCounts() ? 1 : 0;
	}
	// (Those whose updates could not be made: whole.)
	SendWholeStates( newest );
	const double ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count();
	m_stats.stateMsTotal += ms;
	m_stats.sendMs += m_ticking || m_sendingNow ? 0.0 : ms; // (in a tick, or in the sending, its time is theirs)
	m_bench.stateFinishMs += BenchCounts() ? ms - sampledHere : 0.0;
}

// Every entity as it is now (and by distance, a client whose updates could not be made): clients
// with the same base share one encoding. (By distance, what a client has is not the state of its
// tick: whole, then, and it has it all.)
void GameServer::SendWholeStates( const StateFrame& newest )
{
	auto due = [&]( const Client& c ) { return c.used && c.connected && c.welcomed && c.stateSent < newest.tick; };
	struct Encoded
	{
		uint32_t base;
		std::vector<uint8_t> bytes;
	};
	std::vector<Encoded> cache;
	for ( Client& c : m_clients )
	{
		if ( due( c ) == false )
		{
			continue;
		}
		const StateFrame* base = c.stateAck != kNoStateBase ? KeptState( c.stateAck ) : nullptr;
		const StateFrame* against = m_options.statesByDistance ? nullptr : base;
		const uint32_t againstTick = against != nullptr ? against->tick : kNoStateBase;
		Encoded* hit = nullptr;
		for ( Encoded& e : cache )
		{
			hit = e.base == againstTick ? &e : hit;
		}
		if ( hit == nullptr )
		{
			cache.push_back( { againstTick, {} } );
			hit = &cache.back();
			EncodeState( newest, against, hit->bytes );
		}
		c.known.clear();
		c.sent.clear();
		Deliver( c, hit->bytes, false, &CrowdBench::states );
		c.stateSent = newest.tick;
		m_stats.statesSent += 1;
		m_stats.statesWhole += against == nullptr ? 1 : 0;
		m_stats.stateBytes += hit->bytes.size();
		m_bench.statesWhole += c.fake && against == nullptr && BenchCounts() ? 1 : 0;
	}
}

void GameServer::DropClientHard( PlayerSlot slot, double now )
{
	FinishStates( true );
	Client& c = m_clients[slot];
	if ( c.used && c.connected )
	{
		Log( "test: dropping slot %u without notice", slot );
		m_transport.DropHard( c.peer );
		c.connected = false;
		c.welcomed = false;
		c.peer = 0;
		c.disconnectedAt = now;
		c.lastInput = {};
	}
}

void GameServer::Deliver( const Client& c, const std::vector<uint8_t>& bytes, bool reliable, CrowdBench::Kind CrowdBench::*kind )
{
	if ( c.fake )
	{
		if ( BenchCounts() )
		{
			CrowdBench::Kind& counted = m_bench.*kind;
			counted.messages += 1;
			counted.bytes += bytes.size();
			m_outbox[c.slot].push_back( { uint32_t( bytes.size() ), reliable } );
		}
		return;
	}
	if ( reliable )
	{
		m_transport.Send( c.peer, ChannelReliable, bytes, true );
	}
	else
	{
		m_transport.SendUnordered( c.peer, ChannelInput, bytes );
	}
}

void GameServer::AddFakePlayers()
{
	const uint32_t count = std::min<uint32_t>( m_options.fakePlayers, uint32_t( m_clients.size() ) );
	m_bench = CrowdBench{};
	m_bench.fakes = count;
	m_bench.tickRate = m_options.config.tickRate;
	m_bench.fromTick = uint32_t( std::max( 0.0f, m_options.fakeWarmupSeconds ) * float( m_options.config.tickRate ) );
	if ( count == 0 )
	{
		return;
	}
	m_outbox.assign( m_clients.size(), {} );
	m_fakeTargets.assign( m_clients.size(), 0 );
	for ( const auto& [name, size] : m_sim->StateComponents() )
	{
		m_bench.components.push_back( name );
		m_bench.componentSizes.push_back( size );
	}
	m_bench.changedCharacters.assign( m_bench.components.size(), 0 );
	m_bench.changedItems.assign( m_bench.components.size(), 0 );
	m_bench.eventNames = m_schema.events;
	m_bench.events.assign( m_schema.events.size(), 0 );
	const ActionBits spawn = m_schema.ActionMask( "spawn_prop" );
	for ( uint32_t i = 0; i < count; ++i )
	{
		// The first slots: connected and welcomed from the start (nothing to load), so they are sent
		// what a player is from the first tick.
		Client& c = m_clients[i];
		c = Client{};
		c.used = true;
		c.connected = true;
		c.welcomed = true;
		c.inWorld = true;
		c.fake = true;
		c.slot = PlayerSlot( i );
		c.token = NextRandom( m_tokenState ) | 1;
		c.name = "fake " + std::to_string( i + 1 );
		c.brain = BotBrain( m_options.fakeSeed * 100003ull + i + 1 );
		c.brain.spawnAction = spawn;
		m_privates[c.slot] = Blackboard{};
		m_pendingEvents.push_back( { PlayerEventType::Join, c.slot } );
	}
	m_namesDirty = true;
	Log( "%u fake players (a round trip of %u ms%s%s)", count, m_options.fakeRoundTripMs,
		 m_options.fakeRadius > 0.0f ? ", near the spawn" : "", m_options.fakeFight ? ", fighting" : "" );
}

PlayerInput GameServer::FakeInput( Client& c )
{
	PlayerInput in = c.brain.Next();
	const uint32_t netId = m_sim->PlayerNetId( c.slot );
	const Transform* mine = netId != 0 ? m_sim->EntityTransform( netId ) : nullptr;
	if ( mine == nullptr )
	{
		return in;
	}
	auto face = [&]( b3Vec3 at ) {
		const b3Vec3 d = b3Sub( at, mine->position );
		in.cameraYaw = detmath::RadiansToYaw( detmath::Atan2( d.x, d.z ) );
	};
	if ( m_options.fakeRadius > 0.0f )
	{
		// Too far from the spawn's centre: back toward it (and on that way once inside).
		const b3Vec3 d = b3Sub( m_map.spawnCenter, mine->position );
		if ( d.x * d.x + d.z * d.z > m_options.fakeRadius * m_options.fakeRadius )
		{
			face( m_map.spawnCenter );
			in.moveForward = 127;
			in.moveRight = 0;
			c.brain.held.cameraYaw = in.cameraYaw;
		}
	}
	if ( m_options.fakeFight )
	{
		// Whatever is in the hand (the brawl kit's fist), used on the nearest player in reach:
		// faced, clicked for 3 ticks twice a second. Who that is is looked for every 10 ticks.
		const uint32_t tick = m_sim->Tick();
		// The first slot taken out while the hands are empty (an intent counts when its number
		// changes; the same slot's key again would empty them).
		if ( m_sim->SelectedSlot( netId ) == kNoSlot && ( tick + c.slot ) % 30 == 0 )
		{
			c.intents = uint8_t( c.intents + 1 );
		}
		in.intent = uint8_t( SlotIntent::Select );
		in.intentA = 0;
		in.intentSeq = c.intents;
		uint32_t& target = m_fakeTargets[c.slot]; // (its slot + 1; 0: none)
		if ( ( tick + c.slot ) % 10 == 0 )
		{
			target = 0;
			float best = 2.5f * 2.5f;
			for ( size_t slot = 0; slot < m_clients.size(); ++slot )
			{
				const uint32_t id = slot != c.slot ? m_sim->PlayerNetId( PlayerSlot( slot ) ) : 0;
				const Transform* t = id != 0 ? m_sim->EntityTransform( id ) : nullptr;
				const Character* who = t != nullptr ? m_sim->PlayerCharacter( PlayerSlot( slot ) ) : nullptr;
				if ( who == nullptr || who->dead )
				{
					continue;
				}
				const b3Vec3 d = b3Sub( t->position, mine->position );
				const float d2 = b3Dot( d, d );
				if ( d2 < best )
				{
					best = d2;
					target = uint32_t( slot ) + 1;
				}
			}
		}
		const uint32_t id = target != 0 ? m_sim->PlayerNetId( PlayerSlot( target - 1 ) ) : 0;
		if ( const Transform* t = id != 0 ? m_sim->EntityTransform( id ) : nullptr )
		{
			// Walking at it, slowly once close: in freelook the body turns toward where it walks, and the
			// fist hits where the body faces.
			face( t->position );
			in.cameraPitch = 0;
			in.moveRight = 0;
			in.moveForward = b3Distance( t->position, mine->position ) > 1.2f ? int8_t( 127 ) : int8_t( 24 );
			in.buttons &= uint8_t( ~BtnSprint );
			if ( ( tick + c.slot ) % 30 < 3 )
			{
				in.buttons |= BtnUse;
			}
		}
	}
	return in;
}

void GameServer::FakeAcknowledgements( double now )
{
	const uint32_t tick = m_sim->Tick();
	for ( Client& c : m_clients )
	{
		while ( c.fake && c.acks.empty() == false && c.acks.front().due <= tick )
		{
			MsgInput msg;
			msg.newestTick = tick;
			msg.ackTick = c.acks.front().ackTick;
			msg.stateAck = c.acks.front().stateAck;
			c.acks.pop_front();
			HandleInput( c, msg, now );
		}
	}
}

void GameServer::FakeSent()
{
	const uint32_t roundTrip = std::max<uint32_t>( 1, uint32_t( uint64_t( m_options.fakeRoundTripMs ) * m_options.config.tickRate / 1000 ) );
	for ( Client& c : m_clients )
	{
		if ( c.fake == false )
		{
			continue;
		}
		std::vector<std::pair<uint32_t, bool>>& box = m_outbox[c.slot];
		if ( box.empty() == false )
		{
			m_bench.wire += WireBytes( box, m_bench.datagrams );
			box.clear();
		}
		// What it has now, said a round trip later.
		c.acks.push_back( { m_sim->Tick() + roundTrip, c.sentThrough, c.stateSent } );
	}
}

void GameServer::CountFrame( const InputFrame& frame )
{
	if ( BenchCounts() == false )
	{
		// (Warming up: only where the event rings stand, so the first counted tick has only its own.)
		m_bench.impactCount = m_sim->Globals().impactCount;
		m_bench.modEventCount = m_sim->Globals().modEventCount;
		return;
	}
	m_bench.ticks += 1;
	for ( const SimCommand& command : frame.commands )
	{
		m_bench.commands[std::min<size_t>( size_t( command.type ), m_bench.commands.size() - 1 )] += 1;
	}
	m_bench.physicsEvents += frame.physics.size();
	m_bench.pushers += frame.pushers.size();
	// The tick's own events: the impacts from their ring, the mod events as the step said them (all
	// of them: M258; the ring keeps the newest kModEventHistory).
	const SimGlobals& g = m_sim->Globals();
	m_bench.impacts += g.impactCount - m_bench.impactCount;
	m_bench.impactCount = g.impactCount;
	for ( const Simulation::StepEvent& s : m_sim->StepEvents() )
	{
		if ( s.record.type < m_bench.events.size() )
		{
			m_bench.events[s.record.type] += 1;
		}
	}
	m_bench.modEventCount = g.modEventCount;
	// The frame alone, as a batch of one, and again without each part.
	const bool inputs = m_options.netModel != NetModel::Hybrid;
	const InputFrame* before = frame.tick > 0 ? HistoryFrame( frame.tick - 1 ) : nullptr;
	const InputArray base = before != nullptr ? before->inputs : InputArray{};
	std::vector<uint8_t> out;
	auto size = [&]( const InputFrame& f ) {
		const InputFrame* one = &f;
		const InputFrame* twoBefore = frame.tick > 1 ? HistoryFrame( frame.tick - 2 ) : nullptr;
		EncodeFrameBatch( base, &one, 1, out, inputs, nullptr, before != nullptr && inputs == false ? &before->pushers : nullptr,
						  before != nullptr && twoBefore != nullptr && inputs == false ? &twoBefore->pushers : nullptr );
		return uint64_t( out.size() );
	};
	m_bench.frameAlone += size( frame );
	InputFrame part = frame;
	part.commands.clear();
	m_bench.frameNoCommands += size( part );
	part = frame;
	part.physics.clear();
	m_bench.frameNoPhysics += size( part );
	part = frame;
	part.pushers.clear();
	m_bench.frameNoPushers += size( part );
}

void GameServer::SampleState( const Plan& plan, PlayerSlot slot, const StateFrame& newest, const KeptLayout& now, const std::vector<uint8_t>& message )
{
	// Whose each update is: the player's own (its character, what it holds), another's character, or
	// what another holds. What changed in another's, against the record the player has.
	std::vector<net::EntityUpdate> withoutItems, ownOnly;
	for ( const net::EntityUpdate& u : plan.updates )
	{
		const net::StateSpan* span = now.layout.Find( u.netId );
		if ( span == nullptr )
		{
			continue;
		}
		const size_t i = size_t( span - now.layout.entities.data() );
		const uint32_t holder = now.placed[i].holder;
		if ( plan.ownId != 0 && ( u.netId == plan.ownId || holder == plan.ownId ) )
		{
			withoutItems.push_back( u );
			ownOnly.push_back( u );
			continue;
		}
		if ( holder != 0 )
		{
			m_bench.othersItemsUpdated += 1;
		}
		else
		{
			withoutItems.push_back( u );
			m_bench.othersUpdated += 1;
		}
		if ( u.carried != nullptr )
		{
			m_bench.carried += 1;
			m_bench.carriedChanged += u.carried->view != nullptr && span->view != nullptr && u.carried->viewSize == span->viewSize &&
											  std::memcmp( u.carried->view, span->view, span->viewSize ) != 0
										  ? 1
										  : 0;
			continue;
		}
		const KeptLayout* then = u.baseTick != 0 ? KeptLayoutOf( u.baseTick ) : nullptr;
		const net::StateSpan* was = then != nullptr ? then->layout.Find( u.netId ) : nullptr;
		if ( was == nullptr )
		{
			const Plan::Entry& entry = plan.entries[i];
			m_bench.wholeRecords += 1;
			m_bench.wholeRecordBytes += span->recordSize;
			m_bench.wholeNew += entry.had == nullptr ? 1 : 0;
			m_bench.wholeUnacknowledged += entry.had != nullptr && entry.acked == 0 ? 1 : 0;
			m_bench.wholeOld += entry.had != nullptr && entry.acked != 0 ? 1 : 0;
			m_bench.wholeCharacters += holder == 0 ? 1 : 0;
			continue;
		}
		// (A puppet's view, as it is sent: M253; and its puppet, as its change.)
		if ( u.puppet && span->view != nullptr && was->view != nullptr )
		{
			CountChangedBytes( span->view, span->viewSize, was->view, was->viewSize, m_bench.componentSizes,
							   holder != 0 ? m_bench.changedItems : m_bench.changedCharacters );
			if ( span->puppet != nullptr )
			{
				std::vector<uint8_t> change;
				net::EncodePuppet( *span->puppet, was->puppet, newest.tick, change );
				m_bench.puppets += 1;
				m_bench.puppetBytes += change.size();
				if ( const Puppet* a = span->puppet; was->puppet != nullptr )
				{
					const Puppet& b = *was->puppet;
					m_bench.puppetPlaces += a->x != b.x || a->y != b.y || a->z != b.z ? 1 : 0;
					m_bench.puppetFacings += a->facing != b.facing ? 1 : 0;
					m_bench.puppetAims += a->aimYaw != b.aimYaw || a->aimPitch != b.aimPitch ? 1 : 0;
					m_bench.puppetFlags += a->flags != b.flags ? 1 : 0;
					uint32_t layers = 0;
					for ( size_t l = 0; l < kPuppetLayers; ++l )
					{
						layers += a->layers[l] == b.layers[l] ? 0 : 1;
					}
					m_bench.puppetLayerChanges += layers > 0 ? 1 : 0;
					m_bench.puppetLayers += layers;
				}
			}
			continue;
		}
		CountChangedBytes( span->record, span->recordSize, was->record, was->recordSize, m_bench.componentSizes,
						   holder != 0 ? m_bench.changedItems : m_bench.changedCharacters );
	}
	std::vector<PlayerSlot> ownInput;
	for ( PlayerSlot s : plan.inputSlots )
	{
		if ( s == slot )
		{
			ownInput.push_back( s );
		}
	}
	std::vector<uint8_t> out;
	// (With the events at the others: M257; without, what they take.)
	auto size = [&]( const std::vector<net::EntityUpdate>& updates, const std::vector<uint32_t>& removed, const std::vector<PlayerSlot>& slots,
					 bool events = false ) {
		return net::EncodeUpdates( newest, plan.base, updates, removed, slots, &GameServer::LayoutOfTick, this, out, nullptr, nullptr,
								   events ? &plan.events : nullptr )
				   ? uint64_t( out.size() )
				   : 0;
	};
	m_bench.sampled += 1;
	m_bench.sampledBytes += message.size();
	m_bench.characterEvents += plan.events.size();
	m_bench.withoutEvents += size( plan.updates, plan.sent.removed, plan.inputSlots );
	m_bench.withoutItems += size( withoutItems, plan.sent.removed, plan.inputSlots, true );
	m_bench.withoutInputs += size( plan.updates, plan.sent.removed, ownInput, true );
	m_bench.ownOnly += size( ownOnly, {}, ownInput );
	m_bench.headOnly += size( {}, {}, {} );
}

} // namespace cb
