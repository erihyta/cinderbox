#include "approved_kinds.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <sstream>
#include <utility>

namespace cb::package
{

namespace
{

constexpr uint8_t kAnywhere = kInHud | kInWorld;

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
	{ "CbPromptLabel", kInHud | kInLook | kInMap },
	{ "CbTextLog", kInHud, "tab_stops" },
	{ "CbTextEntry", kInHud },
	{ "CbRules", kInHud | kInLook | kInMap },
	// Their looks.
	{ "StyleBoxEmpty", kInHud },
	{ "StyleBoxFlat", kInHud },
	{ "StyleBoxLine", kInHud },
	{ "StyleBoxTexture", kInHud },
	{ "LabelSettings", kInHud, "", "stacked_outline_count 16 stacked_shadow_count 16 size 128 shadow_size 128" },
	{ "CanvasItemMaterial", kInHud },

	// An item's, an effect's, a character's, a map's.
	{ "Node3D", kInWorld },
	{ "Marker3D", kInWorld },
	{ "MeshInstance3D", kInWorld },
	{ "GPUParticles3D", kInWorld, "", "", "particles amount" },
	{ "OmniLight3D", kInWorld },
	{ "SpotLight3D", kInWorld },
	{ "Decal", kInLook | kInMap }, // (a character's drawing knows neither)
	{ "Label3D", kInLook | kInMap }, // (not a Sprite3D: out of the tree it draws nothing; a QuadMesh with its picture does)
	{ "BoneAttachment3D", kInWorld },
	{ "AnimationPlayer", kInHud | kInLook | kInMap, "blend_times", "", "", "libraries/*" },
	{ "CbPrompt", kInLook | kInMap },
	{ "CbLinkLook", kInLook },
	// A character's skeleton, how the pose drives it, and where it holds things.
	{ "Skeleton3D", kInCharacter | kInMap, "", "", "", "bones/#/name" },
	{ "CinderboxSkeleton", kInCharacter },
	{ "CbSocket", kInCharacter },

	// A map's alone: its sun, its sky and its fog, and what a level is built of.
	{ "DirectionalLight3D", kInMap },
	{ "WorldEnvironment", kInMap },
	{ "Environment", kInMap },
	{ "CameraAttributesPractical", kInMap },
	{ "Sky", kInMap },
	{ "ProceduralSkyMaterial", kInMap },
	{ "PhysicalSkyMaterial", kInMap },
	{ "PanoramaSkyMaterial", kInMap },
	{ "FogVolume", kInMap },
	{ "FogMaterial", kInMap },
	{ "ReflectionProbe", kInMap },
	{ "Sprite3D", kInMap },
	{ "GridMap", kInMap, "data", "data 3000000" },
	{ "MeshLibrary", kInMap, "", "", "", "item/?/name", Treat::Build, "category shapes navigation_mesh navigation_mesh_transform navigation_layers preview" },
	{ "MultiMeshInstance3D", kInMap },
	{ "MultiMesh", kInMap, "buffer", "instance_count 200000 visible_instance_count 200000 buffer 4000000" },
	{ "CSGCombiner3D", kInMap },
	{ "CSGBox3D", kInMap },
	{ "CSGSphere3D", kInMap },
	{ "CSGCylinder3D", kInMap },
	{ "CSGTorus3D", kInMap },
	{ "CSGMesh3D", kInMap },
	{ "CSGPolygon3D", kInMap, "polygon" },

	// Its terrain (Terrain3D: src/godot/terrain.h). Not its folder, its own collision, the editor's of it; nor a
	// shader of the modder's own.
	{ "Terrain3D", kInMap, "", "mesh_size 128 ocean_mesh_size 128", "", "", Treat::Build,
	  "data_directory region_size collision_mode collision_shape_size collision_radius collision_target collision_layer collision_mask collision_priority physics_material "
	  "clipmap_target light_target debug_level label_distance label_size save_16_bit free_editor_textures mouse_layer buffer_shader_override "
	  "buffer_shader_override_enabled" },
	{ "Terrain3DMaterial", kInMap, "_shader_parameters", "", "", "", Treat::Build,
	  "shader_override shader_override_enabled buffer_shader_override buffer_shader_override_enabled" },
	{ "Terrain3DAssets", kInMap, "mesh_list texture_list", "mesh_list 256 texture_list 32" },
	{ "Terrain3DTextureAsset", kInMap },
	{ "Terrain3DMeshAsset", kInMap },
	{ "Terrain3DRegion", kInMap, "instances", "", "", "", Treat::Build, "version edited deleted modified height_range" },
	{ "PackedScene", kInMap }, // (a plant's: a scene of its own in the package, of the kinds a map may have)

