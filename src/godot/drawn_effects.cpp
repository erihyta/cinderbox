// The effects a director's reactions make, drawn from their looks with no node (cue_cooked.h:
// Effects). An effect is a DrawnItem (look.h): its meshes, emitters and lights through the
// RenderingServer, as another player's item is drawn.

#include "cinderbox_drawn_item.h"
#include "cue_cooked.h"
#include "cue_guard.h"
#include "package_format.h"
#include "look.h"
#include "cooked_looks.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <map>
#include <vector>

using namespace godot;

namespace cb::gd
{

namespace
{

// The looks of scenes no item has (the game's own effects, a check's), cooked in memory the first
// time one is made: by path; null: not drawn whole.
std::map<String, std::shared_ptr<const ItemLook>>& OwnLooks()
{
	static std::map<String, std::shared_ptr<const ItemLook>> looks;
	return looks;
}

// The look an effect of `scene` is drawn from: an item's cooked look, or the scene's own cooked in
// memory (once; in the editor every time, so an edit shows). Null: the scene is not drawn whole (a
// cooked HUD, a scene with rules or a part no look has): its nodes are built.
std::shared_ptr<const ItemLook> LookOf( const String& scene )
{
	if ( std::shared_ptr<const ItemLook> look = cooked_looks::Find( scene ) )
	{
		return look->Says() ? nullptr : look;
	}
	if ( cooked_looks::Has( scene ) )
	{
		return nullptr; // (a cooked HUD: a pickup's prompt)
	}
	const bool editing = Engine::get_singleton()->is_editor_hint();
	auto found = OwnLooks().find( scene );
	if ( found != OwnLooks().end() && editing == false )
	{
		return found->second;
	}
	std::shared_ptr<const ItemLook> look;
	if ( ResourceLoader::get_singleton()->exists( scene, "PackedScene" ) )
	{
		Ref<PackedScene> packed = ResourceLoader::get_singleton()->load( scene, "PackedScene" );
		if ( Node* root = cue::Instantiate( packed ) )
		{
			String why;
			look = LookOfScene( root, scene, why );
			look = look != nullptr && look->Says() ? nullptr : look;
			memdelete( root );
		}
	}
	OwnLooks()[scene] = look;
	return look;
}

class DrawnEffects : public Effects
{
public:
	explicit DrawnEffects( Node3D* world )
		: m_world( world->get_instance_id() )
	{
	}

	bool Drawn( const String& scene ) override
	{
		return LookOf( scene ) != nullptr;
	}

	uint64_t Make( const String& scene, const Transform3D& where, Node* anchor, const String& part, double lifetime ) override
	{
		std::shared_ptr<const ItemLook> look = LookOf( scene );
		auto* world = Object::cast_to<Node3D>( ObjectDB::get_instance( m_world ) );
		if ( look == nullptr || world == nullptr || world->is_inside_tree() == false || world->get_world_3d().is_null() )
		{
			return 0;
		}
		Effect effect;
		effect.id = ++m_next;
		effect.scene = scene;
		effect.where = where;
		effect.forever = lifetime <= 0.0;
		effect.left = lifetime;
		if ( anchor != nullptr )
		{
			effect.anchor = ObjectID( anchor->get_instance_id() );
			effect.part = part;
		}
		Transform3D at = where;
		bool visible = true;
		if ( anchor != nullptr && Placed( effect, at, visible ) == false )
		{
			return 0; // (what it would follow is going)
		}
		// What a reaction adds is an effect: a flash, a tracer, a puff. It casts no shadow, whatever its
		// scene says.
		effect.drawn = std::make_unique<DrawnItem>( look, world->get_world_3d()->get_scenario() );
		effect.drawn->SetShadows( false );
		effect.drawn->Place( at );
		effect.drawn->SetVisible( visible );
		// One-shot particles start over, so the burst plays where it is.
		for ( const ItemLook::Part& p : look->Parts() )
		{
			if ( p.emits )
			{
				effect.drawn->CallPart( p.path, "restart" );
			}
		}
		m_effects.push_back( std::move( effect ) );
		return m_effects.back().id;
	}

