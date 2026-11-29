#include "look_cook.h"

#include "anim_set.h"
#include "pose.h" // (CinderboxSkeleton holds a PoseEvaluator)
#include "cinderbox_character.h" // CbSocket, CbHitbox
#include "cinderbox_item_look.h" // CbItem::CarryFrameUnder
#include "cinderbox_skeleton.h"
#include "cinderbox_motion.h"	 // CbMotionSet
#include "cue_rules.h"

#include <godot_cpp/classes/area3d.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/cpu_particles3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/bone_attachment3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/marker3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

using namespace godot;

namespace cb::gd
{

namespace item = cb::item;

namespace
{

// Where `node` is in `ancestor`'s frame (identity for the node itself).
Transform3D InFrameOf( const Node* ancestor, Node* node )
{
	Transform3D out;
	for ( Node* n = node; n != nullptr && n != ancestor; n = n->get_parent() )
	{
		if ( auto* spatial = Object::cast_to<Node3D>( n ) )
		{
			out = spatial->get_transform() * out;
		}
	}
	return out;
}

bool ShownUnder( const Node* root, Node* node )
{
	for ( Node* n = node; n != nullptr; n = n->get_parent() )
	{
		if ( auto* spatial = Object::cast_to<Node3D>( n ); spatial != nullptr && spatial->is_visible() == false )
		{
			return false;
		}
		if ( n == root )
		{
			break;
		}
	}
	return true;
}

std::array<float, 12> ToArray( const Transform3D& t )
{
	return { float( t.basis.rows[0].x ), float( t.basis.rows[0].y ), float( t.basis.rows[0].z ), float( t.basis.rows[1].x ),
			 float( t.basis.rows[1].y ), float( t.basis.rows[1].z ), float( t.basis.rows[2].x ), float( t.basis.rows[2].y ),
			 float( t.basis.rows[2].z ), float( t.origin.x ),		 float( t.origin.y ),		 float( t.origin.z ) };
}

Transform3D FromArray( const std::array<float, 12>& a )
{
	return Transform3D( Basis( a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8] ), Vector3( a[9], a[10], a[11] ) );
}

std::string Utf8( const String& s )
{
	return std::string( s.utf8().get_data() );
}

// The material fields of item_format.h's list, which are Godot's own property names (E4), and their
// kinds: colours are four numbers (an rgb field writes three of them), the rest one.
const item::MaterialField kFieldList[] = {
	item::MaterialField::AlbedoColor,	  item::MaterialField::Metallic,		 item::MaterialField::Roughness,
	item::MaterialField::EmissionEnabled, item::MaterialField::Emission,		 item::MaterialField::EmissionEnergy,
	item::MaterialField::Transparency,	  item::MaterialField::AlphaScissor,	 item::MaterialField::ShadingMode,
	item::MaterialField::CullMode,		  item::MaterialField::BillboardMode,	 item::MaterialField::VertexColorAlbedo,
	item::MaterialField::NoDepthTest,	  item::MaterialField::RenderPriority,	 item::MaterialField::NormalEnabled,
	item::MaterialField::NormalScale,
};

// A field's range, as the reader takes it (item_format.cpp's list).
void RangeOf( item::MaterialField field, float& lo, float& hi )
{
	switch ( field )
	{
		case item::MaterialField::EmissionEnergy:
			lo = 0, hi = 1000;
			break;
		case item::MaterialField::Transparency:
			lo = 0, hi = 4;
			break;
		case item::MaterialField::ShadingMode:
		case item::MaterialField::CullMode:
			lo = 0, hi = 2;
			break;
		case item::MaterialField::BillboardMode:
			lo = 0, hi = 3;
			break;
		case item::MaterialField::RenderPriority:
			lo = -128, hi = 127;
			break;
		case item::MaterialField::NormalScale:
			lo = -16, hi = 16;
			break;
		default:
			lo = 0, hi = 1;
			break;
	}
}

bool NumbersOf( const Variant& v, std::array<float, 4>& out )
{
	switch ( v.get_type() )
	{
		case Variant::COLOR:
		{
			const Color c = v;
			out = { float( c.r ), float( c.g ), float( c.b ), float( c.a ) };
			return true;
		}
		case Variant::BOOL:
			out = { bool( v ) ? 1.0f : 0.0f, 0, 0, 0 };
			return true;
		case Variant::INT:
			out = { float( int64_t( v ) ), 0, 0, 0 };
			return true;
		case Variant::FLOAT:
			out = { float( double( v ) ), 0, 0, 0 };
			return true;
		default:
			return false;
	}
}

Variant ValueOf( const Variant& like, const std::array<float, 4>& n, bool rgb )
{
	switch ( like.get_type() )
	{
		case Variant::COLOR:
			return Color( n[0], n[1], n[2], rgb ? 1.0f : n[3] );
		case Variant::BOOL:
			return n[0] != 0.0f;
		case Variant::INT:
			return int64_t( std::lround( n[0] ) );
		default:
			return double( n[0] );
	}
}

// What a material's properties are when nobody set them.
Ref<StandardMaterial3D>& FreshSlot()
{
	static Ref<StandardMaterial3D> fresh; // (let go in cooked_looks::Clear, before Godot is)
	return fresh;
}

const Ref<StandardMaterial3D>& Fresh()
{
	Ref<StandardMaterial3D>& fresh = FreshSlot();
	if ( fresh.is_null() )
	{
		fresh.instantiate();
	}
	return fresh;
}

} // namespace

bool RulesDoSomething( const String& text )
{
	PackedStringArray errors;
	for ( const cue::Rule& rule : cue::ParseRules( text, errors ) )
	{
		if ( rule.type != "motion" )
		{
			return true;
		}
	}
	return false;
}

// --- Cooking --------------------------------------------------------------------------------------

