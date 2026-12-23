// How bright the picture is on average: 32 x 18 spots of it, added up in one number.
groupshared float spots[576];

[shader("compute")]
[numthreads(32, 18, 1)]
void csMain(uint3 id : SV_DispatchThreadID, uint index : SV_GroupIndex) {
    bindPass();
    spots[index] = dot(sampleLevel_image((float2(id.xy) + 0.5) / float2(32, 18), 0).rgb, float3(0.2126, 0.7152, 0.0722));
    GroupMemoryBarrierWithGroupSync();
    if (index != 0)
        return;
    float sum = 0;
    for (int i = 0; i < 576; ++i)
        sum += spots[i];
    buffer_total.Store(0, asuint(sum / 576));
}
