#include "server.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace
{
using namespace cb;
using namespace cb::rules;

void Check( bool ok, const char* message )
{
	if ( !ok )
	{
		std::fprintf( stderr, "server declarations: %s\n", message );
		std::exit( 1 );
	}
}

Plan Build( const std::string& source )
{
	std::string error;
	const auto plan = Compile( source, error );
	Check( plan.has_value(), error.c_str() );
	return *plan;
}

void Reject( const std::string& source, const char* reason )
{
	std::string error;
	const auto result = Compile( source, error );
	Check( !result && error.find( reason ) != std::string::npos, error.empty() ? reason : error.c_str() );
}

const std::string award = R"(rules.teamAward { delivery="results", points=10 }
)";
const std::string binding = R"(rules.material { source="condition", normal="steel", worn="rust", below=30 }
)";
const std::string results = R"(rules.contact { field="condition", wear=1, visibility="public", delivery="results" }
)";
const std::string hidden = R"(rules.contact { field="condition", wear=1, visibility="private", delivery="appearance" }
)";

void CheckGraphs()
{
	const std::string graph = R"(rules.graph {copies=5,ticks=2}
local x=rules.integer {node="left",name="x",initial=0,min=0,max=10}
)";
	Reject( graph + "rules.every {ticks=2,apply={rules.add(x,1)}}", "stage jobs" );
	Reject( graph + "rules.integer {name='y',initial=0,min=0,max=10}", "node" );
	Reject( "rules.graph {copies=65536,ticks=1}", "copies" );
	Reject( "rules.stage {apply={}}", "stage jobs" );
	const auto events = Build( graph + R"(
		rules.stage {when={rules.lt(x,10)},apply={rules.add(x,1)}}
		rules.on {event="clear",apply={rules.set(x,0)}}
	)" );
	const auto published = Decode( events.Publish() );
	Check( published && published->program == events.program, "graph event codec" );
	const auto& timed = *published->program;
	auto sample = timed.Initial();
	Check( timed.Event( sample, 100, 1, "clear" ) == Result::Applied && sample.values[0] == 0,
		   "external input must run after coincident stages" );
	Check( timed.Event( sample, 101, 1, "clear" ) == Result::Old &&
		   timed.Event( sample, 102, 3, "clear" ) == Result::Gap && sample.tick == 100, "graph sequence" );
	Check( timed.Calculate( sample, 104 ) == Result::Applied && sample.values[0] == 2, "resume after input" );
	const auto linked = Build( graph + R"(
		local y=rules.integer {node="right",name="y",initial=0,min=0,max=10000}
		rules.stage {apply={rules.add(x,1)}}
		rules.stage {apply={rules.add(y,x),rules.set(x,0)}}
	)" );
	const auto wire = linked.Publish();
	const auto decoded = Decode( wire );
	Check( decoded && decoded->program == linked.program, "graph definition round trip" );
	for ( size_t i = 0; i < wire.size(); ++i )
	{
		Check( !Decode( { wire.begin(), wire.begin() + i } ), "truncated graph" );
	}
	const auto& g = *linked.program;
	auto gs = g.Initial();
	uint32_t skipped = 0;
	Check( g.Calculate( gs, 20000, &skipped ) == Result::Applied && skipped == 9999 &&
		   gs.values[0] == 0 && gs.values[1] == 10000, "ordered stages and repeated cycle" );
	gs = g.Initial();
	Check( g.Calculate( gs, UINT32_MAX ) == Result::Range && gs == g.Initial(), "jump overflow" );
	const auto read = Build( graph + R"(
		rules.stage {when={rules.lt(x,4)},apply={rules.add(x,1)}}
	)" );
	Check( read.program->Calculate( gs, 200 ) == Result::Applied && gs.values[0] == 4, "guarded counter skipped" );
	const auto rollback = Build( graph + R"(
		rules.stage {apply={rules.add(x,1)}}
		rules.stage {apply={rules.add(x,10)}}
	)" );
	gs = g.Initial();
	Check( rollback.program->Advance( gs, 2 ) == Result::Range && gs == g.Initial(), "stage rollback" );
	const auto ramp = Build( R"(
		rules.graph {copies=1,ticks=1}
		local x=rules.integer {node="a",name="x",initial=0,min=0,max=100000}
		local y=rules.integer {node="b",name="y",initial=0,min=0,max=100000000}
		rules.stage {apply={rules.add(x,1)}}
		rules.stage {apply={rules.add(y,x)}}
	)" );
	gs = ramp.program->Initial();
	Check( ramp.program->Calculate( gs, 4097 ) == Result::Budget && gs == ramp.program->Initial(), "unbounded graph search" );
	Check( ramp.program->Calculate( gs, 4096 ) == Result::Applied && gs.values[1] == 8390656, "read counter treated as output" );
}

