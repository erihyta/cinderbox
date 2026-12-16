// Test-only bounded recovery. The server owns the random input stream.
// Timing runs deliver the same bytes synchronously without socket waits.
#include "chain_link.h"
#include "measure.h"

#include <bit>

namespace
{
using namespace cb;
using namespace cb::chain_test;
using namespace cb::rules;
constexpr unsigned blocks = 20, visible = 5, nodes = 5, rate = 60, maxInputs = 32;
constexpr unsigned span = 16, cases = 8;
constexpr unsigned delays[cases] = { 1, 2, 4, 8, 12, 4, 4, 4 };
constexpr std::string_view actions[] = { "stop", "start", "disconnect", "connect", "supply", "dispatch" };
constexpr std::string_view policies[] = { "full", "original", "block", "replay2", "replay8" };
using Block = std::array<State, width>;
using Hashes = std::array<uint64_t, nodes>;

struct Input
{
	uint32_t tick, sequence;
	uint16_t id;
	uint8_t op;

	void Write( ByteWriter& out ) const
	{
		out.Write( tick );
		out.Write( sequence );
		out.Write( id );
		out.Write( op );
	}
	static Input Read( ByteReader& in )
	{
		return { in.Read<uint32_t>(), in.Read<uint32_t>(), in.Read<uint16_t>(), in.Read<uint8_t>() };
	}
};

// Reproducible server-only player trace. The observer receives neither
// seed nor hidden events. Same-tick operations keep their generated order.
struct Trace
{
	uint32_t rng;
	uint64_t hash = kHashSeed;
	uint32_t Next()
	{
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return rng;
	}

	std::vector<Input> Frame( unsigned second )
	{
		const unsigned phase = second % span, scenario = second / span % cases;
		std::vector<Input> inputs;
		auto add = [&]( uint16_t id ) {
			inputs.push_back( { ( second - 1 ) * rate + 1 + Next() % rate, 0, id, uint8_t( Next() % std::size( actions ) ) } );
		};
		for ( int i = 0; i < 80; ++i )
		{
			add( uint16_t( Next() % ( blocks * width ) ) );
		}
		// Exercise the disputed line even during withdrawal. One burst
		// per eight reports exceeds the retained per-second input cap.
		add( 0 );
		if ( scenario == 5 && phase == 2 )
		{
			for ( unsigned i = 0; i <= maxInputs; ++i )
			{
				add( uint16_t( Next() % width ) );
			}
		}
		std::stable_sort( inputs.begin(), inputs.end(), []( const Input& a, const Input& b ) { return a.tick < b.tick; } );
		return inputs;
	}
};

struct Schema
{
	Program p;
	std::array<std::vector<size_t>, nodes> columns;

	explicit Schema( const Bytes& rules ) : p( Load( rules ) )
	{
		std::vector<std::string> names;
		for ( size_t j = 0; j < p.fields.size(); ++j )
		{
			const auto& name = p.fields[j].node;
			const size_t index = size_t( std::find( names.begin(), names.end(), name ) - names.begin() );
			if ( index == names.size() )
			{
				names.push_back( name );
			}
			Check( index < nodes, "unexpected node" );
			columns[index].push_back( j );
		}
		Check( names.size() == nodes && p.Find( "clock" ), "wrong layout" );
	}

	bool Apply( Block& b, const Input& e ) const
	{
		return e.op < std::size( actions ) &&
			   p.Event( b[e.id % width], e.tick + e.id % rate, e.sequence, actions[e.op] ) == Result::Applied;
	}

	void Advance( Block& b, unsigned id, unsigned second, bool observer ) const
	{
		for ( size_t i = 0; i < width; ++i )
		{
			const auto tick = second * rate + uint32_t( ( id * width + i ) % rate );
			const auto r = observer ? p.Calculate( b[i], tick ) : p.Advance( b[i], tick );
			Check( r == Result::Applied, "advance" );
		}
	}

