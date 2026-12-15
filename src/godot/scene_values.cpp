#include "scene_values.h"

#include "scene_bake.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <cmath>
#include <set>

using namespace godot;

namespace cb::gd::scenes
{

using package::Value;
using package::ValueKind;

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

bool Never( const String& name )
{
	static const std::set<String> names = { "script",		 "owner",		  "multiplayer",		  "resource_path",				"resource_name",
											"resource_scene_unique_id", "editor_description", "process_thread_group", "process_thread_group_order", "process_thread_messages",
											"movie_quit_on_finish" };
	return names.count( name ) != 0 || name.begins_with( "metadata/" );
}

KnownProperties PropertiesOf( Object* object )
{
	KnownProperties out;
	const std::string its = Utf8( object->get_class() );
	const TypedArray<Dictionary> list = object->get_property_list();
	for ( int64_t i = 0; i < list.size(); ++i )
	{
		const Dictionary p = list[i];
		const String name = p.get( "name", "" );
		const int64_t usage = p.get( "usage", 0 );
		// (One that is not its look is nobody's to set: not a package's, a sheet's or an animation's.)
		if ( Never( name ) || ( usage & ( PROPERTY_USAGE_GROUP | PROPERTY_USAGE_CATEGORY | PROPERTY_USAGE_SUBGROUP ) ) != 0 || package::Dropped( its, Utf8( name ) ) )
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

namespace
{
std::map<String, Plain>& Plains()
{
	static std::map<String, Plain> made;
	return made;
}
} // namespace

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

const Known* KnownOf( Object* object, const String& name, KnownProperties& grown, bool& stale, int& looks, bool entry )
{
	if ( Never( name ) )
	{
		return nullptr;
	}
	const KnownProperties& plain = PlainOf( object->get_class() ).known;
	if ( auto found = plain.find( name ); found != plain.end() && ( found->second.stored || found->second.edited ) )
	{
		return &found->second;
	}
	// (Some come once another is set: a list's entries after its count, a box's size once particles come
	// from one. An entry is listed as stored only once it is not as it comes.)
	auto later = grown.find( name );
	if ( later == grown.end() && stale && looks > 0 )
	{
		looks -= 1;
		stale = false;
		grown = PropertiesOf( object );
		later = grown.find( name );
	}
	return later != grown.end() && ( later->second.stored || later->second.edited || entry ) ? &later->second : nullptr;
}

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

// --- Limits -----------------------------------------------------------------------------------------

namespace
{
constexpr double kMostNumber = 1e9;		// a number Godot gives no limit
constexpr int64_t kMostWhole = 65536;	// a whole one (a count, as a rule)
} // namespace

// The limits Godot gives a property's number ("0,100,1,or_greater"), or ours where it gives none.
void LimitsOf( const Known& k, const package::ApprovedKind* kind, const std::string& name, bool whole, double& lo, double& hi )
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
	if ( const double ours = kind != nullptr ? package::MostOf( *kind, name ) : 0.0; ours > 0.0 )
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

bool IsMask( const Known& k )
{
	return k.hint == PROPERTY_HINT_FLAGS || ( k.hint >= PROPERTY_HINT_LAYERS_2D_RENDER && k.hint <= PROPERTY_HINT_LAYERS_3D_NAVIGATION ) ||
		   k.hint == PROPERTY_HINT_LAYERS_AVOIDANCE;
}

bool Takes( const Known& k, const String& kind )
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

// --- Values -----------------------------------------------------------------------------------------

namespace
{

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

} // namespace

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
		case ValueKind::Transform3Ds:
			return PackedOf<TypedArray<Transform3D>>( f, 12, []( const float* p ) {
				return Transform3D( Basis( p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8] ), Vector3( p[9], p[10], p[11] ) );
			} );
		default:
			return Variant();
	}
}

size_t ElementsOf( const Value& v )
{
	const size_t each = std::max<size_t>( package::FloatsEach( v.kind ), 1 );
	return std::max( { v.floats.size() / each, v.wholes.size(), v.numbers.size(), v.bytes.size(), v.texts.size(), v.values.size() } );
}

// --- Pictures ---------------------------------------------------------------------------------------

namespace
{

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

} // namespace

