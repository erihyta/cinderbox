#include "cue_names.h"

#include "cue_rules.h"
#include "sheet_names.h"
#include "sheet_v1.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace godot;

namespace cb::gd::names
{

namespace
{

const char* const kFile = "res://cinderbox_names.cfg";

std::string Std( const String& s )
{
	CharString utf8 = s.utf8();
	return std::string( utf8.get_data(), size_t( utf8.length() ) );
}

String Gd( const std::string& s )
{
	return String::utf8( s.c_str(), int64_t( s.size() ) );
}

// The names file (sheet_names.h reads it), read again when it changed (looked at no more than once
// a second).
const sheet::Names& TheBook()
{
	static sheet::Names book;
	static uint64_t modified = 0;
	static uint64_t checkedAt = 0;
	const uint64_t now = Time::get_singleton()->get_ticks_msec();
	if ( checkedAt != 0 && now - checkedAt < 1000 )
	{
		return book;
	}
	checkedAt = now == 0 ? 1 : now;
	if ( FileAccess::file_exists( kFile ) == false )
	{
		book = sheet::Names{};
		return book;
	}
	const uint64_t when = FileAccess::get_modified_time( kFile );
	if ( book.known && when == modified )
	{
		return book;
	}
	modified = when;
	sheet::Names fresh;
	Ref<FileAccess> file = FileAccess::open( kFile, FileAccess::READ );
	if ( file.is_valid() )
	{
		sheet::ReadNames( Std( file->get_as_text() ), fresh );
	}
	book = fresh;
	return book;
}

// A property's value as the texts it holds: one, or a list's.
sheet::Strings Texts( const Variant& value )
{
	sheet::Strings out;
	if ( value.get_type() == Variant::PACKED_STRING_ARRAY )
	{
		const PackedStringArray lines = value;
		for ( int64_t i = 0; i < lines.size(); ++i )
		{
			out.push_back( Std( lines[i] ) );
		}
	}
	else if ( value.get_type() == Variant::STRING || value.get_type() == Variant::STRING_NAME )
	{
		out.push_back( Std( String( value ) ) );
	}
	return out;
}

// One property's value, of what it holds: its names nobody declares, into `out`.
void CheckValue( const sheet::Names& book, sheet::Holds holds, const Variant& value, const String& property, PackedStringArray& out )
{
	sheet::Strings found;
	sheet::CheckValue( book, holds, Texts( value ), Std( property ), found );
	for ( const std::string& one : found )
	{
		out.push_back( Gd( one ) );
	}
}

} // namespace

bool Known()
{
	return TheBook().known;
}

void Hint( const Object* object, PropertyInfo& property )
{
	const sheet::Names& book = TheBook();
	if ( book.known == false || property.type != Variant::STRING )
	{
		return;
	}
	for ( const sheet::NameEntry& entry : sheet::NameTable() )
	{
		const char* kind = sheet::KindOf( entry.holds );
		if ( kind == nullptr || property.name != StringName( entry.property ) || object->is_class( entry.cls ) == false )
		{
			continue;
		}
		auto it = book.byKind.find( kind );
		if ( it == book.byKind.end() || it->second.empty() )
		{
			return;
		}
		String names;
		for ( const std::string& name : it->second )
		{
			names += ( names.is_empty() ? "" : "," ) + Gd( name );
		}
		// (A reaction on a motion's "jump" or an action of the engine's is typed as before: the
		// list is what to choose from, not all that may be written.)
		property.hint = PROPERTY_HINT_ENUM_SUGGESTION;
		property.hint_string = names;
		return;
	}
}

PackedStringArray Problems( const Node* node )
{
	PackedStringArray out;
	const sheet::Names& book = TheBook();
	if ( book.known == false || node == nullptr )
	{
		return out;
	}
	for ( const sheet::NameEntry& entry : sheet::NameTable() )
	{
		if ( node->is_class( entry.cls ) )
		{
			CheckValue( book, entry.holds, node->get( StringName( entry.property ) ), entry.property, out );
		}
	}
	// A rules sheet: its mistakes, each at its line of the file.
	if ( const auto* rules = Object::cast_to<CbRules>( node ) )
	{
		// (A sheet not of version 1 is said at its line 1: M293.)
		String file = rules->SheetName();
		for ( const auto& [line, why] : SheetProblems( rules->SheetText() ) )
		{
			out.push_back( file + " line " + String::num_int64( line ) + ": " + why );
		}
	}
	return out;
}

std::vector<std::pair<int, String>> SheetProblems( const String& text )
{
	std::vector<std::pair<int, String>> out;
	for ( const auto& [line, why] : sheet::SheetProblems( Std( text ), TheBook() ) )
	{
		out.push_back( { line, Gd( why ) } );
	}
	return out;
}

namespace
{

// The words of a sheet: what starts a rule, its settings, its actions, and the words they take.
const char* const kSheetWords[] = { "on", "while", "predict", "use", "show", "text", "bind", "if", "and", "or", "not", "as",
									"kind", "chance", "cooldown", "wait", "at", "here", "point", "end",
									"beam", "follow", "from", "offset", "sound", "play", "set", "call", "shake", "flash",
									"volume", "pitch", "jitter", "range", "bus", "volume_by", "under", "off", "blend", "time",
									"held", "change", "stance", "emit", "impulse", "force", "move", "launch", "replace", "along",
									"direction", "top", "ramp", "react", "for", "new", "carried", "speed", "lift", "ahead", "seconds",
									"into", "motion", "when", "after", "within", "timeout", "else", "lasts", "until", "uses",
									"refill", "ground", "item", "hand", "press", "find", "found", "away", "players", "bodies", "self", "max",
									"sphere", "box", "capsule", "cast", "ray", "range", "holds", "level", "link", "length", "reel", "alone",
								"target", "turned", "none", "every", "break", "radius", "remove", "owner", "player", "turn", "momentum",
								"velocity", "acceleration", "world", "look", "facing", "up", "to", "hit", "curve", "distance", "reach",
								// (version 1's: docs/sheets.md)
								"cbsheet", "hud", "create", "server", "only", "known", "of", "is", "local", "active", "holder",
								"actor", "me", "carrier",
								// (M286 to M289's)
								"field", "event", "action", "param", "status", "timer", "shared", "private", "ready", "uses",
								"remaining", "tags", "blocked", "by", "cancels", "release", "tap", "hold", "apply", "let",
								// (M290's)
								"grab", "toward", "throw", "marks", "first",
								// (M292's)
								"sight",
								// (M296's)
								"tag", "attached", "steer", "strength", "speed", "down", "per", "second",
								// (version 2's: docs/sheets2.md)
								"common", "reactions", "extends", "tuning", "assets", "state", "inputs", "events", "statuses", "define",
								"routine", "ability", "starts", "runs", "do", "tick", "each", "in", "pressed", "ends", "charges", "group",
								"push", "movement", "lives", "marking", "give", "gone", "seen", "effect", "between", "control", "true",
								"false", "by", "accel", "horizontal", "vertical", "aim", "across", "entities", "end_point", "camera",
								"start", "stop", "with", "released", "else" };

} // namespace

PackedStringArray Completions( const String& prefix )
{
	std::set<std::string> found;
	const std::string start = Std( prefix );
	auto offer = [&]( const std::string& word ) {
		if ( word.rfind( start, 0 ) == 0 && word != start )
		{
			found.insert( word );
		}
	};
	for ( const char* word : kSheetWords )
	{
		offer( word );
	}
	const sheet::Names& book = TheBook();
	for ( const auto& [kind, names] : book.byKind )
	{
		for ( const std::string& name : names )
		{
			offer( name );
			if ( kind == "item" )
			{
				offer( "carried." + name );
				offer( "using." + name );
			}
		}
	}
	PackedStringArray out;
	for ( const std::string& word : found )
	{
		if ( out.size() >= 60 )
		{
			break;
		}
		out.push_back( Gd( word ) );
	}
	return out;
}

std::set<std::string> SheetNames( const String& text )
{
	CharString utf8 = text.utf8();
	return sheet::DeclaredNames( std::string( utf8.get_data(), size_t( utf8.length() ) ) );
}

String WordKind( const String& word, const std::set<std::string>* own )
{
	if ( word.is_empty() )
	{
		return String();
	}
	for ( const char* known : kSheetWords )
	{
		if ( word == known )
		{
			return "word";
		}
	}
	if ( word.is_valid_float() )
	{
		return "number";
	}
	const sheet::Names& book = TheBook();
	std::string name = Std( word );
	for ( const char* prefix : { "carried.", "using.", "!", "?" } )
	{
		name = name.rfind( prefix, 0 ) == 0 ? name.substr( std::string( prefix ).size() ) : name;
	}
	if ( ( own != nullptr && own->count( name ) != 0 ) ||
		 ( book.known && ( book.declared.count( name ) != 0 || book.Has( "action", name ) || book.Has( "intent", name ) || book.Has( "event", name ) ) ) )
	{
		return "name";
	}
	return name.find( '.' ) != std::string::npos ? "unknown" : String();
}

PackedStringArray ProblemsUnder( const Node* root )
{
	PackedStringArray out;
	if ( root == nullptr )
	{
		return out;
	}
	std::vector<const Node*> open{ root };
	while ( open.empty() == false )
	{
		const Node* node = open.back();
		open.pop_back();
		PackedStringArray own = Problems( node );
		String where = node == root ? String( root->get_name() ) : String( root->get_name() ) + "/" + String( root->get_path_to( const_cast<Node*>( node ) ) );
		for ( int64_t i = 0; i < own.size(); ++i )
		{
			out.push_back( where + ": " + own[i] );
		}
		for ( int i = node->get_child_count() - 1; i >= 0; --i )
		{
			open.push_back( node->get_child( i ) );
		}
	}
	return out;
}

} // namespace cb::gd::names

