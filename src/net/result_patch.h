#pragma once

#include "integer_results.h"
#include "protocol.h"

namespace cb::net
{

// Interleave adjacent rows so that simultaneous errors in a player's
// different fields can be located independently. The largest possible
// weighted sum is below 2^55 (4096 rows of signed 32-bit values).
inline ResultHints SummarizeResults( const IntegerResults& view, uint64_t digest )
{
	ResultHints hints;
	hints.count = uint16_t( view.Rows().size() );
	hints.digest = digest;
	for ( size_t i = 0; i < view.Rows().size(); ++i )
	{
		const int64_t value = view.Rows()[i].value;
		auto& group = hints.groups[i % hints.Size()];
		group.sum += value;
		group.weighted += value * int64_t( i + 1 );
	}
	return hints;
}

// The hints only select rows. Never install a client value in authority.
// With one changed value in a group, its change times its one-based
// position is the change in the weighted sum. Verify the proposed set of
// differences against the client's whole view before choosing a patch.
// Any ambiguity, including a different roster, uses the current baseline.
inline bool MakeResultPatch( const MsgResultRequest& request, const IntegerResults& authority, MsgResultPatch& out )
{
	const auto& hints = request.hints;
	if ( !hints.count || hints.count != authority.Rows().size() || !hints.digest )
	{
		return false;
	}
	const auto local = SummarizeResults( authority, 0 );
	auto candidate = authority.Rows();
	MsgResultPatch patch;
	patch.checkpoint = request.checkpoint;
	for ( size_t i = 0; i < hints.Size(); ++i )
	{
		const auto& g = hints.groups[i];
		// Bound untrusted operands before any signed arithmetic.
		constexpr int64_t limit = int64_t( 1 ) << 55;
		if ( g.sum < -limit || g.sum > limit || g.weighted < -limit || g.weighted > limit )
		{
			return false;
		}
		const int64_t delta = g.sum - local.groups[i].sum;
		const int64_t weighted = g.weighted - local.groups[i].weighted;
		if ( !delta && !weighted )
		{
			continue;
		}
		if ( !delta || weighted % delta )
		{
			return false;
		}
		const int64_t index = weighted / delta - 1;
		if ( index < 0 || index >= hints.count || size_t( index ) % hints.Size() != i )
		{
			return false;
		}
		auto& row = candidate[size_t( index )];
		const int64_t value = row.value + delta;
		if ( value < INT32_MIN || value > INT32_MAX )
		{
			return false;
		}
		patch.rows.push_back( row );
		row.value = int32_t( value );
	}
	if ( patch.rows.empty() || IntegerResults::DigestRows( request.checkpoint, candidate ) != hints.digest )
	{
		return false;
	}
	std::sort( patch.rows.begin(), patch.rows.end(), []( const auto& a, const auto& b ) { return a.Id() < b.Id(); } );
	out = std::move( patch );
	return true;
}

} // namespace cb::net
