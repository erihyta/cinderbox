#pragma once

// A mod that is its package alone, with no C++: its items (each with its sheet, its fields, its pose),
// its kinds, what its sheets declare, and the HUDs and reactions the game shows. What a mod with code does
// besides is the code's.

#include "mod_api.h"

#include <memory>
#include <string>

namespace cb::mods
{

std::unique_ptr<ServerMod> MakePackageMod( const std::string& name );

} // namespace cb::mods
