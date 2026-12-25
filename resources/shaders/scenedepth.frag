#version 450
#include "common.glsl"
// The scene pass's depth begun from the prepass's: what is hidden is known before anything is lit, and no surface needs a
// draw of its own for it. A little behind it, as the two passes' vertex stages need not round alike - what is seen must
// always come out in front, and writes its own depth there. How far behind: two millimetres, a fifty-thousandth of the
// way, and as far as the surface goes away in a pixel and a half. A road seen along it goes metres away in one far off,
// and a tenth of a millimetre up or down moves it as many centimetres along the eye's way: without that last part, with
// a circuit's far corners rounded to that on NVIDIA's cards, strips of it counted as hidden - dark, flickering, more the
// further from the circuit's middle (Spa, Monza; none at Laguna Seca)
layout(set = 1, binding = 1) uniform texture2D uPrepassDepth;
layout(set = 1, binding = 2) uniform sampler uPointClamp;
float Away(ivec2 p)
{
	return uFrame.projection.z / max(texelFetch(sampler2D(uPrepassDepth, uPointClamp), p, 0).r, 1e-9);     // (perspective, reversed: the near plane over the distance)
}
void main()
{
	ivec2 p = ivec2(gl_FragCoord.xy), last = textureSize(sampler2D(uPrepassDepth, uPointClamp), 0) - 1;
	float d = texelFetch(sampler2D(uPrepassDepth, uPointClamp), p, 0).r;
	if (d <= 0.0) { gl_FragDepth = 0.0; return; }
	float away = uFrame.projection.z / d;
	// (the surface's own slope: each way the smaller step of the two, or a blade's edge would count as one)
	float x = min(abs(Away(ivec2(max(p.x - 1, 0), p.y)) - away), abs(Away(ivec2(min(p.x + 1, last.x), p.y)) - away));
	float y = min(abs(Away(ivec2(p.x, max(p.y - 1, 0))) - away), abs(Away(ivec2(p.x, min(p.y + 1, last.y))) - away));
	gl_FragDepth = uFrame.projection.z / (away * 1.00002 + 0.002 + min((x + y) * 1.5, away * 0.5));
}
