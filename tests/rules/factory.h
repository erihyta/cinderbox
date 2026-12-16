#pragma once

// Shared test fixture for the isolated benchmark and live ENet experiment.
// The generated program owns production and the effects of external events.
#include "rules.h"
#include "util.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace cb::factory_test
{
using namespace cb::rules;
using Bytes = std::vector<uint8_t>;
enum class Strategy { Poll, Scheduled, Calculated };
constexpr size_t groups = 100;
constexpr uint32_t period = 60, hour = 216000;
constexpr std::string_view names[] = { "dispatch", "stop", "start" };

inline void Check( bool ok, const char* message )
{
	if ( !ok )
	{
		std::fprintf( stderr, "factory: %s\n", message );
		std::exit( 1 );
	}
}

struct Message
{
	uint32_t tick, sequence;
	uint8_t group, action;

	void Encode( ByteWriter& out ) const
	{
		out.Write( tick );
		out.Write( sequence );
		out.Write( group );
		out.Write( action );
	}

	static Message DecodeEvent( ByteReader& in )
	{
		Message m{ in.Read<uint32_t>(), in.Read<uint32_t>(), in.Read<uint8_t>(), in.Read<uint8_t>() };
		Check( in.Ok() && m.group < groups && m.action < std::size( names ), "bad event" );
		return m;
	}
	bool operator==( const Message& ) const = default;
};

inline std::vector<Message> Workload( uint32_t through )
{
	std::vector<Message> events;
	for ( uint8_t g = 0; g < groups; ++g )
	{
		// Offset group deliveries by six ticks. The last group first
		// dispatches before the 40th second. Ties run after production.
		const uint32_t offset = 6u * g;
		const uint32_t interval = ( g >= 50 && g < 75 ) ? 7200 : 1800;
		for ( uint32_t t = interval + offset; t <= through; t += interval )
		{
			events.push_back( { t, 0, g, 0 } );
		}
		if ( g >= 75 )
		{
			for ( uint32_t t = 600 + offset; t <= through; t += 1800 )
			{
				events.push_back( { t, 0, g, 1 } );
				if ( t + 600 <= through )
				{
					events.push_back( { t + 600, 0, g, 2 } );
				}
			}
		}
	}
	std::sort( events.begin(), events.end(), []( const Message& a, const Message& b ) {
		return a.tick == b.tick ? a.group < b.group : a.tick < b.tick;
	} );
	for ( size_t i = 0; i < events.size(); ++i )
	{
		events[i].sequence = uint32_t( i + 1 );
	}
	return events;
}

inline Bytes Encode( const std::vector<Message>& events )
{
	Bytes bytes;
	ByteWriter out( bytes );
	for ( const auto& event : events )
	{
		event.Encode( out );
	}
	return bytes;
}

inline uint32_t Phase( size_t i )
{
	return uint32_t( i % period );
}

struct Population
{
	const Program& program;
	Strategy strategy;
	size_t width;
	std::vector<State> states;
	std::vector<uint32_t> next;
	std::vector<std::vector<uint32_t>> wheel;
	uint32_t sequence = 0;
	uint64_t visits = 0;
	uint8_t stored, shipped;

	Population( const Program& p, Strategy method, size_t perGroup )
		: program( p ), strategy( method ), width( perGroup ), states( groups * width, program.Initial() ),
		  stored( p.Find( "stored" ).value() ), shipped( p.Find( "shipped" ).value() )
	{
		if ( strategy == Strategy::Scheduled )
		{
			wheel.resize( period );
		}
		if ( strategy == Strategy::Poll )
		{
			next.resize( states.size() );
		}
		for ( uint32_t i = 0; i < states.size(); ++i )
		{
			states[i].tick = Phase( i );
			const uint32_t due = period - Phase( i );
			if ( !next.empty() )
			{
				next[i] = due;
			}
			if ( !wheel.empty() )
			{
				wheel[due % period].push_back( i );
			}
		}
	}

	size_t Storage() const
	{
		size_t bytes = sizeof( *this ) + states.capacity() * sizeof( State ) + next.capacity() * sizeof( uint32_t ) +
					   wheel.capacity() * sizeof( wheel.front() );
		for ( const auto& bucket : wheel )
		{
			bytes += bucket.capacity() * sizeof( uint32_t );
		}
		return bytes;
	}

	void Due( size_t i, uint32_t tick )
	{
		Check( program.Advance( states[i], tick + Phase( i ) ) == Result::Applied, "periodic work" );
	}

	void Step( uint32_t tick )
	{
		if ( strategy == Strategy::Poll )
		{
			// Give polling a cheap, contiguous due-time test. Avoid running
			// the interpreter or touching the 136-byte state on idle ticks.
			visits += next.size();
			for ( size_t i = 0; i < next.size(); ++i )
			{
				if ( next[i] == tick )
				{
					next[i] += period;
					Due( i, tick );
				}
			}
		}
		else if ( strategy == Strategy::Scheduled )
		{
			const auto& bucket = wheel[tick % period];
			visits += bucket.size();
			for ( const uint32_t i : bucket )
			{
				Due( i, tick );
			}
		}
	}

	void Sync( size_t i, uint32_t tick )
	{
		const uint32_t local = tick + Phase( i );
		if ( strategy == Strategy::Calculated )
		{
			++visits;
			Check( program.Calculate( states[i], local ) == Result::Applied, "calculation" );
		}
		else
		{
			// Step already processed all due boundaries.
			states[i].tick = local;
		}
	}

	void Deliver( const Message& m )
	{
		Check( m.sequence == sequence + 1, "event gap" );
		sequence = m.sequence;
		for ( size_t i = m.group * width; i < ( m.group + 1u ) * width; ++i )
		{
			Sync( i, m.tick );
			auto& s = states[i];
			Check( program.Event( s, s.tick, s.sequence + 1, names[m.action] ) == Result::Applied, "external event" );
		}
	}

	uint64_t ReadAll( uint32_t tick )
	{
		uint64_t total = 0;
		for ( size_t i = 0; i < states.size(); ++i )
		{
			Sync( i, tick );
			total += uint64_t( states[i].values[stored] ) + uint64_t( states[i].values[shipped] );
		}
		return total;
	}

	Bytes Join( uint32_t tick ) const
	{
		// Dense IDs are implicit. Each row is an ordinary durable snapshot.
		Bytes bytes;
		ByteWriter out( bytes );
		out.Write( tick );
		out.Write( sequence );
		out.Write( uint32_t( states.size() ) );
		for ( const auto& state : states )
		{
			const auto row = program.Snapshot( state );
			out.WriteBytes( row.data(), row.size() );
		}
		return bytes;
	}

	bool Restore( const Bytes& bytes, uint32_t tick )
	{
		ByteReader in( bytes.data(), bytes.size() );
		const auto at = in.Read<uint32_t>(), seq = in.Read<uint32_t>(), n = in.Read<uint32_t>();
		const size_t stride = program.Snapshot( program.Initial() ).size();
		if ( !in.Ok() || at != tick || n != states.size() || in.Remaining() != n * stride )
		{
			return false;
		}
		std::vector<State> recovered;
		recovered.reserve( n );
		for ( size_t i = 0; i < n; ++i )
		{
			const auto* data = in.Take( stride );
			const auto state = program.Restore( Bytes( data, data + stride ) );
			if ( !state || state->tick != tick + Phase( i ) )
			{
				return false;
			}
			recovered.push_back( *state );
		}
		for ( size_t i = 0; i < next.size(); ++i )
		{
			next[i] = tick + period - recovered[i].tick % period;
		}
		sequence = seq;
		states = std::move( recovered );
		return true;
	}
};

inline uint64_t Hash( uint64_t digest, const Population& world, size_t first, size_t count )
{
	for ( size_t i = first; i < first + count; ++i )
	{
		const auto& s = world.states[i];
		digest = HashBytes( digest, &s.tick, sizeof( s.tick ) );
		digest = HashBytes( digest, &s.sequence, sizeof( s.sequence ) );
		digest = HashBytes( digest, s.values.data(), world.program.fields.size() * sizeof( int32_t ) );
	}
	return digest;
}
} // namespace cb::factory_test
