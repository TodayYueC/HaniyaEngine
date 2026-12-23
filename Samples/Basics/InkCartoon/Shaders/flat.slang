// Two flat tones for each colour. No light of the sky or its reflections reaches it, so the picture keeps its palette under any sky.
void surface(inout Surface s, SurfaceContext ctx) {
    // Dots of a halftone print where the shadow begins, one for every six pixels.
    s.material.w = length(frac(s.pixel / 6.0) - 0.5);
    s.f0 = 0.0;
    s.f90 = 0.0;
}

float3 light(Surface s, LightSample l, LightContext ctx) {
    float facing = dot(s.normal, l.direction), dots = s.material.w < 0.36 ? 0.0 : 1.0;
    float tone = facing > 0.35 ? 1.0 : facing > 0.05 ? dots : 0.0;
    return s.albedo.rgb * lerp(float3(0.2, 0.16, 0.38), float3(1, 1, 1), min(tone, smoothstep(0.35, 0.65, l.shadow)));
}

float3 ambient(Surface s, AmbientContext ctx) { return float3(0, 0, 0); }
