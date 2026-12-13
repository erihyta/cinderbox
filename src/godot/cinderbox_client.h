#pragma once

// The Godot viewer of a Cinderbox world.
//
// It draws what a view source hands it (present/view.h) and never asks what the source is: a view
// file it plays itself, or an object from elsewhere that hands frames over as bytes (the peer
// extension's CinderboxPeer: a live connection, a recording; or a script). This library holds no
// simulation and no networking. It mirrors the frames and turns them into Godot nodes, one
// instance of a prefab scene per simulation entity, moved every frame; but a player or a ragdoll is
// an entity node with its sockets, its body drawn by its character's look through the
// RenderingServer with the ozz pose (look.h, M260), and another player's item that only looks is its
// meshes alone. Everything visual is data the game or mods provide:
//   <prefab_dir>/static_box.tscn   level geometry        (unit box, scaled to size)
//   <prefab_dir>/prop_box.tscn      box props             (unit box)
//   <prefab_dir>/prop_sphere.tscn   sphere props          (unit-diameter sphere)
//   <prefab_dir>/player.tscn        players               (origin at the feet, facing +Z;
//                                                          contains a CinderboxSkeleton)
//   <prefab_dir>/ragdoll.tscn       ragdolls (optional; player.tscn is used without it)
// Gameplay never depends on these: the simulation does not know Godot exists.
//
// What the server's mods add reaches presentation as names, never as code: the actions a player
// can press (with suggested keys), board fields ("pistol.ammo") and mod events ("pistol.fired").
// This node exposes them to scripts and HUD nodes. Entity nodes live under its World node, a
// CbDirector (cue_director.h), which it tells about entities, their board as state, and events as
// cues; the CbReaction nodes in the scenes do the rest.

#include "anim_set.h"
#include "cinderbox_item_look.h"
#include "cinderbox_person.h"
#include "cue_director.h"
#include "fields.h"
#include "look.h"
#include "mirror.h"
#include "view.h"

#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <deque>
#include <memory>
#include <unordered_map>

namespace cb::gd
{

class CbDrawnItem;

class CinderboxClient : public godot::Node3D
{
	GDCLASS( CinderboxClient, godot::Node3D )

public:
	CinderboxClient();
	~CinderboxClient() override;

	void _process( double delta ) override;
	void _enter_tree() override;
	void _exit_tree() override;

