// M2-C1 / M2-C3: PassGraph unit tests (cycles, R/W conflicts, culling, TexturePool aliasing)
// + haniya_gpu storageBindless / useStorage validation, followed by CustomPassTests on every adapter.
#include "GpuSupport.hpp"
#include "../../Engine/Renderer/PassGraph.hpp"
#include <haniya/renderer/Renderer.hpp>

#include <algorithm>
#include <set>

namespace rr = haniya::renderer;
namespace rrd = haniya::renderer::detail;
using namespace gputest;

void runCustomPassTests(Device& device);

namespace {

void testGraphCompileChecks(Device& device) {
    // 1. Cycle detection with readable path.
    {
        rrd::PassGraph g;
        auto out = value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget, "cyc out"}));
        auto gt = g.importTexture(out, "final");
        rrd::PassNode a;
        a.name = "A";
        a.after = {"B"};
        a.textures = {{gt, rrd::GraphAccess::ColorWrite}};
        rrd::PassNode b;
        b.name = "B";
        b.after = {"A"};
        g.addPass(std::move(a));
        g.addPass(std::move(b));
        const auto err = failure(g.compile());
        CHECK(err.code == ErrorCode::Cycle);
        CHECK(err.message.find("A") != std::string::npos && err.message.find("B") != std::string::npos);
        device.destroy(out);
    }

    // 2. Same-pass graphics R/W conflict on the same texture is rejected.
    {
        rrd::PassGraph g;
        auto out = value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget | Sampled, "rw out"}));
        auto gt = g.importTexture(out, "rt");
        rrd::PassNode p;
        p.name = "bad_rw";
        p.isGraphics = true;
        p.textures = {{gt, rrd::GraphAccess::Sampled}, {gt, rrd::GraphAccess::ColorWrite}};
        g.addPass(std::move(p));
        const auto err = failure(g.compile());
        CHECK(err.code == ErrorCode::Conflict || err.code == ErrorCode::InvalidValue);
        device.destroy(out);
    }

    // 2b. Sampling and storage-reading one texture in the same pass needs two layouts at once.
    for (const auto sampled : {rrd::GraphAccess::Sampled, rrd::GraphAccess::DepthRead}) {
        rrd::PassGraph g;
        auto out = value(device.createTexture({16, 16, Format::RGBA8Unorm, Sampled | StorageImage, "layout out"}));
        auto gt = g.importTexture(out, "both");
        rrd::PassNode p;
        p.name = "two_layouts";
        p.isGraphics = false;
        p.textures = {{gt, sampled}, {gt, rrd::GraphAccess::StorageRead}};
        g.addPass(std::move(p));
        const auto err = failure(g.compile());
        CHECK(err.code == ErrorCode::Conflict);
        CHECK(err.message.find("two_layouts") != std::string::npos && err.message.find("both") != std::string::npos);
        device.destroy(out);
    }

    // 3. Same-pass compute BufferReadWrite on persistent buffer is allowed & NOT culled.
    {
        rrd::PassGraph g;
        auto buf = value(device.createBuffer({64, Storage, Memory::Device, "persist buf"}));
        auto gb = g.importBuffer(buf, "particles");
        rrd::PassNode cp;
        cp.name = "sim";
        cp.isGraphics = false;
        cp.buffers = {{gb, rrd::GraphAccess::BufferReadWrite}};
        g.addPass(std::move(cp));
        const auto live = value(g.compile());
        CHECK(live.size() == 1 && live[0] == 0);
        device.destroy(buf);
    }

    // 4. Dead-pass culling drops unconsumed transient pass, keeps persistent buffer writer & final writer.
    {
        rrd::PassGraph g;
        auto out = value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget, "out"}));
        auto buf = value(device.createBuffer({64, Storage, Memory::Device, "buf"}));
        auto gOut = g.importTexture(out, "final");
        auto gBuf = g.importBuffer(buf, "buf");
        auto gDead = g.createTexture("dead_rt", {16, 16, Format::RGBA16Float, RenderTarget | Sampled, "dead"});
        rrd::PassNode pDead;
        pDead.name = "dead_pass";
        pDead.textures = {{gDead, rrd::GraphAccess::ColorWrite}};
        rrd::PassNode pCompute;
        pCompute.name = "compute_keep";
        pCompute.isGraphics = false;
        pCompute.buffers = {{gBuf, rrd::GraphAccess::BufferWrite}};
        rrd::PassNode pMain;
        pMain.name = "main_pass";
        pMain.textures = {{gOut, rrd::GraphAccess::ColorWrite}};
        g.addPass(std::move(pDead));
        g.addPass(std::move(pCompute));
        g.addPass(std::move(pMain));
        const auto live = value(g.compile());
        CHECK(live.size() == 2);
        CHECK(std::find(live.begin(), live.end(), std::size_t{0}) == live.end());
        device.destroy(buf);
        device.destroy(out);
    }

    // 4b. A live pass cannot read a transient texture nobody writes; a culled one may declare it.
    {
        auto out = value(device.createTexture({16, 16, Format::RGBA8Unorm, RenderTarget, "unwritten out"}));
        for (const bool live : {true, false}) {
            rrd::PassGraph g;
            auto gOut = g.importTexture(out, "final");
            const TextureDesc td{16, 16, Format::RGBA16Float, RenderTarget | Sampled, "t"};
            auto ghost = g.createTexture("ghost", td);
            auto unused = g.createTexture("unused", td);
            rrd::PassNode p;
            p.name = "reader";
            p.textures = {{ghost, rrd::GraphAccess::Sampled}, {live ? gOut : unused, rrd::GraphAccess::ColorWrite}};
            g.addPass(std::move(p));
            auto compiled = g.compile();
            if (!live) {
                CHECK(value(std::move(compiled)).empty());
                continue;
            }
            const auto err = failure(std::move(compiled));
            CHECK(err.code == ErrorCode::MissingInput && err.message.find("ghost") != std::string::npos);
        }
        device.destroy(out);
    }

    // 5. TexturePool aliasing: 4 sequential non-overlapping 32x32 RGBA16Float transient RTs reuse <= 2 textures.
    {
        rrd::TexturePool pool(device);
        rrd::PassGraph g;
        auto out = value(device.createTexture({32, 32, Format::RGBA8Unorm, RenderTarget, "alias out"}));
        auto gOut = g.importTexture(out, "final");
        const TextureDesc td{32, 32, Format::RGBA16Float, RenderTarget | Sampled, "t"};
        auto t0 = g.createTexture("t0", td);
        auto t1 = g.createTexture("t1", td);
        auto t2 = g.createTexture("t2", td);
        auto t3 = g.createTexture("t3", td);
        auto mk = [&](std::string name, std::vector<std::pair<rrd::GraphTexture, rrd::GraphAccess>> tex) {
            rrd::PassNode n;
            n.name = std::move(name);
            n.textures = std::move(tex);
            n.run = [](CommandList&) -> rrd::Status { return {}; };
            g.addPass(std::move(n));
        };
        mk("p0", {{t0, rrd::GraphAccess::ColorWrite}});
        mk("p1", {{t0, rrd::GraphAccess::Sampled}, {t1, rrd::GraphAccess::ColorWrite}});
        mk("p2", {{t1, rrd::GraphAccess::Sampled}, {t2, rrd::GraphAccess::ColorWrite}});
        mk("p3", {{t2, rrd::GraphAccess::Sampled}, {t3, rrd::GraphAccess::ColorWrite}});
        mk("p4", {{t3, rrd::GraphAccess::Sampled}, {gOut, rrd::GraphAccess::ColorWrite}});
        auto list = device.commands();
        const auto ran = value(g.execute(list, pool));
        CHECK(ran.size() == 5);
        CHECK(pool.size() <= 2 && pool.size() > 0);
        ok(device.submit(std::move(list)));
        ok(device.waitIdle());
        pool.endFrame();
        device.destroy(out);
    }
}

