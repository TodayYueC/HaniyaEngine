#pragma once
// Built-in Slang passes that smooth and scale the 3D image: temporal accumulation, edge blending
// after tone mapping, resampling, and the copies multisampled scene passes need. Baked like the others.

namespace haniya::renderer::detail {
constexpr const char* smoothingShader = R"(
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState samplers[];

struct SmoothingConstants {
    float4 past0, past1, past2, past3;  // clip space of this frame, unjittered, to the previous one's
    uint image, depth, motion, pastImage, pastState, sampler;
    uint flags;       // temporal: 1 no history, 2 orthographic | others: 1 gamma-encode, 2 the input is gamma-encoded
    float near;
    float4 rect;      // pixels: x, y, width, height
    float2 jitter;    // clip space
    float far, frames;  // frames: longest average of the history
};
[[vk::push_constant]] ConstantBuffer<SmoothingConstants> pc;

struct FullOut { float4 position : SV_Position; };

[shader("vertex")]
FullOut fullVertex(uint id : SV_VertexID) {
    float2 corner = float2((id << 1) & 2, id & 2);
    FullOut o;
    o.position = float4(corner * 2.0 - 1.0, 1.0, 1.0);
    return o;
}

float4 texelAt(uint slot, int2 p) { return textures[NonUniformResourceIndex(slot)].Load(int3(p, 0)); }
float4 linearAt(uint slot, float2 uv) {
    return textures[NonUniformResourceIndex(slot)].SampleLevel(samplers[NonUniformResourceIndex(pc.sampler)], uv, 0.0);
}
float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float distanceOf(float depth) {
    if ((pc.flags & 2u) != 0u)
        return pc.near + depth * (pc.far - pc.near);
    return pc.near * pc.far / max(pc.far - depth * (pc.far - pc.near), 1e-6);
}

float3 toYcocg(float3 c) {
    return float3(dot(c, float3(0.25, 0.5, 0.25)), 0.5 * (c.r - c.b), dot(c, float3(-0.25, 0.5, -0.25)));
}
float3 fromYcocg(float3 c) { return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }

// Catmull-Rom from five bilinear fetches; the corners it skips carry almost no weight.
float3 sharpAt(uint slot, float2 pixel, float2 size, float4 bounds) {
    float2 centre = floor(pixel - 0.5) + 0.5;
    float2 f = pixel - centre;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 low = bounds.xy, high = bounds.xy + bounds.zw - 0.5;
    float2 p0 = clamp(centre - 1.0, low + 0.5, high) / size;
    float2 p12 = clamp(centre + w2 / w12, low + 0.5, high) / size;
    float2 p3 = clamp(centre + 2.0, low + 0.5, high) / size;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    sum += float4(linearAt(slot, float2(p12.x, p0.y)).rgb, 1.0) * (w12.x * w0.y);
    sum += float4(linearAt(slot, float2(p0.x, p12.y)).rgb, 1.0) * (w0.x * w12.y);
    sum += float4(linearAt(slot, p12).rgb, 1.0) * (w12.x * w12.y);
    sum += float4(linearAt(slot, float2(p3.x, p12.y)).rgb, 1.0) * (w3.x * w12.y);
    sum += float4(linearAt(slot, float2(p12.x, p3.y)).rgb, 1.0) * (w12.x * w3.y);
    return sum.rgb / sum.a;
}

struct TemporalOut {
    float4 colour : SV_Target0;
    float4 state : SV_Target1;  // view distance, frames in the average, how long the history has disagreed
};

[shader("fragment")]
TemporalOut temporalFragment(FullOut i) {
    int2 p = int2(i.position.xy);
    int2 low = int2(pc.rect.xy), high = low + int2(pc.rect.zw) - 1;
    float2 jitter = pc.jitter * float2(0.5, -0.5) * pc.rect.zw;  // in pixels

    // This frame around the pixel, weighted by how far each jittered sample lies from its centre;
    // the nearest surface decides the motion, so outlines move with the object in front.
    float3 mean = float3(0, 0, 0), square = float3(0, 0, 0), sum = float3(0, 0, 0);
    float weight = 0.0, nearest = 2.0;
    int2 front = p;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x) {
            int2 q = clamp(p + int2(x, y), low, high);
            float3 c = max(texelAt(pc.image, q).rgb, float3(0, 0, 0));
            float3 y3 = toYcocg(c / (1.0 + luma(c)));
            mean += y3;
            square += y3 * y3;
            float2 away = float2(x, y) - jitter;
            float w = exp(-5.0 * dot(away, away));
            sum += y3 * w;
            weight += w;
            float d = texelAt(pc.depth, q).r;
            if (d < nearest) { nearest = d; front = q; }
        }
    float3 now = sum / weight;
    mean /= 9.0;
    float3 spread = sqrt(max(square / 9.0 - mean * mean, float3(0, 0, 0)));

