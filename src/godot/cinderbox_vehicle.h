#pragma once

// A car's parts as nodes, as Godot's VehicleWheel3D for its own physics (ours are baked into the
// simulation, as CbBody and CbJoint are).
//
// CbWheel: a wheel on its chassis. In a car's scene (a kind of several bodies) it is the joint between
// the chassis (body_a) and a wheel (body_b, a part): Box3D's wheel joint at the node, the wheel turning
// about the node's Z (blue: out of the car's side), riding along its Y (green: up) on a spring, steering
// about it; and how whoever sits in the car's driver seat drives it. In a wheel's own scene (no ends) it
// says how that wheel is driven when the tool gun puts it on an axle.
//
// CbSeat: where a player who uses its entity sits (its feet at the node, facing its -Z), a driver (W A S
// D drive what is joined to the seat) or a passenger (rides). Its entity needs a CbPrompt to be used.

#include "cinderbox_map_nodes.h"

namespace cb::gd
{

class CbWheel : public CbJoint
{
	GDCLASS( CbWheel, CbJoint )

public:
	CbWheel();
	godot::PackedStringArray _get_configuration_warnings() const override;

#define CB_WHEEL_PROPERTY( type, name, member )                                                                                                      \
	void set_##name( type v )                                                                                                                          \
	{                                                                                                                                                  \
		member = v;                                                                                                                                    \
	}                                                                                                                                                  \
	type get_##name() const                                                                                                                            \
	{                                                                                                                                                  \
		return member;                                                                                                                                 \
	}
	CB_WHEEL_PROPERTY( bool, drives, m_drives )
	CB_WHEEL_PROPERTY( bool, steers, m_steers )
	CB_WHEEL_PROPERTY( double, steer_degrees, m_steerDegrees )
	CB_WHEEL_PROPERTY( bool, brakes, m_brakes )
	CB_WHEEL_PROPERTY( double, torque, m_torque )
	CB_WHEEL_PROPERTY( double, top_speed, m_topSpeed )
	CB_WHEEL_PROPERTY( double, radius, m_radius )
	CB_WHEEL_PROPERTY( double, suspension_hertz, m_hertz )
	CB_WHEEL_PROPERTY( double, suspension_damping, m_damping )
	CB_WHEEL_PROPERTY( double, travel, m_travel )
#undef CB_WHEEL_PROPERTY

protected:
	static void _bind_methods();

private:
	bool m_drives = true;
	bool m_steers = false;
	double m_steerDegrees = 30.0;
	bool m_brakes = true;
	double m_torque = 150.0;
	double m_topSpeed = 8.0;
	double m_radius = 0.4;
	double m_hertz = 4.0;
	double m_damping = 0.7;
	double m_travel = 0.15;
};

class CbSeat : public godot::Node3D
{
	GDCLASS( CbSeat, godot::Node3D )

public:
	godot::PackedStringArray _get_configuration_warnings() const override;
	void set_passenger( bool v )
	{
		m_passenger = v;
	}
	bool get_passenger() const
	{
		return m_passenger;
	}

protected:
	static void _bind_methods();

private:
	bool m_passenger = false;
};

} // namespace cb::gd
