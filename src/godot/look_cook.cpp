#include "look_cook.h"
#include "scene_bake.h"

#include "anim_set.h"
#include "pose.h" // (CinderboxSkeleton holds a PoseEvaluator)
#include "cinderbox_character.h" // CbSocket, CbHitbox
#include "cinderbox_item_look.h" // CbItem::CarryFrameUnder
#include "cinderbox_skeleton.h"
#include "cinderbox_motion.h"	 // CbMotionSet
#include "cinderbox_map_nodes.h" // CbJoint
#include "cinderbox_vehicle.h"	  // CbSeat
#include "cinderbox_prompt.h"
#include "cue_rules.h"
#include "project_layout.h"

#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/area3d.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/curve_texture.hpp>
#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/gradient_texture1_d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/particle_process_material.hpp>
#include <godot_cpp/classes/spot_light3d.hpp>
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
#include <godot_cpp/classes/resource_loader.hpp>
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
		case Variant::VECTOR3:
		{
			const Vector3 x = v;
			out = { float( x.x ), float( x.y ), float( x.z ), 0 };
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

Variant ValueOf( const Variant& like, const std::array<float, 4>& n, size_t channels )
{
	switch ( like.get_type() )
	{
		case Variant::COLOR:
			return Color( n[0], n[1], n[2], channels == 3 ? 1.0f : n[3] );
		case Variant::VECTOR3:
			return Vector3( n[0], n[1], n[2] );
		case Variant::BOOL:
			return n[0] != 0.0f;
		case Variant::INT:
			return int64_t( std::lround( n[0] ) );
		default:
			return double( n[0] );
	}
}

// The object a field of a list is a property of, and the property's name: an emitter's "process:"
// fields are its ParticleProcessMaterial's (M302).
Object* FieldOwner( Object* holder, const package::FieldSpec& spec, String& property )
{
	property = String( spec.name );
	if ( holder != nullptr && property.begins_with( "process:" ) )
	{
		property = property.substr( 8 );
		auto* particles = Object::cast_to<GPUParticles3D>( holder );
		Ref<Material> process = particles != nullptr ? particles->get_process_material() : Ref<Material>();
		return Object::cast_to<ParticleProcessMaterial>( process.ptr() );
	}
	return holder;
}

Variant FieldGet( Object* holder, const package::FieldSpec& spec )
{
	String property;
	Object* owner = FieldOwner( holder, spec, property );
	return owner != nullptr ? owner->get( property ) : Variant();
}

// The list's fields `holder` has otherwise than `fresh` (the same class, as nobody set it); a value
// past the list's range is clamped and said. `mapped` gets the properties the list covers.
std::vector<package::FieldValue> CookFields( package::FieldKind kind, Object* holder, Object* fresh, std::set<String>& mapped, const String& where,
										  PackedStringArray& left )
{
	std::vector<package::FieldValue> out;
	for ( const package::FieldSpec& spec : package::FieldList( kind ) )
	{
		String property;
		FieldOwner( holder, spec, property );
		mapped.insert( property );
		if ( spec.channels == 0 )
		{
			continue; // (a texture: said with the other properties when it is set)
		}
		const Variant value = FieldGet( holder, spec );
		if ( value == FieldGet( fresh, spec ) )
		{
			continue;
		}
		package::FieldValue cooked;
		cooked.field = spec.id;
		if ( NumbersOf( value, cooked.numbers ) == false )
		{
			left.push_back( where + String( ": its " ) + property );
			continue;
		}
		for ( size_t c = 0; c < spec.channels; ++c )
		{
			float& v = cooked.numbers[c];
			if ( std::isfinite( v ) == false || v < spec.lo || v > spec.hi || ( spec.integral && v != std::floor( v ) ) )
			{
				left.push_back( where + String( ": its " ) + property + String( " is out of " ) + String::num( spec.lo ) + String( " to " ) +
								String::num( spec.hi ) );
				v = std::isfinite( v ) ? std::clamp( spec.integral ? std::round( v ) : v, spec.lo, spec.hi ) : spec.lo;
			}
		}
		out.push_back( cooked );
	}
	return out;
}

void SetFields( package::FieldKind kind, Object* holder, const std::vector<package::FieldValue>& values )
{
	for ( const package::FieldValue& value : values )
	{
		const package::FieldSpec* spec = package::FieldOf( kind, value.field );
		String property;
		Object* owner = spec != nullptr ? FieldOwner( holder, *spec, property ) : nullptr;
		if ( owner != nullptr )
		{
			owner->set( property, ValueOf( owner->get( property ), value.numbers, spec->channels ) );
		}
	}
}

// What of a list's fields two objects have otherwise (the scene's, and one built from cooked data).
void CompareFieldList( package::FieldKind kind, Object* want, Object* have, const String& which, PackedStringArray& out )
{
	for ( const package::FieldSpec& spec : package::FieldList( kind ) )
	{
		if ( spec.channels == 0 )
		{
			continue;
		}
		std::array<float, 4> x{}, y{};
		NumbersOf( FieldGet( want, spec ), x );
		NumbersOf( FieldGet( have, spec ), y );
		bool same = true;
		for ( size_t c = 0; c < spec.channels; ++c )
		{
			same = same && std::fabs( x[c] - y[c] ) <= 1e-6f * std::max( 1.0f, std::fabs( x[c] ) );
		}
		if ( same == false )
		{
			out.push_back( which + String( spec.name ) );
		}
	}
}

// What `holder` stores that the list does not cover and a fresh one of its class has otherwise: said.
void OtherProperties( Object* holder, Object* fresh, const std::set<String>& mapped, const String& where, PackedStringArray& left )
{
	static const char* const kAlways[] = { "resource_local_to_scene", "resource_name", "resource_path", "resource_scene_unique_id", "script",
										   "transform", "visible", "name", "owner", "unique_name_in_owner", "scene_file_path", "editor_description" };
	const TypedArray<Dictionary> properties = holder->get_property_list();
	for ( int64_t i = 0; i < properties.size(); ++i )
	{
		const Dictionary property = properties[i];
		const String name = property.get( "name", "" );
		if ( ( int64_t( property.get( "usage", 0 ) ) & PROPERTY_USAGE_STORAGE ) == 0 || mapped.count( name ) != 0 ||
			 std::any_of( std::begin( kAlways ), std::end( kAlways ), [&]( const char* a ) { return name == String( a ); } ) )
		{
			continue;
		}
		if ( holder->get( name ) != fresh->get( name ) )
		{
			left.push_back( where + String( ": its " ) + name );
		}
	}
}

// What a material's properties are when nobody set them.
Ref<StandardMaterial3D>& FreshSlot()
{
	static Ref<StandardMaterial3D> fresh; // (let go in cooked_looks::Clear, before Godot is)
	return fresh;
}

// The nodes and resources as nobody set them (M302), each made once; let go in cooked_looks::Clear.
struct Fresher
{
	GPUParticles3D* particles = nullptr;
	Ref<ParticleProcessMaterial> process;
	OmniLight3D* omni = nullptr;
	SpotLight3D* spot = nullptr;
};
Fresher& FreshestSlot()
{
	static Fresher f;
	return f;
}
Fresher& Freshest()
{
	Fresher& f = FreshestSlot();
	if ( f.particles == nullptr )
	{
		f.particles = memnew( GPUParticles3D );
		f.process.instantiate();
		f.particles->set_process_material( f.process );
		f.omni = memnew( OmniLight3D );
		f.spot = memnew( SpotLight3D );
	}
	return f;
}
void LetGoOfFreshest()
{
	// (Not made here for the first time: Godot is going, and a material made now waits for ever on the
	// threads that would compile its shader.)
	Fresher& f = FreshestSlot();
	if ( f.particles != nullptr )
	{
		memdelete( f.particles );
		memdelete( f.omni );
		memdelete( f.spot );
		f = Fresher{};
	}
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

namespace
{
void CookPlayer( AnimationPlayer* player, package::Part& part, const String& path, PackedStringArray& left );
}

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
		return package::kNoChunk;
	}
	if ( auto found = m_meshes.find( int64_t( mesh->get_instance_id() ) ); found != m_meshes.end() )
	{
		return found->second;
	}
	package::Mesh cooked;
	RenderingServer* rs = RenderingServer::get_singleton();
	for ( int32_t s = 0; s < mesh->get_surface_count(); ++s )
	{
		const Dictionary surface = rs->mesh_get_surface( mesh->get_rid(), s );
		if ( int64_t( surface.get( "primitive", int64_t( Mesh::PRIMITIVE_TRIANGLES ) ) ) != int64_t( Mesh::PRIMITIVE_TRIANGLES ) )
		{
			leftOut.push_back( where + String( ": its mesh is not of triangles" ) );
			return package::kNoChunk;
		}
		const Array arrays = mesh->surface_get_arrays( s );
		const PackedVector3Array positions = arrays[Mesh::ARRAY_VERTEX];
		const int64_t n = positions.size();
		if ( n == 0 || n > int64_t( package::kMaxSurfaceVertices ) )
		{
			leftOut.push_back( where + String( ": a surface of " ) + String::num_int64( n ) + String( " vertices" ) );
			return package::kNoChunk;
		}
		package::Surface out;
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
				out.format |= package::kHasNormals;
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
				out.format |= package::kHasTangents;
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
					out.format |= which == Mesh::ARRAY_TEX_UV ? package::kHasUv : package::kHasUv2;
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
				out.format |= package::kHasColors;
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
			out.format |= package::kHasSkin;
			for ( int32_t b : bones )
			{
				out.bones.push_back( uint16_t( std::clamp( b, 0, int32_t( package::kMaxBones ) - 1 ) ) );
				cooked.boneCount = std::max<uint16_t>( cooked.boneCount, uint16_t( std::clamp( b + 1, 0, int32_t( package::kMaxBones ) ) ) );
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
			return package::kNoChunk;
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
		if ( cooked.surfaces.size() >= package::kMaxSurfaces )
		{
			break;
		}
	}
	if ( cooked.surfaces.empty() )
	{
		leftOut.push_back( where + String( ": its mesh has no surface" ) );
		return package::kNoChunk;
	}
	if ( mesh->surface_get_blend_shape_arrays( 0 ).size() > 0 )
	{
		leftOut.push_back( where + String( ": its mesh has blend shapes" ) );
	}
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Mesh;
	chunk.name = base + "/mesh" + std::to_string( m_count++ );
	chunk.bytes = package::EncodeMesh( cooked );
	const uint16_t index = uint16_t( m_item.chunks.size() );
	m_item.chunks.push_back( std::move( chunk ) );
	m_meshes[int64_t( mesh->get_instance_id() )] = index;
	return index;
}

uint16_t LookCooker::MaterialChunk( const Ref<Material>& material, const std::string& base, const String& where, PackedStringArray& leftOut )
{
	if ( material.is_null() )
	{
		return package::kNoChunk;
	}
	if ( auto found = m_materials.find( int64_t( material->get_instance_id() ) ); found != m_materials.end() )
	{
		return found->second;
	}
	auto* standard = Object::cast_to<StandardMaterial3D>( material.ptr() );
	if ( standard == nullptr || material->get_class() != String( "StandardMaterial3D" ) )
	{
		leftOut.push_back( where + String( ": a " ) + material->get_class() + String( " (a look's materials are StandardMaterial3D's)" ) );
		m_materials[int64_t( material->get_instance_id() )] = package::kNoChunk;
		return package::kNoChunk;
	}
	package::Material cooked;
	std::set<String> mapped;
	for ( const package::FieldValue& v : CookFields( package::FieldKind::Material, standard, Fresh().ptr(), mapped, where + String( "'s material" ), leftOut ) )
	{
		cooked.fields.push_back( { package::MaterialField( v.field ), v.numbers } );
	}
	// Every other property as a fresh material has it, or it is not drawn as the scene has it.
	OtherProperties( standard, Fresh().ptr(), mapped, where + String( "'s material" ), leftOut );
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Material;
	chunk.name = base + "/material" + std::to_string( m_count++ );
	chunk.bytes = package::EncodeMaterial( cooked );
	const uint16_t index = uint16_t( m_item.chunks.size() );
	m_item.chunks.push_back( std::move( chunk ) );
	m_materials[int64_t( material->get_instance_id() )] = index;
	return index;
}

void LookCooker::Cook( Node* root, const std::string& name, PackedStringArray& leftOut )
{
	package::Look look;
	look.carried = ToArray( CbItem::CarryFrameUnder( root ) );
	PackedStringArray left;
	bool moves = false; // (something in it reacts, emits, lights or plays: not still)
	std::map<Node*, int> partOf;
	std::vector<std::pair<size_t, AnimationPlayer*>> players;
	// A part a node, parents first (in the scene's order); what is the simulation's is no part of the
	// look (its body's shapes, its motions); what a look cannot hold is left out, with what is under it.
	std::function<void( Node*, int, Node* )> walk = [&]( Node* n, int parent, Node* parentNode ) {
		const String path = n == root ? String( "." ) : String( root->get_path_to( n ) );
		if ( n != root && n->get_script().get_type() != Variant::NIL )
		{
			left.push_back( path + String( " has a script" ) );
			return;
		}
		// (A part of a kind of several bodies, another kind's scene under it: drawn as its own entity.)
		if ( n != root && Object::cast_to<CbEntity>( n ) != nullptr )
		{
			return;
		}
		// (An item's body is only its shapes; a kind's has its meshes under it: a part, as a Node3D.)
		const bool itemBody = n != root && Object::cast_to<CbBody>( n ) != nullptr && Object::cast_to<CbItem>( root ) != nullptr;
		if ( Object::cast_to<CollisionShape3D>( n ) != nullptr || Object::cast_to<Area3D>( n ) != nullptr ||
			 Object::cast_to<CbMotionSet>( n ) != nullptr || Object::cast_to<CbJoint>( n ) != nullptr || Object::cast_to<CbSeat>( n ) != nullptr ||
			 itemBody )
		{
			return; // (the simulation's: its body, its shapes, its motions, its joints and wheels, its seat)
		}
		package::Part part;
		part.name = Utf8( n->get_name() );
		part.parent = int16_t( parent );
		if ( auto* rules = Object::cast_to<CbRules>( n ) )
		{
			// Its sheet (a sheet chunk of the item, by its path): a part since M302.
			const String sheet = rules->get_sheet();
			if ( sheet.is_empty() )
			{
				return;
			}
			if ( n == root || n->get_child_count() > 0 )
			{
				left.push_back( path + String( ": rules with nodes under them, or at the scene's root" ) );
				return;
			}
			part.kind = package::PartKind::Rules;
			part.sheet = Utf8( sheet );
			moves = moves || RulesDoSomething( rules->SheetText() );
		}
		if ( auto* link = Object::cast_to<CbLinkLook>( n ) )
		{
			// What a motion's line looks like (M305: the grapple's rope): its motion, its scene (a look
			// of the item), the socket it starts at.
			if ( n == root || n->get_child_count() > 0 )
			{
				left.push_back( path + String( ": a link look with nodes under it, or at the scene's root" ) );
				return;
			}
			part.kind = package::PartKind::Link;
			part.linkMotion = Utf8( link->get_motion().strip_edges() );
			part.linkScene = Utf8( link->get_scene() );
			part.linkFrom = Utf8( link->get_from().strip_edges() );
			moves = true;
		}
		if ( auto* spatial = Object::cast_to<Node3D>( n ) )
		{
			part.visible = spatial->is_visible();
		}
		// (A soft body is a mesh too, but one that would lie still: left out, said.)
		if ( auto* mi = n->get_class() == String( "MeshInstance3D" ) ? Object::cast_to<MeshInstance3D>( n ) : nullptr )
		{
			Ref<Mesh> mesh = mi->get_mesh();
			const std::string base = name;
			const uint16_t meshChunk = MeshChunk( mesh, base, path, left );
			if ( meshChunk != package::kNoChunk )
			{
				part.kind = package::PartKind::Mesh;
				part.mesh = meshChunk;
				part.castShadow = uint8_t( std::clamp<int64_t>( int64_t( mi->get_cast_shadows_setting() ), 0, 3 ) );
				part.layers = std::max<uint32_t>( 1u, mi->get_layer_mask() & 0xFFFFFu );
				const Ref<Material> all = mi->get_material_override();
				const int32_t surfaces = std::min<int32_t>( mesh->get_surface_count(), int32_t( package::kMaxSurfaces ) );
				for ( int32_t s = 0; s < surfaces; ++s )
				{
					Ref<Material> material = all.is_valid() ? all : mi->get_surface_override_material( s );
					material = material.is_valid() ? material : mesh->surface_get_material( s );
					part.materials.push_back( MaterialChunk( material, base, path, left ) );
					// (A material local to its scene is each instance's own: a reaction that changes one
					// bat's glow changes no other's.)
					part.ownMaterials = part.ownMaterials || ( material.is_valid() && material->is_local_to_scene() );
				}
				// (Trailing defaults are the mesh's own: the same.)
				while ( part.materials.empty() == false && part.materials.back() == package::kNoChunk )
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
			part.kind = package::PartKind::Bone;
			part.bone = Utf8( bone->get_bone_name() );
		}
		else if ( auto* particles = Object::cast_to<GPUParticles3D>( n ) )
		{
			CookEmitter( particles, part, name, path, left );
			moves = true;
		}
		else if ( Object::cast_to<OmniLight3D>( n ) != nullptr || Object::cast_to<SpotLight3D>( n ) != nullptr )
		{
			part.kind = package::PartKind::Light;
			part.lightKind = Object::cast_to<SpotLight3D>( n ) != nullptr ? 1 : 0;
			Object* fresh = part.lightKind == 1 ? static_cast<Object*>( Freshest().spot ) : static_cast<Object*>( Freshest().omni );
			std::set<String> mapped;
			part.fields = CookFields( package::FieldKind::Light, n, fresh, mapped, path, left );
			OtherProperties( n, fresh, mapped, path, left );
			moves = true;
		}
		else if ( auto* player = Object::cast_to<AnimationPlayer>( n ) )
		{
			part.kind = package::PartKind::Player;
			CookPlayer( player, part, path, left );
			players.emplace_back( look.parts.size(), player );
			moves = true;
		}
		else if ( auto* prompt = Object::cast_to<CbPrompt>( n ) )
		{
			// What E does, to what (its numbers are its kind's, the server's).
			part.kind = package::PartKind::Prompt;
			part.promptAction = Utf8( prompt->get_action_text().strip_edges() );
			part.promptObject = Utf8( prompt->get_object_text().strip_edges() );
			moves = true; // (shown and hidden: drawn as nodes)
		}
		else if ( Object::cast_to<CbRules>( n ) != nullptr || Object::cast_to<CbLinkLook>( n ) != nullptr )
		{
		}
		else if ( Object::cast_to<Marker3D>( n ) == nullptr && n->get_class() != String( "Node3D" ) && n->get_class() != String( "Node" ) &&
				  ( n != root || Object::cast_to<CbEntity>( n ) == nullptr ) && Object::cast_to<CbBody>( n ) == nullptr )
		{
			// (Built as a Node3D, a node of another class would lose what it is: a prompt's label, a
			// link's look. The scene's root may be its CbItem, or a kind's CbEntity: what is carried
			// where is the look's; a kind's body is where its meshes are.)
			left.push_back( path + String( " (" ) + n->get_class() + String( ")" ) );
			return;
		}
		// Its place in its parent part's frame (as the scene's nodes have it, any node between too).
		part.transform = ToArray( n == root ? Transform3D() : InFrameOf( parentNode, n ) );
		const int index = int( look.parts.size() );
		partOf[n] = index;
		look.parts.push_back( std::move( part ) );
		for ( int i = 0; i < n->get_child_count(); ++i )
		{
			walk( n->get_child( i ), index, n );
		}
	};
	walk( root, -1, nullptr );
	// A player's tracks start at its root node (its parent, as a rule): a part.
	for ( const auto& [index, player] : players )
	{
		Node* from = player->get_node_or_null( player->get_root_node() );
		auto found = from != nullptr ? partOf.find( from ) : partOf.end();
		if ( found == partOf.end() )
		{
			left.push_back( String( root->get_path_to( player ) ) + String( ": its root is no part of the look" ) );
			continue;
		}
		look.parts[index].playerRoot = int16_t( found->second );
	}
	look.complete = left.is_empty();
	look.still = moves == false;
	if ( look.parts.empty() )
	{
		// (Not even its root: no look; it stays its scene.)
		for ( const String& line : left )
		{
			leftOut.push_back( String::utf8( name.c_str() ) + String( ": " ) + line );
		}
		return;
	}
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Look;
	chunk.name = name;
	chunk.bytes = package::EncodeLook( look );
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
	std::string out = Utf8( name ).substr( 0, package::kMaxName );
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
	package::Look look;
	look.character = true;
	package::Character& body = look.body;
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
		body.driver = uint8_t( ( driver->get_retarget() ? package::Character::kRetarget : 0 ) | ( driver->get_use_slot_color() ? package::Character::kSlotColor : 0 ) );
		const Color c = driver->get_body_color();
		body.bodyColor = { std::clamp( float( c.r ), 0.0f, 1.0f ), std::clamp( float( c.g ), 0.0f, 1.0f ), std::clamp( float( c.b ), 0.0f, 1.0f ),
						   std::clamp( float( c.a ), 0.0f, 1.0f ) };
		target = driver->get_skeleton_path().is_empty() ? nullptr : Object::cast_to<Skeleton3D>( driver->get_node_or_null( driver->get_skeleton_path() ) );
		if ( target == nullptr && driver->get_draw_bone_boxes() )
		{
			body.driver |= package::Character::kBoneBoxes;
		}
	}
	if ( target != nullptr )
	{
		const int count = std::min( target->get_bone_count(), int( package::kMaxBones ) );
		for ( int b = 0; b < count; ++b )
		{
			package::Bone bone;
			bone.name = Utf8( target->get_bone_name( b ) ).substr( 0, package::kMaxName );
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
		package::Part part;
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
			part.kind = package::PartKind::Socket;
			part.bone = Utf8( socket->get_bone() ).substr( 0, package::kMaxName );
			look.parts.push_back( std::move( part ) );
			return;
		}
		if ( auto* mi = Object::cast_to<MeshInstance3D>( n ); mi != nullptr && mi->get_mesh().is_valid() )
		{
			Ref<Mesh> mesh = mi->get_mesh();
			Node* skinnedTo = mi->get_skeleton_path().is_empty() ? nullptr : mi->get_node_or_null( mi->get_skeleton_path() );
			const bool skinned = target != nullptr && skinnedTo == target;
			const uint16_t meshChunk = MeshChunk( mesh, base, path, left, skinned );
			if ( meshChunk != package::kNoChunk )
			{
				part.kind = package::PartKind::Mesh;
				part.mesh = meshChunk;
				part.castShadow = uint8_t( std::clamp<int64_t>( int64_t( mi->get_cast_shadows_setting() ), 0, 3 ) );
				part.layers = std::max<uint32_t>( 1u, mi->get_layer_mask() & 0xFFFFFu );
				const Ref<Material> all = mi->get_material_override();
				for ( int32_t s = 0; s < std::min<int32_t>( mesh->get_surface_count(), int32_t( package::kMaxSurfaces ) ); ++s )
				{
					Ref<Material> material = all.is_valid() ? all : mi->get_surface_override_material( s );
					material = material.is_valid() ? material : mesh->surface_get_material( s );
					part.materials.push_back( MaterialChunk( material, base, path, left ) );
				}
				while ( part.materials.empty() == false && part.materials.back() == package::kNoChunk )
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
			part.kind = package::PartKind::Bone;
			part.bone = Utf8( attachment->get_bone_name() ).substr( 0, package::kMaxName );
		}
		const int index = int( look.parts.size() );
		if ( n == target )
		{
			body.skeletonPart = uint16_t( index );
		}
		look.parts.push_back( std::move( part ) );
		for ( int i = 0; i < n->get_child_count() && look.parts.size() < package::kMaxParts; ++i )
		{
			walk( n->get_child( i ), index, n );
		}
	};
	walk( root, -1, nullptr );
	look.complete = left.is_empty();
	package::Chunk chunk;
	chunk.kind = package::ChunkKind::Look;
	chunk.name = name;
	chunk.bytes = package::EncodeLook( look );
	m_item.chunks.push_back( std::move( chunk ) );
	for ( const String& line : left )
	{
		leftOut.push_back( String::utf8( name.c_str() ) + String( ": " ) + line );
	}
}

std::unique_ptr<anim::AnimSet> AnimSetOfItem( const package::Package& item, const std::string& name, std::string& error )
{
	const std::string folder = "characters/" + name + "/";
	std::string warnings;
	return anim::AnimSet::Load(
		[&]( const std::string& file, std::string& out ) {
			for ( const package::Chunk& chunk : item.chunks )
			{
				if ( ( chunk.kind == package::ChunkKind::SimCfg || chunk.kind == package::ChunkKind::Ozz ) && chunk.name == folder + file )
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

Ref<ArrayMesh> BuildMesh( const package::Mesh& mesh )
{
	Ref<ArrayMesh> out;
	out.instantiate();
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
	return out;
}

Ref<StandardMaterial3D> BuildMaterial( const package::Material& material )
{
	Ref<StandardMaterial3D> out;
	out.instantiate();
	std::vector<package::FieldValue> fields;
	for ( const package::MaterialValue& value : material.fields )
	{
		fields.push_back( { uint16_t( value.field ), value.numbers } );
	}
	SetFields( package::FieldKind::Material, out.ptr(), fields );
	return out;
}

std::shared_ptr<ItemLook> ItemLook::FromCooked( std::shared_ptr<const package::Package> source, size_t lookChunk, std::shared_ptr<CookedResources> resources )
{
	if ( source == nullptr || resources == nullptr )
	{
		return nullptr;
	}
	std::shared_ptr<ItemLook> look = FromCooked( *source, lookChunk, *resources );
	if ( look != nullptr )
	{
		look->m_source = std::move( source );
		look->m_sourceChunk = lookChunk;
		look->m_resources = std::move( resources );
	}
	return look;
}

std::shared_ptr<ItemLook> ItemLook::FromCooked( const package::Package& cooked, size_t lookChunk, CookedResources& resources )
{
	const package::Look* source = lookChunk < cooked.chunks.size() ? std::get_if<package::Look>( &cooked.chunks[lookChunk].read ) : nullptr;
	if ( source == nullptr )
	{
		return nullptr;
	}
	auto look = std::make_shared<ItemLook>();
	look->m_complete = source->complete;
	look->m_inCarriedFrame = FromArray( source->carried ).affine_inverse();
	look->m_why = source->complete == false ? String( "its scene does more than its cooked look holds" )
				  : source->still == false	 ? String( "it reacts, emits, lights or plays (drawn as nodes built from its look)" )
											 : String();
	std::vector<Transform3D> places( source->parts.size() );
	std::vector<bool> shown( source->parts.size() );
	std::vector<String> paths( source->parts.size() );
	for ( size_t i = 0; i < source->parts.size(); ++i )
	{
		const package::Part& part = source->parts[i];
		const bool top = part.parent < 0;
		places[i] = ( top ? Transform3D() : places[size_t( part.parent )] ) * ( i == 0 ? Transform3D() : FromArray( part.transform ) );
		shown[i] = part.visible && ( top || shown[size_t( part.parent )] );
		const String name = String::utf8( part.name.c_str() );
		paths[i] = top ? String( "." ) : part.parent == 0 ? name : paths[size_t( part.parent )] + String( "/" ) + name;
		TreePart node;
		node.kind = int( part.kind );
		node.parent = part.parent;
		node.path = paths[i];
		node.local = i == 0 ? Transform3D() : FromArray( part.transform );
		node.visible = part.visible;
		node.cooked = i;
		node.sheet = cooked_looks::PathIn( cooked, String::utf8( cooked.chunks[lookChunk].name.c_str() ), String::utf8( part.sheet.c_str() ) );
		look->m_tree.push_back( node );
		if ( part.kind != package::PartKind::Mesh || shown[i] == false )
		{
			continue; // (a hidden mesh is no part to draw: M300; its node stays, hidden)
		}
		look->m_tree.back().mesh = int( look->m_parts.size() );
		Ref<ArrayMesh>& mesh = resources.meshes[part.mesh];
		if ( mesh.is_null() )
		{
			const package::Mesh* arrays = part.mesh < cooked.chunks.size() ? std::get_if<package::Mesh>( &cooked.chunks[part.mesh].read ) : nullptr;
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
			const uint16_t m = size_t( s ) < part.materials.size() ? part.materials[size_t( s )] : package::kNoChunk;
			Ref<StandardMaterial3D> material;
			if ( m != package::kNoChunk )
			{
				Ref<StandardMaterial3D>& made = resources.materials[m];
				if ( made.is_null() )
				{
					if ( const package::Material* fields = std::get_if<package::Material>( &cooked.chunks[m].read ) )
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
	package::Package cooked;
	cooked.mod = "scene";
	LookCooker cooker( cooked );
	PackedStringArray leftOut;
	cooker.Cook( root, "res://scene.tscn", leftOut );
	std::vector<uint8_t> bytes = package::Write( cooked );
	package::Package read;
	std::string why;
	if ( package::Read( bytes.data(), bytes.size(), read, why ) == false )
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
			CompareFieldList( package::FieldKind::Material, standard, drawn.is_valid() ? drawn.ptr() : Fresh().ptr(), which + String( "its material: " ), out );
		}
	}
	if ( complete )
	{
		// What the scene shows that the look does not draw.
		std::function<void( Node* )> walk = [&]( Node* n ) {
			if ( n != root && Object::cast_to<CbEntity>( n ) != nullptr )
			{
				return; // (a part of a kind of several bodies: its own entity's look)
			}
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

std::shared_ptr<CharacterLook> CharacterLook::FromCooked( const package::Package& cooked, size_t lookChunk, CookedResources& resources,
														  const anim::AnimSet& set )
{
	const package::Look* source = lookChunk < cooked.chunks.size() ? std::get_if<package::Look>( &cooked.chunks[lookChunk].read ) : nullptr;
	if ( source == nullptr || source->character == false )
	{
		return nullptr;
	}
	const package::Character& body = source->body;
	auto look = std::make_shared<CharacterLook>();
	const size_t count = source->parts.size();
	std::vector<Transform3D> places( count );
	std::vector<bool> shown( count );
	for ( size_t i = 0; i < count; ++i )
	{
		const package::Part& part = source->parts[i];
		const bool top = part.parent < 0;
		places[i] = ( top ? Transform3D() : places[size_t( part.parent )] ) * ( i == 0 ? Transform3D() : FromArray( part.transform ) );
		shown[i] = part.visible && ( top || shown[size_t( part.parent )] );
	}
	look->m_poseInRoot = FromArray( body.poseInRoot );
	look->m_useSlotColor = ( body.driver & package::Character::kSlotColor ) != 0;
	look->m_bodyColor = Color( body.bodyColor[0], body.bodyColor[1], body.bodyColor[2], body.bodyColor[3] );
	look->m_retarget = ( body.driver & package::Character::kRetarget ) != 0;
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
	else if ( body.driver & package::Character::kBoneBoxes )
	{
		look->AddBoxes( set );
	}
	for ( size_t i = 0; i < count; ++i )
	{
		const package::Part& part = source->parts[i];
		if ( part.kind == package::PartKind::Socket )
		{
			Socket s;
			s.name = String::utf8( part.name.c_str() );
			s.bone = String::utf8( part.bone.c_str() );
			const package::Part* parent = part.parent >= 0 ? &source->parts[size_t( part.parent )] : nullptr;
			if ( parent != nullptr && parent->kind == package::PartKind::Bone )
			{
				s.bone = s.bone.is_empty() ? String::utf8( parent->bone.c_str() ) : s.bone;
				s.local = FromArray( part.transform );
			}
			look->m_sockets.push_back( s );
			continue;
		}
		if ( part.kind != package::PartKind::Mesh || shown[i] == false )
		{
			continue;
		}
		Ref<ArrayMesh>& mesh = resources.meshes[part.mesh];
		if ( mesh.is_null() )
		{
			if ( const package::Mesh* arrays = part.mesh < cooked.chunks.size() ? std::get_if<package::Mesh>( &cooked.chunks[part.mesh].read ) : nullptr )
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
				if ( source->parts[size_t( p )].kind == package::PartKind::Bone )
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
			const uint16_t chunk = size_t( s ) < part.materials.size() ? part.materials[size_t( s )] : package::kNoChunk;
			Ref<StandardMaterial3D> material;
			if ( chunk != package::kNoChunk )
			{
				Ref<StandardMaterial3D>& made = resources.materials[chunk];
				if ( made.is_null() )
				{
					if ( const package::Material* fields = std::get_if<package::Material>( &cooked.chunks[chunk].read ) )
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
	Object* a = want.is_valid() ? static_cast<Object*>( want.ptr() ) : Fresh().ptr();
	Object* b = have.is_valid() ? static_cast<Object*>( have.ptr() ) : Fresh().ptr();
	CompareFieldList( package::FieldKind::Material, a, b, which + String( "its material: " ), out );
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
		package::Package cooked;
		cooked.mod = "scene";
		LookCooker cooker( cooked );
		cooker.CookCharacter( root, "res://character.tscn", *scene, leftOut );
		std::vector<uint8_t> bytes = package::Write( cooked );
		package::Package read;
		std::string why;
		CookedResources resources;
		if ( package::Read( bytes.data(), bytes.size(), read, why ) == false )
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
	// Cooked in memory as Publish cooks a character package, and drawn from that when nothing of it is
	// left out (else from its nodes, until its effects and tracks are cooked: M302).
	package::Package cooked;
	cooked.mod = "scene";
	LookCooker cooker( cooked );
	PackedStringArray leftOut;
	cooker.CookCharacter( root, "res://character.tscn", *scene, leftOut );
	std::vector<uint8_t> bytes = package::Write( cooked );
	package::Package read;
	std::string why;
	if ( leftOut.is_empty() == false || package::Read( bytes.data(), bytes.size(), read, why ) == false )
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

// --- Effects: emitters, lights, rules, players (M302) ---------------------------------------------

namespace
{

// A track's path's part ("Model/Sparks", "."): names a part can have.
bool TrackTarget( const String& target )
{
	if ( target == String( "." ) )
	{
		return true;
	}
	for ( const String& piece : target.split( "/" ) )
	{
		const std::string name = Utf8( piece );
		if ( name.empty() || name.size() > package::kMaxName ||
			 std::any_of( name.begin(), name.end(), []( char c ) {
				 return ( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '-' || c == ' ' ) == false;
			 } ) )
		{
			return false;
		}
	}
	return true;
}

void CookPlayer( AnimationPlayer* player, package::Part& part, const String& path, PackedStringArray& left )
{
	if ( player->get_speed_scale() != 1.0 )
	{
		left.push_back( path + String( ": its speed" ) );
	}
	const PackedStringArray names = player->get_animation_list();
	for ( const String& name : names )
	{
		Ref<Animation> animation = player->get_animation( name );
		if ( animation.is_null() || name.contains( "/" ) || name.length() > int64_t( package::kMaxName ) )
		{
			left.push_back( path + String( ": the animation " ) + name + String( " (one of another library, or its name)" ) );
			continue;
		}
		package::Animation out;
		out.name = Utf8( name );
		out.length = float( animation->get_length() );
		out.loop = uint8_t( std::clamp<int64_t>( int64_t( animation->get_loop_mode() ), 0, 2 ) );
		for ( int32_t t = 0; t < animation->get_track_count(); ++t )
		{
			const String trackPath = String( animation->track_get_path( t ) );
			const String which = path + String( ": " ) + name + String( ": " ) + trackPath + String( ": " );
			const int colon = trackPath.find( ":" );
			const String target = colon >= 0 ? trackPath.substr( 0, colon ) : trackPath;
			const String property = colon >= 0 ? trackPath.substr( colon + 1 ) : String();
			const package::TrackProperty* known = package::TrackPropertyNamed( Utf8( property ) );
			if ( animation->track_get_type( t ) != Animation::TYPE_VALUE || known == nullptr || TrackTarget( target ) == false ||
				 animation->track_is_enabled( t ) == false || animation->track_get_interpolation_loop_wrap( t ) == false )
			{
				left.push_back( which + String( "a track of values of the list (visible, emitting, position, rotation, scale, light_energy, light_color) only" ) );
				continue;
			}
			package::Track track;
			track.target = Utf8( target );
			track.property = known->id;
			track.interpolation = uint8_t( std::clamp<int64_t>( int64_t( animation->track_get_interpolation_type( t ) ), 0, 4 ) );
			track.update = uint8_t( std::clamp<int64_t>( int64_t( animation->value_track_get_update_mode( t ) ), 0, 2 ) );
			bool fits = true;
			for ( int32_t k = 0; k < animation->track_get_key_count( t ); ++k )
			{
				std::array<float, 4> n{};
				fits = fits && NumbersOf( animation->track_get_key_value( t, k ), n );
				track.times.push_back( float( animation->track_get_key_time( t, k ) ) );
				for ( size_t c = 0; c < known->channels; ++c )
				{
					fits = fits && std::isfinite( n[c] ) && n[c] >= known->lo && n[c] <= known->hi;
					track.values.push_back( std::isfinite( n[c] ) ? std::clamp( n[c], known->lo, known->hi ) : known->lo );
				}
				track.transitions.push_back( std::clamp( float( animation->track_get_key_transition( t, k ) ), -1000.0f, 1000.0f ) );
			}
			if ( fits == false )
			{
				left.push_back( which + String( "a key out of its property's range" ) );
			}
			out.tracks.push_back( std::move( track ) );
		}
		part.animations.push_back( std::move( out ) );
	}
	// The animation it plays when the look is shown (an effect's light fading, a glow pulsing).
	const std::string autoplay = Utf8( player->get_autoplay() );
	for ( size_t a = 0; a < part.animations.size() && autoplay.empty() == false; ++a )
	{
		part.autoplay = part.animations[a].name == autoplay ? int16_t( a ) : part.autoplay;
	}
	if ( autoplay.empty() == false && part.autoplay < 0 )
	{
		left.push_back( path + String( ": its autoplay, " ) + player->get_autoplay() + String( " (none of its animations)" ) );
	}
}

Variant TrackValue( const package::TrackProperty& property, const float* n )
{
	if ( property.integral )
	{
		return n[0] != 0.0f;
	}
	if ( property.channels == 3 )
	{
		return property.color ? Variant( Color( n[0], n[1], n[2] ) ) : Variant( Vector3( n[0], n[1], n[2] ) );
	}
	return double( n[0] );
}

Ref<AnimationLibrary> BuildLibrary( const package::Part& part )
{
	Ref<AnimationLibrary> library;
	library.instantiate();
	for ( const package::Animation& a : part.animations )
	{
		Ref<Animation> animation;
		animation.instantiate();
		animation->set_length( a.length );
		animation->set_loop_mode( Animation::LoopMode( a.loop ) );
		for ( const package::Track& track : a.tracks )
		{
			const package::TrackProperty* property = package::TrackPropertyOf( track.property );
			if ( property == nullptr )
			{
				continue;
			}
			const int32_t t = animation->add_track( Animation::TYPE_VALUE );
			animation->track_set_path( t, NodePath( String::utf8( track.target.c_str() ) + String( ":" ) + String( property->name ) ) );
			animation->track_set_interpolation_type( t, Animation::InterpolationType( track.interpolation ) );
			animation->value_track_set_update_mode( t, Animation::UpdateMode( track.update ) );
			for ( size_t k = 0; k < track.times.size(); ++k )
			{
				animation->track_insert_key( t, track.times[k], TrackValue( *property, &track.values[k * property->channels] ), track.transitions[k] );
			}
		}
		library->add_animation( StringName( String::utf8( a.name.c_str() ) ), animation );
	}
	return library;
}

// The part paths of a look ("." its root), as its parts name them.
std::vector<String> PartPaths( const package::Look& look )
{
	std::vector<String> paths( look.parts.size() );
	for ( size_t i = 0; i < look.parts.size(); ++i )
	{
		const package::Part& part = look.parts[i];
		const String name = String::utf8( part.name.c_str() );
		paths[i] = part.parent < 0 ? String( "." ) : part.parent == 0 ? name : paths[size_t( part.parent )] + String( "/" ) + name;
	}
	return paths;
}

} // namespace

void LookCooker::CookEmitter( GPUParticles3D* particles, package::Part& part, const std::string& base, const String& path, PackedStringArray& left )
{
	part.kind = package::PartKind::Emitter;
	part.castShadow = uint8_t( std::clamp<int64_t>( int64_t( particles->get_cast_shadows_setting() ), 0, 3 ) );
	Fresher& fresh = Freshest();
	auto* process = Object::cast_to<ParticleProcessMaterial>( particles->get_process_material().ptr() );
	if ( process == nullptr )
	{
		left.push_back( path + String( ": its process material is not a ParticleProcessMaterial" ) );
		return;
	}
	std::set<String> mapped = { "process_material", "draw_passes", "draw_pass_1", "cast_shadow" };
	part.fields = CookFields( package::FieldKind::Emitter, particles, fresh.particles, mapped, path, left );
	OtherProperties( particles, fresh.particles, mapped, path, left );
	mapped.insert( "color_ramp" );
	mapped.insert( "scale_curve" );
	OtherProperties( process, fresh.process.ptr(), mapped, path + String( "'s process material" ), left );
	// Its colour over its life, and its scale.
	if ( Ref<Texture2D> ramp = process->get_color_ramp(); ramp.is_valid() )
	{
		auto* texture = Object::cast_to<GradientTexture1D>( ramp.ptr() );
		Ref<Gradient> gradient = texture != nullptr ? texture->get_gradient() : Ref<Gradient>();
		if ( gradient.is_null() || texture->get_width() != 256 || texture->is_using_hdr() || int( gradient->get_interpolation_color_space() ) != 0 ||
			 gradient->get_point_count() > 64 )
		{
			left.push_back( path + String( ": its colour ramp (a GradientTexture1D of 256, at most 64 points, sRGB)" ) );
		}
		else
		{
			part.rampInterpolation = uint8_t( std::clamp<int64_t>( int64_t( gradient->get_interpolation_mode() ), 0, 2 ) );
			for ( int32_t k = 0; k < gradient->get_point_count(); ++k )
			{
				const Color c = gradient->get_color( k );
				part.ramp.push_back( { float( gradient->get_offset( k ) ), { float( c.r ), float( c.g ), float( c.b ), float( c.a ) } } );
			}
		}
	}
	if ( Ref<Texture2D> scale = process->get_param_texture( ParticleProcessMaterial::PARAM_SCALE ); scale.is_valid() )
	{
		auto* texture = Object::cast_to<CurveTexture>( scale.ptr() );
		Ref<Curve> curve = texture != nullptr ? texture->get_curve() : Ref<Curve>();
		if ( curve.is_null() || texture->get_width() != 256 || int( texture->get_texture_mode() ) != 0 || curve->get_point_count() > 64 ||
			 curve->get_min_domain() != 0.0f || curve->get_max_domain() != 1.0f || curve->get_bake_resolution() != 100 )
		{
			left.push_back( path + String( ": its scale curve (a CurveTexture of 256, at most 64 points, from 0 to 1)" ) );
		}
		else
		{
			part.curveMin = float( curve->get_min_value() );
			part.curveMax = float( curve->get_max_value() );
			for ( int32_t k = 0; k < curve->get_point_count(); ++k )
			{
				const Vector2 at = curve->get_point_position( k );
				part.curve.push_back( { float( at.x ), float( at.y ), float( curve->get_point_left_tangent( k ) ), float( curve->get_point_right_tangent( k ) ),
										uint8_t( curve->get_point_left_mode( k ) ), uint8_t( curve->get_point_right_mode( k ) ) } );
			}
		}
	}
	// Its draw pass: a mesh and the mesh's material.
	if ( particles->get_draw_passes() > 1 )
	{
		left.push_back( path + String( ": more than one draw pass" ) );
	}
	if ( Ref<Mesh> mesh = particles->get_draw_pass_mesh( 0 ); mesh.is_valid() )
	{
		part.drawMesh = MeshChunk( mesh, base, path + String( "'s draw pass" ), left );
		part.drawMaterial = mesh->get_surface_count() > 0 ? MaterialChunk( mesh->surface_get_material( 0 ), base, path + String( "'s draw pass" ), left ) : package::kNoChunk;
		if ( mesh->get_surface_count() > 1 )
		{
			left.push_back( path + String( ": its draw pass has more than one surface" ) );
		}
	}
}

Node* BuildPart( const package::Package& cooked, size_t lookChunk, size_t index, CookedResources& resources )
{
	const package::Look* look = lookChunk < cooked.chunks.size() ? std::get_if<package::Look>( &cooked.chunks[lookChunk].read ) : nullptr;
	if ( look == nullptr || index >= look->parts.size() )
	{
		return nullptr;
	}
	const package::Part& part = look->parts[index];
	const size_t i = index;
	auto meshOf = [&]( uint16_t chunk ) -> Ref<ArrayMesh> {
		Ref<ArrayMesh>& mesh = resources.meshes[chunk];
		if ( mesh.is_null() )
		{
			if ( const package::Mesh* arrays = chunk < cooked.chunks.size() ? std::get_if<package::Mesh>( &cooked.chunks[chunk].read ) : nullptr )
			{
				mesh = BuildMesh( *arrays );
			}
		}
		return mesh;
	};
	auto materialOf = [&]( uint16_t chunk ) -> Ref<StandardMaterial3D> {
		if ( chunk == package::kNoChunk )
		{
			return Ref<StandardMaterial3D>();
		}
		Ref<StandardMaterial3D>& material = resources.materials[chunk];
		if ( material.is_null() )
		{
			if ( const package::Material* fields = chunk < cooked.chunks.size() ? std::get_if<package::Material>( &cooked.chunks[chunk].read ) : nullptr )
			{
				material = BuildMaterial( *fields );
			}
		}
		return material;
	};
	Node* n = nullptr;
	switch ( part.kind )
	{
		case package::PartKind::Mesh:
		{
			auto* mi = memnew( MeshInstance3D );
			Ref<ArrayMesh> mesh = meshOf( part.mesh );
			mi->set_mesh( mesh );
			for ( size_t s = 0; s < part.materials.size() && mesh.is_valid() && int32_t( s ) < mesh->get_surface_count(); ++s )
			{
				Ref<StandardMaterial3D> material = materialOf( part.materials[s] );
				if ( material.is_valid() && part.ownMaterials )
				{
					material = material->duplicate();
				}
				mi->set_surface_override_material( int32_t( s ), material );
			}
			mi->set_cast_shadows_setting( GeometryInstance3D::ShadowCastingSetting( part.castShadow ) );
			mi->set_layer_mask( part.layers );
			n = mi;
			break;
		}
		case package::PartKind::Bone:
		{
			auto* attachment = memnew( BoneAttachment3D );
			attachment->set_bone_name( String::utf8( part.bone.c_str() ) );
			n = attachment;
			break;
		}
		case package::PartKind::Emitter:
		{
			auto* particles = memnew( GPUParticles3D );
			const uint32_t key = uint32_t( lookChunk ) << 16 | uint32_t( i );
			Ref<ParticleProcessMaterial>& process = resources.processes[key];
			if ( process.is_null() )
			{
				// (Shared by every instance of the scene, as its sub-resources are.)
				process.instantiate();
				if ( part.ramp.empty() == false )
				{
					Ref<Gradient> gradient;
					gradient.instantiate();
					PackedFloat32Array offsets;
					PackedColorArray colors;
					for ( const package::ColorPoint& point : part.ramp )
					{
						offsets.push_back( point.offset );
						colors.push_back( Color( point.color[0], point.color[1], point.color[2], point.color[3] ) );
					}
					gradient->set_offsets( offsets );
					gradient->set_colors( colors );
					gradient->set_interpolation_mode( Gradient::InterpolationMode( part.rampInterpolation ) );
					Ref<GradientTexture1D> texture;
					texture.instantiate();
					texture->set_gradient( gradient );
					process->set_color_ramp( texture );
				}
				if ( part.curve.empty() == false )
				{
					Ref<Curve> curve;
					curve.instantiate();
					curve->set_min_value( part.curveMin );
					curve->set_max_value( part.curveMax );
					for ( const package::CurvePoint& point : part.curve )
					{
						curve->add_point( Vector2( point.x, point.y ), point.left, point.right, Curve::TangentMode( point.leftMode ),
										  Curve::TangentMode( point.rightMode ) );
					}
					Ref<CurveTexture> texture;
					texture.instantiate();
					texture->set_curve( curve );
					process->set_param_texture( ParticleProcessMaterial::PARAM_SCALE, texture );
				}
			}
			particles->set_process_material( process );
			SetFields( package::FieldKind::Emitter, particles, part.fields );
			if ( part.drawMesh != package::kNoChunk )
			{
				Ref<ArrayMesh>& draw = resources.drawMeshes[uint32_t( part.drawMesh ) << 16 | part.drawMaterial];
				if ( draw.is_null() )
				{
					// (Its own copy of the mesh: a draw pass's material is its mesh's.)
					if ( const package::Mesh* arrays = std::get_if<package::Mesh>( &cooked.chunks[part.drawMesh].read ) )
					{
						draw = BuildMesh( *arrays );
						if ( draw->get_surface_count() > 0 )
						{
							draw->surface_set_material( 0, materialOf( part.drawMaterial ) );
						}
					}
				}
				particles->set_draw_passes( 1 );
				particles->set_draw_pass_mesh( 0, draw );
			}
			particles->set_cast_shadows_setting( GeometryInstance3D::ShadowCastingSetting( part.castShadow ) );
			n = particles;
			break;
		}
		case package::PartKind::Light:
		{
			Light3D* light = part.lightKind == 1 ? static_cast<Light3D*>( memnew( SpotLight3D ) ) : static_cast<Light3D*>( memnew( OmniLight3D ) );
			SetFields( package::FieldKind::Light, light, part.fields );
			n = light;
			break;
		}
		case package::PartKind::Rules:
		{
			auto* rules = memnew( CbRules );
			rules->set_sheet( cooked_looks::PathIn( cooked, String::utf8( cooked.chunks[lookChunk].name.c_str() ), String::utf8( part.sheet.c_str() ) ) );
			n = rules;
			break;
		}
		case package::PartKind::Prompt:
		{
			auto* prompt = memnew( CbPrompt );
			prompt->set_action_text( String::utf8( part.promptAction.c_str() ) );
			prompt->set_object_text( String::utf8( part.promptObject.c_str() ) );
			n = prompt;
			break;
		}
		case package::PartKind::Link:
		{
			auto* link = memnew( CbLinkLook );
			link->set_motion( String::utf8( part.linkMotion.c_str() ) );
			link->set_scene( cooked_looks::PathIn( cooked, String::utf8( cooked.chunks[lookChunk].name.c_str() ), String::utf8( part.linkScene.c_str() ) ) );
			link->set_from( String::utf8( part.linkFrom.c_str() ) );
			n = link;
			break;
		}
		case package::PartKind::Player:
		{
			auto* player = memnew( AnimationPlayer );
			Ref<AnimationLibrary>& library = resources.libraries[uint32_t( lookChunk ) << 16 | uint32_t( i )];
			if ( library.is_null() )
			{
				library = BuildLibrary( part );
			}
			player->add_animation_library( StringName(), library );
			if ( part.autoplay >= 0 && size_t( part.autoplay ) < part.animations.size() )
			{
				player->set_autoplay( String::utf8( part.animations[size_t( part.autoplay )].name.c_str() ) );
			}
			n = player;
			break;
		}
		default:
			n = memnew( Node3D );
			break;
	}
	return n;
}

Node* BuildScene( const package::Package& cooked, size_t lookChunk, CookedResources& resources )
{
	const package::Look* look = lookChunk < cooked.chunks.size() ? std::get_if<package::Look>( &cooked.chunks[lookChunk].read ) : nullptr;
	if ( look == nullptr || look->parts.empty() )
	{
		return nullptr;
	}
	std::vector<Node*> nodes( look->parts.size(), nullptr );
	for ( size_t i = 0; i < look->parts.size(); ++i )
	{
		const package::Part& part = look->parts[i];
		Node* n = BuildPart( cooked, lookChunk, i, resources );
		n->set_name( String::utf8( part.name.c_str() ) );
		if ( auto* spatial = Object::cast_to<Node3D>( n ) )
		{
			spatial->set_transform( i == 0 ? Transform3D() : FromArray( part.transform ) );
			spatial->set_visible( part.visible );
		}
		nodes[i] = n;
		if ( part.parent >= 0 && nodes[size_t( part.parent )] != nullptr )
		{
			nodes[size_t( part.parent )]->add_child( n );
		}
	}
	for ( size_t i = 0; i < look->parts.size(); ++i )
	{
		const package::Part& part = look->parts[i];
		if ( part.kind == package::PartKind::Player && part.playerRoot >= 0 )
		{
			auto* player = Object::cast_to<AnimationPlayer>( nodes[i] );
			player->set_root_node( player->get_path_to( nodes[size_t( part.playerRoot )] ) );
		}
	}
	return nodes[0];
}

PackedStringArray CompareScene( Node* scene, Node* built, const package::Look& look )
{
	PackedStringArray out;
	const std::vector<String> paths = PartPaths( look );
	for ( size_t i = 0; i < look.parts.size(); ++i )
	{
		const package::Part& part = look.parts[i];
		const String& path = paths[i];
		Node* x = path == String( "." ) ? scene : scene->get_node_or_null( NodePath( path ) );
		Node* y = path == String( "." ) ? built : built->get_node_or_null( NodePath( path ) );
		const String which = path + String( ": " );
		if ( x == nullptr || y == nullptr )
		{
			out.push_back( which + String( "not in both" ) );
			continue;
		}
		auto* a = Object::cast_to<Node3D>( x );
		auto* b = Object::cast_to<Node3D>( y );
		if ( a != nullptr && b != nullptr && ( InFrameOf( scene, a ).is_equal_approx( InFrameOf( built, b ) ) == false || a->is_visible() != b->is_visible() ) )
		{
			out.push_back( which + String( "its place or its being shown" ) );
		}
		switch ( part.kind )
		{
			case package::PartKind::Mesh:
			{
				auto* m = Object::cast_to<MeshInstance3D>( x );
				auto* n = Object::cast_to<MeshInstance3D>( y );
				if ( m == nullptr || n == nullptr || m->get_mesh().is_null() || n->get_mesh().is_null() ||
					 m->get_mesh()->get_surface_count() != n->get_mesh()->get_surface_count() )
				{
					out.push_back( which + String( "its mesh" ) );
					break;
				}
				if ( m->get_cast_shadows_setting() != n->get_cast_shadows_setting() || ( m->get_layer_mask() & 0xFFFFFu ) != n->get_layer_mask() )
				{
					out.push_back( which + String( "its shadow or layers" ) );
				}
				for ( int32_t s = 0; s < m->get_mesh()->get_surface_count(); ++s )
				{
					const String surface = which + String( "surface " ) + String::num_int64( s ) + String( ": " );
					CompareArrays( m->get_mesh(), n->get_mesh(), s, surface, out );
					Ref<Material> want = m->get_material_override();
					want = want.is_valid() ? want : m->get_surface_override_material( s );
					want = want.is_valid() ? want : m->get_mesh()->surface_get_material( s );
					Ref<Material> have = n->get_surface_override_material( s );
					have = have.is_valid() ? have : n->get_mesh()->surface_get_material( s );
					CompareFields( want, have, surface, out );
				}
				break;
			}
			case package::PartKind::Emitter:
			{
				auto* m = Object::cast_to<GPUParticles3D>( x );
				auto* n = Object::cast_to<GPUParticles3D>( y );
				if ( m == nullptr || n == nullptr )
				{
					out.push_back( which + String( "not an emitter in both" ) );
					break;
				}
				CompareFieldList( package::FieldKind::Emitter, m, n, which, out );
				if ( m->get_cast_shadows_setting() != n->get_cast_shadows_setting() )
				{
					out.push_back( which + String( "its shadow" ) );
				}
				auto* p = Object::cast_to<ParticleProcessMaterial>( m->get_process_material().ptr() );
				auto* q = Object::cast_to<ParticleProcessMaterial>( n->get_process_material().ptr() );
				auto* rampA = p != nullptr ? Object::cast_to<GradientTexture1D>( p->get_color_ramp().ptr() ) : nullptr;
				auto* rampB = q != nullptr ? Object::cast_to<GradientTexture1D>( q->get_color_ramp().ptr() ) : nullptr;
				if ( ( rampA == nullptr ) != ( rampB == nullptr ) ||
					 ( rampA != nullptr && ( rampA->get_gradient()->get_offsets() != rampB->get_gradient()->get_offsets() ||
											 rampA->get_gradient()->get_colors() != rampB->get_gradient()->get_colors() ||
											 rampA->get_gradient()->get_interpolation_mode() != rampB->get_gradient()->get_interpolation_mode() ) ) )
				{
					out.push_back( which + String( "its colour ramp" ) );
				}
				auto* curveA = p != nullptr ? Object::cast_to<CurveTexture>( p->get_param_texture( ParticleProcessMaterial::PARAM_SCALE ).ptr() ) : nullptr;
				auto* curveB = q != nullptr ? Object::cast_to<CurveTexture>( q->get_param_texture( ParticleProcessMaterial::PARAM_SCALE ).ptr() ) : nullptr;
				bool curves = ( curveA == nullptr ) == ( curveB == nullptr );
				if ( curves && curveA != nullptr )
				{
					Ref<Curve> c = curveA->get_curve(), d = curveB->get_curve();
					curves = c->get_point_count() == d->get_point_count() && c->get_min_value() == d->get_min_value() && c->get_max_value() == d->get_max_value();
					for ( int32_t k = 0; curves && k < c->get_point_count(); ++k )
					{
						curves = c->get_point_position( k ).is_equal_approx( d->get_point_position( k ) ) &&
								 Math::is_equal_approx( c->get_point_left_tangent( k ), d->get_point_left_tangent( k ) ) &&
								 Math::is_equal_approx( c->get_point_right_tangent( k ), d->get_point_right_tangent( k ) ) &&
								 c->get_point_left_mode( k ) == d->get_point_left_mode( k ) && c->get_point_right_mode( k ) == d->get_point_right_mode( k );
					}
				}
				if ( curves == false )
				{
					out.push_back( which + String( "its scale curve" ) );
				}
				Ref<Mesh> drawA = m->get_draw_pass_mesh( 0 ), drawB = n->get_draw_pass_mesh( 0 );
				if ( drawA.is_null() != drawB.is_null() || ( drawA.is_valid() && drawA->get_surface_count() != drawB->get_surface_count() ) )
				{
					out.push_back( which + String( "its draw pass" ) );
				}
				else if ( drawA.is_valid() && drawA->get_surface_count() > 0 )
				{
					CompareArrays( drawA, drawB, 0, which + String( "its draw pass: " ), out );
					CompareFields( drawA->surface_get_material( 0 ), drawB->surface_get_material( 0 ), which + String( "its draw pass: " ), out );
				}
				break;
			}
			case package::PartKind::Light:
				CompareFieldList( package::FieldKind::Light, x, y, which, out );
				if ( x->get_class() != y->get_class() )
				{
					out.push_back( which + String( "its kind of light" ) );
				}
				break;
			case package::PartKind::Rules:
			{
				auto* m = Object::cast_to<CbRules>( x );
				auto* n = Object::cast_to<CbRules>( y );
				if ( m == nullptr || n == nullptr || m->get_sheet() != n->get_sheet() )
				{
					out.push_back( which + String( "its sheet" ) );
				}
				break;
			}
			case package::PartKind::Prompt:
			{
				auto* m = Object::cast_to<CbPrompt>( x );
				auto* n = Object::cast_to<CbPrompt>( y );
				if ( m == nullptr || n == nullptr || m->get_action_text().strip_edges() != n->get_action_text() ||
					 m->get_object_text().strip_edges() != n->get_object_text() )
				{
					out.push_back( which + String( "its words" ) );
				}
				break;
			}
			case package::PartKind::Link:
			{
				auto* m = Object::cast_to<CbLinkLook>( x );
				auto* n = Object::cast_to<CbLinkLook>( y );
				if ( m == nullptr || n == nullptr || m->get_motion().strip_edges() != n->get_motion() || m->get_scene() != n->get_scene() ||
					 m->get_from().strip_edges() != n->get_from() )
				{
					out.push_back( which + String( "its motion, its scene or its socket" ) );
				}
				break;
			}
			case package::PartKind::Player:
			{
				auto* m = Object::cast_to<AnimationPlayer>( x );
				auto* n = Object::cast_to<AnimationPlayer>( y );
				if ( m == nullptr || n == nullptr || m->get_node_or_null( m->get_root_node() ) == nullptr ||
					 InFrameOf( scene, m->get_node_or_null( m->get_root_node() ) ) != InFrameOf( built, n->get_node_or_null( n->get_root_node() ) ) ||
					 m->get_animation_list() != n->get_animation_list() || String( m->get_autoplay() ) != String( n->get_autoplay() ) )
				{
					out.push_back( which + String( "its root, its animations or its autoplay" ) );
					break;
				}
				for ( const String& name : m->get_animation_list() )
				{
					Ref<Animation> c = m->get_animation( name ), d = n->get_animation( name );
					bool same = Math::is_equal_approx( c->get_length(), d->get_length() ) && c->get_loop_mode() == d->get_loop_mode() &&
								c->get_track_count() == d->get_track_count();
					for ( int32_t t = 0; same && t < c->get_track_count(); ++t )
					{
						same = c->track_get_path( t ) == d->track_get_path( t ) && c->track_get_interpolation_type( t ) == d->track_get_interpolation_type( t ) &&
							   c->value_track_get_update_mode( t ) == d->value_track_get_update_mode( t ) && c->track_get_key_count( t ) == d->track_get_key_count( t );
						for ( int32_t k = 0; same && k < c->track_get_key_count( t ); ++k )
						{
							std::array<float, 4> u{}, v{};
							NumbersOf( c->track_get_key_value( t, k ), u );
							NumbersOf( d->track_get_key_value( t, k ), v );
							same = Math::is_equal_approx( c->track_get_key_time( t, k ), d->track_get_key_time( t, k ) ) &&
								   Math::is_equal_approx( c->track_get_key_transition( t, k ), d->track_get_key_transition( t, k ) ) && u == v;
						}
					}
					if ( same == false )
					{
						out.push_back( which + String( "its animation " ) + name );
					}
				}
				break;
			}
			default:
				break;
		}
	}
	return out;
}

// --- The game's cooked looks ----------------------------------------------------------------------

Ref<AudioStreamWAV> StreamOfSound( const package::Package& cooked, size_t chunk )
{
	const package::Sound* sound = chunk < cooked.chunks.size() ? std::get_if<package::Sound>( &cooked.chunks[chunk].read ) : nullptr;
	if ( sound == nullptr )
	{
		return Ref<AudioStreamWAV>();
	}
	const std::vector<uint8_t>& bytes = cooked.chunks[chunk].bytes;
	const uint8_t* pcm = bytes.data() + sound->dataOffset;
	const size_t size = std::min<size_t>( sound->dataBytes, bytes.size() - std::min<size_t>( sound->dataOffset, bytes.size() ) );
	PackedByteArray data;
	AudioStreamWAV::Format format = AudioStreamWAV::FORMAT_16_BITS;
	if ( sound->format == 1 && sound->bitsPerSample == 16 )
	{
		data.resize( int64_t( size ) );
		std::copy( pcm, pcm + size, data.ptrw() );
	}
	else if ( sound->format == 1 && sound->bitsPerSample == 8 )
	{
		// (A WAV's 8 bits are unsigned; Godot's, signed.)
		format = AudioStreamWAV::FORMAT_8_BITS;
		data.resize( int64_t( size ) );
		uint8_t* out = data.ptrw();
		for ( size_t k = 0; k < size; ++k )
		{
			out[k] = uint8_t( int( pcm[k] ) - 128 );
		}
	}
	else
	{
		// 24 bits, or 32-bit float: as 16 bits (Godot plays no other).
		const size_t width = sound->bitsPerSample / 8;
		const size_t samples = size / width;
		data.resize( int64_t( samples * 2 ) );
		uint8_t* out = data.ptrw();
		for ( size_t k = 0; k < samples; ++k )
		{
			const uint8_t* in = pcm + k * width;
			int16_t v = 0;
			if ( sound->format == 1 )
			{
				v = int16_t( uint16_t( in[1] ) | uint16_t( in[2] ) << 8 ); // (24 bits: the top two bytes)
			}
			else
			{
				float f;
				std::memcpy( &f, in, 4 );
				f = std::isfinite( f ) ? std::clamp( f, -1.0f, 1.0f ) : 0.0f;
				v = int16_t( std::lround( f * 32767.0f ) );
			}
			out[k * 2] = uint8_t( uint16_t( v ) & 0xFF );
			out[k * 2 + 1] = uint8_t( uint16_t( v ) >> 8 );
		}
	}
	Ref<AudioStreamWAV> stream;
	stream.instantiate();
	stream->set_format( format );
	stream->set_mix_rate( int32_t( sound->rate ) );
	stream->set_stereo( sound->channels == 2 );
	stream->set_data( data );
	return stream;
}

namespace cooked_looks
{
namespace
{
struct Entry
{
	std::shared_ptr<const package::Package> item;
	size_t chunk = 0;
	std::shared_ptr<CookedResources> resources; // the item's, shared by its looks
	std::shared_ptr<const ItemLook> look;		// made when first asked for
};
std::map<String, Entry>& Looks()
{
	static std::map<String, Entry> looks;
	return looks;
}
// The items' sounds (M302): made into streams the first time one plays.
struct SoundEntry
{
	std::shared_ptr<const package::Package> item;
	size_t chunk = 0;
	Ref<AudioStream> stream;
};
std::map<String, SoundEntry>& Sounds()
{
	static std::map<String, SoundEntry> sounds;
	return sounds;
}
// The items' HUDs (M304): built by our code each time one is shown.
std::map<String, std::pair<std::shared_ptr<const package::Package>, size_t>>& Huds()
{
	static std::map<String, std::pair<std::shared_ptr<const package::Package>, size_t>> huds;
	return huds;
}
// The items' simulation files and ozz archives (M305: a character's and an animation pack's, which the
// game read from the mounted pack), by their res:// paths.
std::map<String, std::pair<std::shared_ptr<const package::Package>, size_t>>& Files()
{
	static std::map<String, std::pair<std::shared_ptr<const package::Package>, size_t>> files;
	return files;
}
// The items' sheets' text (what the server compiles too), and whose package brought each.
struct SheetEntry
{
	String text;
	String mod;
};
std::map<String, SheetEntry>& SheetTexts()
{
	static std::map<String, SheetEntry> sheets;
	return sheets;
}

bool Holds( const String& path )
{
	return Looks().count( path ) != 0 || Huds().count( path ) != 0 || Sounds().count( path ) != 0 || SheetTexts().count( path ) != 0;
}

// Whose package brought the file the game has at a path ("": none of them).
String OwnerOf( const String& path )
{
	auto mod = []( const std::shared_ptr<const package::Package>& item ) { return String::utf8( item->mod.c_str() ); };
	if ( auto look = Looks().find( path ); look != Looks().end() )
	{
		return mod( look->second.item );
	}
	if ( auto hud = Huds().find( path ); hud != Huds().end() )
	{
		return mod( hud->second.first );
	}
	if ( auto sheet = SheetTexts().find( path ); sheet != SheetTexts().end() )
	{
		return sheet->second.mod;
	}
	auto file = Files().find( path );
	return file != Files().end() ? mod( file->second.first ) : String();
}
} // namespace

String GamePath( const String& mod, const String& path )
{
	const String restyles = String( "res://" ) + project::kRestylesFolder + String( "/" );
	if ( path.begins_with( restyles ) )
	{
		return String( "res://" ) + path.substr( restyles.length() );
	}
	// (A character's scene: the game finds one by its name, its own and a package's alike.)
	if ( path.begins_with( "res://" ) == false || path.begins_with( "res://characters/" ) )
	{
		return path;
	}
	return "res://mods/" + mod + "/" + path.substr( 6 );
}

String PathIn( const package::Package& item, const String& file, const String& path )
{
	if ( path.begins_with( "res://" ) == false )
	{
		return path;
	}
	const String mod = String::utf8( item.mod.c_str() );
	return PathOf( mod, GamePath( mod, file ), path );
}

String PathFrom( const String& from, const String& path )
{
	return path.begins_with( "res://" ) ? PathOf( OwnerOf( from ), from, path ) : path;
}

String PathOf( const String& mod, const String& from, const String& path )
{
	if ( const String own = mod.is_empty() ? String() : GamePath( mod, path ); Holds( own ) )
	{
		return own;
	}
	// (Another mod's file restyled names what that mod has, where the restyle brings none of its own.)
	if ( from.begins_with( "res://mods/" ) )
	{
		if ( const String theirs = GamePath( from.get_slice( "/", 3 ), path ); Holds( theirs ) )
		{
			return theirs;
		}
	}
	// The game's own: its scenes are not under a scenes folder (res://vfx/land.tscn).
	const String scenes = String( "res://" ) + project::kScenesFolder + String( "/" );
	if ( path.begins_with( scenes ) )
	{
		const String games = String( "res://" ) + path.substr( scenes.length() );
		if ( Holds( games ) || ResourceLoader::get_singleton()->exists( games ) )
		{
			return games;
		}
	}
	return path;
}

void Add( std::shared_ptr<const package::Package> cooked )
{
	const String mod = String::utf8( cooked->mod.c_str() );
	auto resources = std::make_shared<CookedResources>();
	for ( size_t i = 0; i < cooked->chunks.size(); ++i )
	{
		const package::Chunk& chunk = cooked->chunks[i];
		const String scene = GamePath( mod, String::utf8( chunk.name.c_str() ) );
		if ( chunk.kind == package::ChunkKind::Sound )
		{
			Sounds()[scene] = { cooked, i, Ref<AudioStream>() };
			continue;
		}
		if ( chunk.kind == package::ChunkKind::Sheet )
		{
			SheetTexts()[scene] = { String::utf8( reinterpret_cast<const char*>( chunk.bytes.data() ), int64_t( chunk.bytes.size() ) ), mod };
			continue;
		}
		if ( chunk.kind == package::ChunkKind::Scene )
		{
			Huds()[scene] = { cooked, i };
			continue;
		}
		if ( chunk.kind == package::ChunkKind::SimCfg || chunk.kind == package::ChunkKind::Ozz )
		{
			Files()[String( "res://" ) + scene] = { cooked, i };
			continue;
		}
		if ( chunk.kind != package::ChunkKind::Look )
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

bool FindChunk( const String& scene, std::shared_ptr<const package::Package>& cooked, size_t& chunk, std::shared_ptr<CookedResources>& resources )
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

Ref<AudioStream> Sound( const String& path )
{
	auto found = Sounds().find( path );
	if ( found == Sounds().end() )
	{
		return Ref<AudioStream>();
	}
	SoundEntry& entry = found->second;
	if ( entry.stream.is_null() )
	{
		// Its samples, as the reader found them, handed to Godot as they are (M305: no WAV file reaches
		// Godot's parser).
		entry.stream = StreamOfSound( *entry.item, entry.chunk );
		UtilityFunctions::print( "Cinderbox: ", path, " played from its item's cooked sound" ); // (once a sound)
	}
	return entry.stream;
}

bool SheetText( const String& path, String& text )
{
	auto found = SheetTexts().find( path );
	if ( found == SheetTexts().end() )
	{
		return false;
	}
	text = found->second.text;
	return true;
}

PackedStringArray SheetPaths()
{
	PackedStringArray out;
	for ( const auto& [path, sheet] : SheetTexts() )
	{
		out.push_back( path );
	}
	return out;
}

Node* Build( const String& scene )
{
	std::shared_ptr<const package::Package> cooked;
	size_t chunk = 0;
	std::shared_ptr<CookedResources> resources;
	if ( FindChunk( scene, cooked, chunk, resources ) == false )
	{
		// A HUD (M304: a mod's, an item's own, a pickup's prompt): its controls, built by our code.
		auto hud = Huds().find( scene );
		if ( hud == Huds().end() )
		{
			return nullptr;
		}
		static std::set<String> told;
		if ( told.insert( scene ).second )
		{
			UtilityFunctions::print( "Cinderbox: ", scene, " built from its item's cooked HUD" ); // (once a scene)
		}
		return BuildBaked( *hud->second.first, hud->second.second );
	}
	const package::Look* look = std::get_if<package::Look>( &cooked->chunks[chunk].read );
	if ( look == nullptr || look->complete == false || look->character )
	{
		return nullptr;
	}
	static std::set<String> said;
	if ( said.insert( scene ).second )
	{
		UtilityFunctions::print( "Cinderbox: ", scene, " built from its item's cooked look" ); // (once a scene)
	}
	return BuildScene( *cooked, chunk, *resources );
}

bool File( const String& path, std::string& bytes )
{
	auto found = Files().find( path );
	if ( found == Files().end() )
	{
		return false;
	}
	const std::vector<uint8_t>& b = found->second.first->chunks[found->second.second].bytes;
	bytes.assign( b.begin(), b.end() );
	return true;
}

PackedStringArray FileNames( const String& prefix )
{
	PackedStringArray out;
	for ( const auto& [path, entry] : Files() )
	{
		if ( path.begins_with( prefix ) )
		{
			out.push_back( path );
		}
	}
	return out;
}

String KindScene( const String& kind )
{
	const String file = "res://kinds/" + kind + ".cfg";
	std::string text;
	if ( File( file, text ) )
	{
		for ( const String& line : String::utf8( text.c_str(), int64_t( text.size() ) ).split( "\n" ) )
		{
			if ( line.begins_with( "scene " ) )
			{
				return PathFrom( file, line.substr( 6 ).strip_edges() );
			}
		}
	}
	// (Drawn by a name of the mod's with no kind of its own: a container's.)
	return "res://mods/" + kind.get_slice( ".", 0 ) + "/" + project::kScenesFolder + "/prefabs/" + kind.get_slice( ".", 1 ) + ".tscn";
}

bool Has( const String& scene )
{
	return Looks().count( scene ) != 0 || Huds().count( scene ) != 0;
}

PackedStringArray Scenes( const String& prefix )
{
	PackedStringArray out;
	for ( const auto& [path, entry] : Looks() )
	{
		if ( path.begins_with( prefix ) )
		{
			out.push_back( path );
		}
	}
	for ( const auto& [path, entry] : Huds() )
	{
		if ( path.begins_with( prefix ) )
		{
			out.push_back( path );
		}
	}
	out.sort();
	return out;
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
		entry.look = ItemLook::FromCooked( entry.item, entry.chunk, entry.resources );
	}
	return entry.look;
}

void Clear()
{
	ClearEffectLooks();
	Looks().clear();
	Sounds().clear();
	SheetTexts().clear();
	Huds().clear();
	Files().clear();
	ClearSceneDefaults();
	FreshSlot().unref();
	LetGoOfFreshest();
}
} // namespace cooked_looks

} // namespace cb::gd
