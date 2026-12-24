#pragma once
// Smooth noise that repeats after `every` cells, so that images of it have no seams.
float cellValue(float2 cell, float every) {
    cell = cell - every * floor(cell / every);
    float3 p = frac(cell.xyx * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yzx + 33.33);
    return frac((p.x + p.y) * p.z);
}

float noise(float2 p, float every) {
    float2 i = floor(p), f = frac(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return lerp(lerp(cellValue(i, every), cellValue(i + float2(1, 0), every), f.x), lerp(cellValue(i + float2(0, 1), every), cellValue(i + 1.0, every), f.x), f.y);
}

float layers(float2 p, float every, int count) {
    float sum = 0.0, size = 0.5;
    for (int i = 0; i < count; ++i) {
        sum += noise(p, every) * size;
        p = p * 2.0 + 17.0;
        every *= 2.0;
        size *= 0.5;
    }
    return sum;
}