bool IsPicture( Object* object )
{
	const String kind = object != nullptr ? object->get_class() : String();
	return kind == String( "CompressedTexture2D" ) || kind == String( "ImageTexture" ) || kind == String( "PortableCompressedTexture2D" );
}

Ref<Image> ImageOf( const package::Texture& t )
{
	Image::Format format = t.format == package::TextureFormat::Heights || t.format == package::TextureFormat::Bits ? Image::FORMAT_RF : Image::FORMAT_MAX;
	for ( const PictureFormat& f : kPictureFormats )
	{
		format = f.ours == t.format ? f.godot : format;
	}
	if ( format == Image::FORMAT_MAX )
	{
		return Ref<Image>();
	}
	PackedByteArray bytes;
	bytes.resize( int64_t( t.pixels.size() ) );
	std::copy( t.pixels.begin(), t.pixels.end(), bytes.ptrw() );
	const Ref<Image> image = Image::create_from_data( t.width, t.height, t.mipmaps, format, bytes );
	return image.is_valid() && image->is_empty() == false ? image : Ref<Image>();
}

Ref<ImageTexture> PictureOf( const package::Texture& t )
{
	const Ref<Image> image = t.format == package::TextureFormat::Heights || t.format == package::TextureFormat::Bits ? Ref<Image>() : ImageOf( t );
	return image.is_valid() ? ImageTexture::create_from_image( image ) : Ref<ImageTexture>();
}

bool ImageFrom( const Ref<Image>& image, package::TextureFormat format, package::Texture& out, String& why )
{
	out = package::Texture{};
	Ref<Image> kept = image;
	const bool numbers = format == package::TextureFormat::Heights || format == package::TextureFormat::Bits;
	if ( numbers && kept->get_format() != Image::FORMAT_RF )
	{
		kept = kept->duplicate();
		kept->convert( Image::FORMAT_RF );
	}
	if ( numbers && kept->has_mipmaps() )
	{
		kept = kept == image ? Ref<Image>( kept->duplicate() ) : kept;
		kept->clear_mipmaps();
	}
	for ( const PictureFormat& f : kPictureFormats )
	{
		out.format = f.godot == kept->get_format() ? f.ours : out.format;
	}
	out.format = numbers ? format : out.format;
	const PackedByteArray bytes = kept->get_data();
	if ( kept->is_empty() || kept->get_width() > int64_t( package::kMaxTextureSide ) || kept->get_height() > int64_t( package::kMaxTextureSide ) ||
		 package::TextureBytes( out.format, uint32_t( kept->get_width() ), uint32_t( kept->get_height() ), kept->has_mipmaps() ) != uint64_t( bytes.size() ) )
	{
		why = "an image of " + String::num_int64( kept->get_width() ) + " x " + String::num_int64( kept->get_height() ) + " a package does not take";
		return false;
	}
	out.width = uint16_t( kept->get_width() );
	out.height = uint16_t( kept->get_height() );
	out.mipmaps = kept->has_mipmaps();
	out.pixels.assign( bytes.ptr(), bytes.ptr() + bytes.size() );
	return true;
}

bool PictureFrom( Ref<Image> image, package::Texture& out, String& why )
{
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
	out = package::Texture{};
	out.width = uint16_t( std::min( image->get_width(), 65535 ) );
	out.height = uint16_t( std::min( image->get_height(), 65535 ) );
	out.mipmaps = image->has_mipmaps();
	if ( format == nullptr || image->get_width() > int64_t( package::kMaxTextureSide ) || image->get_height() > int64_t( package::kMaxTextureSide ) ||
		 uint64_t( bytes.size() ) > package::kMaxChunkBytes ||
		 package::TextureBytes( format->ours, out.width, out.height, out.mipmaps ) != uint64_t( bytes.size() ) )
	{
		why = "a picture of " + String::num_int64( image->get_width() ) + " x " + String::num_int64( image->get_height() ) +
			  " (a package's are at most " + String::num_int64( package::kMaxTextureSide ) + " a side and " +
			  String::num_int64( int64_t( package::kMaxChunkBytes >> 20 ) ) + " MB: set its Size Limit in Godot's Import dock)";
		return false;
	}
	out.format = format->ours;
	out.pixels.assign( bytes.ptr(), bytes.ptr() + bytes.size() );
	return true;
}

