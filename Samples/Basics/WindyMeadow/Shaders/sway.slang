// Stems bend far in the wind, more so higher up. Only the graphics card knows where a flower is.
void vertex(inout VertexInput v, DrawContext ctx) {
    float3 root = mul(ctx.model, float4(0, 0, 0, 1)).xyz;
    float bend = 0.55 * sin(ctx.time * 1.7 + root.x * 0.6 + root.z * 0.35) + 0.2 * sin(ctx.time * 3.1 + root.x * 2.0);
    float up = v.position.y;
    v.position.x += bend * up * up;
    v.position.y -= 0.35 * bend * bend * up * up;
}

// params[0] of the instance: how much it glows, because the mouse is on it.
void surface(inout Surface s, SurfaceContext ctx) {
    s.emissive += s.albedo.rgb * s.instance.x * 2.5;
}
