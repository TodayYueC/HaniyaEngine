// An evening with layers of cloud. The sun stands still here, so the whole sky and its light can be images.
float cell(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

float noise(float3 p) {
    float3 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float4 near = float4(cell(i), cell(i + float3(1, 0, 0)), cell(i + float3(0, 1, 0)), cell(i + float3(1, 1, 0)));
    float4 far = float4(cell(i + float3(0, 0, 1)), cell(i + float3(1, 0, 1)), cell(i + float3(0, 1, 1)), cell(i + 1.0));
    float4 z = lerp(near, far, f.z);
    float2 y = lerp(z.xy, z.zw, f.y);
    return lerp(y.x, y.y, f.x);
}

float cloud(float3 p) {
    float sum = 0.0, size = 0.5;
    for (int i = 0; i < 6; ++i) {
        sum += noise(p) * size;
        p = p * 2.03 + 11.3;
        size *= 0.5;
    }
    return sum;
}

float3 sky(float3 dir, EnvContext env) {
    float3 sun = normalize(float3(0.55, 0.28, -0.78));
    float up = max(dir.y, 0.0), close = saturate(dot(dir, sun));
    float3 colour = lerp(float3(1.1, 0.55, 0.3), float3(0.16, 0.26, 0.55), pow(up, 0.45));
    colour += float3(1.0, 0.45, 0.16) * (0.5 * pow(close, 6.0) + 1.5 * pow(close, 90.0));
    if (dir.y > 0.0) {
        // Light goes through thin parts and leaves the thick ones dark, asked a few steps towards the sun.
        float3 at = float3(dir.xz / (dir.y + 0.12) * 1.3, 3.0).xzy, towards = float3(sun.x, 0.0, sun.z) * 0.16;
        float body = cloud(at), shade = 0.0;
        for (int i = 1; i <= 5; ++i)
            shade += max(cloud(at + towards * float(i)) - 0.42, 0.0);
        float cover = smoothstep(0.44, 0.66, body) * smoothstep(0.0, 0.16, dir.y);
        float3 lit = lerp(float3(0.24, 0.18, 0.28), float3(1.5, 0.95, 0.62), exp(-shade * 3.2));
        colour = lerp(colour, lit, cover);
    } else {
        colour = lerp(float3(0.5, 0.3, 0.2), float3(0.06, 0.05, 0.05), saturate(-dir.y * 3.0));
    }
    return colour;
}