uint16_t LookCooker::MeshChunk( const Ref<Mesh>& mesh, const std::string& base, const String& where, PackedStringArray& leftOut, bool skin )
{
	if ( mesh.is_null() )
	{
		return item::kNoChunk;
	}
	if ( auto found = m_meshes.find( int64_t( mesh->get_instance_id() ) ); found != m_meshes.end() )
	{
		return found->second;
	}
	item::Mesh cooked;
	RenderingServer* rs = RenderingServer::get_singleton();
	for ( int32_t s = 0; s < mesh->get_surface_count(); ++s )
	{
		const Dictionary surface = rs->mesh_get_surface( mesh->get_rid(), s );
		if ( int64_t( surface.get( "primitive", int64_t( Mesh::PRIMITIVE_TRIANGLES ) ) ) != int64_t( Mesh::PRIMITIVE_TRIANGLES ) )
		{
			leftOut.push_back( where + String( ": its mesh is not of triangles" ) );
			return item::kNoChunk;
		}
		const Array arrays = mesh->surface_get_arrays( s );
		const PackedVector3Array positions = arrays[Mesh::ARRAY_VERTEX];
		const int64_t n = positions.size();
		if ( n == 0 || n > int64_t( item::kMaxSurfaceVertices ) )
		{
			leftOut.push_back( where + String( ": a surface of " ) + String::num_int64( n ) + String( " vertices" ) );
			return item::kNoChunk;
		}
		item::Surface out;
		out.vertexCount = uint32_t( n );
		for ( const Vector3& p : positions )
		{
			out.positions.insert( out.positions.end(), { float( p.x ), float( p.y ), float( p.z ) } );
		}
		if ( arrays[Mesh::ARRAY_NORMAL].get_type() == Variant::PACKED_VECTOR3_ARRAY )
		{
			const PackedVector3Array normals = arrays[Mesh::ARRAY_NORMAL];
			if ( normals.size() == n )
			{
				out.format |= item::kHasNormals;
				for ( const Vector3& v : normals )
				{
					out.normals.insert( out.normals.end(), { float( v.x ), float( v.y ), float( v.z ) } );
				}
			}
		}
		if ( arrays[Mesh::ARRAY_TANGENT].get_type() == Variant::PACKED_FLOAT32_ARRAY )
		{
			const PackedFloat32Array tangents = arrays[Mesh::ARRAY_TANGENT];
			if ( tangents.size() == 4 * n )
			{
				out.format |= item::kHasTangents;
				out.tangents.assign( tangents.ptr(), tangents.ptr() + tangents.size() );
			}
		}
		for ( int which : { int( Mesh::ARRAY_TEX_UV ), int( Mesh::ARRAY_TEX_UV2 ) } )
		{
			if ( arrays[which].get_type() == Variant::PACKED_VECTOR2_ARRAY )
			{
				const PackedVector2Array uv = arrays[which];
				if ( uv.size() == n )
				{
					std::vector<float>& to = which == Mesh::ARRAY_TEX_UV ? out.uv : out.uv2;
					out.format |= which == Mesh::ARRAY_TEX_UV ? item::kHasUv : item::kHasUv2;
					for ( const Vector2& v : uv )
					{
						to.insert( to.end(), { float( v.x ), float( v.y ) } );
					}
				}
			}
		}
		if ( arrays[Mesh::ARRAY_COLOR].get_type() == Variant::PACKED_COLOR_ARRAY )
		{
			const PackedColorArray colors = arrays[Mesh::ARRAY_COLOR];
			if ( colors.size() == n )
			{
				out.format |= item::kHasColors;
				for ( const Color& c : colors )
				{
					out.colors.insert( out.colors.end(), { float( c.r ), float( c.g ), float( c.b ), float( c.a ) } );
				}
			}
		}
		const PackedInt32Array bones = arrays[Mesh::ARRAY_BONES].get_type() == Variant::PACKED_INT32_ARRAY ? PackedInt32Array( arrays[Mesh::ARRAY_BONES] ) : PackedInt32Array();
		const PackedFloat32Array weights =
			arrays[Mesh::ARRAY_WEIGHTS].get_type() == Variant::PACKED_FLOAT32_ARRAY ? PackedFloat32Array( arrays[Mesh::ARRAY_WEIGHTS] ) : PackedFloat32Array();
		if ( bones.size() > 0 && skin == false )
		{
			leftOut.push_back( where + String( ": its mesh is skinned, to no skeleton of the look's" ) );
		}
		else if ( bones.size() > 0 && ( bones.size() != 4 * n || weights.size() != 4 * n ) )
		{
			leftOut.push_back( where + String( ": its mesh has 8 bone weights a vertex (4 are cooked)" ) );
		}
		else if ( bones.size() > 0 )
		{
			out.format |= item::kHasSkin;
			for ( int32_t b : bones )
			{
				out.bones.push_back( uint16_t( std::clamp( b, 0, int32_t( item::kMaxBones ) - 1 ) ) );
				cooked.boneCount = std::max<uint16_t>( cooked.boneCount, uint16_t( std::clamp( b + 1, 0, int32_t( item::kMaxBones ) ) ) );
			}
			out.weights.assign( weights.ptr(), weights.ptr() + weights.size() );
		}
		for ( int custom : { int( Mesh::ARRAY_CUSTOM0 ), int( Mesh::ARRAY_CUSTOM1 ), int( Mesh::ARRAY_CUSTOM2 ), int( Mesh::ARRAY_CUSTOM3 ) } )
		{
			if ( arrays[custom].get_type() != Variant::NIL )
			{
				leftOut.push_back( where + String( ": its mesh's custom arrays" ) );
				break;
			}
		}
		if ( arrays[Mesh::ARRAY_INDEX].get_type() == Variant::PACKED_INT32_ARRAY )
		{
			const PackedInt32Array indices = arrays[Mesh::ARRAY_INDEX];
			for ( int32_t i : indices )
			{
				out.indices.push_back( uint32_t( i ) );
			}
		}
		if ( out.indices.empty() && n % 3 != 0 )
		{
			leftOut.push_back( where + String( ": a surface whose vertices are not triangles" ) );
			return item::kNoChunk;
		}
		float lo[3] = { INFINITY, INFINITY, INFINITY }, hi[3] = { -INFINITY, -INFINITY, -INFINITY };
		for ( int64_t v = 0; v < n; ++v )
		{
			for ( int k = 0; k < 3; ++k )
			{
				lo[k] = std::min( lo[k], out.positions[size_t( 3 * v + k )] );
				hi[k] = std::max( hi[k], out.positions[size_t( 3 * v + k )] );
			}
		}
		out.aabb = { lo[0], lo[1], lo[2], hi[0], hi[1], hi[2] };
		cooked.surfaces.push_back( std::move( out ) );
		if ( cooked.surfaces.size() >= item::kMaxSurfaces )
		{
			break;
		}
	}
	if ( cooked.surfaces.empty() )
	{
		leftOut.push_back( where + String( ": its mesh has no surface" ) );
		return item::kNoChunk;
	}
	if ( mesh->surface_get_blend_shape_arrays( 0 ).size() > 0 )
	{
		leftOut.push_back( where + String( ": its mesh has blend shapes" ) );
	}
	item::Chunk chunk;
	chunk.kind = item::ChunkKind::Mesh;
	chunk.name = base + "/mesh" + std::to_string( m_count++ );
	chunk.bytes = item::EncodeMesh( cooked );
	const uint16_t index = uint16_t( m_item.chunks.size() );
	m_item.chunks.push_back( std::move( chunk ) );
	m_meshes[int64_t( mesh->get_instance_id() )] = index;
	return index;
}

uint16_t LookCooker::MaterialChunk( const Ref<Material>& material, const std::string& base, const String& where, PackedStringArray& leftOut )
{
	if ( material.is_null() )
	{
		return item::kNoChunk;
	}
	if ( auto found = m_materials.find( int64_t( material->get_instance_id() ) ); found != m_materials.end() )
	{
		return found->second;
	}
	auto* standard = Object::cast_to<StandardMaterial3D>( material.ptr() );
	if ( standard == nullptr || material->get_class() != String( "StandardMaterial3D" ) )
	{
		leftOut.push_back( where + String( ": a " ) + material->get_class() + String( " (a look's materials are StandardMaterial3D's)" ) );
		m_materials[int64_t( material->get_instance_id() )] = item::kNoChunk;
		return item::kNoChunk;
	}
	const Ref<StandardMaterial3D>& fresh = Fresh();
	item::Material cooked;
	std::set<String> mapped;
	for ( item::MaterialField field : kFieldList )
	{
		const String name = item::MaterialFieldName( field );
		mapped.insert( name );
		const Variant value = standard->get( name );
		if ( value == fresh->get( name ) )
		{
			continue;
		}
		item::MaterialValue cookedValue;
		cookedValue.field = field;
		if ( NumbersOf( value, cookedValue.numbers ) == false )
		{
			continue;
		}
		float lo, hi;
		RangeOf( field, lo, hi );
		const size_t channels = value.get_type() == Variant::COLOR ? ( field == item::MaterialField::Emission ? 3 : 4 ) : 1;
		for ( size_t c = 0; c < channels; ++c )
		{
			float& v = cookedValue.numbers[c];
			if ( std::isfinite( v ) == false || v < lo || v > hi )
			{
				leftOut.push_back( where + String( ": its material's " ) + name + String( " is past " ) + String::num( hi ) );
				v = std::isfinite( v ) ? std::clamp( v, lo, hi ) : lo;
			}
		}
		cooked.fields.push_back( cookedValue );
	}
	// Every other property as a fresh material has it, or it is not drawn as the scene has it.
	for ( const String& resource : { "resource_local_to_scene", "resource_name", "resource_path", "resource_scene_unique_id", "script" } )
	{
		mapped.insert( resource );
	}
	const TypedArray<Dictionary> properties = standard->get_property_list();
	for ( int64_t i = 0; i < properties.size(); ++i )
	{
		const Dictionary property = properties[i];
		const String name = property.get( "name", "" );
		if ( ( int64_t( property.get( "usage", 0 ) ) & PROPERTY_USAGE_STORAGE ) == 0 || mapped.count( name ) != 0 )
		{
			continue;
		}
		if ( standard->get( name ) != fresh->get( name ) )
		{
			leftOut.push_back( where + String( ": its material's " ) + name );
		}
	}
	item::Chunk chunk;
	chunk.kind = item::ChunkKind::Material;
	chunk.name = base + "/material" + std::to_string( m_count++ );
	chunk.bytes = item::EncodeMaterial( cooked );
	const uint16_t index = uint16_t( m_item.chunks.size() );
	m_item.chunks.push_back( std::move( chunk ) );
	m_materials[int64_t( material->get_instance_id() )] = index;
	return index;
}

