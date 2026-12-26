// skyTop.a: stars and northern lights, skyMiddle.a: clouds, skyLight.a: the size of the sun.
#include "lib/noise.slang"
float3 sky(float3 dir, EnvContext env) {
    float up = saturate(dir.y), close = saturate(dot(dir, env.sunDir)), toward = pow(close * 0.5 + 0.5, 5.0);
    float3 color = lerp(lerp(u.airColor.rgb, u.airSun.rgb, toward), u.skyMiddle.rgb, smoothstep(0.0, 0.32, up));
    color = lerp(color, u.skyTop.rgb, smoothstep(0.2, 0.9, up));
    color += u.skyLight.rgb * (0.30 * pow(close, 10.0) + 0.6 * pow(close, 160.0));
    if (dir.y > 0.0) {
        if (u.skyTop.a > 0.0) {
            float3 at = dir * 190.0, cell = floor(at);
            color += step(0.9968, hash3(cell)) * smoothstep(0.6, 0.15, length(frac(at) - 0.5)) * smoothstep(0.1, 0.4, dir.y) * u.skyTop.a * (0.6 + 0.4 * sin(env.time * 2.0 + cell.x));
            float2 p = dir.xz / (dir.y + 0.22) * 1.6;
            float ribbon = 0.0;
            for (int i = 0; i < 3; ++i) { float w = p.y * 0.8 + sin(p.x * 1.1 + env.time * 0.11 + float(i) * 1.7) * 0.55 + float(i) * 0.7 - 0.6; ribbon += exp(-w * w * 14.0) * (0.55 + 0.45 * noise3(float3(p.x * 5.0, float(i), env.time * 0.35))); }
            color += lerp(float3(0.05, 0.85, 0.55), float3(0.45, 0.25, 0.95), saturate(up * 1.7 - 0.2)) * ribbon * u.skyTop.a * 0.55 * smoothstep(0.06, 0.3, dir.y);
        }
        float2 at = dir.xz / (dir.y + 0.13) * 0.9 + float2(env.time * 0.008, env.time * 0.003);
        float body = billows(at, 5), ahead = billows(at + normalize(env.sunDir.xz + 1e-4) * 0.16, 4), cover = smoothstep(0.98 - u.skyMiddle.a, 1.25 - u.skyMiddle.a, body) * smoothstep(0.02, 0.2, dir.y);
        float3 cloud = lerp(lerp(u.skyMiddle.rgb, u.airColor.rgb, 0.6) * 0.82, lerp(u.airSun.rgb, float3(1, 1, 1), 0.35) * 1.15, smoothstep(-0.10, 0.12, body - ahead));
        color = lerp(color, cloud + u.skyLight.rgb * 0.25 * pow(close, 5.0), cover * 0.9);
    }
    return color + u.skyLight.rgb * 14.0 * smoothstep(1.0 - u.skyLight.a, 1.0 - u.skyLight.a * 0.7, close) * step(0.0, dir.y) * step(1e-6, u.skyLight.a);
}