// --- Meshes -----------------------------------------------------------------------------------------

bool MeshFrom( const Ref<Mesh>& mesh, package::Mesh& out, PackedStringArray& left, String& why )
{
	out = package::Mesh{};
	RenderingServer* rs = RenderingServer::get_singleton();
	const int32_t surfaces = mesh->get_surface_count();
	if ( surfaces == 0 || surfaces > int32_t( package::kMaxSurfaces ) )
	{
		why = "a mesh of " + String::num_int64( surfaces ) + " surfaces (1 to " + String::num_int64( package::kMaxSurfaces ) + ")";
		return false;
	}
	for ( int32_t s = 0; s < surfaces; ++s )
	{
		const Dictionary surface = rs->mesh_get_surface( mesh->get_rid(), s );
		if ( int64_t( surface.get( "primitive", int64_t( Mesh::PRIMITIVE_TRIANGLES ) ) ) != int64_t( Mesh::PRIMITIVE_TRIANGLES ) )
		{
			why = "a mesh that is not of triangles";
			return false;
		}
		const Array arrays = mesh->surface_get_arrays( s );
		const PackedVector3Array positions = arrays[Mesh::ARRAY_VERTEX];
		const int64_t n = positions.size();
		if ( n == 0 || n > int64_t( package::kMaxSurfaceVertices ) )
		{
			why = "a mesh's surface of " + String::num_int64( n ) + " vertices (at most " + String::num_int64( package::kMaxSurfaceVertices ) + ")";
			return false;
		}
		package::Surface made;
		made.vertexCount = uint32_t( n );
		float lo[3] = { INFINITY, INFINITY, INFINITY }, hi[3] = { -INFINITY, -INFINITY, -INFINITY };
		for ( const Vector3& p : positions )
		{
			const float at[3] = { float( p.x ), float( p.y ), float( p.z ) };
			for ( int k = 0; k < 3; ++k )
			{
				made.positions.push_back( at[k] );
				lo[k] = std::min( lo[k], at[k] );
				hi[k] = std::max( hi[k], at[k] );
			}
		}
		made.aabb = { lo[0], lo[1], lo[2], hi[0], hi[1], hi[2] };
		if ( arrays[Mesh::ARRAY_NORMAL].get_type() == Variant::PACKED_VECTOR3_ARRAY )
		{
			const PackedVector3Array normals = arrays[Mesh::ARRAY_NORMAL];
			if ( normals.size() == n )
			{
				made.format |= package::kHasNormals;
				for ( const Vector3& v : normals )
				{
					made.normals.insert( made.normals.end(), { float( v.x ), float( v.y ), float( v.z ) } );
				}
			}
		}
		if ( arrays[Mesh::ARRAY_TANGENT].get_type() == Variant::PACKED_FLOAT32_ARRAY )
		{
			const PackedFloat32Array tangents = arrays[Mesh::ARRAY_TANGENT];
			if ( tangents.size() == 4 * n )
			{
				made.format |= package::kHasTangents;
				made.tangents.assign( tangents.ptr(), tangents.ptr() + tangents.size() );
			}
		}
		for ( int which : { int( Mesh::ARRAY_TEX_UV ), int( Mesh::ARRAY_TEX_UV2 ) } )
		{
			if ( arrays[which].get_type() != Variant::PACKED_VECTOR2_ARRAY )
			{
				continue;
			}
			const PackedVector2Array uv = arrays[which];
			if ( uv.size() == n )
			{
				std::vector<float>& to = which == Mesh::ARRAY_TEX_UV ? made.uv : made.uv2;
				made.format |= which == Mesh::ARRAY_TEX_UV ? package::kHasUv : package::kHasUv2;
				for ( const Vector2& v : uv )
				{
					to.insert( to.end(), { float( v.x ), float( v.y ) } );
				}
			}
		}
		if ( arrays[Mesh::ARRAY_COLOR].get_type() == Variant::PACKED_COLOR_ARRAY )
		{
			const PackedColorArray colors = arrays[Mesh::ARRAY_COLOR];
			if ( colors.size() == n )
			{
				made.format |= package::kHasColors;
				for ( const Color& c : colors )
				{
					made.colors.insert( made.colors.end(), { float( c.r ), float( c.g ), float( c.b ), float( c.a ) } );
				}
			}
		}
		const PackedInt32Array bones = arrays[Mesh::ARRAY_BONES].get_type() == Variant::PACKED_INT32_ARRAY ? PackedInt32Array( arrays[Mesh::ARRAY_BONES] ) : PackedInt32Array();
		const PackedFloat32Array weights =
			arrays[Mesh::ARRAY_WEIGHTS].get_type() == Variant::PACKED_FLOAT32_ARRAY ? PackedFloat32Array( arrays[Mesh::ARRAY_WEIGHTS] ) : PackedFloat32Array();
		if ( bones.size() > 0 && ( bones.size() != 4 * n || weights.size() != 4 * n ) )
		{
			left.push_back( "8 bone weights a vertex (4 are kept)" );
		}
		if ( bones.size() == 4 * n && weights.size() == 4 * n )
		{
			made.format |= package::kHasSkin;
			for ( int32_t b : bones )
			{
				const int32_t bone = std::clamp( b, 0, int32_t( package::kMaxBones ) - 1 );
				made.bones.push_back( uint16_t( bone ) );
				out.boneCount = std::max( out.boneCount, uint16_t( bone + 1 ) );
			}
			made.weights.assign( weights.ptr(), weights.ptr() + weights.size() );
		}
		for ( int custom : { int( Mesh::ARRAY_CUSTOM0 ), int( Mesh::ARRAY_CUSTOM1 ), int( Mesh::ARRAY_CUSTOM2 ), int( Mesh::ARRAY_CUSTOM3 ) } )
		{
			if ( arrays[custom].get_type() != Variant::NIL )
			{
				left.push_back( "its custom arrays" );
				break;
			}
		}
		if ( arrays[Mesh::ARRAY_INDEX].get_type() == Variant::PACKED_INT32_ARRAY )
		{
			for ( int32_t i : PackedInt32Array( arrays[Mesh::ARRAY_INDEX] ) )
			{
				made.indices.push_back( uint32_t( i ) );
			}
		}
		if ( made.indices.empty() && n % 3 != 0 )
		{
			why = "a mesh whose vertices are not triangles";
			return false;
		}
		out.surfaces.push_back( std::move( made ) );
	}
	if ( mesh->surface_get_blend_shape_arrays( 0 ).size() > 0 )
	{
		left.push_back( "its blend shapes" );
	}
	return true;
}