	// Scripting API
	// Sources: what this viewer draws. One at a time; setting one drops the one before.
	// An object that hands frames over as bytes: take( whole ) -> PackedByteArray, and optionally
	// takes_input(), set_input( bytes ), control( name, value ) (see object_source.h). The viewer
	// keeps a reference to it; starting and stopping it is its owner's business.
	void set_source( const godot::Variant& source );
	// Plays a view file (cb_server --record-view): frames as they were, with no simulation. `path`
	// may be res://, user:// or a file system path.
	void open_view( const godot::String& path );
	// Drops the source (the last frame stays drawn).
	void stop();
	bool is_running() const;
	// A named command for the source, with a number ("pause" 1, "skip" -5: see the source's
	// header, e.g. client/replay_source.h). Sources ignore names they do not know.
	void control( const godot::String& name, double value );
	// Whether set_input drives the local player (a live connection; not a recording).
	bool takes_input() const;
	// camera_yaw / camera_pitch: the Godot camera's rotation (radians). actions: bits of the
	// server's mod actions (get_actions() says which bit is which).
	// What the player asks of its slots (sim/types.h SlotIntent: 1 select `a`, 2 move `a` to `b`,
	// 3 drop `a`, or the selected one with a = 255). It goes out with the input, one a tick, and
	// the player's own simulation carries it out at once.
	void send_intent( int64_t kind, int64_t a, int64_t b );
	void set_input( const godot::Vector2& move, double camera_yaw, double camera_pitch, bool jump, bool sprint, bool use, int64_t actions,
					int64_t view = 0, int64_t slot_keys = 0 );
	// The key each slot of the local player's suggests ("V"; "" for the slot's number), by slot.
	// Where the local player's line of sight starts for a view (ViewMode: 0 behind, 1 first person,
	// 2 / 3 over the right / left shoulder), with the camera turned as `camera` is: the point the
	// server takes for it too (mods::Context::ViewPosition), so the crosshair is exact.
	godot::Vector3 get_view_position( int64_t view, const godot::Basis& camera ) const;
	// Whether the local player's body may be seen through its eyes: its character's scene has a
	// first-person camera (the built-in rig may). Without, a first-person view is sent, and seen,
	// as the view from behind.
	bool has_first_person() const;
	// How far the third-person camera stands back, as a share of the usual: the local body's height
	// against the default character's (a crate 0.6 m tall is seen from closer, a giant from further).
	double get_view_scale() const;
	// The viewer looks out of its own player's eyes. The world stays the third-person one: its body
	// keeps the pose everyone sees and casts that pose's shadow, what it holds too, and is only not
	// drawn. What the viewer sees of itself are copies for the eye: its legs (slid back as it looks
	// down, so the waist is never seen), and the arms and what they hold (the view model: on a layer
	// of their own, by a camera of the game's, over the world): the same animations, held still
	// under the camera (the walk does not swing the arms across the screen; what the arms do
	// themselves, a swing, a shot's recoil, shows), with the held item's settings (CbItem:
	// view_offset, view_fov, view_left_hand, view_right_hand). Nothing but this viewer's picture
	// changes.
	void set_first_person( bool value )
	{
		m_firstPerson = value;
	}
	bool get_first_person() const
	{
		return m_firstPerson;
	}
	// First person: where the camera is this frame, once it has been placed. What the viewer holds
	// that floats in the view (an item with a CbItem.view_camera) is put in front of it, a little
	// behind its turning and moving with the steps.
	void place_view_items( const godot::Transform3D& camera, double delta );
	// The view model: what floats in the view and the arms that hold it are on a layer of their
	// own (get_view_layer: a bit mask), for a camera of the game's that draws them over the world,
	// so they never pass into a wall. get_view_fov: the field of view to draw them with (the held
	// item's, or the game's own 60), or 0 while the view is not first person.
	int64_t get_view_layer() const;
	double get_view_fov() const;
	// How many of other players' clips were first seen late and drawn from their start
	// (present/anim_catch_up.h), over the players here now.
	int64_t get_animations_caught_up() const;
	// The viewer's own player's animation, for finding what goes wrong: { lead (seconds), layers:
	// [ { state, time, state_time, source, weight (the simulation's, newest tick), shown_state,
	// shown_time (what is drawn this frame) } ] }.
	godot::Dictionary get_local_animation() const;
	// What a player is drawn playing this frame (its pose's state, after the lead and the catch-up):
	// [ { channel (0: the base layer), clip, time (seconds into it), loops } ].
	godot::Array get_drawn_clips( int64_t net_id ) const;

