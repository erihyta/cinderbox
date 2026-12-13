#include "scene_bake.h"

#include "approved_kinds.h"
#include "look_cook.h"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace godot;

namespace cb::gd
{

using package::Value;
using package::ValueKind;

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

ClassDBSingleton* Kinds()
{
	return ClassDBSingleton::get_singleton();
}

// --- What Godot says of a kind ----------------------------------------------------------------------

// One of its properties, as Godot lists it.
struct Known
{
	Variant::Type type = Variant::NIL;
	int64_t hint = PROPERTY_HINT_NONE;
	String hintText;
	String kind; // the resources it takes, when its hint does not say
	bool stored = false;
	bool edited = false; // the editor shows it
};
using KnownProperties = std::map<String, Known>;

// Properties no package brings, whatever Godot lists: a script, what a node belongs to, a resource's
// file, which thread a node runs on.
bool Never( const String& name )
{
	static const std::set<String> names = { "script",		 "owner",		  "multiplayer",		  "resource_path",				"resource_name",
											"resource_scene_unique_id", "editor_description", "process_thread_group", "process_thread_group_order", "process_thread_messages" };
	return names.count( name ) != 0 || name.begins_with( "metadata/" );
}

KnownProperties PropertiesOf( Object* object )
{
	KnownProperties out;
	const TypedArray<Dictionary> list = object->get_property_list();
	for ( int64_t i = 0; i < list.size(); ++i )
	{
		const Dictionary p = list[i];
		const String name = p.get( "name", "" );
		const int64_t usage = p.get( "usage", 0 );
		if ( Never( name ) || ( usage & ( PROPERTY_USAGE_GROUP | PROPERTY_USAGE_CATEGORY | PROPERTY_USAGE_SUBGROUP ) ) != 0 )
		{
			continue;
		}
		Known k;
		k.type = Variant::Type( int64_t( p.get( "type", 0 ) ) );
		k.hint = p.get( "hint", 0 );
		k.hintText = p.get( "hint_string", "" );
		k.kind = p.get( "class_name", "" );
		// (A control lists its theme's overrides as stored only once they are set.)
		k.stored = ( usage & PROPERTY_USAGE_STORAGE ) != 0 || name.begins_with( "theme_override_" );
		k.edited = ( usage & PROPERTY_USAGE_EDITOR ) != 0;
		out[name] = k;
	}
	return out;
}

// A fresh object of each kind, kept: what its properties are by default. (A Variant holds it: a
// resource stays referenced; a node is freed by ClearSceneDefaults.)
struct Plain
{
	Variant held;
	Object* object = nullptr;
	KnownProperties known;
};
std::map<String, Plain>& Plains()
{
	static std::map<String, Plain> made;
	return made;
}

const Plain& PlainOf( const String& kind )
{
	auto found = Plains().find( kind );
	if ( found == Plains().end() )
	{
		Plain plain;
		if ( Kinds()->can_instantiate( kind ) )
		{
			plain.held = Kinds()->instantiate( kind );
			plain.object = Object::cast_to<Object>( plain.held );
		}
		if ( plain.object != nullptr )
		{
			plain.known = PropertiesOf( plain.object );
		}
		found = Plains().emplace( kind, std::move( plain ) ).first;
	}
	return found->second;
}

// What an object stores, in its own order.
std::vector<std::pair<String, Variant>> StoredOf( Object* object )
{
	std::vector<std::pair<String, Variant>> out;
	const TypedArray<Dictionary> list = object->get_property_list();
	for ( int64_t i = 0; i < list.size(); ++i )
	{
		const Dictionary p = list[i];
		const String name = p.get( "name", "" );
		if ( ( int64_t( p.get( "usage", 0 ) ) & PROPERTY_USAGE_STORAGE ) != 0 && Never( name ) == false )
		{
			out.emplace_back( name, object->get( name ) );
		}
	}
	return out;
}

// --- Alike ------------------------------------------------------------------------------------------

// Numbers alike, as far as a float holds them.
bool Near( double a, double b )
{
	return a == b || std::fabs( a - b ) <= 1e-5 * std::max( 1.0, std::max( std::fabs( a ), std::fabs( b ) ) );
}

// A picture as Godot's import keeps it (a package has its pixels, not how it was made).
bool IsPicture( Object* object )
{
	const String kind = object != nullptr ? object->get_class() : String();
	return kind == String( "CompressedTexture2D" ) || kind == String( "ImageTexture" ) || kind == String( "PortableCompressedTexture2D" );
}

bool Same( const Variant& a, const Variant& b );

bool SameResource( Object* a, Object* b )
{
	if ( a == b )
	{
		return true;
	}
	if ( a == nullptr || b == nullptr )
	{
		return false;
	}
	if ( IsPicture( a ) && IsPicture( b ) )
	{
		const auto* x = Object::cast_to<Texture2D>( a );
		const auto* y = Object::cast_to<Texture2D>( b );
		return x->get_width() == y->get_width() && x->get_height() == y->get_height();
	}
	if ( a->get_class() != b->get_class() )
	{
		return false;
	}
	for ( const auto& [name, value] : StoredOf( a ) )
	{
		if ( Same( value, b->get( name ) ) == false )
		{
			return false;
		}
	}
	return true;
}

bool Same( const Variant& a, const Variant& b )
{
	const Variant::Type ta = a.get_type(), tb = b.get_type();
	if ( ta == Variant::OBJECT || tb == Variant::OBJECT )
	{
		return SameResource( Object::cast_to<Object>( a ), Object::cast_to<Object>( b ) );
	}
	if ( ta != tb )
	{
		return false;
	}
	switch ( ta )
	{
		case Variant::FLOAT:
			return Near( double( a ), double( b ) );
		case Variant::VECTOR2:
			return Vector2( a ).is_equal_approx( b );
		case Variant::RECT2:
			return Rect2( a ).is_equal_approx( b );
		case Variant::TRANSFORM2D:
			return Transform2D( a ).is_equal_approx( b );
		case Variant::VECTOR3:
			return Vector3( a ).is_equal_approx( b );
		case Variant::VECTOR4:
			return Vector4( a ).is_equal_approx( b );
		case Variant::QUATERNION:
			return Quaternion( a ).is_equal_approx( b );
		case Variant::BASIS:
			return Basis( a ).is_equal_approx( b );
		case Variant::TRANSFORM3D:
			return Transform3D( a ).is_equal_approx( b );
		case Variant::COLOR:
			return Color( a ).is_equal_approx( b );
		default:
			return a == b;
	}
}

// --- Pictures ---------------------------------------------------------------------------------------

struct PictureFormat
{
	Image::Format godot;
	package::TextureFormat ours;
};
const PictureFormat kPictureFormats[] = {
	{ Image::FORMAT_RGBA8, package::TextureFormat::Rgba8 },		 { Image::FORMAT_R8, package::TextureFormat::R8 },
	{ Image::FORMAT_RG8, package::TextureFormat::Rg8 },			 { Image::FORMAT_DXT1, package::TextureFormat::Bc1 },
	{ Image::FORMAT_DXT5, package::TextureFormat::Bc3 },		 { Image::FORMAT_RGTC_R, package::TextureFormat::Bc4 },
	{ Image::FORMAT_RGTC_RG, package::TextureFormat::Bc5 },		 { Image::FORMAT_BPTC_RGBF, package::TextureFormat::Bc6h },
	{ Image::FORMAT_BPTC_RGBFU, package::TextureFormat::Bc6hu }, { Image::FORMAT_BPTC_RGBA, package::TextureFormat::Bc7 },
	{ Image::FORMAT_RF, package::TextureFormat::Rf },			 { Image::FORMAT_RH, package::TextureFormat::Rh },
};

// Up to this many pixels a picture that was not compressed is kept exactly (an icon, pixel art).
constexpr int64_t kExactPixels = 256 * 256;

Ref<ImageTexture> PictureOf( const package::Texture& t )
{
	for ( const PictureFormat& f : kPictureFormats )
	{
		if ( f.ours == t.format )
		{
			PackedByteArray bytes;
			bytes.resize( int64_t( t.pixels.size() ) );
			std::copy( t.pixels.begin(), t.pixels.end(), bytes.ptrw() );
			const Ref<Image> image = Image::create_from_data( t.width, t.height, t.mipmaps, f.godot, bytes );
			return image.is_valid() && image->is_empty() == false ? ImageTexture::create_from_image( image ) : Ref<ImageTexture>();
		}
	}
	return Ref<ImageTexture>();
}

// --- Limits -----------------------------------------------------------------------------------------

constexpr double kMostNumber = 1e9;		// a number Godot gives no limit
constexpr int64_t kMostWhole = 65536;	// a whole one (a count, as a rule)
constexpr size_t kMostText = 16384;		// a text's bytes
constexpr size_t kMostElements = 65536; // a raw array's

// The limits Godot gives a property's number ("0,100,1,or_greater"), or ours where it gives none.
void LimitsOf( const Known& k, const package::ApprovedKind& kind, const std::string& name, bool whole, double& lo, double& hi )
{
	const double most = whole ? double( kMostWhole ) : kMostNumber;
	lo = -most;
	hi = most;
	const PackedStringArray parts = k.hintText.split( "," );
	if ( ( k.hint == PROPERTY_HINT_RANGE || k.hint == PROPERTY_HINT_NONE ) && parts.size() >= 2 && parts[0].strip_edges().is_valid_float() && parts[1].strip_edges().is_valid_float() )
	{
		lo = parts[0].to_float();
		hi = parts[1].to_float();
		// (Past what the editor's slider offers, as far as a sane scene goes: a count no further than ten times.)
		hi = parts.has( "or_greater" ) ? ( whole ? std::max( hi * 10.0, 1000.0 ) : kMostNumber ) : hi;
		lo = parts.has( "or_less" ) ? ( whole ? std::min( lo * 10.0, -1000.0 ) : -kMostNumber ) : lo;
		if ( parts.has( "radians_as_degrees" ) )
		{
			lo = Math::deg_to_rad( lo );
			hi = Math::deg_to_rad( hi );
		}
	}
	if ( const double ours = package::MostOf( kind, name ); ours > 0.0 )
	{
		hi = ours;
		lo = std::max( lo, -ours );
	}
}

// Whether a whole number is one of an enum's choices ("Off,On" or "Off:0,On:4").
bool IsChoice( const String& hint, int64_t v )
{
	int64_t next = 0;
	for ( const String& part : hint.split( "," ) )
	{
		const int64_t colon = part.rfind( ":" );
		if ( colon >= 0 && part.substr( colon + 1 ).strip_edges().is_valid_int() )
		{
			next = part.substr( colon + 1 ).to_int();
		}
		if ( next == v )
		{
			return true;
		}
		next += 1;
	}
	return false;
}

// --- Values -----------------------------------------------------------------------------------------

template <typename Packed, typename Make>
Variant PackedOf( const std::vector<float>& floats, size_t each, const Make& make )
{
	Packed out;
	for ( size_t i = 0; i + each <= floats.size(); i += each )
	{
		out.push_back( make( &floats[i] ) );
	}
	return out;
}

// A value that needs no resource, as Godot's (its floats as they are); NIL: another kind's.
Variant PlainVariant( const Value& v )
{
	const std::vector<float>& f = v.floats;
	const std::vector<int64_t>& w = v.wholes;
	switch ( v.kind )
	{
		case ValueKind::Bool:
			return v.whole != 0;
		case ValueKind::Int:
			return v.whole;
		case ValueKind::Float:
			return v.number;
		case ValueKind::Text:
			return FromUtf8( v.text );
		case ValueKind::Name:
			return StringName( FromUtf8( v.text ) );
		case ValueKind::Path:
			return NodePath( FromUtf8( v.text ) );
		case ValueKind::Vector2:
			return Vector2( f[0], f[1] );
		case ValueKind::Rect2:
			return Rect2( f[0], f[1], f[2], f[3] );
		case ValueKind::Vector3:
			return Vector3( f[0], f[1], f[2] );
		case ValueKind::Transform2D:
			return Transform2D( f[0], f[1], f[2], f[3], f[4], f[5] );
		case ValueKind::Vector4:
			return Vector4( f[0], f[1], f[2], f[3] );
		case ValueKind::Plane:
			return Plane( f[0], f[1], f[2], f[3] );
		case ValueKind::Quaternion:
			return Quaternion( f[0], f[1], f[2], f[3] );
		case ValueKind::Aabb:
			return AABB( Vector3( f[0], f[1], f[2] ), Vector3( f[3], f[4], f[5] ) );
		case ValueKind::Basis:
			return Basis( f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8] );
		case ValueKind::Transform3D:
			return Transform3D( Basis( f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8] ), Vector3( f[9], f[10], f[11] ) );
		case ValueKind::Color:
			return Color( f[0], f[1], f[2], f[3] );
		case ValueKind::Vector2i:
			return Vector2i( int32_t( w[0] ), int32_t( w[1] ) );
		case ValueKind::Rect2i:
			return Rect2i( int32_t( w[0] ), int32_t( w[1] ), int32_t( w[2] ), int32_t( w[3] ) );
		case ValueKind::Vector3i:
			return Vector3i( int32_t( w[0] ), int32_t( w[1] ), int32_t( w[2] ) );
		case ValueKind::Vector4i:
			return Vector4i( int32_t( w[0] ), int32_t( w[1] ), int32_t( w[2] ), int32_t( w[3] ) );
		case ValueKind::Bytes:
		{
			PackedByteArray out;
			out.resize( int64_t( v.bytes.size() ) );
			std::copy( v.bytes.begin(), v.bytes.end(), out.ptrw() );
			return out;
		}
		case ValueKind::Ints:
		{
			PackedInt32Array out;
			for ( int64_t whole : w )
			{
				out.push_back( int32_t( whole ) );
			}
			return out;
		}
		case ValueKind::Longs:
		{
			PackedInt64Array out;
			for ( int64_t whole : w )
			{
				out.push_back( whole );
			}
			return out;
		}
		case ValueKind::Doubles:
		{
			PackedFloat64Array out;
			for ( double number : v.numbers )
			{
				out.push_back( number );
			}
			return out;
		}
		case ValueKind::Texts:
		{
			PackedStringArray out;
			for ( const std::string& text : v.texts )
			{
				out.push_back( FromUtf8( text ) );
			}
			return out;
		}
		case ValueKind::Floats:
			return PackedOf<PackedFloat32Array>( f, 1, []( const float* p ) { return p[0]; } );
		case ValueKind::Vector2s:
			return PackedOf<PackedVector2Array>( f, 2, []( const float* p ) { return Vector2( p[0], p[1] ); } );
		case ValueKind::Vector3s:
			return PackedOf<PackedVector3Array>( f, 3, []( const float* p ) { return Vector3( p[0], p[1], p[2] ); } );
		case ValueKind::Colors:
			return PackedOf<PackedColorArray>( f, 4, []( const float* p ) { return Color( p[0], p[1], p[2], p[3] ); } );
		case ValueKind::Vector4s:
			return PackedOf<PackedVector4Array>( f, 4, []( const float* p ) { return Vector4( p[0], p[1], p[2], p[3] ); } );
		default:
			return Variant();
	}
}

