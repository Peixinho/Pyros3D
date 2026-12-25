#version 450
#include "common.glsl"
// The scene pass's depth begun from the prepass's: what is hidden is known before anything is lit, and no surface needs a
// draw of its own for it. A hair behind it - two millimetres and a fifty-thousandth of the way - as the two passes'
// vertex stages need not round alike: what is seen is always in front of it, and writes its own depth there
layout(set = 1, binding = 1) uniform texture2D uPrepassDepth;
layout(set = 1, binding = 2) uniform sampler uPointClamp;
void main()
{
	float d = texelFetch(sampler2D(uPrepassDepth, uPointClamp), ivec2(gl_FragCoord.xy), 0).r;
	float away = uFrame.projection.z / max(d, 1e-9);     // (perspective, reversed: the near plane over the distance)
	gl_FragDepth = d <= 0.0 ? 0.0 : uFrame.projection.z / (away * 1.00002 + 0.002);
}
