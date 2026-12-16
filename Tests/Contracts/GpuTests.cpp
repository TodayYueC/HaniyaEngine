// G01: Vulkan instance and adapter selection, windowless offscreen drawing and readback on every
// usable GPU, Slang compilation with source line diagnostics, and readable failures.
//   GpuTests                          draw on every usable adapter
//   GpuTests --require-validation     additionally fail unless the validation layer ran clean
//   GpuTests --expect-unavailable     the environment hides all drivers; expect a readable error
#include <haniya/gpu/Gpu.hpp>
#include <haniya/gpu/Shaders.hpp>

#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace haniya::gpu;
using haniya::base::ErrorCode;
using haniya::base::codeName;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while(false)

namespace {
template<class T> T value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result))
        throw std::runtime_error(std::string(codeName(error->code)) + " " + error->path + ": " + error->message);
    return std::get<T>(std::move(result));
}
template<class T> Error failure(Result<T> result) {
    CHECK(std::holds_alternative<Error>(result));
    return std::get<Error>(std::move(result));
}
ErrorCode codeOf(std::optional<Error> error) {
    CHECK(error.has_value());
    return error->code;
}
void ok(std::optional<Error> error) {
    if (error)
        throw std::runtime_error(std::string(codeName(error->code)) + " " + error->path + ": " + error->message);
}
template<class T> std::span<const std::byte> bytes(const std::vector<T>& v) { return std::as_bytes(std::span(v)); }
template<class T> std::span<const std::byte> bytes(const T& v) { return std::as_bytes(std::span(&v, 1)); }

// Instanced quads: per-vertex corner, per-instance offset and colour, push constants for scale and depth.
constexpr const char* shaderSource = R"(struct Constants { float2 scale; float depth; float pad; };
[[vk::push_constant]] ConstantBuffer<Constants> pc;
struct VertexOut { float4 position : SV_Position; float4 color : COLOR; };

VertexOut vertexMain([[vk::location(0)]] float2 corner : CORNER, [[vk::location(1)]] float2 offset : OFFSET,
                     [[vk::location(2)]] float4 color : COLOR) {
    VertexOut o;
    o.position = float4(corner * pc.scale + offset, pc.depth, 1.0);
    o.color = color;
    return o;
}

float4 fragmentMain(VertexOut i) : SV_Target { return i.color; }
)";

struct Constants { float scale[2]; float depth; float pad; };
struct InstanceData { float offset[2]; float color[4]; };

struct Scene {
    CompiledShader shader;
    BufferHandle corners, quad, indices, instances;
};

GraphicsPipelineDesc pipelineDesc(const Scene& s, std::optional<Format> depth) {
    GraphicsPipelineDesc d;
    d.vertex = {s.shader.entries[0].spirv, s.shader.entries[0].name};
    d.fragment = {s.shader.entries[1].spirv, s.shader.entries[1].name};
    d.bindings = {{0, 8, false}, {1, sizeof(InstanceData), true}};
    d.attributes = {{0, 0, VertexFormat::Float2, 0}, {1, 1, VertexFormat::Float2, 0}, {2, 1, VertexFormat::Float4, 8}};
    d.colors = {Format::RGBA8Unorm};
    d.depth = depth;
    d.pushConstantBytes = sizeof(Constants);
    d.label = depth ? "quads-depth" : "quads";
    return d;
}

std::array<std::uint8_t, 4> pixel(const std::vector<std::uint8_t>& image, std::uint32_t width, std::uint32_t x, std::uint32_t y) {
    auto* p = &image[(std::size_t{y} * width + x) * 4];
    return {p[0], p[1], p[2], p[3]};
}

bool near(std::array<std::uint8_t, 4> got, std::array<std::uint8_t, 4> want) {
    for (int i = 0; i < 4; ++i)
        if (got[i] + 2 < want[i] || got[i] > want[i] + 2)
            return false;
    return true;
}