	// Materials.
	{ "StandardMaterial3D", kInWorld },
	{ "ORMMaterial3D", kInWorld },
	{ "ShaderMaterial", kInWorld, "shader_parameter/*" },
	{ "Shader", kInWorld }, // (only the game's own, by its name)
	{ "ParticleProcessMaterial", kInWorld },
	// Meshes: Godot's shapes as they are said, any other's arrays (a mesh chunk).
	{ "ArrayMesh", kInWorld },
	{ "BoxMesh", kInWorld, "", "", "vertices subdivide_width subdivide_height subdivide_depth" },
	{ "SphereMesh", kInWorld, "", "", "vertices radial_segments rings" },
	{ "CapsuleMesh", kInWorld, "", "", "vertices radial_segments rings" },
	{ "CylinderMesh", kInWorld, "", "", "vertices radial_segments rings" },
	{ "PlaneMesh", kInWorld, "", "", "vertices subdivide_width subdivide_depth" },
	{ "QuadMesh", kInWorld, "", "", "vertices subdivide_width subdivide_depth" },
	{ "PrismMesh", kInWorld, "", "", "vertices subdivide_width subdivide_height subdivide_depth" },
	{ "TorusMesh", kInWorld, "", "", "vertices rings ring_segments" },
	{ "RibbonTrailMesh", kInWorld, "", "", "vertices sections section_segments" },
	{ "TubeTrailMesh", kInWorld, "", "", "vertices radial_steps sections section_rings" },
	{ "Skin", kInWorld, "", "bind_count 1024" },
	// Pictures and curves Godot makes.
	{ "Gradient", kAnywhere, "offsets colors" },
	{ "GradientTexture1D", kAnywhere, "", "width 4096", "pixels width" },
	{ "GradientTexture2D", kAnywhere, "", "width 2048 height 2048", "pixels width height" },
	{ "NoiseTexture2D", kAnywhere, "", "width 2048 height 2048", "pixels width height" },
	{ "FastNoiseLite", kAnywhere, "", "fractal_octaves 10 domain_warp_fractal_octaves 10" },
	{ "AtlasTexture", kAnywhere },
	{ "Curve", kInWorld, "_data _limits", "point_count 256" },
	{ "CurveTexture", kInWorld, "", "width 4096", "pixels width" },
	{ "CurveXYZTexture", kInWorld, "", "width 4096", "pixels width" },
	// What moves it: tracks of values and places, their paths inside the scene.
	{ "AnimationLibrary", kAnywhere, "_data" },
	{ "Animation", kAnywhere, "keys", "", "", "tracks/#/type" },

	// What the simulation's bakes read.
	{ "CbItem", kInLook, "", "", "", "", Treat::Place },
	{ "CbEntity", kInLook | kInMap, "", "", "", "", Treat::Place },
	{ "CbBody", kInLook | kInMap, "", "", "", "", Treat::Place },
	{ "CbMap", kInMap, "", "", "", "", Treat::Place },
	{ "CbSpawn", kInMap, "", "", "", "", Treat::Place },
	{ "StaticBody3D", kInMap, "", "", "", "", Treat::Place }, // (a model's own, imported with it)
	{ "CbCharacter", kInCharacter, "", "", "", "", Treat::Place },
	{ "Camera3D", kInWorld, "", "", "", "", Treat::Place }, // (eyes: where they are is baked)
	{ "CbViewCamera", kInLook, "", "", "", "", Treat::Place },
	{ "CollisionShape3D", kInWorld, "", "", "", "", Treat::Leave },
	{ "Area3D", kInWorld, "", "", "", "", Treat::Leave }, // (a sheet's region)
	{ "CbHitbox", kInCharacter, "", "", "", "", Treat::Leave },
	{ "CbMotionSet", kInLook | kInMap, "", "", "", "", Treat::Leave },
	{ "CbJoint", kInLook | kInMap, "", "", "", "", Treat::Leave },
	{ "CbWheel", kInLook | kInMap, "", "", "", "", Treat::Leave },
	{ "CbSeat", kInLook | kInMap, "", "", "", "", Treat::Leave },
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
	return use == SceneUse::Part ? uint8_t( kInMap ) : uint8_t( 1u << ( uint8_t( use ) - 1 ) );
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

bool Dropped( const std::string& kind, const std::string& property )
{
	for ( const ApprovedKind& k : kKinds )
	{
		if ( k.drops[0] != 0 && kind == k.name )
		{
			return Lists( k.drops, property );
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
	if ( const size_t any = pattern.find( '?' ); any != std::string::npos )
	{
		// (Numbered as its maker left them, with gaps.)
		const std::string tail = pattern.substr( any + 1 );
		const size_t digits = property.size() > any + tail.size() ? property.size() - any - tail.size() : 0;
		return entries < kMostEntries && digits >= 1 && digits <= 4 && property.compare( 0, any, pattern, 0, any ) == 0 &&
			   property.compare( any + digits, std::string::npos, tail ) == 0 &&
			   std::all_of( property.begin() + std::ptrdiff_t( any ), property.begin() + std::ptrdiff_t( any + digits ), []( char c ) { return c >= '0' && c <= '9'; } ) &&
			   std::stoi( property.substr( any, digits ) ) < kMostEntries;
	}
	const size_t at = pattern.find( '#' );
	if ( at == std::string::npos )
	{
		return pattern.empty() == false && property.size() <= 128 && Is( pattern, property );
	}
	return entries < kMostEntries && property == pattern.substr( 0, at ) + std::to_string( entries ) + pattern.substr( at + 1 );
}

} // namespace cb::package
