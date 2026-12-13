#include "cinderbox_character.h"
#include "cooked_looks.h"
#include "scene_bake.h"
#include "look.h"

#include "cinderbox_track_player.h"
#include "cinderbox_skeleton.h"
#include "project_files.h"
#include "pose.h" // CinderboxSkeleton holds a PoseEvaluator

#include "anim_graph.h"
#include "anim_set.h"
#include "hitboxes.h"
#include "move_params.h"
#include "ragdoll.h"

#include "ozz/animation/offline/animation_builder.h"
#include "ozz/animation/offline/raw_animation.h"
#include "ozz/animation/offline/raw_skeleton.h"
#include "ozz/animation/offline/skeleton_builder.h"
#include "ozz/animation/runtime/animation.h"
#include "ozz/animation/runtime/skeleton.h"
#include "ozz/base/io/archive.h"
#include "ozz/base/io/stream.h"

#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_node_add2.hpp>
#include <godot_cpp/classes/animation_node_animation.hpp>
#include <godot_cpp/classes/animation_node_blend2.hpp>
#include <godot_cpp/classes/animation_node_blend_space1_d.hpp>
#include <godot_cpp/classes/animation_node_blend_space2d.hpp>
#include <godot_cpp/classes/animation_node_blend_tree.hpp>
#include <godot_cpp/classes/animation_node_one_shot.hpp>
#include <godot_cpp/classes/animation_node_state_machine.hpp>
#include <godot_cpp/classes/animation_node_state_machine_transition.hpp>
#include <godot_cpp/classes/animation_node_time_scale.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/animation_tree.hpp>
#include <godot_cpp/classes/bone_attachment3d.hpp>
#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/capsule_shape3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/skeleton_modifier3d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <charconv>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace godot;

namespace cb::gd
{

namespace
{

std::string Std( const String& s )
{
	return std::string( s.utf8().get_data() );
}

ozz::math::Transform ToOzz( const Transform3D& t )
{
	ozz::math::Transform out;
	Basis basis = t.basis;
	Vector3 scale = basis.get_scale();
	Quaternion q = basis.orthonormalized().get_rotation_quaternion();
	out.translation = ozz::math::Float3( float( t.origin.x ), float( t.origin.y ), float( t.origin.z ) );
	out.rotation = ozz::math::Quaternion( float( q.x ), float( q.y ), float( q.z ), float( q.w ) );
	out.scale = ozz::math::Float3( float( scale.x ), float( scale.y ), float( scale.z ) );
	return out;
}

template <typename T>
PackedByteArray Archive( const T& object )
{
	ozz::io::MemoryStream stream;
	{
		ozz::io::OArchive archive( &stream );
		archive << object;
	}
	PackedByteArray bytes;
	bytes.resize( int64_t( stream.Size() ) );
	stream.Seek( 0, ozz::io::Stream::kSet );
	stream.Read( bytes.ptrw(), size_t( bytes.size() ) );
	return bytes;
}

bool WriteFile( const String& path, const PackedByteArray& bytes, String& error )
{
	// A bake that changes nothing touches nothing: it runs on every save and every publish.
	if ( FileAccess::file_exists( path ) && FileAccess::get_file_as_bytes( path ) == bytes )
	{
		return true;
	}
	Ref<FileAccess> file = FileAccess::open( path, FileAccess::WRITE );
	if ( file.is_null() )
	{
		error = "cannot write " + path;
		return false;
	}
	file->store_buffer( bytes );
	return true;
}

bool WriteText( const String& path, const std::string& text, String& error )
{
	PackedByteArray bytes;
	bytes.resize( int64_t( text.size() ) );
	for ( size_t i = 0; i < text.size(); ++i )
	{
		bytes[int64_t( i )] = uint8_t( text[i] );
	}
	return WriteFile( path, bytes, error );
}

bool IsIdentity( const Transform3D& t )
{
	return t.origin.length() < 1e-4 && ( t.basis.get_column( 0 ) - Vector3( 1, 0, 0 ) ).length() < 1e-4 &&
		   ( t.basis.get_column( 1 ) - Vector3( 0, 1, 0 ) ).length() < 1e-4 &&
		   ( t.basis.get_column( 2 ) - Vector3( 0, 0, 1 ) ).length() < 1e-4;
}

// The transform of `node` relative to `ancestor`, through the tree (no need for either to be in a
// scene tree, unlike global transforms).
Transform3D RelativeTo( Node* node, Node* ancestor )
{
	Transform3D t;
	for ( Node* n = node; n != nullptr && n != ancestor; n = n->get_parent() )
	{
		if ( Node3D* n3 = Object::cast_to<Node3D>( n ) )
		{
			t = n3->get_transform() * t;
		}
	}
	return t;
}

void Collect( Node* node, std::vector<CbHitbox*>& out )
{
	if ( CbHitbox* h = Object::cast_to<CbHitbox>( node ) )
	{
		out.push_back( h );
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		Collect( node->get_child( i ), out );
	}
}

template <typename T>
T* FindFirst( Node* node )
{
	if ( T* t = Object::cast_to<T>( node ) )
	{
		return t;
	}
	for ( int i = 0; i < node->get_child_count(); ++i )
	{
		if ( T* t = FindFirst<T>( node->get_child( i ) ) )
		{
			return t;
		}
	}
	return nullptr;
}

} // namespace

// --- CbHitbox ---------------------------------------------------------------------------------------

void CbHitbox::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_zone", "zone" ), &CbHitbox::set_zone );
	ClassDB::bind_method( D_METHOD( "get_zone" ), &CbHitbox::get_zone );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "zone", PROPERTY_HINT_PLACEHOLDER_TEXT, "head, torso, arm, leg" ), "set_zone",
				  "get_zone" );
}

PackedStringArray CbHitbox::_get_configuration_warnings() const
{
	// Not a physics body's shape: the character bake reads it. So no CollisionObject3D warning.
	PackedStringArray warnings;
	bool underBone = false;
	for ( Node* n = get_parent(); n != nullptr; n = n->get_parent() )
	{
		underBone |= Object::cast_to<BoneAttachment3D>( n ) != nullptr;
	}
	if ( underBone == false )
	{
		warnings.push_back( "Put this hitbox under a BoneAttachment3D: it follows that bone." );
	}
	Ref<Shape3D> shape = get_shape();
	if ( shape.is_null() || ( Object::cast_to<SphereShape3D>( shape.ptr() ) == nullptr && Object::cast_to<CapsuleShape3D>( shape.ptr() ) == nullptr &&
							  Object::cast_to<BoxShape3D>( shape.ptr() ) == nullptr ) )
	{
		warnings.push_back( "Hitboxes are spheres, capsules or boxes." );
	}
	if ( m_zone.strip_edges().is_empty() || m_zone.contains( " " ) )
	{
		warnings.push_back( "The zone is one word, like head or torso." );
	}
	return warnings;
}

// --- CbSocket ---------------------------------------------------------------------------------------

void CbSocket::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_bone", "value" ), &CbSocket::set_bone );
	ClassDB::bind_method( D_METHOD( "get_bone" ), &CbSocket::get_bone );
	ADD_PROPERTY( PropertyInfo( Variant::STRING, "bone", PROPERTY_HINT_PLACEHOLDER_TEXT, "the parent BoneAttachment3D's" ), "set_bone",
				  "get_bone" );
}

PackedStringArray CbSocket::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( m_bone.is_empty() && Object::cast_to<BoneAttachment3D>( get_parent() ) == nullptr )
	{
		warnings.push_back( "Put the socket under a BoneAttachment3D, or name its bone." );
	}
	return warnings;
}

// --- CbAnimPack -------------------------------------------------------------------------------------

void CbAnimPack::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "set_replaces", "layers" ), &CbAnimPack::set_replaces );
	ClassDB::bind_method( D_METHOD( "get_replaces" ), &CbAnimPack::get_replaces );
	ADD_PROPERTY( PropertyInfo( Variant::PACKED_STRING_ARRAY, "replaces" ), "set_replaces", "get_replaces" );
}

PackedStringArray CbAnimPack::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( get_character_name().strip_edges().is_empty() )
	{
		warnings.push_back( "Name the pack (character_name): the server mod declares it by this name." );
	}
	if ( get_animation_tree_path().is_empty() )
	{
		warnings.push_back( "An animation pack is its AnimationTree: set animation_tree_path." );
	}
	return warnings;
}

// --- CbCharacter ------------------------------------------------------------------------------------