void drawOn(Instance& instance, std::uint32_t index, ShaderCompiler& compiler) {
    auto device = value(instance.createDevice(index));
    const Adapter& a = device->adapter();
    std::cout << "adapter " << index << ": " << a.name << " (" << kindName(a.kind) << ", Vulkan " << a.api.text()
              << ", " << (a.localMemory >> 20) << " MiB, mesh=" << a.features.meshShader << " rt=" << a.features.rayTracing
              << " heap=" << a.features.descriptorHeap << " dgc=" << a.features.deviceGeneratedCommands << ")\n";

    Scene s;
    s.shader = value(compiler.compile(shaderSource, "quads.slang", {{"vertexMain", Stage::Vertex}, {"fragmentMain", Stage::Fragment}}));
    CHECK(s.shader.entries.size() == 2 && s.shader.find("vertexMain") && s.shader.find("fragmentMain"));
    std::vector<float> corners{-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};  // counter-clockwise with +y up
    std::vector<float> quad{-1, -1, 1, -1, 1, 1, -1, 1};
    std::vector<std::uint32_t> indices{0, 1, 2, 0, 2, 3};
    std::vector<InstanceData> instances{
        {{-0.5f, 0.5f}, {1, 0, 0, 1}}, {{0.5f, 0.5f}, {0, 1, 0, 1}},      // top-left red, top-right green
        {{-0.5f, -0.5f}, {0, 0, 1, 1}}, {{0.5f, -0.5f}, {1, 1, 1, 1}},    // bottom-left blue, bottom-right white
        {{0, 0}, {1, 0, 0, 1}}, {{0, 0}, {0, 0, 1, 1}},                    // depth test: near red, far blue
    };
    s.corners = value(device->createBuffer({corners.size() * 4, Vertex, Memory::Device, "corners"}, bytes(corners)));
    s.quad = value(device->createBuffer({quad.size() * 4, Vertex, Memory::Device, "quad"}, bytes(quad)));
    s.indices = value(device->createBuffer({indices.size() * 4, Index, Memory::Device, "indices"}, bytes(indices)));
    s.instances = value(device->createBuffer({instances.size() * sizeof(InstanceData), Vertex, Memory::Upload, "instances"}, bytes(instances)));
    auto target = value(device->createTexture({64, 64, Format::RGBA8Unorm, RenderTarget | CopySource, "target"}));
    auto depth = value(device->createTexture({64, 64, Format::D32Float, DepthTarget, "depth"}));
    auto flat = value(device->createPipeline(pipelineDesc(s, std::nullopt)));
    auto deep = value(device->createPipeline(pipelineDesc(s, Format::D32Float)));

    // Four instanced quads in one draw; orientation and winding must match the engine convention.
    {
        auto list = device->commands();
        list.beginPass({{{target, std::array<float, 4>{0.1f, 0.1f, 0.1f, 1}}}, std::nullopt});
        list.setPipeline(flat);
        list.setVertexBuffer(0, s.corners);
        list.setVertexBuffer(1, s.instances);
        Constants c{{0.4f, 0.4f}, 0.5f, 0};
        list.pushConstants(bytes(c));
        list.draw(6, 4);
        list.endPass();
        ok(device->submit(std::move(list)));
        auto image = value(device->read(target));
        CHECK(image.size() == 64 * 64 * 4);
        CHECK(near(pixel(image, 64, 16, 16), {255, 0, 0, 255}));
        CHECK(near(pixel(image, 64, 48, 16), {0, 255, 0, 255}));
        CHECK(near(pixel(image, 64, 16, 48), {0, 0, 255, 255}));
        CHECK(near(pixel(image, 64, 48, 48), {255, 255, 255, 255}));
        CHECK(near(pixel(image, 64, 32, 32), {26, 26, 26, 255}));
        CHECK(near(pixel(image, 64, 0, 0), {26, 26, 26, 255}));
    }
    // Indexed draws with a depth buffer: the near quad wins whichever is drawn first.
    for (bool nearFirst : {true, false}) {
        auto list = device->commands();
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, DepthAttachment{depth, 1.0f}});
        list.setPipeline(deep);
        list.setVertexBuffer(0, s.quad);
        list.setVertexBuffer(1, s.instances);
        list.setIndexBuffer(s.indices);
        for (int i = 0; i < 2; ++i) {
            bool drawNear = (i == 0) == nearFirst;
            Constants c{{0.5f, 0.5f}, drawNear ? 0.2f : 0.8f, 0};
            list.pushConstants(bytes(c));
            list.drawIndexed(6, 1, 0, 0, drawNear ? 4 : 5);
        }
        list.endPass();
        ok(device->submit(std::move(list)));
        auto image = value(device->read(target));
        CHECK(near(pixel(image, 64, 32, 32), {255, 0, 0, 255}));
        CHECK(near(pixel(image, 64, 2, 2), {0, 0, 0, 255}));
    }
    // A second pass keeps previous contents when it does not clear.
    {
        ok(device->write(s.instances, bytes(InstanceData{{0.5f, 0.5f}, {0, 1, 0, 1}})));
        auto list = device->commands();
        list.beginPass({{{target, std::nullopt}}, std::nullopt});
        list.setPipeline(flat);
        list.setVertexBuffer(0, s.corners);
        list.setVertexBuffer(1, s.instances);
        Constants c{{0.2f, 0.2f}, 0.5f, 0};
        list.pushConstants(bytes(c));
        list.draw(6, 1);
        list.endPass();
        ok(device->submit(std::move(list)));
        auto image = value(device->read(target));
        CHECK(near(pixel(image, 64, 48, 16), {0, 255, 0, 255}));
        CHECK(near(pixel(image, 64, 32, 32), {255, 0, 0, 255}));
    }

    // Failures are latched and reported, never crash, and leave the device usable.
    CHECK(failure(device->createTexture({0, 64, Format::RGBA8Unorm, RenderTarget, "empty"})).code == ErrorCode::OutOfRange);
    CHECK(failure(device->createTexture({64, 64, Format::D32Float, RenderTarget, "bad"})).code == ErrorCode::InvalidValue);
    CHECK(failure(device->createBuffer({0, Vertex, Memory::Device, "zero"})).code == ErrorCode::OutOfRange);
    CHECK(failure(device->createBuffer({4, Vertex, Memory::Device, "small"}, bytes(corners))).code == ErrorCode::OutOfRange);
    auto bad = pipelineDesc(s, std::nullopt);
    bad.pushConstantBytes = 132;
    CHECK(failure(device->createPipeline(bad)).code == ErrorCode::OutOfRange);
    bad = pipelineDesc(s, std::nullopt);
    bad.attributes.push_back({3, 7, VertexFormat::Float, 0});
    CHECK(failure(device->createPipeline(bad)).code == ErrorCode::InvalidValue);
    CHECK(codeOf(device->write(s.instances, bytes(instances), 8)) == ErrorCode::OutOfRange);
    CHECK(codeOf(device->write(s.corners, bytes(corners))) == ErrorCode::InvalidValue);
    {
        auto list = device->commands();
        list.draw(3);  // outside a pass
        CHECK(codeOf(device->submit(std::move(list))) == ErrorCode::InvalidValue);
    }
    {
        auto list = device->commands();
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
        list.setPipeline(deep);  // expects a depth target the pass does not have
        CHECK(codeOf(device->submit(std::move(list))) == ErrorCode::InvalidValue);
    }
    {
        auto list = device->commands();
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
        list.setPipeline(flat);
        std::array<std::byte, 20> tooMany{};
        list.pushConstants(tooMany);
        list.endPass();
        CHECK(codeOf(device->submit(std::move(list))) == ErrorCode::OutOfRange);
    }
    {
        auto list = device->commands();
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
        CHECK(codeOf(device->submit(std::move(list))) == ErrorCode::InvalidValue);  // pass left open
    }
    auto doomed = value(device->createBuffer({64, Vertex, Memory::Upload, "doomed"}));
    ok(device->destroy(doomed));
    CHECK(codeOf(device->destroy(doomed)) == ErrorCode::StaleHandle);
    auto reused = value(device->createBuffer({64, Vertex, Memory::Upload, "reused"}));
    CHECK(reused.index == doomed.index && reused.generation != doomed.generation);
    {
        auto list = device->commands();
        list.beginPass({{{target, std::array<float, 4>{0, 0, 0, 1}}}, std::nullopt});
        list.setPipeline(flat);
        list.setVertexBuffer(0, doomed);
        list.endPass();
        CHECK(codeOf(device->submit(std::move(list))) == ErrorCode::StaleHandle);
    }
    CHECK(codeOf(device->destroy(PipelineHandle{99, 1})) == ErrorCode::StaleHandle);
    CHECK(failure(device->read(depth)).code == ErrorCode::InvalidValue);  // no CopySource usage
    ok(device->destroy(flat));
    CHECK(codeOf(device->destroy(flat)) == ErrorCode::StaleHandle);

    // Still usable after every failure above.
    auto list = device->commands();
    list.beginPass({{{target, std::array<float, 4>{0, 1, 0, 1}}}, std::nullopt});
    list.endPass();
    ok(device->submit(std::move(list)));
    CHECK(near(pixel(value(device->read(target)), 64, 5, 5), {0, 255, 0, 255}));
}

