// Props: the spawn button, and the props mod's kinds. What the engine used to do itself, now a rule
// a server can change.
//
// A press with empty hands throws a prop in front of the player: the map's spawnable kind if it has
// one, otherwise one of this mod's plain kinds (its look's: props.crate, props.beach_ball, props.plank,
// which join every map's kinds, so a sheet spawns them too; its thruster and balloon are the tool
// gun's to put), otherwise a random box or sphere. What it throws lasts the server's
// `--spawn-lifetime` (20 s): this mod's rule (what the tool gun makes stays). The engine owns the
// caps (per player and in all).

#include "mod_api.h"

#include "detmath.h"

namespace
{

using namespace cb;
using namespace cb::mods;

class PropsMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "props";
	}

	void Declare( Declarations& declare ) override
	{
		m_spawn = declare.Action( "spawn_prop", "F" );
		// Props are thrown with empty hands.
		m_hand = declare.Socket( "RightHand" );
	}

	void Tick( Context& ctx ) override
	{
		// Its plain kinds, as the map has them (the server added them from its look).
		if ( m_kinds.empty() && m_looked == false )
		{
			m_looked = true;
			for ( const char* name : { "props.beach_ball", "props.crate", "props.plank" } )
			{
				for ( uint32_t k = 0; k < ctx.Map().templates.size(); ++k )
				{
					if ( ctx.Map().templates[k].name == name )
					{
						m_kinds.push_back( k );
					}
				}
			}
		}
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			PlayerSlot slot = PlayerSlot( i );
			if ( ctx.InWorld( slot ) == false || ctx.Pressed( slot, m_spawn ) == false )
			{
				continue;
			}
			uint32_t netId = ctx.PlayerNetId( slot );
			const Character* c = ctx.PlayerCharacter( slot );
			const Transform* t = ctx.EntityTransform( netId );
			if ( c == nullptr || t == nullptr || c->dead || c->frozen || ctx.HeldItem( slot, m_hand ) != 0 )
			{
				continue;
			}

			b3Vec3 forward = detmath::YawForward( c->facingYaw );
			b3Vec3 position = b3Add( t->position, b3Add( b3MulSV( 1.2f, forward ), b3Vec3{ 0.0f, 0.6f, 0.0f } ) );
			b3Vec3 velocity = b3Add( c->velocity, b3Add( b3MulSV( 3.0f, forward ), b3Vec3{ 0.0f, 2.0f, 0.0f } ) );
			uint32_t lifetime = ctx.Config().SpawnLifetimeTicks();

			if ( ctx.Map().spawnTemplate != kNoTemplate || m_kinds.empty() == false )
			{
				const uint32_t kind = ctx.Map().spawnTemplate != kNoTemplate ? ctx.Map().spawnTemplate : m_kinds[ctx.Random() % m_kinds.size()];
				ctx.SpawnKind( kind, position, c->facingYaw, velocity, SlotTarget( slot ), lifetime );
				continue;
			}
			bool sphere = ( ctx.Random() & 1 ) != 0;
			float size = ctx.RandomRange( 0.2f, 0.45f );
			b3Vec3 half = sphere ? b3Vec3{ size, 0.0f, 0.0f } : b3Vec3{ size, size, size };
			ctx.SpawnShape( sphere ? ShapeKind::Sphere : ShapeKind::Box, half, position, c->facingYaw, velocity, SlotTarget( slot ),
						   lifetime );
		}
	}

private:
	ActionHandle m_spawn;
	SocketHandle m_hand;
	std::vector<uint32_t> m_kinds; // its own kinds' places in the map's
	bool m_looked = false;
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_props()
{
	return std::make_unique<PropsMod>();
}
