shader_type spatial;

// Up to four pictures on one surface, blended by its vertex colours: grass into rock into sand. Red is
// the second picture, green the third, blue the fourth, and where there is none of them, the first.
// One of the game's own shaders (docs/looks.md, Shaders): any mod may use it, whatever it gives it.

/** Where the vertex colour is black. */
uniform sampler2D picture : source_color, repeat_enable, filter_linear_mipmap_anisotropic, hint_default_white;
/** Where it is red. */
uniform sampler2D picture_red : source_color, repeat_enable, filter_linear_mipmap_anisotropic, hint_default_white;
/** Where it is green. */
uniform sampler2D picture_green : source_color, repeat_enable, filter_linear_mipmap_anisotropic, hint_default_white;
/** Where it is blue. */
uniform sampler2D picture_blue : source_color, repeat_enable, filter_linear_mipmap_anisotropic, hint_default_white;
/** How many metres a picture covers. */
uniform float size : hint_range(0.01, 100.0) = 2.0;
/** How sharply one turns into the next. */
uniform float sharpness : hint_range(1.0, 16.0) = 2.0;
uniform float roughness : hint_range(0.0, 1.0) = 0.9;

varying vec3 place;
varying vec3 facing;

void vertex() {
	// (Laid on from above and the sides, by where it is in the world: no UVs needed.)
	place = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	facing = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

vec3 laid_on(sampler2D from, vec3 share) {
	vec3 at = place / size;
	return texture(from, at.zy).rgb * share.x + texture(from, at.xz).rgb * share.y + texture(from, at.xy).rgb * share.z;
}

void fragment() {
	vec3 share = pow(abs(facing), vec3(4.0));
	share /= share.x + share.y + share.z;
	vec4 of = vec4(clamp(1.0 - COLOR.r - COLOR.g - COLOR.b, 0.0, 1.0), COLOR.rgb);
	of = pow(of, vec4(sharpness));
	of /= max(of.x + of.y + of.z + of.w, 0.0001);
	ALBEDO = laid_on(picture, share) * of.x + laid_on(picture_red, share) * of.y + laid_on(picture_green, share) * of.z + laid_on(picture_blue, share) * of.w;
	ROUGHNESS = roughness;
}
