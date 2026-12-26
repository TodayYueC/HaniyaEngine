// The light that goes out from the tower: brightest at the lamp, in strokes that turn with it.
void surface(inout Surface s, SurfaceContext c) {
    float out_ = s.uv.x, over = abs(s.uv.y - 0.5) * 2.0;
    float strokes = step(0.35, frac(s.uv.y * 9.0 + sin(out_ * 6.0) * 0.15));
    float a = pow(1.0 - out_, 2.2) * (1.0 - smoothstep(0.55, 1.0, over)) * (0.55 + 0.45 * strokes) * smoothstep(0.0, 0.05, out_);
    s.emissive = s.albedo.rgb * a * u.bright;
    s.albedo = float4(0.0, 0.0, 0.0, 0.0);
}
float3 light(Surface s, LightSample l, LightContext c) { return float3(0.0, 0.0, 0.0); }
float3 ambient(Surface s, AmbientContext c) { return float3(0.0, 0.0, 0.0); }
