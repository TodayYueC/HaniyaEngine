#include "lib/noise.slang"
// Weathered stone with moss in its hollows. Nothing here depends on the time or on who looks, so a build can draw it once.
float height(float2 uv) {
    float2 bent = float2(layers(uv * 4.0 + 3.1, 4.0, 5), layers(uv * 4.0 + 8.7, 4.0, 5));
    float ridges = abs(layers(uv * 6.0 + bent * 1.5, 6.0, 7) * 2.0 - 1.0);
    return saturate(layers(uv * 3.0 + bent, 3.0, 7) * 0.8 + ridges * 0.6);
}

void surface(inout Surface s, SurfaceContext ctx) {
    float2 uv = s.uv;
    float h = height(uv), step = 1.0 / 1024.0;
    float2 slope = float2(height(uv + float2(step, 0)) - h, height(uv + float2(0, step)) - h) / step;
    float moss = smoothstep(0.42, 0.3, h + (layers(uv * 24.0, 24.0, 4) - 0.5) * 0.25);
    float grain = layers(uv * 48.0, 48.0, 4);
    float3 stone = lerp(float3(0.16, 0.14, 0.13), float3(0.5, 0.46, 0.4), smoothstep(0.2, 0.8, h)) * (0.75 + 0.5 * grain);
    float3 green = lerp(float3(0.035, 0.08, 0.015), float3(0.16, 0.25, 0.05), grain);
    s.albedo.rgb = lerp(stone, green, moss);
    s.roughness = lerp(0.55 + 0.3 * grain, 0.95, moss);
    s.occlusion = lerp(0.55, 1.0, smoothstep(0.15, 0.5, h));
    slope *= lerp(0.16, 0.06, moss);
    s.normal = bentNormal(s, normalize(float3(-slope.x, slope.y, 1.0)));
}
