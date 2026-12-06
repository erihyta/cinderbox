#include "cinderbox_package_file.h"

#include <algorithm>

#include "package_cook.h"
#include "anim_set.h"

#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/config_file.hpp>
#include <godot_cpp/classes/dir_access.hpp>

#include <cmath>
#include <functional>
#include "cinderbox_drawn_item.h"
#include "cinderbox_person.h"
#include "cue_rules.h"
#include "hud_cook.h"
#include "look_cook.h"

#include <godot_cpp/variant/utility_functions.hpp>

#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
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

String CbPackageFile::open( const String& path )
{
	m_item = cb::package::Package{};
	std::vector<uint8_t> bytes;
	std::string why;
	cb::package::Package read;
	if ( ReadFile( path, cb::package::kMaxPackageBytes, bytes, why ) == false || cb::package::Read( bytes.data(), bytes.size(), read, why ) == false )
	{
		return FromUtf8( why );
	}
	m_item = std::move( read );
	return "";
}

String CbPackageFile::get_mod() const
{
	return FromUtf8( m_item.mod );
}

int CbPackageFile::get_chunk_count() const
{
	return int( m_item.chunks.size() );
}

const cb::package::Chunk* CbPackageFile::Chunk( int index ) const
{
	return index >= 0 && size_t( index ) < m_item.chunks.size() ? &m_item.chunks[size_t( index )] : nullptr;
}

String CbPackageFile::get_chunk_kind( int index ) const
{
	const cb::package::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? String( cb::package::ChunkKindName( chunk->kind ) ) : String();
}

String CbPackageFile::get_chunk_name( int index ) const
{
	const cb::package::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? FromUtf8( chunk->name ) : String();
}

PackedByteArray CbPackageFile::get_chunk_bytes( int index ) const
{
	PackedByteArray bytes;
	if ( const cb::package::Chunk* chunk = Chunk( index ) )
	{
		bytes.resize( int64_t( chunk->bytes.size() ) );
		std::copy( chunk->bytes.begin(), chunk->bytes.end(), bytes.ptrw() );
	}
	return bytes;
}

String CbPackageFile::get_chunk_sha256( int index ) const
{
	const cb::package::Chunk* chunk = Chunk( index );
	return chunk != nullptr ? String( Sha256Hex( chunk->bytes.data(), chunk->bytes.size() ).c_str() ) : String();
}

int CbPackageFile::find_chunk( const String& kind, const String& name ) const
{
	const std::string k = Utf8( kind ), n = Utf8( name );
	for ( size_t i = 0; i < m_item.chunks.size(); ++i )
	{
		if ( k == cb::package::ChunkKindName( m_item.chunks[i].kind ) && n == m_item.chunks[i].name )
		{
			return int( i );
		}
	}
	return -1;
}

String CbPackageFile::describe() const
{
	return FromUtf8( cb::package::Describe( m_item ) );
}

