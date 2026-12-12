#version 450
// A SceneView's mip (SceneView::SetMipmaps): each texel the mean of the 2x2 above it - a plain box, as a loaded
// texture's mips are made (bloom's 13-tap downsample, wider, blurred a dash screen's text)
layout(set = 1, binding = 1) uniform texture2D uSource;
layout(set = 1, binding = 2) uniform sampler uPointClamp;
layout(location = 0) out vec4 outColor;
void main()
{
	ivec2 last = textureSize(sampler2D(uSource, uPointClamp), 0) - 1;
	ivec2 b = ivec2(gl_FragCoord.xy) * 2;
	vec4 s = vec4(0.0);
	for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) s += texelFetch(sampler2D(uSource, uPointClamp), min(b + ivec2(x, y), last), 0);
	outColor = s * 0.25;
}
