// Each texel of `tiles` is the number of the tile that lies there: which colour, and how it is turned.
void surface(inout Surface s, SurfaceContext ctx) {
    float2 at = s.uv * float2(extent_tiles());
    uint tile = load_tiles(int2(at)).r;
    float2 p = frac(at);
    if ((tile & 4u) != 0u) p.x = 1.0 - p.x;
    static const float3 colours[4] = { float3(0.62, 0.55, 0.42), float3(0.28, 0.38, 0.36), float3(0.55, 0.3, 0.22), float3(0.16, 0.2, 0.27) };
    float line = smoothstep(0.02, 0.05, min(min(p.x, 1.0 - p.x), min(p.y, 1.0 - p.y)));
    float arc = smoothstep(0.02, 0.0, abs(length(p) - 0.5) - 0.08);
    s.albedo.rgb = lerp(colours[tile & 3u], float3(0.8, 0.76, 0.66), arc * 0.6) * lerp(0.45, 1.0, line);
    s.roughness = 0.75;
}
