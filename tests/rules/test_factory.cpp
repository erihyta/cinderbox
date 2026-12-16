// Test-only driver for a public, independent population. Production and
// event effects come exclusively from the generated integer program.
#include "factory.h"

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
using namespace cb::factory_test;
using Clock = std::chrono::steady_clock;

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
