#include "cinderbox_fracture.h"

#include "cinderbox_body.h"
#include "cinderbox_entity_nodes.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/convex_polygon_shape3d.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/geometry3d.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/surface_tool.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace cb::gd
{

namespace
{

constexpr double kGap = 0.001; // each cut face moved in this much, so chunks never start overlapping
constexpr double kNear = 0.0001;
// A cell is first cut by its nearest neighbours (its faces are theirs): every plane against every pair of
// planes is slow in a wall of many chunks.
constexpr size_t kNearest = 40;
const char kSettings[] = "cinderbox_fracture";

struct Source
{
	Transform3D at;
	std::vector<Plane> planes; // outward, in the shape's frame
	AABB box;
	int thin = -1;
	int count = 0;
};

// The faces of the hull of `points`: every plane through three of them with all the rest behind it.
std::vector<Plane> HullPlanes( const PackedVector3Array& points )
{
	std::vector<Plane> planes;
	const int64_t n = points.size();
	if ( n < 4 || n > 64 )
	{
		return planes;
	}
	for ( int64_t i = 0; i < n; ++i )
	{
		for ( int64_t j = i + 1; j < n; ++j )
		{
			for ( int64_t k = j + 1; k < n; ++k )
			{
				Vector3 normal = ( points[j] - points[i] ).cross( points[k] - points[i] );
				if ( double( normal.length() ) < 1e-6 )
				{
					continue;
				}
				normal = normal.normalized();
				const double d = normal.dot( points[i] );
				bool above = false, below = false;
				for ( int64_t p = 0; p < n; ++p )
				{
					const double side = double( normal.dot( points[p] ) ) - d;
					above |= side > kNear;
					below |= side < -kNear;
				}
				if ( above && below )
				{
					continue;
				}
				const Plane plane = above ? Plane( -normal, real_t( -d ) ) : Plane( normal, real_t( d ) );
				if ( std::none_of( planes.begin(), planes.end(), [&]( const Plane& q ) {
						 return q.normal.is_equal_approx( plane.normal ) && std::fabs( double( q.d ) - double( plane.d ) ) < kNear;
					 } ) )
				{
					planes.push_back( plane );
				}
			}
		}
	}
	return planes.size() >= 4 ? planes : std::vector<Plane>();
}

// A shape's faces; none for a kind that cannot be cut.
std::vector<Plane> ShapePlanes( const Ref<Shape3D>& shape )
{
	if ( const Ref<BoxShape3D> box = shape; box.is_valid() )
	{
		const Vector3 h = box->get_size() * 0.5f;
		return { Plane( Vector3( 1, 0, 0 ), h.x ), Plane( Vector3( -1, 0, 0 ), h.x ), Plane( Vector3( 0, 1, 0 ), h.y ),
				 Plane( Vector3( 0, -1, 0 ), h.y ), Plane( Vector3( 0, 0, 1 ), h.z ), Plane( Vector3( 0, 0, -1 ), h.z ) };
	}
	const Ref<ConvexPolygonShape3D> hull = shape;
	return hull.is_valid() ? HullPlanes( hull->get_points() ) : std::vector<Plane>();
}

PackedVector3Array CornersOf( const std::vector<Plane>& planes )
{
	TypedArray<Plane> all;
	for ( const Plane& plane : planes )
	{
		all.push_back( plane );
	}
	return Geometry3D::get_singleton()->compute_convex_mesh_points( all );
}

// The axis a box of this size is thin along (a quarter of the other two, or less); -1: not thin.
int ThinAxis( const Vector3& size )
{
	const int smallest = int( size.min_axis_index() );
	const double least = double( size[smallest] ) * 4.0;
	return least < size[( smallest + 1 ) % 3] && least < size[( smallest + 2 ) % 3] ? smallest : -1;
}

// Where the chunks' centres go, in the shape's frame.
std::vector<Vector3> SeedsOf( const Source& source, RandomNumberGenerator& random, const Vector3& focus, double crowd )
{
	const Vector3 size = source.box.size;
	// A thin wall is cut through: every seed on the shape's middle plane, so each chunk spans it. (A shape
	// thin by itself in a wall that is not, as one side of an L: through that shape.)
	const int thin = source.thin >= 0 ? source.thin : ThinAxis( size );
	const double reach = double( size.length() ) * 0.5;
	const int crowded = int( Math::round( source.count * crowd ) );
	std::vector<Vector3> seeds;
	for ( int tries = 0; int( seeds.size() ) < source.count && tries < source.count * 1000; ++tries )
	{
		auto three = [&]( auto&& next ) {
			const real_t x = next(), y = next(), z = next();
			return Vector3( x, y, z );
		};
		Vector3 p;
		if ( int( seeds.size() ) < crowded )
		{
			p = three( [&]() { return random.randfn(); } ).normalized() * real_t( reach );
			p *= random.randf();
			p *= random.randf();
			p = focus + p;
		}
		else
		{
			p = source.box.position + three( [&]() { return random.randf(); } ) * size;
		}
		if ( thin >= 0 )
		{
			p[thin] = real_t( double( source.box.position[thin] ) + double( size[thin] ) * 0.5 );
		}
		const bool inside = std::all_of( source.planes.begin(), source.planes.end(), [&]( const Plane& plane ) { return plane.normal.dot( p ) <= plane.d; } );
		if ( inside && std::none_of( seeds.begin(), seeds.end(), [&]( const Vector3& q ) { return double( q.distance_to( p ) ) < 0.01; } ) )
		{
			seeds.push_back( p );
		}
	}
	return seeds;
}

// A texture laid on from the side the face looks most toward, in the wall's frame (so it runs on across
// chunks), a metre to one repeat.
Vector2 TextureAt( const Vector3& p, const Vector3& normal )
{
	const Vector3 a = normal.abs();
	if ( a.x >= a.y && a.x >= a.z )
	{
		return Vector2( p.z, -p.y );
	}
	return a.y >= a.z ? Vector2( p.x, p.z ) : Vector2( p.x, -p.y );
}

// The chunk nearer seed i than to any other, inside the shape: a body centred on it.
CbBody* ChunkOf( const std::vector<Vector3>& seeds, size_t i, const std::vector<Plane>& outer, const Ref<Material>& outside, const Ref<Material>& inside )
{
	const Vector3 seed = seeds[i];
	std::vector<size_t> others;
	for ( size_t j = 0; j < seeds.size(); ++j )
	{
		if ( j != i )
		{
			others.push_back( j );
		}
	}
	std::stable_sort( others.begin(), others.end(), [&]( size_t a, size_t b ) { return seeds[a].distance_squared_to( seed ) < seeds[b].distance_squared_to( seed ); } );
	std::vector<size_t> by( others.begin(), others.begin() + std::min( others.size(), kNearest ) );
	std::vector<size_t> far( others.begin() + by.size(), others.end() );
	std::vector<Plane> planes;
	std::vector<Vector3> corners;
	while ( true )
	{
		planes = outer;
		for ( size_t j : by )
		{
			const Vector3 normal = ( seeds[j] - seed ).normalized();
			planes.push_back( Plane( normal, real_t( double( normal.dot( ( seed + seeds[j] ) * 0.5f ) ) - kGap ) ) );
		}
		corners.clear();
		const PackedVector3Array found = CornersOf( planes );
		for ( int64_t p = 0; p < found.size(); ++p )
		{
			if ( std::none_of( corners.begin(), corners.end(), [&]( const Vector3& q ) { return double( q.distance_to( found[p] ) ) < kNear * 10.0; } ) )
			{
				corners.push_back( found[p] );
			}
		}
		// A corner nearer another seed than its own: that seed is a neighbour too; cut again with it.
		std::vector<size_t> missed, left;
		for ( size_t j : far )
		{
			const bool nearer = std::any_of( corners.begin(), corners.end(), [&]( const Vector3& p ) {
				return double( p.distance_squared_to( seeds[j] ) ) < double( p.distance_squared_to( seed ) ) - kNear;
			} );
			( nearer ? missed : left ).push_back( j );
		}
		if ( missed.empty() )
		{
			break;
		}
		by.insert( by.end(), missed.begin(), missed.end() );
		far = left;
	}
	if ( corners.size() < 4 )
	{
		return nullptr;
	}
	Vector3 centre;
	for ( const Vector3& p : corners )
	{
		centre += p;
	}
	centre /= real_t( corners.size() );

	Ref<SurfaceTool> surfaces[2]; // the outside, the cut faces
	bool used[2] = {};
	for ( Ref<SurfaceTool>& surface : surfaces )
	{
		surface.instantiate();
		surface->begin( Mesh::PRIMITIVE_TRIANGLES );
	}
	for ( size_t k = 0; k < planes.size(); ++k )
	{
		const Plane& plane = planes[k];
		std::vector<Vector3> face;
		Vector3 middle;
		for ( const Vector3& p : corners )
		{
			if ( std::fabs( double( plane.normal.dot( p ) ) - double( plane.d ) ) < kNear * 10.0 )
			{
				face.push_back( p );
				middle += p;
			}
		}
		if ( face.size() < 3 )
		{
			continue;
		}
		middle /= real_t( face.size() );
		const Vector3 u = plane.normal.cross( std::fabs( plane.normal.y ) < 0.9f ? Vector3( 0, 1, 0 ) : Vector3( 1, 0, 0 ) ).normalized();
		const Vector3 v = plane.normal.cross( u );
		auto angle = [&]( const Vector3& p ) { return std::atan2( double( ( p - middle ).dot( v ) ), double( ( p - middle ).dot( u ) ) ); };
		std::stable_sort( face.begin(), face.end(), [&]( const Vector3& a, const Vector3& b ) { return angle( a ) < angle( b ); } );
		const int which = k < outer.size() ? 0 : 1;
		used[which] = true;
		// Godot's front faces are clockwise seen from outside; the sort went the other way round.
		for ( size_t t = 1; t + 1 < face.size(); ++t )
		{
			for ( const Vector3& p : { face[0], face[t + 1], face[t] } )
			{
				surfaces[which]->set_normal( plane.normal );
				surfaces[which]->set_uv( TextureAt( p, plane.normal ) );
				surfaces[which]->add_vertex( p - centre );
			}
		}
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	for ( int which = 0; which < 2; ++which )
	{
		if ( used[which] )
		{
			surfaces[which]->commit( mesh );
			mesh->surface_set_material( mesh->get_surface_count() - 1, which == 0 ? outside : inside );
		}
	}

	auto* piece = memnew( CbBody );
	piece->set_position( centre );
	PackedVector3Array local;
	for ( const Vector3& p : corners )
	{
		local.push_back( p - centre );
	}
	Ref<ConvexPolygonShape3D> shape;
	shape.instantiate();
	shape->set_points( local );
	auto* collision = memnew( CollisionShape3D );
	collision->set_name( "Shape" );
	collision->set_shape( shape );
	piece->add_child( collision );
	auto* look = memnew( MeshInstance3D );
	look->set_name( "Mesh" );
	look->set_mesh( mesh );
	piece->add_child( look );
	return piece;
}

// The wall's own material: its first mesh's.
Ref<Material> OutsideOf( const Node* wall )
{
	for ( int i = 0; i < wall->get_child_count(); ++i )
	{
		auto* look = Object::cast_to<MeshInstance3D>( wall->get_child( i ) );
		if ( look == nullptr || look->get_mesh().is_null() )
		{
			continue;
		}
		if ( look->get_material_override().is_valid() )
		{
			return look->get_material_override();
		}
		if ( look->get_mesh()->get_surface_count() > 0 )
		{
			const Ref<Material> material = look->get_active_material( 0 );
			if ( material.is_valid() )
			{
				return material;
			}
		}
	}
	Ref<StandardMaterial3D> plain;
	plain.instantiate();
	plain->set_albedo( Color( 0.6f, 0.6f, 0.6f ) );
	return plain;
}

// The inside of what was cut: the wall's material, darker.
Ref<Material> InsideOf( const Ref<Material>& outside )
{
	const Ref<BaseMaterial3D> base = outside;
	if ( base.is_null() )
	{
		return outside;
	}
	Ref<BaseMaterial3D> inner = base->duplicate();
	inner->set_albedo( base->get_albedo().darkened( 0.3f ) );
	return inner;
}

} // namespace

Chunks CutIntoChunks( CbEntity* wall, int pieces, int64_t seed, double crowd )
{
	Chunks made;
	std::vector<Source> sources;
	CbBody* before = nullptr;
	for ( int i = 0; i < wall->get_child_count(); ++i )
	{
		before = before == nullptr ? Object::cast_to<CbBody>( wall->get_child( i ) ) : before;
		auto* shape = Object::cast_to<CollisionShape3D>( wall->get_child( i ) );
		if ( shape == nullptr || shape->is_disabled() )
		{
			continue;
		}
		Source source;
		source.at = shape->get_transform();
		source.planes = ShapePlanes( shape->get_shape() );
		const PackedVector3Array corners = source.planes.empty() ? PackedVector3Array() : CornersOf( source.planes );
		if ( corners.is_empty() )
		{
			made.error = String( shape->get_name() ) + ": only box and convex shapes can be cut";
			return made;
		}
		source.box = AABB( corners[0], Vector3() );
		for ( int64_t p = 1; p < corners.size(); ++p )
		{
			source.box.expand_to( corners[p] );
		}
		sources.push_back( source );
	}
	if ( sources.empty() )
	{
		made.error = "the wall has no CollisionShape3D to cut";
		return made;
	}
	const int count = std::clamp( pieces, 2, 256 );
	crowd = std::clamp( crowd, 0.0, 1.0 );
	auto* focusNode = Object::cast_to<Node3D>( wall->get_node_or_null( "FractureFocus" ) );
	const Vector3 focus = focusNode != nullptr ? focusNode->get_position() : Vector3();

	// The wall's thin axis, in its own frame and then in each shape's; and each shape's share of the chunks, by
	// the volume of its bounds.
	double total = 0.0;
	AABB whole;
	for ( size_t i = 0; i < sources.size(); ++i )
	{
		total += sources[i].box.get_volume();
		const AABB there = sources[i].at.xform( sources[i].box );
		whole = i == 0 ? there : whole.merge( there );
	}
	const int thin = ThinAxis( whole.size );
	int left = count;
	for ( size_t i = 0; i < sources.size(); ++i )
	{
		Source& source = sources[i];
		if ( thin >= 0 )
		{
			Vector3 axis;
			axis[thin] = 1.0f;
			const Vector3 there = source.at.basis.inverse().xform( axis ).normalized();
			for ( int k = 0; k < 3; ++k )
			{
				source.thin = std::fabs( there[k] ) > 0.999f ? k : source.thin;
			}
		}
		const int after = int( sources.size() - 1 - i );
		const int share = after == 0 ? left : std::max( 1, int( Math::round( count * double( source.box.get_volume() ) / total ) ) );
		source.count = std::max( 1, std::min( share, left - after ) );
		left -= source.count;
	}

	Ref<RandomNumberGenerator> random;
	random.instantiate();
	random->set_seed( uint64_t( seed ) );
	const Ref<Material> outside = OutsideOf( wall );
	const Ref<Material> inside = InsideOf( outside );
	for ( const Source& source : sources )
	{
		std::vector<Vector3> seeds = SeedsOf( source, **random, source.at.affine_inverse().xform( focus ), crowd );
		for ( Vector3& at : seeds )
		{
			at = source.at.xform( at );
		}
		std::vector<Plane> outer;
		for ( const Plane& plane : source.planes )
		{
			outer.push_back( source.at.xform( plane ) );
		}
		for ( size_t i = 0; i < seeds.size(); ++i )
		{
			CbBody* piece = ChunkOf( seeds, i, outer, outside, inside );
			if ( piece == nullptr )
			{
				continue;
			}
			piece->set_name( "Piece" + String::num_int64( int64_t( made.pieces.size() ) ) );
			piece->set( "rolling", 0.05 );
			for ( const char* setting : { "density", "friction", "bounce", "rolling", "drag" } )
			{
				if ( before != nullptr )
				{
					piece->set( setting, before->get( setting ) );
				}
			}
			made.pieces.push_back( piece );
		}
	}
	return made;
}

// --- The button ---------------------------------------------------------------------------------

CbEntity* CbFracturePlugin::SelectedWall()
{
	const TypedArray<Node> selected = EditorInterface::get_singleton()->get_selection()->get_selected_nodes();
	auto* wall = selected.size() == 1 ? Object::cast_to<CbEntity>( Object::cast_to<Node>( selected[0] ) ) : nullptr;
	return wall != nullptr && wall->get_breakable() ? wall : nullptr;
}

void CbFracturePlugin::_enter_tree()
{
	m_button = memnew( Button );
	m_button->set_text( "Fracture" );
	m_button->set_tooltip_text( "Cut the selected breakable CbEntity's shape into irregular chunks (its pieces), replacing the pieces it has" );
	m_button->connect( "pressed", callable_mp( this, &CbFracturePlugin::Ask ) );
	m_button->set_visible( false );
	add_control_to_container( CONTAINER_SPATIAL_EDITOR_MENU, m_button );

	m_dialog = memnew( ConfirmationDialog );
	m_dialog->set_title( "Fracture" );
	auto* grid = memnew( GridContainer );
	grid->set_columns( 2 );
	auto field = [&]( const char* name, double low, double high, double step, const char* tip ) {
		auto* label = memnew( Label );
		label->set_text( name );
		label->set_tooltip_text( tip );
		label->set_mouse_filter( Control::MOUSE_FILTER_PASS ); // (a label shows no tip otherwise)
		grid->add_child( label );
		auto* box = memnew( SpinBox );
		box->set_min( low );
		box->set_max( high );
		box->set_step( step );
		box->set_tooltip_text( tip );
		box->set_custom_minimum_size( Vector2( 120, 0 ) );
		grid->add_child( box );
		return box;
	};
	m_count = field( "Pieces", 2, 256, 1, "How many chunks" );
	m_seed = field( "Seed", 0, 99999, 1, "Another number, other chunks; the same, the same chunks" );
	m_crowd = field( "Crowd", 0, 1, 0.05, "The share of chunks crowded around a child Node3D named FractureFocus (else the centre): small there, big farther out" );
	m_dialog->add_child( grid );
	m_dialog->connect( "confirmed", callable_mp( this, &CbFracturePlugin::Cut ) );
	EditorInterface::get_singleton()->get_base_control()->add_child( m_dialog );
	EditorInterface::get_singleton()->get_selection()->connect( "selection_changed", callable_mp( this, &CbFracturePlugin::OnSelected ) );
}

void CbFracturePlugin::_exit_tree()
{
	EditorInterface::get_singleton()->get_selection()->disconnect( "selection_changed", callable_mp( this, &CbFracturePlugin::OnSelected ) );
	remove_control_from_container( CONTAINER_SPATIAL_EDITOR_MENU, m_button );
	m_button->queue_free();
	m_dialog->queue_free();
	m_button = nullptr;
	m_dialog = nullptr;
}

void CbFracturePlugin::OnSelected()
{
	m_button->set_visible( SelectedWall() != nullptr );
}

void CbFracturePlugin::Ask()
{
	CbEntity* wall = SelectedWall();
	if ( wall == nullptr )
	{
		return;
	}
	m_wall = wall->get_instance_id();
	// The settings it was cut with last (kept on the node), else as many as it has pieces.
	const Dictionary last = wall->get_meta( kSettings, Dictionary() );
	int pieces = 0;
	for ( int i = 0; i < wall->get_child_count(); ++i )
	{
		pieces += Object::cast_to<CbBody>( wall->get_child( i ) ) != nullptr ? 1 : 0;
	}
	m_count->set_value( last.get( "pieces", pieces >= 2 ? pieces : 16 ) );
	m_seed->set_value( last.get( "seed", 1 ) );
	m_crowd->set_value( last.get( "crowd", 0.0 ) );
	m_dialog->popup_centered();
}

void CbFracturePlugin::Cut()
{
	auto* wall = Object::cast_to<CbEntity>( ObjectDB::get_instance( m_wall ) );
	Node* scene = EditorInterface::get_singleton()->get_edited_scene_root();
	if ( wall == nullptr || scene == nullptr || ( wall != scene && scene->is_ancestor_of( wall ) == false ) )
	{
		return;
	}
	const Chunks made = CutIntoChunks( wall, int( m_count->get_value() ), int64_t( m_seed->get_value() ), m_crowd->get_value() );
	if ( made.error.is_empty() == false )
	{
		UtilityFunctions::push_error( "Fracture: ", made.error );
		return;
	}
	std::vector<Node*> old;
	for ( int i = 0; i < wall->get_child_count(); ++i )
	{
		if ( Object::cast_to<CbBody>( wall->get_child( i ) ) != nullptr )
		{
			old.push_back( wall->get_child( i ) );
		}
	}
	const Variant before = wall->has_meta( kSettings ) ? wall->get_meta( kSettings ) : Variant();
	Dictionary settings = before.get_type() == Variant::DICTIONARY ? Dictionary( before ).duplicate() : Dictionary();
	settings["pieces"] = int( m_count->get_value() );
	settings["seed"] = int64_t( m_seed->get_value() );
	settings["crowd"] = m_crowd->get_value();

	// (The scene owns what it saves: a node out of the tree has no owner, so each is given it again.)
	EditorUndoRedoManager* undo = get_undo_redo();
	undo->create_action( "Fracture " + String( wall->get_name() ) );
	for ( Node* piece : old )
	{
		undo->add_do_method( wall, "remove_child", piece );
		undo->add_undo_reference( piece );
	}
	for ( CbBody* piece : made.pieces )
	{
		undo->add_do_method( wall, "add_child", piece, true );
		undo->add_do_method( piece, "set_owner", scene );
		for ( int i = 0; i < piece->get_child_count(); ++i )
		{
			undo->add_do_method( piece->get_child( i ), "set_owner", scene );
		}
		undo->add_do_reference( piece );
		undo->add_undo_method( wall, "remove_child", piece );
	}
	for ( Node* piece : old )
	{
		undo->add_undo_method( wall, "add_child", piece );
		undo->add_undo_method( piece, "set_owner", scene );
		const TypedArray<Node> under = piece->find_children( "*", "", true, false );
		for ( int64_t i = 0; i < under.size(); ++i )
		{
			undo->add_undo_method( Object::cast_to<Node>( under[i] ), "set_owner", scene );
		}
	}
	undo->add_do_method( wall, "set_meta", kSettings, settings );
	undo->add_undo_method( wall, "set_meta", kSettings, before );
	undo->commit_action();
	UtilityFunctions::print( "Fracture: ", wall->get_name(), " cut into ", int64_t( made.pieces.size() ), " pieces" );
}

} // namespace cb::gd
