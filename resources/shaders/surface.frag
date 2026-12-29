#version 450
#include "common.glsl"
#include "surface_draw.glsl"
#include "shadows.glsl"
#include "lighting.glsl"

layout(set = 1, binding = 2) uniform texture2D uBaseColorMap;       // sRGB (white when none)
layout(set = 1, binding = 3) uniform texture2D uNormalMap;          // tangent space
layout(set = 1, binding = 4) uniform texture2D uMetalRoughMap;      // g roughness, b metallic (glTF)
layout(set = 1, binding = 5) uniform texture2D uEmissionMap;        // sRGB
layout(set = 1, binding = 6) uniform sampler uMaterialSampler;
#include "skylight.glsl"
#include "atmosphere.glsl"
layout(set = 1, binding = 12) uniform texture2D uSkyView;          // (absolute radiance, every direction - sharp reflections)
layout(set = 1, binding = 13) uniform texture2D uSceneDepth;       // (the opaque scene's depth, 1x: what is behind a surface seen through)
layout(set = 1, binding = 14) uniform sampler uLinearClamp;
layout(set = 1, binding = 16) uniform texture2D uPreviousColor;     // (last frame's picture, linear HDR: what the reflections find)
layout(set = 1, binding = 25) uniform texture2D uMirrorPlane;       // (the planar reflection, the picture's size: rgb what is mirrored, a there - sspr.vert)

// What a glossy surface mirrors of the picture itself: its reflected ray marched across the screen against the depth
// prepass (perspective-correct depth, the hit refined by halving), the colour there from last frame's picture. rgb the
// light, a how sure (0 where the ray left the screen, came back toward the eye, or found nothing - the sky's then).
// NoV: the view's angle to the surface - at grazing (the far sea) the ray skims the surface and finds the surface
// itself, the next wave: its own last picture mirrored at a Fresnel near 1, plus the sun's highlight, every frame -
// a feedback that grows to white along the horizon. There the sky's reflection (what it would find) takes over.
// A still water's mirror (SceneRenderer::SetSkyMirrorLevel, FrameData.temporal.y the plane's height, z on): on a surface
// at that height facing up, what the scene above the plane shows mirrored there - read where this pixel is, moved by the
// surface's own tilt (waves bend what is seen in them); a few texels round, for the points that did not land on it
float gSurfaceMirror = 0.0;     // (the custom surface's own - SurfaceData.reflection, set once it has run)
// (the mirror's texel at uv, or between the two nearest landed above and below where it is a hole - rgb, a its distance;
// a 0 nothing. A hole with nothing below it is past an image's lower edge - the top of what it mirrors: not filled, or
// the image smeared on down the water. One with nothing above is between an image and what it mirrors - the waterline
// a wave hides, the base of a thing: the image taken on up to it. A gap of a texel or two from either side alone: the
// regular holes where an image is larger than its source)
vec4 MirrorTexel(vec2 uv, vec2 texel, out float cover)     // (cover: how much of the tent round it landed, 0..1)
{
	cover = 0.0;
	// (filtered: the landed texels of the 4 x 4 round it, a tent's weights - points landing a texel apart leave a
	// scatter of single holes, and read nearest, or bilinear over them, the image came out in blocks)
	vec2 f = uv / texel - 0.5;
	ivec2 b = ivec2(floor(f)) - 1;
	ivec2 top = textureSize(sampler2D(uMirrorPlane, uLinearClamp), 0) - 1;
	vec4 sum = vec4(0.0); float weight = 0.0, all_ = 0.0;
	for (int y = 0; y < 4; y++)
		for (int x = 0; x < 4; x++)
		{
			ivec2 q = b + ivec2(x, y);
			vec2 d = abs(vec2(q) - f);
			float k = max(0.0, 2.0 - d.x) * max(0.0, 2.0 - d.y);
			vec4 s = texelFetch(sampler2D(uMirrorPlane, uLinearClamp), clamp(q, ivec2(0), top), 0);
			all_ += k;
			if (s.a > 0.0 && k > 0.0) { sum += s * k; weight += k; }
		}
	cover = weight / max(all_, 1e-4);
	if (weight > 1.2) return sum / weight;
	ivec2 c = ivec2(uv / texel);
	vec4 t = texelFetch(sampler2D(uMirrorPlane, uLinearClamp), c, 0);
	if (t.a > 0.0) { cover = max(cover, 0.5); return t; }
	vec4 up = vec4(0.0), down = vec4(0.0);
	float du = 0.0, dd = 0.0;
	for (int k = 1; k <= 16; k++)
	{
		if (up.a <= 0.0) { up = texelFetch(sampler2D(uMirrorPlane, uLinearClamp), c - ivec2(0, k), 0); du = float(k); }
		if (down.a <= 0.0) { down = texelFetch(sampler2D(uMirrorPlane, uLinearClamp), c + ivec2(0, k), 0); dd = float(k); }
	}
	if (up.a > 0.0 && down.a > 0.0) { cover = 1.0; return mix(up, down, du / (du + dd)); }
	if (up.a > 0.0 && du <= 2.0) { cover = 0.5; return up; }
	if (down.a > 0.0) { cover = 1.0; return down; }
	return vec4(0.0);
}
// (the sky a still water mirrors, from the picture itself: where the mirrored ray's way is sky on the screen - no depth
// there - last frame's pixel that way. The sky's own table is coarse, its clouds in blocks; the screen's are sharp)
bool ScreenSky(vec3 p, vec3 n, out vec3 sky)
{
	sky = vec3(0.0);
	vec3 r = reflect(-normalize(uFrame.cameraPosition.xyz - p), n);
	if (r.y <= 0.02 || Orthographic()) return false;
	vec3 q = uFrame.cameraPosition.xyz + r * 20000.0;
	vec4 c = uFrame.viewProjection * vec4(q, 1.0);
	if (c.w <= 0.0) return false;
	vec2 uv = vec2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
	if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return false;
	ivec2 size = textureSize(sampler2D(uSceneDepth, uLinearClamp), 0);
	if (texelFetch(sampler2D(uSceneDepth, uLinearClamp), clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1), 0).r > 0.0) return false;
	vec2 puv = PreviousUV(q);
	if (puv.x < 0.0) return false;
	sky = textureLod(sampler2D(uPreviousColor, uLinearClamp), puv, 0.0).rgb;
	return true;
}
vec4 PlanarReflection(vec3 p, vec3 n, vec4 found)
{
	// (only on what says it mirrors - a water's surface (SurfaceData.reflection), a polished floor (its SSR strength):
	// on everything else near the plane's height - a terrain's tiles, a house's floors - its image painted seams and
	// stains; and each such pixel paid for the filtered read)
	if (uFrame.temporal.z < 0.5 || abs(p.y - uFrame.temporal.y) > 3.0 || n.y < 0.3) return found;
	if (gSurfaceMirror <= 0.0 && uDraw.normalRows[1].w <= 0.0) return found;
	vec2 texel = uFrame.viewport.zw;     // (the mirror is the picture's size)
	// (moved by its waves' slope as far as a fixed reach in the world looks on the screen: a fixed fraction of the screen,
	// the far water's normals - read in blocks of their map's coarse levels - threw each pixel a dozen texels off, in blocks)
	vec2 uv = gl_FragCoord.xy * uFrame.viewport.zw + vec2(n.x, -n.z) * min(0.3 / max(distance(p, uFrame.cameraPosition.xyz), 1.0), 0.03);
	float cover;
	vec4 t = MirrorTexel(uv, texel, cover);
	float sure = 1.0 - smoothstep(2.0, 3.0, abs(p.y - uFrame.temporal.y));
	// (where nothing is mirrored, the sky - from the screen where it can be)
	vec3 sky;
	bool skyOk = ScreenSky(p, n, sky);
	if (t.a <= 0.0)
	{
		if (!skyOk) return found;
		float a = sure + found.a * (1.0 - sure);
		return vec4((sky * sure + found.rgb * found.a * (1.0 - sure)) / max(a, 1e-4), a);
	}
	// (faded out towards the image's edges - the screen's edge of what it could mirror, the top of a mountain off the
	// top of the picture - not cut there: how much of the texels round it a few and several away landed)
	// (each a quad of texels, any of them: one texel read alone fell in the scatter of single holes a mirror has, and the
	// fade flickered in blocks over the whole of it)
	float near = 0.0;
	for (int k = 0; k < 8; k++)
	{
		vec2 o = (k < 4 ? 8.0 : 20.0) * vec2(k % 4 == 0 ? 1.0 : k % 4 == 1 ? -1.0 : 0.0, k % 4 == 2 ? 1.0 : k % 4 == 3 ? -1.0 : 0.0);
		vec4 q = textureGather(sampler2D(uMirrorPlane, uLinearClamp), uv + o * texel, 3);
		near += max(max(q.x, q.y), max(q.z, q.w)) > 0.0 ? 1.0 : 0.0;
	}
	float w = sure * smoothstep(3.0, 7.5, near);
	// (an image's edge over the screen's sky where there is one - as much of it as landed round this pixel: an edge as
	// sharp as the image's own - else faded over what the rays found)
	if (skyOk) { t.rgb = mix(sky, t.rgb, smoothstep(0.25, 0.75, cover)); w = sure; }
	if (w <= 0.0) return found;
	// (laid over what the screen's rays found: they keep what of it this does not cover)
	float a = w + found.a * (1.0 - w);
	return vec4((t.rgb * w + found.rgb * found.a * (1.0 - w)) / a, a);
}
vec4 ScreenReflection(vec3 p, vec3 r, float roughness, float NoV)
{
	// (to a roughness of 0.5, fading from 0.3: the old renderer mirrored to 0.42, and materials were tuned to it - a sea
	// at 0.41 was cut off here at 0.4, and mirrored nothing at all)
	// (only for a surface that says it mirrors - a water: every other one to 0.4, fading from 0.2, as before - its
	// half-rough rays scattered, a floor of 0.45 glittered with dots of the sun a frame each)
	float far_ = gSurfaceMirror > 0.0 ? 0.5 : 0.4;
	if (uShadow.reflections.x < 0.5 || roughness > far_) return vec4(0.0);
	// (ray-traced: what this pixel's ray found - its texture in last frame's picture's place - less sure the rougher)
	if (uShadow.reflections.x > 1.5)
	{
		vec4 found = textureLod(sampler2D(uPreviousColor, uLinearClamp), gl_FragCoord.xy * uFrame.viewport.zw, 0.0);
		return vec4(found.rgb, found.a * (1.0 - smoothstep(0.05, 0.4, roughness)));
	}
	vec3 eye = uFrame.cameraPosition.xyz;
	float reach = uShadow.reflections.y;
	// (a ray coming back toward the eye stops before the near plane)
	vec3 vr = mat3(uFrame.view) * r;
	vec3 vp = (uFrame.view * vec4(p, 1.0)).xyz;
	if (vr.z > 0.0) reach = min(reach, (-uFrame.projection.z * 2.0 - vp.z) / vr.z);
	if (reach <= 0.0) return vec4(0.0);
	// (from a little off the surface: the surface itself is in the depth it is marched against)
	vec3 start = p + r * (0.05 + 0.01 * length(p - eye));
	vec4 c0 = uFrame.viewProjection * vec4(start, 1.0), c1 = uFrame.viewProjection * vec4(p + r * reach, 1.0);
	if (c1.w <= 0.0) return vec4(0.0);
	vec2 s0 = vec2(c0.x / c0.w * 0.5 + 0.5, 0.5 - c0.y / c0.w * 0.5), s1 = vec2(c1.x / c1.w * 0.5 + 0.5, 0.5 - c1.y / c1.w * 0.5);
	// (the ray's distance in front of the eye along the screen line: perspective-correct - 1/distance is linear on the
	// screen - or, orthographic, linear itself)
	float z0 = -(uFrame.view * vec4(start, 1.0)).z, z1 = -(uFrame.view * vec4(p + r * reach, 1.0)).z;
	#define RAY_DEPTH(t) (Orthographic() ? mix(z0, z1, t) : 1.0 / mix(1.0 / z0, 1.0 / z1, t))
	ivec2 size = textureSize(sampler2D(uSceneDepth, uLinearClamp), 0);
	int steps = int(uShadow.reflections.z);
	// (the steps' offset turned each frame, and only a quarter of a step from pixel to pixel: a pixel's own whole offset
	// made the hits a checkerboard the temporal resolve's sharpening turned to a frost along every reflection; one offset
	// for all of them, rings)
	// (... and held still, not turned each frame, now that every crossing is refined to where the ray met the picture: the
	// steps' offset no longer decides where the hit lands, only which thin thing a ray may step over - and turned each
	// frame, a wet road beside a lit car found the lamp one frame and the dark beside it the next: its reflections
	// flickering, the more the lower the frame rate. uFrame.frame.w 15: PYROS_RENDERER_DEBUG=ssrturn, as it was)
	float turn = uFrame.frame.w == 15.0 ? uShadow.reflections.w * 0.61803398875 : 0.0;
	float jitter = fract(0.5 + turn + 0.25 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))));
	float prevT = 0.0, hitT = -1.0, hitOver = 0.0;
	bool prevInFront = true;
	// (the steps over the part of the ray the screen shows, not all its reach: a ray that leaves the screen after a
	// tenth of it - most, from a floor - spent nine in ten of its steps off it, and the ones on it were a metre apart,
	// stepping over a ball half that size)
	vec2 sd = s1 - s0;
	float tEnd = 1.0;
	if (sd.x > 1e-6) tEnd = min(tEnd, (1.0 - s0.x) / sd.x); else if (sd.x < -1e-6) tEnd = min(tEnd, -s0.x / sd.x);
	if (sd.y > 1e-6) tEnd = min(tEnd, (1.0 - s0.y) / sd.y); else if (sd.y < -1e-6) tEnd = min(tEnd, -s0.y / sd.y);
	tEnd = clamp(tEnd, 0.0, 1.0);
	// (and no finer than a pixel's worth a step: a short ray is not marched 48 times over the same few pixels)
	float pixels = length(sd * tEnd * vec2(size));
	if (pixels < 1.0) return vec4(0.0);
	for (int i = 1; i <= 64; i++)
	{
		if (i > steps) break;
		// (steps closer together near the surface, where a near reflection needs them)
		float t = tEnd * pow((float(i) - 1.0 + jitter) / float(steps), 1.3);
		vec2 uv = mix(s0, s1, t);
		if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
		float rayDepth = RAY_DEPTH(t);
		float d = texelFetch(sampler2D(uSceneDepth, uLinearClamp), ivec2(uv * vec2(size)), 0).r;
		float sceneDepth = DepthDistance(d);
		// (a hit where the ray went behind the picture between the last step and this one - not where it passes far
		// behind a thing: a thing has a thickness, here a share of its distance)
		// (thin: a ray that passes behind a thing is not a reflection of it - with a metre's thickness a ball's reflection
		// was a pillar, every ray under it that went behind it taken for one that met it; the steps are close enough now)
		float thickness = (0.12 + rayDepth * 0.025) * (gSurfaceMirror > 0.0 ? 3.0 : 1.0);     // (a mirror's glancing rays pass behind things at a slant: thicker)
		bool behind = rayDepth > sceneDepth + 0.02 + rayDepth * 0.003;     // (the depth's own precision, wider far off)
		// (the crossing looked for wherever the ray went behind the picture, not only where this step landed within a
		// thing's thickness of it: a glancing ray - a wet road's - goes metres deeper each step, steps clean over a fence
		// or a post, and lands far behind it; only the steps that happened to land just behind were hits - the fence
		// mirrored in bands, a step's width each. Refined to the crossing, the ray is at the thing's face there if it met
		// it, and far behind it still if it only passed its outline: the thickness asked there, below)
		if (behind && prevInFront)
		{
			// (the crossing refined: halve between the last step in front and this one)
			float lo = prevT, hi = t;
			for (int j = 0; j < 5; j++)
			{
				float m = (lo + hi) * 0.5;
				vec2 muv = mix(s0, s1, m);
				float md = DepthDistance(texelFetch(sampler2D(uSceneDepth, uLinearClamp), ivec2(muv * vec2(size)), 0).r);
				if (RAY_DEPTH(m) > md) hi = m; else lo = m;
			}
			// (how far behind the picture it ended, of the thickness it may: the nearer the edge of what it may, the less sure)
			float hd = DepthDistance(texelFetch(sampler2D(uSceneDepth, uLinearClamp), ivec2(mix(s0, s1, hi) * vec2(size)), 0).r);
			if (RAY_DEPTH(hi) < hd + thickness)
			{
				hitT = hi;
				hitOver = clamp((RAY_DEPTH(hi) - hd) / thickness, 0.0, 1.0);
				break;
			}
		}
		prevInFront = !behind;
		prevT = t;
	}
	#undef RAY_DEPTH
	if (hitT < 0.0) return vec4(0.0);
	vec2 uv = mix(s0, s1, hitT);
	// How sure: not at the screen's edges, not for rays toward the eye, not on rough surfaces, less far along
	vec2 edge = smoothstep(vec2(0.0), vec2(0.08), uv) * (1.0 - smoothstep(vec2(0.92), vec2(1.0), uv));
	float sure = edge.x * edge.y * (1.0 - smoothstep(far_ - 0.2, far_, roughness)) * (1.0 - smoothstep(0.0, 0.6, vr.z)) * (1.0 - smoothstep(0.75, 1.0, hitT))
		// (a mirror of its own - water, SurfaceData.reflection - kept to the most glancing look: a still sea seen from a
		// boat is nearly all reflection, at a NoV of a hundredth; a floor's glancing reflections are noise, so only it)
		* (gSurfaceMirror > 0.0 ? smoothstep(0.0, 0.008, NoV) : smoothstep(0.01, 0.06, NoV)) * (1.0 - smoothstep(0.35, 1.0, hitOver));
	// (what was there last frame - the picture is last frame's: the hit taken back to where it was in it, or a moving
	// camera's reflections show what was at that place on the screen then - the floor beside a ball, not the ball)
	// (a pixel and a half on along the ray, into what it met: at its edge the picture is the thing and what is behind it
	// blended - the bright floor behind a ball's rim reflected as a frost along every reflection's edge)
	uv = clamp(uv + normalize(sd) * 1.5 / vec2(size), vec2(0.0), vec2(1.0));
	float hd = texelFetch(sampler2D(uSceneDepth, uLinearClamp), ivec2(uv * vec2(size)), 0).r;
	vec3 hv = ViewPointAt(vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0), DepthDistance(max(hd, 1e-7)));
	vec2 puv = PreviousUV(transpose(mat3(uFrame.view)) * (hv - uFrame.view[3].xyz));
	if (puv.x < 0.0) return vec4(0.0);
	return vec4(textureLod(sampler2D(uPreviousColor, uLinearClamp), puv, 0.0).rgb, sure);
}

