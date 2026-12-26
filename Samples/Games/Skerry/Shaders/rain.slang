// Rain as short cuts, around the place the camera looks at.
struct Drop { float4 at : SV_Position; float along : ALONG; nointerpolation float bright : BRIGHT; };
float3 hash(float n) { return frac(sin(float3(n * 12.9898, n * 78.233 + 1.7, n * 39.425 + 4.1)) * 43758.5453); }
[shader("vertex")]
Drop vsMain(uint v : SV_VertexID, uint i : SV_VulkanInstanceID) {
    bindMaterial(0u);
    float3 h = hash(float(i) + 1.0), way = normalize(float3(u.wind.x, -9.0, u.wind.z)), room = float3(46.0, 16.0, 34.0);
    float speed = 13.0 + 6.0 * h.y;
    float3 p = float3(h.x, frac(h.z * 7.31 + h.y), h.z) * room + way * speed * u.around.w;
    p = u.around.xyz + (frac((p - u.around.xyz) / room) - 0.5) * room;
    float along = v == 0 || v == 1 || v == 3 ? 0.0 : 1.0, side = v == 0 || v == 2 || v == 5 ? -1.0 : 1.0;
    Drop o;
    o.along = along; o.bright = 0.25 + 0.45 * h.x;
    o.at = project(p + way * along * (0.55 + 0.5 * h.y) + u.right.xyz * side * 0.012);
    return o;
}
[shader("fragment")]
float4 fsMain(Drop i) : SV_Target { bindMaterial(0u); float a = i.bright * i.along * 0.8; return float4(u.colour.rgb * a, a); }
