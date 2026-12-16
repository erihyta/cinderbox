#include "server.h"

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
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

Builder& Context( lua_State* vm )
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
	if ( gc < 0 && --Context( vm ).budget <= 0 )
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

Program& Schedule( lua_State* vm )
{
	auto& program = Context( vm ).plan.program;
	return program ? *program : program.emplace();
}

int32_t Signed( lua_State* vm, const char* name )
{
	const double n = lua_tonumber( vm, -1 );
	if ( lua_type( vm, -1 ) != LUA_TNUMBER || !( n >= INT32_MIN && n <= INT32_MAX ) || std::floor( n ) != n )
	{
		luaL_error( vm, "%s requires a signed 32-bit integer", name );
	}
	return int32_t( n );
}

int Graph( lua_State* vm )
{
	Fields( vm, "graph", { "copies", "ticks" } );
	if ( Context( vm ).plan.program )
	{
		luaL_error( vm, "graph must precede all integers and jobs" );
	}
	auto& p = Schedule( vm );
	p.copies = Number( vm, "copies", 65535 );
	p.interval = Number( vm, "ticks", UINT32_MAX );
	return 0;
}

int Integer( lua_State* vm )
{
	auto& program = Schedule( vm );
	if ( program.copies )
	{
		Fields( vm, "integer", { "name", "initial", "min", "max", "node" } );
	}
	else
	{
		Fields( vm, "integer", { "name", "initial", "min", "max" } );
	}
	const auto name = String( vm, "name" );
	if ( program.fields.size() >= maxFields || program.Find( name ) )
	{
		luaL_error( vm, "duplicate integer or field limit exceeded for '%s'", name.data() );
	}
	auto number = [&]( const char* key ) {
		lua_getfield( vm, 1, key );
		const auto value = Signed( vm, key );
		lua_pop( vm, 1 );
		return value;
	};
	const auto node = program.copies ? String( vm, "node" ) : std::string_view{};
	program.fields.push_back( { std::string( name ), number( "initial" ), number( "min" ), number( "max" ), std::string( node ) } );
	lua_getfield( vm, 1, "name" );
	return 1;
}

uint8_t FieldIndex( lua_State* vm, int index )
{
	lua_pushvalue( vm, index );
	const auto name = Text( vm, "integer reference" );
	const auto slot = Schedule( vm ).Find( name );
	if ( !slot )
	{
		luaL_error( vm, "unknown integer '%s'", name.data() );
	}
	lua_pop( vm, 1 );
	return *slot;
}

// Only these constructors produce term handles. No executable closure or
// Luau value crosses the declaration boundary.
constexpr int termTag = 1;
int MakeTerm( lua_State* vm )
{
	if ( lua_gettop( vm ) != 2 )
	{
		luaL_error( vm, "expected an integer field and one operand" );
	}
	Term term{ Op( lua_tointeger( vm, lua_upvalueindex( 1 ) ) ), FieldIndex( vm, 1 ), literal };
	if ( lua_type( vm, 2 ) == LUA_TSTRING )
	{
		term.source = FieldIndex( vm, 2 );
	}
	else
	{
		term.value = Signed( vm, "operand" );
	}
	new ( lua_newuserdatatagged( vm, sizeof( Term ), termTag ) ) Term( term );
	return 1;
}

void Terms( lua_State* vm, const char* name, std::vector<Term>& terms, bool optional )
{
	lua_getfield( vm, 1, name );
	if ( optional && lua_isnil( vm, -1 ) )
	{
		lua_pop( vm, 1 );
		return;
	}
	if ( !lua_istable( vm, -1 ) )
	{
		luaL_error( vm, "%s requires an array of operations", name );
	}
	// Reject holes and named entries. Read by index so hash order is irrelevant.
	int count = 0;
	lua_pushnil( vm );
	while ( lua_next( vm, 2 ) )
	{
		lua_pop( vm, 1 );
		const int32_t index = Signed( vm, name );
		if ( index < 1 || index > int( maxTerms ) )
		{
			luaL_error( vm, "%s expects indices 1..8", name );
		}
		++count;
	}
	for ( int i = 1; i <= count; ++i )
	{
		lua_rawgeti( vm, 2, i );
		auto* term = static_cast<Term*>( lua_touserdatatagged( vm, -1, termTag ) );
		if ( !term )
		{
			luaL_error( vm, "invalid or missing operation in %s at index %d", name, i );
		}
		terms.push_back( *term );
		lua_pop( vm, 1 );
	}
	lua_pop( vm, 1 );
}

template <bool periodic, bool stage = false>
int RegisterJob( lua_State* vm )
{
	auto& program = Schedule( vm );
	if ( periodic && stage != ( program.copies != 0 ) )
	{
		luaL_error( vm, "graph requires stage jobs for periodic work" );
	}
	if constexpr ( stage )
	{
		Fields( vm, "stage", { "when", "apply" } );
	}
	else
	{
		Fields( vm, periodic ? "every" : "on", { periodic ? "ticks" : "event", "when", "apply" } );
	}
	auto& jobs = program.jobs;
	if ( jobs.size() >= maxJobs )
	{
		luaL_error( vm, "schedule exceeds 16 jobs" );
	}
	Job& job = jobs.emplace_back();
	if constexpr ( periodic )
	{
		job.period = stage ? program.interval : Number( vm, "ticks", UINT32_MAX );
	}
	else
	{
		job.event = String( vm, "event" );
	}
	Terms( vm, "when", job.guards, true );
	Terms( vm, "apply", job.writes, false );
	return 0;
}

int TeamAward( lua_State* vm )
{
	Fields( vm, "teamAward", { "points", "delivery" } );
	auto& plan = Context( vm ).plan;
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
	auto& builder = Context( vm );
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
	auto& plan = Context( vm ).plan;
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
	auto& builder = Context( vm );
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
	lua_pushcfunction( vm, Integer, "integer" );
	lua_setfield( vm, -2, "integer" );
	lua_pushcfunction( vm, Graph, "graph" );
	lua_setfield( vm, -2, "graph" );
	lua_pushcfunction( vm, ( RegisterJob<true, true> ), "stage" );
	lua_setfield( vm, -2, "stage" );
	lua_pushcfunction( vm, RegisterJob<true>, "every" );
	lua_setfield( vm, -2, "every" );
	lua_pushcfunction( vm, RegisterJob<false>, "on" );
	lua_setfield( vm, -2, "on" );
	const std::pair<const char*, Op> operations[] = {
		{ "eq", Op::Equal }, { "lt", Op::Less }, { "ge", Op::AtLeast },
		{ "set", Op::Set }, { "add", Op::Add }, { "sub", Op::Subtract },
	};
	for ( const auto& [name, op] : operations )
	{
		lua_pushinteger( vm, int( op ) );
		lua_pushcclosure( vm, MakeTerm, name, 1 );
		lua_setfield( vm, -2, name );
	}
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
	if ( builder.plan.program )
	{
		error = builder.plan.program->Finalize();
		if ( !error.empty() )
		{
			return {};
		}
	}
	if ( !builder.plan.award && !builder.plan.condition && !builder.plan.force && !builder.plan.program )
	{
		error = "no rules declared";
		return {};
	}
	return builder.plan;
}
} // namespace cb::rules
