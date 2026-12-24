#pragma once
// Shading of materials with sheen, stretched highlights or a thin film.

namespace haniya::renderer::detail {

// Cloth, brushed metal and thin films, in front of the lighting that uses them.
constexpr const char* layeredShading = R"(
static const float PI = 3.14159265;

// What a pipeline may need, so that others are compiled without it: 1 the extension of a material, with a clear coat,
// 2 sheen, stretched highlights and thin films. Matches materialFeatures in MaterialPipelines.cpp.
[vk::constant_id(4000)] const uint _haniyaFeatures = 3u;
bool _haniyaExtends() { return (_haniyaFeatures & 1u) != 0u; }
bool _haniyaLayers() { return (_haniyaFeatures & 2u) != 0u; }

// Colours of a thin film over a surface that reflects f0, by Belcour and Barla: what light of the two sides of the film adds up to.
float3 _haniyaFilmHue(float path, float3 shift) {
    float phase = 2.0 * PI * path * 1e-9, square = phase * phase;
    float3 value = float3(5.4856e-13, 4.4201e-13, 5.2481e-13), place = float3(1.6810e+06, 1.7953e+06, 2.2084e+06), spread = float3(4.3278e+09, 9.3046e+09, 6.6121e+09);
    float3 xyz = value * sqrt(2.0 * PI * spread) * cos(place * phase + shift) * exp(-square * spread);
    xyz.x += 9.7470e-14 * sqrt(2.0 * PI * 4.5282e+09) * cos(2.2399e+06 * phase + shift.x) * exp(-4.5282e+09 * square);
    xyz /= 1.0685e-7;
    return float3(dot(xyz, float3(3.2404542, -1.5371385, -0.4985314)), dot(xyz, float3(-0.9692660, 1.8760108, 0.0415560)), dot(xyz, float3(0.0556434, -0.2040259, 1.0572252)));
}

float3 _haniyaFilm(float3 f0, float ior, float thickness, float nv) {
    ior = lerp(1.0, ior, smoothstep(0.0, 0.03, thickness));
    float inside = 1.0 - (1.0 - nv * nv) / (ior * ior);
    if (inside < 0.0)
        return float3(1.0, 1.0, 1.0);
    inside = sqrt(inside);
    float first = (ior - 1.0) / (ior + 1.0);
    first = first * first;
    float outer = first + (1.0 - first) * pow(1.0 - nv, 5.0), through = 1.0 - outer;
    float3 root = sqrt(clamp(f0, 0.0, 0.9999)), below = (1.0 + root) / (1.0 - root);
    float3 facing = (below - ior) / (below + ior);
    facing *= facing;
    float3 inner = facing + (1.0 - facing) * pow(1.0 - inside, 5.0);
    float3 shift = PI + select(below < ior, float3(PI, PI, PI), float3(0.0, 0.0, 0.0));
    float3 both = clamp(outer * inner, 1e-5, 0.9999), bounce = sqrt(both), between = through * through * inner / (1.0 - both);
    float path = 2.0 * ior * thickness * inside;
    float3 sum = outer + between, part = between - through;
    for (int m = 1; m <= 2; ++m) {
        part *= bounce;
        sum += part * 2.0 * _haniyaFilmHue(float(m) * path, float(m) * shift);
    }
    return max(sum, 0.0);
}

// Fibres that stand on a surface, by Estevez and Kulla: distribution times visibility.
float _haniyaFibreShade(float x, float alpha) {
    float t = (1.0 - alpha) * (1.0 - alpha);
    float a = lerp(21.5473, 25.3245, t), b = lerp(3.82987, 3.32435, t), c = lerp(0.19823, 0.16801, t), d = lerp(-1.97760, -1.27393, t), e = lerp(-4.32054, -4.85967, t);
    return a / (1.0 + b * pow(x, c)) + d * x + e;
}
float _haniyaFibreHide(float x, float alpha) {
    return exp(x < 0.5 ? _haniyaFibreShade(x, alpha) : 2.0 * _haniyaFibreShade(0.5, alpha) - _haniyaFibreShade(1.0 - x, alpha));
}
float _haniyaSheen(float nh, float nl, float nv, float alpha) {
    float turned = max(1.0 - nh * nh, 0.0078125), sharp = 1.0 / alpha;
    float distribution = (2.0 + sharp) * pow(turned, sharp * 0.5) / (2.0 * PI);
    return distribution * saturate(1.0 / ((1.0 + _haniyaFibreHide(nv, alpha) + _haniyaFibreHide(nl, alpha)) * (4.0 * nv * nl)));
}
// The part of light from everywhere that the fibres send towards the eye; fitted to the integral of the above.
float _haniyaSheenAll(float nv, float roughness) {
    float r = max(roughness, 0.1), x = 1.0 - nv;
    float4 f = float4(1.9244, -7.636, 6.2063, 3.5115 - 3.4283 / (r + 0.05)) + r * float4(-6.6268, 17.7597, -13.5658, 0.0) + r * r * float4(2.7075, -8.3359, 7.398, 0.0);
    return saturate(exp(f.x + f.y * x + f.z * x * x * x + f.w * nv * nv));
}

// Highlights longer along t than along b, both in the surface: distribution times visibility.
float _haniyaStretched(float3 h, float3 l, float3 v, float nh, float nl, float nv, float3 t, float3 b, float along, float across) {
    float a2 = along * across;
    float3 f = float3(across * dot(t, h), along * dot(b, h), a2 * nh);
    float w = a2 / dot(f, f);
    float eye = nl * length(float3(along * dot(t, v), across * dot(b, v), nv)), lamp = nv * length(float3(along * dot(t, l), across * dot(b, l), nl));
    return a2 * w * w / PI * saturate(0.5 / max(eye + lamp, 1e-6));
}
)";
}  // namespace haniya::renderer::detail
