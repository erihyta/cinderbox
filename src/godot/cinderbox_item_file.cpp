#include "cinderbox_item_file.h"

#include <algorithm>

#include "item_cook.h"
#include "anim_set.h"
#include "look_cook.h"
#include "pose.h"
#include "sha256.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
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

void CbItemFile::add_looks( const PackedStringArray& skip ) const
{
	cooked_looks::Add( std::make_shared<const cb::item::Item>( m_item ), skip );
}

Dictionary CbItemFile::cook( const String& project, const String& mod, const String& pack, const String& out )
{
	Dictionary result;
	PackedStringArray leftOut;
	result["left_out"] = leftOut;
	result["looks"] = 0;
	const bool running = project == String( "res://" );
	const String folder = project.begins_with( "res://" ) || project.begins_with( "user://" ) ? ProjectSettings::get_singleton()->globalize_path( project ) : project;
	cb::item::Item item;
	std::string why;
	if ( cb::item::CookFolder( Utf8( folder ), Utf8( mod ), item, why ) == false )
	{
		result["error"] = FromUtf8( why );
		return result;
	}
	// Its item kinds' looks (M300): each scene an items/<kind>.cfg names, loaded (the modder's own
	// project: it is theirs) and cooked; kept to be compared with what was cooked.
	std::vector<std::pair<String, Node*>> scenes;
	struct Character
	{
		String path;
		Node* root;
		std::shared_ptr<const anim::AnimSet> set;
		std::shared_ptr<CharacterLook> nodes; // what its nodes make: the cooked look is compared with it
	};
	std::vector<Character> characters;
	if ( running )
	{
		LookCooker cooker( item );
		const size_t files = item.chunks.size();
		for ( size_t i = 0; i < files; ++i )
		{
			const cb::item::Chunk& chunk = item.chunks[i];
			if ( chunk.kind != cb::item::ChunkKind::SimCfg || chunk.name.rfind( "items/", 0 ) != 0 )
			{
				continue;
			}
			for ( const String& line : FromUtf8( std::string( chunk.bytes.begin(), chunk.bytes.end() ) ).split( "\n" ) )
			{
				const String path = line.begins_with( "scene " ) ? line.substr( 6 ).strip_edges() : String();
				if ( path.is_empty() || std::any_of( scenes.begin(), scenes.end(), [&]( const auto& s ) { return s.first == path; } ) )
				{
					continue;
				}
				Ref<PackedScene> scene = ResourceLoader::get_singleton()->load( path, "PackedScene" );
				Node* root = scene.is_valid() ? scene->instantiate() : nullptr;
				if ( root == nullptr )
				{
					leftOut.push_back( path + String( ": its scene cannot be loaded" ) );
					continue;
				}
				cooker.Cook( root, Utf8( path ), leftOut );
				scenes.emplace_back( path, root );
			}
		}
		// Its characters' looks (M301): each characters/<name>/ the project baked (anim.cfg), its
		// character.tscn and ragdoll.tscn, each with the animation set the item carries for it.
		for ( size_t i = 0; i < files; ++i )
		{
			const cb::item::Chunk& chunk = item.chunks[i];
			const std::string& file = chunk.name;
			if ( chunk.kind != cb::item::ChunkKind::SimCfg || file.rfind( "characters/", 0 ) != 0 || file.size() < 20 ||
				 file.compare( file.size() - 9, 9, "/anim.cfg" ) != 0 )
			{
				continue;
			}
			const std::string name = file.substr( 11, file.size() - 20 );
			std::string error;
			std::shared_ptr<const anim::AnimSet> set = AnimSetOfItem( item, name, error );
			for ( const char* sceneFile : { "character.tscn", "ragdoll.tscn" } )
			{
				const String path = String( "res://characters/" ) + FromUtf8( name ) + String( "/" ) + String( sceneFile );
				if ( ResourceLoader::get_singleton()->exists( path ) == false )
				{
					continue;
				}
				Ref<PackedScene> scene = set != nullptr ? Ref<PackedScene>( ResourceLoader::get_singleton()->load( path, "PackedScene" ) ) : Ref<PackedScene>();
				Node* root = scene.is_valid() ? scene->instantiate() : nullptr;
				std::shared_ptr<CharacterLook> nodes = root != nullptr ? CharacterLook::FromSceneNodes( root, *set ) : nullptr;
				if ( nodes == nullptr )
				{
					leftOut.push_back( path + String( ": its scene cannot be loaded, or its animations (" ) + FromUtf8( error ) + String( ")" ) );
					if ( root != nullptr )
					{
						memdelete( root );
					}
					continue;
				}
				cooker.CookCharacter( root, Utf8( path ), *nodes, leftOut );
				characters.push_back( { path, root, set, nodes } );
			}
		}
	}
	auto freeScenes = [&]() {
		for ( auto& [path, root] : scenes )
		{
			memdelete( root );
		}
		scenes.clear();
		for ( Character& c : characters )
		{
			memdelete( c.root );
		}
		characters.clear();
	};
	if ( pack.is_empty() == false )
	{
		std::vector<uint8_t> bytes;
		if ( ReadFile( pack, cb::item::kMaxChunkBytes, bytes, why ) == false )
		{
			freeScenes();
			result["error"] = "the pack " + FromUtf8( why );
			return result;
		}
		cb::item::AddPack( item, std::move( bytes ) );
	}
	std::vector<uint8_t> bytes;
	cb::item::Item read;
	if ( cb::item::Cook( item, bytes, why, &read ) == false )
	{
		freeScenes();
		result["error"] = FromUtf8( why );
		return result;
	}
	// Each look as the game will draw it, against its scene.
	PackedStringArray differences;
	CookedResources resources;
	for ( auto& [path, root] : scenes )
	{
		for ( size_t i = 0; i < read.chunks.size(); ++i )
		{
			const cb::item::Look* look = std::get_if<cb::item::Look>( &read.chunks[i].read );
			if ( look == nullptr || FromUtf8( read.chunks[i].name ) != path )
			{
				continue;
			}
			if ( std::shared_ptr<ItemLook> drawn = ItemLook::FromCooked( read, i, resources ) )
			{
				for ( const String& line : CompareLook( root, *drawn, look->complete ) )
				{
					differences.push_back( path + String( ": " ) + line );
				}
			}
		}
	}
	for ( Character& c : characters )
	{
		for ( size_t i = 0; i < read.chunks.size(); ++i )
		{
			const cb::item::Look* look = std::get_if<cb::item::Look>( &read.chunks[i].read );
			if ( look == nullptr || FromUtf8( read.chunks[i].name ) != c.path || look->complete == false )
			{
				continue; // (one not complete is drawn from its nodes in the game: M302 compares it)
			}
			std::shared_ptr<CharacterLook> drawn = CharacterLook::FromCooked( read, i, resources, *c.set );
			for ( const String& line : drawn != nullptr ? CharacterLook::Compare( *c.nodes, *drawn ) : PackedStringArray( { "it cannot be drawn" } ) )
			{
				differences.push_back( c.path + String( ": " ) + line );
			}
		}
	}
	result["looks"] = int64_t( scenes.size() + characters.size() );
	freeScenes();
	result["left_out"] = leftOut;
	if ( differences.is_empty() == false )
	{
		result["error"] = String( "a cooked look is not its scene: " ) + String( "; " ).join( differences );
		return result;
	}
	result["error"] = WriteFile( out, bytes.data(), bytes.size() );
	return result;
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
	ClassDB::bind_method( D_METHOD( "add_looks", "skip" ), &CbItemFile::add_looks );
	ClassDB::bind_static_method( "CbItemFile", D_METHOD( "cook", "project", "mod", "pack", "out" ), &CbItemFile::cook );
}

} // namespace cb::gd
