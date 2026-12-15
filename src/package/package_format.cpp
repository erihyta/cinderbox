#include "package_format.h"
#include "bytes.h"
#include "ozz_check.h"
#include "sha256.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>

namespace cb::package
{

namespace
{

// --- Names ----------------------------------------------------------------------------------------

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
		case ChunkKind::Map:
			return s.rfind( "maps/", 0 ) == 0 && s.find( '/', 5 ) == std::string::npos && RelativePath( s, ".cbmap" );
		case ChunkKind::Pack:
			return s == "pack.zip"; // (one a package)
		default:
			return AllOf( s, "_./:-", kMaxChunkName ) && s.find( ".." ) == std::string::npos;
	}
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
			sound.dataOffset = uint32_t( b.at() );
			sound.dataBytes = size;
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
	// ozz's own archive, a skeleton or a clip, checked whole before ozz's reader may read it (the
	// server's and the game's: anim_set.cpp, which checks it again).
	return anim::CheckOzz( bytes.data(), bytes.size(), why ) != anim::OzzKind::None;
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
	else if ( const Sound* sound = std::get_if<Sound>( &chunk.read ) )
	{
		b.soundMilliseconds += sound->milliseconds;
	}
	else if ( const Scene* scene = std::get_if<Scene>( &chunk.read ) )
	{
		b.parts += uint32_t( scene->nodes.size() ); // (a scene's nodes count as parts)
	}
	else if ( const Texture* texture = std::get_if<Texture>( &chunk.read ) )
	{
		b.textureBytes += uint32_t( texture->pixels.size() );
	}
}

// What a chunk is, read (its kind's checks), into chunk.read. `room`: what the package's scenes and
// textures may still unpack to.
bool ReadChunk( Chunk& chunk, std::string& why, uint64_t& room )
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
		case ChunkKind::Material:
		case ChunkKind::Look:
		case ChunkKind::Pack:
		case ChunkKind::Hud:
			why = "made for an older game (publish it again)";
			return false;
		case ChunkKind::Scene:
		{
			Scene scene;
			if ( ReadScene( chunk.bytes, scene, room, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( scene );
			return true;
		}
		case ChunkKind::Texture:
		{
			Texture texture;
			if ( ReadTexture( chunk.bytes, texture, room, why ) == false )
			{
				return false;
			}
			chunk.read = std::move( texture );
			return true;
		}
		case ChunkKind::Map:
		{
			Map map;
			Bytes b( chunk.bytes.data(), chunk.bytes.size() );
			if ( ReadPacked( b, 0, room, map.bytes, why ) == false )
			{
				return false;
			}
			if ( map.bytes.size() < 12 || map.bytes.size() > kMaxMapBytes || std::memcmp( map.bytes.data(), "CBMP", 4 ) != 0 )
			{
				why = "not a baked map, or one larger than " + std::to_string( kMaxMapBytes >> 20 ) + " MB";
				return false;
			}
			chunk.read = std::move( map );
			return true;
		}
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
		case ChunkKind::Hud:
			return "hud";
		case ChunkKind::Scene:
			return "scene";
		case ChunkKind::Texture:
			return "texture";
		case ChunkKind::Map:
			return "map";
	}
	return "?";
}

bool Read( const uint8_t* data, size_t size, Package& out, std::string& why )
{
	out = Package{};
	why.clear();
	auto fail = [&]( const std::string& reason ) {
		why = reason;
		out = Package{};
		return false;
	};
	if ( data == nullptr || size < 12 )
	{
		return fail( "not a package (too short)" );
	}
	if ( size > kMaxPackageBytes )
	{
		return fail( "a package larger than " + std::to_string( kMaxPackageBytes >> 20 ) + " MB" );
	}
	Bytes file( data, size );
	char magic[4];
	file.Take( magic, 4 );
	const uint32_t version = file.U32();
	const uint32_t manifestSize = file.U32();
	if ( std::memcmp( magic, "CBPK", 4 ) != 0 )
	{
		return fail( "not a package (no CBPK)" );
	}
	if ( version != kFormatVersion )
	{
		return fail( "a package of format " + std::to_string( version ) + " (this game reads " + std::to_string( kFormatVersion ) + ")" );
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
		if ( kind < uint8_t( ChunkKind::SimCfg ) || kind > uint8_t( ChunkKind::Map ) )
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
	uint64_t room = kMaxPackageUnpackedBytes;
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
		if ( EngineVersionOf( chunk ) > out.engineVersion )
		{
			return fail( e.name + ": for a newer game than the package says it is for (" + std::to_string( out.engineVersion ) + ")" );
		}
		std::string reason;
		if ( ReadChunk( chunk, reason, room ) == false )
		{
			return fail( e.name + " (" + ChunkKindName( e.kind ) + "): " + reason );
		}
		out.chunks.push_back( std::move( chunk ) );
	}

	// What a scene's values name: pictures, meshes, and the scenes its resources hold (which hold none).
	for ( const Chunk& chunk : out.chunks )
	{
		const Scene* scene = std::get_if<Scene>( &chunk.read );
		for ( size_t i = 0; scene != nullptr && i < scene->chunks.size(); ++i )
		{
			const auto* named = scene->chunks[i] < out.chunks.size() ? &out.chunks[scene->chunks[i]].read : nullptr;
			const Scene* part = named != nullptr ? std::get_if<Scene>( named ) : nullptr;
			if ( named == nullptr || ( std::holds_alternative<Texture>( *named ) == false && std::holds_alternative<Mesh>( *named ) == false &&
									   ( part == nullptr || part->use != SceneUse::Part || scene->use == SceneUse::Part ) ) )
			{
				return fail( chunk.name + ": a picture, a mesh or a part that is no such chunk (" + std::to_string( scene->chunks[i] ) + ")" );
			}
		}
	}

	// What it uses: as its manifest says, and within the package's caps.
	const Budgets used = BudgetsOf( out );
	if ( used.vertices > kMaxPackageVertices )
	{
		return fail( std::to_string( used.vertices ) + " vertices (a package has at most " + std::to_string( kMaxPackageVertices ) + ")" );
	}
	if ( !( used == said ) )
	{
		return fail( "its manifest's budgets are not what its chunks hold" );
	}
	out.budgets = said;
	return true;
}

