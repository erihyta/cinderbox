#pragma once

// Test-only public score stream, shared by the selective and recovery experiments.
#include "bytes.h"
#include "types.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace cb::score_test
{
using Packet = std::vector<uint8_t>;
enum class Kind : uint8_t { Baseline, Move, Totals, Award, Repair, CatchUp };
enum class Outcome { Applied, Old, Gap, Invalid };
constexpr uint8_t red = 1, blue = 2;
inline const Packet repair{ uint8_t( Kind::Repair ) };

struct Row
{
	uint32_t id; // participant identity, independent of slot or body
	uint8_t team;
	uint32_t points;
	bool operator==( const Row& ) const = default;
};

struct Board
{
	uint32_t tick = 0, through = 0, version = 0;
	std::vector<Row> rows; // ascending identity
	bool operator==( const Board& ) const = default;

	Row* Find( uint32_t id )
	{
		auto it = std::lower_bound( rows.begin(), rows.end(), id, []( const Row& row, uint32_t key ) { return row.id < key; } );
		return it != rows.end() && it->id == id ? &*it : nullptr;
	}

	// Same bounded operation at the authority and the shared observer.
	bool Grant( uint8_t team, uint32_t amount )
	{
		if ( ( team != red && team != blue ) || !amount )
		{
			return false;
		}
		for ( const Row& r : rows )
		{
			if ( r.team == team && amount > UINT32_MAX - r.points )
			{
				return false;
			}
		}
		for ( Row& r : rows )
		{
			if ( r.team == team )
			{
				r.points += amount;
			}
		}
		return true;
	}
};

void Require( bool ok, const char* why );
const char* Name( Kind mode );
void Header( ByteWriter& w, Kind kind, const Board& board );
inline size_t SnapshotBytes( const Board& board )
{
	return 15 + 9 * board.rows.size();
}
Packet Snapshot( const Board& board );
Packet Move( Board& board, uint32_t tick, uint32_t id, uint8_t team );
// The original stream carries a positive amount inline. A session with a
// fixed declaration can send just the team and supply that amount on decode.
enum class AmountSource { Inline, Declaration };
Packet Award( Board& board, Kind mode, uint32_t tick, uint8_t team, uint32_t amount, AmountSource source = AmountSource::Inline );
Outcome Receive( Board& board, Kind mode, std::span<const uint8_t> bytes, uint32_t declaredPoints = 0 );
} // namespace cb::score_test
