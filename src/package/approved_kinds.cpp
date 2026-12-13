#include "approved_kinds.h"

#include <map>
#include <sstream>
#include <utility>

namespace cb::package
{

namespace
{

constexpr uint8_t kAnywhere = kInHud | kDrawn;

// Every kind's.
const char* const kMostAnywhere = "font_size 512 minimum_font_size 512 maximum_font_size 512 outline_size 128 seed 4294967295";

const std::vector<ApprovedKind> kKinds = {
	// A HUD's layers and boxes.
	{ "Node", kAnywhere },
	{ "CanvasLayer", kInHud, "", "layer 49" }, // (the game's menus are on 50)
	{ "Control", kInHud },
	{ "Panel", kInHud },
	{ "PanelContainer", kInHud },
	{ "MarginContainer", kInHud },
	{ "CenterContainer", kInHud },
	{ "AspectRatioContainer", kInHud },
	{ "VBoxContainer", kInHud },
	{ "HBoxContainer", kInHud },
	{ "VFlowContainer", kInHud },
	{ "HFlowContainer", kInHud },
	{ "GridContainer", kInHud },
	{ "VSeparator", kInHud },
	{ "HSeparator", kInHud },
	// What it shows.
	{ "Label", kInHud, "tab_stops" },
	{ "ColorRect", kInHud },
	{ "TextureRect", kInHud },
	{ "NinePatchRect", kInHud },
	{ "ProgressBar", kInHud },
	{ "TextureProgressBar", kInHud },
	// Ours (cinderbox_hud.h, cinderbox_text.h, cinderbox_prompt.h).
	{ "CbFieldLabel", kInHud, "tab_stops" },
	{ "CbFieldBinding", kInHud },
	{ "CbList", kInHud },
	{ "CbKey", kInHud },
	{ "CbClick", kInHud },
	{ "CbDrag", kInHud },
	{ "CbItemIcon", kInHud },
	{ "CbPromptLabel", kInHud | kInLook },
	{ "CbTextLog", kInHud, "tab_stops" },
	{ "CbTextEntry", kInHud },
	{ "CbRules", kInHud | kInLook },
	// Their looks.
	{ "StyleBoxEmpty", kInHud },
	{ "StyleBoxFlat", kInHud },
	{ "StyleBoxLine", kInHud },
	{ "StyleBoxTexture", kInHud },
	{ "LabelSettings", kInHud, "", "stacked_outline_count 16 stacked_shadow_count 16 size 128 shadow_size 128" },
	{ "CanvasItemMaterial", kInHud },

	// An item's, an effect's, a character's.
	{ "Node3D", kDrawn },
	{ "Marker3D", kDrawn },
	{ "MeshInstance3D", kDrawn },
	{ "GPUParticles3D", kDrawn, "", "", "particles amount" },
	{ "OmniLight3D", kDrawn },
	{ "SpotLight3D", kDrawn },
	{ "Decal", kInLook }, // (a character's drawing knows neither)
	{ "Label3D", kInLook }, // (not a Sprite3D: out of the tree it draws nothing; a QuadMesh with its picture does)
	{ "BoneAttachment3D", kDrawn },
	{ "AnimationPlayer", kInHud | kInLook, "blend_times", "", "", "libraries/*" },
	{ "CbPrompt", kInLook },
	{ "CbLinkLook", kInLook },
	// A character's skeleton, how the pose drives it, and where it holds things.
	{ "Skeleton3D", kInCharacter, "", "", "", "bones/#/name" },
	{ "CinderboxSkeleton", kInCharacter },
	{ "CbSocket", kInCharacter },

	// Materials.
	{ "StandardMaterial3D", kDrawn },
	{ "ORMMaterial3D", kDrawn },
	{ "ShaderMaterial", kDrawn, "shader_parameter/*" },
	{ "Shader", kDrawn }, // (only the game's own, by its name)
	{ "ParticleProcessMaterial", kDrawn },
	// Meshes: Godot's shapes as they are said, any other's arrays (a mesh chunk).
	{ "ArrayMesh", kDrawn },
	{ "BoxMesh", kDrawn, "", "", "vertices subdivide_width subdivide_height subdivide_depth" },
	{ "SphereMesh", kDrawn, "", "", "vertices radial_segments rings" },
	{ "CapsuleMesh", kDrawn, "", "", "vertices radial_segments rings" },
	{ "CylinderMesh", kDrawn, "", "", "vertices radial_segments rings" },
	{ "PlaneMesh", kDrawn, "", "", "vertices subdivide_width subdivide_depth" },
	{ "QuadMesh", kDrawn, "", "", "vertices subdivide_width subdivide_depth" },
	{ "PrismMesh", kDrawn, "", "", "vertices subdivide_width subdivide_height subdivide_depth" },
	{ "TorusMesh", kDrawn, "", "", "vertices rings ring_segments" },
	{ "RibbonTrailMesh", kDrawn, "", "", "vertices sections section_segments" },
	{ "TubeTrailMesh", kDrawn, "", "", "vertices radial_steps sections section_rings" },
	{ "Skin", kDrawn, "", "bind_count 1024" },
	// Pictures and curves Godot makes.
	{ "Gradient", kAnywhere, "offsets colors" },
	{ "GradientTexture1D", kAnywhere, "", "width 4096", "pixels width" },
	{ "GradientTexture2D", kAnywhere, "", "width 2048 height 2048", "pixels width height" },
	{ "NoiseTexture2D", kAnywhere, "", "width 2048 height 2048", "pixels width height" },
	{ "FastNoiseLite", kAnywhere, "", "fractal_octaves 10 domain_warp_fractal_octaves 10" },
	{ "AtlasTexture", kAnywhere },
	{ "Curve", kDrawn, "_data _limits", "point_count 256" },
	{ "CurveTexture", kDrawn, "", "width 4096", "pixels width" },
	{ "CurveXYZTexture", kDrawn, "", "width 4096", "pixels width" },
	// What moves it: tracks of values and places, their paths inside the scene.
	{ "AnimationLibrary", kAnywhere, "_data" },
	{ "Animation", kAnywhere, "keys", "", "", "tracks/#/type" },

	// What the simulation's bakes read.
	{ "CbItem", kInLook, "", "", "", "", Treat::Place },
	{ "CbEntity", kInLook, "", "", "", "", Treat::Place },
	{ "CbBody", kInLook, "", "", "", "", Treat::Place },
	{ "CbCharacter", kInCharacter, "", "", "", "", Treat::Place },
	{ "Camera3D", kDrawn, "", "", "", "", Treat::Place }, // (eyes: where they are is baked)
	{ "CbViewCamera", kInLook, "", "", "", "", Treat::Place },
	{ "CollisionShape3D", kDrawn, "", "", "", "", Treat::Leave },
	{ "Area3D", kDrawn, "", "", "", "", Treat::Leave }, // (a sheet's region)
	{ "CbHitbox", kInCharacter, "", "", "", "", Treat::Leave },
	{ "CbMotionSet", kInLook, "", "", "", "", Treat::Leave },
	{ "CbJoint", kInLook, "", "", "", "", Treat::Leave },
	{ "CbWheel", kInLook, "", "", "", "", Treat::Leave },
	{ "CbSeat", kInLook, "", "", "", "", Treat::Leave },
	// (A character's animations: its bones' are clips, what else they move is kept with its look.)
	{ "AnimationPlayer", kInCharacter, "", "", "", "", Treat::Leave },
	{ "AnimationTree", kInCharacter, "", "", "", "", Treat::Leave },
};

// Whether `property` is `word`: its whole name, its last part ("keys": tracks/0/keys), or what starts as
// a "name/*" does.
bool Is( const std::string& word, const std::string& property )
{
	if ( word == property )
	{
		return true;
	}
	if ( word.size() > 2 && word.compare( word.size() - 2, 2, "/*" ) == 0 )
	{
		return property.compare( 0, word.size() - 1, word, 0, word.size() - 1 ) == 0;
	}
	const size_t slash = property.rfind( '/' );
	return slash != std::string::npos && property.compare( slash + 1, std::string::npos, word ) == 0;
}

} // namespace

uint8_t UseBit( SceneUse use )
{
	return uint8_t( 1u << ( uint8_t( use ) - 1 ) );
}

const std::vector<ApprovedKind>& ApprovedKinds()
{
	return kKinds;
}

const ApprovedKind* ApprovedFor( const std::string& name, SceneUse use )
{
	static const std::map<std::pair<std::string, uint8_t>, const ApprovedKind*> byName = [] {
		std::map<std::pair<std::string, uint8_t>, const ApprovedKind*> out;
		for ( const ApprovedKind& kind : kKinds )
		{
			for ( uint8_t bit = 1; bit != 0; bit = uint8_t( bit << 1 ) )
			{
				if ( kind.where & bit )
				{
					out[{ kind.name, bit }] = &kind;
				}
			}
		}
		return out;
	}();
	auto found = byName.find( { name, UseBit( use ) } );
	return found != byName.end() ? found->second : nullptr;
}

bool Lists( const char* words, const std::string& property )
{
	if ( words[0] == 0 )
	{
		return false;
	}
	std::istringstream in( words );
	for ( std::string word; in >> word; )
	{
		if ( Is( word, property ) )
		{
			return true;
		}
	}
	return false;
}

double MostOf( const ApprovedKind& kind, const std::string& property )
{
	for ( const char* limits : { kind.most, kMostAnywhere } )
	{
		if ( limits[0] == 0 )
		{
			continue;
		}
		std::istringstream in( limits );
		double most = 0.0;
		for ( std::string word; in >> word >> most; )
		{
			if ( Is( word, property ) )
			{
				return most;
			}
		}
	}
	return 0.0;
}

bool Grows( const ApprovedKind& kind, const std::string& property, int64_t entries )
{
	const std::string pattern = kind.grows;
	const size_t at = pattern.find( '#' );
	if ( at == std::string::npos )
	{
		return pattern.empty() == false && property.size() <= 128 && Is( pattern, property );
	}
	return entries < kMostEntries && property == pattern.substr( 0, at ) + std::to_string( entries ) + pattern.substr( at + 1 );
}

} // namespace cb::package