    float2 uv = (float2(p) + 0.5 - pc.rect.xy) / pc.rect.zw;
    float2 travel;      // where the surface came from, in uv of the view
    float expected;     // how far it was then; 0 when it was not there
    float4 motion = pc.motion == 0xffffffffu ? float4(0, 0, 0, 0) : texelAt(pc.motion, front);
    if (motion.w > 0.5) {
        travel = motion.xy;
        expected = motion.z;
    } else {
        float2 at = (float2(front) + 0.5 - pc.rect.xy) / pc.rect.zw;
        float4 clip = float4(float2(at.x * 2.0 - 1.0, 1.0 - at.y * 2.0) - pc.jitter, nearest, 1.0);
        float4 past = float4(dot(pc.past0, clip), dot(pc.past1, clip), dot(pc.past2, clip), dot(pc.past3, clip));
        expected = past.w > 0.0 ? distanceOf(past.z / past.w) : 0.0;
        travel = past.w > 0.0 ? (clip.xy - past.xy / past.w) * float2(0.5, -0.5) : float2(0, 0);
    }
    float2 from = uv - travel;
    float frames = 0.0, doubt = 0.0;
    float3 old = now;
    float moved = length(travel * pc.rect.zw);
    if ((pc.flags & 1u) == 0u && expected > 0.0 && all(from >= 0.0) && all(from <= 1.0)) {
        float2 size;
        textures[NonUniformResourceIndex(pc.pastImage)].GetDimensions(size.x, size.y);
        float2 at = from * pc.rect.zw + pc.rect.xy;
        // Uncovered ground: everything the history holds here lay in front of this surface.
        int2 around = clamp(int2(at), low, high);
        float farthest = 0.0, known = 1e6;
        [unroll] for (int y = -1; y <= 1; ++y)
            [unroll] for (int x = -1; x <= 1; ++x) {
                float2 state = texelAt(pc.pastState, clamp(around + int2(x, y), low, high)).rg;
                farthest = max(farthest, state.x);
                known = min(known, state.y);
            }
        if (farthest * 1.05 + pc.near >= expected) {
            float3 c = max(sharpAt(pc.pastImage, at, size, pc.rect), float3(0, 0, 0));
            old = toYcocg(c / (1.0 + luma(c)));
            // Keep the history inside the colours seen now. A still picture gets more room, which
            // is what lets lines thinner than a pixel settle.
            float reach = lerp(1.6, 1.0, saturate(moved * 2.0));
            float3 box = spread * reach + 1e-4;
            float3 offset = old - mean;
            float3 ratio = abs(offset) / box;
            float over = max(ratio.x, max(ratio.y, ratio.z));
            // A line thinner than a pixel is missing from some jittered frames. What stands still may
            // disagree with the history for a few frames before that counts as a change.
            doubt = max(texelAt(pc.pastState, around).z + (over > 1.0 ? 1.0 : -3.0), 0.0);
            if (over > 1.0 && (moved > 0.05 || doubt > 6.0))
                old = mean + offset / over;
            doubt = min(doubt, 8.0);
            frames = max(known, 1.0);
        }
    }
    float longest = lerp(pc.frames, pc.frames * 0.5, saturate(moved));
    frames = min(frames + 1.0, longest);
    float3 mixed = fromYcocg(lerp(old, now, 1.0 / frames));
    mixed = max(mixed, float3(0, 0, 0));
    TemporalOut o;
    o.colour = float4(mixed / max(1.0 - luma(mixed), 1e-4), texelAt(pc.image, p).a);
    o.state = float4(distanceOf(nearest), frames, doubt, 0.0);
    return o;
}

