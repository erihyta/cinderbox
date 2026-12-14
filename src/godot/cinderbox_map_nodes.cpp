#include "cinderbox_map_nodes.h"

#include "cinderbox_body.h"
#include "cinderbox_entity_nodes.h"
#include "cinderbox_item_look.h"
#include "cinderbox_prompt.h"
#include "cinderbox_vehicle.h"
#include "kind_file.h"
#include "project_files.h"
#include "sheet_motions.h"

#include "map.h"
#include "reflect.h"

#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/capsule_shape3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/convex_polygon_shape3d.hpp>
#include <godot_cpp/classes/height_map_shape3d.hpp>
#include <godot_cpp/classes/cylinder_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/capsule_mesh.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/classes/visual_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

using namespace godot;

namespace cb::gd
{

namespace
{

// Scales this close count as the same (a sphere scaled unevenly is not a sphere).
constexpr float kScaleEpsilon = 0.001f;

// A cylinder's hull: this many points around each of its two rims.
constexpr int kCylinderSides = 16;

Ref<StandardMaterial3D> PreviewMaterial( const Color& color )
{
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_albedo( color );
	material->set_transparency( BaseMaterial3D::TRANSPARENCY_ALPHA );
	material->set_shading_mode( BaseMaterial3D::SHADING_MODE_UNSHADED );
	return material;
}

// Editor-only preview geometry. It is never given an owner, so it is not saved into the scene and
// never reaches a shipped game.
MeshInstance3D* EnsurePreview( Node3D* parent, MeshInstance3D*& slot )
{
	if ( slot == nullptr )
	{
		slot = memnew( MeshInstance3D );
		// Internal: not a child the bake, a look's copy or the scene tree dock sees.
		parent->add_child( slot, false, Node::INTERNAL_MODE_BACK );
	}
	return slot;
}

bool InEditor()
{
	return Engine::get_singleton()->is_editor_hint();
}

b3Vec3 ToSim( const Vector3& v )
{
	return b3Vec3{ float( v.x ), float( v.y ), float( v.z ) };
}

struct BakeContext
{
	LevelLayout layout;
	Array warnings;
	PackedStringArray refused; // what does not fit in a map: nothing is baked
	int spawnCount = 0;
	// Each look node's number (MapLookNodes).
	std::unordered_map<const Node*, uint32_t> looks;
	// What each entity and body became (a joint names them), and the joints, made once all are.
	std::unordered_map<const Node*, LevelJointEnd> made;
	std::vector<std::pair<CbJoint*, Transform3D>> joints;
};

uint32_t LookOf( const BakeContext& ctx, const Node* node )
{
	auto it = ctx.looks.find( node );
	return it != ctx.looks.end() ? it->second : kNoLook;
}

// Whether a body node draws something of its own: a mesh, a sprite, a light, particles under it.
bool HasLook( Node* node )
{
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		Node* child = node->get_child( i );
		if ( IsLookNode( child ) )
		{
			continue; // a body of its own (a breakable's piece): its meshes are its own look
		}
		if ( Object::cast_to<VisualInstance3D>( child ) != nullptr || HasLook( child ) )
		{
			return true;
		}
	}
	return false;
}

// What a body's own frame leaves of where it is: its scale (its shapes take it, the body has none).
Transform3D ScaleOf( const Transform3D& here )
{
	return Transform3D( Basis::from_scale( here.basis.get_scale().abs() ), Vector3() );
}

// A component as an author would have attached it, from values by field name.
AuthoredComponent MakeComponent( const char* name, std::initializer_list<std::pair<const char*, double>> values )
{
	AuthoredComponent component;
	const ComponentDef* def = FindComponent( name );
	if ( def == nullptr )
	{
		return component;
	}
	component.id = def->Id();
	for ( const auto& [field, value] : values )
	{
		for ( const FieldDef& known : def->fields )
		{
			if ( std::string( known.name ) == field )
			{
				AuthoredField authored;
				authored.id = known.Id();
				authored.raw[0] = MapQuantize( std::clamp( float( value ), known.min, known.max ), kMapPositionScale );
				component.fields.push_back( authored );
			}
		}
	}
	return component;
}

// A set of a body's shapes; an identical one already in the map is shared.
uint32_t AddShapeSet( BakeContext& ctx, std::vector<LevelBox>&& set )
{
	LevelLayout snapped;
	snapped.shapeSets.push_back( set );
	QuantizeLayout( snapped );
	auto same = []( const LevelBox& a, const LevelBox& b ) {
		return a.kind == b.kind && a.hull == b.hull && a.center.x == b.center.x && a.center.y == b.center.y && a.center.z == b.center.z &&
			   a.halfExtents.x == b.halfExtents.x && a.halfExtents.y == b.halfExtents.y && a.halfExtents.z == b.halfExtents.z &&
			   a.pitch == b.pitch && a.yaw == b.yaw && a.roll == b.roll;
	};
	const std::vector<LevelBox>& mine = snapped.shapeSets[0];
	for ( size_t i = 0; i < ctx.layout.shapeSets.size(); ++i )
	{
		const std::vector<LevelBox>& other = ctx.layout.shapeSets[i];
		bool alike = other.size() == mine.size();
		for ( size_t k = 0; alike && k < mine.size(); ++k )
		{
			alike = same( other[k], mine[k] );
		}
		if ( alike )
		{
			return uint32_t( i );
		}
	}
	ctx.layout.shapeSets.push_back( mine );
	return uint32_t( ctx.layout.shapeSets.size() - 1 );
}

bool SameComponents( const std::vector<AuthoredComponent>& a, const std::vector<AuthoredComponent>& b )
{
	if ( a.size() != b.size() )
	{
		return false;
	}
	for ( size_t i = 0; i < a.size(); ++i )
	{
		if ( a[i].id != b[i].id || a[i].fields.size() != b[i].fields.size() )
		{
			return false;
		}
		for ( size_t f = 0; f < a[i].fields.size(); ++f )
		{
			const AuthoredField& x = a[i].fields[f];
			const AuthoredField& y = b[i].fields[f];
			if ( x.id != y.id || x.raw[0] != y.raw[0] || x.raw[1] != y.raw[1] || x.raw[2] != y.raw[2] )
			{
				return false;
			}
		}
	}
	return true;
}

// Names become resource paths on clients, so they are kept to what the map format accepts.
std::string SafeText( const String& text )
{
	std::string out = std::string( text.utf8().get_data() ).substr( 0, kMapNameLimit );
	for ( char& c : out )
	{
		bool allowed = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '-';
		if ( allowed == false )
		{
			c = '_';
		}
	}
	return out;
}

// Adds a template, reusing an identical one so that a hundred crates do not write a hundred copies.
uint32_t AddTemplate( BakeContext& ctx, EntityTemplate&& candidate )
{
	for ( size_t i = 0; i < ctx.layout.templates.size(); ++i )
	{
		const EntityTemplate& existing = ctx.layout.templates[i];
		if ( existing.visual == candidate.visual && existing.shapes == candidate.shapes && existing.look == candidate.look &&
			 SameComponents( existing.components, candidate.components ) )
		{
			return uint32_t( i );
		}
	}
	ctx.layout.templates.push_back( std::move( candidate ) );
	return uint32_t( ctx.layout.templates.size() - 1 );
}

uint32_t FindTemplateByName( const BakeContext& ctx, const std::string& name )
{
	for ( size_t i = 0; i < ctx.layout.templates.size(); ++i )
	{
		if ( ctx.layout.templates[i].name == name )
		{
			return uint32_t( i );
		}
	}
	return kNoTemplate;
}

bool BodyTemplate( CbBody* body, const Transform3D& frame, const CbEntity* entity, bool debris, EntityTemplate& t, BakeContext& ctx );
CbBody* OnlyBody( CbEntity* entity, BakeContext* ctx );

// First pass: kinds an entity defines (named, or not placed), so an entity can place one that
// appears later in the scene.
void CollectTemplates( Node* node, BakeContext& ctx )
{
	auto* entity = Object::cast_to<CbEntity>( node );
	CbBody* body = entity != nullptr && entity->get_breakable() == false ? OnlyBody( entity, nullptr ) : nullptr;
	if ( body != nullptr && ( entity->get_placed() == false || entity->get_kind().is_empty() == false ) )
	{
		EntityTemplate t;
		// (Where it stands does not matter here, only its own scale: an instance places it.)
		if ( BodyTemplate( body, ScaleOf( entity->get_transform() ) * body->get_transform(), entity, false, t, ctx ) )
		{
			// An unnamed kind is known by its node's name, what an author sees in the tree.
			const String kind = entity->get_kind();
			t.name = SafeText( kind.is_empty() ? String( entity->get_name() ) : kind );
			t.visual = SafeText( entity->get_visual() );
			t.look = t.visual.empty() && HasLook( entity ) ? LookOf( ctx, entity ) : kNoLook;
			if ( FindTemplateByName( ctx, t.name ) != kNoTemplate )
			{
				ctx.warnings.push_back( String( "duplicate kind \"" ) + String( t.name.c_str() ) + "\", the later one is ignored" );
			}
			else
			{
				// Kinds are added by name here, never shared: an author named them on purpose.
				ctx.layout.templates.push_back( std::move( t ) );
				const uint32_t index = uint32_t( ctx.layout.templates.size() - 1 );
				if ( entity->get_spawnable() && ctx.layout.spawnTemplate != kNoTemplate )
				{
					ctx.warnings.push_back( String( "more than one spawnable kind, using the first" ) );
				}
				else if ( entity->get_spawnable() )
				{
					ctx.layout.spawnTemplate = index;
				}
			}
		}
	}
	else if ( entity != nullptr && entity->get_spawnable() )
	{
		ctx.warnings.push_back( entity->get_name() + String( ": spawnable is a kind's (named, or not placed), with a body of its own" ) );
	}

	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		CollectTemplates( node->get_child( i ), ctx );
	}
}

