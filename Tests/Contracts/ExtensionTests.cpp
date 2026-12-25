#include <haniya/ext_abi.h>
#include <haniya/runtime/Session.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace haniya;
namespace fs = std::filesystem;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(std::string("ExtensionTests failed: ") + msg);
}
template<class T> T ok(base::Result<T> r) {
    if (auto* e = std::get_if<base::Error>(&r))
        throw std::runtime_error(std::string(base::codeName(e->code)) + " " + e->path + ": " + e->message);
    return std::get<T>(std::move(r));
}

void writeFile(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

void testSampleExtensionEndToEnd(const fs::path& tmp, const fs::path& sampleLib) {
    const fs::path dir = tmp / "sample_proj";
    fs::create_directories(dir / "Extensions");
    const fs::path extCopy = dir / "Extensions" / sampleLib.filename();
    fs::copy_file(sampleLib, extCopy, fs::copy_options::overwrite_existing);
    const fs::path marker = tmp / "unreg_marker.txt";

    const std::string extStem = sampleLib.stem().string();
    writeFile(dir / "project.haniya",
              "{\"format\":2,\"id\":\"44444444444444444444444444444444\",\"name\":\"ExtDemo\","
              "\"entry\":\"dist/main.js\",\"extensions\":[\"Extensions/" + extStem + "\"]}");

    // Escape backslashes for JS string literal.
    std::string markerJs = marker.generic_string();
    writeFile(dir / "dist/main.js",
              "import { asset, defineComponent, defineSystem, defineEvent, defineAsset, gen, gpu, ext, f32, f64, i32, bool, vec3, entity, str } from \"@haniya/engine\";\n"
              "const Val = defineComponent(\"demo.Val\", { x: f32(0) });\n"
              "const q = defineAsset(\"quad\", gen.ext_quad({ width: 4, height: 2 }));\n"
              "const stripes = defineAsset(\"stripes\", gen.ext_stripes({ direction: \"vertical\" }));\n"
              "const tri = asset.model(\"Assets/one.tri\", { scale: 2 });\n"
              "const Pulse = defineEvent(\"demo.Pulse\", { strength: f64(), n: i32(), on: bool(), who: entity(), label: str(), at: vec3() });\n"
              "const Echo = defineEvent(\"demo.Echo\", { strength: f64(), text: str(), who: entity() });\n"
              "defineSystem({ name: \"demo.echo\", reads: [Pulse], writes: [Echo], run(ctx) {\n"
              "  for (const p of ctx.events(Pulse)) { if (p.n === -4 && p.on && p.at[2] === 3) ctx.emit(Echo, { strength: p.strength, text: p.label }); }\n"
              "} });\n"
              "let init = false;\n"
              "defineSystem({\n"
              "  name: \"demo.run\", phase: \"PreGame\", reads: [\"core.Transform\"], writes: [Val],\n"
              "  run(ctx) {\n"
              "    if (!init) {\n"
              "      init = true;\n"
              "      ext.setMarker(\"" + markerJs + "\");\n"
              "      const e = ctx.spawn();\n"
              "      ctx.add(e, Val, { x: 1 });\n"
              "      ctx.add(e, \"core.Transform\", {});\n"
              "      ctx.metric(\"stripes\", ctx.texture(stripes) > 0n ? 1 : 0);\n"
              "      const info = ctx.model(tri);\n"
              "      ctx.metric(\"triWidth\", info.bounds.max[0]);\n"
              "      ctx.metric(\"triTextures\", info.textures.length);\n"
              "      const ramp = ext.ramp(5);\n"
              "      ext.ramp(2);\n"
              "      ctx.metric(\"ramp\", ramp instanceof Float32Array && ramp.length === 5 ? ramp[4] : -1);\n"
              "      ctx.metric(\"gpu\", gpu.ext_fill.uniforms.scale === \"float\" && gpu.ext_fill.mode === \"compute\" ? 1 : 0);\n"
              "      ctx.metric(\"meshOk\", ctx.mesh(q.key) > 0n ? 1 : 0);\n"
              "      const arr = new Float32Array([1, 2, 3, 4]);\n"
              "      const sum = ext.scaleAdd(arr, 2, 0.5);\n"
              "      ctx.metric(\"sum\", sum);\n"
              "      ctx.metric(\"arr3\", arr[3]);\n"
              "    }\n"
              "    ctx.query([Val], (b) => {\n"
              "      if (b.count > 0) ctx.metric(\"valX\", b.Val.x[0]);\n"
              "    });\n"
              "    ctx.query([\"core.Transform\"], (b) => { if (b.count > 0) ctx.metric(\"moved\", b.Transform.position[0]); });\n"
              "  }\n"
              "});\n");
    // A format of the extension, with a file of its own and a picture the engine reads.
    const float corners[9] = {0, 0, 0, 1.5f, 0, 0, 0, 1, 0};
    writeFile(dir / "Assets/one.pts", {reinterpret_cast<const char*>(corners), sizeof(corners)});
    writeFile(dir / "Assets/dot.bmp", std::string_view("BM\x3a\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\1\0\0\0\1\0\0\0\1\0\x18\0\0\0\0\0"
                                                       "\4\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x10\x20\x30\0", 58));
    writeFile(dir / "Assets/one.tri", std::string("TRI1\xff\x80\x40") + "one.pts\ndot.bmp");

    {
        auto session = ok(runtime::Session::open(dir, 123));
        check(session->extensions().loaded().size() == 1, "1 extension loaded");
        check(session->extensions().loaded()[0].name == "sample_ext", "extension name");
        const std::string dts = session->host().generateDts();
        check(dts.find("readonly scaleAdd: (buf: Float32Array, scale: number, bias: number) => number;") != std::string::npos,
              "ext.scaleAdd in generateDts");
        check(dts.find("    ext_quad(") != std::string::npos, "gen.ext_quad in generateDts");
        const std::string desc = session->host().describe();
        check(desc.find("\"scaleAdd\"") != std::string::npos && desc.find("\"ext_quad\"") != std::string::npos,
              "ext function and operator in describe");

        check(dts.find("readonly ext_fill: ShaderDesc & { readonly name: \"ext_fill\"; readonly mode: \"compute\"; readonly uniforms: { readonly scale: \"float\"; }; readonly buffers: readonly [\"values\"]; };") != std::string::npos,
              "gpu.ext_fill in generateDts");
        check(desc.find("\"tri\":[\".tri\"]") != std::string::npos, "the extension's format in describe");
        check(desc.find("the author's name is not kept") != std::string::npos, "losses of an extension importer in describe");

        check(!session->recordStart(1), "recordStart");
        ok(session->step());  // tick 0 spawns Val{x:1}, calls ext.scaleAdd, ext.tick adds 0 (not committed yet)
        ok(session->step());  // tick 1 Val.x == 1 -> ext.tick adds 10 -> 11
        ok(session->step());  // tick 2 Val.x == 11 -> ext.tick adds 10 -> 21
        const auto m = session->host().metrics();
        check(m.at("ramp") == 2.0, "a returned buffer is a TypedArray of its own");
        check(m.at("stripes") == 1.0 && m.at("gpu") == 1.0, "image operator and GPU operator reach TypeScript");
        check(m.at("triWidth") == 3.0 && m.at("triTextures") == 1.0, "extension importer reads its files, a BMP and the scale");
        check(m.at("moved") == 11.0, "a native query writes core.Transform");
        check(m.at("meshOk") == 1.0, "gen.ext_quad uploaded mesh");
        check(std::abs(m.at("sum") - 22.0) < 1e-5, "ext.scaleAdd return sum == (2.5+4.5+6.5+8.5)=22");
        check(std::abs(m.at("arr3") - 8.5) < 1e-5, "ext.scaleAdd mutated Float32Array in place");
        check(std::abs(m.at("valX") - 11.0) < 1e-5, "ext.tick mutated demo.Val.x via query_column");
        check(session->extensions().metrics().at("ext.echo") == 0.5, "an event went to TypeScript and its answer came back");
        check(session->extensions().metrics().at("ext.ticks") == 3.0, "ext.tick set_metric");

        auto rec = ok(session->recordFinish());
        auto rep = ok(session->verifyReplay(rec));
        check(rep.matches() && !rep.rebound() && rep.compared == 3, "replay with extension matches");
    }
    // Session destroyed -> ExtensionManager::~ExtensionManager must have invoked haniya_extension_unregister.
    check(fs::is_regular_file(marker), "unregister callback wrote marker file on unload");
    check(readFile(marker).find("unregistered:3") != std::string::npos, "unregister received exact state");

    // Headless Session::dumpDts works without dist/main.js or simulation.start().
    const fs::path dtsDir = tmp / "dts_only";
    fs::create_directories(dtsDir / "Extensions");
    fs::copy_file(sampleLib, dtsDir / "Extensions" / sampleLib.filename(), fs::copy_options::overwrite_existing);
    writeFile(dtsDir / "dist/main.js", "");
    writeFile(dtsDir / "project.haniya",
              "{\"format\":2,\"id\":\"44444444444444444444444444444444\",\"name\":\"DtsOnly\","
              "\"entry\":\"dist/main.js\",\"extensions\":[\"Extensions/" + extStem + "\"]}");
    const std::string dumped = ok(runtime::Session::dumpDts(dtsDir));
    check(dumped.find("readonly scaleAdd: (buf: Float32Array, scale: number, bias: number) => number;") != std::string::npos,
          "dumpDts includes ext.scaleAdd");
    check(dumped.find("    ext_quad(") != std::string::npos, "dumpDts includes gen.ext_quad");
}

void testAtomicLoadRollback(const fs::path& tmp, const fs::path& sampleLib) {
    const fs::path dir = tmp / "atomic_proj";
    fs::create_directories(dir / "Extensions");
    fs::copy_file(sampleLib, dir / "Extensions" / sampleLib.filename(), fs::copy_options::overwrite_existing);
    const std::string extRel = "Extensions/" + sampleLib.stem().string();

    // 1. System name conflict ("ext.tick") after operator + function were staged must roll back cleanly.
    {
        world::World w;
        world::Simulation sim(w);
        int dummyRan = 0;
        world::System existing;
        existing.name = "ext.tick";
        existing.phase = world::Phase::PostGame;
        existing.run = [&](world::StepContext&) -> world::Status { ++dummyRan; return {}; };
        check(!sim.addSystem(std::move(existing)), "add colliding dummy system");
        auto reg = content::Registry::standard();
        script::Services svc;
        const auto table = std::make_shared<assets::Importers>(importers::standard());
        extensions::ExtensionManager mgr;
        auto err = mgr.load({dir, extRel}, sim, reg, table, svc);
        check(err.has_value() && err->code == base::ErrorCode::Conflict, "colliding system returns Conflict");
        check(!reg.operators().contains("ext_quad"), "failed load left no residual operator in registry");
        check(svc.nativeFunctions.empty() && mgr.loaded().empty(), "failed load left no residual functions or records");
        check(!sim.start(), "simulation still starts cleanly after failed extension load");
        ok(sim.step());
        check(dummyRan == 1, "original system still runs safely after DLL unload");
    }

    // 2. Loading after simulation.start() must fail with Locked and leave zero residuals.
    {
        world::World w;
        world::Simulation sim(w);
        check(!sim.start(), "start empty simulation");
        auto reg = content::Registry::standard();
        script::Services svc;
        const auto table = std::make_shared<assets::Importers>(importers::standard());
        extensions::ExtensionManager mgr;
        auto err = mgr.load({dir, extRel}, sim, reg, table, svc);
        check(err.has_value() && err->code == base::ErrorCode::Locked, "started simulation rejects load with Locked");
        check(!reg.operators().contains("ext_quad"), "locked load left no residual operator");
        check(svc.nativeFunctions.empty() && mgr.loaded().empty(), "locked load left no residual functions");
        ok(sim.step());
    }
}

void testNegativeExtensionCases(const fs::path& tmp, const fs::path& badAbi, const fs::path& badSize,
                                const fs::path& noSym, const fs::path& failInit, const fs::path& badSig, const fs::path& oldAbi) {
    const fs::path dir = tmp / "neg_proj";
    fs::create_directories(dir / "Extensions");
    auto copyExt = [&](const fs::path& src, const char* name) {
        const fs::path dst = dir / "Extensions" / (std::string(name) + src.extension().string());
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing);
        return std::string("Extensions/") + name;
    };
    const std::string pAbi = copyExt(badAbi, "bad_abi");
    const std::string pSize = copyExt(badSize, "bad_size");
    const std::string pNoSym = copyExt(noSym, "no_sym");
    const std::string pFail = copyExt(failInit, "fail_init");
    const std::string pBadSig = copyExt(badSig, "bad_sig");

    world::World w;
    world::Simulation sim(w);
    auto reg = content::Registry::standard();
    script::Services svc;
    const auto table = std::make_shared<assets::Importers>(importers::standard());
    extensions::ExtensionManager mgr;

    auto e1 = mgr.load({dir, pAbi}, sim, reg, table, svc);
    check(e1.has_value() && e1->code == base::ErrorCode::Unsupported && e1->message.find("ABI " + std::to_string(HANIYA_EXT_ABI_VERSION + 99)) != std::string::npos &&
          e1->message.find("rebuild") != std::string::npos, "a newer ABI is refused by number before anything is called");
    auto old = mgr.load({dir, copyExt(oldAbi, "old_abi")}, sim, reg, table, svc);
    check(old.has_value() && old->code == base::ErrorCode::Unsupported && old->message.find("rebuild") != std::string::npos,
          "an extension from before ABI 2 is refused before anything is called");

    auto e2 = mgr.load({dir, pSize}, sim, reg, table, svc);
    check(e2.has_value() && e2->code == base::ErrorCode::InvalidValue, "small struct_size rejected");

    auto e3 = mgr.load({dir, pNoSym}, sim, reg, table, svc);
    check(e3.has_value() && e3->code == base::ErrorCode::MissingInput, "missing register symbol rejected");

    auto e4 = mgr.load({dir, "Extensions/does_not_exist"}, sim, reg, table, svc);
    check(e4.has_value() && e4->code == base::ErrorCode::MissingInput, "missing binary rejected");

    auto e5 = mgr.load({dir, "../outside"}, sim, reg, table, svc);
    check(e5.has_value() && e5->code == base::ErrorCode::OutsideRoot, "escaping path rejected");

    auto e6 = mgr.load({dir, pFail}, sim, reg, table, svc);
    check(e6.has_value() && e6->message.find("intentional init failure") != std::string::npos, "non-zero register rejected");
    auto e7 = mgr.load({dir, pBadSig}, sim, reg, table, svc);
    check(e7.has_value() && e7->code == base::ErrorCode::InvalidValue &&
          e7->message.find("rejected bad dts_sig/name") != std::string::npos,
          "control chars and semicolons in dts_sig/name rejected");
    check(svc.nativeFunctions.empty() && mgr.loaded().empty(), "failed extension leaked zero partial registrations");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 8) throw std::runtime_error("usage: ExtensionTests <sample> <badAbi> <badSize> <noSym> <failInit> <badSig> <oldAbi>");
        const fs::path tmp = fs::temp_directory_path() / "haniya-ext-tests";
        std::error_code ec;
        fs::remove_all(tmp, ec);
        testSampleExtensionEndToEnd(tmp, argv[1]);
        testAtomicLoadRollback(tmp, argv[1]);
        testNegativeExtensionCases(tmp, argv[2], argv[3], argv[4], argv[5], argv[6], argv[7]);
        fs::remove_all(tmp, ec);
        std::cout << "ExtensionTests: all passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
