#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace cb
{

// Identical checked arithmetic for authoritative tables and public operations.
inline bool AddIntegerChecked( int32_t& value, int32_t delta )
{
	const int64_t sum = int64_t( value ) + delta;
	if ( sum < INT32_MIN || sum > INT32_MAX )
	{
		return false;
	}
	value = int32_t( sum );
	return true;
}

// One signed value per active row. Keys are local to a table and survive
// resets, but never removal. Apply operations in the caller's confirmed order.
// Rejected operations leave the table unchanged.
template <size_t Capacity>
class IntegerTable
{
public:
	struct Key
	{
		uint32_t index = 0;
		uint32_t generation = 0; // zero never names a row
		bool operator==( const Key& ) const = default;
	};

	[[nodiscard]] std::optional<Key> Insert( uint32_t index, int32_t value = 0 )
	{
		if ( index >= Capacity )
		{
			return {};
		}
		Row& row = m_rows[index];
		if ( row.active || row.generation == UINT32_MAX )
		{
			return {}; // Never wrap around and accept a stale key.
		}
		row = { row.generation + 1, value, true };
		return Key{ index, row.generation };
	}

	Key Current( uint32_t index ) const
	{
		return index < Capacity && m_rows[index].active ? Key{ index, m_rows[index].generation } : Key{};
	}

	std::optional<int32_t> Read( Key key ) const
	{
		if ( !Contains( key ) )
		{
			return {};
		}
		return m_rows[key.index].value;
	}

	[[nodiscard]] bool Remove( Key key )
	{
		if ( !Contains( key ) )
		{
			return false;
		}
		m_rows[key.index].active = false;
		return true;
	}

	[[nodiscard]] bool Set( Key key, int32_t value )
	{
		if ( !Contains( key ) )
		{
			return false;
		}
		m_rows[key.index].value = value;
		return true;
	}

	[[nodiscard]] bool Add( Key key, int32_t delta )
	{
		if ( !Contains( key ) )
		{
			return false;
		}
		return AddIntegerChecked( m_rows[key.index].value, delta );
	}

	void Reset( int32_t value = 0 )
	{
		for ( Row& row : m_rows )
		{
			if ( row.active )
			{
				row.value = value;
			}
		}
	}

private:
	struct Row
	{
		uint32_t generation = 0;
		int32_t value = 0;
		bool active = false;
	};
	bool Contains( Key key ) const
	{
		return key.index < Capacity && m_rows[key.index].active && m_rows[key.index].generation == key.generation;
	}
	std::array<Row, Capacity> m_rows{};
};

} // namespace cb
