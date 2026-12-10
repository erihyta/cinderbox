#include "reflect.h"

#include "map.h"

#include <algorithm>

namespace cb
{

namespace
{

std::vector<ComponentDef> BuildRegistry()
{
	std::vector<ComponentDef> registry;

	ComponentDef shape;
	shape.name = "Shape";
	shape.doc = "Collision shape. Box uses size, Sphere uses radius, Capsule uses radius and height.";
	shape.fields = {
		{ "kind", FieldType::Enum, { 0.0f, 0.0f, 0.0f }, 0.0f, 2.0f, "Box,Sphere,Capsule", "" },
		{ "size", FieldType::Vec3, { 1.0f, 1.0f, 1.0f }, 0.01f, 1000.0f, nullptr, "Full size of a box, in metres" },
		{ "radius", FieldType::Float, { 0.5f, 0.0f, 0.0f }, 0.01f, 500.0f, nullptr, "Sphere and capsule radius" },
		{ "height", FieldType::Float, { 2.0f, 0.0f, 0.0f }, 0.02f, 1000.0f, nullptr, "Total capsule height" },
	};
	registry.push_back( shape );

	ComponentDef body;
	body.name = "Body";
	body.doc = "Box3D rigid body settings. Without it an entity is a dynamic body.";
	body.fields = {
		{ "type", FieldType::Enum, { 2.0f, 0.0f, 0.0f }, 0.0f, 2.0f, "Static,Kinematic,Dynamic", "" },
		{ "gravity_scale", FieldType::Float, { 1.0f, 0.0f, 0.0f }, -10.0f, 10.0f, nullptr, "" },
		{ "linear_damping", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 100.0f, nullptr, "" },
		{ "angular_damping", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 100.0f, nullptr, "" },
	};
	registry.push_back( body );

	ComponentDef material;
	material.name = "Material";
	material.doc = "Surface properties of the collision shape.";
	material.fields = {
		{ "density", FieldType::Float, { 40.0f, 0.0f, 0.0f }, 0.001f, 1000.0f, nullptr, "kg/m^3" },
		{ "friction", FieldType::Float, { 0.6f, 0.0f, 0.0f }, 0.0f, 10.0f, nullptr, "" },
		{ "restitution", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 1.0f, nullptr, "Bounciness" },
		{ "rolling", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 1.0f, nullptr, "Rolling resistance: a ball slows by about this times gravity" },
		{ "mass", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 10000.0f, nullptr, "kg; 0: its volume times density" },
	};
	registry.push_back( material );

	ComponentDef velocity;
	velocity.name = "Velocity";
	velocity.doc = "Velocity the entity starts with.";
	velocity.fields = {
		{ "linear", FieldType::Vec3, { 0.0f, 0.0f, 0.0f }, -200.0f, 200.0f, nullptr, "metres per second" },
		{ "angular", FieldType::Vec3, { 0.0f, 0.0f, 0.0f }, -100.0f, 100.0f, nullptr, "radians per second" },
	};
	registry.push_back( velocity );

	ComponentDef prop;
	prop.name = "Prop";
	prop.doc = "Makes the entity a prop: it counts against the per-player and global caps and can expire.";
	prop.fields = {
		{ "lifetime_seconds", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 3600.0f, nullptr, "0 keeps it forever" },
	};
	registry.push_back( prop );

	ComponentDef debris;
	debris.name = "Debris";
	debris.doc = "Rubble: players stand on it and are stopped by it, but do not push it (a broken wall's pieces).";
	registry.push_back( debris );

	ComponentDef pushable;
	pushable.name = "Pushable";
	pushable.doc = "Pushed by characters: they walk through it and shove it (a ball). Without it a body is solid: they stand on it, "
				   "are stopped by it, and only skills and blasts move it.";
	registry.push_back( pushable );

	ComponentDef prompt;
	prompt.name = "Prompt";
	prompt.doc = "What a player near it may use (a CbPrompt: a button, a door): E, within `distance` of `offset`, looking at it if `look`, "
				 "held `hold` seconds. Its sheet's `starts on used` runs then.";
	prompt.fields = {
		{ "distance", FieldType::Float, { 2.5f, 0.0f, 0.0f }, 0.5f, 20.0f, nullptr, "metres from where it is" },
		{ "look", FieldType::Bool, { 1.0f, 0.0f, 0.0f }, 0.0f, 1.0f, nullptr, "the player must look at it (else near is enough)" },
		{ "hold", FieldType::Float, { 0.0f, 0.0f, 0.0f }, 0.0f, 10.0f, nullptr, "seconds E is held (0: a press)" },
		{ "offset", FieldType::Vec3, { 0.0f, 0.0f, 0.0f }, -100.0f, 100.0f, nullptr, "where it is, in its entity's frame" },
	};
	registry.push_back( prompt );

	ComponentDef wheel;
	wheel.name = "Wheel";
	wheel.doc = "A wheel (a CbWheel in its scene): put on an axle, someone in a seat joined to it drives it (M326.1). A car's CbWheel says "
				"its own for that car.";
	wheel.fields = {
		{ "drives", FieldType::Bool, { 1.0f, 0.0f, 0.0f }, 0.0f, 1.0f, nullptr, "the driver's W and S turn it" },
		{ "brakes", FieldType::Bool, { 1.0f, 0.0f, 0.0f }, 0.0f, 1.0f, nullptr, "it holds still while no key is held" },
		{ "torque", FieldType::Float, { 150.0f, 0.0f, 0.0f }, 0.0f, 100000.0f, nullptr, "newton-metres at most" },
		{ "top_speed", FieldType::Float, { 8.0f, 0.0f, 0.0f }, 0.0f, 200.0f, nullptr, "metres a second its rim goes at most" },
		{ "radius", FieldType::Float, { 0.4f, 0.0f, 0.0f }, 0.01f, 10.0f, nullptr, "metres" },
	};
	registry.push_back( wheel );

	ComponentDef seat;
	seat.name = "Seat";
	seat.doc = "A seat (a CbSeat in its scene): a player who uses it sits in it (M326.1). Its driver's W A S D drive what is joined to "
			   "it; a passenger only rides.";
	seat.fields = {
		{ "passenger", FieldType::Bool, { 0.0f, 0.0f, 0.0f }, 0.0f, 1.0f, nullptr, "its sitter only rides" },
		{ "offset", FieldType::Vec3, { 0.0f, 0.0f, 0.0f }, -100.0f, 100.0f, nullptr, "where the sitter's feet go, in its entity's frame" },
		{ "yaw", FieldType::Float, { 0.0f, 0.0f, 0.0f }, -7.0f, 7.0f, nullptr, "which way the sitter faces, turned from its front (-Z), radians" },
	};
	registry.push_back( seat );

	ComponentDef container;
	container.name = "Container";
	container.doc = "Slots of its own: a chest. A player looking at it within reach opens it with the inventory, and moves items to and from it.";
	container.fields = {
		{ "slots", FieldType::Int, { 9.0f, 0.0f, 0.0f }, 1.0f, 36.0f, nullptr, "How many it holds" },
	};
	registry.push_back( container );

	return registry;
}

} // namespace

const FieldDef* ComponentDef::Field( uint32_t fieldId ) const
{
	for ( const FieldDef& f : fields )
	{
		if ( f.Id() == fieldId )
		{
			return &f;
		}
	}
	return nullptr;
}

const std::vector<ComponentDef>& AuthorableComponents()
{
	static const std::vector<ComponentDef> registry = BuildRegistry();
	return registry;
}

const ComponentDef* FindComponent( uint32_t componentId )
{
	for ( const ComponentDef& c : AuthorableComponents() )
	{
		if ( c.Id() == componentId )
		{
			return &c;
		}
	}
	return nullptr;
}

const ComponentDef* FindComponent( const std::string& name )
{
	return FindComponent( Fnv32( name.c_str() ) );
}

std::string TemplateLookName( const EntityTemplate& t )
{
	if ( t.visual.empty() && t.look != kNoLook )
	{
		return "#" + std::to_string( t.look );
	}
	return t.visual;
}

const AuthoredComponent* EntityTemplate::Find( uint32_t componentId ) const
{
	for ( const AuthoredComponent& c : components )
	{
		if ( c.id == componentId )
		{
			return &c;
		}
	}
	return nullptr;
}

namespace
{

const AuthoredField* FindField( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId )
{
	const AuthoredComponent* component = t.Find( componentId );
	if ( component == nullptr )
	{
		return nullptr;
	}
	for ( const AuthoredField& f : component->fields )
	{
		if ( f.id == fieldId )
		{
			return &f;
		}
	}
	return nullptr;
}

} // namespace

bool TemplateHas( const EntityTemplate& t, uint32_t componentId )
{
	return t.Find( componentId ) != nullptr;
}

float TemplateFloat( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, float fallback )
{
	const AuthoredField* f = FindField( t, componentId, fieldId );
	return f != nullptr ? MapDequantize( f->raw[0], kMapPositionScale ) : fallback;
}

int32_t TemplateInt( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, int32_t fallback )
{
	const AuthoredField* f = FindField( t, componentId, fieldId );
	return f != nullptr ? f->raw[0] : fallback;
}

bool TemplateBool( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, bool fallback )
{
	const AuthoredField* f = FindField( t, componentId, fieldId );
	return f != nullptr ? f->raw[0] != 0 : fallback;
}

b3Vec3 TemplateVec3( const EntityTemplate& t, uint32_t componentId, uint32_t fieldId, b3Vec3 fallback )
{
	const AuthoredField* f = FindField( t, componentId, fieldId );
	if ( f == nullptr )
	{
		return fallback;
	}
	return b3Vec3{ MapDequantize( f->raw[0], kMapPositionScale ), MapDequantize( f->raw[1], kMapPositionScale ),
				   MapDequantize( f->raw[2], kMapPositionScale ) };
}

void SanitizeTemplate( EntityTemplate& t )
{
	std::vector<AuthoredComponent> kept;
	for ( AuthoredComponent& component : t.components )
	{
		const ComponentDef* def = FindComponent( component.id );
		if ( def == nullptr )
		{
			continue; // a component this build does not know
		}

		std::vector<AuthoredField> fields;
		for ( AuthoredField& field : component.fields )
		{
			const FieldDef* fieldDef = def->Field( field.id );
			if ( fieldDef == nullptr )
			{
				continue;
			}
			int count = fieldDef->type == FieldType::Vec3 ? 3 : 1;
			for ( int i = 0; i < count; ++i )
			{
				if ( fieldDef->type == FieldType::Float || fieldDef->type == FieldType::Vec3 )
				{
					float value = MapDequantize( field.raw[i], kMapPositionScale );
					value = std::clamp( value, fieldDef->min, fieldDef->max );
					field.raw[i] = MapQuantize( value, kMapPositionScale );
				}
				else
				{
					field.raw[i] = std::clamp( field.raw[i], int32_t( fieldDef->min ), int32_t( fieldDef->max ) );
				}
			}
			for ( int i = count; i < 3; ++i )
			{
				field.raw[i] = 0;
			}
			fields.push_back( field );
		}
		component.fields = std::move( fields );
		kept.push_back( std::move( component ) );
	}
	t.components = std::move( kept );
}

} // namespace cb
