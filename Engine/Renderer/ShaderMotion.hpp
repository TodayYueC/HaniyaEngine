#pragma once
// Entry points of the motion pass: where each visible surface was in the previous frame. One text
// serves the standard material and hook shaders, whose vertex hook runs a second time with the past
// transform, time, eye and uniforms.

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
static bool _haniyaPast = false;        // the vertex hook is running for the previous frame
static _HaniyaMotionView _haniyaView;

void _haniyaLookBack(inout float time, inout uint tick, inout float3 eye) {
    if (!_haniyaPast)
        return;
    time = _haniyaView.time;
    tick = _haniyaView.tick;
    eye = _haniyaView.eye.xyz;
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
    // The motion pass has no shadows, so their slot names the view.
    _haniyaView = buffers[pc.shadowMap].Load<_HaniyaMotionView>(pc.clusters * 176);
    float4 now = float4(o.surface.world, 1.0);
    o.now = float4(dot(_haniyaView.now0, now), dot(_haniyaView.now1, now), dot(_haniyaView.now2, now), dot(_haniyaView.now3, now));

    InstanceData t = instanceAt(instance);
    uint slot = buffers[pc.visible].Load(instance * 16);
    t.row0 = asfloat(buffers[_haniyaView.instances].Load4(slot * 64));
    t.row1 = asfloat(buffers[_haniyaView.instances].Load4(slot * 64 + 16));
    t.row2 = asfloat(buffers[_haniyaView.instances].Load4(slot * 64 + 32));
    t.params = asfloat(buffers[_haniyaView.instances].Load4(slot * 64 + 48));
    o.known = any(t.row0.xyz != 0.0) || any(t.row1.xyz != 0.0) || any(t.row2.xyz != 0.0) ? 1u : 0u;
    _haniyaPast = true;
    float4 local = float4(_haniyaPosition(vertex, instance, t), 1.0);
    float4 past = float4(dot(t.row0, local), dot(t.row1, local), dot(t.row2, local), 1.0);
    o.past = float4(dot(_haniyaView.past0, past), dot(_haniyaView.past1, past), dot(_haniyaView.past2, past), dot(_haniyaView.past3, past));
    return o;
}

// How far the surface moved in uv, its previous view distance (0: it was not there), and 1.
[shader("fragment")]
float4 motionMain(MotionOut i, bool front : SV_IsFrontFace) : SV_Target {
    MaterialData m = buffers[pc.materials].Load<MaterialData>(i.surface.material * 128);
    float alpha = _haniyaAlpha(m, i.surface, front);
    // Faint surfaces leave the motion of what shines through them.
    if ((m.alphaMode == 1 && alpha < m.cutoff) || (m.alphaMode == 2 && alpha < 0.5))
        discard;
    if (i.known == 0u || i.past.w <= 0.0)
        return float4(0.0, 0.0, 0.0, 1.0);
    _HaniyaMotionView view = buffers[pc.shadowMap].Load<_HaniyaMotionView>(pc.clusters * 176);
    float distance = view.orthographic != 0u ? view.near + i.past.z * (view.far - view.near) : i.past.w;
    float2 travel = (i.now.xy / i.now.w - i.past.xy / i.past.w) * float2(0.5, -0.5);
    return float4(travel, max(distance, 1e-3), 1.0);
}
)";
}  // namespace haniya::renderer::detail