void LookCooker::Cook( Node* root, const std::string& name, PackedStringArray& leftOut )
{
	item::Look look;
	look.carried = ToArray( CbItem::CarryFrameUnder( root ) );
	PackedStringArray left;
	// A part a node, parents first (in the scene's order); what is the simulation's is no part of the
	// look (its body's shapes, its motions); what a look cannot hold is left out, with what is under it.
	std::function<void( Node*, int, Node* )> walk = [&]( Node* n, int parent, Node* parentNode ) {
		const String path = n == root ? String( "." ) : String( root->get_path_to( n ) );
		if ( n != root && n->get_script().get_type() != Variant::NIL )
		{
			left.push_back( path + String( " has a script" ) );
			return;
		}
		if ( Object::cast_to<CollisionShape3D>( n ) != nullptr || Object::cast_to<Area3D>( n ) != nullptr ||
			 Object::cast_to<CbMotionSet>( n ) != nullptr )
		{
			return; // (the simulation's)
		}
		if ( auto* rules = Object::cast_to<CbRules>( n ) )
		{
			if ( RulesDoSomething( rules->SheetText() ) )
			{
				left.push_back( path + String( " reacts or predicts" ) );
			}
			return;
		}
		item::Part part;
		part.name = Utf8( n->get_name() );
		part.parent = int16_t( parent );
		if ( auto* spatial = Object::cast_to<Node3D>( n ) )
		{
			part.visible = spatial->is_visible();
		}
		if ( auto* mi = Object::cast_to<MeshInstance3D>( n ) )
		{
			Ref<Mesh> mesh = mi->get_mesh();
			const std::string base = name;
			const uint16_t meshChunk = MeshChunk( mesh, base, path, left );
			if ( meshChunk != item::kNoChunk )
			{
				part.kind = item::PartKind::Mesh;
				part.mesh = meshChunk;
				part.castShadow = uint8_t( std::clamp<int64_t>( int64_t( mi->get_cast_shadows_setting() ), 0, 3 ) );
				part.layers = std::max<uint32_t>( 1u, mi->get_layer_mask() & 0xFFFFFu );
				const Ref<Material> all = mi->get_material_override();
				const int32_t surfaces = std::min<int32_t>( mesh->get_surface_count(), int32_t( item::kMaxSurfaces ) );
				for ( int32_t s = 0; s < surfaces; ++s )
				{
					Ref<Material> material = all.is_valid() ? all : mi->get_surface_override_material( s );
					material = material.is_valid() ? material : mesh->surface_get_material( s );
					part.materials.push_back( MaterialChunk( material, base, path, left ) );
				}
				// (Trailing defaults are the mesh's own: the same.)
				while ( part.materials.empty() == false && part.materials.back() == item::kNoChunk )
				{
					part.materials.pop_back();
				}
			}
			if ( mi->get_material_overlay().is_valid() )
			{
				left.push_back( path + String( " has a material overlay" ) );
			}
			if ( mi->get_transparency() != 0.0f || mi->get_visibility_range_end() != 0.0f || mi->get_skin().is_valid() )
			{
				left.push_back( path + String( ": its transparency, visibility range or skin" ) );
			}
		}
		else if ( auto* bone = Object::cast_to<BoneAttachment3D>( n ) )
		{
			part.kind = item::PartKind::Bone;
			part.bone = Utf8( bone->get_bone_name() );
		}
		else if ( n != root && Object::cast_to<Marker3D>( n ) == nullptr && n->get_class() != String( "Node3D" ) && n->get_class() != String( "Node" ) )
		{
			left.push_back( path + String( " (" ) + n->get_class() + String( ")" ) );
			return;
		}
		// Its place in its parent part's frame (as the scene's nodes have it, any node between too).
		part.transform = ToArray( n == root ? Transform3D() : InFrameOf( parentNode, n ) );
		const int index = int( look.parts.size() );
		look.parts.push_back( std::move( part ) );
		for ( int i = 0; i < n->get_child_count(); ++i )
		{
			walk( n->get_child( i ), index, n );
		}
	};
	walk( root, -1, nullptr );
	look.complete = left.is_empty();
	item::Chunk chunk;
	chunk.kind = item::ChunkKind::Look;
	chunk.name = name;
	chunk.bytes = item::EncodeLook( look );
	m_item.chunks.push_back( std::move( chunk ) );
	for ( const String& line : left )
	{
		leftOut.push_back( String::utf8( name.c_str() ) + String( ": " ) + line );
	}
}

namespace
{

// A part's name as a look holds it: letters, digits, _, - and spaces (a node's other characters
// become _, and the look says so).
std::string PartNameOf( const String& name, PackedStringArray& left, const String& path )
{
	std::string out = Utf8( name ).substr( 0, item::kMaxName );
	bool changed = out.empty();
	for ( char& c : out )
	{
		const bool fits = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '-' || c == ' ';
		changed |= fits == false;
		c = fits ? c : '_';
	}
	if ( out.empty() )
	{
		out = "_";
	}
	if ( changed )
	{
		left.push_back( path + String( ": its name, as " ) + String::utf8( out.c_str() ) );
	}
	return out;
}

int BoneNamed( const std::vector<CharacterLook::Bone>& bones, const String& name )
{
	for ( size_t b = 0; b < bones.size(); ++b )
	{
		if ( bones[b].name == name )
		{
			return int( b );
		}
	}
	return -1;
}

bool IsEffect( Node* n )
{
	return Object::cast_to<GPUParticles3D>( n ) != nullptr || Object::cast_to<CPUParticles3D>( n ) != nullptr ||
		   Object::cast_to<Light3D>( n ) != nullptr || Object::cast_to<AudioStreamPlayer3D>( n ) != nullptr;
}

CinderboxSkeleton* FindDriver( Node* n )
{
	if ( auto* found = Object::cast_to<CinderboxSkeleton>( n ) )
	{
		return found;
	}
	for ( int i = 0; i < n->get_child_count(); ++i )
	{
		if ( CinderboxSkeleton* found = FindDriver( n->get_child( i ) ) )
		{
			return found;
		}
	}
	return nullptr;
}

} // namespace

