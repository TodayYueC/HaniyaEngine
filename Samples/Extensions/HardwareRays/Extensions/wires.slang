// Compiled into wires.spv.h with: slangc wires.slang -target spirv -profile spirv_1_5 -fvk-use-entrypoint-name -source-embed-style u32 -source-embed-name wiresCode -o wires.spv.h
struct Draw { column_major float4x4 matrix; float4 color; };
[[vk::push_constant]] ConstantBuffer<Draw> draw;

[shader("vertex")] float4 wireVertex([[vk::location(0)]] float3 position) : SV_Position { return mul(draw.matrix, float4(position, 1)); }
[shader("fragment")] float4 wireFragment() : SV_Target { return draw.color; }
