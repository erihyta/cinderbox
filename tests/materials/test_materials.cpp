#include "material_stream.h"
#include "netsim.h"
#include "transport.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>

namespace
{
using namespace cb;
using namespace cb::materials;
using Clock = std::chrono::steady_clock;
constexpr Id a = 7, b = 42;
constexpr std::array modes{ Mode::Results, Mode::Shared, Mode::Appearance };

const char* Name( Mode mode )
{
	return mode == Mode::Results ? "results" : mode == Mode::Shared ? "shared" : "private";
}

void Check( bool ok, const char* why )
{
	if ( !ok )
	{
		std::fprintf( stderr, "material bindings: %s\n", why );
		std::exit( 1 );
	}
}

void Contact( World& world, Id other = b )
{
	Check( world.rule.Contact( world.items, a, other ), "authority rejected contact" );
}

void CheckView( const View& view, Mode mode, const World& world, const std::set<Id>& visible )
{
	Looks expected;
	Conditions values;
	for ( Id id : visible )
	{
		const uint8_t v = world.items.at( id );
		expected[id] = v < 30 ? Material::Rust : Material::Steel;
		if ( mode != Mode::Appearance )
		{
			values[id] = v;
		}
	}
	Check( view.mode == mode && view.looks == expected && view.known == values, "confirmed projection" );
	Check( view.rule.has_value() == ( mode != Mode::Appearance ), "private rule exposed" );
}

void CheckRules()
{
	for ( int x = 0; x <= 100; ++x )
	{
		for ( int y = 0; y <= 100; ++y )
		{
			World world{ {}, { { a, uint8_t( x ) }, { b, uint8_t( y ) } } };
			Publisher server;
			View view;
			Check( view.Receive( server.Baseline( world, Mode::Shared, { a, b } ) ) == Status::Applied, "starting values" );
			Contact( world );
			Check( world.items.at( a ) == ( x ? x - 1 : 0 ) && world.items.at( b ) == ( y ? y - 1 : 0 ), "saturating wear" );
			Check( view.Receive( server.AfterContact( world, a, b ) ) == Status::Applied, "shared evaluation" );
			CheckView( view, Mode::Shared, world, { a, b } );
		}
	}
	// Confirm the client uses the declaration, including a different threshold,
	// decrement and material mapping. No authored expression or script is sent.
	World world{ { 75, 3, Material::Rust, Material::Steel }, { { a, 77 }, { b, 78 } } };
	Publisher server;
	View view;
	Check( view.Receive( server.Baseline( world, Mode::Shared, { a, b } ) ) == Status::Applied, "alternate rule" );
	Contact( world );
	Check( view.Receive( server.AfterContact( world, a, b ) ) == Status::Applied && view.known.at( a ) == 74 &&
		   view.known.at( b ) == 75 && view.looks.at( a ) == Material::Steel && view.looks.at( b ) == Material::Rust, "declared rule" );
}

// Two different hidden histories with the same permitted appearance must
// produce the same bytes, including the observer's revision numbers.
std::vector<Packet> PrivateStream( uint8_t first, uint8_t second, Id hidden, int contacts )
{
	World world{ {}, { { a, first }, { b, second }, { hidden, 91 } } };
	Publisher server;
	std::vector<Packet> packets{ server.Baseline( world, Mode::Appearance, { a, b } ) };
	for ( int i = 0; i < contacts; ++i )
	{
		Contact( world, hidden );
		Check( server.AfterContact( world, a, hidden ).empty(), "unchanged private appearance emitted an update" );
	}
	Contact( world );
	packets.push_back( server.AfterContact( world, a, b ) );
	packets.push_back( server.Baseline( world, Mode::Appearance, { a, b } ) );
	return packets;
}

void CheckPrivacy()
{
	const auto packets = PrivateStream( 31, 50, 91, 1 );
	Check( packets == PrivateStream( 44, 99, 1234, 14 ), "hidden state affected public bytes" );
	Check( packets[0].size() == 18 && packets[1].size() == 10 && packets[2].size() == 18, "appearance payload" );
	View view;
	for ( const auto& p : packets )
	{
		Check( view.Receive( p ) == Status::Applied && !view.rule && view.known.empty(), "appearance retained private state" );
	}
	Check( view.looks.at( a ) == Material::Rust && view.looks.at( b ) == Material::Steel, "private threshold" );
}

void CheckPartialVisibility( Mode mode )
{
	// Change the other ID, its condition and the order of the contact. Even
	// a visible threshold crossing must disclose only the permitted row.
	auto project = [mode]( Id hidden, uint8_t value, bool reverse ) {
		World world{ {}, { { a, 30 }, { hidden, value } } };
		Publisher server;
		View view;
		const Packet join = server.Baseline( world, mode, { a } );
		Check( view.Receive( join ) == Status::Applied, "single visible item" );
		const Id first = reverse ? hidden : a, second = reverse ? a : hidden;
		Check( world.rule.Contact( world.items, first, second ), "partial contact" );
		const Packet update = server.AfterContact( world, first, second );
		Check( update.size() == 10 && view.Receive( update ) == Status::Applied, "single visible change" );
		CheckView( view, mode, world, { a } );
		return std::array{ join, update };
	};
	Check( project( 1, 30, true ) == project( 1234, 85, false ), "hidden participant affected observer bytes" );
}

void CheckRecovery( Mode mode )
{
	World world{ {}, { { a, 30 }, { b, 31 } } };
	Publisher server;
	View view;
	const Packet join = server.Baseline( world, mode, { a, b } );
	Check( view.Receive( join ) == Status::Applied, "initial baseline" );
	const View before = view;
	Contact( world );
	const Packet dropped = server.AfterContact( world, a, b );
	Packet bad = dropped;
	bad.pop_back();
	Check( view.Receive( bad ) == Status::Invalid && view == before, "truncated update" );
	bad = dropped;
	// Unknown second ID for a contact, out-of-range value or unknown asset for results.
	bad.back() = 255;
	Check( view.Receive( bad ) == Status::Invalid && view == before, "bad update changed a row" );
	Contact( world );
	const Packet ahead = server.AfterContact( world, a, b );
	Check( view.Receive( ahead ) == Status::Gap && view == before, "missed change" );
	const Packet restore = server.Baseline( world, mode, { a, b } );
	bad = restore;
	bad[mode == Mode::Appearance ? bad.size() - 1 : 8] = 255;
	Check( view.Receive( bad ) == Status::Invalid && view == before, "uninstalled material accepted" );
	Check( view.Receive( restore ) == Status::Applied, "repair" );
	const View repaired = view;
	Check( view.Receive( ahead ) == Status::Old && view.Receive( dropped ) == Status::Old && view == repaired, "late changes" );
	CheckView( view, mode, world, { a, b } );

	Check( view.Receive( server.Baseline( world, Mode::Appearance, { a } ) ) == Status::Applied, "policy replacement" );
	Check( view.Receive( restore ) == Status::Old, "old permission leaked back" );
	CheckView( view, Mode::Appearance, world, { a } );
}

// One batch for a pair on each confirmed contact. Count serialized payload
// for one observer independently of ENet headers, baselines and retransmission.
void Measure( Mode mode )
{
	World world{ {}, { { a, 100 }, { b, 90 } } };
	Publisher server;
	View view;
	const Packet join = server.Baseline( world, mode, { a, b } );
	Check( view.Receive( join ) == Status::Applied, "benchmark join" );
	size_t messages = 0, bytes = 0;
	for ( int i = 0; i < 100; ++i )
	{
		Contact( world );
		const Packet packet = server.AfterContact( world, a, b );
		if ( !packet.empty() )
		{
			++messages;
			bytes += packet.size();
			Check( view.Receive( packet ) == Status::Applied, "benchmark update" );
		}
		CheckView( view, mode, world, { a, b } );
	}
	Check( messages == ( mode == Mode::Appearance ? 2u : 100u ), "unexpected change count" );
	std::printf( "%s,%zu,%zu,%zu\n", Name( mode ), join.size(), messages, bytes );
}

class Link
{
public:
	explicit Link( uint16_t port )
	{
		net::NetSimConfig config;
		config.latencyMs = 25;
		config.jitterMs = 5;
		config.seed = 42;
		Check( m_server.Listen( port, 1 ) && m_proxy.Start( uint16_t( port + 1 ), "127.0.0.1", port, config ) &&
			   m_client.Connect( "127.0.0.1", uint16_t( port + 1 ) ), "loopback startup" );
		while ( !m_peer || !m_joined )
		{
			Check( Pump().empty(), "data before connect" );
		}
	}

