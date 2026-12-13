#include "cue_cooked.h"
#include "cue_rules.h"

#include "cue_director.h"
#include "cue_prediction.h"
#include "cue_reaction.h"

#include "sheet_rules.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <vector>

using namespace godot;

// Since M283 the sheet's parser is src/sheet (plain C++, sheet_rules.h): this is the Godot side of it,
// its rules as Godot values for the nodes they become (CbReaction, CbPrediction, CbFieldBinding) and
// the names check (cue_names.cpp).

namespace cb::cue
{

namespace
{

std::string Std( const String& s )
{
	return std::string( s.utf8().get_data() );
}

String Gd( const std::string& s )
{
	return String::utf8( s.c_str() );
}

// A sheet value as the Variant the parser on Godot's types made. (A part's "amounts" were keyed by
// the field's number: an int.)
Variant ToVariant( const sheet::Value& v, bool intKeys = false )
{
	switch ( v.type() )
	{
		case sheet::Value::Type::Nil:
			return Variant();
		case sheet::Value::Type::Bool:
			return v.AsBool();
		case sheet::Value::Type::Int:
			return v.AsInt();
		case sheet::Value::Type::Float:
			return v.AsFloat();
		case sheet::Value::Type::String:
			return Gd( v.AsString() );
		case sheet::Value::Type::Vec2:
			return Vector2( v.AsVec2().x, v.AsVec2().y );
		case sheet::Value::Type::Vec3:
			return Vector3( v.AsVec3().x, v.AsVec3().y, v.AsVec3().z );
		case sheet::Value::Type::Color:
			return Color( v.AsColor().r, v.AsColor().g, v.AsColor().b, v.AsColor().a );
		case sheet::Value::Type::Strings:
		{
			PackedStringArray out;
			for ( const std::string& s : v.AsStrings() )
			{
				out.push_back( Gd( s ) );
			}
			return out;
		}
		case sheet::Value::Type::List:
		{
			const sheet::List list = v.AsList();
			Array out;
			for ( size_t i = 0; i < list.size(); ++i )
			{
				out.push_back( ToVariant( list[i] ) );
			}
			return out;
		}
		case sheet::Value::Type::Dict:
		{
			Dictionary out;
			const sheet::Dict dict = v.AsDict();
			for ( const auto& [key, value] : dict.Entries() )
			{
				Variant k = intKeys ? Variant( String( key.c_str() ).to_int() ) : Variant( Gd( key ) );
				out[k] = ToVariant( value, key == "amounts" );
			}
			return out;
		}
	}
	return Variant();
}

} // namespace

void SetMoveParameterNames( const PackedStringArray& names )
{
	sheet::Strings all;
	for ( int64_t i = 0; i < names.size(); ++i )
	{
		all.push_back( Std( names[i] ) );
	}
	sheet::SetMoveParameterNames( all );
}

bool IsPathProperty( const String& name )
{
	return sheet::IsPathProperty( Std( name ) );
}

std::vector<Rule> ParseRules( const String& text, PackedStringArray& errors )
{
	sheet::Strings problems;
	const std::vector<sheet::Rule> parsed = sheet::ParseRules( Std( text ), problems );
	for ( const std::string& problem : problems )
	{
		errors.push_back( Gd( problem ) );
	}
	std::vector<Rule> out;
	for ( const sheet::Rule& one : parsed )
	{
		Rule rule;
		rule.line = one.line;
		rule.head = one.head;
		rule.prediction = one.prediction;
		rule.type = Gd( one.type );
		rule.properties = ToVariant( sheet::Value( one.properties ) );
		out.push_back( rule );
	}
	return out;
}

} // namespace cb::cue

namespace cb::gd
{

void CbRules::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_sheet", "value" ), &CbRules::set_sheet );
	ClassDB::bind_method( D_METHOD( "get_sheet" ), &CbRules::get_sheet );
	ClassDB::bind_method( D_METHOD( "get_reaction_count" ), &CbRules::get_reaction_count );
	ClassDB::bind_method( D_METHOD( "get_reactions" ), &CbRules::get_reactions );
	ClassDB::bind_method( D_METHOD( "get_problems" ), &CbRules::get_problems );
	ClassDB::bind_method( D_METHOD( "get_warnings" ), &CbRules::_get_configuration_warnings );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "sheet", PROPERTY_HINT_FILE, "*.cbsheet" ), "set_sheet", "get_sheet" );
}

