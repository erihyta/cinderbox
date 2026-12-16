// Isolated public scoreboard experiment. The game protocol and the original
// session-wide counter are unchanged. See docs/scoreboard.md.
#include "bytes.h"
#include "netsim.h"
#include "transport.h"
#include "types.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using namespace cb;
using Clock = std::chrono::steady_clock;
using Packet = std::vector<uint8_t>;

void Require( bool ok, const char* why )
{
	if ( !ok )
	{
		std::fprintf( stderr, "selective scores: %s\n", why );
		std::exit( 1 );
	}
}

enum class Kind : uint8_t { Baseline, Move, Totals, Award, Repair };
enum class Outcome { Applied, Old, Gap, Invalid };
constexpr uint8_t red = 1, blue = 2;
const Packet repair{ uint8_t( Kind::Repair ) };

const char* Name( Kind mode )
{
	return mode == Kind::Totals ? "results" : "shared";
}

struct Row
{
	uint32_t id; // participant identity, independent of slot or body
	uint8_t team;
	uint32_t points;
	bool operator==( const Row& ) const = default;
};

struct Board
{
	uint32_t tick = 0, through = 0, version = 0;
	std::vector<Row> rows; // ascending identity
	bool operator==( const Board& ) const = default;

	Row* Find( uint32_t id )
	{
		auto it = std::lower_bound( rows.begin(), rows.end(), id, []( const Row& row, uint32_t key ) { return row.id < key; } );
		return it != rows.end() && it->id == id ? &*it : nullptr;
	}

	// Same bounded operation at the authority and the shared observer.
	bool Grant( uint8_t team, uint32_t amount )
	{
		if ( ( team != red && team != blue ) || !amount )
		{
			return false;
		}
		for ( const Row& r : rows )
		{
			if ( r.team == team && amount > UINT32_MAX - r.points )
			{
				return false;
			}
		}
		for ( Row& r : rows )
		{
			if ( r.team == team )
			{
				r.points += amount;
			}
		}
		return true;
	}
};

// A player changes teams between the two awards. These hand-written expected
// states are independent of both the server computation and the wire format.
const Board initial{ 99, 0, 1, { { 7, red, 3 }, { 42, red, 8 }, { 81, blue, 5 } } };
const Board first{ 100, 1, 1, { { 7, red, 13 }, { 42, red, 18 }, { 81, blue, 5 } } };
const Board moved{ 101, 1, 2, { { 7, red, 13 }, { 42, blue, 18 }, { 81, blue, 5 } } };
const Board second{ 101, 2, 2, { { 7, red, 13 }, { 42, blue, 28 }, { 81, blue, 15 } } };
const Board third{ 102, 3, 2, { { 7, red, 23 }, { 42, blue, 28 }, { 81, blue, 15 } } };

void Header( ByteWriter& w, Kind kind, const Board& b )
{
	w.Write( kind );
	w.Write( b.tick );
	w.Write( b.through );
	w.Write( b.version );
}

Packet Snapshot( const Board& board )
{
	Packet bytes;
	Require( board.rows.size() <= kMaxPlayers, "baseline exceeds player limit" );
	bytes.reserve( 15 + 9 * board.rows.size() );
	ByteWriter w( bytes );
	Header( w, Kind::Baseline, board );
	w.Write( uint16_t( board.rows.size() ) );
	for ( const Row& r : board.rows )
	{
		w.Write( r.id );
		w.Write( r.team );
		w.Write( r.points );
	}
	return bytes;
}

Packet Move( Board& board, uint32_t tick, uint32_t id, uint8_t team )
{
	Row* row = board.Find( id );
	Require( row && tick >= board.tick && board.version < UINT32_MAX && ( team == red || team == blue ), "invalid team change" );
	row->team = team;
	board.tick = tick;
	++board.version;
	Packet bytes;
	ByteWriter w( bytes );
	Header( w, Kind::Move, board );
	w.Write( id );
	w.Write( team );
	return bytes;
}

