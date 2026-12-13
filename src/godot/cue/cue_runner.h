#pragma once

// The reaction's runner (M303.3): what a reaction is told (its settings) and does (Fire, Update,
// Act), as plain C++, no node of its own. A sheet's rules become these (CbRules holds them: no node
// a rule); a CbReaction node placed by hand in the editor holds one too. The director runs them.
//
// Where it is: its origin, the node its paths start from (a CbReaction: itself; a rule: its CbRules
// node, its plain paths written from there: "../Barrel"), and its home, where a scene or sound with
// no place of its own goes (a CbReaction: its parent; a rule: its CbRules node).

#include "cue_paths.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/tween.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace cb::gd
{

class CbDirector;

// What one firing of a cue reaction started, so that a guess the server never confirms can be
// taken back (CbDirector: a prediction left unanswered). A shake, a flash and a method call are
// not in it: they cannot be undone.
struct Started
{
	uint64_t reaction = 0;				// its runner (Reaction::Id)
	std::vector<godot::ObjectID> nodes; // the scene and the sound it added: freed
	std::vector<uint64_t> effects;		// the effects it drew (the director's): taken away
	godot::ObjectID voice;				// (M303.2) the voice its sound played on: stopped while still its
	int64_t voicePlay = 0;
	godot::ObjectID player; // the animation it played: stopped while it still plays,
	godot::String animation; // and what played before goes on
	godot::String before;
	godot::ObjectID target; // the property it set: put back while it still holds that value
	godot::NodePath property;
	godot::Variant was;
	godot::Variant set;
	uint64_t delayed = 0; // its delay: cancelled while it runs; what it then did, taken back
};

// Every setting once: its type, its name (the CbReaction property's, a sheet's word for it) and its
// member, with its default.
#define CB_REACTION_SETTINGS( X )                                                                                                  \
	X( int, when, m_when, WHEN_EVENT )                                                                                             \
	X( godot::String, event, m_event, godot::String() )                                                                           \
	X( int, event_side, m_eventSide, SIDE_A )                                                                                      \
	X( godot::NodePath, subject, m_subject, godot::NodePath() )                                                                   \
	X( godot::String, subject_kind, m_subjectKind, godot::String() )                                                              \
	X( godot::String, subject_template, m_subjectTemplate, godot::String() )                                                      \
	X( godot::PackedStringArray, conditions, m_conditions, godot::PackedStringArray() )                                           \
	X( double, cooldown, m_cooldown, 0.0 )                                                                                         \
	X( double, delay, m_delay, 0.0 )                                                                                               \
	X( double, chance, m_chance, 1.0 )                                                                                             \
	X( bool, wait_for_server, m_waitForServer, false )                                                                             \
	X( godot::NodePath, animation_player, m_player, godot::NodePath() )                                                           \
	X( godot::String, animation, m_animation, godot::String() )                                                                   \
	X( godot::String, animation_off, m_animationOff, godot::String() )                                                            \
	X( godot::NodePath, target, m_target, godot::NodePath() )                                                                     \
	X( godot::String, property, m_property, godot::String() )                                                                     \
	X( godot::Variant, value, m_value, godot::Variant() )                                                                         \
	X( godot::String, value_expression, m_valueExpression, godot::String() )                                                      \
	X( double, blend_time, m_blendTime, 0.0 )                                                                                      \
	X( godot::String, method, m_method, godot::String() )                                                                         \
	X( godot::Array, method_args, m_methodArgs, godot::Array() )                                                                  \
	X( godot::String, scene, m_scene, godot::String() )                                                                           \
	X( godot::NodePath, scene_parent, m_sceneParent, godot::NodePath() )                                                          \
	X( double, scene_lifetime, m_sceneLifetime, 2.0 )                                                                              \
	X( int, place, m_place, PLACE_PARENT )                                                                                         \
	X( godot::NodePath, place_node, m_placeNode, godot::NodePath() )                                                              \
	X( godot::Vector3, offset, m_offset, godot::Vector3() )                                                                       \
	X( godot::String, sound, m_sound, godot::String() )                                                                           \
	X( double, volume_db, m_volumeDb, 0.0 )                                                                                        \
	X( godot::String, volume_expression, m_volumeExpression, godot::String() )                                                    \
	X( double, pitch_scale, m_pitchScale, 1.0 )                                                                                    \
	X( double, pitch_jitter, m_pitchJitter, 0.0 )                                                                                  \
	X( godot::String, bus, m_bus, godot::String() )                                                                               \
	X( double, max_distance, m_maxDistance, 0.0 )                                                                                  \
	X( double, shake, m_shake, 0.0 )                                                                                               \
	X( double, shake_time, m_shakeTime, 0.3 )                                                                                      \
	X( godot::Color, flash_color, m_flashColor, godot::Color( 1, 1, 1, 0 ) )                                                      \
	X( double, flash_time, m_flashTime, 0.15 )

class Reaction
{
public:
	enum When
	{
		WHEN_EVENT = 0,
		WHEN_WHILE = 1,
	};
	enum EventSide
	{
		SIDE_A = 0,
		SIDE_B = 1,
		SIDE_EITHER = 2,
	};
	enum Place
	{
		PLACE_PARENT = 0,
		PLACE_EVENT_POINT = 1,
		PLACE_EVENT_END = 2,
		PLACE_BEAM = 3,
		PLACE_NODE = 4,
		PLACE_FOLLOW = 5,
	};

	// `origin`: where its paths start; `homeIsOrigin`: a rule's (what has no place goes under its
	// origin), else a node's (under the origin's parent). `name`: what messages call it under its
	// origin ("Reaction12"; "" for a node).
	Reaction( godot::Node* origin, bool homeIsOrigin, const godot::String& name );
	Reaction( const Reaction& ) = delete;
	Reaction& operator=( const Reaction& ) = delete;

	uint64_t Id() const
	{
		return m_id;
	}
	godot::Node* Origin() const
	{
		return m_origin;
	}
	// What messages and the Cue Preview call it: its path from `from` (or its own, without).
	godot::String Where( const godot::Node* from = nullptr ) const;

	// A setting by its name (a sheet's rule, a node's property): false when there is none of it.
	bool Set( const godot::String& name, const godot::Variant& value );
	godot::Variant Get( const godot::String& name ) const;
	// All of them, by name (for checks and tools).
	godot::Dictionary Settings() const;
	void Changed();

	// The director it is under (null: none).
	void Attach( CbDirector* director );
	CbDirector* Director() const
	{
		return m_director;
	}
	// A "while" that is on ends where it acted (its owner leaving the tree).
	void End();

	// Without a director: resolved from its origin alone (anchors to cues find nothing).
	void FireAlone();
	void SetOn( bool on );
	bool IsOn() const
	{
		return R().on;
	}

	// For the director.
	// Its subject is its own entity or its holder ("", "^", "^^"): only a cue about one of those
	// can be its (M303.2: a kind's reaction hears for those stand-ins alone).
	bool SubjectNearSelf()
	{
		Parse();
		return m_subjectNear;
	}
	bool IsWhile() const
	{
		return m_when == WHEN_WHILE;
	}
	const godot::String& Event() const
	{
		return m_event;
	}
	const godot::NodePath& SubjectPath() const
	{
		return m_subject;
	}
	const godot::PackedStringArray& Conditions() const
	{
		return m_conditions;
	}
	// Whether this cue is for this reaction, and its conditions hold: then it acts (now, or after its
	// delay). True when it did. `started`: what it started is written there (cue_director.h).
	bool Fire( const cue::Context& context, double now, Started* started = nullptr );
	// Its delay is over (the director's timer): it acts, with the cue's entities looked up again.
	void Delayed( uint64_t at, uint64_t other, godot::Dictionary args, uint64_t serial );
	// Undoes what a firing started, as far as it can; a delay still running does nothing.
	void TakeBack( const Started& started );
	// The server answered: what a delayed firing does is kept.
	void Keep( const Started& started );
	// Whether it uses what only the server's cue carries (its point or end, its value or strength,
	// its other entity), or was told to wait (wait_for_server: it goes with something the server
	// starts, like the body's swing): it cannot act on the viewer's own press (cue_prediction.h),
	// and plays when the server's cue comes.
	bool NeedsServer() const;
	// Why this cue would or would not make it act ("acts", "condition melee.hot is false", ...),
	// without acting. For the Cue Preview.
	godot::String Explain( const cue::Context& context, double now ) const;
	// Re-checks a "while" (no cue).
	void Update( const cue::Context& context );
	bool HasScreenEffect() const
	{
		return m_shake > 0.0 || m_flashColor.a > 0.0f;
	}
	// A stand-in is gone: what its run made goes with it.
	void Forget( uint64_t self );
	// A method or property this reaction names that the guard does not allow (cue_guard.h).
	static bool Refused( const godot::String& method, const godot::String& property );

private:
	friend class CbReaction; // (its node: the settings are its properties)

	bool Parse();
	bool InTree() const;
	godot::Node* Home() const;
	bool Holds( const cue::Context& context, godot::Node* subject, godot::String* why = nullptr ) const;
	// The part of Fire that decides; "" when it acts.
	godot::String Refusal( const cue::Context& context, double now, bool rolled ) const;
	// Sets it within what it may be; gives what it was set to.
	godot::Variant SetProperty( godot::Node* target, const godot::NodePath& path, const godot::Variant& value );
	godot::Node* Subject( const cue::Context& context ) const;
	void Act( bool on, const cue::Context& context, Started* started = nullptr );
	godot::Node* PlaySound( godot::Node* parent, bool global, const godot::Vector3& where, double gain, const godot::Transform3D& frame );
	godot::Variant Value( const cue::Context& context, const godot::Variant& current ) const;

#define CB_REACTION_MEMBER( Type, name, member, initial ) Type member = initial;
	CB_REACTION_SETTINGS( CB_REACTION_MEMBER )
#undef CB_REACTION_MEMBER

	uint64_t m_id = 0;
	godot::Node* m_origin = nullptr;
	bool m_homeIsOrigin = false;
	godot::String m_name;
	CbDirector* m_director = nullptr; // while under one
	bool m_parsed = false;
	bool m_subjectNear = false;
	bool m_valid = false;
	std::vector<cue::Condition> m_tests;
	cue::Condition m_valueProgram;
	cue::Condition m_volumeProgram;
	bool m_warned = false; // said once that a path or condition does not parse
	// Delayed firings of a guess: what each started once it acted. Taken back: gone from the map
	// (a delay still running then does nothing). Kept: the server answered; forgotten once acted.
	struct DelayedGuess
	{
		Started started;
		bool acted = false;
		bool kept = false;
	};
	uint64_t m_nextDelay = 0;
	std::unordered_map<uint64_t, DelayedGuess> m_guessedDelays;

	// What a "while" keeps, and a cooldown: per entity it acts for (M303.2: a kind's reaction acts for
	// each of its stand-ins; its own entity's run is 0's).
	struct Run
	{
		bool on = false;
		bool haveOriginal = false;
		godot::Variant original;  // what the property was before a "while" set it
		godot::Variant lastSet;	  // what a "while" with a value_expression set it to last
		godot::ObjectID onTarget; // where a "while" set it
		godot::ObjectID onPlayer; // where a "while" played its animation
		godot::String onPart;	  // (M303.1) the part of onTarget's drawn look it set, if a part
		godot::String onPlayerPart;
		godot::ObjectID spawned;
		uint64_t effect = 0; // a "while"'s drawn scene (the director's effects)
		double lastFired = -1e9;
		godot::Ref<godot::Tween> tween;
	};
	mutable std::unordered_map<uint64_t, Run> m_runs;
	Run& R() const;
};

} // namespace cb::gd
