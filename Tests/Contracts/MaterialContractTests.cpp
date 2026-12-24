// M2-B rejection & resource-safety contract tests (linked into DualLayerShaderTests).
#include "ShadingSupport.hpp"

#include <limits>
#include <regex>

namespace {
r::TextureData makeTex2x2() {
    r::TextureData t;
    t.width = 2; t.height = 2;
    t.format = r::PixelFormat::RGBA8;
    t.pixels.assign(16, 255);
    return t;
}

r::MeshData makeTri() {
    r::MeshData m;
    m.positions = {{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}};
    m.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    m.indices = {0, 1, 2};
    return m;
}
}  // namespace

void runMaterialRejectionTests(Device& dev, rr::Materials& materials) {
    // 1. Resources::release conflict on all new PBR slots, material.textures, and material.buffers.
    {
        r::Resources res;
        auto tx = res.begin();
        auto tN = value(tx.texture(makeTex2x2(), "tn"));
        auto tMR = value(tx.texture(makeTex2x2(), "tmr"));
        auto tOcc = value(tx.texture(makeTex2x2(), "tocc"));
        auto tEm = value(tx.texture(makeTex2x2(), "tem"));
        auto tCust = value(tx.texture(makeTex2x2(), "tcust"));
        r::BufferData bd;
        bd.size = 16;
        bd.usage = r::BufferUsage::Storage | r::BufferUsage::TransferDst;
        bd.data.assign(16, 0);
        auto bCust = value(tx.buffer(bd, "bcust"));

        r::MaterialData m;
        m.normalTexture = tN;
        m.metallicRoughnessTexture = tMR;
        m.occlusionTexture = tOcc;
        m.emissiveTexture = tEm;
        m.textures["noise"] = {tCust, std::nullopt, std::nullopt};
        m.buffers["palette"] = bCust;
        auto mh = value(tx.material(m, "ref_mat"));
        ok(tx.commit());

        for (auto th : {tN, tMR, tOcc, tEm, tCust}) {
            auto e = res.release(th);
            CHECK(e && e->code == ErrorCode::Conflict);
        }
        auto eb = res.release(bCust);
        CHECK(eb && eb->code == ErrorCode::Conflict);

        ok(res.release(mh));
        for (auto th : {tN, tMR, tOcc, tEm, tCust}) ok(res.release(th));
        ok(res.release(bCust));
    }

    // 2. MaterialData validation rejections: negative/NaN displacementBounds, invalid BlendMode/CullMode.
    {
        r::MaterialData neg; neg.displacementBounds = {-0.1f, 0, 0};
        CHECK(r::validate(neg).has_value());

        r::MaterialData nan; nan.displacementBounds = {0, std::numeric_limits<float>::quiet_NaN(), 0};
        CHECK(r::validate(nan).has_value());

        r::MaterialData badBlend; badBlend.blend = static_cast<r::BlendMode>(99);
        CHECK(r::validate(badBlend).has_value());

        r::MaterialData badCull; badCull.cull = static_cast<r::CullMode>(99);
        CHECK(r::validate(badCull).has_value());
    }

    // 3. ShaderSource validation rejections: duplicate binding names, empty hooks, sky+geometry hooks.
    {
        rr::ShaderSource dup;
        dup.name = "m2b_dup";
        dup.mode = rr::ShaderMode::Hooks;
        dup.hooks = rr::ShaderHook::Surface;
        dup.uniforms = {{"foo", r::UniformType::Float}};
        dup.textures = {"foo"};
        dup.code = "void surface(inout Surface s, SurfaceContext ctx) {}\n";
        auto e = materials.compile(dup);
        CHECK(e && e->code == ErrorCode::Conflict);

        rr::ShaderSource emptyH;
        emptyH.name = "m2b_empty_h";
        emptyH.mode = rr::ShaderMode::Hooks;
        emptyH.hooks = rr::ShaderHook::None;
        emptyH.code = "";
        CHECK(materials.compile(emptyH).has_value());

        rr::ShaderSource mixSky;
        mixSky.name = "m2b_mix_sky";
        mixSky.mode = rr::ShaderMode::Hooks;
        mixSky.hooks = rr::ShaderHook::Sky | rr::ShaderHook::Surface;
        mixSky.code = "";
        CHECK(materials.compile(mixSky).has_value());

        rr::ShaderSource skyBind;
        skyBind.name = "m2b_sky_bind";
        skyBind.mode = rr::ShaderMode::Hooks;
        skyBind.hooks = rr::ShaderHook::Sky;
        skyBind.attributes = {"tint"};
        skyBind.code = "float3 sky(float3 d, EnvContext e) { return float3(0, 0, 0); }\n";
        auto esb = materials.compile(skyBind);
        CHECK(esb && esb->code == ErrorCode::InvalidValue);
    }

    // 4. Renderer packMaterials fail-fast: missing uniform, type mismatch, missing texture/buffer, non-Storage buffer.
    {
        rr::ShaderSource req;
        req.name = "m2b_req";
        req.mode = rr::ShaderMode::Hooks;
        req.hooks = rr::ShaderHook::Surface;
        req.uniforms = {{"k", r::UniformType::Vec2}};
        req.textures = {"t"};
        req.buffers = {"b"};
        req.code = R"(
void surface(inout Surface s, SurfaceContext ctx) {
    s.albedo.rgb *= sample_t(s.uv).rgb * (u.k.x + asfloat(buffer_b.Load(0)));
}
)";
        ok(materials.compile(req));

        auto tryDraw = [&](const r::MaterialData& m, r::Resources& res, r::MeshHandle mesh) -> r::Status {
            auto tx = res.begin();
            auto mh = value(tx.material(m, "m"));
            ok(tx.commit());
            r::World w;
            ok(r::install(w));
            auto cam = value(w.create());
            ok(w.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
            ok(w.add(cam, r::Lens{}));
            auto e = value(w.create());
            r::MeshInstance mi; mi.mesh = mesh; mi.materials[0] = mh;
            ok(w.add(e, mi));
            r::FrameExtractor ex;
            auto frame = value(ex.extract(w, res, 1, nullptr, 1));
            rr::GpuDevice gdev(dev);
            r::DeviceCache cache(gdev);
            rr::Renderer renderer(dev, gdev, cache, materials);
            auto color = value(dev.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget, "rej"}));
            ok(cache.prepare(*frame));
            auto list = dev.commands();
            auto resDraw = renderer.draw(*frame, list, color);
            cache.complete(frame->key.frame, res);
            dev.destroy(color);
            ok(res.release(mh));
            if (auto* err = std::get_if<Error>(&resDraw)) return *err;
            return {};
        };

        r::Resources res;
        auto tx = res.begin();
        auto mesh = value(tx.mesh(makeTri(), "tri"));
        auto tex = value(tx.texture(makeTex2x2(), "tex"));
        r::BufferData sBuf; sBuf.size = 16; sBuf.usage = r::BufferUsage::Storage | r::BufferUsage::TransferDst; sBuf.data.assign(16, 0);
        auto sb = value(tx.buffer(sBuf, "sb"));
        r::BufferData vBuf; vBuf.size = 16; vBuf.usage = r::BufferUsage::Vertex | r::BufferUsage::TransferDst; vBuf.data.assign(16, 0);
        auto vb = value(tx.buffer(vBuf, "vb"));
        ok(tx.commit());

        r::MaterialData m; m.shader = "m2b_req";
        auto e1 = tryDraw(m, res, mesh);
        CHECK(e1 && e1->code == ErrorCode::MissingInput);

        m.uniforms["k"] = r::UniformValue::fromFloat(1.0f);  // wrong type (Float vs Vec2)
        auto e2 = tryDraw(m, res, mesh);
        CHECK(e2 && e2->code == ErrorCode::InvalidValue);

        m.uniforms["k"] = r::UniformValue::fromVec2(1.0f, 1.0f);
        auto e3 = tryDraw(m, res, mesh);
        CHECK(e3 && e3->code == ErrorCode::MissingInput);

        m.textures["t"] = {tex, std::nullopt, std::nullopt};
        auto e4 = tryDraw(m, res, mesh);
        CHECK(e4 && e4->code == ErrorCode::MissingInput);

        m.buffers["b"] = vb;  // Vertex-only, not Storage
        auto e5 = tryDraw(m, res, mesh);
        CHECK(e5 && e5->code == ErrorCode::InvalidValue);

        m.buffers["b"] = sb;
        auto e6 = tryDraw(m, res, mesh);
        CHECK(!e6.has_value());
    }
}

