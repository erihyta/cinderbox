#include "cinderbox_package_file.h"

#include <algorithm>

#include "package_cook.h"
#include "package_sample.h"
#include "anim_set.h"

#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/config_file.hpp>
#include <godot_cpp/classes/dir_access.hpp>

#include <cmath>
#include <functional>
#include "cinderbox_character.h"
#include "cinderbox_drawn_item.h"
#include "cinderbox_item_look.h"
#include "cinderbox_map_nodes.h"
#include "cinderbox_person.h"
#include "cue_rules.h"
#include "approved_kinds.h"
#include "cooked_looks.h"
#include "scene_bake.h"
#include "scene_values.h"
#include "project_files.h"
#include "project_layout.h"
#include "supported_nodes.h"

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
#include <godot_cpp/classes/texture_rect.hpp>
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
	// What the game draws of it, and the same built as nodes (each of its own: what one is given the other
	// does not have).
	LeftOut left;
	String why;
	Node* first = Rebuilt( root, "res://check.tscn", cb::package::SceneUse::Look, left, why );
	Node* built = Rebuilt( root, "res://check.tscn", cb::package::SceneUse::Look, left, why );
	for ( const String& line : left.said )
	{
		out.push_back( String( "left out: " ) + line );
	}
	std::shared_ptr<ItemLook> look = ItemLook::FromNodes( first );
	if ( look == nullptr || built == nullptr )
	{
		out.push_back( "not drawn or not built: " + why );
		return out;
	}
	memdelete( first );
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
			Node* node = built->get_node_or_null( NodePath( String( a[0] ) ) );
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
		for ( const ItemLook::Part& part : look->Parts() )
		{
			Node* node = built->get_node_or_null( NodePath( part.path ) );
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
			auto* object = Object::cast_to<Object>( probe.get( "object", Variant() ) );
			auto* mesh = Object::cast_to<MeshInstance3D>( node );
			for ( const auto& [name, value] : object != nullptr ? scenes::StoredOf( node ) : std::vector<std::pair<String, Variant>>() )
			{
				String where;
				if ( name == String( "transform" ) || name == String( "visible" ) || name == String( "unique_name_in_owner" ) ||
					 ( mesh != nullptr && ( name.begins_with( "surface_material_override/" ) || name == String( "material_override" ) ) ) ||
					 scenes::Same( value, object->get( name ), &where ) )
				{
					continue;
				}
				out.push_back( at + name + ( where.is_empty() ? String() : " (" + where + ")" ) + " " + String( object->get( name ) ) + ", built " + String( value ) );
			}
			// (A drawn mesh's surfaces may have copies of their own of one material over them all.)
			auto* shown = Object::cast_to<MeshInstance3D>( object );
			for ( int32_t k2 = 0; mesh != nullptr && shown != nullptr && k2 < mesh->get_mesh()->get_surface_count(); ++k2 )
			{
				String where;
				if ( scenes::Same( mesh->get_active_material( k2 ), shown->get_active_material( k2 ), &where ) == false )
				{
					out.push_back( at + String( "its material (" ) + where + String( ")" ) );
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

namespace
{

cb::package::SceneUse UseNamed( const String& use )
{
	return use == String( "look" )		  ? cb::package::SceneUse::Look
		   : use == String( "character" ) ? cb::package::SceneUse::Character
		   : use == String( "map" )		  ? cb::package::SceneUse::Map
										  : cb::package::SceneUse::Hud;
}

} // namespace

Dictionary CbPackageFile::baked_scene( Node* root, const String& use )
{
	Dictionary out;
	cb::package::Package read;
	LeftOut left;
	String why;
	if ( Node* built = Rebuilt( root, "res://check.tscn", UseNamed( use ), left, why, &read ) )
	{
		const auto& scene = std::get<cb::package::Scene>( read.chunks.back().read );
		int64_t pictures = 0, meshes = 0;
		for ( const cb::package::Chunk& chunk : read.chunks )
		{
			pictures += chunk.kind == cb::package::ChunkKind::Texture ? 1 : 0;
			meshes += chunk.kind == cb::package::ChunkKind::Mesh ? 1 : 0;
		}
		out["built"] = built;
		out["nodes"] = int64_t( scene.nodes.size() );
		out["resources"] = int64_t( scene.resources.size() );
		out["pictures"] = pictures;
		out["meshes"] = meshes;
		out["differences"] = CompareBaked( root, built, UseNamed( use ), left );
	}
	out["error"] = why;
	out["not_shown"] = left.said;
	return out;
}

Dictionary CbPackageFile::baked_picture( const Ref<Texture2D>& picture )
{
	auto* rect = memnew( TextureRect );
	rect->set_texture( picture );
	Dictionary out;
	cb::package::Package read;
	LeftOut left;
	String why;
	Node* built = Rebuilt( rect, "res://check.tscn", cb::package::SceneUse::Hud, left, why, &read );
	if ( built != nullptr && read.chunks.size() == 2 )
	{
		const auto& texture = std::get<cb::package::Texture>( read.chunks[0].read );
		out["format"] = int64_t( texture.format );
		out["width"] = int64_t( texture.width );
		out["height"] = int64_t( texture.height );
		out["mipmaps"] = texture.mipmaps;
		out["bytes"] = int64_t( read.chunks[0].bytes.size() );
		out["name"] = FromUtf8( read.chunks[0].name );
		out["picture"] = built->get( "texture" );
	}
	if ( built != nullptr )
	{
		memdelete( built );
	}
	out["why"] = why + String( "; " ).join( left.said );
	memdelete( rect );
	return out;
}

Node* CbPackageFile::damaged_scene( Node* root, const String& use, int64_t seed )
{
	// (Baked once, however many times it is damaged.)
	static std::map<uint64_t, cb::package::Package> baked;
	if ( root == nullptr )
	{
		baked.clear();
		return nullptr;
	}
	auto found = baked.find( root->get_instance_id() );
	if ( found == baked.end() )
	{
		LeftOut left;
		String why;
		cb::package::Package read;
		Node* built = Rebuilt( root, "res://check.tscn", UseNamed( use ), left, why, &read );
		if ( built == nullptr )
		{
			UtilityFunctions::push_error( "damaged_scene: ", why );
			return nullptr;
		}
		memdelete( built );
		found = baked.emplace( root->get_instance_id(), std::move( read ) ).first;
	}
	cb::package::Package read = found->second;
	// (Kinds it may turn into: every approved one, and a few the game must never build.)
	std::vector<std::string> kinds = { "HTTPRequest", "Window", "GDScript", "Button", "NoSuchKind" };
	for ( const cb::package::ApprovedKind& kind : cb::package::ApprovedKinds() )
	{
		kinds.push_back( kind.name );
	}
	uint64_t random = uint64_t( seed ) * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull;
	cb::package::Chunk& chunk = read.chunks.back();
	cb::package::Scene scene = std::get<cb::package::Scene>( chunk.read );
	cb::package::DamageScene( scene, kinds, random );
	chunk.bytes = cb::package::EncodeScene( scene );
	chunk.read = std::monostate();
	const std::vector<uint8_t> bytes = cb::package::Write( read );
	cb::package::Package damaged;
	std::string refused;
	return cb::package::Read( bytes.data(), bytes.size(), damaged, refused ) ? BuildBaked( damaged, damaged.chunks.size() - 1 ) : nullptr;
}

Node* CbPackageFile::drawn_nodes( Node* root )
{
	return MakeDrawnItem( ItemLook::FromNodes( root ) );
}

bool CbPackageFile::draws_character( Node* root, Node* in )
{
	std::shared_ptr<const anim::AnimSet> set = anim::AnimSet::CreateProcedural();
	std::shared_ptr<CharacterLook> look = CharacterLook::FromNodes( root, *set );
	auto* spatial = Object::cast_to<Node3D>( in );
	if ( look == nullptr || spatial == nullptr || spatial->get_world_3d().is_null() )
	{
		return false;
	}
	DrawnBody body( look, spatial->get_world_3d()->get_scenario() );
	body.Place( Transform3D() );
	body.SetVisible( true );
	body.ApplyPose( *set, set->RestModels() );
	return true;
}

PackedStringArray CbPackageFile::approved_kinds( const String& use )
{
	PackedStringArray out;
	for ( const cb::package::ApprovedKind& kind : cb::package::ApprovedKinds() )
	{
		if ( ( kind.where & cb::package::UseBit( UseNamed( use ) ) ) != 0 && kind.treat == cb::package::Treat::Build )
		{
			out.push_back( kind.name );
		}
	}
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
	out["meshes"] = int64_t( item->Look()->Drawn() );
	out["parts"] = int64_t( item->Look()->Parts().size() );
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

bool CbPackageFile::play_part( Node* drawn, const String& player, const String& animation )
{
	auto* item = Object::cast_to<CbDrawnItem>( drawn );
	return item != nullptr && item->PlayPart( player, animation );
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

void CbPackageFile::add_looks() const
{
	cooked_looks::Add( std::make_shared<const cb::package::Package>( m_item ) );
}

PackedStringArray CbPackageFile::project_scenes( const String& type )
{
	return ProjectScenes( type );
}

PackedStringArray CbPackageFile::supported_nodes()
{
	return SupportedNodes();
}

String CbPackageFile::path_from( const String& from, const String& path )
{
	return cooked_looks::PathFrom( from, path );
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
	// Its scenes, loaded (the modder's own project: they are theirs) and baked; kept to be compared with what
	// the game builds of them.
	struct Scene
	{
		String path; // in the package
		Node* root;
		cb::package::SceneUse use;
		LeftOut left;
	};
	std::vector<Scene> scenes;
	std::vector<String> soundPaths;
	SceneBaker baker( item );
	auto bake = [&]( const String& path, Node* root, cb::package::SceneUse use, const Besides& besides ) {
		Scene scene{ path, root, use, {} };
		String cannot;
		if ( baker.Bake( root, Utf8( path ), use, scene.left, cannot, besides ) == false )
		{
			leftOut.push_back( path + String( ": " ) + cannot );
			memdelete( root );
			return;
		}
		// Its sheets are the package's.
		std::function<void( Node* )> sheets = [&]( Node* n ) {
			auto* rules = Object::cast_to<CbRules>( n );
			const std::string sheet = rules != nullptr ? Utf8( rules->get_sheet() ) : std::string();
			if ( sheet.empty() == false && std::none_of( item.chunks.begin(), item.chunks.end(), [&]( const cb::package::Chunk& c ) {
					 return c.kind == cb::package::ChunkKind::Sheet && c.name == sheet;
				 } ) )
			{
				leftOut.push_back( path + String( ": " ) + String( root->get_path_to( n ) ) + String( "'s sheet " ) + FromUtf8( sheet ) + String( " is not in the mod" ) );
			}
			for ( int i = 0; i < n->get_child_count(); ++i )
			{
				sheets( n->get_child( i ) );
			}
		};
		sheets( root );
		scenes.push_back( std::move( scene ) );
	};
	if ( running )
	{
		const size_t files = item.chunks.size();
		// Every scene of the project but what is baked (an animation pack, a motion set) and its
		// characters (below): a HUD by its root, anything else a look.
		std::vector<std::pair<String, String>> characterScenes; // a character's name, its scene
		std::map<std::string, String> maps;						// a map's name, its scene
		auto load = [&]( const String& path ) -> Node* {
			Ref<PackedScene> scene = ResourceLoader::get_singleton()->load( path, "PackedScene" );
			Node* root = scene.is_valid() ? scene->instantiate() : nullptr;
			if ( root == nullptr )
			{
				leftOut.push_back( path + String( ": its scene cannot be loaded" ) );
			}
			return root;
		};
		for ( const String& path : ProjectScenes() )
		{
			const String type = SceneRootType( path );
			if ( type == String( "CbAnimPack" ) || type == String( "CbMotionSet" ) )
			{
				continue;
			}
			// (A character's ragdoll is beside it: critter_ragdoll.tscn.)
			if ( path.ends_with( "_ragdoll.tscn" ) && SceneRootType( path.trim_suffix( "_ragdoll.tscn" ) + String( ".tscn" ) ) == String( "CbCharacter" ) )
			{
				continue;
			}
			if ( path.begins_with( "res://restyles/maps/" ) )
			{
				leftOut.push_back( path + String( ": maps are not cooked yet" ) );
				continue;
			}
			Node* root = load( path );
			if ( root == nullptr )
			{
				continue;
			}
			if ( auto* character = Object::cast_to<CbCharacter>( root ) )
			{
				characterScenes.emplace_back( character->get_character_name().strip_edges(), path );
				memdelete( root );
				continue;
			}
			if ( IsHudScene( root ) )
			{
				bake( path, root, cb::package::SceneUse::Hud, {} );
				continue;
			}
			if ( Object::cast_to<CbMap>( root ) != nullptr )
			{
				maps[Utf8( path.get_file().get_basename() )] = path;
				bake( path, root, cb::package::SceneUse::Map, {} );
				continue;
			}
			// (A part maps place, a body of the level or an entity of no kind: it is in their scenes.)
			if ( auto* entity = Object::cast_to<CbEntity>( root );
				 root->get_class() == String( "CbBody" ) || ( entity != nullptr && entity->get_class() == String( "CbEntity" ) && entity->IsPart() ) )
			{
				memdelete( root );
				continue;
			}
			// (An item: where a hand carries it, and the icon its maker drew.)
			Besides besides;
			if ( const Transform3D carried = CbItem::CarryFrameUnder( root ); carried != Transform3D() )
			{
				besides.emplace_back( "carried", carried.affine_inverse() );
			}
			if ( auto* held = Object::cast_to<CbItem>( root ); held != nullptr && held->get_icon().is_valid() )
			{
				besides.emplace_back( "icon", held->get_icon() );
			}
			bake( path, root, cb::package::SceneUse::Look, besides );
		}
		// Each map's scene has its baked map, and each baked map its scene.
		for ( const auto& [name, path] : maps )
		{
			if ( std::none_of( item.chunks.begin(), item.chunks.end(), [&, file = "maps/" + name + ".cbmap"]( const cb::package::Chunk& c ) { return c.name == file; } ) )
			{
				leftOut.push_back( path + String( ": it is not baked (save it in the editor)" ) );
			}
		}
		for ( const cb::package::Chunk& chunk : item.chunks )
		{
			if ( chunk.kind == cb::package::ChunkKind::Map && maps.count( chunk.name.substr( 5, chunk.name.size() - 11 ) ) == 0 )
			{
				leftOut.push_back( FromUtf8( chunk.name ) + String( ": baked of a scene that is gone" ) );
			}
		}
		// What its items and kinds name is among them (a HUD moved away, a baked file left behind).
		for ( size_t i = 0; i < files; ++i )
		{
			const std::string file = item.chunks[i].name;
			if ( item.chunks[i].kind != cb::package::ChunkKind::SimCfg || ( file.rfind( "items/", 0 ) != 0 && file.rfind( "kinds/", 0 ) != 0 ) )
			{
				continue;
			}
			for ( const String& line : FromUtf8( std::string( item.chunks[i].bytes.begin(), item.chunks[i].bytes.end() ) ).split( "\n" ) )
			{
				const String path = line.begins_with( "scene " ) || line.begins_with( "hud " ) ? line.substr( line.find( " " ) + 1 ).strip_edges() : String();
				if ( path.is_empty() == false && ( IsModScene( path ) == false || ResourceLoader::get_singleton()->exists( path ) == false ) )
				{
					leftOut.push_back( FromUtf8( file ) + String( ": names " ) + path + String( ", which is no scene under res://scenes" ) );
				}
			}
		}
		// Its sounds (M302): every .wav of the project (res://assets/sfx/NAME.wav is what a reaction's
		// "sound NAME" plays), as it is, when Godot imports it as it is (no loop, trim or change): the
		// reader checks it, Godot reads it (E2).
		std::function<void( const String& )> sounds = [&]( const String& dir ) {
			for ( const String& sub : DirAccess::get_directories_at( dir ) )
			{
				if ( cb::project::HoldsNothing( Utf8( sub ) ) == false )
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

		// Its characters' looks: each character's scene and its ragdoll's, each with the animation set
		// baked of it. In the package they are where the game has its own characters' (by their name).
		for ( const auto& [name, scenePath] : characterScenes )
		{
			std::string error;
			std::shared_ptr<const anim::AnimSet> set = AnimSetOfItem( item, Utf8( name ), error );
			for ( const bool ragdoll : { false, true } )
			{
				const String path = ragdoll ? scenePath.trim_suffix( ".tscn" ) + String( "_ragdoll.tscn" ) : scenePath;
				if ( ragdoll && ResourceLoader::get_singleton()->exists( path ) == false )
				{
					continue;
				}
				Node* root = set != nullptr ? load( path ) : nullptr;
				std::shared_ptr<CharacterLook> nodes = root != nullptr ? CharacterLook::FromNodes( root, *set ) : nullptr;
				if ( nodes == nullptr )
				{
					leftOut.push_back( path + String( ": its animations (" ) + FromUtf8( error ) + String( ")" ) );
					if ( root != nullptr )
					{
						memdelete( root );
					}
					continue;
				}
				const String place = "res://characters/" + name + ( ragdoll ? "/ragdoll.tscn" : "/character.tscn" );
				// (What its animations move besides its bones goes with it: the bones' are clips.)
				Besides besides;
				if ( nodes->Tracks().is_valid() )
				{
					besides.emplace_back( "tracks", nodes->Tracks() );
				}
				bake( place, root, cb::package::SceneUse::Character, besides );
			}
		}
	}
	auto freeScenes = [&]() {
		for ( Scene& scene : scenes )
		{
			memdelete( scene.root );
		}
		scenes.clear();
	};
	std::vector<uint8_t> bytes;
	cb::package::Package read;
	if ( cb::package::Cook( item, bytes, why, &read ) == false )
	{
		freeScenes();
		result["error"] = FromUtf8( why );
		return result;
	}
	// Each scene as the game builds it, against the scene, property by property; what it leaves out is said.
	PackedStringArray differences, notShown;
	int64_t huds = 0, maps = 0;
	for ( Scene& scene : scenes )
	{
		huds += scene.use == cb::package::SceneUse::Hud ? 1 : 0;
		maps += scene.use == cb::package::SceneUse::Map ? 1 : 0;
		for ( size_t i = 0; i < read.chunks.size(); ++i )
		{
			if ( read.chunks[i].kind != cb::package::ChunkKind::Scene || FromUtf8( read.chunks[i].name ) != scene.path )
			{
				continue;
			}
			Node* built = BuildBaked( read, i, &scene.left );
			for ( const String& line : CompareBaked( scene.root, built, scene.use, scene.left ) )
			{
				differences.push_back( scene.path + String( ": " ) + line );
			}
			for ( const String& line : scene.left.said )
			{
				notShown.push_back( scene.path + String( ": " ) + line );
			}
			memdelete( built );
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
	result["looks"] = int64_t( scenes.size() ) - huds - maps;
	result["maps"] = maps;
	result["sounds"] = int64_t( soundPaths.size() );
	result["huds"] = huds;
	result["not_shown"] = notShown;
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
	ClassDB::bind_method( D_METHOD( "add_looks" ), &CbPackageFile::add_looks );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "project_scenes", "type" ), &CbPackageFile::project_scenes, DEFVAL( String() ) );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "supported_nodes" ), &CbPackageFile::supported_nodes );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "path_from", "from", "path" ), &CbPackageFile::path_from );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cook", "project", "mod", "out" ), &CbPackageFile::cook );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "build_scene", "path" ), &CbPackageFile::build_scene );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "check_drawn_look", "root", "steps" ), &CbPackageFile::check_drawn_look );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "drawn_item", "root" ), &CbPackageFile::drawn_item );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "stand_in", "root", "in", "socket" ), &CbPackageFile::stand_in, DEFVAL( String() ) );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "person", "home" ), &CbPackageFile::person );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "describe_drawn", "drawn" ), &CbPackageFile::describe_drawn );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "baked_scene", "root", "use" ), &CbPackageFile::baked_scene );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "baked_picture", "picture" ), &CbPackageFile::baked_picture );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "damaged_scene", "root", "use", "seed" ), &CbPackageFile::damaged_scene );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "drawn_nodes", "root" ), &CbPackageFile::drawn_nodes );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "approved_kinds", "use" ), &CbPackageFile::approved_kinds );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "draws_character", "root", "in" ), &CbPackageFile::draws_character );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_scenes", "prefix" ), &CbPackageFile::cooked_scenes );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_files", "prefix" ), &CbPackageFile::cooked_files );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_text", "path" ), &CbPackageFile::cooked_text );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "cooked_sound", "path" ), &CbPackageFile::cooked_sound );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "sound_of_wav", "wav" ), &CbPackageFile::sound_of_wav );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "advance", "drawn", "seconds" ), &CbPackageFile::advance );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "play_part", "drawn", "player", "animation" ), &CbPackageFile::play_part );
	ClassDB::bind_static_method( "CbPackageFile", D_METHOD( "probe_part", "drawn", "path" ), &CbPackageFile::probe_part );
}

} // namespace cb::gd
