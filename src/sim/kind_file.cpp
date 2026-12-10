#include "kind_file.h"

#include "map.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace cb
{

namespace
{

const char* const kShapeNames[] = { "box", "sphere", "capsule", "hull" };
const char* const kJointNames[] = { "weld", "rope", "spring", "hinge", "pivot", "nocollide", "wheel" };

// A kind's name, MOD.NAME, each a map's name.
bool KindName( const std::string& name );

// A name's characters (a map's: letters, digits, _ and -).
bool Plain( const std::string& name )
{
	if ( name.empty() || name.size() > kMapNameLimit )
	{
		return false;
	}
	for ( char c : name )
	{
		if ( ( c >= 'a' && c <= 'z' ) == false && ( c >= 'A' && c <= 'Z' ) == false && ( c >= '0' && c <= '9' ) == false && c != '_' && c != '-' )
		{
			return false;
		}
	}
	return true;
}

std::string Number( float v )
{
	char text[32];
	std::snprintf( text, sizeof( text ), "%.6f", double( v ) );
	return text;
}

bool ReadFloat( std::istringstream& in, float& out )
{
	std::string word;
	if ( !( in >> word ) )
	{
		return false;
	}
	char* end = nullptr;
	out = std::strtof( word.c_str(), &end );
	return end != nullptr && *end == '\0' && std::isfinite( out ) && std::fabs( out ) <= kMapPositionLimit;
}

bool KindName( const std::string& name )
{
	const size_t dot = name.find( '.' );
	return dot != std::string::npos && Plain( name.substr( 0, dot ) ) && Plain( name.substr( dot + 1 ) );
}

} // namespace

std::string KindText( const LevelKind& kind, const std::string& scene )
{
	const EntityTemplate& t = kind.kind;
	std::string text = "cinderbox_kind 1\n";
	text += "# The kind " + t.name + ", baked from its scene (" + scene + "): its body as the server makes it. Edit the scene and bake again.\n";
	text += "kind " + t.name + "\n";
	text += "visual " + t.visual + "\n";
	if ( kind.motions )
	{
		text += "motions\n";
	}
	for ( const AuthoredComponent& c : t.components )
	{
		const ComponentDef* def = FindComponent( c.id );
		if ( def == nullptr )
		{
			continue;
		}
		text += std::string( "component " ) + def->name;
		for ( const AuthoredField& f : c.fields )
		{
			const FieldDef* field = def->Field( f.id );
			if ( field == nullptr )
			{
				continue;
			}
			text += std::string( " " ) + field->name;
			const int values = field->type == FieldType::Vec3 ? 3 : 1;
			for ( int i = 0; i < values; ++i )
			{
				const bool whole = field->type == FieldType::Int || field->type == FieldType::Bool || field->type == FieldType::Enum;
				text += " " + ( whole ? std::to_string( f.raw[i] ) : Number( MapDequantize( f.raw[i], kMapPositionScale ) ) );
			}
		}
		text += "\n";
	}
	for ( const LevelBox& box : kind.shapes )
	{
		const int k = int( box.kind );
		if ( k < 0 || k > int( ShapeKind::Hull ) )
		{
			continue;
		}
		text += std::string( "shape " ) + kShapeNames[k];
		for ( float v : { box.center.x, box.center.y, box.center.z, box.halfExtents.x, box.halfExtents.y, box.halfExtents.z, box.pitch, box.yaw, box.roll } )
		{
			text += " " + Number( v );
		}
		if ( box.kind == ShapeKind::Hull && box.hull < kind.hulls.size() )
		{
			text += " points";
			for ( const b3Vec3& p : kind.hulls[box.hull] )
			{
				text += " " + Number( p.x ) + " " + Number( p.y ) + " " + Number( p.z );
			}
		}
		text += "\n";
	}
	// Its parts (other kinds, made with it), and the joints between its bodies (0 its own, k part k).
	for ( const TemplatePart& part : t.parts )
	{
		text += "part " + part.kind;
		for ( float v : { part.position.x, part.position.y, part.position.z, part.pitch, part.yaw, part.roll } )
		{
			text += " " + Number( v );
		}
		text += "\n";
	}
	for ( const TemplateJoint& joint : t.joints )
	{
		if ( joint.kind >= uint8_t( BodyJoint::Count ) )
		{
			continue;
		}
		text += std::string( "joint " ) + kJointNames[joint.kind] + " " + std::to_string( joint.a ) + " " + std::to_string( joint.b );
		for ( float v : { joint.at.x, joint.at.y, joint.at.z, joint.to.x, joint.to.y, joint.to.z, joint.axis.x, joint.axis.y, joint.axis.z, joint.length,
						  joint.stiffness } )
		{
			text += " " + Number( v );
		}
		if ( joint.kind == uint8_t( BodyJoint::Wheel ) )
		{
			// (A wheel's: up(3), hertz, damping, travel, steer, its roles, torque, top speed, radius.)
			for ( float v : { joint.up.x, joint.up.y, joint.up.z, joint.hertz, joint.damping, joint.travel, joint.steer } )
			{
				text += " " + Number( v );
			}
			text += " " + std::to_string( joint.roles );
			for ( float v : { joint.torque, joint.topSpeed, joint.radius } )
			{
				text += " " + Number( v );
			}
		}
		text += "\n";
	}
	return text;
}

bool ReadKind( const std::string& text, LevelKind& out, std::string& error )
{
	out = LevelKind{};
	std::istringstream lines( text );
	std::string line;
	int number = 0;
	bool header = false;
	auto fail = [&]( const std::string& why ) {
		error = "line " + std::to_string( number ) + ": " + why;
		return false;
	};
	while ( std::getline( lines, line ) )
	{
		number += 1;
		if ( line.empty() == false && line.back() == '\r' )
		{
			line.pop_back();
		}
		if ( line.empty() || line[0] == '#' )
		{
			continue;
		}
		std::istringstream in( line );
		std::string key;
		in >> key;
		if ( header == false )
		{
			std::string version;
			in >> version;
			if ( key != "cinderbox_kind" || version != "1" )
			{
				return fail( "not a kind's file (cinderbox_kind 1)" );
			}
			header = true;
			continue;
		}
		if ( key == "kind" )
		{
			// MOD.NAME: each a map's name.
			in >> out.kind.name;
			if ( KindName( out.kind.name ) == false )
			{
				return fail( "a kind is named MOD.NAME (props.crate)" );
			}
		}
		else if ( key == "visual" )
		{
			in >> out.kind.visual;
			if ( Plain( out.kind.visual ) == false )
			{
				return fail( "its look is a scene of the mod's prefabs, by its name (crate)" );
			}
		}
		else if ( key == "motions" )
		{
			out.motions = true;
		}
		else if ( key == "component" )
		{
			std::string name;
			in >> name;
			const ComponentDef* def = FindComponent( name );
			if ( def == nullptr )
			{
				return fail( "no component " + name );
			}
			AuthoredComponent c;
			c.id = def->Id();
			std::string fieldName;
			while ( in >> fieldName )
			{
				const FieldDef* field = def->Field( Fnv32( fieldName.c_str() ) );
				if ( field == nullptr )
				{
					return fail( name + " has no field " + fieldName );
				}
				AuthoredField f;
				f.id = field->Id();
				const int values = field->type == FieldType::Vec3 ? 3 : 1;
				for ( int i = 0; i < values; ++i )
				{
					float v = 0.0f;
					if ( ReadFloat( in, v ) == false )
					{
						return fail( name + "." + fieldName + ": a number" );
					}
					const bool whole = field->type == FieldType::Int || field->type == FieldType::Bool || field->type == FieldType::Enum;
					f.raw[i] = whole ? int32_t( std::lround( std::clamp( v, field->min, field->max ) ) )
									 : MapQuantize( std::clamp( v, field->min, field->max ), kMapPositionScale );
				}
				c.fields.push_back( f );
			}
			out.kind.components.push_back( std::move( c ) );
		}
		else if ( key == "shape" )
		{
			std::string kind;
			in >> kind;
			LevelBox box;
			int k = -1;
			for ( int i = 0; i < 4; ++i )
			{
				k = kind == kShapeNames[i] ? i : k;
			}
			float v[9];
			for ( float& x : v )
			{
				if ( k < 0 || ReadFloat( in, x ) == false )
				{
					return fail( "shape box|sphere|capsule|hull, its centre, its half size and its turn (pitch, yaw, roll)" );
				}
			}
			box.kind = ShapeKind( k );
			box.center = { v[0], v[1], v[2] };
			box.halfExtents = { v[3], v[4], v[5] };
			box.pitch = v[6];
			box.yaw = v[7];
			box.roll = v[8];
			if ( box.halfExtents.x <= 0.0f || box.halfExtents.y < 0.0f || box.halfExtents.z < 0.0f )
			{
				return fail( "a shape's half size: more than nothing" );
			}
			if ( box.kind == ShapeKind::Hull )
			{
				std::string word;
				std::vector<b3Vec3> points;
				float x, y, z;
				if ( !( in >> word ) || word != "points" )
				{
					return fail( "a hull's points: points X Y Z ..." );
				}
				while ( ReadFloat( in, x ) && ReadFloat( in, y ) && ReadFloat( in, z ) )
				{
					points.push_back( { x, y, z } );
				}
				if ( points.size() < 4 || points.size() > kMapHullPointLimit || MapHullBuilds( points ) == false )
				{
					return fail( "a hull of 4 to " + std::to_string( kMapHullPointLimit ) + " points, not all in a plane" );
				}
				box.hull = uint32_t( out.hulls.size() );
				out.hulls.push_back( std::move( points ) );
			}
			out.shapes.push_back( box );
			if ( out.shapes.size() > kMapSetPieceLimit )
			{
				return fail( "more than " + std::to_string( kMapSetPieceLimit ) + " shapes" );
			}
		}
		else if ( key == "part" )
		{
			// part MOD.NAME X Y Z PITCH YAW ROLL: another kind, made with it, where it is in its frame.
			TemplatePart part;
			float v[6];
			in >> part.kind;
			for ( float& x : v )
			{
				if ( ReadFloat( in, x ) == false )
				{
					return fail( "part MOD.NAME, where it is (x y z) and how it is turned (pitch yaw roll)" );
				}
			}
			if ( KindName( part.kind ) == false )
			{
				return fail( "a part names a kind: MOD.NAME (props.wheel)" );
			}
			part.position = { v[0], v[1], v[2] };
			part.pitch = v[3];
			part.yaw = v[4];
			part.roll = v[5];
			out.kind.parts.push_back( part );
			if ( out.kind.parts.size() > kMaxTemplateParts )
			{
				return fail( "more than " + std::to_string( kMaxTemplateParts ) + " parts" );
			}
		}
		else if ( key == "joint" )
		{
			// joint KIND A B AT(3) TO(3) AXIS(3) LENGTH STIFFNESS: between two of its bodies (0 its own,
			// k its part k), in its frame.
			TemplateJoint joint;
			std::string kind;
			int a = -1, b = -1;
			in >> kind >> a >> b;
			int k = -1;
			for ( int i = 0; i < int( BodyJoint::Count ); ++i )
			{
				k = kind == kJointNames[i] ? i : k;
			}
			float v[11];
			for ( float& x : v )
			{
				if ( k < 0 || ReadFloat( in, x ) == false )
				{
					return fail( "joint weld|rope|spring|hinge|pivot|nocollide|wheel A B, where (x y z), to (x y z), its axis (x y z), length, stiffness" );
				}
			}
			const int parts = int( out.kind.parts.size() );
			if ( a < 0 || b < 0 || a > parts || b > parts || a == b )
			{
				return fail( "a joint is between two of its bodies: 0 its own, k its part k (its parts come before its joints)" );
			}
			joint.kind = uint8_t( k );
			joint.a = uint16_t( a );
			joint.b = uint16_t( b );
			joint.at = { v[0], v[1], v[2] };
			joint.to = { v[3], v[4], v[5] };
			joint.axis = { v[6], v[7], v[8] };
			joint.length = std::max( v[9], 0.0f );
			joint.stiffness = std::max( v[10], 0.0f );
			if ( k == int( BodyJoint::Wheel ) )
			{
				float w[7], x[3];
				int roles = 0;
				for ( float& one : w )
				{
					if ( ReadFloat( in, one ) == false )
					{
						return fail( "a wheel's joint: its up (x y z), hertz, damping, travel, steer, its roles, torque, top speed, radius" );
					}
				}
				in >> roles;
				for ( float& one : x )
				{
					if ( ReadFloat( in, one ) == false )
					{
						return fail( "a wheel's joint: its up (x y z), hertz, damping, travel, steer, its roles, torque, top speed, radius" );
					}
				}
				joint.up = { w[0], w[1], w[2] };
				joint.hertz = std::clamp( w[3], 0.0f, 60.0f );
				joint.damping = std::clamp( w[4], 0.0f, 10.0f );
				joint.travel = std::clamp( w[5], 0.0f, 2.0f );
				joint.steer = std::clamp( w[6], 0.0f, 1.5f );
				joint.roles = uint8_t( roles & 7 );
				joint.torque = std::clamp( x[0], 0.0f, 100000.0f );
				joint.topSpeed = std::clamp( x[1], 0.0f, 200.0f );
				joint.radius = std::clamp( x[2], 0.01f, 10.0f );
			}
			out.kind.joints.push_back( joint );
			if ( out.kind.joints.size() > kMaxTemplateJoints )
			{
				return fail( "more than " + std::to_string( kMaxTemplateJoints ) + " joints" );
			}
		}
		else
		{
			return fail( "\"" + key + "\": kind, visual, motions, component, shape, part or joint" );
		}
	}
	if ( header == false || out.kind.name.empty() || out.kind.visual.empty() || out.shapes.empty() )
	{
		error = "a kind's file names its kind and its look, and has a shape";
		return false;
	}
	return true;
}

uint32_t AddKind( LevelLayout& map, const LevelKind& kind )
{
	for ( const EntityTemplate& t : map.templates )
	{
		if ( t.name == kind.kind.name )
		{
			return kNoTemplate;
		}
	}
	std::vector<LevelBox> shapes = kind.shapes;
	for ( LevelBox& box : shapes )
	{
		if ( box.kind == ShapeKind::Hull )
		{
			box.hull = uint32_t( map.hulls.size() + box.hull );
		}
	}
	map.hulls.insert( map.hulls.end(), kind.hulls.begin(), kind.hulls.end() );
	map.shapeSets.push_back( std::move( shapes ) );
	EntityTemplate t = kind.kind;
	t.shapes = uint32_t( map.shapeSets.size() - 1 );
	t.look = kNoLook;
	map.templates.push_back( std::move( t ) );
	return uint32_t( map.templates.size() - 1 );
}

} // namespace cb