// (Set again, even to the same file: its rules are built again, from the file as it is now.)
void CbRules::set_sheet( const String& v )
{
	m_sheet = v.strip_edges();
	if ( is_inside_tree() )
	{
		Clear();
		Build();
	}
	update_configuration_warnings();
}

String CbRules::SheetProblem() const
{
	if ( m_sheet.is_empty() )
	{
		return String();
	}
	// Only a file of the project (or of the pack) itself.
	if ( m_sheet.begins_with( "res://" ) == false || m_sheet.contains( ".." ) || m_sheet.ends_with( ".cbsheet" ) == false )
	{
		return "the sheet " + m_sheet + " is not a .cbsheet file of this project (res://...)";
	}
	// (An item's cooked sheet, M302: the game reads no pack since M305; else the project's file.)
	String cooked;
	if ( cooked_looks::SheetText( m_sheet, cooked ) == false && FileAccess::file_exists( m_sheet ) == false )
	{
		return "the sheet " + m_sheet + " is not there";
	}
	return String();
}

String CbRules::SheetText() const
{
	// The items' cooked sheet (M302: what the server compiles), else the file.
	String cooked;
	if ( m_sheet.is_empty() == false && cooked_looks::SheetText( m_sheet, cooked ) )
	{
		return cooked;
	}
	return m_sheet.is_empty() || SheetProblem().is_empty() == false ? String() : FileAccess::get_file_as_string( m_sheet );
}

int64_t CbRules::get_reaction_count() const
{
	return int64_t( m_reactions.size() ) + get_child_count( true ) - get_child_count( false );
}

Array CbRules::get_reactions() const
{
	Array out;
	for ( size_t i = 0; i < m_reactions.size(); ++i )
	{
		Dictionary settings = m_reactions[i]->Settings();
		settings["line"] = m_reactionLines[i];
		out.push_back( settings );
	}
	return out;
}

void CbRules::Attach( bool attach )
{
	CbDirector* director = nullptr;
	for ( Node* n = attach ? get_parent() : nullptr; n != nullptr && director == nullptr; n = n->get_parent() )
	{
		director = Object::cast_to<CbDirector>( n );
	}
	for ( const std::unique_ptr<Reaction>& reaction : m_reactions )
	{
		if ( attach == false )
		{
			reaction->End();
		}
		reaction->Attach( director );
	}
}

void CbRules::_notification( int what )
{
	if ( what == NOTIFICATION_ENTER_TREE )
	{
		Attach( true ); // (again in a tree: built before)
	}
	else if ( what == NOTIFICATION_EXIT_TREE )
	{
		Attach( false );
	}
	else if ( what == NOTIFICATION_READY )
	{
		if ( m_built == false )
		{
			Build();
		}
		// In the editor, a sheet saved builds its rules again (the script editor saves the file).
		set_process( Engine::get_singleton()->is_editor_hint() );
	}
	else if ( what == NOTIFICATION_PROCESS )
	{
		m_sinceLook += get_process_delta_time();
		if ( m_sinceLook < 0.5 || m_sheet.is_empty() )
		{
			return;
		}
		m_sinceLook = 0.0;
		const uint64_t modified = FileAccess::file_exists( m_sheet ) ? FileAccess::get_modified_time( m_sheet ) : 0;
		if ( modified != m_modified )
		{
			Clear();
			Build();
			update_configuration_warnings();
		}
	}
}

void CbRules::Clear()
{
	Attach( false );
	m_reactions.clear();
	m_reactionLines.clear();
	for ( int i = get_child_count( true ) - 1; i >= 0; --i )
	{
		Node* child = get_child( i, true );
		if ( child->get_owner() == nullptr )
		{
			remove_child( child );
			child->queue_free();
		}
	}
	m_built = false;
}