// How much of a mirror a smooth floor is past what Fresnel gives it: its material's SSR strength (normalRows[1].w - 0 for
// a material that did not ask), less for metal (it mirrors by its Fresnel already) and gone by a roughness of 0.4
float MirrorFloor(float metallic, float roughness)
{
	float strength = uDraw.normalRows[1].w;
	float polish = 1.0 - clamp(roughness / 0.4, 0.0, 1.0);
	// (a surface that says how much it mirrors - water: as much as it says, to a roughness of about a half, as the
	// old renderer mirrored "0.42 and under")
	float own = clamp(gSurfaceMirror, 0.0, 1.0) * (1.0 - metallic) * (1.0 - smoothstep(0.45, 0.7, roughness));
	return max(0.55 * (1.0 - metallic) * strength * strength * polish * polish, own);
}

// The clouds' shadow on the sun's light (their shadow map, over the ground round the camera)
float CloudShadow(vec3 p)
{
	float deck = uShadow.rain.y > 0.0 ? uShadow.rain.y : 1.0;     // (an overcast deck's weight - shadows.glsl)
	if (uShadow.cloudGrid.w <= 0.0) return deck;
	vec2 uv = (p.xz - uShadow.cloudGrid.xy) * uShadow.cloudGrid.z;
	if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return deck;
	return deck * mix(1.0, textureLod(sampler2D(uCloudShadow, uLinearClamp), uv, 0.0).r, uShadow.cloudGrid.w);
}
// The sky toward d: the sky-view table where it is sharp, its spherical harmonics as a rough surface blurs it
vec3 SkyReflection(vec3 d, float roughness)
{
	vec2 uv = SkyViewUV(d, normalize(uFrame.skySun.xyz));
	vec3 sharp = textureLod(sampler2D(uSkyView, uLinearClamp), vec2(uv.x, 1.0 - uv.y), 0.0).rgb;
	vec3 L = mix(sharp, SkyRadiance(d), smoothstep(0.08, 0.55, roughness));
	// (under an overcast deck the sky a wet road mirrors is the deck - grey - not the clear sky above it: a day of rain
	// had a road of pale blue puddles)
	if (uFrame.cloudLight.w > 0.0)
	{
		vec2 up = SkyViewUV(vec3(0.0, 1.0, 0.0), normalize(uFrame.skySun.xyz));
		// (every way, not only up: the wet road's bumps and a slope bend its reflections below the horizon, and there the
		// clear sky's pale blue lay over the asphalt like a film of water - "more when on slope")
		L = mix(L, DeckLight(textureLod(sampler2D(uSkyView, uLinearClamp), vec2(up.x, 1.0 - up.y), 0.0).rgb), uFrame.cloudLight.w);
	}
	return L;
}
layout(set = 1, binding = 11) uniform texture2D uAO;       // (half resolution, GTAO)
layout(set = 1, binding = 19) uniform texture2D uProbeAtlas;     // (the reflection probes' pictures: SceneRenderer's probe atlas)

// The scene's DDGI (SceneRenderer::SetGlobalIllumination): its probes' irradiance (filtered), the moments of the
// distances they see (RG32F, read by texel), their offsets; the grid after the reflection probes in the lights buffer
layout(set = 1, binding = 21) uniform texture2D uDDGIIrradiance;
layout(set = 1, binding = 22) uniform texture2D uDDGIVisibility;
layout(set = 1, binding = 23) uniform texture2D uDDGIProbes;
layout(set = 1, binding = 24) uniform texture2D uDDGIRadiance;     // (its reflections: every probe's tile at each roughness level)

vec2 DDGIOctEncode(vec3 d)
{
	float l1 = abs(d.x) + abs(d.y) + abs(d.z);
	if (l1 < 1e-20) return vec2(0.0);
	vec3 n = d / l1;
	if (n.z < 0.0)
	{
		float ox = n.x;
		n.x = (1.0 - abs(n.y)) * (ox >= 0.0 ? 1.0 : -1.0);
		n.y = (1.0 - abs(ox)) * (n.y >= 0.0 ? 1.0 : -1.0);
	}
	return n.xy;
}
// A probe's tile, toward dir, in its atlas's texels (the tiles res + 2 across: a border round each, for the filtering)
vec2 DDGITexel(float probe, vec3 dir, float res, float perRow)
{
	float tile = res + 2.0;
	vec2 at = vec2(mod(probe, perRow), floor(probe / perRow)) * tile;
	return at + vec2(1.0) + (DDGIOctEncode(dir) * 0.5 + 0.5) * res;
}
vec2 DDGIMoments(vec2 texel)
{
	ivec2 size = textureSize(sampler2D(uDDGIVisibility, uLinearClamp), 0);
	vec2 p = texel - 0.5;
	ivec2 a = ivec2(floor(p)); vec2 f = p - vec2(a);
	ivec2 a1 = clamp(a + ivec2(1), ivec2(0), size - 1); a = clamp(a, ivec2(0), size - 1);
	vec2 t = mix(texelFetch(sampler2D(uDDGIVisibility, uLinearClamp), a, 0).rg, texelFetch(sampler2D(uDDGIVisibility, uLinearClamp), ivec2(a1.x, a.y), 0).rg, f.x);
	vec2 b = mix(texelFetch(sampler2D(uDDGIVisibility, uLinearClamp), ivec2(a.x, a1.y), 0).rg, texelFetch(sampler2D(uDDGIVisibility, uLinearClamp), a1, 0).rg, f.x);
	return mix(t, b, f.y);
}
// The indirect light on a surface facing n here, from the eight probes round it - each weighted by whether it can see
// the point (a Chebyshev test against the moments of what it sees that way: a probe behind a wall does not light this
// side) and by facing it - as the old renderer's SampleDDGI. Irradiance over pi: times the albedo. covered: 0 no DDGI
vec3 DDGIIrradiance(vec3 p, vec3 n, out bool covered)
{
	covered = uLights.count.w > 0u;
	if (!covered) return vec3(0.0);
	Light G = uLights.lights[uLights.count.x + uLights.count.y + uLights.count.z];
	vec3 origin = G.positionRange.xyz, spacing = G.radianceType.xyz, counts = G.directionCosOuter.xyz;
	float perRow = G.positionRange.w, irrRes = G.cosInner.x, visRes = G.cosInner.y;
	bool offsets = G.radianceType.w > 0.5;
	vec2 irrSize = vec2(textureSize(sampler2D(uDDGIIrradiance, uLinearClamp), 0));
	// (looked up off the surface by a quarter of the closest spacing: on it, a probe's distance that way is this surface)
	vec3 wp = p + n * (0.25 * min(spacing.x, min(spacing.y, spacing.z)));
	vec3 g = clamp((wp - origin) / spacing, vec3(0.0), counts - vec3(1.0));
	vec3 baseF = min(floor(g), max(counts - vec3(2.0), vec3(0.0)));
	vec3 frac = g - baseF;
	vec3 sum = vec3(0.0);
	float weightSum = 0.0;
	for (int c = 0; c < 8; c++)
	{
		vec3 o = vec3(float(c & 1), float((c >> 1) & 1), float((c >> 2) & 1));
		vec3 pc = baseF + o;
		if (any(greaterThan(pc, counts - vec3(1.0)))) continue;
		vec3 tri = mix(vec3(1.0) - frac, frac, o);
		float weight = tri.x * tri.y * tri.z;
		if (weight <= 0.0) continue;
		float index = (pc.z * counts.y + pc.y) * counts.x + pc.x;
		vec3 probePos = origin + spacing * pc;
		if (offsets)
		{
			vec4 pd = texelFetch(sampler2D(uDDGIProbes, uLinearClamp), ivec2(int(mod(index, perRow)), int(floor(index / perRow))), 0);
			if (pd.w < 0.5) continue;     // (buried in the geometry: no light of its own)
			probePos += pd.xyz;
		}
		vec3 toProbe = probePos - wp;
		float dist = length(toProbe);
		if (dist > 1e-5) toProbe /= dist;
		float facing = (dot(toProbe, n) + 1.0) * 0.5;
		weight *= facing * facing + 0.2;
		vec2 moments = DDGIMoments(DDGITexel(index, -toProbe, visRes, perRow));
		float variance = max(moments.y - moments.x * moments.x, 0.0);
		if (dist > moments.x)
		{
			float d = dist - moments.x;
			float cheb = variance / (variance + d * d);
			weight *= max(cheb * cheb * cheb, 0.0);
		}
		if (weight <= 1e-6) continue;
		sum += textureLod(sampler2D(uDDGIIrradiance, uLinearClamp), DDGITexel(index, n, irrRes, perRow) / irrSize, 0.0).rgb * weight;
		weightSum += weight;
	}
	return weightSum > 1e-6 ? max(sum / weightSum, vec3(0.0)) : vec3(0.0);
}