void LookCooker::CookCharacter( Node* root, const std::string& name, const CharacterLook& scene, PackedStringArray& leftOut )
{
	item::Look look;
	look.character = true;
	item::Character& body = look.body;
	PackedStringArray left;
	// What is not cooked yet: its effects, and its animations' tracks into them and into its items.
	for ( const CharacterLook::Effect& effect : scene.Effects() )
	{
		left.push_back( effect.name + String( " (an effect: cooked from M302)" ) );
	}
	if ( scene.Tracks().is_valid() )
	{
		left.push_back( "its animations' tracks into its effects and items (cooked from M302)" );
	}
	CinderboxSkeleton* driver = FindDriver( root );
	Skeleton3D* target = nullptr;
	if ( driver != nullptr )
	{
		body.poseInRoot = ToArray( InFrameOf( root, driver ) );
		body.driver = uint8_t( ( driver->get_retarget() ? item::Character::kRetarget : 0 ) | ( driver->get_use_slot_color() ? item::Character::kSlotColor : 0 ) );
		const Color c = driver->get_body_color();
		body.bodyColor = { std::clamp( float( c.r ), 0.0f, 1.0f ), std::clamp( float( c.g ), 0.0f, 1.0f ), std::clamp( float( c.b ), 0.0f, 1.0f ),
						   std::clamp( float( c.a ), 0.0f, 1.0f ) };
		target = driver->get_skeleton_path().is_empty() ? nullptr : Object::cast_to<Skeleton3D>( driver->get_node_or_null( driver->get_skeleton_path() ) );
		if ( target == nullptr && driver->get_draw_bone_boxes() )
		{
			body.driver |= item::Character::kBoneBoxes;
		}
	}
	if ( target != nullptr )
	{
		const int count = std::min( target->get_bone_count(), int( item::kMaxBones ) );
		for ( int b = 0; b < count; ++b )
		{
			item::Bone bone;
			bone.name = Utf8( target->get_bone_name( b ) ).substr( 0, item::kMaxName );
			bone.parent = int16_t( target->get_bone_parent( b ) );
			bone.rest = ToArray( target->get_bone_rest( b ) );
			bone.pose = ToArray( Transform3D( Basis( target->get_bone_pose_rotation( b ) ) * Basis::from_scale( target->get_bone_pose_scale( b ) ),
											  target->get_bone_pose_position( b ) ) );
			body.bones.push_back( std::move( bone ) );
		}
		if ( target->get_bone_count() > count )
		{
			left.push_back( String( "its skeleton's bones past " ) + String::num_int64( count ) );
		}
	}
	const std::string base = name;
	std::function<void( Node*, int, Node* )> walk = [&]( Node* n, int parent, Node* parentNode ) {
		const String path = n == root ? String( "." ) : String( root->get_path_to( n ) );
		if ( Object::cast_to<CbHitbox>( n ) != nullptr || Object::cast_to<CollisionShape3D>( n ) != nullptr || IsEffect( n ) )
		{
			return; // (the simulation's, baked; or an effect, said above)
		}
		item::Part part;
		part.name = PartNameOf( n->get_name(), left, path );
		part.parent = int16_t( parent );
		part.transform = ToArray( n == root ? Transform3D() : InFrameOf( parentNode, n ) );
		if ( auto* spatial = Object::cast_to<Node3D>( n ) )
		{
			part.visible = spatial->is_visible();
		}
		auto* socket = n != root ? Object::cast_to<CbSocket>( n ) : nullptr;
		if ( socket != nullptr )
		{
			// (What sits in a socket in the editor is a preview: not cooked.)
			part.kind = item::PartKind::Socket;
			part.bone = Utf8( socket->get_bone() ).substr( 0, item::kMaxName );
			look.parts.push_back( std::move( part ) );
			return;
		}
		if ( auto* mi = Object::cast_to<MeshInstance3D>( n ); mi != nullptr && mi->get_mesh().is_valid() )
		{
			Ref<Mesh> mesh = mi->get_mesh();
			Node* skinnedTo = mi->get_skeleton_path().is_empty() ? nullptr : mi->get_node_or_null( mi->get_skeleton_path() );
			const bool skinned = target != nullptr && skinnedTo == target;
			const uint16_t meshChunk = MeshChunk( mesh, base, path, left, skinned );
			if ( meshChunk != item::kNoChunk )
			{
				part.kind = item::PartKind::Mesh;
				part.mesh = meshChunk;
				part.castShadow = uint8_t( std::clamp<int64_t>( int64_t( mi->get_cast_shadows_setting() ), 0, 3 ) );
				part.layers = std::max<uint32_t>( 1u, mi->get_layer_mask() & 0xFFFFFu );
				const Ref<Material> all = mi->get_material_override();
				for ( int32_t s = 0; s < std::min<int32_t>( mesh->get_surface_count(), int32_t( item::kMaxSurfaces ) ); ++s )
				{
					Ref<Material> material = all.is_valid() ? all : mi->get_surface_override_material( s );
					material = material.is_valid() ? material : mesh->surface_get_material( s );
					part.materials.push_back( MaterialChunk( material, base, path, left ) );
				}
				while ( part.materials.empty() == false && part.materials.back() == item::kNoChunk )
				{
					part.materials.pop_back();
				}
				// Binds only for a mesh whose arrays name bones (its chunk's first u16: how many).
				const std::vector<uint8_t>& encoded = m_item.chunks[meshChunk].bytes;
				const bool hasBones = encoded.size() >= 2 && ( encoded[0] | ( encoded[1] << 8 ) ) != 0;
				if ( skinned && hasBones )
				{
					part.skinned = true;
					Ref<Skin> skin = mi->get_skin();
					if ( skin.is_valid() )
					{
						for ( int i = 0; i < skin->get_bind_count(); ++i )
						{
							const StringName bindName = skin->get_bind_name( i );
							const int bone = String( bindName ).is_empty() ? skin->get_bind_bone( i ) : target->find_bone( bindName );
							part.bindBones.push_back( uint16_t( std::clamp( bone, 0, int( body.bones.size() ) - 1 ) ) );
							part.bindPoses.push_back( ToArray( skin->get_bind_pose( i ) ) );
							if ( bone < 0 || bone >= int( body.bones.size() ) )
							{
								left.push_back( path + String( ": a bind to a bone its skeleton has not" ) );
							}
						}
					}
					else
					{
						// (As Godot makes one from the skeleton's rest.)
						for ( int b = 0; b < int( body.bones.size() ); ++b )
						{
							part.bindBones.push_back( uint16_t( b ) );
							part.bindPoses.push_back( ToArray( target->get_bone_global_rest( b ).affine_inverse() ) );
						}
					}
				}
			}
			if ( mi->get_material_overlay().is_valid() || mi->get_transparency() != 0.0f || mi->get_visibility_range_end() != 0.0f )
			{
				left.push_back( path + String( ": its material overlay, transparency or visibility range" ) );
			}
		}
		else if ( auto* attachment = Object::cast_to<BoneAttachment3D>( n ) )
		{
			part.kind = item::PartKind::Bone;
			part.bone = Utf8( attachment->get_bone_name() ).substr( 0, item::kMaxName );
		}
		const int index = int( look.parts.size() );
		if ( n == target )
		{
			body.skeletonPart = uint16_t( index );
		}
		look.parts.push_back( std::move( part ) );
		for ( int i = 0; i < n->get_child_count() && look.parts.size() < item::kMaxParts; ++i )
		{
			walk( n->get_child( i ), index, n );
		}
	};
	walk( root, -1, nullptr );
	look.complete = left.is_empty();
	item::Chunk chunk;
	chunk.kind = item::ChunkKind::Look;
	chunk.name = name;
	chunk.bytes = item::EncodeLook( look );
	m_item.chunks.push_back( std::move( chunk ) );
	for ( const String& line : left )
	{
		leftOut.push_back( String::utf8( name.c_str() ) + String( ": " ) + line );
	}
}

std::unique_ptr<anim::AnimSet> AnimSetOfItem( const item::Item& item, const std::string& name, std::string& error )
{
	const std::string folder = "characters/" + name + "/";
	std::string warnings;
	return anim::AnimSet::Load(
		[&]( const std::string& file, std::string& out ) {
			for ( const item::Chunk& chunk : item.chunks )
			{
				if ( ( chunk.kind == item::ChunkKind::SimCfg || chunk.kind == item::ChunkKind::Ozz ) && chunk.name == folder + file )
				{
					out.assign( chunk.bytes.begin(), chunk.bytes.end() );
					return true;
				}
			}
			return false;
		},
		name, error, warnings );
}

// --- Building -------------------------------------------------------------------------------------