void AddSurfaces( const package::Mesh& mesh, ArrayMesh* out )
{
	for ( const package::Surface& s : mesh.surfaces )
	{
		Array arrays;
		arrays.resize( Mesh::ARRAY_MAX );
		const int64_t n = s.vertexCount;
		PackedVector3Array positions;
		positions.resize( n );
		for ( int64_t v = 0; v < n; ++v )
		{
			positions.set( v, Vector3( s.positions[size_t( 3 * v )], s.positions[size_t( 3 * v + 1 )], s.positions[size_t( 3 * v + 2 )] ) );
		}
		arrays[Mesh::ARRAY_VERTEX] = positions;
		if ( s.format & package::kHasNormals )
		{
			PackedVector3Array normals;
			normals.resize( n );
			for ( int64_t v = 0; v < n; ++v )
			{
				normals.set( v, Vector3( s.normals[size_t( 3 * v )], s.normals[size_t( 3 * v + 1 )], s.normals[size_t( 3 * v + 2 )] ) );
			}
			arrays[Mesh::ARRAY_NORMAL] = normals;
		}
		if ( s.format & package::kHasTangents )
		{
			PackedFloat32Array tangents;
			tangents.resize( int64_t( s.tangents.size() ) );
			std::copy( s.tangents.begin(), s.tangents.end(), tangents.ptrw() );
			arrays[Mesh::ARRAY_TANGENT] = tangents;
		}
		for ( int which : { int( Mesh::ARRAY_TEX_UV ), int( Mesh::ARRAY_TEX_UV2 ) } )
		{
			const std::vector<float>& from = which == Mesh::ARRAY_TEX_UV ? s.uv : s.uv2;
			if ( s.format & ( which == Mesh::ARRAY_TEX_UV ? package::kHasUv : package::kHasUv2 ) )
			{
				PackedVector2Array uv;
				uv.resize( n );
				for ( int64_t v = 0; v < n; ++v )
				{
					uv.set( v, Vector2( from[size_t( 2 * v )], from[size_t( 2 * v + 1 )] ) );
				}
				arrays[which] = uv;
			}
		}
		if ( s.format & package::kHasColors )
		{
			PackedColorArray colors;
			colors.resize( n );
			for ( int64_t v = 0; v < n; ++v )
			{
				colors.set( v, Color( s.colors[size_t( 4 * v )], s.colors[size_t( 4 * v + 1 )], s.colors[size_t( 4 * v + 2 )], s.colors[size_t( 4 * v + 3 )] ) );
			}
			arrays[Mesh::ARRAY_COLOR] = colors;
		}
		if ( s.format & package::kHasSkin )
		{
			PackedInt32Array bones;
			bones.resize( int64_t( s.bones.size() ) );
			for ( size_t i = 0; i < s.bones.size(); ++i )
			{
				bones.set( int64_t( i ), int32_t( s.bones[i] ) );
			}
			PackedFloat32Array weights;
			weights.resize( int64_t( s.weights.size() ) );
			std::copy( s.weights.begin(), s.weights.end(), weights.ptrw() );
			arrays[Mesh::ARRAY_BONES] = bones;
			arrays[Mesh::ARRAY_WEIGHTS] = weights;
		}
		if ( s.indices.empty() == false )
		{
			PackedInt32Array indices;
			indices.resize( int64_t( s.indices.size() ) );
			for ( size_t i = 0; i < s.indices.size(); ++i )
			{
				indices.set( int64_t( i ), int32_t( s.indices[i] ) );
			}
			arrays[Mesh::ARRAY_INDEX] = indices;
		}
		out->add_surface_from_arrays( Mesh::PRIMITIVE_TRIANGLES, arrays );
	}
}

