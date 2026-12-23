// The light of the tower as a cone in the haze: brightest inside, gone at its end.
void surface(inout Surface s, SurfaceContext c) {
    float along = 1.0 - s.uv.y, inside = pow(abs(dot(normalize(s.normal), c.viewDir)), 2.0);
    float dust = 0.85 + 0.15 * sin(s.position.x * 0.7 + s.position.y * 1.1 + c.time * 1.5);
    s.albedo = float4(float3(1.0, 0.80, 0.46) * 0.55, u.strength * along * along * inside * dust);
    s.unlit = true;
}
