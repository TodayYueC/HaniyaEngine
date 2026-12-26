// The last hand: a dark line around everything, the grain of the paper, and an edge that the ink has not reached.
float grain(float2 p) { return frac(sin(dot(floor(p), float2(12.9898, 78.233))) * 43758.5453); }
float soft(float2 p) { float2 f = frac(p); f = f * f * (3.0 - 2.0 * f); return lerp(lerp(grain(p), grain(p + float2(1, 0)), f.x), lerp(grain(p + float2(0, 1)), grain(p + 1.0), f.x), f.y); }
float away(float2 uv) { return linearizeDepth(sceneDepth(uv)); }
float4 effect(float2 uv) {
    float2 one = u.wide / passSize();
    float3 colour = source(uv).rgb;
    float d = away(uv), l = away(uv - float2(one.x, 0)), r = away(uv + float2(one.x, 0)), t = away(uv - float2(0, one.y)), b = away(uv + float2(0, one.y));
    // A flat surface changes evenly, an edge does not.
    float edge = max(abs(l + r - 2.0 * d), abs(t + b - 2.0 * d)) / max(d, 0.1);
    float ink = smoothstep(0.006, 0.016, edge) * (1.0 - smoothstep(60.0, 90.0, d));
    colour = lerp(colour, u.ink.rgb * 0.35, ink * 0.92);
    float2 p = uv * passSize();
    colour *= 0.95 + 0.1 * grain(p * 0.7);
    float2 m = (uv - 0.5) * 2.0;
    colour = lerp(colour, u.ink.rgb * 0.25, smoothstep(1.0, 1.95, dot(m, m) + 0.22 * (soft(p / 9.0) + soft(p / 3.5) - 1.0)));
    return float4(colour, 1.0);
}
