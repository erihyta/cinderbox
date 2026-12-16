#include "server.h"

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string_view>

namespace cb::rules
{
namespace
{
struct Builder
{
	Plan plan;
	std::string field, source;
	size_t memory = 0;
	int budget = 10000;
};

Builder& State( lua_State* vm )
{
	return *static_cast<Builder*>( lua_callbacks( vm )->userdata );
}

void* Allocate( void* context, void* ptr, size_t oldSize, size_t newSize )
{
	auto& used = static_cast<Builder*>( context )->memory;
	const size_t retained = used - ( ptr ? oldSize : 0 );
	if ( !newSize )
	{
		std::free( ptr );
		used = retained;
		return nullptr;
	}
	if ( newSize > 4 * 1024 * 1024 - retained )
	{
		return nullptr;
	}
	void* next = std::realloc( ptr, newSize );
	if ( next )
	{
		used = retained + newSize;
	}
	return next;
}

void Interrupt( lua_State* vm, int gc )
{
	if ( gc < 0 && --State( vm ).budget <= 0 )
	{
		luaL_error( vm, "declaration execution budget exceeded" );
	}
}

std::string_view Text( lua_State* vm, const char* field )
{
	if ( lua_type( vm, -1 ) != LUA_TSTRING )
	{
		luaL_error( vm, "%s requires a string", field );
	}
	size_t length = 0;
	const char* value = lua_tolstring( vm, -1, &length );
	if ( !length || length > 64 || std::string_view( value, length ).find( '\0' ) != std::string_view::npos )
	{
		luaL_error( vm, "%s must be 1-64 bytes without NUL", field );
	}
	return { value, length };
}

void Fields( lua_State* vm, const char* name, std::initializer_list<std::string_view> allowed )
{
	if ( lua_gettop( vm ) != 1 || !lua_istable( vm, 1 ) )
	{
		luaL_error( vm, "%s expects one declaration table", name );
	}
	lua_pushnil( vm );
	while ( lua_next( vm, 1 ) )
	{
		lua_pop( vm, 1 );
		const auto key = Text( vm, "field name" );
		if ( std::find( allowed.begin(), allowed.end(), key ) == allowed.end() )
		{
			luaL_error( vm, "%s has unknown field '%s'", name, key.data() );
		}
	}
}

std::string_view String( lua_State* vm, const char* field )
{
	lua_getfield( vm, 1, field );
	auto value = Text( vm, field );
	lua_pop( vm, 1 ); // The declaration table still holds the string.
	return value;
}

uint32_t Number( lua_State* vm, const char* field, uint32_t limit )
{
	lua_getfield( vm, 1, field );
	const double n = lua_tonumber( vm, -1 );
	if ( lua_type( vm, -1 ) != LUA_TNUMBER || !( n >= 1 && n <= limit ) || std::floor( n ) != n )
	{
		luaL_error( vm, "%s must be an integer in 1..%u", field, limit );
	}
	lua_pop( vm, 1 );
	return uint32_t( n );
}

bool Shared( lua_State* vm, std::string_view delivery )
{
	if ( delivery != "shared" && delivery != "results" )
	{
		luaL_error( vm, "delivery must be 'shared' or 'results' for public state" );
	}
	return delivery == "shared";
}

int TeamAward( lua_State* vm )
{
	Fields( vm, "teamAward", { "points", "delivery" } );
	auto& plan = State( vm ).plan;
	if ( plan.award )
	{
		luaL_error( vm, "duplicate teamAward" );
	}
	plan.points = Number( vm, "points", UINT32_MAX );
	plan.award = Shared( vm, String( vm, "delivery" ) ) ? score_test::Kind::Award : score_test::Kind::Totals;
	return 0;
}

int Contact( lua_State* vm )
{
	Fields( vm, "contact", { "field", "wear", "visibility", "delivery" } );
	auto& builder = State( vm );
	if ( builder.plan.condition )
	{
		luaL_error( vm, "duplicate contact" );
	}
	builder.field = String( vm, "field" );
	builder.plan.binding.wear = uint8_t( Number( vm, "wear", 100 ) );
	const auto visibility = String( vm, "visibility" ), delivery = String( vm, "delivery" );
	if ( visibility == "private" )
	{
		if ( delivery != "appearance" )
		{
			luaL_error( vm, "private condition requires 'appearance' delivery" );
		}
		builder.plan.condition = materials::Mode::Appearance;
	}
	else if ( visibility == "public" )
	{
		builder.plan.condition = Shared( vm, delivery ) ? materials::Mode::Shared : materials::Mode::Results;
	}
	else
	{
		luaL_error( vm, "visibility must be 'private' or 'public'" );
	}
	return 0;
}

materials::Material Asset( lua_State* vm, const char* field )
{
	const auto name = String( vm, field );
	if ( name == "steel" )
	{
		return materials::Material::Steel;
	}
	if ( name == "rust" )
	{
		return materials::Material::Rust;
	}
	luaL_error( vm, "unknown material '%s' in %s", name.data(), field );
}

int Force( lua_State* vm )
{
	Fields( vm, "heldForce", { "entity", "key", "axis", "acceleration" } );
	auto& plan = State( vm ).plan;
	if ( plan.force )
	{
		luaL_error( vm, "duplicate heldForce" );
	}
	if ( String( vm, "entity" ) != forceKind )
	{
		luaL_error( vm, "unknown heldForce entity" );
	}
	const auto key = String( vm, "key" ), axis = String( vm, "axis" );
	if ( key.size() != 1 || key[0] < 'A' || key[0] > 'Z' )
	{
		luaL_error( vm, "heldForce key must be A-Z" );
	}
	if ( axis != "facing" && axis != "up" )
	{
		luaL_error( vm, "heldForce axis must be 'facing' or 'up'" );
	}
	HeldForce force;
	force.key = uint8_t( key[0] );
	force.axis = axis == "up" ? HeldForce::Axis::Up : HeldForce::Axis::Facing;
	force.acceleration = uint16_t( Number( vm, "acceleration", 1000 ) );
	plan.force = force;
	return 0;
}

int Material( lua_State* vm )
{
	Fields( vm, "material", { "source", "below", "normal", "worn" } );
	auto& builder = State( vm );
	if ( !builder.source.empty() )
	{
		luaL_error( vm, "duplicate material" );
	}
	builder.source = String( vm, "source" );
	auto& rule = builder.plan.binding;
	rule.below = uint8_t( Number( vm, "below", 100 ) );
	rule.normal = Asset( vm, "normal" );
	rule.worn = Asset( vm, "worn" );
	if ( rule.normal == rule.worn )
	{
		luaL_error( vm, "normal and worn materials must differ" );
	}
	return 0;
}
} // namespace

std::optional<Plan> Compile( const std::string& source, std::string& error )
{
	error.clear();
	if ( source.size() > maxSource )
	{
		error = "declaration source exceeds 64 KiB";
		return {};
	}
	Builder builder;
	std::unique_ptr<lua_State, decltype( &lua_close )> state( lua_newstate( Allocate, &builder ), lua_close );
	lua_State* vm = state.get();
	if ( !vm )
	{
		error = "cannot initialize declaration VM";
		return {};
	}
	lua_callbacks( vm )->userdata = &builder;
	lua_callbacks( vm )->interrupt = Interrupt;
	// No standard libraries, dynamic imports, host IO or bytecode entry point.
	lua_newtable( vm );
	lua_pushcfunction( vm, TeamAward, "teamAward" );
	lua_setfield( vm, -2, "teamAward" );
	lua_pushcfunction( vm, Contact, "contact" );
	lua_setfield( vm, -2, "contact" );
	lua_pushcfunction( vm, Material, "material" );
	lua_setfield( vm, -2, "material" );
	lua_pushcfunction( vm, Force, "heldForce" );
	lua_setfield( vm, -2, "heldForce" );
	lua_setglobal( vm, "rules" );
	luaL_sandbox( vm );

	size_t size = 0;
	std::unique_ptr<char, decltype( &std::free )> code( luau_compile( source.data(), source.size(), nullptr, &size ), std::free );
	if ( !code )
	{
		error = "cannot allocate declaration bytecode";
		return {};
	}
	if ( luau_load( vm, "=declarations", code.get(), size, 0 ) || lua_pcall( vm, 0, 0, 0 ) )
	{
		const char* message = lua_tostring( vm, -1 );
		error = message ? message : "failed to compile or run declarations";
		return {};
	}
	if ( !builder.source.empty() && builder.source != builder.field )
	{
		error = "material source '" + builder.source + "' has no matching contact field";
		return {};
	}
	if ( builder.plan.condition && builder.source.empty() )
	{
		error = "contact field '" + builder.field + "' requires a material binding";
		return {};
	}
	if ( !builder.plan.award && !builder.plan.condition && !builder.plan.force )
	{
		error = "no rules declared";
		return {};
	}
	return builder.plan;
}
} // namespace cb::rules
