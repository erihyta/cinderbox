#include "cinderbox_character.h"
#include "cinderbox_client.h"
#include "cinderbox_autobake.h"
#include "cinderbox_fracture.h"
#include "cinderbox_track_player.h"
#include "cinderbox_entity_nodes.h"
#include "cinderbox_hud.h"
#include "cinderbox_prompt.h"
#include "cinderbox_vehicle.h"
#include "cinderbox_text.h"
#include "cinderbox_map_nodes.h"
#include "cinderbox_body.h"
#include "cinderbox_drawn_item.h"
#include "cinderbox_person.h"
#include "cinderbox_package_file.h"
#include "cooked_looks.h"
#include "cinderbox_item_look.h"
#include "cinderbox_motion.h"
#include "cue_director.h"
#include "cue_names.h"
#include "cue_prediction.h"
#include "cue_preview.h"
#include "cue_reaction.h"
#include "cue_rules.h"
#include "cinderbox_rules_editor.h"
#include "cinderbox_skeleton.h"
#include "sheet_v1.h"
#include "move_params.h"

#include <gdextension_interface.h>
#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

namespace
{

void InitializeCinderbox( ModuleInitializationLevel level )
{
	if ( level == MODULE_INITIALIZATION_LEVEL_EDITOR )
	{
		// Cue Preview: plays the edited scene's reactions in a bottom panel, with no game running.
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbInfoButton );
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbReactionInspector );
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbCuePreviewDock );
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbCuePreviewPlugin );
		EditorPlugins::add_by_type<cb::gd::CbCuePreviewPlugin>();
		// A character is baked when its scene is saved.
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbMotionInspector );
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbAutoBakePlugin );
		// A sheet in the script editor: colours, names offered, mistakes marked (M297.3).
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbRulesHighlighter );
		EditorPlugins::add_by_type<cb::gd::CbAutoBakePlugin>();
		// "Fracture": a breakable entity cut into chunks.
		GDREGISTER_INTERNAL_CLASS( cb::gd::CbFracturePlugin );
		EditorPlugins::add_by_type<cb::gd::CbFracturePlugin>();
		return;
	}
	if ( level != MODULE_INITIALIZATION_LEVEL_SCENE )
	{
		return;
	}
	// A sheet's move lines: where a value ends and the next movement parameter starts.
	{
		godot::PackedStringArray names;
		for ( int p = 0; p < cb::kMoveParams; ++p )
		{
			names.push_back( godot::String( cb::MoveParamInfoOf( p ).name ) );
		}
		cb::cue::SetMoveParameterNames( names );
	}
	// The file a sheet extends, its mod's common file: an item's cooked sheet (no pack is mounted),
	// else the project's file.
	{
		cb::sheet::SetSheetLoader( []( const std::string& path, std::string& text ) {
			const godot::String file = godot::String::utf8( path.c_str() );
			godot::String cooked;
			if ( cb::gd::cooked_looks::SheetText( file, cooked ) )
			{
				const godot::CharString utf8 = cooked.utf8();
				text.assign( utf8.get_data(), size_t( utf8.length() ) );
				return true;
			}
			if ( file.begins_with( "res://" ) == false || godot::FileAccess::file_exists( file ) == false )
			{
				return false;
			}
			const godot::CharString utf8 = godot::FileAccess::get_file_as_string( file ).utf8();
			text.assign( utf8.get_data(), size_t( utf8.length() ) );
			return true;
		} );
		// Where a version 2 sheet finds what it extends and its mod's common file: the items'
		// cooked sheets, and in the editor's build (the editor, and its headless bakes, publishing and
		// checks; not a game) the project's files, looked over at most once a second.
		cb::sheet::SetSheetLister( []() {
			cb::sheet::Strings out;
			const godot::PackedStringArray cooked = cb::gd::cooked_looks::SheetPaths();
			for ( int64_t i = 0; i < cooked.size(); ++i )
			{
				const godot::CharString utf8 = cooked[i].utf8();
				out.emplace_back( utf8.get_data(), size_t( utf8.length() ) );
			}
			if ( godot::OS::get_singleton()->has_feature( "editor" ) == false )
			{
				return out;
			}
			static cb::sheet::Strings files;
			static uint64_t when = 0;
			const uint64_t now = godot::Time::get_singleton()->get_ticks_msec();
			if ( files.empty() || now - when > 1000 )
			{
				files.clear();
				when = now;
				std::vector<godot::String> open = { "res://" };
				while ( open.empty() == false )
				{
					const godot::String dir = open.back();
					open.pop_back();
					const godot::PackedStringArray subs = godot::DirAccess::get_directories_at( dir );
					for ( int64_t i = 0; i < subs.size(); ++i )
					{
						const godot::String sub = subs[i];
						if ( sub.begins_with( "." ) == false && sub != "bin" && sub != "starters" && sub != "placeholder" && sub != "addons" )
						{
							open.push_back( dir.path_join( sub ) );
						}
					}
					const godot::PackedStringArray names = godot::DirAccess::get_files_at( dir );
					for ( int64_t i = 0; i < names.size(); ++i )
					{
						if ( names[i].ends_with( ".cbsheet" ) )
						{
							const godot::CharString utf8 = dir.path_join( names[i] ).utf8();
							files.emplace_back( utf8.get_data(), size_t( utf8.length() ) );
						}
					}
				}
			}
			out.insert( out.begin(), files.begin(), files.end() ); // (the project's own first: a cooked copy may be older)
			return out;
		} );
	}
	GDREGISTER_CLASS( cb::gd::CinderboxSkeleton );
	GDREGISTER_CLASS( cb::gd::CbPoseModifier );
	GDREGISTER_CLASS( cb::gd::CinderboxClient );
	// Character authoring: hit zones on bones, and the node that bakes a character for the game.
	GDREGISTER_CLASS( cb::gd::CbHitbox );
	GDREGISTER_CLASS( cb::gd::CbCharacter );
	GDREGISTER_CLASS( cb::gd::CbSocket );
	GDREGISTER_CLASS( cb::gd::CbAnimPack );
	GDREGISTER_CLASS( cb::gd::CbDirector );
	GDREGISTER_CLASS( cb::gd::CbReaction );
	GDREGISTER_CLASS( cb::gd::CbRules );
	GDREGISTER_CLASS( cb::gd::CbPrediction );
	GDREGISTER_CLASS( cb::gd::CbNames );
	GDREGISTER_CLASS( cb::gd::CbPackageFile );
	GDREGISTER_INTERNAL_CLASS( cb::gd::CbDrawnItem );
	GDREGISTER_INTERNAL_CLASS( cb::gd::CbPerson );
	GDREGISTER_CLASS( cb::gd::CbTrackPlayer );
	// Map authoring: inert marker nodes plus the baker they are baked with.
	GDREGISTER_CLASS( cb::gd::CbBody );
	GDREGISTER_CLASS( cb::gd::CbSpawn );
	GDREGISTER_CLASS( cb::gd::CbMap );
	GDREGISTER_CLASS( cb::gd::CbJoint );
	GDREGISTER_CLASS( cb::gd::CbEntity );
	// Effect bindings: data a mod ships to say what plays when.
	GDREGISTER_CLASS( cb::gd::CbItem );
	GDREGISTER_CLASS( cb::gd::CbViewCamera );
	GDREGISTER_CLASS( cb::gd::CbLinkLook );
	// Motions: what a mod adds to how players move, a rules sheet's blocks baked for the simulation.
	GDREGISTER_CLASS( cb::gd::CbMotionSet );
	// HUD nodes that read the mods' board.
	GDREGISTER_CLASS( cb::gd::CbFieldLabel );
	GDREGISTER_CLASS( cb::gd::CbFieldBinding );
	GDREGISTER_CLASS( cb::gd::CbList );
	GDREGISTER_CLASS( cb::gd::CbKey );
	GDREGISTER_CLASS( cb::gd::CbTextEntry );
	GDREGISTER_CLASS( cb::gd::CbTextLog );
	GDREGISTER_CLASS( cb::gd::CbClick );
	GDREGISTER_CLASS( cb::gd::CbDrag );
	GDREGISTER_CLASS( cb::gd::CbItemIcon );
	GDREGISTER_CLASS( cb::gd::CbPromptLabel );
	GDREGISTER_CLASS( cb::gd::CbPrompt );
	GDREGISTER_CLASS( cb::gd::CbWheel );
	GDREGISTER_CLASS( cb::gd::CbSeat );
}

void UninitializeCinderbox( ModuleInitializationLevel level )
{
	if ( level == MODULE_INITIALIZATION_LEVEL_SCENE )
	{
		cb::gd::cooked_looks::Clear(); // (its meshes and materials are Godot's)
	}
}

} // namespace

extern "C"
{
	GDExtensionBool GDE_EXPORT cinderbox_library_init( GDExtensionInterfaceGetProcAddress getProcAddress,
													   GDExtensionClassLibraryPtr library, GDExtensionInitialization* initialization )
	{
		GDExtensionBinding::InitObject init( getProcAddress, library, initialization );
		init.register_initializer( InitializeCinderbox );
		init.register_terminator( UninitializeCinderbox );
		init.set_minimum_library_initialization_level( MODULE_INITIALIZATION_LEVEL_SCENE );
		return init.init();
	}
}