// What the probes round here see along r, prefiltered for this roughness (the split sum's first half: times the
// environment BRDF) - the same eight probes, chosen the same way, as the irradiance: a wall that blocked the bounce
// but not the reflection would be far harder to see for a bug. As the old renderer's SampleDDGIRadiance. covered: 0
// none (no DDGI, or one without reflections)
vec3 DDGIReflection(vec3 p, vec3 n, vec3 r, float roughness, out bool covered)
{
	covered = false;
	if (uLights.count.w == 0u) return vec3(0.0);
	uint gi = uLights.count.x + uLights.count.y + uLights.count.z;
	Light G = uLights.lights[gi], R = uLights.lights[gi + 1u];
	float levels = R.positionRange.z;
	if (levels < 0.5) return vec3(0.0);
	covered = true;
	vec3 origin = G.positionRange.xyz, spacing = G.radianceType.xyz, counts = G.directionCosOuter.xyz;
	float perRow = G.positionRange.w, visRes = G.cosInner.y, probeTotal = G.directionCosOuter.w;
	float radRes = R.positionRange.x, radPerRow = R.positionRange.y, minR = R.positionRange.w;
	bool offsets = G.radianceType.w > 0.5;
	vec2 radSize = vec2(textureSize(sampler2D(uDDGIRadiance, uLinearClamp), 0));
	vec3 wp = p + n * (0.25 * min(spacing.x, min(spacing.y, spacing.z)));
	vec3 g = clamp((wp - origin) / spacing, vec3(0.0), counts - vec3(1.0));
	vec3 baseF = min(floor(g), max(counts - vec3(2.0), vec3(0.0)));
	vec3 frac = g - baseF;
	// (the two levels this roughness falls between: linear in roughness, as DDGIVolume::LevelRoughness filters them)
	float t = levels > 1.5 ? (clamp(roughness, minR, 1.0) - minR) / max(1.0 - minR, 1e-4) * (levels - 1.0) : 0.0;
	float lo = min(floor(t), levels - 1.0), hi = min(lo + 1.0, levels - 1.0), lt = clamp(t - lo, 0.0, 1.0);
	vec3 sum = vec3(0.0);
	float weightSum = 0.0;
	for (int c = 0; c < 8; c++)
	{
		vec3 o = vec3(float(c & 1), float((c >> 1) & 1), float((c >> 2) & 1));
		vec3 pc = baseF + o;
		if (any(greaterThan(pc, counts - vec3(1.0)))) continue;
		vec3 tri = mix(vec3(1.0) - frac, frac, o);
		float weight = tri.x * tri.y * tri.z;
		if (weight <= 0.0) continue;
		float index = (pc.z * counts.y + pc.y) * counts.x + pc.x;
		vec3 probePos = origin + spacing * pc;
		if (offsets)
		{
			vec4 pd = texelFetch(sampler2D(uDDGIProbes, uLinearClamp), ivec2(int(mod(index, perRow)), int(floor(index / perRow))), 0);
			if (pd.w < 0.5) continue;
			probePos += pd.xyz;
		}
		vec3 toProbe = probePos - wp;
		float dist = length(toProbe);
		if (dist > 1e-5) toProbe /= dist;
		// (by the normal, not the reflection: a probe behind the surface cannot light it however it is looked at)
		float facing = (dot(toProbe, n) + 1.0) * 0.5;
		weight *= facing * facing + 0.2;
		vec2 moments = DDGIMoments(DDGITexel(index, -toProbe, visRes, perRow));
		float variance = max(moments.y - moments.x * moments.x, 0.0);
		if (dist > moments.x)
		{
			float d = dist - moments.x;
			float cheb = variance / (variance + d * d);
			weight *= max(cheb * cheb * cheb, 0.0);
		}
		if (weight <= 1e-6) continue;
		vec3 a = textureLod(sampler2D(uDDGIRadiance, uLinearClamp), DDGITexel(lo * probeTotal + index, r, radRes, radPerRow) / radSize, 0.0).rgb;
		vec3 b = textureLod(sampler2D(uDDGIRadiance, uLinearClamp), DDGITexel(hi * probeTotal + index, r, radRes, radPerRow) / radSize, 0.0).rgb;
		sum += mix(a, b, lt) * weight;
		weightSum += weight;
	}
	return weightSum > 1e-6 ? max(sum / weightSum, vec3(0.0)) : vec3(0.0);
}

// The ambient light on a surface facing n where there is no sky, irradiance over pi (times the albedo), by its mode:
// the flat colour, a gradient ground - horizon - sky by n.y, or the spherical harmonics' irradiance (Ramamoorthi &
// Hanrahan 2001) - as the old renderer's AmbientAt
// (the sky's light in the shade, raised over the atmosphere's own: the scene has no bounce between surfaces - a field
// in shade lit by the sky alone was near black beside the sunlit, and the exposure that showed it burnt the sunlit grass
// white. What the light from everything round - the trees, the hills, the ground - adds)
const float kSkyFill = 1.8;
vec3 AmbientWithoutSky(vec3 n)
{
	float mode = uFrame.ambientSky.w;
	if (mode > 1.5)
	{
		const float c1 = 0.429043, c2 = 0.511664, c3 = 0.743125, c4 = 0.886227, c5 = 0.247708;
		vec3 e = uFrame.ambientSH[8].rgb * (c1 * (n.x * n.x - n.y * n.y)) + uFrame.ambientSH[6].rgb * (c3 * n.z * n.z)
			+ uFrame.ambientSH[0].rgb * c4 - uFrame.ambientSH[6].rgb * c5
			+ uFrame.ambientSH[4].rgb * (2.0 * c1 * n.x * n.y) + uFrame.ambientSH[7].rgb * (2.0 * c1 * n.x * n.z) + uFrame.ambientSH[5].rgb * (2.0 * c1 * n.y * n.z)
			+ uFrame.ambientSH[3].rgb * (2.0 * c2 * n.x) + uFrame.ambientSH[1].rgb * (2.0 * c2 * n.y) + uFrame.ambientSH[2].rgb * (2.0 * c2 * n.z);
		return max(e / PI, vec3(0.0));
	}
	if (mode > 0.5)
	{
		float y = clamp(n.y, -1.0, 1.0);
		return y >= 0.0 ? mix(uFrame.ambientEquator.rgb, uFrame.ambientSky.rgb, y) : mix(uFrame.ambientEquator.rgb, uFrame.ambientGround.rgb, -y);
	}
	return uFrame.ambient.rgb;
}

// A reflection probe's picture at one roughness level k (its block at origin: 256 wide halving to 32, the levels one
// under the other), toward d - bilinear, round in longitude
vec3 ProbeLevel(vec3 d, int k, ivec2 origin)
{
	int lw = max(256 >> k, 32), lh = lw / 2;
	int oy = 0;
	for (int i = 0; i < 6; i++) { if (i < k) oy += max(256 >> i, 32) / 2; }
	vec2 uv = vec2(0.5 + atan(d.x, -d.z) * 0.15915494, acos(clamp(d.y, -1.0, 1.0)) * 0.31830989);
	vec2 p = uv * vec2(float(lw), float(lh)) - 0.5;
	ivec2 a = ivec2(floor(p)); vec2 f = p - vec2(a);
	int x0 = (a.x % lw + lw) % lw, x1 = (x0 + 1) % lw;
	int y0 = clamp(a.y, 0, lh - 1), y1 = clamp(a.y + 1, 0, lh - 1);
	ivec2 o = origin + ivec2(0, oy);
	vec3 t = mix(texelFetch(sampler2D(uProbeAtlas, uLinearClamp), o + ivec2(x0, y0), 0).rgb, texelFetch(sampler2D(uProbeAtlas, uLinearClamp), o + ivec2(x1, y0), 0).rgb, f.x);
	vec3 b = mix(texelFetch(sampler2D(uProbeAtlas, uLinearClamp), o + ivec2(x0, y1), 0).rgb, texelFetch(sampler2D(uProbeAtlas, uLinearClamp), o + ivec2(x1, y1), 0).rgb, f.x);
	return mix(t, b, f.y);
}
// What a reflection probe this point is inside saw where the reflected ray r leaves its box (box projection: a wall is
// reflected where the wall is), at this roughness; cover how much of the point it has (0 none, fading out over its
// blend at the box's faces). The probes come after the lights and the 2D casters, the smallest box first; the first
// that holds the point is its probe - as the old renderer chose them
// (one that is for what mirrors only - ReflectionProbe::SetMirrorsOnly, directionCosOuter.w 1, carried along with a car:
// taken by lacquer, glass and metal, not by the ground, and in full down to its floor, the road - faded in over its
// blend from there, a car standing on it had a twentieth of it)
vec3 ProbeReflection(vec3 p, vec3 r, float roughness, bool mirrors, out float cover)
{
	cover = 0.0;
	uint first = uLights.count.x + uLights.count.y;
	for (uint i = 0u; i < uLights.count.z; i++)
	{
		Light P = uLights.lights[first + i];
		vec4 bmin = P.positionRange, bmax = P.radianceType;
		bool carried = P.directionCosOuter.w > 0.5;
		if (carried)
		{
			if (!mirrors) continue;
			p.y = max(p.y, bmin.y + 0.05);
		}
		if (any(lessThan(p, bmin.xyz)) || any(greaterThan(p, bmax.xyz))) continue;
		vec3 inside = min(p - bmin.xyz, bmax.xyz - p);
		if (carried) inside.y = bmax.y - p.y;
		float edge = min(min(inside.x, inside.y), inside.z);
		cover = bmin.w > 0.0 ? clamp(edge / bmin.w, 0.0, 1.0) : 1.0;
		vec3 safeR = vec3(abs(r.x) > 1e-5 ? r.x : 1e-5, abs(r.y) > 1e-5 ? r.y : 1e-5, abs(r.z) > 1e-5 ? r.z : 1e-5);
		vec3 tf = max((bmax.xyz - p) / safeR, (bmin.xyz - p) / safeR);
		float t = min(min(tf.x, tf.y), tf.z);
		vec3 d = normalize(p + r * t - P.directionCosOuter.xyz);
		int block = int(bmax.w + 0.5);
		ivec2 origin = ivec2((block % 4) * 256, (block / 4) * 272);
		float lv = clamp(roughness, 0.0, 1.0) * 5.0;
		int k = int(floor(lv));
		return mix(ProbeLevel(d, k, origin), ProbeLevel(d, min(k + 1, 5), origin), lv - float(k));
	}
	return vec3(0.0);
}