size_t ElementsOf( const Value& v )
{
	const size_t each = std::max<size_t>( package::FloatsEach( v.kind ), 1 );
	return std::max( { v.floats.size() / each, v.wholes.size(), v.numbers.size(), v.bytes.size(), v.texts.size(), v.values.size() } );
}

} // namespace

void LeftOut::Add( const String& node, const String& property, const String& what )
{
	where.insert( { node, property } );
	said.push_back( node + String( what.begins_with( "is " ) ? " " : ": " ) + what );
}

bool IsHudScene( Node* root )
{
	return root != nullptr && ( root->is_class( "CanvasLayer" ) || root->is_class( "Control" ) || root->get_class() == String( "CbPromptLabel" ) );
}

// --- The bake ---------------------------------------------------------------------------------------

bool SceneBaker::TextureChunk( const Ref<Texture2D>& texture, const std::string& scene, uint16_t& chunk, String& why )
{
	if ( auto found = m_textures.find( texture->get_instance_id() ); found != m_textures.end() )
	{
		chunk = found->second;
		return true;
	}
	Ref<Image> image = texture->get_image();
	if ( image.is_null() || image->is_empty() )
	{
		why = "a picture with nothing in it";
		return false;
	}
	auto ours = [&]() -> const PictureFormat* {
		for ( const PictureFormat& f : kPictureFormats )
		{
			if ( f.godot == image->get_format() )
			{
				return &f;
			}
		}
		return nullptr;
	};
	// As the import made it when the graphics card reads that; else made so. A picture that was not
	// compressed stays exact while it is small; a larger one is compressed, at the best quality.
	if ( ours() == nullptr )
	{
		image = image->duplicate();
		const Image::Format format = image->get_format();
		if ( format >= Image::FORMAT_RGF && format <= Image::FORMAT_RGBE9995 )
		{
			image->compress( Image::COMPRESS_BPTC, Image::COMPRESS_SOURCE_GENERIC );
		}
		else
		{
			if ( image->is_compressed() )
			{
				image->decompress();
			}
			image->convert( Image::FORMAT_RGBA8 );
		}
	}
	if ( image->get_format() == Image::FORMAT_RGBA8 && int64_t( image->get_width() ) * image->get_height() > kExactPixels && image->get_width() % 4 == 0 &&
		 image->get_height() % 4 == 0 )
	{
		image = image->duplicate();
		image->compress_from_channels( Image::COMPRESS_BPTC, Image::USED_CHANNELS_RGBA );
	}
	const PictureFormat* format = ours();
	const PackedByteArray bytes = image->get_data();
	package::Texture made;
	made.width = uint16_t( std::min( image->get_width(), 65535 ) );
	made.height = uint16_t( std::min( image->get_height(), 65535 ) );
	made.mipmaps = image->has_mipmaps();
	if ( format == nullptr || image->get_width() > int64_t( package::kMaxTextureSide ) || image->get_height() > int64_t( package::kMaxTextureSide ) ||
		 uint64_t( bytes.size() ) > package::kMaxChunkBytes ||
		 package::TextureBytes( format->ours, made.width, made.height, made.mipmaps ) != uint64_t( bytes.size() ) )
	{
		why = "a picture of " + String::num_int64( image->get_width() ) + " x " + String::num_int64( image->get_height() ) +
			  " (a package's are at most " + String::num_int64( package::kMaxTextureSide ) + " a side and " +
			  String::num_int64( int64_t( package::kMaxChunkBytes >> 20 ) ) + " MB: set its Size Limit in Godot's Import dock)";
		return false;
	}
	made.format = format->ours;
	made.pixels.assign( bytes.ptr(), bytes.ptr() + bytes.size() );
	package::Chunk c;
	c.kind = package::ChunkKind::Texture;
	// Named by its file, or by its scene when it is the scene's own (or a file of a name a chunk cannot have).
	const std::string path = Utf8( texture->get_path() );
	const bool plain = path.rfind( "res://", 0 ) == 0 && path.find( "::" ) == std::string::npos && path.size() < package::kMaxChunkName &&
					   std::all_of( path.begin(), path.end(), []( char ch ) {
						   return ( ch >= 'a' && ch <= 'z' ) || ( ch >= 'A' && ch <= 'Z' ) || ( ch >= '0' && ch <= '9' ) || ch == '_' || ch == '.' || ch == '/' ||
								  ch == ':' || ch == '-';
					   } );
	c.name = plain ? path : scene + ":picture" + std::to_string( m_textures.size() );
	c.bytes = package::EncodeTexture( made );
	chunk = uint16_t( m_item.chunks.size() );
	m_item.chunks.push_back( std::move( c ) );
	m_textures[texture->get_instance_id()] = chunk;
	return true;
}

