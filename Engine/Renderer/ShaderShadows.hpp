#pragma once
// Slang shadows shared by every material module, before `lighting`: how much of a light reaches a surface, from cascades and
// from the maps of lamps, with edges as sharp as the maps or as soft as the size of the light makes them.

namespace haniya::renderer::detail {
constexpr const char* shadowing = R"(
ShadowMap _haniyaShadowMap(FrameHeader header, uint index) {
    return buffers[pc.frame].Load<ShadowMap>(lightsOffset + header.lightCount * 64 + index * 96);
}

// Which of the four texels around the corner `at` of texels let light with this depth pass: (0, 1), (1, 1), (1, 0), (0, 0).
float4 _haniyaPass4(uint image, uint nearest, float2 at, float2 texel, float depth) {
    // The descriptors are constant across the draw. Only texel coordinates vary.
    return step(depth.xxxx, textures[image].GatherRed(samplers[nearest], at * texel));
}
float2 _haniyaTexel(uint image) {
    uint w, h;
    textures[image].GetDimensions(w, h);
    return 1.0 / float2(w, h);
}

// Fraction of light reaching texel position `at` of one map: a box three texels wide, weighted by the
// part of each texel it covers, so the result moves smoothly with the position.
float _haniyaBoxLight(uint image, uint nearest, float4 place, float2 at, float depth) {
    float2 corner = at - 0.5, base = floor(corner), part = corner - base, texel = _haniyaTexel(image);
    base = clamp(base, place.xy + 1.0, place.xy + place.z - 3.0);
    float2 a = 1.0 - part;
    float4 p = _haniyaPass4(image, nearest, base, texel, depth), q = _haniyaPass4(image, nearest, base + float2(2.0, 0.0), texel, depth);
    float4 r = _haniyaPass4(image, nearest, base + float2(0.0, 2.0), texel, depth), t = _haniyaPass4(image, nearest, base + 2.0, texel, depth);
    float lit = a.y * (a.x * p.w + p.z + q.w + part.x * q.z) + a.x * p.x + p.y + q.x + part.x * q.y +
                a.x * r.w + r.z + t.w + part.x * t.z + part.y * (a.x * r.x + r.y + t.x + part.x * t.y);
    return lit / 9.0;
}

// The same over the four texels around the position.
float _haniyaPointLight(uint image, uint nearest, float4 place, float2 at, float2 texel, float depth) {
    float2 corner = clamp(at - 0.5, place.xy, place.xy + place.z - 1.01), base = floor(corner), part = corner - base;
    float4 p = _haniyaPass4(image, nearest, base + 1.0, texel, depth);
    return lerp(lerp(p.w, p.z, part.x), lerp(p.x, p.y, part.x), part.y);
}

// Which side of a point light sees a direction from it.
uint _haniyaSide(float3 d) {
    float3 a = abs(d);
    return a.x >= a.y && a.x >= a.z ? (d.x < 0.0 ? 1u : 0u) : a.y >= a.z ? (d.y < 0.0 ? 3u : 2u) : (d.z < 0.0 ? 5u : 4u);
}

// n places that fill a disc evenly, one after the other: each a golden angle further, turned by an angle of its own for each pixel.
struct _HaniyaDisc {
    float2 along;
    float part;
    [mutating] float2 next(float step) {
        float2 at = along * sqrt(part);
        along = float2(along.x * -0.73736888 - along.y * 0.67549029, along.x * 0.67549029 + along.y * -0.73736888);
        part += step;
        return at;
    }
};
_HaniyaDisc _haniyaDisc(float turn, float step) {
    _HaniyaDisc d;
    d.along = float2(cos(turn), sin(turn));
    d.part = step * 0.5;
    return d;
}

float _haniyaTurn(FrameHeader header, float2 pixel) {
    pixel += 5.588238 * float(header.softness >> 16);
    return 6.2831853 * frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715))));
}

// Two directions along the surface as the light sees it: steps of one unit across the light stay on the surface.
struct _HaniyaSpread { float3 u, v; };
_HaniyaSpread _haniyaSpread(float3 normal, float3 light) {
    float3 u = normalize(cross(abs(light.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0), light)), v = cross(light, u);
    // Seen from low angles the surface runs away from the light; only so far, for normals of textures point anywhere.
    float up = max(dot(normal, light), 0.2);
    _HaniyaSpread s;
    s.u = u - light * (dot(normal, u) / up);
    s.v = v - light * (dot(normal, v) / up);
    return s;
}

