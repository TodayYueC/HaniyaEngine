#include "haniya/scene.slang"

// How much of the light from all around reaches a point: whether something is in front of points near it.
float4 effect(float2 uv) {
    float depth = sceneDepth(uv);
    if (depth == 1.0) return float4(1, 1, 1, 1);
    float3 at = worldPosition(uv, depth), n = load_normal(int2(uv * extent_normal())).xyz;
    float turn = frac(52.9829189 * frac(dot(uv * passSize(), float2(0.06711056, 0.00583715)))) * 6.2832, hidden = 0.0;
    const int count = 16;
    for (int i = 0; i < count; ++i) {
        // Points on a spiral over the half ball in front of the surface.
        float height = (i + 0.5) / count, angle = i * 2.39996 + turn, wide = sqrt(1.0 - height * height);
        float3 side = normalize(cross(n, abs(n.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
        float3 to = side * (cos(angle) * wide) + cross(n, side) * (sin(angle) * wide) + n * height;
        float3 seen = screenPosition(at + to * 0.7 * lerp(0.15, 1.0, frac(i * 0.618)));
        if (any(seen.xy != saturate(seen.xy))) continue;
        float gap = linearizeDepth(seen.z) - linearizeDepth(sceneDepth(seen.xy));
        hidden += gap > 0.03 && gap < 1.0 ? 1.0 : 0.0;
    }
    return float4(1.0 - hidden / count, 0, 0, 1);
}
