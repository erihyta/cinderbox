// This executable has no Luau library or access to the source module.
#include "rules.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string_view>

namespace
{
using namespace cb;
using namespace cb::rules;
using Bytes = std::vector<uint8_t>;

void Check( bool ok, const char* message )
{
	if ( !ok )
	{
		std::fprintf( stderr, "rule observer: %s\n", message );
		std::exit( 1 );
	}
}

Bytes Read( std::istream& recording )
{
	const int length = recording.get();
	Check( length >= 0 && length < 128, "missing or oversized test packet" );
	Bytes bytes( size_t( length ), 0 );
	if ( length )
	{
		recording.read( reinterpret_cast<char*>( bytes.data() ), length );
		Check( bool( recording ), "short test packet" );
	}
	return bytes;
}

void CheckFormat( const Bytes& bytes )
{
	Check( bytes == Bytes{ 1, 2, 10, 0, 0, 0, 2, 30, 1, 1, 2 }, "shared definition bytes" );
	for ( size_t i = 0; i < bytes.size(); ++i )
	{
		Check( !Decode( Bytes( bytes.begin(), bytes.begin() + i ) ), "accepted a truncated definition" );
	}
	for ( size_t i : { 0, 1, 6, 7, 8, 9, 10 } )
	{
		auto invalid = bytes;
		invalid[i] = 255;
		Check( !Decode( invalid ), "accepted invalid version, mode, range or asset" );
	}
	auto extra = bytes;
	extra.push_back( 0 );
	Check( !Decode( extra ) && !Decode( { 1, 0, 0 } ) && !Decode( { 1, 2, 0, 0, 0, 0, 0 } ), "invalid definition" );
}

void Scores( const Definitions& defs, std::istream& recording )
{
	using namespace score_test;
	Board view;
	auto apply = [&]( const Bytes& packet ) {
		Check( Receive( view, *defs.award, packet, defs.points ) == Outcome::Applied, "score update" );
	};
	apply( Read( recording ) );
	auto award = [&]( uint8_t team ) {
		Board expected = view;
		const auto change = Read( recording );
		apply( change );
		if ( *defs.award == Kind::Award )
		{
			Check( change.size() == 14 && expected.Grant( team, defs.points ) && expected.rows == view.rows,
				   "award differs from declaration" );
		}
		Check( Receive( view, *defs.award, change, defs.points ) == Outcome::Old, "duplicate award" );
	};
	award( red );
	Check( view.rows == std::vector<Row>{ { 7, red, 13 }, { 42, red, 18 }, { 81, blue, 5 } }, "first award" );
	apply( Read( recording ) ); // player 42 changes teams
	award( blue );
	Check( view == Board{ 101, 2, 2, { { 7, red, 13 }, { 42, blue, 28 }, { 81, blue, 15 } } }, "second award" );
	Board late;
	Check( Receive( late, *defs.award, Read( recording ) ) == Outcome::Applied && late == view, "score late join" );
}

void Materials( const Definitions& defs, std::istream& recording, std::ostream& trace, const char* label )
{
	using namespace materials;
	View view;
	for ( int i = 0; i < 11; ++i )
	{
		const auto packet = Read( recording );
		const auto expected = i == 6 || i == 8 ? Status::Old : Status::Applied;
		if ( !packet.empty() )
		{
			Check( view.Receive( packet, defs.binding ) == expected, "material update" );
		}
		else
		{
			Check( !defs.binding && ( i == 1 || i == 4 ), "missing public update" );
		}
		Check( view.mode == *defs.condition && view.rule == defs.binding, "material baseline disagrees with declaration" );
		Check( defs.binding || view.known.empty(), "private condition disclosed" );
		if ( i == 7 )
		{
			View late;
			Check( packet.size() == 18 && late.Receive( packet, defs.binding ) == Status::Applied && late == view,
				   "material late join" );
		}
		trace << label << ',' << i;
		for ( Id id : { 7u, 42u } )
		{
			int handle = 0;
			if ( view.looks.contains( id ) )
			{
				const auto material = defs.binding ? defs.binding->Bind( view.known.at( id ) ) : view.looks.at( id );
				Check( material == view.looks.at( id ), "generated binding differs from native view" );
				handle = int( material );
			}
			trace << ',' << handle;
		}
		trace << '\n';
	}
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 4, "usage: cb_rule_view RULES RECORDING TRACE" );
	std::ifstream file( argv[1], std::ios::binary );
	const Bytes generated{ std::istreambuf_iterator<char>( file ), {} };
	CheckFormat( generated );
	std::ifstream recording( argv[2], std::ios::binary );
	std::ofstream trace( argv[3] );
	for ( const char* label : { "results", "shared", "private" } )
	{
		const auto packet = Read( recording );
		const bool shared = std::string_view( label ) == "shared";
		Check( !shared || packet == generated, "server definition differs from build output" );
		const auto defs = Decode( shared ? generated : packet );
		Check( defs && defs->award && defs->condition, "expected both operations" );
		Scores( *defs, recording );
		Materials( *defs, recording, trace, label );
	}
	Check( recording.peek() == EOF, "extra packets" );
	trace.close();
	Check( bool( trace ), "writing material trace" );
	std::puts( "Native rule observer OK" );
}
