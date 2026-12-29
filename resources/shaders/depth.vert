#version 450
#include "common.glsl"
// The depth prepass: the camera's depth (for GTAO, the reflections, the temporal resolve) and how far each surface moved
// on screen since last frame (its object's matrix then and now - DrawData - through last frame's and this frame's
// unjittered views): what the temporal anti-aliasing follows
// (skin.x: its first bone, SKINNED; y: seconds now, z: last frame's - for a plant's sway, wind: wind.glsl)
// (ALPHA - an alpha-cut surface's: uvTransform its texcoord's scale and offset, alpha.x its cutoff - depthalpha.frag)
layout(set = 0, binding = 0, std140) uniform DrawData { mat4 model; mat4 previousModel; vec4 skin; vec4 wind; vec4 uvTransform; vec4 alpha; vec4 shape; } uDraw;
// (shape: an instanced set's grown and faded instances, as the surface draws them - instancing.glsl)
layout(set = 1, binding = 1, std140) uniform TaaData
{
	mat4 inverseViewProjection;
	mat4 previousViewProjection;     // (last frame's, without its jitter)
	mat4 viewProjection;             // (this frame's, without its jitter)
	vec4 params;
} uTaa;
#include "instancing.glsl"
#define BONES_BINDING 2
#include "skinning.glsl"
#include "wind.glsl"
layout(location = 0) in vec3 aPosition;
layout(location = 0) out vec4 vCurrent;
layout(location = 5) flat out float vLensCut;     // (1: not inside the screen's lens - alpha.z; velocity.frag, depthalpha.frag)
layout(location = 1) out vec4 vPrevious;
#ifdef ALPHA
layout(location = 2) in vec2 aTexcoord;
layout(location = 2) out vec2 vTexcoord;
layout(location = 3) out float vFade;     // (an instance dissolving - depthalpha.frag)
layout(location = 4) out float vLodCode;
#endif
invariant gl_Position;
void main()
{
	// (posed with this frame's bones at both ends: the move is the object's and the camera's, not the limbs')
	// (and swayed by the wind now and as it was a frame ago: the leaf's own motion, which the temporal resolve follows)
	// (where it is now by the very sums the surface's own stage does - surface.vert - in the same order, and both invariant:
	// the light starts from this depth, scenedepth.frag)
	mat4 instance = ShapedInstance(InstanceMatrix(), uDraw.shape, uDraw.model, uFrame.cameraPosition.xyz);
	mat4 placed = uDraw.model * instance;
	vec3 origin = placed[3].xyz;
#if defined(INSTANCED) && defined(ALPHA)
	vec2 texcoord = aTexcoord;
	vec3 position = ThinnedCard(aPosition, texcoord, distance(origin, uFrame.cameraPosition.xyz), uDraw.wind);
#else
	vec3 position = aPosition;
#endif
	vec3 posed = (SkinMatrix(uDraw.skin.x) * vec4(position, 1.0)).xyz;
	vec4 localBefore = instance * vec4(WindSway(posed, origin, uDraw.wind, uDraw.skin.z), 1.0);
#if defined(INSTANCED)
	vec4 world = placed * vec4(WindSway(position, origin, uDraw.wind, uDraw.skin.y), 1.0);
#elif defined(SKINNED)
	vec4 world = uDraw.model * (SkinMatrix(uDraw.skin.x) * vec4(aPosition, 1.0));
#else
	vec4 world = uDraw.model * vec4(WindSway(aPosition, uDraw.model[3].xyz, uDraw.wind, uDraw.skin.y), 1.0);
#endif
	gl_Position = uFrame.viewProjection * world;
	vCurrent = uTaa.viewProjection * world;
	vPrevious = uTaa.previousViewProjection * (uDraw.previousModel * localBefore);
	vLensCut = uDraw.alpha.z;
#ifdef ALPHA
#ifndef INSTANCED
	vec2 texcoord = aTexcoord;
#endif
	vTexcoord = texcoord * uDraw.uvTransform.xy + uDraw.uvTransform.zw;
	vFade = gInstanceFade; vLodCode = InstanceLodCode();
#endif
}
