#include "package_sample.h"

#include <algorithm>
#include <cmath>
#include <cstring>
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

	Material metal;
	metal.fields.push_back( { MaterialField::AlbedoColor, { 0.16f, 0.16f, 0.18f, 1.0f } } );
	metal.fields.push_back( { MaterialField::Metallic, { 0.6f } } );
	metal.fields.push_back( { MaterialField::Roughness, { 0.35f } } );
	Material glow;
	glow.fields.push_back( { MaterialField::EmissionEnabled, { 1.0f } } );
	glow.fields.push_back( { MaterialField::Emission, { 1.0f, 0.6f, 0.2f } } );
	glow.fields.push_back( { MaterialField::EmissionEnergy, { 4.0f } } );
	glow.fields.push_back( { MaterialField::Transparency, { 1.0f } } );
	glow.fields.push_back( { MaterialField::ShadingMode, { 0.0f } } );
	const uint16_t metalIndex = uint16_t( item.chunks.size() );
	for ( const Material* m : { &metal, &glow } )
	{
		Chunk c;
		c.kind = ChunkKind::Material;
		c.name = m == &metal ? "materials/metal" : "materials/glow";
		c.bytes = EncodeMaterial( *m );
		item.chunks.push_back( std::move( c ) );
	}

	Look look;
	look.complete = true;
	look.carried[10] = 0.05f; // (the grip a little up the handle)
	Part root;
	root.kind = PartKind::Node;
	root.name = "Box";
	look.parts.push_back( root );
	Part body;
	body.kind = PartKind::Mesh;
	body.name = "Model";
	body.parent = 0;
	body.mesh = meshIndex;
	body.materials = { metalIndex };
	body.transform[10] = 0.1f; // (a little up)
	look.parts.push_back( body );
	Part hand;
	hand.kind = PartKind::Bone;
	hand.name = "Grip";
	hand.parent = 0;
	hand.bone = "RightHand";
	look.parts.push_back( hand );
	Part muzzle;
	muzzle.kind = PartKind::Node;
	muzzle.name = "Muzzle";
	muzzle.parent = 2;
	muzzle.transform[11] = -0.2f;
	look.parts.push_back( muzzle );
	Chunk lookChunk;
	lookChunk.kind = ChunkKind::Look;
	lookChunk.name = "looks/box";
	lookChunk.bytes = EncodeLook( look );
	item.chunks.push_back( std::move( lookChunk ) );

	// A character (M301): two bones, the box skinned to them, a socket on the second.
	Look figure;
	figure.complete = true;
	figure.character = true;
	figure.body.driver = Character::kRetarget;
	figure.body.skeletonPart = 1;
	Bone hips;
	hips.name = "Hips";
	hips.rest[10] = 1.0f;
	hips.pose = hips.rest;
	Bone handBone;
	handBone.name = "mixamorig:RightHand";
	handBone.parent = 0;
	handBone.rest[9] = 0.4f;
	handBone.pose = handBone.rest;
	figure.body.bones = { hips, handBone };
	Part figureRoot;
	figureRoot.name = "Figure";
	Part skeleton;
	skeleton.name = "Skeleton3D";
	skeleton.parent = 0;
	Part skin;
	skin.kind = PartKind::Mesh;
	skin.name = "Body";
	skin.parent = 1;
	skin.mesh = meshIndex;
	skin.skinned = true;
	skin.bindBones = { 0, 1 };
	skin.bindPoses = { { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, -1, 0 }, { 1, 0, 0, 0, 1, 0, 0, 0, 1, -0.4f, -1, 0 } };
	Part attachment;
	attachment.kind = PartKind::Bone;
	attachment.name = "RightHandBone";
	attachment.parent = 1;
	attachment.bone = "mixamorig:RightHand";
	Part socket;
	socket.kind = PartKind::Socket;
	socket.name = "RightHand";
	socket.parent = 3;
	socket.transform[10] = 0.05f;
	figure.parts = { figureRoot, skeleton, skin, attachment, socket };
	Chunk figureChunk;
	figureChunk.kind = ChunkKind::Look;
	figureChunk.name = "res://characters/figure/character.tscn";
	figureChunk.bytes = EncodeLook( figure );
	item.chunks.push_back( std::move( figureChunk ) );

	// An effect (M302): sparks (an emitter drawing the box with the glow), a light, the sheet's rules,
	// and an animation that switches the sparks on.
	Look effect;
	effect.complete = true;
	Part effectRoot;
	effectRoot.name = "Effect";
	Part sparks;
	sparks.kind = PartKind::Emitter;
	sparks.name = "Sparks";
	sparks.parent = 0;
	sparks.drawMesh = meshIndex;
	sparks.drawMaterial = uint16_t( metalIndex + 1 );
	sparks.castShadow = 0;
	sparks.fields = { { 1, { 24 } }, { 2, { 0.4f } }, { 3, { 1 } }, { 20, { 0, 1, 0 } }, { 29, { 1, 0.7f, 0.3f, 1 } } };
	sparks.ramp = { { 0.0f, { 1, 1, 1, 1 } }, { 1.0f, { 1, 0.5f, 0, 0 } } };
	sparks.curve = { { 0.0f, 1.0f, 0, 0, 0, 0 }, { 1.0f, 0.0f, 0, 0, 0, 0 } };
	Part flash;
	flash.kind = PartKind::Light;
	flash.name = "Flash";
	flash.parent = 0;
	flash.fields = { { 1, { 1, 0.8f, 0.5f } }, { 2, { 3 } }, { 6, { 4 } } };
	Part rules;
	rules.kind = PartKind::Rules;
	rules.name = "Rules";
	rules.parent = 0;
	rules.sheet = "res://prefabs/box.cbsheet";
	Part player;
	player.kind = PartKind::Player;
	player.name = "AnimationPlayer";
	player.parent = 0;
	player.playerRoot = 0;
	Animation burst;
	burst.name = "burst";
	burst.length = 0.5f;
	Track on;
	on.target = "Sparks";
	on.property = 2; // emitting
	on.update = 1;
	on.times = { 0.0f, 0.4f };
	on.values = { 1, 0 };
	on.transitions = { 1, 1 };
	burst.tracks.push_back( on );
	player.animations.push_back( burst );
	player.autoplay = 0; // (it bursts when shown)
	// A link look (M305: the grapple's rope): the sample's hook draws the effect itself as its line.
	Part link;
	link.kind = PartKind::Link;
	link.name = "Rope";
	link.parent = 0;
	link.linkMotion = "sample.hook/Use";
	link.linkScene = "res://vfx/sparks.tscn";
	link.linkFrom = "RightHand";
	effect.parts = { effectRoot, sparks, flash, rules, player, link };
	Chunk effectChunk;
	effectChunk.kind = ChunkKind::Look;
	effectChunk.name = "res://vfx/sparks.tscn";
	effectChunk.bytes = EncodeLook( effect );
	item.chunks.push_back( std::move( effectChunk ) );

	Chunk sound;
	sound.kind = ChunkKind::Sound;
	sound.name = "assets/sfx/hit.wav";
	sound.bytes = SampleWav( 100 );
	item.chunks.push_back( std::move( sound ) );

	// (No pack since M305: a sound in its place keeps the chunks' indices.)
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
	const uint16_t boardAt = uint16_t( item.chunks.size() );
	for ( const auto& [name, texture] : { std::pair<const char*, const Texture*>{ "res://assets/ui/board.png", &board }, { "res://assets/ui/blocks.png", &blocks } } )
	{
		Chunk c;
		c.kind = ChunkKind::Texture;
		c.name = name;
		c.bytes = EncodeTexture( *texture );
		item.chunks.push_back( std::move( c ) );
	}
	Scene hud;
	auto named = [&]( const std::string& name ) {
		for ( size_t i = 0; i < hud.names.size(); ++i )
		{
			if ( hud.names[i] == name )
			{
				return uint16_t( i );
			}
		}
		hud.names.push_back( name );
		return uint16_t( hud.names.size() - 1 );
	};
	auto whole = [&]( const char* name, ValueKind kind, int64_t v ) {
		Property p{ named( name ), {} };
		p.value.kind = kind;
		p.value.whole = v;
		return p;
	};
	auto number = [&]( const char* name, double v ) {
		Property p{ named( name ), {} };
		p.value.kind = ValueKind::Float;
		p.value.number = v;
		return p;
	};
	auto floats = [&]( const char* name, ValueKind kind, std::vector<float> v ) {
		Property p{ named( name ), {} };
		p.value.kind = kind;
		p.value.floats = std::move( v );
		return p;
	};
	auto written = [&]( const char* name, ValueKind kind, const char* v ) {
		Property p{ named( name ), {} };
		p.value.kind = kind;
		p.value.text = v;
		return p;
	};
	auto texts = [&]( const char* name, std::vector<std::string> v ) {
		Property p{ named( name ), {} };
		p.value.kind = ValueKind::Texts;
		p.value.texts = std::move( v );
		return p;
	};
	auto node = [&]( const char* kind, NodeBase base, const char* name, uint32_t parent, std::vector<Property> properties ) {
		hud.nodes.push_back( { named( kind ), base, name, parent, std::move( properties ) } );
	};
	hud.resources.push_back( { named( "StyleBoxFlat" ),
							   { floats( "bg_color", ValueKind::Color, { 0.05f, 0.05f, 0.07f, 0.88f } ), whole( "corner_radius_top_left", ValueKind::Int, 8 ),
								 number( "content_margin_left", 12 ) } } );
	hud.resources.push_back( { named( "LabelSettings" ), { whole( "font_size", ValueKind::Int, 18 ), floats( "font_color", ValueKind::Color, { 1, 0.85f, 0.35f, 1 } ) } } );
	hud.resources.push_back( { named( "Gradient" ),
							   { floats( "offsets", ValueKind::Floats, { 0, 0.5f, 1 } ), floats( "colors", ValueKind::Colors, { 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1 } ) } } );
	hud.resources.push_back( { named( "GradientTexture1D" ), { whole( "gradient", ValueKind::Resource, 2 ), whole( "width", ValueKind::Int, 64 ) } } );
	node( "CanvasLayer", NodeBase::Node, "SampleHud", kNoParent, { whole( "layer", ValueKind::Int, 2 ) } );
	node( "PanelContainer", NodeBase::Control, "Panel", 0,
		  { number( "anchor_left", 0.5 ), number( "anchor_right", 0.5 ), number( "offset_left", -80 ), number( "offset_right", 80 ),
			whole( "theme_override_styles/panel", ValueKind::Resource, 0 ) } );
	node( "CbFieldLabel", NodeBase::Control, "Charges", 1,
		  { whole( "layout_mode", ValueKind::Int, 2 ), written( "text_format", ValueKind::Text, "Charges {sample.charges}" ), texts( "conditions", { "?sample.charges" } ),
			whole( "label_settings", ValueKind::Resource, 1 ) } );
	node( "CbFieldBinding", NodeBase::Node, "Shown", 1,
		  { written( "target", ValueKind::Path, ".." ), written( "property", ValueKind::Text, "visible" ), texts( "conditions", { "sample.charges > 0" } ) } );
	node( "CbRules", NodeBase::Node, "Rules", 0, { written( "sheet", ValueKind::Text, "res://prefabs/box.cbsheet" ) } );
	node( "TextureRect", NodeBase::Control, "Board", 1, { whole( "texture", ValueKind::Chunk, boardAt ), whole( "stretch_mode", ValueKind::Int, 5 ) } );
	node( "TextureRect", NodeBase::Control, "Ramp", 1, { whole( "texture", ValueKind::Resource, 3 ), floats( "custom_minimum_size", ValueKind::Vector2, { 64, 8 } ) } );
	Property table = whole( "cells", ValueKind::Table, 0 );
	table.value.values.resize( 2 );
	table.value.values[0].kind = ValueKind::Text;
	table.value.values[0].text = "at";
	table.value.values[1].kind = ValueKind::Floats;
	table.value.values[1].floats = { 1, 2, 3 };
	node( "SampleGadget", NodeBase::Control, "Gadget", 1, { whole( "picture", ValueKind::Chunk, boardAt + 1 ), table } );
	Chunk hudChunk;
	hudChunk.kind = ChunkKind::Scene;
	hudChunk.name = "res://ui/hud_sample.tscn";
	hudChunk.bytes = EncodeScene( hud );
	item.chunks.push_back( std::move( hudChunk ) );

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
	static const char* const kTexts[] = { "", "../../..", "res://../x", "%", "{a.b", "?", "[img]res://x.png[/img]", "\xF0\x9F\x98\x80" };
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
		if ( v.kind == ValueKind::Bool || v.kind == ValueKind::Int )
		{
			v.whole = v.kind == ValueKind::Bool ? int64_t( next() % 2 ) : kWholes[one( 8 )];
		}
		else if ( v.kind == ValueKind::Float )
		{
			v.number = double( kFloats[one( 8 )] );
		}
		else if ( v.kind == ValueKind::Text || v.kind == ValueKind::Name )
		{
			v.text = next() % 4 == 0 ? std::string( size_t( 64 ) << ( next() % 12 ), 'x' ) : std::string( kTexts[one( 8 )] );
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
