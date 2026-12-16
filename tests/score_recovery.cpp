// Isolated scoreboard repair. See docs/scoreboard.md for workload and byte accounting.
#include "score_stream.h"
#include "netsim.h"
#include "transport.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <thread>
#include <utility>

namespace
{
using namespace cb;
using namespace cb::score_test;
using Clock = std::chrono::steady_clock;
constexpr size_t kKeep = 32;

// Both counters are monotonic within this public stream. A team move and an
// award can share a tick, so a tick or an award number alone is insufficient.
struct Position
{
	uint32_t through, version;
	bool operator==( const Position& ) const = default;
};

Position At( const Board& b )
{
	return { b.through, b.version };
}

Packet Request( const Board& observer, bool incremental )
{
	Packet bytes = repair; // the original one-byte snapshot request
	if ( incremental && observer.version )
	{
		ByteWriter w( bytes );
		w.Write( observer.through );
		w.Write( observer.version );
	}
	return bytes;
}

struct Reply
{
	Packet bytes;
	const char* path; // diagnostics only
	size_t replayBytes = 0;
};

// One ordered ring shared by all observers, including both moves and awards.
// A new stream starts a fresh history. No per-observer queues.
class History
{
public:
	explicit History( const Board& start ) : m_end( At( start ) ) {}

	void Append( const Board& after, Packet bytes )
	{
		const bool move = after.version == m_end.version + 1 && after.through == m_end.through;
		const bool award = after.version == m_end.version && after.through == m_end.through + 1;
		Require( ( move || award ) && !bytes.empty() && bytes.size() <= UINT16_MAX, "noncontiguous history" );
		m_ring[m_next] = { m_end, std::move( bytes ) };
		m_next = ( m_next + 1 ) % kKeep;
		m_count = std::min( m_count + 1, kKeep );
		m_end = At( after );
	}

	size_t Payload() const
	{
		size_t total = 0;
		for ( const auto& entry : m_ring )
		{
			total += entry.packet.size();
		}
		return total;
	}

	size_t Storage() const
	{
		size_t total = sizeof( *this );
		for ( const auto& entry : m_ring )
		{
			total += entry.packet.capacity();
		}
		return total;
	}