float3 _haniyaInCascade(ShadowMap map, float3 position) {
    float4 p = float4(position, 1.0);
    float3 clip = float3(dot(map.row0, p), dot(map.row1, p), dot(map.row2, p));
    // Nothing is drawn behind the far plane, so nothing there lies in the shadow of it.
    return float3(map.place.xy + (clip.xy * float2(0.5, -0.5) + 0.5) * map.place.z, min(clip.z, 1.0));
}

// One cascade, the light coming from a disc instead of a point: how wide the edge is depends on how far behind the caster the surface is.
float _haniyaSoftCascade(FrameHeader header, ShadowMap map, float reach, float3 position, float3 normal, float3 light, float2 pixel) {
    uint count = header.softness & 0xffffu;
    float turn = _haniyaTurn(header, pixel), step = 1.0 / float(count), texel = map.info.x, behind = 0.0, found = 0.0;
    _HaniyaSpread spread = _haniyaSpread(normal, light);
    int2 low = int2(map.place.xy), high = low + int(map.place.z) - 1;
    _HaniyaDisc disc = _haniyaDisc(turn, step);
    for (uint k = 0; k < count; ++k) {
        float2 o = disc.next(step) * reach;
        float3 at = _haniyaInCascade(map, position + spread.u * o.x + spread.v * o.y);
        float stored = textures[pc.shadowMap].Load(int3(clamp(int2(at.xy), low, high), 0)).r;
        if (stored + map.info.w < at.z) {
            behind += at.z - stored;
            found += 1.0;
        }
    }
    if (found == 0.0 || found == float(count))
        return found == 0.0 ? 1.0 : 0.0;
    float width = min(behind / found * map.info.y * map.place.w, reach) + texel, lit = 0.0;
    float2 size = _haniyaTexel(pc.shadowMap);
    disc = _haniyaDisc(turn, step);
    for (uint j = 0; j < count; ++j) {
        float2 o = disc.next(step) * width;
        float3 at = _haniyaInCascade(map, position + spread.u * o.x + spread.v * o.y);
        lit += _haniyaPointLight(pc.shadowMap, header.cascades >> 8, map.place, at.xy, size, at.z - map.info.w);
    }
    return lit * step;
}

// Fraction of a directional light reaching a point, from the first cascade that holds it, sampled a
// texel along the normal to avoid acne. The outer tenth of a cascade blends into the next one, and
// of the last into full light: 1 outside every cascade.
float _haniyaSunShadow(FrameHeader header, uint first, float3 position, float3 normal, float3 light, float2 pixel) {
    float lit = 0.0, left = 1.0;
    for (uint c = 0; c < (header.cascades & 255u); ++c) {
        ShadowMap map = _haniyaShadowMap(header, first + c);
        float limit = 1.0 - max(0.03, 6.0 / map.place.z);  // keeps the filter inside its part of the texture
        float3 from = position + normal * map.info.x * map.info.z;
        float4 p = float4(from, 1.0);
        float3 clip = float3(dot(map.row0, p), dot(map.row1, p), dot(map.row2, p));
        float edge = max(abs(clip.x), abs(clip.y)), reach = 0.0;
        if (map.place.w > 0.0) {
            // As far around as casters can be away, but no further than an eighth of the map; the places have to be inside of it.
            reach = min(map.place.w * saturate(clip.z) * map.info.y, map.place.z * map.info.x * 0.125) + map.info.x;
            limit = min(limit, 1.0 - 2.0 * (reach / map.info.x + 2.0) / map.place.z);
        }
        if (edge > limit || clip.z < 0.0 || clip.z > 1.0)
            continue;
        float share = left * saturate((limit - edge) * 10.0);
        lit += share * (map.place.w > 0.0 ? _haniyaSoftCascade(header, map, reach, from, normal, light, pixel)
                                          : _haniyaBoxLight(pc.shadowMap, header.cascades >> 8, map.place, _haniyaInCascade(map, from).xy, clip.z - map.info.w));
        left -= share;
        if (left < 0.004)
            break;
    }
    return lit + left;
}

// Where the map of a lamp has a point with these coordinates in clip space: texels, and the depth there.
float3 _haniyaInLamp(float4 place, float4 clip) {
    float w = max(clip.w, 1e-4);
    return float3(place.xy + (clip.xy / w * float2(0.5, -0.5) + 0.5) * place.z, clip.z / w);
}