Ref<ArrayMesh> BuildMesh( const item::Mesh& mesh )
{
	Ref<ArrayMesh> out;
	out.instantiate();
	for ( const item::Surface& s : mesh.surfaces )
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
		if ( s.format & item::kHasNormals )
		{
			PackedVector3Array normals;
			normals.resize( n );
			for ( int64_t v = 0; v < n; ++v )
			{
				normals.set( v, Vector3( s.normals[size_t( 3 * v )], s.normals[size_t( 3 * v + 1 )], s.normals[size_t( 3 * v + 2 )] ) );
			}
			arrays[Mesh::ARRAY_NORMAL] = normals;
		}
		if ( s.format & item::kHasTangents )
		{
			PackedFloat32Array tangents;
			tangents.resize( int64_t( s.tangents.size() ) );
			std::copy( s.tangents.begin(), s.tangents.end(), tangents.ptrw() );
			arrays[Mesh::ARRAY_TANGENT] = tangents;
		}
		for ( int which : { int( Mesh::ARRAY_TEX_UV ), int( Mesh::ARRAY_TEX_UV2 ) } )
		{
			const std::vector<float>& from = which == Mesh::ARRAY_TEX_UV ? s.uv : s.uv2;
			if ( s.format & ( which == Mesh::ARRAY_TEX_UV ? item::kHasUv : item::kHasUv2 ) )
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
		if ( s.format & item::kHasColors )
		{
			PackedColorArray colors;
			colors.resize( n );
			for ( int64_t v = 0; v < n; ++v )
			{
				colors.set( v, Color( s.colors[size_t( 4 * v )], s.colors[size_t( 4 * v + 1 )], s.colors[size_t( 4 * v + 2 )], s.colors[size_t( 4 * v + 3 )] ) );
			}
			arrays[Mesh::ARRAY_COLOR] = colors;
		}
		if ( s.format & item::kHasSkin )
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
	return out;
}

Ref<StandardMaterial3D> BuildMaterial( const item::Material& material )
{
	Ref<StandardMaterial3D> out;
	out.instantiate();
	for ( const item::MaterialValue& value : material.fields )
	{
		const String name = item::MaterialFieldName( value.field );
		out->set( name, ValueOf( out->get( name ), value.numbers, value.field == item::MaterialField::Emission ) );
	}
	return out;
}

std::shared_ptr<ItemLook> ItemLook::FromCooked( const item::Item& cooked, size_t lookChunk, CookedResources& resources )
{
	const item::Look* source = lookChunk < cooked.chunks.size() ? std::get_if<item::Look>( &cooked.chunks[lookChunk].read ) : nullptr;
	if ( source == nullptr )
	{
		return nullptr;
	}
	auto look = std::make_shared<ItemLook>();
	look->m_inCarriedFrame = FromArray( source->carried ).affine_inverse();
	look->m_why = source->complete ? String() : String( "its scene does more than its cooked look holds" );
	std::vector<Transform3D> places( source->parts.size() );
	std::vector<bool> shown( source->parts.size() );
	std::vector<String> paths( source->parts.size() );
	for ( size_t i = 0; i < source->parts.size(); ++i )
	{
		const item::Part& part = source->parts[i];
		const bool top = part.parent < 0;
		places[i] = ( top ? Transform3D() : places[size_t( part.parent )] ) * ( i == 0 ? Transform3D() : FromArray( part.transform ) );
		shown[i] = part.visible && ( top || shown[size_t( part.parent )] );
		const String name = String::utf8( part.name.c_str() );
		paths[i] = top ? String( "." ) : part.parent == 0 ? name : paths[size_t( part.parent )] + String( "/" ) + name;
		if ( part.kind != item::PartKind::Mesh || shown[i] == false )
		{
			continue;
		}
		Ref<ArrayMesh>& mesh = resources.meshes[part.mesh];
		if ( mesh.is_null() )
		{
			const item::Mesh* arrays = part.mesh < cooked.chunks.size() ? std::get_if<item::Mesh>( &cooked.chunks[part.mesh].read ) : nullptr;
			if ( arrays == nullptr )
			{
				continue;
			}
			mesh = BuildMesh( *arrays );
		}
		Part drawn;
		drawn.mesh = mesh;
		drawn.local = places[i];
		drawn.path = paths[i];
		drawn.layers = part.layers;
		drawn.castShadows = part.castShadow;
		for ( int32_t s = 0; s < mesh->get_surface_count(); ++s )
		{
			const uint16_t m = size_t( s ) < part.materials.size() ? part.materials[size_t( s )] : item::kNoChunk;
			Ref<StandardMaterial3D> material;
			if ( m != item::kNoChunk )
			{
				Ref<StandardMaterial3D>& made = resources.materials[m];
				if ( made.is_null() )
				{
					if ( const item::Material* fields = std::get_if<item::Material>( &cooked.chunks[m].read ) )
					{
						made = BuildMaterial( *fields );
					}
				}
				material = made;
			}
			drawn.surfaces.push_back( material );
		}
		look->m_parts.push_back( drawn );
	}
	return look;
}

std::shared_ptr<ItemLook> ItemLook::FromScene( Node* root )
{
	if ( root == nullptr )
	{
		return nullptr;
	}
	// Cooked in memory as Publish cooks it, and drawn from that: one way to draw an item.
	item::Item cooked;
	cooked.mod = "scene";
	LookCooker cooker( cooked );
	PackedStringArray leftOut;
	cooker.Cook( root, "res://scene.tscn", leftOut );
	std::vector<uint8_t> bytes = item::Write( cooked );
	item::Item read;
	std::string why;
	if ( item::Read( bytes.data(), bytes.size(), read, why ) == false )
	{
		UtilityFunctions::push_warning( "Cinderbox: ", root->get_name(), "'s look could not be cooked: ", String::utf8( why.c_str() ) );
		return nullptr;
	}
	CookedResources resources;
	std::shared_ptr<ItemLook> look = FromCooked( read, read.chunks.size() - 1, resources );
	if ( look != nullptr && leftOut.is_empty() == false )
	{
		look->m_why = String( "; " ).join( leftOut );
	}
	return look;
}

// --- Comparing ------------------------------------------------------------------------------------

namespace
{

template <typename A>
float MostApart( const A& a, const A& b, int64_t& count )
{
	count = std::min( a.size(), b.size() );
	float most = a.size() == b.size() ? 0.0f : INFINITY;
	for ( int64_t i = 0; i < count; ++i )
	{
		if constexpr ( std::is_same_v<A, PackedVector3Array> )
		{
			most = std::max( most, float( ( a[i] - b[i] ).length() ) );
		}
		else if constexpr ( std::is_same_v<A, PackedVector2Array> )
		{
			most = std::max( most, float( ( a[i] - b[i] ).length() ) );
		}
		else if constexpr ( std::is_same_v<A, PackedColorArray> )
		{
			most = std::max( { most, std::fabs( float( a[i].r - b[i].r ) ), std::fabs( float( a[i].g - b[i].g ) ), std::fabs( float( a[i].b - b[i].b ) ),
							   std::fabs( float( a[i].a - b[i].a ) ) } );
		}
		else
		{
			most = std::max( most, std::fabs( float( a[i] ) - float( b[i] ) ) );
		}
	}
	return most;
}

} // namespace

PackedStringArray CompareLook( Node* root, const ItemLook& look, bool complete )
{
	PackedStringArray out;
	std::set<String> seen;
	for ( const ItemLook::Part& part : look.Parts() )
	{
		auto* mi = Object::cast_to<MeshInstance3D>( part.path == String( "." ) ? root : root->get_node_or_null( NodePath( part.path ) ) );
		if ( mi == nullptr || mi->get_mesh().is_null() )
		{
			out.push_back( part.path + String( ": no mesh there in the scene" ) );
			continue;
		}
		seen.insert( part.path );
		const Transform3D at = InFrameOf( root, mi );
		if ( at.is_equal_approx( part.local ) == false )
		{
			out.push_back( part.path + String( ": not where the scene has it" ) );
		}
		if ( int( mi->get_cast_shadows_setting() ) != part.castShadows || ( mi->get_layer_mask() & 0xFFFFFu ) != part.layers )
		{
			out.push_back( part.path + String( ": its shadow or layers" ) );
		}
		const Ref<Mesh> mesh = mi->get_mesh();
		if ( mesh->get_surface_count() != part.mesh->get_surface_count() )
		{
			out.push_back( part.path + String( ": " ) + String::num_int64( part.mesh->get_surface_count() ) + String( " surfaces, the scene's mesh " ) +
						   String::num_int64( mesh->get_surface_count() ) );
			continue;
		}
		for ( int32_t s = 0; s < mesh->get_surface_count(); ++s )
		{
			const Array a = mesh->surface_get_arrays( s ), b = part.mesh->surface_get_arrays( s );
			const String which = part.path + String( " surface " ) + String::num_int64( s ) + String( ": " );
			int64_t count = 0;
			struct Check
			{
				int index;
				const char* what;
				float tolerance;
			};
			for ( const Check& check : { Check{ Mesh::ARRAY_VERTEX, "positions", 1e-6f }, Check{ Mesh::ARRAY_NORMAL, "normals", 2e-3f },
										 Check{ Mesh::ARRAY_TANGENT, "tangents", 2e-3f }, Check{ Mesh::ARRAY_TEX_UV, "uvs", 1e-5f },
										 Check{ Mesh::ARRAY_TEX_UV2, "second uvs", 1e-5f }, Check{ Mesh::ARRAY_COLOR, "colours", 1e-5f },
										 Check{ Mesh::ARRAY_INDEX, "indices", 0.0f } } )
			{
				const Variant x = a[check.index], y = b[check.index];
				if ( x.get_type() != y.get_type() )
				{
					out.push_back( which + String( "its " ) + check.what + String( " are there in one and not the other" ) );
					continue;
				}
				float apart = 0.0f;
				switch ( x.get_type() )
				{
					case Variant::PACKED_VECTOR3_ARRAY:
						apart = MostApart( PackedVector3Array( x ), PackedVector3Array( y ), count );
						break;
					case Variant::PACKED_VECTOR2_ARRAY:
						apart = MostApart( PackedVector2Array( x ), PackedVector2Array( y ), count );
						break;
					case Variant::PACKED_COLOR_ARRAY:
						apart = MostApart( PackedColorArray( x ), PackedColorArray( y ), count );
						break;
					case Variant::PACKED_FLOAT32_ARRAY:
						apart = MostApart( PackedFloat32Array( x ), PackedFloat32Array( y ), count );
						break;
					case Variant::PACKED_INT32_ARRAY:
						apart = MostApart( PackedInt32Array( x ), PackedInt32Array( y ), count );
						break;
					default:
						break;
				}
				if ( apart > check.tolerance )
				{
					out.push_back( which + String( "its " ) + check.what + String( " differ (by " ) + String::num( apart, 6 ) + String( ")" ) );
				}
			}
			// The surface's material, as the game draws it.
			Ref<Material> material = mi->get_material_override();
			material = material.is_valid() ? material : mi->get_surface_override_material( s );
			material = material.is_valid() ? material : mesh->surface_get_material( s );
			const Ref<Material> drawn = size_t( s ) < part.surfaces.size() ? part.surfaces[size_t( s )] : Ref<Material>();
			auto* standard = Object::cast_to<StandardMaterial3D>( material.ptr() );
			if ( standard == nullptr || material->get_class() != String( "StandardMaterial3D" ) )
			{
				if ( material.is_null() != drawn.is_null() && complete )
				{
					out.push_back( which + String( "its material" ) );
				}
				continue;
			}
			if ( drawn.is_null() )
			{
				// (A material of nothing but defaults draws as no material: the same.)
				bool plain = true;
				for ( item::MaterialField field : kFieldList )
				{
					plain = plain && standard->get( item::MaterialFieldName( field ) ) == Fresh()->get( item::MaterialFieldName( field ) );
				}
				if ( plain == false )
				{
					out.push_back( which + String( "its material is not drawn" ) );
				}
				continue;
			}
			for ( item::MaterialField field : kFieldList )
			{
				const String name = item::MaterialFieldName( field );
				Variant want = standard->get( name ), have = drawn->get( name );
				if ( want.get_type() == Variant::COLOR && field == item::MaterialField::Emission )
				{
					Color w = want, h = have;
					w.a = h.a = 1.0f;
					want = w, have = h;
				}
				std::array<float, 4> x{}, y{};
				NumbersOf( want, x );
				NumbersOf( have, y );
				if ( std::fabs( x[0] - y[0] ) > 1e-6f || std::fabs( x[1] - y[1] ) > 1e-6f || std::fabs( x[2] - y[2] ) > 1e-6f || std::fabs( x[3] - y[3] ) > 1e-6f )
				{
					out.push_back( which + String( "its material's " ) + name );
				}
			}
		}
	}
	if ( complete )
	{
		// What the scene shows that the look does not draw.
		std::function<void( Node* )> walk = [&]( Node* n ) {
			if ( auto* mi = Object::cast_to<MeshInstance3D>( n ); mi != nullptr && mi->get_mesh().is_valid() && ShownUnder( root, mi ) )
			{
				const String path = n == root ? String( "." ) : String( root->get_path_to( n ) );
				if ( seen.count( path ) == 0 )
				{
					out.push_back( path + String( ": the scene shows it, the look does not" ) );
				}
			}
			for ( int i = 0; i < n->get_child_count(); ++i )
			{
				walk( n->get_child( i ) );
			}
		};
		walk( root );
	}
	return out;
}

// --- Characters, drawn and compared (M301) --------------------------------------------------------

std::shared_ptr<CharacterLook> CharacterLook::FromCooked( const item::Item& cooked, size_t lookChunk, CookedResources& resources,
														  const anim::AnimSet& set )
{
	const item::Look* source = lookChunk < cooked.chunks.size() ? std::get_if<item::Look>( &cooked.chunks[lookChunk].read ) : nullptr;
	if ( source == nullptr || source->character == false )
	{
		return nullptr;
	}
	const item::Character& body = source->body;
	auto look = std::make_shared<CharacterLook>();
	const size_t count = source->parts.size();
	std::vector<Transform3D> places( count );
	std::vector<bool> shown( count );
	for ( size_t i = 0; i < count; ++i )
	{
		const item::Part& part = source->parts[i];
		const bool top = part.parent < 0;
		places[i] = ( top ? Transform3D() : places[size_t( part.parent )] ) * ( i == 0 ? Transform3D() : FromArray( part.transform ) );
		shown[i] = part.visible && ( top || shown[size_t( part.parent )] );
	}
	look->m_poseInRoot = FromArray( body.poseInRoot );
	look->m_useSlotColor = ( body.driver & item::Character::kSlotColor ) != 0;
	look->m_bodyColor = Color( body.bodyColor[0], body.bodyColor[1], body.bodyColor[2], body.bodyColor[3] );
	look->m_retarget = ( body.driver & item::Character::kRetarget ) != 0;
	const bool skeleton = body.skeletonPart < count;
	if ( skeleton )
	{
		look->m_skeletonInRoot = places[body.skeletonPart];
		look->m_bones.resize( body.bones.size() );
		for ( size_t b = 0; b < body.bones.size(); ++b )
		{
			Bone& bone = look->m_bones[b];
			bone.name = String::utf8( body.bones[b].name.c_str() );
			bone.parent = body.bones[b].parent;
			bone.rest = FromArray( body.bones[b].rest );
			bone.pose = FromArray( body.bones[b].pose );
		}
		// Each bone's global rest, its parents' first (the reader saw no bone below itself).
		std::vector<int> done( look->m_bones.size(), 0 );
		std::function<void( int )> global = [&]( int b ) {
			if ( done[size_t( b )] )
			{
				return;
			}
			Bone& bone = look->m_bones[size_t( b )];
			if ( bone.parent >= 0 )
			{
				global( bone.parent );
			}
			bone.global = bone.parent >= 0 ? look->m_bones[size_t( bone.parent )].global * bone.rest : bone.rest;
			done[size_t( b )] = 1;
		};
		for ( size_t b = 0; b < look->m_bones.size(); ++b )
		{
			global( int( b ) );
		}
		look->BindBones( set );
	}
	else if ( body.driver & item::Character::kBoneBoxes )
	{
		look->AddBoxes( set );
	}
	for ( size_t i = 0; i < count; ++i )
	{
		const item::Part& part = source->parts[i];
		if ( part.kind == item::PartKind::Socket )
		{
			Socket s;
			s.name = String::utf8( part.name.c_str() );
			s.bone = String::utf8( part.bone.c_str() );
			const item::Part* parent = part.parent >= 0 ? &source->parts[size_t( part.parent )] : nullptr;
			if ( parent != nullptr && parent->kind == item::PartKind::Bone )
			{
				s.bone = s.bone.is_empty() ? String::utf8( parent->bone.c_str() ) : s.bone;
				s.local = FromArray( part.transform );
			}
			look->m_sockets.push_back( s );
			continue;
		}
		if ( part.kind != item::PartKind::Mesh || shown[i] == false )
		{
			continue;
		}
		Ref<ArrayMesh>& mesh = resources.meshes[part.mesh];
		if ( mesh.is_null() )
		{
			if ( const item::Mesh* arrays = part.mesh < cooked.chunks.size() ? std::get_if<item::Mesh>( &cooked.chunks[part.mesh].read ) : nullptr )
			{
				mesh = BuildMesh( *arrays );
			}
		}
		if ( mesh.is_null() )
		{
			continue;
		}
		Mesh m;
		m.mesh = mesh;
		m.layers = part.layers;
		m.castShadows = part.castShadow;
		if ( part.skinned && skeleton )
		{
			m.skinned = true;
			m.local = look->m_skeletonInRoot.affine_inverse() * places[i];
			for ( size_t k = 0; k < part.bindBones.size(); ++k )
			{
				m.binds.push_back( int( part.bindBones[k] ) );
				m.bindPoses.push_back( FromArray( part.bindPoses[k] ) );
			}
		}
		else
		{
			// On the bone of the nearest attachment above it (one on the skeleton), or in the root's frame.
			int on = -1;
			for ( int p = part.parent; p > 0; p = source->parts[size_t( p )].parent )
			{
				if ( source->parts[size_t( p )].kind == item::PartKind::Bone )
				{
					on = p;
					break;
				}
			}
			const int bone = on >= 0 && skeleton && source->parts[size_t( on )].parent == int( body.skeletonPart )
								 ? BoneNamed( look->m_bones, String::utf8( source->parts[size_t( on )].bone.c_str() ) )
								 : -1;
			m.bone = bone;
			m.local = bone >= 0 ? places[size_t( on )].affine_inverse() * places[i] : places[i];
		}
		for ( int32_t s = 0; s < mesh->get_surface_count(); ++s )
		{
			const uint16_t chunk = size_t( s ) < part.materials.size() ? part.materials[size_t( s )] : item::kNoChunk;
			Ref<StandardMaterial3D> material;
			if ( chunk != item::kNoChunk )
			{
				Ref<StandardMaterial3D>& made = resources.materials[chunk];
				if ( made.is_null() )
				{
					if ( const item::Material* fields = std::get_if<item::Material>( &cooked.chunks[chunk].read ) )
					{
						made = BuildMaterial( *fields );
					}
				}
				material = made;
			}
			m.surfaces.push_back( material );
		}
		look->m_meshes.push_back( m );
	}
	look->AddDefaultSockets();
	if ( look->m_meshes.empty() )
	{
		look->m_notDrawn.push_back( "(no mesh: the body is not drawn)" );
	}
	return look;
}

namespace
{

// A surface's material as the game draws it: the override, else the surface's, else the mesh's.
Ref<Material> Drawn( const CharacterLook::Mesh& m, int32_t s )
{
	Ref<Material> material = m.materialOverride;
	material = material.is_valid() ? material : ( size_t( s ) < m.surfaces.size() ? m.surfaces[size_t( s )] : Ref<Material>() );
	return material.is_valid() ? material : m.mesh->surface_get_material( s );
}

void CompareArrays( const Ref<Mesh>& want, const Ref<Mesh>& have, int32_t s, const String& which, PackedStringArray& out )
{
	const Array a = want->surface_get_arrays( s ), b = have->surface_get_arrays( s );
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
		const Variant x = a[check.index], y = b[check.index];
		if ( x.get_type() != y.get_type() )
		{
			out.push_back( which + String( "its " ) + String( check.what ) + String( " are in one and not the other" ) );
			continue;
		}
		int64_t n = 0;
		float apart = 0.0f;
		switch ( x.get_type() )
		{
			case Variant::PACKED_VECTOR3_ARRAY:
				apart = MostApart( PackedVector3Array( x ), PackedVector3Array( y ), n );
				break;
			case Variant::PACKED_VECTOR2_ARRAY:
				apart = MostApart( PackedVector2Array( x ), PackedVector2Array( y ), n );
				break;
			case Variant::PACKED_COLOR_ARRAY:
				apart = MostApart( PackedColorArray( x ), PackedColorArray( y ), n );
				break;
			case Variant::PACKED_FLOAT32_ARRAY:
				apart = MostApart( PackedFloat32Array( x ), PackedFloat32Array( y ), n );
				break;
			case Variant::PACKED_INT32_ARRAY:
				apart = MostApart( PackedInt32Array( x ), PackedInt32Array( y ), n );
				break;
			default:
				break;
		}
		if ( apart > check.tolerance )
		{
			out.push_back( which + String( "its " ) + String( check.what ) + String( " differ (by " ) + String::num( apart, 6 ) + String( ")" ) );
		}
	}
}

void CompareFields( const Ref<Material>& want, const Ref<Material>& have, const String& which, PackedStringArray& out )
{
	auto* a = Object::cast_to<StandardMaterial3D>( want.ptr() );
	auto* b = Object::cast_to<StandardMaterial3D>( have.ptr() );
	for ( item::MaterialField field : kFieldList )
	{
		const String name = item::MaterialFieldName( field );
		std::array<float, 4> x{}, y{};
		NumbersOf( a != nullptr ? a->get( name ) : Fresh()->get( name ), x );
		NumbersOf( b != nullptr ? b->get( name ) : Fresh()->get( name ), y );
		if ( field == item::MaterialField::Emission )
		{
			x[3] = y[3] = 1.0f;
		}
		if ( std::fabs( x[0] - y[0] ) > 1e-6f || std::fabs( x[1] - y[1] ) > 1e-6f || std::fabs( x[2] - y[2] ) > 1e-6f || std::fabs( x[3] - y[3] ) > 1e-6f )
		{
			out.push_back( which + String( "its material's " ) + name );
		}
	}
}

} // namespace