// What a surface is, for the light: filled from the material's maps, then by a custom material's own Surface()
// A road's surface made where it is (SetGrain 1): stones, each its own grey, set in darker bitumen - 7 mm ones, 3 cm patches of
// them lighter and darker, and a slow mottle half a metre across. Each size fades out as it passes under a pixel (what a
// pixel covers of the ground, the long way - seen flat, far more than its width), to its mean: never a shimmer, and the
// road's tone the same near and far. Returns the tone (about 1) and the surface's slope in x and z
float GrainHash(vec2 p) { vec3 q = fract(vec3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float GrainNoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
	return mix(mix(GrainHash(i), GrainHash(i + vec2(1.0, 0.0)), f.x), mix(GrainHash(i + vec2(0.0, 1.0)), GrainHash(i + vec2(1.0, 1.0)), f.x), f.y);
}
vec2 GrainStones(vec2 p)     // (x: the stone's own tone 0..1, y: 1 on a stone .. 0 in the bitumen between)
{
	vec2 i = floor(p), f = fract(p);
	float best = 8.0, tone = 0.5;
	for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
	{
		vec2 c = vec2(x, y);
		float h = GrainHash(i + c);
		vec2 o = c + vec2(h, fract(h * 57.31)) - f;
		float d = dot(o, o) * (0.6 + 0.8 * fract(h * 13.7));     // (stones of unlike sizes)
		if (d < best) { best = d; tone = fract(h * 91.7); }
	}
	return vec2(tone, 1.0 - smoothstep(0.08, 0.3, best));
}
vec3 AsphaltGrain(vec3 world, vec3 ng)
{
	vec2 p = world.xz;
	float fw = max(length(dFdx(p)), length(dFdy(p)));
	float fine = 1.0 - smoothstep(0.0025, 0.009, fw), mid = 1.0 - smoothstep(0.012, 0.045, fw), wide = 1.0 - smoothstep(0.2, 0.8, fw);
	float tone = 1.0, height = 0.0;
	if (fine > 0.0)
	{
		vec2 st = GrainStones(p / 0.007);
		tone *= 1.0 + fine * (mix(0.62, 0.8 + 0.75 * st.x * st.x, st.y) - 0.93);
		height += fine * st.y * 0.0012;
	}
	if (mid > 0.0)
	{
		float m = GrainNoise(p / 0.03) * 0.6 + GrainNoise(p / 0.011 + 17.0) * 0.4;
		tone *= 1.0 + mid * (m - 0.5) * 0.3;
		height += mid * m * 0.0025;
	}
	tone *= 1.0 + wide * ((GrainNoise(p / 0.45) * 0.6 + GrainNoise(p / 2.3 + 5.0) * 0.4) - 0.5) * 0.16;
	// (the slope from the height's own change across the pixel: metres of height per metre of ground)
	vec2 dpx = dFdx(p), dpy = dFdy(p);
	float hx = dFdx(height), hy = dFdy(height), det = dpx.x * dpy.y - dpx.y * dpy.x;
	vec2 slope = abs(det) > 1e-12 ? vec2(hx * dpy.y - hy * dpx.y, hy * dpx.x - hx * dpy.x) / det : vec2(0.0);
	return vec3(tone, -clamp(slope, vec2(-1.5), vec2(1.5)));
}

struct SurfaceData
{
	vec3 position, normal, view;   // world: the shading normal (Surface() may change it), toward the eye
	vec2 uv;
	vec3 albedo; float alpha;
	float metallic, roughness;
	vec3 emission; float occlusion;
	float reflection;              // (a custom surface's mirror, 0..1: how much of what it reflects it shows, past Fresnel -
	                               // water, a wet road; the old renderer's Reflection output)
};

layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vTexcoord;
layout(location = 3) in vec4 vTint;
layout(location = 9) in float vFade;          // (an instance dissolving, and its level's crossfade - instancing.glsl:
layout(location = 10) in float vLodCode;      // a custom surface has no cut pass, so its own stage dissolves it)
#ifdef IMPOSTOR
layout(location = 4) in vec3 vImpostorPoint;
layout(location = 5) flat in vec3 vImpostorEye;
layout(location = 6) flat in vec3 vImpostorX;
layout(location = 7) flat in vec3 vImpostorY;
layout(location = 8) flat in vec3 vImpostorZ;
// The baked view (fx, fy) of an N x N grid: its way out from the tree's centre (the editor's bake_octahedral_impostor:
// grid -> -1..1 -> hemi-octahedral, the upper half)
vec3 ImpostorView(vec2 cell, float n)
{
	vec2 e = cell / (n - 1.0) * 2.0 - 1.0;
	// (a full sphere's atlas - uvTransform.w 2: the octahedron, its lower half folded out to the corners. The depth
	// layout's 4 taken off first: tested as w > 1.5, a half sphere's atlas with depth - w 5 - was read as a whole one,
	// every pixel looking up the wrong view - GT3's oaks a sliver each, "all culled")
	if (uDraw.uvTransform.w - (uDraw.uvTransform.w > 3.5 ? 4.0 : 0.0) > 1.5)
	{
		vec3 v = vec3(e.x, 1.0 - abs(e.x) - abs(e.y), e.y);
		if (v.y < 0.0) v.xz = (1.0 - abs(v.zx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.z >= 0.0 ? 1.0 : -1.0);
		return normalize(v);
	}
	float tx = (e.x + e.y) * 0.5, ty = (e.x - e.y) * 0.5;
	return normalize(vec3(tx, 1.0 - abs(tx) - abs(ty), ty));
}
// This fragment as the view `cell` saw it: its albedo (a coverage) and normal (a the crown's own occlusion), read where
// what lies along `ray` (from this point of the quad to the eye, the tree's frame) falls in that view's picture.
// (Not where the point itself falls, dropped straight onto the view: three views each read so showed three different
// leaves at one pixel - the blend a ghosting, the tree swimming as the eye moved. The point is slid along the ray onto the
// view's plane through the centre, and - the depth layout - on along it to the depth that view saw there: the three
// read the same leaf. Kvyverse's "Octahedral Tree Impostors", after Ryan Brucks' virtual frame projection)
void ImpostorRead(vec2 cell, float n, float radius, vec3 ray, bool depthLayout, out vec4 albedo, out vec4 normal)
{
	vec3 d = ImpostorView(cell, n);
	vec3 up0 = abs(d.y) > 0.999 ? vec3(0.0, 0.0, -1.0) : vec3(0.0, 1.0, 0.0);
	vec3 r = normalize(cross(up0, d)), u = cross(d, r);
	float rd = max(dot(ray, d), 0.05);     // (a view seen edge on: held - the slide would run off to infinity)
	vec3 p = vImpostorPoint - ray * (dot(vImpostorPoint, d) / rd);
	vec2 inView = vec2(dot(p, r), dot(p, u)) / radius * 0.5 + 0.5;
	// (the mip level from where the plane put it: the depth's shift jumps at a leaf's edge, and its derivatives there
	// would pick a blurred level - a fringe round every leaf)
	vec2 uv0 = (cell + vec2(inView.x, 1.0 - inView.y)) / n;     // (rows from the top)
	vec2 gx = dFdx(uv0), gy = dFdy(uv0);
	// (each read held half a texel inside its own view: filtered across the edge it took the next view's picture)
	float edge = 0.5 * n / float(textureSize(sampler2D(uBaseColorMap, uMaterialSampler), 0).x);
	if (depthLayout)
	{
		// The depth that view saw there (B: 0.5 its plane, 0 and 1 1.1 radii toward it and away): a surface h above the
		// plane is met by the ray off * h / 2R further on - h / 2R = (0.5 - depth) * 1.1. One step: read at the plane's
		// guess, moved once (the empty texels hold the nearest leaf's depth - the bake - so it goes on past the outline)
		float depth = textureGrad(sampler2D(uNormalMap, uMaterialSampler), (cell + clamp(vec2(inView.x, 1.0 - inView.y), edge, 1.0 - edge)) / n, gx, gy).b;
		inView += vec2(dot(ray, r), dot(ray, u)) / rd * ((0.5 - depth) * 1.1);
	}
	vec2 uv = (cell + clamp(vec2(inView.x, 1.0 - inView.y), edge, 1.0 - edge)) / n;
	albedo = textureGrad(sampler2D(uBaseColorMap, uMaterialSampler), uv, gx, gy);
	normal = textureGrad(sampler2D(uNormalMap, uMaterialSampler), uv, gx, gy);
	if (any(lessThan(inView, vec2(0.0))) || any(greaterThan(inView, vec2(1.0)))) albedo.a = 0.0;
}
// A view's normal, in the tree's frame: the depth layout's octahedral RG (y the pole), or the older atlases' RGB
vec3 ImpostorNormal(vec4 t, bool depthLayout)
{
	if (!depthLayout) return t.xyz * 2.0 - 1.0;
	vec2 o = t.xy * 2.0 - 1.0;
	float y = 1.0 - abs(o.x) - abs(o.y);
	if (y < 0.0) o = (1.0 - abs(o.yx)) * vec2(o.x >= 0.0 ? 1.0 : -1.0, o.y >= 0.0 ? 1.0 : -1.0);
	return vec3(o.x, y, o.y);     // (not normalized: blended first, normalized once)
}
#endif

layout(location = 0) out vec4 outColor;      // linear HDR

#ifdef CUSTOM_SURFACE
#define P3D_STAGE_FRAGMENT 1
// A material's surface (CustomShaderMaterial::SetSurfaceSource), compiled into this at load; what its text may read
#define uTime (uFrame.sky.z)
#define uCameraPosition (uFrame.cameraPosition.xyz)
#define vWorldPos vec4(vWorldPosition, 1.0)
#define vNormalWorld vNormal
#define texture_2D texture
#define uOpacity (uDraw.baseColor.a)
#define uGlobals (uFrame.globals)
// (the old renderer's ambient light, by its names: flat colour, the three-colour gradient, the order-2 SH; and its mode
// - x 0 flat, 1 a gradient, 2 SH - as the old uAmbientParams had it)
#define uAmbientLight (uFrame.ambient)
#define uAmbientSky (uFrame.ambientSky)
#define uAmbientEquator (uFrame.ambientEquator)
#define uAmbientGround (uFrame.ambientGround)
#define uAmbientSH (uFrame.ambientSH)
#define uAmbientParams vec4(uFrame.ambientSky.w, 0.0, 0.0, 0.0)
#define P3D_PI PI
//P3D_SURFACE_DECLARATIONS
//P3D_SURFACE
#endif

// How the point under this pixel moves from one pixel to the next, across and down: world space, on the surface's plane.
// Not the interpolated world position's own differences: a kilometre or two from the world's middle a position is known to
// a tenth or a quarter of a millimetre, and half a metre from the eye a pixel is no more than that - the slope found from
// them was another one every pixel (a cockpit far out on a long circuit: white dots all over its pillars and sunstrip).
// One over the distance (gl_FragCoord.w) goes evenly across the screen over a plane, and is known to a ten-millionth of itself.
void ScreenSteps(vec3 p, out vec3 dp1, out vec3 dp2)
{
	if (Orthographic()) { dp1 = dFdx(p); dp2 = dFdy(p); return; }
	float q = max(gl_FragCoord.w, 1e-9);
	vec3 r = mat3(uFrame.view) * (p - uFrame.cameraPosition.xyz) * q;     // (the pixel's ray, one long along the view)
	vec2 a = vec2(2.0, -2.0) * uFrame.viewport.zw / uFrame.projection.xy;     // (and its step to the next pixel)
	mat3 back = transpose(mat3(uFrame.view));
	dp1 = back * ((vec3(a.x, 0.0, 0.0) - r * (dFdx(q) / q)) / q);
	dp2 = back * ((vec3(0.0, a.y, 0.0) - r * (dFdy(q) / q)) / q);
}
vec3 FaceNormal(vec3 p) { vec3 a, b; ScreenSteps(p, a, b); vec3 n = cross(a, b); return n * inversesqrt(max(dot(n, n), 1e-30)); }

// The tangent frame from the screen-space derivatives of the position and the texcoord (Schüler, "Normal
// Mapping Without Precomputed Tangents") - no tangent attribute needed. t and b are the texcoord's gradients times
// the determinant dot(dp1, dp2perp); his drops its sign, right where the screen's y goes up (OpenGL) - here it goes
// down (Metal, Vulkan, WebGPU) and the determinant is negative: without it the frame is turned over (normal maps lit
// inside out, parallax sunk in). (A texture mirrored on the mesh is in the gradients already.)
mat3 TangentFrame(vec3 n, vec3 p, vec2 uv)
{
	vec3 dp1, dp2; ScreenSteps(p, dp1, dp2);
	vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
	vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
	vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;
	vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;
	float det = dot(dp1, dp2perp);
	float invmax = inversesqrt(max(max(dot(t, t), dot(b, b)), 1e-20)) * (det < 0.0 ? -1.0 : 1.0);
	return mat3(t * invmax, b * invmax, n);
}
vec3 PerturbNormal(vec3 n, vec3 p, vec2 uv, vec3 mapped) { return normalize(TangentFrame(n, p, uv) * mapped); }

// A 2D light's shadow (Occluder2D): the scene's casting segments after the lights; the ray from the point to the light
// crossing two of them is blocked - one crossing is the caster's own edge on the way out (it would shadow itself). As
// the old renderer's: half-open along the segment, so a corner two share counts once
float Shadow2D(vec2 p, vec2 lightPos)
{
	uint n = uLights.count.y;
	if (n == 0u) return 1.0;
	int crossings = 0;
	vec2 r = lightPos - p;
	for (uint i = 0u; i < n; i++)
	{
		vec4 seg = uLights.lights[uLights.count.x + i].positionRange;
		vec2 s = seg.zw - seg.xy, q = seg.xy - p;
		float denom = r.x * s.y - r.y * s.x;
		if (abs(denom) < 1e-6) continue;
		float t = (q.x * s.y - q.y * s.x) / denom, u = (q.x * r.y - q.y * r.x) / denom;
		if (t > 1e-3 && t < 1.0 - 1e-3 && u >= 0.0 && u < 1.0) crossings++;
	}
	return crossings >= 2 ? 0.0 : 1.0;
}

#ifndef CUSTOM_SURFACE
layout(set = 1, binding = 18) uniform texture2D uHeightMap;         // (r: how deep - white the deepest; parallax)
// Parallax occlusion: the view ray marched into the height field in tangent space (the frame as PerturbNormal's), more
// layers the more grazing, the crossing found between the last two by their depths. The texcoord where the ray meets it.
vec2 ParallaxUV(vec3 n, vec3 p, vec2 uv, vec3 toEye, float depth)
{
	vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
	mat3 tbn = TangentFrame(n, p, uv);
	vec3 v = normalize(vec3(dot(toEye, tbn[0]), dot(toEye, tbn[1]), dot(toEye, n)));
	float layers = mix(32.0, 8.0, clamp(v.z, 0.0, 1.0));
	float layer = 1.0 / layers;
	vec2 step = v.xy / max(v.z, 0.1) * depth * layer;
	// (the gradients of the surface's own texcoord: the loop's would not be continuous)
	vec2 cur = uv;
	float d = 0.0;
	float h = textureGrad(sampler2D(uHeightMap, uMaterialSampler), cur, duv1, duv2).r;
	for (int i = 0; i < 32 && d < h; i++)
	{
		cur -= step;
		h = textureGrad(sampler2D(uHeightMap, uMaterialSampler), cur, duv1, duv2).r;
		d += layer;
	}
	vec2 prev = cur + step;
	float after = h - d;
	float before = textureGrad(sampler2D(uHeightMap, uMaterialSampler), prev, duv1, duv2).r - d + layer;
	float w = after / min(after - before, -1e-5);
	return mix(cur, prev, clamp(w, 0.0, 1.0));
}

// Wear (GenericShaderMaterial::SetWearMap): what a surface has been through - dents, scratches, its outer layer worn
// through, marks left on it - kept in a grid over the object in its own frame, every cell four amounts (0..1):
//   r  dented   g  scratched   b  worn through to what is under it   a  marked
// The grid is a float picture (read in the height map's place: a worn surface has no parallax), its horizontal layers
// side by side, x across each, z down; its last row says where it lies and how it looks:
//   texel 0  its least corner (xyz), its cells across x (w)      texel 1  its size (xyz), its layers up y (w)
//   texel 2  what is under (linear rgb), the dents' depth (w, m)   texel 3  a mark's colour (rgb), what is under's roughness (w)
//   texel 4  the way scratches run (xyz, object frame), how far apart (w, m)   texel 5  a scratch's colour (rgb)
// Shading only: the surface keeps its shape - a dent is the way its slope, and its folds, turn the light and its reflections.
float gWearCoat = 1.0;           // (how much of the clear coat is left over this point)
vec3 gWearTilt = vec3(0.0);      // (the dents' slope, world - the coat's normal turned with the surface's)
float WearHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float WearNoise(vec2 p)
{
	vec2 i = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(WearHash(i), WearHash(i + vec2(1.0, 0.0)), f.x), mix(WearHash(i + vec2(0.0, 1.0)), WearHash(i + vec2(1.0, 1.0)), f.x), f.y);
}
// (sharp-crested: folds, creases)
float WearRidge(vec2 p) { return 1.0 - abs(2.0 * WearNoise(p) - 1.0); }
// (c in cells - a cell's middle at .5; each layer read filtered across x and z, the two layers either side mixed)
vec4 WearAt(vec3 c, vec3 N, vec2 size)
{
	c = clamp(c, vec3(0.5), N - 0.5);
	float y = c.y - 0.5, y0 = floor(y), fy = y - y0;
	float y1 = min(y0 + 1.0, N.y - 1.0);
	vec4 a = textureLod(sampler2D(uHeightMap, uLinearClamp), vec2(y0 * N.x + c.x, c.z) / size, 0.0);
	vec4 b = textureLod(sampler2D(uHeightMap, uLinearClamp), vec2(y1 * N.x + c.x, c.z) / size, 0.0);
	return mix(a, b, fy);
}
vec3 WearToWorld(vec3 v) { return vec3(dot(uDraw.normalRows[0].xyz, v), dot(uDraw.normalRows[1].xyz, v), dot(uDraw.normalRows[2].xyz, v)); }
// Glass worn (GenericShaderMaterial::SetWearMap's second argument - a lamp's lens, what is lit behind it): it does not
// dent, it breaks. The wear map's last row, texel 6: how broken the glass is at the object's four corners, 0 whole .. 1
// gone - x front left, y front right, z rear left, w rear right (front: -z, left: -x; texel 7 x: from how far along z
// off the middle; y: up to how high, 0 any - lamps' covers of the same glass as the windows over them). See-through, it falls out in jagged pieces, cracks in what is left; solid - the lamp's inside - it is
// dark and smashed. Either way it no longer shines.
void BreakGlass(inout SurfaceData s)
{
	ivec2 ts = textureSize(sampler2D(uHeightMap, uLinearClamp), 0);
	int H = ts.y - 1;
	if (H < 1 || ts.x < 8) return;
	vec4 g = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(6, H), 0);
	if (max(max(g.x, g.y), max(g.z, g.w)) < 0.01) return;
	vec2 lim = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(7, H), 0).xy;
	float from = lim.x;
	vec3 d = vWorldPosition - uDraw.model[3].xyz;
	vec3 o = d.x * uDraw.normalRows[0].xyz + d.y * uDraw.normalRows[1].xyz + d.z * uDraw.normalRows[2].xyz;
	if (abs(o.z) < from || (lim.y > 0.0 && o.y > lim.y)) return;
	float k = o.z < 0.0 ? (o.x < 0.0 ? g.x : g.y) : (o.x < 0.0 ? g.z : g.w);
	if (k < 0.01) return;
	s.emission = vec3(0.0);
	// (its pieces: cells about 4 cm across, straight-edged - the nearest of a jittered grid's points)
	vec2 q = vec2(o.x + o.z * 0.55, o.y + o.z * 0.35) / 0.04, id = floor(q);
	float a = 9.0, b = 9.0; vec2 best = id;
	for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
	{
		vec2 c = id + vec2(float(x), float(y));
		vec2 p = c + vec2(WearHash(c + 3.7), WearHash(c + 19.1));
		float l = distance(q, p);
		if (l < a) { b = a; a = l; best = c; } else if (l < b) b = l;
	}
	float edge = 1.0 - smoothstep(0.012, 0.045, b - a), gone = step(WearHash(best + 41.3), 0.45 + 0.5 * k);
	if (s.alpha < 0.95)
	{
		if (gone > 0.5) discard;
		s.albedo = mix(s.albedo, vec3(0.34, 0.37, 0.37), edge * 0.7);
		s.alpha = max(s.alpha, 0.10 + 0.28 * edge);
		s.roughness = mix(s.roughness, 0.4, edge);
	}
	else
	{
		s.albedo *= mix(0.30, 0.10, gone);
		s.metallic *= 0.3; s.roughness = max(s.roughness, 0.55);
	}
}
void Wear(inout SurfaceData s, inout vec3 n, vec3 ng)
{
	ivec2 ts = textureSize(sampler2D(uHeightMap, uLinearClamp), 0);
	int H = ts.y - 1;
	if (H < 1 || ts.x < 6) return;
	vec4 h0 = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(0, H), 0);
	vec4 h1 = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(1, H), 0);
	vec4 h2 = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(2, H), 0);
	vec4 h3 = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(3, H), 0);
	vec4 h4 = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(4, H), 0);
	vec4 h5 = texelFetch(sampler2D(uHeightMap, uLinearClamp), ivec2(5, H), 0);
	vec3 N = vec3(floor(h0.w + 0.5), floor(h1.w + 0.5), float(H));
	if (N.x < 1.0 || N.y < 1.0) return;
	vec3 lo = h0.xyz;
	vec3 cell = max(h1.xyz / N, vec3(1e-4));
	// (the point in the object's own frame: the model's inverse - its normal rows are the inverse's transpose)
	vec3 d = vWorldPosition - uDraw.model[3].xyz;
	vec3 o = d.x * uDraw.normalRows[0].xyz + d.y * uDraw.normalRows[1].xyz + d.z * uDraw.normalRows[2].xyz;
	vec3 c = (o - lo) / cell;
	vec4 w = clamp(WearAt(c, N, vec2(ts)), 0.0, 1.0);
	if (w.r + w.g + w.b + w.a < 0.004) return;
	// (a frame in the object along its scratches: u along them, v and t across)
	vec3 sd = dot(h4.xyz, h4.xyz) > 1e-6 ? normalize(h4.xyz) : vec3(0.0, 0.0, 1.0);
	vec3 ax = abs(sd.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
	vec3 sv = normalize(cross(sd, ax)), st = cross(sd, sv);
	float u = dot(o, sd), v = dot(o, ax - sd * dot(ax, sd)) , t = dot(o, cross(sd, ax));
	vec3 coatTilt = vec3(0.0);
	float dent = w.r;
	if (dent > 0.003)
	{
		// (the dent's slope: how fast its depth changes, a cell's half either way - turned into the world, along the surface)
		const float e = 0.5;
		vec3 g = vec3(WearAt(c + vec3(e, 0.0, 0.0), N, vec2(ts)).r - WearAt(c - vec3(e, 0.0, 0.0), N, vec2(ts)).r,
			WearAt(c + vec3(0.0, e, 0.0), N, vec2(ts)).r - WearAt(c - vec3(0.0, e, 0.0), N, vec2(ts)).r,
			WearAt(c + vec3(0.0, 0.0, e), N, vec2(ts)).r - WearAt(c - vec3(0.0, 0.0, e), N, vec2(ts)).r) / (2.0 * e * cell);
		// (and folded: sheet pushed in creases - sharp-crested folds a few cm apart, across the push, the deeper the more)
		vec2 q = vec2(u * 9.0 + v * 3.0, (v + t) * 14.0);
		const float k = 0.04;
		float r0 = WearRidge(q) + 0.5 * WearRidge(q * 2.3 + 7.1);
		float ru = WearRidge(q + vec2(k, 0.0)) + 0.5 * WearRidge((q + vec2(k, 0.0)) * 2.3 + 7.1);
		float rv = WearRidge(q + vec2(0.0, k)) + 0.5 * WearRidge((q + vec2(0.0, k)) * 2.3 + 7.1);
		vec3 fold = (sd * 9.0 * (ru - r0) + (sv + st) * 14.0 * (rv - r0)) / k * 0.012;
		vec3 tilt = WearToWorld(g * h2.w + fold * smoothstep(0.05, 0.5, dent) * (0.4 + dent));
		tilt -= ng * dot(tilt, ng);
		float tl = length(tilt);
		if (tl > 1.2) tilt *= 1.2 / tl;
		n = normalize(n + tilt);
		coatTilt = tilt;
		s.normal = n;
	}
	// (scratched: crisp lines along their way, broken along their run - more of them the more it was scratched; the
	// coat round them dulled a little. Lines finer than a pixel: their share, as a sheen)
	float sp = max(h4.w, 1e-4);
	float lv = (v + t * 0.6) / sp;
	float sc = w.g;
	float lines = WearNoise(vec2(lv, u * 6.0)) * 0.7 + WearNoise(vec2(lv * 2.7 + 13.0, u * 2.5)) * 0.3;
	float scratch = smoothstep(0.0, 0.04, lines - (1.0 - 0.32 * sc)) * step(0.02, sc);
	float fine = clamp(fwidth(lv) - 0.5, 0.0, 1.0);
	scratch = mix(scratch, sc * 0.12, fine);
	s.roughness = mix(s.roughness, max(s.roughness, 0.3), sc * 0.6);
	s.albedo = mix(s.albedo, h5.rgb, scratch);
	s.roughness = mix(s.roughness, 0.55, scratch);
	// (worn through: patches of what is under it with ragged, sharp edges - and round them a lighter rim, the layer's
	// broken edge)
	float wear = w.b * 1.5 - 0.6 * WearNoise(vec2(u, v + t) * 30.0) - 0.25 * WearNoise(vec2(u, v + t) * 90.0) - 0.1;
	float off = smoothstep(0.0, 0.025, wear);
	float rim = smoothstep(-0.06, -0.01, wear) * (1.0 - off) * step(0.02, w.b);
	s.albedo = mix(s.albedo, h5.rgb, rim * 0.8);
	s.albedo = mix(s.albedo, h2.rgb, off);
	s.metallic = mix(s.metallic, 0.0, max(off, rim));
	s.roughness = mix(s.roughness, h3.w, off);
	// (marked: streaks along the scratches' way - rubber, another's paint - crisp-edged, dull)
	float streak = WearNoise(vec2(u * 4.0, (v + t) * 28.0)) + 0.35 * WearNoise(vec2(u * 15.0, (v + t) * 70.0));
	float mk = smoothstep(0.0, 0.05, streak - (1.25 - 0.9 * w.a)) * step(0.02, w.a);
	s.albedo = mix(s.albedo, h3.rgb, mk * 0.95);
	s.roughness = mix(s.roughness, 0.85, mk);
	gWearCoat = clamp(1.0 - 0.25 * sc - 0.6 * scratch - off - rim - 0.8 * mk, 0.0, 1.0);
	gWearTilt = coatTilt;
}
#endif

