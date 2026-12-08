#include "sheet_names.h"

#include "expr.h"
#include "sheet_rules.h"
#include "sheet_v1.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace cb::sheet
{

namespace
{

// Cues the engine itself sends: events no mod declares.
const char* const kBuiltInCues[] = { "spawned", "destroying", "jumped", "landed", "footstep", "impact" };

std::string Trimmed( const std::string& s )
{
	const size_t first = s.find_first_not_of( " \t\r\n" );
	if ( first == std::string::npos )
	{
		return std::string();
	}
	const size_t last = s.find_last_not_of( " \t\r\n" );
	return s.substr( first, last - first + 1 );
}

size_t Distance( const std::string& a, const std::string& b )
{
	std::vector<size_t> row( b.size() + 1 );
	for ( size_t j = 0; j <= b.size(); ++j )
	{
		row[j] = j;
	}
	for ( size_t i = 1; i <= a.size(); ++i )
	{
		size_t diagonal = row[0];
		row[0] = i;
		for ( size_t j = 1; j <= b.size(); ++j )
		{
			const size_t above = row[j];
			row[j] = std::min( { row[j] + 1, row[j - 1] + 1, diagonal + ( a[i - 1] == b[j - 1] ? 0 : 1 ) } );
			diagonal = above;
		}
	}
	return row[b.size()];
}

// " (did you mean NAME?)" for the closest name there is, when one is close enough to be what was meant.
std::string Meant( const std::string& name, const std::set<std::string>& among )
{
	constexpr size_t kLongest = 64; // (a name longer than any declared one is no misspelling of one)
	if ( name.size() > kLongest )
	{
		return std::string();
	}
	std::string best;
	size_t bestDistance = std::max<size_t>( 2, name.size() / 3 ) + 1;
	for ( const std::string& candidate : among )
	{
		const size_t d = Distance( name, candidate );
		if ( d < bestDistance )
		{
			bestDistance = d;
			best = candidate;
		}
	}
	return best.empty() ? std::string() : " (did you mean " + best + "?)";
}

const std::set<std::string>& Of( const Names& names, const char* kind )
{
	static const std::set<std::string> kNone;
	auto it = names.byKind.find( kind );
	return it != names.byKind.end() ? it->second : kNone;
}

// One name as a property holds it ("melee.hit" as a reaction's event).
void CheckName( const Names& names, const char* kind, const std::string& value, const std::string& property, Strings& out )
{
	const std::string name = Trimmed( value );
	if ( name.empty() || names.Has( kind, name ) )
	{
		return;
	}
	const std::string what = std::string( kind ) == "item" ? "item kind" : kind;
	out.push_back( property + ": no mod declares the " + what + " \"" + name + "\"" + Meant( name, Of( names, kind ) ) + "." );
}

// A name as an expression reads it: a mod's field, event or item kind; a key ("held.dash"); or one
// of the reader's own, which is not a mod's to declare.
void CheckRead( const Names& names, const std::string& written, const std::string& property, Strings& out )
{
	std::string path, name;
	expr::SplitName( written, path, name );
	for ( const char* key : { "held.", "pressed." } )
	{
		if ( name.rfind( key, 0 ) == 0 )
		{
			const std::string action = name.substr( std::string( key ).size() );
			if ( action != "jump" && action != "sprint" && names.Has( "action", action ) == false )
			{
				out.push_back( property + ": no mod declares the action \"" + action + "\"" + Meant( action, Of( names, "action" ) ) + "." );
			}
			return;
		}
	}
	if ( name.rfind( "hand.", 0 ) == 0 )
	{
		// "hand.gun.rounds": a field of the item in the hand.
		CheckName( names, "field", name.substr( 5 ), property, out );
		return;
	}
	for ( const char* key : { "carried.", "using." } )
	{
		if ( name.rfind( key, 0 ) == 0 )
		{
			// "carried.gun.pistol", "using.gun.pistol": the kind is what is declared.
			CheckName( names, "item", name.substr( std::string( key ).size() ), property, out );
			return;
		}
	}
	const size_t dot = name.find( '.' );
	if ( dot == std::string::npos || names.declared.count( name ) != 0 )
	{
		return; // one of the reader's own (speed, is_local, a stance), or declared
	}
	const std::string prefix = name.substr( 0, dot );
	for ( const char* own : { "ui", "event", "slot", "row", "motion", "ready", "cooldown", "uses", "remaining" } )
	{
		if ( prefix == own )
		{
			return;
		}
	}
	if ( names.Has( "mod", prefix ) )
	{
		out.push_back( property + ": no mod declares \"" + name + "\"" + Meant( name, names.declared ) + "." );
	}
	else
	{
		out.push_back( property + ": \"" + name + "\" is of no mod this server has (\"" + prefix + "\")" + Meant( name, names.declared ) + "." );
	}
}

// An expression's names. `compiled`: also what is not an expression, and a curve, are said; it nests
// `limit` levels at most (as written, or joined by the sheet compiler: expr.h).
void CheckExpression( const Names& names, const std::string& text, const std::string& property, Strings& out, bool compiled,
					  int limit = expr::kMaxNesting )
{
	if ( Trimmed( text ).empty() )
	{
		return;
	}
	expr::Program program;
	std::string error;
	if ( expr::Compile( text, program, error, limit ) == false )
	{
		if ( compiled )
		{
			out.push_back( property + ": " + error );
		}
		return;
	}
	if ( compiled && program.curves.empty() == false )
	{
		out.push_back( property + ": curve(" + program.curves[0] + ", ...): a sheet has no curves (yet)" );
	}
	if ( names.known == false )
	{
		return;
	}
	std::set<std::string> seen;
	for ( const std::string& name : program.names )
	{
		if ( seen.insert( name ).second )
		{
			CheckRead( names, name, property, out );
		}
	}
}

// "{pistol.ammo} / 12", "[{key:pickup}] Pick up {look:pickup.target}": what is between braces.
void CheckFormat( const Names& names, const std::string& format, const std::string& property, Strings& out )
{
	size_t at = 0;
	while ( true )
	{
		const size_t open = format.find( '{', at );
		const size_t close = open != std::string::npos ? format.find( '}', open ) : std::string::npos;
		if ( close == std::string::npos )
		{
			return;
		}
		std::string inside = Trimmed( format.substr( open + 1, close - open - 1 ) );
		at = close + 1;
		if ( inside.rfind( "key:", 0 ) == 0 )
		{
			continue; // a server's action or a key of the look's own (CbKey): either is fine
		}
		if ( inside.rfind( "name:", 0 ) == 0 || inside.rfind( "look:", 0 ) == 0 )
		{
			inside = inside.substr( 5 );
		}
		if ( inside == "name" || inside == "rank" || inside == "choice" || inside == "a" || inside == "b" )
		{
			continue;
		}
		CheckExpression( names, inside, property, out, false );
	}
}

// The field a change writes ("dash.charges -= 1"): it has to be one.
void CheckChange( const Names& names, const std::string& line, const std::string& property, Strings& out )
{
	const std::string trimmed = Trimmed( line );
	std::string field = trimmed.substr( 0, trimmed.find( ' ' ) );
	for ( const char* op : { "+=", "-=", "=" } )
	{
		field = Trimmed( field.substr( 0, field.find( op ) ) );
	}
	std::string name = field;
	if ( name.rfind( "item:", 0 ) == 0 )
	{
		name = name.substr( 5 ); // (an item's own field)
	}
	if ( name.empty() == false && names.Has( "field", name ) == false )
	{
		out.push_back( property + ": no mod declares the field \"" + name + "\"" + Meant( name, Of( names, "field" ) ) + "." );
	}
}

// A value's texts: one text, or the texts of a list of them (anything else: none).
Strings TextsOf( const Value& value )
{
	if ( value.type() == Value::Type::String )
	{
		return { value.AsString() };
	}
	if ( value.type() == Value::Type::Strings )
	{
		return value.AsStrings();
	}
	return {};
}

// Where problems go: at a line, each as its property says it.
struct Found
{
	std::vector<std::pair<int, std::string>>& out;
	void At( int line, const Strings& problems ) const
	{
		for ( const std::string& p : problems )
		{
			out.push_back( { line, p } );
		}
	}
};

// An expression of a sheet's: compiled, and its names checked when they are known. `limit`: as written
// (most), or an if's conditions joined by the sheet compiler (expr.h), each held to the limit as
// written at its own line already.
void Expressions( const Names& names, const Value& value, const std::string& property, int line, const Found& found,
				  int limit = expr::kMaxNesting )
{
	Strings problems;
	for ( const std::string& text : TextsOf( value ) )
	{
		CheckExpression( names, text, property, problems, true, limit );
	}
	found.At( line, problems );
}

void Named( const Names& names, Holds holds, const Value& value, const std::string& property, int line, const Found& found )
{
	Strings problems;
	CheckValue( names, holds, TextsOf( value ), property, problems );
	found.At( line, problems );
}

// A motion's statements (and those of a find or a cast in them), each at its own line: every value
// that is an expression, the events it emits and marks, the fields it changes, the statuses it
// applies, the item kinds it launches.
void Statements( const Names& names, const List& statements, int line, const Found& found )
{
	for ( size_t i = 0; i < statements.size(); ++i )
	{
		const Dict statement = statements[i].AsDict();
		const int at = int( statement.Get( "line", line ).AsInt() );
		const std::string kind = statement.Get( "kind", "" ).AsString();
		const std::string verb = statement.Has( "verb" ) ? statement.At( "verb" ).AsString() : kind;
		for ( const char* key : { "guard", "only" } )
		{
			Expressions( names, statement.At( key ), "if", at, found, expr::kMaxCompiledNesting );
		}
		for ( const char* key : { "value", "radius", "speed", "seconds" } )
		{
			Expressions( names, statement.At( key ), verb, at, found );
		}
		if ( kind == "emit" )
		{
			Named( names, Holds::Event, statement.At( "text" ), "emit", at, found );
		}
		else if ( kind == "change" )
		{
			Named( names, Holds::Changes, statement.At( "text" ), "change", at, found );
		}
		else if ( kind == "apply" )
		{
			Named( names, Holds::Status, statement.At( "text" ), "apply", at, found );
		}
		const Dict part = statement.At( "part" ).AsDict();
		const Dict props = part.At( "properties" ).AsDict();
		if ( props.Has( "item_kind" ) )
		{
			Named( names, Holds::Item, props.At( "item_kind" ), "launch", at, found );
		}
		if ( props.Has( "marks" ) )
		{
			Named( names, Holds::Event, props.At( "marks" ), verb + " marks", at, found );
		}
		for ( const char* key : { "amounts", "parameters" } )
		{
			const Dict amounts = props.At( key ).AsDict(); // (kept: its entries are its own)
			for ( const auto& [field, value] : amounts.Entries() )
			{
				Expressions( names, value, verb, at, found );
			}
		}
		if ( statement.Has( "statements" ) )
		{
			Statements( names, statement.At( "statements" ).AsList(), at, found );
		}
	}
}

void Motion( const Names& names, const Rule& rule, const Found& found )
{
	const Dict& p = rule.properties;
	if ( p.Has( "action" ) )
	{
		Named( names, Holds::Action, p.At( "action" ), "action", rule.line, found );
	}
	// ("on expired": the item's own time being up, "<kind>.expired": the simulation's word; "on used": an
	// entity's prompt used, the simulation's too.)
	const bool engines = p.Has( "event" ) && ( p.At( "event" ).AsString() == "expired" ||
											   ( p.At( "event" ).AsString() == "used" && p.Get( "owner", "player" ).AsString() == "entity" ) );
	if ( p.Has( "event" ) && engines == false )
	{
		Named( names, Holds::Event, p.At( "event" ), "event", rule.line, found );
	}
	Expressions( names, p.At( "expression" ), "when", rule.line, found );
	Expressions( names, p.At( "conditions" ), "if", rule.line, found );
	Expressions( names, p.At( "until" ), "until", rule.line, found );
	const List steps = p.At( "steps" ).AsList();
	for ( size_t s = 0; s < steps.size(); ++s )
	{
		const Dict step = steps[s].AsDict();
		const int line = int( step.Get( "line", rule.line ).AsInt() );
		Expressions( names, step.At( "wait" ), "wait for", line, found );
		Statements( names, step.At( "statements" ).AsList(), line, found );
	}
}

} // namespace

std::string DidYouMean( const std::string& name, const std::set<std::string>& among )
{
	return Meant( name, among );
}

bool Names::Has( const char* kind, const std::string& name ) const
{
	auto it = byKind.find( kind );
	return it != byKind.end() && it->second.count( name ) != 0;
}

bool ReadNames( const std::string& text, Names& out )
{
	out = Names{};
	std::istringstream lines( text );
	std::string line;
	bool first = true;
	while ( std::getline( lines, line ) )
	{
		std::vector<std::string> words;
		std::istringstream split( Trimmed( line ) );
		for ( std::string word; std::getline( split, word, '\t' ); )
		{
			words.push_back( Trimmed( word ) );
		}
		if ( first )
		{
			first = false;
			if ( words.empty() || words[0] != "cinderbox_names" )
			{
				return false;
			}
			out.known = true;
			continue;
		}
		if ( words.size() >= 2 )
		{
			out.byKind[words[0]].insert( words[1] );
		}
	}
	if ( out.known == false )
	{
		return false;
	}
	for ( const char* cue : kBuiltInCues )
	{
		out.byKind["event"].insert( cue );
	}
	for ( const char* kind : { "field", "event", "item", "status", "row" } )
	{
		const std::set<std::string>& names = out.byKind[kind];
		out.declared.insert( names.begin(), names.end() );
	}
	return true;
}

Names WithSheet( const Names& names, const std::string& text )
{
	Names out = names;
	Strings ignored;
	for ( const Declaration& d : ReadDeclarations( text, ignored ) )
	{
		const char* kind = d.kind == Declaration::Kind::Event	 ? "event"
						   : d.kind == Declaration::Kind::Action ? "action"
						   : d.kind == Declaration::Kind::Status ? "status"
						   : d.kind == Declaration::Kind::Tag	 ? "tag"
						   : d.kind == Declaration::Kind::Param	 ? "param"
																 : "field";
		out.byKind[kind].insert( d.name );
		if ( d.kind != Declaration::Kind::Action && d.kind != Declaration::Kind::Param )
		{
			out.declared.insert( d.name );
		}
	}
	return out;
}

const std::vector<NameEntry>& NameTable()
{
	static const std::vector<NameEntry> table = {
		{ "CbReaction", "event", Holds::Event },
		{ "CbItem", "preview_cue", Holds::Event },
		{ "CbReaction", "conditions", Holds::Expressions },
		{ "CbReaction", "value_expression", Holds::Expression },
		{ "CbReaction", "volume_expression", Holds::Expression },
		{ "CbPrediction", "action", Holds::Action },
		{ "CbPrediction", "cue", Holds::Event },
		{ "CbPrediction", "conditions", Holds::Expressions },
		{ "CbPrediction", "changes", Holds::Changes },
		{ "CbFieldLabel", "text_format", Holds::Format },
		{ "CbFieldLabel", "conditions", Holds::Expressions },
		{ "CbFieldLabel", "choice_field", Holds::Expression },
		{ "CbFieldBinding", "field", Holds::Expression },
		{ "CbFieldBinding", "text_format", Holds::Format },
		{ "CbFieldBinding", "conditions", Holds::Expressions },
		{ "CbList", "event", Holds::Event },
		{ "CbList", "item_kind", Holds::Item },
		{ "CbList", "where", Holds::Expressions },
		{ "CbList", "sort_by", Holds::Expression },
		{ "CbList", "conditions", Holds::Expressions },
		{ "CbKey", "conditions", Holds::Expressions },
		{ "CbClick", "conditions", Holds::Expressions },
		{ "CbClick", "sets", Holds::Sets },
		{ "CbClick", "mod_intent", Holds::Intent },
		{ "CbClick", "intent_a", Holds::Expression },
		{ "CbClick", "intent_b", Holds::Expression },
		{ "CbPromptLabel", "text_format", Holds::Format },
		{ "CbPromptLabel", "progress_field", Holds::Expression },
		{ "CbPromptLabel", "since_field", Holds::Expression },
		{ "CbPromptLabel", "duration_field", Holds::Expression },
	};
	return table;
}

const char* KindOf( Holds holds )
{
	return holds == Holds::Event	? "event"
		   : holds == Holds::Action ? "action"
		   : holds == Holds::Item	? "item"
		   : holds == Holds::Intent ? "intent"
		   : holds == Holds::Status ? "status"
									: nullptr;
}

void CheckValue( const Names& names, Holds holds, const Strings& values, const std::string& property, Strings& out )
{
	if ( names.known == false )
	{
		return;
	}
	for ( const std::string& value : values )
	{
		switch ( holds )
		{
			case Holds::Event:
			case Holds::Item:
			case Holds::Intent:
			case Holds::Status:
				CheckName( names, KindOf( holds ), value, property, out );
				break;
			case Holds::Action:
			{
				const std::string action = Trimmed( value );
				if ( action != "jump" && action != "sprint" && action != "use" )
				{
					CheckName( names, "action", action, property, out );
				}
				break;
			}
			case Holds::Expression:
			case Holds::Expressions:
				CheckExpression( names, value, property, out, false );
				break;
			case Holds::Format:
				CheckFormat( names, value, property, out );
				break;
			case Holds::Sets:
			{
				// "ui.x = expression": the right side is read.
				const size_t equals = value.find( '=' );
				CheckExpression( names, equals != std::string::npos ? value.substr( equals + 1 ) : std::string(), property, out, false );
				break;
			}
			case Holds::Changes:
				CheckChange( names, value, property, out );
				break;
		}
	}
}

std::vector<std::pair<int, std::string>> SheetProblems( const std::string& text, const Names& given )
{
	std::vector<std::pair<int, std::string>> out;
	Strings errors;
	const std::vector<Rule> rules = ParseRules( text, errors );
	for ( const std::string& error : errors )
	{
		// ("line N: why")
		const size_t colon = error.find( ':' );
		const int line = error.rfind( "line ", 0 ) == 0 && colon != std::string::npos ? std::atoi( error.c_str() + 5 ) : 1;
		out.push_back( { line, Trimmed( colon != std::string::npos ? error.substr( colon + 1 ) : error ) } );
	}
	const Names names = given.known ? WithSheet( given, text ) : given;
	// What the file it extends and its mod's common file get wrong is said at its kind line (its
	// second).
	int kindLine = 0;
	{
		std::istringstream lines( text );
		std::string line;
		int code = 0;
		for ( int n = 1; std::getline( lines, line ) && kindLine == 0; ++n )
		{
			const std::string trimmed = Trimmed( line );
			code += trimmed.empty() || trimmed[0] == '#' ? 0 : 1;
			kindLine = code == 2 ? n : 0;
		}
	}
	std::vector<std::pair<int, std::string>> found;
	const Found into{ found };
	for ( const Rule& rule : rules )
	{
		if ( rule.type == "motion" )
		{
			Motion( names, rule, into );
			continue;
		}
		for ( const NameEntry& entry : NameTable() )
		{
			if ( rule.type != entry.cls || rule.properties.Has( entry.property ) == false )
			{
				continue;
			}
			// (What a rule's first line says is marked there, not at the action that took it.)
			const std::string property = entry.property;
			const bool head = rule.head > 0 && ( property == "event" || property == "conditions" );
			const int line = head ? rule.head : rule.line;
			if ( entry.holds == Holds::Expression || entry.holds == Holds::Expressions || entry.holds == Holds::Sets )
			{
				Strings texts = TextsOf( rule.properties.At( property ) );
				for ( std::string& t : texts )
				{
					const size_t equals = t.find( '=' );
					t = entry.holds == Holds::Sets ? ( equals != std::string::npos ? t.substr( equals + 1 ) : std::string() ) : t;
				}
				Strings problems;
				for ( const std::string& t : texts )
				{
					CheckExpression( names, t, property, problems, true );
				}
				into.At( line, problems );
				continue;
			}
			Named( names, entry.holds, rule.properties.At( property ), property, line, into );
		}
	}
	for ( auto& [line, why] : found )
	{
		if ( line >= kFromCommon )
		{
			out.push_back( { kindLine > 0 ? kindLine : 1, "in its mod's common file, line " + std::to_string( line - kFromCommon ) + ": " + why } );
		}
		else if ( line >= kFromUsed )
		{
			out.push_back( { kindLine > 0 ? kindLine : 1, "in the file it extends, line " + std::to_string( line - kFromUsed ) + ": " + why } );
		}
		else
		{
			out.push_back( { line, why } );
		}
	}
	// (A reaction of several actions is a rule for each: what its first line names is said once.)
	std::stable_sort( out.begin(), out.end(), []( const auto& a, const auto& b ) { return a.first < b.first; } );
	out.erase( std::unique( out.begin(), out.end() ), out.end() );
	return out;
}

void SheetMistakes( const std::string& text, const Names& names, Strings& mistakes )
{
	for ( const auto& [line, why] : SheetProblems( text, names ) )
	{
		mistakes.push_back( "line " + std::to_string( line ) + ": " + why );
	}
}

} // namespace cb::sheet
