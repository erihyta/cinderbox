#include "project_files.h"

#include "project_layout.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_state.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace cb::gd
{

String BakedFile( const String& path )
{
	return String( "res://" ) + project::kBakedFolder + String( "/" ) + path;
}

bool WriteBaked( const String& path, const PackedByteArray& bytes )
{
	if ( FileAccess::file_exists( path ) && FileAccess::get_file_as_bytes( path ) == bytes )
	{
		return false;
	}
	DirAccess::make_dir_recursive_absolute( path.get_base_dir() );
	Ref<FileAccess> file = FileAccess::open( path, FileAccess::WRITE );
	if ( file.is_null() )
	{
		UtilityFunctions::push_error( "The bake cannot write ", path );
		return false;
	}
	file->store_buffer( bytes );
	return true;
}

bool IsModScene( const String& path )
{
	return path.begins_with( String( "res://" ) + project::kScenesFolder + String( "/" ) ) ||
		   path.begins_with( String( "res://" ) + project::kRestylesFolder + String( "/" ) );
}

String SceneRootType( const String& path )
{
	// The root is the first node in the file.
	const String text = FileAccess::get_file_as_string( path );
	const int64_t at = text.find( "[node " );
	const String line = at >= 0 ? text.substr( at, text.find( "]", at ) - at ) : String();
	if ( line.contains( " type=\"" ) )
	{
		return line.get_slice( " type=\"", 1 ).get_slice( "\"", 0 );
	}
	// (An inherited scene's is its base's; a binary one says it loaded.)
	Ref<PackedScene> scene = ResourceLoader::get_singleton()->load( path, "PackedScene" );
	while ( scene.is_valid() && scene->get_state()->get_node_count() > 0 )
	{
		const String type = scene->get_state()->get_node_type( 0 );
		if ( type.is_empty() == false )
		{
			return type;
		}
		scene = scene->get_state()->get_node_instance( 0 );
	}
	return String();
}

namespace
{
void ScenesUnder( const String& dir, const String& type, PackedStringArray& out )
{
	if ( DirAccess::dir_exists_absolute( dir ) == false )
	{
		return;
	}
	for ( const String& sub : DirAccess::get_directories_at( dir ) )
	{
		if ( sub.begins_with( "." ) == false )
		{
			ScenesUnder( dir.path_join( sub ), type, out );
		}
	}
	for ( const String& file : DirAccess::get_files_at( dir ) )
	{
		const String path = dir.path_join( file );
		if ( file.ends_with( ".tscn" ) && ( type.is_empty() || SceneRootType( path ) == type ) )
		{
			out.push_back( path );
		}
	}
}
} // namespace

PackedStringArray ProjectScenes( const String& type )
{
	PackedStringArray out;
	ScenesUnder( String( "res://" ) + project::kScenesFolder, type, out );
	ScenesUnder( String( "res://" ) + project::kRestylesFolder, type, out );
	out.sort();
	return out;
}

} // namespace cb::gd
