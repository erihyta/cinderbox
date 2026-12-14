// A scene built from its chunk (scene_bake.h): the approved kinds, each property as Godot lists it.

#include "scene_bake.h"

#include "approved_kinds.h"
#include "cooked_looks.h"
#include "scene_values.h"
#include "terrain.h"

#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace cb::gd
{

using namespace scenes;
using package::ApprovedKind;
using package::Value;
using package::ValueKind;

namespace
{

constexpr size_t kMostText = 16384;		// a text's bytes
constexpr size_t kMostElements = 65536; // a raw array's
constexpr size_t kMostKeys = 4096;		// a track's
constexpr float kMostPart = 1e9f;		// a vector's part
constexpr float kMostColor = 1e4f;

// The kinds of animation tracks a package may have: values and places. (Not a method called, a sound
// played, another animation.)
enum class TrackKind
{
	None,
	Value,
	Place, // a position or a scale: a time, a weight and three numbers a key
	Turn,  // a rotation: a time, a weight and four
	Bezier,
};
TrackKind TrackKindOf( const std::string& name )
{
	return name == "value"											? TrackKind::Value
		   : name == "position_3d" || name == "scale_3d"			? TrackKind::Place
		   : name == "rotation_3d"									? TrackKind::Turn
		   : name == "bezier"										? TrackKind::Bezier
																	: TrackKind::None;
}

const Value* Entry( const Value& table, const char* key )
{
	for ( size_t i = 0; i + 1 < table.values.size(); i += 2 )
	{
		if ( table.values[i].text == key )
		{
			return &table.values[i + 1];
		}
	}
	return nullptr;
}

// A track's keys, as Godot keeps them for its kind: each key's parts there, as many of each.
bool KeysFit( TrackKind kind, const Value& keys )
{
	if ( kind == TrackKind::Place || kind == TrackKind::Turn )
	{
		const size_t each = kind == TrackKind::Place ? 5 : 6;
		return keys.kind == ValueKind::Floats && keys.floats.size() % each == 0 && keys.floats.size() / each <= kMostKeys;
	}
	const Value* times = keys.kind == ValueKind::Table ? Entry( keys, "times" ) : nullptr;
	if ( times == nullptr || times->kind != ValueKind::Floats || times->floats.size() > kMostKeys )
	{
		return false;
	}
	const size_t n = times->floats.size();
	if ( kind == TrackKind::Bezier )
	{
		const Value* points = Entry( keys, "points" );
		const Value* modes = Entry( keys, "handle_modes" );
		return points != nullptr && points->kind == ValueKind::Floats && points->floats.size() == 5 * n &&
			   ( modes == nullptr || ( modes->kind == ValueKind::Ints && modes->wholes.size() == n ) );
	}
	const Value* transitions = Entry( keys, "transitions" );
	const Value* values = Entry( keys, "values" );
	const Value* update = Entry( keys, "update" );
	return transitions != nullptr && transitions->kind == ValueKind::Floats && transitions->floats.size() == n && values != nullptr &&
		   values->kind == ValueKind::List && values->values.size() == n && ( update == nullptr || ( update->whole >= 0 && update->whole <= 2 ) ) &&
		   std::none_of( values->values.begin(), values->values.end(), []( const Value& v ) { return package::IsArray( v.kind ) || v.kind == ValueKind::Texts; } );
}

class SceneBuilder
{
public:
	SceneBuilder( const package::Package& item, size_t chunk, const package::Scene& scene, LeftOut* left, PackageResources& shared )
		: m_item( item )
		, m_chunk( chunk )
		, m_scene( scene )
		, m_left( left )
		, m_shared( shared )
	{
		for ( const std::string& name : scene.names )
		{
			m_names.push_back( FromUtf8( name ) );
		}
	}

	Node* Build()
	{
		for ( const package::SceneResource& r : m_scene.resources )
		{
			m_resources.push_back( Make( r ) );
		}
		static const char* const kBases[] = { "Node", "Node3D", "Control", "Node2D" };
		std::vector<Node*> nodes;
		for ( const package::SceneNode& n : m_scene.nodes )
		{
			const bool root = n.parent == package::kNoParent;
			const String name = FromUtf8( n.name );
			const String path = root ? String( "." ) : m_paths[n.parent] == String( "." ) ? name : m_paths[n.parent] + String( "/" ) + name;
			m_paths.push_back( path );
			auto said = [&]( const String& property, const String& what ) {
				if ( m_left != nullptr )
				{
					m_left->Add( path, property, Its( property, what ) );
				}
			};
			const ApprovedKind* kind = KindOf( n.kind, "Node" );
			Node* node = kind != nullptr && kind->treat == package::Treat::Build ? Object::cast_to<Node>( Kinds()->instantiate( m_names[n.kind] ) ) : nullptr;
			String missing;
			if ( node != nullptr )
			{
				SetAll( node, *kind, n.properties, said );
				if ( Spend( node, *kind ) == false )
				{
					memdelete( node );
					node = nullptr;
					missing = "would make more than a scene may have made (a " + m_names[n.kind] + ")";
				}
				if ( terrain::Is( node ) )
				{
					Array regions;
					String why;
					for ( const package::Property& p : n.properties )
					{
						if ( m_scene.names[p.name] == terrain::kRegions && p.value.kind == ValueKind::List && p.value.values.size() <= package::kMostEntries )
						{
							regions = Whole( p.value );
							LeftOf( p.value, why );
						}
					}
					if ( const String not_shown = terrain::Hold( node, regions ); not_shown.is_empty() == false || why.is_empty() == false )
					{
						said( "regions", why + not_shown );
					}
				}
			}
			else if ( kind == nullptr || kind->treat != package::Treat::Place )
			{
				missing = "is a " + m_names[n.kind] + ", which this game does not show here (an empty " + String( kBases[size_t( n.base )] ) + " is in its place)";
			}
			if ( node == nullptr )
			{
				// An empty one in its place: what is under it stands where it did.
				const char* base = kBases[size_t( n.base )];
				node = Object::cast_to<Node>( Kinds()->instantiate( base ) );
				SetAll( node, ApprovedKind{ base, 0xFF }, n.properties, []( const String&, const String& ) {} );
				if ( missing.is_empty() == false && m_left != nullptr )
				{
					m_left->Add( path, "", missing );
				}
			}
			node->set_name( name );
			if ( root )
			{
				SetBesides( node, n.properties );
			}
			else
			{
				nodes[n.parent]->add_child( node );
			}
			if ( m_scene.use == package::SceneUse::Map )
			{
				SetLook( node, n.properties );
			}
			nodes.push_back( node );
		}
		for ( size_t i = 1; i < nodes.size(); ++i )
		{
			nodes[i]->set_owner( nodes[0] );
		}
		for ( size_t i = 0; i < nodes.size(); ++i )
		{
			if ( auto* player = Object::cast_to<AnimationPlayer>( nodes[i] ) )
			{
				CheckTracks( nodes[0], player, m_paths[i] );
			}
			if ( auto* skeleton = Object::cast_to<Skeleton3D>( nodes[i] ) )
			{
				CheckBones( skeleton );
			}
		}
		return nodes[0];
	}

private:
	struct Made
	{
		String kind;
		Variant held;	// NIL: not built
		String missing; // why not
		std::vector<String> left;
	};

	static String Its( const String& property, const String& what )
	{
		return "its " + property + ( what.begins_with( ":" ) ? String() : String( " " ) ) + what;
	}

	// The approved kind of a name, for this scene's use; null: none, or no `base` (a resource where a
	// node is).
	const ApprovedKind* KindOf( uint16_t name, const char* base ) const
	{
		const ApprovedKind* kind = package::ApprovedFor( m_scene.names[name], m_scene.use );
		return kind != nullptr && Kinds()->is_parent_class( m_names[name], base ) && PlainOf( m_names[name] ).object != nullptr ? kind : nullptr;
	}

	Made Make( const package::SceneResource& r )
	{
		Made made;
		made.kind = m_names[r.kind];
		made.missing = "is a " + made.kind + ", which this game does not show";
		const ApprovedKind* kind = KindOf( r.kind, "Resource" );
		if ( kind == nullptr )
		{
			return made;
		}
		auto said = [&]( const String& property, const String& what ) { made.left.push_back( Its( property, what ) ); };
		if ( made.kind == String( "Shader" ) )
		{
			made.held = OurShader( r );
			made.missing = "is a shader that is not one of the game's";
			return made;
		}
		if ( made.kind == String( "PackedScene" ) )
		{
			made.held = Part( r, made.left );
			made.missing = "is a scene with nothing in it";
			return made;
		}
		made.held = Kinds()->instantiate( made.kind );
		auto* resource = Object::cast_to<Resource>( made.held );
		if ( auto* mesh = Object::cast_to<ArrayMesh>( resource ) )
		{
			// (Its arrays first: its surfaces' materials are its surfaces'.)
			for ( const package::Property& p : r.properties )
			{
				const auto* arrays = p.value.kind == ValueKind::Chunk ? std::get_if<package::Mesh>( &m_item.chunks[size_t( p.value.whole )].read ) : nullptr;
				if ( arrays != nullptr && mesh->get_surface_count() == 0 )
				{
					AddSurfaces( *arrays, mesh );
					mesh->set_meta( "cb_bones", int64_t( arrays->boneCount ) );
				}
			}
		}
		if ( auto* animation = Object::cast_to<Animation>( resource ) )
		{
			AddTracks( *animation, r.properties, said );
		}
		SetAll( resource, *kind, r.properties, said );
		if ( Spend( resource, *kind ) == false )
		{
			made.held = Variant(); // (Godot makes pictures at the frame's end: this one not)
			made.missing = "would make more than a scene may have made (a " + made.kind + ")";
		}
		return made;
	}

	// A scene a resource holds: its nodes built as any scene's, packed again for the resource to make its own of.
	Variant Part( const package::SceneResource& r, std::vector<String>& left )
	{
		for ( const package::Property& p : r.properties )
		{
			const auto* nodes = p.value.kind == ValueKind::Chunk ? std::get_if<package::Scene>( &m_item.chunks[size_t( p.value.whole )].read ) : nullptr;
			if ( nodes == nullptr || nodes->use != package::SceneUse::Part || m_scene.use == package::SceneUse::Part )
			{
				continue;
			}
			LeftOut missed;
			Node* root = BuildBaked( m_item, size_t( p.value.whole ), &missed, &m_shared );
			if ( root == nullptr )
			{
				continue;
			}
			for ( const String& what : missed.said )
			{
				left.push_back( what );
			}
			Ref<PackedScene> packed;
			packed.instantiate();
			packed->pack( root );
			memdelete( root );
			// (What every resource that takes it makes of it again: counted each time.)
			int64_t vertices = 0;
			for ( uint16_t chunk : nodes->chunks )
			{
				if ( const auto* mesh = std::get_if<package::Mesh>( &m_item.chunks[chunk].read ) )
				{
					for ( const package::Surface& surface : mesh->surfaces )
					{
						vertices += surface.vertexCount;
					}
				}
			}
			m_parts[packed->get_instance_id()] = int64_t( nodes->nodes.size() ) * kPartNode + vertices;
			return packed;
		}
		return Variant();
	}

	// One of the game's own shaders, by its name; NIL: none (a modder's own text is kept in the package,
	// and not built).
	Variant OurShader( const package::SceneResource& r ) const
	{
		for ( const package::Property& p : r.properties )
		{
			const std::string& name = p.value.text;
			if ( m_scene.names[p.name] != "name" || name.empty() || name.size() > 64 ||
				 std::any_of( name.begin(), name.end(), []( char c ) { return ( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '_' ) == false; } ) )
			{
				continue;
			}
			for ( const char* folder : kShaderFolders )
			{
				const String path = String( folder ) + FromUtf8( name ) + String( ".gdshader" );
				if ( ResourceLoader::get_singleton()->exists( path, "Shader" ) )
				{
					return Ref<Shader>( ResourceLoader::get_singleton()->load( path, "Shader" ) );
				}
			}
		}
		return Variant();
	}

	// What Godot makes of it, off what a scene may have made: false when that is more than is left.
	bool Spend( Object* object, const ApprovedKind& kind )
	{
		const PackedStringArray words = String( kind.makes ).split( " ", false );
		if ( words.is_empty() )
		{
			return true;
		}
		const bool vertices = words[0] == String( "vertices" );
		int64_t& left = words[0] == String( "pixels" ) ? m_pixels : vertices ? m_vertices : m_particles;
		int64_t made = vertices ? 3 : 1; // (a shape's: a few sides of so many by so many)
		for ( int64_t i = 1; i < words.size(); ++i )
		{
			made *= std::max<int64_t>( int64_t( object->get( words[i] ) ) + ( vertices ? 2 : 0 ), 1 );
		}
		left -= made;
		return left >= 0;
	}

	// Sets what may be set of `properties`; `said` gets each other one and why.
	template <typename Said>
	void SetAll( Object* object, const ApprovedKind& kind, const std::vector<package::Property>& properties, const Said& said )
	{
		KnownProperties grown;
		bool stale = true;
		m_looks += 1;
		int64_t entries = 0; // (of what it grows by)
		// ("item/" of "item/?/name": what each entry it grew by has.)
		const std::string growing = std::string( kind.grows ).substr( 0, std::min( std::string( kind.grows ).find_first_of( "?#" ), std::string( kind.grows ).size() ) );
		for ( const package::Property& p : properties )
		{
			const String& name = m_names[p.name];
			const std::string& plain = m_scene.names[p.name];
			// (What the bake drops is dropped here too: a package made by hand may name it, a folder to read say.)
			if ( Never( name ) || package::Lists( kind.drops, plain ) || name.begins_with( "cinderbox/" ) || name == String( "_surfaces" ) || plain.rfind( "tracks/", 0 ) == 0 )
			{
				continue;
			}
			Known entry;
			const Known* known = nullptr;
			if ( kind.grows[0] != 0 && package::Grows( kind, plain, entries ) )
			{
				entry.type = p.value.kind == ValueKind::Resource ? Variant::OBJECT : Variant::STRING;
				entry.kind = "AnimationLibrary"; // (a player's libraries: the one kind that grows by resources)
				entries += 1;
				known = &entry;
			}
			const bool ofEntry = growing.empty() == false && plain.compare( 0, growing.size(), growing ) == 0;
			known = known != nullptr ? known : KnownOf( object, name, grown, stale, m_looks, ofEntry );
			Variant value;
			String why;
			if ( known == nullptr )
			{
				said( name, "(no property of its kind here)" );
				continue;
			}
			if ( p.value.kind == ValueKind::Int && known != &entry && object->get( name ) == Variant( p.value.whole ) )
			{
				continue; // (as it came: Godot's own "none" may be outside its own limits)
			}
			if ( Fits( *known, kind, plain, p.value, value, why ) == false )
			{
				said( name, why );
				continue;
			}
			if ( why.is_empty() == false )
			{
				said( name, why ); // (set, but not all of it)
			}
			object->set( name, value );
			stale = true;
		}
	}

	// What the bake says besides the nodes, as the root's metadata.
	void SetBesides( Node* root, const std::vector<package::Property>& properties )
	{
		for ( const package::Property& p : properties )
		{
			const String& name = m_names[p.name];
			Known known;
			known.type = name == String( "cinderbox/carried" ) ? Variant::TRANSFORM3D : Variant::OBJECT;
			known.kind = name == String( "cinderbox/icon" ) ? "Texture2D" : "AnimationLibrary";
			Variant value;
			String why;
			if ( ( name == String( "cinderbox/carried" ) || name == String( "cinderbox/icon" ) || name == String( "cinderbox/tracks" ) ) &&
				 Fits( known, ApprovedKind{ "", 0 }, m_scene.names[p.name], p.value, value, why ) )
			{
				root->set_meta( "cb_" + name.substr( 11 ), value );
			}
		}
	}

	// Which of the map's entities it is (a number its baked map names).
	void SetLook( Node* node, const std::vector<package::Property>& properties )
	{
		for ( const package::Property& p : properties )
		{
			if ( m_names[p.name] == String( "cinderbox/look" ) && p.value.kind == ValueKind::Int && p.value.whole >= 0 && p.value.whole < package::kMaxSceneNodes )
			{
				node->set_meta( "cb_look", p.value.whole );
			}
		}
	}

	// An animation's tracks of the kinds a package may have, in their order. (Where they go is checked
	// once the nodes are there: CheckTracks.)
	template <typename Said>
	void AddTracks( Animation& animation, const std::vector<package::Property>& properties, const Said& said )
	{
		std::map<int64_t, std::map<std::string, const Value*>> tracks;
		for ( const package::Property& p : properties )
		{
			const std::string& name = m_scene.names[p.name];
			const size_t slash = name.find( '/', 7 );
			if ( name.rfind( "tracks/", 0 ) == 0 && slash != std::string::npos && slash <= 12 )
			{
				tracks[String( name.substr( 7, slash - 7 ).c_str() ).to_int()][name.substr( slash + 1 )] = &p.value;
			}
		}
		for ( auto& [number, parts] : tracks )
		{
			const Value* type = parts.count( "type" ) != 0 ? parts["type"] : nullptr;
			const Value* path = parts.count( "path" ) != 0 ? parts["path"] : nullptr;
			const Value* keys = parts.count( "keys" ) != 0 ? parts["keys"] : nullptr;
			const TrackKind kind = type != nullptr ? TrackKindOf( type->text ) : TrackKind::None;
			const String which = "track " + String::num_int64( number ) + ( path != nullptr ? " (" + FromUtf8( path->text ) + ")" : String() );
			if ( path == nullptr || path->kind != ValueKind::Path || animation.get_track_count() >= package::kMostEntries )
			{
				said( which, "(nowhere to go)" );
				continue;
			}
			if ( kind == TrackKind::None )
			{
				said( which, "(a track of values or places only: not a " + ( type != nullptr ? FromUtf8( type->text ) : String( "?" ) ) + ")" );
				continue;
			}
			if ( keys == nullptr || KeysFit( kind, *keys ) == false )
			{
				said( which, "(its keys)" );
				continue;
			}
			const String at = "tracks/" + String::num_int64( animation.get_track_count() ) + "/";
			animation.set( at + String( "type" ), FromUtf8( type->text ) );
			animation.set( at + String( "path" ), NodePath( FromUtf8( path->text ) ) );
			for ( const char* setting : { "interp", "loop_wrap", "enabled" } )
			{
				auto found = parts.find( setting );
				const bool whole = std::string( setting ) == "interp";
				if ( found != parts.end() && found->second->kind == ( whole ? ValueKind::Int : ValueKind::Bool ) && found->second->whole >= 0 && found->second->whole <= 4 )
				{
					animation.set( at + String( setting ), whole ? Variant( found->second->whole ) : Variant( found->second->whole != 0 ) );
				}
			}
			animation.set( at + String( "keys" ), Whole( *keys ) );
		}
	}

	// A value, lists and tables with what they hold (resources too). NIL: what it may not hold.
	Variant Whole( const Value& v )
	{
		switch ( v.kind )
		{
			case ValueKind::List:
			{
				Array out;
				for ( const Value& inner : v.values )
				{
					out.push_back( Whole( inner ) );
				}
				return out;
			}
			case ValueKind::Table:
			{
				Dictionary out;
				for ( size_t i = 0; i + 1 < v.values.size(); i += 2 )
				{
					out[Whole( v.values[i] )] = Whole( v.values[i + 1] );
				}
				return out;
			}
			case ValueKind::Resource:
				return m_resources[size_t( v.whole )].held;
			case ValueKind::Chunk:
				return Picture( uint16_t( v.whole ) );
			default:
				return PlainVariant( Bounded( v ) );
		}
	}

	Ref<Texture2D> Picture( uint16_t chunk )
	{
		auto [at, fresh] = m_shared.pictures.emplace( chunk, Ref<Texture2D>() );
		if ( fresh )
		{
			if ( const auto* texture = std::get_if<package::Texture>( &m_item.chunks[chunk].read ) )
			{
				at->second = PictureOf( *texture );
			}
		}
		return at->second;
	}

	// A value as the property takes it: of its type, within its limits. False, and why, when it does not;
	// true with a why when something of it was left out.
	bool Fits( const Known& k, const ApprovedKind& kind, const std::string& name, const Value& v, Variant& out, String& why )
	{
		switch ( v.kind )
		{
			case ValueKind::Bool:
				out = v.whole != 0;
				break;
			case ValueKind::Int:
			{
				out = v.whole;
				if ( k.type != Variant::INT )
				{
					break;
				}
				if ( k.hint == PROPERTY_HINT_ENUM )
				{
					why = IsChoice( k.hintText, v.whole ) ? String() : "(" + String::num_int64( v.whole ) + ", none of its choices)";
					return why.is_empty();
				}
				if ( IsMask( k ) )
				{
					out = v.whole & 0xFFFFFFFFll;
					break;
				}
				double lo, hi;
				LimitsOf( k, &kind, name, true, lo, hi );
				const int64_t kept = std::clamp( v.whole, int64_t( lo ), int64_t( hi ) );
				why = kept != v.whole ? "(" + String::num_int64( v.whole ) + " made " + String::num_int64( kept ) + ", the most it may be)" : String();
				out = kept;
				break;
			}
			case ValueKind::Float:
			{
				double lo, hi;
				LimitsOf( k, &kind, name, false, lo, hi );
				const double kept = std::clamp( v.number, lo, hi );
				why = Near( kept, v.number ) == false ? "(" + String::num( v.number ) + " made " + String::num( kept ) + ", the most it may be)" : String();
				out = Near( kept, v.number ) ? v.number : kept;
				break;
			}
			case ValueKind::Text:
			case ValueKind::Name:
				if ( v.text.size() > kMostText )
				{
					why = "(a text of more than " + String::num_int64( int64_t( kMostText ) ) + " bytes)";
					return false;
				}
				out = PlainVariant( v );
				if ( std::string( kind.name ).rfind( "Cb", 0 ) == 0 && v.text.rfind( "res://", 0 ) == 0 )
				{
					// (A node of ours names a file of its package: where the game has it.)
					out = cooked_looks::PathIn( m_item, FromUtf8( m_item.chunks[m_chunk].name ), FromUtf8( v.text ) );
				}
				if ( k.type == Variant::STRING_NAME || k.type == Variant::STRING )
				{
					out = k.type == Variant::STRING ? Variant( String( out ) ) : Variant( StringName( String( out ) ) );
				}
				break;
			case ValueKind::Nothing:
				out = Variant();
				why = k.type == Variant::OBJECT ? String() : String( "(nothing, where it takes something)" );
				return why.is_empty();
			case ValueKind::Resource:
			{
				const Made& made = m_resources[size_t( v.whole )];
				if ( Object::cast_to<Object>( made.held ) == nullptr )
				{
					why = made.missing;
					return false;
				}
				out = made.held;
				if ( Takes( k, made.kind ) == false )
				{
					why = "(it takes no " + made.kind + ")";
					return false;
				}
				if ( auto part = m_parts.find( Object::cast_to<Object>( made.held )->get_instance_id() ); part != m_parts.end() )
				{
					m_partsLeft -= part->second;
					if ( m_partsLeft < 0 )
					{
						why = "(more scenes in its resources than a scene may have)";
						return false;
					}
				}
				for ( const String& left : made.left )
				{
					why += ( why.is_empty() ? String( ": " ) : String( "; " ) ) + left;
				}
				return true;
			}
			case ValueKind::Chunk:
			{
				const auto* texture = std::get_if<package::Texture>( &m_item.chunks[size_t( v.whole )].read );
				if ( texture != nullptr && Takes( k, "Image" ) )
				{
					const Ref<Image> image = ImageOf( *texture );
					out = image;
					why = image.is_valid() ? String() : String( "(an image Godot does not take)" );
					return why.is_empty();
				}
				if ( texture == nullptr || Takes( k, "ImageTexture" ) == false )
				{
					why = "(it takes no picture)";
					return false;
				}
				const Ref<Texture2D> picture = Picture( uint16_t( v.whole ) );
				out = picture;
				why = picture.is_valid() ? String() : String( "(a picture Godot does not take)" );
				return why.is_empty();
			}
			default:
				if ( package::IsArray( v.kind ) && package::Lists( kind.arrays, name ) == false )
				{
					why = "(a list this game does not read)";
					return false;
				}
				if ( std::any_of( v.texts.begin(), v.texts.end(), []( const std::string& text ) { return text.size() > kMostText; } ) )
				{
					why = "(a text of more than " + String::num_int64( int64_t( kMostText ) ) + " bytes)";
					return false;
				}
				{
					const size_t most = std::max( size_t( package::MostOf( kind, name ) ), kMostElements );
					if ( ElementsOf( v ) > most )
					{
						why = "(a list of more than " + String::num_int64( int64_t( most ) ) + ")";
						return false;
					}
				}
				out = Whole( v );
				if ( k.type == Variant::ARRAY && k.hint == PROPERTY_HINT_ARRAY_TYPE && Kinds()->class_exists( k.hintText ) )
				{
					// (A list of one kind of resource holds those alone, each once, as many as ours says.)
					Array fit;
					for ( const Variant& one : Array( out ) )
					{
						const auto* held = Object::cast_to<Resource>( one );
						if ( held != nullptr && held->is_class( k.hintText ) && fit.has( one ) == false && fit.size() < std::max<int64_t>( int64_t( package::MostOf( kind, name ) ), 1 ) )
						{
							fit.push_back( one );
						}
					}
					terrain::Number( fit );
					LeftOf( v, why );
					out = fit;
					return true;
				}
				if ( package::IsArray( v.kind ) )
				{
					LeftOf( v, why );
					return true; // (looked at: Godot lists some of another type than they are)
				}
				break;
		}
		if ( out.get_type() != k.type )
		{
			why = "(of another type than it takes)";
			return false;
		}
		return true;
	}

	// What was left out of the resources a list or a table holds.
	void LeftOf( const Value& v, String& why ) const
	{
		for ( const Value& inner : v.values )
		{
			LeftOf( inner, why );
		}
		if ( v.kind == ValueKind::Resource )
		{
			const Made& made = m_resources[size_t( v.whole )];
			if ( Object::cast_to<Object>( made.held ) == nullptr )
			{
				why += ( why.is_empty() ? String( ": one " ) : String( "; one " ) ) + made.missing;
			}
			for ( const String& left : made.left )
			{
				why += ( why.is_empty() ? String( ": " ) : String( "; " ) ) + left;
			}
		}
	}

	// Vectors and the like: every part a number Godot can work with.
	static Value Bounded( const Value& v )
	{
		Value out = v;
		const float most = v.kind == ValueKind::Color || v.kind == ValueKind::Colors ? kMostColor : kMostPart;
		for ( float& f : out.floats )
		{
			f = std::clamp( f, -most, most );
		}
		for ( int64_t& w : out.wholes )
		{
			// (A raw array's are what its kind made them: a grid's cells are packed in theirs.)
			w = package::IsArray( v.kind ) ? w : std::clamp<int64_t>( w, -65536, 65536 );
		}
		return out;
	}

	// A skeleton whose bones are under themselves: those stand alone.
	static void CheckBones( Skeleton3D* skeleton )
	{
		const int32_t count = skeleton->get_bone_count();
		for ( int32_t b = 0; b < count; ++b )
		{
			int32_t up = skeleton->get_bone_parent( b );
			for ( int32_t steps = 0; up >= 0 && steps <= count; ++steps )
			{
				up = skeleton->get_bone_parent( up );
			}
			if ( up >= 0 )
			{
				skeleton->set_bone_parent( b, -1 );
			}
		}
	}

	// A player's tracks: each into the scene, at a property a package may set, with values it may have.
	void CheckTracks( Node* root, AnimationPlayer* player, const String& path )
	{
		Node* from = player->get_node_or_null( player->get_root_node() );
		int depth = 0;
		for ( Node* n = from; n != nullptr && n != root; n = n->get_parent() )
		{
			depth += 1;
		}
		for ( const StringName name : player->get_animation_library_list() )
		{
			const Ref<AnimationLibrary> library = player->get_animation_library( name );
			for ( const StringName one : library->get_animation_list() )
			{
				const Ref<Animation> animation = library->get_animation( one );
				for ( int32_t t = animation->get_track_count() - 1; t >= 0; --t )
				{
					String why = from != nullptr ? TrackFits( animation, t, from, depth ) : String( "the player's root is not there" );
					if ( why.is_empty() == false )
					{
						if ( m_left != nullptr )
						{
							m_left->Add( path, "libraries/" + String( name ), "its " + String( one ) + ": " + String( animation->track_get_path( t ) ) + " (" + why + ")" );
						}
						animation->remove_track( t );
					}
				}
			}
		}
	}

	String TrackFits( const Ref<Animation>& animation, int32_t t, Node* from, int depth )
	{
		const NodePath path = animation->track_get_path( t );
		if ( path.is_absolute() || package::PathInside( Utf8( String( path ) ), depth ) == false )
		{
			return "out of the scene";
		}
		Node* target = path.get_name_count() == 0 ? from : from->get_node_or_null( NodePath( String( path.get_concatenated_names() ) ) );
		if ( target == nullptr )
		{
			return "nothing is there";
		}
		const Animation::TrackType type = animation->track_get_type( t );
		if ( type == Animation::TYPE_POSITION_3D || type == Animation::TYPE_ROTATION_3D || type == Animation::TYPE_SCALE_3D )
		{
			return Object::cast_to<Node3D>( target ) != nullptr && path.get_subname_count() == 0 ? String() : String( "no place to move" );
		}
		// The object and the property of it at the path's end ("surface_material_override/0:emission").
		Object* object = target;
		int64_t last = path.get_subname_count() - 1;
		KnownProperties grown;
		const Known* known = nullptr;
		for ( int64_t i = 0; i <= last && object != nullptr; ++i )
		{
			bool stale = true;
			grown.clear(); // (another object's)
			known = KnownOf( object, path.get_subname( i ), grown, stale, m_looks );
			if ( known == nullptr )
			{
				return "no property a package may set";
			}
			if ( i < last )
			{
				if ( known->type != Variant::OBJECT )
				{
					// (A part of a vector, "position:x": a number.)
					return i == last - 1 && known->type != Variant::NIL ? String() : String( "no property a package may set" );
				}
				object = Object::cast_to<Resource>( object->get( path.get_subname( i ) ) );
			}
		}
		if ( known == nullptr || object == nullptr )
		{
			return "no property a package may set";
		}
		const std::string name = Utf8( path.get_subname( last ) );
		const ApprovedKind* kind = package::ApprovedFor( Utf8( object->get_class() ), m_scene.use );
		// (Between two keys close together a curve goes far past both: a letter's size, a thousand million.)
		const bool whole = known->type == Variant::INT || known->type == Variant::VECTOR2I || known->type == Variant::VECTOR3I || known->type == Variant::RECT2I;
		const Animation::InterpolationType between = animation->track_get_interpolation_type( t );
		if ( whole && ( between == Animation::INTERPOLATION_CUBIC || between == Animation::INTERPOLATION_CUBIC_ANGLE ) )
		{
			return "a whole number along a curve: make it linear";
		}
		for ( int32_t k = 0; k < animation->track_get_key_count( t ); ++k )
		{
			const Variant value = type == Animation::TYPE_BEZIER ? Variant( animation->bezier_track_get_key_value( t, k ) ) : animation->track_get_key_value( t, k );
			const Variant::Type is = value.get_type();
			if ( is == Variant::OBJECT )
			{
				auto* resource = Object::cast_to<Object>( value );
				if ( resource == nullptr || Takes( *known, resource->get_class() ) == false )
				{
					return "a key it does not take";
				}
				continue;
			}
			const bool number = is == Variant::INT || is == Variant::FLOAT;
			if ( is != known->type && ( number == false || known->type != Variant::FLOAT ) )
			{
				return "a key of another type than it takes";
			}
			if ( number )
			{
				double lo, hi;
				LimitsOf( *known, kind, name, known->type == Variant::INT, lo, hi );
				const double x = value;
				if ( x < lo || x > hi || ( known->type == Variant::INT && known->hint == PROPERTY_HINT_ENUM && IsChoice( known->hintText, value ) == false ) )
				{
					return "a key past what it may be";
				}
			}
		}
		return String();
	}

	const package::Package& m_item;
	size_t m_chunk;
	const package::Scene& m_scene;
	LeftOut* m_left;
	PackageResources& m_shared;
	std::vector<String> m_names;
	std::vector<String> m_paths;
	std::vector<Made> m_resources;
	int64_t m_pixels = package::kMostPixels; // that Godot may still make
	int64_t m_vertices = package::kMostVertices;
	int64_t m_particles = package::kMostParticles;
	// How often an object's list may still be asked for again, besides once for each object (a mesh's surfaces
	// come with the mesh): a scene made to ask forever ends here.
	int m_looks = 4000;
	// The scenes resources hold, by what each makes when one takes it, and how much more may be made.
	static constexpr int64_t kPartNode = 64; // (a node, in vertices)
	std::map<uint64_t, int64_t> m_parts;
	int64_t m_partsLeft = 8 * package::kMostVertices;
};

} // namespace

Node* BuildBaked( const package::Package& item, size_t chunk, LeftOut* left, PackageResources* shared )
{
	const package::Scene* scene = chunk < item.chunks.size() ? std::get_if<package::Scene>( &item.chunks[chunk].read ) : nullptr;
	if ( scene == nullptr )
	{
		return nullptr;
	}
	PackageResources own;
	return SceneBuilder( item, chunk, *scene, left, shared != nullptr ? *shared : own ).Build();
}

namespace
{
// Where a property's path leads, and the value that may be set there.
struct Reached
{
	Object* object = nullptr; // null: nothing may be set
	String name;
	Variant value;
};

Reached Reach( Object* object, const String& property, const Variant& value )
{
	const PackedStringArray steps = property.split( ":" );
	int looks = 1 << 30;
	for ( int64_t i = 0; i + 1 < steps.size() && object != nullptr; ++i )
	{
		KnownProperties grown;
		bool stale = true;
		const Known* known = KnownOf( object, steps[i], grown, stale, looks );
		if ( known != nullptr && known->type != Variant::OBJECT && i + 2 == steps.size() )
		{
			// A part of a vector ("position:x").
			const bool number = value.get_type() == Variant::INT || value.get_type() == Variant::FLOAT;
			return number && std::isfinite( double( value ) ) ? Reached{ object, steps[i] + String( ":" ) + steps[i + 1], value } : Reached();
		}
		object = known != nullptr ? Object::cast_to<Resource>( object->get( steps[i] ) ) : nullptr;
	}
	if ( object == nullptr )
	{
		return Reached();
	}
	const String& name = steps[steps.size() - 1];
	KnownProperties grown;
	bool stale = true;
	const Known* known = KnownOf( object, name, grown, stale, looks );
	if ( known == nullptr )
	{
		return Reached();
	}
	const bool number = value.get_type() == Variant::INT || value.get_type() == Variant::FLOAT || value.get_type() == Variant::BOOL;
	if ( number && ( known->type == Variant::INT || known->type == Variant::FLOAT ) )
	{
		const double x = value;
		if ( std::isfinite( x ) == false || ( known->type == Variant::INT && known->hint == PROPERTY_HINT_ENUM && IsChoice( known->hintText, int64_t( x ) ) == false ) )
		{
			return Reached();
		}
		double lo = -4294967295.0, hi = 4294967295.0;
		if ( IsMask( *known ) == false )
		{
			package::SceneUse uses[] = { package::SceneUse::Hud, package::SceneUse::Look, package::SceneUse::Character, package::SceneUse::Map };
			const ApprovedKind* kind = nullptr;
			for ( package::SceneUse use : uses )
			{
				kind = kind != nullptr ? kind : package::ApprovedFor( Utf8( object->get_class() ), use );
			}
			LimitsOf( *known, kind, Utf8( name ), known->type == Variant::INT, lo, hi );
		}
		// (Godot's own "none" may be outside its own limits: what its kind has by default may be set.)
		Object* plain = PlainOf( object->get_class() ).object;
		const double within = ( x < lo || x > hi ) && plain != nullptr && plain->get( name ) == value ? x : std::clamp( x, lo, hi );
		return { object, name, known->type == Variant::INT ? Variant( int64_t( within ) ) : Variant( within ) };
	}
	if ( number && known->type == Variant::BOOL )
	{
		return { object, name, double( value ) != 0.0 };
	}
	if ( value.get_type() != known->type && known->type != Variant::NIL )
	{
		const Variant made = UtilityFunctions::type_convert( value, known->type );
		return made.get_type() == known->type ? Reached{ object, name, made } : Reached();
	}
	return { object, name, value };
}
} // namespace

bool Within( Object* object, const String& property, Variant& value )
{
	const Reached reached = Reach( object, property, value );
	value = reached.object != nullptr ? reached.value : value;
	return reached.object != nullptr;
}

bool SetWithin( Object* object, const String& property, const Variant& value )
{
	const Reached reached = Reach( object, property, value );
	if ( reached.object == nullptr )
	{
		return false;
	}
	if ( reached.name.contains( ":" ) )
	{
		reached.object->set_indexed( NodePath( reached.name ), reached.value );
	}
	else
	{
		reached.object->set( reached.name, reached.value );
	}
	return true;
}

} // namespace cb::gd
