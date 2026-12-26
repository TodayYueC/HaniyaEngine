// Little lights and puffs that the game moves itself: place and size, then colour; alpha below 0 is added to the picture without covering it.
struct Spark { float4 at : SV_Position; float2 corner : CORNER; nointerpolation float4 color : COLOR0; };
[shader("vertex")]
Spark vsMain(uint v : SV_VertexID, uint i : SV_VulkanInstanceID) {
    bindMaterial(0u);
    float4 place = asfloat(buffer_sparks.Load4(i * 32u));
    float2 corner = float2(v == 1 || v == 2 || v == 4 ? 1.0 : -1.0, v == 2 || v == 4 || v == 5 ? 1.0 : -1.0);
    Spark o;
    o.corner = corner;
    o.color = asfloat(buffer_sparks.Load4(i * 32u + 16u));
    o.at = project(place.xyz + (u.right.xyz * corner.x + u.upward.xyz * corner.y) * place.w);
    return o;
}
[shader("fragment")]
float4 fsMain(Spark i) : SV_Target {
    float edge = 1.0 - smoothstep(0.15, 1.0, length(i.corner));
    bool light = i.color.a < 0.0;
    float a = abs(i.color.a) * edge;
    return float4(i.color.rgb * a, light ? 0.0 : a);
}
