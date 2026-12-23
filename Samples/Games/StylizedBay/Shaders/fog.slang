// Distance fades into the colour the sky has in that direction, so the far islands become paper cut-outs.

float3 haze(float3 dir, float3 sun, float day) {
    float toward = pow(saturate(dot(normalize(dir.xz + 1e-4), normalize(sun.xz)) * 0.5 + 0.5), 2.0);
    float3 golden = lerp(float3(0.62, 0.76, 0.80), float3(1.15, 0.72, 0.42), toward);
    float3 dusk = lerp(float3(0.13, 0.14, 0.30), float3(0.88, 0.32, 0.26), toward);
    return lerp(dusk, golden, day);
}

float3 fog(float3 rgb, float distance, float3 position, EnvContext env) {
    float day = smoothstep(0.02, 0.34, env.sunDir.y);
    float amount = 1.0 - exp(-pow(max(distance - 12.0, 0.0) * 0.0052, 1.35));
    return lerp(rgb, haze(position - env.eye, env.sunDir, day), saturate(amount));
}
