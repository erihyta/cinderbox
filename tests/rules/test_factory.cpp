// Test-only driver for a public, independent population. Production and
// event effects come exclusively from the generated integer program.
#include "rules.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace
{
using namespace cb;
using namespace cb::rules;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;
enum class Strategy { Poll, Scheduled, Calculated };
constexpr size_t groups = 100;
constexpr uint32_t period = 60, hour = 216000;
constexpr std::string_view names[] = { "dispatch", "stop", "start" };

void Check( bool ok, const char* message )
{
	if ( !ok )
	{
		std::fprintf( stderr, "factory: %s\n", message );
		std::exit( 1 );
	}
}

double CpuMs()
{
#ifdef _WIN32
	FILETIME created, exited, kernel, user;
	Check( GetProcessTimes( GetCurrentProcess(), &created, &exited, &kernel, &user ), "process times" );
	auto ms = []( FILETIME t ) { return double( ( uint64_t( t.dwHighDateTime ) << 32 ) | t.dwLowDateTime ) / 10000.0; };
	return ms( kernel ) + ms( user );
#else
	return double( std::clock() ) * 1000.0 / CLOCKS_PER_SEC;
#endif
}

size_t PeakKiB()
{
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS info{};
	Check( GetProcessMemoryInfo( GetCurrentProcess(), &info, sizeof( info ) ), "process memory" );
	return size_t( info.PeakWorkingSetSize / 1024 );
#else
	rusage usage{};
	getrusage( RUSAGE_SELF, &usage );
#ifdef __APPLE__
	return size_t( usage.ru_maxrss ) / 1024;
#else
	return size_t( usage.ru_maxrss );
#endif
#endif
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

std::vector<Message> Workload( uint32_t through )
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

Bytes Encode( const std::vector<Message>& events )
{
	Bytes bytes;
	ByteWriter out( bytes );
	for ( const auto& event : events )
	{
		event.Encode( out );
	}
	return bytes;
}

uint32_t Phase( size_t i )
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

uint64_t Hash( uint64_t digest, const Population& world, size_t first, size_t count )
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

void Verify( const Program& p )
{
	constexpr uint32_t end = 7500, joinAt = 3743;
	const auto workload = Workload( end );
	const auto wire = Encode( workload );
	ByteReader in( wire.data(), wire.size() );
	std::vector<Population> worlds;
	for ( auto strategy : { Strategy::Poll, Strategy::Scheduled, Strategy::Calculated } )
	{
		worlds.emplace_back( p, strategy, 2 );
	}
	auto expected = worlds.front().states;
	size_t index = 0;
	for ( uint32_t t = 1; t <= end; ++t )
	{
		for ( auto& w : worlds )
		{
			w.Step( t );
		}
		for ( auto& s : expected )
		{
			Check( p.Advance( s, s.tick + 1 ) == Result::Applied, "reference step" );
		}
		while ( index < workload.size() && workload[index].tick == t )
		{
			const auto m = Message::DecodeEvent( in );
			Check( m == workload[index++], "wire event" );
			for ( auto& w : worlds )
			{
				w.Deliver( m );
			}
			for ( size_t i = 2u * m.group; i < 2u * m.group + 2; ++i )
			{
				auto& s = expected[i];
				Check( p.Event( s, s.tick, s.sequence + 1, names[m.action] ) == Result::Applied, "reference event" );
			}
		}
		for ( auto& w : worlds )
		{
			// Probe a copy, leaving the real elapsed-time intervals intact.
			for ( size_t i = 0; i < expected.size(); ++i )
			{
				State probe = w.states[i];
				if ( w.strategy == Strategy::Calculated )
				{
					Check( p.Calculate( probe, t + Phase( i ) ) == Result::Applied, "probe" );
				}
				else
				{
					probe.tick = t + Phase( i );
				}
				Check( probe == expected[i], "per-tick divergence" );
			}
			if ( t == joinAt )
			{
				w.ReadAll( t );
				auto image = w.Join( t );
				Population late( p, w.strategy, w.width );
				Check( late.Restore( image, t ) && late.states == expected, "mid-cycle join" );
				image.pop_back();
				Check( !late.Restore( image, t ) && late.states == expected, "truncated repair" );
				// Make the fresh population do the remaining work.
				w.states.swap( late.states );
				w.next.swap( late.next );
				w.wheel.swap( late.wheel );
				w.sequence = late.sequence;
			}
		}
	}
	Check( in.AtEnd() && index == workload.size(), "event count" );
	std::puts( "All strategies matched the single-step reference, including a fresh mid-cycle join." );
}

double Us( Clock::duration d )
{
	return std::chrono::duration<double, std::micro>( d ).count();
}

void Benchmark( const Program& p, size_t ruleBytes, Strategy strategy, bool observer, uint32_t readEvery )
{
	constexpr size_t width = 100;
	constexpr uint32_t joinAt = hour / 2 + 17;
	const auto events = Workload( hour );
	const auto wire = Encode( events );
	// Warm code and data using a throwaway population. Never reuse its state.
	{
		Population warm( p, strategy, width );
		for ( uint32_t tick = 1; tick <= 1200; ++tick )
		{
			warm.Step( tick );
			if ( tick % period == 0 )
			{
				warm.ReadAll( tick );
			}
		}
	}
	Population w( p, strategy, width );
	Bytes sent;
	sent.reserve( wire.size() );
	ByteWriter writer( sent );
	ByteReader reader( wire.data(), wire.size() );
	std::vector<double> samples( hour );
	double totalUs = 0, worstRead = 0, joinUs = 0;
	uint64_t digest = kHashSeed, joined = 0, total = 0;
	size_t index = 0, joinBytes = 0;
	const double cpuStart = CpuMs();
	for ( uint32_t tick = 1; tick <= hour; ++tick )
	{
		const bool read = tick % readEvery == 0 || tick == joinAt;
		const size_t first = index;
		const auto start = Clock::now();
		w.Step( tick );
		while ( index < events.size() && events[index].tick == tick )
		{
			// Both processes use the same arrival schedule. The observer
			// gets the payload only through the serialized stream.
			const Message m = observer ? Message::DecodeEvent( reader ) : events[index];
			if ( !observer )
			{
				m.Encode( writer );
			}
			Check( m.tick == tick, "event tick" );
			w.Deliver( m );
			++index;
		}
		if ( read )
		{
			total = w.ReadAll( tick );
		}
		const auto elapsed = Us( Clock::now() - start );
		samples[tick - 1] = elapsed;
		totalUs += elapsed;
		// Validation and one-off join work are outside timed tick samples.
		for ( size_t e = first; e < index; ++e )
		{
			digest = Hash( digest, w, events[e].group * width, width );
		}
		if ( read )
		{
			worstRead = std::max( worstRead, elapsed );
			digest = Hash( digest, w, 0, w.states.size() );
		}
		if ( tick == joinAt )
		{
			const auto encodeStart = Clock::now();
			const auto image = w.Join( tick );
			const auto decodeStart = Clock::now();
			joinUs = Us( decodeStart - encodeStart );
			if ( observer )
			{
				Check( w.Restore( image, tick ), "restore" );
				joinUs = Us( Clock::now() - decodeStart );
			}
			joined = HashBytes( kHashSeed, image.data(), image.size() );
			joinBytes = image.size();
		}
	}
	const double cpuMs = CpuMs() - cpuStart;
	Check( index == events.size() && ( observer ? reader.AtEnd() : sent == wire ), "stream mismatch" );
	Check( total == 27000000, "unexpected production" );
	const auto final = Hash( kHashSeed, w, 0, w.states.size() );
	unsigned long long mask = 0;
#ifdef _WIN32
	DWORD_PTR processMask = 0, systemMask = 0;
	Check( GetProcessAffinityMask( GetCurrentProcess(), &processMask, &systemMask ), "affinity" );
	mask = processMask;
#endif
	std::sort( samples.begin(), samples.end() );
	auto pct = [&]( unsigned n ) { return samples[( samples.size() * n - 1 ) / 100]; };
	std::puts( "strategy,role,read_ticks,ticks,machines,units,visits,work_ms,cpu_ms,mean_us,p50_us,p95_us,p99_us,max_us,"
			   "max_read_us,storage_bytes,peak_kib,definition_bytes,events,event_bytes,join_bytes,join_us,digest,join_hash,final_hash,affinity" );
	std::printf( "%s,%s,%u,%u,%zu,%llu,%llu,%.3f,%.3f,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%zu,%zu,%zu,%zu,%zu,%zu,%.3f,%016llx,%016llx,%016llx,%llu\n",
				 strategy == Strategy::Poll ? "poll" : strategy == Strategy::Scheduled ? "scheduled" : "calculated",
				 observer ? "observer" : "server", readEvery, hour, w.states.size(), (unsigned long long)total,
				 (unsigned long long)w.visits, totalUs / 1000, cpuMs, totalUs / hour, pct( 50 ), pct( 95 ), pct( 99 ),
				 samples.back(), worstRead, w.Storage(), PeakKiB(), ruleBytes, events.size(), wire.size(), joinBytes,
				 joinUs, (unsigned long long)digest, (unsigned long long)joined, (unsigned long long)final, mask );
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 2 || argc == 5, "usage: cb_factory RULES [poll|scheduled|calculated server|observer 60|3600]" );
	std::ifstream input( argv[1], std::ios::binary );
	const Bytes bytes{ std::istreambuf_iterator<char>( input ), {} };
	const auto defs = Decode( bytes );
	Check( defs && defs->program && defs->program->CanCalculate(), "expected an eligible program" );
	const auto& p = *defs->program;
	Check( p.Find( "stored" ) && p.Find( "shipped" ) && p.jobs.front().period == period, "unexpected workload" );
	if ( argc == 2 )
	{
		Verify( p );
		return 0;
	}
	const std::string_view method = argv[2], role = argv[3], interval = argv[4];
	Check( method == "poll" || method == "scheduled" || method == "calculated", "unknown strategy" );
	Check( role == "server" || role == "observer", "unknown role" );
	Check( interval == "60" || interval == "3600", "unknown observation interval" );
	Benchmark( p, bytes.size(), method == "poll" ? Strategy::Poll : method == "scheduled" ? Strategy::Scheduled : Strategy::Calculated,
			   role == "observer", interval == "60" ? 60u : 3600u );
}
