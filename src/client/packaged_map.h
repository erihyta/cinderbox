#pragma once

// The level of a map a mod brings, out of the package this machine has it in: a server names the package
// and the map, and sends only what its level has besides (net/protocol.h, MsgMap).

#include "mod_schema.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cb
{

// The baked map's bytes; false: no such package here (or no such map in it).
using PackagedMapFinder = std::function<bool( const ModPackage& package, const std::string& map, std::vector<uint8_t>& bytes )>;

// Looks in these folders, each <folder>/<mod>/<sha256>.cbpackage (a game's workshop, its cache).
PackagedMapFinder FindMapsIn( std::vector<std::string> folders );

} // namespace cb
