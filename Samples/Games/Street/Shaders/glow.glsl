// params: strength
// Signal glow: the lit colour plus the signal colour itself, so lamps read at night.
vec4 shade(Surface s) {
    vec4 lit = standard(s);
    return vec4(lit.rgb + s.albedo.rgb * strength, lit.a);
}