Packet Award( Board& board, Kind mode, uint32_t tick, uint8_t team, uint32_t amount )
{
	Require( tick >= board.tick && board.through < UINT32_MAX && board.Grant( team, amount ), "invalid award" );
	board.tick = tick;
	++board.through;
	Packet bytes;
	auto eligible = [team]( const Row& r ) { return r.team == team; };
	const size_t count = mode == Kind::Award ? 0 : size_t( std::count_if( board.rows.begin(), board.rows.end(), eligible ) );
	bytes.reserve( mode == Kind::Award ? 18 : 15 + 8 * count );
	ByteWriter w( bytes );
	Header( w, mode, board );
	if ( mode == Kind::Award )
	{
		w.Write( team );
		w.Write( amount );
	}
	else
	{
		w.Write( uint16_t( count ) );
		for ( const Row& r : board.rows )
		{
			if ( eligible( r ) )
			{
				w.Write( r.id );
				w.Write( r.points );
			}
		}
	}
	return bytes;
}

// Check all dependencies before changing any score. A newer roster alone
// cannot reconstruct who belonged to a team when an old award was issued.
Outcome Receive( Board& board, Kind mode, const Packet& bytes )
{
	ByteReader in( bytes.data(), bytes.size() );
	const auto kind = in.Read<Kind>();
	const uint32_t tick = in.Read<uint32_t>(), seq = in.Read<uint32_t>(), version = in.Read<uint32_t>();
	if ( !in.Ok() || !version || ( kind != mode && kind != Kind::Baseline && kind != Kind::Move ) )
	{
		return Outcome::Invalid;
	}
	if ( kind == Kind::Baseline )
	{
		if ( seq < board.through || version < board.version || tick < board.tick )
		{
			return Outcome::Old;
		}
		Board fresh{ tick, seq, version, {} };
		const uint16_t n = in.Read<uint16_t>();
		if ( !in.Ok() || n > kMaxPlayers || in.Remaining() != size_t( n ) * 9 )
		{
			return Outcome::Invalid;
		}
		for ( uint16_t i = 0; i < n; ++i )
		{
			Row r{ in.Read<uint32_t>(), in.Read<uint8_t>(), in.Read<uint32_t>() };
			if ( !r.id || ( i && r.id <= fresh.rows.back().id ) || ( r.team != red && r.team != blue ) )
			{
				return Outcome::Invalid;
			}
			fresh.rows.push_back( r );
		}
		board = std::move( fresh );
		return Outcome::Applied;
	}
	if ( kind == Kind::Move ? version <= board.version : seq <= board.through )
	{
		return Outcome::Old;
	}
	if ( !board.version || tick < board.tick )
	{
		return Outcome::Gap;
	}
	if ( kind == Kind::Move )
	{
		if ( seq != board.through || version != board.version + 1 )
		{
			return Outcome::Gap;
		}
		Row* row = board.Find( in.Read<uint32_t>() );
		const uint8_t team = in.Read<uint8_t>();
		if ( !row || ( team != red && team != blue ) || !in.Ok() || !in.AtEnd() )
		{
			return Outcome::Invalid;
		}
		row->team = team;
		board.version = version;
	}
	else if ( version != board.version || seq != board.through + 1 )
	{
		return Outcome::Gap;
	}
	else if ( kind == Kind::Award )
	{
		const uint8_t team = in.Read<uint8_t>();
		const uint32_t amount = in.Read<uint32_t>();
		if ( !in.Ok() || !in.AtEnd() || !board.Grant( team, amount ) )
		{
			return Outcome::Invalid;
		}
	}
	else
	{
		const uint16_t n = in.Read<uint16_t>();
		if ( !in.Ok() || n > board.rows.size() || in.Remaining() != size_t( n ) * 8 )
		{
			return Outcome::Invalid;
		}
		// Merge two sorted lists. Stage writes so a bad last row cannot partially apply.
		std::vector<std::pair<Row*, uint32_t>> writes;
		writes.reserve( n );
		auto row = board.rows.begin();
		for ( uint16_t i = 0; i < n; ++i )
		{
			const uint32_t id = in.Read<uint32_t>();
			while ( row != board.rows.end() && row->id < id )
			{
				++row;
			}
			if ( row == board.rows.end() || row->id != id )
			{
				return Outcome::Invalid;
			}
			writes.emplace_back( &*row, in.Read<uint32_t>() );
			++row;
		}
		for ( auto [target, points] : writes )
		{
			target->points = points;
		}
	}
	board.tick = tick;
	board.through = seq;
	return Outcome::Applied;
}

