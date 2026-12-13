// Dashing, and a second jump in the air: the example of motions (sim/motions.h).
//
// What a dash is (a burst of speed along where you walk, a moment without friction) and what a
// double jump is are not in this file: they are motion blocks of rules sheets in the mod's client project, run by
// every simulation from the player's own input. So a dash starts on the tick of the press on the
// player's own screen, with no round trip, and this mod never sees the key.
//   - The dash is an item's: the boots (client/scenes/prefabs/boots.tscn, kind dash.boots) carry the
//     motion, and only who has them dashes. The item is taken from the scene (ItemsOfLook); a
//     life starts with a pair where the server's starter pack names them (starter_packs/).
//   - The double jump is everyone's: client/rules/dash_moves.cbsheet, which the
//     server compiles (its parts in .cinderbox/motions/dash.moves.cfg).
//
// This file is the rules: the names the motions use, and how many dashes a player has. The dash
// motion asks "dash.charges > 0" and takes one; the mod gives them back, one at a time.
//
// Server options: dash.charges (how many a player can hold, default 2), dash.recharge_seconds
// (how long one takes to come back, default 2), dash.double_jump (1: the second jump in the air is
// on; default 0, off: its motion asks dash.double_jump_on, which this mod publishes).

#include "mod_api.h"

#include <algorithm>
#include <array>

using namespace cb;
using namespace cb::mods;

namespace
{

class DashMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "dash";
	}

	void Declare( Declarations& declare ) override
	{
		// The motions read and write these by name.
		// (The key is the boots' own, V: their scene's use_key.)
		m_charges = declare.Field( "dash.charges", BoardType::Int );
		m_max = declare.Field( "dash.max", BoardType::Int, BoardScope::Global );
		m_doubleJumpOn = declare.Field( "dash.double_jump_on", BoardType::Bool, BoardScope::Global );
		m_started = declare.Event( "dash.started" );
		m_doubleJump = declare.Event( "dash.double_jump" );
		m_moves = declare.Motions( "dash.moves" );
		// The boots, and the dash they bring: all of it is their scene's.
		declare.ItemsOfLook();
	}

	void Start( Context& ctx ) override
	{
		m_capacity = std::clamp( int( ctx.Option( "dash.charges", 2.0 ) ), 0, 99 );
		double seconds = std::clamp( ctx.Option( "dash.recharge_seconds", 2.0 ), 0.05, 3600.0 );
		m_rechargeTicks = std::max<uint32_t>( 1, uint32_t( seconds * double( ctx.Config().tickRate ) + 0.5 ) );
		m_doubleJumpAllowed = ctx.Option( "dash.double_jump", 0.0 ) != 0.0;
	}

	void Tick( Context& ctx ) override
	{
		if ( m_published == false )
		{
			// For the HUD: "DASH 1 / 2".
			ctx.Set( 0, m_max, m_capacity );
			// The double jump's motion reads this: the rule (is it allowed here) is the server's.
			ctx.Set( 0, m_doubleJumpOn, m_doubleJumpAllowed ? 1 : 0 );
			m_published = true;
		}
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			PlayerSlot slot = PlayerSlot( i );
			if ( ctx.Joining( slot ) )
			{
				// A new player starts full.
				ctx.Set( SlotTarget( slot ), m_charges, m_capacity );
				m_waited[size_t( i )] = 0;
				continue;
			}
			if ( ctx.InWorld( slot ) == false || ctx.Leaving( slot ) )
			{
				continue;
			}
			// The world before this tick: a dash this very tick takes its charge after this Set has
			// been applied (commands come first), so neither is lost.
			int charges = ctx.Get( ctx.PlayerNetId( slot ), m_charges );
			if ( charges >= m_capacity )
			{
				m_waited[size_t( i )] = 0;
				continue;
			}
			if ( ++m_waited[size_t( i )] >= m_rechargeTicks )
			{
				m_waited[size_t( i )] = 0;
				ctx.Set( SlotTarget( slot ), m_charges, charges + 1 );
			}
		}
	}

private:
	FieldHandle m_charges;
	FieldHandle m_max;
	FieldHandle m_doubleJumpOn;
	EventHandle m_started;
	EventHandle m_doubleJump;
	MotionsHandle m_moves;
	int m_capacity = 2;
	bool m_published = false;
	bool m_doubleJumpAllowed = false;
	uint32_t m_rechargeTicks = 120;
	std::array<uint32_t, kMaxPlayers> m_waited{};
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_dash()
{
	return std::make_unique<DashMod>();
}
