#pragma once
float hash3(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
}
float noise3(float3 p) {
    float3 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float4 low = float4(hash3(i), hash3(i + float3(1, 0, 0)), hash3(i + float3(0, 1, 0)), hash3(i + float3(1, 1, 0)));
    float4 high = float4(hash3(i + float3(0, 0, 1)), hash3(i + float3(1, 0, 1)), hash3(i + float3(0, 1, 1)), hash3(i + float3(1, 1, 1)));
    float4 z = lerp(low, high, f.z);
    float2 y = lerp(z.xy, z.zw, f.y);
    return lerp(y.x, y.y, f.x);
}
float billows(float2 p, int rounds) {
    float sum = 0.0, size = 0.55;
    for (int i = 0; i < rounds; ++i) { sum += noise3(float3(p, 7.0 * float(i))) * size; p = p * 2.13 + float2(3.7, 1.9); size *= 0.48; }
    return sum;
}
float gust(float2 at, float time) {
    float slow = sin(dot(at, float2(0.09, 0.06)) - time * 1.0) * 0.5 + 0.5;
    return slow * (0.6 + 0.4 * sin(dot(at, float2(0.8, 0.55)) - time * 3.1)) + 0.14 * sin(at.x * 2.3 + time * 4.7);
}
