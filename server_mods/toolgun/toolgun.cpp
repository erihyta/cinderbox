// The tool gun: one gun, many tools, a physics sandbox's. [E] the next tool; [LMB] uses it on what
// is under the crosshair (weld, rope, elastic, axis, ball socket and no-collide take two clicks: the
// first thing, then the second or the level); [RMB] forgets the first click; [R] lets go of every
// joint of what is under the crosshair; the inflator makes it bigger ([RMB] smaller); the
// duplicator copies it ([RMB]) and makes a copy where you look ([LMB]). [Z], gun in hand or not,
// undoes the newest thing you made (a body you spawned or copied, a joint), one a press.
//
// The gun is not in this file. It is an item (client/scenes/prefabs/toolgun.tscn) whose sheet
// (toolgun.cbsheet) is all of it: every simulation runs it from the player's input, and what it does
// to bodies (a joint, a size) reaches every machine as the server's physics events, on the same tick.
// The tools a sandbox's tool gun has that a sheet cannot say yet are listed there. This file only
// declares its item and its slot, and the undo key (the engine's: Context::Undo).
//
// Off by default: a server runs it by name (cb_server --mods ...,toolgun); every player then starts
// with one (starter_packs/default.cfg).

#include "mod_api.h"

using namespace cb;
using namespace cb::mods;

namespace
{

class ToolgunMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "toolgun";
	}

	void Declare( Declarations& declare ) override
	{
		declare.Slots( 8 ); // (how many a player has, at least: its scene puts the gun in the eighth)
		// The gun, its tools and its look: all of it is its scene's.
		declare.ItemsOfLook();
		m_undo = declare.Action( "undo", "Z" );
	}

	void Tick( Context& ctx ) override
	{
		for ( int i = 0; i < kMaxPlayers; ++i )
		{
			const PlayerSlot slot = PlayerSlot( i );
			if ( ctx.InWorld( slot ) && ctx.Pressed( slot, m_undo ) )
			{
				ctx.Undo( SlotTarget( slot ) );
			}
		}
	}

private:
	ActionHandle m_undo;
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_toolgun()
{
	return std::make_unique<ToolgunMod>();
}
