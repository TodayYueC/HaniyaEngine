#pragma once
// Entry points of the motion pass: where each visible surface was in the previous frame. One text
// serves the standard material and hook shaders, whose vertex hook runs a second time with the past
// transform, positions, time, eye and uniforms.

namespace haniya::renderer::detail {
// Declared before the material code: what a vertex hook reads must be able to look back.
constexpr const char* motionTypes = R"(
struct _HaniyaMotionView {
    float4 now0, now1, now2, now3;      // view-projection rows without jitter
    float4 past0, past1, past2, past3;  // the previous frame's
    float4 eye;                         // previous eye
    float time;                         // previous time and tick
    uint tick, instances, extra;        // previous transforms by slot, previous material uniforms
    float near, far;
    uint orthographic, pad;
};
static bool _haniyaPast = false;        // the vertex shader is running for the previous frame
static _HaniyaMotionView _haniyaView;

void _haniyaLookBack(inout float time, inout uint tick, inout float3 eye) {
    if (!_haniyaPast)
        return;
    time = _haniyaView.time;
    tick = _haniyaView.tick;
    eye = _haniyaView.eye.xyz;
}

bool _haniyaKnown(InstanceData t) { return any(t.row0.xyz != 0.0) || any(t.row1.xyz != 0.0) || any(t.row2.xyz != 0.0); }

// The motion pass has no shadows, so their slots name the view, and the previous positions of a mesh that was written anew.
void _haniyaLoadMotionView() { _haniyaView = buffers[pc.shadowMap].Load<_HaniyaMotionView>(pc.clusters * 176); }

void _haniyaPastVertex(uint vertex, inout float3 position) {
    if (_haniyaPast && (pc.hasShadowMap >> 1) != 0u)
        position = asfloat(buffers[NonUniformResourceIndex((pc.hasShadowMap >> 1) - 1)].Load3(vertex * 12));
}

void _haniyaPastInstance(uint slot, inout InstanceData t) {
    if (!_haniyaPast)
        return;
    t.row0 = asfloat(buffers[_haniyaView.instances].Load4(slot * 64));
    t.row1 = asfloat(buffers[_haniyaView.instances].Load4(slot * 64 + 16));
    t.row2 = asfloat(buffers[_haniyaView.instances].Load4(slot * 64 + 32));
    t.params = asfloat(buffers[_haniyaView.instances].Load4(slot * 64 + 48));
}

float4 _haniyaClipNow(float3 world) {
    float4 w = float4(world, 1.0);
    return float4(dot(_haniyaView.now0, w), dot(_haniyaView.now1, w), dot(_haniyaView.now2, w), dot(_haniyaView.now3, w));
}
float4 _haniyaClipPast(float3 world) {
    float4 w = float4(world, 1.0);
    return float4(dot(_haniyaView.past0, w), dot(_haniyaView.past1, w), dot(_haniyaView.past2, w), dot(_haniyaView.past3, w));
}

// How far the surface moved in uv, its previous view distance (0: it was not there), and 1.
float4 _haniyaTravel(float4 now, float4 past, uint known) {
    if (known == 0u || past.w <= 0.0)
        return float4(0.0, 0.0, 0.0, 1.0);
    _haniyaLoadMotionView();
    float distance = _haniyaView.orthographic != 0u ? _haniyaView.near + past.z * (_haniyaView.far - _haniyaView.near) : past.w;
    return float4((now.xy / now.w - past.xy / past.w) * float2(0.5, -0.5), max(distance, 1e-3), 1.0);
}
)";

constexpr const char* motionEntries = R"(
struct MotionOut {
    VertexOut surface;
    float4 now : MOTIONNOW;
    float4 past : MOTIONPAST;
    nointerpolation uint known : MOTIONKNOWN;
};

[shader("vertex")]
MotionOut motionVertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID, out float size : SV_PointSize) {
    MotionOut o;
    o.surface = _haniyaVertex(vertex, instance);
    size = _haniyaPointSize();
    _haniyaLoadMotionView();
    o.now = _haniyaClipNow(o.surface.world);
    _haniyaPast = true;
    InstanceData t = instanceAt(instance);
    o.known = _haniyaKnown(t) ? 1u : 0u;
    float4 local = float4(_haniyaPosition(vertex, instance, t), 1.0);
    o.past = _haniyaClipPast(float3(dot(t.row0, local), dot(t.row1, local), dot(t.row2, local)));
    return o;
}

[shader("fragment")]
float4 motionMain(MotionOut i, bool front : SV_IsFrontFace) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.surface.ids.x * 128);
    float alpha = _haniyaAlpha(m, i.surface, front);
    // Faint surfaces leave the motion of what shines through them.
    if ((m.alphaMode == 1 && alpha < m.cutoff) || (m.alphaMode == 2 && alpha < 0.5))
        discard;
    return _haniyaTravel(i.now, i.past, i.known);
}
)";

// For Raw shaders with a function `float3 motion(uint vertex, uint instance)`, which gives the place in the world where
// vsMain puts a vertex. The second time everything it reads is the previous frame's.
constexpr const char* rawMotionEntries = R"(
struct _HaniyaRawMotion {
    float4 position : SV_Position;
    float4 now : MOTIONNOW;
    float4 past : MOTIONPAST;
    nointerpolation uint known : MOTIONKNOWN;
};

[shader("vertex")]
_HaniyaRawMotion motionVertexMain(uint vertex : SV_VertexID, uint instance : SV_VulkanInstanceID, out float size : SV_PointSize) {
    _HaniyaRawMotion o;
    size = _haniyaPointSize();
    _haniyaLoadMotionView();
    float3 world = motion(vertex, instance);
    o.position = project(world);
    o.now = _haniyaClipNow(world);
    _haniyaPast = true;
    o.known = _haniyaKnown(instanceAt(instance)) ? 1u : 0u;
    o.past = _haniyaClipPast(motion(vertex, instance));
    return o;
}

[shader("fragment")]
float4 motionMain(_HaniyaRawMotion i) : SV_Target { return _haniyaTravel(i.now, i.past, i.known); }
)";
}  // namespace haniya::renderer::detail