// One scene being written.
class SceneWriter
{
public:
	SceneWriter( SceneBaker& baker, const std::string& name, LeftOut& left )
		: m_baker( baker )
		, m_name( name )
		, m_left( left )
	{
	}
	package::Scene scene;

	uint16_t Named( const String& name )
	{
		auto [at, fresh] = m_names.emplace( name, uint16_t( scene.names.size() ) );
		if ( fresh )
		{
			scene.names.push_back( Utf8( name ) );
		}
		return at->second;
	}

	// What an object stores that is not its kind's default. `node`: whose it is, by its path; `depth`:
	// how deep under the root (a resource's: -1, its paths start elsewhere).
	std::vector<package::Property> PropertiesOf( Object* object, const String& node, const String& of, int depth )
	{
		std::vector<package::Property> out;
		const Plain& plain = PlainOf( object->get_class() );
		for ( const auto& [name, value] : StoredOf( object ) )
		{
			if ( plain.object != nullptr )
			{
				const Variant was = plain.object->get( name );
				const bool objects = value.get_type() == Variant::OBJECT || was.get_type() == Variant::OBJECT;
				if ( objects ? Same( value, was ) : value.get_type() == was.get_type() && value == was )
				{
					continue;
				}
			}
			package::Property p;
			String why;
			if ( ValueOf( value, p.value, node, of.is_empty() ? name : of + String( ": its " ) + name, why ) == false ||
				 ( p.value.kind == ValueKind::Path && depth >= 0 && package::PathInside( p.value.text, depth ) == false ) )
			{
				why = why.is_empty() ? String( "a path out of the scene" ) : why;
				m_left.Add( node, of.is_empty() ? name : of, "its " + ( of.is_empty() ? name : of + String( ": its " ) + name ) + " (" + why + ")" );
				continue;
			}
			p.name = Named( name );
			out.push_back( std::move( p ) );
		}
		return out;
	}

private:
	// A value as a package keeps it. False, and why, when it cannot.
	bool ValueOf( const Variant& from, Value& to, const String& node, const String& property, String& why )
	{
		auto floats = [&]( ValueKind kind, std::initializer_list<double> numbers ) {
			to.kind = kind;
			for ( double x : numbers )
			{
				to.floats.push_back( float( x ) );
			}
			return Finite( to, why );
		};
		switch ( from.get_type() )
		{
			case Variant::NIL:
				to.kind = ValueKind::Nothing;
				return true;
			case Variant::BOOL:
				to.kind = ValueKind::Bool;
				to.whole = bool( from ) ? 1 : 0;
				return true;
			case Variant::INT:
				to.kind = ValueKind::Int;
				to.whole = from;
				return true;
			case Variant::FLOAT:
				to.kind = ValueKind::Float;
				to.number = from;
				return Finite( to, why );
			case Variant::STRING:
			case Variant::STRING_NAME:
			case Variant::NODE_PATH:
				to.kind = from.get_type() == Variant::STRING ? ValueKind::Text : from.get_type() == Variant::STRING_NAME ? ValueKind::Name : ValueKind::Path;
				to.text = Utf8( String( from ) );
				why = to.text.size() > package::kMaxSceneText ? String( "a text too long" ) : String();
				return why.is_empty();
			case Variant::VECTOR2:
			{
				const Vector2 v = from;
				return floats( ValueKind::Vector2, { v.x, v.y } );
			}
			case Variant::RECT2:
			{
				const Rect2 v = from;
				return floats( ValueKind::Rect2, { v.position.x, v.position.y, v.size.x, v.size.y } );
			}
			case Variant::VECTOR3:
			{
				const Vector3 v = from;
				return floats( ValueKind::Vector3, { v.x, v.y, v.z } );
			}
			case Variant::TRANSFORM2D:
			{
				const Transform2D v = from;
				return floats( ValueKind::Transform2D, { v[0].x, v[0].y, v[1].x, v[1].y, v[2].x, v[2].y } );
			}
			case Variant::VECTOR4:
			{
				const Vector4 v = from;
				return floats( ValueKind::Vector4, { v.x, v.y, v.z, v.w } );
			}
			case Variant::PLANE:
			{
				const Plane v = from;
				return floats( ValueKind::Plane, { v.normal.x, v.normal.y, v.normal.z, v.d } );
			}
			case Variant::QUATERNION:
			{
				const Quaternion v = from;
				return floats( ValueKind::Quaternion, { v.x, v.y, v.z, v.w } );
			}
			case Variant::AABB:
			{
				const AABB v = from;
				return floats( ValueKind::Aabb, { v.position.x, v.position.y, v.position.z, v.size.x, v.size.y, v.size.z } );
			}
			case Variant::BASIS:
			{
				const Basis v = from;
				return floats( ValueKind::Basis, { v[0].x, v[0].y, v[0].z, v[1].x, v[1].y, v[1].z, v[2].x, v[2].y, v[2].z } );
			}
			case Variant::TRANSFORM3D:
			{
				const Transform3D t = from;
				const Basis& v = t.basis;
				return floats( ValueKind::Transform3D, { v[0].x, v[0].y, v[0].z, v[1].x, v[1].y, v[1].z, v[2].x, v[2].y, v[2].z, t.origin.x, t.origin.y, t.origin.z } );
			}
			case Variant::COLOR:
			{
				const Color v = from;
				return floats( ValueKind::Color, { v.r, v.g, v.b, v.a } );
			}
			case Variant::VECTOR2I:
			{
				const Vector2i v = from;
				to.kind = ValueKind::Vector2i;
				to.wholes = { v.x, v.y };
				return true;
			}
			case Variant::RECT2I:
			{
				const Rect2i v = from;
				to.kind = ValueKind::Rect2i;
				to.wholes = { v.position.x, v.position.y, v.size.x, v.size.y };
				return true;
			}
			case Variant::VECTOR3I:
			{
				const Vector3i v = from;
				to.kind = ValueKind::Vector3i;
				to.wholes = { v.x, v.y, v.z };
				return true;
			}
			case Variant::VECTOR4I:
			{
				const Vector4i v = from;
				to.kind = ValueKind::Vector4i;
				to.wholes = { v.x, v.y, v.z, v.w };
				return true;
			}
			case Variant::PACKED_BYTE_ARRAY:
			{
				const PackedByteArray v = from;
				to.kind = ValueKind::Bytes;
				to.bytes.assign( v.ptr(), v.ptr() + v.size() );
				return true;
			}
			case Variant::PACKED_INT32_ARRAY:
			{
				const PackedInt32Array v = from;
				to.kind = ValueKind::Ints;
				to.wholes.assign( v.ptr(), v.ptr() + v.size() );
				return true;
			}
			case Variant::PACKED_INT64_ARRAY:
			{
				const PackedInt64Array v = from;
				to.kind = ValueKind::Longs;
				to.wholes.assign( v.ptr(), v.ptr() + v.size() );
				return true;
			}
			case Variant::PACKED_FLOAT32_ARRAY:
			{
				const PackedFloat32Array v = from;
				to.kind = ValueKind::Floats;
				to.floats.assign( v.ptr(), v.ptr() + v.size() );
				return Finite( to, why );
			}
			case Variant::PACKED_FLOAT64_ARRAY:
			{
				const PackedFloat64Array v = from;
				to.kind = ValueKind::Doubles;
				to.numbers.assign( v.ptr(), v.ptr() + v.size() );
				return Finite( to, why );
			}
			case Variant::PACKED_STRING_ARRAY:
			{
				to.kind = ValueKind::Texts;
				for ( const String& text : PackedStringArray( from ) )
				{
					to.texts.push_back( Utf8( text ) );
				}
				return true;
			}
			case Variant::PACKED_VECTOR2_ARRAY:
				to.kind = ValueKind::Vector2s;
				for ( const Vector2& v : PackedVector2Array( from ) )
				{
					to.floats.insert( to.floats.end(), { float( v.x ), float( v.y ) } );
				}
				return Finite( to, why );
			case Variant::PACKED_VECTOR3_ARRAY:
				to.kind = ValueKind::Vector3s;
				for ( const Vector3& v : PackedVector3Array( from ) )
				{
					to.floats.insert( to.floats.end(), { float( v.x ), float( v.y ), float( v.z ) } );
				}
				return Finite( to, why );
			case Variant::PACKED_COLOR_ARRAY:
				to.kind = ValueKind::Colors;
				for ( const Color& v : PackedColorArray( from ) )
				{
					to.floats.insert( to.floats.end(), { v.r, v.g, v.b, v.a } );
				}
				return Finite( to, why );
			case Variant::PACKED_VECTOR4_ARRAY:
				to.kind = ValueKind::Vector4s;
				for ( const Vector4& v : PackedVector4Array( from ) )
				{
					to.floats.insert( to.floats.end(), { float( v.x ), float( v.y ), float( v.z ), float( v.w ) } );
				}
				return Finite( to, why );
			case Variant::ARRAY:
			{
				const Array v = from;
				to.kind = ValueKind::List;
				for ( int64_t i = 0; i < v.size(); ++i )
				{
					to.values.emplace_back();
					if ( ValueOf( v[i], to.values.back(), node, property, why ) == false )
					{
						return false;
					}
				}
				return true;
			}
			case Variant::DICTIONARY:
			{
				const Dictionary v = from;
				const Array keys = v.keys();
				to.kind = ValueKind::Table;
				to.values.reserve( size_t( keys.size() ) * 2 );
				for ( int64_t i = 0; i < keys.size(); ++i )
				{
					to.values.emplace_back();
					if ( ValueOf( keys[i], to.values.back(), node, property, why ) == false )
					{
						return false;
					}
					to.values.emplace_back();
					if ( ValueOf( v[keys[i]], to.values.back(), node, property, why ) == false )
					{
						return false;
					}
				}
				return true;
			}
			case Variant::OBJECT:
				break;
			default:
				why = "something no file can hold";
				return false;
		}
		auto* resource = Object::cast_to<Resource>( from );
		if ( resource == nullptr )
		{
			to.kind = ValueKind::Nothing;
			why = Object::cast_to<Object>( from ) != nullptr ? String( "a node, not a resource" ) : String();
			return why.is_empty();
		}
		if ( resource->is_class( "Script" ) )
		{
			why = "a script";
			return false;
		}
		if ( IsPicture( resource ) )
		{
			uint16_t chunk = 0;
			if ( m_baker.TextureChunk( Ref<Texture2D>( Object::cast_to<Texture2D>( resource ) ), m_name, chunk, why ) == false )
			{
				return false;
			}
			to.kind = ValueKind::Chunk;
			to.whole = chunk;
			return true;
		}
		// What it holds comes before it, once however many hold it; one inside itself is not kept.
		const uint64_t id = resource->get_instance_id();
		auto found = m_resources.find( id );
		if ( found == m_resources.end() )
		{
			m_resources[id] = -1;
			package::SceneResource r;
			r.kind = Named( resource->get_class() );
			r.properties = PropertiesOf( resource, node, property, -1 );
			found = m_resources.find( id );
			found->second = int64_t( scene.resources.size() );
			scene.resources.push_back( std::move( r ) );
		}
		if ( found->second < 0 )
		{
			why = "a resource that holds itself";
			return false;
		}
		to.kind = ValueKind::Resource;
		to.whole = found->second;
		return true;
	}

