// Ink lines where the depth breaks: silhouettes and creases, thinner and fainter far away.

float at(float2 uv) { return linearizeDepth(sceneDepth(uv)); }

float4 effect(float2 uv) {
    float4 scene = source(uv);
    float2 t = texel() * max(1.0, passSize().y / 900.0);
    float centre = at(uv);
    float4 around = float4(at(uv + float2(t.x, 0.0)), at(uv - float2(t.x, 0.0)), at(uv + float2(0.0, t.y)), at(uv - float2(0.0, t.y)));
    // How far the surface bends away from the plane through its neighbours, relative to its distance.
    float bend = max(abs(around.x + around.y - 2.0 * centre), abs(around.z + around.w - 2.0 * centre)) / centre;
    float nearest = min(centre, min(min(around.x, around.y), min(around.z, around.w)));
    float line = smoothstep(0.030, 0.075, bend) * (1.0 - smoothstep(u.reach * 0.35, u.reach, nearest)) * u.ink.a;
    return float4(lerp(scene.rgb, scene.rgb * 0.25 + u.ink.rgb * 0.25, line), scene.a);
}
