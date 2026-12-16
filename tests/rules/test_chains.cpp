#include "chains.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
using namespace cb::chain_test;
using namespace cb::rules;

// A separate conservation check catches a consistently wrong declaration
// even when all execution strategies agree.
std::array<uint64_t, 3> Totals( const World& w )
{
	const auto& p = w.p;
	const auto made = p.Find( "made" ).value(), raw = p.Find( "raw" ).value(), stock = p.Find( "stock" ).value();
	const auto a = p.Find( "pressTicks" ).value(), b = p.Find( "cutterTicks" ).value();
	const auto x = p.Find( "plates" ).value(), y = p.Find( "strips" ).value();
	std::array<uint64_t, 3> total{};
	for ( const auto& row : w.rows )
	{
		const auto& v = row.values;
		Check( v[made] == v[raw] + v[stock] + ( v[a] > 0 ) + ( v[b] > 0 ) + v[x] + v[y], "conservation" );
		total[0] += uint32_t( v[made] );
		total[1] += uint32_t( v[x] );
		total[2] += uint32_t( v[y] );
	}
	return total;
}

void Verify( const Program& p )
{
	World poll( p, Method::Poll ), scheduled( p, Method::Scheduled ), calculated( p, Method::Calculated );
	auto reference = p.Initial();
	for ( uint32_t t = 1; t <= 7500; ++t )
	{
		poll.Step( t );
		scheduled.Step( t );
		Check( p.Advance( reference, t ) == Result::Applied, "single step" );
		auto probe = p.Initial();
		Check( p.Calculate( probe, t ) == Result::Applied && probe == reference, "cycle probe" );
		if ( t == 180 )
		{
			Check( probe.values[p.Find( "pressTicks" ).value()] == 2 &&
				   probe.values[p.Find( "cutterTicks" ).value()] == 0, "contested input priority" );
		}
		if ( t == 719 || t == 3600 || t == 7500 )
		{
			for ( auto* world : { &poll, &scheduled, &calculated } )
			{
				world->Read( t );
				Totals( *world );
			}
			Check( poll.rows == scheduled.rows && poll.rows == calculated.rows &&
				   poll.rows.front() == reference, "population mismatch" );
		}
	}
	Check( calculated.skipped > 0, "cycle search never accelerated" );
	// Restored non-default states can have a different transient before
	// settling into a cycle. Exercise every legal buffer and timer value.
	for ( uint8_t i = 0; i < p.fields.size(); ++i )
	{
		const auto& f = p.fields[i];
		for ( int32_t value = f.low; value <= std::min( 12, f.high ); ++value )
		{
			auto slow = p.Initial();
			slow.tick = 17;
			slow.values[i] = value;
			auto fast = slow;
			const auto result = p.Advance( slow, 215399 );
			Check( p.Calculate( fast, 215399 ) == result && fast == slow, "non-default cycle" );
		}
	}
	std::puts( "Connected graph matched single-step execution, conserved inputs and respected contention." );
}

void Benchmark( const Program& p, std::string_view name, uint32_t cadence )
{
	const auto method = name == "poll" ? Method::Poll : name == "scheduled" ? Method::Scheduled : Method::Calculated;
	World w( p, method );
	std::vector<double> samples( hour );
	double work = 0, maxRead = 0;
	uint64_t digest = kHashSeed;
	auto update = [&]( World& world, uint32_t t ) {
		world.Step( t );
		if ( t % cadence == 0 )
		{
			world.Read( t );
		}
	};
	{
		World warm( p, method );
		for ( uint32_t t = 1; t <= 3600; ++t )
		{
			update( warm, t );
		}
	}
	for ( uint32_t t = 1; t <= hour; ++t )
	{
		const auto begin = Clock::now();
		update( w, t );
		const double us = std::chrono::duration<double, std::micro>( Clock::now() - begin ).count();
		samples[t - 1] = us;
		work += us;
		if ( t % cadence == 0 )
		{
			digest = w.Hash( digest );
			maxRead = std::max( maxRead, us );
		}
	}
	auto [made, a, b] = Totals( w );
	Check( made == 5400000 && a && b, "unexpected totals" );
	unsigned long long mask = 0;
#ifdef _WIN32
	DWORD_PTR process = 0, systemMask = 0;
	Check( GetProcessAffinityMask( GetCurrentProcess(), &process, &systemMask ), "affinity" );
	mask = process;
#endif
	std::sort( samples.begin(), samples.end() );
	std::puts( "method,read_ticks,work_ms,p99_us,max_read_us,max_us,skipped,inputs,plates,strips,digest,final_hash,affinity" );
	std::printf( "%s,%u,%.3f,%.2f,%.2f,%.2f,%llu,%llu,%llu,%llu,%016llx,%016llx,%llu\n", name.data(), cadence,
				 work / 1000, samples[hour * 99 / 100 - 1], maxRead, samples.back(), (unsigned long long)w.skipped,
				 (unsigned long long)made, (unsigned long long)a, (unsigned long long)b, (unsigned long long)digest,
				 (unsigned long long)w.Hash(), mask );
}

} // namespace

int main( int argc, char** argv )
{
	Check( argc == 2 || argc == 4, "usage: cb_chains RULES [poll|scheduled|calculated 60|3600]" );
	std::ifstream input( argv[1], std::ios::binary );
	const auto p = Load( Bytes{ std::istreambuf_iterator<char>( input ), {} } );
	if ( argc == 2 )
	{
		Verify( p );
		return 0;
	}
	const std::string_view name = argv[2], cadence = argv[3];
	Check( name == "poll" || name == "scheduled" || name == "calculated", "bad method" );
	Check( cadence == "60" || cadence == "3600", "bad cadence" );
	Benchmark( p, name, cadence == "60" ? 60u : 3600u );
}
