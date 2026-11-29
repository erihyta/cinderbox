#include "item_format.h"
#include "sha256.h"

#include "ozz/animation/runtime/animation.h"
#include "ozz/animation/runtime/skeleton.h"
#include "ozz/base/io/archive.h"
#include "ozz/base/io/stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace cb::item
{

namespace
{

// --- Bytes ----------------------------------------------------------------------------------------

// Reads little-endian values from a span; past its end it reads nothing, says so (ok false), and
// gives zeros: a caller checks ok once, after a group of reads.
class Bytes
{
public:
	Bytes( const uint8_t* data, size_t size )
		: m_data( data )
		, m_size( size )
	{
	}
	bool ok() const
	{
		return m_ok;
	}
	size_t left() const
	{
		return m_size - m_at;
	}
	size_t at() const
	{
		return m_at;
	}
	bool Take( void* out, size_t n )
	{
		if ( m_ok == false || n > left() )
		{
			m_ok = false;
			std::memset( out, 0, n );
			return false;
		}
		std::memcpy( out, m_data + m_at, n );
		m_at += n;
		return true;
	}
	const uint8_t* Skip( size_t n )
	{
		if ( m_ok == false || n > left() )
		{
			m_ok = false;
			return nullptr;
		}
		const uint8_t* p = m_data + m_at;
		m_at += n;
		return p;
	}
	uint8_t U8()
	{
		uint8_t v = 0;
		Take( &v, 1 );
		return v;
	}
	uint16_t U16()
	{
		uint8_t b[2];
		Take( b, 2 );
		return uint16_t( b[0] | ( b[1] << 8 ) );
	}
	int16_t I16()
	{
		return int16_t( U16() );
	}
	uint32_t U32()
	{
		uint8_t b[4];
		Take( b, 4 );
		return uint32_t( b[0] ) | uint32_t( b[1] ) << 8 | uint32_t( b[2] ) << 16 | uint32_t( b[3] ) << 24;
	}
	uint64_t U64()
	{
		const uint64_t lo = U32();
		const uint64_t hi = U32();
		return lo | hi << 32;
	}
	float F32()
	{
		const uint32_t bits = U32();
		float f;
		std::memcpy( &f, &bits, 4 );
		return f;
	}
	std::string Str8()
	{
		return Str( U8() );
	}
	std::string Str16()
	{
		return Str( U16() );
	}

private:
	std::string Str( size_t n )
	{
		const uint8_t* p = Skip( n );
		return p != nullptr ? std::string( reinterpret_cast<const char*>( p ), n ) : std::string();
	}
	const uint8_t* m_data;
	size_t m_size;
	size_t m_at = 0;
	bool m_ok = true;
};

class Out
{
public:
	std::vector<uint8_t> bytes;
	void U8( uint8_t v )
	{
		bytes.push_back( v );
	}
	void U16( uint16_t v )
	{
		U8( uint8_t( v ) );
		U8( uint8_t( v >> 8 ) );
	}
	void U32( uint32_t v )
	{
		for ( int i = 0; i < 4; ++i )
		{
			U8( uint8_t( v >> ( 8 * i ) ) );
		}
	}
	void U64( uint64_t v )
	{
		U32( uint32_t( v ) );
		U32( uint32_t( v >> 32 ) );
	}
	void F32( float f )
	{
		uint32_t bits;
		std::memcpy( &bits, &f, 4 );
		U32( bits );
	}
	void Str8( const std::string& s )
	{
		U8( uint8_t( std::min<size_t>( s.size(), 255 ) ) );
		bytes.insert( bytes.end(), s.begin(), s.begin() + std::min<ptrdiff_t>( ptrdiff_t( s.size() ), 255 ) );
	}
	void Str16( const std::string& s )
	{
		U16( uint16_t( std::min<size_t>( s.size(), 65535 ) ) );
		bytes.insert( bytes.end(), s.begin(), s.begin() + std::min<ptrdiff_t>( ptrdiff_t( s.size() ), 65535 ) );
	}
	void Raw( const void* p, size_t n )
	{
		const uint8_t* b = static_cast<const uint8_t*>( p );
		bytes.insert( bytes.end(), b, b + n );
	}
};

// --- Names ----------------------------------------------------------------------------------------

bool AllOf( const std::string& s, const char* allowed, size_t most )
{
	if ( s.empty() || s.size() > most )
	{
		return false;
	}
	for ( unsigned char c : s )
	{
		const bool alnum = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' );
		if ( alnum == false && std::strchr( allowed, c ) == nullptr )
		{
			return false;
		}
	}
	return true;
}

bool ModName( const std::string& s )
{
	return AllOf( s, "_", kMaxModName ) && std::none_of( s.begin(), s.end(), []( char c ) { return c >= 'A' && c <= 'Z'; } );
}

// A path inside the project: no climbing, no absolute, no backslash.
bool RelativePath( const std::string& s, const char* ending )
{
	return AllOf( s, "_./-", kMaxChunkName ) && s.find( ".." ) == std::string::npos && s[0] != '/' && s.size() > std::strlen( ending ) &&
		   s.compare( s.size() - std::strlen( ending ), std::strlen( ending ), ending ) == 0;
}

bool ChunkNameFits( ChunkKind kind, const std::string& s )
{
	switch ( kind )
	{
		case ChunkKind::SimCfg:
			return RelativePath( s, ".cfg" );
		case ChunkKind::Ozz:
			return RelativePath( s, ".ozz" );
		case ChunkKind::Sheet:
			return s.rfind( "res://", 0 ) == 0 && RelativePath( s.substr( 6 ), ".cbsheet" );
		case ChunkKind::Pack:
			return s == "pack.zip"; // (one an item)
		default:
			return AllOf( s, "_./:-", kMaxChunkName ) && s.find( ".." ) == std::string::npos;
	}
}

// --- Text -----------------------------------------------------------------------------------------

bool Utf8( const uint8_t* p, size_t n )
{
	for ( size_t i = 0; i < n; )
	{
		const uint8_t c = p[i];
		if ( c == 0 )
		{
			return false;
		}
		size_t len = c < 0x80 ? 1 : ( c >> 5 ) == 0x6 ? 2 : ( c >> 4 ) == 0xE ? 3 : ( c >> 3 ) == 0x1E ? 4 : 0;
		if ( len == 0 || i + len > n )
		{
			return false;
		}
		uint32_t cp = len == 1 ? c : len == 2 ? ( c & 0x1F ) : len == 3 ? ( c & 0x0F ) : ( c & 0x07 );
		for ( size_t k = 1; k < len; ++k )
		{
			if ( ( p[i + k] & 0xC0 ) != 0x80 )
			{
				return false;
			}
			cp = ( cp << 6 ) | ( p[i + k] & 0x3F );
		}
		// (No overlong form, no surrogate, nothing past U+10FFFF.)
		const uint32_t least = len == 1 ? 0 : len == 2 ? 0x80 : len == 3 ? 0x800 : 0x10000;
		if ( cp < least || ( cp >= 0xD800 && cp <= 0xDFFF ) || cp > 0x10FFFF )
		{
			return false;
		}
		i += len;
	}
	return true;
}

// --- Numbers --------------------------------------------------------------------------------------

bool Within( float v, float lo, float hi )
{
	return std::isfinite( v ) && v >= lo && v <= hi;
}

bool AllWithin( const std::vector<float>& v, float lo, float hi )
{
	return std::all_of( v.begin(), v.end(), [&]( float f ) { return Within( f, lo, hi ); } );
}

// --- Meshes ---------------------------------------------------------------------------------------

bool ReadMesh( const std::vector<uint8_t>& bytes, Mesh& mesh, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	mesh = Mesh{};
	mesh.boneCount = b.U16();
	const uint16_t surfaces = b.U16();
	if ( b.ok() == false || surfaces == 0 || surfaces > kMaxSurfaces || mesh.boneCount > kMaxBones )
	{
		why = "a mesh says " + std::to_string( surfaces ) + " surfaces and " + std::to_string( mesh.boneCount ) + " bones (1 to " +
			  std::to_string( kMaxSurfaces ) + " surfaces, at most " + std::to_string( kMaxBones ) + " bones)";
		return false;
	}
	auto floats = [&]( std::vector<float>& out, size_t count ) {
		// (The count is a cap times a small number: checked against what is left before it is read.)
		if ( count * 4 > b.left() )
		{
			b.Skip( b.left() + 1 );
			return;
		}
		out.resize( count );
		for ( float& f : out )
		{
			f = b.F32();
		}
	};
	for ( uint16_t s = 0; s < surfaces; ++s )
	{
		Surface surface;
		surface.format = b.U8();
		surface.vertexCount = b.U32();
		const uint32_t indexCount = b.U32();
		const std::string which = "surface " + std::to_string( s ) + ": ";
		if ( b.ok() == false )
		{
			why = which + "the mesh ends inside its header";
			return false;
		}
		if ( ( surface.format & ~kSurfaceFormatAll ) != 0 )
		{
			why = which + "an unknown vertex format bit";
			return false;
		}
		if ( surface.vertexCount == 0 || surface.vertexCount > kMaxSurfaceVertices || indexCount > kMaxSurfaceIndices || indexCount % 3 != 0 ||
			 ( indexCount == 0 && surface.vertexCount % 3 != 0 ) )
		{
			why = which + std::to_string( surface.vertexCount ) + " vertices and " + std::to_string( indexCount ) +
				  " indices (1 to " + std::to_string( kMaxSurfaceVertices ) + " vertices; indices in threes, or none and vertices in threes)";
			return false;
		}
		const size_t n = surface.vertexCount;
		floats( surface.positions, 3 * n );
		if ( surface.format & kHasNormals )
		{
			floats( surface.normals, 3 * n );
		}
		if ( surface.format & kHasTangents )
		{
			floats( surface.tangents, 4 * n );
		}
		if ( surface.format & kHasUv )
		{
			floats( surface.uv, 2 * n );
		}
		if ( surface.format & kHasUv2 )
		{
			floats( surface.uv2, 2 * n );
		}
		if ( surface.format & kHasColors )
		{
			floats( surface.colors, 4 * n );
		}
		if ( surface.format & kHasSkin )
		{
			if ( 8 * n > b.left() )
			{
				why = which + "the mesh ends inside its bones";
				return false;
			}
			surface.bones.resize( 4 * n );
			for ( uint16_t& bone : surface.bones )
			{
				bone = b.U16();
			}
			floats( surface.weights, 4 * n );
		}
		if ( size_t( indexCount ) * 4 > b.left() )
		{
			why = which + "the mesh ends inside its indices";
			return false;
		}
		surface.indices.resize( indexCount );
		for ( uint32_t& index : surface.indices )
		{
			index = b.U32();
		}
		for ( float& f : surface.aabb )
		{
			f = b.F32();
		}
		if ( b.ok() == false )
		{
			why = which + "the mesh ends before its arrays do";
			return false;
		}
		// What the arrays hold: finite, in their ranges; indices below the vertex count; bones below the
		// mesh's; positions in their box.
		if ( AllWithin( surface.positions, -kMaxCoordinate, kMaxCoordinate ) == false )
		{
			why = which + "a position that is not a number, or further than " + std::to_string( int( kMaxCoordinate ) ) + " m";
			return false;
		}
		if ( AllWithin( surface.normals, -2.0f, 2.0f ) == false || AllWithin( surface.tangents, -2.0f, 2.0f ) == false )
		{
			why = which + "a normal or a tangent that is not a direction";
			return false;
		}
		if ( AllWithin( surface.uv, -10000.0f, 10000.0f ) == false || AllWithin( surface.uv2, -10000.0f, 10000.0f ) == false )
		{
			why = which + "a texture coordinate that is not a number, or past 10000";
			return false;
		}
		if ( AllWithin( surface.colors, 0.0f, 16.0f ) == false )
		{
			why = which + "a vertex colour out of 0 to 16";
			return false;
		}
		if ( AllWithin( surface.weights, 0.0f, 1.0f ) == false )
		{
			why = which + "a bone weight out of 0 to 1";
			return false;
		}
		if ( std::any_of( surface.bones.begin(), surface.bones.end(), [&]( uint16_t bone ) { return bone >= mesh.boneCount; } ) )
		{
			why = which + "a bone the mesh does not have (it has " + std::to_string( mesh.boneCount ) + ")";
			return false;
		}
		if ( std::any_of( surface.indices.begin(), surface.indices.end(), [&]( uint32_t i ) { return i >= surface.vertexCount; } ) )
		{
			why = which + "an index past its " + std::to_string( surface.vertexCount ) + " vertices";
			return false;
		}
		bool box = true;
		for ( int k = 0; k < 3; ++k )
		{
			box = box && Within( surface.aabb[size_t( k )], -kMaxCoordinate, kMaxCoordinate ) &&
				  Within( surface.aabb[size_t( k + 3 )], -kMaxCoordinate, kMaxCoordinate ) && surface.aabb[size_t( k )] <= surface.aabb[size_t( k + 3 )];
		}
		for ( size_t v = 0; v < n && box; ++v )
		{
			for ( size_t k = 0; k < 3; ++k )
			{
				const float p = surface.positions[3 * v + k];
				const float slack = 0.001f * ( 1.0f + std::fabs( p ) );
				box = box && p >= surface.aabb[k] - slack && p <= surface.aabb[k + 3] + slack;
			}
		}
		if ( box == false )
		{
			why = which + "its box does not hold its positions";
			return false;
		}
		mesh.surfaces.push_back( std::move( surface ) );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after the mesh's last surface";
		return false;
	}
	return true;
}

// --- Materials ------------------------------------------------------------------------------------

enum class ValueType
{
	Number,
	Bool,
	Enum,
	Rgb,
	Rgba,
	Texture,
};

struct FieldInfo
{
	MaterialField field;
	const char* name;
	ValueType type;
	float lo, hi; // (a number's range; an enum's last index in hi)
};

constexpr FieldInfo kFields[] = {
	{ MaterialField::AlbedoColor, "albedo_color", ValueType::Rgba, 0, 1 },
	{ MaterialField::Metallic, "metallic", ValueType::Number, 0, 1 },
	{ MaterialField::Roughness, "roughness", ValueType::Number, 0, 1 },
	{ MaterialField::EmissionEnabled, "emission_enabled", ValueType::Bool, 0, 1 },
	{ MaterialField::Emission, "emission", ValueType::Rgb, 0, 1 },
	{ MaterialField::EmissionEnergy, "emission_energy_multiplier", ValueType::Number, 0, 1000 },
	{ MaterialField::Transparency, "transparency", ValueType::Enum, 0, 4 },
	{ MaterialField::AlphaScissor, "alpha_scissor_threshold", ValueType::Number, 0, 1 },
	{ MaterialField::ShadingMode, "shading_mode", ValueType::Enum, 0, 2 },
	{ MaterialField::CullMode, "cull_mode", ValueType::Enum, 0, 2 },
	{ MaterialField::BillboardMode, "billboard_mode", ValueType::Enum, 0, 3 },
	{ MaterialField::VertexColorAlbedo, "vertex_color_use_as_albedo", ValueType::Bool, 0, 1 },
	{ MaterialField::NoDepthTest, "no_depth_test", ValueType::Bool, 0, 1 },
	{ MaterialField::RenderPriority, "render_priority", ValueType::Number, -128, 127 },
	{ MaterialField::AlbedoTexture, "albedo_texture", ValueType::Texture, 0, 0 },
	{ MaterialField::EmissionTexture, "emission_texture", ValueType::Texture, 0, 0 },
	{ MaterialField::NormalEnabled, "normal_enabled", ValueType::Bool, 0, 1 },
	{ MaterialField::NormalTexture, "normal_texture", ValueType::Texture, 0, 0 },
	{ MaterialField::NormalScale, "normal_scale", ValueType::Number, -16, 16 },
};

const FieldInfo* InfoOf( uint16_t id )
{
	for ( const FieldInfo& f : kFields )
	{
		if ( uint16_t( f.field ) == id )
		{
			return &f;
		}
	}
	return nullptr;
}

size_t Channels( ValueType type )
{
	return type == ValueType::Rgba ? 4 : type == ValueType::Rgb ? 3 : type == ValueType::Texture ? 0 : 1;
}

bool ReadMaterial( const std::vector<uint8_t>& bytes, Material& material, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	material = Material{};
	const uint16_t count = b.U16();
	if ( b.ok() == false || count > kMaxMaterialFields )
	{
		why = "a material says " + std::to_string( count ) + " fields (at most " + std::to_string( kMaxMaterialFields ) + ")";
		return false;
	}
	std::set<uint16_t> seen;
	for ( uint16_t i = 0; i < count; ++i )
	{
		const uint16_t id = b.U16();
		const FieldInfo* info = InfoOf( id );
		if ( b.ok() == false || info == nullptr )
		{
			why = "a material field the list does not have (" + std::to_string( id ) + ")";
			return false;
		}
		if ( seen.insert( id ).second == false )
		{
			why = std::string( "the material field " ) + info->name + " twice";
			return false;
		}
		MaterialValue value;
		value.field = info->field;
		if ( info->type == ValueType::Texture )
		{
			// A texture chunk's index: textures come with E3 (no chunk kind for them yet).
			b.U16();
			why = std::string( "the material field " ) + info->name + ": textures are not cooked yet (E3)";
			return false;
		}
		for ( size_t c = 0; c < Channels( info->type ); ++c )
		{
			value.numbers[c] = b.F32();
		}
		if ( b.ok() == false )
		{
			why = "the material ends inside its fields";
			return false;
		}
		bool fits = true;
		for ( size_t c = 0; c < Channels( info->type ); ++c )
		{
			const float v = value.numbers[c];
			fits = fits && Within( v, info->lo, info->hi );
			if ( info->type == ValueType::Bool || info->type == ValueType::Enum )
			{
				fits = fits && v == std::floor( v );
			}
		}
		if ( fits == false )
		{
			why = std::string( "the material field " ) + info->name + " out of its range";
			return false;
		}
		material.fields.push_back( value );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after the material's last field";
		return false;
	}
	return true;
}

// --- Looks ----------------------------------------------------------------------------------------

bool PartName( const std::string& s )
{
	return AllOf( s, "_- ", kMaxName );
}

bool BoneName( const std::string& s )
{
	return AllOf( s, "_-. :", kMaxName );
}

bool TransformFits( const std::array<float, 12>& t )
{
	bool fits = true;
	for ( size_t k = 0; k < 12; ++k )
	{
		fits = fits && Within( t[k], k < 9 ? -1000.0f : -kMaxCoordinate, k < 9 ? 1000.0f : kMaxCoordinate );
	}
	return fits;
}

bool ReadTransform( Bytes& b, std::array<float, 12>& t )
{
	for ( float& f : t )
	{
		f = b.F32();
	}
	return b.ok() && TransformFits( t );
}

bool ReadLook( const std::vector<uint8_t>& bytes, Look& look, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	look = Look{};
	const uint16_t count = b.U16();
	const uint8_t flags = b.U8();
	for ( float& f : look.carried )
	{
		f = b.F32();
	}
	if ( b.ok() == false || count == 0 || count > kMaxParts )
	{
		why = "a look says " + std::to_string( count ) + " parts (1 to " + std::to_string( kMaxParts ) + ")";
		return false;
	}
	if ( ( flags & ~3u ) != 0 )
	{
		why = "a look's flag the reader does not know";
		return false;
	}
	look.complete = ( flags & 1u ) != 0;
	look.character = ( flags & 2u ) != 0;
	bool carried = true;
	for ( size_t k = 0; k < 12; ++k )
	{
		carried = carried && Within( look.carried[k], k < 9 ? -1000.0f : -kMaxCoordinate, k < 9 ? 1000.0f : kMaxCoordinate );
	}
	if ( carried == false )
	{
		why = "a look's carrying grip that is not a number, or too large";
		return false;
	}
	if ( look.character )
	{
		Character& body = look.body;
		body.driver = b.U8();
		for ( float& f : body.bodyColor )
		{
			f = b.F32();
		}
		const bool pose = ReadTransform( b, body.poseInRoot );
		body.skeletonPart = b.U16();
		const uint16_t bones = b.U16();
		if ( b.ok() == false || ( body.driver & ~7u ) != 0 || pose == false || bones > kMaxBones ||
			 AllWithin( std::vector<float>( body.bodyColor.begin(), body.bodyColor.end() ), 0.0f, 1.0f ) == false )
		{
			why = "a character's driver, colour, pose frame or bone count (at most " + std::to_string( kMaxBones ) + ")";
			return false;
		}
		for ( uint16_t i = 0; i < bones; ++i )
		{
			Bone bone;
			bone.name = b.Str8();
			bone.parent = b.I16();
			const bool rest = ReadTransform( b, bone.rest );
			const bool posed = ReadTransform( b, bone.pose );
			if ( b.ok() == false || BoneName( bone.name ) == false || rest == false || posed == false || bone.parent < -1 || bone.parent >= int( bones ) ||
				 bone.parent == int( i ) )
			{
				why = "bone " + std::to_string( i ) + ": its name, parent, rest or pose";
				return false;
			}
			body.bones.push_back( std::move( bone ) );
		}
		// No bone below itself: from each, its parents end within as many steps as there are bones.
		for ( size_t i = 0; i < body.bones.size(); ++i )
		{
			int at = int( i );
			for ( size_t steps = 0; at >= 0 && steps <= body.bones.size(); ++steps )
			{
				at = body.bones[size_t( at )].parent;
			}
			if ( at >= 0 )
			{
				why = "bone " + std::to_string( i ) + " is below itself";
				return false;
			}
		}
	}
	std::set<std::pair<int, std::string>> names; // (parent, name): a path names one part
	for ( uint16_t i = 0; i < count; ++i )
	{
		Part part;
		const uint8_t kind = b.U8();
		part.name = b.Str8();
		part.parent = b.I16();
		for ( float& f : part.transform )
		{
			f = b.F32();
		}
		part.visible = b.U8() != 0;
		const std::string which = "part " + std::to_string( i ) + ( part.name.empty() ? std::string() : " (" + part.name + ")" ) + ": ";
		if ( b.ok() == false )
		{
			why = which + "the look ends inside it";
			return false;
		}
		if ( kind < uint8_t( PartKind::Node ) || kind > uint8_t( PartKind::Socket ) )
		{
			why = which + "a kind the list does not have (" + std::to_string( kind ) + ")";
			return false;
		}
		part.kind = PartKind( kind );
		if ( PartName( part.name ) == false )
		{
			why = which + "a name of letters, digits, _, - and spaces, at most " + std::to_string( kMaxName );
			return false;
		}
		if ( part.parent < -1 || part.parent >= int( i ) )
		{
			why = which + "its parent comes after it (or is not a part)";
			return false;
		}
		if ( names.insert( { part.parent, part.name } ).second == false )
		{
			why = which + "a name its parent has twice";
			return false;
		}
		bool transform = true;
		for ( size_t k = 0; k < 9; ++k )
		{
			transform = transform && Within( part.transform[k], -1000.0f, 1000.0f );
		}
		for ( size_t k = 9; k < 12; ++k )
		{
			transform = transform && Within( part.transform[k], -kMaxCoordinate, kMaxCoordinate );
		}
		if ( transform == false )
		{
			why = which + "a transform that is not a number, or too large";
			return false;
		}
		if ( part.kind == PartKind::Mesh )
		{
			part.mesh = b.U16();
			const uint8_t materials = b.U8();
			for ( uint8_t m = 0; m < materials; ++m )
			{
				part.materials.push_back( b.U16() );
			}
			part.castShadow = b.U8();
			part.layers = b.U32();
			part.skinned = b.U8() != 0;
			if ( b.ok() == false )
			{
				why = which + "the look ends inside it";
				return false;
			}
			if ( part.castShadow > 3 || part.layers == 0 || part.layers > 0xFFFFF )
			{
				why = which + "its shadow (0 to 3) or its layers (1 to 20 of them) out of range";
				return false;
			}
			if ( part.skinned )
			{
				const uint16_t binds = b.U16();
				if ( look.character == false || b.ok() == false || binds == 0 || binds > kMaxBones )
				{
					why = which + "skinned, but not to a character's bones (1 to " + std::to_string( kMaxBones ) + " binds)";
					return false;
				}
				for ( uint16_t k = 0; k < binds; ++k )
				{
					const uint16_t bone = b.U16();
					std::array<float, 12> bind;
					if ( ReadTransform( b, bind ) == false || bone >= look.body.bones.size() )
					{
						why = which + "a bind to a bone the character does not have, or a bind pose that is not one";
						return false;
					}
					part.bindBones.push_back( bone );
					part.bindPoses.push_back( bind );
				}
			}
		}
		else if ( part.kind == PartKind::Bone || part.kind == PartKind::Socket )
		{
			part.bone = b.Str8();
			if ( b.ok() == false || ( BoneName( part.bone ) == false && ( part.kind == PartKind::Bone || part.bone.empty() == false ) ) )
			{
				why = which + "the bone it is on, by its name";
				return false;
			}
		}
		look.parts.push_back( std::move( part ) );
	}
	if ( b.left() != 0 )
	{
		why = "bytes after the look's last part";
		return false;
	}
	if ( look.character && look.body.skeletonPart != 0xFFFF && look.body.skeletonPart >= look.parts.size() )
	{
		why = "a character's skeleton is no part of it";
		return false;
	}
	return true;
}

// --- Sounds ---------------------------------------------------------------------------------------

bool ReadWav( const std::vector<uint8_t>& bytes, Sound& sound, std::string& why )
{
	Bytes b( bytes.data(), bytes.size() );
	char riff[4], wave[4];
	b.Take( riff, 4 );
	const uint32_t riffSize = b.U32();
	b.Take( wave, 4 );
	if ( b.ok() == false || std::memcmp( riff, "RIFF", 4 ) != 0 || std::memcmp( wave, "WAVE", 4 ) != 0 || uint64_t( riffSize ) + 8 > bytes.size() )
	{
		why = "not a WAV file (RIFF, WAVE, its size)";
		return false;
	}
	bool format = false, data = false;
	uint16_t blockAlign = 0;
	uint32_t byteRate = 0;
	while ( b.left() >= 8 && data == false )
	{
		char id[4];
		b.Take( id, 4 );
		const uint32_t size = b.U32();
		if ( size > b.left() )
		{
			why = "a WAV chunk past the file's end";
			return false;
		}
		if ( std::memcmp( id, "fmt ", 4 ) == 0 )
		{
			if ( size < 16 || format )
			{
				why = "a WAV's format chunk, once and whole";
				return false;
			}
			Bytes f( bytes.data() + b.at(), size );
			sound.format = f.U16();
			sound.channels = f.U16();
			sound.rate = f.U32();
			byteRate = f.U32();
			blockAlign = f.U16();
			sound.bitsPerSample = f.U16();
			const bool pcm = sound.format == 1 && ( sound.bitsPerSample == 8 || sound.bitsPerSample == 16 || sound.bitsPerSample == 24 );
			const bool real = sound.format == 3 && sound.bitsPerSample == 32;
			if ( ( pcm || real ) == false || sound.channels < 1 || sound.channels > 2 || sound.rate < 4000 || sound.rate > kMaxSoundRate ||
				 blockAlign != sound.channels * ( sound.bitsPerSample / 8 ) || byteRate != sound.rate * blockAlign )
			{
				why = "a WAV of PCM (8, 16 or 24 bits) or 32-bit float, mono or stereo, 4000 to " + std::to_string( kMaxSoundRate ) + " Hz";
				return false;
			}
			format = true;
		}
		else if ( std::memcmp( id, "data", 4 ) == 0 )
		{
			if ( format == false || size % blockAlign != 0 )
			{
				why = "a WAV's data before its format, or not in whole frames";
				return false;
			}
			const uint64_t ms = uint64_t( size / blockAlign ) * 1000 / sound.rate;
			if ( ms > kMaxSoundMilliseconds )
			{
				why = "a sound longer than " + std::to_string( kMaxSoundMilliseconds / 1000 ) + " s";
				return false;
			}
			sound.milliseconds = uint32_t( ms );
			data = true;
		}
		b.Skip( size + ( size & 1 ) > b.left() ? b.left() : size + ( size & 1 ) ); // (chunks are word aligned)
	}
	if ( data == false )
	{
		why = "a WAV with no data";
		return false;
	}
	return true;
}

// --- Ozz ------------------------------------------------------------------------------------------

bool ReadOzz( const std::vector<uint8_t>& bytes, std::string& why )
{
	// ozz's own archive: its tag says which object it is. (Loading it whole is the server's and the
	// game's, with ozz's reader, as today; M299 moves that onto the cooked chunk.)
	ozz::io::MemoryStream stream;
	if ( stream.Write( bytes.data(), bytes.size() ) != bytes.size() || stream.Seek( 0, ozz::io::Stream::kSet ) != 0 )
	{
		why = "an ozz archive that cannot be read";
		return false;
	}
	ozz::io::IArchive archive( &stream );
	if ( archive.TestTag<ozz::animation::Skeleton>() == false && archive.TestTag<ozz::animation::Animation>() == false )
	{
		why = "not an ozz skeleton or animation";
		return false;
	}
	return true;
}

// --- The pack -------------------------------------------------------------------------------------

bool ReadPack( const std::vector<uint8_t>& bytes, std::string& why )
{
	// A zip: its first record and its end record (and the end's comment reaching the chunk's end).
	// What is in it is not read here: the game checks it (check_mod) and Godot reads it, as before
	// M299, until M305 takes the pack out of the item.
	auto at = [&]( size_t i, const char* signature ) { return i + 4 <= bytes.size() && std::memcmp( bytes.data() + i, signature, 4 ) == 0; };
	if ( bytes.size() < 22 || ( at( 0, "PK\x03\x04" ) == false && at( 0, "PK\x05\x06" ) == false ) )
	{
		why = "not a zip";
		return false;
	}
	const size_t lowest = bytes.size() > 22 + 65535 ? bytes.size() - 22 - 65535 : 0;
	for ( size_t i = bytes.size() - 22;; --i )
	{
		if ( at( i, "PK\x05\x06" ) && i + 22 + size_t( bytes[i + 20] | ( bytes[i + 21] << 8 ) ) == bytes.size() )
		{
			return true;
		}
		if ( i == lowest )
		{
			break;
		}
	}
	why = "a zip with no end record";
	return false;
}

// --- Budgets --------------------------------------------------------------------------------------

void Count( const Chunk& chunk, Budgets& b )
{
	if ( const Mesh* mesh = std::get_if<Mesh>( &chunk.read ) )
	{
		for ( const Surface& s : mesh->surfaces )
		{
			b.vertices += s.vertexCount;
			b.triangles += uint32_t( s.indices.empty() ? s.vertexCount / 3 : s.indices.size() / 3 );
		}
	}
	else if ( const Look* look = std::get_if<Look>( &chunk.read ) )
	{
		b.parts += uint32_t( look->parts.size() );
	}
	else if ( const Sound* sound = std::get_if<Sound>( &chunk.read ) )
	{
		b.soundMilliseconds += sound->milliseconds;
	}
}

// What a chunk is, read (its kind's checks), into chunk.read.
bool ReadChunk( Chunk& chunk, std::string& why )
{
	switch ( chunk.kind )
	{
		case ChunkKind::SimCfg:
		case ChunkKind::Sheet:
			if ( chunk.bytes.size() > kMaxTextBytes || Utf8( chunk.bytes.data(), chunk.bytes.size() ) == false )
			{
				why = "not UTF-8 text (or longer than " + std::to_string( kMaxTextBytes >> 20 ) + " MB)";
				return false;
			}
			return true;
		case ChunkKind::Ozz:
			return ReadOzz( chunk.bytes, why );
		case ChunkKind::Mesh:
		{
			Mesh mesh;
			if ( ReadMesh( chunk.bytes, mesh, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( mesh );
			return true;
		}
		case ChunkKind::Material:
		{
			Material material;
			if ( ReadMaterial( chunk.bytes, material, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( material );
			return true;
		}
		case ChunkKind::Look:
		{
			Look look;
			if ( ReadLook( chunk.bytes, look, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( look );
			return true;
		}
		case ChunkKind::Sound:
		{
			Sound sound;
			if ( ReadWav( chunk.bytes, sound, why ) == false )
			{
				return false;
			}
			chunk.read = sound;
			return true;
		}
		case ChunkKind::Pack:
			return ReadPack( chunk.bytes, why );
	}
	why = "a chunk of a kind the reader does not know";
	return false;
}

} // namespace

const char* ChunkKindName( ChunkKind kind )
{
	switch ( kind )
	{
		case ChunkKind::SimCfg:
			return "simcfg";
		case ChunkKind::Ozz:
			return "ozz";
		case ChunkKind::Sheet:
			return "sheet";
		case ChunkKind::Mesh:
			return "mesh";
		case ChunkKind::Material:
			return "material";
		case ChunkKind::Look:
			return "look";
		case ChunkKind::Sound:
			return "sound";
		case ChunkKind::Pack:
			return "pack";
	}
	return "?";
}

const char* MaterialFieldName( MaterialField field )
{
	const FieldInfo* info = InfoOf( uint16_t( field ) );
	return info != nullptr ? info->name : "?";
}

const char* PartKindName( PartKind kind )
{
	return kind == PartKind::Node ? "node" : kind == PartKind::Mesh ? "mesh" : kind == PartKind::Bone ? "bone" : kind == PartKind::Socket ? "socket" : "?";
}

bool Read( const uint8_t* data, size_t size, Item& out, std::string& why )
{
	out = Item{};
	why.clear();
	auto fail = [&]( const std::string& reason ) {
		why = reason;
		out = Item{};
		return false;
	};
	if ( data == nullptr || size < 12 )
	{
		return fail( "not a cooked item (too short)" );
	}
	if ( size > kMaxItemBytes )
	{
		return fail( "an item larger than " + std::to_string( kMaxItemBytes >> 20 ) + " MB" );
	}
	Bytes file( data, size );
	char magic[4];
	file.Take( magic, 4 );
	const uint32_t version = file.U32();
	const uint32_t manifestSize = file.U32();
	if ( std::memcmp( magic, "CBIT", 4 ) != 0 )
	{
		return fail( "not a cooked item (no CBIT)" );
	}
	if ( version != kFormatVersion )
	{
		return fail( "an item of format " + std::to_string( version ) + " (this game reads " + std::to_string( kFormatVersion ) + ")" );
	}
	if ( manifestSize > kMaxManifestBytes || manifestSize > file.left() )
	{
		return fail( "its manifest's size is past the file's end (or past " + std::to_string( kMaxManifestBytes >> 10 ) + " KB)" );
	}

	// The manifest: everything about the chunks, before a byte of them is read.
	Bytes m( data + file.at(), manifestSize );
	out.engineVersion = m.U32();
	out.mod = m.Str8();
	const uint16_t chunks = m.U16();
	if ( m.ok() == false )
	{
		return fail( "the manifest ends inside its header" );
	}
	if ( out.engineVersion == 0 || out.engineVersion > kEngineVersion )
	{
		return fail( "cooked for a newer game (" + std::to_string( out.engineVersion ) + ", this one reads " + std::to_string( kEngineVersion ) + ")" );
	}
	if ( ModName( out.mod ) == false )
	{
		return fail( "its mod's name (a to z, digits, _; at most " + std::to_string( kMaxModName ) + ")" );
	}
	if ( chunks > kMaxChunks )
	{
		return fail( std::to_string( chunks ) + " chunks (at most " + std::to_string( kMaxChunks ) + ")" );
	}
	struct Entry
	{
		ChunkKind kind;
		std::string name;
		uint64_t size;
		uint8_t sha[32];
	};
	std::vector<Entry> entries;
	uint64_t total = 0;
	std::set<std::pair<uint8_t, std::string>> names;
	for ( uint16_t i = 0; i < chunks; ++i )
	{
		Entry e;
		const uint8_t kind = m.U8();
		e.name = m.Str16();
		e.size = m.U64();
		m.Take( e.sha, 32 );
		if ( m.ok() == false )
		{
			return fail( "the manifest ends inside chunk " + std::to_string( i ) );
		}
		if ( kind < uint8_t( ChunkKind::SimCfg ) || kind > uint8_t( ChunkKind::Pack ) )
		{
			return fail( "chunk " + std::to_string( i ) + ": a kind the reader does not know (" + std::to_string( kind ) + ")" );
		}
		e.kind = ChunkKind( kind );
		if ( ChunkNameFits( e.kind, e.name ) == false )
		{
			return fail( "chunk " + std::to_string( i ) + ": its name \"" + e.name.substr( 0, 64 ) + "\" (" + ChunkKindName( e.kind ) + ")" );
		}
		if ( names.insert( { kind, e.name } ).second == false )
		{
			return fail( std::string( "two " ) + ChunkKindName( e.kind ) + " chunks named " + e.name );
		}
		if ( e.size > kMaxChunkBytes )
		{
			return fail( e.name + ": a chunk larger than " + std::to_string( kMaxChunkBytes >> 20 ) + " MB" );
		}
		total += e.size;
		entries.push_back( std::move( e ) );
	}
	const uint16_t reads = m.U16();
	if ( m.ok() == false || reads > kMaxReads )
	{
		return fail( "the names it reads: " + std::to_string( reads ) + " (at most " + std::to_string( kMaxReads ) + ")" );
	}
	for ( uint16_t i = 0; i < reads; ++i )
	{
		NameRead r;
		const uint8_t what = m.U8();
		r.name = m.Str8();
		if ( m.ok() == false || what < uint8_t( ReadKind::Field ) || what > uint8_t( ReadKind::ItemKind ) || AllOf( r.name, "_.", kMaxName ) == false )
		{
			return fail( "a name it reads (" + std::to_string( i ) + ")" );
		}
		r.what = ReadKind( what );
		out.reads.push_back( std::move( r ) );
	}
	Budgets said;
	said.triangles = m.U32();
	said.vertices = m.U32();
	said.textureBytes = m.U32();
	said.soundMilliseconds = m.U32();
	said.parts = m.U32();
	if ( m.ok() == false || m.left() != 0 )
	{
		return fail( "the manifest's budgets, and nothing after them" );
	}
	if ( total != file.left() - manifestSize )
	{
		return fail( "its chunks' sizes (" + std::to_string( total ) + " bytes) are not what follows the manifest (" +
					 std::to_string( file.left() - manifestSize ) + ")" );
	}

	// The chunks: each its hash, then its kind's checks.
	const uint8_t* at = data + file.at() + manifestSize;
	for ( Entry& e : entries )
	{
		uint8_t sha[32];
		Sha256( at, size_t( e.size ), sha );
		if ( std::memcmp( sha, e.sha, 32 ) != 0 )
		{
			return fail( e.name + ": its bytes are not the ones its hash names" );
		}
		Chunk chunk;
		chunk.kind = e.kind;
		chunk.name = e.name;
		chunk.bytes.assign( at, at + e.size );
		at += e.size;
		std::string reason;
		if ( ReadChunk( chunk, reason ) == false )
		{
			return fail( e.name + " (" + ChunkKindName( e.kind ) + "): " + reason );
		}
		out.chunks.push_back( std::move( chunk ) );
	}

	// What chunks name: a look's meshes and materials, each a chunk of that kind, as many materials as
	// the mesh has surfaces at most. (After every chunk is read: a look may name a later one.)
	for ( const Chunk& chunk : out.chunks )
	{
		const Look* look = std::get_if<Look>( &chunk.read );
		if ( look == nullptr )
		{
			continue;
		}
		for ( const Part& part : look->parts )
		{
			if ( part.kind != PartKind::Mesh )
			{
				continue;
			}
			const Mesh* mesh = part.mesh < out.chunks.size() ? std::get_if<Mesh>( &out.chunks[part.mesh].read ) : nullptr;
			if ( mesh == nullptr )
			{
				return fail( chunk.name + ": " + part.name + " names a mesh that is no mesh chunk (" + std::to_string( part.mesh ) + ")" );
			}
			if ( part.materials.size() > mesh->surfaces.size() )
			{
				return fail( chunk.name + ": " + part.name + " has more materials than its mesh has surfaces" );
			}
			if ( part.skinned && mesh->boneCount > part.bindBones.size() )
			{
				return fail( chunk.name + ": " + part.name + "'s mesh names more bones than it has binds" );
			}
			for ( uint16_t material : part.materials )
			{
				if ( material != kNoChunk && ( material >= out.chunks.size() || std::holds_alternative<Material>( out.chunks[material].read ) == false ) )
				{
					return fail( chunk.name + ": " + part.name + " names a material that is no material chunk (" + std::to_string( material ) + ")" );
				}
			}
		}
	}

	// What it uses: as its manifest says, and within the item's caps.
	const Budgets used = BudgetsOf( out );
	if ( used.vertices > kMaxItemVertices )
	{
		return fail( std::to_string( used.vertices ) + " vertices (an item has at most " + std::to_string( kMaxItemVertices ) + ")" );
	}
	if ( !( used == said ) )
	{
		return fail( "its manifest's budgets are not what its chunks hold" );
	}
	out.budgets = said;
	return true;
}

Budgets BudgetsOf( const Item& item )
{
	Budgets b;
	for ( const Chunk& chunk : item.chunks )
	{
		if ( std::holds_alternative<std::monostate>( chunk.read ) && ( chunk.kind == ChunkKind::Mesh || chunk.kind == ChunkKind::Look || chunk.kind == ChunkKind::Sound ) )
		{
			// (A chunk given as bytes only, the writer's: read for what it uses; one that is not right
			// uses nothing, and the reader refuses it anyway.)
			Chunk copy;
			copy.kind = chunk.kind;
			copy.bytes = chunk.bytes;
			std::string ignored;
			if ( ReadChunk( copy, ignored ) )
			{
				Count( copy, b );
			}
			continue;
		}
		Count( chunk, b );
	}
	return b;
}

std::vector<uint8_t> Write( const Item& item )
{
	Out manifest;
	manifest.U32( item.engineVersion );
	manifest.Str8( item.mod );
	manifest.U16( uint16_t( std::min<size_t>( item.chunks.size(), 65535 ) ) );
	for ( const Chunk& chunk : item.chunks )
	{
		manifest.U8( uint8_t( chunk.kind ) );
		manifest.Str16( chunk.name );
		manifest.U64( chunk.bytes.size() );
		uint8_t sha[32];
		Sha256( chunk.bytes.data(), chunk.bytes.size(), sha );
		manifest.Raw( sha, 32 );
	}
	manifest.U16( uint16_t( std::min<size_t>( item.reads.size(), 65535 ) ) );
	for ( const NameRead& r : item.reads )
	{
		manifest.U8( uint8_t( r.what ) );
		manifest.Str8( r.name );
	}
	const Budgets b = BudgetsOf( item );
	manifest.U32( b.triangles );
	manifest.U32( b.vertices );
	manifest.U32( b.textureBytes );
	manifest.U32( b.soundMilliseconds );
	manifest.U32( b.parts );

	Out file;
	file.Raw( "CBIT", 4 );
	file.U32( kFormatVersion );
	file.U32( uint32_t( manifest.bytes.size() ) );
	file.Raw( manifest.bytes.data(), manifest.bytes.size() );
	for ( const Chunk& chunk : item.chunks )
	{
		file.Raw( chunk.bytes.data(), chunk.bytes.size() );
	}
	return std::move( file.bytes );
}

std::vector<uint8_t> EncodeMesh( const Mesh& mesh )
{
	Out o;
	o.U16( mesh.boneCount );
	o.U16( uint16_t( mesh.surfaces.size() ) );
	for ( const Surface& s : mesh.surfaces )
	{
		o.U8( s.format );
		o.U32( s.vertexCount );
		o.U32( uint32_t( s.indices.size() ) );
		auto floats = [&]( const std::vector<float>& v ) {
			for ( float f : v )
			{
				o.F32( f );
			}
		};
		floats( s.positions );
		floats( s.normals );
		floats( s.tangents );
		floats( s.uv );
		floats( s.uv2 );
		floats( s.colors );
		for ( uint16_t bone : s.bones )
		{
			o.U16( bone );
		}
		floats( s.weights );
		for ( uint32_t i : s.indices )
		{
			o.U32( i );
		}
		for ( float f : s.aabb )
		{
			o.F32( f );
		}
	}
	return std::move( o.bytes );
}

std::vector<uint8_t> EncodeMaterial( const Material& material )
{
	Out o;
	o.U16( uint16_t( material.fields.size() ) );
	for ( const MaterialValue& v : material.fields )
	{
		o.U16( uint16_t( v.field ) );
		const FieldInfo* info = InfoOf( uint16_t( v.field ) );
		const ValueType type = info != nullptr ? info->type : ValueType::Number;
		if ( type == ValueType::Texture )
		{
			o.U16( uint16_t( v.numbers[0] ) );
			continue;
		}
		for ( size_t c = 0; c < Channels( type ); ++c )
		{
			o.F32( v.numbers[c] );
		}
	}
	return std::move( o.bytes );
}

std::vector<uint8_t> EncodeLook( const Look& look )
{
	Out o;
	o.U16( uint16_t( look.parts.size() ) );
	o.U8( uint8_t( ( look.complete ? 1 : 0 ) | ( look.character ? 2 : 0 ) ) );
	auto transform = [&]( const std::array<float, 12>& t ) {
		for ( float f : t )
		{
			o.F32( f );
		}
	};
	transform( look.carried );
	if ( look.character )
	{
		o.U8( look.body.driver );
		for ( float f : look.body.bodyColor )
		{
			o.F32( f );
		}
		transform( look.body.poseInRoot );
		o.U16( look.body.skeletonPart );
		o.U16( uint16_t( look.body.bones.size() ) );
		for ( const Bone& bone : look.body.bones )
		{
			o.Str8( bone.name );
			o.U16( uint16_t( bone.parent ) );
			transform( bone.rest );
			transform( bone.pose );
		}
	}
	for ( const Part& p : look.parts )
	{
		o.U8( uint8_t( p.kind ) );
		o.Str8( p.name );
		o.U16( uint16_t( p.parent ) );
		for ( float f : p.transform )
		{
			o.F32( f );
		}
		o.U8( p.visible ? 1 : 0 );
		if ( p.kind == PartKind::Mesh )
		{
			o.U16( p.mesh );
			o.U8( uint8_t( std::min<size_t>( p.materials.size(), 255 ) ) );
			for ( size_t m = 0; m < p.materials.size() && m < 255; ++m )
			{
				o.U16( p.materials[m] );
			}
			o.U8( p.castShadow );
			o.U32( p.layers );
			o.U8( p.skinned ? 1 : 0 );
			if ( p.skinned )
			{
				o.U16( uint16_t( p.bindBones.size() ) );
				for ( size_t k = 0; k < p.bindBones.size(); ++k )
				{
					o.U16( p.bindBones[k] );
					transform( k < p.bindPoses.size() ? p.bindPoses[k] : std::array<float, 12>{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 } );
				}
			}
		}
		else if ( p.kind == PartKind::Bone || p.kind == PartKind::Socket )
		{
			o.Str8( p.bone );
		}
	}
	return std::move( o.bytes );
}

std::string Describe( const Item& item )
{
	std::ostringstream s;
	s << "mod " << item.mod << ", cooked for " << item.engineVersion << ": " << item.chunks.size() << " chunks; " << item.budgets.triangles
	  << " triangles, " << item.budgets.vertices << " vertices, " << item.budgets.parts << " parts, " << item.budgets.soundMilliseconds
	  << " ms of sound\n";
	for ( size_t i = 0; i < item.chunks.size(); ++i )
	{
		const Chunk& c = item.chunks[i];
		s << "  " << i << "  " << ChunkKindName( c.kind ) << "  " << c.name << "  " << c.bytes.size() << " bytes";
		if ( const Mesh* mesh = std::get_if<Mesh>( &c.read ) )
		{
			s << ", " << mesh->surfaces.size() << " surfaces";
		}
		else if ( const Material* material = std::get_if<Material>( &c.read ) )
		{
			s << ",";
			for ( const MaterialValue& v : material->fields )
			{
				s << " " << MaterialFieldName( v.field );
			}
		}
		else if ( const Look* look = std::get_if<Look>( &c.read ) )
		{
			s << ", " << look->parts.size() << " parts";
		}
		else if ( const Sound* sound = std::get_if<Sound>( &c.read ) )
		{
			s << ", " << sound->channels << " ch " << sound->rate << " Hz " << sound->bitsPerSample << " bits, " << sound->milliseconds << " ms";
		}
		s << "\n";
	}
	for ( const NameRead& r : item.reads )
	{
		static const char* kWhat[] = { "?", "field", "event", "action", "status", "item" };
		s << "  reads " << kWhat[size_t( r.what ) < 6 ? size_t( r.what ) : 0] << " " << r.name << "\n";
	}
	return s.str();
}

} // namespace cb::item
