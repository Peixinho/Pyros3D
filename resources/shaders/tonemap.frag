#version 450
#include "common.glsl"

layout(set = 1, binding = 1) uniform texture2D uScene;
layout(set = 1, binding = 2) uniform sampler uLinearClamp;
layout(set = 1, binding = 3) uniform texture2D uBloom;       // (half resolution, the bloom chain's top)
layout(set = 1, binding = 4) uniform texture2D uExposure;    // (1x1: this frame's exposure - auto, or as set)
layout(set = 1, binding = 5) uniform texture2D uDepth;       // (the prepass's: reversed Z, 0 where nothing was drawn)
layout(set = 1, binding = 6) uniform texture2D uLensBlur;    // (the bloom chain at an eighth: the picture very blurred - the screen's lens)

layout(set = 0, binding = 0, std140) uniform DrawData
{
	vec4 g0;              // the grade: exposure (stops), highlight shoulder, temperature, tint
	vec4 g1;              // contrast, its pivot, saturation, vibrance
	vec4 lift, gamma, gain;            // rgb, and w for all
	vec4 shadowTint, highlightTint;    // rgb, w strength
	vec4 g2;              // vignette, grain, chromatic aberration, 1 when the scene has a grade
	vec4 g3;              // x: the bloom's share of the picture; yzw the background where nothing is drawn (a scene with no sky's, linear)
	vec4 g4;              // x: the bloom's threshold, y its knee - in exposed light; w: the picture sharpened this much (0 off)
	vec4 lens;            // the screen's lens: xy its centre (0..1, y down), z its radius, w its soft edge - shares of the height (z 0 off)
	vec4 lensLook;        // x how blurred outside it (0..1: the picture to the bloom chain's blur), y how dark there, z the chain's sum to one,
	                      // w: nearer than this (m) is kept sharp and as it is - the gun held up to the scope
	vec4 lens2;           // x: the picture outside drawn this much smaller about the lens's centre (a scope zoomed further than its
	                      // least: what is round the glass stays as it was, only the glass's picture zooms)
} uDraw;
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

