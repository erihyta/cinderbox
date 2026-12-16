#pragma once

// Opt-in driver. The graph definition supplies all production decisions.
// Only the test assertions and fault injection know the example's fields.
#include "rules.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace cb::chain_test
{
using namespace cb;
using namespace cb::rules;
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;
enum class Method { Poll, Scheduled, Calculated };
constexpr uint32_t hour = 216000;
constexpr size_t width = 100;

inline void Check( bool ok, const char* message )
{
	if ( !ok )
	{
		std::fprintf( stderr, "chains: %s\n", message );
		std::exit( 1 );
	}
}

inline Program Load( const Bytes& data )
{
	auto d = Decode( data );
	Check( d && d->program && d->program->copies == 2000 && d->program->interval == 60, "expected chains definition" );
	return std::move( *d->program );
}

struct World
{
	const Program& p;
	Method method;
	std::vector<State> rows;
	std::vector<uint32_t> due;
	std::vector<std::vector<uint32_t>> wheel;
	uint64_t skipped = 0;

	World( const Program& program, Method strategy )
		: p( program ), method( strategy ), rows( p.copies, p.Initial() )
	{
		if ( method == Method::Scheduled )
		{
			wheel.resize( p.interval );
		}
		for ( uint32_t i = 0; i < p.copies; ++i )
		{
			const uint32_t phase = i % p.interval;
			rows[i].tick = phase;
			if ( method == Method::Poll )
			{
				due.push_back( p.interval - phase );
			}
			if ( method == Method::Scheduled )
			{
				wheel[( p.interval - phase ) % p.interval].push_back( i );
			}
		}
	}

	void Step( uint32_t tick )
	{
		auto run = [&]( size_t i ) {
			Check( p.Advance( rows[i], tick + uint32_t( i ) % p.interval ) == Result::Applied, "due stage" );
		};
		if ( method == Method::Scheduled )
		{
			for ( auto i : wheel[tick % p.interval] )
			{
				run( i );
			}
		}
		else if ( method == Method::Poll )
		{
			for ( size_t i = 0; i < due.size(); ++i )
			{
				if ( tick == due[i] )
				{
					due[i] += p.interval;
					run( i );
				}
			}
		}
	}

	void Read( uint32_t tick )
	{
		for ( uint32_t i = 0; i < p.copies; ++i )
		{
			const auto local = tick + i % p.interval;
			if ( method == Method::Calculated )
			{
				uint32_t saved = 0;
				Check( p.Calculate( rows[i], local, &saved ) == Result::Applied, "elapsed stage" );
				skipped += saved;
			}
			else
			{
				rows[i].tick = local;
			}
		}
	}

	uint64_t Hash( uint64_t hash = kHashSeed ) const
	{
		for ( const auto& s : rows )
		{
			hash = HashBytes( hash, &s.tick, sizeof( s.tick ) );
			hash = HashBytes( hash, s.values.data(), p.fields.size() * sizeof( int32_t ) );
		}
		return hash;
	}

	Bytes Snapshot() const
	{
		Bytes data;
		ByteWriter out( data );
		for ( const auto& s : rows )
		{
			const auto row = p.Snapshot( s );
			out.WriteBytes( row.data(), row.size() );
		}
		return data;
	}

	bool Restore( const Bytes& data, uint32_t tick, uint64_t expected )
	{
		const size_t stride = p.Snapshot( p.Initial() ).size();
		if ( data.size() != rows.size() * stride || method != Method::Calculated )
		{
			return false;
		}
		World next( p, method );
		for ( uint32_t i = 0; i < p.copies; ++i )
		{
			const auto* b = data.data() + i * stride;
			const auto row = p.Restore( Bytes( b, b + stride ) );
			if ( !row || row->tick != tick + i % p.interval || row->sequence )
			{
				return false;
			}
			next.rows[i] = *row;
		}
		if ( next.Hash() != expected )
		{
			return false;
		}
		rows.swap( next.rows );
		return true;
	}
};

} // namespace cb::chain_test
