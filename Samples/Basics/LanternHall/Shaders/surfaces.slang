// What the light pass has to know about each pixel, whatever material drew it.
Outputs output(Surface s, SurfaceContext ctx) {
    Outputs o;
    o.color = float4(s.albedo.rgb, s.metallic);
    o.normal = float4(s.normal, s.roughness);
    o.glow = float4(s.emissive, 1);
    return o;
}
