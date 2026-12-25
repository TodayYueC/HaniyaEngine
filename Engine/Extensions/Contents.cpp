// Operators, importers and GPU programs that extensions register.
#include "ContentView.hpp"
#include "Staging.hpp"
#include <haniya/render/Names.hpp>
#include <algorithm>
#include <map>

namespace haniya::extensions {
namespace {
std::vector<std::string> list(const char* const* names) {
    std::vector<std::string> out;
    for (; names && *names; ++names) out.emplace_back(*names);
    return out;
}

const char* kindName(std::uint32_t kind) {
    constexpr const char* names[] = {"model", "image", "sound", "font", "data", "any"};
    return names[kind];
}

content::Operator operatorOf(const HaniyaOperatorDesc& d, const std::string& name, std::shared_ptr<const assets::Importers> table) {
    content::Operator op;
    op.version = d.version ? d.version : 1u;
    op.outputKind = kindName(d.output);
    op.summary = d.summary ? d.summary : "";
    for (std::uint32_t i = 0; i < d.param_count; ++i) op.defaults[d.params[i].name] = d.params[i].default_value;
    for (std::uint32_t i = 0; i < d.option_count; ++i) {
        op.stringDefaults[d.options[i].name] = d.options[i].default_value ? d.options[i].default_value : "";
        if (d.options[i].choices) op.paramMeta[d.options[i].name].choices = list(d.options[i].choices);
    }
    for (std::uint32_t i = 0; i < d.input_count; ++i) {
        op.inputKinds.emplace_back(kindName(d.inputs[i].kind));
        op.inputNames.emplace_back(d.inputs[i].name);
        if (!d.inputs[i].optional) op.inputs = i + 1;
    }
    if (d.input_count > op.inputs) op.maxInputs = d.input_count;
    op.more = d.more_inputs != 0;
    op.evaluate = [run = d.evaluate, user = d.user, name, kind = HaniyaContentKind(d.output), table = std::move(table)](const content::Request& r) -> Result<content::Value> {
        std::vector<HaniyaOpParamDesc> params;
        for (const auto& [key, value] : r.params) params.push_back({key.c_str(), value});
        std::vector<const char*> names, values;
        if (r.options)
            for (const auto& [key, value] : *r.options) {
                names.push_back(key.c_str());
                values.push_back(value.c_str());
            }
        std::deque<ContentView> contents;
        std::vector<HaniyaContentView> inputs;
        try {
            for (const auto* input : r.inputs) inputs.push_back(contents.emplace_back(*input).get());
        } catch (const Error& error) {
            return Error{error.code, "input " + std::to_string(inputs.size() + 1), error.message};
        }
        const HaniyaOpRequest request{sizeof(HaniyaOpRequest), params.data(), std::uint32_t(params.size()), names.data(), values.data(),
                                      std::uint32_t(names.size()), r.seed, r.tick ? r.tick->value : 0, r.tick ? 1u : 0u, std::uint32_t(inputs.size()), inputs.data()};
        const importers::Source nothing{name, {}, [](std::string_view path) -> Result<std::string_view> {
            return Error{ErrorCode::Undeclared, std::string(path), "an operator reads no files; give it an asset as an input"};
        }, table.get()};
        ContentSink sink("gen." + name, r.limit, nothing, r.losses, r.inputs);
        const auto output = sink.output();
        ErrorText text;
        const auto code = run(user, &request, &output, &text.raw);
        auto made = sink.take(kind);  // What the engine refused explains more than the code that came back.
        if (code == HANIYA_EXT_OK) return made;
        const auto* refused = std::get_if<Error>(&made);
        return refused && text.text[0] == '\0' ? *refused : text.as(code, "gen." + name);
    };
    return op;
}

class NativeImporter final : public importers::Decoder {
public:
    NativeImporter(const HaniyaImporterDesc& d)
        : name_(d.name), extensions_(list(d.extensions)), kind_(HaniyaContentKind(d.kind)), version_(d.version ? d.version : 1u),
          matches_(d.matches), files_(d.list_files), import_(d.import), user_(d.user) {}
    std::string_view name() const noexcept override { return name_; }
    std::uint32_t version() const noexcept override { return version_; }
    assets::Kind kind() const noexcept override {
        return kind_ == HANIYA_CONTENT_IMAGE ? assets::Kind::Image : kind_ == HANIYA_CONTENT_SOUND ? assets::Kind::Sound
             : kind_ == HANIYA_CONTENT_FONT ? assets::Kind::Font : assets::Kind::Model;
    }
    std::vector<std::string_view> extensions() const override { return {extensions_.begin(), extensions_.end()}; }
    bool matches(std::string_view bytes) const override { return matches_ && matches_(user_, bytes.data(), bytes.size()) != 0; }
    Result<assets::Scan> scan(std::string_view bytes) const override {
        assets::Scan out;
        if (!files_) return out;
        ErrorText text;
        const auto code = files_(user_, bytes.data(), bytes.size(), [](void* to, const char* path) {
            auto& found = static_cast<assets::Scan*>(to)->references;
            if (path) found.push_back({"file/" + std::to_string(found.size()), path, assets::Kind::Buffer});
        }, &out, &text.raw);
        if (code != HANIYA_EXT_OK) return text.as(code, {});
        return out;
    }
    Result<content::Value> decode(const importers::Source& source, const importers::Settings& settings,
                                  std::vector<content::Loss>& losses) const override {
        const std::string path(source.path);
        struct Files {
            const importers::Source& source;
            Status failed;
        } files{source, {}};
        HaniyaImportRequest request{};
        request.struct_size = sizeof(request);
        request.path = path.c_str();
        request.bytes = source.bytes.data();
        request.size = source.bytes.size();
        request.usage = settings.usage == content::Usage::Color ? HANIYA_IMAGE_COLOR
                      : settings.usage == content::Usage::Data ? HANIYA_IMAGE_DATA : HANIYA_IMAGE_NORMAL;
        request.image_size = settings.size;
        request.layer = settings.layer.c_str();
        request.frames = settings.frames == importers::Frames::Sheet ? 1 : settings.frames == importers::Frames::Array ? 2 : 0;
        request.face = settings.face;
        request.track = settings.track ? std::int32_t(*settings.track) : -1;
        request.ctx = &files;
        request.read_file = [](void* ctx, const char* name, HaniyaBufferView* out, HaniyaExtError* err) -> int32_t {
            auto& self = *static_cast<Files*>(ctx);
            if (!name || !out) return refuse(err, HANIYA_EXT_INVALID_VALUE, "read_file needs a path and a view");
            auto resolved = assets::resolve(self.source.path, name);
            const auto error = [&](const Error& e) {
                if (!self.failed) self.failed = Error{e.code, name, e.message};
                return refuse(err, codeOf(e.code), std::string(name) + ": " + e.message);
            };
            if (auto* bad = std::get_if<Error>(&resolved)) return error(*bad);
            auto bytes = self.source.file(std::get<std::string>(resolved));
            if (auto* bad = std::get_if<Error>(&bytes)) return error(*bad);
            const auto view = std::get<std::string_view>(bytes);
            *out = {view.data(), view.size(), HANIYA_DTYPE_U8, 0};
            return HANIYA_EXT_OK;
        };
        ContentSink sink(name_, settings.limit, source, &losses);
        const auto output = sink.output();
        ErrorText text;
        const auto code = import_(user_, &request, &output, &text.raw);
        auto made = sink.take(kind_);
        if (code != HANIYA_EXT_OK) {
            const auto* refused = std::get_if<Error>(&made);
            if (text.text[0] == '\0' && files.failed) return *files.failed;
            return refused && text.text[0] == '\0' ? *refused : text.as(code, {});
        }
        if (auto* model = std::get_if<content::Value>(&made); model && std::holds_alternative<content::ModelAsset>(*model))
            if (auto error = content::normalize(std::get<content::ModelAsset>(*model), settings.scale, settings.origin)) return *error;
        return made;
    }

private:
    std::string name_;
    std::vector<std::string> extensions_;
    HaniyaContentKind kind_;
    std::uint32_t version_;
    decltype(HaniyaImporterDesc::matches) matches_;
    decltype(HaniyaImporterDesc::list_files) files_;
    decltype(HaniyaImporterDesc::import) import_;
    void* user_;
};
}

int32_t registerOperator(void* host, const HaniyaOperatorDesc* d, HaniyaExtError* err) {
    auto& self = *static_cast<Staging*>(host);
    if (!d || d->struct_size < sizeof(*d) || !plainName(d->name) || !d->evaluate || d->output > HANIYA_CONTENT_DATA)
        return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaOperatorDesc");
    const std::string name = d->name;
    if (self.registry->operators().contains(name) ||
        std::any_of(self.operators.begin(), self.operators.end(), [&](const auto& o) { return o.first == name; }))
        return refuse(err, HANIYA_EXT_CONFLICT, "operator already registered: " + name);
    for (std::uint32_t i = 0; i < d->param_count; ++i)
        if (!plainName(d->params[i].name)) return refuse(err, HANIYA_EXT_INVALID_VALUE, name + ": invalid parameter name");
    for (std::uint32_t i = 0; i < d->option_count; ++i)
        if (!plainName(d->options[i].name)) return refuse(err, HANIYA_EXT_INVALID_VALUE, name + ": invalid option name");
    for (std::uint32_t i = 0; i < d->input_count; ++i) {
        const auto& input = d->inputs[i];
        if (!plainName(input.name) || input.kind > HANIYA_CONTENT_ANY) return refuse(err, HANIYA_EXT_INVALID_VALUE, name + ": invalid input");
        if (i && !input.optional && d->inputs[i - 1].optional)
            return refuse(err, HANIYA_EXT_INVALID_VALUE, name + ": the input " + input.name + " cannot follow one that may be left out");
    }
    if (d->more_inputs && !d->input_count) return refuse(err, HANIYA_EXT_INVALID_VALUE, name + ": more_inputs needs an input that they are like");
    auto op = operatorOf(*d, name, self.importers);
    op.owner = self.path;
    self.operators.emplace_back(name, std::move(op));
    return HANIYA_EXT_OK;
}

int32_t registerImporter(void* host, const HaniyaImporterDesc* d, HaniyaExtError* err) {
    auto& self = *static_cast<Staging*>(host);
    if (!d || d->struct_size < sizeof(*d) || !plainName(d->name) || !d->import || d->kind > HANIYA_CONTENT_FONT || !d->extensions || !*d->extensions)
        return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaImporterDesc");
    const std::string name = d->name;
    for (const auto& ext : list(d->extensions)) {
        if (assets::extension("a" + ext) != ext)
            return refuse(err, HANIYA_EXT_INVALID_VALUE, name + ": '" + ext + "' is not a lower-case extension with its dot");
        const auto taken = [&](const auto& table) {
            for (const auto& importer : table) {
                const auto have = importer->extensions();
                if (importer->name() == name || std::find(have.begin(), have.end(), ext) != have.end()) return true;
            }
            return false;
        };
        if (taken(self.importers->all()) || taken(self.formats))
            return refuse(err, HANIYA_EXT_CONFLICT, "an importer named " + name + " or for " + ext + " files is already registered");
    }
    self.formats.push_back(std::make_unique<NativeImporter>(*d));
    return HANIYA_EXT_OK;
}

int32_t registerGpuOperator(void* host, const HaniyaGpuOperatorDesc* d, HaniyaExtError* err) {
    auto& self = *static_cast<Staging*>(host);
    if (!d || d->struct_size < sizeof(*d) || !plainName(d->name) || !d->code || !d->mode)
        return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaGpuOperatorDesc");
    script::ShaderCompileRequest out;
    out.name = d->name;
    out.code = d->code;
    const auto taken = [&](const auto& shaders) {
        return std::any_of(shaders.begin(), shaders.end(), [&](const auto& s) { return s.name == out.name; });
    };
    if (taken(self.services->gpuOperators) || taken(self.shaders))
        return refuse(err, HANIYA_EXT_CONFLICT, "GPU operator already registered: " + out.name);
    const auto mode = render::named<render::ShaderMode>(d->mode);
    if (!mode) return refuse(err, HANIYA_EXT_INVALID_VALUE, out.name + ": unknown mode '" + d->mode + "', " + render::expected<render::ShaderMode>());
    out.mode = *mode;
    for (std::uint32_t i = 0; i < d->uniform_count; ++i) {
        const auto type = d->uniforms[i].type ? render::named<render::UniformType>(d->uniforms[i].type) : std::nullopt;
        if (!plainName(d->uniforms[i].name) || !type) return refuse(err, HANIYA_EXT_INVALID_VALUE, out.name + ": invalid uniform");
        out.uniforms.push_back({d->uniforms[i].name, *type});
    }
    for (const auto& name : list(d->hooks)) {
        const auto hook = render::named<render::ShaderHook>(name);
        if (!hook) return refuse(err, HANIYA_EXT_INVALID_VALUE, out.name + ": unknown hook '" + name + "', " + render::expected<render::ShaderHook>());
        out.hooks |= *hook;
    }
    // "ramp", or "sky:cube" where it is not an ordinary texture.
    const auto textures = [&](const char* const* names, std::vector<render::ShaderTexture>& to) {
        for (const auto& text : list(names)) {
            const auto colon = text.find(':');
            const auto kind = colon == text.npos ? render::TextureKind::Flat : render::named<render::TextureKind>(std::string_view(text).substr(colon + 1));
            if (!kind) return false;
            to.emplace_back(text.substr(0, colon), *kind);
        }
        return true;
    };
    if (!textures(d->textures, out.textures) || !textures(d->storage_textures, out.storageTextures))
        return refuse(err, HANIYA_EXT_INVALID_VALUE, out.name + ": after the colon of a texture, " + render::expected<render::TextureKind>());
    out.buffers = list(d->buffers);
    for (const auto& text : list(d->outputs)) {
        const auto colon = text.find(':');
        const auto type = colon == text.npos ? std::nullopt : render::named<render::UniformType>(std::string_view(text).substr(colon + 1));
        if (!type) return refuse(err, HANIYA_EXT_INVALID_VALUE, out.name + ": an output is a name, a colon and a type, such as \"id:uint\"");
        out.outputs.push_back({text.substr(0, colon), *type});
    }
    self.shaders.push_back(std::move(out));
    return HANIYA_EXT_OK;
}
}
