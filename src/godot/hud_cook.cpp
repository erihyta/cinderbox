#include "hud_cook.h"
#include "look_cook.h"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/label_settings.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

using namespace godot;

namespace cb::gd
{

namespace
{

String FromUtf8( const std::string& s )
{
	return String::utf8( s.c_str(), int64_t( s.size() ) );
}

std::string Utf8( const String& s )
{
	const CharString c = s.utf8();
	return std::string( c.get_data(), size_t( c.length() ) );
}

// A fresh object of each class, kept: what its properties are by default. (A Variant holds it: a
// resource stays referenced; a node is freed by ClearHudDefaults.)
std::map<String, Variant>& Defaults()
{
	static std::map<String, Variant> made;
	return made;
}

Object* DefaultOf( const String& cls )
{
	auto found = Defaults().find( cls );
	if ( found == Defaults().end() )
	{
		found = Defaults().emplace( cls, ClassDBSingleton::get_singleton()->instantiate( cls ) ).first;
	}
	return Object::cast_to<Object>( found->second );
}

// What an object stores (its scene's or resource file's properties): name and type, in its order.
struct Stored
{
	String name;
	Variant::Type type;
};
std::vector<Stored> StoredOf( Object* object )
{
	std::vector<Stored> out;
	const TypedArray<Dictionary> list = object->get_property_list();
	for ( int64_t i = 0; i < list.size(); ++i )
	{
		const Dictionary p = list[i];
		if ( ( int64_t( p.get( "usage", 0 ) ) & PROPERTY_USAGE_STORAGE ) == 0 )
		{
			continue;
		}
		out.push_back( { String( p.get( "name", "" ) ), Variant::Type( int64_t( p.get( "type", 0 ) ) ) } );
	}
	return out;
}

// What a property's type is, on a class (the builder's: a field's value made that type).
Variant::Type TypeOf( Object* object, const String& name )
{
	static std::map<std::pair<String, String>, Variant::Type> types;
	const auto key = std::make_pair( object->get_class(), name );
	auto found = types.find( key );
	if ( found != types.end() )
	{
		return found->second;
	}
	Variant::Type type = Variant::NIL;
	const TypedArray<Dictionary> list = object->get_property_list();
	for ( int64_t i = 0; i < list.size(); ++i )
	{
		const Dictionary p = list[i];
		if ( String( p.get( "name", "" ) ) == name )
		{
			type = Variant::Type( int64_t( p.get( "type", 0 ) ) );
			break;
		}
	}
	types[key] = type;
	return type;
}

// Properties nothing of the game reads, or the editor's own.
bool Ignored( const String& name )
{
	return name.begins_with( "metadata/_edit" ) || name == String( "metadata/_custom_type_script" ) || name.begins_with( "resource_" ) ||
		   name == String( "editor_description" );
}

// Numbers alike, as far as a float holds them (the item keeps floats).
bool Near( double a, double b )
{
	return a == b || std::fabs( a - b ) <= 1e-5 * std::max( 1.0, std::max( std::fabs( a ), std::fabs( b ) ) );
}

bool Same( const Variant& a, const Variant& b );

// Two resources alike: of one class, every property they store alike.
bool SameResource( Object* a, Object* b )
{
	if ( a == b )
	{
		return true;
	}
	if ( a == nullptr || b == nullptr || a->get_class() != b->get_class() )
	{
		return false;
	}
	for ( const Stored& p : StoredOf( a ) )
	{
		if ( Ignored( p.name ) == false && Same( a->get( p.name ), b->get( p.name ) ) == false )
		{
			return false;
		}
	}
	return true;
}

bool Same( const Variant& a, const Variant& b )
{
	const Variant::Type ta = a.get_type(), tb = b.get_type();
	const bool numbers = ( ta == Variant::INT || ta == Variant::FLOAT || ta == Variant::BOOL ) && ( tb == Variant::INT || tb == Variant::FLOAT || tb == Variant::BOOL );
	if ( numbers )
	{
		return Near( double( a ), double( b ) );
	}
	if ( ta != tb )
	{
		return false;
	}
	switch ( ta )
	{
		case Variant::VECTOR2:
		{
			const Vector2 x = a, y = b;
			return Near( x.x, y.x ) && Near( x.y, y.y );
		}
		case Variant::VECTOR3:
		{
			const Vector3 x = a, y = b;
			return Near( x.x, y.x ) && Near( x.y, y.y ) && Near( x.z, y.z );
		}
		case Variant::COLOR:
		{
			const Color x = a, y = b;
			return Near( x.r, y.r ) && Near( x.g, y.g ) && Near( x.b, y.b ) && Near( x.a, y.a );
		}
		case Variant::OBJECT:
			return SameResource( Object::cast_to<Object>( a ), Object::cast_to<Object>( b ) );
		default:
			return a == b;
	}
}

// A property's value as a field of the list: false when its type or range is not the field's.
bool ToField( const package::FieldSpec& spec, const Variant& v, package::FieldValue& out )
{
	out = package::FieldValue{};
	out.field = spec.id;
	switch ( spec.type )
	{
		case package::kText:
		case package::kSheet:
			if ( v.get_type() != Variant::STRING && v.get_type() != Variant::STRING_NAME )
			{
				return false;
			}
			out.text = Utf8( String( v ) );
			return true;
		case package::kPath:
			if ( v.get_type() != Variant::NODE_PATH )
			{
				return false;
			}
			out.text = Utf8( String( NodePath( v ) ) );
			return true;
		case package::kTexts:
		{
			if ( v.get_type() != Variant::PACKED_STRING_ARRAY )
			{
				return false;
			}
			const PackedStringArray texts = v;
			for ( int64_t i = 0; i < texts.size(); ++i )
			{
				out.texts.push_back( Utf8( texts[i] ) );
			}
			return true;
		}
		case package::kStyle:
		case package::kLabelSettings:
			return false; // (a resource: the caller's)
		default:
			break;
	}
	std::vector<double> numbers;
	switch ( v.get_type() )
	{
		case Variant::BOOL:
		case Variant::INT:
		case Variant::FLOAT:
			numbers = { double( v ) };
			break;
		case Variant::VECTOR2:
		{
			const Vector2 x = v;
			numbers = { x.x, x.y };
			break;
		}
		case Variant::VECTOR2I:
		{
			const Vector2i x = v;
			numbers = { double( x.x ), double( x.y ) };
			break;
		}
		case Variant::VECTOR3:
		{
			const Vector3 x = v;
			numbers = { x.x, x.y, x.z };
			break;
		}
		case Variant::COLOR:
		{
			const Color x = v;
			numbers = { x.r, x.g, x.b, x.a };
			break;
		}
		default:
			return false;
	}
	if ( numbers.size() != spec.channels || ( spec.color != ( v.get_type() == Variant::COLOR ) && spec.channels >= 3 ) )
	{
		return false;
	}
	for ( size_t c = 0; c < numbers.size(); ++c )
	{
		const double x = numbers[c];
		if ( std::isfinite( x ) == false || x < spec.lo || x > spec.hi || ( spec.integral && x != std::floor( x ) ) )
		{
			return false;
		}
		out.numbers[c] = float( x );
	}
	return true;
}

// A field's value, as the property it sets wants it.
Variant FromField( const package::FieldSpec& spec, const package::FieldValue& v, Variant::Type type )
{
	Variant value;
	switch ( spec.type )
	{
		case package::kText:
		case package::kSheet:
			value = FromUtf8( v.text );
			break;
		case package::kPath:
			value = NodePath( FromUtf8( v.text ) );
			break;
		case package::kTexts:
		{
			PackedStringArray texts;
			for ( const std::string& t : v.texts )
			{
				texts.push_back( FromUtf8( t ) );
			}
			value = texts;
			break;
		}
		default:
			switch ( spec.channels )
			{
				case 2:
					value = Vector2( v.numbers[0], v.numbers[1] );
					break;
				case 3:
					value = Vector3( v.numbers[0], v.numbers[1], v.numbers[2] );
					break;
				case 4:
					value = Color( v.numbers[0], v.numbers[1], v.numbers[2], v.numbers[3] );
					break;
				default:
					value = spec.integral ? Variant( int64_t( v.numbers[0] ) ) : Variant( double( v.numbers[0] ) );
					break;
			}
			break;
	}
	return type == Variant::NIL || type == value.get_type() ? value : UtilityFunctions::type_convert( value, type );
}

// The fields of `kind` an object sets (what it stores that is not its class's default), in the list's
// order. False, and why, when one is not a field of the list (or not the field's type or range).
// `resource`: a resource field's index (the caller cooks the resource).
template <typename Resource>
bool FieldsOf( Object* object, package::FieldKind kind, std::vector<package::FieldValue>& out, String& why, const Resource& resource )
{
	Object* plain = DefaultOf( object->get_class() );
	std::map<String, Variant> set;
	for ( const Stored& p : StoredOf( object ) )
	{
		if ( Ignored( p.name ) )
		{
			continue;
		}
		const Variant value = object->get( p.name );
		if ( plain != nullptr && Same( value, plain->get( p.name ) ) )
		{
			continue;
		}
		if ( package::FieldsNamed( kind, Utf8( p.name ) ).empty() )
		{
			why = String( "its " ) + p.name + String( " (not a field the list has)" );
			return false;
		}
		set[p.name] = value;
	}
	for ( const package::FieldSpec& spec : package::FieldList( kind ) )
	{
		auto found = set.find( String( spec.name ) );
		if ( found == set.end() )
		{
			continue;
		}
		package::FieldValue value;
		if ( spec.type == package::kStyle || spec.type == package::kLabelSettings )
		{
			const int index = resource( spec, found->second );
			if ( index < 0 )
			{
				why = String( "its " ) + found->first + String( " (a resource the list does not have, or one with fields it lacks)" );
				return false;
			}
			value.field = spec.id;
			value.numbers[0] = float( index );
		}
		else if ( ToField( spec, found->second, value ) == false )
		{
			// (Another field of the name may be of the value's type: Range's value and CbKey's.)
			bool other = false;
			for ( const package::FieldSpec* alike : package::FieldsNamed( kind, spec.name ) )
			{
				other = other || ( alike != &spec && ToField( *alike, found->second, value ) );
			}
			if ( other == false )
			{
				why = String( "its " ) + found->first + String( " (not of the field's type, or out of its range)" );
				return false;
			}
		}
		set.erase( found );
		out.push_back( std::move( value ) );
	}
	std::sort( out.begin(), out.end(), []( const package::FieldValue& a, const package::FieldValue& b ) { return a.field < b.field; } );
	return true;
}

} // namespace

bool IsHudScene( Node* root )
{
	if ( root == nullptr )
	{
		return false;
	}
	const String cls = root->get_class();
	return cls != String( "Node" ) && cls != String( "CbRules" ) && package::ControlKindNamed( Utf8( cls ) ) != nullptr;
}

bool CookHud( Node* root, const std::string& name, package::Package& cooked, PackedStringArray& leftOut )
{
	// (Each class's default object, made for this HUD and freed after it.)
	struct Defaults
	{
		~Defaults()
		{
			ClearHudDefaults();
		}
	} defaults;
	package::Hud hud;
	std::map<uint64_t, int> resources; // (a resource shared by several controls: once)
	const String scene = FromUtf8( name );
	String why;
	// A style box or label settings: its index in the HUD's resources (-1: one the list does not have).
	auto resource = [&]( const package::FieldSpec& spec, const Variant& value ) -> int {
		Object* object = value;
		const String want = spec.type == package::kStyle ? String( "StyleBoxFlat" ) : String( "LabelSettings" );
		if ( object == nullptr || object->get_class() != want )
		{
			return -1;
		}
		auto found = resources.find( object->get_instance_id() );
		if ( found != resources.end() )
		{
			return found->second;
		}
		package::HudResource r;
		r.kind = spec.type == package::kStyle ? package::HudResource::kStyleBoxFlat : package::HudResource::kLabelSettings;
		String inner;
		auto none = []( const package::FieldSpec&, const Variant& ) { return -1; };
		if ( FieldsOf( object, spec.type == package::kStyle ? package::FieldKind::StyleBox : package::FieldKind::LabelSettings, r.fields, inner, none ) == false )
		{
			return -1;
		}
		hud.resources.push_back( std::move( r ) );
		const int index = int( hud.resources.size() ) - 1;
		resources[object->get_instance_id()] = index;
		return index;
	};
	// The scene's nodes, in tree order (its own: not what a node makes under it as internal children).
	struct Walk
	{
		Node* node;
		int parent;
	};
	std::vector<Walk> order{ { root, -1 } };
	for ( size_t i = 0; i < order.size(); ++i )
	{
		Node* node = order[i].node;
		for ( int c = 0; c < node->get_child_count( false ); ++c )
		{
			order.push_back( { node->get_child( c, false ), int( i ) } );
		}
	}
	if ( order.size() > package::kMaxControls )
	{
		leftOut.push_back( scene + String( ": more than " ) + String::num_int64( package::kMaxControls ) + String( " nodes" ) );
		return false;
	}
	// (Breadth first: a parent before its children, as the chunk wants.)
	for ( const Walk& w : order )
	{
		const package::ControlKind* kind = package::ControlKindNamed( Utf8( w.node->get_class() ) );
		const String path = w.node == root ? String( "." ) : String( root->get_path_to( w.node ) );
		if ( kind == nullptr )
		{
			leftOut.push_back( scene + String( ": " ) + path + String( " is a " ) + w.node->get_class() + String( ", not a HUD control of the list" ) );
			return false;
		}
		if ( w.node->get_script().get_type() != Variant::NIL )
		{
			leftOut.push_back( scene + String( ": " ) + path + String( " has a script" ) );
			return false;
		}
		package::Control control;
		control.kind = kind->id;
		control.name = Utf8( w.node->get_name() );
		control.parent = int16_t( w.parent );
		if ( FieldsOf( w.node, package::FieldKind::Control, control.fields, why, resource ) == false )
		{
			leftOut.push_back( scene + String( ": " ) + path + String( ": " ) + why );
			return false;
		}
		hud.controls.push_back( std::move( control ) );
	}
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Hud;
	chunk.name = name;
	chunk.bytes = package::EncodeHud( hud );
	// Read as the game will (with the item's sheets: a rules control names one): refused, it is said.
	package::Package one;
	one.mod = cooked.mod.empty() ? std::string( "hud" ) : cooked.mod;
	for ( const package::Chunk& c : cooked.chunks )
	{
		if ( c.kind == package::ChunkKind::Sheet )
		{
			one.chunks.push_back( c );
		}
	}
	one.chunks.push_back( chunk );
	const std::vector<uint8_t> bytes = package::Write( one );
	package::Package back;
	std::string refused;
	if ( package::Read( bytes.data(), bytes.size(), back, refused ) == false )
	{
		leftOut.push_back( scene + String( ": " ) + FromUtf8( refused ) );
		return false;
	}
	cooked.chunks.push_back( std::move( chunk ) );
	return true;
}

Node* BuildHud( const package::Package& cooked, size_t chunk )
{
	const package::Hud* hud = chunk < cooked.chunks.size() ? std::get_if<package::Hud>( &cooked.chunks[chunk].read ) : nullptr;
	if ( hud == nullptr || hud->controls.empty() )
	{
		return nullptr;
	}
	std::vector<Ref<Resource>> resources;
	for ( const package::HudResource& r : hud->resources )
	{
		Ref<Resource> made;
		if ( r.kind == package::HudResource::kStyleBoxFlat )
		{
			made = Ref<StyleBoxFlat>( memnew( StyleBoxFlat ) );
		}
		else
		{
			made = Ref<LabelSettings>( memnew( LabelSettings ) );
		}
		const package::FieldKind kind = r.kind == package::HudResource::kStyleBoxFlat ? package::FieldKind::StyleBox : package::FieldKind::LabelSettings;
		for ( const package::FieldValue& v : r.fields )
		{
			const package::FieldSpec* spec = package::FieldOf( kind, v.field );
			made->set( spec->name, FromField( *spec, v, TypeOf( made.ptr(), spec->name ) ) );
		}
		resources.push_back( made );
	}
	std::vector<Node*> nodes;
	for ( const package::Control& c : hud->controls )
	{
		Node* node = Object::cast_to<Node>( ClassDBSingleton::get_singleton()->instantiate( package::ControlKindOf( c.kind )->name ) );
		if ( node == nullptr )
		{
			for ( Node* made : nodes )
			{
				if ( made->get_parent() == nullptr )
				{
					memdelete( made );
				}
			}
			return nullptr;
		}
		node->set_name( FromUtf8( c.name ) );
		for ( const package::FieldValue& v : c.fields )
		{
			const package::FieldSpec* spec = package::FieldOf( package::FieldKind::Control, v.field );
			if ( spec->type == package::kStyle || spec->type == package::kLabelSettings )
			{
				node->set( spec->name, resources[size_t( v.numbers[0] )] );
				continue;
			}
			Variant value = FromField( *spec, v, TypeOf( node, spec->name ) );
			if ( spec->type == package::kSheet )
			{
				value = cooked_looks::PathIn( cooked, String::utf8( cooked.chunks[chunk].name.c_str() ), value );
			}
			node->set( spec->name, value );
		}
		if ( c.parent >= 0 )
		{
			nodes[size_t( c.parent )]->add_child( node );
		}
		nodes.push_back( node );
	}
	for ( size_t i = 1; i < nodes.size(); ++i )
	{
		nodes[i]->set_owner( nodes[0] );
	}
	return nodes[0];
}

PackedStringArray CompareHud( Node* scene, Node* built )
{
	PackedStringArray out;
	std::function<void( Node*, Node* )> compare = [&]( Node* a, Node* b ) {
		const String path = a == scene ? String( "." ) : String( scene->get_path_to( a ) );
		if ( a->get_class() != b->get_class() || a->get_name() != b->get_name() )
		{
			out.push_back( path + String( ": " ) + a->get_class() + String( " " ) + a->get_name() + String( " built as " ) + b->get_class() + String( " " ) +
						   b->get_name() );
			return;
		}
		std::vector<Stored> props = StoredOf( a );
		for ( const Stored& p : StoredOf( b ) )
		{
			if ( std::none_of( props.begin(), props.end(), [&]( const Stored& q ) { return q.name == p.name; } ) )
			{
				props.push_back( p );
			}
		}
		for ( const Stored& p : props )
		{
			if ( Ignored( p.name ) == false && Same( a->get( p.name ), b->get( p.name ) ) == false )
			{
				out.push_back( path + String( ": " ) + p.name + String( " is " ) + String( a->get( p.name ) ) + String( ", built " ) + String( b->get( p.name ) ) );
			}
		}
		if ( a->get_child_count( false ) != b->get_child_count( false ) )
		{
			out.push_back( path + String( ": " ) + String::num_int64( a->get_child_count( false ) ) + String( " children, built " ) +
						   String::num_int64( b->get_child_count( false ) ) );
			return;
		}
		for ( int i = 0; i < a->get_child_count( false ); ++i )
		{
			compare( a->get_child( i, false ), b->get_child( i, false ) );
		}
	};
	compare( scene, built );
	return out;
}

void ClearHudDefaults()
{
	for ( auto& [cls, held] : Defaults() )
	{
		if ( auto* node = Object::cast_to<Node>( held ) )
		{
			memdelete( node );
		}
	}
	Defaults().clear();
}

} // namespace cb::gd