// A piece of level geometry where `at` puts it: turned (yaw, pitch, roll as Godot's YXZ order),
// the scale left to the caller.
LevelBox PieceAt( const Transform3D& at, ShapeKind kind, const Vector3& halfExtents )
{
	Vector3 euler = at.basis.orthonormalized().get_euler( EULER_ORDER_YXZ );
	LevelBox out;
	out.kind = kind;
	out.center = ToSim( at.origin );
	out.halfExtents = ToSim( halfExtents );
	out.pitch = float( euler.x );
	out.yaw = float( euler.y );
	out.roll = float( euler.z );
	return out;
}

// A hull's points as the map stores them: scaled, on the grid; shared with an identical hull
// already in the map. Returns false (and says why) when Box3D would make no hull of them.
bool AddHull( std::vector<b3Vec3> points, const String& name, BakeContext& ctx, LevelBox& piece )
{
	if ( points.size() < 4 || points.size() > kMapHullPointLimit )
	{
		ctx.warnings.push_back( String( "skipped " ) + name + ": a hull needs 4 to " + String::num_int64( kMapHullPointLimit ) +
								" points, it has " + String::num_int64( int64_t( points.size() ) ) );
		return false;
	}
	b3Vec3 bounds = { 0.0f, 0.0f, 0.0f };
	for ( b3Vec3& point : points )
	{
		point.x = MapDequantize( MapQuantize( point.x, kMapPositionScale ), kMapPositionScale );
		point.y = MapDequantize( MapQuantize( point.y, kMapPositionScale ), kMapPositionScale );
		point.z = MapDequantize( MapQuantize( point.z, kMapPositionScale ), kMapPositionScale );
		bounds = { std::max( bounds.x, std::fabs( point.x ) ), std::max( bounds.y, std::fabs( point.y ) ),
				   std::max( bounds.z, std::fabs( point.z ) ) };
	}
	if ( MapHullBuilds( points ) == false )
	{
		ctx.warnings.push_back( String( "skipped " ) + name + ": its points make no solid (they lie in a plane)" );
		return false;
	}
	piece.kind = ShapeKind::Hull;
	piece.halfExtents = bounds;
	auto same = []( const std::vector<b3Vec3>& a, const std::vector<b3Vec3>& b ) {
		if ( a.size() != b.size() )
		{
			return false;
		}
		for ( size_t i = 0; i < a.size(); ++i )
		{
			if ( a[i].x != b[i].x || a[i].y != b[i].y || a[i].z != b[i].z )
			{
				return false;
			}
		}
		return true;
	};
	for ( size_t i = 0; i < ctx.layout.hulls.size(); ++i )
	{
		if ( same( ctx.layout.hulls[i], points ) )
		{
			piece.hull = uint32_t( i );
			return true;
		}
	}
	piece.hull = uint32_t( ctx.layout.hulls.size() );
	ctx.layout.hulls.push_back( std::move( points ) );
	return true;
}

// A triangle mesh as the map stores it: its vertices on the grid, alike ones made one, its
// triangles counter-clockwise (Godot's are clockwise); the piece's half size its bounds.
bool AddMesh( const BakedShape& baked, const String& name, BakeContext& ctx, LevelBox& piece )
{
	LevelMesh mesh;
	std::map<std::array<int32_t, 3>, uint32_t> known;
	b3Vec3 bounds = { 0.0f, 0.0f, 0.0f };
	for ( size_t i = 0; i + 2 < baked.points.size(); i += 3 )
	{
		uint32_t corner[3];
		for ( int k = 0; k < 3; ++k )
		{
			const Vector3& p = baked.points[i + size_t( k )];
			std::array<int32_t, 3> key = { MapQuantize( float( p.x ), kMapPositionScale ), MapQuantize( float( p.y ), kMapPositionScale ),
										   MapQuantize( float( p.z ), kMapPositionScale ) };
			auto found = known.find( key );
			if ( found == known.end() )
			{
				b3Vec3 v = { MapDequantize( key[0], kMapPositionScale ), MapDequantize( key[1], kMapPositionScale ),
							 MapDequantize( key[2], kMapPositionScale ) };
				bounds = { std::max( bounds.x, std::fabs( v.x ) ), std::max( bounds.y, std::fabs( v.y ) ), std::max( bounds.z, std::fabs( v.z ) ) };
				found = known.emplace( key, uint32_t( mesh.vertices.size() ) ).first;
				mesh.vertices.push_back( v );
			}
			corner[k] = found->second;
		}
		if ( corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2] )
		{
			continue; // (a triangle of no area, once on the grid)
		}
		mesh.indices.insert( mesh.indices.end(), { corner[0], corner[2], corner[1] } );
	}
	if ( mesh.indices.empty() )
	{
		ctx.warnings.push_back( String( "skipped " ) + name + ": a mesh with no triangle of any size" );
		return false;
	}
	if ( mesh.vertices.size() > kMapMeshVertexLimit || mesh.indices.size() / 3 > kMapMeshTriangleLimit )
	{
		ctx.refused.push_back( name + vformat( ": a mesh of %d vertices and %d triangles, and one may have %d and %d: give it a simpler one to collide "
											   "with, or cut it into several",
											   int64_t( mesh.vertices.size() ), int64_t( mesh.indices.size() / 3 ), int( kMapMeshVertexLimit ),
											   int( kMapMeshTriangleLimit ) ) );
		return false;
	}
	piece.kind = ShapeKind::Mesh;
	piece.halfExtents = { std::max( bounds.x, 0.001f ), std::max( bounds.y, 0.001f ), std::max( bounds.z, 0.001f ) };
	piece.hull = uint32_t( ctx.layout.meshes.size() );
	ctx.layout.meshes.push_back( std::move( mesh ) );
	return true;
}

// A height field as the map stores it: its heights on the grid, a point that is not a number a
// hole in every cell it is a corner of.
bool AddHeightField( const BakedShape& baked, const String& name, BakeContext& ctx, LevelBox& piece )
{
	if ( baked.scale.x <= 0.0f || baked.scale.y <= 0.0f || baked.scale.z <= 0.0f )
	{
		ctx.warnings.push_back( String( "skipped " ) + name + ": a height map's scale is above 0" );
		return false;
	}
	if ( baked.countX > int( kMapHeightFieldSideLimit ) || baked.countZ > int( kMapHeightFieldSideLimit ) )
	{
		ctx.refused.push_back( name + vformat( ": a height map of %d x %d points, and one may be %d a side: cut it into several side by side, or put "
											   "its points further apart",
											   baked.countX, baked.countZ, int( kMapHeightFieldSideLimit ) ) );
		return false;
	}
	LevelHeightField field;
	field.countX = uint32_t( baked.countX );
	field.countZ = uint32_t( baked.countZ );
	field.scale = ToSim( baked.scale );
	field.heights.resize( baked.heights.size() );
	std::vector<uint8_t> holes( size_t( field.countX - 1 ) * ( field.countZ - 1 ), 0 );
	bool anyHole = false;
	float highest = 0.0f;
	for ( uint32_t z = 0; z < field.countZ; ++z )
	{
		for ( uint32_t x = 0; x < field.countX; ++x )
		{
			const float h = baked.heights[size_t( z ) * field.countX + x];
			const bool hole = std::isfinite( h ) == false || std::fabs( h ) > 1.0e6f;
			field.heights[size_t( z ) * field.countX + x] = hole ? 0.0f : h;
			highest = hole ? highest : std::max( highest, std::fabs( h * float( baked.scale.y ) ) );
			for ( int dz = -1; hole && dz <= 0; ++dz )
			{
				for ( int dx = -1; dx <= 0; ++dx )
				{
					int cx = int( x ) + dx, cz = int( z ) + dz;
					if ( cx >= 0 && cz >= 0 && cx < int( field.countX ) - 1 && cz < int( field.countZ ) - 1 )
					{
						holes[size_t( cz ) * ( field.countX - 1 ) + size_t( cx )] = 1;
						anyHole = true;
					}
				}
			}
		}
	}
	if ( anyHole )
	{
		field.holes = std::move( holes );
	}
	piece.kind = ShapeKind::HeightField;
	piece.halfExtents = { float( field.countX - 1 ) * field.scale.x, std::max( highest, 0.001f ), float( field.countZ - 1 ) * field.scale.z };
	piece.hull = uint32_t( ctx.layout.heightFields.size() );
	ctx.layout.heightFields.push_back( std::move( field ) );
	return true;
}

bool Uneven( float a, float b )
{
	return std::fabs( a - b ) > kScaleEpsilon * std::max( std::fabs( a ), std::fabs( b ) );
}

