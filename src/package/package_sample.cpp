#include "package_sample.h"

#include <cmath>
#include <cstring>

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

	// A HUD (M304): a layer, a panel with its style, a label of a field with its settings, a binding
	// that shows the panel, and the sheet's rules.
	Hud hud;
	HudResource panelStyle;
	panelStyle.kind = HudResource::kStyleBoxFlat;
	panelStyle.fields = { { 1, { 0.05f, 0.05f, 0.07f, 0.88f } }, { 10, { 8 } }, { 24, { 12 } } };
	HudResource labelSettings;
	labelSettings.kind = HudResource::kLabelSettings;
	labelSettings.fields = { { 2, { 18 } }, { 3, { 1, 0.85f, 0.35f, 1 } } };
	hud.resources = { panelStyle, labelSettings };
	auto control = [&]( const char* kind, const char* name, int16_t parent, std::vector<FieldValue> fields ) {
		Control c;
		c.kind = ControlKindNamed( kind )->id;
		c.name = name;
		c.parent = parent;
		c.fields = std::move( fields );
		hud.controls.push_back( std::move( c ) );
	};
	auto textField = []( uint16_t id, std::string t ) {
		FieldValue v;
		v.field = id;
		v.text = std::move( t );
		return v;
	};
	auto textsField = []( uint16_t id, std::vector<std::string> t ) {
		FieldValue v;
		v.field = id;
		v.texts = std::move( t );
		return v;
	};
	control( "CanvasLayer", "SampleHud", -1, { { 26, { 2 } } } );
	control( "PanelContainer", "Panel", 0, { { 3, { 0.5f } }, { 5, { 0.5f } }, { 7, { -80 } }, { 9, { 80 } }, { 52, { 0 } } } );
	control( "CbFieldLabel", "Charges", 1, { { 1, { 2 } }, textField( 130, "Charges {sample.charges}" ), textsField( 131, { "?sample.charges" } ), { 74, { 1 } } } );
	control( "CbFieldBinding", "Shown", 1, { textField( 135, ".." ), textField( 136, "visible" ), textsField( 131, { "sample.charges > 0" } ) } );
	control( "CbRules", "Rules", 0, { textField( 167, "res://prefabs/box.cbsheet" ) } );
	Chunk hudChunk;
	hudChunk.kind = ChunkKind::Hud;
	hudChunk.name = "res://ui/hud_sample.tscn";
	hudChunk.bytes = EncodeHud( hud );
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

} // namespace cb::package