PackedStringArray CharacterLook::Compare( const CharacterLook& scene, const CharacterLook& cooked )
{
	PackedStringArray out;
	auto apart = [&]( const Transform3D& a, const Transform3D& b, const String& what ) {
		if ( a.is_equal_approx( b ) == false )
		{
			out.push_back( what + String( " is not where the scene has it" ) );
		}
	};
	apart( scene.m_poseInRoot, cooked.m_poseInRoot, "the pose's frame" );
	apart( scene.m_skeletonInRoot, cooked.m_skeletonInRoot, "the skeleton" );
	if ( scene.m_useSlotColor != cooked.m_useSlotColor || scene.m_bodyColor.is_equal_approx( cooked.m_bodyColor ) == false ||
		 scene.m_retarget != cooked.m_retarget )
	{
		out.push_back( "how the pose drives it (retargeted, its colour)" );
	}
	if ( scene.m_bones.size() != cooked.m_bones.size() )
	{
		out.push_back( String::num_int64( int64_t( cooked.m_bones.size() ) ) + String( " bones, the scene's skeleton " ) +
					   String::num_int64( int64_t( scene.m_bones.size() ) ) );
		return out;
	}
	for ( size_t b = 0; b < scene.m_bones.size(); ++b )
	{
		const Bone &x = scene.m_bones[b], &y = cooked.m_bones[b];
		if ( x.name != y.name || x.parent != y.parent || x.rest.is_equal_approx( y.rest ) == false || x.pose.is_equal_approx( y.pose ) == false ||
			 x.global.is_equal_approx( y.global ) == false )
		{
			out.push_back( String( "bone " ) + x.name );
		}
	}
	if ( scene.m_jointToBone != cooked.m_jointToBone || scene.m_hips != cooked.m_hips || std::fabs( scene.m_hipScale - cooked.m_hipScale ) > 1e-5f )
	{
		out.push_back( "which joint of the pose drives which bone" );
	}
	for ( size_t j = 0; j < scene.m_restBridge.size() && j < cooked.m_restBridge.size(); ++j )
	{
		if ( scene.m_restBridge[j].is_equal_approx( cooked.m_restBridge[j] ) == false )
		{
			out.push_back( String( "the rests' bridge of joint " ) + String::num_int64( int64_t( j ) ) );
		}
	}
	if ( scene.m_meshes.size() != cooked.m_meshes.size() )
	{
		out.push_back( String::num_int64( int64_t( cooked.m_meshes.size() ) ) + String( " meshes, the scene " ) +
					   String::num_int64( int64_t( scene.m_meshes.size() ) ) );
		return out;
	}
	for ( size_t i = 0; i < scene.m_meshes.size(); ++i )
	{
		const Mesh &x = scene.m_meshes[i], &y = cooked.m_meshes[i];
		const String which = String( "mesh " ) + String::num_int64( int64_t( i ) ) + String( ": " );
		if ( x.skinned != y.skinned || x.binds != y.binds || x.bone != y.bone || x.layers != y.layers || x.castShadows != y.castShadows ||
			 x.tinted != y.tinted )
		{
			out.push_back( which + String( "its skin, bone, layers or shadow" ) );
			continue;
		}
		apart( x.local, y.local, which + String( "it" ) );
		for ( size_t k = 0; k < x.bindPoses.size() && k < y.bindPoses.size(); ++k )
		{
			apart( x.bindPoses[k], y.bindPoses[k], which + String( "bind pose " ) + String::num_int64( int64_t( k ) ) );
		}
		if ( x.mesh->get_surface_count() != y.mesh->get_surface_count() )
		{
			out.push_back( which + String( "its surfaces" ) );
			continue;
		}
		for ( int32_t s = 0; s < x.mesh->get_surface_count(); ++s )
		{
			const String surface = which + String( "surface " ) + String::num_int64( s ) + String( ": " );
			CompareArrays( x.mesh, y.mesh, s, surface, out );
			CompareFields( Drawn( x, s ), Drawn( y, s ), surface, out );
		}
	}
	if ( scene.m_sockets.size() != cooked.m_sockets.size() )
	{
		out.push_back( "its sockets" );
		return out;
	}
	for ( size_t k = 0; k < scene.m_sockets.size(); ++k )
	{
		const Socket &x = scene.m_sockets[k], &y = cooked.m_sockets[k];
		if ( x.name != y.name || x.bone != y.bone || x.itemFrame != y.itemFrame || x.local.is_equal_approx( y.local ) == false )
		{
			out.push_back( String( "socket " ) + x.name );
		}
	}
	return out;
}