// A body node's CollisionShape3D children, each a piece where `frame` puts it (a static body's alone: in
// the map; a body's: in its own frame, the scale above it in), into `out`. Returns how many there
// were (used or not).
int BakeShapes( Node* body, const Transform3D& frame, std::vector<LevelBox>& out, BakeContext& ctx, bool level = false )
{
	int found = 0;
	for ( int i = 0; i < body->get_child_count(); ++i )
	{
		auto* node = Object::cast_to<CollisionShape3D>( body->get_child( i ) );
		if ( node == nullptr )
		{
			continue;
		}
		found += 1;
		String name = body->get_name() + String( "/" ) + node->get_name();
		BakedShape baked;
		String why = BakeShape( node, frame * node->get_transform(), name, baked, ctx.warnings );
		if ( why.is_empty() == false )
		{
			ctx.warnings.push_back( String( "skipped " ) + name + ": " + why );
			continue;
		}
		if ( ( baked.kind == ShapeKind::Mesh || baked.kind == ShapeKind::HeightField ) && level == false )
		{
			ctx.warnings.push_back( String( "skipped " ) + name +
									": a concave polygon or a height map is level geometry only (a static body's, alone): Box3D moves no body of one" );
			continue;
		}
		LevelBox piece = PieceAt( baked.at, baked.kind, baked.half );
		if ( baked.kind == ShapeKind::Mesh && AddMesh( baked, name, ctx, piece ) == false )
		{
			continue;
		}
		if ( baked.kind == ShapeKind::HeightField && AddHeightField( baked, name, ctx, piece ) == false )
		{
			continue;
		}
		if ( baked.kind == ShapeKind::Hull )
		{
			std::vector<b3Vec3> points;
			for ( const Vector3& point : baked.points )
			{
				points.push_back( ToSim( point ) );
			}
			if ( AddHull( std::move( points ), name, ctx, piece ) == false )
			{
				continue;
			}
		}
		out.push_back( piece );
	}
	return found;
}

LevelInstance InstanceAt( uint32_t index, const Transform3D& here )
{
	Vector3 euler = here.basis.orthonormalized().get_euler( EULER_ORDER_YXZ );
	LevelInstance instance;
	instance.templateIndex = index;
	instance.position = ToSim( here.origin );
	instance.pitch = float( euler.x );
	instance.yaw = float( euler.y );
	instance.roll = float( euler.z );
	return instance;
}

// An entity's body (a breakable's: its pieces are its bodies, BakeBreakable); none, or the first of
// several with a warning (one body an entity for now).
CbBody* OnlyBody( CbEntity* entity, BakeContext* ctx )
{
	CbBody* found = nullptr;
	int count = 0;
	for ( int i = 0; i < entity->get_child_count(); ++i )
	{
		if ( auto* body = Object::cast_to<CbBody>( entity->get_child( i ) ) )
		{
			found = found != nullptr ? found : body;
			count += 1;
		}
	}
	if ( count > 1 && ctx != nullptr )
	{
		ctx->warnings.push_back( entity->get_name() + String( ": one body an entity for now (several are a breakable's pieces); the first is used" ) );
	}
	return found;
}

// A body's template: its shapes (its CollisionShape3D children, where `frame` puts them: its place in
// its entity's frame, the scale above it in), what it is made of, and what it is: a breakable's piece
// (`debris`), or a loose body (its owner and lifetime, the entity's), or a static one. Its name, its
// visual and its look are the caller's. False when none of its shapes could be used.
bool BodyTemplate( CbBody* body, const Transform3D& frame, const CbEntity* entity, bool debris, EntityTemplate& t, BakeContext& ctx )
{
	std::vector<LevelBox> set;
	BakeShapes( body, frame, set, ctx );
	if ( set.empty() )
	{
		ctx.warnings.push_back( String( "skipped " ) + body->get_name() + ": it has no CollisionShape3D children that can be used" );
		return false;
	}
	t.name = SafeText( entity != nullptr ? entity->get_name() : body->get_name() );
	t.components.push_back( MakeComponent( "Material", { { "density", body->get_density() },
														  { "friction", body->get_friction() },
														  { "restitution", body->get_bounce() },
														  { "mass", body->get_mass() },
														  { "rolling", body->get_rolling() } } ) );
	const bool plain = body->get_static() == false && body->get_gravity_scale() == 1.0 && body->get_spin_drag() == 0.0;
	if ( plain && body->get_drag() > 0.0 )
	{
		t.components.push_back( MakeComponent( "Body", { { "linear_damping", body->get_drag() }, { "angular_damping", body->get_drag() } } ) );
	}
	else if ( plain == false )
	{
		AuthoredComponent made = MakeComponent( "Body", { { "type", 0.0 },
														  { "gravity_scale", body->get_gravity_scale() },
														  { "linear_damping", body->get_drag() },
														  { "angular_damping", body->get_drag() + body->get_spin_drag() } } );
		made.fields[0].raw[0] = body->get_static() ? 0 : 2; // (an enum: static or dynamic)
		t.components.push_back( made );
	}
	if ( debris )
	{
		AuthoredComponent rubble;
		rubble.id = Fnv32( "Debris" );
		t.components.push_back( rubble );
	}
	else if ( body->get_static() == false )
	{
		t.components.push_back( MakeComponent( "Prop", { { "lifetime_seconds", entity != nullptr ? entity->get_lifetime() : 0.0 } } ) );
		if ( body->get_pushed_by_characters() )
		{
			AuthoredComponent pushable;
			pushable.id = Fnv32( "Pushable" );
			t.components.push_back( pushable );
		}
	}
	// Its prompt (a CbPrompt on its entity or its body): what a player near it may use (E), and where.
	const Node* holder = entity != nullptr ? static_cast<const Node*>( entity ) : static_cast<const Node*>( body );
	TypedArray<Node> prompts = debris ? TypedArray<Node>() : holder->find_children( "*", "CbPrompt", true, false );
	for ( int64_t i = prompts.size() - 1; i >= 0; --i )
	{
		// (Not a part's: a kind of several bodies has other kinds under it, each with its own.)
		for ( const Node* up = Object::cast_to<Node>( prompts[i] )->get_parent(); up != nullptr && up != holder; up = up->get_parent() )
		{
			if ( Object::cast_to<CbEntity>( up ) != nullptr )
			{
				prompts.remove_at( i );
				break;
			}
		}
	}
	if ( const auto* prompt = prompts.is_empty() ? nullptr : Object::cast_to<CbPrompt>( prompts[0] ) )
	{
		Transform3D chain;
		for ( const Node* n = prompt; n != nullptr && n != holder; n = n->get_parent() )
		{
			if ( const auto* spatial = Object::cast_to<Node3D>( n ) )
			{
				chain = spatial->get_transform() * chain;
			}
		}
		// (In its entity's frame, its own scale in, as its shapes have it.)
		const Vector3 at = holder == body ? frame.xform( chain.origin ) : ( frame * body->get_transform().affine_inverse() ).xform( chain.origin );
		AuthoredComponent made = MakeComponent( "Prompt", { { "distance", prompt->get_distance() }, { "hold", prompt->get_hold_seconds() } } );
		AuthoredField look;
		look.id = Fnv32( "look" );
		look.raw[0] = prompt->get_look() ? 1 : 0;
		made.fields.push_back( look );
		AuthoredField offset;
		offset.id = Fnv32( "offset" );
		offset.raw[0] = MapQuantize( float( at.x ), kMapPositionScale );
		offset.raw[1] = MapQuantize( float( at.y ), kMapPositionScale );
		offset.raw[2] = MapQuantize( float( at.z ), kMapPositionScale );
		made.fields.push_back( offset );
		t.components.push_back( made );
		if ( prompts.size() > 1 )
		{
			ctx.warnings.push_back( holder->get_name() + String( ": one prompt an entity; the first is used" ) );
		}
	}
	// Its own CbWheel without ends (a wheel's scene: how it is driven on an axle) and its CbSeat, not a
	// part's (M326.1).
	auto own = [&]( const Node* n ) {
		for ( const Node* up = n->get_parent(); up != nullptr && up != holder; up = up->get_parent() )
		{
			if ( Object::cast_to<CbEntity>( up ) != nullptr )
			{
				return false;
			}
		}
		return true;
	};
	auto placeOf = [&]( const Node* n ) {
		Transform3D chain;
		for ( const Node* up = n; up != nullptr && up != holder; up = up->get_parent() )
		{
			if ( const auto* spatial = Object::cast_to<Node3D>( up ) )
			{
				chain = spatial->get_transform() * chain;
			}
		}
		return chain;
	};
	const TypedArray<Node> wheels = debris ? TypedArray<Node>() : holder->find_children( "*", "CbWheel", true, false );
	for ( int64_t i = 0; i < wheels.size(); ++i )
	{
		const auto* wheel = Object::cast_to<CbWheel>( wheels[i] );
		if ( wheel != nullptr && own( wheel ) && wheel->get_body_a().is_empty() && wheel->get_body_b().is_empty() )
		{
			AuthoredComponent made = MakeComponent( "Wheel", { { "torque", wheel->get_torque() }, { "top_speed", wheel->get_top_speed() },
															   { "radius", wheel->get_radius() } } );
			for ( const auto& [name, on] : { std::pair<const char*, bool>{ "drives", wheel->get_drives() }, { "brakes", wheel->get_brakes() } } )
			{
				AuthoredField flag;
				flag.id = Fnv32( name );
				flag.raw[0] = on ? 1 : 0;
				made.fields.push_back( flag );
			}
			t.components.push_back( made );
			break;
		}
	}
	const TypedArray<Node> seats = debris ? TypedArray<Node>() : holder->find_children( "*", "CbSeat", true, false );
	for ( int64_t i = 0; i < seats.size(); ++i )
	{
		const auto* seat = Object::cast_to<CbSeat>( seats[i] );
		if ( seat == nullptr || own( seat ) == false )
		{
			continue;
		}
		const Transform3D chain = placeOf( seat );
		const Vector3 at = ( frame * body->get_transform().affine_inverse() ).xform( chain.origin );
		const Vector3 ahead = chain.basis.xform( Vector3( 0, 0, -1 ) );
		AuthoredComponent made = MakeComponent( "Seat", { { "yaw", double( std::atan2( -ahead.x, -ahead.z ) ) } } );
		AuthoredField passenger;
		passenger.id = Fnv32( "passenger" );
		passenger.raw[0] = seat->get_passenger() ? 1 : 0;
		made.fields.push_back( passenger );
		AuthoredField offset;
		offset.id = Fnv32( "offset" );
		offset.raw[0] = MapQuantize( float( at.x ), kMapPositionScale );
		offset.raw[1] = MapQuantize( float( at.y ), kMapPositionScale );
		offset.raw[2] = MapQuantize( float( at.z ), kMapPositionScale );
		made.fields.push_back( offset );
		t.components.push_back( made );
		break;
	}
	t.shapes = AddShapeSet( ctx, std::move( set ) );
	return true;
}