PackedStringArray CbPackageFile::check_drawn_look( Node* root, const Array& steps )
{
	PackedStringArray out;
	auto* spatial = Object::cast_to<Node3D>( root );
	if ( spatial == nullptr || root->is_inside_tree() == false )
	{
		out.push_back( "a Node3D in the tree, please" );
		return out;
	}
	cb::package::Package cooked;
	cooked.mod = "check";
	LookCooker cooker( cooked );
	PackedStringArray leftOut;
	cooker.Cook( root, "res://check.tscn", leftOut );
	for ( const String& line : leftOut )
	{
		out.push_back( String( "left out: " ) + line );
	}
	std::vector<uint8_t> bytes;
	auto read = std::make_shared<cb::package::Package>();
	std::string why;
	if ( cb::package::Cook( cooked, bytes, why, read.get() ) == false )
	{
		out.push_back( FromUtf8( why ) );
		return out;
	}
	auto resources = std::make_shared<CookedResources>();
	const size_t chunk = read->chunks.size() - 1;
	std::shared_ptr<ItemLook> look = ItemLook::FromCooked( read, chunk, resources );
	Node* built = BuildScene( *read, chunk, *resources );
	if ( look == nullptr || built == nullptr )
	{
		out.push_back( "not drawn or not built" );
		return out;
	}
	root->get_parent()->add_child( built );
	DrawnItem drawn( look, spatial->get_world_3d()->get_scenario() );
	drawn.Place( Transform3D() );
	drawn.SetVisible( true );
	std::vector<AnimationPlayer*> players;
	for ( int64_t k = 0; k < steps.size(); ++k )
	{
		const Dictionary step = steps[k];
		const String which = String( "step " ) + String::num_int64( k ) + String( ": " );
		if ( step.has( "play" ) )
		{
			const Array a = step["play"];
			auto* player = Object::cast_to<AnimationPlayer>( built->get_node_or_null( NodePath( String( a[0] ) ) ) );
			if ( drawn.Play( a[0], a[1] ) == false || player == nullptr )
			{
				out.push_back( which + String( "it does not play" ) );
				continue;
			}
			player->play( StringName( String( a[1] ) ) );
			player->advance( 0 );
			players.push_back( player );
		}
		else if ( step.has( "advance" ) )
		{
			drawn.Advance( double( step["advance"] ) );
			for ( AnimationPlayer* player : players )
			{
				player->advance( double( step["advance"] ) );
			}
		}
		else if ( step.has( "set" ) )
		{
			const Array a = step["set"];
			Node* node = String( a[0] ) == String( "." ) ? built : built->get_node_or_null( NodePath( String( a[0] ) ) );
			if ( drawn.SetPart( a[0], a[1], a[2] ) == false || node == nullptr )
			{
				out.push_back( which + String( "it is not set" ) );
				continue;
			}
			node->set_indexed( NodePath( String( a[1] ) ).get_as_property_path(), a[2] );
		}
		else if ( step.has( "call" ) )
		{
			const Array a = step["call"];
			Node* node = built->get_node_or_null( NodePath( String( a[0] ) ) );
			if ( drawn.CallPart( a[0], a[1] ) == false || node == nullptr )
			{
				out.push_back( which + String( "it is not called" ) );
				continue;
			}
			node->call( StringName( String( a[1] ) ) );
		}
		// Every part, drawn against built.
		for ( const ItemLook::TreePart& part : look->Tree() )
		{
			Node* node = part.path == String( "." ) ? built : built->get_node_or_null( NodePath( part.path ) );
			const Dictionary probe = drawn.Probe( part.path );
			auto* place = Object::cast_to<Node3D>( node );
			const String at = which + part.path + String( ": " );
			if ( place == nullptr || probe.is_empty() )
			{
				continue;
			}
			if ( bool( probe["visible"] ) != place->is_visible() )
			{
				out.push_back( at + String( "shown" ) );
			}
			if ( part.path != String( "." ) && Transform3D( probe["transform"] ).is_equal_approx( place->get_transform() ) == false )
			{
				out.push_back( at + String( "its place" ) );
			}
			for ( const char* property : { "emitting", "light_energy", "light_color" } )
			{
				if ( probe.has( property ) && probe[property] != node->get( property ) )
				{
					const Variant a = probe[property], b = node->get( property );
					const bool near = a.get_type() == Variant::FLOAT && Math::is_equal_approx( double( a ), double( b ) );
					if ( near == false )
					{
						out.push_back( at + String( property ) + String( " " ) + String( a ) + String( ", built " ) + String( b ) );
					}
				}
			}
			if ( auto* mesh = Object::cast_to<MeshInstance3D>( node ); mesh != nullptr && probe.has( "materials" ) )
			{
				const Array materials = probe["materials"];
				for ( int32_t s = 0; s < int32_t( materials.size() ); ++s )
				{
					Ref<Material> want = mesh->get_surface_override_material( s );
					want = want.is_valid() ? want : mesh->get_mesh()->surface_get_material( s );
					Ref<Material> have = materials[s];
					if ( want.is_valid() && have.is_valid() && want->get( "emission_energy_multiplier" ) != have->get( "emission_energy_multiplier" ) )
					{
						out.push_back( at + String( "its material" ) );
					}
				}
			}
		}
	}
	built->queue_free();
	return out;
}