// The sky's radiance toward a point - just above the horizon where the point is below it, as the air in front of the
// ground is lit like the low sky: what the air between takes on (AerialPerspective, the haze layer)
vec3 SkyTowardPoint(vec3 p)
{
	vec3 toPoint = normalize(p - uFrame.cameraPosition.xyz);
	vec3 skyDir = normalize(vec3(toPoint.x, max(toPoint.y, 0.02), toPoint.z));
	vec2 suv = SkyViewUV(skyDir, normalize(uFrame.skySun.xyz));
	return textureLod(sampler2D(uSkyView, uLinearClamp), vec2(suv.x, 1.0 - suv.y), 0.0).rgb;
}

// A field's blades lit (a material whose normals lean to the sky - SetWind's fourth): matte, thin, millions of them a
// pixel or less wide - and the card shades four pixels for each one such a triangle covers. All a surface may be - its
// maps, puddles, screen rays, probes, a highlight widened to its pixel, forty-eight taps of the sun's shadow - was worked
// out for every one, to be thrown away by a blade that has none of it: with grass on the verges, a third of the frame.
// What is left is what shows: the sun and its shadow, one tap, strewn a hand's width so its edge is a blade's; what comes
// through from behind; the sky from all round; the lamps; the wet; the air between.
// Where a surface asks for the sun's shadow: where it is - or, a crown made of crossed pictures
// (GenericShaderMaterial::SetShadowLift, subsurface.y with nothing under the skin), that far on toward the sun, past its
// own cards: one card's shadow on the next was a straight edge through the crown, and showed what it was made of
float ShadowLift() { return uDraw.subsurface.w == 0.0 ? max(uDraw.subsurface.y, 0.0) : 0.0; }
vec3 ShadowPoint(vec3 p)
{
	float lift = ShadowLift();
	return lift > 0.0 && uFrame.sunDirection.w > 0.0 ? p + normalize(uFrame.sunDirection.xyz) * lift : p;
}
#ifdef GRASS
vec3 GrassLight(vec3 albedo, vec3 n, vec3 emission)
{
	vec3 v = ToEye(vWorldPosition);
	float lean = clamp(uDraw.wind.w, 0.0, 1.0);
	float rainUp = uFrame.weather.x > 0.0 ? uFrame.weather.x * smoothstep(0.2, 0.9, n.y) * RainExposure(vWorldPosition) : 0.0;
	float wet = max(uDraw.wet.x, rainUp * 0.8 + (rainUp > 0.0 ? uFrame.weather.x * 0.15 : 0.0));
	vec3 diffuse = albedo * mix(1.0, mix(0.55, 0.8, lean), min(wet, 1.0));
	vec3 color = vec3(0.0);
	if (uFrame.sunDirection.w > 0.0)
	{
		vec3 l = normalize(uFrame.sunDirection.xyz);
		float turn = InterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
		float lit = uFrame.weather.y > 0.5
			? textureLod(sampler2D(uAO, uMaterialSampler), gl_FragCoord.xy * uFrame.viewport.zw, 0.0).g
			: SunShadowCheap(ShadowPoint(vWorldPosition) + vec3(cos(turn), 0.0, sin(turn)) * (0.06 + 0.2 * ShadowLift()), n);
		lit *= CloudShadow(vWorldPosition);
		float past = uDraw.normalRows[0].w > 0.0 ? max(SunShadowPast(vWorldPosition), ShadowLift() > 0.0 ? 0.6 : 0.0) : 0.0;     // (lifted past its own cards: its own shade told, as beyond the shadows' reach)
		float into = pow(max(dot(-v, l), 0.0), 4.0) * 0.8 * (1.0 - 0.6 * lean), behind = max(dot(-n, l), 0.0) * 0.6;
		color += uFrame.sunRadiance.rgb * lit * (max(dot(n, l), 0.0) * mix(1.0, 0.6, past) + uDraw.normalRows[0].w * (behind + into) * mix(1.0, 0.35, past)) / PI;
	}
	color *= diffuse;
	// (the lamps near - a night's headlights: as every surface has them, with no shine)
	if (uLights.count.x > 0u) color += AllLights(vWorldPosition, n, n, v, diffuse, vec3(0.0), 1.0, 0.0);
	float ao = textureLod(sampler2D(uAO, uMaterialSampler), gl_FragCoord.xy * uFrame.viewport.zw, 0.0).r;
	color *= mix(1.0, ao, clamp(uShadow.rain.z, 0.0, 1.0));
	bool solved;
	vec3 indirect = DDGIIrradiance(vWorldPosition, n, solved);
	vec3 skyIrr = SkyIrradiance(n);
	skyIrr += (kSkyFill - 1.0) * dot(skyIrr, vec3(0.2126, 0.7152, 0.0722)) * vec3(1.05, 1.0, 0.9);
	color += diffuse * (solved ? indirect : uFrame.frame.z > 0.5 ? skyIrr / PI : AmbientWithoutSky(n)) * ao + emission;
	if (uFrame.sky.w > 0.0 || uFrame.haze.x > 0.0)
	{
		vec3 skyL = SkyTowardPoint(vWorldPosition);
		if (uFrame.sky.w > 0.0) color = AerialPerspective(color, uFrame.cameraPosition.xyz, uFrame.sky.x, vWorldPosition, skyL, uFrame.sky.w);
		float kept = exp(-HazeDepth(uFrame.cameraPosition.xyz, vWorldPosition));
		color = color * kept + skyL * (1.0 - kept);
	}
	return color;
}
#endif