void CheckPrograms()
{
	CheckGraphs();
	const std::string field = R"(local x = rules.integer {name="x", initial=0, min=-10, max=10}
)";
	const std::string job = R"(rules.every {ticks=1, apply={rules.add(x,1)}}
)";
	Reject( field, "1-16 jobs" );
	Reject( field + field, "duplicate integer" );
	Reject( R"(rules.integer {name="x",initial=1.5,min=0,max=1})", "signed 32-bit" );
	Reject( R"(rules.integer {name="x",initial=5,min=0,max=1}
rules.every {ticks=1,apply={rules.set("x",0)}})", "bounds" );
	Reject( field + R"(rules.every {ticks=0,apply={rules.set(x,0)}})", "ticks" );
	Reject( field + R"(rules.every {ticks=2,apply={rules.set(x,"absent")}})", "unknown integer" );
	Reject( field + R"(rules.every {ticks=2,apply={rules.eq(x,1)}})", "invalid operation" );
	Reject( field + R"(rules.every {ticks=2,apply={rules.set(x,1),rules.sub(x,1)}})", "duplicate write" );
	Reject( field + R"(rules.every {ticks=2,apply={[2]=rules.set(x,1)}})", "missing operation" );
	Reject( field + R"(rules.every {ticks=2,apply={[9]=rules.set(x,1)}})", "indices" );
	Reject( field + "for i=1,17 do " + job + " end", "16 jobs" );
	Reject( field + R"(rules.on {event="go",apply={}})", "1-8 changes" );

	const auto plan = Build( field + job + R"(
		rules.on {event="reset",apply={rules.set(x,0)}}
	)" );
	const auto bytes = plan.Publish();
	const auto defs = Decode( bytes );
	Check( defs && defs->program && defs->program == plan.program, "server and observer program differ" );
	for ( size_t i = 0; i < bytes.size(); ++i )
	{
		Check( !Decode( std::vector<uint8_t>( bytes.begin(), bytes.begin() + i ) ), "truncated program" );
	}
	auto bad = bytes;
	bad.push_back( 0 );
	Check( !Decode( bad ), "trailing program data" );
	for ( size_t index : { 3u, 4u, 5u } )
	{
		bad = bytes;
		bad[index] = 255;
		Check( !Decode( bad ), "invalid flag, count or name length" );
	}
	const Program& program = *defs->program;
	auto state = program.Initial();
	const auto before = state;
	Check( program.Advance( state, 11 ) == Result::Range && state == before, "range failure was not atomic" );
	Check( program.Event( state, 2, 1, "unknown" ) == Result::Invalid && state == before, "unknown event" );
	Check( program.Event( state, 10, 1, "reset" ) == Result::Applied && state.values[0] == 0, "event ordering" );
	Check( program.Advance( state, 9 ) == Result::Old && state.tick == 10, "rewind" );
	const auto confirmed = state;
	Check( program.Event( state, 9, 2, "reset" ) == Result::Gap && state == confirmed, "late unseen event" );
	auto snapshot = program.Snapshot( state );
	Check( !Build( field + job ).program->Restore( snapshot ), "snapshot from another program" );
	Check( plan.program->Restore( snapshot ) == state, "host and observer snapshot identity" );
	snapshot.back() = 127;
	Check( !program.Restore( snapshot ), "snapshot range" );
	snapshot.pop_back();
	Check( !program.Restore( snapshot ), "short snapshot" );

	const auto conflict = Build( field + job + job ).program.value();
	state = conflict.Initial();
	Check( conflict.Advance( state, 1 ) == Result::Conflict && state == before, "conflicting jobs" );
	const auto bounded = Build( field + R"(rules.every {ticks=1,apply={rules.set(x,1)}})" ).program.value();
	Check( bounded.Advance( state, 4097 ) == Result::Budget && state == before, "unbounded catch-up" );
	Check( bounded.Advance( state, 4096 ) == Result::Applied && state.tick == 4096, "budget boundary" );
	const auto overflow = Build( field + R"(
		local y = rules.integer {name="y", initial=2147483647, min=-2147483648, max=2147483647}
		rules.every {ticks=1, apply={rules.add(x,1),rules.add(y,1)}}
	)" ).program.value();
	state = overflow.Initial();
	Check( overflow.Advance( state, 1 ) == Result::Range && state == overflow.Initial(), "integer overflow" );
	const auto parallel = Build( field + R"(
		local y = rules.integer {name="y", initial=-1, min=-10, max=10}
		rules.every {ticks=2, apply={rules.add(x,1)}}
		rules.every {ticks=3, apply={rules.set(y,x)}}
	)" ).program.value();
	state = parallel.Initial();
	Check( parallel.Advance( state, 6 ) == Result::Applied && state.values[0] == 3 && state.values[1] == 2,
		   "simultaneous jobs must read the same inputs" );
	const auto last = Build( field + R"(rules.every {ticks=4294967295,apply={rules.add(x,1)}})" ).program.value();
	state = last.Initial();
	Check( last.Advance( state, UINT32_MAX ) == Result::Applied && state.values[0] == 1, "last tick" );
	Check( !parallel.CanCalculate() && !conflict.CanCalculate() && !bounded.CanCalculate(), "unsafe shortcut" );
	const auto stride = Build( field + R"(
		rules.every {ticks=2,when={rules.lt(x,7)},apply={rules.add(x,3)}}
	)" ).program.value();
	for ( int n = -10; n <= 10; ++n )
	{
		for ( uint32_t t = 0; t <= 20; ++t )
		{
			auto slow = stride.Initial();
			slow.values[0] = n;
			auto fast = slow;
			Check( stride.Advance( slow, t ) == Result::Applied && stride.Calculate( fast, t ) == Result::Applied &&
				   slow == fast, "elapsed stride or guard" );
		}
	}
	state = program.Initial();
	Check( program.Calculate( state, UINT32_MAX ) == Result::Range && state == program.Initial(), "elapsed range failure" );
	const auto changing = Build( field + R"(
		rules.every {ticks=1,when={rules.ge(x,0)},apply={rules.add(x,1)}}
	)" ).program.value();
	Check( !changing.CanCalculate() && changing.Calculate( state, 1 ) == Result::Invalid, "unsupported guard" );
}

