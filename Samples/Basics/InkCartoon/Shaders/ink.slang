// The same mesh, grown by a few pixels along its normals wherever the camera is.
void vertex(inout VertexInput v, DrawContext ctx) {
    float3 world = mul(ctx.model, float4(v.position, 1)).xyz;
    v.position += normalize(v.normal) * u.pixels * distance(world, ctx.eye) * 1.1 / ctx.viewport.y;
}
