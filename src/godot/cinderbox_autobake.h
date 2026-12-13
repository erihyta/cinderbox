#pragma once

// Bakes a character, or a mod's motions, when its scene is saved in the editor.
//
// The simulation poses bodies from baked files (ozz clips, the state machine, hitboxes), so a
// character edited in Godot has to be baked before the game shows the change. Saving the scene does
// it: when the saved scene's root is a CbCharacter (or a CbAnimPack), its bake runs. A bake that
// changes nothing writes nothing. The Bake button stays for what a scene save does not see (an
// animation saved to its own file), and packing an item bakes its characters again
// (tools/cook_mod.ps1), so a published package is never stale.
//
// A scene whose root is a CbMotionSet is baked the same way (cinderbox_motion.h), and the plugin
// gives it its inspector help.
//
// It also puts the Cinderbox nodes a mod is made of into the Favorites of the editor's Create New
// Node dialog, so they are one list on its left instead of a search each: once per project and
// per node (one taken out of the favorites stays out). And it gives every node a mod may use an orange
// icon (supported_nodes.h).

#include "cinderbox_motion.h"
#include "cinderbox_rules_editor.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/variant/string.hpp>

namespace cb::gd
{

class CbAutoBakePlugin : public godot::EditorPlugin
{
	GDCLASS( CbAutoBakePlugin, godot::EditorPlugin )

public:
	void _enter_tree() override;
	void _exit_tree() override;
	void on_scene_saved( const godot::String& path );
	void on_test_mod();
	void on_format_sheet();
	void _process( double delta ) override;

protected:
	static void _bind_methods();

private:
	void OfferNodes();
	// In a mod's client project (server_mods/<mod>/client of a checkout): a "Test mod" button in
	// the toolbar, which saves the scenes and runs tools/test_mod.ps1 for this mod (build, publish,
	// start the game hosting a server of its own).
	void OfferTest();
	godot::Button* m_testButton = nullptr;
	godot::String m_testScript;
	godot::String m_testMod;

	godot::Ref<CbMotionInspector> m_motionInspector;
	// Sheets in the script editor (M297.3): coloured, names offered, mistakes marked; and a Format
	// item in the Project menu's tools for the one open there.
	godot::Ref<CbRulesHighlighter> m_sheetHighlighter;

	// "First person": a picture beside the 3D view of what the holder of the item being edited
	// sees, while the item's Hold preview is on (CbItem::preview_view). It has a world of its own:
	// the arms, a copy of the item, a light and the eye, and nothing of the scene.
	void MakeViewPanel();
	godot::Control* m_viewPanel = nullptr;
	godot::SubViewport* m_viewPort = nullptr;
	godot::Camera3D* m_viewCamera = nullptr;
	godot::Node3D* m_viewArms = nullptr;
	godot::Node3D* m_viewHeld = nullptr;
};

} // namespace cb::gd
