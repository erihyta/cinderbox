#pragma once

// One long run of bytes told as what it has of another and what it adds: a server's level against the one
// in the package its players have (the kinds its other mods add are all that is new). Whatever the bytes
// are, so a level written otherwise is still right, only longer to tell.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cb::net
{

// What makes `to` of `from`.
std::vector<uint8_t> MakePatch( const std::vector<uint8_t>& from, const std::vector<uint8_t>& to );
// False: the patch is none, names bytes `from` does not have, or makes more than `most`.
bool ApplyPatch( const std::vector<uint8_t>& from, const std::vector<uint8_t>& patch, size_t most, std::vector<uint8_t>& out );

} // namespace cb::net
