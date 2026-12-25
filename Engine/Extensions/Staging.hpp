#pragma once
// What one extension registers, kept aside until all of it is accepted.
#include "RigView.hpp"
#include <haniya/import/Import.hpp>
#include <deque>

namespace haniya::extensions {

// Text an extension reports an error with.
struct ErrorText {
    char text[512]{};
    HaniyaExtError raw{0, text, sizeof(text)};
    Error as(int32_t code, std::string_view path) {
        text[sizeof(text) - 1] = '\0';
        return mapExtError(code, path, text);
    }
};
// Copies the message into the extension's buffer and returns the code.
int32_t refuse(HaniyaExtError* err, int32_t code, std::string_view message);
int32_t codeOf(ErrorCode code);
bool plainName(const char* text);  // Not empty, one line.

struct Staging {
    ExtensionManager::Impl* manager{};
    std::string path;
    const content::Registry* registry{};
    const script::Services* services{};
    std::shared_ptr<const assets::Importers> importers;  // Of the project, for operators that hand over files in memory.

    std::vector<script::NativeFunction> functions;
    std::vector<std::pair<std::string, content::Operator>> operators;
    std::vector<world::System> systems;
    std::vector<std::unique_ptr<assets::Importer>> formats;
    std::vector<script::ShaderCompileRequest> shaders;
    std::vector<script::ComponentDesc> events;
    std::vector<Mixing> mixers;

    HaniyaHostApi api();
};

// Bridge.cpp
int32_t registerFunction(void* host, const HaniyaTsFnDesc*, HaniyaExtError*);
int32_t registerSystem(void* host, const HaniyaSystemDesc*, HaniyaExtError*);
int32_t registerMixer(void* host, const HaniyaMixerDesc*, HaniyaExtError*);
// WorldAccess.cpp
// What a system reads of the world beside its queries, for as long as it runs.
struct WorldAccess {
    world::StepContext& step;
    ExtensionManager::Impl& manager;
    std::deque<std::vector<std::uint64_t>> entities{};
    std::deque<std::vector<HaniyaText>> texts{};
    std::deque<std::vector<float>> positions{};
    std::deque<std::shared_ptr<const content::Value>> held{};
    std::deque<RigView> rigs{};
    std::deque<std::shared_ptr<const render::PoseData>> poses{};
    std::string name{};

    static void offer(HaniyaSystemCtx&);  // Fills in the functions; ctx is a WorldAccess.
};
// Events.cpp
int32_t registerEvent(void* host, const HaniyaEventDesc*, HaniyaExtError*);
int32_t emitEvent(world::StepContext& step, const char* event, const HaniyaNamedValue* fields, uint32_t count, HaniyaExtError*);
int32_t readEvents(world::StepContext& step, const char* event, HaniyaEventFn run, void* user, HaniyaExtError*);
// Contents.cpp
int32_t registerOperator(void* host, const HaniyaOperatorDesc*, HaniyaExtError*);
int32_t registerImporter(void* host, const HaniyaImporterDesc*, HaniyaExtError*);
int32_t registerGpuOperator(void* host, const HaniyaGpuOperatorDesc*, HaniyaExtError*);

// Collects what an operator or importer hands over, copying it into normalized content.
class ContentSink {
public:
    // `source` gives access to the importers that read encoded images and fonts, `inputs` is what an operator takes.
    ContentSink(std::string name, content::ByteLimit limit, const importers::Source& source, std::vector<content::Loss>* losses,
                std::span<const content::Value* const> inputs = {})
        : name_(std::move(name)), limit_(limit), source_(source), losses_(losses), inputs_(inputs), kept_(inputs.size()) {}
    HaniyaContentOutput output();
    Result<content::Value> take(HaniyaContentKind kind);

private:
    void afford(double bytes);
    std::uint32_t image(const HaniyaImageDesc&);
    std::uint32_t encoded(const char* name, const void* bytes, std::size_t size, std::uint32_t usage);
    std::uint32_t material(const HaniyaMaterialDesc&);
    std::uint32_t node(const HaniyaNodeDesc&);
    std::uint32_t mesh(const HaniyaMeshDesc&);
    void sound(const HaniyaSoundDesc&);
    void font(const HaniyaFontDesc&);
    void data(const char* type, const void* bytes, std::size_t size);
    // What is kept of an input; index -> index here. ContentKeep.cpp
    struct Kept {
        std::map<std::uint32_t, std::uint32_t> images, materials, meshes;
        std::optional<content::RigPlace> rig{};
    };
    const content::ModelAsset& model(std::uint32_t input) const;
    std::uint32_t keepImage(std::uint32_t input, std::uint32_t index);
    std::uint32_t keepMaterial(std::uint32_t input, std::uint32_t index);
    std::uint32_t keepMesh(std::uint32_t input, std::uint32_t index);
    const content::RigPlace& keepRig(std::uint32_t input, const base::Affine& place);
    std::uint32_t keepModel(std::uint32_t input, const HaniyaNodeDesc& place);
    content::Value decoded(assets::Kind, const std::string& where, const void* bytes, std::size_t size, importers::Settings);
    std::string key(std::string_view kind, const char* name, std::size_t index);
    std::uint32_t keep(content::ImageAsset);
    template<class Fn> static int32_t guard(void* ctx, std::uint32_t* index, Fn&&);

    std::string name_;
    content::ByteLimit limit_;
    const importers::Source& source_;
    std::vector<content::Loss>* losses_;
    double used_ = 0;
    std::set<std::string> keys_;
    content::ModelAsset model_;
    std::optional<content::SoundAsset> sound_;
    std::optional<content::FontAsset> font_;
    std::optional<content::DataAsset> data_;
    std::span<const content::Value* const> inputs_;
    std::vector<Kept> kept_;
    Status failed_;
};
}
