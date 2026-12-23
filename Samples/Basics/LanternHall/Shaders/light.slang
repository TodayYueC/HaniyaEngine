#include "haniya/scene.slang"

// Rings and spokes drawn on whatever lies inside a circle on the ground: r is 1 at its edge.
float sigil(float2 p) {
    float r = length(p), angle = atan2(p.y, p.x) + passTime() * 0.15, line = 0.018;
    float lines = min(min(abs(r - 0.95), abs(r - 0.78)), abs(r - 0.34));
    float spoke = abs(frac(angle / 6.2832 * 6.0) - 0.5) / 6.0 * 6.2832 * r;
    if (r > 0.34 && r < 0.78) lines = min(lines, spoke);
    return smoothstep(line * 1.5, line * 0.5, lines) + 0.12 * step(r, 0.95);
}

float4 effect(float2 uv) {
    float depth = sceneDepth(uv);
    if (depth == 1.0) discard;
    int2 pixel = int2(uv * passSize());
    float4 color = load_color(pixel), normal = load_normal(pixel);
    float3 at = worldPosition(uv, depth);
    Surface s = surfaceAt(at, normal.xyz, color.rgb, color.a, normal.a);

    // The noise of the occlusion repeats every four pixels, so their mean has none.
    float open = 0.0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) open += sampleLevel_occlusion(uv + (float2(x, y) - 1.5) * texel(), 0).r / 16.0;
    s.occlusion = open * open;

    float3 sum = load_emitted(pixel).rgb + standardAmbient(s);
    for (uint i = 0; i < lightCount(s); ++i) sum += standardLight(s, lightAt(s, i)) * lerp(open, 1.0, 0.4);

    float2 on = (at.xz - u.sigil.xy) / u.sigil.z;
    if (dot(on, on) < 1.0 && s.normal.y > 0.3) sum += u.glow * sigil(on) * (0.75 + 0.25 * sin(passTime() * 2.0));
    return float4(applyFog(sum, at), 1);
}
