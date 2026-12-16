// params: strength
// Signal glow: the lit colour plus the signal colour itself, so lamps read at night.
float4 shade(Surface s) {
    float4 lit = standard(s);
    return float4(lit.rgb + s.albedo.rgb * strength, lit.a);
}
