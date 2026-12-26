// airColor.a is how thick the air is, airSun.a how high the mist lies, airLow.a how thick that is.
float3 fog(float3 color, float distance, float3 position, EnvContext env) {
    float3 way = (position - env.eye) / max(distance, 1e-3);
    float toward = pow(saturate(dot(way, env.sunDir) * 0.5 + 0.5), 5.0);
    float far = 1.0 - exp(-pow(distance * u.airColor.a, 1.4));
    float low = (1.0 - exp(-distance * u.airLow.a)) * exp(-max(position.y - u.airSun.a, 0.0) * 0.35);
    color = lerp(color, u.airLow.rgb, saturate(low));
    return lerp(color, lerp(u.airColor.rgb, u.airSun.rgb, toward), saturate(far));
}
