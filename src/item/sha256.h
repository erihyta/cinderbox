#pragma once

// SHA-256 (FIPS 180-4), for checking that a workshop item on disk is the one its manifest names, and
// each chunk of a cooked item its manifest's (M298: here, beside the item reader, from src/server).

#include <cstddef>
#include <cstdint>
#include <string>

namespace cb
{

// The 32 bytes, and as 64 lowercase hex digits.
void Sha256( const void* data, size_t size, uint8_t out[32] );
std::string Sha256Hex( const void* data, size_t size );

} // namespace cb