void CbRules::Build()
{
	m_built = true;
	m_problems.clear();
	m_modified = m_sheet.is_empty() == false && FileAccess::file_exists( m_sheet ) ? FileAccess::get_modified_time( m_sheet ) : 0;
	if ( m_sheet.is_empty() )
	{
		return;
	}
	if ( const String problem = SheetProblem(); problem.is_empty() == false )
	{
		m_problems.push_back( problem );
		UtilityFunctions::push_warning( "CbRules ", get_path(), ": ", problem );
		return;
	}
	std::vector<cue::Rule> rules = cue::ParseRules( SheetText(), m_problems );
	// How far a plain path may climb: no higher than the scene (the rules are written from the node
	// this one is under).
	int depth = 0;
	Node* owner = get_owner() != nullptr ? get_owner() : nullptr;
	for ( Node* n = get_parent(); n != nullptr && owner != nullptr && n != owner; n = n->get_parent() )
	{
		++depth;
	}
	for ( const cue::Rule& rule : rules )
	{
		if ( rule.type == "use" || rule.type == "motion" )
		{
			continue; // (baked with the item or the motion set: motions the simulation runs)
		}
		// A reaction is a runner of its own (M303.3: no node); a prediction, a HUD line a node under this.
		const String name = rule.type.substr( 2 ) + String::num_int64( rule.line );
		std::unique_ptr<Reaction> runner = rule.type == "CbReaction" ? std::make_unique<Reaction>( this, true, name ) : nullptr;
		Node* reaction = runner != nullptr				? nullptr
						 : rule.type == "CbPrediction" ? static_cast<Node*>( memnew( CbPrediction ) )
													   : Object::cast_to<Node>( ClassDB::instantiate( rule.type ) );
		if ( reaction == nullptr && runner == nullptr )
		{
			m_problems.push_back( "line " + String::num_int64( rule.line ) + ": this game has no " + rule.type );
			continue;
		}
		if ( reaction != nullptr )
		{
			reaction->set_name( name );
		}
		bool ok = true;
		Array keys = rule.properties.keys();
		for ( int64_t i = 0; i < keys.size(); ++i )
		{
			String key = keys[i];
			Variant value = rule.properties[key];
			if ( cue::IsPathProperty( key ) )
			{
				String path = value;
				bool anchored = path.begins_with( "^" ) || path.begins_with( "$" ) || path.begins_with( "@" );
				if ( path.begins_with( "/" ) )
				{
					m_problems.push_back( "line " + String::num_int64( rule.line ) + ": " + key + " " + path + ": not a path from the root" );
					ok = false;
					break;
				}
				if ( anchored == false && path.is_empty() == false )
				{
					int climbs = 0;
					PackedStringArray parts = path.split( "/" );
					for ( int64_t j = 0; j < parts.size() && parts[j] == ".."; ++j )
					{
						++climbs;
					}
					if ( climbs > depth )
					{
						m_problems.push_back( "line " + String::num_int64( rule.line ) + ": " + key + " " + path + " climbs out of the scene" );
						ok = false;
						break;
					}
					// From the runner (this node) or the node under this one, to the node this one is under.
					const String up = runner != nullptr ? String( ".." ) : String( "../.." );
					path = path == "." ? up : up + String( "/" ) + path;
				}
				value = NodePath( path );
			}
			else if ( key == String( "scene" ) || key == String( "sound" ) )
			{
				value = cooked_looks::PathFrom( m_sheet, value ); // (its mod's own, in the game)
			}
			if ( runner != nullptr )
			{
				if ( runner->Set( key, value ) == false )
				{
					m_problems.push_back( "line " + String::num_int64( rule.line ) + ": a reaction has no " + key );
					ok = false;
					break;
				}
			}
			else
			{
				reaction->set( key, value );
			}
		}
		if ( ok == false )
		{
			if ( reaction != nullptr )
			{
				memdelete( reaction );
			}
			continue;
		}
		if ( runner != nullptr )
		{
			m_reactions.push_back( std::move( runner ) );
			m_reactionLines.push_back( rule.line );
			continue;
		}
		add_child( reaction, false, INTERNAL_MODE_BACK );
	}
	if ( is_inside_tree() )
	{
		Attach( true );
	}
	for ( int64_t i = 0; i < m_problems.size(); ++i )
	{
		UtilityFunctions::push_warning( "CbRules ", SheetName(), ": ", m_problems[i] );
	}
}

PackedStringArray CbRules::_get_configuration_warnings() const
{
	PackedStringArray out;
	if ( m_sheet.is_empty() )
	{
		out.push_back( "Give it a sheet (sheet: a .cbsheet file): the reactions of this scene, as lines of text." );
		return out;
	}
	if ( const String problem = SheetProblem(); problem.is_empty() == false )
	{
		out.push_back( problem );
		return out;
	}
	PackedStringArray errors;
	cue::ParseRules( SheetText(), errors );
	for ( int64_t i = 0; i < errors.size(); ++i )
	{
		out.push_back( SheetName().get_file() + " " + errors[i] );
	}
	return out;
}

} // namespace cb::gd

