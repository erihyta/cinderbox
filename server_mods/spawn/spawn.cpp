// Spawn: "/spawn NAME" typed into the chat puts an item or an entity in front of who typed it. The name
// is any the server has, the closest to what was typed (closest_name.h): "/spawn crate", "/spawn
// buggy", "/spawn pistl". "/spawn" alone says what there is.
//
// An entity (a crate, a car whole) stands where its player looks, theirs: Z undoes it where the tool
// gun runs, the server's caps count it, and it stays until then. An item lies at their feet until E.
//
//   spawn.burst           5     things a player may spawn ...
//   spawn.burst_seconds   5     ... within this long; more, and it is told to slow down
//   spawn.max_items       100   items lying around, past which no more are made
//
// Whether a server has it is the server's: it runs like any mod by default, and a game that names its
// mods (presets/tdm.cfg) leaves it out.

#include "mod_api.h"

#include "closest_name.h"
#include "detmath.h"
#include "protocol.h"

#include <cmath>
#include <deque>

namespace
{

using namespace cb;
using namespace cb::mods;

constexpr float kReach = 12.0f; // how far ahead a look counts (m)
constexpr float kRoom = 0.8f;	// between a player and what is put in front of it (m)

class SpawnMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "spawn";
	}

	void Declare( Declarations& declare ) override
	{
		declare.ChatCommand( "spawn" );
	}

	void Start( Context& ctx ) override
	{
		m_burst = size_t( std::max( 1.0, ctx.Option( "spawn.burst", 5.0 ) ) );
		m_burstTicks = uint32_t( std::max( 0.0, ctx.Option( "spawn.burst_seconds", 5.0 ) ) / double( ctx.Config().TimeStep() ) );
		m_maxItems = size_t( std::max( 0.0, ctx.Option( "spawn.max_items", 100.0 ) ) );
	}

	void Tick( Context& ctx ) override
	{
		for ( const ChatCommandTyped& typed : ctx.ChatCommands() )
		{
			if ( typed.name == "spawn" && typed.slot < kMaxPlayers && ctx.InWorld( typed.slot ) )
			{
				Answer( ctx, typed );
			}
		}
	}