// An entity that is only a box or a ball the level starts with, nothing else said of it (a crate,
// upright): the map's prop list. False for anything more.
bool PlainProp( CbEntity* entity, CbBody* body, const Transform3D& here, BakeContext& ctx )
{
	if ( entity->get_visual().is_empty() == false || entity->get_lifetime() > 0.0 || entity->get_spawnable() || body->get_static() ||
		 body->get_pushed_by_characters() || body->get_gravity_scale() != 1.0 || body->get_spin_drag() != 0.0 || HasLook( entity ) ||
		 body->get_transform() != Transform3D() || here.basis.orthonormalized().is_equal_approx( Basis() ) == false )
	{
		return false;
	}
	CollisionShape3D* only = nullptr;
	int count = 0;
	for ( int i = 0; i < body->get_child_count(); ++i )
	{
		if ( auto* shape = Object::cast_to<CollisionShape3D>( body->get_child( i ) ) )
		{
			only = shape;
			count += 1;
		}
	}
	if ( count != 1 || only->is_disabled() || only->get_transform() != Transform3D() || only->get_shape().is_null() )
	{
		return false;
	}
	const Vector3 scale = here.basis.get_scale();
	LevelProp out;
	out.position = ToSim( here.origin );
	if ( auto* box = Object::cast_to<BoxShape3D>( only->get_shape().ptr() ) )
	{
		out.kind = ShapeKind::Box;
		out.halfExtents = ToSim( box->get_size() * scale * 0.5f );
	}
	else if ( auto* ball = Object::cast_to<SphereShape3D>( only->get_shape().ptr() ) )
	{
		out.kind = ShapeKind::Sphere;
		out.halfExtents = b3Vec3{ ball->get_radius() * float( scale.x ), 0.0f, 0.0f };
	}
	else
	{
		return false;
	}
	out.mass = float( body->get_mass() );
	out.density = float( body->get_density() );
	out.friction = float( body->get_friction() );
	out.restitution = float( body->get_bounce() );
	out.rolling = float( body->get_rolling() );
	out.drag = float( body->get_drag() );
	ctx.layout.props.push_back( out );
	return true;
}

// --- Holes: which pieces touch, which hold the wall up ---

// Pieces this near along a face touch (hold each other up); a piece this near the wall's held
// edge is held.
constexpr float kTouch = 0.03f;

// The points of what a CollisionShape3D covers, where `at` puts it: a box's corners, a hull's
// points; for any other kind the corners of its bounds.
void ShapePoints( const CollisionShape3D* node, const Transform3D& at, std::vector<Vector3>& out )
{
	Ref<Shape3D> shape = node->get_shape();
	if ( shape.is_null() || node->is_disabled() )
	{
		return;
	}
	AABB box;
	if ( auto* hull = Object::cast_to<ConvexPolygonShape3D>( shape.ptr() ) )
	{
		for ( const Vector3& p : hull->get_points() )
		{
			out.push_back( at.xform( p ) );
		}
		return;
	}
	if ( auto* cube = Object::cast_to<BoxShape3D>( shape.ptr() ) )
	{
		box = AABB( -cube->get_size() * 0.5f, cube->get_size() );
	}
	else if ( shape->get_debug_mesh().is_valid() )
	{
		box = shape->get_debug_mesh()->get_aabb();
	}
	for ( int i = 0; i < 8; ++i )
	{
		out.push_back( at.xform( box.get_endpoint( i ) ) );
	}
}

// A piece's points where `in` puts it (in the wall's frame): its shapes'.
std::vector<Vector3> PiecePoints( CbBody* body, const Transform3D& in )
{
	std::vector<Vector3> out;
	for ( int i = 0; i < body->get_child_count(); ++i )
	{
		if ( auto* shape = Object::cast_to<CollisionShape3D>( body->get_child( i ) ) )
		{
			ShapePoints( shape, in * shape->get_transform(), out );
		}
	}
	return out;
}

// The faces of the hull of `points`, outward: every plane through three of them with the rest behind.
std::vector<Plane> HullPlanes( const std::vector<Vector3>& raw )
{
	std::vector<Vector3> points;
	for ( const Vector3& p : raw )
	{
		if ( std::none_of( points.begin(), points.end(), [&]( const Vector3& q ) { return q.distance_to( p ) < 1e-4f; } ) )
		{
			points.push_back( p );
		}
	}
	std::vector<Plane> planes;
	const size_t n = std::min<size_t>( points.size(), 64 );
	for ( size_t i = 0; i < n; ++i )
	{
		for ( size_t j = i + 1; j < n; ++j )
		{
			for ( size_t k = j + 1; k < n; ++k )
			{
				Vector3 normal = ( points[j] - points[i] ).cross( points[k] - points[i] );
				if ( normal.length() < 1e-7f )
				{
					continue;
				}
				normal = normal.normalized();
				const float d = normal.dot( points[i] );
				bool above = false, below = false;
				for ( size_t m = 0; m < n; ++m )
				{
					const float side = normal.dot( points[m] ) - d;
					above = above || side > 1e-4f;
					below = below || side < -1e-4f;
				}
				if ( above && below )
				{
					continue;
				}
				const Plane plane = above ? Plane( -normal, -d ) : Plane( normal, d );
				if ( std::none_of( planes.begin(), planes.end(), [&]( const Plane& q ) {
						 return q.normal.distance_to( plane.normal ) < 1e-3f && std::fabs( q.d - plane.d ) < 1e-4f;
					 } ) )
				{
					planes.push_back( plane );
				}
			}
		}
	}
	return planes;
}

// Those of `points` within kTouch of the hull with these faces, added to `out`.
void PointsNear( const std::vector<Vector3>& points, const std::vector<Plane>& planes, std::vector<Vector3>& out )
{
	if ( planes.size() < 4 )
	{
		return;
	}
	for ( const Vector3& p : points )
	{
		bool inside = true;
		for ( const Plane& plane : planes )
		{
			inside = inside && plane.distance_to( p ) <= kTouch;
		}
		if ( inside )
		{
			out.push_back( p );
		}
	}
}

// Whether points span a face at least this wide each way (not a line, an edge, a corner).
constexpr float kFaceWidth = 0.05f;
bool SpansFace( const std::vector<Vector3>& points )
{
	if ( points.size() < 3 )
	{
		return false;
	}
	// Its longest stretch, and how far from that line the points go.
	Vector3 from, to;
	float longest = 0.0f;
	for ( size_t i = 0; i < points.size(); ++i )
	{
		for ( size_t j = i + 1; j < points.size(); ++j )
		{
			if ( points[i].distance_to( points[j] ) > longest )
			{
				longest = points[i].distance_to( points[j] );
				from = points[i];
				to = points[j];
			}
		}
	}
	if ( longest < kFaceWidth )
	{
		return false;
	}
	const Vector3 along = ( to - from ) / longest;
	float wide = 0.0f;
	for ( const Vector3& p : points )
	{
		const Vector3 off = p - from;
		wide = std::max( wide, ( off - along * off.dot( along ) ).length() );
	}
	return wide >= kFaceWidth;
}

// Which pieces touch: the corners of each within kTouch of the other span a face (a face against a
// face, as a brick on a brick or two chunks the fracture tool cut; an edge or a corner alone does
// not hold). Which hold the wall up: those within kTouch of its bounds where it is held.
void LinkPieces( const std::vector<std::vector<Vector3>>& pieces, const AABB& wall, int heldAt, EntityTemplate& t )
{
	std::vector<std::vector<Plane>> faces;
	std::vector<AABB> bounds;
	for ( const std::vector<Vector3>& points : pieces )
	{
		faces.push_back( HullPlanes( points ) );
		AABB box( points.empty() ? Vector3() : points[0], Vector3() );
		for ( const Vector3& p : points )
		{
			box.expand_to( p );
		}
		bounds.push_back( box );
	}
	const Vector3 low = wall.position, high = wall.position + wall.size;
	for ( size_t i = 0; i < pieces.size() && i < t.pieces.size(); ++i )
	{
		const Vector3 a = bounds[i].position, b = bounds[i].position + bounds[i].size;
		t.pieces[i].held = ( ( heldAt & CbEntity::HELD_BOTTOM ) && a.y <= low.y + kTouch ) || ( ( heldAt & CbEntity::HELD_TOP ) && b.y >= high.y - kTouch ) ||
						   ( ( heldAt & CbEntity::HELD_SIDES ) && ( a.x <= low.x + kTouch || b.x >= high.x - kTouch ) );
		for ( size_t j = i + 1; j < pieces.size() && j < t.pieces.size() && t.links.size() < kMapPieceLinkLimit; ++j )
		{
			if ( bounds[i].grow( kTouch ).intersects( bounds[j] ) == false )
			{
				continue;
			}
			std::vector<Vector3> near;
			PointsNear( pieces[i], faces[j], near );
			PointsNear( pieces[j], faces[i], near );
			if ( SpansFace( near ) )
			{
				t.links.push_back( { uint16_t( i ), uint16_t( j ) } );
			}
		}
	}
}