#ifdef GRASS
void main()
{
	if (InstanceDissolved(vFade, vLodCode, LodDither(gl_FragCoord.xy))) discard;
	vec3 ng = normalize(vNormal);
	// (its back lit as its face: mirrored through it, as main's below)
	vec3 face = FaceNormal(vWorldPosition);
	if (dot(face, ToEye(vWorldPosition)) < 0.0) face = -face;
	float away = dot(ng, face);
	if (away < 0.0) ng = normalize(ng - 2.0 * away * face);
	vec4 blade = texture(sampler2D(uBaseColorMap, uMaterialSampler), vTexcoord) * uDraw.baseColor * vTint;
	outColor = vec4(GrassLight(blade.rgb, ng, uDraw.emission.rgb), 1.0);
}
#else
void main()
{
	// (cut by the screen's lens - a gun at a scope looked through: not drawn within its glass - subsurface.w -1)
	if (uDraw.subsurface.w < -0.5 && InScreenLens(gl_FragCoord.xy)) discard;
	if (InstanceDissolved(vFade, vLodCode, LodDither(gl_FragCoord.xy))) discard;
	vec3 ng = normalize(vNormal);
	// (where its normal points away from the eye - the back of a two-sided card, a silhouette's edge - mirrored through
	// the face, not turned round: a picture card's normal leans up so that the sun lights it alike from either side, and
	// turned round it faced the ground and the card's back was a dark slab; straight on, mirroring is turning round)
	{
		vec3 face = FaceNormal(vWorldPosition);
		if (dot(face, ToEye(vWorldPosition)) < 0.0) face = -face;
		float away = dot(ng, face);
		if (away < 0.0) ng = normalize(ng - 2.0 * away * face);
	}
	// (the maps read where the view meets the height field, with a height map; by the surface's own gradients)
	vec2 uv = vTexcoord;
	const vec2 gx = dFdx(vTexcoord), gy = dFdy(vTexcoord);
#ifndef CUSTOM_SURFACE
	if (uDraw.skin.y > 0.0) uv = ParallaxUV(ng, vWorldPosition, vTexcoord, ToEye(vWorldPosition), uDraw.skin.y);
#endif
#define MAP(t) textureGrad(sampler2D(t, uMaterialSampler), uv, gx, gy)
	vec4 base = MAP(uBaseColorMap) * uDraw.baseColor * vTint;
	vec3 n = ng;
	if (mod(uDraw.surface.w, 2.0) > 0.5)
	{
		vec3 m = MAP(uNormalMap).xyz * 2.0 - 1.0;
		// (a map in BC5 - two channels, its blue read as 0: z made again from x and y. No normal map points straight in)
		if (m.z < -0.99) m.z = sqrt(max(1.0 - dot(m.xy, m.xy), 0.0));
		n = PerturbNormal(ng, vWorldPosition, vTexcoord, m);
	}
	vec4 mr = MAP(uMetalRoughMap);
#ifdef IMPOSTOR
	float impostorOcclusion = 1.0;
	{
		// The three baked views round the way to the eye (held to the upper half: below, the horizon's), blended by where
		// that way falls among them; each read where this point falls in its picture
		float N = uDraw.uvTransform.z, radius = uDraw.uvTransform.x;
		// (every division and normalize guarded: MoltenVK and Dawn compile with fast math, where a normalize of nothing is
		// not a number - and one such pixel, through the bloom and the exposure, blacked the whole frame)
		// (uvTransform.w: 1 the upper half, 2 the full sphere; + 4 the depth layout - GenericShaderMaterial::SetImpostorDepth)
		bool depthLayout = uDraw.uvTransform.w > 3.5;
		bool sphere = uDraw.uvTransform.w - (depthLayout ? 4.0 : 0.0) > 1.5;
		vec3 w = vec3(vImpostorEye.x, sphere ? vImpostorEye.y : max(vImpostorEye.y, 0.0), vImpostorEye.z);
		float wl = abs(w.x) + abs(w.y) + abs(w.z);
		w = wl > 1e-6 ? w / wl : vec3(0.0, 1.0, 0.0);
		vec2 g;
		if (sphere)
		{
			// (the octahedron: the upper half in the middle, the lower folded out to the corners - seen from below too)
			vec2 o = w.xz;
			if (w.y < 0.0) o = (1.0 - abs(o.yx)) * vec2(o.x >= 0.0 ? 1.0 : -1.0, o.y >= 0.0 ? 1.0 : -1.0);
			g = (o * 0.5 + 0.5) * (N - 1.0);
		}
		else g = (vec2(w.x + w.z, w.x - w.z) * 0.5 + 0.5) * (N - 1.0);
		vec2 c0 = clamp(floor(g), vec2(0.0), vec2(N - 2.0));
		vec2 f = clamp(g - c0, 0.0, 1.0);
		vec2 ca, cb, cc; vec3 wt;
		if (f.x + f.y < 1.0) { ca = c0; cb = c0 + vec2(1.0, 0.0); cc = c0 + vec2(0.0, 1.0); wt = vec3(1.0 - f.x - f.y, f.x, f.y); }
		else { ca = c0 + vec2(1.0); cb = c0 + vec2(1.0, 0.0); cc = c0 + vec2(0.0, 1.0); wt = vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x); }
		// (the ray from this point of the quad to the eye - the eye where the tree's units have it, vImpostorEye)
		vec3 ray = vImpostorEye - vImpostorPoint;
		float rl = dot(ray, ray);
		ray = rl > 1e-12 ? ray * inversesqrt(rl) : vec3(0.0, 1.0, 0.0);
		vec4 a0, n0, a1, n1, a2, n2;
		ImpostorRead(ca, N, radius, ray, depthLayout, a0, n0); ImpostorRead(cb, N, radius, ray, depthLayout, a1, n1); ImpostorRead(cc, N, radius, ray, depthLayout, a2, n2);
		// Each view counted by its weight and by how much of it is there: where one view has a leaf and the next only the
		// space round it, the leaf's colour and normal - not a third of the way to the empty texels' (dark fringes)
		vec3 k = vec3(a0.a, a1.a, a2.a) * wt;
		float cover = k.x + k.y + k.z;
		float kn = 1.0 / max(cover, 1e-4);
		vec3 albedo = (a0.rgb * k.x + a1.rgb * k.y + a2.rgb * k.z) * kn;
		base = vec4(albedo, cover) * uDraw.baseColor * vTint;
		// (its normal baked in the tree's own frame: turned as the tree is)
		vec3 nb = ImpostorNormal(n0, depthLayout) * k.x + ImpostorNormal(n1, depthLayout) * k.y + ImpostorNormal(n2, depthLayout) * k.z;
		vec3 nw = mat3(vImpostorX, vImpostorY, vImpostorZ) * nb;
		float nwl = dot(nw, nw);
		n = nwl > 1e-8 ? nw * inversesqrt(nwl) : vImpostorY;     // (three views' normals cancelling out: up)
		impostorOcclusion = cover > 1e-4 ? (n0.a * k.x + n1.a * k.y + n2.a * k.z) * kn : 1.0;
		// (a level of detail handing over - wet.w, alphacut.frag's dither: an impostor is in no prepass, so here)
		if (uDraw.wet.w != 0.0)
		{
			float dither = LodDither(gl_FragCoord.xy);
			if (uDraw.wet.w > 0.0 ? dither < uDraw.wet.w : dither >= -uDraw.wet.w) discard;
		}
	}
#endif
	SurfaceData s;
	s.position = vWorldPosition; s.normal = n; s.view = ToEye(vWorldPosition); s.uv = uv;
	s.albedo = base.rgb; s.alpha = base.a;
	s.metallic = uDraw.surface.y * mr.b; s.roughness = uDraw.surface.x * mr.g;
	s.emission = uDraw.emission.rgb * MAP(uEmissionMap).rgb;
#undef MAP
	s.occlusion = 1.0;
	s.reflection = 0.0;
#ifdef IMPOSTOR
	s.occlusion = impostorOcclusion;     // (the crown's own, baked: a leaf deep in it darker)
#endif
#ifdef CUSTOM_SURFACE
	Surface(s);
	gSurfaceMirror = s.reflection;
#else
	// (its black lifted: GenericShaderMaterial::SetAlbedoFloor)
	if (uDraw.subsurface.w == 0.0) s.albedo = mix(s.albedo, vec3(1.0), clamp(uDraw.subsurface.x, 0.0, 1.0));
	// A ground's grain (GenericShaderMaterial::SetGrain - 1 asphalt), where it lies in the world: the picture's colour kept
	// as its tone, its stray colours (a road is grey: a picture stretched over metres carries its compression as pink and
	// green patches) mostly taken out
	// (worn: GenericShaderMaterial::SetWearMap, surface.w past 2048)
	if (uDraw.surface.w >= 4096.0) BreakGlass(s); else if (uDraw.surface.w >= 2048.0) Wear(s, n, ng);
	if (mod(uDraw.surface.w, 2048.0) >= 512.0)
	{
		vec3 g = AsphaltGrain(vWorldPosition, ng);     // (x its tone about 1, yz its slope)
		float l = dot(s.albedo, vec3(0.2126, 0.7152, 0.0722));
		float mx = max(s.albedo.r, max(s.albedo.g, s.albedo.b)), mn = min(s.albedo.r, min(s.albedo.g, s.albedo.b));
		float painted = smoothstep(0.2, 0.45, (mx - mn) / max(mx, 1e-4));     // (a painted road - a red pit lane - keeps its colour)
		s.albedo = mix(vec3(l), s.albedo, mix(0.3, 1.0, painted)) * g.x;
		s.roughness = clamp(s.roughness * (1.0 + 0.25 * (1.0 - g.x)), 0.0, 1.0);
		n = normalize(n + vec3(g.y, 0.0, g.z) * smoothstep(0.5, 0.9, ng.y));
		s.normal = n;
	}
	// Wet (GenericShaderMaterial::SetWetness): a soaked surface is darker - water fills its pores, so less light comes
	// back out of it - and glossier, a film over it. Its puddles: of what faces up, a share lies under still water -
	// fixed in the world, not on the texture - a mirror there, its bumps gone, and the ground under it darker still.
	// (and the rain - RenderGlobals::Rain: what is out in it, facing up, soaked and puddled in proportion; what faces
	// sideways only damp - a lit, lacquered material - the paint of a car, say, metal - gets the film, not the darkening)
	float rainUp = uFrame.weather.x > 0.0 ? uFrame.weather.x * smoothstep(0.2, 0.9, ng.y) * RainExposure(vWorldPosition) : 0.0;
	vec4 wetness = vec4(max(uDraw.wet.x, rainUp * 0.8 + (rainUp > 0.0 ? uFrame.weather.x * 0.15 : 0.0)), max(uDraw.wet.y, rainUp > 0.4 ? (rainUp - 0.4) * 0.6 : 0.0), uDraw.wet.y > 0.0 ? uDraw.wet.z : 3.0, 0.0);
	if (uDraw.skin.z > 0.5) wetness = vec4(0.0);     // (the unlit and the 2D: not out in any weather)
	// (a field's blades - wind.w, their normals leaned to the sky: damp, darker, never a film or a puddle. Each blade
	// glossed as the ground mirrored the grey sky at a glance, frosted blue-white, and its screen rays, missing, smeared
	// the last frame's sky over every hillside in the rain)
	float bladeLean = clamp(uDraw.wind.w, 0.0, 1.0);
	if (bladeLean > 0.0) wetness.y = 0.0;
	float wetFilm = 0.0;     // (how much of the surface is under a film of water: its own reflection, below)
	if (wetness.x > 0.0 || wetness.y > 0.0)
	{
		float wet = wetness.x;
		if (wetness.y > 0.0)
		{
			vec2 q = vWorldPosition.xz / wetness.z;
			vec2 i = floor(q), f = fract(q);
			f = f * f * (3.0 - 2.0 * f);
			float h00 = fract(sin(dot(i, vec2(127.1, 311.7))) * 43758.5453), h10 = fract(sin(dot(i + vec2(1.0, 0.0), vec2(127.1, 311.7))) * 43758.5453);
			float h01 = fract(sin(dot(i + vec2(0.0, 1.0), vec2(127.1, 311.7))) * 43758.5453), h11 = fract(sin(dot(i + vec2(1.0, 1.0), vec2(127.1, 311.7))) * 43758.5453);
			float field = mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y);
			float up = smoothstep(0.85, 0.97, ng.y);
			float puddle = smoothstep(1.0 - wetness.y, 1.0 - wetness.y + 0.08, field) * up;
			s.normal = normalize(mix(s.normal, ng, puddle));
			s.albedo *= 1.0 - 0.25 * puddle;
			s.roughness = mix(s.roughness, 0.02, puddle);
			wet = max(wet, puddle);
		}
		s.albedo *= mix(1.0, mix(0.55, 0.8, bladeLean), wet * (1.0 - s.metallic));
		// (the film uneven over the ground: glassy where the water stands a little deeper, duller where the surface's grain
		// shows through it - patches a metre or so across. One smoothness all over, a wet road was a sheet of glass)
		float film = 0.07 + 0.2 * smoothstep(0.25, 0.8, GrainNoise(vWorldPosition.xz / 0.9) * 0.65 + GrainNoise(vWorldPosition.xz / 0.21 + 3.0) * 0.35) * smoothstep(0.5, 0.9, ng.y);
		s.roughness = mix(s.roughness, min(s.roughness, film), wet * (1.0 - bladeLean));
		wetFilm = wet * (1.0 - bladeLean);
		// (the film lies over the ground's grain - water fills between a road's stones: what it mirrors, it mirrors off
		// its own level face. Off each stone's own tilt, a tail lamp's reflection was a scatter of red points)
		n = normalize(mix(n, ng, 0.85 * wetFilm * smoothstep(0.5, 0.9, ng.y)));
		s.normal = n;
	}