Dictionary CookedCharacterAgainstScene( Node* root, const anim::AnimSet& set )
{
	Dictionary out;
	PackedStringArray leftOut, differences;
	std::shared_ptr<CharacterLook> scene = CharacterLook::FromSceneNodes( root, set );
	if ( scene != nullptr )
	{
		item::Item cooked;
		cooked.mod = "scene";
		LookCooker cooker( cooked );
		cooker.CookCharacter( root, "res://character.tscn", *scene, leftOut );
		std::vector<uint8_t> bytes = item::Write( cooked );
		item::Item read;
		std::string why;
		CookedResources resources;
		if ( item::Read( bytes.data(), bytes.size(), read, why ) == false )
		{
			differences.push_back( String( "the reader refuses it: " ) + String::utf8( why.c_str() ) );
		}
		else if ( std::shared_ptr<CharacterLook> look = CharacterLook::FromCooked( read, read.chunks.size() - 1, resources, set ) )
		{
			differences = CharacterLook::Compare( *scene, *look );
		}
	}
	out["left_out"] = leftOut;
	out["complete"] = leftOut.is_empty();
	out["differences"] = differences;
	return out;
}

std::shared_ptr<CharacterLook> CharacterLook::FromScene( Node* root, const anim::AnimSet& set )
{
	std::shared_ptr<CharacterLook> scene = FromSceneNodes( root, set );
	if ( scene == nullptr )
	{
		return nullptr;
	}
	// Cooked in memory as Publish cooks a character item, and drawn from that when nothing of it is
	// left out (else from its nodes, until its effects and tracks are cooked: M302).
	item::Item cooked;
	cooked.mod = "scene";
	LookCooker cooker( cooked );
	PackedStringArray leftOut;
	cooker.CookCharacter( root, "res://character.tscn", *scene, leftOut );
	std::vector<uint8_t> bytes = item::Write( cooked );
	item::Item read;
	std::string why;
	if ( leftOut.is_empty() == false || item::Read( bytes.data(), bytes.size(), read, why ) == false )
	{
		return scene;
	}
	CookedResources resources;
	std::shared_ptr<CharacterLook> look = FromCooked( read, read.chunks.size() - 1, resources, set );
	if ( look == nullptr )
	{
		return scene;
	}
	look->m_notDrawn = scene->m_notDrawn; // (what neither draws: a script, a sprite, a modifier)
	return look;
}

