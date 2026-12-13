#include "inside.h"

#include "anim_graph.h"
#include "anim_set.h"
#include "character_package.h"
#include "expr.h"
#include "package_format.h"
#include "mod_schema.h"
#include "motions.h"
#include "ozz_check.h"
#include "sheet_names.h"
#include "sheet_parts.h"
#include "sheet_rules.h"
#include "sheet_v1.h"

#include "ozz/animation/runtime/animation.h"
#include "ozz/animation/runtime/local_to_model_job.h"
#include "ozz/animation/runtime/sampling_job.h"
#include "ozz/animation/runtime/skeleton.h"
#include "ozz/base/io/archive.h"
#include "ozz/base/io/stream.h"
#include "ozz/base/maths/soa_transform.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

namespace cb::fuzz
{

namespace
{

namespace fs = std::filesystem;

std::string Root()
{
	const char* set = std::getenv( "CB_SOURCE_DIR" );
	return set != nullptr && *set != 0 ? std::string( set ) : std::string( CB_SOURCE_DIR );
}

std::string ReadFile( const fs::path& path )
{
	std::ifstream in( path, std::ios::binary );
	std::stringstream all;
	all << in.rdbuf();
	return all.str();
}

// The repository's files whose names end with `tail`, in the folders that hold what ships (and the
// tests' sheets), sorted: the same list on every machine with the same checkout.
std::vector<fs::path> Files( const std::string& tail )
{
	std::vector<fs::path> out;
	const fs::path root = Root();
	for ( const char* top : { "characters", "godot", "mods_src", "sdk", "server_mods", "tests/sheets", "tests/sheets2" } )
	{
		std::error_code ec;
		fs::recursive_directory_iterator it( root / top, fs::directory_options::skip_permission_denied, ec ), end;
		for ( ; it != end; it.increment( ec ) )
		{
			const std::string name = it->path().filename().string();
			if ( it->is_directory( ec ) && ( name.empty() || ( name[0] == '.' && name != ".cinderbox" ) || name == "bin" ) )
			{
				it.disable_recursion_pending();
				continue;
			}
			if ( it->is_regular_file( ec ) && name.size() >= tail.size() && name.compare( name.size() - tail.size(), tail.size(), tail ) == 0 )
			{
				out.push_back( it->path() );
			}
		}
	}
	std::sort( out.begin(), out.end() );
	return out;
}

// The names the server's mods declare (godot/.cinderbox/names.cfg, which its build writes), as a
// schema: what the simulation resolves a name against.
ModSchema SchemaOf( const std::string& names )
{
	ModSchema schema;
	std::istringstream lines( names );
	std::string line;
	uint16_t slots[3] = {};
	while ( std::getline( lines, line ) )
	{
		std::istringstream words( line );
		std::string kind, name, a, b;
		words >> kind >> name >> a >> b;
		if ( kind == "field" )
		{
			BoardField f;
			f.name = name;
			f.type = a == "float" ? BoardType::Float : a == "bool" ? BoardType::Bool : BoardType::Int;
			f.scope = b == "global" ? BoardScope::Global : b == "private" ? BoardScope::Private : BoardScope::Entity;
			f.slot = slots[size_t( f.scope )]++;
			schema.fields.push_back( f );
		}
		else if ( kind == "event" )
		{
			schema.events.push_back( name );
		}
		else if ( kind == "action" )
		{
			ModAction action;
			action.name = name;
			action.bit = uint8_t( schema.actions.size() );
			action.key = a;
			schema.actions.push_back( action );
		}
		else if ( kind == "item" )
		{
			schema.itemKinds.push_back( name );
		}
		else if ( kind == "status" )
		{
			schema.statuses.push_back( name );
		}
		else if ( kind == "intent" )
		{
			schema.intents.push_back( name );
		}
	}
	schema.eventsForEveryone.assign( schema.events.size(), 0 );
	return schema;
}

struct Owner
{
	std::string set; // its name ("frag.grenade")
	std::string parts;
	std::vector<std::pair<std::string, std::string>> sheets; // as its parts name them, and their text
	std::vector<std::pair<std::string, std::string>> project; // the project's other sheets: what one extends, its mod's common file
};

// An owner's sheet by its path: its own (as damaged), else its project's.
bool OwnerSheet( const Owner& owner, const std::string& path, std::string& out )
{
	for ( const auto* list : { &owner.sheets, &owner.project } )
	{
		for ( const auto& [one, its] : *list )
		{
			if ( one == path )
			{
				out = its;
				return true;
			}
		}
	}
	return false;
}

sheet::Strings OwnerSheets( const Owner& owner )
{
	sheet::Strings out;
	for ( const auto* list : { &owner.sheets, &owner.project } )
	{
		for ( const auto& one : *list )
		{
			out.push_back( one.first );
		}
	}
	return out;
}

struct Pack
{
	std::string folder; // in an item: "characters/<name>/" or "anim/<pack>/"
	std::string name;
	bool character = false;
	std::vector<std::pair<std::string, std::string>> files; // anim.cfg, graph.cfg, hitboxes.cfg, then the .ozz
};

struct Shipped
{
	ModSchema schema;
	sheet::Names names;
	std::string used; // what a sheet's "uses" is given
	std::string base, common; // what a version 2 sheet extends, and its mod's common file
	std::vector<std::string> expressions;
	std::vector<std::string> sheets;
	std::vector<Owner> owners;
	std::vector<std::string> motions; // the owners' sets as the server compiles them
	std::vector<std::string> graphs;
	std::vector<Pack> packs;
	std::vector<std::string> items;
	std::vector<std::string> ozz;
};

const Shipped& TheShipped()
{
	static const Shipped shipped = [] {
		Shipped s;
		const fs::path root = Root();
		const std::string names = ReadFile( root / "godot/.cinderbox/names.cfg" );
		s.schema = SchemaOf( names );
		sheet::ReadNames( names, s.names );
		s.used = ReadFile( root / "tests/sheets/every_word.cbsheet" );
		s.base = ReadFile( root / "server_mods/gun/client/rules/gun.cbsheet" );
		s.common = ReadFile( root / "server_mods/brawl/client/rules/common.cbsheet" );
		s.expressions = { "", "1", "true", "a + b * 2", "(a + b) * 2", "-a", "not a and b or c", "!a == 3", "?combat.health", "combat.health < 50",
						  "$other:combat.health > 0", "^^:combat.dead", "item:gun.rounds > 0", "held.jump and not grounded",
						  "motion.dash.moves.Dash", "ready.brawl.fist", "remaining.stunned * 2", "curve(Falloff, distance / 8)",
						  "using.gun.pistol or carried.frag.grenade", "speed > 0.5 && grounded || airborne_time > 0.2", "1e-3 / 0",
						  "(distance < frag.radius) * (1 - distance / frag.radius)", "pressed.reload", "$local@pickup.target:x" };
		for ( const fs::path& p : Files( ".cbsheet" ) )
		{
			s.sheets.push_back( ReadFile( p ) );
		}
		for ( const fs::path& p : Files( ".cfg" ) )
		{
			const std::string folder = p.parent_path().filename().string();
			if ( folder == "motions" )
			{
				Owner owner;
				owner.set = p.stem().string();
				owner.parts = ReadFile( p );
				sheet::OwnerParts parts;
				std::string why;
				if ( sheet::ReadParts( owner.parts, parts, why ) == false )
				{
					continue;
				}
				const fs::path project = p.parent_path().parent_path().parent_path(); // (from its .cinderbox/motions)
				for ( const sheet::OwnerParts::Sheet& one : parts.sheets )
				{
					owner.sheets.push_back( { one.path, ReadFile( project / one.path ) } );
				}
				for ( const std::string& one : sheet::SheetsInFolder( project.string() ) )
				{
					const std::string path = one.substr( 6 ); // (res://)
					if ( std::none_of( owner.sheets.begin(), owner.sheets.end(), [&]( const auto& mine ) { return mine.first == path; } ) )
					{
						owner.project.push_back( { path, ReadFile( project / path ) } );
					}
				}
				s.owners.push_back( owner );
			}
			else if ( folder == "items" )
			{
				s.items.push_back( ReadFile( p ) );
			}
			else if ( p.filename() == "graph.cfg" )
			{
				s.graphs.push_back( ReadFile( p ) );
			}
			else if ( p.filename() == "anim.cfg" )
			{
				Pack pack;
				pack.name = folder;
				pack.character = p.parent_path().parent_path().filename() == "characters";
				pack.folder = ( pack.character ? "characters/" : "anim/" ) + folder + "/";
				const fs::path dir = p.parent_path();
				for ( const char* file : { "anim.cfg", "graph.cfg", "hitboxes.cfg" } )
				{
					pack.files.push_back( { file, ReadFile( dir / file ) } );
				}
				std::vector<fs::path> archives;
				for ( const fs::directory_entry& e : fs::directory_iterator( dir ) )
				{
					if ( e.path().extension() == ".ozz" )
					{
						archives.push_back( e.path() );
					}
				}
				std::sort( archives.begin(), archives.end() );
				for ( const fs::path& a : archives )
				{
					pack.files.push_back( { a.filename().string(), ReadFile( a ) } );
				}
				if ( archives.empty() == false )
				{
					s.packs.push_back( pack );
				}
			}
		}
		for ( const fs::path& p : Files( ".ozz" ) )
		{
			s.ozz.push_back( ReadFile( p ) );
		}
		for ( const Owner& owner : s.owners )
		{
			sheet::OwnerParts parts;
			std::string why, text;
			auto read = [&owner]( const std::string& path, std::string& out ) { return OwnerSheet( owner, path, out ); };
			auto list = [&owner]() { return OwnerSheets( owner ); };
			if ( sheet::ReadParts( owner.parts, parts, why ) && sheet::MotionsFromParts( parts, read, text, why, list ) )
			{
				s.motions.push_back( text );
			}
		}
		return s;
	}();
	return shipped;
}

std::string Text( const uint8_t* data, size_t size )
{
	return std::string( reinterpret_cast<const char*>( data ), size );
}

void Expression( const std::string& text, const Shipped& s )
{
	expr::Program program;
	std::string error, warnings;
	if ( expr::Compile( text, program, error ) )
	{
		expr::Evaluate( program, []( const std::string& name, float& value ) {
			value = float( name.size() ) - 4.0f;
			return name.size() % 3 != 0;
		} );
	}
	AnimExpr compiled;
	if ( CompileAnimExpr( text, s.schema, compiled, error, warnings ) )
	{
		AnimGraphInputs inputs;
		inputs.builtins[0] = 1.5f;
		EvaluateAnimExpr( compiled, inputs, 0.25f );
	}
}

void Sheet( const std::string& text, const Shipped& s )
{
	sheet::SetSheetLoader( [&s]( const std::string& path, std::string& out ) {
		out = path == "res://base.cbsheet" ? s.base : path == "res://common.cbsheet" ? s.common : s.used;
		return path.rfind( "res://", 0 ) == 0;
	} );
	// (A version 2 sheet's extends and common file: found among these by their kind lines.)
	sheet::SetSheetLister( []() { return sheet::Strings{ "res://base.cbsheet", "res://common.cbsheet" }; } );
	// (SheetMistakes parses it, reads its declarations and checks its expressions and names.)
	sheet::Strings errors, mistakes;
	sheet::SheetMistakes( text, s.names, mistakes );
	std::string formatted, why;
	if ( sheet::FormatSheet( text, formatted, why ) )
	{
		sheet::ParseRules( formatted, errors );
	}
	sheet::SetSheetLoader( nullptr );
	sheet::SetSheetLister( nullptr );
}

void MotionSet( const Owner& base, size_t which, const std::string& text, const Shipped& s )
{
	Owner owner = base;
	if ( which == 0 )
	{
		owner.parts = text;
	}
	else
	{
		owner.sheets[which - 1].second = text;
	}
	sheet::OwnerParts parts;
	std::string why, motions;
	auto read = [&owner]( const std::string& path, std::string& out ) { return OwnerSheet( owner, path, out ); };
	auto list = [&owner]() { return OwnerSheets( owner ); };
	if ( sheet::ReadParts( owner.parts, parts, why ) && sheet::MotionsFromParts( parts, read, motions, why, list ) )
	{
		std::vector<Motion> compiled;
		std::string warnings;
		CompileMotionSet( owner.set, motions, s.schema, compiled, why, warnings );
	}
}

// A clip sampled as a body's pose is: at times forward, back, and far apart, the same context
// throughout; then its joints put in place.
void Sample( const ozz::animation::Animation& clip, const ozz::animation::Skeleton* skeleton )
{
	const int tracks = std::max( clip.num_tracks(), skeleton != nullptr ? skeleton->num_joints() : 0 );
	ozz::animation::SamplingJob::Context context( tracks );
	std::vector<ozz::math::SoaTransform> locals( size_t( ( tracks + 3 ) / 4 ) );
	std::vector<ozz::math::Float4x4> models( size_t( skeleton != nullptr ? skeleton->num_joints() : 0 ) );
	for ( float ratio : { 0.0f, 0.1f, 0.35f, 0.3f, 1.0f, 0.95f, 0.0f, 0.5f, 0.49f, 0.51f, 0.05f, 0.999f, 0.2f } )
	{
		ozz::animation::SamplingJob sampling;
		sampling.animation = &clip;
		sampling.context = &context;
		sampling.ratio = ratio;
		sampling.output = ozz::make_span( locals );
		if ( sampling.Run() && skeleton != nullptr && clip.num_tracks() == skeleton->num_joints() )
		{
			ozz::animation::LocalToModelJob place;
			place.skeleton = skeleton;
			place.input = ozz::make_span( locals );
			place.output = ozz::make_span( models );
			place.Run();
		}
	}
}

void Ozz( const std::string& bytes )
{
	std::string why;
	const anim::OzzKind kind = anim::CheckOzz( bytes, why );
	if ( kind == anim::OzzKind::None )
	{
		return;
	}
	ozz::io::MemoryStream stream;
	stream.Write( bytes.data(), bytes.size() );
	stream.Seek( 0, ozz::io::Stream::kSet );
	ozz::io::IArchive archive( &stream );
	if ( kind == anim::OzzKind::Skeleton )
	{
		ozz::animation::Skeleton skeleton;
		archive >> skeleton;
		std::vector<ozz::math::SoaTransform> rest( skeleton.joint_rest_poses().begin(), skeleton.joint_rest_poses().end() );
		std::vector<ozz::math::Float4x4> models( size_t( skeleton.num_joints() ) );
		ozz::animation::LocalToModelJob place;
		place.skeleton = &skeleton;
		place.input = ozz::make_span( rest );
		place.output = ozz::make_span( models );
		place.Run();
		return;
	}
	ozz::animation::Animation clip;
	archive >> clip;
	Sample( clip, nullptr );
}

void LoadPack( const Pack& base, size_t which, const std::string& bytes )
{
	package::Package item;
	for ( size_t f = 0; f < base.files.size(); ++f )
	{
		package::Chunk c;
		const std::string& name = base.files[f].first;
		c.kind = name.size() > 4 && name.compare( name.size() - 4, 4, ".ozz" ) == 0 ? package::ChunkKind::Ozz : package::ChunkKind::SimCfg;
		c.name = base.folder + name;
		const std::string& its = f == which ? bytes : base.files[f].second;
		c.bytes.assign( its.begin(), its.end() );
		item.chunks.push_back( std::move( c ) );
	}
	std::string error, warnings;
	std::shared_ptr<const anim::AnimSet> set;
	if ( base.character )
	{
		std::shared_ptr<const CharacterAsset> character = LoadCharacterPackage( item, base.name, error, warnings );
		set = character != nullptr ? character->animations : nullptr;
	}
	else
	{
		set = LoadAnimPack( item, base.name, error, warnings );
	}
	if ( set == nullptr )
	{
		return;
	}
	CompileAnimGraph( set->GraphText(), TheShipped().schema, error, warnings );
	// Its clips, by the names its anim.cfg gives them ("clip.Walk = clip_0.ozz").
	std::istringstream lines( which == 0 ? bytes : base.files[0].second );
	std::string line;
	while ( std::getline( lines, line ) )
	{
		const size_t eq = line.find( '=' );
		if ( line.rfind( "clip.", 0 ) != 0 || eq == std::string::npos )
		{
			continue;
		}
		std::string name = line.substr( 5, eq - 5 );
		name.erase( name.find_last_not_of( " \t" ) + 1 );
		if ( const ozz::animation::Animation* clip = set->NamedClip( name ) )
		{
			Sample( *clip, &set->Skeleton() );
		}
	}
}

} // namespace

void Inside( const uint8_t* data, size_t size )
{
	if ( size == 0 )
	{
		return;
	}
	const Shipped& s = TheShipped();
	const char kind = char( data[0] );
	++data;
	--size;
	switch ( kind )
	{
		case 'e':
			Expression( Text( data, size ), s );
			break;
		case 's':
			Sheet( Text( data, size ), s );
			break;
		case 'm':
			if ( size >= 2 && s.owners.empty() == false )
			{
				const Owner& owner = s.owners[data[0] % s.owners.size()];
				MotionSet( owner, data[1] % ( owner.sheets.size() + 1 ), Text( data + 2, size - 2 ), s );
			}
			break;
		case 'c':
		{
			std::vector<Motion> compiled;
			std::string error, warnings;
			CompileMotionSet( "fuzz.set", Text( data, size ), s.schema, compiled, error, warnings );
			break;
		}
		case 'g':
		{
			std::string error, warnings;
			CompileAnimGraph( Text( data, size ), s.schema, error, warnings );
			break;
		}
		case 'a':
			if ( size >= 2 && s.packs.empty() == false )
			{
				const Pack& pack = s.packs[data[0] % s.packs.size()];
				LoadPack( pack, data[1] % pack.files.size(), Text( data + 2, size - 2 ) );
			}
			break;
		case 'i':
		{
			ItemShape shape;
			ItemProperties properties;
			std::string error;
			ParseItemShape( Text( data, size ), shape, error, &properties );
			break;
		}
		case 'o':
			Ozz( Text( data, size ) );
			break;
		default:
			break;
	}
}

std::vector<std::vector<uint8_t>> InsideSeeds()
{
	const Shipped& s = TheShipped();
	std::vector<std::vector<uint8_t>> out;
	auto add = [&out]( std::initializer_list<uint8_t> head, const std::string& rest ) {
		std::vector<uint8_t> one( head );
		one.insert( one.end(), rest.begin(), rest.end() );
		out.push_back( std::move( one ) );
	};
	for ( const std::string& e : s.expressions )
	{
		add( { 'e' }, e );
	}
	for ( const std::string& sheet : s.sheets )
	{
		add( { 's' }, sheet );
	}
	for ( size_t o = 0; o < s.owners.size(); ++o )
	{
		add( { 'm', uint8_t( o ), 0 }, s.owners[o].parts );
		for ( size_t k = 0; k < s.owners[o].sheets.size(); ++k )
		{
			add( { 'm', uint8_t( o ), uint8_t( k + 1 ) }, s.owners[o].sheets[k].second );
		}
	}
	for ( const std::string& m : s.motions )
	{
		add( { 'c' }, m );
	}
	for ( const std::string& g : s.graphs )
	{
		add( { 'g' }, g );
	}
	for ( size_t p = 0; p < s.packs.size(); ++p )
	{
		for ( size_t f = 0; f < s.packs[p].files.size(); ++f )
		{
			add( { 'a', uint8_t( p ), uint8_t( f ) }, s.packs[p].files[f].second );
		}
	}
	for ( const std::string& i : s.items )
	{
		add( { 'i' }, i );
	}
	for ( const std::string& o : s.ozz )
	{
		add( { 'o' }, o );
	}
	return out;
}

} // namespace cb::fuzz
