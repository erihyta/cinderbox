#pragma once

// A cooked item (step 6b, M299; src/item), for the game's scripts and for publishing.
//
// The game opens each workshop item a server names with it (workshop.gd): the item reader checks
// everything before anything of it is used. Until M305 an item carries a Godot pack for what is not
// cooked yet; the game writes that chunk to its cache and mounts it, after check_mod, as it mounted
// the whole item before M299. Publishing cooks an item with it (cook: cook_item.gd, run by
// tools/publish_mod.ps1): the project's simulation files and sheets (item_cook.h) and the pack Godot
// exported.

#include "item_format.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace cb::gd
{

class CbItemFile : public godot::RefCounted
{
	GDCLASS( CbItemFile, godot::RefCounted )

public:
	// Reads a cooked item: "" when it is one, else why it is refused (then nothing of it is kept).
	godot::String open( const godot::String& path );
	// The mod it was cooked as.
	godot::String get_mod() const;
	int get_chunk_count() const;
	// simcfg, ozz, sheet, mesh, material, look, sound or pack.
	godot::String get_chunk_kind( int index ) const;
	godot::String get_chunk_name( int index ) const;
	godot::PackedByteArray get_chunk_bytes( int index ) const;
	// Its SHA-256 (hex), as the manifest names it.
	godot::String get_chunk_sha256( int index ) const;
	// A chunk by its kind and name; -1 when the item has none.
	int find_chunk( const godot::String& kind, const godot::String& name ) const;
	// Writes a chunk's bytes to a file (the pack, to mount it): "" or why not.
	godot::String write_chunk( int index, const godot::String& path ) const;
	// What it holds, in words (cb_item dump's).
	godot::String describe() const;

	// Cooks the project at `project` (a client project's folder: res:// or a path) as `mod`'s item,
	// with the Godot pack at `pack` inside ("": none), and writes it to `out` after reading it back
	// with the reader: "" or why not.
	static godot::String cook( const godot::String& project, const godot::String& mod, const godot::String& pack, const godot::String& out );

protected:
	static void _bind_methods();

private:
	const cb::item::Chunk* Chunk( int index ) const;

	cb::item::Item m_item;
};

} // namespace cb::gd
