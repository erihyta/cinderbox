#include "package_sample.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>
#include <utility>

namespace cb::package
{

std::vector<uint8_t> SampleWav( uint32_t milliseconds )
{
	const uint32_t rate = 22050;
	const uint32_t frames = rate * milliseconds / 1000;
	std::vector<uint8_t> out;
	auto u16 = [&]( uint16_t v ) {
		out.push_back( uint8_t( v ) );
		out.push_back( uint8_t( v >> 8 ) );
	};
	auto u32 = [&]( uint32_t v ) {
		for ( int i = 0; i < 4; ++i )
		{
			out.push_back( uint8_t( v >> ( 8 * i ) ) );
		}
	};
	auto tag = [&]( const char* t ) { out.insert( out.end(), t, t + 4 ); };
	tag( "RIFF" );
	u32( 36 + frames * 2 );
	tag( "WAVE" );
	tag( "fmt " );
	u32( 16 );
	u16( 1 );		 // PCM
	u16( 1 );		 // mono
	u32( rate );
	u32( rate * 2 ); // bytes a second
	u16( 2 );		 // a frame's bytes
	u16( 16 );
	tag( "data" );
	u32( frames * 2 );
	for ( uint32_t i = 0; i < frames; ++i )
	{
		const int16_t v = int16_t( 8000.0 * std::sin( 2.0 * 3.14159265358979 * 440.0 * double( i ) / double( rate ) ) );
		u16( uint16_t( v ) );
	}
	return out;
}

namespace
{

// A scene being made by hand.
class SceneMaker
{
public:
	Scene scene;
	explicit SceneMaker( SceneUse use )
	{
		scene.use = use;
	}
	uint16_t Named( const std::string& name )
	{
		for ( size_t i = 0; i < scene.names.size(); ++i )
		{
			if ( scene.names[i] == name )
			{
				return uint16_t( i );
			}
		}
		scene.names.push_back( name );
		return uint16_t( scene.names.size() - 1 );
	}
	Property Of( const char* name, ValueKind kind )
	{
		Property p{ Named( name ), {} };
		p.value.kind = kind;
		return p;
	}
	Property Whole( const char* name, ValueKind kind, int64_t v )
	{
		Property p = Of( name, kind );
		p.value.whole = v;
		return p;
	}
	Property Number( const char* name, double v )
	{
		Property p = Of( name, ValueKind::Float );
		p.value.number = v;
		return p;
	}
	Property Floats( const char* name, ValueKind kind, std::vector<float> v )
	{
		Property p = Of( name, kind );
		p.value.floats = std::move( v );
		return p;
	}
	Property Written( const char* name, ValueKind kind, const char* v )
	{
		Property p = Of( name, kind );
		p.value.text = v;
		return p;
	}
	Property Texts( const char* name, std::vector<std::string> v )
	{
		Property p = Of( name, ValueKind::Texts );
		p.value.texts = std::move( v );
		return p;
	}
	// A table's entry after another.
	static void Put( Value& table, const char* key, Value v )
	{
		table.kind = ValueKind::Table;
		Value k;
		k.kind = ValueKind::Text;
		k.text = key;
		table.values.push_back( std::move( k ) );
		table.values.push_back( std::move( v ) );
	}
	int64_t Resource( const char* kind, std::vector<Property> properties )
	{
		scene.resources.push_back( { Named( kind ), std::move( properties ) } );
		return int64_t( scene.resources.size() ) - 1;
	}
	void Node( const char* kind, NodeBase base, const char* name, uint32_t parent, std::vector<Property> properties )
	{
		scene.nodes.push_back( { Named( kind ), base, name, parent, std::move( properties ) } );
	}
};

} // namespace

Package SamplePackage( const std::vector<uint8_t>& ozz )
{
	Package item;
	item.mod = "sample";
	auto text = [&]( ChunkKind kind, const std::string& name, const std::string& body ) {
		Chunk c;
		c.kind = kind;
		c.name = name;
		c.bytes.assign( body.begin(), body.end() );
		item.chunks.push_back( std::move( c ) );
	};
	text( ChunkKind::SimCfg, "items/sample.box.cfg", "shape box\nhalf 0.1000 0.1000 0.1000\nmass 1.000\nname Box\n" );
	text( ChunkKind::Sheet, "res://prefabs/box.cbsheet", "cbsheet 2\nitem sample.box\nfrom sample: used\n\nreactions\n\ton used    sound hit\n" );

	// A box: six faces, 24 vertices, normals, uvs, skinned to two bones.
	Mesh mesh;
	mesh.boneCount = 2;
	Surface s;
	s.format = kHasNormals | kHasUv | kHasSkin;
	const float h = 0.1f;
	const float faces[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	for ( int f = 0; f < 6; ++f )
	{
		const float* n = faces[f];
		// Two axes across the face.
		const float a[3] = { n[1] != 0 ? 1.0f : 0.0f, n[0] != 0 || n[2] != 0 ? 1.0f : 0.0f, 0.0f };
		const float b[3] = { n[1] * a[2] - n[2] * a[1], n[2] * a[0] - n[0] * a[2], n[0] * a[1] - n[1] * a[0] };
		const float corners[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
		const uint32_t base = s.vertexCount;
		for ( const auto& c : corners )
		{
			for ( int k = 0; k < 3; ++k )
			{
				s.positions.push_back( h * ( n[k] + c[0] * a[k] + c[1] * b[k] ) );
				s.normals.push_back( n[k] );
			}
			s.uv.push_back( ( c[0] + 1 ) * 0.5f );
			s.uv.push_back( ( c[1] + 1 ) * 0.5f );
			const uint16_t bone = s.positions[s.positions.size() - 2] > 0 ? 1 : 0;
			s.bones.insert( s.bones.end(), { bone, 0, 0, 0 } );
			s.weights.insert( s.weights.end(), { 1.0f, 0.0f, 0.0f, 0.0f } );
			s.vertexCount += 1;
		}
		s.indices.insert( s.indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 } );
	}
	s.aabb = { -h, -h, -h, h, h, h };
	mesh.surfaces.push_back( s );
	Chunk meshChunk;
	meshChunk.kind = ChunkKind::Mesh;
	meshChunk.name = "meshes/box";
	meshChunk.bytes = EncodeMesh( mesh );
	const uint16_t meshIndex = uint16_t( item.chunks.size() );
	item.chunks.push_back( std::move( meshChunk ) );

	Chunk sound;
	sound.kind = ChunkKind::Sound;
	sound.name = "assets/sfx/hit.wav";
	sound.bytes = SampleWav( 100 );
	item.chunks.push_back( std::move( sound ) );

	Chunk second;
	second.kind = ChunkKind::Sound;
	second.name = "assets/sfx/hit2.wav";
	second.bytes = SampleWav( 50 );
	item.chunks.push_back( std::move( second ) );

	// Two pictures (a checkerboard with its mipmaps, a row of blocks) and a HUD: a layer, a panel with
	// its style, a field's label with its settings, a picture, a binding that shows the panel, the
	// sheet's rules, and a control of a kind no game knows.
	Texture board;
	board.format = TextureFormat::Rgba8;
	board.mipmaps = true;
	board.width = 8;
	board.height = 4;
	for ( uint64_t i = 0; i < TextureBytes( board.format, board.width, board.height, true ); ++i )
	{
		board.pixels.push_back( uint8_t( ( i / 4 ) % 2 ? 255 : 40 ) );
	}
	Texture blocks;
	blocks.format = TextureFormat::Bc7;
	blocks.width = 16;
	blocks.height = 4;
	for ( uint64_t i = 0; i < TextureBytes( blocks.format, blocks.width, blocks.height, false ); ++i )
	{
		blocks.pixels.push_back( uint8_t( i * 37 + 11 ) );
	}
	const int64_t boardAt = int64_t( item.chunks.size() );
	for ( const auto& [name, texture] : { std::pair<const char*, const Texture*>{ "res://assets/ui/board.png", &board }, { "res://assets/ui/blocks.png", &blocks } } )
	{
		Chunk c;
		c.kind = ChunkKind::Texture;
		c.name = name;
		c.bytes = EncodeTexture( *texture );
		item.chunks.push_back( std::move( c ) );
	}
	auto add = [&]( const char* name, const SceneMaker& made ) {
		Chunk c;
		c.kind = ChunkKind::Scene;
		c.name = name;
		c.bytes = EncodeScene( made.scene );
		item.chunks.push_back( std::move( c ) );
	};
	{
		SceneMaker hud( SceneUse::Hud );
		const int64_t panel = hud.Resource( "StyleBoxFlat", { hud.Floats( "bg_color", ValueKind::Color, { 0.05f, 0.05f, 0.07f, 0.88f } ),
															  hud.Whole( "corner_radius_top_left", ValueKind::Int, 8 ), hud.Number( "content_margin_left", 12 ) } );
		const int64_t settings =
			hud.Resource( "LabelSettings", { hud.Whole( "font_size", ValueKind::Int, 18 ), hud.Floats( "font_color", ValueKind::Color, { 1, 0.85f, 0.35f, 1 } ) } );
		const int64_t gradient = hud.Resource( "Gradient", { hud.Floats( "offsets", ValueKind::Floats, { 0, 0.5f, 1 } ),
															 hud.Floats( "colors", ValueKind::Colors, { 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1 } ) } );
		const int64_t ramp = hud.Resource( "GradientTexture1D", { hud.Whole( "gradient", ValueKind::Resource, gradient ), hud.Whole( "width", ValueKind::Int, 64 ) } );
		hud.Node( "CanvasLayer", NodeBase::Node, "SampleHud", kNoParent, { hud.Whole( "layer", ValueKind::Int, 2 ) } );
		hud.Node( "PanelContainer", NodeBase::Control, "Panel", 0,
				  { hud.Number( "anchor_left", 0.5 ), hud.Number( "anchor_right", 0.5 ), hud.Number( "offset_left", -80 ), hud.Number( "offset_right", 80 ),
					hud.Whole( "theme_override_styles/panel", ValueKind::Resource, panel ) } );
		hud.Node( "CbFieldLabel", NodeBase::Control, "Charges", 1,
				  { hud.Whole( "layout_mode", ValueKind::Int, 2 ), hud.Written( "text_format", ValueKind::Text, "Charges {sample.charges}" ),
					hud.Texts( "conditions", { "?sample.charges" } ), hud.Whole( "label_settings", ValueKind::Resource, settings ) } );
		hud.Node( "CbFieldBinding", NodeBase::Node, "Shown", 1,
				  { hud.Written( "target", ValueKind::Path, ".." ), hud.Written( "property", ValueKind::Text, "visible" ),
					hud.Texts( "conditions", { "sample.charges > 0" } ) } );
		hud.Node( "CbRules", NodeBase::Node, "Rules", 0, { hud.Written( "sheet", ValueKind::Text, "res://prefabs/box.cbsheet" ) } );
		hud.Node( "TextureRect", NodeBase::Control, "Board", 1, { hud.Whole( "texture", ValueKind::Chunk, boardAt ), hud.Whole( "stretch_mode", ValueKind::Int, 5 ) } );
		hud.Node( "TextureRect", NodeBase::Control, "Ramp", 1,
				  { hud.Whole( "texture", ValueKind::Resource, ramp ), hud.Floats( "custom_minimum_size", ValueKind::Vector2, { 64, 8 } ) } );
		Property table = hud.Of( "cells", ValueKind::Table );
		Value numbers;
		numbers.kind = ValueKind::Floats;
		numbers.floats = { 1, 2, 3 };
		SceneMaker::Put( table.value, "at", numbers );
		hud.Node( "SampleGadget", NodeBase::Control, "Gadget", 1, { hud.Whole( "picture", ValueKind::Chunk, boardAt + 1 ), table } );
		add( "res://ui/hud_sample.tscn", hud );
	}
	{
		// An item: the box, its metal with a picture, a place at its end, where a hand carries it.
		SceneMaker look( SceneUse::Look );
		const int64_t metal = look.Resource( "StandardMaterial3D", { look.Floats( "albedo_color", ValueKind::Color, { 0.16f, 0.16f, 0.18f, 1 } ),
																	 look.Whole( "albedo_texture", ValueKind::Chunk, boardAt ), look.Number( "metallic", 0.6 ),
																	 look.Number( "roughness", 0.35 ) } );
		const int64_t box = look.Resource( "ArrayMesh", { look.Whole( "_surfaces", ValueKind::Chunk, meshIndex ), look.Whole( "surface_0/material", ValueKind::Resource, metal ) } );
		look.Node( "CbItem", NodeBase::Node3D, "Box", kNoParent, { look.Floats( "cinderbox/carried", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, -0.05f, 0 } ) } );
		look.Node( "MeshInstance3D", NodeBase::Node3D, "Model", 0,
				   { look.Floats( "transform", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0.1f, 0 } ), look.Whole( "mesh", ValueKind::Resource, box ) } );
		look.Node( "Marker3D", NodeBase::Node3D, "Muzzle", 1, { look.Floats( "transform", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, -0.2f } ) } );
		add( "res://scenes/prefabs/box.tscn", look );
	}
	{
		// A character: two bones, the box skinned to them, a socket on the second.
		SceneMaker figure( SceneUse::Character );
		const int64_t box = figure.Resource( "ArrayMesh", { figure.Whole( "_surfaces", ValueKind::Chunk, meshIndex ) } );
		const int64_t skin = figure.Resource(
			"Skin", { figure.Whole( "bind_count", ValueKind::Int, 2 ), figure.Whole( "bind/0/bone", ValueKind::Int, 0 ),
					  figure.Floats( "bind/0/pose", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, -1, 0 } ), figure.Whole( "bind/1/bone", ValueKind::Int, 1 ),
					  figure.Floats( "bind/1/pose", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, -0.4f, -1, 0 } ) } );
		figure.Node( "CbCharacter", NodeBase::Node3D, "Figure", kNoParent, {} );
		figure.Node( "CinderboxSkeleton", NodeBase::Node3D, "Driver", 0, { figure.Written( "skeleton_path", ValueKind::Path, "../Skeleton3D" ) } );
		figure.Node( "Skeleton3D", NodeBase::Node3D, "Skeleton3D", 0,
					 { figure.Written( "bones/0/name", ValueKind::Text, "Hips" ), figure.Whole( "bones/0/parent", ValueKind::Int, -1 ),
					   figure.Floats( "bones/0/rest", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0 } ),
					   figure.Written( "bones/1/name", ValueKind::Text, "RightHand" ), figure.Whole( "bones/1/parent", ValueKind::Int, 0 ),
					   figure.Floats( "bones/1/rest", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0.4f, 0, 0 } ) } );
		figure.Node( "MeshInstance3D", NodeBase::Node3D, "Body", 2,
					 { figure.Whole( "mesh", ValueKind::Resource, box ), figure.Whole( "skin", ValueKind::Resource, skin ), figure.Written( "skeleton", ValueKind::Path, ".." ) } );
		figure.Node( "BoneAttachment3D", NodeBase::Node3D, "Hand", 2, { figure.Written( "bone_name", ValueKind::Text, "RightHand" ) } );
		figure.Node( "CbSocket", NodeBase::Node3D, "RightHand", 4, { figure.Floats( "transform", ValueKind::Transform3D, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0.05f, 0 } ) } );
		add( "res://characters/figure/character.tscn", figure );
	}
	{
		// An effect: sparks, a light, the sheet's rules, and an animation that switches the sparks on when it
		// is shown.
		SceneMaker effect( SceneUse::Look );
		const int64_t gradient = effect.Resource( "Gradient", { effect.Floats( "offsets", ValueKind::Floats, { 0, 1 } ),
																effect.Floats( "colors", ValueKind::Colors, { 1, 1, 1, 1, 1, 0.5f, 0, 0 } ) } );
		const int64_t ramp = effect.Resource( "GradientTexture1D", { effect.Whole( "gradient", ValueKind::Resource, gradient ) } );
		const int64_t process = effect.Resource( "ParticleProcessMaterial", { effect.Whole( "color_ramp", ValueKind::Resource, ramp ), effect.Number( "spread", 60 ) } );
		const int64_t quad = effect.Resource( "QuadMesh", { effect.Floats( "size", ValueKind::Vector2, { 0.05f, 0.05f } ) } );
		Property keys = effect.Of( "tracks/0/keys", ValueKind::Table );
		Value times, transitions, values, update, on, off;
		times.kind = transitions.kind = ValueKind::Floats;
		times.floats = { 0.0f, 0.4f };
		transitions.floats = { 1, 1 };
		on.whole = 1;
		values.kind = ValueKind::List;
		values.values = { on, off };
		update.kind = ValueKind::Int;
		update.whole = 1;
		SceneMaker::Put( keys.value, "times", times );
		SceneMaker::Put( keys.value, "transitions", transitions );
		SceneMaker::Put( keys.value, "values", values );
		SceneMaker::Put( keys.value, "update", update );
		const int64_t burst = effect.Resource( "Animation", { effect.Number( "length", 0.5 ), effect.Written( "tracks/0/type", ValueKind::Text, "value" ),
															  effect.Written( "tracks/0/path", ValueKind::Path, "Sparks:emitting" ), keys } );
		Property held = effect.Of( "_data", ValueKind::Table );
		Value one;
		one.kind = ValueKind::Resource;
		one.whole = burst;
		SceneMaker::Put( held.value, "burst", one );
		const int64_t library = effect.Resource( "AnimationLibrary", { held } );
		effect.Node( "Node3D", NodeBase::Node3D, "Effect", kNoParent, {} );
		effect.Node( "GPUParticles3D", NodeBase::Node3D, "Sparks", 0,
					 { effect.Whole( "amount", ValueKind::Int, 24 ), effect.Number( "lifetime", 0.4 ), effect.Whole( "one_shot", ValueKind::Bool, 1 ),
					   effect.Whole( "process_material", ValueKind::Resource, process ), effect.Whole( "draw_pass_1", ValueKind::Resource, quad ) } );
		effect.Node( "OmniLight3D", NodeBase::Node3D, "Flash", 0, { effect.Number( "light_energy", 3 ), effect.Number( "omni_range", 4 ) } );
		effect.Node( "CbRules", NodeBase::Node3D, "Rules", 0, { effect.Written( "sheet", ValueKind::Text, "res://prefabs/box.cbsheet" ) } );
		effect.Node( "AnimationPlayer", NodeBase::Node, "AnimationPlayer", 0,
					 { effect.Whole( "libraries/", ValueKind::Resource, library ), effect.Written( "autoplay", ValueKind::Name, "burst" ) } );
		add( "res://scenes/vfx/sparks.tscn", effect );
	}
	{
		// A map: its level (a header alone: what is in one is the simulation's to read) and its scene, a
		// sky, a sun, one entity, the baked map's first, and a terrain of one region with a plant on it.
		Chunk level;
		level.kind = ChunkKind::Map;
		level.name = "maps/yard.cbmap";
		std::vector<uint8_t> baked( 200, 0 );
		std::memcpy( baked.data(), "CBMP", 4 );
		baked[4] = 17;
		level.bytes = EncodeMap( baked );
		item.chunks.push_back( std::move( level ) );
		const uint16_t ground = uint16_t( item.chunks.size() );
		for ( const TextureFormat format : { TextureFormat::Heights, TextureFormat::Bits } )
		{
			Texture t;
			t.format = format;
			t.width = t.height = 64;
			t.pixels.resize( 64 * 64 * 4 );
			for ( uint32_t i = 0; i < 64 * 64; ++i )
			{
				const float height = OnGrid( 3.0f * std::sin( float( i % 64 ) * 0.2f ) + 0.05f * float( i / 64 ) );
				const uint32_t painted = ( i / 64 ) % 3 << 27 | ( i % 64 ) << 16;
				std::memcpy( &t.pixels[i * 4], format == TextureFormat::Heights ? static_cast<const void*>( &height ) : static_cast<const void*>( &painted ), 4 );
			}
			Chunk c;
			c.kind = ChunkKind::Texture;
			c.name = "res://scenes/yard.tscn:image" + std::to_string( int( format ) );
			c.bytes = EncodeTexture( t );
			item.chunks.push_back( std::move( c ) );
		}
		const uint16_t bush = uint16_t( item.chunks.size() );
		{
			SceneMaker part( SceneUse::Part );
			const int64_t leaves = part.Resource( "SphereMesh", { part.Whole( "radial_segments", ValueKind::Int, 8 ), part.Whole( "rings", ValueKind::Int, 4 ) } );
			part.Node( "Node3D", NodeBase::Node3D, "Bush", kNoParent, {} );
			part.Node( "MeshInstance3D", NodeBase::Node3D, "BushLOD0", 0, { part.Whole( "mesh", ValueKind::Resource, leaves ) } );
			add( "res://scenes/yard.tscn:part0", part );
		}
		SceneMaker yard( SceneUse::Map );
		const int64_t sky = yard.Resource( "ProceduralSkyMaterial", { yard.Floats( "sky_top_color", ValueKind::Color, { 0.01f, 0.01f, 0.04f, 1 } ) } );
		const int64_t over = yard.Resource( "Sky", { yard.Whole( "sky_material", ValueKind::Resource, sky ) } );
		const int64_t night = yard.Resource( "Environment", { yard.Whole( "background_mode", ValueKind::Int, 2 ), yard.Whole( "sky", ValueKind::Resource, over ),
															  yard.Whole( "fog_enabled", ValueKind::Bool, 1 ), yard.Number( "fog_density", 0.03 ) } );
		const int64_t box = yard.Resource( "BoxMesh", {} );
		yard.Node( "CbMap", NodeBase::Node3D, "Yard", kNoParent, {} );
		yard.Node( "WorldEnvironment", NodeBase::Node, "World", 0, { yard.Whole( "environment", ValueKind::Resource, night ) } );
		yard.Node( "DirectionalLight3D", NodeBase::Node3D, "Moon", 0, { yard.Number( "light_energy", 0.3 ) } );
		yard.Node( "CbEntity", NodeBase::Node3D, "Crate", 0, { yard.Whole( "cinderbox/look", ValueKind::Int, 0 ) } );
		yard.Node( "MeshInstance3D", NodeBase::Node3D, "Look", 3, { yard.Whole( "mesh", ValueKind::Resource, box ) } );
		const int64_t shrub = yard.Resource( "PackedScene", { yard.Whole( "nodes", ValueKind::Chunk, bush ) } );
		const int64_t plant = yard.Resource( "Terrain3DMeshAsset", { yard.Whole( "scene_file", ValueKind::Resource, shrub ) } );
		Property plants = yard.Of( "mesh_list", ValueKind::List );
		Value first;
		first.kind = ValueKind::Resource;
		first.whole = plant;
		plants.value.values = { first };
		const int64_t assets = yard.Resource( "Terrain3DAssets", { plants } );
		// (Where its plants are: by the plant's number, by the cell, the places, a colour each.)
		Value places, colors, cell, changed, planted, byCell, number;
		places.kind = ValueKind::Transform3Ds;
		places.floats = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 5, 0.5f, 5, 1, 0, 0, 0, 1, 0, 0, 0, 1, 9, 0.5f, 7 };
		colors.kind = ValueKind::Colors;
		colors.floats = { 1, 1, 1, 1, 0.8f, 1, 0.8f, 1 };
		cell.kind = ValueKind::Vector2i;
		cell.wholes = { 0, 0 };
		changed.whole = 1;
		planted.kind = ValueKind::List;
		planted.values = { places, colors, changed };
		byCell.kind = ValueKind::Table;
		byCell.values = { cell, planted };
		number.kind = ValueKind::Int;
		Property instances = yard.Of( "instances", ValueKind::Table );
		instances.value.values = { number, byCell };
		const int64_t region = yard.Resource( "Terrain3DRegion", { yard.Whole( "region_size", ValueKind::Int, 64 ), yard.Whole( "height_map", ValueKind::Chunk, ground ),
																   yard.Whole( "control_map", ValueKind::Chunk, ground + 1 ), instances } );
		Property regions = yard.Of( "cinderbox/regions", ValueKind::List );
		first.whole = region;
		regions.value.values = { first };
		yard.Node( "Terrain3D", NodeBase::Node3D, "Terrain3D", 0, { yard.Whole( "assets", ValueKind::Resource, assets ), regions } );
		add( "res://scenes/yard.tscn", yard );
	}

	if ( ozz.empty() == false )
	{
		Chunk c;
		c.kind = ChunkKind::Ozz;
		c.name = "anim/sample.hold/skeleton.ozz";
		c.bytes = ozz;
		item.chunks.push_back( std::move( c ) );
	}
	item.reads = { { ReadKind::Event, "sample.used" }, { ReadKind::Field, "sample.charges" }, { ReadKind::ItemKind, "sample.box" } };
	return item;
}

