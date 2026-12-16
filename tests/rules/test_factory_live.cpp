// Opt-in loopback test. The two hosts exchange only wire data. The harness
// compares their independently owned populations at synchronization points.
#include "factory.h"
#include "netsim.h"
#include "protocol.h"
#include "transport.h"

#include <chrono>
#include <deque>
#include <fstream>
#include <iterator>
#include <thread>

namespace
{
using namespace cb;
using namespace cb::factory_test;
using namespace cb::net;
using Clock = std::chrono::steady_clock;
constexpr size_t width = 100;
constexpr uint32_t joinAt = hour / 2 + 17, interval = 600, history = 12;
constexpr char address[] = "127.0.0.1";
using Digests = std::array<uint64_t, groups>;

enum class Kind : uint8_t { Hello, Baseline, Update, Resume, Mismatch, Correction };

struct Stamp
{
	uint64_t definition = 0;
	uint32_t tick = 0, sequence = 0;
	uint64_t hash = 0;

	bool operator==( const Stamp& ) const = default;
	void Write( ByteWriter& out ) const
	{
		out.Write( definition );
		out.Write( tick );
		out.Write( sequence );
		out.Write( hash );
	}
	static Stamp Read( ByteReader& in )
	{
		return { in.Read<uint64_t>(), in.Read<uint32_t>(), in.Read<uint32_t>(), in.Read<uint64_t>() };
	}
};

Bytes Header( Kind kind, const Stamp& stamp )
{
	Bytes data;
	ByteWriter out( data );
	out.Write( kind );
	stamp.Write( out );
	return data;
}

uint64_t Identity( const Bytes& bytes )
{
	return HashBytes( kHashSeed, bytes.data(), bytes.size() );
}

uint64_t Digest( const Population& w )
{
	return Hash( kHashSeed, w, 0, w.states.size() );
}

Digests ByGroup( const Population& w )
{
	Digests hashes;
	for ( size_t g = 0; g < groups; ++g )
	{
		hashes[g] = Hash( kHashSeed, w, g * width, width );
	}
	return hashes;
}

Program Load( const Bytes& bytes )
{
	auto d = Decode( bytes );
	Check( d && d->program && d->program->CanCalculate(), "invalid definition" );
	auto& p = *d->program;
	Check( p.Find( "stored" ) && p.Find( "shipped" ) && p.jobs.front().period == period, "unexpected workload" );
	return std::move( p );
}

struct Frame
{
	Stamp stamp;
	Digests hashes;
	Bytes events;
};

struct Server
{
	Bytes definition;
	Program program;
	Population world;
	const std::vector<Message> workload = Workload( hour );
	std::deque<Frame> frames;

	explicit Server( Bytes data )
		: definition( std::move( data ) ), program( Load( definition ) ), world( program, Strategy::Scheduled, width )
	{
		Advance( joinAt );
	}

	const Stamp& Now() const { return frames.back().stamp; }

	void Advance( uint32_t end )
	{
		uint32_t tick = frames.empty() ? 0 : Now().tick;
		Check( end > tick && end <= hour, "server clock" );
		Bytes events;
		ByteWriter out( events );
		while ( tick < end )
		{
			world.Step( ++tick );
			while ( world.sequence < workload.size() && workload[world.sequence].tick == tick )
			{
				const auto& event = workload[world.sequence];
				world.Deliver( event );
				if ( !frames.empty() )
				{
					event.Encode( out );
				}
			}
		}
		world.ReadAll( tick );
		frames.push_back( { { Identity( definition ), tick, world.sequence, Digest( world ) },
							ByGroup( world ), std::move( events ) } );
		if ( frames.size() > history + 1 )
		{
			frames.pop_front();
		}
	}

	Bytes Baseline() const
	{
		auto data = Header( Kind::Baseline, Now() );
		ByteWriter out( data );
		out.WriteBlob( definition );
		out.WriteBlob( world.Join( Now().tick ) );
		return data;
	}

	Bytes Batch( Kind kind, size_t first ) const
	{
		auto data = Header( kind, Now() );
		ByteWriter out( data );
		for ( size_t i = first; i < frames.size(); ++i )
		{
			const auto& events = frames[i].events;
			if ( !events.empty() )
			{
				out.WriteBytes( events.data(), events.size() );
			}
		}
		return data;
	}

	std::optional<size_t> ResumeFrom( const Stamp& stamp ) const
	{
		for ( size_t i = 0; i < frames.size(); ++i )
		{
			if ( frames[i].stamp == stamp )
			{
				return i + 1;
			}
		}
		return {};
	}