// Replay a stream without relying on socket timing. Exercise orderings that a
// reliable channel ordinarily hides, including a move arriving before an award.
void CheckOrdering( Kind mode )
{
	Board server = initial;
	const Packet a = Award( server, mode, 100, red, 10 );
	const Packet change = Move( server, 101, 42, blue );
	const Packet b = Award( server, mode, 101, blue, 10 );
	const Packet baseline = Snapshot( server );
	const Packet c = Award( server, mode, 102, red, 10 );
	Board observer;
	auto expect = [&]( const Packet& bytes, Outcome outcome, const Board& expected ) {
		Require( Receive( observer, mode, bytes ) == outcome && observer == expected, "ordering or atomicity" );
	};
	expect( Snapshot( initial ), Outcome::Applied, initial );
	expect( b, Outcome::Gap, initial );
	expect( change, Outcome::Gap, initial );
	expect( a, Outcome::Applied, first );
	expect( b, Outcome::Gap, first );
	expect( change, Outcome::Applied, moved );
	expect( a, Outcome::Old, moved );
	expect( c, Outcome::Gap, moved );
	Packet truncated = b;
	truncated.pop_back();
	expect( truncated, Outcome::Invalid, moved );
	Packet invalid = b;
	if ( mode == Kind::Totals )
	{
		// Repeat the first identity in the last row of this two-row update.
		std::copy_n( invalid.end() - 16, 4, invalid.end() - 8 );
	}
	else
	{
		invalid.push_back( 0 );
	}
	expect( invalid, Outcome::Invalid, moved );
	expect( b, Outcome::Applied, second );
	observer.rows.back().points = 99;
	expect( baseline, Outcome::Applied, second );
	expect( c, Outcome::Applied, third );
	expect( baseline, Outcome::Old, third );
	expect( change, Outcome::Old, third );
	expect( b, Outcome::Old, third );
	Board overflow = initial;
	overflow.rows[1].points = UINT32_MAX;
	const Board before = overflow;
	Require( !overflow.Grant( red, 10 ) && overflow == before, "overflow partially applied" );
}

double Millis( Clock::time_point since )
{
	return std::chrono::duration<double, std::milli>( Clock::now() - since ).count();
}

struct Observer
{
	net::Transport link;
	net::PeerId peer = 0;
	bool connected = false;
	Board board;
	std::vector<std::pair<Packet, Outcome>> journal;
	Clock::time_point requested{};
	int duplicates = 0, repairs = 0;
};