void CbCharacter::_bind_methods()
{
	ClassDB::bind_method( D_METHOD( "bake_to", "folder" ), &CbCharacter::bake_to );
	ClassDB::bind_method( D_METHOD( "bake" ), &CbCharacter::bake );
	ClassDB::bind_method( D_METHOD( "build_track_library" ), &CbCharacter::build_track_library );
	ClassDB::bind_method( D_METHOD( "describe_look" ), &CbCharacter::describe_look );
	ClassDB::bind_method( D_METHOD( "check_cooked_look" ), &CbCharacter::check_cooked_look );
	ClassDB::bind_method( D_METHOD( "get_bake_button" ), &CbCharacter::get_bake_button );

#define CB_PROP( type, name, hint, hintText )                                                                                          \
	ClassDB::bind_method( D_METHOD( "set_" #name, "value" ), &CbCharacter::set_##name );                                               \
	ClassDB::bind_method( D_METHOD( "get_" #name ), &CbCharacter::get_##name );                                                        \
	ADD_PROPERTY( PropertyInfo( type, #name, hint, hintText ), "set_" #name, "get_" #name );

	CB_PROP( Variant::STRING, character_name, PROPERTY_HINT_PLACEHOLDER_TEXT, "the item's name" )
	CB_PROP( Variant::NODE_PATH, skeleton_path, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Skeleton3D" )
	CB_PROP( Variant::NODE_PATH, animation_player_path, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AnimationPlayer" )
	ADD_GROUP( "Bake", "" );
	CB_PROP( Variant::FLOAT, sample_rate, PROPERTY_HINT_RANGE, "10,120,1,suffix:Hz" )
	CB_PROP( Variant::BOOL, lock_root_xz, PROPERTY_HINT_NONE, "" )
	CB_PROP( Variant::BOOL, turn_legs, PROPERTY_HINT_NONE, "" )
	CB_PROP( Variant::BOOL, face_forward, PROPERTY_HINT_NONE, "" )
	ADD_GROUP( "Camera", "" );
	CB_PROP( Variant::NODE_PATH, first_person_camera, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Camera3D" )
	CB_PROP( Variant::NODE_PATH, eye, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D" )
	ADD_GROUP( "State machine", "" );
	CB_PROP( Variant::NODE_PATH, animation_tree_path, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AnimationTree" )
	CB_PROP( Variant::DICTIONARY, graph_inputs, PROPERTY_HINT_DICTIONARY_TYPE, "String;String" )
	ADD_GROUP( "Movement", "" );
	CB_PROP( Variant::DICTIONARY, movement, PROPERTY_HINT_DICTIONARY_TYPE, "String;float" )
	ADD_GROUP( "Aim", "aim_" );
	CB_PROP( Variant::STRING, aim_chain, PROPERTY_HINT_PLACEHOLDER_TEXT, "UpperChest:0.3 RightUpperArm:1" )
	CB_PROP( Variant::STRING, aim_tip, PROPERTY_HINT_NONE, "" )
	CB_PROP( Variant::STRING, look_chain, PROPERTY_HINT_PLACEHOLDER_TEXT, "Spine:0.2 Chest:0.2 UpperChest:0.2 Neck:0.2 Head:0.2" )
#undef CB_PROP
	ADD_PROPERTY( PropertyInfo( Variant::CALLABLE, "bake_button", PROPERTY_HINT_TOOL_BUTTON, "Bake character,Save",
								PROPERTY_USAGE_EDITOR ),
				  "", "get_bake_button" );
}

Callable CbCharacter::get_bake_button()
{
	return Callable( this, "bake" );
}

PackedStringArray CbCharacter::_get_configuration_warnings() const
{
	PackedStringArray warnings;
	if ( m_name.strip_edges().is_empty() )
	{
		warnings.push_back( "Name the character: a server plays it by that name." );
	}
	String movement = MovementError();
	if ( movement.is_empty() == false )
	{
		warnings.push_back( movement );
	}
	return warnings;
}

String CbCharacter::MovementError() const
{
	Array names = m_movement.keys();
	for ( int i = 0; i < names.size(); ++i )
	{
		String name = String( names[i] ).strip_edges();
		int param = MoveParamByName( name.utf8().get_data() );
		if ( param < 0 )
		{
			String known;
			for ( int p = 0; p < kMoveParams; ++p )
			{
				known += String( p == 0 ? "" : ", " ) + MoveParamInfoOf( p ).name;
			}
			return "movement: \"" + name + "\" is not a movement parameter. They are: " + known + ".";
		}
		const MoveParamInfo& info = MoveParamInfoOf( param );
		double value = double( m_movement[names[i]] );
		if ( ( value >= double( info.min ) && value <= double( info.max ) ) == false )
		{
			return vformat( "movement: %s must be from %s to %s. %s", name, String::num( info.min ), String::num( info.max ),
							info.doc );
		}
	}
	return String();
}

namespace
{

// A number for graph.cfg: the shortest form that reads back as the same float, always with a '.'.
// A transition as baked: between two states of a layer (a nested machine's flattened in).
struct GraphOut
{
	std::string from;
	std::string to;
	int priority = 1;
	std::string xfade;
	std::string mode;
	std::string condition;
	std::string curve;
};

// How many steps a crossfade curve is sampled in.
constexpr int kFadeCurveSteps = 16;

std::string Num( double value )
{
	char buffer[32];
	auto end = std::to_chars( buffer, buffer + sizeof( buffer ), float( value ) ).ptr;
	return std::string( buffer, end );
}

bool Plain( const String& name )
{
	return name.is_empty() == false && name.contains( "\t" ) == false && name.contains( "\n" ) == false &&
		   name.contains( "=" ) == false && name.contains( "#" ) == false;
}

} // namespace

String CbCharacter::BakeGraph( AnimationTree* tree, AnimationPlayer* player, std::string& out, std::vector<String>& animations,
							   String& warnings ) const
{
	Ref<AnimationRootNode> root = tree->get_tree_root();
	if ( root.is_null() )
	{
		return "the AnimationTree has no tree root";
	}

	struct Layer
	{
		String name;
		Ref<AnimationNodeStateMachine> machine;
		String prefix; // its parameters' path under "parameters/"
		PackedStringArray mask;
		String weight;
		bool additive = false; // an Add2's, or a OneShot's in Add mix mode
		// A OneShot: no machine; the animation it plays once, and when.
		bool shot = false;
		String shotClip;
		bool shotBackward = false;
		String shotSpeed;
		double fadeIn = 0.0;
		double fadeOut = 0.0;
		String request;
	};
	std::vector<Layer> layers;

	auto input = [&]( String path ) -> String {
		if ( m_graphInputs.has( path ) )
		{
			return String( m_graphInputs[path] ).strip_edges();
		}
		return String();
	};

	if ( Ref<AnimationNodeStateMachine> machine = root; machine.is_valid() )
	{
		layers.push_back( { "FullBody", machine, "", {}, "" } );
	}
	else if ( Ref<AnimationNodeBlendTree> blendTree = root; blendTree.is_valid() )
	{
		// [node with the input, input index, node feeding it] * n
		Array connections = blendTree->get( "node_connections" );
		auto inputOf = [&]( String node, int index ) -> String {
			for ( int64_t i = 0; i + 2 < connections.size(); i += 3 )
			{
				if ( String( connections[i] ) == node && int( connections[i + 1] ) == index )
				{
					return String( connections[i + 2] );
				}
			}
			return String();
		};
		// From the output back: Blend2 nodes stack a state machine over what is below them.
		std::function<String( String )> walk = [&]( String name ) -> String {
			if ( name.is_empty() )
			{
				return "the blend tree's output is not connected";
			}
			Ref<AnimationNode> node = blendTree->get_node( name );
			if ( Ref<AnimationNodeStateMachine> machine = node; machine.is_valid() )
			{
				layers.push_back( { name, machine, name + "/", {}, "" } );
				return String();
			}
			// A node's bone filter, as a layer's mask.
			auto maskOf = [&]( Ref<AnimationNode> filtered, PackedStringArray& mask ) {
				if ( filtered->is_filter_enabled() )
				{
					Array filters = filtered->get( "filters" );
					for ( int64_t i = 0; i < filters.size(); ++i )
					{
						NodePath path = filters[i];
						String bone = path.get_concatenated_subnames();
						if ( bone.is_empty() == false )
						{
							mask.push_back( bone );
						}
					}
				}
			};
			if ( Ref<AnimationNodeOneShot> shot = node; shot.is_valid() )
			{
				// What is below it, then the animation it plays once over it (through a TimeScale).
				String problem = walk( inputOf( name, 0 ) );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
				Layer layer{ name, Ref<AnimationNodeStateMachine>(), name + "/", {}, "" };
				layer.shot = true;
				layer.additive = shot->get_mix_mode() == AnimationNodeOneShot::MIX_MODE_ADD;
				layer.fadeIn = shot->get_fadein_time();
				layer.fadeOut = shot->get_fadeout_time();
				layer.request = input( name + "/request" );
				if ( layer.request.is_empty() )
				{
					return "OneShot " + name + " needs a graph_inputs entry for " + name + "/request: when it plays (like \"attack\")";
				}
				String at = inputOf( name, 1 );
				Ref<AnimationNode> played = at.is_empty() ? Ref<AnimationNode>() : blendTree->get_node( at );
				if ( Ref<AnimationNodeTimeScale> scale = played; scale.is_valid() )
				{
					layer.shotSpeed = input( at + "/scale" );
					if ( layer.shotSpeed.is_empty() )
					{
						const Variant value = tree->get( "parameters/" + at + "/scale" );
						const double factor = value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT ? double( value ) : 1.0;
						layer.shotSpeed = factor == 1.0 ? String() : String( Num( factor ).c_str() );
					}
					at = inputOf( at, 0 );
					played = at.is_empty() ? Ref<AnimationNode>() : blendTree->get_node( at );
				}
				Ref<AnimationNodeAnimation> clip = played;
				if ( clip.is_null() )
				{
					return "OneShot " + name + ": its shot input must be an animation (through a TimeScale if it plays at another speed)";
				}
				layer.shotClip = clip->get_animation();
				layer.shotBackward = clip->get_play_mode() == AnimationNodeAnimation::PLAY_MODE_BACKWARD;
				if ( shot->has_autorestart() )
				{
					warnings += "OneShot " + name + ": autorestart is not baked (it plays when its request turns true); ";
				}
				if ( shot->get_fadein_curve().is_valid() || shot->get_fadeout_curve().is_valid() )
				{
					warnings += "OneShot " + name + ": its fade curves are not baked (it fades linearly); ";
				}
				maskOf( shot, layer.mask );
				layers.push_back( layer );
				return String();
			}
			if ( Ref<AnimationNodeAdd2> add = node; add.is_valid() )
			{
				String problem = walk( inputOf( name, 0 ) );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
				String overName = inputOf( name, 1 );
				Ref<AnimationNodeStateMachine> over = overName.is_empty() ? Ref<AnimationNode>() : blendTree->get_node( overName );
				if ( over.is_null() )
				{
					return "Add2 " + name + ": its add input must be a state machine";
				}
				Layer layer{ overName, over, overName + "/", {}, input( name + "/add_amount" ) };
				layer.additive = true;
				if ( layer.weight.is_empty() )
				{
					// Its amount as set in the tree (Godot's default is 0: nothing added).
					const Variant value = tree->get( "parameters/" + name + "/add_amount" );
					const double amount = value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT ? double( value ) : 0.0;
					layer.weight = String( Num( amount ).c_str() );
					if ( amount == 0.0 )
					{
						warnings += "Add2 " + name + " adds nothing: its add_amount is 0 and graph_inputs has no " + name + "/add_amount; ";
					}
				}
				maskOf( add, layer.mask );
				layers.push_back( layer );
				return String();
			}
			Ref<AnimationNodeBlend2> blend = node;
			if ( blend.is_null() )
			{
				return "blend tree node " + name + " is a " + node->get_class() +
					   "; the bake takes state machines layered with Blend2 or Add2 nodes, and OneShot nodes";
			}
			String problem = walk( inputOf( name, 0 ) );
			if ( problem.is_empty() == false )
			{
				return problem;
			}
			String overName = inputOf( name, 1 );
			Ref<AnimationNodeStateMachine> over = overName.is_empty() ? Ref<AnimationNode>() : blendTree->get_node( overName );
			if ( over.is_null() )
			{
				return "Blend2 " + name + ": its blend input must be a state machine";
			}
			Layer layer{ overName, over, overName + "/", {}, input( name + "/blend_amount" ) };
			if ( layer.weight.is_empty() && IsPack() == false )
			{
				warnings += "Blend2 " + name + " has no graph_inputs entry for " + name + "/blend_amount: the layer always plays; ";
			}
			if ( blend->is_filter_enabled() )
			{
				Array filters = blend->get( "filters" );
				for ( int64_t i = 0; i < filters.size(); ++i )
				{
					NodePath path = filters[i];
					String bone = path.get_concatenated_subnames();
					if ( bone.is_empty() == false )
					{
						layer.mask.push_back( bone );
					}
				}
			}
			layers.push_back( layer );
			return String();
		};
		String problem = walk( inputOf( "output", 0 ) );
		if ( problem.is_empty() == false )
		{
			return problem;
		}
	}
	else
	{
		return "the AnimationTree's root is a " + root->get_class() + "; use a state machine, or a blend tree of state machines";
	}
	if ( layers.size() > size_t( kLayerLimit ) )
	{
		return "at most " + String::num_int64( kLayerLimit ) + " state machine layers";
	}
	// A pack may show a whole tree and replace only some of its layers: the others are there to
	// see the pack's own over them in the editor, and are not baked.
	PackedStringArray only = ReplacedLayers();
	if ( only.is_empty() == false )
	{
		for ( int64_t i = 0; i < only.size(); ++i )
		{
			bool found = false;
			for ( const Layer& layer : layers )
			{
				found |= layer.name == only[i].strip_edges();
			}
			if ( found == false )
			{
				return "replaces names the layer '" + only[i] + "', which the AnimationTree does not have";
			}
		}
		std::vector<Layer> kept;
		for ( const Layer& layer : layers )
		{
			bool keep = false;
			for ( int64_t i = 0; i < only.size(); ++i )
			{
				keep |= layer.name == only[i].strip_edges();
			}
			if ( keep )
			{
				kept.push_back( layer );
			}
		}
		layers = std::move( kept );
	}

	// Expressions are checked here; the names in them are resolved against the server's mods later.
	ModSchema noMods;
	auto checkExpression = [&]( String text, String where ) -> String {
		AnimExpr expr;
		std::string error, ignored;
		if ( CompileAnimExpr( Std( text ), noMods, expr, error, ignored ) == false )
		{
			return where + ": " + String::utf8( error.c_str() );
		}
		if ( text.contains( "\t" ) || text.contains( "\n" ) )
		{
			return where + ": an expression is one line";
		}
		return String();
	};

	std::string body;
	auto useAnimation = [&]( const StringName& name ) -> String {
		String animation = name;
		if ( player->has_animation( animation ) == false )
		{
			return "the tree plays '" + animation + "', which the AnimationPlayer does not have";
		}
		if ( Plain( animation ) == false )
		{
			return "animation name '" + animation + "' cannot be baked (no '=', '#', tabs or new lines)";
		}
		if ( std::find( animations.begin(), animations.end(), animation ) == animations.end() )
		{
			animations.push_back( animation );
		}
		return String();
	};

	for ( Layer& layer : layers )
	{
		body += "layer\t" + Std( layer.name ) + "\n";
		if ( layer.mask.is_empty() == false )
		{
			body += "mask";
			for ( String bone : layer.mask )
			{
				body += "\t" + Std( bone );
			}
			body += "\n";
		}
		if ( layer.weight.is_empty() == false )
		{
			String problem = checkExpression( layer.weight, layer.name + " weight" );
			if ( problem.is_empty() == false )
			{
				return problem;
			}
			body += "weight\t" + Std( layer.weight ) + "\n";
		}
		if ( layer.additive )
		{
			body += "add\n";
		}
		if ( layer.shot )
		{
			// One state, played once on its request.
			for ( const String& expression : { layer.request, layer.shotSpeed } )
			{
				String problem = expression.is_empty() ? String() : checkExpression( expression, layer.name + ( expression == layer.request ? " request" : " speed" ) );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
			}
			String problem = useAnimation( layer.shotClip );
			if ( problem.is_empty() == false )
			{
				return layer.name + ": " + problem;
			}
			body += "shot\t" + Num( layer.fadeIn ) + "\t" + Num( layer.fadeOut ) + "\t" + Std( layer.request ) + "\n";
			body += "state\tShot\tclip\t" + Std( layer.shotClip ) + "\t" + ( layer.shotBackward ? "1" : "0" ) + "\n";
			if ( layer.shotSpeed.is_empty() == false )
			{
				body += "speed\t" + Std( layer.shotSpeed ) + "\n";
			}
			body += "start\tShot\n";
			continue;
		}

		// A machine's states, and its nested machines' flattened in under its name ("Sword/Slash"):
		// a transition into a nested machine goes to its start; one out of it leaves from each of its
		// states (At End: from where it reaches its End, on that transition's condition too).
		std::function<String( Ref<AnimationNodeStateMachine>, String, String, String&, std::vector<GraphOut>&, std::vector<GraphOut>&,
							  std::vector<std::string>& )>
			bakeMachine;
		bakeMachine = [&]( Ref<AnimationNodeStateMachine> machine, String paramPrefix, String namePrefix, String& start,
						   std::vector<GraphOut>& outs, std::vector<GraphOut>& ends, std::vector<std::string>& members ) -> String {
		TypedArray<StringName> names = machine->get_node_list();
		int states = 0;
		String first;
		std::map<std::string, std::string> entry;				// a node's state, or its machine's start
		std::map<std::string, std::vector<std::string>> inside; // a node's states (a nested machine's all)
		std::map<std::string, std::vector<GraphOut>> endsOf;	// where a nested machine reaches its End
		std::vector<GraphOut> deeper;							// nested machines' own transitions
		for ( int64_t i = 0; i < names.size(); ++i )
		{
			String name = String( StringName( names[i] ) );
			if ( name == "Start" || name == "End" )
			{
				continue;
			}
			if ( Plain( name ) == false )
			{
				return "state name '" + name + "' cannot be baked (no '=', '#', tabs or new lines)";
			}
			Ref<AnimationNode> node = machine->get_node( name );
			if ( Ref<AnimationNodeStateMachine> sub = node; sub.is_valid() )
			{
				if ( sub->get_state_machine_type() == AnimationNodeStateMachine::STATE_MACHINE_TYPE_GROUPED )
				{
					warnings += paramPrefix + name + ": a grouped state machine is baked as a nested one; ";
				}
				String subStart;
				std::vector<std::string> subStates;
				std::vector<GraphOut> subEnds;
				String problem = bakeMachine( sub, paramPrefix + name + "/", namePrefix + name + "/", subStart, deeper, subEnds, subStates );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
				entry[Std( name )] = Std( subStart );
				inside[Std( name )] = subStates;
				endsOf[Std( name )] = subEnds;
				members.insert( members.end(), subStates.begin(), subStates.end() );
				first = states == 0 ? subStart : first;
				++states;
				continue;
			}
			// Its parameters' path (a blend space's position), and how fast it plays: a state may be a
			// blend tree of one animation or blend space, through a TimeScale node, into its output.
			String param = paramPrefix + name;
			String speed;
			double speedFactor = 1.0;
			if ( Ref<AnimationNodeBlendTree> inner = node; inner.is_valid() )
			{
				Array links = inner->get( "node_connections" );
				auto feeding = [&]( String to ) -> String {
					for ( int64_t i = 0; i + 2 < links.size(); i += 3 )
					{
						if ( String( links[i] ) == to && int( links[i + 1] ) == 0 )
						{
							return String( links[i + 2] );
						}
					}
					return String();
				};
				String at = feeding( "output" );
				Ref<AnimationNode> playing = at.is_empty() ? Ref<AnimationNode>() : inner->get_node( at );
				if ( Ref<AnimationNodeTimeScale> scale = playing; scale.is_valid() )
				{
					const String path = param + "/" + at + "/scale";
					speed = input( path );
					if ( speed.is_empty() )
					{
						const Variant value = tree->get( "parameters/" + path );
						speedFactor = value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT ? double( value ) : 1.0;
					}
					at = feeding( at );
					playing = at.is_empty() ? Ref<AnimationNode>() : inner->get_node( at );
				}
				if ( Ref<AnimationNodeAnimation>( playing ).is_null() && Ref<AnimationNodeBlendSpace1D>( playing ).is_null() &&
					 Ref<AnimationNodeBlendSpace2D>( playing ).is_null() )
				{
					return param + ": a state's blend tree is one animation or blend space, through a TimeScale node if it plays at another speed, into its output";
				}
				param += "/" + at;
				node = playing;
			}
			if ( Ref<AnimationNodeAnimation> clip = node; clip.is_valid() )
			{
				String problem = useAnimation( clip->get_animation() );
				if ( problem.is_empty() == false )
				{
					return layer.name + "/" + name + ": " + problem;
				}
				if ( clip->is_using_custom_timeline() )
				{
					// A custom timeline stretched: the clip plays in the timeline's length.
					const double length = player->get_animation( clip->get_animation() )->get_length();
					if ( clip->is_stretching_time_scale() && clip->get_timeline_length() > 0.0 )
					{
						speedFactor *= length / clip->get_timeline_length();
					}
					else
					{
						warnings += param + ": only a stretched custom timeline is baked (its speed); ";
					}
					if ( clip->get_start_offset() != 0.0 )
					{
						warnings += param + ": the custom timeline's start offset is not baked; ";
					}
				}
				bool backward = clip->get_play_mode() == AnimationNodeAnimation::PLAY_MODE_BACKWARD;
				body += "state\t" + Std( namePrefix + name ) + "\tclip\t" + Std( String( clip->get_animation() ) ) + "\t" + ( backward ? "1" : "0" ) + "\n";
			}
			else if ( Ref<AnimationNodeBlendSpace1D> space = node; space.is_valid() )
			{
				String driver = input( param + "/blend_position" );
				if ( driver.is_empty() )
				{
					driver = input( name + "/blend_position" );
				}
				if ( driver.is_empty() )
				{
					return "blend space " + paramPrefix + name + " needs a graph_inputs entry for " + paramPrefix + name +
						   "/blend_position (like \"speed\")";
				}
				String problem = checkExpression( driver, paramPrefix + name + "/blend_position" );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
				body += "state\t" + Std( namePrefix + name ) + "\tblend\t" + Std( driver ) + "\n";
				if ( space->get_blend_point_count() == 0 )
				{
					return "blend space " + paramPrefix + name + " has no points";
				}
				for ( int p = 0; p < space->get_blend_point_count(); ++p )
				{
					Ref<AnimationNodeAnimation> point = space->get_blend_point_node( p );
					if ( point.is_null() )
					{
						return "blend space " + paramPrefix + name + ": its points must be animations";
					}
					problem = useAnimation( point->get_animation() );
					if ( problem.is_empty() == false )
					{
						return paramPrefix + name + ": " + problem;
					}
					bool backward = point->get_play_mode() == AnimationNodeAnimation::PLAY_MODE_BACKWARD;
					body += "point\t" + Num( space->get_blend_point_position( p ) ) + "\t" + Std( String( point->get_animation() ) ) +
							"\t" + ( backward ? "1" : "0" ) + "\n";
				}
			}
			else if ( Ref<AnimationNodeBlendSpace2D> plane = node; plane.is_valid() )
			{
				// Two expressions, "x, y" (the blend position is a Vector2).
				String driver = input( param + "/blend_position" );
				if ( driver.is_empty() )
				{
					driver = input( name + "/blend_position" );
				}
				int comma = -1, depth = 0;
				for ( int i = 0; i < driver.length() && comma < 0; ++i )
				{
					char32_t c = driver[i];
					depth += c == '(' ? 1 : c == ')' ? -1 : 0;
					comma = ( c == ',' && depth == 0 ) ? i : -1;
				}
				if ( comma < 0 )
				{
					return "2D blend space " + paramPrefix + name + " needs a graph_inputs entry for " + paramPrefix + name +
						   "/blend_position with two expressions, x and y (like \"move_right, move_forward\")";
				}
				String x = driver.substr( 0, comma ).strip_edges();
				String y = driver.substr( comma + 1 ).strip_edges();
				String problem = checkExpression( x, paramPrefix + name + "/blend_position x" );
				if ( problem.is_empty() )
				{
					problem = checkExpression( y, paramPrefix + name + "/blend_position y" );
				}
				if ( problem.is_empty() == false )
				{
					return problem;
				}
				if ( plane->get_blend_point_count() == 0 )
				{
					return "2D blend space " + paramPrefix + name + " has no points";
				}
				if ( plane->get_blend_mode() != AnimationNodeBlendSpace2D::BLEND_MODE_INTERPOLATED )
				{
					warnings += paramPrefix + name + ": only the interpolated blend mode is baked; ";
				}
				body += "state\t" + Std( namePrefix + name ) + "\tblend2d\t" + Std( x ) + "\t" + Std( y ) + "\n";
				for ( int p = 0; p < plane->get_blend_point_count(); ++p )
				{
					Ref<AnimationNodeAnimation> point = plane->get_blend_point_node( p );
					if ( point.is_null() )
					{
						return "2D blend space " + paramPrefix + name + ": its points must be animations";
					}
					problem = useAnimation( point->get_animation() );
					if ( problem.is_empty() == false )
					{
						return paramPrefix + name + ": " + problem;
					}
					Vector2 at = plane->get_blend_point_position( p );
					bool backward = point->get_play_mode() == AnimationNodeAnimation::PLAY_MODE_BACKWARD;
					body += "point2\t" + Num( at.x ) + "\t" + Num( at.y ) + "\t" + Std( String( point->get_animation() ) ) + "\t" +
							( backward ? "1" : "0" ) + "\n";
				}
				if ( plane->get_auto_triangles() )
				{
					// What Godot computes for auto triangles (it does so in a deferred call, which a
					// script that builds the space and bakes at once never sees run).
					PackedVector2Array positions;
					for ( int p = 0; p < plane->get_blend_point_count(); ++p )
					{
						positions.push_back( plane->get_blend_point_position( p ) );
					}
					PackedInt32Array corners = Geometry2D::get_singleton()->triangulate_delaunay( positions );
					for ( int64_t i = 0; i + 2 < corners.size(); i += 3 )
					{
						body += "triangle\t" + std::to_string( corners[i] ) + "\t" + std::to_string( corners[i + 1] ) + "\t" +
								std::to_string( corners[i + 2] ) + "\n";
					}
				}
				else
				{
					for ( int t = 0; t < plane->get_triangle_count(); ++t )
					{
						body += "triangle\t" + std::to_string( plane->get_triangle_point( t, 0 ) ) + "\t" +
								std::to_string( plane->get_triangle_point( t, 1 ) ) + "\t" + std::to_string( plane->get_triangle_point( t, 2 ) ) + "\n";
					}
				}
			}
			else
			{
				return paramPrefix + name + " is a " + node->get_class() +
					   "; states are animations, 1D and 2D blend spaces, or a blend tree of one (nested machines are not baked yet)";
			}
			if ( speedFactor < 0.0 )
			{
				warnings += param + ": a negative speed plays as 0 (stopped); ";
			}
			if ( speed.is_empty() == false || speedFactor != 1.0 )
			{
				String text = speed.is_empty() ? String( Num( speedFactor ).c_str() )
											   : speedFactor == 1.0 ? speed : "(" + speed + ") * " + String( Num( speedFactor ).c_str() );
				String problem = checkExpression( text, param + " speed" );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
				body += "speed\t" + Std( text ) + "\n";
			}
			if ( states == 0 )
			{
				first = namePrefix + name;
			}
			entry[Std( name )] = Std( namePrefix + name );
			inside[Std( name )] = { Std( namePrefix + name ) };
			members.push_back( Std( namePrefix + name ) );
			++states;
		}
		if ( states == 0 )
		{
			return "state machine " + ( paramPrefix.is_empty() ? layer.name : paramPrefix ) + " has no states";
		}

		for ( int t = 0; t < machine->get_transition_count(); ++t )
		{
			String from = String( machine->get_transition_from( t ) );
			String to = String( machine->get_transition_to( t ) );
			Ref<AnimationNodeStateMachineTransition> transition = machine->get_transition( t );
			if ( from == "Start" )
			{
				start = entry.count( Std( to ) ) ? String::utf8( entry[Std( to )].c_str() ) : to;
				continue;
			}
			String where = paramPrefix + from + " -> " + to;
			switch ( transition->get_advance_mode() )
			{
				case AnimationNodeStateMachineTransition::ADVANCE_MODE_AUTO:
					break;
				case AnimationNodeStateMachineTransition::ADVANCE_MODE_ENABLED:
					warnings += where + " advances only by travel(), which the game does not call: set it to Auto; ";
					continue;
				default:
					continue;
			}
			String condition = String( transition->get_advance_condition() ).strip_edges();
			String expression = transition->get_advance_expression().strip_edges();
			String combined = condition;
			if ( expression.is_empty() == false )
			{
				combined = condition.is_empty() ? expression : "(" + condition + ") and (" + expression + ")";
			}
			if ( combined.is_empty() == false )
			{
				String problem = checkExpression( combined, where );
				if ( problem.is_empty() == false )
				{
					return problem;
				}
			}
			const char* mode = "immediate";
			switch ( transition->get_switch_mode() )
			{
				case AnimationNodeStateMachineTransition::SWITCH_MODE_AT_END:
					mode = "at_end";
					break;
				case AnimationNodeStateMachineTransition::SWITCH_MODE_SYNC:
					warnings += where + ": Sync switching is baked as Immediate; ";
					break;
				default:
					break;
			}
			// The crossfade's curve, sampled (how far the new state has faded in).
			std::string curve;
			if ( Ref<Curve> shape = transition->get_xfade_curve(); shape.is_valid() )
			{
				for ( int i = 0; i <= kFadeCurveSteps; ++i )
				{
					curve += ( i > 0 ? "," : "" ) + Num( double( shape->sample( float( i ) / float( kFadeCurveSteps ) ) ) );
				}
			}
			const GraphOut made{ "", "", transition->get_priority(), Num( transition->get_xfade_time() ), mode, Std( combined ), curve };
			auto both = []( const std::string& x, const std::string& y ) {
				return x.empty() ? y : y.empty() ? x : "(" + x + ") and (" + y + ")";
			};
			const std::string source = Std( from );
			const std::vector<std::string> sources = inside[source];
			if ( to == "End" )
			{
				// This machine ends here: its parent's At End ways out leave from these states.
				for ( const std::string& state : sources )
				{
					GraphOut end = made;
					end.from = state;
					ends.push_back( end );
				}
				continue;
			}
			if ( entry.count( Std( to ) ) == 0 || sources.empty() )
			{
				continue; // (not a state of this machine)
			}
			const std::string target = entry[Std( to )];
			if ( endsOf.count( source ) && made.mode == "at_end" )
			{
				// Out of a nested machine at its end: from where it reaches its End, on both conditions.
				if ( endsOf[source].empty() )
				{
					warnings += where + ": the nested machine never reaches its End, so this At End transition never runs; ";
				}
				for ( const GraphOut& end : endsOf[source] )
				{
					outs.push_back( { end.from, target, made.priority, made.xfade, end.mode, both( end.condition, made.condition ), made.curve } );
				}
				continue;
			}
			for ( const std::string& state : sources )
			{
				GraphOut way = made;
				way.from = state;
				way.to = target;
				outs.push_back( way );
			}
		}
		if ( start.is_empty() )
		{
			warnings += "state machine " + ( paramPrefix.is_empty() ? layer.name : paramPrefix ) + " has no transition from Start: it starts in " +
						first + "; ";
			start = first;
		}
		// A machine's own ways out are tried before its nested machines' (on equal priorities).
		outs.insert( outs.end(), deeper.begin(), deeper.end() );
		return String();
		};

		String start;
		std::vector<GraphOut> outs, ends;
		std::vector<std::string> members;
		String problem = bakeMachine( layer.machine, layer.prefix, "", start, outs, ends, members );
		if ( problem.is_empty() == false )
		{
			return problem;
		}
		if ( ends.empty() == false )
		{
			warnings += "state machine " + layer.name + ": transitions to End are not baked; ";
		}
		for ( const GraphOut& o : outs )
		{
			body += "transition\t" + o.from + "\t" + o.to + "\t" + std::to_string( o.priority ) + "\t" + o.xfade + "\t" + o.mode + "\t1\t" +
					o.condition + ( o.curve.empty() ? "" : "\t" + o.curve ) + "\n";
		}
		body += "start\t" + Std( start ) + "\n";
	}

	out = "cinderbox_graph\t1\n# Baked from the AnimationTree by CbCharacter. Edit the tree and bake again.\n";
	for ( String name : animations )
	{
		Ref<Animation> animation = player->get_animation( name );
		Animation::LoopMode loop = animation->get_loop_mode();
		if ( loop == Animation::LOOP_PINGPONG )
		{
			warnings += "animation " + name + " loops ping-pong; it is baked as a plain loop; ";
		}
		out += "clip\t" + Std( name ) + "\t" + Num( animation->get_length() ) + "\t" + ( loop != Animation::LOOP_NONE ? "1" : "0" ) + "\n";
		PackedStringArray markers = animation->get_marker_names();
		for ( String marker : markers )
		{
			if ( Plain( marker ) == false )
			{
				return "marker '" + marker + "' on " + name + " cannot be baked (no '=', '#', tabs or new lines)";
			}
			out += "marker\t" + Std( name ) + "\t" + Num( animation->get_marker_time( marker ) ) + "\t" + Std( marker ) + "\n";
		}
	}
	out += body;

	// The whole file must load the way the game will load it.
	std::string error, ignored;
	if ( CompileAnimGraph( out, noMods, error, ignored ) == nullptr )
	{
		return "the baked state machine does not load: " + String::utf8( error.c_str() );
	}
	return String();
}

void CbCharacter::bake()
{
	Dictionary result = bake_to( String() );
	if ( bool( result["ok"] ) )
	{
		UtilityFunctions::print( "Baked character ", m_name, " into ", result["folder"], ": ", result["joints"], " joints, ",
								 result["clips"], " clips, ", result["hitboxes"], " hitboxes" );
		if ( String( result["warnings"] ).is_empty() == false )
		{
			UtilityFunctions::push_warning( "Character bake: ", result["warnings"] );
		}
	}
	else
	{
		UtilityFunctions::push_error( "Character bake failed: ", result["error"] );
	}
}

Dictionary CbCharacter::check_cooked_look()
{
	std::shared_ptr<const anim::AnimSet> procedural = anim::AnimSet::CreateProcedural();
	std::shared_ptr<CharacterLook> scene = CharacterLook::FromNodes( this, *procedural );
	Dictionary out;
	LeftOut left;
	String why;
	Besides besides;
	if ( scene != nullptr && scene->Tracks().is_valid() )
	{
		besides.emplace_back( "tracks", scene->Tracks() );
	}
	Node* built = Rebuilt( this, "res://character.tscn", cb::package::SceneUse::Character, left, why, nullptr, besides );
	out["error"] = why;
	out["not_shown"] = left.said;
	if ( built != nullptr )
	{
		out["differences"] = CompareBaked( this, built, cb::package::SceneUse::Character, left );
		// What the game makes of it: as many meshes, sockets, effects and tracks as of the scene.
		std::shared_ptr<CharacterLook> look = CharacterLook::FromNodes( built, *procedural );
		out["same_look"] = look != nullptr && scene != nullptr && look->Meshes().size() == scene->Meshes().size() && look->Bones().size() == scene->Bones().size() &&
						   look->Sockets().size() == scene->Sockets().size() && look->Effects().size() == scene->Effects().size() &&
						   look->Tracks().is_valid() == scene->Tracks().is_valid();
		memdelete( built );
	}
	return out;
}

Dictionary CbCharacter::describe_look()
{
	Dictionary out;
	std::shared_ptr<const anim::AnimSet> procedural = anim::AnimSet::CreateProcedural();
	std::shared_ptr<CharacterLook> look = CharacterLook::FromNodes( this, *procedural );
	if ( look == nullptr )
	{
		return out;
	}
	int64_t skinned = 0;
	for ( const CharacterLook::Mesh& mesh : look->Meshes() )
	{
		skinned += mesh.skinned ? 1 : 0;
	}
	out["meshes"] = int64_t( look->Meshes().size() );
	out["skinned"] = skinned;
	PackedStringArray effects, sockets, tracks;
	for ( const CharacterLook::Effect& effect : look->Effects() )
	{
		effects.push_back( effect.name );
	}
	for ( const CharacterLook::Socket& socket : look->Sockets() )
	{
		sockets.push_back( socket.name );
	}
	if ( look->Tracks().is_valid() )
	{
		TypedArray<StringName> names = look->Tracks()->get_animation_list();
		for ( int64_t a = 0; a < names.size(); ++a )
		{
			Ref<Animation> animation = look->Tracks()->get_animation( names[a] );
			for ( int32_t t = 0; t < animation->get_track_count(); ++t )
			{
				tracks.push_back( String( names[a] ) + ": " + String( animation->track_get_path( t ) ) );
			}
		}
	}
	out["effects"] = effects;
	out["sockets"] = sockets;
	out["tracks"] = tracks;
	out["not_drawn"] = look->NotDrawn();
	return out;
}

Ref<AnimationLibrary> CbCharacter::build_track_library()
{
	Ref<AnimationLibrary> library;
	library.instantiate();
	Skeleton3D* skeleton = m_skeleton.is_empty() ? FindFirst<Skeleton3D>( this ) : Object::cast_to<Skeleton3D>( get_node_or_null( m_skeleton ) );
	AnimationPlayer* player =
		m_player.is_empty() ? FindFirst<AnimationPlayer>( this ) : Object::cast_to<AnimationPlayer>( get_node_or_null( m_player ) );
	if ( player == nullptr )
	{
		return library;
	}
	Node* animationRoot = player->get_node_or_null( player->get_root_node() );
	// A copy of the animation without its bone tracks (a track is a bone track when it moves a bone
	// of the skeleton: those are the pose's, baked to ozz). Animations that are bones only add nothing.
	auto add = [&]( const String& animationName, const String& clipName ) {
		if ( animationName.is_empty() || player->has_animation( animationName ) == false || library->has_animation( clipName ) )
		{
			return;
		}
		Ref<Animation> source = player->get_animation( animationName );
		Ref<Animation> rest;
		for ( int t = 0; t < source->get_track_count(); ++t )
		{
			Animation::TrackType type = source->track_get_type( t );
			bool transform = type == Animation::TYPE_POSITION_3D || type == Animation::TYPE_ROTATION_3D || type == Animation::TYPE_SCALE_3D;
			String path = String( source->track_get_path( t ) );
			int colon = path.find( ":" );
			Node* target = animationRoot != nullptr && colon >= 0 ? animationRoot->get_node_or_null( NodePath( path.substr( 0, colon ) ) ) : nullptr;
			if ( transform && target == skeleton && skeleton != nullptr )
			{
				continue;
			}
			if ( rest.is_null() )
			{
				rest.instantiate();
				rest->set_length( source->get_length() );
				rest->set_loop_mode( source->get_loop_mode() );
				rest->set_step( source->get_step() );
			}
			source->copy_track( t, rest );
		}
		if ( rest.is_valid() )
		{
			library->add_animation( clipName, rest );
		}
	};

	// The state machine plays animations by their own names; RESET (from whichever library has it)
	// is what a channel returns to when its clip has nothing to say.
	PackedStringArray names = player->get_animation_list();
	for ( const String& animationName : names )
	{
		bool reset = animationName == "RESET" || animationName.ends_with( "/RESET" );
		add( animationName, reset ? String( "RESET" ) : TrackClipName( animationName ) );
	}
	return library;
}

Node3D* CbCharacter::FindEye( bool& camera, String& warnings ) const
{
	camera = false;
	if ( m_firstPersonCamera.is_empty() == false )
	{
		auto* found = Object::cast_to<Camera3D>( get_node_or_null( m_firstPersonCamera ) );
		if ( found != nullptr )
		{
			camera = true;
			return found;
		}
		warnings += "first_person_camera " + String( m_firstPersonCamera ) + " is not a Camera3D; ";
	}
	else
	{
		TypedArray<Node> cameras = find_children( "*", "Camera3D", true, false );
		if ( cameras.size() == 1 )
		{
			camera = true;
			return Object::cast_to<Camera3D>( cameras[0] );
		}
		if ( cameras.size() > 1 )
		{
			warnings += "several Camera3D nodes: first_person_camera says which is at its eyes; ";
		}
	}
	if ( m_eye.is_empty() == false )
	{
		auto* found = Object::cast_to<Node3D>( get_node_or_null( m_eye ) );
		if ( found == nullptr )
		{
			warnings += "eye " + String( m_eye ) + " is not a Node3D; ";
		}
		return found;
	}
	return Object::cast_to<Node3D>( find_child( "Eye", true, false ) );
}

Dictionary CbCharacter::bake_to( const String& requestedFolder )
{
	Dictionary result;
	result["ok"] = false;
	String warnings;
	auto fail = [&]( const String& error ) {
		result["error"] = error;
		return result;
	};

	if ( String movement = MovementError(); movement.is_empty() == false )
	{
		return fail( movement );
	}
	String name = m_name.strip_edges();
	if ( name.is_empty() || name.contains( "/" ) || name.contains( " " ) )
	{
		return fail( "character_name must be one word (the item's name)" );
	}
	// In the mod's baked folder; the game's own characters, beside their scenes (the server's build and
	// the exported game read them there).
	String folder = requestedFolder;
	if ( folder.is_empty() )
	{
		const String own = "res://characters/" + name + "/";
		folder = IsPack() ? BakedFile( "anim/" + name ) : get_scene_file_path() == own + String( "character.tscn" ) ? own : BakedFile( "characters/" + name );
	}
	if ( folder.ends_with( "/" ) == false )
	{
		folder += "/";
	}

	Skeleton3D* skeleton = m_skeleton.is_empty() ? FindFirst<Skeleton3D>( this ) : Object::cast_to<Skeleton3D>( get_node_or_null( m_skeleton ) );
	if ( skeleton == nullptr )
	{
		return fail( "no Skeleton3D (set skeleton_path)" );
	}
	AnimationPlayer* player =
		m_player.is_empty() ? FindFirst<AnimationPlayer>( this ) : Object::cast_to<AnimationPlayer>( get_node_or_null( m_player ) );
	if ( player == nullptr )
	{
		return fail( "no AnimationPlayer (set animation_player_path)" );
	}
	// The simulation places the skeleton's space at the character's feet, facing +Z; the scene must
	// agree, or hitboxes would sit away from the mesh.
	if ( IsIdentity( RelativeTo( skeleton, this ) ) == false )
	{
		return fail( "the Skeleton3D must sit at the character's origin, unrotated and unscaled (reset the nodes above it, or "
					 "import with Apply Root Scale / Apply Node Transforms)" );
	}

	// --- Skeleton: the rest pose, hierarchy and names as they are.
	using namespace ozz::animation::offline;
	RawSkeleton raw;
	std::function<void( int, RawSkeleton::Joint& )> fill = [&]( int bone, RawSkeleton::Joint& joint ) {
		joint.name = Std( skeleton->get_bone_name( bone ) ).c_str();
		joint.transform = ToOzz( skeleton->get_bone_rest( bone ) );
		PackedInt32Array children = skeleton->get_bone_children( bone );
		joint.children.resize( size_t( children.size() ) );
		for ( int64_t c = 0; c < children.size(); ++c )
		{
			fill( children[c], joint.children[size_t( c )] );
		}
	};
	PackedInt32Array roots = skeleton->get_parentless_bones();
	raw.roots.resize( size_t( roots.size() ) );
	for ( int64_t r = 0; r < roots.size(); ++r )
	{
		fill( roots[r], raw.roots[size_t( r )] );
	}
	if ( raw.Validate() == false )
	{
		return fail( "the skeleton is not valid for ozz (too many bones?)" );
	}
	ozz::unique_ptr<ozz::animation::Skeleton> built = SkeletonBuilder()( raw );
	if ( built == nullptr )
	{
		return fail( "ozz could not build the skeleton" );
	}
	const int joints = built->num_joints();
	std::vector<int> boneOf( size_t( joints ), -1 ); // ozz joint -> Godot bone
	for ( int j = 0; j < joints; ++j )
	{
		boneOf[size_t( j )] = skeleton->find_bone( String::utf8( built->joint_names()[size_t( j )] ) );
	}
	// A skeleton of any bone names bakes. A humanoid (SkeletonProfileHumanoid's names, as Godot's
	// retargeting gives them) also gets what is a humanoid's: the ragdoll, and packs that fit by
	// those names. One with some of them and not the rest most likely lost them in the import.
	int humanoidBones = 0;
	const int humanoidNeeded = int( sizeof( ragdoll::kParts ) / sizeof( ragdoll::kParts[0] ) );
	String missing;
	for ( const ragdoll::PartDef& part : ragdoll::kParts )
	{
		if ( skeleton->find_bone( part.rigJoint ) >= 0 )
		{
			++humanoidBones;
		}
		else
		{
			missing += String( missing.is_empty() ? "" : ", " ) + part.rigJoint;
		}
	}
	if ( humanoidBones > 0 && humanoidBones < humanoidNeeded )
	{
		warnings += "some of a humanoid's bones and not " + missing +
					": it is not taken for a humanoid (no ragdoll); use Godot's SkeletonProfileHumanoid names; ";
	}

	DirAccess::make_dir_recursive_absolute( folder );
	String error;
	if ( WriteFile( folder + "skeleton.ozz", Archive( *built ), error ) == false )
	{
		return fail( error );
	}

	// --- Clips: sampled from the AnimationPlayer at a fixed rate, bone by bone.
	Node* animationRoot = player->get_node_or_null( player->get_root_node() );
	std::string cfg = "# Baked by CbCharacter in the editor. The game reads these files; edit the scene and bake again.\n";
	cfg += "skeleton = skeleton.ozz\nscale = 1\n";
	cfg += std::string( "lock_root_xz = " ) + ( m_lockRootXZ ? "true" : "false" ) + "\n";
	cfg += std::string( "turn_legs = " ) + ( m_turnLegs ? "true" : "false" ) + "\n";
	cfg += std::string( "face_forward = " ) + ( m_faceForward ? "true" : "false" ) + "\n";
	cfg += "aim = " + Std( m_aimChain.strip_edges() ) + "\n";
	cfg += "aim_tip = " + Std( m_aimTip.strip_edges() ) + "\n";
	cfg += "look = " + Std( m_lookChain.strip_edges() ) + "\n";
	// Its body's capsule: a CollisionShape3D with a CapsuleShape3D right under the CbCharacter, as a
	// Godot character has its collision shape (none: the default capsule). Its radius and its whole
	// height, scaled as it is.
	for ( int i = 0; i < get_child_count(); ++i )
	{
		const auto* holder = Object::cast_to<CollisionShape3D>( get_child( i ) );
		Ref<CapsuleShape3D> capsule = holder != nullptr ? Ref<CapsuleShape3D>( holder->get_shape() ) : Ref<CapsuleShape3D>();
		if ( capsule.is_null() || holder->is_disabled() )
		{
			continue;
		}
		const Vector3 scale = holder->get_transform().basis.get_scale().abs();
		cfg += "capsule_radius = " + Num( double( capsule->get_radius() * std::max( scale.x, scale.z ) ) ) + "\n";
		cfg += "capsule_height = " + Num( double( capsule->get_height() * scale.y ) ) + "\n";
		break;
	}
	// Its eyes: its first-person camera (then it may be seen in first person) or its Eye marker,
	// in the frame of the bone it rides on (a BoneAttachment3D above it), or of the body. (A
	// pack's clips go to other characters: it has no eyes of its own.)
	if ( IsPack() == false )
	{
		bool camera = false;
		if ( Node3D* eye = FindEye( camera, warnings ) )
		{
			BoneAttachment3D* attachment = nullptr;
			for ( Node* n = eye->get_parent(); n != nullptr && n != this && attachment == nullptr; n = n->get_parent() )
			{
				attachment = Object::cast_to<BoneAttachment3D>( n );
			}
			const Vector3 at = RelativeTo( eye, attachment != nullptr ? static_cast<Node*>( attachment ) : static_cast<Node*>( this ) ).origin;
			const String bone = attachment != nullptr ? attachment->get_bone_name() : String( "." );
			if ( bone != "." && skeleton->find_bone( bone ) < 0 )
			{
				warnings += String( eye->get_name() ) + " rides on " + bone + ", which is not in the skeleton; its eyes are its head's; ";
			}
			else
			{
				cfg += Std( vformat( "eye = %s %.5f %.5f %.5f\n", bone, at.x, at.y, at.z ) );
			}
		}
		cfg += std::string( "first_person = " ) + ( camera ? "true" : "false" ) + "\n";
	}
	// How it moves, in the simulation's order so that the file does not depend on the dictionary's.
	for ( int p = 0; p < kMoveParams; ++p )
	{
		Array names = m_movement.keys();
		for ( int i = 0; i < names.size(); ++i )
		{
			if ( MoveParamByName( String( names[i] ).strip_edges().utf8().get_data() ) == p )
			{
				cfg += std::string( "move." ) + MoveParamInfoOf( p ).name + " = " + Num( double( m_movement[names[i]] ) ) + "\n";
			}
		}
	}
	// Where an item sits in each hand: the CbSocket named RightHand / LeftHand under that hand's
	// bone, in the bone's frame. The pose needs it (the other hand is solved onto a held item's
	// grip in the item's frame), so it is baked; without the node the built-in frame is used.
	{
		TypedArray<Node> sockets = find_children( "*", "CbSocket", true, false );
		for ( const char* hand : { "RightHand", "LeftHand" } )
		{
			for ( int i = 0; i < sockets.size(); ++i )
			{
				auto* socket = Object::cast_to<CbSocket>( sockets[i] );
				auto* attachment = socket != nullptr ? Object::cast_to<BoneAttachment3D>( socket->get_parent() ) : nullptr;
				if ( socket == nullptr || String( socket->get_name() ) != hand )
				{
					continue;
				}
				String bone = socket->get_bone().is_empty() && attachment != nullptr ? attachment->get_bone_name() : socket->get_bone();
				if ( bone != hand )
				{
					warnings += String( hand ) + " socket rides on " + bone + ", not on the hand: the other hand cannot be placed on what it holds; ";
					continue;
				}
				Transform3D local = attachment != nullptr ? socket->get_transform().orthonormalized() : Transform3D();
				Quaternion q = local.basis.get_rotation_quaternion();
				cfg += Std( vformat( "socket.%s = %.5f %.5f %.5f %.6f %.6f %.6f %.6f\n", hand, local.origin.x, local.origin.y, local.origin.z, q.x, q.y,
									 q.z, q.w ) );
			}
		}
	}
	for ( const String& entry : m_lookChain.strip_edges().split( " ", false ) )
	{
		String bone = entry.get_slice( ":", 0 );
		if ( skeleton->find_bone( bone ) < 0 )
		{
			warnings += "look chain bone " + bone + " is not in the skeleton; ";
		}
	}
	{
		PackedStringArray entries = m_aimChain.strip_edges().split( " ", false );
		for ( const String& entry : entries )
		{
			String bone = entry.get_slice( ":", 0 );
			if ( skeleton->find_bone( bone ) < 0 )
			{
				warnings += "aim chain bone " + bone + " is not in the skeleton; ";
			}
		}
		if ( entries.is_empty() == false && skeleton->find_bone( m_aimTip.strip_edges() ) < 0 )
		{
			warnings += "aim tip " + m_aimTip + " is not in the skeleton; ";
		}
	}
	// One clip: sampled from an animation of the AnimationPlayer at a fixed rate, bone by bone,
	// built by ozz and written as `file`. Returns an error, or "".
	auto bakeClip = [&]( const String& animationName, const String& file ) -> String {
		Ref<Animation> animation = player->get_animation( animationName );
		float duration = std::max( float( animation->get_length() ), 1.0f / float( m_sampleRate ) );

		// Which tracks move which bone.
		std::vector<int> positionTrack( size_t( skeleton->get_bone_count() ), -1 );
		std::vector<int> rotationTrack( positionTrack.size(), -1 );
		std::vector<int> scaleTrack( positionTrack.size(), -1 );
		for ( int t = 0; t < animation->get_track_count(); ++t )
		{
			String path = String( animation->track_get_path( t ) );
			int colon = path.find( ":" );
			if ( colon < 0 )
			{
				continue;
			}
			Node* target = animationRoot != nullptr ? animationRoot->get_node_or_null( NodePath( path.substr( 0, colon ) ) ) : nullptr;
			int bone = target == skeleton ? skeleton->find_bone( path.substr( colon + 1 ) ) : -1;
			if ( bone < 0 )
			{
				continue;
			}
			switch ( animation->track_get_type( t ) )
			{
				case Animation::TYPE_POSITION_3D:
					positionTrack[size_t( bone )] = t;
					break;
				case Animation::TYPE_ROTATION_3D:
					rotationTrack[size_t( bone )] = t;
					break;
				case Animation::TYPE_SCALE_3D:
					scaleTrack[size_t( bone )] = t;
					break;
				default:
					break;
			}
		}

		RawAnimation rawClip;
		rawClip.duration = duration;
		rawClip.tracks.resize( size_t( joints ) );
		int samples = std::max( 2, int( std::ceil( duration * float( m_sampleRate ) ) ) + 1 );
		for ( int j = 0; j < joints; ++j )
		{
			int bone = boneOf[size_t( j )];
			RawAnimation::JointTrack& track = rawClip.tracks[size_t( j )];
			ozz::math::Transform rest = ToOzz( skeleton->get_bone_rest( bone ) );
			int pt = positionTrack[size_t( bone )];
			int rt = rotationTrack[size_t( bone )];
			int st = scaleTrack[size_t( bone )];
			if ( pt < 0 )
			{
				track.translations.push_back( { 0.0f, rest.translation } );
			}
			if ( rt < 0 )
			{
				track.rotations.push_back( { 0.0f, rest.rotation } );
			}
			if ( st < 0 )
			{
				track.scales.push_back( { 0.0f, rest.scale } );
			}
			ozz::math::Quaternion previous = rest.rotation;
			for ( int s = 0; s < samples; ++s )
			{
				float time = std::min( duration, float( s ) / float( m_sampleRate ) );
				if ( s == samples - 1 )
				{
					time = duration;
				}
				if ( pt >= 0 )
				{
					Vector3 p = animation->position_track_interpolate( pt, time );
					track.translations.push_back( { time, ozz::math::Float3( float( p.x ), float( p.y ), float( p.z ) ) } );
				}
				if ( rt >= 0 )
				{
					Quaternion q = animation->rotation_track_interpolate( rt, time ).normalized();
					ozz::math::Quaternion oq( float( q.x ), float( q.y ), float( q.z ), float( q.w ) );
					// Keep neighbouring keys in the same hemisphere so interpolation takes the short way.
					if ( previous.x * oq.x + previous.y * oq.y + previous.z * oq.z + previous.w * oq.w < 0.0f )
					{
						oq = ozz::math::Quaternion( -oq.x, -oq.y, -oq.z, -oq.w );
					}
					previous = oq;
					track.rotations.push_back( { time, oq } );
				}
				if ( st >= 0 )
				{
					Vector3 v = animation->scale_track_interpolate( st, time );
					track.scales.push_back( { time, ozz::math::Float3( float( v.x ), float( v.y ), float( v.z ) ) } );
				}
				if ( time >= duration )
				{
					break;
				}
			}
		}
		if ( rawClip.Validate() == false )
		{
			return "animation " + animationName + " is not valid for ozz";
		}
		ozz::unique_ptr<ozz::animation::Animation> builtClip = AnimationBuilder()( rawClip );
		if ( builtClip == nullptr )
		{
			return "ozz could not build animation " + animationName;
		}
		String writeError;
		if ( WriteFile( folder + file, Archive( *builtClip ), writeError ) == false )
		{
			return writeError;
		}
		return String();
	};

	int clips = 0;
	AnimationTree* tree = m_tree.is_empty() ? nullptr : Object::cast_to<AnimationTree>( get_node_or_null( m_tree ) );
	if ( m_tree.is_empty() == false && tree == nullptr )
	{
		return fail( "animation_tree_path does not point at an AnimationTree" );
	}
	if ( tree == nullptr )
	{
		return fail( IsPack() ? "an animation pack is its AnimationTree: set animation_tree_path"
							  : "a character is its AnimationTree (a state machine, or state machines layered with Blend2 nodes): "
								"add one and set animation_tree_path" );
	}
	{
		// The state machine, and the clips it plays.
		std::string graph;
		std::vector<String> animations;
		String problem = BakeGraph( tree, player, graph, animations, warnings );
		if ( problem.is_empty() == false )
		{
			return fail( problem );
		}
		for ( size_t i = 0; i < animations.size(); ++i )
		{
			const String& animationName = animations[i];
			String file = "clip_" + String::num_int64( int64_t( i ) ) + ".ozz";
			problem = bakeClip( animationName, file );
			if ( problem.is_empty() == false )
			{
				return fail( problem );
			}
			cfg += "clip." + Std( animationName ) + " = " + Std( file ) + "\n";
			++clips;
		}
		// A marker the last bake had, on a clip that is still here, and gone now: most likely the
		// clip was written again by its model's import (save_to_file keeps custom tracks, not
		// markers). The marker times the rules (a strike), so it is said loudly.
		if ( FileAccess::file_exists( folder + "graph.cfg" ) )
		{
			String before = FileAccess::get_file_as_string( folder + "graph.cfg" );
			String now = String::utf8( graph.c_str() );
			PackedStringArray nowLines = now.split( "\n", false );
			for ( const String& line : before.split( "\n", false ) )
			{
				PackedStringArray f = line.strip_edges().split( "\t" );
				if ( f.size() != 4 || f[0] != "marker" || now.contains( "clip\t" + f[1] + "\t" ) == false )
				{
					continue; // not a marker, or its clip is gone on purpose
				}
				bool kept = false;
				for ( const String& other : nowLines )
				{
					PackedStringArray g = other.strip_edges().split( "\t" );
					kept |= g.size() == 4 && g[0] == "marker" && g[1] == f[1] && g[3] == f[3];
				}
				if ( kept == false )
				{
					warnings += "animation " + f[1] + " lost its marker " + f[3] + " since the last bake (a re-import of its model writes the clip again and drops markers: put it back in the Animation panel); ";
				}
			}
		}
		if ( WriteText( folder + "graph.cfg", graph, error ) == false )
		{
			return fail( error );
		}
	}
	// Earlier bakes wrote the animations' other tracks to a file; the game reads them from the
	// character's AnimationPlayer now (build_track_library).
	if ( FileAccess::file_exists( folder + "companion.tres" ) )
	{
		DirAccess::remove_absolute( folder + "companion.tres" );
	}

	if ( WriteText( folder + "anim.cfg", cfg, error ) == false )
	{
		return fail( error );
	}
	// Clip files an earlier bake wrote that this one did not (the machine uses fewer clips now).
	for ( const String& file : DirAccess::get_files_at( folder ) )
	{
		if ( file.begins_with( "clip_" ) && file.ends_with( ".ozz" ) && String::utf8( cfg.c_str() ).contains( " = " + file + "\n" ) == false )
		{
			DirAccess::remove_absolute( folder + file );
		}
	}

	// --- Hitboxes, in their bone's space.
	std::vector<CbHitbox*> hitboxNodes;
	Collect( this, hitboxNodes );
	anim::HitboxSet hitboxes;
	for ( CbHitbox* node : hitboxNodes )
	{
		BoneAttachment3D* attachment = nullptr;
		for ( Node* n = node->get_parent(); n != nullptr && attachment == nullptr; n = n->get_parent() )
		{
			attachment = Object::cast_to<BoneAttachment3D>( n );
		}
		if ( attachment == nullptr )
		{
			warnings += "hitbox " + String( node->get_name() ) + " is not under a BoneAttachment3D; ";
			continue;
		}
		Transform3D local = RelativeTo( node, attachment );
		float scale = float( local.basis.get_column( 0 ).length() );
		Quaternion q = local.basis.orthonormalized().get_rotation_quaternion();
		anim::Hitbox box;
		box.zone = Std( node->get_zone().strip_edges() );
		box.bone = Std( attachment->get_bone_name() );
		box.translation = { float( local.origin.x ), float( local.origin.y ), float( local.origin.z ) };
		box.rotation = { { float( q.x ), float( q.y ), float( q.z ) }, float( q.w ) };
		Ref<Shape3D> shape = node->get_shape();
		if ( auto* sphere = Object::cast_to<SphereShape3D>( shape.ptr() ) )
		{
			box.shape = anim::HitShape::Sphere;
			box.radius = float( sphere->get_radius() ) * scale;
		}
		else if ( auto* capsule = Object::cast_to<CapsuleShape3D>( shape.ptr() ) )
		{
			box.shape = anim::HitShape::Capsule;
			box.radius = float( capsule->get_radius() ) * scale;
			box.height = float( capsule->get_height() ) * scale;
		}
		else if ( auto* cube = Object::cast_to<BoxShape3D>( shape.ptr() ) )
		{
			box.shape = anim::HitShape::Box;
			Vector3 half = cube->get_size() * 0.5 * scale;
			box.halfExtents = { float( half.x ), float( half.y ), float( half.z ) };
		}
		else
		{
			warnings += "hitbox " + String( node->get_name() ) + " is not a sphere, capsule or box; ";
			continue;
		}
		if ( box.zone.empty() || box.bone.empty() || skeleton->find_bone( attachment->get_bone_name() ) < 0 )
		{
			warnings += "hitbox " + String( node->get_name() ) + " has no zone or no bone; ";
			continue;
		}
		hitboxes.boxes.push_back( box );
	}
	if ( hitboxes.boxes.empty() && IsPack() == false )
	{
		return fail( "no hitboxes: add CbHitbox shapes under BoneAttachment3D nodes" );
	}

	// The game draws the character by its look (look.h, M260): what the look does not take is not
	// in the game (scripts, other nodes, Godot animation on the skeleton, its modifiers).
	PackedStringArray notDrawn;
	if ( IsPack() == false )
	{
		std::shared_ptr<const anim::AnimSet> procedural = anim::AnimSet::CreateProcedural();
		if ( std::shared_ptr<CharacterLook> look = CharacterLook::FromNodes( this, *procedural ) )
		{
			notDrawn = look->NotDrawn();
		}
		for ( const String& part : notDrawn )
		{
			warnings += "not drawn in the game: " + part + "; ";
		}
	}
	if ( IsPack() == false && WriteText( folder + "hitboxes.cfg", anim::FormatHitboxes( hitboxes ), error ) == false )
	{
		return fail( error );
	}

	if ( Engine::get_singleton()->is_editor_hint() && EditorInterface::get_singleton() != nullptr )
	{
		EditorInterface::get_singleton()->get_resource_filesystem()->scan();
	}
	result["ok"] = true;
	result["folder"] = folder;
	result["joints"] = joints;
	result["clips"] = clips;
	result["hitboxes"] = int64_t( hitboxes.boxes.size() );
	result["warnings"] = warnings;
	result["not_drawn"] = notDrawn;
	return result;
}

} // namespace cb::gd