	Bytes Reply( const Bytes& data ) const
	{
		ByteReader in( data.data(), data.size() );
		const auto kind = in.Read<Kind>();
		const auto stamp = Stamp::Read( in );
		Check( in.Ok(), "short request" );
		if ( kind == Kind::Hello )
		{
			Check( in.AtEnd(), "hello size" );
			if ( const auto first = ResumeFrom( stamp ) )
			{
				return Batch( Kind::Resume, *first );
			}
			return Baseline();
		}

		Check( kind == Kind::Mismatch && in.Remaining() == groups * sizeof( uint64_t ), "repair request" );
		// The client names its last received checkpoint, including the
		// expected hash. Compare group digests from that exact tick. Later
		// events cannot propagate errors between independent groups.
		for ( const auto& frame : frames )
		{
			if ( frame.stamp != stamp )
			{
				continue;
			}
			auto reply = Header( Kind::Correction, Now() );
			ByteWriter out( reply );
			for ( uint8_t g = 0; g < groups; ++g )
			{
				if ( frame.hashes[g] == in.Read<uint64_t>() )
				{
					continue;
				}
				out.Write( g );
				for ( size_t i = g * width; i < ( g + 1u ) * width; ++i )
				{
					const auto row = program.Snapshot( world.states[i] );
					out.WriteBytes( row.data(), row.size() );
				}
			}
			return reply;
		}
		return Baseline();
	}
};

struct View
{
	Program program;
	Population world;
	Stamp stamp;

	View( const Bytes& definition, const Stamp& at )
		: program( Load( definition ) ), world( program, Strategy::Calculated, width ), stamp( at ) {}

	// Commit only a complete repair that agrees with the authoritative hash.
	bool Correct( ByteReader& in )
	{
		const size_t stride = program.Snapshot( program.Initial() ).size();
		Population candidate = world;
		int previous = -1;
		while ( !in.AtEnd() )
		{
			const auto g = in.Read<uint8_t>();
			if ( g <= previous || g >= groups || in.Remaining() < width * stride )
			{
				return false;
			}
			previous = g;
			for ( size_t i = g * width; i < ( g + 1u ) * width; ++i )
			{
				const auto* row = in.Take( stride );
				const auto state = program.Restore( Bytes( row, row + stride ) );
				if ( !state || state->tick != stamp.tick + Phase( i ) )
				{
					return false;
				}
				candidate.states[i] = *state;
			}
		}
		if ( previous < 0 || Digest( candidate ) != stamp.hash )
		{
			return false;
		}
		world.states.swap( candidate.states );
		return true;
	}
};

struct Observer
{
	std::unique_ptr<View> view;
	bool repairing = false;
	unsigned baselines = 0, resumes = 0, corrections = 0, retries = 0;

	Bytes Hello() const
	{
		Stamp cached;
		if ( view )
		{
			cached = view->stamp;
			cached.hash = Digest( view->world );
		}
		return Header( Kind::Hello, cached );
	}

	Bytes Receive( const Bytes& data )
	{
		ByteReader in( data.data(), data.size() );
		const auto kind = in.Read<Kind>();
		const auto at = Stamp::Read( in );
		Check( in.Ok() && at.tick <= hour, "bad header" );
		if ( kind == Kind::Baseline )
		{
			Bytes definition, image;
			in.ReadBlob( definition );
			in.ReadBlob( image );
			Check( in.Ok() && in.AtEnd() && Identity( definition ) == at.definition, "baseline definition" );
			auto next = std::make_unique<View>( definition, at );
			Check( next->world.Restore( image, at.tick ) && next->world.sequence == at.sequence &&
				   Digest( next->world ) == at.hash, "baseline state" );
			view = std::move( next );
			repairing = false;
			++baselines;
			return {};
		}
		Check( view && at.definition == view->stamp.definition, "wrong stream" );
		if ( kind == Kind::Correction )
		{
			Check( repairing && at == view->stamp, "unexpected correction" );
			if ( !view->Correct( in ) )
			{
				// A second group may have diverged since our request.
				// Keep the view quarantined and force a new baseline.
				++retries;
				return Header( Kind::Hello, {} );
			}
			repairing = false;
			++corrections;
			return {};
		}

		Check( kind == Kind::Update || kind == Kind::Resume, "unexpected message" );
		auto& w = view->world;
		uint32_t tick = view->stamp.tick;
		Check( at.tick >= tick && at.sequence >= w.sequence &&
			   in.Remaining() == 10ull * ( at.sequence - w.sequence ), "batch bounds" );
		while ( !in.AtEnd() )
		{
			const auto event = Message::DecodeEvent( in );
			Check( event.tick > view->stamp.tick && event.tick >= tick && event.tick <= at.tick, "event order" );
			tick = event.tick;
			w.Deliver( event );
		}
		w.ReadAll( at.tick );
		view->stamp = at;
		resumes += unsigned( kind == Kind::Resume );
		// Continue consuming already ordered updates while waiting for a
		// reply. Do not publish a divergent population or request it twice.
		if ( !repairing && Digest( w ) != at.hash )
		{
			repairing = true;
			auto request = Header( Kind::Mismatch, at );
			ByteWriter out( request );
			for ( const auto hash : ByGroup( w ) )
			{
				out.Write( hash );
			}
			return request;
		}
		return {};
	}
};

struct Harness
{
	Transport host, client;
	NetSimProxy proxy;
	NetSimConfig link;
	Server server;
	Observer observer;
	PeerId peer = 0;
	uint16_t port;
	uint64_t sent = 0, requested = 0, response = 0;
	const Clock::time_point start = Clock::now();

