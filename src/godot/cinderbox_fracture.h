#pragma once

// Cuts a breakable CbEntity's shape into irregular chunks (Voronoi cells): each a CbBody with a convex
// hull and a mesh of its own, the outside faces in the wall's own material and the cut faces in a darker
// one. Nothing here runs in a game.
//
// What is cut: the wall's BoxShape3D and ConvexPolygonShape3D children, each its share of the pieces by
// its size. A thin wall is cut through: every chunk goes from face to face. Thin is judged on all its
// shapes together, so a wall of several (one with windows: the boxes around them) is cut through even
// where one of its shapes alone is not thin (a sill as high as the wall is thick).
// The same settings always give the same chunks.

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/variant/string.hpp>

#include <vector>

namespace cb::gd
{

class CbBody;
class CbEntity;

// The chunks a wall was cut into (not under it yet: the caller's to place or free), or why not.
struct Chunks
{
	std::vector<CbBody*> pieces;
	godot::String error;
};

// `crowd` (0 to 1): the share of the chunks crowded around the focus (a child Node3D named FractureFocus,
// else the wall's centre): small there, big farther out. Each weighs by its size; the rest of what a body
// says is taken from a piece the wall had before, if any (else it rolls to a stop: 0.05).
Chunks CutIntoChunks( CbEntity* wall, int pieces, int64_t seed, double crowd );

// "Fracture" in the 3D toolbar, in every project with this extension, shown while one breakable CbEntity is
// selected: asks how many, which and how crowded, and puts the chunks in place of the wall's pieces, as one
// step the undo takes back. The settings are kept on the node (metadata "cinderbox_fracture").
class CbFracturePlugin : public godot::EditorPlugin
{
	GDCLASS( CbFracturePlugin, godot::EditorPlugin )

public:
	void _enter_tree() override;
	void _exit_tree() override;

protected:
	static void _bind_methods()
	{
	}

private:
	void OnSelected();
	void Ask();
	void Cut();
	static CbEntity* SelectedWall();

	godot::Button* m_button = nullptr;
	godot::ConfirmationDialog* m_dialog = nullptr;
	godot::SpinBox* m_count = nullptr;
	godot::SpinBox* m_seed = nullptr;
	godot::SpinBox* m_crowd = nullptr;
	godot::ObjectID m_wall; // the one asked about
};

} // namespace cb::gd