// Use reliable ordered ENet for the test stream. Suppress exactly one membership
// update above transport so retransmission cannot mask the recovery case.
void Live( Kind mode, uint16_t port )
{
	net::Transport server;
	Require( server.Listen( port, 4 ), "listen" );
	net::NetSimProxy proxy;
	net::NetSimConfig link;
	link.latencyMs = 25;
	link.jitterMs = 5;
	link.seed = 42;
	Require( proxy.Start( uint16_t( port + 1 ), "127.0.0.1", port, link ), "relay" );
	std::array<Observer, 4> observers;
	const char* names[] = { "direct", "delayed", "gap", "late" };
	Board authority = initial;
	const auto start = Clock::now();
	std::array<Clock::time_point, 4> issued{};
	size_t connected = 0, sent = 0, recovery = 0;
	auto send = [&]( size_t i, const Packet& packet ) {
		server.Send( observers[i].peer, 0, packet, true );
		sent += packet.size();
	};
	auto until = [&]( auto ready, const char* why ) {
		const auto deadline = Clock::now() + std::chrono::seconds( 10 );
		while ( !ready() )
		{
			Require( Clock::now() < deadline, why );
			proxy.Update( Millis( start ) / 1000.0 );
			std::vector<net::NetEvent> events;
			server.Poll( events );
			for ( const auto& e : events )
			{
				if ( e.type == net::NetEvent::Type::Connected )
				{
					// Only one join is initiated at a time.
					Require( connected && !observers[connected - 1].peer, "unexpected connection" );
					observers[connected - 1].peer = e.peer;
					send( connected - 1, Snapshot( authority ) );
				}
				else
				{
					Require( e.peer == observers[2].peer && e.data == repair && !recovery, "unexpected request" );
					const Packet snapshot = Snapshot( authority );
					recovery = repair.size() + snapshot.size();
					send( 2, snapshot );
				}
			}
			server.Flush();
			for ( size_t i = 0; i < connected; ++i )
			{
				Observer& o = observers[i];
				events.clear();
				o.link.Poll( events );
				for ( const auto& e : events )
				{
					if ( e.type == net::NetEvent::Type::Connected )
					{
						o.connected = true;
						continue;
					}
					Require( e.type == net::NetEvent::Type::Received && o.connected, "observer disconnected" );
					const Board before = o.board;
					const Outcome result = Receive( o.board, mode, e.data );
					o.journal.emplace_back( e.data, result );
					if ( result == Outcome::Gap )
					{
						Require( i == 2 && !o.repairs && o.board == first, "guessed missing membership" );
						++o.repairs;
						o.requested = Clock::now();
						o.link.Send( o.link.ServerPeer(), 0, repair, true );
						o.link.Flush();
					}
					else if ( result == Outcome::Old )
					{
						Require( o.board == before, "duplicate changed scores" );
						++o.duplicates;
					}
					else
					{
						Require( result == Outcome::Applied, "invalid message" );
						const uint32_t seq = o.board.through;
						const Board& expected = seq == 0 ? initial : seq == 1 ? ( o.board.version == 1 ? first : moved ) :
													 seq == 2 ? second : third;
						Require( o.board == expected, "incorrect confirmed scoreboard" );
						if ( seq > before.through )
						{
							const bool snapshot = e.data.front() == uint8_t( Kind::Baseline );
							const double recoveryMs = snapshot && o.repairs ? Millis( o.requested ) : 0;
							std::printf( "%s,%s,%u,%u,%s,%.3f,%.3f,%zu\n", Name( mode ), names[i], seq, o.board.version,
										 snapshot ? "baseline" : "award", Millis( issued[seq] ), recoveryMs,
										 snapshot && o.repairs ? recovery : size_t( 0 ) );
						}
					}
				}
			}
			std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		}
	};
	auto join = [&]( bool delayed ) {
		Observer& o = observers[connected++];
		Require( o.link.Connect( "127.0.0.1", uint16_t( port + ( delayed ? 1 : 0 ) ) ), "connect" );
		until( [&] { return o.connected && o.board == authority; }, "join baseline" );
	};
	auto broadcast = [&]( const Packet& packet ) {
		for ( size_t i = 0; i < connected; ++i )
		{
			send( i, packet );
		}
		server.Flush();
	};

	join( false );
	join( true );
	join( true );
	issued[1] = Clock::now();
	const Packet a = Award( authority, mode, 100, red, 10 );
	Require( authority == first, "first server result" );
	broadcast( a );
	// Change teams before polling any observer. The second award uses the new
	// roster at that same tick. Only the gap observer misses the change.
	const Packet change = Move( authority, 101, 42, blue );
	Require( authority == moved, "team move" );
	send( 0, change );
	send( 1, change );
	issued[2] = Clock::now();
	const Packet b = Award( authority, mode, 101, blue, 10 );
	Require( authority == second, "second server result" );
	broadcast( b );
	until( [&] {
		return observers[0].board == second && observers[1].board == second && observers[2].board == second;
	}, "roster recovery" );
	Require( observers[2].repairs == 1 && recovery == repair.size() + Snapshot( second ).size(), "repair count" );
	join( false );
	broadcast( a );
	broadcast( b );
	issued[3] = Clock::now();
	broadcast( Award( authority, mode, 102, red, 10 ) );
	Require( authority == third, "third server result" );
	until( [&] {
		return std::all_of( observers.begin(), observers.end(), []( const Observer& o ) { return o.board == third; } );
	}, "post-recovery award" );
	for ( const Observer& o : observers )
	{
		Require( o.duplicates == 2, "expected two old awards" );
		Board replay;
		for ( const auto& [packet, result] : o.journal )
		{
			Require( Receive( replay, mode, packet ) == result, "message replay order" );
		}
		Require( replay == third, "message replay scores" );
	}
	std::printf( "# %s: %zu server application bytes, %llu server UDP payload bytes, %zu repair bytes both ways\n", Name( mode ), sent,
				 (unsigned long long)server.BytesSent(), recovery );
}

