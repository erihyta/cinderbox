#include "level_surface.h"

#include "physics_arena.h"

#include "box3d/box3d.h"

#include <algorithm>
#include <cstring>
#include <new>

namespace cb
{

namespace
{

constexpr size_t kAlign = 64;

// Building takes many times what is kept (trees, work lists): in memory of its own, gone after. Address
// space alone: what is used of it is what the surface needs.
constexpr size_t kWorkBytes = size_t( 2 ) << 30;

// A surface's bytes out of the memory it was built in (Box3D keeps it as one block, its parts named by
// how far into it they are).
template <typename Data>
std::shared_ptr<const LevelSurface> Keep( ShapeKind kind, const Data* data )
{
	if ( data == nullptr || data->byteCount <= 0 )
	{
		return nullptr;
	}
	auto out = std::make_shared<LevelSurface>();
	out->kind = kind;
	out->hash = data->hash;
	out->byteCount = size_t( data->byteCount );
	out->bytes.reset( static_cast<uint8_t*>( ::operator new( out->byteCount, std::align_val_t( kAlign ) ) ) );
	std::memcpy( out->bytes.get(), data, out->byteCount );
	return out;
}

std::shared_ptr<const LevelSurface> Build( const LevelMesh& mesh )
{
	PhysicsArena work( kWorkBytes );
	PhysicsArena::Scope scope( work );
	b3MeshDef def = {};
	def.vertices = const_cast<b3Vec3*>( mesh.vertices.data() );
	def.indices = reinterpret_cast<int32_t*>( const_cast<uint32_t*>( mesh.indices.data() ) );
	def.vertexCount = int( mesh.vertices.size() );
	def.triangleCount = int( mesh.indices.size() / 3 );
	def.identifyEdges = true;
	return Keep( ShapeKind::Mesh, b3CreateMesh( &def, nullptr, 0 ) );
}

std::shared_ptr<const LevelSurface> Build( const LevelHeightField& field )
{
	PhysicsArena work( kWorkBytes );
	PhysicsArena::Scope scope( work );
	std::vector<uint8_t> materials( size_t( field.countX - 1 ) * ( field.countZ - 1 ), 0 );
	for ( size_t cell = 0; cell < field.holes.size() && cell < materials.size(); ++cell )
	{
		materials[cell] = field.holes[cell] != 0 ? uint8_t( B3_HEIGHT_FIELD_HOLE ) : uint8_t( 0 );
	}
	float lowest = field.heights.empty() ? 0.0f : field.heights[0], highest = lowest;
	for ( float height : field.heights )
	{
		lowest = std::min( lowest, height );
		highest = std::max( highest, height );
	}
	b3HeightFieldDef def = {};
	def.heights = const_cast<float*>( field.heights.data() );
	def.materialIndices = materials.data();
	def.scale = field.scale;
	def.countX = int( field.countX );
	def.countZ = int( field.countZ );
	def.globalMinimumHeight = lowest;
	def.globalMaximumHeight = highest > lowest ? highest : lowest + 1.0f;
	return Keep( ShapeKind::HeightField, b3CreateHeightField( &def ) );
}

template <typename T>
std::shared_ptr<const LevelSurface> Once( const LevelPart<T>& part )
{
	const auto& held = part.Held();
	std::call_once( held.once, [&] { held.surface = Build( held.value ); } );
	return held.surface;
}

} // namespace

void LevelSurface::Freed::operator()( uint8_t* p ) const
{
	::operator delete( p, std::align_val_t( kAlign ) );
}

std::shared_ptr<const LevelSurface> SurfaceOf( const LevelPart<LevelMesh>& mesh )
{
	return Once( mesh );
}

std::shared_ptr<const LevelSurface> SurfaceOf( const LevelPart<LevelHeightField>& field )
{
	return Once( field );
}

} // namespace cb