// A colourist's grade on the finished picture - the old renderer's GradeEffect, as it was: linear light 0..1 in (past
// the tone curve), graded in a perceptual space (gamma 2.2), linear out
float LumaOf(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float HashG(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
vec3 Grade(vec3 c)
{
	c *= exp2(uDraw.g0.x);
	float shoulder = uDraw.g0.y;
	if (shoulder > 0.0)
	{
		// (exposure raised on a picture that already reaches white clipped a sunlit street flat: above this, slowly)
		vec3 over = max(c - shoulder, 0.0);
		c = min(c, vec3(shoulder)) + (1.0 - shoulder) * (1.0 - exp(-over / (1.0 - shoulder)));
	}
	// white balance: warm lifts red and lowers blue, tint trades green
	float temperature = uDraw.g0.z, tint = uDraw.g0.w;
	c *= vec3(1.0 + 0.12 * temperature - 0.04 * tint, 1.0 + 0.08 * tint, 1.0 - 0.12 * temperature - 0.04 * tint);
	vec3 g = pow(max(c, vec3(0.0)), vec3(1.0 / 2.2));
	// lift, gamma, gain
	vec3 lift = uDraw.lift.rgb + uDraw.lift.w, gain = uDraw.gain.rgb * uDraw.gain.w, gam = max(uDraw.gamma.rgb * uDraw.gamma.w, vec3(0.05));
	g = gain * (g + lift * (1.0 - g));
	g = pow(max(g, vec3(0.0)), 1.0 / gam);
	// the S: each side of the pivot bent by the contrast, never leaving 0..1 - film's toe and shoulder
	float contrast = uDraw.g1.x, pivot = clamp(uDraw.g1.y, 0.05, 0.95);
	vec3 x = clamp(g, 0.0, 1.0);
	vec3 lo = pivot * pow(x / pivot, vec3(contrast));
	vec3 hi = 1.0 - (1.0 - pivot) * pow((1.0 - x) / (1.0 - pivot), vec3(contrast));
	g = mix(lo, hi, step(pivot, x)) + max(g - 1.0, vec3(0.0));
	// split toning, by where the pixel sits between black and white
	float l = LumaOf(g);
	float ws = 1.0 - smoothstep(0.0, 0.55, l), wh = smoothstep(0.45, 1.0, l);
	g += (uDraw.shadowTint.rgb - 0.5 * LumaOf(uDraw.shadowTint.rgb)) * uDraw.shadowTint.w * ws;
	g += (uDraw.highlightTint.rgb - 0.5 * LumaOf(uDraw.highlightTint.rgb)) * uDraw.highlightTint.w * wh;
	// saturation, and vibrance: the muted more than the vivid
	l = LumaOf(g);
	float mx = max(g.r, max(g.g, g.b)), mn = min(g.r, min(g.g, g.b));
	float sat = (mx - mn) / max(mx, 1e-4);
	g = mix(vec3(l), g, uDraw.g1.z * (1.0 + uDraw.g1.w * (1.0 - sat)));
	// the vignette, round on the screen whatever its shape
	float aspect = uFrame.viewport.x / max(uFrame.viewport.y, 1.0);
	vec2 v = (vUV - 0.5) * vec2(aspect, 1.0) / max(aspect, 1.0) * 2.0;
	g *= 1.0 - uDraw.g2.x * smoothstep(0.45, 1.35, length(v));
	// grain: new every frame, a touch more in the shadows
	float n = HashG(gl_FragCoord.xy + fract(uFrame.sky.z * 7.31) * 1931.0) - 0.5;
	g += n * uDraw.g2.y * (1.0 - 0.6 * l);
	return pow(max(g, vec3(0.0)), vec3(2.2));
}

// ACES filmic, Stephen Hill's fit of the RRT + ODT (sRGB primaries in, display-referred out)
vec3 RRTAndODTFit(vec3 v)
{
	vec3 a = v * (v + 0.0245786) - 0.000090537;
	vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
	return a / b;
}
vec3 ACESFitted(vec3 c)
{
	const mat3 inM = mat3(0.59719, 0.07600, 0.02840, 0.35458, 0.90834, 0.13383, 0.04823, 0.01566, 0.83777);
	const mat3 outM = mat3(1.60475, -0.10208, -0.00327, -0.53108, 1.10813, -0.07276, -0.07367, -0.00605, 1.07602);
	return clamp(outM * RRTAndODTFit(inM * c), 0.0, 1.0);
}

// Hot air (uFrame.heat): the picture seen through it wavers. Each plume a cone of it from where it leaves to where it has
// gone, widening; a ray passing through it, in front of what is seen there, is bent by its swirls - they lie in the
// world and rise - and what is bent is looked up a little aside. Never from what stands in front of the plume.
float HeatNoise(vec3 p)
{
	vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
	float n = 0.0;
	for (int k = 0; k < 8; k++)
	{
		vec3 o = vec3(float(k & 1), float((k >> 1) & 1), float(k >> 2));
		vec3 w = mix(1.0 - f, f, o);
		// (a whole-number hash: the same whichever cell it is asked from, on every card. By fractions, a corner far from the
		// world's middle came out one value from one cell and another from the next: the picture cut in upright strips)
		uvec3 c = uvec3(ivec3(i + o));
		uint h = c.x * 0x8da6b343u ^ c.y * 0xd8163841u ^ c.z * 0xcb1ab31fu;
		h ^= h >> 15; h *= 0x7feb352du; h ^= h >> 13;
		n += w.x * w.y * w.z * float(h >> 8) * (1.0 / 16777216.0);
	}
	return n - 0.5;
}
vec2 HeatBend(vec2 uv)
{
	if (uFrame.heat[0].w <= 0.0 || Orthographic()) return uv;
	vec3 v = ViewPointAt(vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0), 1.0);
	mat3 back = transpose(mat3(uFrame.view));
	float vl = length(v);
	vec3 ray = back * (v / vl), eye = uFrame.cameraPosition.xyz;
	ivec2 ds = textureSize(sampler2D(uDepth, uLinearClamp), 0);
	float z = texelFetch(sampler2D(uDepth, uLinearClamp), clamp(ivec2(uv * vec2(ds)), ivec2(0), ds - 1), 0).r;
	float far = z > 0.0 ? DepthDistance(z) * vl : 1e6;
	vec2 off = vec2(0.0); float nearest = 1e6;
	for (int i = 0; i < 8; i++)
	{
		vec4 a = uFrame.heat[i * 2], b = uFrame.heat[i * 2 + 1];
		if (a.w <= 0.0) break;
		// (the ray's nearest pass by the plume's middle line)
		vec3 d = b.xyz - a.xyz, w = eye - a.xyz;
		float dd = max(dot(d, d), 1e-6), rd = dot(ray, d), rw = dot(ray, w), dw = dot(d, w);
		float s = clamp((dw - rd * rw) / max(dd - rd * rd, 1e-6), 0.0, 1.0);
		float t = dot(a.xyz + d * s - eye, ray);
		if (t < 0.15 || t > far) continue;
		float wide = a.w * (1.0 + 2.2 * s);
		float r = length(eye + ray * t - (a.xyz + d * s)) / wide;
		if (r >= 1.0) continue;
		float k = b.w * (1.0 - r * r) * (1.0 - r * r) * (1.0 - s) * smoothstep(0.0, 0.06, s + 0.03)
			// (not what is close to the eye: from a car's own seat its swirls were as wide as the windscreen, the view unreadable)
			* smoothstep(1.5, 4.0, t);
		vec3 p = (eye + ray * t) / 0.075 - vec3(0.0, uFrame.sky.z * 11.0, 0.0);
		vec2 n = vec2(HeatNoise(p) + 0.5 * HeatNoise(p * 2.1 + 5.0), HeatNoise(p + 41.7) + 0.5 * HeatNoise(p * 2.1 + 23.0));
		off += n * k * uFrame.projection.xy * (0.030 / max(t, 1.2));
		nearest = min(nearest, t);
	}
	if (off == vec2(0.0)) return uv;
	vec2 to = clamp(uv + off * vec2(0.5, -0.5), vec2(0.001), vec2(0.999));
	float zt = texelFetch(sampler2D(uDepth, uLinearClamp), clamp(ivec2(to * vec2(ds)), ivec2(0), ds - 1), 0).r;
	return zt > 0.0 && DepthDistance(zt) * vl < nearest ? uv : to;
}

void Tonemap()
{
	vec2 at = HeatBend(vUV);
	vec3 hdr = Sane(texture(sampler2D(uScene, uLinearClamp), at).rgb);
	// The picture sharpened (g4.w: how much, 0 off) - what the temporal resolve's filtering took, given back here on the
	// finished picture, which stands still, not in the resolve against a frame that moves with its jitter. By the
	// neighbourhood's own contrast (AMD's CAS): most where it is soft, none where an edge is already hard - no halo
	if (uDraw.g4.w > 0.0 && at == vUV)
	{
		vec2 px = 1.0 / vec2(textureSize(sampler2D(uScene, uLinearClamp), 0));
		vec3 c = hdr / (1.0 + LumaOf(hdr));
		vec3 n[4];
		n[0] = Sane(texture(sampler2D(uScene, uLinearClamp), vUV + vec2(0.0, -px.y)).rgb);
		n[1] = Sane(texture(sampler2D(uScene, uLinearClamp), vUV + vec2(-px.x, 0.0)).rgb);
		n[2] = Sane(texture(sampler2D(uScene, uLinearClamp), vUV + vec2(px.x, 0.0)).rgb);
		n[3] = Sane(texture(sampler2D(uScene, uLinearClamp), vUV + vec2(0.0, px.y)).rgb);
		vec3 sum = vec3(0.0);
		float lc = LumaOf(c), mn = lc, mx = lc;
		for (int i = 0; i < 4; i++) { n[i] /= 1.0 + LumaOf(n[i]); float l = LumaOf(n[i]); mn = min(mn, l); mx = max(mx, l); sum += n[i]; }
		float amount = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
		// (not where the neighbourhood is all but flat: what differs there by a few percent is not detail the resolve
		// softened but noise - a texture's grain, the ambient occlusion's, a dark panel's - and "most where it is soft"
		// gave exactly that the most: each pixel's difference from its neighbours two and a half times over, "tiny white
		// dots in asphalt and walls". From a contrast of 6 %, in full by 20 %)
		amount *= smoothstep(0.06, 0.20, (mx - mn) / max(mx, 1e-3));
		float w = -amount * uDraw.g4.w * 0.2;
		c = max((c + sum * w) / (1.0 + 4.0 * w), vec3(0.0));
		float l = min(LumaOf(c), 0.98);
		hdr = c / (1.0 - l);
	}
	if (uDraw.g2.w > 0.5 && uDraw.g2.z > 0.0)
	{
		// (chromatic aberration: a cheap lens's fringes - red pushed out, blue pulled in, more toward the corners)
		vec2 off = (vUV - 0.5) * uDraw.g2.z * dot(vUV - 0.5, vUV - 0.5) * 4.0;
		hdr.r = texture(sampler2D(uScene, uLinearClamp), vUV + off).r;
		hdr.b = texture(sampler2D(uScene, uLinearClamp), vUV - off).b;
	}
	// The screen's lens: sharp within its circle, outside it the picture very blurred (the bloom chain, an eighth of the
	// size and every level below summed in) and darkened - a scope looked through, the view itself zoomed: one render
	if (uDraw.lens.z > 0.0)
	{
		vec2 size = vec2(textureSize(sampler2D(uScene, uLinearClamp), 0));
		float d = length((vUV - uDraw.lens.xy) * size) / size.y;
		float m = smoothstep(uDraw.lens.z, uDraw.lens.z + uDraw.lens.w, d);
		if (m > 0.0 && uDraw.lensLook.w > 0.0)
		{
			ivec2 ds = textureSize(sampler2D(uDepth, uLinearClamp), 0);
			float z = texelFetch(sampler2D(uDepth, uLinearClamp), clamp(ivec2(vUV * vec2(ds)), ivec2(0), ds - 1), 0).r;
			if (z > 0.0 && DepthDistance(z) < uDraw.lensLook.w) m = 0.0;
		}
		if (m > 0.0)
		{
			vec2 buv = uDraw.lens.xy + (vUV - uDraw.lens.xy) * uDraw.lens2.x;
			vec3 blurred = Sane(texture(sampler2D(uLensBlur, uLinearClamp), buv).rgb * uDraw.lensLook.z);
			hdr = mix(hdr, blurred, m * uDraw.lensLook.x) * (1.0 - uDraw.lensLook.y * m);
		}
	}
	float exposure = texelFetch(sampler2D(uExposure, uLinearClamp), ivec2(0, 0), 0).r;
	// (frame.y negative: no curve, no bloom - the light as it is, exposed and clamped: a bake's picture, a colour map)
	if (uFrame.frame.y < 0.0) { outColor = vec4(clamp(hdr * exposure * -uFrame.frame.y, 0.0, 1.0), 1.0); return; }
	// (a scene with no sky: where nothing was drawn, its background as it was set - a backdrop's colour, not light the
	// scene is exposed for: lifted with a dim room's exposure it turned grey, a teal sea pale)
	// ... but only the background: what is laid in the air over it - particles, smoke, a beam, its glow - is light like
	// the rest and exposed with it (taken whole, a spark or a plume against the backdrop came out several times darker
	// than the same one against a wall)
	vec3 backdrop = vec3(0.0);
	if (uFrame.frame.z < 0.5)
	{
		ivec2 size = textureSize(sampler2D(uDepth, uLinearClamp), 0);
		float depth = texelFetch(sampler2D(uDepth, uLinearClamp), clamp(ivec2(vUV * vec2(size)), ivec2(0), size - 1), 0).r;
		if (depth <= 0.0)
		{
			backdrop = min(uDraw.g3.yzw, hdr);
			hdr -= backdrop;
			if (max(hdr.r, max(hdr.g, hdr.b)) < 1e-5) { vec3 bd = clamp(backdrop, 0.0, 1.0); outColor = vec4(uDraw.g4.z > 0.5 ? pow(bd, vec3(1.0 / 2.2)) : bd, 1.0); return; }     // (nothing over it - encoded too, for the asset effects)
		}
	}
	// The bloom: only what of the spread light is past the scene's threshold, exposed (Bloom's uThreshold, with a soft
	// knee), added. Mixed in whole, every scene was a tenth blurred into itself - a haze over everything, and a speck one
	// frame brighter flashed a halo round it; thresholded after the blur, a single bright pixel is spread too thin to
	// pass, and only real highlights - the sun on water, a lamp - glow
	vec3 bloom = texture(sampler2D(uBloom, uLinearClamp), vUV).rgb;
	if (uDraw.g3.x > 0.0)
	{
		float b = max(bloom.r, max(bloom.g, bloom.b)) * exposure * uFrame.frame.y;
		float t = uDraw.g4.x, k = max(uDraw.g4.y * t, 1e-4);
		float soft = clamp(b - t + k, 0.0, 2.0 * k); soft = soft * soft / (4.0 * k);
		float pass = max(soft, b - t) / max(b, 1e-4);
		hdr += bloom * pass * clamp(uDraw.g3.x * 0.6, 0.0, 0.12);     // (a faint glow round what is really bright - a lamp, the sun on water - not a halo over everything)
	}
	vec3 x = hdr * exposure * uFrame.frame.y;
	vec3 sdr = ACESFitted(x);
	// (an HDR screen: the same picture up to the mid-tones, the highlights let past SDR white toward the headroom - the
	// curve's white raised to it, blended in over the upper half so nothing below shifts)
	float headroom = max(uFrame.weather.w, 1.0);
	if (headroom > 1.001)
	{
		vec3 extended = ACESFitted(x / headroom) * headroom;
		sdr = mix(sdr, max(extended, sdr), smoothstep(0.4, 0.95, sdr));
	}
	if (uDraw.g2.w > 0.5) sdr = Grade(sdr);     // (the scene's grade, on the finished picture)
	// (the background, as it was set, under what was drawn over it)
	sdr += clamp(backdrop, 0.0, 1.0) * (1.0 - clamp(max(sdr.r, max(sdr.g, sdr.b)), 0.0, 1.0));
	// (into the display texture for the scene's asset effects: encoded as a screen shows it - they are written for display
	// values, a grade's contrast about a middle grey of 0.42; given linear ones the lab's atmosphere crushed it dark and red.
	// present.frag decodes it again for the backbuffer)
	if (uDraw.g4.z > 0.5) sdr = pow(clamp(sdr, 0.0, 1.0), vec3(1.0 / 2.2));
	outColor = vec4(sdr, 1.0);     // (the backbuffer is sRGB, or HDR linear floats: the store or the screen encodes it)
}

void main()
{
	Tonemap();
	// (a view drawn to be laid over something else - a SceneView with a transparent background: where nothing was drawn,
	// nothing - alpha 0 - so what shows it shows only what is in it; the inventory's figure, cut out)
	if (uFrame.weather.z > 0.5)
	{
		// (how much of the pixel and its neighbours was drawn: an edge soft as the picture's own, not stair-stepped)
		ivec2 size = textureSize(sampler2D(uDepth, uLinearClamp), 0);
		ivec2 at = ivec2(vUV * vec2(size));
		float covered = 0.0;
		for (int y = -1; y <= 1; y++)
			for (int x = -1; x <= 1; x++)
				covered += texelFetch(sampler2D(uDepth, uLinearClamp), clamp(at + ivec2(x, y), ivec2(0), size - 1), 0).r > 0.0 ? (x == 0 && y == 0 ? 4.0 : 1.0) : 0.0;
		outColor.a = clamp(covered / 12.0, 0.0, 1.0);
	}
}