	Harness( Bytes definition, bool loss, uint64_t seed )
		: server( std::move( definition ) ), port( loss ? 18722 : 18720 )
	{
		link.seed = seed;
		if ( loss )
		{
			link.latencyMs = 10;
			link.jitterMs = 5;
			link.lossPercent = 5;
			link.duplicatePercent = 3;
		}
		Check( host.Listen( port, 4 ) && proxy.Start( uint16_t( port + 1 ), address, port, link ), "listen" );
	}

	void Send( const Bytes& packet )
	{
		sent += packet.size();
		host.Send( peer, ChannelReliable, packet, true );
		host.Flush();
	}

	void Request( const Bytes& packet )
	{
		requested += packet.size();
		client.Send( client.ServerPeer(), ChannelReliable, packet, true );
		client.Flush();
	}

	void Pump()
	{
		proxy.Update( std::chrono::duration<double>( Clock::now() - start ).count() );
		std::vector<NetEvent> events;
		host.Poll( events );
		for ( const auto& e : events )
		{
			// The abandoned peer can time out before a lossy handshake
			// finishes. A disconnect is never evidence of a new session.
			if ( e.type == NetEvent::Type::Disconnected && e.peer == peer )
			{
				peer = 0;
			}
			if ( e.type == NetEvent::Type::Received )
			{
				Check( e.channel == ChannelReliable && !e.data.empty(), "request channel" );
				if ( e.data.front() == uint8_t( Kind::Hello ) )
				{
					// One observer in this fixture. Retire the previous
					// transport peer only after the new connection arrives.
					if ( peer && peer != e.peer )
					{
						host.DropHard( peer );
					}
					peer = e.peer;
				}
				Check( peer == e.peer, "inactive peer" );
				const auto reply = server.Reply( e.data );
				response += reply.size();
				Send( reply );
			}
		}
		events.clear();
		client.Poll( events );
		for ( const auto& e : events )
		{
			Check( e.type != NetEvent::Type::Disconnected, "observer timed out" );
			if ( e.type == NetEvent::Type::Connected )
			{
				Request( observer.Hello() );
			}
			else
			{
				Check( e.channel == ChannelReliable && e.peer == client.ServerPeer(), "observer channel" );
				const auto request = observer.Receive( e.data );
				if ( !request.empty() )
				{
					Request( request );
				}
			}
		}
	}

	template <typename F>
	void Until( F ready )
	{
		const auto deadline = Clock::now() + std::chrono::seconds( 12 );
		while ( !ready() )
		{
			Pump();
			Check( Clock::now() < deadline, "network deadline" );
			if ( !ready() )
			{
				std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
			}
		}
	}

	void Sync()
	{
		Until( [&] { return observer.view && !observer.repairing && observer.view->stamp == server.Now(); } );
		Check( observer.view->world.sequence == server.world.sequence &&
			   observer.view->world.states == server.world.states, "population mismatch" );
	}

	void Advance( unsigned steps )
	{
		for ( unsigned i = 0; i < steps; ++i )
		{
			server.Advance( std::min( hour, server.Now().tick + interval ) );
			Send( server.Batch( Kind::Update, server.frames.size() - 1 ) );
		}
	}

	void Join( unsigned offline )
	{
		auto old = peer;
		if ( old )
		{
			client.DropHard( client.ServerPeer() );
			Advance( offline );
		}
		Check( client.Connect( address, uint16_t( port + 1 ) ), "connect" );
		Until( [&] { return peer && peer != old; } );
		// The response has just been queued. Production continues during transfer.
		Advance( 3 );
		Sync();
	}