	static bool Finite( const Value& v, String& why )
	{
		const bool finite = std::isfinite( v.number ) && std::all_of( v.floats.begin(), v.floats.end(), []( float f ) { return std::isfinite( f ); } ) &&
							std::all_of( v.numbers.begin(), v.numbers.end(), []( double d ) { return std::isfinite( d ); } );
		why = finite ? String() : String( "not a number" );
		return finite;
	}

	SceneBaker& m_baker;
	const std::string& m_name;
	LeftOut& m_left;
	std::map<String, uint16_t> m_names;
	std::map<uint64_t, int64_t> m_resources; // by instance id; -1: being written
};

bool SceneBaker::Bake( Node* root, const std::string& name, package::SceneUse use, LeftOut& left, String& why )
{
	SceneWriter writer( *this, name, left );
	writer.scene.use = use;
	// The scene's nodes (its own: not what a node makes under it as internal children), a parent
	// before its children, a node's children in their order.
	struct Walk
	{
		Node* node;
		uint32_t parent;
		int depth;
	};
	std::vector<Walk> order{ { root, package::kNoParent, 0 } };
	for ( size_t i = 0; i < order.size() && order.size() <= package::kMaxSceneNodes; ++i )
	{
		Node* node = order[i].node;
		const int depth = order[i].depth + 1;
		for ( int c = 0; c < node->get_child_count( false ); ++c )
		{
			order.push_back( { node->get_child( c, false ), uint32_t( i ), depth } );
		}
	}
	if ( order.size() > package::kMaxSceneNodes )
	{
		why = "more than " + String::num_int64( package::kMaxSceneNodes ) + " nodes";
		return false;
	}
	std::set<std::pair<uint32_t, std::string>> taken;
	for ( const Walk& w : order )
	{
		const String path = w.node == root ? String( "." ) : String( root->get_path_to( w.node ) );
		if ( w.node->get_script().get_type() != Variant::NIL )
		{
			left.Add( path, "script", "has a script: packages carry none" );
		}
		package::SceneNode n;
		n.kind = writer.Named( w.node->get_class() );
		n.base = w.node->is_class( "Node3D" )	 ? package::NodeBase::Node3D
				 : w.node->is_class( "Control" ) ? package::NodeBase::Control
				 : w.node->is_class( "Node2D" )	 ? package::NodeBase::Node2D
												 : package::NodeBase::Node;
		// (A node code made may have a name no file can: "@Label@2".)
		n.name = Utf8( w.node->get_name() );
		n.name = package::NodeNameFits( n.name ) ? n.name : Utf8( String( w.node->get_name() ).validate_node_name() );
		n.name = package::NodeNameFits( n.name ) ? n.name : std::string( "Node" );
		while ( taken.insert( { w.parent, n.name } ).second == false )
		{
			n.name += "2";
		}
		n.parent = w.parent;
		n.properties = writer.PropertiesOf( w.node, path, String(), w.depth );
		writer.scene.nodes.push_back( std::move( n ) );
	}
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Scene;
	chunk.name = name;
	chunk.bytes = package::EncodeScene( writer.scene );
	if ( chunk.bytes.size() > package::kMaxChunkBytes )
	{
		why = "larger than " + String::num_int64( int64_t( package::kMaxChunkBytes >> 20 ) ) + " MB";
		return false;
	}
	m_item.chunks.push_back( std::move( chunk ) );
	return true;
}