	// What the server's mods declared. Each action: { name, bit, key }.
	godot::Array get_actions() const;
	godot::PackedStringArray get_mod_names() const;
	// A board value by name (int, float or bool as declared; null when it is not declared).
	godot::Variant get_field( int64_t net_id, const godot::String& name ) const;
	godot::Variant get_local_field( const godot::String& name ) const;
	bool check_conditions( int64_t net_id, const godot::PackedStringArray& conditions ) const;
	// The same with names of the asker's own (a list row's "slot.number", "slot.selected"): a
	// Dictionary of name -> number, read before anything else. The viewer's own values ("ui."
	// names, set_local_value) are always known.
	bool OwnName( const std::string& name, const godot::Dictionary& extra, float& value ) const;
	bool CheckWith( int64_t net_id, const godot::PackedStringArray& conditions, const godot::Dictionary& extra ) const;
	godot::Variant EvaluateWith( int64_t net_id, const godot::String& expression, const godot::Dictionary& extra ) const;
	godot::String FormatWith( int64_t net_id, const godot::String& format, const godot::Dictionary& extra ) const;
	// Values of the viewer's own, that no simulation and no server knows: which slot is picked up
	// in an inventory screen, which tab is open. Their names start with "ui."; conditions,
	// formats and bindings read them like fields (0 until set).
	void set_local_value( const godot::String& name, double value );
	double get_local_value( const godot::String& name ) const;
	// A screen that needs the mouse (an inventory): while any asks, wants_cursor is true and the
	// game frees the cursor and keeps the mouse from the camera and the use button.
	void want_cursor( int64_t who, bool wanted );
	bool wants_cursor() const;
	// While an ability of the local player's captures the mouse (the wheel), takes_pointer
	// (takes_wheel) is true: the game gives it the mouse's movement in radians (right, up) and the
	// wheel's notches (up positive), and turns no camera, zooms nothing, with them. They go out with the
	// next input.
	bool takes_pointer() const;
	bool takes_wheel() const;
	void add_pointer( const godot::Vector2& radians );
	void add_wheel( int64_t notches );
	// Typed text (a mod's channels: "chat"). send_text: words the viewer typed, to the server,
	// which hands them to its mods. A box being typed into says so (want_typing): meanwhile the
	// game keeps the keys from the player. Lines the mods said arrive as text_received( channel,
	// from (a player's name; "" for the server's own words), text ) and stay in Texts() (the last
	// 100) for the HUD's text nodes.
	void send_text( const godot::String& channel, const godot::String& text );
	void want_typing( int64_t who, bool typing );
	bool is_typing() const;
	struct ShownText
	{
		uint64_t serial = 0; // from 1, in the order they came
		double at = 0.0;	 // seconds (Time's ticks)
		godot::String channel;
		godot::String from;
		godot::String text;
	};
	const std::deque<ShownText>& Texts() const
	{
		return m_texts;
	}
	// The rows of a list a mod published (M292: "shop.offers"), each a Dictionary of its fields: a
	// number where the words are one, else the words. Empty for a list nobody published.
	godot::Array get_rows( const godot::String& list ) const;
	// Slots (the simulation's): how many a player has, which one is selected (-1: empty hands),
	// and the item in one (0: empty).
	int64_t get_slot_count( int64_t player ) const;
	// The container open to a player (a chest's NetId; 0: none).
	int64_t get_open_container( int64_t player ) const;
	// The containers in the world (chests), by NetId.
	godot::PackedInt64Array get_containers() const;
	int64_t get_selected_slot( int64_t player ) const;
	int64_t get_slot_item( int64_t player, int64_t slot ) const;
	// How many an item is (a stack); 0 for none.
	int64_t get_item_count( int64_t item ) const;
	// An intent a mod declares ("shop.buy"), with its two numbers (0 to 255), in the player's next
	// input. False when the server's mods declare none by that name.
	bool send_mod_intent( const godot::String& name, int64_t a, int64_t b );
	// What an item looks like in a slot: its kind's CbItem.icon, or a picture of its scene taken once
	// (empty until that is ready, a few frames after it is first asked for).
	godot::Ref<godot::Texture2D> get_item_icon( int64_t item );
	bool check_local_conditions( const godot::PackedStringArray& conditions ) const;
	godot::Variant evaluate( int64_t net_id, const godot::String& expression ) const;
	godot::Variant evaluate_local( const godot::String& expression ) const;
	// "{pistol.ammo} / 12" with the local player's values filled in.
	godot::String format_local_fields( const godot::String& format ) const;
	int64_t get_local_net_id() const;
	bool is_local_player_dead() const;
	// The point the camera should orbit: the local player's head, or its ragdoll while dead.
	// The game's clock as drawn: the simulation tick, with the fraction of the one being shown, and
	// how many ticks make a second. For looks that count from a tick a field holds.
	double get_tick_time() const;
	double get_tick_rate() const;
	godot::Vector3 get_camera_target() const;
	// How far a camera can back away from `target` along `direction` before the map is in the way
	// (at most `max_distance`; `radius` keeps it that far off the surface). Props and players never
	// block it.
	double get_camera_distance( const godot::Vector3& target, const godot::Vector3& direction, double max_distance, double radius ) const;
	// Where a joint of an entity's character is ("RightHand"), or its node's position.
	godot::Vector3 get_bone_position( int64_t net_id, const godot::String& bone ) const;
	// "player" (a character a person drives), "character", "body", "static", "ragdoll", "item", or "" if the
	// entity has no visual.
	godot::String get_kind( int64_t net_id ) const;
	godot::String get_entity_template_name( int64_t net_id ) const;
	godot::Node3D* get_entity_node( int64_t net_id ) const;
	// A world reactions scene (reactions*.tscn, a mod's or the game's): kept under this node, its CbReaction
	// nodes react to every event, its CbLinkLook nodes say how a probe's line looks.
	void add_world_scene( godot::Node* scene );
	// An item kind as its scene's CbItem baked it (res://items/<kind>.cfg): which scene it is drawn
	// as, what it is called, its first-person view. The game hands over every one it finds.
	void add_item( const godot::String& kind, const godot::String& config );
	void clear_world_scenes();
	// The World node (creates it on first use).
	CbDirector* get_director();