private:
	// What there is to spawn: every item kind, then the map's kinds that are things of their own.
	struct Thing
	{
		ItemKindHandle item;
		uint32_t kind = kNoTemplate;
	};

	void Answer( Context& ctx, const ChatCommandTyped& typed )
	{
		auto say = [&]( const std::string& text ) { ctx.Say( typed.channel, text, kNoPlayer, typed.slot ); };
		if ( m_names.empty() )
		{
			Learn( ctx );
		}
		if ( typed.words.empty() )
		{
			SayWhatThereIs( say );
			return;
		}
		const Character* c = ctx.PlayerCharacter( typed.slot );
		if ( c == nullptr || c->dead || ctx.EntityTransform( ctx.PlayerNetId( typed.slot ) ) == nullptr )
		{
			say( "Not while you are dead." );
			return;
		}
		const int found = ClosestName( typed.words, m_names );
		if ( found < 0 )
		{
			say( "Nothing here is called \"" + typed.words.substr( 0, 60 ) + "\". /spawn alone says what there is." );
			return;
		}
		std::deque<uint32_t>& made = m_made[typed.slot];
		while ( made.empty() == false && ctx.Tick() - made.front() >= m_burstTicks )
		{
			made.pop_front();
		}
		if ( made.size() >= m_burst )
		{
			say( "Slow down: a few at a time." );
			return;
		}
		const Thing& thing = m_things[size_t( found )];
		if ( thing.kind == kNoTemplate && LyingItems( ctx ) >= m_maxItems )
		{
			say( "Too many items are lying around: pick some up first." );
			return;
		}
		made.push_back( ctx.Tick() );
		if ( thing.kind == kNoTemplate )
		{
			LayDown( ctx, typed.slot, thing.item );
		}
		else
		{
			PutAhead( ctx, typed.slot, thing.kind );
		}
		say( "Spawned " + m_names[size_t( found )] + "." );
	}

	void Learn( Context& ctx )
	{
		const ModSchema& schema = ctx.Schema();
		for ( size_t i = 0; i < schema.itemKinds.size(); ++i )
		{
			m_names.push_back( schema.itemKinds[i] );
			m_things.push_back( { { int( i ) }, kNoTemplate } );
		}
		// A mod's kinds, a container, a loose body of the map's. Not what is the level's: a wall that
		// breaks, its pieces, a static stand.
		const std::vector<EntityTemplate>& kinds = ctx.Map().templates;
		std::vector<bool> piece( kinds.size(), false );
		for ( const EntityTemplate& t : kinds )
		{
			for ( const TemplatePiece& p : t.pieces )
			{
				if ( p.templateIndex < piece.size() )
				{
					piece[p.templateIndex] = true;
				}
			}
		}
		for ( size_t k = 0; k < kinds.size(); ++k )
		{
			const EntityTemplate& t = kinds[k];
			const bool loose = TemplateInt( t, Fnv32( "Body" ), Fnv32( "type" ), 2 ) == 2;
			const bool mods = t.name.find( '.' ) != std::string::npos;
			if ( t.name.empty() == false && piece[k] == false && t.pieces.empty() && ( mods || loose || TemplateHas( t, Fnv32( "Container" ) ) ) )
			{
				m_names.push_back( t.name );
				m_things.push_back( { {}, uint32_t( k ) } );
			}
		}
	}

	template <typename F>
	void SayWhatThereIs( const F& say ) const
	{
		say( "/spawn NAME puts one in front of you:" );
		std::string line;
		for ( const std::string& name : m_names )
		{
			const std::string own = OwnName( name );
			const bool one = std::count_if( m_names.begin(), m_names.end(), [&]( const std::string& n ) { return OwnName( n ) == own; } ) == 1;
			const std::string said = one ? own : name;
			if ( line.size() + said.size() + 2 > net::kMaxText )
			{
				say( line );
				line.clear();
			}
			line += ( line.empty() ? "" : ", " ) + said;
		}
		say( line );
	}

	size_t LyingItems( Context& ctx ) const
	{
		size_t count = 0;
		for ( uint32_t item : ctx.Items() )
		{
			count += ctx.ItemHolder( item ) == 0 ? 1 : 0;
		}
		return count;
	}

	static b3Vec3 Ahead( Context& ctx, PlayerSlot slot )
	{
		return detmath::YawForward( detmath::YawToRadians( ctx.Input( slot ).cameraYaw ) );
	}

	// An item, let fall an arm's length ahead.
	void LayDown( Context& ctx, PlayerSlot slot, ItemKindHandle item )
	{
		const uint32_t me = ctx.PlayerNetId( slot );
		const b3Vec3 chest = b3Add( ctx.EntityTransform( me )->position, b3Vec3{ 0.0f, 0.4f, 0.0f } );
		const b3Vec3 ahead = Ahead( ctx, slot );
		RayHit wall;
		const float far = ctx.CastRay( chest, b3MulSV( 1.4f, ahead ), me, wall ) ? std::max( 0.0f, b3Dot( b3Sub( wall.point, chest ), ahead ) - 0.3f ) : 1.1f;
		ctx.SpawnWorldItem( item, b3MulAdd( chest, far, ahead ), detmath::YawRotation( detmath::YawToRadians( ctx.Input( slot ).cameraYaw ) ), {} );
	}

	// How far a kind reaches from its middle, its parts with it (m, sideways).
	static float SizeOf( const LevelLayout& map, uint32_t kind )
	{
		const EntityTemplate& t = map.templates[kind];
		float size = 0.0f;
		auto reach = [&]( b3Vec3 center, b3Vec3 half ) {
			size = std::max( size, std::sqrt( center.x * center.x + center.z * center.z ) + std::sqrt( half.x * half.x + half.z * half.z ) );
		};
		if ( t.shapes < map.shapeSets.size() )
		{
			for ( const LevelBox& box : map.shapeSets[t.shapes] )
			{
				reach( box.center, box.halfExtents );
			}
		}
		else
		{
			const float radius = TemplateFloat( t, Fnv32( "Shape" ), Fnv32( "radius" ), 0.5f );
			reach( {}, b3MulSV( 0.5f, TemplateVec3( t, Fnv32( "Shape" ), Fnv32( "size" ), b3Vec3{ 2.0f * radius, 1.0f, 2.0f * radius } ) ) );
		}
		for ( const TemplatePart& part : t.parts )
		{
			for ( size_t k = 0; k < map.templates.size(); ++k )
			{
				if ( map.templates[k].name == part.kind && map.templates[k].parts.empty() )
				{
					size = std::max( size, std::sqrt( part.position.x * part.position.x + part.position.z * part.position.z ) + SizeOf( map, uint32_t( k ) ) );
				}
			}
		}
		return size;
	}

	// An entity, standing on what its player looks at, its front away from them; nearer than it fits, or
	// looking at nothing, on the ground ahead.
	void PutAhead( Context& ctx, PlayerSlot slot, uint32_t kind )
	{
		const uint32_t me = ctx.PlayerNetId( slot );
		const b3Vec3 here = ctx.EntityTransform( me )->position;
		const b3Vec3 ahead = Ahead( ctx, slot );
		const float room = SizeOf( ctx.Map(), kind ) + kRoom;
		const b3Vec3 eye = ctx.ViewPosition( slot );
		RayHit hit;
		bool on = ctx.CastRay( eye, b3MulSV( kReach, ctx.AimDirection( slot ) ), me, hit ) && ctx.IsPlayer( hit.netId ) == false &&
				  b3Dot( b3Sub( hit.point, here ), ahead ) >= room;
		if ( on == false )
		{
			// A wall that near: against it. Else the ground there, however far below.
			on = ctx.CastRay( here, b3MulSV( room, ahead ), me, hit ) && ctx.IsPlayer( hit.netId ) == false;
			on = on || ctx.CastRay( b3MulAdd( here, room, ahead ), { 0.0f, -kReach, 0.0f }, me, hit );
		}
		const float facing = detmath::YawToRadians( ctx.Input( slot ).cameraYaw ) + 3.14159265f;
		if ( on )
		{
			ctx.PlaceKind( kind, hit.point, hit.normal, facing, SlotTarget( slot ) );
		}
		else
		{
			ctx.SpawnKind( kind, b3MulAdd( here, room, ahead ), facing, {}, SlotTarget( slot ), 0 );
		}
	}

	std::vector<std::string> m_names; // what there is, and what each is
	std::vector<Thing> m_things;
	size_t m_burst = 5;
	uint32_t m_burstTicks = 300;
	size_t m_maxItems = 100;
	std::deque<uint32_t> m_made[kMaxPlayers]; // the ticks each player last spawned something
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_spawn()
{
	return std::make_unique<SpawnMod>();
}
