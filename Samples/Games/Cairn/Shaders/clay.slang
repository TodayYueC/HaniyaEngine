// The look of everything solid: soft light that bends around things, cool shadows, a bright edge against the sky, and snow
// or moss on what faces up. The alpha of a vertex colour says how much it shines by itself: 1 not at all.
// An instance has: params.x white from a hit, params.y how much of it has crumbled away, params.z cold light from inside.
#include "lib/noise.slang"

void vertex(inout VertexInput v, DrawContext c) {
    if (u.sway <= 0.0) return;
    float3 world = mul(c.model, float4(v.position, 1.0)).xyz;
    float bend = u.sway * v.uv.y * v.uv.y * gust(world.xz, c.time);
    float3 push = mul(float3(bend, -bend * bend * 0.35, bend * 0.45), float3x3(c.model[0].xyz, c.model[1].xyz, c.model[2].xyz));
    v.position += push / max(dot(c.model[0].xyz, c.model[0].xyz), 1e-4);
}

void surface(inout Surface s, SurfaceContext c) {
    float glow = 1.0 - s.albedo.a;
    if (u.veil > 0.0) {
        // What stands between the camera and the wayfarer gives way.
        float3 line = u.heroAt.xyz - c.eye;
        float t = saturate(dot(s.position - c.eye, line) / max(dot(line, line), 1e-3)), off = length(s.position - c.eye - line * t);
        float gone = (1.0 - smoothstep(0.5, 1.5, off)) * (1.0 - smoothstep(0.72, 0.9, t));
        if (gone > 0.0 && hash3(floor(s.position * 150.0)) < gone * 1.05) discard;
    }
    s.albedo.a = 1.0;
    float3 params = s.instance.xyz;
    if (params.y > 0.0) {
        float crumb = noise3(s.position * 9.0) * 0.7 + noise3(s.position * 23.0) * 0.3;
        if (crumb < params.y * 1.15) discard;
        s.emissive += float3(0.35, 0.9, 1.3) * smoothstep(0.10, 0.0, crumb - params.y * 1.15) * 2.0;
    }
    if (u.upright > 0.0) s.normal = normalize(lerp(s.normal, float3(0.0, 1.0, 0.0), u.upright));
    float patchy = 0.5, fine = 0.5;
    if (u.fineness > 0.0) { patchy = noise3(s.position * 1.3); fine = noise3(s.position * float3(7.0, 11.0, 7.0)); }
    s.albedo.rgb *= 1.0 + u.grain * ((patchy - 0.5) * 0.9 + (fine - 0.5) * 0.7);
    if (u.slabs > 0.0 && abs(s.normal.y) > 0.5) {
        // Flagstones, each a little different, with dark joints between them.
        float2 at = s.position.xz / u.slabs + (noise3(s.position * 2.1) - 0.5) * 0.09;
        at.x += 0.5 * floor(at.y) + hash3(float3(floor(at.y), 3.0, 1.0));
        float2 off = min(frac(at), 1.0 - frac(at)) * u.slabs;
        float shade = hash3(float3(floor(at), 5.0));
        s.albedo.rgb *= lerp(0.22, 0.75 + 0.5 * shade, smoothstep(0.015, 0.06, min(off.x, off.y)));
    }
    float top = smoothstep(0.45, 0.72, s.normal.y + (patchy - 0.5) * 0.45 + (fine - 0.5) * 0.2);
    s.albedo.rgb = lerp(s.albedo.rgb, u.cover.rgb * (0.86 + 0.28 * fine), top * u.cover.a * (1.0 - glow));
    float flicker = 1.0 + 0.12 * sin(c.time * 11.0 + s.position.x * 3.0) * sin(c.time * 7.3 + s.position.z * 2.0);
    s.emissive += s.albedo.rgb * glow * u.lamp * flicker + float3(0.10, 0.45, 0.65) * params.z * (0.18 + 1.3 * pow(1.0 - saturate(dot(s.normal, c.viewDir)), 2.0));
    s.albedo.rgb = lerp(s.albedo.rgb, float3(1.0, 0.85, 0.75), params.x * 0.4);
    s.emissive += params.x * float3(0.22, 0.14, 0.10);
    s.occlusion *= 0.75 + 0.25 * saturate(s.normal.y + 0.4);
}

float3 light(Surface s, LightSample l, LightContext c) {
    if (max(l.radiance.r, l.radiance.b) < 0.003) return float3(0.0, 0.0, 0.0);
    float3 n = normalize(s.normal);
    float facing = dot(n, l.direction), wrapped = saturate((facing + 0.35) / 1.35);
    float3 edge = pow(1.0 - saturate(dot(n, c.viewDir)), 3.0);
    if (l.kind == 0u) {
        float lit = smoothstep(0.02, 0.75, wrapped * wrapped) * l.shadow;
        // Light that has gone through a thin leaf or the edge of a shadow turns warm.
        float3 warm = lerp(float3(1.25, 0.82, 0.62), float3(1.0, 1.0, 1.0), smoothstep(0.0, 0.6, lit));
        float behind = pow(saturate(dot(-c.viewDir, l.direction)), 3.0) * (0.35 + u.sway * 1.6);
        return l.radiance * s.albedo.rgb * (lit * warm * 0.9 + edge * (0.45 * l.shadow * saturate(facing + 0.6) + behind * l.shadow));
    }
    return l.radiance * l.shadow * s.albedo.rgb * (wrapped * 0.95 + edge * 0.3 * saturate(facing + 0.5));
}