	uint64_t Digest( const Block& b ) const
	{
		uint64_t hash = kHashSeed;
		for ( const auto& row : b )
		{
			hash = HashBytes( hash, &row.tick, sizeof( row.tick ) );
			hash = HashBytes( hash, &row.sequence, sizeof( row.sequence ) );
			hash = HashBytes( hash, row.values.data(), p.fields.size() * sizeof( int32_t ) );
		}
		return hash;
	}

	Hashes Groups( const Block& b ) const
	{
		Hashes result;
		result.fill( kHashSeed );
		for ( unsigned n = 0; n < nodes; ++n )
		{
			for ( const auto& s : b )
			{
				for ( auto j : columns[n] )
				{
					result[n] = HashBytes( result[n], &s.values[j], sizeof( int32_t ) );
				}
			}
		}
		return result;
	}

	// Full block snapshots include event sequences. A node correction
	// relies on the checkpoint sequence and is verified before commit.
	void Write( ByteWriter& out, const Block& b, unsigned mask = 0 ) const
	{
		for ( const auto& s : b )
		{
			if ( !mask )
			{
				out.Write( s.sequence );
				out.WriteBytes( s.values.data(), p.fields.size() * sizeof( int32_t ) );
				continue;
			}
			for ( unsigned n = 0; n < nodes; ++n )
			{
				if ( mask & ( 1u << n ) )
				{
					for ( auto j : columns[n] )
					{
						out.Write( s.values[j] );
					}
				}
			}
		}
	}

	bool Read( ByteReader& in, Block& b, unsigned id, unsigned second, unsigned mask = 0 ) const
	{
		for ( size_t i = 0; i < width; ++i )
		{
			auto& s = b[i];
			if ( !mask )
			{
				s.tick = second * rate + uint32_t( ( id * width + i ) % rate );
				s.sequence = in.Read<uint32_t>();
				for ( size_t j = 0; j < p.fields.size(); ++j )
				{
					s.values[j] = in.Read<int32_t>();
				}
			}
			else
			{
				for ( unsigned n = 0; n < nodes; ++n )
				{
					if ( mask & ( 1u << n ) )
					{
						for ( auto j : columns[n] )
						{
							s.values[j] = in.Read<int32_t>();
						}
					}
				}
			}
			for ( size_t j = 0; j < p.fields.size(); ++j )
			{
				if ( s.values[j] < p.fields[j].low || s.values[j] > p.fields[j].high )
				{
					return false;
				}
			}
		}
		return in.Ok();
	}
};

struct Cost
{
	double us = 0;
	uint64_t cycles = 0;
};

struct Metrics
{
	uint64_t frames = 0, entries = 0, up = 0, down = 0, delivered = 0, inputs = 0, replayed = 0;
	unsigned expired = 0, overflow = 0, stale = 0, retries = 0, accepted = 0;
	Cost serverWork, observerWork;
};

struct Timer
{
	static uint64_t Cycles()
	{
#ifdef _WIN32
		ULONG64 cycles = 0;
		Check( QueryThreadCycleTime( GetCurrentThread(), &cycles ), "thread cycle count" );
		return cycles;
#else
		return 0;
#endif
	}
	Cost& total;
	uint64_t before = Cycles();
	Clock::time_point start = Clock::now();
	~Timer()
	{
		total.us += std::chrono::duration<double, std::micro>( Clock::now() - start ).count();
		total.cycles += Cycles() - before;
	}
};

struct History
{
	unsigned limit;
	std::vector<Block> snapshots;
	std::vector<Hashes> hashes;

	explicit History( std::string_view policy )
		: limit( policy == "replay2" ? 2u : policy == "replay8" ? 8u : 0u ),
		  snapshots( limit ? blocks * ( limit + 1 ) : 0 ),
		  hashes( policy == "original" ? blocks * 13 : 0 ) {}