// Encode once and apply at one observer, with a stable public roster. Fan-out
// is arithmetic on the encoded length, not a simulated network or link budget.
void Bench( int n, int recipients, Kind mode )
{
	Board server{ 99, 0, 1, {} };
	for ( int i = 0; i < n; ++i )
	{
		const bool eligible = i % 2 == 0 && i / 2 < recipients;
		server.rows.push_back( { uint32_t( 7 + 3 * i ), eligible ? red : blue, 0 } );
	}
	Board observer;
	const Packet baseline = Snapshot( server );
	Require( Receive( observer, mode, baseline ) == Outcome::Applied && observer == server, "bench join" );
	constexpr int warm = 100, samples = 1000;
	double issueMs = 0, applyMs = 0;
	size_t size = 0;
	for ( int i = 0; i < warm + samples; ++i )
	{
		const auto start = Clock::now();
		const Packet bytes = Award( server, mode, server.tick + 1, red, 10 );
		const auto encoded = Clock::now();
		const Outcome result = Receive( observer, mode, bytes );
		const auto end = Clock::now();
		Require( result == Outcome::Applied && observer == server, "bench mismatch" );
		size = bytes.size();
		Require( size == ( mode == Kind::Award ? 18u : 15u + 8u * size_t( recipients ) ), "award size" );
		if ( i >= warm )
		{
			issueMs += std::chrono::duration<double, std::milli>( encoded - start ).count();
			applyMs += std::chrono::duration<double, std::milli>( end - encoded ).count();
		}
	}
	for ( const Row& row : observer.rows )
	{
		Require( row.points == ( row.team == red ? 10u * ( warm + samples ) : 0u ), "wrong bench recipient" );
	}
	std::printf( "%d,%s,%d,%zu,%zu,%zu,%.3f,%.3f\n", n, Name( mode ), recipients, baseline.size(), size, size * size_t( n ),
				 issueMs * 1000 / samples, applyMs * 1000 / samples );
}
} // namespace

int SelectiveScores( bool benchmark )
{
	if ( benchmark )
	{
		std::puts( "players,mode,recipients,baseline_bytes,award_bytes,all_observers_bytes,issue_us,apply_us" );
		for ( int n : { 16, 255, 1023 } )
		{
			for ( int recipients : { 1, ( n + 1 ) / 2 } )
			{
				Bench( n, recipients, Kind::Totals );
				Bench( n, recipients, Kind::Award );
			}
		}
	}
	else
	{
		std::puts( "mode,observer,through,roster,source,age_ms,recovery_ms,recovery_bytes" );
		CheckOrdering( Kind::Totals );
		CheckOrdering( Kind::Award );
		Live( Kind::Totals, 48290 );
		Live( Kind::Award, 48292 );
	}
	return 0;
}
