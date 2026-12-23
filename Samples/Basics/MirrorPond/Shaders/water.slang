// The mirrored picture, bent by small waves, stronger the flatter one looks at the water.
void surface(inout Surface s, SurfaceContext ctx) {
    float2 p = s.position.xz;
    float2 slope = float2(cos(p.x * 5.0 + ctx.time * 1.3) + cos(p.y * 9.0 - ctx.time * 1.9 + p.x * 3.0), cos(p.y * 6.0 + ctx.time * 1.1) + cos(p.x * 8.0 + ctx.time * 1.7)) * 0.012;
    s.normal = normalize(float3(-slope.x, 1.0, -slope.y));
    float2 uv = s.pixel / ctx.viewport + slope * 0.45;
    float facing = saturate(dot(s.normal, ctx.viewDir)), share = 0.12 + 0.88 * pow(1.0 - facing, 3.0);
    // The mirrored camera sees the world the other way up.
    s.emissive = lerp(u.deep, sample_mirror(float2(uv.x, 1.0 - uv.y)).rgb, share);
}

// All light is in the picture already.
float3 light(Surface s, LightSample l, LightContext ctx) { return float3(0, 0, 0); }
float3 ambient(Surface s, AmbientContext ctx) { return float3(0, 0, 0); }