void shaderErrors(ShaderCompiler& compiler) {
    std::string broken = "float4 fragmentMain() : SV_Target\n{\n    return undefinedColour;\n}\n";
    auto error = failure(compiler.compile(broken, "Materials/broken.slang", {{"fragmentMain", Stage::Fragment}}));
    std::cout << "shader error reported as " << error.path << ": " << error.message << "\n";
    CHECK(error.code == ErrorCode::ShaderCompile);
    CHECK(error.path.starts_with("Materials/broken.slang:3:"));
    CHECK(error.message.find("undefinedColour") != std::string::npos);
    CHECK(!compiler.diagnostics().empty() && compiler.diagnostics()[0].line == 3 && compiler.diagnostics()[0].error);

    auto missing = failure(compiler.compile(shaderSource, "quads.slang", {{"noSuchEntry", Stage::Vertex}}));
    std::cout << "missing entry reported as " << missing.path << ": " << missing.message << "\n";
    CHECK(missing.code == ErrorCode::ShaderCompile && missing.message.find("noSuchEntry") != std::string::npos);
    CHECK(failure(compiler.compile(shaderSource, "quads.slang", {})).code == ErrorCode::InvalidValue);
    // A syntax error on line 2 of a multi-line file.
    auto syntax = failure(compiler.compile("struct A { float x; };\nfloat4 f( : SV_Target { return 1; }\n", "syntax.slang",
                                           {{"f", Stage::Fragment}}));
    CHECK(syntax.code == ErrorCode::ShaderCompile && syntax.path.starts_with("syntax.slang:2:"));

    auto parsed = parseDiagnostics("a/b.slang(12): error 30015: undefined identifier 'x'.\n"
                                   "    return x;\n"
                                   "c.slang(4, 7): warning 15205: unused\r\n"
                                   "c.slang(5): note: see declaration\n"
                                   "loose text\n");
    CHECK(parsed.size() == 2);
    CHECK(parsed[0].file == "a/b.slang" && parsed[0].line == 12 && parsed[0].column == 0 && parsed[0].error && parsed[0].code == "30015");
    CHECK(parsed[0].message.find("return x;") != std::string::npos);
    CHECK(parsed[1].file == "c.slang" && parsed[1].line == 4 && parsed[1].column == 7 && !parsed[1].error);
    CHECK(parsed[1].message.find("see declaration") != std::string::npos && parsed[1].message.find("loose text") != std::string::npos);
    CHECK(parseDiagnostics("").empty());
    auto modern = parseDiagnostics("error[E30015]: undefined identifier\n"
                                   " --> Materials/m.slang:3:12\n"
                                   "  |\n"
                                   "3 | return x;\n"
                                   "  |        ^ undefined identifier 'x'.\n"
                                   "--'\n"
                                   "warning[E15205]: unused variable\n"
                                   " --> m.slang:9\n"
                                   "note: declared here\n"
                                   " --> m.slang:2:1\n"
                                   "fatal error[E40003]: compilation ceased\n"
                                   "abort compilation: fatal error[E40003]: compilation ceased\n");
    CHECK(modern.size() == 3);
    CHECK(modern[0].file == "Materials/m.slang" && modern[0].line == 3 && modern[0].column == 12 && modern[0].error);
    CHECK(modern[0].code == "30015" && modern[0].message.find("undefined identifier 'x'") != std::string::npos);
    CHECK(modern[1].line == 9 && modern[1].column == 0 && !modern[1].error && modern[1].message.find("declared here") != std::string::npos);
    CHECK(modern[2].error && modern[2].line == 0 && modern[2].code == "40003");
    CHECK(parseDiagnostics("internal compiler error\n").size() == 1);
}
}

