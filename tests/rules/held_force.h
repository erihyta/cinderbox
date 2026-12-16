#pragma once

#include "rules.h"
#include "motions.h"

namespace cb::rules
{
// The isolated schema allocates bit 0 for the owner and slot 0 on each prop.
// Use the same native runner as the sheet compiler, without parsing a sheet.
inline std::shared_ptr<const Motions> BindHeldForce( const HeldForce& force, ModSchema& schema )
{
	if ( !force.Valid() || !schema.actions.empty() || !schema.fields.empty() )
	{
		return {};
	}
	schema.actions.push_back( { "thrust", 0, std::string( 1, char( force.key ) ) } );
	schema.fields.push_back( { "firing", BoardType::Bool, BoardScope::Entity, 0 } );
	auto motions = std::make_shared<Motions>();
	auto add = [&]( const char* name, Motion::When when ) -> Motion& {
		Motion& motion = motions->list.emplace_back();
		motion.name = std::string( forceKind ) + "/" + name;
		motion.ownerEntity = true;
		motion.entityKind = force.entity;
		motion.when = when;
		return motion;
	};
	for ( bool down : { true, false } )
	{
		auto& edge = add( down ? "Start" : "Stop", down ? Motion::When::Press : Motion::When::Release );
		edge.action = schema.actions.front().bit;
		edge.steps.front().changes.push_back( { 0, BoardType::Bool, Motion::ChangeOp::Set, down ? 1.0f : 0.0f } );
	}
	auto& tick = add( "Thrust", Motion::When::While );
	tick.condition.steps.push_back( { AnimExpr::Op::Var, AnimExpr::VarKind::EntityField, BoardType::Bool, 0 } );
	auto& effect = tick.steps.front().effects.emplace_back();
	effect.kind = MotionEffect::Kind::Force;
	effect.frame = force.axis == HeldForce::Axis::Facing ? MotionFrame::Facing : MotionFrame::Up;
	effect.strength = float( force.acceleration );
	return motions;
}
} // namespace cb::rules