	size_t BytesUsed() const
	{
		return snapshots.capacity() * sizeof( Block ) + hashes.capacity() * sizeof( Hashes );
	}

	void Save( const Schema& schema, const std::vector<Block>& world, unsigned now )
	{
		if ( limit )
		{
			std::copy( world.begin(), world.end(), snapshots.begin() + ( now % ( limit + 1 ) ) * blocks );
		}
		if ( !hashes.empty() )
		{
			for ( unsigned i = 0; i < blocks; ++i )
			{
				hashes[( now % 13 ) * blocks + i] = schema.Groups( world[i] );
			}
		}
	}
};

struct Journal
{
	std::unique_ptr<Block> base;
	std::vector<Input> log;
	unsigned limit, saved = 0;
	uint64_t expected = 0;
	bool valid = false;

	explicit Journal( unsigned seconds )
		: base( seconds ? std::make_unique<Block>() : nullptr ), log( seconds * maxInputs ), limit( seconds ) {}

	size_t BytesUsed() const { return ( base ? sizeof( Block ) : 0 ) + log.capacity() * sizeof( Input ); }

	void Clear()
	{
		if ( base )
		{
			*base = {};
			std::fill_n( log.begin(), saved, Input{} );
		}
		valid = false;
		saved = 0;
		expected = 0;
	}
};

struct Request
{
	uint32_t at, epoch;
	uint8_t id;

	void Write( ByteWriter& w ) const
	{
		w.Write( at );
		w.Write( epoch );
		w.Write( id );
	}
	static Request Read( ByteReader& r )
	{
		return { r.Read<uint32_t>(), r.Read<uint32_t>(), r.Read<uint8_t>() };
	}
	bool operator==( const Request& ) const = default;
};

enum class Reply : uint8_t { Full, BlockNow, GroupNow, Replay, Retired };

struct Experiment
{
	Link* link;
	std::string_view policy;
	Trace trace;
	Metrics m;
	Schema server, client;
	History history;
	Journal journal;
	std::vector<Block> world = std::vector<Block>( blocks );
	std::array<std::unique_ptr<Block>, blocks> view;
	std::array<uint32_t, blocks> serverEpoch{}, clientEpoch{};
	std::array<uint64_t, blocks> expected{};
	unsigned now = 0, due = 0;
	Request report{};
	Bytes pending;
	uint64_t digest = kHashSeed;

	Experiment( Link* wire, std::string_view mode, unsigned seed, const Bytes& definition )
		: link( wire ), policy( mode ), trace{ seed }, server( definition ),
		  client( wire ? wire->Down( definition ) : definition ), history( mode ), journal( history.limit )
	{
		m.frames = definition.size();
		for ( unsigned i = 0; i < blocks; ++i )
		{
			world[i].fill( server.p.Initial() );
			server.Advance( world[i], i, 0, false );
		}
	}

	// Rotate four blocks. Occasionally the disputed fifth block leaves
	// and re-enters either before or after the delayed request arrives.
	uint32_t Visible() const
	{
		const unsigned scenario = now / span % cases, phase = now % span;
		const bool away = ( scenario == 6 && phase >= 2 && phase < 4 ) ||
						  ( scenario == 7 && phase >= 2 && phase < 6 );
		uint32_t mask = away ? 0u : 1u;
		for ( unsigned i = 0; i < visible - 1 + unsigned( away ); ++i )
		{
			mask |= 1u << ( 1 + ( ( now + 13 ) / span + i ) % ( blocks - 1 ) );
		}
		return mask;
	}