#endif
#ifndef NOCUT
	if (uDraw.emission.w > 0.0 && s.alpha < uDraw.emission.w) discard;
#endif     // (NOCUT: an alpha-cut surface's light, at the depth its cut laid down - alphacut.frag)
#ifndef CUSTOM_SURFACE
	// A generic material's own light, as its flags say (skin.z): 1 none - the picture as it is (no Diffuse, PBR or cel
	// shading); 2 2D (Lighting2D) - the lights by distance alone, no angle, a sprite lit by the lights near it. skin.w 1:
	// additive - its colour by its own cover (the pipeline adds it as it is)
	if (uDraw.skin.z > 0.5)
	{
		vec3 c2 = s.albedo;
		if (uDraw.skin.z > 1.5)
		{
			vec3 light = uFrame.sunDirection.w > 0.0 ? uFrame.sunRadiance.rgb : vec3(0.0);
			for (uint i = 0u; i < uLights.count.x; i++)
			{
				Light L = uLights.lights[i];
				if (L.radianceType.w > 1.5) { light += L.radianceType.rgb; continue; }     // (a second sun: as the first)
				float d = length(L.positionRange.xyz - vWorldPosition);
				if (d < L.positionRange.w) light += L.radianceType.rgb * DistanceFalloff(d, L.positionRange.w) * Shadow2D(vWorldPosition.xy, L.positionRange.xy);
			}
			c2 = s.albedo * (uFrame.ambient.rgb + light / PI);
		}
		c2 += s.emission;
		// (in the haze as every other surface - an unlit sign, a glowing lamp far off: kept clear of it, they stood out of the
		// veiled distance round them. An added glow only dimmed by it; a multiplied one gone toward white)
		float keep = 1.0;
		if (uFrame.haze.x > 0.0 && uFrame.frame.w == 0.0)
		{
			keep = exp(-HazeDepth(uFrame.cameraPosition.xyz, vWorldPosition));
			if (uDraw.skin.w < 0.5) c2 = c2 * keep + SkyTowardPoint(vWorldPosition) * (1.0 - keep);
			else if (uDraw.skin.w < 1.5) c2 *= keep;
		}
		// (skin.w 2: multiplied - what is under it times this, by its cover: white where it is not)
		if (uDraw.skin.w > 1.5) { outColor = vec4(mix(vec3(1.0), c2, s.alpha * keep), 1.0); return; }
		outColor = vec4(uDraw.skin.w > 0.5 ? c2 * s.alpha : c2, s.alpha);
		return;
	}
#endif

	n = normalize(s.normal);
	vec3 v = s.view;
	float roughness = clamp(s.roughness, 0.045, 1.0);
	// Specular anti-aliasing (Kaplanyan & Hoffman 2016, as Filament has it): where the normal turns more within a pixel
	// than the highlight is wide - a normal map's fine grain, a tight curve, seen small - the highlight widened to what
	// the pixel covers. A glossy grain caught a lamp in single pixels, a new one each frame: the cockpit near a track's
	// lights glittered, TAA only blurring it, FXAA or none showing it ("depending on the AA, better or worse, but always
	// there")
	{
		vec3 dndx = dFdx(n), dndy = dFdy(n);
		float variance = 0.25 * (dot(dndx, dndx) + dot(dndy, dndy));
		float kernelA2 = min(2.0 * variance, 0.18);
		float a0 = roughness * roughness;
		roughness = sqrt(sqrt(clamp(a0 * a0 + kernelA2, 0.0, 1.0)));
	}
	float metallic = clamp(s.metallic, 0.0, 1.0);
	float a = roughness * roughness;
	vec3 f0 = mix(vec3(0.08 * uDraw.surface.z), s.albedo, metallic);
#ifndef CUSTOM_SURFACE
	// (under water the surface reflects as water does - 2 % head on - however dull the ground under it: a road's own
	// specular, a quarter of the usual, left its wet film at half of water's)
	f0 = max(f0, vec3(0.02 * wetFilm));
#endif
	// (a field's blades, their normals leaned to the sky - wind.w: lit as the ground is, they reflected the low sun as the
	// ground would, a wet road's sheen over every tuft looking toward it - a pale flat glare, no blade to be seen. A
	// blade's own surface is matte: its shine goes with its lean)
	f0 *= 1.0 - 0.9 * clamp(uDraw.wind.w, 0.0, 1.0);
	// (a leaf, a needle - thin, lit through - duller than 1.25 % head on: as dull edge on, in proportion. A full mirror
	// there whatever its material said, a wood against the sun had pale branches all over its shade. Not a field's blades)
#ifndef GRASS
	if (uDraw.normalRows[0].w > 0.0) gEdgeMirror = clamp(dot(f0, vec3(80.0 / 3.0)), 0.0, 1.0);
#endif
	vec3 diffuseColor = s.albedo * (1.0 - metallic);

	// (the shadow by the geometric normal: a normal map's bumps would only move the offset about)
	// (ray-traced: the share of the sun the rays found, beside the AO - uAO's green; else the cascades)
	// (turned from the sun: none of it on the surface whatever stands between - not asked. A lacquer, on its own normal,
	// and what glows under its skin still do)
	bool sunlit = dot(n, uFrame.sunDirection.xyz) > 0.0 || mod(uDraw.surface.w, 512.0) >= 2.0 || uDraw.subsurface.w > 0.0;
	float sunShadow = uFrame.frame.w == 4.0 ? 1.0 : !sunlit ? 0.0 : uFrame.weather.y > 0.5
		? textureLod(sampler2D(uAO, uMaterialSampler), gl_FragCoord.xy * uFrame.viewport.zw, 0.0).g
		: SunShadow(ShadowPoint(vWorldPosition), ng, gl_FragCoord.xy);
	if (sunlit) sunShadow *= CloudShadow(vWorldPosition);
	// A crown past the reach of the sun's shadows (a thin, lit-through material - SetLightThrough: leaves): within it
	// half its leaves stand in the others' shade; beyond it every one was in full sun, and lit through from behind as
	// well - a far wood pale and yellow under a low sun, that turned green and deep as the car came within the shadows'
	// 400 m ("when we get closer, trees get shaded"). Out there a crown keeps its own average shade: 0.6 of the sun on
	// it, 0.35 of what comes through it.
	float pastShadows = uDraw.normalRows[0].w > 0.0 ? max(SunShadowPast(vWorldPosition), ShadowLift() > 0.0 ? 0.6 : 0.0) : 0.0;     // (or lifted past its own cards - ShadowLift)
	sunShadow *= mix(1.0, 0.6, pastShadows);
	vec3 color = AllLights(vWorldPosition, n, ng, v, diffuseColor, f0, a, sunShadow);
	// A clear coat (GenericShaderMaterial::SetClearcoat - a car's lacquer): a second layer over all of that, smooth
	// whatever is under it - its own sharp highlight of the sun, and below, its own sharp reflection of what is round it;
	// what it reflects does not reach the paint. On the surface's own shape, not its normal map (the lacquer fills the grain)
	float coat = floor(mod(uDraw.surface.w, 512.0) * 0.5) / 100.0;
	float coatRoughness = 0.07, coatFresnel = 0.0;
	vec3 coatNormal = normalize(ng);
#ifndef CUSTOM_SURFACE
	coat *= gWearCoat;
	coatNormal = normalize(coatNormal + gWearTilt);     // (a dent: the coat over it as bent as the surface)
#endif
	// (a face seen from behind - a two-sided panel, a grille's inside: its normal turned to the eye. Left as it was, the
	// coat took it for a surface seen edge on, where a lacquer mirrors everything - the grille's mouth a white plate)
	if (dot(coatNormal, v) < 0.0) coatNormal = -coatNormal;
	if (coat > 0.0)
	{
		// (the same widening as the surface's: a tight curve seen small)
		vec3 dndx = dFdx(coatNormal), dndy = dFdy(coatNormal);
		float ca0 = coatRoughness * coatRoughness;
		coatRoughness = sqrt(sqrt(clamp(ca0 * ca0 + min(0.5 * (dot(dndx, dndx) + dot(dndy, dndy)), 0.18), 0.0, 1.0)));
		// Rain on the lacquer: it does not wet it, it stands on it in beads - each a small lens, its own bright point of
		// the sky. Fixed to the thing (in its own space: the model's inverse, the normal's rows turned about), a bead in
		// about every second 22 mm cell where the surface passes it; more the harder it rains and the more the face looks up,
		// gone as a cell passes under a pixel. A wet car's paint was the dry car's, only shinier
		if (uFrame.weather.x > 0.0 && uFrame.frame.w != 14.0)     // (14: PYROS_RENDERER_DEBUG=nobeads)
		{
			vec3 dw = vWorldPosition - uDraw.model[3].xyz;
			vec3 op = uDraw.normalRows[0].xyz * dw.x + uDraw.normalRows[1].xyz * dw.y + uDraw.normalRows[2].xyz * dw.z;
			const float cell = 0.022;
			float seen = 1.0 - smoothstep(cell * 0.2, cell * 0.6, max(length(dFdx(op)), length(dFdy(op))));
			float amount = seen * clamp(uFrame.weather.x * 1.6, 0.0, 1.0) * smoothstep(-0.3, 0.4, coatNormal.y);
			if (amount > 0.0)
			{
				// (laid out on the panel's own plane - the two of the thing's axes its face lies along most: in cells of all
				// three, a bead was only where the face happened to pass a cell's point - one in thirty)
				vec3 no = abs(transpose(mat3(uDraw.model)) * coatNormal);
				vec2 q = (no.x > no.y && no.x > no.z ? op.yz : no.y > no.z ? op.xz : op.xy) / cell;
				vec2 qi = floor(q);
				vec3 h = fract(sin(vec3(dot(qi, vec2(127.1, 311.7)), dot(qi, vec2(269.5, 183.3)), dot(qi, vec2(113.5, 271.9)))) * 43758.5453);
				vec2 off = q - qi - (0.3 + 0.4 * h.xy);
				float radius = 0.12 + 0.18 * fract(h.x * 7.3 + h.y * 3.1);
				float inside = 1.0 - length(off) / radius;
				if (inside > 0.0 && h.z < 0.3 + 0.5 * clamp(uFrame.weather.x, 0.0, 1.0))
				{
					// (a dome: flat on top, steep at its rim - the normal leaned outward from its middle; and seen by itself
					// under a sky with nothing in it to mirror - an overcast's even grey, where a leaned normal reflects what a
					// level one does: darker round its rim, where the light is bent away, a point of the sky's light in it)
					vec3 o3 = no.x > no.y && no.x > no.z ? vec3(0.0, off) : no.y > no.z ? vec3(off.x, 0.0, off.y) : vec3(off, 0.0);
					vec3 lean = mat3(uDraw.model) * (o3 / radius);
					lean -= coatNormal * dot(lean, coatNormal);
					coatNormal = normalize(coatNormal + lean * 1.1 * amount * smoothstep(0.0, 0.25, inside));
					float rim = smoothstep(0.0, 0.2, inside) * (1.0 - smoothstep(0.25, 0.7, inside));
					float glint = smoothstep(0.55, 0.85, 1.0 - length(off / radius - vec2(-0.25, 0.3)));
					color *= 1.0 - 0.45 * rim * amount;
					color += vec3(dot(color, vec3(0.3333))) * 1.3 * glint * amount;
				}
			}
		}
		float cNoV = max(dot(coatNormal, v), 1e-4);
		coatFresnel = coat * (0.04 + 0.96 * pow(1.0 - cNoV, 5.0));
		color *= 1.0 - coatFresnel;
		if (uFrame.sunDirection.w > 0.0 && sunShadow > 0.0)
		{
			vec3 l = normalize(uFrame.sunDirection.xyz);
			float cNoL = clamp(dot(coatNormal, l), 0.0, 1.0);
			if (cNoL > 0.0)
			{
				vec3 h = normalize(v + l);
				float ca = coatRoughness * coatRoughness;
				float Fc = 0.04 + 0.96 * pow(1.0 - clamp(dot(v, h), 0.0, 1.0), 5.0);
				color += coat * D_GGX(clamp(dot(coatNormal, h), 0.0, 1.0), ca) * V_SmithGGXCorrelated(cNoV, cNoL, ca) * Fc * uFrame.sunRadiance.rgb * sunShadow * cNoL;
			}
		}
	}
	// Sunlight through a thin surface (GenericShaderMaterial::SetLightThrough - a leaf, a blade of grass): from behind it,
	// shadowed by what is between it and the sun - its shadow looked up from the sun's side, so the leaf does not shadow
	// its own back - brightest looking into the sun. The side of a crown turned from the sun is green, not black.
	// (a generic material's: a custom surface has none - and a second shadow lookup inlined into a large surface was
	// more than Apple's shader compiler service survives: XPC_ERROR_CONNECTION_INTERRUPTED on Erangel's sea)
