#pragma once

// What the server reads of the mods' looks and of the characters players play as: from their
// packages, packages since step 6b's M299 (src/package: <workshop>/<mod>/<sha256>.cbpackage,
// checked against the SHA-256 the package's manifest names, then by the package reader), and nothing else.
// A mod's client project (the tests', the editor's names) is cooked in memory the same way first,
// so everything reads cooked chunks. The files are the ones the editor baked from the scenes:
// items/<kind>.cfg, motions/<set>.cfg, anim/<pack>/ (anim.cfg, graph.cfg, the .ozz skeleton and
// clips), characters/<name>/ (and hitboxes.cfg), and the sheets, by the paths they have in the
// project. Nothing is imported or converted at runtime.

#include "anim_set.h"
#include "hitboxes.h"
#include "package_format.h"
#include "look_item.h"
#include "mod_schema.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cb
{

struct CharacterAsset
{
	std::string name; // empty: the built-in placeholder rig
	std::shared_ptr<const anim::AnimSet> animations;
	anim::HitboxSet hitboxes; // bound to `animations`' skeleton
};

// The placeholder rig and its default zones.
std::shared_ptr<const CharacterAsset> BuiltInCharacter();

// A package: <workshop>/<mod>/<sha256>.cbpackage (PackagePath), its SHA-256 checked against
// the manifest's, then read by the package reader. Null and `error` when it is not there, not the package
// the manifest names, or refused (the reader says why).
std::string PackagePath( const std::string& workshopDir, const ModPackage& item );
std::shared_ptr<const package::Package> LoadPackage( const std::string& workshopDir, const ModPackage& item, std::string& error );

// A project folder (a mod's client project) cooked in memory as Publish cooks it (package_cook.h) and
// read back by the reader: what the tests and the editor's names read. Null and `error` when the
// folder cannot be cooked.
std::shared_ptr<const package::Package> CookFolderPackage( const std::string& dir, const std::string& mod, std::string& error );

// A character of a package: characters/<name>/ (a character package's is its mod's name; a mod's own,
// baked there from a CbCharacter scene of its look). Null and `error` when it is not there or wrong;
// non-fatal problems go to `warnings`.
std::shared_ptr<const CharacterAsset> LoadCharacterPackage( const package::Package& item, const std::string& name, std::string& error,
														std::string& warnings );

// A character that ships with the game (godot/characters/<name>/, which every client has in its base
// pack): the build copies its baked files next to cb_server, into characters/<name>/. (The base game
// is ours: its files are read as they are.)
std::shared_ptr<const CharacterAsset> LoadCharacterFolder( const std::string& dir, const std::string& name, std::string& error,
														   std::string& warnings );

// A mod's animation pack: anim/<pack>/ of its package.
std::shared_ptr<const anim::AnimSet> LoadAnimPack( const package::Package& item, const std::string& pack, std::string& error,
													   std::string& warnings );

// An item kind's body when it lies in the world, baked from its scene's CbItem into
// items/<kind>.cfg of the mod's item:
//     shape box            or sphere
//     half 0.035 0.035 0.41    half extents in metres (a sphere: its radius, three times)
//     center 0 0 -0.31     the shape's centre in the grip's frame
//     mass 1.1             kg
// `properties` also gets the file's "property <name> <number>" lines (what the item's CbItem
// says about it: "pickup.hold_seconds 0.5").
using ItemProperties = std::map<std::string, float>;
bool ParseItemShape( const std::string& text, ItemShape& out, std::string& error, ItemProperties* properties = nullptr );
// From a package: false when it has no such file, or it does not parse (then `error` says why).
bool LoadItemShape( const package::Package& item, const std::string& kind, ItemShape& out, std::string& error,
						ItemProperties* properties = nullptr );

// A mod's motion set's parts file (M294: its sheets and the parts of its scene they name, from which
// the server compiles the motions: sheet_parts.h): motions/<set>.cfg of its package. False when it is
// not there.
bool LoadMotions( const package::Package& item, const std::string& set, std::string& text, std::string& error );

// Every item of a mod's look: each items/<kind>.cfg of its item, with its properties and its "pack"
// and "holster" lines, in the order of their names.
std::vector<LookItem> ListLookItems( const package::Package& item );
// Every kind of a mod's look: kinds/<kind>.cfg's text by its kind's name (kind_file.h reads it).
std::map<std::string, std::string> ListLookKinds( const package::Package& item );

// Every sheet of a mod's look (M286): each sheet of its package as (its path in the project, without
// res://, as motions/<set>.cfg names it; its text), in the order of their paths.
using Sheets = std::vector<std::pair<std::string, std::string>>;
Sheets ListSheets( const package::Package& item );

// What of a package the server reads, by chunk: items/*.cfg without the lines only the game reads (the
// scene, the name, the first-person view), everything under anim/, motions/, characters/ and maps/, and
// the sheets without their looks (react, predict, hud). Two packages of a mod with the same parts
// differ in their look alone: one can take the other's place while the server runs.
std::map<std::string, std::string> PackageServerParts( const package::Package& item );

// Where a player's workshop keeps packages (the game's user:// folder), for the default --workshop.
std::string DefaultWorkshopDir();

} // namespace cb