	Bytes Publish()
	{
		auto inputs = trace.Frame( now );
		const uint32_t mask = Visible();
		Bytes bytes;
		ByteWriter out( bytes );
		out.Write( now );
		out.Write( mask );
		Bytes delivered;
		ByteWriter events( delivered );
		for ( auto& e : inputs )
		{
			const auto i = e.id / width;
			e.sequence = world[i][e.id % width].sequence + 1;
			Check( server.Apply( world[i], e ), "server input" );
			if ( ( mask & ( 1u << i ) ) && serverEpoch[i] )
			{
				e.Write( events );
				++m.delivered;
			}
			trace.hash = HashBytes( trace.hash, &e.tick, sizeof( e.tick ) );
			trace.hash = HashBytes( trace.hash, &e.id, sizeof( e.id ) );
			trace.hash = HashBytes( trace.hash, &e.op, sizeof( e.op ) );
			++m.inputs;
		}
		out.WriteBlob( delivered );
		for ( unsigned i = 0; i < blocks; ++i )
		{
			server.Advance( world[i], i, now, false );
			if ( !( mask & ( 1u << i ) ) )
			{
				serverEpoch[i] = 0;
				continue;
			}
			out.Write( server.Digest( world[i] ) );
			if ( !serverEpoch[i] )
			{
				serverEpoch[i] = now;
				const auto before = bytes.size();
				server.Write( out, world[i] );
				m.entries += bytes.size() - before;
			}
		}
		if ( history.limit || !history.hashes.empty() )
		{
			Timer measure{ m.serverWork };
			history.Save( server, world, now );
		}
		m.frames += bytes.size();
		return bytes;
	}

	void Detect( unsigned id )
	{
		Timer measure{ m.observerWork };
		Check( pending.empty(), "overlapping report" );
		report = { now, clientEpoch[id], uint8_t( id ) };
		due = now + delays[now / span % cases];
		ByteWriter out( pending );
		report.Write( out );
		if ( journal.base || policy == "original" )
		{
			out.Write( client.Groups( *view[id] ) );
		}
		if ( journal.base )
		{
			*journal.base = *view[id];
			journal.expected = expected[id];
			journal.valid = true;
		}
	}

	void Consume( const Bytes& data )
	{
		ByteReader in( data.data(), data.size() );
		Check( in.Read<uint32_t>() == now, "frame order" );
		const auto mask = in.Read<uint32_t>();
		Check( std::popcount( mask ) == int( visible ) && !( mask >> blocks ), "bad visibility set" );
		if ( journal.valid && ( !( mask & ( 1u << report.id ) ) || now - report.at > journal.limit ) )
		{
			Timer measure{ m.observerWork };
			journal.Clear();
		}
		Bytes events;
		in.ReadBlob( events );
		ByteReader stream( events.data(), events.size() );
		unsigned count = 0;
		while ( !stream.AtEnd() )
		{
			const auto e = Input::Read( stream );
			const auto i = e.id / width;
			Check( stream.Ok() && i < blocks && view[i] && ( mask & ( 1u << i ) ) &&
				   e.tick > ( now - 1 ) * rate && e.tick <= now * rate &&
				   client.Apply( *view[i], e ), "invalid, hidden or missing input" );
			if ( journal.valid && i == report.id )
			{
				Timer measure{ m.observerWork };
				if ( ++count > maxInputs || journal.saved >= journal.log.size() )
				{
					++m.overflow;
					journal.Clear();
				}
				else
				{
					journal.log[journal.saved++] = e;
				}
			}
		}
		for ( unsigned i = 0; i < blocks; ++i )
		{
			if ( !( mask & ( 1u << i ) ) )
			{
				view[i].reset();
				clientEpoch[i] = 0;
				expected[i] = 0;
				continue;
			}
			expected[i] = in.Read<uint64_t>();
			if ( !view[i] )
			{
				auto fresh = std::make_unique<Block>();
				Check( client.Read( in, *fresh, i, now ) && client.Digest( *fresh ) == expected[i], "entry snapshot" );
				view[i] = std::move( fresh );
				clientEpoch[i] = now;
			}
			else
			{
				client.Advance( *view[i], i, now, true );
			}
			if ( i == 0 && now % span == 1 )
			{
				auto& value = view[i]->front().values[client.p.Find( "clock" ).value()];
				value = ( value + 9 ) % 12;
			}
			if ( client.Digest( *view[i] ) != expected[i] )
			{
				if ( pending.empty() )
				{
					Detect( i );
				}
				Check( report.id == i && report.epoch == clientEpoch[i], "unexpected divergence" );
			}
		}
		Check( in.Ok() && in.AtEnd(), "extra or missing frame data" );
	}