void testStorageBindless(Device& device) {
    CHECK(device.bindlessLimits().storageImages > 0);
    // Cube texture with mips > 1 and Sampled | StorageImage.
    TextureDesc cd{16, 16, Format::RGBA16Float, Sampled | StorageImage, "storage cube", 3, TextureDimension::Cube, 6};
    auto cube = value(device.createTexture(cd));
    std::set<std::uint32_t> slots;
    for (std::uint32_t m = 0; m < 3; ++m) {
        for (std::uint32_t f = 0; f < 6; ++f) {
            const std::uint32_t s = value(device.storageBindless(cube, m, f));
            CHECK(slots.insert(s).second);
            // Repeat query returns cached slot.
            CHECK(value(device.storageBindless(cube, m, f)) == s);
        }
    }
    CHECK(failure(device.storageBindless(cube, 3, 0)).code == ErrorCode::OutOfRange);
    CHECK(failure(device.storageBindless(cube, 0, 6)).code == ErrorCode::OutOfRange);

    // Transition GENERAL (storage) -> SHADER_READ_ONLY_OPTIMAL (sampled) -> GENERAL in one list.
    auto list = device.commands();
    list.useStorage(cube);
    list.use(cube);
    list.useStorage(cube);
    list.use(cube);
    ok(device.submit(std::move(list)));
    ok(device.waitIdle());

    // Texture without StorageImage fails storageBindless and useStorage.
    auto plain = value(device.createTexture({8, 8, Format::RGBA8Unorm, Sampled, "plain"}));
    CHECK(failure(device.storageBindless(plain, 0, 0)).code == ErrorCode::InvalidValue);
    {
        auto badList = device.commands();
        badList.useStorage(plain);
        CHECK(failure(device.submit(std::move(badList))).code == ErrorCode::InvalidValue);
    }
    device.destroy(plain);
    device.destroy(cube);
}

}  // namespace

int main(int argc, char** argv) try {
    const bool required = argc == 2 && std::string_view(argv[1]) == "--require-validation";
    CHECK(argc == 1 || required);
    auto result = Instance::create(testInstance());
    if (auto* error = std::get_if<Error>(&result); error && error->code == ErrorCode::GpuUnavailable && !required) {
        std::cout << "SKIP: " << error->message << '\n';
        return 77;
    }
    auto instance = value(std::move(result));
    CHECK(!required || instance->validating());
    int tested = 0;
    for (const auto& adapter : instance->adapters()) {
        if (!adapter.usable()) continue;
        std::cout << "adapter " << adapter.index << ": " << adapter.name << '\n';
        DeviceOptions options;
        options.adapter = adapter.index;
        auto device = value(instance->createDevice(options));
        testGraphCompileChecks(*device);
        testStorageBindless(*device);
        runCustomPassTests(*device);
        ok(device->waitIdle());
        ++tested;
    }
    CHECK(tested > 0);
    requireClean(*instance);
    std::cout << "RenderGraphTests: " << tested << " adapter(s) passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
