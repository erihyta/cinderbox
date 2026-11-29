#include "cinderbox_item_file.h"

#include "item_cook.h"
#include "sha256.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace cb::gd
{

namespace
{

std::string Utf8( const String& s )
{
	return std::string( s.utf8().get_data() );
}

String FromUtf8( const std::string& s )
{
	return String::utf8( s.c_str(), int64_t( s.size() ) );
}

// A file's bytes, or why not (past `most`: not read).
bool ReadFile( const String& path, uint64_t most, std::vector<uint8_t>& out, std::string& why )
{
	Ref<FileAccess> file = FileAccess::open( path, FileAccess::READ );
	if ( file.is_null() )
	{
		why = "cannot be read: " + Utf8( path );
		return false;
	}
	if ( file->get_length() > most )
	{
		why = "larger than " + std::to_string( most >> 20 ) + " MB";
		return false;
	}
	const PackedByteArray bytes = file->get_buffer( int64_t( file->get_length() ) );
	out.assign( bytes.ptr(), bytes.ptr() + bytes.size() );
	return true;
}

String WriteFile( const String& path, const uint8_t* data, size_t size )
{
	DirAccess::make_dir_recursive_absolute( path.get_base_dir() );
	Ref<FileAccess> file = FileAccess::open( path, FileAccess::WRITE );
	if ( file.is_null() )
	{
		return "cannot be written: " + path;
	}
	PackedByteArray bytes;
	bytes.resize( int64_t( size ) );
	std::copy( data, data + size, bytes.ptrw() );
	file->store_buffer( bytes );
	file->close();
	return "";
}

} // namespace

String CbItemFile::open( const String& path )
{
	m_item = cb::item::Item{};
	std::vector<uint8_t> bytes;
	std::string why;
	cb::item::Item read;
	if ( ReadFile( path, cb::item::kMaxItemBytes, bytes, why ) == false || cb::item::Read( bytes.data(), bytes.size(), read, why ) == false )
	{
		return FromUtf8( why );
	}
	m_item = std::move( read );
	return "";
}

String CbItemFile::get_mod() const
{
	return FromUtf8( m_item.mod );
}

int CbItemFile::get_chunk_count() const
{
	return int( m_item.chunks.size() );
}

const cb::item::Chunk* CbItemFile::Chunk( int index ) const
{
	return index >= 0 && size_t( index ) < m_item.chunks.size() ? &m_item.chunks[size_t( index )] : nullptr;
}

String CbItemFile::get_chunk_kind( int index ) const
{
	const cb::item::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? String( cb::item::ChunkKindName( chunk->kind ) ) : String();
}

String CbItemFile::get_chunk_name( int index ) const
{
	const cb::item::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? FromUtf8( chunk->name ) : String();
}

PackedByteArray CbItemFile::get_chunk_bytes( int index ) const
{
	PackedByteArray bytes;
	if ( const cb::item::Chunk* chunk = Chunk( index ) )
	{
		bytes.resize( int64_t( chunk->bytes.size() ) );
		std::copy( chunk->bytes.begin(), chunk->bytes.end(), bytes.ptrw() );
	}
	return bytes;
}

String CbItemFile::get_chunk_sha256( int index ) const
{
	const cb::item::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? String( Sha256Hex( chunk->bytes.data(), chunk->bytes.size() ).c_str() ) : String();
}

int CbItemFile::find_chunk( const String& kind, const String& name ) const
{
	const std::string k = Utf8( kind ), n = Utf8( name );
	for ( size_t i = 0; i < m_item.chunks.size(); ++i )
	{
		if ( k == cb::item::ChunkKindName( m_item.chunks[i].kind ) && n == m_item.chunks[i].name )
		{
			return int( i );
		}
	}
	return -1;
}

String CbItemFile::write_chunk( int index, const String& path ) const
{
	const cb::item::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? WriteFile( path, chunk->bytes.data(), chunk->bytes.size() ) : String( "no such chunk" );
}

String CbItemFile::describe() const
{
	return FromUtf8( cb::item::Describe( m_item ) );
}

String CbItemFile::cook( const String& project, const String& mod, const String& pack, const String& out )
{
	const String folder = project.begins_with( "res://" ) || project.begins_with( "user://" ) ? ProjectSettings::get_singleton()->globalize_path( project ) : project;
	cb::item::Item item;
	std::string why;
	if ( cb::item::CookFolder( Utf8( folder ), Utf8( mod ), item, why ) == false )
	{
		return FromUtf8( why );
	}
	if ( pack.is_empty() == false )
	{
		std::vector<uint8_t> bytes;
		if ( ReadFile( pack, cb::item::kMaxChunkBytes, bytes, why ) == false )
		{
			return "the pack " + FromUtf8( why );
		}
		cb::item::AddPack( item, std::move( bytes ) );
	}
	std::vector<uint8_t> bytes;
	if ( cb::item::Cook( item, bytes, why ) == false )
	{
		return FromUtf8( why );
	}
	return WriteFile( out, bytes.data(), bytes.size() );
}

void CbItemFile::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "open", "path" ), &CbItemFile::open );
	ClassDB::bind_method( D_METHOD( "get_mod" ), &CbItemFile::get_mod );
	ClassDB::bind_method( D_METHOD( "get_chunk_count" ), &CbItemFile::get_chunk_count );
	ClassDB::bind_method( D_METHOD( "get_chunk_kind", "index" ), &CbItemFile::get_chunk_kind );
	ClassDB::bind_method( D_METHOD( "get_chunk_name", "index" ), &CbItemFile::get_chunk_name );
	ClassDB::bind_method( D_METHOD( "get_chunk_bytes", "index" ), &CbItemFile::get_chunk_bytes );
	ClassDB::bind_method( D_METHOD( "get_chunk_sha256", "index" ), &CbItemFile::get_chunk_sha256 );
	ClassDB::bind_method( D_METHOD( "find_chunk", "kind", "name" ), &CbItemFile::find_chunk );
	ClassDB::bind_method( D_METHOD( "write_chunk", "index", "path" ), &CbItemFile::write_chunk );
	ClassDB::bind_method( D_METHOD( "describe" ), &CbItemFile::describe );
	ClassDB::bind_static_method( "CbItemFile", D_METHOD( "cook", "project", "mod", "pack", "out" ), &CbItemFile::cook );
}

} // namespace cb::gd
