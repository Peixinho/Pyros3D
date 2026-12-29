#version 450
#include "common.glsl"
#include "surface_draw.glsl"
#include "instancing.glsl"
#define BONES_BINDING 17
#include "skinning.glsl"
#include "wind.glsl"

#ifdef CUSTOM_VERTEX
// A material's own vertex stage (its surface source's `void Vertex(inout VertexData v)`): the world position, normal
// and texcoord, before they are projected. What its text may read:
#define P3D_STAGE_VERTEX 1
struct VertexData { vec3 position, normal; vec2 uv; };
#define uTime (uFrame.sky.z)
#define uCameraPosition (uFrame.cameraPosition.xyz)
#define uModelMatrix (uDraw.model)
#define uGlobals (uFrame.globals)
#define texture_2D texture
#define P3D_PI PI
//P3D_SURFACE_DECLARATIONS
//P3D_SURFACE
#endif

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexcoord;
#ifdef VERTEX_COLOR
layout(location = 10) in vec4 aColor;     // (a generic material's VertexColor: a sprite's tint and fade, per vertex - sRGB)
#endif

layout(location = 0) out vec3 vWorldPosition;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vTexcoord;
layout(location = 3) out vec4 vTint;
layout(location = 9) out float vFade;     // (an instance dissolving - thinned, or past its fade: alphacut.frag)
layout(location = 10) out float vLodCode;     // (and its level's crossfade, per instance: instance_cull.comp)
// (the same place to the bit in every pipeline this stage is in: an alpha-cut surface is drawn twice - its cut, depth
// alone, then its light at equal depth (SceneRenderer::SurfacePipeline) - and a driver that compiles the stage anew with
// each pipeline's fragment stage (NVIDIA's, on Vulkan) need not round the two alike without this: the light then missed
// its own depth on a scatter of pixels that changed with the view - trees that flickered)
invariant gl_Position;
#ifdef IMPOSTOR
// An octahedral impostor (ShaderUsage::Impostor - uvTransform: x the tree's radius, y its centre's height above its foot,
// z the grid's side): the quad turned to face the eye in the tree's own frame and sized to it; the fragment stage gets
// where on it it is (in the tree's frame, from its centre), the way to the eye in that frame, and the tree's turn
layout(location = 4) out vec3 vImpostorPoint;
layout(location = 5) flat out vec3 vImpostorEye;
layout(location = 6) flat out vec3 vImpostorX;
layout(location = 7) flat out vec3 vImpostorY;
layout(location = 8) flat out vec3 vImpostorZ;
#endif

void main()
{
#ifdef IMPOSTOR
	{
		mat4 model = uDraw.model * ShapedInstance(InstanceMatrix(), uDraw.shape, uDraw.model, uFrame.cameraPosition.xyz);
		mat3 turn = mat3(normalize(model[0].xyz), normalize(model[1].xyz), normalize(model[2].xyz));
		float radius = uDraw.uvTransform.x, centre = uDraw.uvTransform.y;
		vec3 centreWorld = (model * vec4(0.0, centre, 0.0, 1.0)).xyz;
		// (the eye where the tree's own units have it, from its centre: the fragment stage's ray to it from each point of
		// the quad - its depth parallax - and, normalized, the way that picks the views)
		vec3 toEye = inverse(mat3(model)) * (uFrame.cameraPosition.xyz - centreWorld);
		vec3 eye = dot(toEye, toEye) > 1e-12 ? normalize(toEye) : vec3(0.0, 0.0, 1.0);     // (fast math: no normalize of nothing)
		// (the basis each baked view was taken with: right = up x the view's way, up = way x right)
		vec3 up0 = abs(eye.y) > 0.999 ? vec3(0.0, 0.0, -1.0) : vec3(0.0, 1.0, 0.0);
		vec3 right = normalize(cross(up0, eye)), up = cross(eye, right);
		vec3 local = (right * aPosition.x + up * aPosition.y) * radius;
		vec4 world = vec4(centreWorld + mat3(model) * local, 1.0);
		vImpostorPoint = local; vImpostorEye = dot(toEye, toEye) > 1e-12 ? toEye : eye;
		vImpostorX = turn[0]; vImpostorY = turn[1]; vImpostorZ = turn[2];
		vNormal = turn * eye;
		vTint = InstanceTint();
		vTexcoord = aTexcoord;
		vFade = gInstanceFade; vLodCode = InstanceLodCode();
		vWorldPosition = world.xyz;
		gl_Position = uFrame.viewProjection * world;
		return;
	}
#endif
#ifdef INSTANCED
	mat4 model = uDraw.model * ShapedInstance(InstanceMatrix(), uDraw.shape, uDraw.model, uFrame.cameraPosition.xyz);
	vec2 texcoord = aTexcoord;
	vec4 world = model * vec4(WindSway(ThinnedCard(aPosition, texcoord, distance(model[3].xyz, uFrame.cameraPosition.xyz), uDraw.wind), model[3].xyz, uDraw.wind, uFrame.sky.z), 1.0);
	vNormal = transpose(inverse(mat3(model))) * aNormal;
#elif defined(SKINNED)
	// (posed by its bones, then placed by its object)
	mat4 skin = SkinMatrix(uDraw.skin.x);
	vec4 world = uDraw.model * (skin * vec4(aPosition, 1.0));
	vec3 n = mat3(skin) * aNormal;
	vNormal = vec3(dot(uDraw.normalRows[0].xyz, n), dot(uDraw.normalRows[1].xyz, n), dot(uDraw.normalRows[2].xyz, n));
#else
	vec4 world = uDraw.model * vec4(WindSway(aPosition, uDraw.model[3].xyz, uDraw.wind, uFrame.sky.z), 1.0);
	vNormal = vec3(dot(uDraw.normalRows[0].xyz, aNormal), dot(uDraw.normalRows[1].xyz, aNormal), dot(uDraw.normalRows[2].xyz, aNormal));
#endif
	// (a blade of grass is a card on end: lit by its own face a field of them is half dark whichever way the sun is;
	// leaning to the sky, it takes the light the ground under it takes)
	if (uDraw.wind.w > 0.0) vNormal = mix(normalize(vNormal), vec3(0.0, 1.0, 0.0), min(uDraw.wind.w, 1.0));
	vTint = InstanceTint();
#ifdef INSTANCED
	vTint.rgb *= ThinnedShade(distance(model[3].xyz, uFrame.cameraPosition.xyz), uDraw.wind);
#endif
	vFade = gInstanceFade; vLodCode = InstanceLodCode();
#ifdef VERTEX_COLOR
	vTint *= vec4(SrgbDecode(aColor.rgb), aColor.a);
#endif
#ifndef INSTANCED
	vec2 texcoord = aTexcoord;
#endif
	vTexcoord = texcoord * uDraw.uvTransform.xy + uDraw.uvTransform.zw;
#ifdef CUSTOM_VERTEX
	VertexData vd;
	vd.position = world.xyz; vd.normal = vNormal; vd.uv = aTexcoord * uDraw.uvTransform.xy + uDraw.uvTransform.zw;
	Vertex(vd);
	world = vec4(vd.position, 1.0); vNormal = vd.normal;
	vTexcoord = vd.uv;
#endif
	vWorldPosition = world.xyz;
	gl_Position = uFrame.viewProjection * world;
}