int main(int argc, char** argv) try {
    bool requireValidation = false, expectUnavailable = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        requireValidation |= arg == "--require-validation";
        expectUnavailable |= arg == "--expect-unavailable";
    }
    if (expectUnavailable) {
        // A machine without a Vulkan loader.
        InstanceOptions noLoader;
        noLoader.loader = "Haniya/no-such-dir/vulkan-1.dll";
        auto missing = failure(Instance::create(noLoader));
        CHECK(missing.code == ErrorCode::GpuUnavailable && missing.message.find("no-such-dir") != std::string::npos);
        std::cout << "no loader reported as " << codeName(missing.code) << ": " << missing.message << "\n";
        // A loader with no driver: the test environment points the loader at a missing driver file.
        // Elevated processes make the loader ignore that variable; then this half is not exercised.
        auto result = Instance::create({true, false, {}, {}});
        if (std::holds_alternative<std::unique_ptr<Instance>>(result)) {
            std::cout << "NOTE: the loader ignored VK_DRIVER_FILES (elevated process?); no-driver case not exercised\n";
        } else {
            auto error = std::get<Error>(result);
            CHECK(error.code == ErrorCode::GpuUnavailable);
            CHECK(!error.message.empty() && error.message.find("Vulkan") != std::string::npos);
            std::cout << "no driver reported as " << codeName(error.code) << ": " << error.message << "\n";
        }
        return 0;
    }

    auto compiler = value(ShaderCompiler::create());
    std::cout << "slang " << compiler->version() << "\n";
    shaderErrors(*compiler);

    // Requirements no adapter meets produce a readable reason per adapter.
    {
        InstanceOptions options;
        options.requirements.api = {9, 0, 0};
        auto created = Instance::create(options);
        if (auto* instance = std::get_if<std::unique_ptr<Instance>>(&created)) {
            auto error = failure((*instance)->createDevice());
            CHECK(error.code == ErrorCode::GpuFeature);
            CHECK(error.message.find("required 9.0.0") != std::string::npos);
            for (auto& a : (*instance)->adapters())
                CHECK(!a.usable() && error.message.find(a.name) != std::string::npos);
            CHECK(failure((*instance)->createDevice(0)).code == ErrorCode::GpuFeature);
            CHECK(failure((*instance)->createDevice(99)).code == ErrorCode::OutOfRange);
            std::cout << "unmet requirements reported as: " << error.message << "\n";
        }
    }

    auto created = Instance::create({true, false, {}, {}});
    if (auto* error = std::get_if<Error>(&created)) {
        if (error->code == ErrorCode::GpuUnavailable && !requireValidation) {
            std::cout << "SKIP: " << error->message << "\n";
            return 77;
        }
        (void)value(std::move(created));
        return 1;
    }
    auto instance = std::get<std::unique_ptr<Instance>>(std::move(created));
    std::cout << "validation " << (instance->validating() ? "on" : "unavailable") << "\n";
    if (requireValidation)
        CHECK(instance->validating());
    int drawn = 0;
    for (auto& a : instance->adapters()) {
        if (!a.usable()) {
            std::cout << "adapter " << a.index << ": " << a.name << " skipped:";
            for (auto& m : a.missing)
                std::cout << " " << m << ";";
            std::cout << "\n";
            continue;
        }
        drawOn(*instance, a.index, *compiler);
        ++drawn;
    }
    if (drawn == 0) {
        std::cout << "SKIP: no usable Vulkan 1.3 adapter\n";
        return 77;
    }
    auto diagnostics = instance->diagnostics();
    for (auto& m : diagnostics.messages)
        std::cout << m << "\n";
    CHECK(diagnostics.errors == 0 && diagnostics.warnings == 0);
    std::cout << "drew on " << drawn << " adapter(s); validation messages: " << diagnostics.errors + diagnostics.warnings << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