	// Players: net ids of everyone in the world, and their names.
	godot::PackedInt64Array get_players() const;
	godot::String get_player_name( int64_t net_id ) const;
	// Items in the world, lying or carried: of one kind ("pistol.gun"; empty: any), and of one
	// holder (0: whoever, or nobody).
	godot::PackedInt64Array get_items( const godot::String& kind, int64_t holder ) const;
	// What an entity is called: a player's name, an item's display name ("Bat").
	godot::String get_entity_name( int64_t net_id ) const;
	// "{name}: {combat.kills}" for one entity: {name} is what it is called (get_entity_name), the
	// rest board fields.
	godot::String format_fields( int64_t net_id, const godot::String& format ) const;
	// The packages this server's mods need: [{ mod, sha256 }].
	godot::Array get_required_items() const;
	// The server's own character, every player's when it joins ("" for the built-in rig).
	godot::String get_character() const;
	// Draws every body as its own character, of the server's list (ModSchema::characters): each
	// characters/<name>/ from the mounted packs, its baked ozz skeleton and clips (anim.cfg) and
	// character.tscn its prefab; "" is the built-in rig. Returns an error message when the server's
	// own cannot be used, or "" (one of the mods' that cannot is drawn as the server's own, with a
	// warning). Nothing is imported here: the files were baked in the editor and shipped in items.
	godot::String use_characters();
	// Every node the viewer made for what is in the world is made again from its scene as it is
	// now: after a look was loaded again over itself.
	void rebuild_nodes();
	// The schema's state machine for one of its characters, compiled; warns when it will not fit.
	std::shared_ptr<const AnimGraph> ServerGraph( const anim::AnimSet& set, size_t character );
	// The server's animation packs, compiled, and their skeletons and clips (res://anim/<pack>/,
	// from the mods' items), to be fitted to each character.
	void ServerPacks( AnimGraphPacks& packs, std::vector<std::shared_ptr<const anim::AnimSet>>& sets );

	// What the source says about itself ("rtt_ms", "desyncs", ...), plus "state", "entities" and
	// "animation".
	godot::Dictionary get_stats() const;
	// "stopped", "starting", then the source's state: "connecting", "joining", "playing",
	// "reconnecting", "rejected".
	godot::String get_source_state() const;
	bool has_local_player() const;
	godot::Vector3 get_local_player_position() const;
	godot::Node3D* get_visual_node( int64_t visual_id ) const;

	// Properties
	void set_prefab_dir( const godot::String& v )
	{
		m_prefabDir = v;
	}
	godot::String get_prefab_dir() const
	{
		return m_prefabDir;
	}
	void set_map_dir( const godot::String& v )
	{
		m_mapDir = v;
	}
	godot::String get_map_dir() const
	{
		return m_mapDir;
	}
	// Name of the map the server is running, "" until it has been received.
	godot::String get_map_name() const;

protected:
	static void _bind_methods();

private:
	godot::String TemplateName( uint32_t index ) const;
	void EnsureAnimations();
	void UpdateMapVisual();
	void HandleEvents();
	void UpdateNodes();
	godot::Ref<godot::PackedScene> Prefab( const present::Visual& v );
	// Which look node of the map's scene draws this entity (its template's "#<n>"); -1: none.
	int MapLookOf( const present::Visual& v ) const;
	// A copy of it, shown; null without one.
	godot::Node3D* MapLookCopy( const present::Visual& v );
	// Hides the look nodes the templates use (their entities draw copies), once per template list.
	void HideMapLooks();
	// The scene an entity is drawn as: a mod's kind's (props.crate), else one of the prefabs' folder.
	godot::String VisualScene( const std::string& visual ) const;
	godot::Ref<godot::PackedScene> LoadPrefab( const char* name );
	godot::Ref<godot::PackedScene> LoadScene( const godot::String& path );
	godot::Node3D* CreateNode( uint64_t visual, const present::Visual& v );
	// A player or a ragdoll: an entity node with its sockets, and its body drawn by its look (M260).
	godot::Node3D* CreateBody( uint64_t visual, const present::Visual& v );
	// Players and ragdolls again with the current prefab (after the characters changed); `only`:
	// just these players' (by NetId), and what they hold.
	void RebuildCharacterNodes( bool itemsToo = false, const std::vector<uint32_t>& only = {} );
	const Blackboard* BoardOf( uint32_t netId ) const;
	std::vector<std::string> Conditions( const godot::PackedStringArray& conditions ) const;

	// Properties
	godot::String m_prefabDir = "res://prefabs";
	godot::String m_mapDir = "res://maps";

