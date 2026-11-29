#pragma once

// What the cue nodes take from the items' cooked data (step 6b, M302): a reaction's sound and its
// created effect, a CbRules node's sheet. Defined with the cooked looks (src/godot/look_cook.cpp),
// which the extension links with this library.

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/string.hpp>

namespace cb::gd::cooked_looks
{

// A sound of the items (a WAV the reader checked, read by Godot), by its path; null: none.
godot::Ref<godot::AudioStream> Sound( const godot::String& path );
// A sheet's text from the items, by its path. False: none.
bool SheetText( const godot::String& path, godot::String& text );
// The nodes of a scene's complete cooked look (null: none: its scene is loaded as before).
godot::Node* Build( const godot::String& scene );

} // namespace cb::gd::cooked_looks
