#version 450
// A depth texture's texels into the same place of the one being drawn - a view that draws beside another takes that
// one's local lights' shadow tiles as they were drawn, not drawing them again (SceneRenderer::SetShadowLender)
layout(set = 1, binding = 1) uniform texture2D uFrom;
layout(set = 1, binding = 2) uniform sampler uPointClamp;
void main()
{
	gl_FragDepth = texelFetch(sampler2D(uFrom, uPointClamp), ivec2(gl_FragCoord.xy), 0).r;
}