// --- The builder ------------------------------------------------------------------------------------

namespace
{

class SceneBuilder
{
public:
	SceneBuilder( const package::Package& item, size_t chunk, const package::Scene& scene, LeftOut* left )
		: m_item( item )
		, m_chunk( chunk )
		, m_scene( scene )
		, m_left( left )
	{
		for ( const std::string& name : scene.names )
		{
			m_names.push_back( FromUtf8( name ) );
		}
	}

	Node* Build()
	{
		for ( const package::SceneResource& r : m_scene.resources )
		{
			Made made;
			made.kind = m_names[r.kind];
			if ( const package::ApprovedKind* kind = KindOf( r.kind, "Resource" ) )
			{
				made.held = Kinds()->instantiate( made.kind );
				if ( auto* resource = Object::cast_to<Resource>( made.held ) )
				{
					SetAll( resource, *kind, r.properties, [&]( const String& property, const String& what ) { made.left.push_back( Its( property, what ) ); } );
					m_pixels -= PixelsOf( resource, *kind );
					if ( m_pixels < 0 )
					{
						made.held = Variant(); // (Godot makes them at the frame's end: these not)
						made.kind += String( " past the most pixels a scene may have made" );
					}
				}
			}
			m_resources.push_back( std::move( made ) );
		}
		static const char* const kBases[] = { "Node", "Node3D", "Control", "Node2D" };
		std::vector<Node*> nodes;
		std::vector<String> paths;
		for ( const package::SceneNode& n : m_scene.nodes )
		{
			const bool root = n.parent == package::kNoParent;
			const String name = FromUtf8( n.name );
			const String path = root ? String( "." ) : paths[n.parent] == String( "." ) ? name : paths[n.parent] + String( "/" ) + name;
			paths.push_back( path );
			const package::ApprovedKind* kind = KindOf( n.kind, "Node" );
			Node* node = kind != nullptr ? Object::cast_to<Node>( Kinds()->instantiate( m_names[n.kind] ) ) : nullptr;
			if ( node != nullptr )
			{
				SetAll( node, *kind, n.properties, [&]( const String& property, const String& what ) {
					if ( m_left != nullptr )
					{
						m_left->Add( path, property, Its( property, what ) );
					}
				} );
			}
			else
			{
				// An empty one in its place: what is under it stands where it did.
				const char* base = kBases[size_t( n.base )];
				node = Object::cast_to<Node>( Kinds()->instantiate( base ) );
				const package::ApprovedKind empty{ base, 0xFF };
				SetAll( node, empty, n.properties, []( const String&, const String& ) {} );
				if ( m_left != nullptr )
				{
					m_left->Add( path, "", "is a " + m_names[n.kind] + ", which this game does not show (an empty " + String( base ) + " is in its place)" );
				}
			}
			node->set_name( name );
			if ( root == false )
			{
				nodes[n.parent]->add_child( node );
			}
			nodes.push_back( node );
		}
		for ( size_t i = 1; i < nodes.size(); ++i )
		{
			nodes[i]->set_owner( nodes[0] );
		}
		return nodes[0];
	}

private:
	struct Made
	{
		String kind;
		Variant held; // NIL: not a kind the game builds
		std::vector<String> left;
	};