#ifndef CUSTOM_SURFACE
	if (uDraw.normalRows[0].w > 0.0 && uFrame.sunDirection.w > 0.0)
	{
		vec3 l = normalize(uFrame.sunDirection.xyz);
		float behind = max(dot(-n, l), 0.0);
		float into = pow(max(dot(-v, l), 0.0), 4.0);
		float through = (uFrame.frame.w == 4.0 ? 1.0 : SunShadowCheap(ShadowPoint(vWorldPosition), -ng)) * CloudShadow(vWorldPosition) * mix(1.0, 0.35, pastShadows);
		// (looking into the sun, the glow through a leaned blade kept to its own texture's strength: at full it lit every
		// tuft of a field alike, flat - a blade's own back still glows in full)
		float lean = clamp(uDraw.wind.w, 0.0, 1.0);
		color += diffuseColor * uFrame.sunRadiance.rgb * through * uDraw.normalRows[0].w * (behind * 0.6 + into * 0.8 * (1.0 - 0.6 * lean)) / PI;
	}
	// Light under the skin (GenericShaderMaterial::SetSubsurface - skin, wax, a leaf, marble): it enters, travels, comes
	// out nearby tinted by what it went through - the lit side's edge wider and warm, the far side of something thin
	// glowing, a shadow from close by partly seen through. Wrapped diffuse past the terminator, tinted, and a little of
	// the sun through from behind, shadowed from its side.
	if (uDraw.subsurface.w > 0.0 && uFrame.sunDirection.w > 0.0)
	{
		vec3 l = normalize(uFrame.sunDirection.xyz);
		float w = uDraw.subsurface.w;
		float NoL = dot(n, l);
		float past = max(max((NoL + w) / ((1.0 + w) * (1.0 + w)), 0.0) - max(NoL, 0.0), 0.0);     // (what wraps past the terminator)
		float back = pow(max(dot(-v, l), 0.0), 3.0) * max(-NoL, 0.0) * w;
		float lit = mix(sunShadow, 1.0, 0.35 * w);     // (a shadow from close by partly seen through)
		color += diffuseColor * uDraw.subsurface.rgb * uFrame.sunRadiance.rgb * (past * lit + back * 0.5) / PI;
	}
#endif
	// What of the light from all round reaches here (GTAO), and its share for the specular (Lagarde & de Rousiers)
	float ao = (uFrame.frame.w == 2.0 ? 1.0 : textureLod(sampler2D(uAO, uMaterialSampler), gl_FragCoord.xy * uFrame.viewport.zw, 0.0).r) * s.occlusion;
	float NoV = max(dot(n, v), 1e-4);
	float specAO = clamp(pow(NoV + ao, exp2(-16.0 * roughness - 1.0)) - 1.0 + ao, 0.0, 1.0);
	// (and a share of it on the direct light - uShadow.rain.z, the scene's SSAO uDirect, 0.2 by default: in strict terms
	// occlusion is the ambient's, but a crease the sun lights fully reads as no contact at all - the old renderer's SSAO
	// darkened the direct light this much too, and without it a sunlit scene showed none of its AO)
	color *= mix(1.0, ao, clamp(uShadow.rain.z, 0.0, 1.0));
	float reflectShare = 0.0;     // (how much of this pixel is what it mirrors: for the smoke's reflection, below)
	vec3 glassMirror = vec3(0.0);  // (what a smooth surface mirrors, and how much of the light it turns back: a glass's, below)
	float glassShare = 0.0;
	{
		// With a sky or without one, the same reflections, worked out once: written out in each case, every reflection was
		// inlined twice - a water's custom surface was then more than Apple's shader compiler service survives
		// (XPC_ERROR_CONNECTION_INTERRUPTED: Erangel's lakes and rivers not drawn)
		const bool sky = uFrame.frame.z > 0.5;
		// (under a clear coat the reflection looked up is the coat's - sharp, off the surface's own shape: one look-up
		// serves both layers, the paint's own blurred share of it small beside the coat's)
		vec3 r = reflect(-v, coat > 0.0 ? coatNormal : n);
		float envRoughness = coat > 0.0 ? coatRoughness : roughness;
		// (what it mirrors: the picture itself where a ray finds it - the screen's, or the traced ones, a still water's plane -
		// over what a reflection probe saw - inside its box, the room, not the sky through its ceiling - or the solved
		// light's probes; else the sky, with its clouds, where there is one)
		// (not on a lacquered surface - a car's paint: what the screen holds of its surroundings, found from a curved panel a
		// few pixels wide and through its rain beads, is another patch of the picture every frame - the cars' bodywork
		// flickering in the wet, worst up close. Its coat mirrors the sky and the probes, which hold still.
		// uFrame.frame.w 13: PYROS_RENDERER_DEBUG=coatssr, as it was)
		// (nor on a see-through surface - a car's glass: it is in no depth the rays are marched against, and from the seat
		// its ray goes back into the cabin, where each pixel's finds something or nothing by its own offset - white dots
		// over the whole view through a windscreen, still ones since the offset holds still. Glass mirrors the sky and the
		// probes, as the lacquer does. uFrame.frame.w 16: PYROS_RENDERER_DEBUG=glassssr, as it was)
		bool noScreenRays = (coat > 0.0 || (uFrame.weather.x > 0.0 && ng.y < 0.85)) && uFrame.frame.w != 13.0;
		if (s.alpha < 0.999 && uFrame.frame.w != 16.0) noScreenRays = true;
		vec4 found = PlanarReflection(vWorldPosition, n, noScreenRays ? vec4(0.0) : ScreenReflection(vWorldPosition, r, envRoughness, NoV));
		// (and in the rain, only what lies flat - the road, the kerbs, the pit lane: the rain wets everything, and every
		// upright wet thing - a car's glass, its carbon, a wall - then took the screen's reflections too, each a few pixels
		// of some other part of the picture, changing as the car moved: "the reflections on cars flicker a lot")
		float probeCover;
		vec3 probe = ProbeReflection(vWorldPosition, r, envRoughness, coat > 0.0 || (s.alpha < 0.999 && roughness < 0.5) || metallic > 0.5, probeCover);     // (see-through and rough is no glass: tyre marks laid on a road, which took a car's probe where the road round them did not)
		if (uFrame.frame.w == 17.0) { outColor = vec4(probeCover > 0.0 ? probe * probeCover : vec3(0.3, 0.0, 0.3), 1.0); return; }     // (PYROS_RENDERER_DEBUG=probe: what the reflection probe here gives; violet none)
		bool giReflects;
		vec3 giReflection = DDGIReflection(vWorldPosition, n, r, envRoughness, giReflects);
		vec3 mirrored = mix(mix(giReflects ? giReflection : (sky ? SkyReflection(r, envRoughness) : vec3(0.0)), probe, probeCover), found.rgb, found.a);
		if (uFrame.frame.w == 9.0) { outColor = vec4(0.0, found.a, found.a > 0.0 ? 0.0 : 0.15, 1.0); return; }     // (PYROS_RENDERER_DEBUG=ssr: green where a reflection was found, how sure; blue none)
		if (uFrame.frame.w == 10.0 && uDraw.normalRows[1].w > 0.0) { outColor = vec4(found.rgb * found.a, 1.0); return; }     // (=ssrcolor: what a mirror floor found, the rest drawn as it is)
		// (the scene's solved light, where it has one: its bounces and its sky as the probes saw them, in place of the sky's
		// irradiance - or, with no sky, of the scene's ambient)
		bool solved;
		vec3 indirect = DDGIIrradiance(vWorldPosition, n, solved);
		// (the fill over the sky's own light neutral, a little warm - what the ground and the trees give back: the sky's blue
		// multiplied, a low sun left the whole picture blue)
		vec3 skyIrr = SkyIrradiance(n);
		skyIrr += (kSkyFill - 1.0) * dot(skyIrr, vec3(0.2126, 0.7152, 0.0722)) * vec3(1.05, 1.0, 0.9);
		color += diffuseColor * (solved ? indirect : sky ? skyIrr / PI : AmbientWithoutSky(n)) * ao;
		// (a polished floor's mirror - the material's SSR strength: more of the reflection than Fresnel gives, over its own
		// colour, where something was found - the old renderer's mirror floor)
		float mirror = MirrorFloor(metallic, roughness) * found.a;
		vec3 share = max(EnvBRDFApprox(f0, roughness, NoV), vec3(mirror)) * specAO;
		// (the coat's own share of it over the paint's - and the paint's less by what the coat turned away)
		if (coat > 0.0) share = share * (1.0 - coatFresnel) + coat * EnvBRDFApprox(vec3(0.04), coatRoughness, max(dot(coatNormal, v), 1e-4)) * clamp(ao + 0.3, 0.0, 1.0);
		color = color * (1.0 - mirror) + mirrored * share;
		{
			float smoothness = smoothstep(0.35, 0.1, coat > 0.0 ? coatRoughness : roughness);
			glassMirror = mirrored * share * smoothness;
			glassShare = max(max(share.r, share.g), share.b) * smoothness;
		}
		// (the material's own: a mirror shows the smoke in front of what it mirrors whether or not the screen's ray
		// found that - its sureness, found.a, is in streaks, and the smoke came out in streaks with it)
		vec3 mirrors = max(EnvBRDFApprox(f0, roughness, NoV), vec3(MirrorFloor(metallic, roughness))) * specAO;
		reflectShare = max(max(mirrors.r, mirrors.g), mirrors.b) * smoothstep(0.5, 0.1, roughness);
	}
	color += s.emission;

	if (uFrame.frame.w == 1.0)
	{
		const vec3 tint[5] = vec3[](vec3(1, 0.3, 0.3), vec3(0.3, 1, 0.3), vec3(0.3, 0.3, 1), vec3(1, 1, 0.3), vec3(1));
		color *= tint[SunCascade(vWorldPosition)];
	}
	// The air between (with the sky): the sky's radiance toward the point - just above the horizon where the point is
	// below it, as the air in front of the ground is lit like the low sky
	if ((uFrame.sky.w > 0.0 || uFrame.haze.x > 0.0) && uFrame.frame.w == 0.0)
	{
		vec3 skyL = SkyTowardPoint(vWorldPosition);
		if (uFrame.sky.w > 0.0) color = AerialPerspective(color, uFrame.cameraPosition.xyz, uFrame.sky.x, vWorldPosition, skyL, uFrame.sky.w) ;
		// (and the haze layer, after the air: what is far takes the low sky's colour, as the sky meets the land there)
		float hazeKept = exp(-HazeDepth(uFrame.cameraPosition.xyz, vWorldPosition));
		color = color * hazeKept + skyL * (1.0 - hazeKept);
		// (a see-through surface's alpha lets the air behind it through too: its share kept as it was)
	}
	if (uFrame.frame.w == 3.0) color = vec3(ao);
	// The surface's own outputs (SceneRenderer::SetDebugView - a bake reads them back; with the tone curve off the
	// target's sRGB store makes each byte what is said): 6 its albedo, unlit (stored sRGB); 7 its normal in view space,
	// 0..1 (stored as is); 8 its distance through the view's depth range, 0 near to 1 far (stored as is)
	if (uFrame.frame.w >= 6.0 && uFrame.frame.w <= 8.0)     // (albedo, normal, depth - not the reflections' views)
	{
		vec3 vn = normalize(mat3(uFrame.view) * n) * 0.5 + 0.5;
		float far = Orthographic() ? uFrame.projection.w : 1000.0;
		float d01 = clamp((DepthDistance(gl_FragCoord.z) - uFrame.projection.z) / max(far - uFrame.projection.z, 1e-4), 0.0, 1.0);
		color = uFrame.frame.w == 6.0 ? s.albedo : SrgbDecode(uFrame.frame.w == 7.0 ? vn : vec3(d01));
	}
	if (uFrame.frame.w == 5.0) color = vec3(CloudShadow(vWorldPosition));      // (PYROS_RENDERER_DEBUG=cloudshadow)
	// (PYROS_RENDERER_DEBUG=lod: lit as usual, tinted by its level of detail - 0 green, 1 yellow, 2 orange, more purple;
	// an impostor red)
	if (uFrame.frame.w == 11.0)
	{
		float level = uDraw.normalRows[2].w;
		vec3 tint = level > 8.5 ? vec3(1.0, 0.1, 0.1) : level < 0.5 ? vec3(0.2, 1.0, 0.2) : level < 1.5 ? vec3(1.0, 1.0, 0.2) : level < 2.5 ? vec3(1.0, 0.55, 0.1) : vec3(0.7, 0.3, 1.0);
		color = tint * (0.25 + 0.75 * clamp(dot(color, vec3(0.2126, 0.7152, 0.0722)) * 2.0, 0.0, 1.0));     // (its level's colour, shaded by its brightness alone: a green leaf tinted yellow read as green)
	}
	// An opaque surface's alpha says how much of it is a reflection (1 - that; 1, as before, where it mirrors
	// nothing): the volumetric smoke marches the mirrored ray there and lays its smoke and fire into the reflection
	// (smoke.frag). Not in a view whose background is see-through, where the alpha is the picture's own.
	// A see-through smooth surface - glass: what it mirrors is not thinned with it. Blended whole by its opacity, a
	// windscreen 6 % there showed 6 % of the sky it reflects - none: dead glass, the cabin behind it and nothing on it.
	// Its reflection is all there whatever its opacity, and covers what is behind by as much as it turns back
	if (s.alpha < 0.999 && glassShare > 0.0)
	{
		float a2 = clamp(s.alpha + (1.0 - s.alpha) * glassShare, 0.0, 1.0);
		color = ((color - glassMirror) * s.alpha + glassMirror) / max(a2, 1e-4);
		s.alpha = a2;
	}
	outColor = vec4(color, s.alpha >= 0.999 && uFrame.weather.z < 0.5 ? 1.0 - clamp(reflectShare, 0.0, 0.98) : s.alpha);
}
#endif     // (GRASS)
