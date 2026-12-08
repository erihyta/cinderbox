#pragma once

// CbPrompt: what a player near a thing in the world may use with E (a button, a door), as Roblox's
// ProximityPrompt. Put it on an entity (a map's CbEntity, a mod's kind's scene), where the prompt shows
// and where the distance is measured from. The bake writes its numbers into its entity's kind (the
// Prompt component: distance, look, hold, where it is); the pickup mod finds the one a player may use,
// as it finds items, and E uses it: the entity's sheet's `starts on used` runs. In the game it draws
// "[E] Press Button" while it is the local player's to use, and its hold's bar.

#include "cinderbox_hud.h"

namespace cb::gd
{

class CbPrompt : public CbPromptLabel
{
	GDCLASS( CbPrompt, CbPromptLabel )

public:
	CbPrompt();
	godot::PackedStringArray _get_configuration_warnings() const override;
	void _notification( int what );

	void set_action_text( const godot::String& v )
	{
		m_action = v;
		Said();
	}
	godot::String get_action_text() const
	{
		return m_action;
	}
	void set_object_text( const godot::String& v )
	{
		m_object = v;
		Said();
	}
	godot::String get_object_text() const
	{
		return m_object;
	}
	void set_distance( double v )
	{
		m_distance = v;
	}
	double get_distance() const
	{
		return m_distance;
	}
	void set_look( bool v )
	{
		m_look = v;
	}
	bool get_look() const
	{
		return m_look;
	}
	void set_hold_seconds( double v )
	{
		m_hold = v;
	}
	double get_hold_seconds() const
	{
		return m_hold;
	}

protected:
	static void _bind_methods();
	// Shown while the local player may use its entity (its prompt is the one the pickup mod chose).
	bool Shown() override;

private:
	void Said();
	godot::String m_action = "Use";
	godot::String m_object;
	double m_distance = 2.5;
	bool m_look = true;
	double m_hold = 0.0;
};

} // namespace cb::gd