// Edge blending on perceived brightness, after the idea of FXAA (Lottes 2009): find the edge
// through a pixel, walk along it to both ends and shift the sample by where the pixel sits.
float3 shown(float3 c) {
    return (pc.flags & 2u) != 0u ? c : pow(max(c, float3(0, 0, 0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
}
float shownLuma(float2 uv) { return luma(shown(linearAt(pc.image, uv).rgb)); }
float shownTexel(int2 p) { return luma(shown(texelAt(pc.image, p).rgb)); }

float4 edgeBlended(float2 pixel) {
    float2 size;
    textures[NonUniformResourceIndex(pc.image)].GetDimensions(size.x, size.y);
    int2 p = int2(pixel), last = int2(size) - 1;
    float4 centre = texelAt(pc.image, p);
    float m = luma(shown(centre.rgb));
    float n = shownTexel(clamp(p + int2(0, -1), int2(0, 0), last)), s = shownTexel(clamp(p + int2(0, 1), int2(0, 0), last));
    float w = shownTexel(clamp(p + int2(-1, 0), int2(0, 0), last)), e = shownTexel(clamp(p + int2(1, 0), int2(0, 0), last));
    float top = max(m, max(max(n, s), max(w, e))), bottom = min(m, min(min(n, s), min(w, e)));
    float range = top - bottom;
    if (range < max(0.0312, top * 0.125))
        return centre;
    float nw = shownTexel(clamp(p + int2(-1, -1), int2(0, 0), last)), ne = shownTexel(clamp(p + int2(1, -1), int2(0, 0), last));
    float sw = shownTexel(clamp(p + int2(-1, 1), int2(0, 0), last)), se = shownTexel(clamp(p + int2(1, 1), int2(0, 0), last));
    float across = abs(nw + ne - 2.0 * n) + 2.0 * abs(w + e - 2.0 * m) + abs(sw + se - 2.0 * s);
    float down = abs(nw + sw - 2.0 * w) + 2.0 * abs(n + s - 2.0 * m) + abs(ne + se - 2.0 * e);
    bool horizontal = down >= across;  // the edge runs left to right

    float a = horizontal ? n : w, b = horizontal ? s : e;
    bool towardsA = abs(a - m) >= abs(b - m);
    float gradient = max(abs(a - m), abs(b - m)) * 0.25;
    float2 texel = 1.0 / size;
    float2 side = (horizontal ? float2(0, texel.y) : float2(texel.x, 0)) * (towardsA ? -1.0 : 1.0);
    float2 along = horizontal ? float2(texel.x, 0) : float2(0, texel.y);
    float edge = 0.5 * (m + (towardsA ? a : b));
    float2 uv = pixel * texel, start = uv + side * 0.5;

    static const float steps[10] = {1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 4.0, 8.0};
    float2 back = start, ahead = start;
    float backEnd = 0.0, aheadEnd = 0.0;
    bool backDone = false, aheadDone = false;
    for (int k = 0; k < 10 && !(backDone && aheadDone); ++k) {
        if (!backDone) { back -= along * steps[k]; backEnd = shownLuma(back) - edge; backDone = abs(backEnd) >= gradient; }
        if (!aheadDone) { ahead += along * steps[k]; aheadEnd = shownLuma(ahead) - edge; aheadDone = abs(aheadEnd) >= gradient; }
    }
    float toBack = horizontal ? uv.x - back.x : uv.y - back.y;
    float toAhead = horizontal ? ahead.x - uv.x : ahead.y - uv.y;
    bool backNearer = toBack < toAhead;
    float ending = backNearer ? backEnd : aheadEnd;
    float shift = 0.0;
    if ((ending < 0.0) != (m - edge < 0.0))  // this end belongs to the other side
        shift = 0.5 - min(toBack, toAhead) / (toBack + toAhead);
    // Dots and lines one pixel wide have no edge to walk along; soften them by their contrast.
    float blurred = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0;
    float fine = smoothstep(0.0, 1.0, saturate(abs(blurred - m) / range));
    shift = max(shift, fine * fine * 0.75);
    return float4(linearAt(pc.image, uv + side * shift).rgb, centre.a);
}

float3 encoded(float3 c) {
    return (pc.flags & 1u) != 0u ? pow(max(c, float3(0, 0, 0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2)) : c;
}

[shader("fragment")]
float4 edgeFragment(FullOut i) : SV_Target {
    float4 c = edgeBlended(i.position.xy);
    return float4(encoded(c.rgb), c.a);
}

// Resamples to the size of `rect`: Catmull-Rom without overshoot when enlarging, an average of
// the covered pixels when reducing.
[shader("fragment")]
float4 resampleFragment(FullOut i) : SV_Target {
    float2 size;
    textures[NonUniformResourceIndex(pc.image)].GetDimensions(size.x, size.y);
    float2 ratio = size / pc.rect.zw, at = i.position.xy * ratio;
    float3 c;
    float alpha = linearAt(pc.image, at / size).a;
    if (all(ratio <= 1.0)) {
        int2 base = int2(floor(at - 0.5)), last = int2(size) - 1;
        float3 low = float3(1e30, 1e30, 1e30), high = -low;
        [unroll] for (int k = 0; k < 4; ++k) {
            float3 t = texelAt(pc.image, clamp(base + int2(k & 1, k >> 1), int2(0, 0), last)).rgb;
            low = min(low, t);
            high = max(high, t);
        }
        c = clamp(sharpAt(pc.image, at, size, float4(0, 0, size)), low, high);
    } else {
        int2 taps = clamp(int2(ceil(ratio)), int2(1, 1), int2(8, 8));
        c = float3(0, 0, 0);
        for (int y = 0; y < taps.y; ++y)
            for (int x = 0; x < taps.x; ++x)
                c += linearAt(pc.image, (at + ((float2(x, y) + 0.5) / float2(taps) - 0.5) * ratio) / size).rgb;
        c /= float(taps.x * taps.y);
    }
    return float4(encoded(c), alpha);
}

[shader("fragment")]
float4 copyFragment(FullOut i) : SV_Target { return texelAt(pc.image, int2(i.position.xy)); }

// The nearest depth texel for another size, written as colour.
[shader("fragment")]
float4 depthFragment(FullOut i) : SV_Target {
    float2 size;
    textures[NonUniformResourceIndex(pc.depth)].GetDimensions(size.x, size.y);
    return float4(texelAt(pc.depth, clamp(int2(i.position.xy * size / pc.rect.zw), int2(0, 0), int2(size) - 1)).r, 0, 0, 0);
}

// Puts a finished image and its depth back into multisampled targets.
[shader("fragment")]
float4 restoreFragment(FullOut i, out float depth : SV_Depth) : SV_Target {
    depth = texelAt(pc.depth, int2(i.position.xy)).r;
    return texelAt(pc.image, int2(i.position.xy));
}
)";
}  // namespace haniya::renderer::detail
