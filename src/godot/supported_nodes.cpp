#include "supported_nodes.h"

#include "approved_kinds.h"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/theme.hpp>

#include <algorithm>

using namespace godot;

namespace cb::gd
{

namespace
{

// What a look is made of (LookCooker::Cook), a body's shapes and a sheet's regions with it.
const char* const kLookNodes[] = { "Node",			 "Node3D",		"Marker3D",	   "MeshInstance3D",  "BoneAttachment3D", "GPUParticles3D",
								   "OmniLight3D", "SpotLight3D", "AnimationPlayer", "CollisionShape3D", "Area3D" };
// What only a character's scene or an animation pack's has besides (its eyes are a camera).
const char* const kCharacterNodes[] = { "Skeleton3D", "AnimationTree", "Camera3D" };

const Color kOrange( 1.0f, 0.62f, 0.26f );
const char* const kPainted = "cb_painted"; // (a texture's mark: ours already)

// An icon in orange: each pixel as bright as it was.
Ref<ImageTexture> Painted( const Ref<Texture2D>& icon )
{
	Ref<Image> image = icon->get_image();
	if ( image.is_null() || image->is_empty() )
	{
		return Ref<ImageTexture>();
	}
	image = image->duplicate();
	if ( image->is_compressed() )
	{
		image->decompress();
	}
	image->clear_mipmaps();
	image->convert( Image::FORMAT_RGBA8 );
	for ( int32_t y = 0; y < image->get_height(); ++y )
	{
		for ( int32_t x = 0; x < image->get_width(); ++x )
		{
			const Color was = image->get_pixel( x, y );
			const float bright = std::max( { was.r, was.g, was.b } );
			image->set_pixel( x, y, Color( kOrange.r * bright, kOrange.g * bright, kOrange.b * bright, was.a ) );
		}
	}
	Ref<ImageTexture> made = ImageTexture::create_from_image( image );
	made->set_meta( kPainted, true );
	return made;
}

} // namespace

PackedStringArray SupportedNodes()
{
	PackedStringArray out;
	for ( const char* name : kLookNodes )
	{
		out.push_back( name );
	}
	for ( const char* name : kCharacterNodes )
	{
		out.push_back( name );
	}
	for ( const package::ApprovedKind& kind : package::ApprovedKinds() )
	{
		if ( out.has( kind.name ) == false && ClassDBSingleton::get_singleton()->is_parent_class( kind.name, "Node" ) )
		{
			out.push_back( kind.name );
		}
	}
	// Ours: every class of the extension a scene can hold.
	for ( const String& name : ClassDBSingleton::get_singleton()->get_inheriters_from_class( "Node" ) )
	{
		if ( name.begins_with( "Cb" ) && out.has( name ) == false && ClassDBSingleton::get_singleton()->can_instantiate( name ) )
		{
			out.push_back( name );
		}
	}
	return out;
}

void PaintSupportedIcons()
{
	Ref<Theme> theme = EditorInterface::get_singleton()->get_editor_theme();
	if ( theme.is_null() )
	{
		return;
	}
	const StringName type = "EditorIcons";
	// (Given to the editor's theme at once: each change to it alone lays the whole editor out again.)
	Ref<Theme> orange;
	orange.instantiate();
	for ( const String& name : SupportedNodes() )
	{
		// One of ours with no icon of its own has its nearest base's.
		String from = name;
		while ( from.is_empty() == false && theme->has_icon( from, type ) == false )
		{
			from = ClassDBSingleton::get_singleton()->get_parent_class( from );
		}
		const Ref<Texture2D> icon = from.is_empty() ? Ref<Texture2D>() : theme->get_icon( from, type );
		if ( icon.is_null() || ( from == name && icon->has_meta( kPainted ) ) )
		{
			continue;
		}
		const Ref<Texture2D> painted = icon->has_meta( kPainted ) ? icon : Ref<Texture2D>( Painted( icon ) );
		if ( painted.is_valid() )
		{
			orange->set_icon( name, type, painted );
		}
	}
	if ( orange->get_icon_list( type ).is_empty() == false )
	{
		theme->merge_with( orange );
	}
}

} // namespace cb::gd
