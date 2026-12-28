// The surface's DrawData (set 0): the object and its material's numbers - 256 bytes (the most a DrawData may be)
layout(set = 0, binding = 0, std140) uniform DrawData
{
	mat4 model;
	vec4 normalRows[3];      // the model's inverse transpose, its 3x3, as rows; [0].w: how much sunlight it lets through (a leaf); [2].w its level of detail (9 an impostor - the lod debug view)
	vec4 baseColor;          // rgb linear, a opacity
	vec4 surface;            // x roughness, y metallic, z specular (F0 = 0.08 * z for a dielectric), w: 1 with a normal map, plus twice the clear coat in hundredths (0 none .. 200 full), plus 512 x its grain (1 asphalt)
	vec4 emission;           // rgb linear, w: alpha cutoff (0 none)
	vec4 uvTransform;        // xy scale, zw offset
	vec4 skin;               // x: its first bone in the frame's palette (skinned: SKINNED); y: its height map's depth (parallax, 0 none)
	vec4 wind;               // a plant's sway - wind.glsl
	vec4 wet;                // x how wet (0 dry .. 1 soaked), y how much of what faces up lies under water, z a puddle's size (m), w a level of detail's crossfade (alphacut.frag)
	vec4 subsurface;         // rgb the colour light takes under the surface (linear), w how far it travels (0 none .. 1 ~5 cm); none, x: the least its albedo is (SetAlbedoFloor), y: how far toward the sun it asks for its shadow (SetShadowLift)
	vec4 shape;              // an instanced set's: its instances grown and faded with distance - instancing.glsl, ShapedInstance
} uDraw;
