// Scripted ENet experiment. Delay is measured in simulation boundaries,
// independent of the wall time ENet spends delivering a message.
#include "chains.h"
#include "netsim.h"
#include "protocol.h"
#include "transport.h"

#include <thread>

namespace
{
using namespace cb;
using namespace cb::chain_test;
using namespace cb::net;

struct Link
{
	Transport host, client;
	NetSimProxy relay;
	PeerId peer = 0;
	bool connected = false;
	Clock::time_point start = Clock::now();

	Link( bool loss, uint64_t seed )
	{
		NetSimConfig config;
		config.seed = seed;
		if ( loss )
		{
			config.latencyMs = 5;
			config.jitterMs = 2;
			config.lossPercent = 5;
			config.duplicatePercent = 3;
		}
		const uint16_t port = loss ? 18726 : 18724;
		constexpr auto ip = "127.0.0.1";
		Check( host.Listen( port, 1 ) && relay.Start( uint16_t( port + 1 ), ip, port, config ) &&
			   client.Connect( ip, uint16_t( port + 1 ) ), "loopback connection" );
		Receive( nullptr );
	}

	Bytes Receive( Transport* receiver )
	{
		const auto until = Clock::now() + std::chrono::seconds( 10 );
		while ( Clock::now() < until )
		{
			relay.Update( std::chrono::duration<double>( Clock::now() - start ).count() );
			for ( auto* endpoint : { &host, &client } )
			{
				std::vector<NetEvent> events;
				endpoint->Poll( events );
				for ( const auto& e : events )
				{
					Check( e.type != NetEvent::Type::Disconnected, "unexpected disconnect" );
					if ( e.type == NetEvent::Type::Received )
					{
						Check( endpoint == receiver && e.channel == ChannelReliable, "unexpected endpoint" );
						return e.data;
					}
					if ( endpoint == &host )
					{
						peer = e.peer;
					}
					else
					{
						connected = true;
					}
				}
			}
			if ( !receiver && connected && peer )
			{
				return {};
			}
			std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		}
		Check( false, "delivery timeout" );
		return {};
	}

	Bytes Down( const Bytes& data )
	{
		host.Send( peer, ChannelReliable, data, true );
		host.Flush();
		return Receive( &client );
	}

	Bytes Up( const Bytes& data )
	{
		client.Send( client.ServerPeer(), ChannelReliable, data, true );
		client.Flush();
		return Receive( &host );
	}
};

// One group contains the same node in 100 adjacent graph copies. Derive
// membership solely from the public field layout on each endpoint.
struct Layout
{
	std::vector<std::string> names;
	std::vector<std::vector<size_t>> columns;
	size_t blocks;

	explicit Layout( const Program& p ) : blocks( p.copies / width )
	{
		for ( size_t i = 0; i < p.fields.size(); ++i )
		{
			const auto& name = p.fields[i].node;
			const auto it = std::find( names.begin(), names.end(), name );
			const auto index = size_t( it - names.begin() );
			if ( it == names.end() )
			{
				names.push_back( name );
				columns.emplace_back();
			}
			columns[index].push_back( i );
		}
		Check( blocks * width == p.copies && Count() == 100, "expected 100 groups" );
	}

	size_t Count() const { return blocks * names.size(); }

	template <class F>
	void Visit( size_t group, F f ) const
	{
		const size_t first = group % blocks * width;
		for ( size_t i = first; i < first + width; ++i )
		{
			for ( size_t j : columns[group / blocks] )
			{
				f( i, j );
			}
		}
	}

	uint64_t Hash( const World& world, size_t group ) const
	{
		uint64_t h = kHashSeed;
		Visit( group, [&]( size_t i, size_t j ) {
			h = HashBytes( h, &world.rows[i].values[j], sizeof( int32_t ) );
		} );
		return h;
	}
};

enum class Kind : uint8_t { Join, Report, Patch, Reset, Baseline, Checkpoint };

struct Stamp
{
	uint64_t definition;
	uint32_t tick;
	uint64_t hash;

