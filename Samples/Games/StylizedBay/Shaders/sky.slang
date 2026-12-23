// From a golden afternoon to dusk, by the height of the sun alone. It also lights the scene through ibl.

float hash(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i.xyx), hash(i.xyx + float3(1, 0, 1)), f.x), lerp(hash(i.xyx + float3(0, 1, 0)), hash(i.xyx + float3(1, 1, 1)), f.x), f.y);
}

float billows(float2 p) {
    float sum = 0.0, size = 0.55;
    for (int i = 0; i < 4; ++i) {
        sum += noise(p) * size;
        p = p * 2.13 + float2(3.7, 1.9);
        size *= 0.48;
    }
    return sum;
}

// The haze where sky and sea meet; fog.slang has the same.
float3 haze(float3 dir, float3 sun, float day) {
    float toward = pow(saturate(dot(normalize(dir.xz + 1e-4), normalize(sun.xz)) * 0.5 + 0.5), 2.0);
    float3 golden = lerp(float3(0.62, 0.76, 0.80), float3(1.15, 0.72, 0.42), toward);
    float3 dusk = lerp(float3(0.13, 0.14, 0.30), float3(0.88, 0.32, 0.26), toward);
    return lerp(dusk, golden, day);
}

float3 sky(float3 dir, EnvContext env) {
    float3 sun = env.sunDir;
    float day = smoothstep(0.02, 0.34, sun.y);
    float up = saturate(dir.y);
    float3 middle = lerp(float3(0.20, 0.15, 0.36), float3(0.52, 0.74, 0.84), day);
    float3 top = lerp(float3(0.022, 0.030, 0.11), float3(0.10, 0.34, 0.62), day);
    float3 colour = lerp(haze(dir, sun, day), middle, smoothstep(0.0, 0.24, up));
    colour = lerp(colour, top, smoothstep(0.18, 0.85, up));

    float close = saturate(dot(dir, sun));
    float3 warm = lerp(float3(1.0, 0.36, 0.22), float3(1.0, 0.78, 0.48), day);
    colour += warm * (0.35 * pow(close, 14.0) + 0.5 * pow(close, 120.0));

    if (dir.y > 0.0) {
        float3 cell = floor(dir * 170.0);
        float star = step(0.9965, hash(cell)) * smoothstep(0.62, 0.2, length(frac(dir * 170.0) - 0.5));
        colour += star * (0.6 + 0.4 * sin(env.time * 2.0 + hash(cell + 7.0) * 40.0)) * (1.0 - day) * smoothstep(0.08, 0.35, dir.y) * 1.3;

        // Flat-bottomed clouds in two tones, cut out like paper.
        float2 at = dir.xz / (dir.y + 0.16) * 1.15 + float2(env.time * 0.006, 0.0);
        float body = billows(at), shade = billows(at + normalize(sun.xz) * 0.22);
        float cover = smoothstep(0.55, 0.585, body) * smoothstep(0.03, 0.14, dir.y);
        float3 lit = lerp(float3(0.98, 0.44, 0.36), float3(1.25, 1.10, 0.95), day);
        float3 dark = lerp(float3(0.21, 0.15, 0.34), float3(0.72, 0.72, 0.80), day);
        float tone = smoothstep(0.0, 0.03, body - shade + 0.02);
        colour = lerp(colour, lerp(dark, lit, tone) + warm * 0.25 * pow(close, 6.0), cover * 0.88);
    }
    colour += warm * 7.0 * smoothstep(0.99925, 0.99945, close) * step(0.0, dir.y);
    return colour;
}