	Bytes Respond( const Bytes& data, bool reset )
	{
		Timer measure{ m.serverWork };
		ByteReader in( data.data(), data.size() );
		const Request req = Request::Read( in );
		Check( in.Ok() && req.id < blocks && req.at <= now && req.epoch && req.epoch <= req.at, "bad request" );
		const bool current = req.epoch == serverEpoch[req.id];
		const auto age = now - req.at;
		auto kind = !reset && policy == "full" ? Reply::Full : Reply::BlockNow;
		unsigned mask = 0;
		if ( !reset && ( history.limit || policy == "original" ) )
		{
			const auto received = in.Read<Hashes>();
			if ( current && ( history.limit ? age <= history.limit : age <= 12 ) )
			{
				const auto known = history.limit ?
					server.Groups( history.snapshots[( req.at % ( history.limit + 1 ) ) * blocks + req.id] ) :
					history.hashes[( req.at % 13 ) * blocks + req.id];
				for ( unsigned n = 0; n < nodes; ++n )
				{
					if ( received[n] != known[n] )
					{
						mask |= 1u << n;
					}
				}
				if ( mask )
				{
					kind = history.limit ? Reply::Replay : Reply::GroupNow;
				}
			}
			else if ( current )
			{
				++m.expired;
			}
		}
		Check( in.Ok() && in.AtEnd(), "bad report size" );
		if ( !current )
		{
			kind = Reply::Retired;
		}
		Bytes dataOut;
		ByteWriter out( dataOut );
		req.Write( out );
		out.Write( now );
		out.Write( kind );
		if ( kind == Reply::Full )
		{
			for ( unsigned i = 0; i < blocks; ++i )
			{
				if ( serverEpoch[i] )
				{
					server.Write( out, world[i] );
				}
			}
		}
		else if ( kind == Reply::BlockNow )
		{
			server.Write( out, world[req.id] );
		}
		else if ( kind != Reply::Retired )
		{
			out.Write( uint8_t( mask ) );
			const Block& source = kind == Reply::GroupNow ? world[req.id] :
				history.snapshots[( req.at % ( history.limit + 1 ) ) * blocks + req.id];
			server.Write( out, source, mask );
		}
		return dataOut;
	}

	bool Install( const Bytes& data )
	{
		Timer measure{ m.observerWork };
		ByteReader in( data.data(), data.size() );
		const auto req = Request::Read( in );
		if ( req != report || in.Read<uint32_t>() != now )
		{
			return false;
		}
		const auto kind = in.Read<Reply>();
		Check( in.Ok(), "short repair" );
		if ( clientEpoch[req.id] != req.epoch )
		{
			if ( kind != Reply::Retired || !in.AtEnd() || journal.valid )
			{
				return false;
			}
			++m.stale;
			return true;
		}
		if ( kind == Reply::Full )
		{
			std::array<std::unique_ptr<Block>, blocks> candidate;
			for ( unsigned i = 0; i < blocks; ++i )
			{
				if ( view[i] )
				{
					candidate[i] = std::make_unique<Block>();
					if ( !client.Read( in, *candidate[i], i, now ) || client.Digest( *candidate[i] ) != expected[i] )
					{
						return false;
					}
				}
			}
			if ( !in.AtEnd() )
			{
				return false;
			}
			view.swap( candidate );
			return true;
		}
		const auto id = req.id;
		Block candidate{};
		if ( kind == Reply::BlockNow )
		{
			if ( !client.Read( in, candidate, id, now ) )
			{
				return false;
			}
		}
		else
		{
			const auto mask = in.Read<uint8_t>();
			const bool replay = kind == Reply::Replay;
			if ( !mask || mask >> nodes || ( replay ? !journal.valid : kind != Reply::GroupNow ) )
			{
				return false;
			}
			candidate = replay ? *journal.base : *view[id];
			if ( !client.Read( in, candidate, id, replay ? req.at : now, mask ) )
			{
				return false;
			}
			if ( replay )
			{
				if ( client.Digest( candidate ) != journal.expected )
				{
					return false;
				}
				for ( unsigned i = 0; i < journal.saved; ++i )
				{
					const auto& e = journal.log[i];
					if ( e.id / width != id || !client.Apply( candidate, e ) )
					{
						return false;
					}
				}
				client.Advance( candidate, id, now, true );
				m.replayed += journal.saved;
			}
		}
		if ( !in.AtEnd() || client.Digest( candidate ) != expected[id] )
		{
			return false;
		}
		*view[id] = candidate;
		return true;
	}

