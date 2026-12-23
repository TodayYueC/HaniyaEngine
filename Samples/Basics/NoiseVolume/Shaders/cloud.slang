// Walks along the view ray through the unit box of the mesh and adds up the cloud it meets.
float density(float3 p, float time) {
    float body = sample_noise(p * 0.5 + float3(time * 0.01, 0, 0)).r, detail = sample_noise(p * 1.7 - float3(0, time * 0.02, 0)).r;
    float3 q = (p - 0.5) * 2.0;
    float edge = saturate(1.15 - dot(q, q)), low = smoothstep(0.0, 0.2, p.y);
    return saturate((body * 0.75 + detail * 0.25 - u.cover) * 5.0) * edge * low;
}

void surface(inout Surface s, SurfaceContext ctx) {
    float3 way = normalize(s.position - ctx.eye), size = u.high - u.low;
    float3 near = (u.low - ctx.eye) / way, far = (u.high - ctx.eye) / way;
    float3 a = min(near, far), b = max(near, far);
    float start = max(max(a.x, max(a.y, a.z)), 0.0), end = min(b.x, min(b.y, b.z));
    const int steps = 64;
    float length = max(end - start, 0.0) / steps, seen = 1.0;
    float3 light = 0.0;
    // Another start for each pixel hides the steps.
    float shift = frac(52.9829189 * frac(dot(s.pixel, float2(0.06711056, 0.00583715))));
    for (int i = 0; i < steps && seen > 0.01; i++) {
        float3 p = (ctx.eye + way * (start + (i + shift) * length) - u.low) / size;
        float here = density(p, ctx.time);
        if (here <= 0.0) continue;
        float above = 0.0;
        for (int k = 1; k <= 4; k++) above += density(p + u.sun * (k * 0.06), ctx.time);
        float part = 1.0 - exp(-here * length * 6.0);
        light += seen * part * lerp(float3(0.17, 0.22, 0.34), float3(1.0, 0.93, 0.82) * 1.3, exp(-above * 1.8));
        seen *= 1.0 - part;
    }
    s.albedo = float4(light, 1.0 - seen);
}