// --- Alike ------------------------------------------------------------------------------------------

namespace
{

// How far apart the farthest two of an array's entries are; another length: without end.
template <typename A>
float MostApart( const A& a, const A& b )
{
	float most = a.size() == b.size() ? 0.0f : INFINITY;
	for ( int64_t i = 0; i < std::min( a.size(), b.size() ); ++i )
	{
		if constexpr ( std::is_same_v<A, PackedVector3Array> || std::is_same_v<A, PackedVector2Array> )
		{
			most = std::max( most, float( ( a[i] - b[i] ).length() ) );
		}
		else if constexpr ( std::is_same_v<A, PackedColorArray> )
		{
			const Color x = a[i], y = b[i];
			most = std::max( { most, std::fabs( float( x.r - y.r ) ), std::fabs( float( x.g - y.g ) ), std::fabs( float( x.b - y.b ) ), std::fabs( float( x.a - y.a ) ) } );
		}
		else
		{
			most = std::max( most, std::fabs( float( a[i] ) - float( b[i] ) ) );
		}
	}
	return most;
}

// Two meshes' arrays (normals and tangents as finely as Godot packs them), and their materials.
bool SameMesh( const Mesh* a, const Mesh* b, String* why )
{
	auto say = [&]( const String& what ) {
		if ( why != nullptr )
		{
			*why = what;
		}
		return false;
	};
	if ( a->get_surface_count() != b->get_surface_count() )
	{
		return say( String::num_int64( b->get_surface_count() ) + " surfaces, not " + String::num_int64( a->get_surface_count() ) );
	}
	for ( int32_t s = 0; s < a->get_surface_count(); ++s )
	{
		const String which = "surface " + String::num_int64( s ) + ": its ";
		const Array p = a->surface_get_arrays( s ), q = b->surface_get_arrays( s );
		struct Check
		{
			int index;
			const char* what;
			float tolerance;
		};
		for ( const Check& check : { Check{ Mesh::ARRAY_VERTEX, "positions", 1e-5f }, Check{ Mesh::ARRAY_NORMAL, "normals", 2e-3f },
									 Check{ Mesh::ARRAY_TANGENT, "tangents", 2e-3f }, Check{ Mesh::ARRAY_TEX_UV, "uvs", 1e-5f },
									 Check{ Mesh::ARRAY_TEX_UV2, "second uvs", 1e-5f }, Check{ Mesh::ARRAY_COLOR, "colours", 1e-5f },
									 Check{ Mesh::ARRAY_BONES, "bones", 0.0f }, Check{ Mesh::ARRAY_WEIGHTS, "weights", 1e-4f },
									 Check{ Mesh::ARRAY_INDEX, "indices", 0.0f } } )
		{
			const Variant x = p[check.index], y = q[check.index];
			if ( x.get_type() != y.get_type() )
			{
				return say( which + String( check.what ) + String( " are in one and not the other" ) );
			}
			float apart = 0.0f;
			switch ( x.get_type() )
			{
				case Variant::PACKED_VECTOR3_ARRAY:
					apart = MostApart( PackedVector3Array( x ), PackedVector3Array( y ) );
					break;
				case Variant::PACKED_VECTOR2_ARRAY:
					apart = MostApart( PackedVector2Array( x ), PackedVector2Array( y ) );
					break;
				case Variant::PACKED_COLOR_ARRAY:
					apart = MostApart( PackedColorArray( x ), PackedColorArray( y ) );
					break;
				case Variant::PACKED_FLOAT32_ARRAY:
					apart = MostApart( PackedFloat32Array( x ), PackedFloat32Array( y ) );
					break;
				case Variant::PACKED_INT32_ARRAY:
					apart = MostApart( PackedInt32Array( x ), PackedInt32Array( y ) );
					break;
				default:
					break;
			}
			if ( apart > check.tolerance )
			{
				return say( which + String( check.what ) + String( " differ (by " ) + String::num( apart, 6 ) + String( ")" ) );
			}
		}
		if ( Same( a->surface_get_material( s ), b->surface_get_material( s ) ) == false )
		{
			return say( which + String( "material" ) );
		}
	}
	return true;
}

bool SameResource( Object* a, Object* b, String* why )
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
	if ( b->get_class() == String( "ArrayMesh" ) && Object::cast_to<Mesh>( a ) != nullptr )
	{
		return SameMesh( Object::cast_to<Mesh>( a ), Object::cast_to<Mesh>( b ), why );
	}
	if ( a->get_class() != b->get_class() )
	{
		return false;
	}
	if ( a->get_class() == String( "PackedScene" ) )
	{
		return true; // (one made of the nodes a package had of the other: their names are not their files')
	}
	const std::string kind = Utf8( a->get_class() );
	for ( const auto& [name, value] : StoredOf( a ) )
	{
		// (A shader's "_name" is its maker's code's to set, not the scene's: a terrain's sea has where the camera is.)
		if ( package::Dropped( kind, Utf8( name ) ) == false && name.begins_with( "shader_parameter/_" ) == false && Same( value, b->get( name ) ) == false )
		{
			if ( why != nullptr )
			{
				*why = name;
			}
			return false;
		}
	}
	return true;
}

} // namespace