// --- The game's cooked looks ----------------------------------------------------------------------

namespace cooked_looks
{
namespace
{
struct Entry
{
	std::shared_ptr<const item::Item> item;
	size_t chunk = 0;
	std::shared_ptr<CookedResources> resources; // the item's, shared by its looks
	std::shared_ptr<const ItemLook> look;		// made when first asked for
};
std::map<String, Entry>& Looks()
{
	static std::map<String, Entry> looks;
	return looks;
}
} // namespace

void Add( std::shared_ptr<const item::Item> cooked, const PackedStringArray& skip )
{
	auto resources = std::make_shared<CookedResources>();
	for ( size_t i = 0; i < cooked->chunks.size(); ++i )
	{
		const item::Chunk& chunk = cooked->chunks[i];
		const String scene = String::utf8( chunk.name.c_str() );
		if ( chunk.kind != item::ChunkKind::Look || skip.has( scene ) )
		{
			continue;
		}
		Entry entry;
		entry.item = cooked;
		entry.chunk = i;
		entry.resources = resources;
		Looks()[scene] = std::move( entry );
	}
}

bool FindChunk( const String& scene, std::shared_ptr<const item::Item>& cooked, size_t& chunk, std::shared_ptr<CookedResources>& resources )
{
	auto found = Looks().find( scene );
	if ( found == Looks().end() )
	{
		return false;
	}
	cooked = found->second.item;
	chunk = found->second.chunk;
	resources = found->second.resources;
	return true;
}

std::shared_ptr<const ItemLook> Find( const String& scene )
{
	auto found = Looks().find( scene );
	if ( found == Looks().end() )
	{
		return nullptr;
	}
	Entry& entry = found->second;
	if ( entry.look == nullptr )
	{
		entry.look = ItemLook::FromCooked( *entry.item, entry.chunk, *entry.resources );
	}
	return entry.look;
}

void Clear()
{
	Looks().clear();
	FreshSlot().unref();
}
} // namespace cooked_looks

} // namespace cb::gd
