// The sea: four waves that src/waves.ts repeats for whatever floats, colour by depth, foam where it meets land and behind
// the boat, a net of light over the sand and glitter towards the sun.

float groundAt(float2 at) {
    float2 uv = (at - u.area.xy) / u.area.zw;
    return any(uv <= 0.002) || any(uv >= 0.998) ? -12.0 : sampleLevel_ground(uv, 0.0).r;
}

float hash(float2 p) {
    float3 q = frac(float3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}

// Height, and its slope along x and z. Keep in step with src/waves.ts.
float3 waves(float2 at, float time) {
    static const float4 shape[4] = {
        float4(0.80, 0.60, 0.32, 0.150), float4(-0.50, 0.866, 0.55, 0.090),
        float4(0.96, -0.28, 1.10, 0.045), float4(-0.70, -0.714, 1.90, 0.022) };
    static const float speed[4] = { 1.1, 1.5, 2.1, 2.9 };
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int i = 0; i < 4; ++i) {
        float phase = dot(shape[i].xy, at) * shape[i].z + time * speed[i];
        sum += float3(sin(phase), cos(phase) * shape[i].z * shape[i].xy) * shape[i].w;
    }
    return sum;
}

// Waves calm down in the shallows and too far away to be seen.
float calm(float2 at, float ground, float3 eye) {
    return (0.25 + 0.75 * smoothstep(0.0, 3.5, -ground)) * (1.0 - smoothstep(90.0, 220.0, distance(at, eye.xz)));
}

void vertex(inout VertexInput v, DrawContext c) {
    float2 at = v.position.xz + float2(c.model[0].w, c.model[2].w);
    v.position.y = waves(at, c.time).x * calm(at, groundAt(at), c.eye);
}

// Distance to the border between the two nearest cells of a moving pattern: thin, connected lines.
float net(float2 p, float time) {
    float2 i = floor(p), f = frac(p);
    float first = 8.0, second = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            float2 cell = float2(x, y);
            float2 point = cell + 0.5 + 0.38 * sin(time + 6.2831 * float2(hash(i + cell), hash(i + cell + 57.0))) - f;
            float d = dot(point, point);
            if (d < first) { second = first; first = d; }
            else if (d < second) second = d;
        }
    return sqrt(second) - sqrt(first);
}

// Foam of the boat's track: two lines that spread, churned water between them.
float track(float2 at, float grain) {
    float foam = 0.0;
    float4 head = asfloat(buffer_wake.Load4(0));
    if (u.wakeCount < 2u || distance(at, head.xy) > 34.0)
        return 0.0;
    float4 a = head;
    for (uint i = 1u; i < u.wakeCount; ++i) {
        float4 b = asfloat(buffer_wake.Load4(i * 16u));
        float2 along = b.xy - a.xy;
        float t = saturate(dot(at - a.xy, along) / max(dot(along, along), 1e-4));
        float side = distance(at, a.xy + along * t);
        float width = lerp(a.z, b.z, t), strength = lerp(a.w, b.w, t);
        float edge = 1.0 - smoothstep(0.05, 0.13 + width * 0.05, abs(side - width + (grain - 0.5) * 0.35));
        float churn = step(side, width * 0.75) * step(1.0 - strength * 0.55, grain);
        foam = max(foam, max(edge * step(0.25, strength + grain * 0.5), churn) * saturate(strength * 2.0));
        a = b;
    }
    return foam;
}

void surface(inout Surface s, SurfaceContext c) {
    float2 at = s.position.xz;
    float ground = groundAt(at), far = distance(at, c.eye.xz);
    float depth = max(s.position.y - ground, 0.0);
    float3 wave = waves(at, c.time) * calm(at, ground, c.eye);
    float near = 1.0 - smoothstep(25.0, 110.0, far);
    float2 ripple = float2(noise(at * 1.9 + c.time * 0.7), noise(at.yx * 2.1 - c.time * 0.6)) - 0.5;
    s.normal = normalize(float3(-wave.y - ripple.x * 0.16 * near, 1.0, -wave.z - ripple.y * 0.16 * near));

    float3 colour = lerp(float3(0.20, 0.72, 0.62), float3(0.035, 0.36, 0.42), smoothstep(0.2, 2.2, depth));
    colour = lerp(colour, float3(0.012, 0.13, 0.24), smoothstep(2.0, 8.0, depth));
    colour *= 1.0 + 0.9 * smoothstep(0.02, 0.28, wave.x);

    float grain = noise(at * 3.1 + c.time * 0.25);
    float lines = 1.0 - smoothstep(0.02, 0.10, net(at * 0.9 + wave.yz * 0.8, c.time * 0.8));
    colour += float3(0.35, 0.55, 0.45) * lines * near * (0.42 * (1.0 - smoothstep(0.3, 3.2, depth)) + 0.05 * step(0.52, noise(at * 0.07 + c.time * 0.03)));

    float beach = 1.0 - smoothstep(0.10, 0.24, depth + (grain - 0.5) * 0.22);
    float breakers = smoothstep(0.80, 0.90, sin(depth * 5.2 + c.time * 1.3 + noise(at * 0.35) * 5.0)) * (1.0 - smoothstep(0.6, 1.5, depth)) * step(0.35, grain);
    float foam = saturate(max(max(beach, breakers), track(at, grain)));
    s.albedo = float4(lerp(colour, float3(0.92, 0.97, 0.95), foam), lerp(lerp(0.45, 0.97, smoothstep(0.0, 2.6, depth)), 1.0, foam));
    s.roughness = lerp(0.12, 0.9, foam);
    s.material.x = foam;
}

float3 light(Surface s, LightSample l, LightContext c) {
    float3 n = normalize(s.normal);
    float facing = saturate(dot(n, l.direction) * 0.8 + 0.2);
    float foam = s.material.x;
    if (l.kind != 0u)
        return s.albedo.rgb * l.radiance * facing * 1.4;
    float3 sum = s.albedo.rgb * l.radiance * lerp(0.45, 1.0, smoothstep(0.3, 0.7, l.shadow)) * lerp(0.55, 0.9, foam);
    float mirror = saturate(dot(n, normalize(l.direction + c.viewDir)));
    float spark = noise(s.position.xz * 6.0 + c.time * 1.7) * noise(s.position.zx * 5.1 - c.time * 1.1);
    float glitter = smoothstep(0.30, 0.34, pow(mirror, 90.0) * (0.35 + 1.5 * spark));
    return sum + l.radiance * glitter * (1.0 - foam) * l.shadow * 0.9;
}