	bool Exchange( const Bytes& request, bool reset )
	{
		m.up += request.size();
		auto reply = Respond( link ? link->Up( request ) : request, reset );
		m.down += reply.size();
		if ( link )
		{
			reply = link->Down( reply );
		}
		return Install( reply );
	}

	void Step()
	{
		++now;
		auto frame = Publish();
		if ( link )
		{
			frame = link->Down( frame );
		}
		Consume( frame );
		if ( now == due )
		{
			Check( !pending.empty(), "lost pending report" );
			if ( !Exchange( pending, false ) )
			{
				++m.retries;
				Bytes reset;
				ByteWriter out( reset );
				report.Write( out );
				Check( Exchange( reset, true ), "connected block fallback" );
			}
			else if ( clientEpoch[report.id] == report.epoch )
			{
				++m.accepted;
			}
			pending.clear();
			if ( journal.valid )
			{
				Timer measure{ m.observerWork };
				journal.Clear();
			}
		}

		// Test oracle only. Never use these comparisons to choose repairs.
		Check( clientEpoch == serverEpoch, "visibility mismatch" );
		for ( unsigned i = 0; i < blocks; ++i )
		{
			Check( bool( view[i] ) == bool( serverEpoch[i] ), "hidden rows retained" );
			if ( view[i] && ( pending.empty() || i != report.id || report.epoch != clientEpoch[i] ) )
			{
				Check( *view[i] == world[i], "live or replayed rows diverged" );
			}
		}
		digest = HashBytes( digest, expected.data(), sizeof( expected ) );
	}

