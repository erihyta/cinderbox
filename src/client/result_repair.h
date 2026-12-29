#pragma once

#include "integer_results.h"
#include "protocol.h"

namespace cb
{

// Repair packets are reliable but independent of frame batches. A reply may
// lead or trail the accepted frames. Never install it at the wrong boundary.
class ResultRepair
{
public:
	uint32_t Checkpoint() const { return m_checkpoint; }

	void Begin( uint32_t checkpoint )
	{
		*this = {};
		m_checkpoint = checkpoint;
	}

	// Called after each confirmed frame. Only retain changes while waiting
	// for the server. On overflow, retry at the next failed checkpoint.
	bool Advance( uint32_t tick, const std::vector<IntegerResult>& changes, IntegerResults& view,
				  const std::vector<IntegerOperation>& operations = {} )
	{
		if ( m_readyAt )
		{
			if ( tick != m_readyAt )
			{
				return false;
			}
			view = std::move( m_ready );
			*this = {};
			return true;
		}
		if ( m_checkpoint && ( !changes.empty() || !operations.empty() ) )
		{
			if ( m_count + changes.size() + operations.size() > 2 * kMaxIntegerResults )
			{
				*this = {};
				return false;
			}
			m_history.push_back( { tick, changes, operations } );
			m_count += changes.size() + operations.size();
		}
		return false;
	}

	// True only when this call replaced the current view. Stale, malformed
	// or incomplete repairs cannot partially overwrite live values.
	bool Receive( const net::MsgResultBaseline& msg, uint32_t confirmed, const ModSchema& schema, IntegerResults& view )
	{
		if ( !m_checkpoint || m_readyAt || msg.checkpoint != m_checkpoint || msg.tick < m_checkpoint )
		{
			return false;
		}
		IntegerResults replacement;
		if ( !replacement.Apply( msg.rows, schema ) || replacement.Digest( msg.tick ) != msg.digest )
		{
			return false;
		}
		if ( msg.tick > confirmed )
		{
			m_history.clear();
			m_readyAt = msg.tick;
			m_ready = std::move( replacement );
			return false;
		}
		for ( const auto& batch : m_history )
		{
			if ( batch.tick > msg.tick && !replacement.Apply( batch.changes, schema, batch.operations ) )
			{
				return false;
			}
		}
		view = std::move( replacement );
		*this = {};
		return true;
	}

private:
	struct Batch
	{
		uint32_t tick;
		std::vector<IntegerResult> changes;
		std::vector<IntegerOperation> operations;
	};
	uint32_t m_checkpoint = 0;
	uint32_t m_readyAt = 0;
	IntegerResults m_ready;
	size_t m_count = 0;
	std::vector<Batch> m_history;
};

} // namespace cb
