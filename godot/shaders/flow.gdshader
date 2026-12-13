shader_type spatial;
render_mode cull_disabled, depth_draw_opaque, shadows_disabled;

// A picture that runs over a surface and glows: energy, a force field, lava, a portal.
// One of the game's own shaders (docs/looks.md, Shaders): any mod may use it, whatever it gives it.

/** What runs over it. Its alpha is how much of it is seen. */
uniform sampler2D picture : source_color, repeat_enable, filter_linear_mipmap_anisotropic, hint_default_white;
/** Colours the picture. */
uniform vec4 color : source_color = vec4(1.0);
/** How many times the picture fits on the surface, across and up. */
uniform vec2 times = vec2(1.0);
/** How fast it runs: pictures a second, across and up. */
uniform vec2 speed = vec2(0.0, 0.2);
/** How brightly it glows. */
uniform float glow : hint_range(0.0, 16.0) = 1.0;
/** How much its edges glow, seen from the side (a shield's). */
uniform float edge : hint_range(0.0, 8.0) = 0.0;
/** How much of it is seen. */
uniform float opacity : hint_range(0.0, 1.0) = 1.0;

void fragment() {
	vec4 seen = texture(picture, UV * times + speed * TIME) * color;
	float rim = pow(1.0 - abs(dot(normalize(NORMAL), normalize(VIEW))), 3.0) * edge;
	ALBEDO = seen.rgb;
	EMISSION = seen.rgb * glow + color.rgb * rim;
	ALPHA = clamp(seen.a * opacity + rim, 0.0, 1.0);
}
