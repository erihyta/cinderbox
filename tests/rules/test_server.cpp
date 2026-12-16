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