	Packet Deliver( const Packet& bytes )
	{
		m_server.Send( m_peer, 0, bytes, true );
		m_server.Flush();
		for ( ;; )
		{
			Packet received = Pump();
			if ( !received.empty() )
			{
				return received;
			}
		}
	}

private:
	Packet Pump()
	{
		const double elapsed = std::chrono::duration<double>( Clock::now() - m_start ).count();
		Check( elapsed < 15, "loopback timeout" );
		m_proxy.Update( elapsed );
		std::vector<net::NetEvent> events;
		m_server.Poll( events );
		for ( const auto& e : events )
		{
			Check( e.type == net::NetEvent::Type::Connected, "server connection" );
			m_peer = e.peer;
		}
		events.clear();
		m_client.Poll( events );
		for ( const auto& e : events )
		{
			if ( e.type == net::NetEvent::Type::Received )
			{
				return e.data;
			}
			Check( e.type == net::NetEvent::Type::Connected, "observer connection" );
			m_joined = true;
		}
		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		return {};
	}

	Clock::time_point m_start = Clock::now();
	net::Transport m_server, m_client;
	net::NetSimProxy m_proxy;
	net::PeerId m_peer = 0;
	bool m_joined = false;
};

void Live( Mode mode, uint16_t port, std::ostream* trace )
{
	Link link( port );
	Publisher server;
	View observer;
	World world{ {}, { { a, 31 }, { b, 33 } } };
	std::set<Id> visible{ a, b };
	std::vector<std::pair<Packet, View>> journal;
	int frame = 0;
	auto deliver = [&]( const Packet& bytes, Status expected = Status::Applied ) {
		if ( !bytes.empty() )
		{
			const Packet received = link.Deliver( bytes );
			Check( observer.Receive( received ) == expected, "unexpected delivery result" );
			journal.emplace_back( received, observer );
		}
		CheckView( observer, mode, world, visible );
		if ( trace )
		{
			auto asset = [&]( Id id ) { return observer.looks.contains( id ) ? int( observer.looks.at( id ) ) : 0; };
			*trace << Name( mode ) << ',' << frame << ',' << asset( a ) << ',' << asset( b ) << '\n';
		}
		++frame;
	};

	const Packet initial = server.Baseline( world, mode, visible );
	deliver( initial );
	Contact( world ); // 30 is still steel
	deliver( server.AfterContact( world, a, b ) );
	Contact( world ); // 29 changes only the first material
	const Packet transition = server.AfterContact( world, a, b );
	deliver( transition );
	visible = { a };
	deliver( server.Baseline( world, mode, visible ) );
	Contact( world );
	const Packet partial = server.AfterContact( world, a, b );
	Check( partial.size() == ( mode == Mode::Appearance ? 0u : 10u ), "hidden participant sent" );
	deliver( partial );

	visible.clear();
	deliver( server.Baseline( world, mode, visible ) );
	for ( int i = 0; i < 3; ++i )
	{
		Contact( world );
		Check( server.AfterContact( world, a, b ).empty(), "out-of-scope contact sent" );
	}
	deliver( transition, Status::Old ); // delayed, cannot resurrect the hidden items
	visible = { a, b };
	const Packet current = server.Baseline( world, mode, visible );
	deliver( current );
	View late;
	Check( late.Receive( current ) == Status::Applied && late == observer, "late join differs from re-entry" );
	deliver( initial, Status::Old ); // an old baseline cannot rewind either material
	world.items.at( a ) = 30; // authoritative correction back across the boundary
	deliver( server.Baseline( world, mode, visible ) );
	Contact( world );
	deliver( server.AfterContact( world, a, b ) );
	View replay;
	for ( const auto& [bytes, confirmed] : journal )
	{
		replay.Receive( bytes );
		Check( replay == confirmed, "replay differs" );
	}
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 1 || ( argc == 3 && std::string( argv[1] ) == "--trace" ), "usage: cb_materials [--trace FILE]" );
	std::ofstream trace;
	if ( argc == 3 )
	{
		trace.open( argv[2] );
		Check( trace.is_open(), "trace open" );
	}
	CheckRules();
	CheckPrivacy();
	std::puts( "mode,baseline_bytes,updates,update_bytes" );
	uint16_t port = 48370;
	for ( Mode mode : modes )
	{
		CheckPartialVisibility( mode );
		CheckRecovery( mode );
		Measure( mode );
		Live( mode, port, argc == 3 ? &trace : nullptr );
		port += 2;
	}
	if ( argc == 3 )
	{
		trace.close();
		Check( !trace.fail(), "trace write" );
	}
	return 0;
}
