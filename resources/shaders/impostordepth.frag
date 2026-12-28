#version 450
#include "common.glsl"
#include "surface_draw.glsl"
// An octahedral impostor in the depth prepass (surface.vert IMPOSTOR before it): cut as its light cuts it, and how far
// what is seen there moved on screen since last frame. Left out of the prepass, a tree near the road was taken by the
// temporal resolve for what stood behind it - the sky, which does not move as one drives - and smeared as it went by.
// The reading of the views is surface.frag's (ImpostorView, ImpostorRead, and main's three views): a change there goes
// here too, or the light's cut and this one part ways. (Not shared by an include: that file's text names the surfaces
// a game ships compiled - SurfaceCacheName - and every one would have to be made again)
layout(set = 1, binding = 1, std140) uniform TaaData
{
	mat4 inverseViewProjection;
	mat4 previousViewProjection;     // (last frame's, without its jitter)
	mat4 viewProjection;             // (this frame's, without its jitter)
	vec4 params;
} uTaa;
layout(set = 1, binding = 2) uniform texture2D uBaseColorMap;
layout(set = 1, binding = 3) uniform texture2D uNormalMap;
layout(set = 1, binding = 4) uniform sampler uMaterialSampler;
layout(location = 0) in vec3 vWorldPosition;
layout(location = 3) in vec4 vTint;
layout(location = 4) in vec3 vImpostorPoint;
layout(location = 5) flat in vec3 vImpostorEye;
layout(location = 9) in float vFade;
layout(location = 10) in float vLodCode;
layout(location = 0) out vec2 outVelocity;

