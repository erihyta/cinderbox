#include "map.h"

#include "physics_arena.h"
#include "util.h"

#include "box3d/collision.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cb
{

namespace
{

const char kMagic[4] = { 'C', 'B', 'M', 'P' };

} // namespace

int32_t MapQuantize( float value, float scale )
{
	float limit = kMapPositionLimit * scale;
	float scaled = value * scale;
	if ( scaled > limit )
	{
		scaled = limit;
	}
	if ( scaled < -limit )
	{
		scaled = -limit;
	}
	// Both the scaling (a power of two) and roundf (ties away from zero, always exact) are
	// specified operations, so every build produces the same integer.
	return int32_t( std::roundf( scaled ) );
}

float MapDequantize( int32_t value, float scale )
{
	return float( value ) * ( 1.0f / scale );
}

namespace
{

void Snap( float& value, float scale )
{
	value = MapDequantize( MapQuantize( value, scale ), scale );
}

void SnapVec( b3Vec3& v, float scale )
{
	Snap( v.x, scale );
	Snap( v.y, scale );
	Snap( v.z, scale );
}

void AppendU32( std::vector<uint8_t>& out, uint32_t value )
{
	out.push_back( uint8_t( value ) );
	out.push_back( uint8_t( value >> 8 ) );
	out.push_back( uint8_t( value >> 16 ) );
	out.push_back( uint8_t( value >> 24 ) );
}

void AppendI32( std::vector<uint8_t>& out, int32_t value )
{
	AppendU32( out, uint32_t( value ) );
}

void AppendString( std::vector<uint8_t>& out, const std::string& text )
{
	std::string clipped = text.substr( 0, kMapNameLimit );
	AppendU32( out, uint32_t( clipped.size() ) );
	out.insert( out.end(), clipped.begin(), clipped.end() );
}

void AppendPos( std::vector<uint8_t>& out, const b3Vec3& v )
{
	AppendI32( out, MapQuantize( v.x, kMapPositionScale ) );
	AppendI32( out, MapQuantize( v.y, kMapPositionScale ) );
	AppendI32( out, MapQuantize( v.z, kMapPositionScale ) );
}

// What a value differs from what is expected of it by, small for small differences either way.
uint32_t Difference( uint32_t value, uint32_t expected )
{
	const int32_t d = int32_t( value - expected );
	return ( uint32_t( d ) << 1 ) ^ uint32_t( d >> 31 );
}
uint32_t Undone( uint32_t difference, uint32_t expected )
{
	return expected + ( ( difference >> 1 ) ^ ( 0u - ( difference & 1u ) ) );
}

// What a height is expected to be: on the plane of the three before it (its neighbours in x, in z, and
// the one between).
uint32_t ExpectedHeight( const std::vector<uint32_t>& heights, size_t x, size_t z, size_t countX )
{
	const size_t at = z * countX + x;
	if ( x == 0 )
	{
		return z == 0 ? 0u : heights[at - countX];
	}
	return z == 0 ? heights[at - 1] : heights[at - 1] + heights[at - countX] - heights[at - countX - 1];
}

// Whole numbers byte by byte: every lowest byte, then every next one (the upper ones are nearly all 0).
void AppendPlanes( std::vector<uint8_t>& out, const std::vector<uint32_t>& values )
{
	const size_t n = values.size(), at = out.size();
	out.resize( at + 4 * n );
	for ( size_t i = 0; i < n; ++i )
	{
		for ( size_t plane = 0; plane < 4; ++plane )
		{
			out[at + plane * n + i] = uint8_t( values[i] >> ( 8 * plane ) );
		}
	}
}

struct Reader
{
	const uint8_t* data;
	size_t size;
	size_t cursor = 0;
	bool ok = true;

	uint32_t U32()
	{
		if ( cursor + 4 > size )
		{
			ok = false;
			return 0;
		}
		uint32_t v = uint32_t( data[cursor] ) | ( uint32_t( data[cursor + 1] ) << 8 ) | ( uint32_t( data[cursor + 2] ) << 16 ) |
					 ( uint32_t( data[cursor + 3] ) << 24 );
		cursor += 4;
		return v;
	}

	int32_t I32()
	{
		return int32_t( U32() );
	}

	uint8_t U8()
	{
		if ( cursor + 1 > size )
		{
			ok = false;
			return 0;
		}
		return data[cursor++];
	}

	// (As AppendPlanes wrote them; how many is checked against the size before.)
	std::vector<uint32_t> Planes( size_t n )
	{
		std::vector<uint32_t> values;
		if ( ok == false || n > ( size - cursor ) / 4 )
		{
			ok = false;
			return values;
		}
		values.resize( n );
		const uint8_t* p = data + cursor;
		for ( size_t i = 0; i < n; ++i )
		{
			values[i] = uint32_t( p[i] ) | uint32_t( p[n + i] ) << 8 | uint32_t( p[2 * n + i] ) << 16 | uint32_t( p[3 * n + i] ) << 24;
		}
		cursor += 4 * n;
		return values;
	}

	b3Vec3 Pos()
	{
		b3Vec3 v;
		v.x = MapDequantize( I32(), kMapPositionScale );
		v.y = MapDequantize( I32(), kMapPositionScale );
		v.z = MapDequantize( I32(), kMapPositionScale );
		return v;
	}

	std::string Text()
	{
		uint32_t length = U32();
		if ( ok == false || length > kMapNameLimit || cursor + length > size )
		{
			ok = false;
			return {};
		}
		std::string text( reinterpret_cast<const char*>( data + cursor ), length );
		cursor += length;
		return text;
	}
};

} // namespace

bool MapHullBuilds( const std::vector<b3Vec3>& points )
{
	static thread_local PhysicsArena arena( size_t( 4 ) << 20 );
	PhysicsArena::Scope scope( arena );
	b3HullData* hull = b3CreateHull( points.data(), int( points.size() ), B3_MAX_HULL_VERTICES );
	if ( hull == nullptr )
	{
		return false;
	}
	b3DestroyHull( hull );
	return true;
}

namespace
{

void AppendPiece( std::vector<uint8_t>& out, const LevelBox& box )
{
	out.push_back( uint8_t( box.kind ) );
	out.push_back( 0 );
	out.push_back( 0 );
	out.push_back( 0 );
	AppendPos( out, box.center );
	AppendPos( out, box.halfExtents );
	AppendI32( out, MapQuantize( box.pitch, kMapAngleScale ) );
	AppendI32( out, MapQuantize( box.yaw, kMapAngleScale ) );
	AppendI32( out, MapQuantize( box.roll, kMapAngleScale ) );
	AppendU32( out, box.hull );
}

// A piece as `version` wrote it, checked: what Box3D could not build is refused.
bool ReadPiece( Reader& rd, uint32_t version, const LevelLayout& layout, LevelBox& box, std::string& error, bool level = false )
{
	if ( version >= 4 )
	{
		uint8_t kind = rd.U8();
		rd.U8();
		rd.U8();
		rd.U8();
		const bool surface = kind == uint8_t( ShapeKind::Mesh ) || kind == uint8_t( ShapeKind::HeightField );
		if ( kind > uint8_t( ShapeKind::HeightField ) || ( kind == uint8_t( ShapeKind::Hull ) && version < 5 ) ||
			 ( surface && ( version < 7 || level == false ) ) )
		{
			error = surface ? "a triangle mesh or height field can only be level geometry" : "unknown static shape";
			return false;
		}
		box.kind = ShapeKind( kind );
	}
	box.center = rd.Pos();
	box.halfExtents = rd.Pos();
	box.pitch = MapDequantize( rd.I32(), kMapAngleScale );
	box.yaw = MapDequantize( rd.I32(), kMapAngleScale );
	box.roll = version >= 4 ? MapDequantize( rd.I32(), kMapAngleScale ) : 0.0f;
	box.hull = version >= 5 ? rd.U32() : 0;
	if ( ( box.kind == ShapeKind::Hull && box.hull >= layout.hulls.size() ) || ( box.kind == ShapeKind::Mesh && box.hull >= layout.meshes.size() ) ||
		 ( box.kind == ShapeKind::HeightField && box.hull >= layout.heightFields.size() ) )
	{
		error = "a static names a hull, mesh or height field that is not in the map";
		return false;
	}
	// A box or sphere of no size, a capsule of no radius.
	const b3Vec3 h = box.halfExtents;
	bool boxy = box.kind != ShapeKind::Sphere && box.kind != ShapeKind::Capsule; // (a hull's, a mesh's: its bounds)
	bool solid = boxy ? ( h.x > 0.0f && h.y > 0.0f && h.z > 0.0f ) : ( h.x > 0.0f && h.y >= 0.0f );
	if ( solid == false )
	{
		error = "a static's size is out of range";
		return false;
	}
	return true;
}

// Names reach clients as resource paths (res://maps/<name>.tscn, res://prefabs/<visual>.tscn) and
// they come from the server, so they may not contain anything that walks out of those folders.
bool SafeName( const std::string& name )
{
	for ( char c : name )
	{
		bool allowed = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '-';
		if ( allowed == false )
		{
			return false;
		}
	}
	return true;
}

// Or one with a mod's before it (MOD.NAME: a mod's kind, and how it is drawn): a dot in it, never two
// in a row nor at an end.
bool SafeDottedName( const std::string& name )
{
	std::string undotted = name;
	undotted.erase( std::remove( undotted.begin(), undotted.end(), '.' ), undotted.end() );
	return SafeName( undotted ) && ( name.empty() || ( name.front() != '.' && name.back() != '.' && name.find( ".." ) == std::string::npos ) );
}

} // namespace

void QuantizeLayout( LevelLayout& layout )
{
	for ( LevelBox& box : layout.statics )
	{
		SnapVec( box.center, kMapPositionScale );
		SnapVec( box.halfExtents, kMapPositionScale );
		Snap( box.pitch, kMapAngleScale );
		Snap( box.yaw, kMapAngleScale );
		Snap( box.roll, kMapAngleScale );
	}
	for ( std::vector<LevelBox>& set : layout.shapeSets )
	{
		for ( LevelBox& box : set )
		{
			SnapVec( box.center, kMapPositionScale );
			SnapVec( box.halfExtents, kMapPositionScale );
			Snap( box.pitch, kMapAngleScale );
			Snap( box.yaw, kMapAngleScale );
			Snap( box.roll, kMapAngleScale );
		}
	}
	for ( LevelInstance& instance : layout.instances )
	{
		Snap( instance.roll, kMapAngleScale );
	}
	for ( EntityTemplate& t : layout.templates )
	{
		for ( TemplatePiece& piece : t.pieces )
		{
			SnapVec( piece.position, kMapPositionScale );
			Snap( piece.pitch, kMapAngleScale );
			Snap( piece.yaw, kMapAngleScale );
			Snap( piece.roll, kMapAngleScale );
		}
		t.glue = std::round( std::clamp( t.glue, 0.0f, 1.0e9f ) );
	}
	for ( std::vector<b3Vec3>& hull : layout.hulls )
	{
		for ( b3Vec3& point : hull )
		{
			SnapVec( point, kMapPositionScale );
		}
	}
	for ( LevelPart<LevelMesh>& part : layout.meshes )
	{
		LevelMesh mesh = *part;
		for ( b3Vec3& vertex : mesh.vertices )
		{
			SnapVec( vertex, kMapPositionScale );
		}
		part = std::move( mesh );
	}
	for ( LevelPart<LevelHeightField>& part : layout.heightFields )
	{
		LevelHeightField field = *part;
		SnapVec( field.scale, kMapPositionScale );
		for ( float& height : field.heights )
		{
			Snap( height, kMapPositionScale );
		}
		part = std::move( field );
	}
	for ( LevelProp& prop : layout.props )
	{
		SnapVec( prop.position, kMapPositionScale );
		SnapVec( prop.halfExtents, kMapPositionScale );
		Snap( prop.mass, kMapBodyScale );
		Snap( prop.density, kMapBodyScale );
		Snap( prop.friction, kMapBodyScale );
		Snap( prop.restitution, kMapBodyScale );
		Snap( prop.rolling, kMapBodyScale );
		Snap( prop.drag, kMapBodyScale );
	}
	for ( LevelBody& body : layout.bodies )
	{
		SnapVec( body.feet, kMapPositionScale );
		Snap( body.yaw, kMapAngleScale );
	}
	for ( LevelPlace& place : layout.places )
	{
		SnapVec( place.at, kMapPositionScale );
		Snap( place.yaw, kMapAngleScale );
		Snap( place.radius, kMapPositionScale );
	}
	for ( LevelJoint& joint : layout.joints )
	{
		SnapVec( joint.at, kMapPositionScale );
		SnapVec( joint.to, kMapPositionScale );
		SnapVec( joint.axis, kMapAngleScale );
		Snap( joint.length, kMapPositionScale );
		Snap( joint.stiffness, kMapBodyScale );
	}
	SnapVec( layout.spawnCenter, kMapPositionScale );
	Snap( layout.spawnRadius, kMapPositionScale );
}

size_t MapThings( const LevelLayout& layout )
{
	size_t things = layout.statics.size() + layout.props.size() + layout.bodies.size();
	for ( const LevelInstance& instance : layout.instances )
	{
		const EntityTemplate* t = instance.templateIndex < layout.templates.size() ? &layout.templates[instance.templateIndex] : nullptr;
		things += t == nullptr ? 1 : std::max<size_t>( { t->pieces.size(), t->parts.size() + 1, 1 } );
	}
	return things;
}

bool MapFits( const LevelLayout& layout, size_t bytes, std::string& error )
{
	if ( const size_t things = MapThings( layout ); things > kMapThingLimit )
	{
		error = std::to_string( things ) + " bodies (pieces of the level, props, entities, breakables' pieces), and a map may have " +
				std::to_string( kMapThingLimit ) + ": make many pieces of the level that stand together one mesh (a ConcavePolygonShape3D)";
		return false;
	}
	if ( bytes > kMapByteLimit )
	{
		error = std::to_string( bytes >> 20 ) + " MB, and a map may be " + std::to_string( kMapByteLimit >> 20 ) +
				" MB: its meshes and terrain have more triangles than that holds (a triangle is about 18 bytes, a point of terrain 4)";
		return false;
	}
	return true;
}

void SerializeMap( const LevelLayout& layout, std::vector<uint8_t>& out )
{
	out.clear();
	out.insert( out.end(), kMagic, kMagic + 4 );
	AppendU32( out, kMapVersion );
	AppendU32( out, 0 ); // flags

	std::string name = layout.name.substr( 0, kMapNameLimit );
	AppendU32( out, uint32_t( name.size() ) );
	out.insert( out.end(), name.begin(), name.end() );

	AppendPos( out, layout.spawnCenter );
	AppendI32( out, MapQuantize( layout.spawnRadius, kMapPositionScale ) );

	AppendU32( out, uint32_t( layout.hulls.size() ) );
	for ( const std::vector<b3Vec3>& hull : layout.hulls )
	{
		AppendU32( out, uint32_t( hull.size() ) );
		for ( const b3Vec3& point : hull )
		{
			AppendPos( out, point );
		}
	}

	AppendU32( out, uint32_t( layout.meshes.size() ) );
	for ( const LevelPart<LevelMesh>& part : layout.meshes )
	{
		const LevelMesh& mesh = *part;
		std::vector<uint32_t> differences;
		AppendU32( out, uint32_t( mesh.vertices.size() ) );
		for ( float b3Vec3::* axis : { &b3Vec3::x, &b3Vec3::y, &b3Vec3::z } )
		{
			uint32_t before = 0;
			for ( const b3Vec3& vertex : mesh.vertices )
			{
				const uint32_t value = uint32_t( MapQuantize( vertex.*axis, kMapPositionScale ) );
				differences.push_back( Difference( value, before ) );
				before = value;
			}
		}
		AppendPlanes( out, differences );
		differences.clear();
		AppendU32( out, uint32_t( mesh.indices.size() / 3 ) );
		uint32_t before = 0;
		for ( size_t i = 0; i < mesh.indices.size() / 3 * 3; ++i )
		{
			differences.push_back( Difference( mesh.indices[i], before ) );
			before = mesh.indices[i];
		}
		AppendPlanes( out, differences );
	}
	AppendU32( out, uint32_t( layout.heightFields.size() ) );
	for ( const LevelPart<LevelHeightField>& part : layout.heightFields )
	{
		const LevelHeightField& field = *part;
		AppendU32( out, field.countX );
		AppendU32( out, field.countZ );
		AppendPos( out, field.scale );
		std::vector<uint32_t> heights, differences;
		heights.reserve( field.heights.size() );
		for ( float height : field.heights )
		{
			heights.push_back( uint32_t( MapQuantize( height, kMapPositionScale ) ) );
		}
		differences.reserve( heights.size() );
		for ( size_t i = 0; i < heights.size(); ++i )
		{
			differences.push_back( Difference( heights[i], ExpectedHeight( heights, i % field.countX, i / field.countX, field.countX ) ) );
		}
		AppendPlanes( out, differences );
		uint32_t holes = 0;
		for ( uint8_t hole : field.holes )
		{
			holes += hole != 0 ? 1 : 0;
		}
		AppendU32( out, holes );
		for ( size_t cell = 0; cell < field.holes.size(); ++cell )
		{
			if ( field.holes[cell] != 0 )
			{
				AppendU32( out, uint32_t( cell ) );
			}
		}
	}

	AppendU32( out, uint32_t( layout.statics.size() ) );
	for ( const LevelBox& box : layout.statics )
	{
		AppendPiece( out, box );
	}

	AppendU32( out, uint32_t( layout.shapeSets.size() ) );
	for ( const std::vector<LevelBox>& set : layout.shapeSets )
	{
		AppendU32( out, uint32_t( set.size() ) );
		for ( const LevelBox& box : set )
		{
			AppendPiece( out, box );
		}
	}

	AppendU32( out, uint32_t( layout.props.size() ) );
	for ( const LevelProp& prop : layout.props )
	{
		out.push_back( uint8_t( prop.kind ) );
		out.push_back( 0 );
		out.push_back( 0 );
		out.push_back( 0 );
		AppendPos( out, prop.position );
		AppendPos( out, prop.halfExtents );
		for ( float value : { prop.mass, prop.density, prop.friction, prop.restitution, prop.rolling, prop.drag } )
		{
			AppendI32( out, MapQuantize( value, kMapBodyScale ) );
		}
	}

	AppendU32( out, uint32_t( layout.templates.size() ) );
	for ( const EntityTemplate& t : layout.templates )
	{
		AppendString( out, t.name );
		AppendString( out, t.visual );
		AppendU32( out, uint32_t( t.components.size() ) );
		for ( const AuthoredComponent& component : t.components )
		{
			AppendU32( out, component.id );
			AppendU32( out, uint32_t( component.fields.size() ) );
			for ( const AuthoredField& field : component.fields )
			{
				AppendU32( out, field.id );
				AppendI32( out, field.raw[0] );
				AppendI32( out, field.raw[1] );
				AppendI32( out, field.raw[2] );
			}
		}
		AppendU32( out, t.shapes );
		AppendU32( out, t.look );
		AppendU32( out, uint32_t( t.pieces.size() ) );
		for ( const TemplatePiece& piece : t.pieces )
		{
			AppendU32( out, piece.templateIndex );
			AppendPos( out, piece.position );
			AppendI32( out, MapQuantize( piece.pitch, kMapAngleScale ) );
			AppendI32( out, MapQuantize( piece.yaw, kMapAngleScale ) );
			AppendI32( out, MapQuantize( piece.roll, kMapAngleScale ) );
			AppendU32( out, piece.held ? 1u : 0u );
		}
		AppendU32( out, uint32_t( t.links.size() ) );
		for ( const PieceLink& link : t.links )
		{
			AppendU32( out, link.a );
			AppendU32( out, link.b );
		}
		AppendU32( out, uint32_t( std::clamp( t.glue, 0.0f, 1.0e9f ) + 0.5f ) );
		AppendU32( out, uint32_t( t.parts.size() ) );
		for ( const TemplatePart& part : t.parts )
		{
			AppendString( out, part.kind );
			AppendPos( out, part.position );
			AppendI32( out, MapQuantize( part.pitch, kMapAngleScale ) );
			AppendI32( out, MapQuantize( part.yaw, kMapAngleScale ) );
			AppendI32( out, MapQuantize( part.roll, kMapAngleScale ) );
		}
		AppendU32( out, uint32_t( t.joints.size() ) );
		for ( const TemplateJoint& joint : t.joints )
		{
			AppendU32( out, joint.kind );
			AppendU32( out, joint.a );
			AppendU32( out, joint.b );
			AppendPos( out, joint.at );
			AppendPos( out, joint.to );
			AppendI32( out, MapQuantize( joint.axis.x, kMapAngleScale ) );
			AppendI32( out, MapQuantize( joint.axis.y, kMapAngleScale ) );
			AppendI32( out, MapQuantize( joint.axis.z, kMapAngleScale ) );
			AppendI32( out, MapQuantize( joint.length, kMapPositionScale ) );
			AppendI32( out, MapQuantize( joint.stiffness, kMapPositionScale ) );
			// (A wheel's: where it rides, its spring, how it steers and is driven.)
			for ( float v : { joint.up.x, joint.up.y, joint.up.z, joint.steer } )
			{
				AppendI32( out, MapQuantize( v, kMapAngleScale ) );
			}
			for ( float v : { joint.hertz, joint.damping, joint.travel, joint.torque, joint.topSpeed, joint.radius } )
			{
				AppendI32( out, MapQuantize( v, kMapPositionScale ) );
			}
			AppendU32( out, joint.roles );
		}
	}

	AppendU32( out, uint32_t( layout.instances.size() ) );
	for ( const LevelInstance& instance : layout.instances )
	{
		AppendU32( out, instance.templateIndex );
		AppendPos( out, instance.position );
		AppendI32( out, MapQuantize( instance.pitch, kMapAngleScale ) );
		AppendI32( out, MapQuantize( instance.yaw, kMapAngleScale ) );
		AppendI32( out, MapQuantize( instance.roll, kMapAngleScale ) );
	}

	AppendU32( out, layout.spawnTemplate );

	AppendU32( out, uint32_t( std::min<size_t>( layout.bodies.size(), kMapBodyLimit ) ) );
	for ( size_t i = 0; i < layout.bodies.size() && i < kMapBodyLimit; ++i )
	{
		const LevelBody& body = layout.bodies[i];
		AppendString( out, body.character.substr( 0, kMapNameLimit ) );
		AppendPos( out, body.feet );
		AppendI32( out, MapQuantize( body.yaw, kMapAngleScale ) );
	}

	AppendU32( out, uint32_t( std::min<size_t>( layout.places.size(), kMapPlaceLimit ) ) );
	for ( size_t i = 0; i < layout.places.size() && i < kMapPlaceLimit; ++i )
	{
		const LevelPlace& place = layout.places[i];
		AppendString( out, place.tag.substr( 0, kMapNameLimit ) );
		AppendPos( out, place.at );
		AppendI32( out, MapQuantize( place.yaw, kMapAngleScale ) );
		AppendI32( out, MapQuantize( place.radius, kMapPositionScale ) );
	}

	AppendU32( out, uint32_t( std::min<size_t>( layout.joints.size(), kMapJointLimit ) ) );
	for ( size_t i = 0; i < layout.joints.size() && i < kMapJointLimit; ++i )
	{
		const LevelJoint& joint = layout.joints[i];
		out.push_back( uint8_t( joint.kind ) );
		out.push_back( uint8_t( joint.a.kind ) );
		out.push_back( uint8_t( joint.b.kind ) );
		out.push_back( 0 );
		AppendU32( out, joint.a.index );
		AppendU32( out, joint.b.index );
		AppendPos( out, joint.at );
		AppendPos( out, joint.to );
		for ( float f : { joint.axis.x, joint.axis.y, joint.axis.z } )
		{
			AppendI32( out, MapQuantize( f, kMapAngleScale ) );
		}
		AppendI32( out, MapQuantize( joint.length, kMapPositionScale ) );
		AppendI32( out, MapQuantize( joint.stiffness, kMapBodyScale ) );
	}
}

bool DeserializeMap( const uint8_t* data, size_t size, LevelLayout& out, std::string& error )
{
	if ( data == nullptr || size < 12 || std::memcmp( data, kMagic, 4 ) != 0 )
	{
		error = "not a map file";
		return false;
	}
	if ( size > kMapByteLimit )
	{
		return MapFits( LevelLayout(), size, error );
	}

	Reader rd{ data, size, 4 };
	uint32_t version = rd.U32();
	if ( version < kMapOldestVersion || version > kMapVersion )
	{
		error = "map version " + std::to_string( version ) + ", expected " + std::to_string( kMapOldestVersion ) + " to " +
				std::to_string( kMapVersion );
		return false;
	}
	rd.U32(); // flags

	LevelLayout layout;
	layout.name = rd.Text();
	if ( rd.ok == false || SafeDottedName( layout.name ) == false )
	{
		error = "bad map name";
		return false;
	}

	layout.spawnCenter = rd.Pos();
	layout.spawnRadius = MapDequantize( rd.I32(), kMapPositionScale );

	if ( version >= 5 )
	{
		uint32_t hullCount = rd.U32();
		// The smallest a hull can be is a count and four points.
		if ( rd.ok == false || hullCount > ( size - rd.cursor ) / 52 )
		{
			error = "corrupt hull list";
			return false;
		}
		layout.hulls.reserve( hullCount );
		for ( uint32_t i = 0; i < hullCount; ++i )
		{
			uint32_t pointCount = rd.U32();
			if ( rd.ok == false || pointCount < 4 || pointCount > kMapHullPointLimit || pointCount > ( size - rd.cursor ) / 12 )
			{
				error = "a hull has too few or too many points";
				return false;
			}
			std::vector<b3Vec3> hull( pointCount );
			for ( b3Vec3& point : hull )
			{
				point = rd.Pos();
			}
			if ( MapHullBuilds( hull ) == false )
			{
				error = "a hull's points make no solid (they lie in a plane)";
				return false;
			}
			layout.hulls.push_back( std::move( hull ) );
		}
	}

	if ( version >= 7 )
	{
		uint32_t meshCount = rd.U32();
		if ( rd.ok == false || meshCount > ( size - rd.cursor ) / 8 )
		{
			error = "corrupt mesh list";
			return false;
		}
		for ( uint32_t i = 0; i < meshCount; ++i )
		{
			LevelMesh mesh;
			uint32_t vertexCount = rd.U32();
			if ( rd.ok == false || vertexCount < 3 || vertexCount > kMapMeshVertexLimit || vertexCount > ( size - rd.cursor ) / 12 )
			{
				error = "a mesh has too few or too many vertices";
				return false;
			}
			mesh.vertices.resize( vertexCount );
			if ( version >= 17 )
			{
				const std::vector<uint32_t> differences = rd.Planes( size_t( vertexCount ) * 3 );
				size_t i = 0;
				for ( float b3Vec3::* axis : { &b3Vec3::x, &b3Vec3::y, &b3Vec3::z } )
				{
					uint32_t value = 0;
					for ( b3Vec3& vertex : mesh.vertices )
					{
						value = i < differences.size() ? Undone( differences[i++], value ) : 0u;
						vertex.*axis = MapDequantize( int32_t( value ), kMapPositionScale );
					}
				}
			}
			for ( b3Vec3& vertex : mesh.vertices )
			{
				vertex = version >= 17 ? vertex : rd.Pos();
			}
			uint32_t triangleCount = rd.U32();
			if ( rd.ok == false || triangleCount < 1 || triangleCount > kMapMeshTriangleLimit || triangleCount > ( size - rd.cursor ) / 12 )
			{
				error = "a mesh has no triangles, or too many";
				return false;
			}
			mesh.indices.resize( size_t( triangleCount ) * 3 );
			const std::vector<uint32_t> differences = version >= 17 ? rd.Planes( mesh.indices.size() ) : std::vector<uint32_t>();
			uint32_t before = 0;
			for ( size_t k = 0; k < mesh.indices.size(); ++k )
			{
				uint32_t& index = mesh.indices[k];
				index = version < 17 ? rd.U32() : k < differences.size() ? Undone( differences[k], before ) : 0u;
				before = index;
				if ( index >= vertexCount )
				{
					error = "a mesh's triangle names a vertex it does not have";
					return false;
				}
			}
			layout.meshes.push_back( std::move( mesh ) );
		}
		uint32_t fieldCount = rd.U32();
		if ( rd.ok == false || fieldCount > ( size - rd.cursor ) / 24 )
		{
			error = "corrupt height field list";
			return false;
		}
		for ( uint32_t i = 0; i < fieldCount; ++i )
		{
			LevelHeightField field;
			field.countX = rd.U32();
			field.countZ = rd.U32();
			field.scale = rd.Pos();
			const uint64_t points = uint64_t( field.countX ) * field.countZ;
			if ( rd.ok == false || field.countX < 2 || field.countZ < 2 || field.countX > kMapHeightFieldSideLimit ||
				 field.countZ > kMapHeightFieldSideLimit || points > ( size - rd.cursor ) / 4 || field.scale.x <= 0.0f || field.scale.y <= 0.0f ||
				 field.scale.z <= 0.0f )
			{
				error = "a height field's size is out of range";
				return false;
			}
			field.heights.resize( size_t( points ) );
			if ( version >= 17 )
			{
				std::vector<uint32_t> heights = rd.Planes( size_t( points ) );
				for ( size_t k = 0; k < heights.size(); ++k )
				{
					heights[k] = Undone( heights[k], ExpectedHeight( heights, k % field.countX, k / field.countX, field.countX ) );
					field.heights[k] = MapDequantize( int32_t( heights[k] ), kMapPositionScale );
				}
			}
			for ( size_t k = 0; version < 17 && k < field.heights.size(); ++k )
			{
				field.heights[k] = MapDequantize( rd.I32(), kMapPositionScale );
			}
			const uint32_t cells = ( field.countX - 1 ) * ( field.countZ - 1 );
			uint32_t holes = rd.U32();
			if ( rd.ok == false || holes > cells || holes > ( size - rd.cursor ) / 4 )
			{
				error = "a height field has more holes than cells";
				return false;
			}
			if ( holes > 0 )
			{
				field.holes.assign( cells, 0 );
			}
			for ( uint32_t h = 0; h < holes; ++h )
			{
				uint32_t cell = rd.U32();
				if ( cell >= cells )
				{
					error = "a height field's hole is not one of its cells";
					return false;
				}
				field.holes[cell] = 1;
			}
			layout.heightFields.push_back( std::move( field ) );
		}
	}

	uint32_t staticCount = rd.U32();
	// Each entry is 44 bytes (40 in version 4, 32 before), so a count larger than the remaining
	// bytes is corrupt input.
	const size_t staticBytes = version >= 5 ? 44 : version >= 4 ? 40 : 32;
	if ( rd.ok == false || staticCount > ( size - rd.cursor ) / staticBytes )
	{
		error = "corrupt static list";
		return false;
	}
	layout.statics.reserve( staticCount );
	for ( uint32_t i = 0; i < staticCount; ++i )
	{
		LevelBox box;
		if ( ReadPiece( rd, version, layout, box, error, true ) == false )
		{
			return false;
		}
		layout.statics.push_back( box );
	}

	if ( version >= 6 )
	{
		uint32_t setCount = rd.U32();
		// The smallest a set can be is a count and one piece.
		if ( rd.ok == false || setCount > ( size - rd.cursor ) / 48 )
		{
			error = "corrupt shape set list";
			return false;
		}
		layout.shapeSets.reserve( setCount );
		for ( uint32_t i = 0; i < setCount; ++i )
		{
			uint32_t pieceCount = rd.U32();
			if ( rd.ok == false || pieceCount < 1 || pieceCount > kMapSetPieceLimit || pieceCount > ( size - rd.cursor ) / 44 )
			{
				error = "a body has no shapes, or too many";
				return false;
			}
			std::vector<LevelBox> set( pieceCount );
			for ( LevelBox& box : set )
			{
				if ( ReadPiece( rd, version, layout, box, error ) == false )
				{
					return false;
				}
			}
			layout.shapeSets.push_back( std::move( set ) );
		}
	}

	uint32_t propCount = rd.U32();
	if ( rd.ok == false || propCount > ( size - rd.cursor ) / ( version >= 8 ? 52 : 44 ) )
	{
		error = "corrupt prop list";
		return false;
	}
	layout.props.reserve( propCount );
	for ( uint32_t i = 0; i < propCount; ++i )
	{
		LevelProp prop;
		uint8_t kind = rd.U8();
		rd.U8();
		rd.U8();
		rd.U8();
		if ( kind > uint8_t( ShapeKind::Capsule ) )
		{
			error = "unknown prop shape";
			return false;
		}
		prop.kind = ShapeKind( kind );
		prop.position = rd.Pos();
		prop.halfExtents = rd.Pos();
		prop.mass = MapDequantize( rd.I32(), kMapBodyScale );
		prop.density = MapDequantize( rd.I32(), kMapBodyScale );
		prop.friction = MapDequantize( rd.I32(), kMapBodyScale );
		prop.restitution = MapDequantize( rd.I32(), kMapBodyScale );
		if ( version >= 8 )
		{
			prop.rolling = MapDequantize( rd.I32(), kMapBodyScale );
			prop.drag = MapDequantize( rd.I32(), kMapBodyScale );
		}
		if ( prop.rolling < 0.0f || prop.rolling > 1.0f || prop.drag < 0.0f || prop.drag > 100.0f || prop.mass < 0.0f || prop.mass > 100000.0f || prop.density < 0.001f || prop.density > 100000.0f || prop.friction < 0.0f ||
			 prop.friction > 10.0f || prop.restitution < 0.0f || prop.restitution > 1.0f )
		{
			error = "a prop's body is out of range";
			return false;
		}
		layout.props.push_back( prop );
	}

	uint32_t templateCount = rd.U32();
	// The smallest a template can be is two empty strings and a component count.
	if ( rd.ok == false || templateCount > ( size - rd.cursor ) / 12 )
	{
		error = "corrupt template list";
		return false;
	}
	layout.templates.reserve( templateCount );
	for ( uint32_t i = 0; i < templateCount; ++i )
	{
		EntityTemplate t;
		t.name = rd.Text();
		t.visual = rd.Text();
		if ( rd.ok == false || SafeDottedName( t.name ) == false || SafeDottedName( t.visual ) == false )
		{
			error = "bad template name";
			return false;
		}

		uint32_t componentCount = rd.U32();
		if ( rd.ok == false || componentCount > ( size - rd.cursor ) / 8 )
		{
			error = "corrupt template components";
			return false;
		}
		for ( uint32_t c = 0; c < componentCount; ++c )
		{
			AuthoredComponent component;
			component.id = rd.U32();
			uint32_t fieldCount = rd.U32();
			if ( rd.ok == false || fieldCount > ( size - rd.cursor ) / 16 )
			{
				error = "corrupt template fields";
				return false;
			}
			for ( uint32_t f = 0; f < fieldCount; ++f )
			{
				AuthoredField field;
				field.id = rd.U32();
				field.raw[0] = rd.I32();
				field.raw[1] = rd.I32();
				field.raw[2] = rd.I32();
				component.fields.push_back( field );
			}
			t.components.push_back( std::move( component ) );
		}
		if ( version >= 6 )
		{
			t.shapes = rd.U32();
			t.look = rd.U32();
			if ( t.shapes != kNoShapes && t.shapes >= layout.shapeSets.size() )
			{
				error = "a template names shapes that are not in the map";
				return false;
			}
		}
		if ( version >= 9 )
		{
			uint32_t pieces = rd.U32();
			if ( rd.ok == false || pieces > kMapPieceLimit || pieces > ( size - rd.cursor ) / 28 )
			{
				error = "a template has too many pieces";
				return false;
			}
			for ( uint32_t p = 0; p < pieces; ++p )
			{
				TemplatePiece piece;
				piece.templateIndex = rd.U32();
				piece.position = rd.Pos();
				piece.pitch = MapDequantize( rd.I32(), kMapAngleScale );
				piece.yaw = MapDequantize( rd.I32(), kMapAngleScale );
				piece.roll = MapDequantize( rd.I32(), kMapAngleScale );
				piece.held = version >= 10 && rd.U32() != 0;
				t.pieces.push_back( piece );
			}
			if ( version >= 10 )
			{
				uint32_t links = rd.U32();
				if ( rd.ok == false || links > kMapPieceLinkLimit || links > ( size - rd.cursor ) / 8 )
				{
					error = "a template has too many links between its pieces";
					return false;
				}
				for ( uint32_t l = 0; l < links; ++l )
				{
					uint32_t a = rd.U32();
					uint32_t b = rd.U32();
					if ( rd.ok == false || a >= b || b >= pieces )
					{
						error = "a link between pieces that a template does not have";
						return false;
					}
					t.links.push_back( { uint16_t( a ), uint16_t( b ) } );
				}
			}
			if ( version >= 11 )
			{
				t.glue = float( rd.U32() );
			}
		}
		if ( version >= 15 )
		{
			// Its parts (other kinds, by name) and the joints between its bodies.
			const uint32_t parts = rd.U32();
			if ( rd.ok == false || parts > kMaxTemplateParts )
			{
				error = "a template has too many parts";
				return false;
			}
			for ( uint32_t p = 0; p < parts; ++p )
			{
				TemplatePart part;
				part.kind = rd.Text();
				part.position = rd.Pos();
				part.pitch = MapDequantize( rd.I32(), kMapAngleScale );
				part.yaw = MapDequantize( rd.I32(), kMapAngleScale );
				part.roll = MapDequantize( rd.I32(), kMapAngleScale );
				std::string undottedPart = part.kind;
				undottedPart.erase( std::remove( undottedPart.begin(), undottedPart.end(), '.' ), undottedPart.end() );
				if ( rd.ok == false || part.kind.empty() || SafeName( undottedPart ) == false )
				{
					error = "a template's part names no kind";
					return false;
				}
				t.parts.push_back( part );
			}
			const uint32_t joints = rd.U32();
			if ( rd.ok == false || joints > kMaxTemplateJoints )
			{
				error = "a template has too many joints";
				return false;
			}
			for ( uint32_t j = 0; j < joints; ++j )
			{
				TemplateJoint joint;
				const uint32_t kind = rd.U32();
				const uint32_t a = rd.U32();
				const uint32_t b = rd.U32();
				joint.at = rd.Pos();
				joint.to = rd.Pos();
				joint.axis.x = MapDequantize( rd.I32(), kMapAngleScale );
				joint.axis.y = MapDequantize( rd.I32(), kMapAngleScale );
				joint.axis.z = MapDequantize( rd.I32(), kMapAngleScale );
				joint.length = std::max( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f );
				joint.stiffness = std::max( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f );
				if ( version >= 16 )
				{
					joint.up.x = MapDequantize( rd.I32(), kMapAngleScale );
					joint.up.y = MapDequantize( rd.I32(), kMapAngleScale );
					joint.up.z = MapDequantize( rd.I32(), kMapAngleScale );
					joint.steer = std::clamp( MapDequantize( rd.I32(), kMapAngleScale ), 0.0f, 1.5f );
					joint.hertz = std::clamp( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f, 60.0f );
					joint.damping = std::clamp( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f, 10.0f );
					joint.travel = std::clamp( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f, 2.0f );
					joint.torque = std::clamp( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f, 100000.0f );
					joint.topSpeed = std::clamp( MapDequantize( rd.I32(), kMapPositionScale ), 0.0f, 200.0f );
					joint.radius = std::clamp( MapDequantize( rd.I32(), kMapPositionScale ), 0.01f, 10.0f );
					joint.roles = uint8_t( rd.U32() & 7u );
				}
				if ( rd.ok == false || kind >= uint32_t( BodyJoint::Count ) || a > parts || b > parts || a == b )
				{
					error = "a template's joint is not between two of its bodies";
					return false;
				}
				joint.kind = uint8_t( kind );
				joint.a = uint16_t( a );
				joint.b = uint16_t( b );
				t.joints.push_back( joint );
			}
		}
		// Values this build does not understand are dropped, and the rest is clamped to its range,
		// so a map can never push the simulation outside what the registry allows.
		SanitizeTemplate( t );
		layout.templates.push_back( std::move( t ) );
	}

	// A piece is a template of the map, and never a breakable itself (no breaking twice).
	for ( const EntityTemplate& t : layout.templates )
	{
		for ( const TemplatePiece& piece : t.pieces )
		{
			if ( piece.templateIndex >= layout.templates.size() || layout.templates[piece.templateIndex].pieces.empty() == false )
			{
				error = "a breakable's piece is not a template of the map, or breaks itself";
				return false;
			}
		}
	}

	uint32_t instanceCount = rd.U32();
	if ( rd.ok == false || instanceCount > ( size - rd.cursor ) / ( version >= 6 ? 28 : 24 ) )
	{
		error = "corrupt instance list";
		return false;
	}
	layout.instances.reserve( instanceCount );
	for ( uint32_t i = 0; i < instanceCount; ++i )
	{
		LevelInstance instance;
		instance.templateIndex = rd.U32();
		instance.position = rd.Pos();
		instance.pitch = MapDequantize( rd.I32(), kMapAngleScale );
		instance.yaw = MapDequantize( rd.I32(), kMapAngleScale );
		instance.roll = version >= 6 ? MapDequantize( rd.I32(), kMapAngleScale ) : 0.0f;
		if ( instance.templateIndex >= layout.templates.size() )
		{
			error = "instance refers to a template that is not in the map";
			return false;
		}
		layout.instances.push_back( instance );
	}

	layout.spawnTemplate = rd.U32();
	if ( layout.spawnTemplate != kNoTemplate && layout.spawnTemplate >= layout.templates.size() )
	{
		error = "spawn template is not in the map";
		return false;
	}

	if ( version >= 12 )
	{
		const uint32_t bodyCount = rd.U32();
		if ( rd.ok == false || bodyCount > kMapBodyLimit )
		{
			error = "corrupt body list";
			return false;
		}
		for ( uint32_t i = 0; i < bodyCount && rd.ok; ++i )
		{
			LevelBody body;
			body.character = rd.Text();
			body.feet = rd.Pos();
			body.yaw = MapDequantize( rd.I32(), kMapAngleScale );
			if ( SafeName( body.character ) == false )
			{
				error = "bad character name in the body list";
				return false;
			}
			layout.bodies.push_back( std::move( body ) );
		}
	}

	if ( version >= 13 )
	{
		const uint32_t placeCount = rd.U32();
		if ( rd.ok == false || placeCount > kMapPlaceLimit )
		{
			error = "corrupt place list";
			return false;
		}
		for ( uint32_t i = 0; i < placeCount && rd.ok; ++i )
		{
			LevelPlace place;
			place.tag = rd.Text();
			place.at = rd.Pos();
			place.yaw = MapDequantize( rd.I32(), kMapAngleScale );
			place.radius = MapDequantize( rd.I32(), kMapPositionScale );
			if ( SafeName( place.tag ) == false || std::isfinite( place.radius ) == false || place.radius < 0.0f )
			{
				error = "bad place in the place list";
				return false;
			}
			layout.places.push_back( std::move( place ) );
		}
	}

	if ( version >= 14 )
	{
		const uint32_t jointCount = rd.U32();
		if ( rd.ok == false || jointCount > kMapJointLimit )
		{
			error = "corrupt joint list";
			return false;
		}
		// Each end a body the map made: its index in its list.
		auto valid = [&]( const LevelJointEnd& end ) {
			switch ( end.kind )
			{
				case LevelJointEnd::Kind::Static:
					return end.index < layout.statics.size();
				case LevelJointEnd::Kind::Prop:
					return end.index < layout.props.size();
				case LevelJointEnd::Kind::Instance:
					return end.index < layout.instances.size();
			}
			return false;
		};
		for ( uint32_t i = 0; i < jointCount && rd.ok; ++i )
		{
			LevelJoint joint;
			const uint8_t kind = rd.U8();
			joint.a.kind = LevelJointEnd::Kind( rd.U8() );
			joint.b.kind = LevelJointEnd::Kind( rd.U8() );
			rd.U8();
			joint.a.index = rd.U32();
			joint.b.index = rd.U32();
			joint.at = rd.Pos();
			joint.to = rd.Pos();
			joint.axis.x = MapDequantize( rd.I32(), kMapAngleScale );
			joint.axis.y = MapDequantize( rd.I32(), kMapAngleScale );
			joint.axis.z = MapDequantize( rd.I32(), kMapAngleScale );
			joint.length = MapDequantize( rd.I32(), kMapPositionScale );
			joint.stiffness = MapDequantize( rd.I32(), kMapBodyScale );
			joint.kind = BodyJoint( kind );
			if ( kind >= uint8_t( BodyJoint::Count ) || valid( joint.a ) == false || valid( joint.b ) == false ||
				 ( joint.a.kind == joint.b.kind && joint.a.index == joint.b.index ) || joint.length < 0.0f || joint.stiffness < 0.0f )
			{
				error = "bad joint in the joint list";
				return false;
			}
			layout.joints.push_back( joint );
		}
	}

	if ( rd.ok == false )
	{
		error = "truncated map";
		return false;
	}
	if ( MapFits( layout, size, error ) == false )
	{
		return false;
	}
	out = std::move( layout );
	return true;
}

uint64_t MapHash( const uint8_t* data, size_t size )
{
	return HashBytes( kHashSeed, data, size );
}

bool LoadMapFile( const std::string& path, LevelLayout& out, std::vector<uint8_t>& bytes, std::string& error )
{
	FILE* file = std::fopen( path.c_str(), "rb" );
	if ( file == nullptr )
	{
		error = "cannot open " + path;
		return false;
	}
	bytes.clear();
	uint8_t buffer[4096];
	size_t read = 0;
	while ( ( read = std::fread( buffer, 1, sizeof( buffer ), file ) ) > 0 )
	{
		bytes.insert( bytes.end(), buffer, buffer + read );
	}
	std::fclose( file );
	return DeserializeMap( bytes.data(), bytes.size(), out, error );
}

bool WriteMapFile( const std::string& path, const std::vector<uint8_t>& bytes, std::string& error )
{
	FILE* file = std::fopen( path.c_str(), "wb" );
	if ( file == nullptr )
	{
		error = "cannot write " + path;
		return false;
	}
	size_t written = std::fwrite( bytes.data(), 1, bytes.size(), file );
	std::fclose( file );
	if ( written != bytes.size() )
	{
		error = "short write to " + path;
		return false;
	}
	return true;
}

} // namespace cb