	// The approved kind of a name, for this scene's use; null: none, or no `base` (a resource where a
	// node is).
	const package::ApprovedKind* KindOf( uint16_t name, const char* base ) const
	{
		const package::ApprovedKind* kind = package::ApprovedKindNamed( m_scene.names[name] );
		return kind != nullptr && ( kind->where & package::UseBit( m_scene.use ) ) != 0 && Kinds()->is_parent_class( m_names[name], base ) &&
					   PlainOf( m_names[name] ).object != nullptr
				   ? kind
				   : nullptr;
	}

	// How many pixels Godot makes of a resource.
	static int64_t PixelsOf( Object* object, const package::ApprovedKind& kind )
	{
		int64_t pixels = kind.pixels[0] != 0 ? 1 : 0;
		for ( const String& side : String( kind.pixels ).split( " ", false ) )
		{
			pixels *= std::max<int64_t>( object->get( side ), 1 );
		}
		return pixels;
	}

	static String Its( const String& property, const String& what )
	{
		return "its " + property + ( what.begins_with( ":" ) ? String() : String( " " ) ) + what;
	}

	// Sets what may be set of `properties`; `said` gets each other one and why.
	template <typename Said>
	void SetAll( Object* object, const package::ApprovedKind& kind, const std::vector<package::Property>& properties, const Said& said )
	{
		const KnownProperties& plain = PlainOf( object->get_class() ).known;
		KnownProperties grown; // (some come once another is set: a list's entries after its count)
		bool stale = true;
		for ( const package::Property& p : properties )
		{
			const String& name = m_names[p.name];
			if ( Never( name ) )
			{
				continue;
			}
			const Known* known = nullptr;
			if ( auto found = plain.find( name ); found != plain.end() )
			{
				known = found->second.stored ? &found->second : nullptr;
			}
			else
			{
				if ( stale && m_looks > 0 )
				{
					m_looks -= 1;
					stale = false;
					grown = PropertiesOf( object );
				}
				// (These are listed as stored only once they are not as they come: an entry's size.)
				auto later = grown.find( name );
				known = later != grown.end() && ( later->second.stored || later->second.edited ) ? &later->second : nullptr;
			}
			Variant value;
			String why;
			if ( known == nullptr )
			{
				said( name, "(no property of its kind here)" );
				continue;
			}
			if ( Fits( *known, kind, m_scene.names[p.name], p.value, value, why ) == false )
			{
				said( name, why );
				continue;
			}
			if ( why.is_empty() == false )
			{
				said( name, why ); // (set, but not all of it)
			}
			object->set( name, value );
			stale = true;
		}
	}