	Reply Answer( const Board& current, const Packet& request ) const
	{
		if ( request == repair )
		{
			return { Snapshot( current ), "full" };
		}
		ByteReader in( request.data(), request.size() );
		if ( in.Read<Kind>() != Kind::Repair )
		{
			return { {}, "invalid" };
		}
		const Position from{ in.Read<uint32_t>(), in.Read<uint32_t>() };
		if ( !in.Ok() || !in.AtEnd() )
		{
			return { {}, "invalid" };
		}
		if ( At( current ) != m_end )
		{
			return { Snapshot( current ), "stale" };
		}

		// Search backwards, sizing the exact suffix before allocating a response.
		size_t size = 15; // header + message count
		for ( size_t n = 1; n <= m_count; ++n )
		{
			const Entry& entry = Back( n );
			size += 2 + entry.packet.size();
			if ( entry.before != from )
			{
				continue;
			}
			if ( size >= SnapshotBytes( current ) )
			{
				return { Snapshot( current ), "size", size };
			}
			Packet bytes;
			bytes.reserve( size );
			ByteWriter out( bytes );
			Header( out, Kind::CatchUp, current );
			out.Write( uint16_t( n ) );
			for ( size_t i = n; i > 0; --i )
			{
				const Packet& p = Back( i ).packet;
				out.Write( uint16_t( p.size() ) );
				out.WriteBytes( p.data(), p.size() );
			}
			return { std::move( bytes ), "history", size };
		}
		return { Snapshot( current ), "missing" };
	}

private:
	struct Entry
	{
		Position before{};
		Packet packet;
	};
	const Entry& Back( size_t n ) const { return m_ring[( m_next + kKeep - n ) % kKeep]; }
	std::array<Entry, kKeep> m_ring;
	Position m_end;
	size_t m_next = 0, m_count = 0;
};

Outcome Recover( Board& observer, Kind mode, const Packet& bytes )
{
	if ( bytes.empty() || bytes.front() == uint8_t( Kind::Baseline ) )
	{
		return Receive( observer, mode, bytes );
	}
	ByteReader in( bytes.data(), bytes.size() );
	if ( in.Read<Kind>() != Kind::CatchUp )
	{
		return Outcome::Invalid;
	}
	const uint32_t tick = in.Read<uint32_t>(), through = in.Read<uint32_t>(), version = in.Read<uint32_t>();
	const uint16_t count = in.Read<uint16_t>();
	if ( !in.Ok() || count == 0 || count > kKeep )
	{
		return Outcome::Invalid;
	}
	if ( through <= observer.through && version <= observer.version )
	{
		return Outcome::Old;
	}

	// Never show an intermediate table or change the confirmed cursor on failure.
	Board next = observer;
	for ( uint16_t i = 0; i < count; ++i )
	{
		const uint16_t length = in.Read<uint16_t>();
		const uint8_t* data = in.Take( length );
		if ( !in.Ok() || !length || ( data[0] != uint8_t( Kind::Move ) && data[0] != uint8_t( mode ) ) )
		{
			return Outcome::Invalid;
		}
		const Outcome result = Receive( next, mode, { data, length } );
		if ( result != Outcome::Applied )
		{
			return result == Outcome::Invalid ? result : Outcome::Gap;
		}
	}
	if ( !in.AtEnd() || next.tick != tick || next.through != through || next.version != version )
	{
		return Outcome::Invalid;
	}
	observer = std::move( next );
	return Outcome::Applied;
}

// 40 move/award pairs wrap the ring twice. Save independent observer start
// states for the experiment only. They are not part of the server history.
Board Roster( int n )
{
	Board b{ 99, 0, 1, {} };
	for ( int i = 0; i < n; ++i )
	{
		b.rows.push_back( { uint32_t( 7 + 3 * i ), i % 2 ? blue : red, uint32_t( i ) } );
	}
	return b;
}

struct Scenario
{
	Kind mode;
	Board server;
	History history;
	std::vector<Board> checkpoints;
	Packet latest;

	Scenario( int players, Kind kind ) : mode( kind ), server( Roster( players ) ), history( server )
	{
		for ( uint32_t i = 0; i < 40; ++i )
		{
			checkpoints.push_back( server );
			const size_t at = i % server.rows.size();
			const Row& row = server.rows[at];
			Packet change = Move( server, 100 + i, row.id, row.team == red ? blue : red );
			history.Append( server, std::move( change ) );
			checkpoints.push_back( server );
			latest = Award( server, mode, 100 + i, red, 10 );
			history.Append( server, latest );
		}
	}