	template <typename F>
	void Phase( const char* name, F run )
	{
		sent = requested = response = 0;
		const auto before = proxy.GetStats();
		const auto down = host.BytesSent(), up = client.BytesSent();
		const auto begin = Clock::now();
		run();
		const double ms = std::chrono::duration<double, std::milli>( Clock::now() - begin ).count();
		const auto after = proxy.GetStats();
		std::printf( "%s,%llu,%s,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.2f,%016llx\n",
					 link.lossPercent ? "loss" : "clean", (unsigned long long)link.seed, name, server.Now().tick,
					 server.Now().sequence, (unsigned long long)requested, (unsigned long long)response,
					 (unsigned long long)sent, (unsigned long long)( host.BytesSent() - down ),
					 (unsigned long long)( client.BytesSent() - up ), (unsigned long long)( after.forwarded - before.forwarded ),
					 (unsigned long long)( after.dropped - before.dropped ), (unsigned long long)( after.duplicated - before.duplicated ),
					 ms, (unsigned long long)server.Now().hash );
		std::fflush( stdout );
	}

	void Run()
	{
		const auto initial = server.Now();
		Check( server.ResumeFrom( initial ).has_value(), "missing checkpoint" );
		Stamp wrong[] = { initial, initial, initial, initial };
		++wrong[0].definition;
		++wrong[1].tick;
		++wrong[2].sequence;
		++wrong[3].hash;
		for ( const auto& bad : wrong )
		{
			Check( !server.ResumeFrom( bad ), "invalid checkpoint accepted" );
		}
		std::puts( "link,seed,phase,tick,sequence,request_bytes,reply_bytes,server_app_bytes,server_udp_bytes,"
				   "observer_udp_bytes,datagrams,dropped,duplicated,phase_ms,hash" );
		Phase( "late_join", [&] {
			Join( 0 );
			Check( observer.baselines == 1 && observer.resumes == 0, "missing initial baseline" );
		} );
		Phase( "short_reconnect", [&] {
			Join( 6 );
			Check( observer.resumes == 1 && observer.baselines == 1, "history not used" );
		} );
		Phase( "expired_reconnect", [&] {
			Join( history + 1 );
			Check( observer.baselines == 2 && observer.resumes == 1, "expired resume" );
		} );
		Phase( "correction", [&] {
			// A valid but wrong value. No hint about the affected machine
			// or group goes to the server outside the protocol.
			auto& w = observer.view->world;
			++w.states[7312].values[w.shipped];
			Advance( 3 );
			Sync();
			Check( observer.corrections == 1 && observer.baselines == 2, "missing group correction" );
		} );
		Phase( "burst", [&] {
			const auto before = proxy.GetStats();
			if ( link.lossPercent )
			{
				auto blackout = link;
				blackout.lossPercent = 100;
				proxy.SetConfig( blackout );
			}
			Advance( 3 );
			if ( link.lossPercent )
			{
				const auto until = Clock::now() + std::chrono::milliseconds( 80 );
				Until( [&] { return Clock::now() >= until; } );
				proxy.SetConfig( link );
				Check( proxy.GetStats().dropped > before.dropped && observer.view->stamp != server.Now(), "no outage" );
			}
			Sync();
		} );
		Phase( "second_fault", [&] {
			auto& w = observer.view->world;
			++w.states[7312].values[w.shipped];
			Advance( 1 );
			Until( [&] { return observer.repairing; } );
			++w.states[22].values[w.shipped];
			Advance( 2 );
			Sync();
			Check( observer.retries == 1 && observer.baselines == 3 && observer.corrections == 1,
				   "incomplete correction accepted" );
		} );
		Phase( "stream", [&] {
			while ( server.Now().tick < hour )
			{
				Advance( 1 );
				Pump();
			}
			Sync();
		} );
		Check( observer.baselines == 3 && observer.resumes == 1 && observer.corrections == 1, "unexpected recovery" );
		Check( server.world.ReadAll( hour ) == 27000000 && server.Now().hash == 0xfd8e7b5c901af06dull &&
			   server.Now().sequence == server.workload.size(), "isolated reference mismatch" );
		const auto stats = proxy.GetStats();
		Check( link.lossPercent ? stats.dropped && stats.duplicated : !stats.dropped && !stats.duplicated, "relay stats" );
	}
};
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 4, "usage: cb_factory_live RULES clean|loss SEED" );
	const std::string_view profile = argv[2];
	Check( profile == "clean" || profile == "loss", "unknown profile" );
	std::ifstream input( argv[1], std::ios::binary );
	Bytes bytes{ std::istreambuf_iterator<char>( input ), {} };
	Harness experiment( std::move( bytes ), profile == "loss", std::strtoull( argv[3], nullptr, 10 ) );
	experiment.Run();
}
