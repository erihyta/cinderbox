#pragma once

#include "integer_table.h"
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
		return DigestRows( tick, m_rows );
	}

	static uint64_t DigestRows( uint32_t tick, const std::vector<IntegerResult>& rows )
	{
		uint64_t hash = kHashSeed;
		auto word = [&]( uint32_t n ) {
			const uint8_t bytes[] = { uint8_t( n ), uint8_t( n >> 8 ), uint8_t( n >> 16 ), uint8_t( n >> 24 ) };
			hash = HashBytes( hash, bytes, sizeof( bytes ) );
		};
		word( tick );
		word( uint32_t( rows.size() ) );
		for ( const auto& row : rows )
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
	[[nodiscard]] bool Apply( const std::vector<IntegerResult>& changes, const ModSchema& schema,
							  const std::vector<IntegerOperation>& operations = {} )
	{
		if ( changes.empty() && operations.empty() )
		{
			return true;
		}
		if ( changes.size() > kMaxIntegerResults || operations.size() > kMaxIntegerOperations )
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
		// Only expose the new state after every operation succeeds.
		for ( const auto& op : operations )
		{
			if ( !Execute( next, op, schema ) )
			{
				return false;
			}
		}
		m_rows.swap( next );
		return true;
	}

private:
	static bool Execute( std::vector<IntegerResult>& rows, const IntegerOperation& op, const ModSchema& schema )
	{
		if ( op.kind != IntegerOperation::Add &&
			 ( op.player != kNoPlayer || op.generation || ( op.kind != IntegerOperation::AddPlayers && op.delta ) ) )
		{
			return false;
		}
		if ( op.kind == IntegerOperation::ResetPlayers || op.kind == IntegerOperation::AddPlayers )
		{
			if ( !PublicField( op.field, false, schema ) )
			{
				return false;
			}
			for ( auto& row : rows )
			{
				if ( row.player != kNoPlayer && row.field == op.field )
				{
					if ( op.kind == IntegerOperation::ResetPlayers )
					{
						row.value = 0;
					}
					else if ( !AddIntegerChecked( row.value, op.delta ) )
					{
						return false;
					}
				}
			}
			return true;
		}
		// Existing rows have already passed the schema and visibility checks.
		const uint32_t id = IntegerResult{ op.player, op.field }.Id();
		auto it = std::lower_bound( rows.begin(), rows.end(), id,
									[]( const IntegerResult& row, uint32_t key ) { return row.Id() < key; } );
		if ( it == rows.end() || it->Id() != id || it->generation != op.generation )
		{
			return false;
		}
		if ( op.kind == IntegerOperation::ResetGlobal )
		{
			it->value = 0;
			return true;
		}
		return op.kind == IntegerOperation::Add && AddIntegerChecked( it->value, op.delta );
	}

	static bool PublicInteger( const IntegerResult& row, const ModSchema& schema )
	{
		const bool global = row.player == kNoPlayer;
		if ( row.player > kNoPlayer || global != ( row.generation == 0 ) ||
			 ( global && row.body ) || ( row.Removed() && row.value ) )
		{
			return false;
		}
		return PublicField( row.field, global, schema );
	}

	static bool PublicField( uint16_t field, bool global, const ModSchema& schema )
	{
		for ( const auto& f : schema.fields )
		{
			if ( f.slot == field && f.scope == ( global ? BoardScope::Global : BoardScope::Entity ) )
			{
				return f.type == BoardType::Int && ( global || f.shared );
			}
		}
		return false;
	}

	std::vector<IntegerResult> m_rows;
};

} // namespace cb
