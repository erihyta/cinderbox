// The physics gun: hold its button at a loose body to grab it; it follows the
// crosshair at its distance (the wheel brings it nearer or pushes it away), E and the mouse turn it,
// the right button freezes it where it is (nothing moves it, not even gravity). R unfreezes the one
// under the crosshair; R twice quickly, every one you froze. Let go, it keeps its speed: a flick
// throws it. Players cannot be grabbed.
//
// The gun is not in this file. It is an item (client/scenes/prefabs/physgun.tscn, a CbItem used while its
// button is held) whose sheet (physgun.cbsheet) is all of it: every simulation runs it from the
// player's input, and what it does to bodies (the pull, the turn, a freeze) reaches every machine
// as the server's physics events, on the same tick. This file only declares its item and its slot.
//
// Off by default: a server runs it by name (cb_server --mods ...,physgun); every player then starts
// with one (starter_packs/default.cfg).

#include "mod_api.h"

using namespace cb;
using namespace cb::mods;

namespace
{

class PhysgunMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "physgun";
	}

	void Declare( Declarations& declare ) override
	{
		declare.Slots( 9 ); // (how many a player has, at least: its scene puts the gun in the ninth)
		// The gun, its abilities and its look: all of it is its scene's.
		declare.ItemsOfLook();
	}

	void Tick( Context& ) override
	{
	}
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_physgun()
{
	return std::make_unique<PhysgunMod>();
}