// A breakable: a static template of its shapes and look, its CbBody children its pieces (rubble
// templates, placed in its frame), which of them touch and which hold it up, and its placement.
void BakeBreakable( CbEntity* node, const Transform3D& here, BakeContext& ctx )
{
	std::vector<LevelBox> set;
	BakeShapes( node, ScaleOf( here ), set, ctx );
	if ( set.empty() )
	{
		ctx.warnings.push_back( String( "skipped " ) + node->get_name() + ": a breakable needs CollisionShape3D children (its shapes whole)" );
		return;
	}
	EntityTemplate wall;
	wall.name = SafeText( node->get_name() );
	wall.components.push_back( MakeComponent( "Body", { { "type", 0.0 } } ) );
	wall.components[0].fields[0].raw[0] = 0; // (an enum: static)
	wall.shapes = AddShapeSet( ctx, std::move( set ) );
	wall.look = HasLook( node ) ? LookOf( ctx, node ) : kNoLook;
	const Transform3D frame( here.basis.orthonormalized(), here.origin );
	// Its bounds whole, in its own frame (where it is held), and each piece's points there.
	std::vector<Vector3> whole;
	std::vector<std::vector<Vector3>> points;
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		if ( auto* shape = Object::cast_to<CollisionShape3D>( node->get_child( i ) ) )
		{
			ShapePoints( shape, frame.affine_inverse() * ( here * shape->get_transform() ), whole );
		}
	}
	AABB bounds( whole.empty() ? Vector3() : whole[0], Vector3() );
	for ( const Vector3& p : whole )
	{
		bounds.expand_to( p );
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		auto* body = Object::cast_to<CbBody>( node->get_child( i ) );
		if ( body == nullptr )
		{
			continue;
		}
		// Where the piece is in the wall's frame, the scale above it in its shapes.
		const Transform3D in = frame.affine_inverse() * ( here * body->get_transform() );
		EntityTemplate piece;
		if ( BodyTemplate( body, Transform3D( Basis::from_scale( in.basis.get_scale().abs() ), Vector3() ), nullptr, true, piece, ctx ) == false )
		{
			continue;
		}
		piece.look = HasLook( body ) ? LookOf( ctx, body ) : kNoLook;
		points.push_back( PiecePoints( body, in ) );
		piece.name = SafeText( node->get_name() + String( "_" ) + body->get_name() );
		const Vector3 euler = in.basis.orthonormalized().get_euler( EULER_ORDER_YXZ );
		TemplatePiece placed;
		placed.templateIndex = AddTemplate( ctx, std::move( piece ) );
		placed.position = ToSim( in.origin );
		placed.pitch = float( euler.x );
		placed.yaw = float( euler.y );
		placed.roll = float( euler.z );
		wall.pieces.push_back( placed );
	}
	if ( wall.pieces.empty() )
	{
		ctx.warnings.push_back( node->get_name() + String( ": it has no CbBody children, so it never breaks" ) );
	}
	LinkPieces( points, bounds, node->get_held_at(), wall );
	wall.glue = float( std::max( node->get_glue(), 0.0 ) );
	if ( wall.pieces.empty() == false &&
		 std::none_of( wall.pieces.begin(), wall.pieces.end(), []( const TemplatePiece& piece ) { return piece.held; } ) )
	{
		ctx.warnings.push_back( node->get_name() + String( ": none of its pieces is where it is held (held_at), so a hole brings all of it down" ) );
	}
	ctx.layout.instances.push_back( InstanceAt( AddTemplate( ctx, std::move( wall ) ), here ) );
}

// An entity where the scene puts it: a breakable, a kind placed (defined here or elsewhere), the map's
// plain box or ball, or a body of its own (a template, placed).
void BakeEntity( CbEntity* entity, const Transform3D& here, BakeContext& ctx )
{
	if ( entity->get_breakable() )
	{
		BakeBreakable( entity, here, ctx );
		return;
	}
	if ( entity->get_placed() == false )
	{
		return; // (a kind defined only: CollectTemplates)
	}
	if ( Object::cast_to<CbItem>( entity ) != nullptr )
	{
		ctx.warnings.push_back( String( "skipped " ) + entity->get_name() + ": an item placed in a map is not yet (a mod puts items in the world)" );
		return;
	}
	CbBody* body = OnlyBody( entity, &ctx );
	const String kind = entity->get_kind().strip_edges();
	if ( body == nullptr || kind.is_empty() == false )
	{
		const uint32_t index = kind.is_empty() ? kNoTemplate : FindTemplateByName( ctx, SafeText( kind ) );
		if ( index == kNoTemplate && kind.is_empty() == false && body == nullptr )
		{
			// A kind the map does not define: a character's (a character package's name: critter),
			// standing where the entity is, facing where it faces, nobody driving it. The server
			// loads it and players download it.
			LevelBody character;
			character.character = std::string( kind.utf8().get_data() );
			character.feet = ToSim( here.origin );
			character.yaw = float( here.basis.orthonormalized().get_euler( EULER_ORDER_YXZ ).y );
			ctx.layout.bodies.push_back( character );
			return;
		}
		if ( index == kNoTemplate )
		{
			ctx.warnings.push_back( String( "skipped " ) + entity->get_name() +
									( kind.is_empty() ? String( ": it has no CbBody and names no kind" ) : String( ": no kind named \"" ) + kind + "\"" ) );
			return;
		}
		ctx.made[entity] = { LevelJointEnd::Kind::Instance, uint32_t( ctx.layout.instances.size() ) };
		ctx.layout.instances.push_back( InstanceAt( index, here ) );
		return;
	}
	if ( PlainProp( entity, body, here, ctx ) )
	{
		ctx.made[entity] = ctx.made[body] = { LevelJointEnd::Kind::Prop, uint32_t( ctx.layout.props.size() - 1 ) };
		return;
	}
	EntityTemplate t;
	if ( BodyTemplate( body, ScaleOf( here ) * body->get_transform(), entity, false, t, ctx ) == false )
	{
		return;
	}
	t.visual = SafeText( entity->get_visual() );
	t.look = t.visual.empty() && HasLook( entity ) ? LookOf( ctx, entity ) : kNoLook;
	ctx.made[entity] = ctx.made[body] = { LevelJointEnd::Kind::Instance, uint32_t( ctx.layout.instances.size() ) };
	ctx.layout.instances.push_back( InstanceAt( AddTemplate( ctx, std::move( t ) ), here ) );
}

// The joints, once every body is made: each end what its node became.
void BakeJoints( BakeContext& ctx )
{
	for ( const auto& [joint, here] : ctx.joints )
	{
		auto end = [&]( const NodePath& path, LevelJointEnd& out ) -> String {
			Node* named = path.is_empty() ? nullptr : joint->get_node_or_null( path );
			if ( named == nullptr )
			{
				return "names no node";
			}
			// An entity's body stands for its entity.
			auto* body = Object::cast_to<CbBody>( named );
			auto* entity = body != nullptr ? Object::cast_to<CbEntity>( body->get_parent() ) : nullptr;
			if ( entity != nullptr && entity->get_breakable() )
			{
				return "names a breakable's piece (not yet)";
			}
			auto it = ctx.made.find( named );
			if ( it == ctx.made.end() && entity != nullptr )
			{
				it = ctx.made.find( entity );
			}
			if ( it == ctx.made.end() )
			{
				return "names nothing the map made a body of (a CbBody, or a CbEntity)";
			}
			out = it->second;
			return String();
		};
		LevelJoint made;
		const String a = end( joint->get_body_a(), made.a ), b = end( joint->get_body_b(), made.b );
		if ( a.is_empty() == false || b.is_empty() == false )
		{
			ctx.warnings.push_back( String( "skipped " ) + joint->get_name() + ": its " + ( a.is_empty() ? String( "body_b " ) + b : String( "body_a " ) + a ) );
			continue;
		}
		if ( made.a.kind == made.b.kind && made.a.index == made.b.index )
		{
			ctx.warnings.push_back( String( "skipped " ) + joint->get_name() + ": both its ends are one body" );
			continue;
		}
		made.kind = BodyJoint( std::clamp( joint->get_kind(), 0, int( BodyJoint::Count ) - 1 ) );
		made.at = ToSim( here.origin );
		made.to = ToSim( here.xform( joint->get_end() ) );
		made.axis = ToSim( here.basis.get_column( 2 ).normalized() );
		made.length = float( std::max( joint->get_length(), 0.0 ) );
		made.stiffness = float( std::max( joint->get_stiffness(), 0.0 ) );
		if ( ctx.layout.joints.size() >= kMapJointLimit )
		{
			ctx.warnings.push_back( String( "skipped " ) + joint->get_name() + ": a map makes at most " + String::num_int64( kMapJointLimit ) + " joints" );
			continue;
		}
		ctx.layout.joints.push_back( made );
	}
}

