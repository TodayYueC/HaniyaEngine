// Compact GPU pixel verification of F16/U16/U32 custom vertex attribute decoding and
// Mat3 (3x vec4 row padding), Mat4, Int, IVec2, Uint, UVec2 uniform packing.
#include "GpuSupport.hpp"

#include <haniya/render/Components.hpp>
#include <haniya/renderer/Renderer.hpp>

#include <cstring>
#include <vector>

namespace r = haniya::render;
namespace rr = haniya::renderer;
using namespace gputest;

namespace m2btest {
struct Drawn {
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint32_t> ids;
    rr::Stats stats;
};
r::MeshInstance makeInst(r::MeshHandle m, r::MaterialHandle mat, bool castShadows = true);
Drawn renderFrame(Device& dev, rr::Materials& materials, r::World& w, r::Resources& res,
                  std::uint32_t W, std::uint32_t H, rr::Options opt = {}, std::uint64_t frameNo = 1);
std::array<std::uint8_t, 4> pxAt(const std::vector<std::uint8_t>& rgba, std::uint32_t W, std::uint32_t x, std::uint32_t y);
}  // namespace m2btest

namespace {
std::uint16_t toF16(float f) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    const int exp = int((bits >> 23) & 0xffu) - 127 + 15;
    const std::uint32_t mant = (bits >> 13) & 0x3ffu;
    if (exp <= 0) return static_cast<std::uint16_t>(sign);
    if (exp >= 31) return static_cast<std::uint16_t>(sign | 0x7c00u);
    return static_cast<std::uint16_t>(sign | (exp << 10) | mant);
}
}  // namespace

void runShaderDataDecodeTest(Device& dev, rr::Materials& materials) {
    using namespace m2btest;
    rr::ShaderSource s;
    s.name = "m2b_decode_check";
    s.mode = rr::ShaderMode::Raw;
    s.attributes = {"aHalf", "aU16", "aU32"};
    s.uniforms = {
        {"m3", r::UniformType::Mat3},  {"m4", r::UniformType::Mat4},
        {"si", r::UniformType::Int},   {"iv2", r::UniformType::IVec2},
        {"su", r::UniformType::Uint},  {"uv2", r::UniformType::UVec2},
    };
    s.code = R"(
struct Out { float4 pos : SV_Position; nointerpolation uint okAttr : OK; nointerpolation uint mat : MAT; };
[shader("vertex")]
Out vsMain(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    InstanceData inst = instanceAt(iid);
    VertexData v = vertexAt(vid, iid);
    float4 h = attr_aHalf(vid);
    uint4 u16 = attrUint_aU16(vid);
    uint4 u32 = attrUint_aU32(vid);
    bool aOk = abs(h.x - 0.5) < 1e-3 && abs(h.y + 0.25) < 1e-3 && abs(h.z - (1.0 / 32768.0)) < 1e-6 &&
               u16.x == 17u && u16.y == 513u && u32.x == 0x123456u;
    float4 p = float4(v.position, 1.0);
    Out o;
    o.pos = project(float3(dot(inst.row0, p), dot(inst.row1, p), dot(inst.row2, p)));
    o.okAttr = aOk ? 1u : 0u;
    o.mat = materialOf(iid);
    return o;
}
[shader("fragment")]
float4 fsMain(Out i) : SV_Target {
    bindMaterial(i.mat);
    bool matOk = abs(u.m3[0].z - 3.0) < 1e-4 && abs(u.m3[1].y - 5.0) < 1e-4 && abs(u.m3[2].x - 7.0) < 1e-4 &&
                 abs(u.m4[0].w - 2.0) < 1e-4 && abs(u.m4[3].y - 6.0) < 1e-4 && abs(u.m4[3].w - 8.0) < 1e-4;
    bool intOk = (u.si == -7) && (u.iv2.x == -3) && (u.iv2.y == 11) &&
                 (u.su == 42u) && (u.uv2.x == 9u) && (u.uv2.y == 1000u);
    return float4(i.okAttr == 1u ? 1.0 : 0.0, matOk ? 1.0 : 0.0, intOk ? 1.0 : 0.0, 1.0);
}
)";
    ok(materials.compile(s));

    r::MeshData cm;
    cm.layout.streams = {{24}, {4}};
    cm.layout.attributes = {
        {"position", r::AttributeFormat::F32, 3, 0, 0},
        {"aHalf", r::AttributeFormat::F16, 3, 12, 0},
        {"aU16", r::AttributeFormat::U16, 2, 18, 0},
        {"aU32", r::AttributeFormat::U32, 1, 0, 1},
    };
    struct S0 { float x, y, z; std::uint16_t h0, h1, h2, u0, u1, pad; };
    const std::uint16_t hPos = toF16(0.5f), hNeg = toF16(-0.25f), hDenorm = 0x0200u;
    S0 s0[4] = {{-1.5f, -1.5f, 0, hPos, hNeg, hDenorm, 17, 513, 0}, {1.5f, -1.5f, 0, hPos, hNeg, hDenorm, 17, 513, 0},
                { 1.5f,  1.5f, 0, hPos, hNeg, hDenorm, 17, 513, 0}, {-1.5f, 1.5f, 0, hPos, hNeg, hDenorm, 17, 513, 0}};
    std::uint32_t s1[4] = {0x123456u, 0x123456u, 0x123456u, 0x123456u};
    cm.vertexStreams.resize(2);
    cm.vertexStreams[0].resize(sizeof(s0)); std::memcpy(cm.vertexStreams[0].data(), s0, sizeof(s0));
    cm.vertexStreams[1].resize(sizeof(s1)); std::memcpy(cm.vertexStreams[1].data(), s1, sizeof(s1));
    cm.indices = {0, 1, 2, 0, 2, 3};

    r::Resources res;
    auto tx = res.begin();
    const auto meshH = value(tx.mesh(cm, "dec_mesh"));
    r::MaterialData mat;
    mat.shader = "m2b_decode_check";
    mat.uniforms["m3"] = r::UniformValue::fromMat3({1, 2, 3,  4, 5, 6,  7, 8, 9});
    mat.uniforms["m4"] = r::UniformValue::fromMat4({1, 0, 0, 2,  0, 1, 0, 3,  0, 0, 1, 4,  5, 6, 7, 8});
    mat.uniforms["si"] = r::UniformValue::fromInt(-7);
    mat.uniforms["iv2"] = r::UniformValue::fromIVec2(-3, 11);
    mat.uniforms["su"] = r::UniformValue::fromUint(42u);
    mat.uniforms["uv2"] = r::UniformValue::fromUVec2(9u, 1000u);
    const auto matH = value(tx.material(mat, "dec_mat"));
    ok(tx.commit());

    r::World w; ok(r::install(w));
    auto cam = value(w.create()); ok(w.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
    r::Lens lens; lens.orthographic = true; lens.height = 4.0f; ok(w.add(cam, lens));
    auto e = value(w.create()); ok(w.add(e, makeInst(meshH, matH)));

    rr::Options opt; opt.clear = {0, 0, 0, 1};
    const auto img = renderFrame(dev, materials, w, res, 32, 32, opt, 1);
    const auto p = pxAt(img.rgba, 32, 16, 16);
    CHECK(p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255);
}
