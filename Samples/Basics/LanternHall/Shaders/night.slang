float star(float3 d) {
    float3 cell = floor(d * 90.0), within = frac(d * 90.0) - 0.5;
    float3 h = frac(sin(float3(dot(cell, float3(127.1, 311.7, 74.7)), dot(cell, float3(269.5, 183.3, 246.1)), dot(cell, float3(113.5, 271.9, 124.6)))) * 43758.5453);
    return h.x > 0.985 ? smoothstep(0.16, 0.0, length(within - (h - 0.5) * 0.5)) * h.y : 0.0;
}

float3 sky(float3 dir, EnvContext ctx) {
    float3 color = lerp(u.low, u.high, pow(saturate(dir.y), 0.45));
    float toMoon = dot(dir, normalize(u.moon));
    color += float3(1.0, 0.95, 0.85) * (smoothstep(0.9985, 0.999, toMoon) * 2.5 + pow(saturate(toMoon), 60.0) * 0.12);
    return color + star(dir) * saturate(dir.y * 4.0);
}