bool Near( double a, double b )
{
	return a == b || std::fabs( a - b ) <= 1e-5 * std::max( 1.0, std::max( std::fabs( a ), std::fabs( b ) ) );
}

bool Same( const Variant& a, const Variant& b, String* why )
{
	const Variant::Type ta = a.get_type(), tb = b.get_type();
	if ( ta == Variant::OBJECT || tb == Variant::OBJECT )
	{
		return SameResource( Object::cast_to<Object>( a ), Object::cast_to<Object>( b ), why );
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
		case Variant::ARRAY:
		{
			const Array x = a, y = b;
			bool same = x.size() == y.size();
			for ( int64_t i = 0; same && i < x.size(); ++i )
			{
				same = Same( x[i], y[i], why );
			}
			return same;
		}
		case Variant::DICTIONARY:
		{
			const Dictionary x = a, y = b;
			const Array keys = x.keys();
			bool same = x.size() == y.size();
			for ( int64_t i = 0; same && i < keys.size(); ++i )
			{
				same = y.has( keys[i] ) && Same( x[keys[i]], y[keys[i]], why );
			}
			return same;
		}
		default:
			return a == b;
	}
}

} // namespace cb::gd::scenes

namespace cb::gd
{

void ClearSceneDefaults()
{
	for ( auto& [kind, plain] : scenes::Plains() )
	{
		if ( auto* node = Object::cast_to<Node>( plain.object ) )
		{
			memdelete( node );
		}
	}
	scenes::Plains().clear();
}

} // namespace cb::gd
