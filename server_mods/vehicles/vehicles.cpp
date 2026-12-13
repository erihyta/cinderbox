// Vehicles: what is driven, and what it is made of. Its kinds are its look's scenes
// (client/scenes/prefabs): the buggy, a kind of several bodies (a chassis, four wheels, a driver's seat
// and a passenger's), and the wheel and the seats by themselves, which the tool gun puts on anything.
// They join every map's kinds, so a sheet, the tool gun and "/spawn buggy" make them.
//
// There are no rules here: a wheel and a seat are nodes of their scenes (CbWheel, CbSeat), and driving
// is the engine's, on every machine: E sits you down, W A S D drive the wheels joined to your seat,
// jump stands you up.

#include "mod_api.h"

namespace
{

using namespace cb;
using namespace cb::mods;

class VehiclesMod final : public ServerMod
{
public:
	const char* Name() const override
	{
		return "vehicles";
	}

	void Declare( Declarations& ) override
	{
	}

	void Tick( Context& ) override
	{
	}
};

} // namespace

std::unique_ptr<cb::mods::ServerMod> CreateMod_vehicles()
{
	return std::make_unique<VehiclesMod>();
}