void CheckCompiler()
{
	Reject( "", "no rules" );
	Reject( "rules.teamAward {", "declarations" );
	Reject( award + award, "duplicate teamAward" );
	Reject( binding + binding, "duplicate material" );
	Reject( results + results, "duplicate contact" );
	Reject( binding, "no matching contact field" );
	Reject( results, "requires a material binding" );
	Reject( R"(rules.contact {field="other",wear=1,visibility="public",delivery="shared"})" + binding, "no matching" );
	Reject( R"(rules.contact {field="hp",wear=1,visibility="private",delivery="shared"})", "private condition" );
	Reject( R"(rules.material {source="hp",below=8,normal="steel",worn="../other"})", "unknown material" );
	Reject( R"(rules.teamAward {points=10,delivery="shared",typo=5})", "typo" );
	Reject( R"(rules.teamAward {points=10,delivery="broadcast"})", "delivery" );
	Reject( R"(rules.contact {field="hp",wear=101})", "wear" );
	for ( const auto* value : { "-1", "0", "2.5", "0/0", "1/0", "4294967296", "'10'", "true" } )
	{
		Reject( std::string( "rules.teamAward {delivery='shared',points=" ) + value + "}", "points" );
	}
	Reject( "rules.material = nil", "readonly" );
	Reject( "require('other')", "nil" );
	Reject( "while true do end", "budget" );
	Reject( "local s='x' for i=1,24 do s=s..s end", "memory" );
	Reject( std::string( maxSource + 1, ' ' ), "64 KiB" );
	const std::string lift = R"(rules.heldForce { entity="props.thruster", key="K", axis="up", acceleration=40 }
)";
	Reject( lift + lift, "duplicate heldForce" );
	Reject( R"(rules.heldForce {entity="missing"})", "unknown heldForce entity" );
	Reject( R"(rules.heldForce {entity="props.thruster",key="YY",axis="up"})", "key" );
	Reject( R"(rules.heldForce {entity="props.thruster",key="Y",axis="left"})", "axis" );
	Reject( R"(rules.heldForce {entity="props.thruster",key="Y",axis="up",acceleration=1001})", "acceleration" );
	const auto mixed = Decode( Build( lift + award + results + binding ).Publish() );
	Check( mixed && mixed->award && mixed->binding && mixed->force && mixed->force->key == 'K' &&
		   mixed->force->axis == HeldForce::Axis::Up && mixed->force->acceleration == 40, "mixed declaration" );

	const Plan first = Build( award + binding + hidden );
	const Plan other = Build( R"(
		rules.teamAward {points=29, delivery="results"}
		rules.contact {field="state", wear=9, visibility="private", delivery="appearance"}
		rules.material {source="state", below=66, normal="rust", worn="steel"}
	)" );
	Check( other.binding != first.binding && other.points != first.points && other.Publish() == first.Publish(),
		   "hidden parameters affected the public definition" );
	Check( first.Publish() == materials::Packet{ 1, 1, 3 }, "private bytes" );
	Check( Build( hidden + binding + award ).Publish() == first.Publish(), "declaration order" );
	Check( Build( award ).Publish() == materials::Packet{ 1, 1, 0 }, "standalone award" );
	const auto altered = Decode( Build( R"(
		rules.material {source="patina", below=75, normal="rust", worn="steel"}
		rules.contact {field="patina", wear=3, visibility="public", delivery="shared"}
	)" ).Publish() );
	materials::Conditions pair{ { 7, 77 }, { 42, 78 } };
	Check( altered && !altered->award && altered->binding && altered->binding->Contact( pair, 7, 42 ) &&
		   altered->binding->Bind( pair.at( 7 ) ) == materials::Material::Steel &&
		   altered->binding->Bind( pair.at( 42 ) ) == materials::Material::Rust, "alternate material rule" );
}