	std::shared_ptr<const anim::AnimSet> m_animSet; // the server's own character's (or the built-in rig)
	std::unique_ptr<present::Mirror> m_mirror;
	// A character as this viewer draws it (ModSchema::characters, in its order; the mirror has
	// its skeleton, state machine and feet).
	struct ViewCharacter
	{
		godot::String name;
		godot::String folder; // res://characters/<name>/ ("": the built-in prefab)
		bool loaded = false;  // false: drawn as the server's own
		std::shared_ptr<const anim::AnimSet> set; // its baked skeleton and clips (null: not loaded)
	};
	std::vector<ViewCharacter> m_characters;
	// The character a body is drawn as (null: none known yet, the built-in prefab).
	ViewCharacter* ViewOf( uint8_t character );
	std::unordered_map<uint64_t, uint8_t> m_nodeCharacters; // body visual id -> the character its node was made of
	float FeetOf( uint64_t visual ) const; // how far below a body's centre its feet are
	std::unordered_map<uint64_t, godot::ObjectID> m_trackPlayers; // visual id -> CbTrackPlayer
	std::unordered_map<uint64_t, uint32_t> m_posesApplied; // visual id -> its PlayerAnim::posed put on its skeleton (M259)
	// M260: every body drawn one way, by its character's look (look.h): the looks, made once from
	// the scene (by character, ragdoll or not, and template), and each body's drawing by visual id.
	std::map<uint64_t, std::shared_ptr<const CharacterLook>> m_looks;
	std::unordered_map<uint64_t, std::unique_ptr<DrawnBody>> m_bodies;
	std::shared_ptr<const CharacterLook> LookOf( const present::Visual& v );
	DrawnBody* BodyOf( uint64_t visual ) const;
	// Where the camera is (the last frame's): shadows are cast within kShadowDistance of it.
	godot::Vector3 m_eye;
	bool m_eyeKnown = false;
	static constexpr float kShadowDistance = 40.0f;
	// M259: the items by who holds them, made once a frame when asked (HeldOf): a HUD's lists and
	// slots asked every visual for each slot, ten thousand of them at 255 players.
	struct HeldRef
	{
		int64_t netId = 0;
		int itemKind = 0;
		int slotIndex = 0;
	};
	mutable std::unordered_map<int64_t, std::vector<HeldRef>> m_heldIndex;
	mutable uint64_t m_heldIndexFrame = UINT64_MAX;
	uint64_t m_mirrorFrames = 0;
	const std::vector<HeldRef>* HeldOf( int64_t holder ) const;
	std::unique_ptr<present::ViewSource> m_source;
	void Open( std::unique_ptr<present::ViewSource> source );
	// How many sources this viewer has had: mixed into each frame's reset generation, so the first
	// frame of a new source replaces the world instead of blending into the old one.
	uint64_t m_sourceCount = 0;
	present::ViewFrame m_frame;
	bool m_haveFrame = false;
	float m_alpha = 0.0f; // of the frame being drawn
	// M259: where a frame's time goes on this thread, since reset_frame_times: taking the source's
	// frame, the mirror (the poses within), the nodes, the rest; and the characters posed or kept.
	enum FramePart
	{
		FrameIcons,
		FrameHeldKinds,
		FrameEvents,
		FrameFields,
		FrameLinks,
		FramePushStates,
		FrameDirector,
		FramePartCount
	};
	struct FrameTimes
	{
		uint64_t frames = 0;
		double total = 0.0, take = 0.0, mirror = 0.0, poses = 0.0, nodes = 0.0;
		double parts[7] = {}; // (FramePart)
		uint64_t events[8] = {}; // (by present::EventType)
		uint64_t evaluated = 0, kept = 0;
	};
	FrameTimes m_frameTimes;
	godot::Dictionary get_frame_times() const;
	void reset_frame_times();
	godot::String m_lastState;

	std::unordered_map<uint64_t, godot::ObjectID> m_nodes; // visual id -> node
	// The map's own scene, when it ships one. With it loaded the baked collision boxes are not
	// drawn: the mapper's geometry stands in for them.
	godot::ObjectID m_mapVisual;
	uint64_t m_visualMapHash = 0;
	bool m_hideStaticBoxes = false;
	// The map scene's look nodes (MapLookNodes) and the scale each stands at: a template whose look
	// is one ("#<n>") draws as a copy of it, and the node itself is hidden.
	std::vector<godot::ObjectID> m_mapLooks;
	std::vector<godot::Vector3> m_mapLookScales;
	std::vector<std::string> m_hiddenFor; // the template list the hidden ones were chosen by
	std::unordered_map<std::string, godot::Ref<godot::PackedScene>> m_prefabs;