	Bytes Header( Kind type ) const
	{
		Bytes bytes;
		ByteWriter out( bytes );
		out.Write( type );
		out.Write( definition );
		out.Write( tick );
		out.Write( hash );
		return bytes;
	}
	static Stamp Read( ByteReader& in, Kind expected )
	{
		Check( in.Read<Kind>() == expected, "wrong message" );
		Stamp stamp{ in.Read<uint64_t>(), in.Read<uint32_t>(), in.Read<uint64_t>() };
		Check( in.Ok(), "short stamp" );
		return stamp;
	}
	bool operator==( const Stamp& ) const = default;
};

Bytes Report( const World& w, const Layout& layout, const Stamp& at )
{
	Bytes data = at.Header( Kind::Report );
	ByteWriter out( data );
	for ( size_t g = 0; g < layout.Count(); ++g )
	{
		out.Write( layout.Hash( w, g ) );
	}
	return data;
}

// Compare at the reporting tick, then choose which current values to
// return. Expanding the whole copy block covers every possible transfer.
std::vector<bool> Select( const World& w, const Layout& layout, const Stamp& at, const Bytes& data, bool expand )
{
	ByteReader in( data.data(), data.size() );
	Check( Stamp::Read( in, Kind::Report ) == at, "wrong report checkpoint" );
	std::vector<bool> selected( layout.Count() );
	for ( size_t g = 0; g < layout.Count(); ++g )
	{
		if ( layout.Hash( w, g ) != in.Read<uint64_t>() )
		{
			selected[g] = true;
			if ( expand )
			{
				for ( size_t j = g % layout.blocks; j < layout.Count(); j += layout.blocks )
				{
					selected[j] = true;
				}
			}
		}
	}
	Check( in.Ok() && in.AtEnd(), "bad group report" );
	return selected;
}

Bytes Patch( const World& w, const Layout& layout, const Stamp& at, const std::vector<bool>& selected )
{
	auto bytes = at.Header( Kind::Patch );
	ByteWriter out( bytes );
	for ( size_t g = 0; g < selected.size(); ++g )
	{
		if ( selected[g] )
		{
			out.Write( uint8_t( g ) );
			layout.Visit( g, [&]( size_t i, size_t j ) { out.Write( w.rows[i].values[j] ); } );
		}
	}
	return bytes;
}

bool Repair( World& w, const Layout& layout, const Stamp& at, const Bytes& data )
{
	ByteReader in( data.data(), data.size() );
	if ( Stamp::Read( in, Kind::Patch ) != at )
	{
		return false;
	}
	World next = w;
	size_t minimum = 0;
	while ( !in.AtEnd() )
	{
		const size_t g = in.Read<uint8_t>();
		if ( g < minimum || g >= layout.Count() )
		{
			return false;
		}
		minimum = g + 1;
		layout.Visit( g, [&]( size_t i, size_t j ) {
			const auto value = in.Read<int32_t>();
			if ( value < w.p.fields[j].low || value > w.p.fields[j].high )
			{
				in.Fail();
			}
			next.rows[i].values[j] = value;
		} );
		if ( !in.Ok() )
		{
			return false;
		}
	}
	if ( !minimum || next.Hash() != at.hash )
	{
		return false;
	}
	w.rows.swap( next.rows );
	return true;
}

void Run( const Bytes& definition, bool loss, uint64_t seed )
{
	Link link( loss, seed );
	const auto p = Load( definition );
	const Layout serverLayout( p );
	World original( p, Method::Scheduled );
	constexpr uint32_t start = 7200;
	for ( uint32_t t = 1; t <= start; ++t )
	{
		original.Step( t );
	}
	original.Read( start );
	const Stamp initial{ HashBytes( kHashSeed, definition.data(), definition.size() ), start, original.Hash() };
	auto join = initial.Header( Kind::Join );
	ByteWriter writer( join );
	writer.WriteBlob( definition );
	writer.WriteBlob( original.Snapshot() );
	const auto welcome = link.Down( join );
	ByteReader in( welcome.data(), welcome.size() );
	const auto joined = Stamp::Read( in, Kind::Join );
	Bytes rules, image;
	in.ReadBlob( rules );
	in.ReadBlob( image );
	Check( in.Ok() && in.AtEnd() && joined.definition == HashBytes( kHashSeed, rules.data(), rules.size() ), "join" );
	const auto q = Load( rules );
	const Layout clientLayout( q );
	World cached( q, Method::Calculated );
	Check( cached.Restore( image, joined.tick, joined.hash ), "restore" );

	struct Trial
	{
		const char* field;
		int amount;
		uint32_t delay;
		const char* affected;
	};
	const Trial trials[] = {
		{ "raw", 1, 0, "extractor" }, { "raw", 1, 1, "hopper" }, { "raw", 1, 3, "cutter" },
		{ "raw", 1, 4, "warehouse" }, { "raw", 1, 12, "warehouse" },
		{ "clock", 9, 4, "extractor+hopper+press+cutter" }, { "clock", 9, 5, "extractor+press+warehouse" },
	};
	std::puts( "profile,seed,fault,delay,policy,affected,report_bytes,patch_bytes,reset_bytes,baseline_bytes,hash" );
	for ( const auto& [field, amount, delay, expected] : trials )
	{
		for ( std::string_view policy : { "original", "line", "replay" } )
		{
			// Restart both sides from the same confirmed join for each trial.
			auto server = original;
			auto client = cached;
			client.rows[0].values[q.Find( field ).value()] += amount;
			Check( client.Hash() != joined.hash, "undetected error" );
			// Retain the actual divergent checkpoint for replay, never
			// substitute the known-good join or a server-side object.
			std::optional<World> retained;
			if ( policy == "replay" )
			{
				retained.emplace( client );
			}
			const auto report = link.Up( Report( client, clientLayout, joined ) );
			const bool expand = policy == "line";
			const auto selected = Select( server, serverLayout, initial, report, expand );
			Check( std::count( selected.begin(), selected.end(), true ) == ( expand ? 5 : 1 ), "selection size" );

			const uint32_t end = start + delay * p.interval;
			for ( uint32_t t = start + 1; t <= end; ++t )
			{
				server.Step( t );
			}
			server.Read( end );
			const Stamp current{ initial.definition, end, server.Hash() };
			const auto checkpoint = link.Down( current.Header( Kind::Checkpoint ) );
			ByteReader clock( checkpoint.data(), checkpoint.size() );
			const auto at = Stamp::Read( clock, Kind::Checkpoint );
			Check( at.definition == joined.definition && at.tick >= joined.tick && clock.AtEnd(), "clock" );
			client.Read( at.tick );

			// Diagnostic only. No server-side selection sees this comparison.
			std::string affected;
			for ( size_t g = 0; g < serverLayout.Count(); ++g )
			{
				if ( serverLayout.Hash( server, g ) != clientLayout.Hash( client, g ) )
				{
					Check( g % serverLayout.blocks == 0, "error crossed independent blocks" );
					if ( !affected.empty() )
					{
						affected += '+';
					}
					affected += serverLayout.names[g / serverLayout.blocks];
				}
			}
			Check( std::equal( server.rows.begin() + 1, server.rows.end(), client.rows.begin() + 1 ),
				   "error crossed independent lines" );
			Check( affected == expected, "unexpected propagation path" );
			const bool replay = policy == "replay";
			auto patch = link.Down( Patch( replay ? original : server, serverLayout, replay ? initial : current, selected ) );
			auto& target = retained ? *retained : client;
			const auto& stamp = retained ? joined : at;
			const auto before = client.Hash();
			const auto targetBefore = target.Hash();
			auto truncated = patch;
			truncated.pop_back();
			Check( !Repair( target, clientLayout, stamp, truncated ) && target.Hash() == targetBefore, "partial patch committed" );
			bool fixed = Repair( target, clientLayout, stamp, patch );
			if ( fixed && retained )
			{
				retained->Read( at.tick );
				fixed = retained->Hash() == at.hash;
				if ( fixed )
				{
					client.rows.swap( retained->rows );
				}
			}
			Check( fixed == ( expand || replay || !delay ), "unexpected repair outcome" );
			size_t reset = 0, baseline = 0;
			if ( !fixed )
			{
				Check( client.Hash() == before, "bad correction committed" );
				const auto request = link.Up( at.Header( Kind::Reset ) );
				ByteReader read( request.data(), request.size() );
				Check( Stamp::Read( read, Kind::Reset ) == current && read.AtEnd(), "bad reset" );
				auto response = current.Header( Kind::Baseline );
				ByteWriter out( response );
				out.WriteBlob( server.Snapshot() );
				const auto received = link.Down( response );
				ByteReader body( received.data(), received.size() );
				Check( Stamp::Read( body, Kind::Baseline ) == at, "wrong fallback" );
				Bytes snapshot;
				body.ReadBlob( snapshot );
				Check( body.Ok() && body.AtEnd() && client.Restore( snapshot, at.tick, at.hash ), "fallback failed" );
				reset = request.size();
				baseline = received.size();
			}
			Check( client.rows == server.rows, "repair state" );
			// Continue through multiple power cycles after every repair.
			for ( uint32_t t = end + 1; t <= end + 3600; ++t )
			{
				server.Step( t );
			}
			server.Read( end + 3600 );
			const Stamp later{ current.definition, end + 3600, server.Hash() };
			const auto next = link.Down( later.Header( Kind::Checkpoint ) );
			ByteReader future( next.data(), next.size() );
			const auto confirmed = Stamp::Read( future, Kind::Checkpoint );
			Check( confirmed.definition == joined.definition && future.AtEnd(), "follow-up clock" );
			client.Read( confirmed.tick );
			Check( client.Hash() == confirmed.hash && client.rows == server.rows, "post-repair drift" );
			std::printf( "%s,%llu,%s,%u,%s,%s,%zu,%zu,%zu,%zu,%016llx\n", loss ? "loss" : "clean", (unsigned long long)seed,
						 field, delay, policy.data(), affected.c_str(), report.size(), patch.size(), reset, baseline,
						 (unsigned long long)confirmed.hash );
		}
	}
	const auto stats = link.relay.GetStats();
	Check( loss ? stats.dropped && stats.duplicated : !stats.dropped && !stats.duplicated, "relay profile" );
	std::fprintf( stderr, "seed %llu, dropped %llu, duplicated %llu, UDP down %llu, up %llu\n", (unsigned long long)seed,
				  (unsigned long long)stats.dropped, (unsigned long long)stats.duplicated,
				  (unsigned long long)link.host.BytesSent(), (unsigned long long)link.client.BytesSent() );
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 4, "usage: cb_chains_live RULES clean|loss SEED" );
	const std::string_view profile = argv[2];
	Check( profile == "clean" || profile == "loss", "profile" );
	std::ifstream input( argv[1], std::ios::binary );
	Run( Bytes{ std::istreambuf_iterator<char>( input ), {} }, profile == "loss", std::strtoull( argv[3], nullptr, 10 ) );
}