Budgets BudgetsOf( const Package& item )
{
	Budgets b;
	uint64_t room = kMaxPackageUnpackedBytes;
	for ( const Chunk& chunk : item.chunks )
	{
		if ( std::holds_alternative<std::monostate>( chunk.read ) &&
			 ( chunk.kind == ChunkKind::Mesh || chunk.kind == ChunkKind::Sound || chunk.kind == ChunkKind::Scene ||
			   chunk.kind == ChunkKind::Texture ) )
		{
			// (A chunk given as bytes only, the writer's: read for what it uses; one that is not right
			// uses nothing, and the reader refuses it anyway.)
			Chunk copy;
			copy.kind = chunk.kind;
			copy.bytes = chunk.bytes;
			std::string ignored;
			if ( ReadChunk( copy, ignored, room ) )
			{
				Count( copy, b );
			}
			continue;
		}
		Count( chunk, b );
	}
	return b;
}

const Map* MapOf( const Package& item, const std::string& name )
{
	for ( const Chunk& chunk : item.chunks )
	{
		if ( chunk.kind == ChunkKind::Map && chunk.name == "maps/" + name + ".cbmap" )
		{
			return std::get_if<Map>( &chunk.read );
		}
	}
	return nullptr;
}

std::vector<std::string> MapNames( const Package& item )
{
	std::vector<std::string> out;
	for ( const Chunk& chunk : item.chunks )
	{
		if ( chunk.kind == ChunkKind::Map )
		{
			out.push_back( chunk.name.substr( 5, chunk.name.size() - 5 - 6 ) ); // (maps/NAME.cbmap)
		}
	}
	return out;
}

uint32_t EngineVersionOf( const Chunk& chunk )
{
	const uint8_t first = chunk.bytes.empty() ? 0 : chunk.bytes[0]; // (a texture's format, a scene's use)
	if ( ( chunk.kind == ChunkKind::Texture && first >= uint8_t( TextureFormat::Heights ) ) ||
		 ( chunk.kind == ChunkKind::Scene && first == uint8_t( SceneUse::Part ) ) )
	{
		return kEngineVersionOfTerrain;
	}
	return chunk.kind == ChunkKind::Map ? kEngineVersionOfMaps : 0;
}

std::vector<uint8_t> EncodeMap( const std::vector<uint8_t>& map )
{
	Out o;
	WritePacked( o, map );
	return std::move( o.bytes );
}

std::vector<uint8_t> Write( const Package& item )
{
	uint32_t version = item.engineVersion;
	for ( const Chunk& chunk : item.chunks )
	{
		version = std::max( version, EngineVersionOf( chunk ) );
	}
	Out manifest;
	manifest.U32( version );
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
	file.Raw( "CBPK", 4 );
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

std::string Describe( const Package& item )
{
	std::ostringstream s;
	s << "mod " << item.mod << ", cooked for " << item.engineVersion << ": " << item.chunks.size() << " chunks; " << item.budgets.triangles
	  << " triangles, " << item.budgets.vertices << " vertices, " << item.budgets.parts << " parts, " << item.budgets.textureBytes << " bytes of textures, " << item.budgets.soundMilliseconds
	  << " ms of sound\n";
	for ( size_t i = 0; i < item.chunks.size(); ++i )
	{
		const Chunk& c = item.chunks[i];
		s << "  " << i << "  " << ChunkKindName( c.kind ) << "  " << c.name << "  " << c.bytes.size() << " bytes";
		if ( const Mesh* mesh = std::get_if<Mesh>( &c.read ) )
		{
			s << ", " << mesh->surfaces.size() << " surfaces";
		}
		else if ( const Sound* sound = std::get_if<Sound>( &c.read ) )
		{
			s << ", " << sound->channels << " ch " << sound->rate << " Hz " << sound->bitsPerSample << " bits, " << sound->milliseconds << " ms";
		}
		else if ( const Scene* scene = std::get_if<Scene>( &c.read ) )
		{
			s << ", " << scene->nodes.size() << " nodes, " << scene->resources.size() << " resources";
		}
		else if ( const Texture* texture = std::get_if<Texture>( &c.read ) )
		{
			static const char* const kFormats[] = { "?", "RGBA8", "R8", "RG8", "BC1", "BC3", "BC4", "BC5", "BC6H", "BC6HU", "BC7", "R32F", "R16F", "heights", "bits" };
			s << ", " << texture->width << " x " << texture->height << " " << kFormats[size_t( texture->format )]
			  << ( texture->mipmaps ? " with mipmaps" : "" );
		}
		else if ( const Map* map = std::get_if<Map>( &c.read ) )
		{
			s << ", " << map->bytes.size() << " unpacked";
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

} // namespace cb::package
