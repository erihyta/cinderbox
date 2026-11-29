#pragma once

// A scene's reaction to cues and state, with no code. Put CbReaction nodes anywhere under a
// CbDirector: inside an entity's scene (a held item, a character, a prop) or in a scene of their own
// (world reactions: sounds at every gunshot). The director runs them from what it is told: cues
// ("melee.hit" at an entity) and entity state ("melee.hot" = true).
//
//   Bat                                (an entity: the director knows it)
//   ├── Barrel
//   ├── Sparks
//   ├── CbReaction  while "melee.hot"                      set  Barrel : surface_material_override/0:emission_energy_multiplier = 4
//   └── CbReaction  on "melee.hit"   subject ^^            call Sparks.restart()
//
// Every node path is a cue path (cue_paths.h): an ordinary Godot path from the reaction, or an
// anchor and a path from it: ^ (my entity), ^^ (the entity above it: a held item's holder), $at,
// $other (the cue's entities), $local, $world.
//
// When:    on a cue, or while conditions hold. The subject (default ^) is whose state plain
//          condition names read; a cue must name the subject on its event_side (A: the cue is at
//          it, B: it is the other one), unless the subject starts from $at or $other (then every
//          cue of the name is about whoever it names).
// Timing:  a cue reaction may wait (delay), act only sometimes (chance) and not too often (cooldown).
// Do:      any of: play an animation (and another, or a stop, when a "while" ends); set a property,
//          at once or blended over blend_time (put back when a "while" ends); call a method with
//          method_args; add a scene (freed after scene_lifetime for a cue, when a "while" ends);
//          play a sound; shake the camera or flash the screen (the director's screen_effect
//          signal: pair them with is_local).
// Place:   where a scene or sound goes: under its parent, at the cue's point or end, a beam from
//          place_node (or the point) to the end, at place_node, or following the subject.
//
// Presentation only, and contained: paths never leave the director's tree, only listed methods
// are called, no script or metadata is set, and a scene it adds is checked first (cue_guard.h).

#include "cue_runner.h"

#include <godot_cpp/classes/node.hpp>

namespace cb::gd
{

// A reaction placed by hand (M303.3: in the editor, and in checks; the game's are a sheet's rules,
// which are no nodes): its properties are its runner's settings, and it is attached to the director
// it is under while in the tree.
class CbReaction : public godot::Node
{
	GDCLASS( CbReaction, godot::Node )

public:
	enum When
	{
		WHEN_EVENT = Reaction::WHEN_EVENT,
		WHEN_WHILE = Reaction::WHEN_WHILE,
	};
	enum EventSide
	{
		SIDE_A = Reaction::SIDE_A,
		SIDE_B = Reaction::SIDE_B,
		SIDE_EITHER = Reaction::SIDE_EITHER,
	};
	enum Place
	{
		PLACE_PARENT = Reaction::PLACE_PARENT,
		PLACE_EVENT_POINT = Reaction::PLACE_EVENT_POINT,
		PLACE_EVENT_END = Reaction::PLACE_EVENT_END,
		PLACE_BEAM = Reaction::PLACE_BEAM,
		PLACE_NODE = Reaction::PLACE_NODE,
		PLACE_FOLLOW = Reaction::PLACE_FOLLOW,
	};

	CbReaction() : m_r( this, false, godot::String() )
	{
	}

	// Without a director: resolved from this node alone (anchors to cues find nothing).
	void fire()
	{
		m_r.FireAlone();
	}
	void set_on( bool on )
	{
		m_r.SetOn( on );
	}
	bool is_on() const
	{
		return m_r.IsOn();
	}
	Reaction& Runner()
	{
		return m_r;
	}
	const Reaction& Runner() const
	{
		return m_r;
	}

#define CB_REACTION_FIELD( Type, name, member, initial )                                                                           \
	void set_##name( const Type& v )                                                                                               \
	{                                                                                                                              \
		m_r.member = v;                                                                                                            \
		m_r.Changed();                                                                                                             \
	}                                                                                                                              \
	Type get_##name() const                                                                                                        \
	{                                                                                                                              \
		return m_r.member;                                                                                                         \
	}
	CB_REACTION_SETTINGS( CB_REACTION_FIELD )
#undef CB_REACTION_FIELD

	void _notification( int what );
	godot::PackedStringArray _get_configuration_warnings() const override;
	// Its event is one of the names there are (cue_names.h).
	void _validate_property( godot::PropertyInfo& property ) const;

protected:
	static void _bind_methods();

private:
	Reaction m_r;
};

} // namespace cb::gd

VARIANT_ENUM_CAST( cb::gd::CbReaction::When );
VARIANT_ENUM_CAST( cb::gd::CbReaction::EventSide );
VARIANT_ENUM_CAST( cb::gd::CbReaction::Place );