namespace cb::gd
{

void CbNames::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "is_known" ), &CbNames::is_known );
	ClassDB::bind_method( D_METHOD( "get_names", "kind" ), &CbNames::get_names );
	ClassDB::bind_method( D_METHOD( "check_scene", "root" ), &CbNames::check_scene );
	ClassDB::bind_method( D_METHOD( "sheet_problems", "text" ), &CbNames::sheet_problems );
	ClassDB::bind_method( D_METHOD( "complete", "prefix" ), &CbNames::complete );
	ClassDB::bind_method( D_METHOD( "word_kind", "word" ), &CbNames::word_kind );
	ClassDB::bind_method( D_METHOD( "format_sheet", "text" ), &CbNames::format_sheet );
}

bool CbNames::is_known() const
{
	return names::Known();
}

PackedStringArray CbNames::get_names( const String& kind ) const
{
	PackedStringArray out;
	if ( names::Known() == false )
	{
		return out;
	}
	// (Through the hint's own path would need a node; the book is small, so it is read here.)
	Ref<FileAccess> file = FileAccess::open( "res://cinderbox_names.cfg", FileAccess::READ );
	if ( file.is_null() )
	{
		return out;
	}
	PackedStringArray lines = file->get_as_text().split( "\n" );
	for ( int64_t i = 1; i < lines.size(); ++i )
	{
		PackedStringArray words = lines[i].strip_edges().split( "\t" );
		if ( words.size() >= 2 && words[0] == kind )
		{
			out.push_back( words[1] );
		}
	}
	return out;
}

Dictionary CbNames::sheet_problems( const String& text ) const
{
	Dictionary out;
	for ( const auto& [line, why] : names::SheetProblems( text ) )
	{
		out[line] = out.has( line ) ? String( out[line] ) + "\n" + why : why;
	}
	return out;
}

PackedStringArray CbNames::complete( const String& prefix ) const
{
	return names::Completions( prefix );
}

String CbNames::word_kind( const String& word ) const
{
	return names::WordKind( word );
}

String CbNames::format_sheet( const String& text ) const
{
	const CharString utf8 = text.utf8();
	std::string formatted, why;
	if ( sheet::FormatVersion1( std::string( utf8.get_data(), size_t( utf8.length() ) ), formatted, why ) == false )
	{
		return String();
	}
	return String::utf8( formatted.c_str() );
}

PackedStringArray CbNames::check_scene( Node* root ) const
{
	return names::ProblemsUnder( root );
}

} // namespace cb::gd
