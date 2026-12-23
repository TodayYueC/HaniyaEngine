// The look of everything solid: two steps of light, coloured shadows and a rim. Buildings, terrain, grass and the imported
// models share it. `sway` bends a mesh in the wind by the square of its v coordinate, `glow` lights it from inside.

float cell(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
}

float wind(float2 at, float time) {
    float gust = sin(dot(at, float2(0.11, 0.07)) - time * 1.1) * 0.5 + 0.5;
    return gust * (0.65 + 0.35 * sin(dot(at, float2(0.9, 0.6)) - time * 3.4)) + 0.12 * sin(at.x * 2.7 + time * 5.3);
}

void vertex(inout VertexInput v, DrawContext c) {
    if (u.sway <= 0.0)
        return;
    float3 world = mul(c.model, float4(v.position, 1.0)).xyz;
    float bend = u.sway * v.uv.y * v.uv.y * wind(world.xz, c.time);
    // The wind blows the same way whichever way the instance is turned.
    float3 push = mul(float3(bend, -bend * bend * 0.35, bend * 0.4), float3x3(c.model[0].xyz, c.model[1].xyz, c.model[2].xyz));
    v.position += push / max(dot(c.model[0].xyz, c.model[0].xyz), 1e-4);
}

void surface(inout Surface s, SurfaceContext c) {
    // Blades of grass are lit like the ground, from whichever side they are seen.
    if (u.upright > 0.0)
        s.normal = float3(0.0, 1.0, 0.0);
    // Brush strokes: flat patches of slightly different value, larger on the ground than on things.
    float3 at = floor(s.position * float3(1.7, 3.1, 1.7) + 0.35 * sin(s.position.zxy * 2.3));
    s.albedo.rgb *= 1.0 + u.grain * (cell(at) - 0.5);
    s.emissive += s.albedo.rgb * u.glow;
}

float3 light(Surface s, LightSample l, LightContext c) {
    float3 n = normalize(s.normal);
    float facing = dot(n, l.direction);
    float3 rim = pow(1.0 - saturate(dot(n, c.viewDir)), 3.5) * float3(1.0, 0.9, 0.8);
    if (l.kind == 0u) {
        float shadow = smoothstep(0.35, 0.65, l.shadow);
        float lit = 0.62 * smoothstep(-0.03, 0.03, facing) + 0.38 * smoothstep(0.38, 0.44, facing);
        return l.radiance * shadow * (s.albedo.rgb * lit + s.albedo.rgb * rim * 0.5 * smoothstep(0.0, 0.2, facing));
    }
    // Lamps fall off in three rings.
    float strength = max(l.radiance.r, max(l.radiance.g, l.radiance.b));
    float ring = (smoothstep(0.02, 0.05, strength) + smoothstep(0.18, 0.22, strength) + smoothstep(0.5, 0.56, strength)) / 3.0;
    float3 tone = l.radiance / max(strength, 1e-4);
    return tone * ring * min(strength * 1.2 + 0.25, 1.6) * s.albedo.rgb * smoothstep(-0.25, 0.15, facing);
}