vec3 ImpostorView(vec2 cell, float n, bool sphere)
{
	vec2 e = cell / (n - 1.0) * 2.0 - 1.0;
	if (sphere)
	{
		vec3 v = vec3(e.x, 1.0 - abs(e.x) - abs(e.y), e.y);
		if (v.y < 0.0) v.xz = (1.0 - abs(v.zx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.z >= 0.0 ? 1.0 : -1.0);
		return normalize(v);
	}
	float tx = (e.x + e.y) * 0.5, ty = (e.x - e.y) * 0.5;
	return normalize(vec3(tx, 1.0 - abs(tx) - abs(ty), ty));
}
// The view's cover there (x), and how far along the ray from the quad to the eye what it saw is (y, the tree's units)
vec2 ImpostorCover(vec2 cell, float n, float radius, vec3 ray, bool depthLayout, bool sphere)
{
	vec3 d = ImpostorView(cell, n, sphere);
	vec3 up0 = abs(d.y) > 0.999 ? vec3(0.0, 0.0, -1.0) : vec3(0.0, 1.0, 0.0);
	vec3 r = normalize(cross(up0, d)), u = cross(d, r);
	float rd = max(dot(ray, d), 0.05);
	float along = -dot(vImpostorPoint, d) / rd;
	vec3 p = vImpostorPoint - ray * (dot(vImpostorPoint, d) / rd);
	vec2 inView = vec2(dot(p, r), dot(p, u)) / radius * 0.5 + 0.5;
	vec2 uv0 = (cell + vec2(inView.x, 1.0 - inView.y)) / n;
	vec2 gx = dFdx(uv0), gy = dFdy(uv0);
	float edge = 0.5 * n / float(textureSize(sampler2D(uBaseColorMap, uMaterialSampler), 0).x);
	if (depthLayout)
	{
		float depth = textureGrad(sampler2D(uNormalMap, uMaterialSampler), (cell + clamp(vec2(inView.x, 1.0 - inView.y), edge, 1.0 - edge)) / n, gx, gy).b;
		inView += vec2(dot(ray, r), dot(ray, u)) / rd * ((0.5 - depth) * 1.1);
		along += (0.5 - depth) * 2.2 * radius / rd;
	}
	vec2 uv = (cell + clamp(vec2(inView.x, 1.0 - inView.y), edge, 1.0 - edge)) / n;
	float a = textureGrad(sampler2D(uBaseColorMap, uMaterialSampler), uv, gx, gy).a;
	if (any(lessThan(inView, vec2(0.0))) || any(greaterThan(inView, vec2(1.0)))) a = 0.0;
	return vec2(a, along);
}

void main()
{
	if (uDraw.subsurface.w < -0.5 && InScreenLens(gl_FragCoord.xy)) discard;
	if (InstanceDissolved(vFade, vLodCode, LodDither(gl_FragCoord.xy))) discard;
	float N = uDraw.uvTransform.z, radius = uDraw.uvTransform.x;
	bool depthLayout = uDraw.uvTransform.w > 3.5;
	bool sphere = uDraw.uvTransform.w - (depthLayout ? 4.0 : 0.0) > 1.5;
	vec3 w = vec3(vImpostorEye.x, sphere ? vImpostorEye.y : max(vImpostorEye.y, 0.0), vImpostorEye.z);
	float wl = abs(w.x) + abs(w.y) + abs(w.z);
	w = wl > 1e-6 ? w / wl : vec3(0.0, 1.0, 0.0);
	vec2 g;
	if (sphere)
	{
		vec2 o = w.xz;
		if (w.y < 0.0) o = (1.0 - abs(o.yx)) * vec2(o.x >= 0.0 ? 1.0 : -1.0, o.y >= 0.0 ? 1.0 : -1.0);
		g = (o * 0.5 + 0.5) * (N - 1.0);
	}
	else g = (vec2(w.x + w.z, w.x - w.z) * 0.5 + 0.5) * (N - 1.0);
	vec2 c0 = clamp(floor(g), vec2(0.0), vec2(N - 2.0));
	vec2 f = clamp(g - c0, 0.0, 1.0);
	vec2 ca, cb = c0 + vec2(1.0, 0.0), cc = c0 + vec2(0.0, 1.0); vec3 wt;
	if (f.x + f.y < 1.0) { ca = c0; wt = vec3(1.0 - f.x - f.y, f.x, f.y); }
	else { ca = c0 + vec2(1.0); wt = vec3(f.x + f.y - 1.0, 1.0 - f.y, 1.0 - f.x); }
	vec3 ray = vImpostorEye - vImpostorPoint;
	float rl = dot(ray, ray);
	float away = sqrt(max(rl, 1e-12));
	ray = rl > 1e-12 ? ray * inversesqrt(rl) : vec3(0.0, 1.0, 0.0);
	vec2 a0 = ImpostorCover(ca, N, radius, ray, depthLayout, sphere), a1 = ImpostorCover(cb, N, radius, ray, depthLayout, sphere), a2 = ImpostorCover(cc, N, radius, ray, depthLayout, sphere);
	vec3 k = vec3(a0.x, a1.x, a2.x) * wt;
	float cover = k.x + k.y + k.z;
	if (uDraw.wet.w != 0.0)
	{
		float dither = LodDither(gl_FragCoord.xy);
		if (uDraw.wet.w > 0.0 ? dither < uDraw.wet.w : dither >= -uDraw.wet.w) discard;
	}
	if (uDraw.emission.w > 0.0 && cover * uDraw.baseColor.a * vTint.a < uDraw.emission.w) discard;
	// (the leaf seen there, not the quad through the tree's middle: a crown metres deep beside the road, its near side goes
	// by faster. It stands on the eye's own ray through this pixel, so it is that share of the way to the eye)
	float along = clamp(dot(k, vec3(a0.y, a1.y, a2.y)) / max(cover, 1e-4), -2.0 * radius, 2.0 * radius);
	vec3 at = mix(vWorldPosition, uFrame.cameraPosition.xyz, min(along / away, 0.95));
	vec4 now = uTaa.viewProjection * vec4(at, 1.0), then = uTaa.previousViewProjection * vec4(at, 1.0);
	outVelocity = then.w > 1e-4 && now.w > 1e-4 ? (now.xy / now.w - then.xy / then.w) * vec2(0.5, -0.5) : vec2(10000.0);
}