	const Board& Behind( size_t gap ) const { return checkpoints[checkpoints.size() - gap]; }
};

void CheckRecovery( Kind mode )
{
	const Scenario s( 1023, mode );
	// A separate oracle for the changing roster, independent of packet replay.
	for ( size_t i = 0; i < s.server.rows.size(); ++i )
	{
		const Row& r = s.server.rows[i];
		const bool beganRed = i % 2 == 0;
		const bool endsRed = i < 40 ? !beganRed : beganRed;
		const size_t rounds = beganRed ? std::min<size_t>( i, 40 ) : i < 40 ? 40 - i : 0;
		Require( r.points == i + 10 * rounds && r.team == ( endsRed ? red : blue ), "authority disagrees with schedule" );
	}
	for ( size_t gap = 1; gap <= 34; ++gap )
	{
		Board observer = s.Behind( gap );
		const Reply answer = s.history.Answer( s.server, Request( observer, true ) );
		const bool fits = gap <= kKeep && ( mode == Kind::Award || gap <= 4 );
		Require( !answer.bytes.empty() && ( answer.bytes.front() == uint8_t( Kind::CatchUp ) ) == fits, "repair cutoff" );
		Require( ( answer.replayBytes != 0 ) == ( gap <= kKeep ), "history boundary" );
		Require( Recover( observer, mode, answer.bytes ) == Outcome::Applied && observer == s.server, "gap repair" );
		Require( Receive( observer, mode, s.latest ) == Outcome::Old && observer == s.server, "repaired award repeated" );
		const Outcome duplicate = Recover( observer, mode, answer.bytes );
		Require( duplicate == ( fits ? Outcome::Old : Outcome::Applied ) && observer == s.server, "duplicate repair" );
	}

	Board observer = s.Behind( 2 );
	const Packet request = Request( observer, true );
	const Packet response = s.history.Answer( s.server, request ).bytes;
	// The missing move arrived separately after we asked. Reject this overlapping
	// batch and request just the still-missing award from the new position.
	Board advanced = s.Behind( 1 );
	Require( Recover( advanced, mode, response ) == Outcome::Gap && advanced == s.Behind( 1 ), "overlap changed board" );
	const Reply rest = s.history.Answer( s.server, Request( advanced, true ) );
	Require( Recover( advanced, mode, rest.bytes ) == Outcome::Applied && advanced == s.server, "overlap retry" );
	Board unknown = observer;
	++unknown.through;
	Require( s.history.Answer( s.server, Request( unknown, true ) ).bytes == Snapshot( s.server ), "unrecognized cursor" );
	Packet broken = response;
	broken.pop_back();
	Require( Recover( observer, mode, broken ) == Outcome::Invalid && observer == s.Behind( 2 ), "partial repair" );
	broken = response;
	broken[5] ^= 1; // final award sequence disagrees with the contents
	Require( Recover( observer, mode, broken ) == Outcome::Invalid && observer == s.Behind( 2 ), "wrong target" );
	Require( Recover( observer, mode, s.history.Answer( s.server, repair ).bytes ) == Outcome::Applied &&
			 observer == s.server, "forced baseline" );
	Board future = s.server;
	const Packet next = Award( future, mode, 140, blue, 3 );
	Require( Receive( observer, mode, next ) == Outcome::Applied && observer == future, "award after repair" );
	Require( Recover( observer, mode, response ) == Outcome::Old && observer == future, "delayed history" );
	Require( s.history.Answer( future, request ).bytes == Snapshot( future ), "stale history" );
	Require( Request( {}, true ) == repair, "late join without baseline" );
	Require( s.history.Answer( s.server, { uint8_t( Kind::Repair ), 1 } ).bytes.empty(), "short request" );
}

double Us( Clock::time_point start, Clock::time_point end )
{
	return std::chrono::duration<double, std::micro>( end - start ).count();
}

void Measure( const Scenario& s, size_t gap, bool incremental )
{
	const Board& before = s.Behind( gap );
	const Packet request = Request( before, incremental );
	const Reply expected = s.history.Answer( s.server, request );
	constexpr int samples = 200;
	double respond = 0, apply = 0;
	for ( int i = -20; i < samples; ++i )
	{
		Board observer = before;
		const auto start = Clock::now();
		const Reply answer = s.history.Answer( s.server, request );
		const auto ready = Clock::now();
		const Outcome result = Recover( observer, s.mode, answer.bytes );
		const auto end = Clock::now();
		Require( answer.bytes == expected.bytes && result == Outcome::Applied && observer == s.server, "measured repair" );
		if ( i >= 0 )
		{
			respond += Us( start, ready );
			apply += Us( ready, end );
		}
	}
	std::printf( "%zu,%s,%zu,%s,%zu,%zu,%zu,%zu,%zu,%.3f,%.3f\n", s.server.rows.size(), Name( s.mode ), gap, expected.path,
				 request.size(), expected.bytes.size(), expected.replayBytes, incremental ? s.history.Payload() : 0,
				 incremental ? s.history.Storage() : 0, respond / samples, apply / samples );
}

// Measure one real recovery round trip. Initialize both runs at the same
// confirmed cursor. Only the final award reaches the observer after the gap.
void LiveRecovery( const Scenario& s, size_t gap, bool incremental, uint16_t port )
{
	net::Transport server, client;
	net::NetSimProxy proxy;
	net::NetSimConfig link;
	link.latencyMs = 25;
	link.jitterMs = 5;
	link.seed = 42;
	Require( server.Listen( port, 1 ) && proxy.Start( uint16_t( port + 1 ), "127.0.0.1", port, link ) &&
			 client.Connect( "127.0.0.1", uint16_t( port + 1 ) ), "recovery connection" );
	Board observer = s.Behind( gap );
	const auto start = Clock::now();
	net::PeerId peer = 0;
	Clock::time_point detected{};
	Packet request;
	Reply answer;
	uint64_t sentBefore = 0;
	for ( ;; )
	{
		const double elapsed = Us( start, Clock::now() ) / 1e6;
		Require( elapsed < 10, "recovery timeout" );
		proxy.Update( elapsed );
		std::vector<net::NetEvent> events;
		server.Poll( events );
		for ( const auto& e : events )
		{
			if ( e.type == net::NetEvent::Type::Connected )
			{
				peer = e.peer;
				server.Send( peer, 0, s.latest, true );
			}
			else
			{
				Require( e.type == net::NetEvent::Type::Received && e.peer == peer && e.data == request &&
						 answer.bytes.empty(), "unexpected repair request" );
				answer = s.history.Answer( s.server, e.data );
				server.Send( peer, 0, answer.bytes, true );
			}
		}
		server.Flush();
		events.clear();
		client.Poll( events );
		for ( const auto& e : events )
		{
			if ( e.type == net::NetEvent::Type::Connected )
			{
				continue;
			}
			Require( e.type == net::NetEvent::Type::Received, "repair disconnect" );
			if ( request.empty() )
			{
				Require( Receive( observer, s.mode, e.data ) == Outcome::Gap && observer == s.Behind( gap ), "gap detection" );
				detected = Clock::now();
				sentBefore = client.BytesSent() + server.BytesSent();
				request = Request( observer, incremental );
				client.Send( client.ServerPeer(), 0, request, true );
				client.Flush();
			}
			else
			{
				Require( Recover( observer, s.mode, e.data ) == Outcome::Applied && observer == s.server, "live scoreboard repair" );
				const double ms = Us( detected, Clock::now() ) / 1000.0;
				const uint64_t udp = client.BytesSent() + server.BytesSent() - sentBefore;
				std::printf( "%zu,%s,%zu,%s,%zu,%llu,%.3f\n", s.server.rows.size(), Name( s.mode ), gap, answer.path,
							 request.size() + e.data.size(), (unsigned long long)udp, ms );
				return;
			}
		}
		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
	}
}
} // namespace

int ScoreRecovery( bool benchmark )
{
	using namespace cb::score_test;
	if ( benchmark )
	{
		std::puts( "players,mode,gap,path,request_B,reply_B,replay_if_retained_B,history_payload_B,history_storage_B,respond_us,apply_us" );
		for ( int n : { 16, 255, 1023 } )
		{
			for ( Kind mode : { Kind::Totals, Kind::Award } )
			{
				const Scenario s( n, mode );
				for ( size_t gap : { 2, 4, 6, 32, 34 } )
				{
					Measure( s, gap, false );
					Measure( s, gap, true );
				}
			}
		}
		return 0;
	}
	uint16_t port = 48330;
	std::puts( "players,mode,gap,path,application_B,udp_B,recovery_ms" );
	for ( Kind mode : { Kind::Totals, Kind::Award } )
	{
		CheckRecovery( mode );
		const Scenario s( 1023, mode );
		for ( size_t gap : { 2, 6, 34 } )
		{
			for ( bool incremental : { false, true } )
			{
				LiveRecovery( s, gap, incremental, port );
				port += 2;
			}
		}
	}
	return 0;
}