// Lengths frame small test packets on disk only. All messages are from the
// original two experiments. Never write the Plan or Luau to the recording.
void Record( std::ostream& stream, const Plan& plan )
{
	auto send = [&]( const materials::Packet& bytes ) {
		Check( bytes.size() < 128, "fixture packet too big" );
		stream.put( char( bytes.size() ) );
		if ( !bytes.empty() )
		{
			stream.write( reinterpret_cast<const char*>( bytes.data() ), std::streamsize( bytes.size() ) );
		}
	};
	Check( plan.award && plan.condition, "fixtures require both declarations" );
	send( plan.Publish() );
	using namespace score_test;
	Board board{ 99, 0, 1, { { 7, red, 3 }, { 42, red, 8 }, { 81, blue, 5 } } };
	send( Snapshot( board ) );
	send( Award( board, *plan.award, 100, red, plan.points, AmountSource::Declaration ) );
	send( Move( board, 101, 42, blue ) );
	send( Award( board, *plan.award, 101, blue, plan.points, AmountSource::Declaration ) );
	send( Snapshot( board ) );

	using namespace materials;
	World world{ plan.binding, { { 7, 31 }, { 42, 33 } } };
	Publisher server;
	auto baseline = [&]( const std::set<Id>& visible ) {
		return server.Baseline( world, *plan.condition, visible, RuleSource::Declaration );
	};
	auto contact = [&]() {
		Check( world.rule.Contact( world.items, 7, 42 ), "server contact" );
		return server.AfterContact( world, 7, 42 );
	};
	const auto initial = baseline( { 7, 42 } );
	send( initial );
	send( contact() );
	const auto transition = contact();
	send( transition );
	send( baseline( { 7 } ) );
	const auto partial = contact();
	Check( partial.size() == ( plan.condition == Mode::Appearance ? 0u : 10u ), "partial visibility" );
	send( partial );
	send( baseline( {} ) );
	for ( int i = 0; i < 3; ++i )
	{
		Check( contact().empty(), "out-of-scope change" );
	}
	send( transition );
	send( baseline( { 7, 42 } ) );
	send( initial );
	world.items.at( 7 ) = 30;
	send( baseline( { 7, 42 } ) );
	send( contact() );
}
} // namespace

int main( int argc, char** argv )
{
	Check( argc == 3, "usage: cb_rule_tests SOURCE RECORDING" );
	CheckCompiler();
	CheckPrograms();
	std::ifstream source( argv[1], std::ios::binary );
	const std::string module{ std::istreambuf_iterator<char>( source ), {} };
	const auto shared = Build( module );
	Check( shared.Publish() == Build( module ).Publish(), "repeat generation" );
	std::ofstream out( argv[2], std::ios::binary );
	Record( out, Build( award + results + binding ) );
	Record( out, shared );
	Record( out, Build( award + hidden + binding ) );
	out.close();
	Check( bool( out ), "writing recording" );
	std::puts( "Server declarations OK" );
}