Node* CbPackageFile::drawn_item( Node* root )
{
	// (What the previews draw: the scene cooked in memory, drawn as the game draws it.)
	String why;
	Node* drawn = root != nullptr ? cooked_looks::DrawnFromScene( root, why ) : nullptr;
	if ( drawn == nullptr )
	{
		UtilityFunctions::push_warning( "drawn_item: ", why );
	}
	return drawn;
}

Dictionary CbPackageFile::cook_hud( Node* root )
{
	Dictionary out;
	cb::package::Package cooked;
	cooked.mod = "check";
	// (Its sheets: a rules control names one.)
	std::function<void( Node* )> sheets = [&]( Node* n ) {
		if ( auto* rules = Object::cast_to<CbRules>( n ) )
		{
			cb::package::Chunk chunk;
			chunk.kind = cb::package::ChunkKind::Sheet;
			chunk.name = Utf8( rules->get_sheet() );
			const std::string text = Utf8( rules->SheetText() );
			chunk.bytes.assign( text.begin(), text.end() );
			cooked.chunks.push_back( std::move( chunk ) );
		}
		for ( int i = 0; i < n->get_child_count(); ++i )
		{
			sheets( n->get_child( i ) );
		}
	};
	sheets( root );
	PackedStringArray leftOut;
	out["left_out"] = leftOut;
	if ( root == nullptr || CookHud( root, "res://ui/check.tscn", cooked, leftOut ) == false )
	{
		out["left_out"] = leftOut;
		return out;
	}
	std::vector<uint8_t> bytes;
	cb::package::Package read;
	std::string why;
	if ( cb::package::Cook( cooked, bytes, why, &read ) == false )
	{
		leftOut.push_back( FromUtf8( why ) );
		out["left_out"] = leftOut;
		return out;
	}
	const size_t hud = read.chunks.size() - 1;
	Node* built = BuildHud( read, hud );
	const cb::package::Hud& cookedHud = std::get<cb::package::Hud>( read.chunks[hud].read );
	out["built"] = built;
	out["controls"] = int64_t( cookedHud.controls.size() );
	out["styles"] = int64_t( cookedHud.resources.size() );
	out["differences"] = built != nullptr ? CompareHud( root, built ) : PackedStringArray( { "it cannot be built" } );
	return out;
}

PackedStringArray CbPackageFile::cooked_scenes( const String& prefix )
{
	return cooked_looks::Scenes( prefix );
}

PackedStringArray CbPackageFile::cooked_files( const String& prefix )
{
	return cooked_looks::FileNames( prefix );
}

Ref<AudioStreamWAV> CbPackageFile::sound_of_wav( const PackedByteArray& wav )
{
	cb::package::Package one;
	one.mod = "check";
	cb::package::Chunk chunk;
	chunk.kind = cb::package::ChunkKind::Sound;
	chunk.name = "assets/sfx/check.wav";
	chunk.bytes.assign( wav.ptr(), wav.ptr() + wav.size() );
	one.chunks.push_back( std::move( chunk ) );
	std::vector<uint8_t> bytes;
	cb::package::Package read;
	std::string why;
	if ( cb::package::Cook( one, bytes, why, &read ) == false )
	{
		return Ref<AudioStreamWAV>();
	}
	return StreamOfSound( read, 0 );
}

String CbPackageFile::cooked_text( const String& path )
{
	// (A simulation file, or a sheet.)
	std::string bytes;
	String sheet;
	return cooked_looks::File( path, bytes ) ? FromUtf8( bytes ) : cooked_looks::SheetText( path, sheet ) ? sheet : String();
}