void DamageScene( Scene& scene, const std::vector<std::string>& kinds, uint64_t& random )
{
	auto next = [&]() {
		random ^= random << 13;
		random ^= random >> 7;
		random ^= random << 17;
		return random;
	};
	auto one = [&]( size_t of ) { return size_t( next() % std::max<size_t>( of, 1 ) ); };
	auto named = [&]( const std::string& name ) {
		for ( size_t i = 0; i < scene.names.size(); ++i )
		{
			if ( scene.names[i] == name )
			{
				return uint16_t( i );
			}
		}
		scene.names.push_back( name );
		return uint16_t( scene.names.size() - 1 );
	};
	static const int64_t kWholes[] = { -1, 0, 1, 2, 65536, 2147483647, -2147483647 - 1, int64_t( 1 ) << 62 };
	static const float kFloats[] = { 0.0f, -1.0f, 1e-30f, 1e30f, -1e30f, 3.4e38f, 0.5f, 65536.0f };
	static const char* const kTexts[] = { "", "../../..", "res://../x", "%", "{a.b", "?", "[img]res://x.png[/img]", "\xF0\x9F\x98\x80", "method", "audio", "queue_free", "script" };
	// Another value of the same kind; of a list or a table, of something in it (or one more or fewer).
	std::function<void( Value& )> twist = [&]( Value& v ) {
		if ( v.values.empty() == false )
		{
			if ( next() % 6 == 0 )
			{
				const size_t each = v.kind == ValueKind::Table ? 2 : 1;
				next() % 2 == 0 ? v.values.resize( v.values.size() - each ) : v.values.resize( v.values.size() + each, v.values.back() );
				return;
			}
			twist( v.values[one( v.values.size() )] );
		}
		else if ( v.kind == ValueKind::Bool || v.kind == ValueKind::Int )
		{
			v.whole = v.kind == ValueKind::Bool ? int64_t( next() % 2 ) : kWholes[one( 8 )];
		}
		else if ( v.kind == ValueKind::Float )
		{
			v.number = double( kFloats[one( 8 )] );
		}
		else if ( v.kind == ValueKind::Text || v.kind == ValueKind::Name )
		{
			v.text = next() % 4 == 0 ? std::string( size_t( 64 ) << ( next() % 12 ), 'x' ) : std::string( kTexts[one( 12 )] );
		}
		else if ( v.kind == ValueKind::Path )
		{
			static const char* const kPaths[] = { ".", "..", ":script", "Sparks:amount", "Orb:mesh:radial_segments", "Wall:position:x", "%Wall", "" };
			v.text = kPaths[one( 8 )];
		}
		else if ( v.floats.empty() == false )
		{
			v.floats[one( v.floats.size() )] = kFloats[one( 8 )];
			if ( FloatsEach( v.kind ) != 0 && next() % 2 == 0 )
			{
				v.floats.resize( FloatsEach( v.kind ) * one( 9 ), 0.25f );
			}
		}
		else if ( v.wholes.empty() == false )
		{
			v.wholes[one( v.wholes.size() )] = int32_t( kWholes[one( 7 )] );
		}
	};
	// Every node's and resource's properties, and how many resources each may name.
	std::vector<std::pair<std::vector<Property>*, size_t>> holders;
	for ( size_t i = 0; i < scene.resources.size(); ++i )
	{
		holders.emplace_back( &scene.resources[i].properties, i );
	}
	for ( SceneNode& n : scene.nodes )
	{
		holders.emplace_back( &n.properties, scene.resources.size() );
	}
	for ( int times = 1 + int( next() % 6 ); times > 0; --times )
	{
		const size_t at = one( holders.size() );
		auto [properties, before] = holders[at];
		const uint64_t what = next() % 8;
		if ( what == 0 ) // another kind
		{
			const uint16_t kind = named( kinds[one( kinds.size() )] );
			( at < scene.resources.size() ? scene.resources[at].kind : scene.nodes[at - scene.resources.size()].kind ) = kind;
			continue;
		}
		if ( what == 1 ) // under another parent
		{
			if ( const size_t n = one( scene.nodes.size() ); n > 0 )
			{
				scene.nodes[n].parent = uint32_t( one( n ) );
			}
			continue;
		}
		if ( what == 2 ) // another's property
		{
			const auto& [from, fromBefore] = holders[one( holders.size() )];
			if ( from->empty() == false )
			{
				Property p = ( *from )[one( from->size() )];
				if ( p.value.kind != ValueKind::Resource || p.value.whole < int64_t( before ) )
				{
					properties->push_back( std::move( p ) );
				}
			}
			continue;
		}
		if ( properties->empty() )
		{
			continue;
		}
		Property& p = ( *properties )[one( properties->size() )];
		Value& v = p.value;
		if ( what == 3 ) // its value under another name
		{
			p.name = uint16_t( one( scene.names.size() ) );
			continue;
		}
		if ( what == 4 && before > 0 ) // another resource
		{
			v = Value{};
			v.kind = ValueKind::Resource;
			v.whole = int64_t( one( before ) );
			continue;
		}
		twist( v );
	}
	// (A property twice, or two of one name under a parent, are refused whole: the first stays.)
	for ( auto& [properties, before] : holders )
	{
		std::set<uint16_t> seen;
		properties->erase( std::remove_if( properties->begin(), properties->end(), [&]( const Property& p ) { return seen.insert( p.name ).second == false; } ),
						   properties->end() );
	}
	std::set<std::pair<uint32_t, std::string>> taken;
	for ( size_t i = 0; i < scene.nodes.size(); ++i )
	{
		while ( taken.insert( { scene.nodes[i].parent, scene.nodes[i].name } ).second == false )
		{
			scene.nodes[i].name += "b";
		}
	}
}

} // namespace cb::package
