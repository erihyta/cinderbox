#include "bytes_patch.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace cb::net
{

namespace
{

// A patch: steps, each u32 where in `from`, u32 how many bytes of it, u32 how many of its own, those.
constexpr size_t kBlock = 64;
constexpr uint64_t kBase = 0x9E3779B97F4A7C15ull; // (odd: every byte of a block counts)

uint64_t HashOf( const uint8_t* p )
{
	uint64_t h = 0;
	for ( size_t i = 0; i < kBlock; ++i )
	{
		h = h * kBase + p[i] + 1;
	}
	return h;
}

void U32( std::vector<uint8_t>& out, size_t v )
{
	for ( int shift = 0; shift < 32; shift += 8 )
	{
		out.push_back( uint8_t( v >> shift ) );
	}
}

} // namespace

std::vector<uint8_t> MakePatch( const std::vector<uint8_t>& from, const std::vector<uint8_t>& to )
{
	// Where each block of `from` is, by its hash; then through `to` byte by byte until one is found, and
	// from there as far as they go on alike.
	std::unordered_map<uint64_t, uint32_t> blocks;
	blocks.reserve( from.size() / kBlock );
	for ( size_t at = 0; at + kBlock <= from.size(); at += kBlock )
	{
		blocks.emplace( HashOf( &from[at] ), uint32_t( at ) );
	}
	uint64_t first = 1; // kBase to the power of a block's last place: what its first byte counts
	for ( size_t i = 1; i < kBlock; ++i )
	{
		first *= kBase;
	}
	std::vector<uint8_t> out;
	size_t said = 0; // of `to`
	size_t copyAt = 0, copied = 0;
	auto step = [&]( size_t until ) {
		U32( out, copyAt );
		U32( out, copied );
		U32( out, until - said );
		out.insert( out.end(), to.begin() + std::ptrdiff_t( said ), to.begin() + std::ptrdiff_t( until ) );
		said = until;
	};
	size_t at = 0;
	bool fresh = true;
	uint64_t hash = 0;
	while ( at + kBlock <= to.size() )
	{
		hash = fresh ? HashOf( &to[at] ) : hash;
		fresh = false;
		const auto found = blocks.find( hash );
		if ( found != blocks.end() && std::memcmp( &from[found->second], &to[at], kBlock ) == 0 )
		{
			size_t where = found->second, begins = at;
			while ( where > 0 && begins > said && from[where - 1] == to[begins - 1] )
			{
				--where;
				--begins;
			}
			size_t ends = at + kBlock, there = found->second + kBlock;
			while ( ends < to.size() && there < from.size() && to[ends] == from[there] )
			{
				++ends;
				++there;
			}
			step( begins ); // (what came before it: the last piece, and bytes of its own)
			copyAt = where;
			copied = ends - begins;
			said = ends;
			at = ends;
			fresh = true;
			continue;
		}
		if ( at + kBlock < to.size() )
		{
			hash = ( hash - ( uint64_t( to[at] ) + 1 ) * first ) * kBase + to[at + kBlock] + 1;
		}
		++at;
	}
	step( to.size() );
	return out;
}

bool ApplyPatch( const std::vector<uint8_t>& from, const std::vector<uint8_t>& patch, size_t most, std::vector<uint8_t>& out )
{
	out.clear();
	size_t cursor = 0;
	auto u32 = [&]() {
		uint32_t v = 0;
		for ( int shift = 0; shift < 32; shift += 8 )
		{
			v |= uint32_t( patch[cursor++] ) << shift;
		}
		return size_t( v );
	};
	while ( cursor < patch.size() )
	{
		if ( patch.size() - cursor < 12 )
		{
			return false;
		}
		const size_t at = u32(), count = u32(), own = u32();
		if ( count > from.size() || at > from.size() - count || own > patch.size() - cursor || count + own > most - out.size() )
		{
			return false;
		}
		out.insert( out.end(), from.begin() + std::ptrdiff_t( at ), from.begin() + std::ptrdiff_t( at + count ) );
		out.insert( out.end(), patch.begin() + std::ptrdiff_t( cursor ), patch.begin() + std::ptrdiff_t( cursor + own ) );
		cursor += own;
	}
	return true;
}

} // namespace cb::net
