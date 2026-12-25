// An extension whose operators take other content, and that reads and makes fonts. Only the public headers are used.
#include <haniya/ext_table.hpp>
#include <cmath>
#include <optional>
#include <string>

namespace {
using namespace haniya::ext;
#define TRY(call) do { if (const int32_t rc = (call); rc != HANIYA_EXT_OK) return rc; } while (false)

// Copies of every thing, side by side on the first input.
int32_t scatter(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    const auto inputs = inputsOf(req);
    const auto ground = node("ground");
    TRY(out->keep_model(out->ctx, 0, &ground, nullptr));
    const int count = int(paramOf(req, "count"));
    for (uint32_t input = 1; input < inputs.size(); ++input)
        for (int i = 0; i < count; ++i) {
            const auto name = "copy" + std::to_string(input) + "." + std::to_string(i);
            auto place = node(name.c_str());
            place.matrix[12] = float(i) * 2, place.matrix[14] = float(input) * 2;
            TRY(out->keep_model(out->ctx, input, &place, nullptr));
        }
    return HANIYA_EXT_OK;
}

// The meshes of a model stretched upwards, with a value for shaders, and its materials made blue but otherwise as they were.
int32_t taller(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    const auto& from = inputsOf(req)[0];
    const float factor = float(paramOf(req, "factor"));
    std::vector<uint32_t> images(from.image_count), materials(from.material_count), meshes;
    for (uint32_t i = 0; i < from.image_count; ++i) TRY(out->keep(out->ctx, 0, HANIYA_PART_IMAGE, i, &images[i]));
    for (uint32_t i = 0; i < from.material_count; ++i) {
        uint32_t kept = 0;
        TRY(out->keep(out->ctx, 0, HANIYA_PART_MATERIAL, i, &kept));
        auto material = from.materials[i];
        material.like = kept + 1;
        material.base_color[0] = material.base_color[1] = 0;
        for (auto* image : {&material.base_color_image, &material.normal_image, &material.metallic_roughness_image, &material.occlusion_image, &material.emissive_image})
            if (*image >= 0) *image = int32_t(images[size_t(*image)]);
        TRY(out->material(out->ctx, &material, &materials[i]));
    }
    for (auto mesh : meshesOf(from)) {
        std::vector<float> positions(mesh.positions, mesh.positions + size_t(mesh.vertex_count) * 3), sway;
        for (size_t i = 0; i < positions.size(); i += 3) sway.push_back(positions[i + 1]), positions[i + 1] *= factor;
        std::vector<HaniyaSubmesh> parts(mesh.parts, mesh.parts + mesh.part_count);
        for (auto& part : parts) part.material = int32_t(materials[size_t(part.material)]);
        std::vector<HaniyaVertexValues> values(mesh.values, mesh.values + mesh.value_count);
        values.push_back({"aSway", 1, sway.data()});
        mesh.positions = positions.data();
        mesh.parts = parts.data();
        mesh.material = int32_t(materials[size_t(mesh.material)]);
        mesh.values = values.data(), mesh.value_count = uint32_t(values.size());
        TRY(out->mesh(out->ctx, &mesh, &meshes.emplace_back()));
    }
    for (auto each : nodesOf(from)) {
        std::vector<uint32_t> shown(each.meshes, each.meshes + each.mesh_count);
        for (auto& mesh : shown) mesh = meshes[mesh];
        each.meshes = shown.data();
        TRY(out->node(out->ctx, &each, nullptr));
    }
    return HANIYA_EXT_OK;
}

// A character as it is, or with half of it built anew: clips twice as slow under other names, a joint more and a node that hangs on it.
int32_t slower(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err) {
    const auto& from = inputsOf(req)[0];
    if (!from.rig) return fail(err, HANIYA_EXT_INVALID_VALUE, "the model has no rig");
    auto rig = *from.rig;
    std::vector<HaniyaJoint> joints(rig.joints, rig.joints + rig.joint_count);
    joints.push_back({"Tail", 1, {{0, 0, -.5f}, {0, 0, 0, 1}, {1, 1, 1}}});
    std::vector<HaniyaClip> clips(rig.clips, rig.clips + rig.clip_count);
    std::vector<std::string> names;
    std::vector<std::vector<HaniyaTrack>> tracks;
    std::vector<std::vector<float>> times;
    for (auto& clip : clips) {
        names.push_back(std::string("Slow") + clip.name);
        auto& list = tracks.emplace_back(clip.tracks, clip.tracks + clip.track_count);
        for (auto& t : list) {
            auto& at = times.emplace_back(t.times, t.times + t.count);
            for (auto& v : at) v *= 2;
            t.times = at.data();
        }
        clip.tracks = list.data(), clip.seconds *= 2;
    }
    for (size_t i = 0; i < clips.size(); ++i) clips[i].name = names[i].c_str();
    rig.joints = joints.data(), rig.joint_count = uint32_t(joints.size()), rig.clips = clips.data();
    TRY(out->rig(out->ctx, &rig));
    std::vector<uint32_t> materials(from.material_count), meshes(from.mesh_count);
    for (uint32_t i = 0; i < from.material_count; ++i) TRY(out->keep(out->ctx, 0, HANIYA_PART_MATERIAL, i, &materials[i]));
    for (uint32_t i = 0; i < from.mesh_count; ++i) {
        auto mesh = from.meshes[i];
        std::vector<HaniyaSubmesh> parts(mesh.parts, mesh.parts + mesh.part_count);
        for (auto& part : parts) part.material = part.material < 0 ? -1 : int32_t(materials[size_t(part.material)]);
        mesh.parts = parts.data(), mesh.material = mesh.material < 0 ? -1 : int32_t(materials[size_t(mesh.material)]);
        TRY(out->mesh(out->ctx, &mesh, &meshes[i]));
    }
    for (auto each : nodesOf(from)) {
        std::vector<uint32_t> shown(each.meshes, each.meshes + each.mesh_count);
        for (auto& mesh : shown) mesh = meshes[mesh];
        each.meshes = shown.data();
        TRY(out->node(out->ctx, &each, nullptr));
    }
    auto tail = node("tail");
    tail.bone = uint32_t(joints.size());
    return out->node(out->ctx, &tail, nullptr);
}
// Two of the same character in one model, each bent by joints of its own.
int32_t twins(void*, const HaniyaOpRequest*, const HaniyaContentOutput* out, HaniyaExtError*) {
    for (const float x : {-1.f, 1.f}) {
        auto place = node(x < 0 ? "one" : "two");
        place.matrix[12] = x;
        TRY(out->keep_model(out->ctx, 0, &place, nullptr));
    }
    return HANIYA_EXT_OK;
}
// Its rig and one mesh.
int32_t partly(void*, const HaniyaOpRequest*, const HaniyaContentOutput* out, HaniyaExtError*) {
    uint32_t mesh = 0;
    TRY(out->keep(out->ctx, 0, HANIYA_PART_RIG, 0, nullptr));
    TRY(out->keep(out->ctx, 0, HANIYA_PART_MESH, 0, &mesh));
    auto shown = node("body");
    shown.meshes = &mesh, shown.mesh_count = 1;
    return out->node(out->ctx, &shown, nullptr);
}

// The first picture where the second is dark; without a second one its opposite.
int32_t blend(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err) {
    const auto inputs = inputsOf(req);
    auto image = inputs[0].images[0];
    auto pixels = texelsOf(inputs[0]);
    const auto mask = inputs.size() > 1 ? texelsOf(inputs[1]) : std::vector<float>{};
    if (!mask.empty() && mask.size() != pixels.size()) return fail(err, HANIYA_EXT_INVALID_VALUE, "the pictures have different sizes");
    for (size_t i = 0; i < pixels.size(); ++i)
        if (i % 4 != 3) pixels[i] = mask.empty() ? 1 - pixels[i] : pixels[i] * (1 - mask[i / 4 * 4]);
    image.format = HANIYA_PIXEL_RGBA32F;
    image.pixels = pixels.data();
    return out->image(out->ctx, &image, nullptr);
}

int32_t backwards(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    auto sound = *inputsOf(req)[0].sound;
    std::vector<float> samples(sound.samples, sound.samples + sound.frames * sound.channels);
    for (uint64_t i = 0; i < sound.frames; ++i)
        for (uint32_t c = 0; c < sound.channels; ++c) samples[i * sound.channels + c] = sound.samples[(sound.frames - 1 - i) * sound.channels + c];
    sound.samples = samples.data();
    return out->sound(out->ctx, &sound);
}

// The letter A as a triangle with a hole, B as a disc made of curves and C as a picture; `wide` is their advance.
int32_t shapes(void*, const HaniyaContentOutput* out, const char* family, float wide) {
    static constexpr float a[] = {0, 0, .5f, 1, 1, 0, .3f, .2f, .7f, .2f, .5f, .6f};
    static constexpr uint32_t twoOfThree[] = {3, 3}, eight = 8;
    static constexpr float disc[] = {0, .5f, 0, 1, .5f, 1, 1, 1, 1, .5f, 1, 0, .5f, 0, 0, 0};
    static constexpr uint8_t curved[] = {0, 1, 0, 1, 0, 1, 0, 1};
    static constexpr float ring[] = {1, 1, 1, 1, 0, 1, 1, 1, 1};
    HaniyaGlyph glyphs[4]{};
    glyphs[0] = {'A', wide, a, nullptr, twoOfThree, 2};
    glyphs[1] = {'B', wide, disc, curved, &eight, 1};
    glyphs[2].character = 'C', glyphs[2].advance = wide;
    glyphs[2].picture = ring, glyphs[2].picture_width = glyphs[2].picture_height = 3;
    glyphs[2].picture_y = .75f, glyphs[2].picture_scale = .25f;
    glyphs[3].character = ' ', glyphs[3].advance = wide / 2;
    static constexpr HaniyaKerning close[] = {{'A', 'B', -.25f}};
    HaniyaFontDesc font{};
    font.struct_size = sizeof(font);
    font.family = family;
    font.units_per_em = 1, font.ascender = 1, font.descender = -.25f;
    font.glyphs = glyphs, font.glyph_count = 4;
    font.kernings = close, font.kerning_count = 1;
    return out->font(out->ctx, &font);
}
int32_t shapeFont(void* user, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    return shapes(user, out, "Shapes", float(paramOf(req, "wide")));
}
int32_t sameFont(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    const auto& font = inputsOf(req)[0];
    return out->encoded_font(out->ctx, "given", font.font, font.font_size, font.font_face);
}

// ".shp": "SHP1" and a digit for each font in it, which is its width.
int32_t isShapes(void*, const void* bytes, size_t size) { return size > 4 && std::memcmp(bytes, "SHP1", 4) == 0; }
int32_t readShapes(void* user, const HaniyaImportRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err) {
    if (!isShapes(nullptr, req->bytes, req->size)) return fail(err, HANIYA_EXT_CORRUPT, "not a SHP1 file");
    if (4 + size_t(req->face) >= req->size) return fail(err, HANIYA_EXT_OUT_OF_RANGE, "the file has no such face");
    out->loss(out->ctx, "header", "hints are left out");
    return shapes(user, out, "File", float(static_cast<const char*>(req->bytes)[4 + req->face] - '0'));
}

// The corners of all meshes as data, and data the other way round.
int32_t corners(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    std::vector<float> all;
    for (const auto& mesh : meshesOf(inputsOf(req)[0])) all.insert(all.end(), mesh.positions, mesh.positions + size_t(mesh.vertex_count) * 3);
    return out->data(out->ctx, "content_ext corners", all.data(), all.size() * sizeof(float));
}
int32_t reversed(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    const auto& from = inputsOf(req)[0];
    std::string bytes(static_cast<const char*>(from.data), from.data_size);
    return out->data(out->ctx, (std::string(from.data_type) + " reversed").c_str(), std::string(bytes.rbegin(), bytes.rend()).data(), bytes.size());
}

// Puts everything one higher in the world, whatever it hangs on, and checks what it is told about it.
std::optional<Host> host;
int32_t lift(void*, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    return caught(err, [&] {
        const uint64_t list[] = {uint64_t{1} << 32, uint64_t{1} << 32 | 1, uint64_t{1} << 32 | 2};  // The first ones of a world.
        const size_t count = std::size(list);
        std::vector<HaniyaPose> at(count), now(count);
        std::vector<uint64_t> above(count);
        call([&](HaniyaExtError* e) { return ctx->poses(ctx->ctx, list, count, at.data(), e); });
        call([&](HaniyaExtError* e) { return ctx->parents(ctx->ctx, list, count, above.data(), e); });
        const auto since = ctx->moves(ctx->ctx);
        std::vector<uint8_t> moved(count);
        call([&](HaniyaExtError* e) { return ctx->changes(ctx->ctx, list, count, since, moved.data(), e); });
        for (const auto one : moved) if (one) wrong("nothing has moved yet");
        for (auto& pose : at) pose.position[1] += 1;
        // Parents first.
        for (size_t i = 0; i < count; ++i) call([&](HaniyaExtError* e) { return ctx->set_poses(ctx->ctx, list + i, 1, &at[i], e); });
        call([&](HaniyaExtError* e) { return ctx->poses(ctx->ctx, list, count, now.data(), e); });
        call([&](HaniyaExtError* e) { return ctx->changes(ctx->ctx, list, count, since, moved.data(), e); });
        size_t hanging = 0;
        for (size_t i = 0; i < count; ++i) {
            hanging += above[i] != 0;
            if (moved[i] != 1) wrong("it was moved, and nothing came or went");
            for (int k = 0; k < 3; ++k) if (std::abs(now[i].position[k] - at[i].position[k]) > 1e-4f) wrong("it is not where it was put");
            for (int k = 0; k < 4; ++k) if (std::abs(now[i].rotation[k] - at[i].rotation[k]) > 1e-4f) wrong("it is not turned as it was put");
        }
        for (size_t n = 0; n < 6; ++n) if (fromText(toText(std::string("\0\xff\x80z\x01", 5).substr(0, n))) != std::string("\0\xff\x80z\x01", 5).substr(0, n)) wrong("bytes as text");
        host->log(0, ("lifted " + std::to_string(count) + ", " + std::to_string(hanging) + " of them hanging").c_str());
        uint64_t gone = list[0] + (uint64_t{7} << 32);
        if (HaniyaExtError why{}; ctx->poses(ctx->ctx, &gone, 1, now.data(), &why) == HANIYA_EXT_OK) wrong("an entity that is not there has a place");
    });
}

// Mistakes, by their number.
int32_t wrong(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    const auto place = node();
    switch (int(paramOf(req, "which"))) {
    case 0: return out->keep(out->ctx, 0, HANIYA_PART_MATERIAL, 99, nullptr);
    case 1: return out->keep(out->ctx, 7, HANIYA_PART_MESH, 0, nullptr);
    case 2: return out->keep(out->ctx, 0, HANIYA_PART_MESH, 0, nullptr);  // No node shows it.
    case 3: { auto material = haniya::ext::material(); material.like = 5; return out->material(out->ctx, &material, nullptr); }
    case 4: { auto shown = node(); const uint32_t mesh = 3; shown.meshes = &mesh, shown.mesh_count = 1; return out->node(out->ctx, &shown, nullptr); }
    case 5: return shapes(nullptr, out, "wrong", 1);
    case 7: { TRY(out->keep_model(out->ctx, 0, &place, nullptr)); auto hangs = node(); hangs.bone = 4; return out->node(out->ctx, &hangs, nullptr); }
    case 8: {
        static constexpr float p[] = {0, 0, 0, 1, 0, 0, 0, 1, 0}, w[] = {1, 1, 1}, inverse[] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        static constexpr uint16_t j[] = {0, 0, 0};
        static constexpr uint32_t i[] = {0, 1, 2}, bind = 5;
        const HaniyaSkin skin{1, j, w, 1, &bind, inverse};
        const HaniyaJoint joint{"only", -1, {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}}};
        HaniyaRig rig{};
        rig.struct_size = sizeof(rig), rig.base[0] = rig.base[4] = rig.base[8] = 1;
        rig.joints = &joint, rig.joint_count = 1;
        TRY(out->rig(out->ctx, &rig));
        HaniyaMeshDesc mesh{};
        mesh.struct_size = sizeof(mesh), mesh.vertex_count = 3, mesh.index_count = 3, mesh.indices = i, mesh.positions = p, mesh.material = -1, mesh.node = -1, mesh.skin = &skin;
        return out->mesh(out->ctx, &mesh, nullptr);
    }
    default: return out->keep_model(out->ctx, 0, &place, nullptr);
    }
}
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    Host host(api);
    if (!host.valid()) return fail(err, HANIYA_EXT_UNSUPPORTED, "incompatible host ABI");
    static constexpr HaniyaOpInputDesc kScatter[] = {{"ground", HANIYA_CONTENT_MODEL, 0}, {"things", HANIYA_CONTENT_MODEL, 1}}, kModel[] = {{"model", HANIYA_CONTENT_MODEL, 0}},
                                       kPictures[] = {{"base", HANIYA_CONTENT_IMAGE, 0}, {"mask", HANIYA_CONTENT_IMAGE, 1}}, kSound[] = {{"sound", HANIYA_CONTENT_SOUND, 0}},
                                       kFont[] = {{"in", HANIYA_CONTENT_FONT, 0}};
    static constexpr HaniyaOpParamDesc kCount[] = {{"count", 3}}, kFactor[] = {{"factor", 2}}, kWide[] = {{"wide", 1}}, kWhich[] = {{"which", 0}};
    const auto add = [&](const char* name, HaniyaContentKind output, HaniyaOperatorFn run, std::span<const HaniyaOpInputDesc> inputs, std::span<const HaniyaOpParamDesc> params,
                         bool more = false) {
        HaniyaOperatorDesc d{};
        d.name = name, d.version = 1, d.output = output, d.evaluate = run;
        d.summary = more ? "Copies of things on a ground." : nullptr;
        d.inputs = inputs.data(), d.input_count = uint32_t(inputs.size()), d.more_inputs = more;
        d.params = params.data(), d.param_count = uint32_t(params.size());
        return host.registerOperator(d, err);
    };
    TRY(add("scatter", HANIYA_CONTENT_MODEL, scatter, kScatter, kCount, true));
    TRY(add("taller", HANIYA_CONTENT_MODEL, taller, kModel, kFactor));
    TRY(add("slower", HANIYA_CONTENT_MODEL, slower, kModel, {}));
    TRY(add("twins", HANIYA_CONTENT_MODEL, twins, kModel, {}));
    TRY(add("partly", HANIYA_CONTENT_MODEL, partly, kModel, {}));
    TRY(add("blend_images", HANIYA_CONTENT_IMAGE, blend, kPictures, {}));
    TRY(add("backwards", HANIYA_CONTENT_SOUND, backwards, kSound, {}));
    TRY(add("shape_font", HANIYA_CONTENT_FONT, shapeFont, {}, kWide));
    TRY(add("same_font", HANIYA_CONTENT_FONT, sameFont, kFont, {}));
    static constexpr HaniyaOpInputDesc kData[] = {{"bytes", HANIYA_CONTENT_DATA, 0}};
    TRY(add("corners", HANIYA_CONTENT_DATA, corners, kModel, {}));
    TRY(add("reversed", HANIYA_CONTENT_DATA, reversed, kData, {}));
    ::host.emplace(api);
    static constexpr const char* kPlaces[] = {"core.Transform"};
    TRY(host.registerSystem("content_ext.lift", HANIYA_PHASE_PRE_GAME, kPlaces, kPlaces, lift, nullptr, {}, {}, err));
    TRY(add("wrong", HANIYA_CONTENT_MODEL, wrong, kModel, kWhich));
    static constexpr const char* kShp[] = {".shp", nullptr};
    HaniyaImporterDesc font{};
    font.name = "shapes", font.version = 1, font.kind = HANIYA_CONTENT_FONT;
    font.extensions = kShp, font.matches = isShapes, font.import = readShapes;
    TRY(host.registerImporter(font, err));
    *desc = {sizeof(HaniyaExtensionDesc), "content_ext", "1.0.0", "MIT", nullptr};
    return HANIYA_EXT_OK;
}