Ref<AudioStream> CbPackageFile::cooked_sound( const String& path )
{
	return cooked_looks::Sound( path );
}

Dictionary CbPackageFile::describe_drawn( Node* drawn )
{
	Dictionary out;
	auto* item = Object::cast_to<CbDrawnItem>( drawn );
	if ( item == nullptr || item->Look() == nullptr )
	{
		return out;
	}
	out["meshes"] = int64_t( item->Look()->Parts().size() );
	out["parts"] = int64_t( item->Look()->Tree().size() );
	out["rules"] = item->get_child_count();
	return out;
}

Node* CbPackageFile::person( Node* home )
{
	auto* made = memnew( CbPerson );
	made->Setup( home, {} );
	return made;
}

Node* CbPackageFile::stand_in( Node* root, Node* in, const String& socket )
{
	auto* drawn = Object::cast_to<CbDrawnItem>( drawn_item( root ) );
	// (Drawn in the world of what holds it: a person's home's while it is out of the tree.)
	auto* person = Object::cast_to<CbPerson>( in );
	auto* spatial = Object::cast_to<Node3D>( person != nullptr && person->is_inside_tree() == false ? person->Home() : in );
	if ( drawn == nullptr || spatial == nullptr || spatial->get_world_3d().is_null() )
	{
		return drawn;
	}
	std::shared_ptr<const ItemLook> look = drawn->Look();
	memdelete( drawn );
	auto* standIn = memnew( CbDrawnItem );
	standIn->SetupDetached( look, spatial->get_world_3d()->get_scenario() );
	standIn->Drawing()->Place( Transform3D() );
	standIn->Drawing()->SetVisible( true );
	standIn->SetHeldBy( in, socket, Transform3D() );
	return standIn;
}

void CbPackageFile::advance( Node* drawn, double seconds )
{
	if ( auto* item = Object::cast_to<CbDrawnItem>( drawn ); item != nullptr && item->Drawing() != nullptr )
	{
		item->Drawing()->Advance( seconds );
	}
}

Dictionary CbPackageFile::probe_part( Node* drawn, const String& path )
{
	auto* item = Object::cast_to<CbDrawnItem>( drawn );
	return item != nullptr && item->Drawing() != nullptr ? item->Drawing()->Probe( path ) : Dictionary();
}

Node* CbPackageFile::build_scene( const String& path )
{
	return cooked_looks::Build( path );
}

void CbPackageFile::add_looks( const PackedStringArray& skip ) const
{
	cooked_looks::Add( std::make_shared<const cb::package::Package>( m_item ), skip );
}

