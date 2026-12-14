#include "cooked_looks.h"

#include "anim_set.h"
#include "cinderbox_drawn_item.h"
#include "cue_rules.h"
#include "project_layout.h"
#include "scene_bake.h"

#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

using namespace godot;

namespace cb::gd
{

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
// The packages' scenes: their looks, their HUDs, their characters.
struct Entry
{
	std::shared_ptr<const package::Package> item;
	size_t chunk = 0;
	std::shared_ptr<PackageResources> resources; // the package's, shared by its scenes
	std::shared_ptr<const ItemLook> look;		 // made when first asked for
	package::SceneUse Use() const
	{
		return std::get<package::Scene>( item->chunks[chunk].read ).use;
	}
};
std::map<String, Entry>& ScenesHeld()
{
	static std::map<String, Entry> scenes;
	return scenes;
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
	return ScenesHeld().count( path ) != 0 || Sounds().count( path ) != 0 || SheetTexts().count( path ) != 0;
}

// Whose package brought the file the game has at a path ("": none of them).
String OwnerOf( const String& path )
{
	auto mod = []( const std::shared_ptr<const package::Package>& item ) { return String::utf8( item->mod.c_str() ); };
	if ( auto scene = ScenesHeld().find( path ); scene != ScenesHeld().end() )
	{
		return mod( scene->second.item );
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
	auto resources = std::make_shared<PackageResources>();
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
		if ( chunk.kind == package::ChunkKind::SimCfg || chunk.kind == package::ChunkKind::Ozz )
		{
			Files()[String( "res://" ) + scene] = { cooked, i };
			continue;
		}
		if ( chunk.kind != package::ChunkKind::Scene )
		{
			continue;
		}
		Entry entry;
		entry.item = cooked;
		entry.chunk = i;
		entry.resources = resources;
		ScenesHeld()[scene] = std::move( entry );
	}
}

std::shared_ptr<CharacterLook> Character( const String& scene, const anim::AnimSet& set )
{
	auto found = ScenesHeld().find( scene );
	if ( found == ScenesHeld().end() || found->second.Use() != package::SceneUse::Character )
	{
		return nullptr;
	}
	Node* built = BuildBaked( *found->second.item, found->second.chunk, nullptr, found->second.resources.get() );
	std::shared_ptr<CharacterLook> look = CharacterLook::FromNodes( built, set );
	memdelete( built );
	return look;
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
	auto found = ScenesHeld().find( scene );
	if ( found == ScenesHeld().end() || found->second.Use() == package::SceneUse::Character || found->second.Use() == package::SceneUse::Map )
	{
		return nullptr;
	}
	static std::set<String> told;
	if ( told.insert( scene ).second )
	{
		UtilityFunctions::print( "Cinderbox: ", scene, " built from its package" ); // (once a scene)
	}
	return BuildBaked( *found->second.item, found->second.chunk, nullptr, found->second.resources.get() );
}

Node* Map( const String& name )
{
	const String mod = name.get_slice( ".", 0 ), scene = name.contains( "." ) ? name.get_slice( ".", 1 ) : name;
	for ( const auto& [path, entry] : ScenesHeld() )
	{
		if ( entry.Use() == package::SceneUse::Map && path.get_file().get_basename() == scene && String::utf8( entry.item->mod.c_str() ) == mod )
		{
			return BuildBaked( *entry.item, entry.chunk, nullptr, entry.resources.get() );
		}
	}
	return nullptr;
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
	return ScenesHeld().count( scene ) != 0;
}

PackedStringArray Scenes( const String& prefix )
{
	PackedStringArray out;
	for ( const auto& [path, entry] : ScenesHeld() )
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
	auto found = ScenesHeld().find( scene );
	if ( found == ScenesHeld().end() || found->second.Use() != package::SceneUse::Look )
	{
		return nullptr;
	}
	Entry& entry = found->second;
	if ( entry.look == nullptr )
	{
		Node* built = BuildBaked( *entry.item, entry.chunk, nullptr, entry.resources.get() );
		entry.look = ItemLook::FromNodes( built );
		memdelete( built );
	}
	return entry.look;
}

void Clear()
{
	ClearEffectLooks();
	ScenesHeld().clear();
	Sounds().clear();
	SheetTexts().clear();
	Files().clear();
	ClearSceneDefaults();
}
} // namespace cooked_looks

} // namespace cb::gd
