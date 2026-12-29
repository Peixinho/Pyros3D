// Pyros3D the renderer - an instanced draw's own data: each instance's matrix (four columns) and tint, from a second
// vertex stream that steps once per instance; the object's matrix (DrawData) places the whole set
// A crown's cards going one at a time with distance (GenericShaderMaterial::SetCardThinning - its wind's w, negative: the
// distance the first go at, y how much the others grow): each shrinks onto its own foot at a distance of its own while
// the rest grow to cover what it did, so that a tree far off is few cards and there is never a moment it changes - and a
// lighter mesh, without the cards already gone where it takes over, is the same tree to the pixel. The mesh says it in
// its texcoord's whole numbers - x: the card's rank (5 bits: it stays while the share kept is over 2^(-rank / 5)), 1 bit
// (32) not to grow (wood), 5 bits (64..) and y's first 5 the way from the vertex's card's foot to it (octahedral), y's
// next 6 (32..) how far, in 1/24 m; the picture is the fractions. Of `d`, the distance of the tree's own foot
float CardsKept(float d, vec4 wind) { return clamp(pow(max(-wind.w / max(d, 0.1), 1e-4), 0.9), 0.03, 1.0); }
// (and the shade they lose with the rest: fewer, larger cards hide less of one another's dark - z, the share lost at the last)
float ThinnedShade(float d, vec4 wind) { return wind.w < 0.0 ? 1.0 - wind.z * (1.0 - CardsKept(d, wind)) : 1.0; }
vec3 ThinnedCard(vec3 p, inout vec2 uv, float d, vec4 wind)
{
	if (wind.w >= 0.0) return p;
	vec2 whole = abs(floor(uv)) + 0.5;     // (a flipped v: its whole part negative)
	uv = fract(uv);
	float rank = floor(mod(whole.x, 32.0)), still = floor(mod(whole.x / 32.0, 2.0));
	vec2 o = vec2(floor(whole.x / 64.0), floor(mod(whole.y, 32.0))) / 15.5 - 1.0;
	float far = floor(whole.y / 32.0) / 24.0;
	if (far <= 0.0) return p;
	vec3 way = vec3(o, 1.0 - abs(o.x) - abs(o.y));
	if (way.z < 0.0) way.xy = (1.0 - abs(way.yx)) * vec2(way.x < 0.0 ? -1.0 : 1.0, way.y < 0.0 ? -1.0 : 1.0);
	float kept = CardsKept(d, wind);
	float whole1 = clamp((1.35 * kept - exp2(-rank / 5.0)) / (0.35 * kept), 0.0, 1.0);
	if (whole1 <= 0.0) return vec3(0.0);     // (all its corners at one point: nothing drawn)
	return p + normalize(way) * far * (whole1 * (still > 0.5 ? 1.0 : pow(kept, -wind.y)) - 1.0);
}
#ifdef INSTANCED
layout(location = 3) in vec4 iModel0;
layout(location = 4) in vec4 iModel1;
layout(location = 5) in vec4 iModel2;
layout(location = 6) in vec4 iModel3;
layout(location = 7) in vec4 iTint;
// (its first column's w - nothing in an affine matrix - is its rank among its set, 0..1: which go first when it thins)
mat4 InstanceMatrix() { return mat4(vec4(iModel0.xyz, 0.0), vec4(iModel1.xyz, 0.0), iModel2, iModel3); }
float InstanceRank() { return iModel0.w; }
// (its second column's w: its level of detail's crossfade, from the GPU culling - instance_cull.comp; 0 whole)
float InstanceLodCode() { return iModel1.w; }
vec4 InstanceTint() { return iTint; }
// An instance as its set says to draw it now (DrawData's shape): x (two halves) how much wider and taller - a thinned
// layer's plants grown to cover what the ones let go covered - and y how much of the set is kept (1 all; 0 shape unset);
// z, w (two halves each: from, to - metres) faded in and out with its own distance from the eye: a far forest's trees
// coming in where the near ones end and going at the horizon. A plant going - its rank past what is kept, or past its
// fade - dissolves on the moving dither (gInstanceFade, for the cut and the prepass: alphacut.frag, depthalpha.frag)
// instead of shrinking or vanishing; gone altogether, it is a point, no triangle drawn
const float kThinBand = 0.08;     // (how much of the set is dissolving at once as it thins)
float gInstanceFade = 1.0;
vec2 ShapeGrow(vec4 shape) { return shape.y > 0.0 ? unpackHalf2x16(floatBitsToUint(shape.x)) : vec2(1.0); }
mat4 ShapedInstance(mat4 instance, vec4 shape, mat4 model, vec3 eye)
{
	vec2 grow = ShapeGrow(shape);
	float fade = 1.0;
	if (shape.y > 0.0 && shape.y < 1.0) fade = clamp((shape.y - InstanceRank()) / kThinBand, 0.0, 1.0);
	vec2 fadeIn = unpackHalf2x16(floatBitsToUint(shape.z)), fadeOut = unpackHalf2x16(floatBitsToUint(shape.w));
	if (fadeIn.y > fadeIn.x || fadeOut.y > fadeOut.x)
	{
		float d = distance((model * instance)[3].xyz, eye);
		if (fadeIn.y > fadeIn.x) fade *= smoothstep(fadeIn.x, fadeIn.y, d);
		if (fadeOut.y > fadeOut.x) fade *= 1.0 - smoothstep(fadeOut.x, fadeOut.y, d);
	}
	gInstanceFade = fade;
	if (fade <= 0.001) grow = vec2(0.0);
	instance[0] *= grow.x; instance[1] *= grow.y; instance[2] *= grow.x;
	return instance;
}
// (grown only - a pass that has no eye to fade by: the shadows)
mat4 GrownInstance(mat4 instance, vec4 shape)
{
	vec2 grow = ShapeGrow(shape);
	instance[0] *= grow.x; instance[1] *= grow.y; instance[2] *= grow.x;
	return instance;
}
#else
mat4 InstanceMatrix() { return mat4(1.0); }
float InstanceRank() { return 0.0; }
float InstanceLodCode() { return 0.0; }
float gInstanceFade = 1.0;
vec4 InstanceTint() { return vec4(1.0); }
mat4 ShapedInstance(mat4 instance, vec4 shape, mat4 model, vec3 eye) { return instance; }
mat4 GrownInstance(mat4 instance, vec4 shape) { return instance; }
#endif
