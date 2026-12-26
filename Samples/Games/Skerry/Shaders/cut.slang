// Everything solid, as if printed from a block of lino: dark ink, and lines that grow wider the more light there is, until they meet.
// The alpha of a vertex colour says how much it shines by itself: 1 not at all. Of an instance: params.x white from a hit, params.y thinned out.
float noise(float2 p) {
    float2 i = floor(p), f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    float4 h = frac(sin(float4(dot(i, float2(127.1, 311.7)), dot(i + float2(1, 0), float2(127.1, 311.7)), dot(i + float2(0, 1), float2(127.1, 311.7)), dot(i + 1.0, float2(127.1, 311.7)))) * 43758.5453);
    return lerp(lerp(h.x, h.y, f.x), lerp(h.z, h.w, f.x), f.y);
}
void vertex(inout VertexInput v, DrawContext c) {
    if (u.legs <= 0.0) return;
    // Legs of crabs step in turn; alpha of the first uv says which ones.
    float side = v.uv.x;
    v.position.y += max(0.0, sin(c.time * 17.0 + side * 6.28)) * v.uv.y * u.legs;
}
void surface(inout Surface s, SurfaceContext c) {
    float glow = 1.0 - s.albedo.a;
    s.albedo.a = 1.0;
    if (s.instance.y > 0.0 && frac(dot(floor(s.pixel), float2(0.754877, 0.569840))) < s.instance.y) discard;
    float grain = noise(s.position.xz * 6.0 + s.position.y * 5.0);
    s.albedo.rgb *= 0.9 + 0.2 * grain;
    if (u.ground > 0.0) {
        // Where the next wave will reach, stripes run up the rock.
        float2 out_ = u.surge.xy;
        float reach = s.position.x / 15.0 * out_.x + s.position.z / 10.0 * out_.y;
        float near = u.surge.z * smoothstep(0.34, 0.37, reach) * smoothstep(2.2, 2.6, length(s.position.xz - float2(0.0, -0.3)));
        float stripe = step(0.62, frac(reach * 7.0 + c.time * 1.4 + 0.1 * grain));
        s.emissive += near * (stripe * float3(0.55, 0.62, 0.55) + float3(0.02, 0.05, 0.06));
    }
    s.emissive += s.albedo.rgb * glow * 2.4 + s.instance.x * float3(0.7, 0.65, 0.5);
    s.material.w = grain;
}
float3 light(Surface s, LightSample l, LightContext c) {
    float3 n = normalize(s.normal);
    float strength = max(l.radiance.r, max(l.radiance.g, l.radiance.b));
    if (strength < 0.004) return float3(0.0, 0.0, 0.0);
    float much = saturate(dot(n, l.direction) * 0.85 + 0.15) * l.shadow * strength;
    // The block is cut along the slope of what it shows.
    float2 way = l.kind == 0u ? float2(0.42, 0.907) : float2(0.83, -0.557);
    float at = abs(frac((dot(s.pixel, way) + s.material.w * 2.5) / u.lines) - 0.5) * 2.0;
    float wide = smoothstep(0.02, 1.0, much), cut = smoothstep(at - 0.16, at + 0.16, wide * 1.32 - 0.16);
    return s.albedo.rgb * (l.radiance / strength) * cut * (0.55 + 0.45 * min(1.4, much));
}
float3 ambient(Surface s, AmbientContext c) { return s.albedo.rgb * lerp(u.ink.rgb * 0.8, u.ink.rgb * 1.5, saturate(s.normal.y * 0.5 + 0.5)) * 1.6 + u.ink.rgb * 0.12; }