Dictionary CbPackageFile::cook( const String& project, const String& mod, const String& out )
{
	Dictionary result;
	PackedStringArray leftOut;
	result["left_out"] = leftOut;
	result["looks"] = 0;
	const bool running = project == String( "res://" );
	const String folder = project.begins_with( "res://" ) || project.begins_with( "user://" ) ? ProjectSettings::get_singleton()->globalize_path( project ) : project;
	cb::package::Package item;
	std::string why;
	if ( cb::package::CookFolder( Utf8( folder ), Utf8( mod ), item, why ) == false )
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
	std::vector<String> soundPaths;
	// Its HUDs (M304): kept to be compared with what was cooked.
	std::vector<std::pair<String, Node*>> huds;
	auto cookHud = [&]( const String& path, Node* root ) {
		if ( CookHud( root, Utf8( path ), item, leftOut ) )
		{
			huds.emplace_back( path, root );
			return;
		}
		memdelete( root );
	};
	auto known = [&]( const String& path ) {
		return std::any_of( scenes.begin(), scenes.end(), [&]( const auto& s ) { return s.first == path; } ) ||
			   std::any_of( huds.begin(), huds.end(), [&]( const auto& s ) { return s.first == path; } );
	};
	if ( running )
	{
		LookCooker cooker( item );
		const size_t files = item.chunks.size();
		for ( size_t i = 0; i < files; ++i )
		{
			const cb::package::Chunk& chunk = item.chunks[i];
			if ( chunk.kind != cb::package::ChunkKind::SimCfg || chunk.name.rfind( "items/", 0 ) != 0 )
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
		// Its effects and its world reactions (M302): every scene in res://vfx (what a reaction's
		// "create NAME" makes, and the reactions_*.tscn the game loads).
		if ( DirAccess::dir_exists_absolute( "res://vfx" ) )
		{
			PackedStringArray vfx = DirAccess::get_files_at( "res://vfx" );
			vfx.sort();
			for ( const String& file : vfx )
			{
				const String path = String( "res://vfx/" ) + file;
				if ( file.ends_with( ".tscn" ) == false || std::any_of( scenes.begin(), scenes.end(), [&]( const auto& s ) { return s.first == path; } ) )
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
				// (A pickup's prompt is a HUD's: a 3D label of our list, M304.)
				if ( IsHudScene( root ) )
				{
					cookHud( path, root );
					continue;
				}
				cooker.Cook( root, Utf8( path ), leftOut );
				scenes.emplace_back( path, root );
			}
		}
		// Its other prefabs (M305: a map template's visual, the chest's): looks, as an item's are.
		if ( DirAccess::dir_exists_absolute( "res://prefabs" ) )
		{
			PackedStringArray prefabs = DirAccess::get_files_at( "res://prefabs" );
			prefabs.sort();
			for ( const String& file : prefabs )
			{
				const String path = String( "res://prefabs/" ) + file;
				if ( file.ends_with( ".tscn" ) == false || known( path ) )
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
		// A map's scene is not cooked yet (its own step, E11): a restyle of one is said, not shipped.
		if ( DirAccess::dir_exists_absolute( "res://maps" ) )
		{
			for ( const String& file : DirAccess::get_files_at( "res://maps" ) )
			{
				if ( file.ends_with( ".tscn" ) )
				{
					leftOut.push_back( String( "res://maps/" ) + file + String( ": maps are not cooked (a step of their own, E11)" ) );
				}
			}
		}
		// Its HUDs (M304): every scene in res://ui (the mod's hud_*.tscn, its items' and skills' own
		// HUDs), and any other an item names (its cfg's "hud" line).
		std::vector<String> hudPaths;
		if ( DirAccess::dir_exists_absolute( "res://ui" ) )
		{
			PackedStringArray ui = DirAccess::get_files_at( "res://ui" );
			ui.sort();
			for ( const String& file : ui )
			{
				if ( file.ends_with( ".tscn" ) )
				{
					hudPaths.push_back( String( "res://ui/" ) + file );
				}
			}
		}
		for ( size_t i = 0; i < files; ++i )
		{
			const cb::package::Chunk& chunk = item.chunks[i];
			if ( chunk.kind != cb::package::ChunkKind::SimCfg || chunk.name.rfind( "items/", 0 ) != 0 )
			{
				continue;
			}
			for ( const String& line : FromUtf8( std::string( chunk.bytes.begin(), chunk.bytes.end() ) ).split( "\n" ) )
			{
				const String path = line.begins_with( "hud " ) ? line.substr( 4 ).strip_edges() : String();
				if ( path.is_empty() == false && std::find( hudPaths.begin(), hudPaths.end(), path ) == hudPaths.end() )
				{
					hudPaths.push_back( path );
				}
			}
		}
		for ( const String& path : hudPaths )
		{
			if ( known( path ) )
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
			cookHud( path, root );
		}
		// Its sounds (M302): every .wav of the project (res://assets/sfx/NAME.wav is what a reaction's
		// "sound NAME" plays), as it is, when Godot imports it as it is (no loop, trim or change): the
		// reader checks it, Godot reads it (E2).
		std::function<void( const String& )> sounds = [&]( const String& dir ) {
			for ( const String& sub : DirAccess::get_directories_at( dir ) )
			{
				if ( sub.begins_with( "." ) == false && sub != String( "bin" ) && sub != String( "starters" ) && sub != String( "placeholder" ) &&
					 sub != String( "addons" ) )
				{
					sounds( dir.path_join( sub ) );
				}
			}
			for ( const String& file : DirAccess::get_files_at( dir ) )
			{
				if ( file.get_extension().to_lower() != String( "wav" ) )
				{
					continue;
				}
				const String path = dir.path_join( file );
				Ref<ConfigFile> import;
				import.instantiate();
				import->load( path + String( ".import" ) );
				bool plain = true;
				for ( const char* key : { "force/8_bit", "force/mono", "force/max_rate", "edit/trim", "edit/normalize" } )
				{
					plain = plain && bool( import->get_value( "params", key, false ) ) == false;
				}
				plain = plain && int64_t( import->get_value( "params", "edit/loop_mode", 0 ) ) == 0;
				if ( plain == false )
				{
					leftOut.push_back( path + String( ": its import settings (a loop, a trim, a change of rate or channels): played from the pack" ) );
					continue;
				}
				cb::package::Chunk chunk;
				chunk.kind = cb::package::ChunkKind::Sound;
				chunk.name = Utf8( path );
				const PackedByteArray bytes = FileAccess::get_file_as_bytes( path );
				chunk.bytes.assign( bytes.ptr(), bytes.ptr() + bytes.size() );
				// (One the reader refuses is said, not cooked: an ADPCM WAV, one past 60 s.)
				cb::package::Package one;
				one.mod = "sound";
				one.chunks.push_back( chunk );
				std::vector<uint8_t> check;
				std::string why;
				if ( cb::package::Cook( one, check, why ) == false )
				{
					leftOut.push_back( path + String( ": " ) + FromUtf8( why ) );
					continue;
				}
				item.chunks.push_back( std::move( chunk ) );
				soundPaths.push_back( path );
			}
		};
		sounds( "res://" );

		// Its characters' looks (M301): each characters/<name>/ the project baked (anim.cfg), its
		// character.tscn and ragdoll.tscn, each with the animation set the item carries for it.
		for ( size_t i = 0; i < files; ++i )
		{
			const cb::package::Chunk& chunk = item.chunks[i];
			const std::string& file = chunk.name;
			if ( chunk.kind != cb::package::ChunkKind::SimCfg || file.rfind( "characters/", 0 ) != 0 || file.size() < 20 ||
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
		for ( auto& [path, root] : huds )
		{
			memdelete( root );
		}
		huds.clear();
	};
	std::vector<uint8_t> bytes;
	cb::package::Package read;
	if ( cb::package::Cook( item, bytes, why, &read ) == false )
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
			const cb::package::Look* look = std::get_if<cb::package::Look>( &read.chunks[i].read );
			if ( look == nullptr || FromUtf8( read.chunks[i].name ) != path )
			{
				continue;
			}
			// A complete look: the nodes the game builds from it, part by part (M302); else what it draws.
			if ( look->complete )
			{
				Node* built = BuildScene( read, i, resources );
				for ( const String& line : built != nullptr ? CompareScene( root, built, *look ) : PackedStringArray( { "it cannot be built" } ) )
				{
					differences.push_back( path + String( ": " ) + line );
				}
				if ( built != nullptr )
				{
					memdelete( built );
				}
			}
			if ( std::shared_ptr<ItemLook> drawn = ItemLook::FromCooked( read, i, resources ) )
			{
				for ( const String& line : CompareLook( root, *drawn, look->complete && look->still ) )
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
			const cb::package::Look* look = std::get_if<cb::package::Look>( &read.chunks[i].read );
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
	// Each HUD as the game builds it, against its scene, property by property (M304).
	for ( auto& [path, root] : huds )
	{
		for ( size_t i = 0; i < read.chunks.size(); ++i )
		{
			if ( read.chunks[i].kind != cb::package::ChunkKind::Hud || FromUtf8( read.chunks[i].name ) != path )
			{
				continue;
			}
			Node* built = BuildHud( read, i );
			for ( const String& line : built != nullptr ? CompareHud( root, built ) : PackedStringArray( { "it cannot be built" } ) )
			{
				differences.push_back( path + String( ": " ) + line );
			}
			if ( built != nullptr )
			{
				memdelete( built );
			}
		}
	}
	// Each sound as the game gives it to Godot (its samples, M305), against the stream the project
	// imported (its rate, its channels, its length; the import may compress it).
	for ( const String& path : soundPaths )
	{
		for ( size_t i = 0; i < read.chunks.size(); ++i )
		{
			if ( read.chunks[i].kind != cb::package::ChunkKind::Sound || FromUtf8( read.chunks[i].name ) != path )
			{
				continue;
			}
			Ref<AudioStreamWAV> cooked = StreamOfSound( read, i );
			Ref<AudioStreamWAV> imported = ResourceLoader::get_singleton()->load( path, "AudioStreamWAV" );
			if ( cooked.is_null() || imported.is_null() || cooked->get_mix_rate() != imported->get_mix_rate() || cooked->is_stereo() != imported->is_stereo() ||
				 std::fabs( cooked->get_length() - imported->get_length() ) > 0.01 || cooked->get_loop_mode() != imported->get_loop_mode() )
			{
				differences.push_back( path + String( ": the sound is not the one the project imports" ) );
			}
		}
	}
	result["looks"] = int64_t( scenes.size() + characters.size() );
	result["sounds"] = int64_t( soundPaths.size() );
	result["huds"] = int64_t( huds.size() );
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

void CbPackageFile::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "open", "path" ), &CbPackageFile::open );
	ClassDB::bind_method( D_METHOD( "get_mod" ), &CbPackageFile::get_mod );
	ClassDB::bind_method( D_METHOD( "get_chunk_count" ), &CbPackageFile::get_chunk_count );
	ClassDB::bind_method( D_METHOD( "get_chunk_kind", "index" ), &CbPackageFile::get_chunk_kind );
	ClassDB::bind_method( D_METHOD( "get_chunk_name", "index" ), &CbPackageFile::get_chunk_name );
	ClassDB::bind_method( D_METHOD( "get_chunk_bytes", "index" ), &CbPackageFile::get_chunk_bytes );
	ClassDB::bind_method( D_METHOD( "get_chunk_sha256", "index" ), &CbPackageFile::get_chunk_sha256 );
	ClassDB::bind_method( D_METHOD( "find_chunk", "kind", "name" ), &CbPackageFile::find_chunk );
	ClassDB::bind_method( D_METHOD( "describe" ), &CbPackageFile::describe );
	ClassDB::bind_method( D_METHOD( "add_looks", "skip" ), &CbPackageFile::add_looks );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cook", "project", "mod", "out" ), &CbPackageFile::cook );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "build_scene", "path" ), &CbPackageFile::build_scene );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "check_drawn_look", "root", "steps" ), &CbPackageFile::check_drawn_look );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "drawn_item", "root" ), &CbPackageFile::drawn_item );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "stand_in", "root", "in", "socket" ), &CbPackageFile::stand_in, DEFVAL( String() ) );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "person", "home" ), &CbPackageFile::person );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "describe_drawn", "drawn" ), &CbPackageFile::describe_drawn );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cook_hud", "root" ), &CbPackageFile::cook_hud );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_scenes", "prefix" ), &CbPackageFile::cooked_scenes );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_files", "prefix" ), &CbPackageFile::cooked_files );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_text", "path" ), &CbPackageFile::cooked_text );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_sound", "path" ), &CbPackageFile::cooked_sound );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "sound_of_wav", "wav" ), &CbPackageFile::sound_of_wav );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "advance", "drawn", "seconds" ), &CbPackageFile::advance );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "probe_part", "drawn", "path" ), &CbPackageFile::probe_part );
}

} // namespace cb::gd