// Transforms are accumulated down the tree instead of read with get_global_transform(), so baking
// works on a scene that is not inside a tree (headless) and is always relative to the map root.
void BakeNode( Node* node, const Transform3D& parent, BakeContext& ctx )
{
	Transform3D here = parent;
	if ( auto* spatial = Object::cast_to<Node3D>( node ) )
	{
		here = parent * spatial->get_transform();
	}

	if ( auto* entity = Object::cast_to<CbEntity>( node ) )
	{
		BakeEntity( entity, here, ctx );
		return; // its bodies are its own, not the level's
	}
	if ( auto* body = Object::cast_to<CbBody>( node ) )
	{
		// Alone, a static body is a piece of the level: each of its shapes one, where it is.
		if ( body->get_static() == false )
		{
			ctx.warnings.push_back( String( "skipped " ) + body->get_name() + ": a body that moves is an entity's (put it under a CbEntity)" );
		}
		else
		{
			const uint32_t first = uint32_t( ctx.layout.statics.size() );
			if ( BakeShapes( body, here, ctx.layout.statics, ctx, true ) == 0 )
			{
				ctx.warnings.push_back( String( "skipped " ) + body->get_name() + ": it has no CollisionShape3D children" );
			}
			else if ( ctx.layout.statics.size() > first )
			{
				ctx.made[body] = { LevelJointEnd::Kind::Static, first }; // (a joint holds its first piece)
			}
		}
	}
	else if ( auto* joint = Object::cast_to<CbJoint>( node ) )
	{
		ctx.joints.push_back( { joint, here } );
	}
	else if ( auto* tagged = Object::cast_to<CbSpawn>( node ); tagged != nullptr && tagged->get_tag().strip_edges().is_empty() == false )
	{
		// A place a mod names (M277).
		LevelPlace place;
		place.tag = std::string( tagged->get_tag().strip_edges().utf8().get_data() );
		place.at = ToSim( here.origin );
		place.yaw = float( here.basis.orthonormalized().get_euler( EULER_ORDER_YXZ ).y );
		place.radius = tagged->get_radius();
		ctx.layout.places.push_back( place );
	}
	else if ( auto* spawn = Object::cast_to<CbSpawn>( node ) )
	{
		ctx.spawnCount += 1;
		if ( ctx.spawnCount == 1 )
		{
			ctx.layout.spawnCenter = ToSim( here.origin );
			ctx.layout.spawnRadius = spawn->get_radius();
		}
		else
		{
			ctx.warnings.push_back( String( "extra spawn point ignored: " ) + spawn->get_name() );
		}
	}

	// Scene-tree order decides entity creation order, and therefore the state hashes.
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		BakeNode( node->get_child( i ), here, ctx );
	}
}

} // namespace

void MapLookNodes( Node* node, std::vector<Node3D*>& out )
{
	if ( IsLookNode( node ) )
	{
		out.push_back( Object::cast_to<Node3D>( node ) );
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		MapLookNodes( node->get_child( i ), out );
	}
}

void NumberLooks( Node* root )
{
	std::vector<Node3D*> looks;
	MapLookNodes( root, looks );
	for ( size_t i = 0; i < looks.size(); ++i )
	{
		looks[i]->set_meta( "cb_look", int64_t( i ) );
	}
}

String BakeShape( const CollisionShape3D* node, const Transform3D& at, const String& name, BakedShape& out, Array& warnings )
{
	Ref<Shape3D> shape = node->get_shape();
	if ( shape.is_null() )
	{
		return "it has no shape";
	}
	if ( node->is_disabled() )
	{
		return "it is disabled";
	}
	const Vector3 scale = at.basis.get_scale().abs();
	out = BakedShape();
	out.at = Transform3D( at.basis.orthonormalized(), at.origin );
	if ( auto* box = Object::cast_to<BoxShape3D>( shape.ptr() ) )
	{
		out.kind = ShapeKind::Box;
		out.half = box->get_size() * scale * 0.5f;
	}
	else if ( auto* sphere = Object::cast_to<SphereShape3D>( shape.ptr() ) )
	{
		if ( Uneven( float( scale.x ), float( scale.y ) ) || Uneven( float( scale.x ), float( scale.z ) ) )
		{
			warnings.push_back( name + String( ": a sphere scaled unevenly stays round (its largest scale)" ) );
		}
		out.kind = ShapeKind::Sphere;
		out.half = Vector3( float( sphere->get_radius() ) * float( std::max( { scale.x, scale.y, scale.z } ) ), 0.0f, 0.0f );
	}
	else if ( auto* capsule = Object::cast_to<CapsuleShape3D>( shape.ptr() ) )
	{
		if ( Uneven( float( scale.x ), float( scale.z ) ) )
		{
			warnings.push_back( name + String( ": a capsule scaled unevenly across stays round (its larger scale)" ) );
		}
		float radius = float( capsule->get_radius() ) * float( std::max( scale.x, scale.z ) );
		float height = float( capsule->get_height() ) * float( scale.y );
		// Box3D's capsule is the distance between its two sphere centres, which cannot go negative.
		out.kind = ShapeKind::Capsule;
		out.half = Vector3( radius, std::max( 0.5f * height - radius, 0.0f ), 0.0f );
	}
	else if ( auto* cylinder = Object::cast_to<CylinderShape3D>( shape.ptr() ) )
	{
		// Two rims of points: a hull, so any scale is kept (an oval drum stays oval).
		out.kind = ShapeKind::Hull;
		float radius = float( cylinder->get_radius() );
		float half = 0.5f * float( cylinder->get_height() );
		for ( int side = 0; side < kCylinderSides; ++side )
		{
			float angle = 6.2831853f * float( side ) / float( kCylinderSides );
			for ( float y : { -half, half } )
			{
				out.points.push_back( Vector3( radius * std::cos( angle ), y, radius * std::sin( angle ) ) * scale );
			}
		}
	}
	else if ( auto* convex = Object::cast_to<ConvexPolygonShape3D>( shape.ptr() ) )
	{
		out.kind = ShapeKind::Hull;
		for ( const Vector3& point : convex->get_points() )
		{
			out.points.push_back( point * scale );
		}
	}
	else if ( auto* concave = Object::cast_to<ConcavePolygonShape3D>( shape.ptr() ) )
	{
		out.kind = ShapeKind::Mesh;
		for ( const Vector3& point : concave->get_faces() )
		{
			out.points.push_back( point * scale );
		}
		if ( out.points.size() < 3 )
		{
			return "it has no triangles";
		}
		out.half = Vector3( 1, 1, 1 );
	}
	else if ( auto* map = Object::cast_to<HeightMapShape3D>( shape.ptr() ) )
	{
		// Godot's is centred on its node, a point a metre apart; Box3D's starts at a corner.
		out.kind = ShapeKind::HeightField;
		out.countX = map->get_map_width();
		out.countZ = map->get_map_depth();
		out.scale = scale;
		PackedFloat32Array data = map->get_map_data();
		if ( out.countX < 2 || out.countZ < 2 || data.size() != int64_t( out.countX ) * out.countZ )
		{
			return "its map is smaller than 2 by 2, or its data does not fill it";
		}
		for ( int64_t i = 0; i < data.size(); ++i )
		{
			out.heights.push_back( data[i] );
		}
		const Vector3 corner( -0.5f * float( out.countX - 1 ) * scale.x, 0.0f, -0.5f * float( out.countZ - 1 ) * scale.z );
		out.at.origin += out.at.basis.xform( corner );
		out.half = Vector3( 1, 1, 1 );
	}
	else
	{
		return String( "a " ) + shape->get_class() +
			   " is not a body's shape yet (box, sphere, capsule, cylinder, convex polygon; on a static body alone also concave polygon and height map)";
	}
	bool boxy = out.kind == ShapeKind::Box;
	if ( out.kind != ShapeKind::Hull && ( ( boxy && ( out.half.x <= 0.0f || out.half.y <= 0.0f || out.half.z <= 0.0f ) ) || out.half.x <= 0.0f ) )
	{
		return "size must be positive";
	}
	return String();
}

bool IsLookNode( const Node* node )
{
	// An entity, and a breakable's piece (a body of its own when it breaks): each draws as itself.
	if ( Object::cast_to<CbEntity>( node ) != nullptr )
	{
		return true;
	}
	const auto* body = Object::cast_to<CbBody>( node );
	const auto* wall = body != nullptr ? Object::cast_to<CbEntity>( body->get_parent() ) : nullptr;
	return wall != nullptr && wall->get_breakable();
}

// --- CbSpawn ------------------------------------------------------------------------------------

void CbSpawn::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_radius", "radius" ), &CbSpawn::set_radius );
	ClassDB::bind_method( D_METHOD( "get_radius" ), &CbSpawn::get_radius );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "radius" ), "set_radius", "get_radius" );
	ClassDB::bind_method( D_METHOD( "set_tag", "tag" ), &CbSpawn::set_tag );
	ClassDB::bind_method( D_METHOD( "get_tag" ), &CbSpawn::get_tag );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "tag", PROPERTY_HINT_PLACEHOLDER_TEXT, "empty: the map's spawn; a mod's place: team1" ),
				  "set_tag", "get_tag" );
}

void CbSpawn::set_radius( float radius )
{
	m_radius = radius;
	UpdatePreview();
}

void CbSpawn::_notification( int what )
{
	if ( what == NOTIFICATION_ENTER_TREE || what == NOTIFICATION_READY )
	{
		UpdatePreview();
	}
}

void CbSpawn::UpdatePreview()
{
	if ( InEditor() == false || is_inside_tree() == false )
	{
		return;
	}
	MeshInstance3D* preview = EnsurePreview( this, m_preview );
	Ref<SphereMesh> mesh;
	mesh.instantiate();
	mesh->set_radius( m_radius );
	mesh->set_height( m_radius * 2.0f );
	mesh->set_material( PreviewMaterial( Color( 0.4f, 1.0f, 0.5f, 0.25f ) ) );
	preview->set_mesh( mesh );
}

// --- CbJoint ------------------------------------------------------------------------------------

