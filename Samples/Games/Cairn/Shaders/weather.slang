// What the air carries, around the camera and without end: 1 leaves, 2 dust in the light of torches, 3 snow.
#include "lib/noise.slang"
struct Flake { float4 at : SV_Position; float2 corner : CORNER; nointerpolation float4 color : COLOR0; nointerpolation float kind : KIND; };
[shader("vertex")]
Flake vsMain(uint v : SV_VertexID, uint i : SV_VulkanInstanceID) {
    bindMaterial(0u);
    float kind = u.kind;
    float n = float(i), a = hash3(float3(n, 1.0, 3.0)), b = hash3(float3(n, 5.0, 7.0)), c = hash3(float3(n, 11.0, 13.0)), d = hash3(float3(n, 17.0, 19.0)), time = u.eye.w;
    float3 room = kind == 3.0 ? float3(34.0, 20.0, 34.0) : kind == 2.0 ? float3(18.0, 9.0, 18.0) : float3(44.0, 16.0, 44.0);
    float fall = kind == 3.0 ? 1.6 + b * 1.6 : kind == 2.0 ? 0.05 + 0.08 * b : 0.7 + b * 0.8;
    float3 p = float3(a, b, c) * room * 7.0 + u.wind.xyz * time * (0.7 + 0.6 * d);
    p.y -= fall * time;
    p.xz += float2(sin(time * (0.8 + a) + n), cos(time * (0.7 + b) + n * 1.7)) * (kind == 1.0 ? 0.8 : 0.3);
    p = u.eye.xyz + (frac((p - u.eye.xyz) / room) - 0.5) * room;
    float2 corner = float2(v == 1 || v == 2 || v == 4 ? 1.0 : -1.0, v == 2 || v == 4 || v == 5 ? 1.0 : -1.0);
    float3 x = u.right.xyz, y = u.upward.xyz;
    float size = 0.022 + 0.03 * d;
    Flake o;
    o.corner = corner; o.kind = kind;
    float3 off = abs(p - u.eye.xyz) / room * 2.0;
    float seen = 1.0 - smoothstep(0.7, 1.0, max(off.x, max(off.y, off.z)));
    seen *= smoothstep(0.6, 2.6, distance(p, u.eye.xyz));
    if (kind == 1.0) {
        float turn = time * (1.5 + 2.0 * c) + n, lean = sin(time * (1.1 + a) + n * 2.0);
        x = float3(cos(turn), lean * 0.6, sin(turn)); y = normalize(float3(-sin(turn) * lean, 1.0 - abs(lean) * 0.5, cos(turn)));
        size = 0.055 + 0.035 * d;
        o.color = float4(lerp(float3(0.62, 0.20, 0.06), float3(0.85, 0.52, 0.12), c), seen);
    } else if (kind == 2.0) { size = 0.008 + 0.008 * d; o.color = float4(float3(1.0, 0.72, 0.42) * 0.8, 0.55 * seen * (0.5 + 0.5 * sin(time + n))); }
    else { x = normalize(x + u.wind.xyz * 0.02); o.color = float4(0.85, 0.9, 1.0, 0.85 * seen); }
    o.at = project(p + (x * corner.x + y * corner.y) * size);
    return o;
}
[shader("fragment")]
float4 fsMain(Flake i) : SV_Target {
    if (i.kind == 1.0) { if (abs(i.corner.x) > 0.62 * (1.0 - i.corner.y * i.corner.y)) discard; return float4(i.color.rgb * (0.75 + 0.25 * i.corner.y), 1.0) * i.color.a; }
    float a = i.color.a * (1.0 - smoothstep(0.2, 1.0, length(i.corner)));
    return float4(i.color.rgb * a, a);
}
