// Soft shadows and mirror images from rays that the graphics card traces through the real triangles of the scene. The
// extension keeps the scene for it (pass "rays") and writes its address into a buffer.
struct Seen { bool hit; float distance; uint paint; };

Seen trace(float3 from, float3 direction, float far, bool any) {
    RaytracingAccelerationStructure scene = RaytracingAccelerationStructure(buffer_address.Load2(0));
    RayDesc ray;
    ray.Origin = from;
    ray.Direction = direction;
    ray.TMin = 0.001;
    ray.TMax = far;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(scene, any ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : RAY_FLAG_NONE, 0xff, ray);
    query.Proceed();
    Seen seen = { false, far, 0 };
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {  // Without a hit there is nothing to ask about: some drivers crash.
        seen.hit = true;
        seen.distance = query.CommittedRayT();
        seen.paint = query.CommittedInstanceID();
    }
    return seen;
}

float noise(float2 pixel, uint i) { return frac(52.9829189 * frac(dot(pixel + 5.588 * i, float2(0.06711056, 0.00583715)))); }

float3 light(Surface s, LightSample l, LightContext ctx) {
    if (dot(s.normal, l.direction) <= 0) return 0;
    float3 side = normalize(cross(l.direction, abs(l.direction.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0))), up = cross(side, l.direction);
    const uint rays = 8;
    float open = 0, turn = noise(s.pixel, 0) * 6.2832;
    for (uint i = 0; i < rays; ++i) {  // Over the face of a sun that is a little larger than ours.
        float angle = turn + i * 2.4, radius = 0.035 * sqrt((i + 0.5) / rays);
        open += trace(s.position + s.normal * 0.004, normalize(l.direction + (side * cos(angle) + up * sin(angle)) * radius), 100, true).hit ? 0 : 1;
    }
    l.shadow = open / rays;
    return standardLight(s, l);
}

float3 ambient(Surface s, AmbientContext ctx) {
    float3 around = standardAmbient(s, ctx);
    if (u.mirror == 0) return around;
    float3 back = reflect(-ctx.viewDir, s.normal);
    Seen seen = trace(s.position + s.normal * 0.004, back, 100, false);
    float3 there = s.position + back * seen.distance;
    // The rays of neighbouring pixels tell which way the surface over there faces.
    float3 facing = normalize(cross(ddy(there), ddx(there)));
    float3 color = seen.hit ? asfloat(buffer_paints.Load4(seen.paint * 16)).rgb * (0.35 + 0.65 * abs(dot(facing, normalize(float3(0.5, 0.8, 0.3))))) : sampleEnvironment(back, 0, ctx);
    float fresnel = 0.3 + 0.7 * pow(1 - saturate(dot(s.normal, ctx.viewDir)), 5);
    return around + color * fresnel * u.mirror;
}