void testRawEscapeHatchAndRollback(Device& dev, rr::Materials& materials) {
    using namespace m2btest;
    rr::ShaderSource raw;
    raw.name = "m2b_dissolve";
    raw.mode = rr::ShaderMode::Raw;
    raw.uniforms = {
        {"threshold", r::UniformType::Float}, {"edgeWidth", r::UniformType::Float},
        {"tint", r::UniformType::Vec3},       {"bias", r::UniformType::Float},
        {"scale", r::UniformType::Float},     {"usePalette", r::UniformType::Bool},
    };
    raw.textures = {"noise"};
    raw.buffers = {"palette"};
    raw.attributes = {"aPhase"};
    raw.code = R"(
struct RawOut { float4 pos : SV_Position; float2 uv : UV; float phase : PHASE; nointerpolation uint mat : MAT; };
[shader("vertex")]
RawOut vsMain(uint vid : SV_VertexID, uint iid : SV_VulkanInstanceID) {
    InstanceData inst = instanceAt(iid);
    uint mat = materialOf(iid);
    bindMaterial(mat);
    VertexData v = vertexAt(vid, iid);
    float4 p = float4(v.position, 1.0);
    RawOut o;
    o.pos = project(float3(dot(inst.row0, p), dot(inst.row1, p), dot(inst.row2, p)));
    o.uv = v.uv;
    o.phase = attr_aPhase(vid).x;
    o.mat = mat;
    return o;
}
[shader("fragment")]
float4 fsMain(RawOut i) : SV_Target {
    bindMaterial(i.mat);
    float n = sample_noise(i.uv).r * u.scale + u.bias;
    if (i.phase + n < u.threshold) discard;
    float3 pal = asfloat(buffer_palette.Load3(0));
    float3 col = u.usePalette ? (pal * u.tint) : u.tint;
    if (pc.encode != 0) col = pow(max(col, float3(0, 0, 0)), float3(1.0 / 2.2));
    return float4(col, 1.0);
}
)";
    ok(materials.compile(raw));

    r::World w; ok(r::install(w));
    r::Resources res;
    auto tx = res.begin();
    r::MeshData cm;
    cm.layout.streams = {{24}};
    cm.layout.attributes = {
        {"position", r::AttributeFormat::F32, 3, 0, 0},
        {"uv", r::AttributeFormat::F32, 2, 12, 0},
        {"aPhase", r::AttributeFormat::F32, 1, 20, 0},
    };
    struct V { float x, y, z, u, v, phase; };
    V verts[4] = {{-1.5f, -1.5f, 0, 0, 0, 0.1f}, {1.5f, -1.5f, 0, 1, 0, 0.9f},
                  { 1.5f,  1.5f, 0, 1, 1, 0.9f}, {-1.5f,  1.5f, 0, 0, 1, 0.1f}};
    cm.vertexStreams.resize(1);
    cm.vertexStreams[0].resize(sizeof(verts));
    std::memcpy(cm.vertexStreams[0].data(), verts, sizeof(verts));
    cm.indices = {0, 1, 2, 0, 2, 3};
    auto meshH = value(tx.mesh(cm, "dissolve_mesh"));
    auto noiseTex = value(tx.texture(makeSolidTex(51, 51, 51, 255), "noise"));
    r::BufferData palBuf;
    palBuf.usage = r::BufferUsage::Storage | r::BufferUsage::TransferDst;
    const float palRgb[4] = {0.2f, 0.9f, 0.4f, 1.0f};
    palBuf.size = sizeof(palRgb);
    palBuf.data.resize(sizeof(palRgb));
    std::memcpy(palBuf.data.data(), palRgb, sizeof(palRgb));
    auto palH = value(tx.buffer(palBuf, "palette"));

    r::MaterialData mat;
    mat.shader = "m2b_dissolve";
    mat.uniforms["threshold"] = r::UniformValue::fromFloat(0.75f);
    mat.uniforms["edgeWidth"] = r::UniformValue::fromFloat(0.05f);
    mat.uniforms["tint"] = r::UniformValue::fromVec3(1.0f, 1.0f, 1.0f);
    mat.uniforms["bias"] = r::UniformValue::fromFloat(0.0f);
    mat.uniforms["scale"] = r::UniformValue::fromFloat(1.0f);
    mat.uniforms["usePalette"] = r::UniformValue::fromBool(true);
    mat.textures["noise"] = {noiseTex, r::Filter::Nearest, r::Wrap::Clamp};
    mat.buffers["palette"] = palH;
    auto matH = value(tx.material(mat, "dissolve_mat"));
    ok(tx.commit());

    auto cam = value(w.create());
    ok(w.setTransform(cam, {{0, 0, 5}, {}, {1, 1, 1}}));
    r::Lens lens; lens.orthographic = true; lens.height = 4.0f; lens.nearPlane = 0.1f; lens.farPlane = 20.0f;
    ok(w.add(cam, lens));
    auto e = value(w.create());
    ok(w.add(e, makeInst(meshH, matH)));

    rr::Options opt; opt.clear = {0, 0, 0, 1};
    const auto good = renderFrame(dev, materials, w, res, 64, 64, opt, 1);
    const auto leftPx = pxAt(good.rgba, 64, 16, 32);
    const auto rightPx = pxAt(good.rgba, 64, 48, 32);
    CHECK(leftPx[0] == 0 && leftPx[1] == 0 && leftPx[2] == 0);
    CHECK(rightPx[1] > 200 && rightPx[0] < 140);

    // Shared values stand in for what a material does not set, and only for that.
    {
        auto lacking = mat;
        lacking.uniforms.erase("scale");
        const auto put = [&](const r::MaterialData& data, std::vector<std::pair<std::string, std::optional<r::UniformValue>>> shared) {
            auto change = res.begin();
            ok(change.replace(matH, data));
            for (auto& [name, given] : shared) change.share(name, given);
            ok(change.commit());
        };
        const auto lacks = [&] { return value(r::extract(w, res, 90))->uniforms.empty() && materials.inputsOf(lacking, "m", res.sharedUniforms()).has_value(); };
        put(lacking, {});
        CHECK(lacks());
        put(lacking, {{"scale", r::UniformValue::fromFloat(1)}, {"threshold", r::UniformValue::fromFloat(5)}});
        CHECK(!materials.inputsOf(lacking, "m", res.sharedUniforms()) && renderFrame(dev, materials, w, res, 64, 64, opt, 2).rgba == good.rgba);
        put(lacking, {{"scale", r::UniformValue::fromFloat(-9)}});
        CHECK(renderFrame(dev, materials, w, res, 64, 64, opt, 3).rgba != good.rgba);
        put(lacking, {{"scale", r::UniformValue::fromBool(true)}});
        CHECK(materials.inputsOf(lacking, "m", res.sharedUniforms())->message.find("type does not match") != std::string::npos);
        put(mat, {{"scale", {}}, {"threshold", {}}});
        CHECK(lacks());
    }

    // Pipeline states: Additive + Multiply + CullMode::Front + depthTest=false + polygonOffset
    auto txS = res.begin();
    auto qh = value(txS.mesh(makeQuad(1.0f), "pq"));
    r::MaterialData baseM; baseM.baseColor = {0.5f, 0.5f, 0.5f, 1.0f}; baseM.unlit = true;
    r::MaterialData addM; addM.baseColor = {0.4f, 0.0f, 0.0f, 1.0f}; addM.unlit = true; addM.blend = r::BlendMode::Additive; addM.depthTest = false;
    r::MaterialData mulM; mulM.baseColor = {0.5f, 1.0f, 0.5f, 1.0f}; mulM.unlit = true; mulM.blend = r::BlendMode::Multiply; mulM.polygonOffset = {1.0f, 1.0f};
    r::MaterialData cfM; cfM.baseColor = {0.0f, 0.0f, 1.0f, 1.0f}; cfM.unlit = true; cfM.cull = r::CullMode::Front;
    auto bMh = value(txS.material(baseM, "bm"));
    auto aMh = value(txS.material(addM, "am"));
    auto mMh = value(txS.material(mulM, "mm"));
    auto cMh = value(txS.material(cfM, "cm"));
    ok(txS.commit());

    r::World pw; ok(r::install(pw));
    auto pc = value(pw.create()); ok(pw.setTransform(pc, {{0, 0, 5}, {}, {1, 1, 1}})); ok(pw.add(pc, lens));
    auto addP = [&](r::Vec3 p, r::MaterialHandle mh) {
        auto ent = value(pw.create());
        ok(pw.setTransform(ent, {p, {}, {1, 1, 1}}));
        ok(pw.add(ent, makeInst(qh, mh)));
    };
    addP({0, 0, 0}, bMh);
    addP({-0.5f, 0, -1.0f}, aMh);
    addP({0.5f, 0, 0.5f}, mMh);
    addP({0, 0, 1.0f}, cMh);
    const auto ps = renderFrame(dev, materials, pw, res, 64, 64, opt, 2);
    const auto pAdd = pxAt(ps.rgba, 64, 18, 32);
    const auto pMul = pxAt(ps.rgba, 64, 46, 32);
    CHECK(pAdd[0] > pAdd[1] + 30);
    CHECK(pMul[1] > pMul[0] + 20 && pMul[2] < 200);

    // Diagnostics (line N:C:) + rollback on broken Raw and Hooks shaders
    rr::ShaderSource badRaw = raw;
    badRaw.code = "\nfloat4 broken_fn() { return unknown_symbol_xyz; }\n";
    const auto errRaw = materials.compile(badRaw);
    CHECK(errRaw.has_value() && errRaw->path == "shader.m2b_dissolve");
    CHECK(std::regex_search(errRaw->message, std::regex(R"(line 2:\d+:)")));
    CHECK(materials.has("m2b_dissolve"));
    const auto afterBad = renderFrame(dev, materials, w, res, 64, 64, opt, 3);
    CHECK(afterBad.rgba == good.rgba);

    // Each stage binds the inputs it reads; without it a shader would compile and draw something else.
    const auto without = [&](std::string_view line) {
        rr::ShaderSource s = raw;
        s.code.erase(s.code.find(line), line.size());
        return materials.compile(s);
    };
    CHECK(!without("    bindMaterial(mat);\n"));  // The vertex stage reads none.
    const auto unbound = without("    bindMaterial(i.mat);\n");
    CHECK(unbound && unbound->path == "shader.m2b_dissolve" && unbound->message.starts_with("line 18: fsMain reads ") && unbound->message.find("bindMaterial") != std::string::npos);
    rr::ShaderSource helped = raw;
    helped.code.replace(helped.code.find("bindMaterial(i.mat);"), 20, "ready(i.mat);       ");
    helped.code = "void ready(uint mat) { bindMaterial(mat); }\n" + helped.code;
    ok(materials.compile(helped));
    ok(materials.compile(raw));

    rr::ShaderSource badHook;
    badHook.name = "m2b_surface";
    badHook.mode = rr::ShaderMode::Hooks;
    badHook.hooks = rr::ShaderHook::Surface;
    badHook.code = "\n\nvoid surface(inout Surface s, SurfaceContext ctx) { s.albedo = nope_xyz; }\n";
    const auto errHook = materials.compile(badHook);
    CHECK(errHook.has_value() && errHook->path == "shader.m2b_surface");
    CHECK(std::regex_search(errHook->message, std::regex(R"(line 3:\d+:)")));
    CHECK(materials.has("m2b_surface"));

    // Legacy shader compat: scene-level fogShader must not corrupt non-standard Legacy shade(Surface).
    ok(materials.compile(rr::ShaderSource{"m2b_legacy", "float4 shade(Surface s) { return float4(0, 0, 1, 1); }\n", {}}));
    auto txL = res.begin();
    r::MaterialData legM; legM.shader = "m2b_legacy";
    auto legH = value(txL.material(legM, "leg"));
    ok(txL.commit());
    r::World lw; ok(r::install(lw));
    auto lc = value(lw.create()); ok(lw.setTransform(lc, {{0, 0, 5}, {}, {1, 1, 1}})); ok(lw.add(lc, lens));
    auto le = value(lw.create()); ok(lw.add(le, makeInst(qh, legH)));
    rr::Options legOpt = opt; legOpt.fogShader = "m2b_scene_fog";
    const auto legImg = renderFrame(dev, materials, lw, res, 32, 32, legOpt, 4);
    const auto lp = pxAt(legImg.rgba, 32, 16, 16);
    CHECK(lp[2] > 240 && lp[0] == 0 && lp[1] == 0);
}