void CbJoint::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_kind", "kind" ), &CbJoint::set_kind );
	ClassDB::bind_method( D_METHOD( "get_kind" ), &CbJoint::get_kind );
	ClassDB::bind_method( D_METHOD( "set_body_a", "path" ), &CbJoint::set_body_a );
	ClassDB::bind_method( D_METHOD( "get_body_a" ), &CbJoint::get_body_a );
	ClassDB::bind_method( D_METHOD( "set_body_b", "path" ), &CbJoint::set_body_b );
	ClassDB::bind_method( D_METHOD( "get_body_b" ), &CbJoint::get_body_b );
	ClassDB::bind_method( D_METHOD( "set_end", "point" ), &CbJoint::set_end );
	ClassDB::bind_method( D_METHOD( "get_end" ), &CbJoint::get_end );
	ClassDB::bind_method( D_METHOD( "set_length", "metres" ), &CbJoint::set_length );
	ClassDB::bind_method( D_METHOD( "get_length" ), &CbJoint::get_length );
	ClassDB::bind_method( D_METHOD( "set_stiffness", "hertz" ), &CbJoint::set_stiffness );
	ClassDB::bind_method( D_METHOD( "get_stiffness" ), &CbJoint::get_stiffness );
	ADD_PROPERTY( PropertyInfo( Variant::INT, "kind", PROPERTY_HINT_ENUM, "Weld,Rope,Spring,Hinge,Pivot,No Collide,Wheel" ), "set_kind", "get_kind" );
	ADD_PROPERTY( PropertyInfo( Variant::NODE_PATH, "body_a", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "CbBody,CbEntity" ), "set_body_a", "get_body_a" );
	ADD_PROPERTY( PropertyInfo( Variant::NODE_PATH, "body_b", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "CbBody,CbEntity" ), "set_body_b", "get_body_b" );
	ADD_PROPERTY( PropertyInfo( Variant::VECTOR3, "end", PROPERTY_HINT_NONE, "suffix:m" ), "set_end", "get_end" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "length", PROPERTY_HINT_RANGE, "0,100,0.01,or_greater,suffix:m" ), "set_length", "get_length" );
	ADD_PROPERTY( PropertyInfo( Variant::FLOAT, "stiffness", PROPERTY_HINT_RANGE, "0,30,0.1,or_greater,suffix:Hz" ), "set_stiffness", "get_stiffness" );
	BIND_ENUM_CONSTANT( WELD );
	BIND_ENUM_CONSTANT( ROPE );
	BIND_ENUM_CONSTANT( SPRING );
	BIND_ENUM_CONSTANT( HINGE );
	BIND_ENUM_CONSTANT( PIVOT );
	BIND_ENUM_CONSTANT( NO_COLLIDE );
}

PackedStringArray CbJoint::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	for ( const NodePath& path : { m_a, m_b } )
	{
		Node* named = path.is_empty() || is_inside_tree() == false ? nullptr : get_node_or_null( path );
		if ( Object::cast_to<CbBody>( named ) == nullptr && Object::cast_to<CbEntity>( named ) == nullptr )
		{
			warnings.push_back( "Give body_a and body_b: each a CbBody (an entity's, or a static one alone: the level) or a CbEntity." );
			break;
		}
	}
	return warnings;
}

// --- CinderboxMapBaker --------------------------------------------------------------------------

void CinderboxMapBaker::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "bake", "root", "path" ), &CinderboxMapBaker::bake );
}

namespace
{
// A scene as a baked map named `mapName`, into `bytes` (none, and result["error"], when it cannot be one).
Dictionary BakeMap( Node* root, const String& mapName, std::vector<uint8_t>& bytes )
{
	Dictionary result;
	result["ok"] = false;
	bytes.clear();
	if ( root == nullptr )
	{
		result["error"] = "no scene to bake";
		return result;
	}

	BakeContext ctx;
	// The file is named after the map, and so is the scene a client draws for it. Only characters
	// the format accepts survive, because the name ends up in a resource path.
	std::string name = std::string( mapName.utf8().get_data() ).substr( 0, kMapNameLimit );
	for ( char& c : name )
	{
		bool allowed = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '-';
		if ( allowed == false )
		{
			c = '_';
		}
	}
	ctx.layout.name = name;
	ctx.layout.spawnCenter = b3Vec3{ 0.0f, 1.5f, 0.0f };
	ctx.layout.spawnRadius = 4.0f;
	std::vector<Node3D*> looks;
	MapLookNodes( root, looks );
	for ( size_t i = 0; i < looks.size(); ++i )
	{
		ctx.looks[looks[i]] = uint32_t( i );
	}
	CollectTemplates( root, ctx );
	BakeNode( root, Transform3D(), ctx );
	BakeJoints( ctx );

	result["statics"] = int( ctx.layout.statics.size() );
	result["hulls"] = int( ctx.layout.hulls.size() );
	// Each template's body as stored: its shapes (a count; 0: its Shape component) and its look.
	Array bodies;
	for ( const EntityTemplate& t : ctx.layout.templates )
	{
		Dictionary body;
		body["name"] = String( t.name.c_str() );
		body["shapes"] = t.shapes < ctx.layout.shapeSets.size() ? int( ctx.layout.shapeSets[t.shapes].size() ) : 0;
		body["look"] = t.look == kNoLook ? -1 : int( t.look );
		body["visual"] = String( TemplateLookName( t ).c_str() );
		body["pieces"] = int( t.pieces.size() );
		body["held"] = int( std::count_if( t.pieces.begin(), t.pieces.end(), []( const TemplatePiece& piece ) { return piece.held; } ) );
		body["links"] = int( t.links.size() );
		body["glue"] = double( t.glue );
		body["debris"] = t.Find( Fnv32( "Debris" ) ) != nullptr;
		body["pushed_by_characters"] = t.Find( Fnv32( "Pushable" ) ) != nullptr;
		bodies.push_back( body );
	}
	result["bodies"] = bodies;
	// Each static piece as it will be stored (after rounding onto the map's grid, below).
	QuantizeLayout( ctx.layout );
	Array pieces;
	for ( const LevelBox& box : ctx.layout.statics )
	{
		Dictionary piece;
		static const char* const kKinds[] = { "box", "sphere", "capsule", "hull", "mesh", "height_field" };
		piece["kind"] = kKinds[int( box.kind )];
		if ( box.kind == ShapeKind::Mesh )
		{
			const LevelMesh& mesh = *ctx.layout.meshes[box.hull];
			PackedVector3Array vertices;
			for ( const b3Vec3& v : mesh.vertices )
			{
				vertices.push_back( Vector3( v.x, v.y, v.z ) );
			}
			PackedInt32Array indices;
			for ( uint32_t index : mesh.indices )
			{
				indices.push_back( int32_t( index ) );
			}
			piece["vertices"] = vertices;
			piece["indices"] = indices; // counter-clockwise
		}
		if ( box.kind == ShapeKind::HeightField )
		{
			const LevelHeightField& field = *ctx.layout.heightFields[box.hull];
			piece["count"] = Vector2i( int( field.countX ), int( field.countZ ) );
			piece["scale"] = Vector3( field.scale.x, field.scale.y, field.scale.z );
			int holes = 0;
			for ( uint8_t hole : field.holes )
			{
				holes += hole;
			}
			piece["holes"] = holes;
		}
		if ( box.kind == ShapeKind::Hull )
		{
			PackedVector3Array points;
			for ( const b3Vec3& point : ctx.layout.hulls[box.hull] )
			{
				points.push_back( Vector3( point.x, point.y, point.z ) );
			}
			piece["points"] = points;
			piece["hull"] = int( box.hull );
		}
		piece["center"] = Vector3( box.center.x, box.center.y, box.center.z );
		piece["half_extents"] = Vector3( box.halfExtents.x, box.halfExtents.y, box.halfExtents.z );
		piece["rotation"] = Vector3( box.pitch, box.yaw, box.roll ); // Godot's YXZ euler
		pieces.push_back( piece );
	}
	result["pieces"] = pieces;
	result["props"] = int( ctx.layout.props.size() );
	result["templates"] = int( ctx.layout.templates.size() );
	result["instances"] = int( ctx.layout.instances.size() );
	result["joints"] = int( ctx.layout.joints.size() );
	result["spawn_found"] = ctx.spawnCount > 0;
	result["warnings"] = ctx.warnings;

	// (Not baked without what does not fit: a level with a hole where its floor was is worse than none.)
	if ( ctx.refused.is_empty() == false )
	{
		result["error"] = "too big: " + String( "; " ).join( ctx.refused );
		return result;
	}
	if ( ctx.layout.statics.empty() && ctx.layout.instances.empty() )
	{
		result["error"] = "the scene has no static CbBody or CbEntity nodes";
		return result;
	}
	if ( ctx.spawnCount == 0 )
	{
		ctx.warnings.push_back( "no CbSpawn node, players will appear at the map origin" );
		result["warnings"] = ctx.warnings;
	}

	// Rounding onto the storage grid here means the editor's values and the baked file agree.
	QuantizeLayout( ctx.layout );
	SerializeMap( ctx.layout, bytes );
	std::string error;
	if ( MapFits( ctx.layout, bytes.size(), error ) == false )
	{
		bytes.clear();
		result["error"] = "too big: " + String::utf8( error.c_str() );
		return result;
	}

	result["ok"] = true;
	result["error"] = "";
	result["name"] = String( ctx.layout.name.c_str() );
	result["bytes"] = int( bytes.size() );
	result["hash"] = String::num_uint64( MapHash( bytes.data(), bytes.size() ), 16 );
	return result;
}
} // namespace

Dictionary CinderboxMapBaker::bake( Node* root, const String& path )
{
	std::vector<uint8_t> bytes;
	Dictionary result = BakeMap( root, path.get_file().get_basename(), bytes );
	result["path"] = path;
	std::string error;
	if ( bytes.empty() == false &&
		 WriteMapFile( std::string( ProjectSettings::get_singleton()->globalize_path( path ).utf8().get_data() ), bytes, error ) == false )
	{
		result["ok"] = false;
		result["error"] = String( error.c_str() );
	}
	return result;
}

// --- CbMap --------------------------------------------------------------------------------------

void CbMap::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "bake" ), &CbMap::bake );
	ClassDB::bind_method( D_METHOD( "bake_to_project" ), &CbMap::bake_to_project );
}

Dictionary CbMap::bake()
{
	std::vector<uint8_t> bytes;
	return BakeMap( this, get_scene_file_path().get_file().get_basename(), bytes );
}

