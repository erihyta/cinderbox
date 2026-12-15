#include "scene_bake.h"

#include "approved_kinds.h"
#include "cinderbox_map_nodes.h" // MapLookNodes
#include "package_cook.h"
#include "scene_values.h"
#include "terrain.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/primitive_mesh.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace godot;

namespace cb::gd
{

using namespace scenes;
using package::Value;
using package::ValueKind;

void LeftOut::Add( const String& node, const String& property, const String& what )
{
	// (Once, however many hold it.)
	const String first = property.get_slice( ": its ", 0 );
	if ( where.insert( { node, first } ).second || said.has( node + String( ": " ) + what ) == false )
	{
		said.push_back( node + String( what.begins_with( "is " ) || what.begins_with( "has " ) ? " " : ": " ) + what );
	}
}

bool IsHudScene( Node* root )
{
	return root != nullptr && ( root->is_class( "CanvasLayer" ) || root->is_class( "Control" ) || root->get_class() == String( "CbPromptLabel" ) );
}

// --- The bake ---------------------------------------------------------------------------------------

uint16_t SceneBaker::Add( package::ChunkKind kind, const Ref<Resource>& of, const std::string& otherwise, std::vector<uint8_t> bytes )
{
	// Named by its file, or by its scene when it is the scene's own (or a file of a name a chunk cannot
	// have, or one another thing has).
	const std::string path = Utf8( of->get_path() );
	const bool plain = path.rfind( "res://", 0 ) == 0 && path.find( "::" ) == std::string::npos && path.size() < package::kMaxChunkName &&
					   std::all_of( path.begin(), path.end(),
									[]( char ch ) {
										return ( ch >= 'a' && ch <= 'z' ) || ( ch >= 'A' && ch <= 'Z' ) || ( ch >= '0' && ch <= '9' ) || ch == '_' || ch == '.' ||
											   ch == '/' || ch == ':' || ch == '-';
									} ) &&
					   std::none_of( m_item.chunks.begin(), m_item.chunks.end(), [&]( const package::Chunk& c ) { return c.kind == kind && c.name == path; } );
	package::Chunk c;
	c.kind = kind;
	c.name = plain ? path : otherwise + std::to_string( m_made.size() );
	c.bytes = std::move( bytes );
	const uint16_t chunk = uint16_t( m_item.chunks.size() );
	m_item.chunks.push_back( std::move( c ) );
	m_made[of->get_instance_id()] = chunk;
	return chunk;
}

bool SceneBaker::PictureChunk( const Ref<Texture2D>& texture, const std::string& scene, uint16_t& chunk, String& why )
{
	if ( auto found = m_made.find( texture->get_instance_id() ); found != m_made.end() )
	{
		chunk = found->second;
		return true;
	}
	package::Texture made;
	if ( PictureFrom( texture->get_image(), made, why ) == false )
	{
		return false;
	}
	chunk = Add( package::ChunkKind::Texture, texture, scene + ":picture", package::EncodeTexture( made ) );
	return true;
}

bool SceneBaker::ImageChunk( const Ref<Image>& image, package::TextureFormat format, const std::string& scene, uint16_t& chunk, String& why )
{
	if ( auto found = m_made.find( image->get_instance_id() ); found != m_made.end() )
	{
		chunk = found->second;
		return true;
	}
	package::Texture made;
	if ( ImageFrom( image, format, made, why ) == false )
	{
		return false;
	}
	std::vector<uint8_t> bytes = package::EncodeTexture( made );
	if ( bytes.size() > package::kMaxChunkBytes )
	{
		why = "an image of more than " + String::num_int64( int64_t( package::kMaxChunkBytes >> 20 ) ) + " MB, packed";
		return false;
	}
	chunk = Add( package::ChunkKind::Texture, image, scene + ":image", std::move( bytes ) );
	return true;
}

bool SceneBaker::PartChunk( const Ref<PackedScene>& part, const std::string& scene, uint16_t& chunk, PackedStringArray& left, String& why )
{
	if ( auto found = m_made.find( part->get_instance_id() ); found != m_made.end() )
	{
		chunk = found->second;
		return true;
	}
	Node* root = part->instantiate();
	if ( root == nullptr )
	{
		why = "a scene with nothing in it";
		return false;
	}
	LeftOut missed;
	const bool baked = Bake( root, scene + ":part" + std::to_string( m_made.size() ), package::SceneUse::Part, missed, why );
	memdelete( root );
	left.append_array( missed.said );
	if ( baked )
	{
		chunk = uint16_t( m_item.chunks.size() - 1 );
		m_made[part->get_instance_id()] = chunk;
	}
	return baked;
}

bool SceneBaker::MeshChunk( const Ref<Mesh>& mesh, const std::string& scene, uint16_t& chunk, PackedStringArray& left, String& why )
{
	if ( auto found = m_made.find( mesh->get_instance_id() ); found != m_made.end() )
	{
		chunk = found->second;
		return true;
	}
	package::Mesh made;
	if ( MeshFrom( mesh, made, left, why ) == false )
	{
		return false;
	}
	chunk = Add( package::ChunkKind::Mesh, mesh, scene + ":mesh", package::EncodeMesh( made ) );
	return true;
}

namespace
{

// Whether a resource is written as it says itself: one Godot's lists say all of. A mesh is so when it is
// one of Godot's shapes on the approved list; any other is its arrays.
bool SaysItself( Object* resource, package::SceneUse use )
{
	return Object::cast_to<Mesh>( resource ) == nullptr ||
		   ( Object::cast_to<PrimitiveMesh>( resource ) != nullptr && package::ApprovedFor( Utf8( resource->get_class() ), use ) != nullptr );
}

// How a node is treated: the list's way, but that another kind's scene under a kind's (a part of one of
// several bodies, its own entity) is left.
package::Treat TreatOf( Node* node, Node* root, package::SceneUse use )
{
	// (A map's entities are the map's: each is drawn where its body is, by the node it is here.)
	if ( node != root && use != package::SceneUse::Map && ( node->is_class( "CbEntity" ) || node->is_class( "CbCharacter" ) ) )
	{
		return package::Treat::Leave;
	}
	const package::ApprovedKind* kind = package::ApprovedFor( Utf8( node->get_class() ), use );
	return kind != nullptr ? kind->treat : package::Treat::Build;
}

// The nodes of a scene under one of them. (A terrain makes nodes of its own under it, nobody's.)
std::vector<Node*> Under( Node* node )
{
	std::vector<Node*> out;
	for ( int c = 0; c < node->get_child_count( false ); ++c )
	{
		if ( Node* child = node->get_child( c, false ); terrain::Is( node ) == false || child->get_owner() != nullptr )
		{
			out.push_back( child );
		}
	}
	return out;
}

// Those that are in its scene's bake. (What sits in a socket in the editor is a preview.)
std::vector<Node*> Kept( Node* node, Node* root, package::SceneUse use )
{
	std::vector<Node*> out = Under( node );
	out.erase( std::remove_if( out.begin(), out.end(),
							   [&]( Node* child ) { return node->is_class( "CbSocket" ) || TreatOf( child, root, use ) == package::Treat::Leave; } ),
			   out.end() );
	return out;
}

package::NodeBase BaseOf( Node* node )
{
	return node->is_class( "Node3D" )	 ? package::NodeBase::Node3D
		   : node->is_class( "Control" ) ? package::NodeBase::Control
		   : node->is_class( "Node2D" )	 ? package::NodeBase::Node2D
										 : package::NodeBase::Node;
}
const char* const kBases[] = { "Node", "Node3D", "Control", "Node2D" };

// Whether the game puts such a scene's root where it wants it (a HUD's, a map's, are where they are).
bool PutByTheGame( package::SceneUse use )
{
	return use == package::SceneUse::Look || use == package::SceneUse::Character;
}

} // namespace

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
	// `only`: those the kind of that name has too (a place's).
	std::vector<package::Property> PropertiesOf( Object* object, const String& node, const String& of, int depth, const char* only = nullptr )
	{
		std::vector<package::Property> out;
		const Plain& plain = PlainOf( object->get_class() );
		const std::string kind = Utf8( object->get_class() );
		for ( const auto& [name, value] : StoredOf( object ) )
		{
			if ( package::Dropped( kind, Utf8( name ) ) )
			{
				continue; // (not its look)
			}
			if ( only != nullptr && PlainOf( only ).known.count( name ) == 0 )
			{
				continue;
			}
			// (Only what it has by default: an entry of a list it grows by has no other to be like.)
			if ( plain.object != nullptr && plain.known.count( name ) != 0 )
			{
				const Variant was = plain.object->get( name );
				const bool objects = value.get_type() == Variant::OBJECT || was.get_type() == Variant::OBJECT;
				if ( objects ? Same( value, was ) : value.get_type() == was.get_type() && value == was )
				{
					continue;
				}
			}
			else if ( value.get_type() == Variant::NIL || ( value.get_type() == Variant::OBJECT && static_cast<Object*>( value ) == nullptr ) )
			{
				continue; // (nobody gave it one: a shader's value is the shader's own, a surface's material the mesh's)
			}
			package::Property p;
			String why;
			if ( auto* image = Object::cast_to<Image>( value ) )
			{
				bool drop = false;
				uint16_t chunk = 0;
				const package::TextureFormat format = terrain::FormatOf( object, name, Ref<Image>( image ), drop );
				if ( drop == false && m_baker.ImageChunk( Ref<Image>( image ), format, m_name, chunk, why ) )
				{
					p.name = Named( name );
					p.value.kind = ValueKind::Chunk;
					p.value.whole = chunk;
					out.push_back( std::move( p ) );
				}
				else if ( drop == false )
				{
					m_left.Add( node, of.is_empty() ? name : of, "its " + ( of.is_empty() ? name : of + String( ": its " ) + name ) + " (" + why + ")" );
				}
				continue;
			}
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
				if ( v.is_typed() && v.get_typed_builtin() == Variant::TRANSFORM3D )
				{
					to.kind = ValueKind::Transform3Ds;
					to.floats.reserve( size_t( v.size() ) * 12 );
					for ( int64_t i = 0; i < v.size(); ++i )
					{
						const Transform3D t = v[i];
						for ( int row = 0; row < 3; ++row )
						{
							to.floats.insert( to.floats.end(), { float( t.basis[row].x ), float( t.basis[row].y ), float( t.basis[row].z ) } );
						}
						to.floats.insert( to.floats.end(), { float( t.origin.x ), float( t.origin.y ), float( t.origin.z ) } );
					}
					return Finite( to, why );
				}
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
			if ( m_baker.PictureChunk( Ref<Texture2D>( Object::cast_to<Texture2D>( resource ) ), m_name, chunk, why ) == false )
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
			if ( auto* mesh = Object::cast_to<Mesh>( resource ); SaysItself( resource, scene.use ) == false )
			{
				if ( ArraysOf( mesh, r, node, property, why ) == false )
				{
					m_resources.erase( id );
					return false;
				}
			}
			else if ( auto* part = Object::cast_to<PackedScene>( resource ) )
			{
				uint16_t chunk = 0;
				PackedStringArray missed;
				if ( scene.use == package::SceneUse::Part )
				{
					why = "a scene in a scene in a resource";
				}
				if ( why.is_empty() == false || m_baker.PartChunk( Ref<PackedScene>( part ), m_name, chunk, missed, why ) == false )
				{
					m_resources.erase( id );
					return false;
				}
				for ( const String& what : missed )
				{
					m_left.Add( node, property, "its " + property + ": " + what );
				}
				r.kind = Named( "PackedScene" );
				package::Property p;
				p.name = Named( "nodes" );
				p.value.kind = ValueKind::Chunk;
				p.value.whole = chunk;
				r.properties.push_back( std::move( p ) );
			}
			else if ( resource->get_class() == String( "Shader" ) && OursNamed( resource->get_path() ).is_empty() == false )
			{
				// (One of the game's own shaders: by its name. Another's text is kept, and not built.)
				r.kind = Named( "Shader" );
				package::Property p;
				p.name = Named( "name" );
				p.value.kind = ValueKind::Text;
				p.value.text = Utf8( OursNamed( resource->get_path() ) );
				r.properties.push_back( std::move( p ) );
			}
			else
			{
				r.kind = Named( resource->get_class() );
				r.properties = PropertiesOf( resource, node, property, -1 );
			}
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

private:
	static String OursNamed( const String& path )
	{
		for ( const char* folder : kShaderFolders )
		{
			if ( path.begins_with( folder ) && path.ends_with( ".gdshader" ) )
			{
				return path.substr( String( folder ).length() ).trim_suffix( ".gdshader" );
			}
		}
		return String();
	}

	// A mesh as its arrays (a mesh chunk) and its surfaces' materials.
	bool ArraysOf( Mesh* mesh, package::SceneResource& r, const String& node, const String& property, String& why )
	{
		uint16_t chunk = 0;
		PackedStringArray missed;
		if ( m_baker.MeshChunk( Ref<Mesh>( mesh ), m_name, chunk, missed, why ) == false )
		{
			return false;
		}
		for ( const String& what : missed )
		{
			m_left.Add( node, property, "its " + property + ": " + what );
		}
		r.kind = Named( "ArrayMesh" );
		package::Property arrays;
		arrays.name = Named( "_surfaces" );
		arrays.value.kind = ValueKind::Chunk;
		arrays.value.whole = chunk;
		r.properties.push_back( std::move( arrays ) );
		for ( int32_t s = 0; s < mesh->get_surface_count(); ++s )
		{
			package::Property p;
			if ( const Ref<Material> material = mesh->surface_get_material( s );
				 material.is_valid() && ValueOf( material, p.value, node, property + String( ": its material" ), why ) )
			{
				p.name = Named( "surface_" + String::num_int64( s ) + "/material" );
				r.properties.push_back( std::move( p ) );
			}
		}
		if ( auto* own = Object::cast_to<ArrayMesh>( mesh ); own != nullptr && own->get_custom_aabb() != AABB() )
		{
			package::Property p;
			p.name = Named( "custom_aabb" );
			if ( ValueOf( own->get_custom_aabb(), p.value, node, property, why ) )
			{
				r.properties.push_back( std::move( p ) );
			}
		}
		why = String();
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

bool SceneBaker::Bake( Node* root, const std::string& name, package::SceneUse use, LeftOut& left, String& why, const Besides& besides )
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
		const int depth = order[i].depth + 1;
		for ( Node* child : Kept( order[i].node, root, use ) )
		{
			order.push_back( { child, uint32_t( i ), depth } );
		}
	}
	if ( order.size() > package::kMaxSceneNodes )
	{
		why = "more than " + String::num_int64( package::kMaxSceneNodes ) + " nodes";
		return false;
	}
	// A map's entities and its breakables' pieces: their numbers, by which the baked map names how each is
	// drawn (EntityTemplate::look). The game finds them by the number, whatever of the scene it shows.
	std::map<const Node*, int64_t> looks;
	if ( use == package::SceneUse::Map )
	{
		std::vector<Node3D*> found;
		MapLookNodes( root, found );
		for ( Node3D* look : found )
		{
			looks.emplace( look, int64_t( looks.size() ) );
		}
	}
	std::set<std::pair<uint32_t, std::string>> taken;
	std::vector<String> paths; // (as they are built: a name no file can have is another there)
	for ( const Walk& w : order )
	{
		package::SceneNode n;
		// (A node code made may have a name no file can: "@Label@2".)
		n.name = Utf8( w.node->get_name() );
		n.name = package::NodeNameFits( n.name ) ? n.name : Utf8( String( w.node->get_name() ).validate_node_name() );
		n.name = package::NodeNameFits( n.name ) ? n.name : std::string( "Node" );
		while ( taken.insert( { w.parent, n.name } ).second == false )
		{
			n.name += "2";
		}
		const String path = w.node == root ? String( "." ) : w.parent == 0 ? FromUtf8( n.name ) : paths[w.parent] + String( "/" ) + FromUtf8( n.name );
		paths.push_back( path );
		if ( w.node->get_script().get_type() != Variant::NIL )
		{
			left.Add( path, "script", "has a script: packages carry none" );
		}
		n.base = BaseOf( w.node );
		const bool place = TreatOf( w.node, root, use ) == package::Treat::Place;
		n.kind = writer.Named( w.node->get_class() );
		n.parent = w.parent;
		n.properties = writer.PropertiesOf( w.node, path, String(), w.depth, place ? kBases[size_t( n.base )] : nullptr );
		if ( auto look = looks.find( w.node ); look != looks.end() )
		{
			package::Property p;
			p.name = writer.Named( "cinderbox/look" );
			p.value.kind = ValueKind::Int;
			p.value.whole = look->second;
			n.properties.push_back( std::move( p ) );
		}
		if ( terrain::Is( w.node ) && TreatOf( w.node, root, use ) == package::Treat::Build )
		{
			String cannot;
			Array regions;
			for ( const Ref<Resource>& region : terrain::RegionsOf( w.node, cannot ) )
			{
				regions.push_back( region );
			}
			package::Property p;
			if ( cannot.is_empty() && writer.ValueOf( regions, p.value, path, "regions", cannot ) )
			{
				p.name = writer.Named( terrain::kRegions );
				n.properties.push_back( std::move( p ) );
			}
			if ( cannot.is_empty() == false )
			{
				left.Add( path, "regions", "has no ground: " + cannot );
			}
			if ( Object* material = w.node->get( "material" ); material != nullptr && bool( material->get( "shader_override_enabled" ) ) )
			{
				left.Add( path, "material", "its material's shader_override (a shader of your own: the game has Terrain3D's)" );
			}
		}
		if ( w.node == root && PutByTheGame( use ) )
		{
			// (Where a look's root is, is where the game puts it.)
			n.properties.erase( std::remove_if( n.properties.begin(), n.properties.end(),
												[&]( const package::Property& p ) { return writer.scene.names[p.name] == "transform"; } ),
								n.properties.end() );
		}
		for ( size_t i = 0; w.node == root && i < besides.size(); ++i )
		{
			package::Property p;
			String cannot;
			if ( writer.ValueOf( besides[i].second, p.value, path, besides[i].first, cannot ) )
			{
				p.name = writer.Named( "cinderbox/" + besides[i].first );
				n.properties.push_back( std::move( p ) );
			}
			else
			{
				left.Add( path, besides[i].first, "its " + besides[i].first + " (" + cannot + ")" );
			}
		}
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

Node* Rebuilt( Node* root, const String& path, package::SceneUse use, LeftOut& left, String& why, package::Package* read, const Besides& besides )
{
	package::Package made, back;
	made.mod = "scene";
	SceneBaker baker( made );
	if ( root == nullptr || baker.Bake( root, Utf8( path ), use, left, why, besides ) == false )
	{
		return nullptr;
	}
	std::vector<uint8_t> bytes;
	std::string refused;
	if ( package::Cook( made, bytes, refused, &back ) == false )
	{
		why = FromUtf8( refused );
		return nullptr;
	}
	Node* built = BuildBaked( back, back.chunks.size() - 1, &left );
	if ( read != nullptr )
	{
		*read = std::move( back );
	}
	return built;
}

// --- The scene against what is built from it --------------------------------------------------------

PackedStringArray CompareBaked( Node* scene, Node* built, package::SceneUse use, const LeftOut& left )
{
	PackedStringArray out;
	std::function<void( Node*, Node* )> compare = [&]( Node* a, Node* b ) {
		const String path = a == scene ? String( "." ) : String( built->get_path_to( b ) );
		const bool skipped = left.where.count( { path, String() } ) != 0;
		const bool place = TreatOf( a, scene, use ) == package::Treat::Place;
		if ( ( skipped == false && place == false && a->get_class() != b->get_class() ) ||
			 ( a->get_name() != b->get_name() && package::NodeNameFits( Utf8( a->get_name() ) ) ) )
		{
			out.push_back( path + String( ": " ) + a->get_class() + String( " " ) + a->get_name() + String( " built as " ) + b->get_class() + String( " " ) +
						   b->get_name() );
			return;
		}
		if ( skipped == false )
		{
			std::map<String, std::pair<Variant, Variant>> values;
			for ( const auto& [name, value] : StoredOf( b ) )
			{
				values[name] = { a->get( name ), value };
			}
			for ( const auto& [name, value] : StoredOf( a ) )
			{
				if ( place == false )
				{
					values[name] = { value, b->get( name ) };
				}
			}
			for ( const auto& [name, pair] : values )
			{
				String where;
				// (A file one of our nodes names is, built, where the game has it.)
				const bool file = a->get_class().begins_with( "Cb" ) && String( pair.first ).begins_with( "res://" ) && String( pair.second ).begins_with( "res://" );
				const bool placed = a == scene && PutByTheGame( use ) && name == String( "transform" );
				const bool dropped = package::Dropped( Utf8( a->get_class() ), Utf8( name ) );
				if ( left.where.count( { path, name } ) == 0 && dropped == false && file == false && placed == false && Same( pair.first, pair.second, &where ) == false )
				{
					out.push_back( path + String( ": " ) + name + ( where.is_empty() ? String() : " (" + where + ")" ) + String( " is " ) + String( pair.first ) +
								   String( ", built " ) + String( pair.second ) );
				}
			}
		}
		if ( skipped == false && terrain::Is( a ) && left.where.count( { path, "regions" } ) == 0 )
		{
			terrain::Compare( a, b, path, out );
		}
		const std::vector<Node*> kept = Kept( a, scene, use ), made = Under( b );
		if ( kept.size() != made.size() )
		{
			out.push_back( path + String( ": " ) + String::num_int64( int64_t( kept.size() ) ) + String( " children, built " ) +
						   String::num_int64( int64_t( made.size() ) ) );
			return;
		}
		for ( size_t i = 0; i < kept.size(); ++i )
		{
			compare( kept[i], made[i] );
		}
	};
	compare( scene, built );
	return out;
}

} // namespace cb::gd
