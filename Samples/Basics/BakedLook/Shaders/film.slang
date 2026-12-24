// Colours as film shows them: cool shadows, warm lights and a soft shoulder. Each pixel depends on its own colour alone.
float4 effect(float2 uv) {
    float3 c = source(uv).rgb;
    float light = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = lerp(float3(light, light, light), c, 1.12);
    c *= lerp(float3(0.9, 0.98, 1.12), float3(1.0 + 0.1 * u.warmth, 1.0, 1.0 - 0.14 * u.warmth), smoothstep(0.0, 0.6, light));
    return float4(c * c * (3.0 - 2.0 * saturate(c)) * 0.55 + c * 0.5, 1.0);
}