void CbMap::bake_to_project()
{
	const String path = get_scene_file_path();
	if ( IsModScene( path ) == false )
	{
		UtilityFunctions::push_error( "Map bake: a map is a scene under res://scenes (it is ", path, ")" );
		return;
	}
	const String name = path.get_file().get_basename();
	std::vector<uint8_t> bytes;
	const Dictionary result = BakeMap( this, name, bytes );
	const Array warnings = result.get( "warnings", Array() );
	for ( int64_t i = 0; i < warnings.size(); ++i )
	{
		UtilityFunctions::push_warning( "Map bake (", path, "): ", warnings[i] );
	}
	if ( bytes.empty() )
	{
		UtilityFunctions::push_error( "Map bake failed (", path, "): ", result["error"] );
		return;
	}
	PackedByteArray out;
	out.resize( int64_t( bytes.size() ) );
	std::copy( bytes.begin(), bytes.end(), out.ptrw() );
	if ( WriteBaked( BakedFile( "maps/" + name + ".cbmap" ), out ) )
	{
		UtilityFunctions::print( "Baked map ", name, ": ", result["statics"], " pieces of the level, ", result["instances"], " entities, ", result["bytes"],
								 " bytes. Publish the mod for servers to get it." );
	}
}

PackedStringArray CbMap::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( get_parent() != nullptr && get_owner() != nullptr )
	{
		warnings.push_back( "A CbMap is the root of a map's scene: this one is inside another scene, and only a place here." );
	}
	return warnings;
}

namespace
{
// A map's name: letters, digits, _ and - (what reaches the game as a scene's name).
bool IsPlainName( const String& name )
{
	if ( name.is_empty() || name.length() > 64 )
	{
		return false;
	}
	for ( int64_t i = 0; i < name.length(); ++i )
	{
		const char32_t c = name[i];
		if ( ( c >= 'a' && c <= 'z' ) == false && ( c >= 'A' && c <= 'Z' ) == false && ( c >= '0' && c <= '9' ) == false && c != '_' && c != '-' )
		{
			return false;
		}
	}
	return true;
}
} // namespace

Dictionary BakeKind( CbEntity* root )
{
	// A mod's kind: its own scene, in the mod's prefabs, named MOD.NAME, one body under it.
	Dictionary result;
	result["text"] = "";
	result["warnings"] = Array();
	auto fail = [&]( const String& why ) {
		result["error"] = why;
		return result;
	};
	if ( root == nullptr || Object::cast_to<CbItem>( root ) != nullptr || root->get_owner() != nullptr )
	{
		return fail( "A kind is a scene whose root is a CbEntity (an item's is a CbItem, and bakes as one)." );
	}
	const String scene = root->get_scene_file_path();
	if ( IsModScene( scene ) == false )
	{
		return fail( "Save the kind's scene under res://scenes (res://scenes/prefabs/crate.tscn): what is there is the mod's." );
	}
	const String kind = root->get_kind().strip_edges();
	const PackedStringArray parts = kind.split( "." );
	if ( parts.size() != 2 || IsPlainName( parts[0] ) == false || IsPlainName( parts[1] ) == false )
	{
		return fail( "Name the kind MOD.NAME (props.crate): what a sheet's spawn names." );
	}
	if ( root->get_breakable() )
	{
		return fail( "A mod's kind does not break yet (a map's does)." );
	}
	BakeContext ctx;
	CbBody* body = OnlyBody( root, &ctx );
	if ( body == nullptr )
	{
		return fail( "Give it a CbBody child: its body (what it weighs, how it grips), its CollisionShape3D nodes under it." );
	}
	if ( root->get_transform().is_equal_approx( Transform3D() ) == false )
	{
		ctx.warnings.push_back( "the kind's own transform is not used: the scene's origin is where it is put" );
	}
	EntityTemplate t;
	if ( BodyTemplate( body, body->get_transform(), root, false, t, ctx ) == false )
	{
		result["warnings"] = ctx.warnings;
		return fail( "its body has no shape that can be used (see the warnings)" );
	}
	// Its parts (M326): its CbEntity children, each an instance of another kind's scene (a wheel, a
	// seat), by its kind, where it is; and its CbJoint nodes between its bodies (its own: 0; a part's
	// entity or its body: the part's number), where they hold.
	std::vector<const Node*> partNodes;
	for ( int i = 0; i < root->get_child_count(); ++i )
	{
		auto* part = Object::cast_to<CbEntity>( root->get_child( i ) );
		if ( part == nullptr )
		{
			continue;
		}
		const String partKind = part->get_kind().strip_edges();
		const PackedStringArray words = partKind.split( "." );
		if ( words.size() != 2 || IsPlainName( words[0] ) == false || IsPlainName( words[1] ) == false || partKind == kind )
		{
			return fail( part->get_name() + String( ": a part is another kind's scene, its kind named MOD.NAME (props.wheel)" ) );
		}
		const Transform3D at = part->get_transform();
		const Vector3 euler = at.basis.orthonormalized().get_euler( EULER_ORDER_YXZ );
		TemplatePart made;
		made.kind = std::string( partKind.utf8().get_data() );
		made.position = ToSim( at.origin );
		made.pitch = float( euler.x );
		made.yaw = float( euler.y );
		made.roll = float( euler.z );
		t.parts.push_back( made );
		partNodes.push_back( part );
	}
	const TypedArray<Node> jointNodes = root->find_children( "*", "CbJoint", true, false );
	for ( int64_t j = 0; j < jointNodes.size(); ++j )
	{
		auto* joint = Object::cast_to<CbJoint>( jointNodes[j] );
		Transform3D here;
		bool inPart = false;
		for ( const Node* up = joint; up != nullptr && up != root; up = up->get_parent() )
		{
			inPart = inPart || ( up != joint && Object::cast_to<CbEntity>( up ) != nullptr );
			if ( const auto* spatial = Object::cast_to<Node3D>( up ) )
			{
				here = spatial->get_transform() * here;
			}
		}
		if ( joint == nullptr || inPart )
		{
			continue; // (a part's own joints are its kind's)
		}
		auto end = [&]( const NodePath& path ) -> int {
			const Node* named = path.is_empty() ? nullptr : joint->get_node_or_null( path );
			if ( named == root || named == body )
			{
				return 0;
			}
			for ( size_t k = 0; k < partNodes.size(); ++k )
			{
				if ( named != nullptr && ( named == partNodes[k] || named->get_parent() == partNodes[k] ) )
				{
					return int( k + 1 );
				}
			}
			return -1;
		};
		const int a = end( joint->get_body_a() ), b = end( joint->get_body_b() );
		if ( a < 0 || b < 0 || a == b )
		{
			ctx.warnings.push_back( String( "skipped " ) + joint->get_name() + ": a joint is between two of its bodies (its own, a part's)" );
			continue;
		}
		TemplateJoint made;
		made.kind = uint8_t( std::clamp( joint->get_kind(), 0, int( BodyJoint::Count ) - 1 ) );
		// (A wheel's chassis is its A: the other way round is turned.)
		const bool turned = made.kind == uint8_t( BodyJoint::Wheel ) && a != 0 && b == 0;
		made.a = uint16_t( turned ? b : a );
		made.b = uint16_t( turned ? a : b );
		if ( const auto* wheel = Object::cast_to<CbWheel>( joint ) )
		{
			made.kind = uint8_t( BodyJoint::Wheel );
			made.up = ToSim( here.basis.get_column( 1 ).normalized() );
			made.hertz = float( wheel->get_suspension_hertz() );
			made.damping = float( wheel->get_suspension_damping() );
			made.travel = float( wheel->get_travel() );
			made.steer = wheel->get_steers() ? float( wheel->get_steer_degrees() * Math_PI / 180.0 ) : 0.0f;
			made.roles = uint8_t( ( wheel->get_drives() ? kWheelDrives : 0 ) | ( wheel->get_steers() ? kWheelSteers : 0 ) |
								  ( wheel->get_brakes() ? kWheelBrakes : 0 ) );
			made.torque = float( wheel->get_torque() );
			made.topSpeed = float( wheel->get_top_speed() );
			made.radius = float( wheel->get_radius() );
		}
		made.at = ToSim( here.origin );
		made.to = ToSim( here.xform( joint->get_end() ) );
		made.axis = ToSim( here.basis.get_column( 2 ).normalized() );
		made.length = float( std::max( joint->get_length(), 0.0 ) );
		made.stiffness = float( std::max( joint->get_stiffness(), 0.0 ) );
		t.joints.push_back( made );
	}
	if ( t.parts.size() > kMaxTemplateParts || t.joints.size() > kMaxTemplateJoints )
	{
		return fail( "a kind has at most " + String::num_int64( kMaxTemplateParts ) + " parts and " + String::num_int64( kMaxTemplateJoints ) + " joints" );
	}
	LevelKind made;
	// Its sheet's abilities, if it has any (an entity's own: M325), baked as the server will.
	{
		std::string lines = "cinderbox_motions\t3\n";
		std::vector<std::string> names;
		String why;
		if ( BakeSheetMotions( root, kind, 0, lines, names, nullptr, why ) == false )
		{
			return fail( why );
		}
		made.motions = names.empty() == false;
	}
	made.shapes = ctx.layout.shapeSets[t.shapes];
	made.hulls = ctx.layout.hulls;
	made.kind = std::move( t );
	made.kind.name = std::string( kind.utf8().get_data() );
	made.kind.visual = made.kind.name;
	made.kind.shapes = kNoShapes;
	made.kind.look = kNoLook;
	result["text"] = String::utf8( KindText( made, std::string( scene.utf8().get_data() ) ).c_str() );
	result["error"] = "";
	result["warnings"] = ctx.warnings;
	result["kind"] = kind;
	return result;
}

} // namespace cb::gd
