// The sea: long swells, a wave that comes over the island, and crests that are cut out as thin pale lines.
static const float2 SIZE = float2(15.0, 10.0);
float inland(float2 p) {
    float2 q = p / SIZE;
    float a = atan2(q.y, q.x);
    return 1.0 - length(q) / (1.0 + 0.07 * sin(3.0 * a + 1.0) + 0.05 * sin(5.0 * a + 2.2) + 0.03 * sin(9.0 * a));
}
float swell(float2 p, float t) {
    float calm = smoothstep(0.1, -0.5, inland(p));
    return (sin(dot(p, float2(0.31, 0.42)) + t * 1.1) * 0.24 + sin(dot(p, float2(-0.52, 0.33)) + t * 1.43) * 0.15 + sin(dot(p, float2(0.9, 0.75)) - t * 1.9) * 0.06) * calm * u.storm;
}
/** The wave, from far out to where the rock is high, and back. */
float surge(float2 p) {
    if (u.surge.w < 0.0) return 0.0;
    float reach = dot(p / SIZE, u.surge.xy), t = u.surge.w, front = t < 0.5 ? lerp(3.4, 0.36, sqrt(t * 2.0)) : lerp(0.36, 1.3, (t - 0.5) * 2.0);
    float back = smoothstep(front - 0.02, front + 0.22, reach) * (1.0 - smoothstep(front + 0.7, front + 1.6, reach));
    return back * 1.75 * (t < 0.5 ? 1.0 : 1.0 - (t - 0.5) * 1.6) * (1.0 - smoothstep(9.0, 21.0, abs(dot(p, float2(-u.surge.y, u.surge.x)))));
}
float level(float2 p, float t) { return swell(p, t) + surge(p); }
void vertex(inout VertexInput v, DrawContext c) {
    float2 p = v.position.xz;
    v.position.y = level(p, c.time);
}
void surface(inout Surface s, SurfaceContext c) {
    float2 p = s.position.xz;
    float t = c.time, e = 0.15, here = level(p, t);
    s.normal = normalize(float3(here - level(p + float2(e, 0), t), e * 0.7, here - level(p + float2(0, e), t)));
    float d = inland(p), wobble = sin(p.x * 1.7 + t) * 0.12 + sin(p.y * 2.3 - t * 0.7) * 0.1;
    // Crests: broken lines across the wind.
    float row = p.y * 0.95 + p.x * 0.28 + here * 3.4 + wobble * 1.3 + t * 0.25, line_ = abs(frac(row) - 0.5) * 2.0;
    float broken = sin(p.x * 0.8 + floor(row) * 2.4 + t * 0.3) * 0.5 + 0.5, thin = 0.05 + 0.22 * saturate(here * 1.6 + 0.2);
    float crest = step(1.0 - thin, line_) * step(0.35, broken);
    // Rings of foam where the rock begins, and the head of the wave.
    float ring = frac(d * 9.0 + t * 0.35 + wobble * 0.8), foam = step(-0.28, d) * step(0.6 - 0.3 * smoothstep(-0.25, 0.0, d), ring);
    float high = surge(p), head = step(0.35, high) * step(0.42, frac(high * 2.6 + wobble * 1.5 - t));
    float pale = max(crest * 0.55, max(foam * 0.8, head));
    s.albedo = float4(lerp(u.deep.rgb * (1.0 + here * 0.8), u.foam.rgb, pale), 1.0);
    s.material.w = pale;
}
float3 light(Surface s, LightSample l, LightContext c) {
    float strength = max(l.radiance.r, max(l.radiance.g, l.radiance.b));
    float way = saturate(dot(s.normal, l.direction));
    if (l.kind == 0u) return s.albedo.rgb * l.radiance * (0.35 + 0.65 * way) * l.shadow;
    // The lamp glitters on it in short strokes.
    float at = abs(frac((s.position.z * 1.6 + s.position.x * 0.3) * 1.3) - 0.5) * 2.0;
    return (s.albedo.rgb + 0.05) * l.radiance * l.shadow * smoothstep(at - 0.1, at + 0.1, saturate(strength * (0.4 + way)));
}
float3 ambient(Surface s, AmbientContext c) { return s.albedo.rgb * (0.4 + 0.5 * s.material.w); }