	// The World node, a CbDirector: every entity node, world reaction scene and placed effect lives
	// under it, and it runs the CbReaction nodes in them from cues and entity state.
	godot::ObjectID m_director;
	CbDirector* Director();
	std::vector<godot::ObjectID> m_worldScenes;
	std::unordered_map<uint64_t, uint64_t> m_stateHashes; // visual -> hash of the board last pushed
	uint64_t m_worldStateHash = 0;
	void PushStates();
	void Cue( const std::string& name, uint32_t a, uint32_t b, const godot::Dictionary& args );
	// The local player's private fields: this frame's, with what its predictions change. Null for
	// anyone else (they were never sent).
	Blackboard m_privates;
	const Blackboard* PrivatesOf( uint32_t netId ) const
	{
		return netId != 0 && netId == m_frame.frame.localNetId ? &m_privates : nullptr;
	}
	// What the looks' predictions say until the server answers (CbPrediction), for the local player:
	// its upper body shown ahead (present/anim_lead.h), before the mirror updates...
	void LeadLocalPlayer( float delta );
	float m_lead = 0.0f; // seconds the local player's upper layers are shown ahead
	// ... and its fields changed, after this frame's cues were heard.
	void ApplyPredictedFields();
	// The "action_pressed" signal for each of these action bits, and the press itself to the
	// director, whose predictions show what the server will answer.
	void AnnouncePresses( ActionBits pressed );
	godot::String EntityName( const present::Visual& v ) const;
	// Held items: their looks by kind, and each character's sockets (placed from the pose every
	// frame; items are their children).
	std::map<std::string, godot::String> m_itemLooks;
	// Icons by item kind (cinderbox_client_icons.cpp): a texture, or the viewport taking its picture.
	struct Icon
	{
		godot::Ref<godot::Texture2D> texture;
		godot::ObjectID viewport;
		int frames = 0;
		bool failed = false;
	};
	std::map<std::string, Icon> m_icons;
	godot::Ref<godot::Texture2D> IconOfKind( const std::string& kind );
	void UpdateIcons();
	// What links are drawn as (CbLinkLook): by the motion's name ("": any), the scene and the
	// socket it starts at. And the ropes that are out now, by the player's visual.
	struct LinkLook
	{
		godot::String scene;
		godot::String from;
	};
	std::map<std::string, LinkLook> m_linkLooks;
	std::vector<std::string> m_motionNames; // by the schema's motion index
	uint64_t m_motionNamesGeneration = ~uint64_t( 0 );
	struct LinkNode
	{
		godot::ObjectID node;
		uint16_t motion = 0;
	};
	std::map<uint64_t, LinkNode> m_linkNodes;
	void UpdateLinks();
	std::map<std::string, godot::String> m_itemNames; // what prompts call a kind ("Bat")
	std::map<std::string, godot::Vector3> m_itemViewOffsets; // CbItem.view_offset by kind
	std::map<std::string, godot::Vector3> m_itemViewTurns; // CbItem.view_rotation by kind, degrees
	// CbItem.view_camera by kind: where the eye is in the item's scene. An item that has one floats
	// in its holder's own first-person view, and the arms are not drawn.
	std::map<std::string, godot::Transform3D> m_itemViewFrames;
	bool ViewFrameOf( uint16_t kind, godot::Transform3D& frame ) const;
	godot::Transform3D ViewItemTransform( const godot::Transform3D& frame ) const;
	godot::Transform3D m_viewCamera; // the last one place_view_items was told
	bool m_viewCameraKnown = false;
	godot::Vector2 m_viewLag; // how far what floats is behind the camera's turn (yaw, pitch), radians
	float m_viewStep = 0.0f; // where in a step the viewer is, radians
	float m_viewSpeed = 0.0f; // the viewer's ground speed, m/s
	float m_viewBob = 0.0f; // how much of the step shows, 0..1
	std::vector<godot::ObjectID> m_viewItems; // what floats now
	std::map<std::string, float> m_itemViewFovs; // CbItem.view_fov (or its view camera's) by kind
	std::map<std::string, std::pair<bool, bool>> m_itemViewHands; // CbItem.view_left_hand, view_right_hand by kind
	float m_viewFov = 0.0f; // of what is held now
	present::Models m_viewModels; // the pose the view's arms are drawn in, this frame
	// The view model is stitched to the camera. Its pose is made from the simulation's aim, a
	// moment behind the camera; m_viewAimCamera is where a camera with that aim would be (the
	// body's frame), and once the real one is placed, everything of the view (the arms, the hands'
	// sockets and what they hold) is moved as one piece from the one to the other: m_viewStitch
	// (the world). The view model then stands still against the camera whatever the player does.
	godot::Transform3D m_viewAimCamera;
	bool m_viewAimKnown = false;
	godot::Transform3D m_viewStitch;
	// What the viewer holds in first person is drawn in the view; its shadow is cast from where the
	// body's own pose has the hand, by a copy of its meshes that draws nothing else.
	std::unordered_map<uint64_t, godot::Transform3D> m_trueSockets; // socket node -> where the body's pose has it
	std::unordered_map<uint64_t, godot::ObjectID> m_itemShadows; // item node -> its shadow
	void ItemShadow( godot::Node3D* item, const godot::Transform3D* at );
	void ViewLayers( godot::Node* node, bool on ); // an item's visuals onto the view model's layer, or back
	void ShadowsOnly( godot::Node* node, bool on ); // an item's visuals cast their shadows and are not drawn, or as they were
	bool m_firstPerson = false;
	uint64_t m_firstPersonVisual = 0; // whose body is looked out of now (its visual; 0: none)
	void FirstPersonBody( uint32_t netId, uint8_t character, uint64_t visual, const AnimState* state, present::Models& models );
	// The viewer's own pose as its animations have it, before the aim (see FirstPersonBody).
	std::unique_ptr<anim::PoseEvaluator> m_viewPose;
	const anim::AnimSet* m_viewPoseSet = nullptr;
	const AnimGraph* m_viewPoseGraph = nullptr;
	std::unordered_map<uint64_t, uint32_t> m_itemHolders; // item visual -> the holder it was last drawn with
	// What every player holds, by item kind (refreshed every frame): an item kind's name is a
	// condition, true while the player holds one ("pistol.gun"), as in the state machines.
	std::unordered_map<uint32_t, std::vector<uint16_t>> m_heldKinds;
	std::unordered_map<uint32_t, std::vector<uint16_t>> m_carriedKinds; // with what is put away
	std::unordered_map<uint32_t, std::vector<uint16_t>> m_usingKinds;	 // what each uses this tick
	std::unordered_map<uint32_t, MotionsOn> m_motionsOn;			// a player's motions that are on (M295: by index)
	std::unordered_map<uint32_t, uint32_t> m_handItems;				// the item in a player's hand (not put away)
	// "hand.<field>": that field of the item in the player's hand (0 with none, or one without it).
	// False for any other name.
	bool HandField( uint32_t holder, const std::string& name, float& value ) const;
	// What a look's condition may call a motion ("motion.dash.boots.Use", "motion.Use"), and its
	// bit: worked out when the schema's motions change.
	std::vector<std::pair<godot::String, int>> m_motionKeys;
	size_t m_motionKeysFor = 0;
	const std::vector<std::pair<godot::String, int>>& MotionKeys();
	void RefreshHeldKinds();
	bool Holds( uint32_t netId, uint16_t kind ) const;
	// What a player has, by name, as the HUD and the world's reactions read it alike: "<kind>" (holds
	// one), "carried.<kind>" (has one, put away or not), "using.<kind>" (uses one this tick),
	// "motion.<name>" (that motion of its is on). False: not such a name.
	bool PlayerName( uint32_t netId, const std::string& name, float& value ) const;
	// The local player's motion clock (M296), as its HUD reads it: "ready.<motion>", "cooldown.<motion>",
	// "uses.<motion>", a status ("stunned": 1 while it lasts) and "remaining.<status>" (seconds). 0 for
	// any other player (its clock is the server's). False: not such a name.
	bool ClockName( uint32_t netId, const std::string& name, float& value ) const;
	// "{key:pickup}" -> the binding of the server's action; "{look:pickup.target}" -> what the entity
	// whose NetId the field holds is called (an item's display name, a player's name).
	godot::String ResolveKeysAndLooks( int64_t net_id, const godot::String& format ) const;
	// A player's or a ragdoll's entity, with its sockets (M305.3: out of the tree unless something
	// rides along with it; cinderbox_person.h).
	CbPerson* PersonOf( uint64_t visual ) const;
	// A body's effects (CharacterLook::Effect): its nodes, placed at their bones when it is posed.
	struct EffectPlace
	{
		godot::ObjectID node;
		int bone = -1;
		godot::Transform3D local;
	};
	std::map<uint64_t, std::vector<EffectPlace>> m_effects;
	void PlaceSockets( uint64_t visual );
	// A holder's socket: where it is (null: no such holder or socket), and its node, made for what
	// goes in it (the holder in the tree then).
	const CbPerson::Socket* SocketOf( uint32_t holderNetId, uint8_t socket, CbPerson** holder = nullptr ) const;
	godot::Node3D* SocketNode( uint32_t holderNetId, uint8_t socket );
	// Another player's item put away out of sight: it has no node (M260).
	bool ItemOutOfSight( const present::Visual& v ) const;
	// Another player's item in sight that does nothing but look so: drawn by its meshes, no node
	// (M260, look.h's ItemLook). The looks by kind (null: its scene does more, or it has none).
	bool DrawsWithoutNode( const present::Visual& v );
	std::shared_ptr<const ItemLook> PlainItemLook( const present::Visual& v );
	// An item that does more than look, as the nodes our code builds from its cooked look (M302; null:
	// none cooked, its scene is instantiated).
	godot::Node3D* CookedItemNodes( const present::Visual& v );
	struct NodelessItem;
	void UpdateDrawnItem( uint64_t visual, const present::Visual& v, NodelessItem& item );
	std::map<std::string, std::shared_ptr<const ItemLook>> m_plainItemLooks;
	// Another player's item drawn without a node (M260): its drawing; one that does more than look
	// has a stand-in instead (M303.2: an object out of the tree that its kind's reactions act for, its
	// drawing its own).
	struct NodelessItem
	{
		std::unique_ptr<DrawnItem> plain;
		godot::ObjectID standIn;
		godot::ObjectID director;
		// What it was made for: another holder, socket or kind makes it anew.
		uint32_t holder = 0;
		uint8_t socket = 0;
		uint16_t kind = 0;
		godot::ObjectID holderNode;
		NodelessItem() = default;
		NodelessItem( const NodelessItem& ) = delete;
		NodelessItem& operator=( const NodelessItem& ) = delete;
		~NodelessItem();
		CbDrawnItem* StandIn() const;
		DrawnItem* Drawing() const;
	};
	std::unordered_map<uint64_t, std::unique_ptr<NodelessItem>> m_drawnItems;
	// Its look: one that only looks, or one cooked whole (M303.2); null: it has a node.
	std::shared_ptr<const ItemLook> NodelessLook( const present::Visual& v );
	std::unique_ptr<NodelessItem> MakeNodeless( uint64_t visual, const present::Visual& v );
	// A kind's host (M303.2): a node under the director its rules' nodes are under, whose reactions
	// act for the kind's stand-ins.
	godot::Node* KindHost( const std::string& kind, const ItemLook& look );
	std::map<std::string, godot::ObjectID> m_kindHosts;
	void UpdateItem( uint64_t visual, const present::Visual& v, const present::RenderPose& pose, godot::Node3D* node );
	// A copy lying in the world is its look, its body and its own reactions: what is about a holder
	// (a reaction whose subject is "^^", a prediction) is taken out while nobody
	// has it, and put back from its scene when somebody does.
	void LeanItem( godot::Node3D* node );
	void FullItem( godot::Node3D* node, const present::Visual& v );
	// Puts an item node in a socket as its "Item" (a leaving one steps aside), and tells the holder's
	// animation tracks to look again.
	void PlaceItem( uint32_t holderNetId, godot::Node3D* socket, godot::Node3D* item );
	void ItemsChanged( uint32_t holderNetId );
	present::Models m_pose;		// scratch: the pose being built
	ActionBits m_lastActions = 0;
	std::map<std::string, double> m_localValues; // "ui." names
	std::vector<int64_t> m_cursorWanters;
	std::vector<int64_t> m_typers;
	std::deque<ShownText> m_texts;
	uint64_t m_textsSeen = 0; // of the source's count
	uint64_t m_textSerial = 0;
	void TakeTexts();
	bool m_lastUse = false;
	// Intents not sent yet, the one the input carries now, and when it went out.
	std::vector<std::array<uint8_t, 3>> m_intents;
	uint8_t m_intent[3] = {};
	uint8_t m_intentSeq = 0;
	double m_pointerX = 0.0, m_pointerY = 0.0; // (camera units, not yet sent)
	int m_wheel = 0;
	bool m_intentSeqSet = false;
	double m_intentAt = 0.0;
	uint64_t m_schemaGeneration = 0;
	uint64_t m_namesGeneration = 0;
	int SlotOfNetId( uint32_t netId ) const;
	godot::String ResolveNameFields( int64_t net_id, const godot::String& format ) const;
};

} // namespace cb::gd
