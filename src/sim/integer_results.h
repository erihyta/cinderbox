#pragma once

#include "mod_schema.h"
#include "util.h"

#include <algorithm>

namespace cb
{

// Public presentation state at the last confirmed tick. The enclosing welcome
// or frame supplies the sequence, so a batch needs no clock of its own.
class IntegerResults
{
public:
	const std::vector<IntegerResult>& Rows() const { return m_rows; }

	// Hash the actual ordered values, including their bindings, at the same
	// confirmed boundary on both peers. Explicit little-endian words avoid
	// native padding. Zero is reserved for frames without a checkpoint.
	uint64_t Digest( uint32_t tick ) const
	{
		uint64_t hash = kHashSeed;
		auto word = [&]( uint32_t n ) {
			const uint8_t bytes[] = { uint8_t( n ), uint8_t( n >> 8 ), uint8_t( n >> 16 ), uint8_t( n >> 24 ) };
			hash = HashBytes( hash, bytes, sizeof( bytes ) );
		};
		word( tick );
		word( uint32_t( m_rows.size() ) );
		for ( const auto& row : m_rows )
		{
			word( row.Id() );
			word( row.generation );
			word( row.body );
			word( uint32_t( row.value ) );
		}
		return hash ? hash : 1;
	}

	const IntegerResult* Find( uint32_t id ) const
	{
		auto it = std::lower_bound( m_rows.begin(), m_rows.end(), id,
									[]( const IntegerResult& row, uint32_t key ) { return row.Id() < key; } );
		return it != m_rows.end() && it->Id() == id ? &*it : nullptr;
	}

	// Merge in key order. An invalid update must leave the entire previous view intact.
	[[nodiscard]] bool Apply( const std::vector<IntegerResult>& changes, const ModSchema& schema )
	{
		if ( changes.empty() )
		{
			return true;
		}
		if ( changes.size() > kMaxIntegerResults )
		{
			return false;
		}
		std::vector<IntegerResult> next;
		next.reserve( m_rows.size() + changes.size() );
		auto it = m_rows.begin();
		const IntegerResult* previous = nullptr;
		for ( const auto& row : changes )
		{
			if ( ( previous && previous->Id() >= row.Id() ) || !PublicInteger( row, schema ) )
			{
				return false;
			}
			previous = &row;
			while ( it != m_rows.end() && it->Id() < row.Id() )
			{
				next.push_back( *it++ );
			}
			if ( it != m_rows.end() && it->Id() == row.Id() )
			{
				if ( row.generation < it->generation || ( row.Removed() && row.generation != it->generation ) )
				{
					return false;
				}
				++it;
			}
			else if ( row.Removed() )
			{
				return false;
			}
			if ( !row.Removed() )
			{
				next.push_back( row );
			}
		}
		next.insert( next.end(), it, m_rows.end() );
		if ( next.size() > kMaxIntegerResults )
		{
			return false;
		}
		m_rows.swap( next );
		return true;
	}

private:
	static bool PublicInteger( const IntegerResult& row, const ModSchema& schema )
	{
		const bool global = row.player == kNoPlayer;
		if ( row.player > kNoPlayer || global != ( row.generation == 0 ) ||
			 ( global && row.body ) || ( row.Removed() && row.value ) )
		{
			return false;
		}
		for ( const auto& f : schema.fields )
		{
			if ( f.slot == row.field && f.scope == ( global ? BoardScope::Global : BoardScope::Entity ) )
			{
				return f.type == BoardType::Int && ( global || f.shared );
			}
		}
		return false;
	}

	std::vector<IntegerResult> m_rows;
};

} // namespace cb
