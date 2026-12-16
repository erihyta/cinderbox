// Generic native observer. The fixture supplies inputs and independent expected
// values. Neither the field layout nor the operation semantics come from it.
#include "rules.h"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>

namespace
{
using namespace cb::rules;
using Bytes = std::vector<uint8_t>;

void Check( bool ok, const char* what, uint32_t tick = 0 )
{
	if ( !ok )
	{
		std::fprintf( stderr, "schedule at tick %u: %s\n", tick, what );
		std::exit( 1 );
	}
}

struct Checkpoint
{
	uint32_t tick;
	std::string event;
	State expected;
};

std::vector<Checkpoint> Read( const Program& program, const char* path )
{
	std::ifstream input( path );
	std::string line, word;
	std::getline( input, line );
	std::istringstream header( line );
	Check( ( header >> word ) && word == "tick" && ( header >> word ) && word == "event", "fixture header" );
	for ( const auto& field : program.fields )
	{
		Check( ( header >> word ) && word == field.name, "fixture schema" );
	}
	Check( !( header >> word ), "unexpected field" );
	std::vector<Checkpoint> rows;
	uint32_t sequence = 0;
	while ( std::getline( input, line ) )
	{
		std::istringstream record( line );
		Checkpoint row{};
		Check( ( record >> row.tick >> row.event ) && ( rows.empty() || rows.back().tick <= row.tick ), "fixture order" );
		if ( row.event != "-" )
		{
			++sequence;
		}
		row.expected.tick = row.tick;
		row.expected.sequence = sequence;
		for ( size_t i = 0; i < program.fields.size(); ++i )
		{
			Check( bool( record >> row.expected.values[i] ), "expected value", row.tick );
		}
		Check( !( record >> word ), "extra column", row.tick );
		rows.push_back( row );
	}
	Check( !rows.empty(), "empty fixture" );
	return rows;
}

void Replay( const Program& program, State& state, const Checkpoint& row )
{
	if ( row.event == "-" )
	{
		Check( program.Advance( state, row.tick ) == Result::Applied, "advance", row.tick );
	}
	else
	{
		const uint32_t seq = row.expected.sequence;
		const State before = state;
		Check( program.Event( state, row.tick, seq + 1, row.event ) == Result::Gap && state == before, "gap", row.tick );
		Check( program.Event( state, row.tick, seq, row.event ) == Result::Applied, "event", row.tick );
		Check( program.Event( state, row.tick, seq, row.event ) == Result::Old, "duplicate", row.tick );
	}
	Check( state == row.expected, "state differs from expected values", row.tick );
}

// Inspect a module without the regression fixture. Each argument is a target
// tick, optionally followed by a confirmed event to apply at that tick.
void Run( const Program& program, int count, char** samples )
{
	State state = program.Initial();
	std::printf( "tick,sequence" );
	for ( const auto& field : program.fields )
	{
		std::printf( ",%s", field.name.c_str() );
	}
	std::puts( "" );
	for ( int i = 0; i < count; ++i )
	{
		const std::string_view token( samples[i] );
		const size_t separator = token.find( ':' );
		const auto number = token.substr( 0, separator );
		uint32_t tick = 0;
		const char* end = number.data() + number.size();
		const auto parsed = std::from_chars( number.data(), end, tick );
		Check( parsed.ec == std::errc{} && parsed.ptr == end, "expected TICK or TICK:EVENT" );
		const Result result = separator == std::string_view::npos ? program.Advance( state, tick ) :
			program.Event( state, tick, state.sequence + 1, token.substr( separator + 1 ) );
		Check( result != Result::Invalid, "unknown event", tick );
		Check( result != Result::Budget, "catch-up limit exceeded, add an intermediate tick", tick );
		Check( result != Result::Conflict, "conflicting changes", tick );
		Check( result != Result::Range, "integer outside declared bounds", tick );
		Check( result == Result::Applied, "ticks must be in order", tick );
		std::printf( "%u,%u", state.tick, state.sequence );
		for ( size_t j = 0; j < program.fields.size(); ++j )
		{
			std::printf( ",%d", state.values[j] );
		}
		std::puts( "" );
	}
}
} // namespace

int main( int argc, char** argv )
{
	const bool run = argc >= 3 && std::string_view( argv[2] ) == "--run";
	Check( run ? argc >= 4 : argc == 3, "usage: cb_schedule RULES CHECKPOINTS | --run TICK[:EVENT] ..." );
	std::ifstream input( argv[1], std::ios::binary );
	const Bytes bytes{ std::istreambuf_iterator<char>( input ), {} };
	const auto defs = Decode( bytes );
	Check( defs && defs->program, "missing program" );
	const auto& program = *defs->program;
	if ( run )
	{
		Run( program, argc - 3, argv + 3 );
		return 0;
	}
	const auto rows = Read( program, argv[2] );
	State stepped = program.Initial();
	State scheduled = stepped;
	std::vector<Bytes> snapshots;
	for ( const auto& row : rows )
	{
		while ( stepped.tick < row.tick )
		{
			Check( program.Advance( stepped, stepped.tick + 1 ) == Result::Applied, "single step", stepped.tick );
		}
		Replay( program, stepped, row );
		Replay( program, scheduled, row );
		snapshots.push_back( program.Snapshot( scheduled ) );
	}

	// Every checkpoint is a potential late join or a repair baseline.
	for ( size_t i = 0; i < rows.size(); ++i )
	{
		auto state = program.Restore( snapshots[i] );
		Check( state && *state == rows[i].expected, "restore", rows[i].tick );
		for ( size_t j = i + 1; j < rows.size(); ++j )
		{
			Replay( program, *state, rows[j] );
		}
	}
	std::printf( "%zu fields, %zu jobs, %zu definition bytes, %zu snapshot bytes, %u ticks, %u events, %zu joins\n",
				 program.fields.size(), program.jobs.size(), bytes.size(), snapshots.front().size(),
				 scheduled.tick, scheduled.sequence, rows.size() );
}
