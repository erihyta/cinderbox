#include "approved_kinds.h"

#include <map>
#include <sstream>

namespace cb::package
{

namespace
{

// Every kind's.
const char* const kMostAnywhere = "font_size 512 minimum_font_size 512 maximum_font_size 512 outline_size 128";

const std::vector<ApprovedKind> kKinds = {
	// A HUD's layers and boxes.
	{ "Node", kInHud },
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
	{ "CbPromptLabel", kInHud },
	{ "CbTextLog", kInHud, "tab_stops" },
	{ "CbTextEntry", kInHud },
	{ "CbRules", kInHud },
	// Their looks.
	{ "StyleBoxEmpty", kInHud },
	{ "StyleBoxFlat", kInHud },
	{ "StyleBoxLine", kInHud },
	{ "StyleBoxTexture", kInHud },
	{ "LabelSettings", kInHud, "", "stacked_outline_count 16 stacked_shadow_count 16 size 128 shadow_size 128" },
	{ "CanvasItemMaterial", kInHud },
	{ "Gradient", kInHud, "offsets colors" },
	{ "GradientTexture1D", kInHud, "", "width 4096", "width" },
	{ "GradientTexture2D", kInHud, "", "width 2048 height 2048", "width height" },
	{ "AtlasTexture", kInHud },
};

} // namespace

uint8_t UseBit( SceneUse use )
{
	return uint8_t( 1u << ( uint8_t( use ) - 1 ) );
}

const std::vector<ApprovedKind>& ApprovedKinds()
{
	return kKinds;
}

const ApprovedKind* ApprovedKindNamed( const std::string& name )
{
	static const std::map<std::string, const ApprovedKind*> byName = [] {
		std::map<std::string, const ApprovedKind*> out;
		for ( const ApprovedKind& kind : kKinds )
		{
			out[kind.name] = &kind;
		}
		return out;
	}();
	auto found = byName.find( name );
	return found != byName.end() ? found->second : nullptr;
}

bool Approved( const std::string& name, SceneUse use )
{
	const ApprovedKind* kind = ApprovedKindNamed( name );
	return kind != nullptr && ( kind->where & UseBit( use ) ) != 0;
}

bool Lists( const char* words, const std::string& property )
{
	std::istringstream in( words );
	for ( std::string word; in >> word; )
	{
		if ( word == property )
		{
			return true;
		}
	}
	return false;
}

double MostOf( const ApprovedKind& kind, const std::string& property )
{
	const std::string last = property.substr( property.rfind( '/' ) + 1 ); // (npos + 1: all of it)
	for ( const char* limits : { kind.most, kMostAnywhere } )
	{
		std::istringstream in( limits );
		double most = 0.0;
		for ( std::string word; in >> word >> most; )
		{
			if ( word == property || word == last )
			{
				return most;
			}
		}
	}
	return 0.0;
}

} // namespace cb::package