// The surface around a point as one map sees it: clip coordinates there, and how they change along the two directions of a spread.
struct _HaniyaPatch { float4 at, u, v, place; float inside; };
float4 _haniyaClip(ShadowMap map, float4 p) { return float4(dot(map.row0, p), dot(map.row1, p), dot(map.row2, p), dot(map.row3, p)); }
_HaniyaPatch _haniyaPatch(ShadowMap map, float3 from, _HaniyaSpread spread) {
    _HaniyaPatch p;
    p.at = _haniyaClip(map, float4(from, 1.0));
    p.u = _haniyaClip(map, float4(spread.u, 0.0));
    p.v = _haniyaClip(map, float4(spread.v, 0.0));
    p.place = map.place;
    p.inside = 1.0 - 2.0 / map.place.z;
    return p;
}
// One place of the disc in its map; that of another side of a point light where it leaves the first.
float3 _haniyaTouch(FrameHeader header, uint first, bool point, float3 lamp, float3 from, _HaniyaSpread spread, _HaniyaPatch patch, float2 o, out float4 place) {
    float4 clip = patch.at + patch.u * o.x + patch.v * o.y;
    place = patch.place;
    if (point && max(abs(clip.x), abs(clip.y)) > clip.w * patch.inside) {
        float3 p = from + spread.u * o.x + spread.v * o.y;
        ShadowMap map = _haniyaShadowMap(header, first + _haniyaSide(p - lamp));
        clip = _haniyaClip(map, float4(p, 1.0));
        place = map.place;
    }
    return _haniyaInLamp(place, clip);
}

float _haniyaLampShadow(FrameHeader header, LightData lamp, float3 position, float3 normal, float3 light, float2 pixel) {
    uint first = lamp.shadows - 1u;
    bool point = lamp.vector.w < 1.5;
    float3 away = position - lamp.vector.xyz;
    ShadowMap map = _haniyaShadowMap(header, point ? first + _haniyaSide(away) : first);
    float distance = length(away), texel = map.info.x * distance, near = map.info.y, far = map.info.w, radius = map.place.w;
    if (distance <= near)
        return 1.0;
    // Away from the surface by some texels, and half of one towards the light.
    float3 from = position + normal * (texel * map.info.z) + light * (texel * 0.5);
    if (radius <= 0.0) {
        float3 at = _haniyaInLamp(map.place, _haniyaClip(map, float4(from, 1.0)));
        return _haniyaBoxLight(header.lampShadows, header.cascades >> 8, map.place, at.xy, at.z);
    }
    uint count = header.softness & 0xffffu;
    float turn = _haniyaTurn(header, pixel), step = 1.0 / float(count), sum = 0.0, all = 0.0, found = 0.0;
    float2 size = _haniyaTexel(header.lampShadows);
    float4 place;
    _HaniyaSpread spread = _haniyaSpread(normal, light);
    _HaniyaPatch patch = _haniyaPatch(map, from, spread);
    _HaniyaDisc disc = _haniyaDisc(turn, step);
    for (uint k = 0; k < count; ++k) {
        float3 at = _haniyaTouch(header, first, point, lamp.vector.xyz, from, spread, patch, disc.next(step) * (radius + texel), place);
        float stored = textures[header.lampShadows].Load(int3(int2(clamp(at.xy, place.xy, place.xy + place.z - 1.0)), 0)).r;
        if (stored < at.z) {
            sum += near * far / (far - stored * (far - near));
            all += near * far / (far - at.z * (far - near));
            found += 1.0;
        }
    }
    if (found == 0.0 || found == float(count))
        return found == 0.0 ? 1.0 : 0.0;
    float width = min(radius * (all - sum) / sum, distance * 0.5) + texel, lit = 0.0;
    disc = _haniyaDisc(turn, step);
    for (uint j = 0; j < count; ++j) {
        float3 at = _haniyaTouch(header, first, point, lamp.vector.xyz, from, spread, patch, disc.next(step) * width, place);
        lit += _haniyaPointLight(header.lampShadows, header.cascades >> 8, place, at.xy, size, at.z);
    }
    return lit * step;
}

float _haniyaShadow(FrameHeader header, LightData light, Surface s, float3 normal, float3 direction) {
    if ((pc.hasShadowMap & 1u) == 0u || light.shadows == 0u)
        return 1.0;
    return light.vector.w < 0.5 ? _haniyaSunShadow(header, light.shadows - 1u, s.position, normal, direction, s.pixel)
                                : _haniyaLampShadow(header, light, s.position, normal, direction, s.pixel);
}
)";
}  // namespace haniya::renderer::detail
