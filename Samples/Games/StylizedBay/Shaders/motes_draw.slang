struct Mote {
    float4 position : SV_Position;
    float2 corner : CORNER;
    nointerpolation float4 colour : COLOUR;
};

[shader("vertex")]
Mote vsMain(uint v : SV_VertexID, uint i : SV_VulkanInstanceID) {
    bindMaterial(0u);
    float4 place = asfloat(buffer_motes.Load4(i * 32u)), motion = asfloat(buffer_motes.Load4(i * 32u + 16u));
    float2 corner = float2(v == 1 || v == 2 || v == 4 ? 1.0 : -1.0, v == 2 || v == 4 || v == 5 ? 1.0 : -1.0);
    Mote o;
    o.corner = corner;
    o.position = project(place.xyz);
    float away = max(o.position.w, 0.01), own = frac(float(i) * 0.618034);
    float size;
    if (i < u.spray) {
        size = 0.035 + 0.045 * own;
        o.colour = float4(0.85, 0.95, 0.95, 0.75 * saturate(motion.w * 3.0));
    } else {
        float twinkle = pow(0.5 + 0.5 * sin(place.w * (1.0 + 2.5 * own) + own * 90.0), 4.0);
        size = 0.012 + 0.02 * own;
        o.colour = float4(u.warm.rgb * (0.5 + 0.8 * own), u.warm.a * (0.10 + 0.90 * twinkle));
        o.colour.a *= smoothstep(0.6, 2.5, away) * (1.0 - smoothstep(35.0, 55.0, away));
    }
    // Never thinner than a pixel: what is smaller gets fainter instead.
    float least = u.pixel * away, drawn = max(size, least);
    o.colour.a *= (size * size) / (drawn * drawn) < 1.0 ? max(size / drawn, 0.15) : 1.0;
    o.position.xy += corner * drawn * u.zoom * float2(1.0 / u.aspect, 1.0);
    return o;
}

[shader("fragment")]
float4 fsMain(Mote i) : SV_Target {
    float edge = 1.0 - smoothstep(0.35, 1.0, length(i.corner));
    return float4(i.colour.rgb, i.colour.a * edge);
}