	// A value as the property takes it: of its type, within its limits. False, and why, when it does not;
	// true with a why when something of it was left out.
	bool Fits( const Known& k, const package::ApprovedKind& kind, const std::string& name, const Value& v, Variant& out, String& why )
	{
		const bool ours = std::string( kind.name ).rfind( "Cb", 0 ) == 0;
		switch ( v.kind )
		{
			case ValueKind::Bool:
				out = v.whole != 0;
				break;
			case ValueKind::Int:
			{
				out = v.whole;
				if ( k.type != Variant::INT )
				{
					break;
				}
				if ( k.hint == PROPERTY_HINT_ENUM )
				{
					why = IsChoice( k.hintText, v.whole ) ? String() : "(" + String::num_int64( v.whole ) + ", none of its choices)";
					return why.is_empty();
				}
				if ( k.hint == PROPERTY_HINT_FLAGS || ( k.hint >= PROPERTY_HINT_LAYERS_2D_RENDER && k.hint <= PROPERTY_HINT_LAYERS_3D_NAVIGATION ) ||
					 k.hint == PROPERTY_HINT_LAYERS_AVOIDANCE )
				{
					out = v.whole & 0xFFFFFFFFll;
					break;
				}
				double lo, hi;
				LimitsOf( k, kind, name, true, lo, hi );
				const int64_t kept = std::clamp( v.whole, int64_t( lo ), int64_t( hi ) );
				why = kept != v.whole ? "(" + String::num_int64( v.whole ) + " made " + String::num_int64( kept ) + ", the most it may be)" : String();
				out = kept;
				break;
			}
			case ValueKind::Float:
			{
				double lo, hi;
				LimitsOf( k, kind, name, false, lo, hi );
				const double kept = std::clamp( v.number, lo, hi );
				why = Near( kept, v.number ) == false ? "(" + String::num( v.number ) + " made " + String::num( kept ) + ", the most it may be)" : String();
				out = Near( kept, v.number ) ? v.number : kept;
				break;
			}
			case ValueKind::Text:
			case ValueKind::Name:
				if ( v.text.size() > kMostText )
				{
					why = "(a text of more than " + String::num_int64( int64_t( kMostText ) ) + " bytes)";
					return false;
				}
				out = PlainVariant( v );
				if ( ours && v.text.rfind( "res://", 0 ) == 0 )
				{
					// (A node of ours names a file of its package: where the game has it.)
					out = cooked_looks::PathIn( m_item, FromUtf8( m_item.chunks[m_chunk].name ), FromUtf8( v.text ) );
				}
				if ( k.type == Variant::STRING_NAME || k.type == Variant::STRING )
				{
					out = k.type == Variant::STRING ? Variant( String( out ) ) : Variant( StringName( String( out ) ) );
				}
				break;
			case ValueKind::Nothing:
				out = Variant();
				why = k.type == Variant::OBJECT ? String() : String( "(nothing, where it takes something)" );
				return why.is_empty();
			case ValueKind::Resource:
			{
				const Made& made = m_resources[size_t( v.whole )];
				if ( Object::cast_to<Object>( made.held ) == nullptr )
				{
					why = "is a " + made.kind + ", which this game does not show";
					return false;
				}
				out = made.held;
				if ( Takes( k, made.kind ) == false )
				{
					why = "(it takes no " + made.kind + ")";
					return false;
				}
				for ( const String& left : made.left )
				{
					why += ( why.is_empty() ? String( ": " ) : String( "; " ) ) + left;
				}
				return true;
			}
			case ValueKind::Chunk:
			{
				const auto* texture = std::get_if<package::Texture>( &m_item.chunks[size_t( v.whole )].read );
				if ( texture == nullptr || Takes( k, "ImageTexture" ) == false )
				{
					why = "(it takes no picture)";
					return false;
				}
				auto [at, fresh] = m_pictures.emplace( v.whole, Ref<ImageTexture>() );
				if ( fresh )
				{
					at->second = PictureOf( *texture );
				}
				out = at->second;
				why = at->second.is_valid() ? String() : String( "(a picture Godot does not take)" );
				return why.is_empty();
			}
			default:
				if ( package::IsArray( v.kind ) && ( package::Lists( kind.arrays, name ) == false || v.kind == ValueKind::List || v.kind == ValueKind::Table ) )
				{
					why = "(a list this game does not read)";
					return false;
				}
				if ( std::any_of( v.texts.begin(), v.texts.end(), []( const std::string& text ) { return text.size() > kMostText; } ) )
				{
					why = "(a text of more than " + String::num_int64( int64_t( kMostText ) ) + " bytes)";
					return false;
				}
				if ( ElementsOf( v ) > kMostElements )
				{
					why = "(a list of more than " + String::num_int64( int64_t( kMostElements ) ) + ")";
					return false;
				}
				out = PlainVariant( Bounded( v ) );
				break;
		}
		if ( out.get_type() != k.type )
		{
			why = "(of another type than it takes)";
			return false;
		}
		return true;
	}

