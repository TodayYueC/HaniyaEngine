// 100,000 motes of light. Most drift with the wind around the camera, the first `spray` of them are thrown up by the boat,
// and once the lighthouse burns they circle it. Each holds position and time (w), then velocity and age (w): 32 bytes.

float hash(uint n) {
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return float(n & 0x7fffffffu) / 2147483647.0;
}

float3 breeze(float3 p, float time) {
    return float3(0.9 + 0.7 * sin(p.z * 0.23 + time * 0.5) + 0.4 * sin(p.y * 0.8 + time * 0.9),
                  0.35 * sin(p.x * 0.31 + time * 0.7) + 0.25 * sin(p.z * 0.57 - time * 0.4),
                  0.3 + 0.7 * sin(p.x * 0.19 - time * 0.45) + 0.4 * cos(p.y * 0.7 + time * 0.6));
}

[shader("compute")]
[numthreads(256, 1, 1)]
void csMain(uint3 id : SV_DispatchThreadID) {
    uint i = id.x;
    if (i >= 100000u)
        return;
    bindPass();
    if (i >= u.count)
        return;
    float4 place = asfloat(buffer_motes.Load4(i * 32u)), motion = asfloat(buffer_motes.Load4(i * 32u + 16u));
    float time = passTime();
    float dt = clamp(time - place.w, 0.0, 0.1);
    uint seed = i * 1973u + uint(time * 60.0) * 9277u;

    if (i < u.spray) {
        // After a pause nothing of the old spray is left in the air.
        motion.w = time - place.w > 0.5 ? 0.0 : motion.w - dt;
        if (motion.w <= 0.0) {
            // Rests under the ground until the boat is fast enough to throw it up again.
            float effort = saturate(u.boat.w / 9.0);
            motion.w = 0.25 + hash(seed) * 0.9;
            if (hash(seed + 1u) < effort * effort) {
                float side = hash(seed + 2u) < 0.5 ? -1.0 : 1.0, along = hash(seed + 3u);
                float3 ahead = u.heading.xyz, right = float3(-ahead.z, 0.0, ahead.x);
                place.xyz = u.boat.xyz + ahead * lerp(-2.1, 1.5, along) + right * side * lerp(1.0, 1.2, hash(seed + 4u)) * (1.0 - 0.45 * along * along) + float3(0.0, 0.05, 0.0);
                motion.xyz = right * side * (0.6 + hash(seed + 5u) * 1.6) * effort + ahead * u.boat.w * 0.45 + float3(0.0, 0.8 + 2.4 * hash(seed + 6u) * effort, 0.0);
            } else
                place.y = -50.0;
        }
        motion.y -= 6.5 * dt;
        place.xyz += motion.xyz * dt;
    } else {
        float3 reach = float3(56.0, 11.0, 56.0);
        if (motion.w == 0.0) {
            place.xyz = u.eye.xyz + (float3(hash(i * 3u), hash(i * 3u + 1u), hash(i * 3u + 2u)) * 2.0 - 1.0) * reach;
            motion.w = 0.2 + hash(i + 77u);
        }
        float3 wish = breeze(place.xyz, time) * (0.5 + hash(i + 5u));
        float3 from = place.xyz - u.lamp.xyz;
        float ring = length(from.xz);
        if (u.lamp.w > 0.0 && (i & 3u) != 0u) {
            // Each keeps its own ring and height in the whirl.
            float wanted = 3.0 + 17.0 * pow(hash(i + 11u), 2.0), height = -9.0 + 17.0 * hash(i + 13u);
            float3 spin = float3(-from.z, 0.0, from.x) / max(ring, 0.5) * (3.0 + 30.0 / (ring + 4.0));
            float3 inward = float3(-from.xz / max(ring, 0.5) * (ring - wanted) * 0.8, 0.0).xzy;
            wish = lerp(wish, spin + inward + float3(0.0, (height - from.y) * 0.5, 0.0), u.lamp.w);
        }
        motion.xyz = lerp(wish, motion.xyz, exp(-dt * 1.6));
        place.xyz += motion.xyz * dt;
        // What leaves the neighbourhood of the camera comes back on the other side.
        if (u.lamp.w <= 0.0 || (i & 3u) == 0u) {
            float3 middle = float3(u.eye.x, 7.0, u.eye.z), offset = place.xyz - middle;
            place.xyz = middle + offset - 2.0 * reach * round(offset / (2.0 * reach));
        }
    }
    place.w = time;
    buffer_motes.Store4(i * 32u, asuint(place));
    buffer_motes.Store4(i * 32u + 16u, asuint(motion));
}