	void Remove( uint64_t id ) override
	{
		for ( auto it = m_effects.begin(); it != m_effects.end(); ++it )
		{
			if ( it->id == id )
			{
				m_effects.erase( it );
				return;
			}
		}
	}

	ObjectID AnchorOf( uint64_t id ) const override
	{
		for ( const Effect& e : m_effects )
		{
			if ( e.id == id )
			{
				return e.anchor;
			}
		}
		return ObjectID();
	}

	void Advance( double seconds ) override
	{
		size_t kept = 0;
		for ( size_t i = 0; i < m_effects.size(); ++i )
		{
			Effect& e = m_effects[i];
			bool gone = false;
			if ( e.forever == false )
			{
				e.left -= seconds;
				gone = e.left <= 0.0;
			}
			if ( gone == false && e.anchor.is_valid() )
			{
				Transform3D at;
				bool visible = true;
				gone = Placed( e, at, visible ) == false;
				if ( gone == false )
				{
					e.drawn->Place( at );
					e.drawn->SetVisible( visible );
				}
			}
			if ( gone )
			{
				continue;
			}
			if ( e.drawn->Playing() )
			{
				e.drawn->Advance( seconds );
			}
			if ( kept != i )
			{
				m_effects[kept] = std::move( e );
			}
			++kept;
		}
		m_effects.resize( kept );
	}

	void Clear() override
	{
		m_effects.clear();
	}

	int64_t Count() const override
	{
		return int64_t( m_effects.size() );
	}

	Array Describe() const override
	{
		Array out;
		for ( const Effect& e : m_effects )
		{
			Dictionary one;
			one["scene"] = e.scene;
			Transform3D at = e.where;
			bool visible = true;
			if ( e.anchor.is_valid() )
			{
				Placed( e, at, visible );
			}
			one["transform"] = at;
			one["visible"] = visible;
			one["anchor"] = ObjectDB::get_instance( e.anchor ); // (null: it stays where it was made)
			one["playing"] = e.drawn->Playing();
			one["part"] = e.part;
			out.push_back( one );
		}
		return out;
	}

private:
	struct Effect
	{
		uint64_t id = 0;
		String scene;
		std::unique_ptr<DrawnItem> drawn;
		Transform3D where; // in the world, or in the frame of what it follows
		ObjectID anchor;   // what it follows (none: it stays where it was made)
		String part;	   // the part of it, when it is a part host
		double left = 0.0;
		bool forever = false;
	};

	// Where an effect that follows something is now, and whether it is seen (what it follows hidden:
	// it is too). False: what it follows is gone.
	static bool Placed( const Effect& e, Transform3D& at, bool& visible )
	{
		auto* node = Object::cast_to<Node>( ObjectDB::get_instance( e.anchor ) );
		if ( node == nullptr || node->is_queued_for_deletion() )
		{
			return false;
		}
		auto* spatial = Object::cast_to<Node3D>( node );
		visible = spatial == nullptr || spatial->is_inside_tree() == false || spatial->is_visible_in_tree();
		Transform3D global, inHost;
		if ( PartHost* host = PartHostOf( node ); host != nullptr && host->PartTransform( e.part, global, inHost ) )
		{
			// (A drawn look's part, a person's socket, a stand-in: where it is drawn, in the tree or not.)
			at = global * e.where;
			return true;
		}
		if ( spatial == nullptr )
		{
			at = e.where; // (no place of its own: where it was put)
			return true;
		}
		at = ( spatial->is_inside_tree() ? spatial->get_global_transform() : spatial->get_transform() ) * e.where;
		return true;
	}

	ObjectID m_world;
	std::vector<Effect> m_effects;
	uint64_t m_next = 0;
};

} // namespace

std::unique_ptr<Effects> NewEffects( Node3D* world )
{
	return std::make_unique<DrawnEffects>( world );
}

namespace cooked_looks
{

void ClearEffectLooks()
{
	OwnLooks().clear();
}

} // namespace cooked_looks

} // namespace cb::gd