	// Vectors and the like: every part a number Godot can work with.
	static Value Bounded( const Value& v )
	{
		Value out = v;
		const float most = v.kind == ValueKind::Color || v.kind == ValueKind::Colors ? 1e4f : float( kMostNumber );
		for ( float& f : out.floats )
		{
			f = std::clamp( f, -most, most );
		}
		for ( int64_t& w : out.wholes )
		{
			w = std::clamp<int64_t>( w, -kMostWhole, kMostWhole );
		}
		return out;
	}

	// Whether a property takes a resource of a kind: its hint's list ("StyleBox", "Texture2D,-AtlasTexture"), or its class.
	static bool Takes( const Known& k, const String& kind )
	{
		if ( k.type != Variant::OBJECT )
		{
			return false;
		}
		bool takes = false;
		for ( const String& part : ( k.hint == PROPERTY_HINT_RESOURCE_TYPE ? k.hintText : k.kind ).split( ",", false ) )
		{
			const String want = part.strip_edges();
			if ( want.begins_with( "-" ) )
			{
				if ( Kinds()->is_parent_class( kind, want.substr( 1 ) ) )
				{
					return false;
				}
				continue;
			}
			takes = takes || Kinds()->is_parent_class( kind, want );
		}
		return takes;
	}

	const package::Package& m_item;
	size_t m_chunk;
	const package::Scene& m_scene;
	LeftOut* m_left;
	std::vector<String> m_names;
	std::vector<Made> m_resources;
	std::map<int64_t, Ref<ImageTexture>> m_pictures;
	int64_t m_pixels = package::kMostMadePixels; // that Godot may still make
	int m_looks = 2000; // how often an object's list may still be asked for again (a scene made to ask forever)
};

} // namespace

Node* BuildBaked( const package::Package& item, size_t chunk, LeftOut* left )
{
	const package::Scene* scene = chunk < item.chunks.size() ? std::get_if<package::Scene>( &item.chunks[chunk].read ) : nullptr;
	return scene != nullptr ? SceneBuilder( item, chunk, *scene, left ).Build() : nullptr;
}

PackedStringArray CompareBaked( Node* scene, Node* built, const LeftOut& left )
{
	PackedStringArray out;
	std::function<void( Node*, Node* )> compare = [&]( Node* a, Node* b ) {
		const String path = a == scene ? String( "." ) : String( scene->get_path_to( a ) );
		const bool skipped = left.where.count( { path, String() } ) != 0;
		if ( ( skipped == false && a->get_class() != b->get_class() ) || ( a->get_name() != b->get_name() && package::NodeNameFits( Utf8( a->get_name() ) ) ) )
		{
			out.push_back( path + String( ": " ) + a->get_class() + String( " " ) + a->get_name() + String( " built as " ) + b->get_class() + String( " " ) +
						   b->get_name() );
			return;
		}
		if ( skipped == false )
		{
			std::map<String, std::pair<Variant, Variant>> values;
			for ( const auto& [name, value] : StoredOf( a ) )
			{
				values[name] = { value, b->get( name ) };
			}
			for ( const auto& [name, value] : StoredOf( b ) )
			{
				values.emplace( name, std::make_pair( a->get( name ), value ) );
			}
			for ( const auto& [name, pair] : values )
			{
				if ( left.where.count( { path, name } ) == 0 && Same( pair.first, pair.second ) == false )
				{
					out.push_back( path + String( ": " ) + name + String( " is " ) + String( pair.first ) + String( ", built " ) + String( pair.second ) );
				}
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

void ClearSceneDefaults()
{
	for ( auto& [kind, plain] : Plains() )
	{
		if ( auto* node = Object::cast_to<Node>( plain.object ) )
		{
			memdelete( node );
		}
	}
	Plains().clear();
}

} // namespace cb::gd