	void Run( unsigned cycles )
	{
		for ( unsigned t = 0; t < cycles * span * cases; ++t )
		{
			Step();
		}
		Check( m.stale == 2 * cycles && m.accepted + m.retries == 6 * cycles && pending.empty() && !journal.valid,
			   "scenario coverage" );
		if ( history.limit )
		{
			Check( m.expired == cycles * ( history.limit == 2 ? 4 : 1 ) && m.overflow == cycles &&
				   m.retries == cycles * ( history.limit == 2 ? 0 : 1 ) && m.replayed > 0, "replay boundaries" );
		}
		if ( policy == "block" || policy == "full" )
		{
			Check( !m.retries, "authoritative replacement failed" );
		}
	}
};

void NegativeChecks( const Bytes& data )
{
	Experiment test( nullptr, "replay8", 42, data );
	test.Step();
	const auto stale = test.Respond( test.pending, false );
	++test.now;
	test.Consume( test.Publish() );
	const auto before = *test.view[0];
	Check( !test.Install( stale ), "accepted old reply" );
	const auto patch = test.Respond( test.pending, false );
	auto shortPatch = patch;
	shortPatch.pop_back();
	Check( !test.Install( shortPatch ) && test.journal.saved > 0, "short patch" );
	--test.journal.saved;
	Check( !test.Install( patch ) && *test.view[0] == before, "incomplete journal committed" );
	Bytes reset;
	ByteWriter out( reset );
	test.report.Write( out );
	Check( test.Exchange( reset, true ) && *test.view[0] == test.world[0], "gap fallback" );
}

void Bench( std::string_view policy, uint32_t seed, const Bytes& data, Link* link, unsigned cycles )
{
	Experiment run( link, policy, seed, data );
	const double cpu = measure::CpuMs();
	run.Run( cycles );
	const double elapsed = measure::CpuMs() - cpu;
	const auto& m = run.m;
	unsigned long long affinity = 0;
#ifdef _WIN32
	DWORD_PTR process = 0, systemMask = 0;
	Check( GetProcessAffinityMask( GetCurrentProcess(), &process, &systemMask ), "affinity" );
	affinity = process;
#endif
	std::printf( "%s,%u,%u,%zu,%zu,%zu,%.3f,%.3f,%.3f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%u,%u,%u,%u,%u,"
				 "%016llx,%016llx,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
				 policy.data(), seed, run.now, run.history.BytesUsed(), run.journal.BytesUsed(), measure::PeakKiB(),
				 elapsed, m.serverWork.us / 1000, m.observerWork.us / 1000, (unsigned long long)m.frames,
				 (unsigned long long)m.entries, (unsigned long long)m.up, (unsigned long long)m.down,
				 (unsigned long long)m.inputs, (unsigned long long)m.delivered, (unsigned long long)m.replayed,
				 m.accepted, m.expired, m.overflow, m.stale, m.retries, (unsigned long long)run.trace.hash,
				 (unsigned long long)run.digest, affinity, (unsigned long long)( link ? link->host.BytesSent() : 0 ),
				 (unsigned long long)( link ? link->client.BytesSent() : 0 ),
				 (unsigned long long)( link ? link->relay.GetStats().dropped : 0 ),
				 (unsigned long long)( link ? link->relay.GetStats().duplicated : 0 ),
				 (unsigned long long)m.serverWork.cycles, (unsigned long long)m.observerWork.cycles );
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 4 || argc == 5, "usage: cb_recovery RULES check|live|POLICY SEED [clean|loss]" );
	std::ifstream input( argv[1], std::ios::binary );
	const Bytes definition{ std::istreambuf_iterator<char>( input ), {} };
	const std::string_view mode = argv[2];
	const auto seed = uint32_t( std::strtoul( argv[3], nullptr, 10 ) );
	Check( seed != 0, "nonzero seed" );
	std::puts( "policy,seed,seconds,server_history,client_history,peak_kib,cpu_ms,server_ms,client_ms,frame_bytes,"
			   "entry_bytes,up_bytes,down_bytes,inputs,delivered,replayed,accepted,expired,overflow,stale,retries,"
			   "trace_hash,view_hash,affinity,udp_down,udp_up,dropped,duplicated,server_cycles,client_cycles" );
	if ( mode == "check" )
	{
		NegativeChecks( definition );
		for ( auto policy : policies )
		{
			Bench( policy, seed, definition, nullptr, 1 );
		}
		return 0;
	}
	const std::string_view policy = mode == "live" ? "replay8" : mode;
	Check( std::find( std::begin( policies ), std::end( policies ), policy ) != std::end( policies ), "bad policy" );
	if ( argc == 5 || mode == "live" )
	{
		const std::string_view profile = argc == 5 ? argv[4] : "loss";
		Check( profile == "clean" || profile == "loss", "bad link profile" );
		Link link( profile == "loss", seed, 18728 );
		Bench( policy, seed, definition, &link, 1 );
	}
	else
	{
		Experiment( nullptr, policy, seed, definition ).Run( 1 );
		Bench( policy, seed, definition, nullptr, 10 );
	}
}
